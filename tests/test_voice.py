"""Check WAV upload and transcription responses without using a microphone."""

from ctypes import Structure, c_char, c_uint32, sizeof
from email import policy
from email.parser import BytesParser
from http.server import BaseHTTPRequestHandler, HTTPServer
from io import BytesIO
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
from threading import Thread
import wave

from test_reload import ROOT


class Reply(Structure):
    _fields_ = [("ok", c_uint32), ("text", c_char * 4097)]


def transcribe(work, pcm):
    parent, child = socket.socketpair(type=socket.SOCK_SEQPACKET)
    with parent, child:
        parent.settimeout(5)
        with subprocess.Popen(["./build/voice-transcribe"], cwd=work, stdin=child) as worker:
            child.close()
            assert parent.send(pcm) == len(pcm)
            result = Reply.from_buffer_copy(parent.recv(sizeof(Reply) + 1))
            assert worker.wait(timeout=5) == 0
            return result


def test_voice(work):
    pcm = b"\x34\x12\xcc\xed" * 24000
    requests = []
    responses = iter(((200, b'{"text":"hello world"}'), (503, b'{}'), (200, b'{"wrong":true}')))

    class Whisper(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_POST(self):
            data = self.rfile.read(int(self.headers["Content-Length"]))
            mime = BytesParser(policy=policy.default).parsebytes(
                f'Content-Type: {self.headers["Content-Type"]}\r\n\r\n'.encode() + data)
            requests.append((self.path, mime))
            status, body = next(responses)
            self.send_response(status)
            self.end_headers()
            self.wfile.write(body)

    for name in ("Makefile", "modules/agent/voice_transcribe.c", "modules/agent/voice_ipc.h"):
        dest = work / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / name, dest)
    with HTTPServer(("127.0.0.1", 0), Whisper) as server:
        url = f"http://127.0.0.1:{server.server_port}/inference"
        subprocess.run(["make", "build/voice-transcribe", f'CPPFLAGS=-DVOICE_ENDPOINT=\\"{url}\\"'],
                       cwd=work, check=True)
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            reply = transcribe(work, pcm)
            assert reply.ok and reply.text == b"hello world"
            reply = transcribe(work, pcm)
            assert not reply.ok and b"HTTP 503" in reply.text
            reply = transcribe(work, pcm)
            assert not reply.ok and b"Invalid transcription response" in reply.text
        finally:
            server.shutdown()
            thread.join()

    assert len(requests) == 3
    for path, mime in requests:
        assert path == "/inference"
        parts = {p.get_param("name", header="Content-Disposition"): p for p in mime.iter_parts()}
        assert parts["response_format"].get_payload(decode=True) == b"json"
        assert parts["file"].get_filename() == "dictation.wav"
        with wave.open(BytesIO(parts["file"].get_payload(decode=True))) as audio:
            assert (audio.getnchannels(), audio.getsampwidth(), audio.getframerate()) == (1, 2, 16000)
            assert audio.readframes(audio.getnframes()) == pcm


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="clanker-voice-") as temp:
        test_voice(Path(temp))
    print("PASS: local transcription API, WAV multipart upload, and response errors")
