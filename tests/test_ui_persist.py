"""State files are written by the background writer, never on the UI thread."""

from test_chat import CREATE, GET, chat_window, request, until
from test_drafts import Ui, draft_file
from test_mcp import Mcp, TODO_CREATE, TODO_UPDATE
from test_workspace import CONFIGS, start, state_file

FIRST = "First draft\nwith two lines"
SECOND = "Second draft"


def test_ui_persist(work, display, state_home):
    build = work / "build"
    with start(work, display, "ui-persist", state_home):
        ui = Ui(build, display)
        first = request(build, CREATE, name=b"First", **CONFIGS["pi"]).id
        second = request(build, CREATE, name=b"Second", **CONFIGS["pi"]).id
        until(lambda: request(build, GET, second).status == b"Ready", "second agent ready")
        client = Mcp(build, 0, "pi")
        start_state = ui.composer()
        # Typing with autosave, switching agents, sending, and to-do edits.
        ui.write(first, FIRST)
        until(lambda: draft_file(state_home, work, first).exists(), "first draft saved")
        ui.write(second, SECOND)
        ui.show(first, FIRST)
        ui.show(second, SECOND)
        ui.key("Return")
        until(lambda: b"pi turn 1: Second draft" in request(build, GET, second).transcript, "second prompt sent")
        until(lambda: not draft_file(state_home, work, second).exists(), "sent draft removed")
        todo = client.tool(TODO_CREATE, {"title": "Persist off the UI thread"})["id"]
        client.tool(TODO_UPDATE, {"id": todo, "status": "in_progress"})
        state = state_file(state_home, work)
        until(lambda: state.is_file() and '"Persist off the UI thread"' in state.read_text(), "to-do saved")
        end_state = ui.composer()
        writes = end_state["persist_calls"] - start_state["persist_calls"]
        on_ui = end_state["ui_persist_calls"] - start_state["ui_persist_calls"]
        assert writes >= 4 and on_ui == 0, (writes, on_ui)
    with start(work, display, "ui-persist-restart", state_home):
        ui = Ui(build, display)
        ui.show(first, FIRST)
        ui.show(second, "")
        assert '"in_progress"' in state_file(state_home, work).read_text()
    return writes, on_ui


def main():
    with chat_window() as (work, display, state_home):
        writes, on_ui = test_ui_persist(work, display, state_home)
    print(f"PASS: {writes} state writes during typing, switching, sending and to-do edits; {on_ui} on the UI thread")


if __name__ == "__main__":
    main()
