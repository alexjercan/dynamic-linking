"""Exercise native agent IPC, CLI lifecycle, and chat reload under Xvfb."""

from ctypes import Structure, c_char, c_uint32, c_uint64, sizeof
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess
import tempfile
import time

from test_reload import FIXTURES, ROOT, copy_loader, send, wait_for


LIST, GET, CREATE, PROMPT, EDIT, CANCEL = range(1, 7)
AGENT_LIMIT = 32
HISTORY_CHUNK = 32768
NAME_CAP = 64
CONFIG_FIELDS = [("provider", c_char * 8), ("model", c_char * 128), ("thinking", c_char * 16)]


class Request(Structure):
    _fields_ = [("command", c_uint32), ("id", c_uint32), *CONFIG_FIELDS,
                ("prompt", c_char * 4097), ("name", c_char * NAME_CAP),
                ("history_id", c_uint32), ("history_at", c_uint64)]


class Summary(Structure):
    _fields_ = [("running", c_uint32), ("busy", c_uint32),
                ("context_used", c_uint64), ("context_capacity", c_uint64),
                ("name", c_char * NAME_CAP), *CONFIG_FIELDS]


class Reply(Structure):
    _fields_ = [(name, c_uint32) for name in ("id", "count", "selected", "ok")]
    _fields_ += [("agents", Summary * AGENT_LIMIT), ("status", c_char * 160),
                 *[(name, c_uint64) for name in ("history_at", "history_end", "live_size")]]


def request(path, command, id=0, **kwargs):
    data = bytes(Request(command, id, **kwargs))
    with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as conn:
        conn.settimeout(3)
        conn.connect(str(path))
        assert conn.send(data) == len(data)
        packet = conn.recv(sizeof(Reply) + 1)
        assert len(packet) == sizeof(Reply)
        reply = Reply.from_buffer_copy(packet)
        history = bytearray()
        size = reply.history_end - reply.history_at + reply.live_size
        while len(history) < size:
            packet = conn.recv(HISTORY_CHUNK)
            assert packet, "Chat history ended early"
            history.extend(packet)
        assert len(history) == size
        reply.transcript = bytes(history)
        return reply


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
    return not reply.agents[id - 1].busy and text in reply.transcript


def prompt(path, id, text, answer):
    assert request(path, PROMPT, id, prompt=text).ok
    until(lambda: completed(path, id, answer), answer)


def context_of(reply, id):
    summary = reply.agents[id - 1]
    return summary.context_used, summary.context_capacity


def expect_context(path, id, used, capacity):
    until(lambda: context_of(request(path, LIST), id) == (used, capacity), f"agent {id} context")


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
            send(app, "register modules/agent/chat.c modules/agent/agent_ipc.h modules/agent/connections.h "
                      "src/module.h src/command.h src/ui.h\n")
            wait_for(app, app_log, "modules/agent/chat.c: Activated generation 1")
            path, = until(lambda: list((work / "build").glob("**/agent.sock")), "service socket")
            wait_for(app, app_log, "Iosevka-Term.ttf", start=font_loaded)
            assert request(path, LIST).count == 0
            claude = dict(provider=b"claude", model=b"test-opus", thinking=b"max")
            pi = dict(provider=b"pi", model=b"test/gpt", thinking=b"minimal")
            agy = dict(provider=b"agy", model=b"gemini-4-neon", thinking=b"xhigh")
            other_pi = pi | {"model": b"test/other-gpt"}
            assert not request(path, CREATE, name=b"Pi", provider=b"pi", thinking=b"low").ok
            assert not request(path, CREATE, name=b"Pi", **(pi | {"model": b"gpt"})).ok
            assert not request(path, CREATE, name=b"AGY", **(agy | {"thinking": b"max"})).ok
            for name in (b"", b"  ", b"Bad\nname"):
                assert not request(path, CREATE, name=name, **pi).ok
            assert request(path, LIST).count == 0

            settings = ((b"Claude", claude), (b"Pi", pi), (b"AGY", agy), (b"Other Pi", other_pi))
            for id, (name, config) in enumerate(settings, 1):
                created = request(path, CREATE, name=b" " + name + b" ", **config)
                agent = created.agents[id - 1]
                assert created.ok and created.id == created.selected == id and agent.running
                assert agent.name == name and all(getattr(agent, key) == value for key, value in config.items())
                assert context_of(created, id) == (0, 0)
                until(lambda: request(path, GET, id).status == b"Ready", f"ready agent {id}")
                prompt(path, id, b"First message", config["provider"] + b" turn 1: First message")
            for id, title, preview, output in (
                (1, b"Read [Done]", b"notes.txt", b"Claude tool output"),
                (2, b"bash [Done]", b"head notes.txt", b"Pi tool output"),
                (3, b"Read files [Failed]", b"notes.txt", b"AGY tool output"),
                (4, b"bash [Done]", b"head notes.txt", b"Pi tool output"),
            ):
                transcript = request(path, GET, id).transcript
                assert transcript.count(b"\x1eTool: ") == 1
                assert title + b"\n" + preview + b"\nInput:\n" in transcript
                assert output in transcript
                assert transcript.index(b"\x1eTool: ") < transcript.index(b"\x1eAgent: ")
            expect_context(path, 1, 160, 200000)
            expect_context(path, 2, 123, 300000)
            expect_context(path, 3, 314, 1048576)
            expect_context(path, 4, 123, 100000)
            assert b"permission" in request(path, GET, 3).transcript.lower()
            assert b"First message" in request(path, GET, 4).transcript

            assert request(path, PROMPT, 1, prompt=b"Hold while UI reloads").ok
            wait_for(app, work / "build/chat-held", "ready")
            until(lambda: b"Read [Running]\nnotes.txt\n" in request(path, GET, 1).transcript, "live tool call")
            request(path, GET, 4)  # Restore selection before editing an unselected agent.
            rejected = request(path, EDIT, 1, name=b"Not applied", **pi)
            assert not rejected.ok and b"working" in rejected.status
            assert rejected.agents[0].name == b"Claude" and rejected.agents[0].busy
            assert rejected.agents[0].provider == b"claude" and context_of(rejected, 1) == (160, 200000)
            renamed = request(path, EDIT, 1, name=b" Working Claude ", **claude)
            assert renamed.ok and renamed.id == renamed.selected == 4
            assert renamed.agents[0].name == b"Working Claude" and renamed.agents[0].busy
            send(app, "register resize_window.c src/module.h\n")
            wait_for(app, app_log, "Test window resized")
            chat_source = work / "modules/agent/chat.c"
            replacement = chat_source.with_suffix(".tmp")
            replacement.write_text(chat_source.read_text() + "\n// reload the UI\n")
            replacement.replace(chat_source)
            wait_for(app, app_log, "modules/agent/chat.c: Activated generation 2")
            assert request(path, GET, 1).agents[0].busy
            (work / "build/chat-release").touch()
            until(lambda: completed(path, 1, b"claude turn 2: Hold while UI reloads"), "reply after reload")
            transcript = request(path, GET, 1).transcript
            assert transcript.count(b"Read [Done]") == transcript.count(b"Claude tool output") == 2
            assert b"[Running]" not in transcript
            for id, provider in ((2, b"pi"), (3, b"agy"), (4, b"pi")):
                prompt(path, id, b"After UI reload", provider + b" turn 2: After UI reload")

            before = request(path, GET, 2)
            assert b"First message" in before.transcript and b"After UI reload" in before.transcript
            assert request(path, LIST).selected == 2
            expect_context(path, 1, 260, 200000)
            expect_context(path, 2, 246, 300000)
            expect_context(path, 3, 628, 1048576)
            expect_context(path, 4, 246, 100000)

            assert not request(path, EDIT, 2, name=b"Incomplete").ok
            assert not request(path, EDIT, 2, name=b" ", **pi).ok
            assert not request(path, EDIT, 2, name=b"Invalid config", **(pi | {"thinking": b"invalid"})).ok
            assert not request(path, EDIT, AGENT_LIMIT, name=b"Unknown", **pi).ok
            assert request(path, GET, 2).agents[1].name == b"Pi"
            renamed = request(path, EDIT, name=b"Primary Pi", **pi)
            assert renamed.ok and renamed.agents[1].name == b"Primary Pi"
            assert renamed.transcript == before.transcript and context_of(renamed, 2) == (246, 300000)
            prompt(path, 2, b"After rename", b"pi turn 3: After rename")
            expect_context(path, 2, 369, 300000)

            for config, message, expected in (
                (other_pi, b"New model", (123, 100000)),
                (other_pi | {"thinking": b"high"}, b"New thinking", (223, 100000)),
                (agy, b"New harness", (314, 1048576)),
            ):
                before = request(path, GET, 2)
                edited = request(path, EDIT, 2, name=b"Primary agent", **config)
                summary = edited.agents[1]
                assert edited.ok and edited.id == edited.selected == 2 and edited.count == 4
                assert summary.name == b"Primary agent" and summary.running
                assert all(getattr(summary, key) == value for key, value in config.items())
                assert edited.transcript == before.transcript and context_of(edited, 2) == (0, 0)
                until(lambda: request(path, GET, 2).status == b"Ready", "edited agent ready")
                prompt(path, 2, message, config["provider"] + b" turn 1: " + message)
                expect_context(path, 2, *expected)
            expect_context(path, 4, 246, 100000)

            for id, provider in ((1, b"claude"), (2, b"agy"), (4, b"pi")):
                live = request(path, PROMPT, id, prompt=b"Wait for cancellation")
                assert live.ok and live.agents[id - 1].busy
                until(lambda: b"Partial answer" in request(path, GET, id).transcript, "partial answer")
                if provider == b"pi":
                    assert request(path, PROMPT, id, prompt=b"Queue without finishing").ok
                assert request(path, CANCEL, id).ok
                until(lambda: completed(path, id, b"Partial answer\n[Turn cancelled]"), "turn cancelled")
                assert request(path, GET, id).agents[id - 1].running
                assert request(path, CANCEL, id).ok  # The turn may already be done when Cancel arrives.

                assert request(path, PROMPT, id, prompt=b"Wait for steering").ok
                assert request(path, PROMPT, id, prompt=b"Change direction").ok
                until(lambda: completed(path, id, b": Change direction"), "steered answer")
                transcript = request(path, GET, id).transcript
                assert transcript.count(b"\x1eYou: Change direction") == 1
                assert transcript.count(b"[Turn cancelled]") == (1 if provider == b"pi" else 2)
                prompt(path, id, b"Next prompt", b": Next prompt")

            assert request(path, PROMPT, 2, prompt=b"Delay cancellation").ok
            redirected = request(path, PROMPT, 2, prompt=b"Discard this redirect")
            assert redirected.ok and redirected.status == b"Redirecting..."
            stopped = request(path, CANCEL, 2)
            assert stopped.ok and stopped.status == b"Cancelling..."
            (work / "build/cancel-release").touch()
            until(lambda: not request(path, GET, 2).agents[1].busy, "redirect cancelled")
            assert b"Discard this redirect" not in request(path, GET, 2).transcript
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
    print("PASS: agent lifecycle, context, tools, resize, UI reload, cancellation, and steering")


if __name__ == "__main__":
    main()
