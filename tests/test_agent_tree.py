"""Exercise the sidebar tree, MCP workers, and saved hierarchy with offline CLIs."""

import json
import os
import subprocess

from test_chat import (
    ADD_FOLDER, CANCEL, CREATE, DELETE, GET, LIST, PROMPT, TOGGLE_FOLDER, TOGGLE_TREE,
    chat_window, launches, prepare_chat_workspace, request, until,
)
from test_mcp import CREATE_AGENT, DELETE_AGENT, Mcp, PI, PI_HOLD
from test_reload import wait_for
from test_workspace import CONFIGS, start, state_file


def test_tree(work, display, state_home):
    build = work / "build"
    extra = work.parent / "extra"
    prepare_chat_workspace(extra)
    env = os.environ | {"DISPLAY": f":{display}"}

    def list_agents():
        return request(build, LIST)

    def create(name, namespace=1):
        reply = request(build, CREATE, name=name, namespace_id=namespace, **CONFIGS["pi"])
        assert reply.ok and reply.namespace_id == namespace and reply.agent(reply.id).parent_id == 0
        # Its launch is then in the log before the launch of the next agent.
        until(lambda: request(build, GET, reply.id, namespace_id=namespace).status == b"Ready", "agent ready")
        return reply.id

    def spawn(caller, name):
        return caller.tool(CREATE_AGENT, PI | {"name": name})["agent_id"]

    with start(work, display, "tree", state_home):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"], env=env, text=True, timeout=5,
        ).strip()

        def xdo(*args):
            subprocess.run(["xdotool", *args], env=env, check=True, timeout=5)

        def click(x, row):
            # Default 960px window: 360px sidebar, first row center y=115, 39px stride.
            xdo("mousemove", "--window", window, str(x), str(115 + row * 39),
                "mousedown", "1", "sleep", "0.1", "mouseup", "1")

        xdo("windowfocus", window)
        root = create(b"Parent")
        root_client = Mcp(build, 0, "pi")
        child = spawn(root_client, "Child")
        child_client = Mcp(build, 1, "pi")
        other = create(b"Unrelated")
        grandchild = spawn(child_client, "Grandchild")
        grandchild_client = Mcp(build, 3, "pi")
        sibling = spawn(root_client, "Sibling")
        sibling_client = Mcp(build, 4, "pi")
        assert child_client.agents(child)[child]["parent_id"] == root
        assert grandchild_client.agents(grandchild)[grandchild]["parent_id"] == child
        assert sibling_client.agents(sibling)[sibling]["parent_id"] == root
        root_client.tool(CREATE_AGENT, PI | {"name": "Invalid", "parent_id": other}, error=True)

        # Visual order groups siblings despite interleaved creation. The third
        # descendant remains a separate conversation, not part of its parent's chat.
        click(720, 3)
        until(lambda: list_agents().selected == grandchild, "select nested worker row")
        assert request(build, PROMPT, grandchild, prompt=PI_HOLD.encode()).ok
        until(lambda: list_agents().agent(grandchild).busy, "grandchild active")
        click(652, 2)
        folded_child = until(lambda: (reply if (reply := list_agents()).agent(child).collapsed else None),
                             "child chevron collapses")
        assert folded_child.selected == grandchild and folded_child.agent(grandchild).busy
        click(720, 3)
        until(lambda: list_agents().selected == sibling, "grandchild hidden, sibling moves up")
        click(720, 1)
        selected = until(lambda: (reply if (reply := list_agents()).selected == root else None), "select parent row")
        assert not selected.agent(root).collapsed and selected.agent(child).collapsed
        click(639, 1)
        collapsed = until(lambda: (reply if (reply := list_agents()).agent(root).collapsed else None),
                          "parent chevron collapses")
        assert collapsed.selected == root and collapsed.agent(child).collapsed
        click(720, 1)
        assert list_agents().agent(root).collapsed
        click(720, 2)
        until(lambda: list_agents().selected == other, "all descendants hidden")
        click(634, 1)
        expanded = until(lambda: (reply if not (reply := list_agents()).agent(root).collapsed else None),
                         "parent chevron expands")
        assert expanded.selected == other and expanded.agent(child).collapsed

        # Editing through the child's menu must neither toggle it nor select it.
        click(929, 2)
        xdo("keydown", "ctrl+a", "sleep", "0.1", "keyup", "ctrl+a",
            "type", "--delay", "60", "Renamed child")
        xdo("keydown", "Return", "sleep", "0.1", "keyup", "Return")
        edited = until(lambda: (reply if (reply := list_agents()).agent(child).name == b"Renamed child" else None),
                       "edit worker from sidebar menu")
        assert edited.selected == other and edited.agent(child).collapsed

        assert request(build, ADD_FOLDER, prompt=os.fsencode(extra)).ok
        extra_root = create(b"Extra root", 2)
        extra_client = Mcp(extra / "build", 0, "pi")
        extra_child = spawn(extra_client, "Extra child")
        assert extra_client.agents(extra_root)[extra_child]["parent_id"] == extra_root
        assert set(extra_client.agents(extra_root)) == {extra_root, extra_child}
        assert set(root_client.agents(root)) == {root, child, other, grandchild, sibling}
        assert request(build, GET, other, namespace_id=1).ok
        toggled = request(build, TOGGLE_TREE, extra_root, namespace_id=2)
        assert toggled.ok and toggled.namespace_id == 1 and toggled.selected == other
        assert not request(build, TOGGLE_TREE, 32, namespace_id=2).ok
        assert request(build, TOGGLE_FOLDER, namespace_id=1).ok

    path = state_file(state_home, work)
    saved = json.loads(path.read_text())
    state = {agent["id"]: agent for agent in saved["agents"]}
    assert state[child]["collapsed"] is True and state[grandchild]["parentId"] == child
    assert state[root]["collapsed"] is False and state[other]["parentId"] == 0
    extra_state = json.loads(state_file(state_home, extra).read_text())["agents"]
    assert extra_state[0]["collapsed"] is True and extra_state[1]["parentId"] == extra_root

    with start(work, display, "tree-reopened", state_home):
        restored = list_agents()
        assert restored.selected == other and restored.agent(child).collapsed
        assert restored.agent(grandchild).parent_id == child
        assert request(build, TOGGLE_FOLDER, namespace_id=1).agent(child).collapsed
        Mcp(build, 5, "pi").agents(other)
        grandchild_launch = len(launches(build))
        assert request(build, GET, grandchild).ok
        resumed = Mcp(build, grandchild_launch, "pi")
        assert resumed.agents(grandchild)[grandchild]["parent_id"] == child
        assert request(build, PROMPT, grandchild, prompt=PI_HOLD.encode()).ok
        until(lambda: list_agents().agent(grandchild).busy, "resumed descendant active")
        rejected = request(build, DELETE, root)
        assert not rejected.ok and rejected.agent(grandchild).busy
        assert set(resumed.agents(grandchild)) == {root, child, other, grandchild, sibling}
        assert request(build, CANCEL, grandchild).ok
        until(lambda: not list_agents().agent(grandchild).busy, "descendant stopped")
        deleted = request(build, DELETE, root)
        assert deleted.ok and deleted.selected == other and deleted.count == 1
        resumed.revoked()
        assert request(build, GET, extra_root, namespace_id=2).count == 2
        extra_resumed = Mcp(extra / "build", 2, "pi")
        assert extra_resumed.tool(DELETE_AGENT, {"agent_id": extra_root})["state"] == "deleted"
        assert list_agents().count == 0
        extra_resumed.revoked()

    # Parent lookups do not depend on the order of the saved records.
    saved["agents"] = [state[id] for id in (grandchild, sibling, child, other, root)]
    valid_tree = json.dumps(saved)
    path.write_text(valid_tree)
    with start(work, display, "tree-unordered", state_home):
        restored = request(build, GET, other, namespace_id=1)
        assert restored.count == 5 and restored.agent(child).parent_id == root
        assert restored.agent(grandchild).parent_id == child

    missing_parent = json.loads(valid_tree)
    missing_parent["agents"].pop()
    saved_invalid = json.dumps(missing_parent)
    path.write_text(saved_invalid)
    with start(work, display, "tree-missing-parent", state_home) as (app, log):
        wait_for(app, log, "Could not decode workspace state")
    assert path.read_text() == saved_invalid

    for key in ("compactThreshold", "autoClaimTodos", "parentId", "collapsed"):
        invalid_tree = json.loads(valid_tree)
        del invalid_tree["agents"][0][key]
        saved_invalid = json.dumps(invalid_tree)
        path.write_text(saved_invalid)
        with start(work, display, f"missing-{key}", state_home) as (app, log):
            wait_for(app, log, "Could not decode workspace state")
        assert path.read_text() == saved_invalid

    # Only strictly older parent IDs are valid. A self-edge or forward edge
    # cannot enter the in-memory tree, even when entries are out of ID order.
    for invalid in (child, grandchild):
        state[child]["parentId"] = invalid
        path.write_text(json.dumps(saved))
        with start(work, display, f"invalid-tree-{invalid}", state_home) as (app, log):
            wait_for(app, log, "Could not decode workspace state")


def main():
    with chat_window() as (work, display, state_home):
        test_tree(work, display, state_home)
    print("PASS: sidebar agent trees, namespace scope, persistence, parent validation, and subtree deletion")


if __name__ == "__main__":
    main()
