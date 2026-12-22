"""Queue the first Copilot prompt with Send or Enter while the ACP session opens."""

import json
import os
import subprocess

from test_chat import CREATE, GET, chat_window, launches, request, until
from test_workspace import start

COPILOT = dict(provider=b"copilot", model=b"auto", thinking=b"default")
WAITING = "Waiting for GitHub Copilot"
EXITED = "CLI exited; check the terminal"
QUEUED = b"\x1eQueued: "


def test_opening_prompt(work, display, state_home):
    build = work / "build"
    hold, release, fail = (build / name for name in ("copilot-open-hold", "copilot-open-release", "copilot-open-fail"))
    env = os.environ | {"DISPLAY": f":{display}"}

    def composer():
        reply = build / "composer.json"
        reply.unlink(missing_ok=True)
        (build / "composer.probe").touch()
        until(reply.exists, "composer probe")
        return json.loads(reply.read_text())

    def wait_composer(test, label):
        try:
            return until(lambda: (state if test(state := composer()) else None), label)
        except AssertionError as error:
            error.add_note(repr(composer()))
            raise

    def prompts(index):
        path = build / f"mcp-input-{launches(build)[index].split()[1]}.jsonl"
        if not path.exists():
            return []
        return [value for event, value in map(json.loads, path.read_text().splitlines()) if event == "prompt"]

    with start(work, display, "opening-prompt", state_home):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Clanker$"], env=env, text=True, timeout=5,
        ).strip()

        def xdo(*args):
            subprocess.run(["xdotool", *args], env=env, check=True, timeout=5)

        def click(x, y):
            xdo("mousemove", "--window", window, str(x), str(y), "mousedown", "1",
                "sleep", "0.09", "mouseup", "1", "sleep", "0.10")

        def key(name):
            xdo("keydown", name, "sleep", "0.08", "keyup", name, "sleep", "0.10")

        def clear_draft():
            xdo("keydown", "ctrl", "keydown", "a", "sleep", "0.10", "keyup", "a", "keyup", "ctrl", "sleep", "0.10")
            key("BackSpace")
            wait_composer(lambda c: not c["draft"], "cleared draft")

        def type_text(text):
            xdo("type", "--delay", "45", text)

        def starting_agent(name, launch):
            hold.touch()
            id = request(build, CREATE, name=name, **COPILOT).id
            until(lambda: (build / "chat-cli-launches").exists() and len(launches(build)) > launch, f"{name} launch")
            state = wait_composer(lambda c: c["agent"] == id and c["focused"] and not c["draft"], f"{name} selected")
            assert request(build, GET, id).status == b"Starting CLI"
            return id, state

        def queue_first(id, text, submit):
            type_text(text)
            wait_composer(lambda c: c["draft"] == text, f"typed {text}")
            submit()
            state = wait_composer(lambda c: c["opening_queued"], f"{text} queued")
            assert state["status"] == WAITING and not state["draft"]
            assert QUEUED + text.encode() in request(build, GET, id).transcript
            # A second Send or Enter keeps newer text in the composer.
            type_text("Newer")
            wait_composer(lambda c: c["draft"] == "Newer", "newer draft")
            submit()
            state = composer()
            assert state["opening_queued"] and state["draft"] == "Newer" and state["status"] == WAITING

        xdo("windowfocus", window)
        xdo("mousemove", "--window", window, "640", "400")

        # Enter queues the first prompt; the provider receives it exactly once after the session opens.
        enter, state = starting_agent(b"Enter", 0)
        queue_first(enter, "First by Enter", lambda: key("Return"))
        hold.unlink()
        release.touch()
        until(lambda: b"copilot turn 1: First by Enter" in request(build, GET, enter).transcript, "Enter turn")
        wait_composer(lambda c: not c["opening_queued"] and c["draft"] == "Newer", "Enter prompt submitted")
        assert prompts(0) == ["First by Enter"]
        clear_draft()

        # Send queues the first prompt the same way.
        send, state = starting_agent(b"Send", 1)
        queue_first(send, "First by Send", lambda: click(state["send_x"], state["send_y"]))
        hold.unlink()
        release.touch()
        until(lambda: b"copilot turn 1: First by Send" in request(build, GET, send).transcript, "Send turn")
        assert prompts(1) == ["First by Send"]
        click(state["field_x"], state["send_y"])
        clear_draft()

        # A startup failure shows the error and restores the prompt before newer draft text.
        failed, state = starting_agent(b"Failure", 2)
        queue_first(failed, "Retry me", lambda: key("Return"))
        fail.touch()
        hold.unlink()
        release.touch()
        state = wait_composer(lambda c: c["status"] == EXITED and not c["opening_queued"], "startup failure")
        assert state["draft"] == "Retry me\n\nNewer"
        assert QUEUED not in request(build, GET, failed).transcript and not fail.exists()
        key("Return")
        until(lambda: b"copilot turn 1: Retry me\n\nNewer" in request(build, GET, failed).transcript, "retried turn")
        wait_composer(lambda c: not c["draft"] and not c["opening_queued"], "retry submitted")
        assert prompts(2) == [] and prompts(3) == ["Retry me\n\nNewer"]


def main():
    with chat_window() as (work, display, state_home):
        test_opening_prompt(work, display, state_home)
    print("PASS: first Copilot prompt queues with Send and Enter, submits once, and returns after startup failure")


if __name__ == "__main__":
    main()
