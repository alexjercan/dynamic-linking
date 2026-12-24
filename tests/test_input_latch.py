"""Deliver fast clicks and key taps that press and release between two frames, in their order and with Ctrl and Shift."""

from contextlib import contextmanager
import json
import os
import signal
import subprocess

from test_background_panel import FIXTURES
from test_chat import CREATE, GET, chat_window, package_flags, request, until
from test_workspace import CONFIGS, start

TAPS = 20
STALL_MS = 100
OLD = "old text"
SELECT_ALL = ("keydown", "ctrl", "key", "a", "keyup", "ctrl")
# Keys that all arrive in one slow frame, and the draft after them. The draft is OLD before, with the caret at its end.
ONE_FRAME = {
    "Ctrl+A, BackSpace": ((*SELECT_ALL, "key", "BackSpace"), ""),
    "Ctrl+A, x": ((*SELECT_ALL, "key", "x"), "x"),
    "BackSpace, x, Left, y": (("key", "BackSpace", "key", "x", "key", "Left", "key", "y"), "old texyx"),
    "Home, z, End, z": (("key", "Home", "key", "z", "key", "End", "key", "z"), "zold textz"),
    "Shift+Enter": (("keydown", "shift", "key", "Return", "keyup", "shift"), OLD + "\n"),
    "Enter, x": (("key", "Return", "key", "x"), "x"),  # The text after a sent message is the next draft.
    "Shift+Home, x": (("keydown", "shift", "key", "Home", "keyup", "shift", "key", "x"), "x"),
    "text with equal letters": (("type", "--delay", "0", "aabbcc"), OLD + "aabbcc"),
}


@contextmanager
def slow_frame(app):
    """All input in this block arrives in one frame."""
    app.send_signal(signal.SIGSTOP)
    try:
        yield
    finally:
        app.send_signal(signal.SIGCONT)


def test_queue(work):
    program = work / "build/test-chat-input"
    subprocess.run(["clang", "-std=c17", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
                    FIXTURES / "chat_input.c", "-o", program, *package_flags(work, "raylib", "glfw3")], check=True)
    subprocess.run([program], check=True, timeout=30)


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

    with start(work, display, "input-latch", state_home) as (app, _):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"], env=env, text=True, timeout=5,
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

        def reset():
            # Hold Ctrl for some frames, so that this step does not depend on the code under test.
            xdo("keydown", "ctrl", "sleep", "0.1", "key", "a", "sleep", "0.1", "keyup", "ctrl", "sleep", "0.1", "key", "BackSpace")
            wait(lambda c: c["draft"] == "", "empty draft")
            xdo("type", "--delay", "20", OLD)
            wait(lambda c: c["draft"] == OLD, "old draft")

        # A held key repeats.
        reset()
        xdo("keydown", "BackSpace")
        try:
            wait(lambda c: c["draft"] == "", "held BackSpace", timeout=5)
        finally:
            xdo("keyup", "BackSpace")

        failed = {}

        def check(name, expected, *keys, then=()):
            reset()
            with slow_frame(app):
                xdo(*keys)
            if then:
                xdo("sleep", "0.3", *then)
            try:
                wait(lambda c: c["draft"] == expected, name, timeout=3)
            except AssertionError:
                failed[name] = (composer()["draft"], expected)

        for name, (keys, expected) in ONE_FRAME.items():
            check(name, expected, *keys)
        check("Ctrl+A, later BackSpace", "", *SELECT_ALL, then=("key", "BackSpace"))
        # A Shift+click behind the text selects from the start of the line to its end.
        field = ("mousemove", "--window", window, str(state["field_x"]), str(state["send_y"]))
        check("Home, Shift+click, x", "x", "key", "Home", "keydown", "shift", *field, "click", "1", "keyup", "shift", "key", "x")
        # A click on Send does not overtake the text.
        reset()
        with slow_frame(app):
            xdo("type", "--delay", "0", "aabbcc")
            xdo("mousemove", "--window", window, str(state["send_x"]), str(state["send_y"]), "click", "1")
        try:
            until(lambda: (OLD + "aabbcc").encode() in request(build, GET, id).transcript, "sent text", timeout=5)
        except AssertionError:
            failed["text, click on Send"] = (composer()["draft"], request(build, GET, id).transcript)
        assert not failed, "Wrong input after one slow frame (draft, expected):\n" + "\n".join(
            f"{name}: {values}" for name, values in failed.items())
    return results


def main():
    with chat_window() as (work, display, state_home):
        test_queue(work)
        results = test_input_latch(work, display, state_home)
    print(f"PASS: {TAPS}/{TAPS} instant clicks and BackSpace taps at idle and with {STALL_MS} ms frames {results}, "
          "and the order and modifiers of input in one slow frame")


if __name__ == "__main__":
    main()
