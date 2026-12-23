"""Clanker gets a project update when an agent ends its work, asks a question, or fails, and only then."""

import json
import time

from test_chat import CANCEL, CREATE, DISMISS_QUESTION, GET, PROMPT, chat_window, launches, prepare_chat_workspace, request, until
from test_mcp import ASK_USER, BACKGROUND_START, CREATE_AGENT, DELETE_AGENT, EDIT_AGENT, PI, Mcp
from test_overseer import NAME, overseer, ready
from test_overseer_mcp import OPEN_PROJECT, agent, wait_state
from test_workspace import CONFIGS, start

HEADER = "Automatic project update from Clanker"
ROW = b"Project update [Done]\n"
INSTRUCTIONS = "Follow the overseer test rules."


def updates(records):
    """Every update prompt that Clanker's CLI got: a list of its JSON lines."""
    prompts = [message for path in records.glob("mcp-input-*.jsonl") for command, message in map(json.loads, path.read_text().splitlines())
               if command == "prompt" and HEADER in message]
    return [[json.loads(line) for line in prompt.splitlines() if line.startswith("{")] for prompt in prompts]


def next_update(records, count, label):
    """The only update after the first count updates."""
    found = until(lambda: (entries if len(entries := updates(records)) > count else None), label)
    assert len(found) == count + 1, found[count:]
    return found[-1]


def quiet(build, records, count):
    """Ticks run many times per second, so a wrong update comes soon."""
    time.sleep(0.6)
    ready(build)
    assert len(updates(records)) == count, updates(records)[count:]


def work_prompt(build, id, text, space=1):
    assert request(build, PROMPT, id, namespace_id=space, prompt=text).ok


def main():
    with chat_window() as (work, display, state_home):
        build, records = work / "build", state_home / "clanker/overseer/cwd/build"
        other = work.parent / "other project"
        prepare_chat_workspace(other)
        with start(work, display, "overseer-updates", state_home):
            id = request(build, CREATE, name=b"Worker", **CONFIGS["pi"]).id
            until(lambda: request(build, GET, id, namespace_id=1).status == b"Ready", "worker starts")
            work_prompt(build, id, b"Before Clanker exists")
            until(lambda: b"pi turn 1" in request(build, GET, id, namespace_id=1).transcript, "early turn")
            records.mkdir()  # For the fake CLI records.
            assert overseer(build, CREATE, name=NAME, initial_prompt=INSTRUCTIONS.encode(), **CONFIGS["pi"]).ok
            ready(build)
            client, worker = Mcp(records, 0, "pi"), Mcp(build, 0, "pi")
            quiet(build, records, 0)  # Changes before Clanker runs are not kept.

            # Idle. The first prompt of a session also has the initial instructions.
            work_prompt(build, id, b"Do the task")
            base = {"project_id": 1, "path": str(work.resolve()), "agent_id": id, "name": "Worker"}
            assert next_update(records, 0, "idle update") == [
                base | {"old_state": "working", "new_state": "idle", "status": "Ready"}]
            assert INSTRUCTIONS in next(records.glob("mcp-input-*.jsonl")).read_text()
            transcript = ready(build).transcript
            assert transcript.count(ROW) == 1 and f"{work.name} / Worker: is idle".encode() in transcript
            assert b"You: " not in transcript and b"Peer" not in transcript

            # A question, once. Its answer starts work that ends with the next update.
            work_prompt(build, id, b"Wait for steering")
            wait_state(client, 1, id, "working")
            question = worker.tool(ASK_USER, {"questions": [{"question": "Which one?", "options": ["A", "B"]}]})["question_id"]
            blocked, = next_update(records, 1, "blocked update")
            assert (blocked["old_state"], blocked["new_state"]) == ("working", "blocked")
            assert blocked["question"] == agent(client, 1, id)["question"] and blocked["question"]["question_id"] == question
            quiet(build, records, 2)
            assert request(build, DISMISS_QUESTION, id, namespace_id=1, question_id=question).ok
            assert next_update(records, 2, "update after the answer")[0]["new_state"] == "idle"

            # A background job continues the agent later. Only the end counts.
            work_prompt(build, id, b"Wait for cancellation")
            wait_state(client, 1, id, "working")
            release = work / "job-release"
            worker.tool(BACKGROUND_START, {"argv": ["sh", "-c", f"until [ -e '{release}' ]; do sleep 0.05; done"], "timeout_seconds": 60})
            assert request(build, CANCEL, id, namespace_id=1).ok
            wait_state(client, 1, id, "waiting_background")
            quiet(build, records, 3)
            release.touch()
            assert next_update(records, 3, "update after the job")[0]["new_state"] == "idle"

            # Clanker's own changes and restarts cause no update.
            ready(build)
            temporary = client.tool(CREATE_AGENT, {"project_id": 1, "name": "Temporary", **PI})["agent_id"]
            wait_state(client, 1, temporary, "idle")
            client.tool(EDIT_AGENT, {"project_id": 1, "agent_id": temporary, "thinking": "high"})
            wait_state(client, 1, temporary, "idle")
            work_prompt(build, temporary, b"Wait for cancellation")
            wait_state(client, 1, temporary, "working")
            client.tool(DELETE_AGENT, {"project_id": 1, "agent_id": temporary})
            quiet(build, records, 4)

            # Updates wait for a busy Clanker, join, and drop what is no longer true.
            space = client.tool(OPEN_PROJECT, {"path": str(other)})["project_id"]
            far = client.tool(CREATE_AGENT, {"project_id": space, "name": "Far", **PI})["agent_id"]
            again = client.tool(CREATE_AGENT, {"project_id": 1, "name": "Again", **PI})["agent_id"]
            for project, target in ((space, far), (1, again)):
                wait_state(client, project, target, "idle")
            assert overseer(build, PROMPT, 1, prompt=b"Wait for cancellation").ok
            until(lambda: overseer(build, GET).agent(1).busy, "Clanker works")
            work_prompt(build, again, b"Finish first")
            wait_state(client, 1, again, "idle")
            work_prompt(build, again, b"Wait for cancellation")
            work_prompt(build, id, b"Exit for MCP revocation")
            wait_state(client, 1, id, "stopped")
            work_prompt(build, far, b"Far work", space)
            until(lambda: b"pi turn 1" in request(build, GET, far, namespace_id=space).transcript, "far turn")
            assert len(updates(records)) == 4 and overseer(build, GET).agent(1).busy
            assert overseer(build, CANCEL, 1).ok
            entries = next_update(records, 4, "joined update")
            assert [(entry["path"], entry["name"], entry["new_state"]) for entry in entries] == [
                (str(work.resolve()), "Worker", "stopped"), (str(other.resolve()), "Far", "idle")]
            assert "CLI exited" in entries[0]["status"]
            assert b"Project update [Failed]\n" in ready(build).transcript

            # They also wait for the user's answer to Clanker's question.
            assert overseer(build, PROMPT, 1, prompt=b"Wait for steering").ok
            until(lambda: overseer(build, GET).agent(1).busy, "Clanker works again")
            question = client.tool(ASK_USER, {"questions": [{"question": "Which project?"}]})["question_id"]
            until(lambda: not overseer(build, GET).agent(1).busy, "question ends the turn")
            work_prompt(build, far, b"More far work", space)
            until(lambda: b"pi turn 2" in request(build, GET, far, namespace_id=space).transcript, "second far turn")
            time.sleep(0.6)
            assert len(updates(records)) == 5
            assert overseer(build, DISMISS_QUESTION, 1, question_id=question).ok
            assert [entry["name"] for entry in next_update(records, 5, "update after the question")] == ["Far"]
            assert len(launches(records)) == 1
    print("PASS: project updates for idle, blocked, and failed agents, without noise, and never during a Clanker turn or question")


if __name__ == "__main__":
    main()
