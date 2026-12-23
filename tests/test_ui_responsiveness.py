"""Input delivery and frame time under load: a streaming agent, a noisy background job, and fast input."""

import json
import os
import sys

from test_chat import CLI_LAUNCH_LOG, CREATE, GET, PROMPT, STOP_CLOSE_FOLDER, chat_window, launches, request, until
from test_drafts import COPILOT, Ui, prompts
from test_mcp import BACKGROUND_START, Mcp
from test_workspace import CONFIGS, start

STREAM_PROMPT = "Stream a long reply"  # fake_chat_backend.STREAM_PROMPT
NOISE = "import time\nfor i in range(12000):\n    print('noise', i, 'x' * 60, flush=True)\n    time.sleep(0.01)"
TAPS = 20
TEXT = "The quick brown fox jumps over"  # 30 characters
AFTER_AGENT_CLICK = "typed after agent click"
AFTER_TEXT_CLICK = "typed after text click"
# Default 960px window: sidebar rows start at y=115 with a 39px stride. Row 0 is the folder.
SIDEBAR_X = 720
FRAME_BUDGET_US = 16_700
SLOW_FRAME_US = 50_000


def row_y(row):
    return 115 + 39 * row


class Session(Ui):
    def frames(self):
        reply = self.build / "frames.json"
        reply.unlink(missing_ok=True)
        (self.build / "frames.probe").touch()
        until(reply.exists, "frames probe")
        return json.loads(reply.read_text())

    def click(self, x, y):
        # xdotool click has no hold time: press and release land between two frames.
        self.xdo("mousemove", "--window", self.window, str(x), str(y), "click", "1")

    def launch_index(self):
        return len(launches(self.build)) - 1 if (self.build / CLI_LAUNCH_LOG).exists() else -1


def test_ui_responsiveness(work, display, state_home):
    build = work / "build"
    hold, release = build / "copilot-open-hold", build / "copilot-open-release"
    with start(work, display, "ui-responsiveness", state_home):
        ui = Session(build, display)
        streaming = request(build, CREATE, name=b"Streaming", **CONFIGS["pi"]).id
        noisy = request(build, CREATE, name=b"Noisy", **CONFIGS["pi"]).id
        typing = request(build, CREATE, name=b"Typing", **CONFIGS["pi"]).id
        for agent in (streaming, noisy, typing):
            until(lambda: request(build, GET, agent).status == b"Ready", "agent ready")
        # Launch log lines follow agent creation: 0 streaming, 1 noisy, 2 typing.
        typing_index = 2
        assert request(build, PROMPT, streaming, prompt=STREAM_PROMPT.encode()).ok
        Mcp(build, 1, "pi").tool(
            BACKGROUND_START, {"argv": [sys.executable, "-c", NOISE], "timeout_seconds": 120})
        assert request(build, PROMPT, typing, prompt=b"Fill the transcript").ok
        until(lambda: b"pi turn 1" in request(build, GET, typing).transcript, "typing agent transcript")
        until(lambda: b"Streamed line 20" in request(build, GET, streaming).transcript, "stream running")
        ui.show(typing, "")
        ui.frames()  # Measure from here.

        # 20 instant clicks on the sidebar toggle: each one toggles once.
        state = ui.composer()
        clicks = state["left_clicks"]
        for i in range(TAPS):
            was_open = ui.composer()["sidebar_open"]
            ui.click(state["toggle_x"], state["toggle_y"])
            ui.wait(lambda c: c["sidebar_open"] != was_open, f"sidebar toggle click {i + 1}")
        state = ui.composer()
        assert state["left_clicks"] - clicks == TAPS and state["sidebar_open"], state

        # 30 typed characters, then 20 instant BackSpace taps.
        ui.click(state["field_x"], state["send_y"])
        ui.wait(lambda c: c["focused"], "composer focus")
        ui.xdo("type", "--delay", "20", TEXT)
        ui.wait(lambda c: c["draft"] == TEXT, "30 typed characters")
        ui.xdo("key", "--window", ui.window, "--repeat", str(TAPS), "--delay", "20", "BackSpace")
        kept = TEXT[:len(TEXT) - TAPS]
        ui.wait(lambda c: c["draft"] == kept, "20 BackSpace taps")

        # A click on the selected agent, then on transcript text: typing goes on in the composer.
        ui.click(SIDEBAR_X, row_y(3))
        ui.xdo("type", "--delay", "20", AFTER_AGENT_CLICK)
        draft = kept + AFTER_AGENT_CLICK
        ui.wait(lambda c: c["draft"] == draft, "every character after an agent click")
        text = ui.composer()["transcript_text"]
        ui.click(text["x"], text["y"])
        ui.xdo("type", "--delay", "20", AFTER_TEXT_CLICK)
        draft += AFTER_TEXT_CLICK
        ui.wait(lambda c: c["draft"] == draft, "every character after a transcript text click")

        # Return and Keypad Enter each send once in a ready chat.
        ui.key("Return")
        ui.wait(lambda c: c["draft"] == "", "Return sends")
        until(lambda: f"pi turn 2: {draft}".encode() in request(build, GET, typing).transcript, "Return reply")
        ui.type_text("Second prompt")
        ui.wait(lambda c: c["draft"] == "Second prompt", "second draft")
        ui.key("KP_Enter")
        until(lambda: b"pi turn 3: Second prompt" in request(build, GET, typing).transcript, "Keypad Enter sends")
        assert prompts(build, typing_index) == ["Fill the transcript", draft, "Second prompt"], prompts(build, typing_index)

        # Return and Keypad Enter each queue the first prompt once while Copilot starts.
        hold.touch()
        queued = {}
        for key in ("Return", "KP_Enter"):
            agent = request(build, CREATE, name=key.encode(), **COPILOT).id
            ui.write(agent, f"Queued with {key}")
            ui.key(key)
            ui.wait(lambda c: c["opening_queued"] and c["draft"] == "", f"{key} queues the first Copilot prompt")
            queued[ui.launch_index()] = f"Queued with {key}"
        # Each held session takes the release file, so release them one at a time.
        for count in range(1, len(queued) + 1):
            release.touch()
            until(lambda: sum(prompts(build, index) == [text] for index, text in queued.items()) == count,
                  f"{count} queued Copilot prompts sent")
        hold.unlink()

        # Close the folder while the stream and the noisy job run.
        assert b"Streamed line" in request(build, GET, streaming).transcript
        assert request(build, STOP_CLOSE_FOLDER, namespace_id=1).ok
        ui.composer()
        frames = ui.frames()
        assert frames["frames"] > 100, frames
        assert frames["p99_us"] <= FRAME_BUDGET_US and frames["over_50ms"] == 0, frames
    return frames


def main():
    with chat_window() as (work, display, state_home):
        frames = test_ui_responsiveness(work, display, state_home)
    print(f"PASS: under a streaming agent and a noisy job, every click, tap, character and Enter took effect once; "
          f"{frames['frames']} frames, p99 {frames['p99_us'] / 1000:.2f} ms, max {frames['max_us'] / 1000:.2f} ms, "
          f"{frames['over_50ms']} over 50 ms")


if __name__ == "__main__":
    main()
