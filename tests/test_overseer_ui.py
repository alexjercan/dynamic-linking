"""The pinned Clanker row: first-run setup, selection, edit without delete, and no drag."""

import os
from pathlib import Path
import subprocess

from test_chat import CREATE, GET, chat_window, request, until
from test_overseer import NAME, OVERSEER, overseer
from test_sidebar_reorder import DRAG_NONE, ROW_X, Sidebar
from test_workspace import CONFIGS, start

TEMPLATE = Path(__file__).parents[1] / "assets/prompts/clanker.md"
CLANKER_Y = 76  # Row center, between the Projects title and the first project.
DOTS_X = 929
DELETE_X, FOOTER_Y = 300, 545  # Where Edit Agent has its Delete button.


def screenshot(ui, name):
    folder = os.environ.get("CLANKER_OVERSEER_SCREENSHOTS")
    if folder:
        ui.xdo("sleep", "0.5")  # Let Xvfb present the frame.
        subprocess.run(["import", "-window", ui.window, os.path.join(folder, name)], env=ui.env, check=True, timeout=5)


def click(ui, x, y):
    ui.xdo("mousemove", "--window", ui.window, str(x), str(y), "mousedown", "1", "sleep", "0.1", "mouseup", "1")


def test_pinned_row(work, display, state_home):
    build = work / "build"
    with start(work, display, "overseer-ui", state_home):
        request(build, GET)  # The app has created its private state directories.
        (state_home / "clanker/overseer/cwd/build").mkdir()  # For the fake CLI records.
        project = request(build, CREATE, name=b"Project", **CONFIGS["pi"]).id
        ui = Sidebar(build, display)
        ui.wait(lambda c: c["agent"] == project and c["ns"] == 1, "project agent selected")
        screenshot(ui, "1-not-set-up.png")

        # First click: setup with a fixed name and the Orchestrator instructions. Escape creates nothing.
        click(ui, ROW_X, CLANKER_Y)
        editor = ui.wait(lambda c: c["editor"]["open"], "setup opens")["editor"]
        assert editor["ns"] == OVERSEER and not editor["id"] and editor["name"] == NAME.decode(), editor
        assert editor["initial_prompt"].strip() == TEMPLATE.read_text().strip()
        screenshot(ui, "2-setup.png")
        ui.xdo("type", "--delay", "40", "zz")
        assert ui.composer()["editor"]["name"] == NAME.decode()
        ui.key("Escape")
        ui.wait(lambda c: not c["editor"]["open"], "setup cancelled")
        assert request(build, GET, project, namespace_id=1).ok and not overseer(build, GET).count
        assert request(build, GET, project, namespace_id=1).ok

        click(ui, DOTS_X, CLANKER_Y)
        ui.wait(lambda c: c["editor"]["open"], "the dots also open setup")
        ui.key("Return")
        ui.wait(lambda c: not c["editor"]["open"] and c["ns"] == OVERSEER and c["agent"] == 1, "Clanker starts selected")
        until(lambda: overseer(build, GET).status == b"Ready", "Clanker ready")
        screenshot(ui, "3-chat.png")

        # The row is outside the project list, so a drag from it moves nothing.
        slots = ui.composer()["sidebar"]
        assert all(slot["ns"] == 1 and slot["y"] > CLANKER_Y for slot in slots), slots
        ui.press(CLANKER_Y)
        ui.move(CLANKER_Y, ui.agent_y(project, 1))
        assert ui.composer()["drag"]["phase"] == DRAG_NONE
        ui.release()
        assert request(build, GET, project, namespace_id=1).ok
        ui.wait(lambda c: c["ns"] == 1 and c["agent"] == project, "back to the project")
        click(ui, ROW_X, CLANKER_Y)
        ui.wait(lambda c: c["ns"] == OVERSEER and not c["editor"]["open"], "a click selects Clanker")
        ui.type_text("Hello")
        ui.wait(lambda c: c["draft"] == "Hello", "the composer works")

        # Edit has no Delete.
        click(ui, DOTS_X, CLANKER_Y)
        editor = ui.wait(lambda c: c["editor"]["open"], "edit opens")["editor"]
        assert editor["ns"] == OVERSEER and editor["id"] == 1, editor
        screenshot(ui, "4-edit.png")
        click(ui, DELETE_X, FOOTER_Y)
        ui.key("Return")  # Save. A delete confirmation would ignore Enter and stay open.
        ui.wait(lambda c: not c["editor"]["open"], "edit saved")
        assert overseer(build, GET).agent(1).name == NAME


def main():
    with chat_window() as (work, display, state_home):
        test_pinned_row(work, display, state_home)
    print("PASS: pinned Clanker row, setup with the Orchestrator template, selection, edit without delete, and no drag")


if __name__ == "__main__":
    main()
