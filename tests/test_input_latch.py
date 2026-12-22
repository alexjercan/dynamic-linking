"""Deliver fast clicks and key taps that press and release between two frames."""

import json
import os
import subprocess

from test_chat import CREATE, chat_window, request, until
from test_workspace import CONFIGS, start

TAPS = 20
STALL_MS = 100


def test_input_latch(work, display, state_home):
    build = work / "build"
    env = os.environ | {"DISPLAY": f":{display}"}

    def composer():
        reply = build / "composer.json"
        reply.unlink(missing_ok=True)
        (build / "composer.probe").touch()
        until(reply.exists, "composer probe", timeout=20)
        return json.loads(reply.read_text())

    def wait(test, label, timeout=20):
        try:
            return until(lambda: (state if test(state := composer()) else None), label, timeout=timeout)
        except AssertionError as error:
            error.add_note(repr(composer()))
            raise

    with start(work, display, "input-latch", state_home):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Clanker$"], env=env, text=True, timeout=5,
        ).strip()

        def xdo(*args):
            subprocess.run(["xdotool", *args], env=env, check=True, timeout=30)

        xdo("windowfocus", window)
        id = request(build, CREATE, name=b"Input", **CONFIGS["pi"]).id
        state = wait(lambda c: c["agent"] == id and c["focused"], "composer focus")
        results = {}
        for stall in (0, STALL_MS):
            (build / "frame-stall-ms").write_text(str(stall))
            # Characters arrive through raylib's character queue, which keeps every one.
            xdo("type", "--delay", "20", "x" * TAPS)
            wait(lambda c: c["draft"] == "x" * TAPS, f"typed text with {stall} ms frames")
            # xdotool key presses and releases with no delay, inside one frame gap.
            xdo("key", "--window", window, "--repeat", str(TAPS), "--delay", "20", "BackSpace")
            wait(lambda c: c["draft"] == "", f"{TAPS} BackSpace taps with {stall} ms frames")
            before = composer()["left_clicks"]
            # Click an inert part of the transcript; xdotool click has no hold time.
            xdo("mousemove", "--window", window, "300", "200")
            xdo("click", "--repeat", str(TAPS), "--delay", "20", "1")
            done = wait(lambda c: c["left_clicks"] - before >= TAPS, f"{TAPS} clicks with {stall} ms frames")
            results[stall] = done["left_clicks"] - before
            assert results[stall] == TAPS, results
            # Return focus to the composer for the next round. Read its position now:
            # a startup status row can move the composer after the agent is created.
            state = composer()
            xdo("mousemove", "--window", window, str(state["field_x"]), str(state["send_y"]))
            xdo("click", "1")
            wait(lambda c: c["focused"], "composer focus again")
        (build / "frame-stall-ms").unlink()
    return results


def main():
    with chat_window() as (work, display, state_home):
        results = test_input_latch(work, display, state_home)
    print(f"PASS: {TAPS}/{TAPS} instant clicks and BackSpace taps at idle and with {STALL_MS} ms frames {results}")


if __name__ == "__main__":
    main()
