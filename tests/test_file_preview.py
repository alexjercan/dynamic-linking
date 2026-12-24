"""Drag the scrollbar of a text preview in the chat and in the enlarged view."""

import os
import subprocess

from test_chat import CREATE, GET, chat_window, request, until
from test_mcp import PREVIEW_FILE, Mcp
from test_sidebar_reorder import Sidebar
from test_workspace import CONFIGS, start

WHEEL_UP = "4"
ROWS = 400


def screenshot(ui, name):
    folder = os.environ.get("CLANKER_PREVIEW_SCREENSHOTS")
    if folder:
        ui.xdo("sleep", "0.5")  # Let Xvfb present the frame.
        subprocess.run(["import", "-window", ui.window, os.path.join(folder, name)], env=ui.env, check=True, timeout=5)


def move(ui, x, y):
    ui.xdo("mousemove", "--window", ui.window, str(x), str(y), "sleep", "0.1")


def drag(ui, name, bar, top, bottom, offset):
    """offset reads the first visible row from the probe."""
    def wait(check, label):
        return offset(ui.wait(lambda state: check(offset(state)), f"{name}: {label}"))

    middle = (top + bottom) // 2
    move(ui, bar, top + 5)
    ui.xdo("mousedown", "1", "sleep", "0.1")
    assert offset(ui.composer()) == 0, "a press on the thumb does not move it"
    move(ui, bar, middle)
    half = wait(lambda row: ROWS / 4 < row < ROWS * 3 / 4, "half of the text")
    screenshot(ui, f"{name}.png")
    move(ui, bar - 200, middle + 1)  # The pointer can leave the bar.
    wait(lambda row: row >= half, "drag outside the bar")
    move(ui, 5, 635)
    last = wait(lambda row: row > ROWS * 3 / 4, "end of the text")
    move(ui, 5, 2)
    wait(lambda row: row == 0, "start of the text")
    ui.xdo("mouseup", "1", "sleep", "0.1")
    move(ui, bar, middle)
    assert offset(ui.composer()) == 0, "no drag after the release"
    move(ui, bar, bottom - 3)
    ui.xdo("mousedown", "1", "sleep", "0.1", "mouseup", "1")
    wait(lambda row: row == last, "a click on the track jumps there")
    move(ui, bar - 200, middle)
    ui.xdo("click", WHEEL_UP)
    wait(lambda row: 0 < row < last, "wheel")


def test_preview(work, display, state_home, kind, line):
    build = work / "build"
    path = work / f"long.{kind}"
    path.write_text(line * ROWS)
    with start(work, display, f"preview-{kind}", state_home):
        id = request(build, CREATE, name=b"Agent", **CONFIGS["pi"]).id
        until(lambda: request(build, GET, id).status == b"Ready", "agent ready")
        Mcp(build, 0, "pi").tool(PREVIEW_FILE, {"path": str(path)})
        ui = Sidebar(build, display)
        box = ui.wait(lambda state: state["files"]["boxes"], "text preview")["files"]["boxes"][0]
        transcript = ui.composer()["transcript_offset"]
        drag(ui, f"inline-{kind}", box["bar_x"], box["top"], box["bottom"], lambda state: state["files"]["offsets"][0])
        assert ui.composer()["transcript_offset"] == transcript, "the chat does not scroll"

        # The first action from the right enlarges the preview.
        move(ui, box["bar_x"] - 13, box["top"] - 12)
        ui.xdo("mousedown", "1", "sleep", "0.1", "mouseup", "1")
        ui.wait(lambda state: state["files"]["enlarged"], "enlarged preview")
        ui.xdo("sleep", "0.3")
        # The view fills the window: a margin of 18 px, a header on top, and the host bar below.
        drag(ui, f"enlarged-{kind}", 960 - 18 - 9, 60, 585, lambda state: state["files"]["enlarged_offset"])
        ui.key("Escape")
        ui.wait(lambda state: not state["files"]["enlarged"], "closed preview")


def main():
    for kind, line in (("md", "- A list item\n"), ("txt", "A plain line\n")):
        with chat_window() as (work, display, state_home):
            test_preview(work, display, state_home, kind, line)
    print("PASS: the scrollbars of inline and enlarged Markdown and text previews follow the pointer")


if __name__ == "__main__":
    main()
