"""Exercise the initial instructions editor, presets and provider submissions."""

import json
import os
from pathlib import Path
import subprocess
import sys

from test_chat import (
    COMPACT, COMPACTION_DONE, COMPACTION_FAILED, CREATE, GET, LIST, PROMPT, chat_window, completed, launches,
    request, session_open, until, wait_for_compaction,
)
from test_mcp import BACKGROUND_START, CREATE_AGENT, EDIT_AGENT, Mcp, PI, TODO_CREATE, TODO_GET, peer_prompt, queue
from test_workspace import CONFIGS, start, state_file

PLANNER = "Investigate and plan only. Never implement.\nCreate Clanker MCP to-dos only on request."
WORKER = "Implement the assigned work.\nVerify each change."
PLANNER_UPDATED = "Investigate and summarize only."
LATEST = "Latest edit. " + "Check each layer of the change. " * 400 + "End."  # Instructions have no fixed limit.
PLAN = "Implement the plan. " + "Read each step first. " * 300 + "End."
MARKER = b" Initial instructions applied [Done]\n"


def combined(initial, request):
    return f"Initial instructions for this agent:\n{initial}\n\nRequest:\n{request}"


def inputs(build, client, kind="prompt"):
    path = build / f"mcp-input-{client.pid}.jsonl"
    if not path.exists():
        return []
    return [value for event, value in map(json.loads, path.read_text().splitlines()) if event == kind]


def test_prompts(work, display, state_home):
    build = work / "build"
    store = state_file(state_home, work)
    config = work.parent / "user-config"
    saved_prompt = config / "clanker" / "prompts" / "custom" / "Planner.md"
    env = os.environ | {"DISPLAY": f":{display}"}

    def agents():
        return request(build, LIST)

    def transcript(id):
        return request(build, GET, id).transcript

    def composer():
        reply = build / "composer.json"
        reply.unlink(missing_ok=True)
        (build / "composer.probe").touch()
        until(reply.exists, "composer probe")
        return json.loads(reply.read_text())

    def turn(client, id, text, expected, *, kind="prompt"):
        previous = len(inputs(build, client, kind))
        assert request(build, PROMPT, id, prompt=text.encode()).ok
        until(lambda: len(inputs(build, client, kind)) > previous and not request(build, GET, id).agent(id).busy, text)
        assert inputs(build, client, kind)[previous:] == [expected]
        assert b"\x1eYou: " + text.encode() in transcript(id)
        assert b"\x1eYou: Initial instructions" not in transcript(id)

    with start(work, display, "initial-prompts", state_home, config_home=config):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"], env=env, text=True, timeout=5,
        ).strip()

        def xdo(*args):
            subprocess.run(["xdotool", *args], env=env, check=True, timeout=5)

        def click(x, y):
            xdo("mousemove", "--window", window, str(x), str(y), "mousedown", "1",
                "sleep", "0.09", "mouseup", "1", "sleep", "0.10")

        def key(name):
            xdo("keydown", name, "sleep", "0.08", "keyup", name)

        def type_text(text):
            for i, line in enumerate(text.splitlines()):
                if i:
                    key("Return")
                xdo("type", "--delay", "45", line)

        def choose_template(index):
            click(220, 338)
            for _ in range(index):
                key("Down")
            key("Return")

        xdo("windowfocus", window)
        click(895, 115)
        type_text("Planner")
        click(220, 385)
        type_text(PLANNER)
        choose_template(3)  # Custom follows the three built-in templates.
        type_text("Planner")
        click(751, 338)  # Save the prompt already in the editor.
        assert saved_prompt.read_text() == PLANNER
        click(755, 545)
        planner = until(lambda: (reply if (reply := agents()).count else None), "create Planner with instructions").id
        planner_mcp = Mcp(build, 0, "codex")
        assert inputs(build, planner_mcp, "turn/start") == []

        click(895, 115)
        type_text("Planner copy")
        choose_template(3)  # Saved Planner, distinct from the built-in Planner.
        click(755, 545)
        until(lambda: agents().count == 2, "create a second agent from the saved preset")
        planner_copy = Mcp(build, 1, "codex").tool("list_agents", {})["self_id"]

        click(929, 154)
        choose_template(3)
        key("ctrl+a")
        type_text(PLANNER_UPDATED)
        click(751, 338)  # Editing a loaded template shows Custom with its name filled.
        click(755, 545)
        assert saved_prompt.read_text() == PLANNER_UPDATED
        xdo("windowsize", window, "960", "360", "sleep", "0.2")
        click(929, 154)
        key("ctrl+a")
        type_text("Planner resized")
        click(755, 305)
        until(lambda: agents().agent(planner).name == b"Planner resized", "save editor at minimum height")
        xdo("windowsize", window, "960", "640", "sleep", "0.2")
        turn(planner_mcp, planner, "Plan a change", combined(PLANNER_UPDATED, "Plan a change"), kind="turn/start")
        turn(planner_mcp, planner, "Refine the plan", "Refine the plan", kind="turn/start")
        assert transcript(planner).count(MARKER) == 1

        worker = planner_mcp.tool(CREATE_AGENT, PI | {"name": "Worker", "initial_prompt": WORKER})["agent_id"]
        worker_mcp = Mcp(build, 2, "pi")
        assert inputs(build, worker_mcp) == []
        worker_mcp.tool(BACKGROUND_START, {"argv": [sys.executable, "-c", "print('Done')"]})
        until(lambda: completed(build, worker, b"Clanker background job"), "background notice delivered")
        assert len(inputs(build, worker_mcp)) == 1 and inputs(build, worker_mcp)[0].startswith("Clanker background job")
        assert MARKER not in transcript(worker)

        message = queue(planner_mcp, worker, PLAN)
        expected = combined(WORKER, peer_prompt(message, planner, "Planner resized", PLAN))
        until(lambda: completed(build, worker, expected.encode()), "first peer handoff delivered with instructions")
        assert inputs(build, worker_mcp)[1:] == [expected]
        assert f'"text":"{PLAN}"'.encode() in transcript(worker)

        worker_mcp.tool(EDIT_AGENT, {"agent_id": worker, "name": "Worker"})
        worker_mcp.tool(EDIT_AGENT, {"agent_id": worker, "initial_prompt": WORKER})
        turn(worker_mcp, worker, "Verify again", "Verify again")
        assert request(build, COMPACT, worker, prompt=b"Reject test compaction").ok
        until(lambda: completed(build, worker, COMPACTION_FAILED), "failed compaction")
        turn(worker_mcp, worker, "After failed compact", "After failed compact")
        assert request(build, COMPACT, worker).ok
        wait_for_compaction(build, worker, 0)
        assert inputs(build, worker_mcp)[-1] == "After failed compact"
        turn(worker_mcp, worker, "After compaction", combined(WORKER, "After compaction"))
        assert transcript(worker).count(COMPACTION_DONE) == 1
        assert transcript(worker).count(MARKER) == 2

        worker_mcp.tool(EDIT_AGENT, {"agent_id": worker, "initial_prompt": "First edit"})
        worker_mcp.tool(EDIT_AGENT, {"agent_id": worker, "initial_prompt": LATEST})
        assert request(build, PROMPT, worker, prompt=b"Reject initial request").ok
        until(lambda: request(build, GET, worker).status == b"Test prompt rejected", "provider rejects combined prompt")
        assert inputs(build, worker_mcp)[-1] == combined(LATEST, "Reject initial request")
        assert transcript(worker).count(MARKER) == 2
        resumed_at = len(launches(build))

    saved = json.loads(store.read_text())
    saved_agents = {agent["id"]: agent for agent in saved["agents"]}
    assert saved_agents[planner_copy]["initialPrompt"]["text"] == PLANNER
    pending = saved_agents[worker]["initialPrompt"]
    assert pending["text"] == LATEST and pending["appliedRevision"] < pending["revision"]
    legacy = {"name": "Workspace planner", "text": "Preserve the existing project template."}
    saved["promptPresets"] = [legacy]
    store.write_text(json.dumps(saved))

    with start(work, display, "initial-prompts-resume", state_home, config_home=config):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"], env=env, text=True, timeout=5,
        ).strip()
        xdo("windowfocus", window)
        request(build, GET, worker)
        worker_mcp = Mcp(build, resumed_at, "pi")
        until(lambda: request(build, GET, worker).status == b"Ready", "worker resumes")
        assert inputs(build, worker_mcp) == []
        turn(worker_mcp, worker, "After restart", combined(LATEST, "After restart"))
        turn(worker_mcp, worker, "Continue after restart", "Continue after restart")
        worker_mcp.tool(EDIT_AGENT, {"agent_id": worker, "initial_prompt": ""})
        turn(worker_mcp, worker, "After clearing", "After clearing")

        auto = request(build, CREATE, name=b"Auto worker", auto_claim_todos=1,
                       initial_prompt=WORKER.encode(), **CONFIGS["pi"]).id
        auto_mcp = Mcp(build, resumed_at + 1, "pi")
        task = worker_mcp.tool(TODO_CREATE, {"title": "Auto claim", "description": "Complete automatically"})["id"]
        until(lambda: worker_mcp.tool(TODO_GET, {"id": task})["status"] == "completed", "auto-claimed task completes")
        [todo_prompt] = inputs(build, auto_mcp)
        assert todo_prompt.startswith(combined(WORKER, f"Clanker automatically claimed project to-do #{task}"))
        until(lambda: completed(build, auto, MARKER), "auto claim instructions applied")

        click(895, 115)
        type_text("Restored template")
        choose_template(3)
        click(755, 545)
        restored = until(lambda: (reply if (reply := agents()).count == 5 else None), "create from reopened templates").id
        restored_client = Mcp(build, resumed_at + 2, "codex")
        turn(restored_client, restored, "Reopened workspace request",
             combined(PLANNER_UPDATED, "Reopened workspace request"), kind="turn/start")

        for index, name in enumerate(("planner", "worker", "reviewer")):
            template = (Path(__file__).resolve().parents[1] / "assets" / "prompts" / f"{name}.md").read_text(
                encoding="utf-8"
            ).strip()
            click(929, 310)  # Edit the last agent in the project.
            choose_template(index)
            click(755, 545)
            request_text = f"Default template {index}"
            turn(restored_client, restored, request_text, combined(template, request_text), kind="turn/start")

        click(929, 310)
        saved_prompt.write_text("Edited outside Clanker while the agent editor is open.")
        choose_template(3)
        click(755, 545)
        turn(restored_client, restored, "Read changed template",
             combined(saved_prompt.read_text(), "Read changed template"), kind="turn/start")
        click(929, 310)
        choose_template(4)
        click(755, 545)
        turn(restored_client, restored, "Read project template",
             combined(legacy["text"], "Read project template"), kind="turn/start")

        click(929, 310)
        for i in range(1, 17):
            (saved_prompt.parent / f"Team template {i:02}.md").write_text(f"Team instructions {i}")
        choose_template(19)  # The last new file is below the first page of the dropdown.
        click(755, 545)
        turn(restored_client, restored, "Read newly added file", combined("Team instructions 16", "Read newly added file"),
             kind="turn/start")

        # A typed command clears the chat. The fresh session gets the instructions again.
        assert request(build, GET, auto).agent(auto).running
        reset_at = len(launches(build))
        # Selecting an agent replaces the composer draft on the next refresh. Type after that.
        until(lambda: (state := composer())["agent"] == auto and state["focused"], "worker composer")
        type_text("/clear")
        until(lambda: composer()["draft"] == "/clear", "typed command")
        key("Return")
        until(lambda: not transcript(auto), "typed command clears the conversation")
        until(lambda: request(build, GET, auto).status == b"Ready", "worker restarts after reset")
        assert not session_open(build, reset_at)["resume"]
        turn(Mcp(build, reset_at, "pi"), auto, "After reset", combined(WORKER, "After reset"))
        assert transcript(auto).count(MARKER) == 1

    cleared = next(a for a in json.loads(store.read_text())["agents"] if a["id"] == auto)
    assert "After reset" in cleared["transcript"] and "Auto claim" not in cleared["transcript"]
    assert cleared["session"] == session_open(build, reset_at)["session"]
    assert "initialPrompt" not in next(a for a in json.loads(store.read_text())["agents"] if a["id"] == worker)
    assert json.loads(store.read_text())["promptPresets"] == [legacy]


if __name__ == "__main__":
    with chat_window() as args:
        test_prompts(*args)
    print("PASS: initial instructions editor, preset copies, MCP edits, worker handoffs, compaction, and resume")
