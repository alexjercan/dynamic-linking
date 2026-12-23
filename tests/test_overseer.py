"""The single Clanker overseer: own state and empty working directory, lifecycle, reload, and restart."""

from hashlib import sha256
import json
import os
from pathlib import Path
import stat

from test_chat import (
    ADD_FOLDER, CANCEL, CHAT_FIXTURE, CLOSE_FOLDER, CREATE, DELETE, DISMISS_QUESTION, EDIT, GET, LIST, MOVE_FOLDER,
    PROMPT, RESET, STOP_CLOSE_FOLDER, TOGGLE_FOLDER, chat_window, launches, prepare_chat_workspace, prompt, publish,
    request, session_open, until, wait_for_compaction, COMPACT,
)
from test_drafts import Ui
from test_mcp import ASK_USER, CREATE_AGENT, DELETE_AGENT, PI, Mcp
from test_reload import wait_for
from test_workspace import CONFIGS, start

OVERSEER = 2**32 - 1  # AGENT_OVERSEER_NAMESPACE
NAME = b"Clanker"
DRAFT = "Overseer draft"


def overseer(build, command, id=0, **kwargs):
    return request(build, command, id, namespace_id=OVERSEER, **kwargs)


def ready(build):
    return until(lambda: (reply if (reply := overseer(build, GET)).status == b"Ready" else None), "overseer ready")


def test_first_run(work, display, state_home, state):
    """Before configuration, the overseer exists without an agent and does not affect projects."""
    build = work / "build"
    with start(work, display, "overseer-first", state_home):
        first = request(build, LIST)
        assert first.ok and first.namespace_id == 1 and not first.count
        for folder in (state, state / "cwd"):
            assert stat.S_IMODE(folder.stat().st_mode) == 0o700
        assert not list((state / "cwd").iterdir())
        for command in (EDIT, DELETE, PROMPT, RESET):
            assert not overseer(build, command, prompt=b"Nobody", name=NAME, **CONFIGS["pi"]).ok
        empty = overseer(build, GET)
        assert empty.ok and empty.namespace_id == OVERSEER and not (empty.count or empty.id)
        assert request(build, GET, namespace_id=1).namespace_id == 1


def test_lifecycle(work, display, state_home, state):
    build, cwd = work / "build", state / "cwd"
    records = cwd / "build"
    records.mkdir()  # The fake CLIs write their records below the working directory.
    with start(work, display, "overseer", state_home) as (app, log):
        project = request(build, CREATE, name=b"Project", **CONFIGS["pi"])
        assert project.ok and project.namespace_id == 1
        created = overseer(build, CREATE, name=NAME, **CONFIGS["pi"])
        assert created.ok and created.namespace_id == OVERSEER and created.count == created.id == 1
        renamed = overseer(build, EDIT, 1, name=b"Renamed", **CONFIGS["pi"])
        assert not renamed.ok and b"fixed" in renamed.status and renamed.agent(1).name == NAME
        assert not overseer(build, CREATE, name=b"Second", **CONFIGS["pi"]).ok
        ready(build)
        assert overseer(build, GET).count == 1
        assert len(launches(records)) == len(launches(build)) == 1  # Each ran in its own directory.
        prompt(build, 1, b"Status please", b"pi turn 1: Status please")

        # Folder commands, deletion, and the agent's own tools cannot remove or duplicate it.
        for command in (CLOSE_FOLDER, STOP_CLOSE_FOLDER, MOVE_FOLDER, TOGGLE_FOLDER):
            refused = overseer(build, command)
            assert not refused.ok and refused.status == b"Clanker is not a folder.", refused.status
        for id in (0, 1):
            refused = overseer(build, DELETE, id)
            assert not refused.ok and b"cannot be deleted" in refused.status and refused.count == 1
        client = Mcp(records, 0, "pi")
        own = {"project_id": OVERSEER}
        assert client.tool(DELETE_AGENT, own | {"agent_id": 1}, error=True) == "Unknown project"
        assert client.tool(CREATE_AGENT, own | {"name": "Child", **PI}, error=True) == "Unknown project"

        # Compact, cancel, question, and reset use the normal conversation rules.
        assert overseer(build, COMPACT, 1).ok
        wait_for_compaction(build, 1, 0)
        assert overseer(build, PROMPT, 1, prompt=b"Wait for steering").ok
        until(lambda: b"Partial answer" in overseer(build, GET).transcript, "live overseer reply")
        question = client.tool(ASK_USER, {"questions": [{"question": "Which project?"}]})["question_id"]
        until(lambda: not overseer(build, GET).agent(1).busy, "question ends the turn")
        assert overseer(build, GET).question.id == question
        assert overseer(build, DISMISS_QUESTION, 1, question_id=question).ok
        until(lambda: b"The user dismissed the question" in ready(build).transcript, "dismissal reaches the overseer")
        assert overseer(build, PROMPT, 1, prompt=b"Wait for cancellation").ok
        until(lambda: overseer(build, GET).agent(1).busy, "overseer works")
        assert overseer(build, CANCEL, 1).ok
        ready(build)
        assert overseer(build, RESET, 1).ok
        assert ready(build).transcript == b""

        # Closing, adding, and moving folders leaves the running overseer alone.
        pid = launches(records)[-1].split()[1]
        other = work.parent / "other folder"
        prepare_chat_workspace(other)
        assert request(build, ADD_FOLDER, prompt=os.fsencode(other)).ok
        assert request(build, MOVE_FOLDER, namespace_id=2, before=1).ok
        for folder in (1, 2):
            closed = request(build, STOP_CLOSE_FOLDER, namespace_id=folder)
            assert closed.ok and closed.namespace_id == OVERSEER and closed.agent(1).running
        assert Path(f"/proc/{pid}").exists()
        prompt(build, 1, b"Still here", b"pi turn 1: Still here")
        assert request(build, ADD_FOLDER, prompt=os.fsencode(work)).ok

        # A live reload keeps the process and the conversation.
        before = overseer(build, GET)
        source = work / CHAT_FIXTURE
        publish(source, source.read_bytes() + b"\n")
        wait_for(app, log, f"{CHAT_FIXTURE}: Activated generation 2")
        after = overseer(build, GET)
        assert after.agent(1).running and after.transcript == before.transcript
        assert launches(records)[-1].split()[1] == pid and Path(f"/proc/{pid}").exists()

        ui = Ui(build, display)
        ui.wait(lambda c: c["agent"] == 1 and c["focused"] and not c["draft"], "overseer composer")
        ui.type_text(DRAFT)
        until((state / "agent-1.draft").exists, "overseer draft saved")
        ui.wait(lambda c: c["draft"] == DRAFT, "overseer draft typed")

        # A second instance can use its own folder, but not the overseer.
        contender = work.parent / "contender"
        prepare_chat_workspace(contender)
        with start(contender, display, "overseer-contender", state_home) as (_, contender_log):
            denied = overseer(contender / "build", GET)
            assert "Clanker is unavailable" in contender_log.read_text(errors="replace")
            assert not denied.ok and b"unavailable" in denied.status and denied.namespace_id != OVERSEER
            assert request(contender / "build", CREATE, name=b"Works", **CONFIGS["pi"]).ok
        assert overseer(build, GET).agent(1).running
    assert not Path(f"/proc/{pid}").exists()


def test_restart(work, display, state_home, state):
    build, records = work / "build", state / "cwd" / "build"
    saved = json.loads((state / "agents.json").read_bytes())["agents"]
    assert [entry["name"] for entry in saved] == [NAME.decode()]
    assert stat.S_IMODE((state / "agents.json").stat().st_mode) == 0o600
    # It is no project: the catalog lists folders only, and no workspace has its directory as key.
    catalog = json.loads((state.parent / "namespaces.json").read_bytes())["folders"]
    assert str(state / "cwd") not in [entry["path"] for entry in catalog]
    assert not (state.parent / sha256(os.fsencode(state / "cwd")).hexdigest()).exists()
    count = len(launches(records))
    with start(work, display, "overseer-restart", state_home):
        opened = request(build, GET)  # The last selection was the overseer.
        assert opened.namespace_id == OVERSEER and opened.agent(1).name == NAME
        assert b"Still here" in opened.transcript
        ready(build)
        assert session_open(records, count) == {"session": saved[0]["session"], "resume": True}
        Ui(build, display).wait(lambda c: c["draft"] == DRAFT, "restored overseer draft")
        edited = overseer(build, EDIT, 1, name=NAME, **CONFIGS["claude"])
        assert edited.ok and edited.agent(1).provider == b"claude" and edited.transcript == b""
        ready(build)
        assert launches(records)[-1].split()[0] == "claude"


def main():
    with chat_window() as (work, display, state_home):
        state = state_home / "clanker" / "overseer"
        test_first_run(work, display, state_home, state)
        test_lifecycle(work, display, state_home, state)
        test_restart(work, display, state_home, state)
    print("PASS: overseer state, empty working directory, singleton and delete guards, folder isolation, reload, and restart")


if __name__ == "__main__":
    main()
