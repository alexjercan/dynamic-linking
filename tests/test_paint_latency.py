"""A click shows its result on the frame that delivers it, and the repaint does not apply input twice."""

from test_chat import CREATE, GET, chat_window, request, until
from test_drafts import Ui
from test_workspace import CONFIGS, start

# Default 960px window: sidebar rows start at y=115 with a 39px stride. Row 0 is the folder.
SIDEBAR_X = 720
ROW_Y = (115 + 39, 115 + 2 * 39)


def test_paint_latency(work, display, state_home):
    build = work / "build"
    with start(work, display, "paint-latency", state_home):
        ui = Ui(build, display)
        first = request(build, CREATE, name=b"First", **CONFIGS["pi"]).id
        second = request(build, CREATE, name=b"Second", **CONFIGS["pi"]).id
        until(lambda: request(build, GET, second).status == b"Ready", "second agent ready")
        ui.show(second, "")
        ui.xdo("mousemove", "--window", ui.window, str(SIDEBAR_X), str(ROW_Y[0]),
               "mousedown", "1", "sleep", "0.1", "mouseup", "1")
        state = ui.wait(lambda c: c["agent"] == first, "click selects the first agent")
        paints = state["click_paints"]
        # The first paint handles the click; the repaint after the action shows the new agent.
        assert paints == [second, first], paints

        # Input is off during the repaint: one BackSpace removes one character.
        ui.wait(lambda c: c["focused"], "composer focus")
        ui.xdo("type", "--delay", "40", "abc")
        ui.wait(lambda c: c["draft"] == "abc", "typed text")
        ui.key("BackSpace")
        ui.wait(lambda c: c["draft"] == "ab", "one BackSpace removes one character")
    return paints


def main():
    with chat_window() as (work, display, state_home):
        paints = test_paint_latency(work, display, state_home)
    print(f"PASS: a sidebar click paints the new agent on the same frame {paints}; the repaint applies no input twice")


if __name__ == "__main__":
    main()
