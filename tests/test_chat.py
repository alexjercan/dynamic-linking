"""Exercise native agent IPC, CLI lifecycle, and chat reload under Xvfb."""

from ctypes import Structure, c_char, c_uint32, sizeof
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess
import tempfile
import time

from test_reload import FIXTURES, ROOT, copy_loader, send, wait_for


LIST, GET, CREATE, PROMPT = range(1, 5)


class Request(Structure):
    _fields_ = [("command", c_uint32), ("id", c_uint32), ("provider", c_char * 8),
                ("model", c_char * 128), ("thinking", c_char * 16), ("prompt", c_char * 4097)]


class Reply(Structure):
    _fields_ = [(name, c_uint32) for name in ("id", "count", "selected", "running", "busy", "ok")]
    _fields_ += [("provider", c_char * 8), ("model", c_char * 128), ("thinking", c_char * 16),
                 ("status", c_char * 160), ("transcript", c_char * 24001)]


def request(path, command, id=0, **kwargs):
    data = bytes(Request(command, id, **kwargs))
    with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as conn:
        conn.settimeout(3)
        conn.connect(str(path))
        assert conn.send(data) == len(data)
        reply = conn.recv(sizeof(Reply) + 1)
    assert len(reply) == sizeof(Reply)
    return Reply.from_buffer_copy(reply)


def until(check, label):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(0.02)
    raise AssertionError(f"Timed out waiting for {label}")


def completed(path, id, text):
    reply = request(path, GET, id)
    return not reply.busy and text in reply.transcript


def prompt(path, id, text, answer):
    assert request(path, PROMPT, id, prompt=text).ok
    until(lambda: completed(path, id, answer), answer)


def test_chat(work, display):
    env = os.environ | {
        "DISPLAY": f":{display}",
        "XDG_SESSION_TYPE": "x11",
        "LIBGL_ALWAYS_SOFTWARE": "1",
        "PATH": f"{work / 'fake-bin'}:{os.environ['PATH']}",
    }
    env.pop("WAYLAND_DISPLAY", None)
    app_log = work / "app.log"
    with app_log.open("wb") as app_out, subprocess.Popen(
        ["./build/clanker"], cwd=work, env=env, stdin=subprocess.PIPE,
        stdout=app_out, stderr=app_out,
    ) as app:
        path = None
        try:
            font_loaded = wait_for(app, app_log, "Ready:")
            assert not list((work / "build").glob("**/agent.sock"))
            send(app, "register modules/agent/chat.c modules/agent/agent_ipc.h "
                      "src/module.h src/command.h src/ui.h\n")
            wait_for(app, app_log, "modules/agent/chat.c: Activated generation 1")
            path, = until(lambda: list((work / "build").glob("**/agent.sock")), "service socket")
            wait_for(app, app_log, "Iosevka-Term.ttf", start=font_loaded)
            assert request(path, LIST).count == 0
            assert not request(path, CREATE, provider=b"pi", thinking=b"low").ok
            assert not request(path, CREATE, provider=b"agy", model=b"gemini-4-neon", thinking=b"max").ok

            settings = ((b"claude", b"test-opus", b"max"), (b"pi", b"test/gpt", b"minimal"),
                        (b"agy", b"gemini-4-neon", b"xhigh"), (b"pi", b"test/other-gpt", b"minimal"))
            for id, (provider, model, thinking) in enumerate(settings, 1):
                agent = request(path, CREATE, provider=provider, model=model, thinking=thinking)
                assert agent.ok and agent.id == agent.selected == id and agent.running
                assert (agent.provider, agent.model, agent.thinking) == (provider, model, thinking)
                until(lambda: request(path, GET, id).status == b"Ready", f"ready agent {id}")
                prompt(path, id, b"First message", provider + b" turn 1: First message")
            assert b"permission" in request(path, GET, 3).transcript.lower()
            assert b"First message" in request(path, GET, 4).transcript

            assert request(path, PROMPT, 1, prompt=b"Hold while UI reloads").ok
            wait_for(app, work / "build/chat-held", "ready")
            send(app, "register resize_window.c src/module.h\n")
            wait_for(app, app_log, "Test window resized")
            chat_source = work / "modules/agent/chat.c"
            replacement = chat_source.with_suffix(".tmp")
            replacement.write_text(chat_source.read_text() + "\n// reload the UI\n")
            replacement.replace(chat_source)
            wait_for(app, app_log, "modules/agent/chat.c: Activated generation 2")
            assert request(path, GET, 1).busy
            (work / "build/chat-release").touch()
            until(lambda: completed(path, 1, b"claude turn 2: Hold while UI reloads"), "reply after reload")
            for id, provider in ((2, b"pi"), (3, b"agy"), (4, b"pi")):
                prompt(path, id, b"After UI reload", provider + b" turn 2: After UI reload")

            transcript = request(path, GET, 2).transcript
            assert b"First message" in transcript and b"After UI reload" in transcript
            assert request(path, LIST).selected == 2
        finally:
            if app.poll() is None:
                app.terminate()
            app.wait(timeout=5)
            if path is not None:
                until(lambda: not path.exists(), "service shutdown")


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-chat-") as temp:
        work = Path(temp)
        copy_loader(work)
        shutil.copytree(ROOT / "modules/agent", work / "modules/agent")
        shutil.copyfile(FIXTURES / "resize_window.c", work / "resize_window.c")
        fake_bin = work / "fake-bin"
        fake_bin.mkdir()
        fixture = fake_bin / "backend"
        shutil.copyfile(FIXTURES / "fake_chat_backend.py", fixture)
        fixture.chmod(0o755)
        for name in ("claude", "pi", "agy"):
            (fake_bin / name).symlink_to(fixture)
        subprocess.run(["make"], cwd=work, check=True)
        with subprocess.Popen(
            ["Xvfb", "-displayfd", "1", "-screen", "0", "1280x800x24",
             "-nolisten", "tcp"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        ) as xvfb:
            try:
                if not select.select([xvfb.stdout], [], [], 5)[0]:
                    raise RuntimeError("Xvfb did not start")
                display = xvfb.stdout.readline().strip()
                if not display:
                    raise RuntimeError("Xvfb did not report a display")
                test_chat(work, display)
            finally:
                if xvfb.poll() is None:
                    xvfb.terminate()
    print("PASS: agent configuration, Iosevka, resize, and in-flight UI reload")


if __name__ == "__main__":
    main()
