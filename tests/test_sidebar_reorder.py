"""Hold-and-drag reorders projects and sibling agents, and the order survives a restart."""

import json
import os
import subprocess

from test_chat import ADD_FOLDER, CREATE, GET, LIST, MOVE_AGENT, chat_window, prepare_chat_workspace, request, until
from test_drafts import Ui
from test_mcp import CREATE_AGENT, Mcp, PI
from test_workspace import CONFIGS, start, state_file

ROW_X = 720  # Row body: away from the chevron, "+" and "..." controls.
DRAG_NONE, DRAG_ACTIVE = 0, 2


class Sidebar(Ui):
    def rows(self):
        return self.composer()["sidebar"]

    def agent_y(self, id, ns):
        return next(row["y"] for row in self.rows() if not row["folder"] and row["agent"] == id and row["ns"] == ns)

    def folder_y(self, ns):
        return next(row["y"] for row in self.rows() if row["folder"] and row["ns"] == ns)

    def press(self, y):
        self.xdo("mousemove", "--window", self.window, str(ROW_X), str(y), "mousedown", "1", "sleep", "0.1")

    def move(self, start, end, steps=6):
        for i in range(1, steps + 1):
            self.xdo("mousemove", "--window", self.window, str(ROW_X), str(start + (end - start) * i // steps),
                     "sleep", "0.04")

    def release(self):
        self.xdo("mouseup", "1", "sleep", "0.1")

    def drag(self, start, end, label):
        self.press(start)
        self.move(start, end)
        return self.wait(lambda c: c["drag"]["phase"] == DRAG_ACTIVE, label)


def root_order(build):
    reply = request(build, LIST)
    return [reply.agents[i].id for i in range(reply.count) if reply.agents[i].parent_id == 0]


def sidebar_agents(ui, ns):
    return [row["agent"] for row in ui.rows() if not row["folder"] and row["ns"] == ns]


def test_reorder(work, display, state_home):
    build = work / "build"
    extra = work.parent / "extra"
    prepare_chat_workspace(extra)
    with start(work, display, "reorder", state_home):
        first = request(build, CREATE, name=b"First", **CONFIGS["pi"]).id
        child = Mcp(build, 0, "pi").tool(CREATE_AGENT, PI | {"name": "Child"})["agent_id"]
        second = request(build, CREATE, name=b"Second", **CONFIGS["pi"]).id
        third = request(build, CREATE, name=b"Third", **CONFIGS["pi"]).id
        assert request(build, ADD_FOLDER, prompt=os.fsencode(extra)).ok
        other = request(build, CREATE, name=b"Other", namespace_id=2, **CONFIGS["pi"]).id
        assert request(build, GET, third, namespace_id=1).ok
        ui = Sidebar(build, display)
        ui.wait(lambda c: c["agent"] == third and len(c["sidebar"]) == 7, "both projects in the sidebar")
        screenshots = os.environ.get("CLANKER_REORDER_SCREENSHOTS")
        assert sidebar_agents(ui, 1) == [first, child, second, third]
        assert ui.composer()["order"] == [1, 2]

        # A press that moves less than the threshold is a normal click.
        y = ui.agent_y(second, 1)
        ui.press(y)
        ui.move(y, y + 3, steps=1)
        ui.release()
        ui.wait(lambda c: c["agent"] == second and c["drag"]["phase"] == DRAG_NONE, "short drag selects the agent")
        assert root_order(build) == [first, second, third]

        # Esc cancels a drag that has a valid target.
        state = ui.drag(ui.agent_y(third, 1), ui.agent_y(first, 1) - 10, "drag third above first")
        assert state["drag"]["valid"] and not state["drag"]["noop"] and state["drag"]["before"] == first, state["drag"]
        ui.key("Escape")
        ui.wait(lambda c: c["drag"]["phase"] == DRAG_NONE, "Esc cancels the drag")
        ui.release()
        assert root_order(build) == [first, second, third]
        assert ui.composer()["agent"] == second

        # Drop the first agent after the last sibling. Its subagent moves with it.
        state = ui.drag(ui.agent_y(first, 1), ui.agent_y(third, 1) + 12, "drag first below third")
        assert state["drag"]["valid"] and state["drag"]["before"] == 0, state["drag"]
        if screenshots:
            ui.xdo("sleep", "0.5")  # Let Xvfb present a frame of the drag.
            subprocess.run(["import", "-window", ui.window, os.path.join(screenshots, "sidebar-drag.png")],
                           env=ui.env, check=True, timeout=5)
        ui.release()
        until(lambda: root_order(build) == [second, third, first], "agent order changes")
        ui.wait(lambda c: sidebar_agents(ui, 1) == [second, third, first, child], "subagent follows its parent")
        assert ui.composer()["agent"] == second

        # Drop the extra project above the first one.
        state = ui.drag(ui.folder_y(2), ui.folder_y(1) - 10, "drag the extra project up")
        assert state["drag"]["valid"] and state["drag"]["before"] == 1, state["drag"]
        ui.release()
        ui.wait(lambda c: c["order"] == [2, 1] and c["sidebar"][0]["ns"] == 2, "project order changes")

        # An agent cannot leave its project. A release there changes nothing.
        state = ui.drag(ui.agent_y(second, 1), ui.agent_y(other, 2), "drag an agent into the other project")
        assert not state["drag"]["valid"], state["drag"]
        ui.release()
        ui.wait(lambda c: c["drag"]["phase"] == DRAG_NONE, "invalid drop ends the drag")
        assert root_order(build) == [second, third, first]
        assert not request(build, MOVE_AGENT, second, namespace_id=2).ok

    catalog = json.loads((state_home / "clanker" / "namespaces.json").read_text())["folders"]
    assert [folder["path"] for folder in catalog] == [str(extra), str(work)], catalog
    saved = [agent["id"] for agent in json.loads(state_file(state_home, work).read_text())["agents"]]
    assert saved.index(second) < saved.index(third) < saved.index(first), saved

    with start(work, display, "reorder-reopened", state_home):
        assert root_order(build) == [second, third, first]
        ui = Sidebar(build, display)
        # The catalog order sets the folder IDs at launch: the extra project is now 1.
        state = ui.wait(lambda c: len(c["sidebar"]) == 7, "sidebar after restart")
        assert state["order"] == [1, 2] and state["sidebar"][0]["folder"] and state["sidebar"][1]["agent"] == other
        assert sidebar_agents(ui, 2) == [second, third, first, child]


def main():
    with chat_window() as (work, display, state_home):
        test_reorder(work, display, state_home)
    print("PASS: sidebar drag reorders projects and sibling agents; short drags click, Esc and invalid drops cancel, "
          "and the order survives a restart")


if __name__ == "__main__":
    main()
