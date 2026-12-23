"""Exercise the project editor, safe close, and catalog restoration under Xvfb."""

import json
import os
import subprocess
import sys
from unittest.mock import patch

from test_chat import ADD_FOLDER, CLOSE_FOLDER, CREATE, GET, LIST, PROMPT, chat_window, launches, prompt, request, until
from test_mcp import CREATE_AGENT, Mcp, PI, PI_HOLD
from test_workspace import CONFIGS, start, state_file


def test_project_editor(work, display, state_home):
    build = work / "build"
    extra = work.parent / "empty folder"
    extra.mkdir()
    project_file = extra / "keep.txt"
    project_file.write_text("Project contents")
    alias = work.parent / "folder alias"
    alias.symlink_to(extra, target_is_directory=True)
    marker = work.parent / "opened-folder"
    config = work.parent / "desktop-config"
    data = work.parent / "desktop-data"
    config.mkdir()
    (data / "applications").mkdir(parents=True)
    app_id = "test-clanker-file-manager.desktop"
    handler = work.parent / "desktop-handler.py"
    handler.write_text(
        f"from pathlib import Path\nimport json, os, sys\n"
        f"Path({str(marker)!r}).write_text(json.dumps([sys.argv[1], os.environ.get('TMPDIR')]))\n"
    )
    long_tmp = work.parent.joinpath(*["nested-dev-shell"] * 8)
    long_tmp.mkdir(parents=True)
    (data / "applications" / app_id).write_text(
        f"[Desktop Entry]\nType=Application\nName=Clanker Test File Manager\n"
        f"Exec={sys.executable} {handler} %f\nMimeType=inode/directory;\nTerminal=false\n"
    )
    (config / "mimeapps.list").write_text(f"[Default Applications]\ninode/directory={app_id};\n")
    catalog_path = state_home / "clanker" / "namespaces.json"

    def entries():
        return json.loads(catalog_path.read_text())["folders"]

    def list_agents():
        return request(build, LIST)

    with patch.dict(os.environ, XDG_CONFIG_HOME=str(config), XDG_DATA_HOME=str(data), TMPDIR=str(long_tmp)):
        with start(work, display, "project-editor", state_home):
            env = os.environ | {"DISPLAY": f":{display}"}
            window = subprocess.check_output(
                ["xdotool", "search", "--onlyvisible", "--name", "^Clanker$"], env=env, text=True, timeout=5,
            ).strip()

            def xdo(*args):
                subprocess.run(["xdotool", *args], env=env, check=True, timeout=5)

            def click(x, y):
                xdo("mousemove", "--window", window, str(x), str(y),
                    "mousedown", "1", "sleep", "0.1", "mouseup", "1", "sleep", "0.1")

            def key(name):
                xdo("keydown", name, "sleep", "0.1", "keyup", name, "sleep", "0.1")

            xdo("windowfocus", window)
            root = request(build, CREATE, name=b"Parent", namespace_id=1, **CONFIGS["pi"]).id
            assert root
            until(lambda: request(build, GET).status == b"Ready", "parent ready for clipboard test")
            assert request(build, ADD_FOLDER, prompt=os.fsencode(extra)).ok
            before = entries()

            click(929, 115)  # Dots open Edit Project directly.
            click(620, 425)  # Save Changes is disabled, so the editor stays open.
            click(480, 329)
            until(marker.exists, "default file manager invoked")
            assert json.loads(marker.read_text()) == [str(work), "/tmp"]
            assert entries() == before
            click(665, 269)  # Copy icon inside the path field.
            click(675, 180)  # Dismiss via the header X.
            click(180, 548)  # Focus the prompt before pasting, independent of the desktop launch.
            key("ctrl+v")
            key("Return")
            until(lambda: os.fsencode(f"pi turn 1: {work}") in request(build, GET).transcript,
                  "copied absolute folder path pasted in chat")
            assert entries() == before

            # Escape dismisses the editor. An outside click cannot toggle the project.
            click(929, 115)
            key("Escape")
            click(929, 115)
            click(715, 115)
            click(313, 425)  # Cancel.
            assert entries() == before
            assert list_agents().selected == root

            # An idle project also requires confirmation.
            click(929, 232)
            click(402, 425)
            assert not entries()[1].get("closed")
            click(670, 368)
            until(lambda: entries()[1].get("closed"), "confirmed idle project closure")
            assert project_file.read_text() == "Project contents"
            assert entries()[1]["expanded"] and list_agents().selected == root
            assert not request(build, GET, namespace_id=2).ok

            client = Mcp(build, 0, "pi")
            child = client.tool(CREATE_AGENT, PI | {"name": "Child"})["agent_id"]
            child_client = Mcp(build, 1, "pi")
            leaf = child_client.tool(CREATE_AGENT, PI | {"name": "Leaf"})["agent_id"]
            leaf_client = Mcp(build, 2, "pi")
            prompt(build, child, b"Save child session", b"pi turn 1: Save child session")
            prompt(build, leaf, b"Save leaf session", b"pi turn 1: Save leaf session")
            assert request(build, PROMPT, leaf, prompt=PI_HOLD.encode()).ok
            until(lambda: b"Partial answer" in request(build, GET, leaf).transcript, "nested agent is active")
            assert not request(build, CLOSE_FOLDER, namespace_id=1).ok

            click(929, 115)
            click(402, 425)
            click(266, 368)
            assert list_agents().count == 3 and list_agents().agent(leaf).busy
            assert not entries()[0].get("closed")
            assert leaf_client.agents(leaf)[leaf]["parent_id"] == child

            click(402, 425)  # Cancel returned to Edit Project.
            click(670, 368)
            until(lambda: entries()[0].get("closed"), "confirmed folder closure")
            empty = list_agents()
            assert empty.ok and not (empty.namespace_id or empty.selected or empty.count or empty.transcript)
            assert not request(build, GET, root, namespace_id=1).ok
            for stopped in (client, child_client, leaf_client):
                try:
                    stopped.agents(root)
                except ConnectionRefusedError:
                    pass
                else:
                    raise AssertionError("Closed folder still accepts MCP calls")
            saved = json.loads(state_file(state_home, work).read_text())
            assert [a["parentId"] for a in saved["agents"]] == [0, root, child]
            assert b"Partial answer" in saved["agents"][2]["transcript"].encode()
            assert all(isinstance(a["session"], str) for a in saved["agents"])

        before_launches = launches(build)
        with start(work, display, "closed-folders-restored", state_home):
            assert not list_agents().namespace_id and not list_agents().count
            assert all(entry["closed"] for entry in entries())
            assert launches(build) == before_launches
            assert request(build, ADD_FOLDER, prompt=os.fsencode(alias)).ok
            assert len(entries()) == 2 and not entries()[1]["closed"] and entries()[1]["path"] == str(extra)
            assert request(build, ADD_FOLDER, prompt=os.fsencode(work)).ok
            assert len(entries()) == 2 and not entries()[0]["closed"]
            assert not request(build, ADD_FOLDER, prompt=os.fsencode(work)).ok
            assert not list_agents().namespace_id
            assert request(build, CLOSE_FOLDER, namespace_id=1).ok  # Saved agents exist but are stopped.
            assert launches(build) == before_launches
            assert request(build, ADD_FOLDER, prompt=os.fsencode(work)).ok
            restored = request(build, GET, leaf, namespace_id=1)
            assert restored.ok and restored.count == 3 and restored.selected == leaf
            assert restored.agent(child).parent_id == root and restored.agent(leaf).parent_id == child
            assert b"Partial answer" in restored.transcript
            assert os.fsencode(work) in request(build, GET, root).transcript


def main():
    with chat_window() as (work, display, state_home):
        test_project_editor(work, display, state_home)
    print("PASS: project editor, file manager, clipboard, cancel and close, selected chat, and hierarchy restoration")


if __name__ == "__main__":
    main()
