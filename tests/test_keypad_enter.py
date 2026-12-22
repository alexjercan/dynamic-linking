"""Keypad Enter sends like Return: in a ready chat and while Copilot starts."""

from test_chat import CREATE, GET, chat_window, launches, request, until
from test_drafts import COPILOT, Ui, prompts
from test_workspace import CONFIGS, start

READY_TEXT = "Sent with keypad"
OPENING_TEXT = "Queued with keypad"


def test_keypad_enter(work, display, state_home):
    build = work / "build"
    hold, release = build / "copilot-open-hold", build / "copilot-open-release"
    with start(work, display, "keypad-enter", state_home):
        ui = Ui(build, display)
        ready = request(build, CREATE, name=b"Ready", **CONFIGS["pi"]).id
        until(lambda: request(build, GET, ready).status == b"Ready", "Pi ready")
        ui.write(ready, READY_TEXT)
        ui.key("KP_Enter")
        until(lambda: f"pi turn 1: {READY_TEXT}".encode() in request(build, GET, ready).transcript,
              "Keypad Enter sends in a ready chat")
        ui.wait(lambda c: c["draft"] == "", "draft cleared after Keypad Enter")

        # The Copilot session stays open-pending until the release file exists.
        hold.touch()
        pending = request(build, CREATE, name=b"Pending", **COPILOT).id
        ui.write(pending, OPENING_TEXT)
        ui.key("KP_Enter")
        ui.wait(lambda c: c["opening_queued"] and c["draft"] == "", "Keypad Enter queues the first Copilot prompt")
        index = len(launches(build)) - 1
        release.touch()
        until(lambda: prompts(build, index) == [OPENING_TEXT], "queued prompt sent once")
        hold.unlink()


def main():
    with chat_window() as (work, display, state_home):
        test_keypad_enter(work, display, state_home)
    print("PASS: Keypad Enter sends in a ready chat and queues the first Copilot prompt while it starts")


if __name__ == "__main__":
    main()
