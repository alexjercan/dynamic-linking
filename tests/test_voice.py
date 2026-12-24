"""Exercise the module's frame pump and cancellation using only loopback."""

from contextlib import contextmanager
from ctypes import CDLL, c_bool, c_char_p, c_int, c_size_t
from _ctypes import dlclose
from email import policy
from email.parser import BytesParser
from http.server import BaseHTTPRequestHandler, HTTPServer
from io import BytesIO
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from threading import Event, Thread
import time
from unittest.mock import patch
import wave

from test_reload import ROOT

PCM = b"\x34\x12\xcc\xed" * 24000
TAIL = PCM[:800]
RECORDER = "pw-record"
PCM_PATH = "CLANKER_TEST_VOICE_PCM"
MIC_MISSING = "CLANKER_TEST_MIC_MISSING"
KEY_ENV = "CLANKER_TEST_TRANSCRIPTION_KEY"
FRAME_LIMIT = 1
SERVER_LIMIT = 5


@contextmanager
def load_voice(library):
    module = CDLL(str(library))
    try:
        for name, result in (("start", c_int), ("stop", None), ("frame", c_char_p), ("draft", c_char_p),
                             ("buffered", c_size_t), ("active", c_bool), ("change_agent", None),
                             ("question_start", c_int), ("question_stop", None), ("answer", c_char_p),
                             ("other_answer", c_char_p), ("capture_error", c_char_p),
                             ("health_refresh", None), ("health_pending", c_bool),
                             ("health_issue", c_char_p), ("microphone_issue", c_char_p), ("service_issue", c_char_p)):
            func = getattr(module, f"test_voice_{name}")
            func.restype = result
            func.argtypes = []
            setattr(module, name, func)
        module.configure = module.test_voice_configure
        module.configure.restype = c_bool
        module.configure.argtypes = [c_char_p, c_char_p, c_char_p]
        module.health_save = module.test_voice_health_save
        module.health_save.restype = None
        module.health_save.argtypes = [c_char_p]
        yield module
    finally:
        dlclose(module._handle)


def until(check, label):
    deadline = time.monotonic() + SERVER_LIMIT
    while time.monotonic() < deadline:
        if check():
            return
        time.sleep(0.01)
    raise AssertionError(f"Timed out waiting for {label}")


def frame(voice):
    start = time.monotonic()
    notice = voice.frame()
    assert time.monotonic() - start < FRAME_LIMIT, "Voice frame waited on the network"
    return notice


def assert_reaped(pid):
    try:
        os.waitpid(pid, os.WNOHANG)
    except ChildProcessError:
        return
    raise AssertionError(f"Recorder {pid} was not reaped by the module")


def fake_recorder(folder):
    """It plays one file and then waits. Its process ID is in a file next to it."""
    recorder = folder / RECORDER
    recorder.write_text(f'''#!/usr/bin/env python3
import os
from pathlib import Path
import signal
import sys
assert sys.argv[1:] == ["--raw", "--format", "s16", "--rate", "16000", "--channels", "1", "-"]
if os.getenv({MIC_MISSING!r}):
    sys.exit(1)
Path(os.environ[{PCM_PATH!r}] + ".pid").write_text(str(os.getpid()))
sys.stdout.buffer.write(Path(os.environ[{PCM_PATH!r}]).read_bytes())
sys.stdout.buffer.flush()
signal.pause()
''')
    recorder.chmod(0o755)


def test_voice(work):
    requests = []
    validations = []
    uploaded = [Event(), Event()]
    disconnected = [Event(), Event()]
    responses = iter(((200, b'{"text":" hello world "}'), (200, b'{"text":"again"}'),
                      (200, b'{"text":"question dictation"}'), (503, b'{}'), (200, b'{"wrong":true}'), (None, 0), (None, 1)))

    class Whisper(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_POST(self):
            self.connection.settimeout(SERVER_LIMIT)
            data = self.rfile.read(int(self.headers["Content-Length"]))
            mime = BytesParser(policy=policy.default).parsebytes(
                f'Content-Type: {self.headers["Content-Type"]}\r\n\r\n'.encode() + data)
            if self.path.startswith("/check/"):
                validations.append((self.path, self.headers["Authorization"], mime))
                if self.path.endswith("/auth"):
                    status, body = 401, b'{"error":"test-transcription-token"}'
                elif self.path.endswith("/malformed"):
                    status, body = 200, b'{"text":""}\x00trailing'
                else:
                    status, body = 200, b'{"text":""} \r\n'
                self.send_response(status)
                self.end_headers()
                self.wfile.write(body)
                return
            requests.append((self.path, self.headers["Authorization"], mime))
            status, body = next(responses)
            if status is None:
                # Hold the response. A cancel must close the real TCP connection.
                uploaded[body].set()
                try:
                    assert self.connection.recv(1) == b""
                except ConnectionResetError:
                    pass
                disconnected[body].set()
                return
            self.send_response(status)
            self.end_headers()
            self.wfile.write(body)

    for name in ("src", "vendor", "modules/agent"):
        shutil.copytree(ROOT / name, work / name)
    fixture = Path("tests/fixtures/voice.c")
    (work / fixture.parent).mkdir(parents=True)
    shutil.copyfile(ROOT / fixture, work / fixture)
    shutil.copyfile(ROOT / "Makefile", work / "Makefile")
    fake_recorder(work)
    pcm_path = work / "dictation.pcm"
    pcm_path.write_bytes(PCM + TAIL)
    with HTTPServer(("127.0.0.1", 0), Whisper) as server:
        url = f"http://127.0.0.1:{server.server_port}/inference"
        library = work / "build/test-voice.so"
        subprocess.run(["make", str(library.relative_to(work))], cwd=work, check=True)
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            with patch.dict(os.environ, {"PATH": f"{work}:{os.environ['PATH']}", PCM_PATH: str(pcm_path),
                                         KEY_ENV: "test-transcription-token",
                                         "XDG_STATE_HOME": str(work / "xdg-state")}):
                (work / "xdg-state").mkdir()
                with load_voice(library) as voice:
                    with patch.dict(os.environ, {"PATH": str(work / "empty-path")}):
                        assert b"pw-record" in voice.capture_error()
                        voice.health_refresh()
                        assert not voice.health_pending()
                        assert b"pw-record" in voice.health_issue()
                        assert b"not configured" in voice.service_issue()
                    assert voice.capture_error() is None
                    assert not voice.configure(b"file:///tmp/voice", b"", b"")
                    assert voice.configure(url.encode(), b"test-model", KEY_ENV.encode())
                    pid = voice.start()
                    assert pid > 0

                    def first_chunk():
                        assert frame(voice) is None
                        return voice.draft() == b"hello world" and voice.buffered() == len(TAIL)

                    until(first_chunk, "first chunk and buffered tail")
                    voice.stop()

                    def finished():
                        assert frame(voice) is None
                        return not voice.active()

                    until(finished, "final partial chunk")
                    assert voice.draft() == b"hello world again"
                    assert_reaped(pid)
                    pcm_path.write_bytes(PCM)
                    pid = voice.question_start()
                    assert pid > 0

                    def dictated_answer():
                        assert frame(voice) is None
                        return voice.answer() == b"question dictation"

                    until(dictated_answer, "dictation in the first question")
                    voice.question_stop()
                    until(finished, "question dictation stopped by the shared toggle")
                    assert voice.draft() == b"Keep the composer draft" and voice.other_answer() == b""
                    assert_reaped(pid)
                    for error in (b"HTTP 503", b"Invalid transcription response"):
                        pid = voice.start()
                        assert pid > 0
                        until(lambda: error in (frame(voice) or b""), error)
                        assert not voice.active() and voice.draft() == b""
                        assert_reaped(pid)

                    healthy_url = f"http://127.0.0.1:{server.server_port}/check/healthy".encode()
                    auth_url = f"http://127.0.0.1:{server.server_port}/check/auth".encode()
                    malformed_url = f"http://127.0.0.1:{server.server_port}/check/malformed".encode()

                    def health_finished():
                        start = time.monotonic()
                        pending = voice.health_pending()
                        assert time.monotonic() - start < FRAME_LIMIT
                        return not pending

                    with patch.dict(os.environ, {MIC_MISSING: "1"}):
                        voice.health_save(healthy_url)
                        assert voice.health_pending()
                        voice.health_save(auth_url)  # Saving again while the first check runs has no effect.
                        until(health_finished, "endpoint working without a microphone")
                        assert voice.service_issue() is None
                        assert b"Microphone not detected" in voice.health_issue()
                        assert b"Microphone not detected" in voice.microphone_issue()
                    voice.health_refresh()
                    until(health_finished, "reopen refresh finds a usable microphone and the saved endpoint")
                    assert voice.health_issue() is None
                    voice.health_save(auth_url)
                    until(health_finished, "failed endpoint authentication")
                    assert b"authentication failed (HTTP 401)" in voice.health_issue()
                    assert b"test-transcription-token" not in voice.health_issue()
                    voice.health_save(malformed_url)
                    until(health_finished, "malformed endpoint response")
                    assert b"Invalid transcription response" in voice.service_issue()
                    voice.health_save(healthy_url)
                    until(health_finished, "corrected endpoint")
                    assert voice.health_issue() is None
                    # Preserve the endpoint used by the remaining capture tests.
                    assert voice.configure(url.encode(), b"test-model", KEY_ENV.encode())

                    def start_slow(index):
                        pid = voice.start()
                        assert pid > 0

                        def waiting_for_reply():
                            assert frame(voice) is None
                            assert voice.active()
                            return uploaded[index].is_set()

                        until(waiting_for_reply, "slow request upload")
                        for _ in range(3):
                            assert frame(voice) is None and voice.active()
                        assert not disconnected[index].is_set()
                        return pid

                    pid = start_slow(0)
                    start = time.monotonic()
                    voice.change_agent()
                    assert time.monotonic() - start < FRAME_LIMIT, "Selection change waited on the network"
                    assert disconnected[0].wait(timeout=FRAME_LIMIT), "Selection change did not close the request"
                    assert not voice.active() and voice.draft() == b""
                    assert_reaped(pid)

                    pid = start_slow(1)
                    start = time.monotonic()
                assert time.monotonic() - start < FRAME_LIMIT, "Unload waited on the network"
                assert disconnected[1].wait(timeout=FRAME_LIMIT), "Unload did not close the request"
                assert_reaped(pid)
        finally:
            server.shutdown()
            thread.join()

    assert len(requests) == 7
    for (path, authorization, mime), pcm in zip(requests, (PCM, TAIL, PCM, PCM, PCM, PCM, PCM), strict=True):
        assert path == "/inference"
        assert authorization == "Bearer test-transcription-token"
        parts = {p.get_param("name", header="Content-Disposition"): p for p in mime.iter_parts()}
        assert parts["model"].get_payload(decode=True) == b"test-model"
        assert parts["response_format"].get_payload(decode=True) == b"json"
        assert parts["file"].get_filename() == "dictation.wav"
        assert parts["file"].get_content_type() == "audio/wav"
        with wave.open(BytesIO(parts["file"].get_payload(decode=True))) as audio:
            assert (audio.getnchannels(), audio.getsampwidth(), audio.getframerate()) == (1, 2, 16000)
            assert audio.readframes(audio.getnframes()) == pcm
    assert [path for path, _, _ in validations] == [
        "/check/healthy", "/check/healthy", "/check/auth", "/check/malformed", "/check/healthy",
    ]
    for _, authorization, mime in validations:
        assert authorization == "Bearer test-transcription-token"
        parts = {p.get_param("name", header="Content-Disposition"): p for p in mime.iter_parts()}
        with wave.open(BytesIO(parts["file"].get_payload(decode=True))) as audio:
            assert audio.readframes(audio.getnframes()) == bytes(16000 * 2)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="clanker-voice-") as temp:
        test_voice(Path(temp))
    print("PASS: WAV uploads, microphone and endpoint health, saved settings, dictation and cancellation")
