"""Ctrl+R stops a dictation in Clanker and keeps the draft. Enter stops it and sends the prompt."""

import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event

from test_chat import CREATE, GET, chat_window, request, until
from test_drafts import Ui
from test_office_monitor import speech
from test_voice import PCM, PCM_PATH, TAIL, fake_recorder
from test_workspace import CONFIGS, start

SENDING, FINISHING = "Finishing dictation, then sending...", "Finishing dictation..."
released = Event()


def late():
    assert released.wait(timeout=20)
    return "later"


# Two replies for each recording: one for the first three seconds, one for the rest.
REPLIES = ("hello", "world", "send", "this", "", " ", "/btw is it", "done", "not", late, "keep", "me")


def test_enter(work, display, state_home):
    build = work / "build"
    fake_recorder(work / "fake-bin")
    settings = state_home / "clanker/voice.json"
    settings.parent.mkdir(parents=True, mode=0o700)
    with speech(*REPLIES) as service:
        settings.write_text(json.dumps(service))
        settings.chmod(0o600)
        with start(work, display, "voice-send", state_home):
            ui = Ui(build, display)
            first, second = (request(build, CREATE, name=name, **CONFIGS["pi"]).id for name in (b"First", b"Second"))
            for id in (second, first):
                until(lambda: request(build, GET, id).status == b"Ready", "agent ready")

            def record(draft):
                ui.wait(lambda c: c["agent"] == first and c["focused"], "composer focus")
                ui.key("r", "ctrl")
                ui.wait(lambda c: c["status"].startswith("Recording voice") and c["draft"] == draft, f"dictated {draft!r}")

            def transcript():
                return request(build, GET, first).transcript

            # Ctrl+R stops without sending.
            record("hello")
            ui.key("r", "ctrl")
            ui.wait(lambda c: c["draft"] == "hello world" and not c["status"], "text after Ctrl+R")
            ui.xdo("sleep", "0.3")
            assert ui.composer()["draft"] == "hello world" and b"You: " not in transcript()

            # Enter stops, and sends only after the last text.
            record("hello world send")
            ui.key("Return")
            until(lambda: b"pi turn 1: hello world send this" in transcript(), "dictated prompt")
            ui.wait(lambda c: c["draft"] == "" and not c["status"], "empty draft")

            # Without speech, the typed text stays.
            ui.type_text("Typed")
            record("Typed")
            ui.key("Return")
            ui.wait(lambda c: c["draft"] == "Typed" and not c["status"], "recording without speech")
            ui.xdo("sleep", "0.3")
            assert ui.composer()["draft"] == "Typed" and transcript().count(b"You: ") == 1
            for _ in range(5):
                ui.key("BackSpace")

            # A command works as it does from the keyboard.
            record("/btw is it")
            ui.key("Return")
            ui.wait(lambda c: c["draft"] == "" and not c["status"], "side question")
            until(lambda: b"is it done" in transcript(), "side question in the chat")
            assert transcript().count(b"You: ") == 1

            # Escape before the last text keeps the prompt.
            record("not")
            ui.key("Return")
            ui.wait(lambda c: c["status"] == SENDING, "waiting to send")
            ui.key("Escape")
            ui.wait(lambda c: c["status"] == FINISHING, "nothing to send")
            released.set()
            ui.wait(lambda c: c["draft"] == "not later" and not c["status"], "kept prompt")
            ui.xdo("sleep", "0.3")
            assert ui.composer()["draft"] == "not later" and transcript().count(b"You: ") == 1
            for _ in range(9):
                ui.key("BackSpace")

            # Another agent stops the recording and sends nothing.
            record("keep")
            request(build, GET, second)
            ui.wait(lambda c: c["agent"] == second and c["draft"] == "", "second agent")
            ui.xdo("sleep", "0.3")
            assert b"You: " not in request(build, GET, second).transcript
            ui.show(first, "keep")


def main():
    with TemporaryDirectory(prefix="clanker-voice-send-") as folder, chat_window() as (work, display, state_home):
        clip = Path(folder) / "clip.pcm"
        clip.write_bytes(PCM + TAIL)
        os.environ[PCM_PATH] = str(clip)
        test_enter(work, display, state_home)
    print("PASS: Ctrl+R keeps the dictated prompt, and Enter sends it after the last text")


if __name__ == "__main__":
    main()
