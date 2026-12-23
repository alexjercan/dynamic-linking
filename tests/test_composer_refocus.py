"""Text typed after a click on the selected agent or the transcript goes to the composer."""

from test_chat import CREATE, GET, PROMPT, chat_window, request, until
from test_drafts import Ui
from test_workspace import CONFIGS, start

# Default 960px window: the sidebar rows start at y=115 with a 39px stride. Row 0 is the folder.
SIDEBAR_X = 720
FIRST_AGENT_Y = 115 + 39
TEXT = "typed after a click"


def click(ui, x, y):
    ui.xdo("mousemove", "--window", ui.window, str(x), str(y), "mousedown", "1", "sleep", "0.1", "mouseup", "1")


def type_after(ui, x, y, label):
    click(ui, x, y)
    ui.wait(lambda c: not c["focused"], f"composer unfocused by a click on {label}")
    ui.xdo("type", "--delay", "40", TEXT)
    ui.wait(lambda c: c["focused"] and c["draft"] == TEXT, f"every character after a click on {label}")
    ui.key("a", "ctrl")
    ui.key("BackSpace")
    ui.wait(lambda c: c["draft"] == "", f"draft cleared after {label}")


def test_composer_refocus(work, display, state_home):
    build = work / "build"
    with start(work, display, "composer-refocus", state_home):
        ui = Ui(build, display)
        agent = request(build, CREATE, name=b"Refocus", **CONFIGS["pi"]).id
        until(lambda: request(build, GET, agent).status == b"Ready", "agent ready")
        assert request(build, PROMPT, agent, prompt=b"Fill the transcript").ok
        until(lambda: b"pi turn 1" in request(build, GET, agent).transcript, "transcript text")
        state = ui.wait(lambda c: c["agent"] == agent and c["focused"], "composer focus")
        type_after(ui, SIDEBAR_X, FIRST_AGENT_Y, "the selected agent")
        text = ui.composer()["transcript_text"]
        assert text, "no transcript text row"
        type_after(ui, text["x"], text["y"], "transcript text")
        assert ui.composer()["agent"] == agent
    return state


def main():
    with chat_window() as (work, display, state_home):
        test_composer_refocus(work, display, state_home)
    print("PASS: after clicks on the selected agent and on transcript text, every typed character reaches the composer")


if __name__ == "__main__":
    main()
