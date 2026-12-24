"""Stop and Stop All end the CLI processes. The next prompt or message resumes the same session.

Stop in the composer ends only the turn."""

import json
import os
import subprocess

from test_chat import (
    ADD_FOLDER, CREATE, EDIT, GET, LIST, PROMPT, STOP, STOP_FOLDER, chat_window, launches, prepare_chat_workspace,
    prompt, request, session_open, until,
)
from test_folder_close import provider_pids, reaped
from test_mcp import PI_HOLD, SEND, Mcp
from test_overseer import NAME, OVERSEER, overseer, ready
from test_overseer_status import HARNESSES
from test_sidebar_reorder import Sidebar
from test_workspace import CONFIGS, start, state_file

DOTS_X, CLANKER_Y = 929, 76
AGENT_STOP = 300, 545  # Second button of Edit Agent, next to Cancel.
PROJECT_STOP = 402, 425  # Second button of Edit Project, next to Cancel.
STOPPED = b"Stopped"


def screenshot(ui, name):
    folder = os.environ.get("CLANKER_STOP_SCREENSHOTS")
    if folder:
        ui.xdo("sleep", "0.5")  # Let Xvfb present the frame.
        subprocess.run(["import", "-window", ui.window, os.path.join(folder, name)], env=ui.env, check=True, timeout=5)


def click(ui, x, y):
    ui.xdo("mousemove", "--window", ui.window, str(x), str(y), "mousedown", "1", "sleep", "0.1", "mouseup", "1",
           "sleep", "0.1")


def running(reply):
    return [agent.id for agent in reply.agents[:reply.count] if agent.running]


def saved(state_home, folder):
    return {agent["id"]: agent for agent in json.loads(state_file(state_home, folder).read_text())["agents"]}


def test_harnesses(work, display, state_home):
    """Each harness ends its process, keeps the chat, and continues the same session."""
    build = work / "build"
    with start(work, display, "stop-harnesses", state_home):
        for index, (name, config) in enumerate(HARNESSES.items()):
            harness = name.encode()

            def answer(turn, text):
                return b"Codex turn %d" % turn if name == "codex" else b"%s turn %d: %s" % (harness, turn, text)

            id = request(build, CREATE, name=harness, **config).id
            until(lambda: request(build, GET, id).status == b"Ready", f"{name} ready")
            prompt(build, id, b"Before stop", answer(1, b"Before stop"))
            before = request(build, GET, id)
            pid, = provider_pids(build, 2 * index)
            stopped = request(build, STOP, id)
            assert stopped.ok and stopped.status == STOPPED and not stopped.agent(id).running, stopped.status
            assert stopped.transcript == before.transcript
            until(lambda: reaped(pid), f"{name} process ends")
            # A click on the row is a GET. It only shows the conversation.
            shown = request(build, GET, id)
            assert shown.status == STOPPED and shown.transcript == before.transcript
            assert request(build, STOP, id).ok and len(launches(build)) == 2 * index + 1
            prompt(build, id, b"After stop", answer(2, b"After stop"))
            assert request(build, GET, id).transcript.startswith(before.transcript)
            assert len(launches(build)) == 2 * index + 2
            assert session_open(build, 2 * index + 1) == session_open(build, 2 * index) | {"resume": True}
        for id in (0, 99):
            assert not request(build, STOP, id).ok


def test_buttons(work, display, state_home):
    build = work / "build"
    extra = work.parent / "extra"
    prepare_chat_workspace(extra)
    with start(work, display, "stop-buttons", state_home):
        request(build, GET)  # The app has created its private state directories.
        (state_home / "clanker/overseer/cwd/build").mkdir()  # For the fake CLI records.
        ui = Sidebar(build, display)
        first, second = (request(build, CREATE, name=name, **CONFIGS["pi"]).id for name in (b"First", b"Second"))
        for id in (first, second):
            until(lambda: request(build, GET, id).status == b"Ready", "agent ready")
        assert request(build, ADD_FOLDER, prompt=os.fsencode(extra)).ok
        other = request(build, CREATE, name=b"Other", namespace_id=2, **CONFIGS["pi"]).id
        until(lambda: request(build, GET, other, namespace_id=2).status == b"Ready", "other project ready")
        assert request(build, GET, second, namespace_id=1).ok
        pids = provider_pids(build, 0)

        # Stop interrupts a busy agent, keeps its partial answer and the selection, and leaves the editor open.
        assert request(build, PROMPT, first, prompt=PI_HOLD.encode()).ok
        until(lambda: b"Partial answer" in request(build, GET, first).transcript, "first agent works")
        assert request(build, GET, second).ok
        click(ui, DOTS_X, ui.agent_y(first, 1))
        ui.wait(lambda c: c["editor"]["open"] and c["editor"]["id"] == first, "Edit Agent opens")
        screenshot(ui, "1-agent-running.png")
        click(ui, *AGENT_STOP)
        until(lambda: not request(build, LIST).agent(first).running, "the Stop button stops the agent")
        until(lambda: reaped(pids[0]), "first process ends")
        reply = request(build, LIST)
        assert reply.selected == second and reply.agent(second).running and not reaped(pids[1])
        assert ui.composer()["editor"]["open"]
        screenshot(ui, "2-agent-stopped.png")
        click(ui, *AGENT_STOP)  # Disabled.
        ui.key("Escape")
        ui.wait(lambda c: not c["editor"]["open"], "Edit Agent closes")

        # A click on the stopped agent shows its chat. A message of another agent resumes it.
        click(ui, 720, ui.agent_y(first, 1))
        ui.wait(lambda c: c["agent"] == first, "stopped agent selected")
        shown = request(build, GET)
        assert shown.status == STOPPED and b"Partial answer" in shown.transcript
        screenshot(ui, "3-stopped-chat.png")
        client = Mcp(build, 1, "pi")
        client.tool(SEND, {"agent_id": first, "message": "Wake up"})
        until(lambda: b"Wake up" in request(build, GET).transcript and
              request(build, GET).status == b"Ready", "the message resumes the agent")
        assert session_open(build, 2) == session_open(build, 0) | {"resume": True}

        # Stop All stops one project and leaves it open.
        click(ui, DOTS_X, ui.folder_y(1))
        ui.xdo("sleep", "0.2")
        screenshot(ui, "4-project-running.png")
        click(ui, *PROJECT_STOP)
        until(lambda: not running(request(build, LIST)), "Stop All stops the project")
        until(lambda: all(map(reaped, provider_pids(build, 0))), "project processes end")
        screenshot(ui, "5-project-stopped.png")
        click(ui, *PROJECT_STOP)  # Disabled.
        ui.key("Escape")
        reply = request(build, LIST)
        assert reply.namespace_id == 1 and reply.count == 2 and reply.selected == first
        assert not any(folder.get("closed") for folder in
                       json.loads((state_home / "clanker/namespaces.json").read_text())["folders"])
        assert request(build, GET, second).status == STOPPED
        assert request(build, LIST, namespace_id=2).agent(other).running
        assert len(launches(build)) == 3

        # From another project, the visible chat stays.
        reply = request(build, STOP_FOLDER, namespace_id=2)
        assert reply.ok and reply.namespace_id == 1 and reply.selected == second
        assert not request(build, LIST, namespace_id=2).agent(other).running
        prompt(build, second, b"Continue", b"pi turn")
        assert request(build, STOP, second, namespace_id=1).ok
        for namespace in (OVERSEER, 99):
            assert not request(build, STOP_FOLDER, namespace_id=namespace).ok

        # Clanker has Stop, but no Delete.
        assert overseer(build, CREATE, name=NAME, **CONFIGS["pi"]).ok
        ready(build)
        click(ui, DOTS_X, CLANKER_Y)
        ui.wait(lambda c: c["editor"]["open"] and c["editor"]["ns"] == OVERSEER, "Edit Clanker opens")
        screenshot(ui, "6-clanker.png")
        click(ui, *AGENT_STOP)
        until(lambda: overseer(build, GET).status == STOPPED, "Clanker stops")
        ui.key("Escape")
        assert overseer(build, PROMPT, 1, prompt=b"Hello again").ok
        until(lambda: b"pi turn 1: Hello again" in overseer(build, GET).transcript, "Clanker resumes")

        # Settings of a stopped agent change without a start.
        assert request(build, EDIT, first, name=b"Renamed", namespace_id=1, **CONFIGS["pi"]).ok
        assert not request(build, GET, first, namespace_id=1).agent(first).running
    agents = saved(state_home, work)
    assert agents[first]["session"] and "Partial answer" in agents[first]["transcript"]


def test_composer(work, display, state_home):
    """The composer button is Stop during a turn without a draft, and Send in all other cases."""
    build = work / "build"
    with start(work, display, "stop-composer", state_home):
        ui = Sidebar(build, display)
        id = request(build, CREATE, name=b"First", **CONFIGS["pi"]).id
        until(lambda: request(build, GET, id).status == b"Ready", "agent ready")
        prompt(build, id, b"First prompt", b"pi turn 1")

        def button(stops, draft, label):
            return ui.wait(lambda c: c["stops"] == stops and c["draft"] == draft, label)

        def press(state):
            click(ui, state["send_x"], state["send_y"])

        ui.wait(lambda c: c["agent"] == id and c["focused"], "composer focus")
        button(0, "", "Send while idle")
        ui.type_text(PI_HOLD)
        state = button(0, PI_HOLD, "Send with a draft")
        point = str(state["send_x"]), str(state["send_y"])
        # The second click of a double click does not stop the new turn.
        ui.xdo("mousemove", "--window", ui.window, *point, "mousedown", "1", "sleep", "0.05", "mouseup", "1",
               "sleep", "0.1", "mousedown", "1", "sleep", "0.05", "mouseup", "1")
        button(1, "", "Stop during the turn")
        until(lambda: b"Partial answer" in request(build, GET, id).transcript, "turn")
        assert request(build, GET, id).agent(id).busy
        screenshot(ui, "7-composer-stop.png")
        ui.type_text("Go left")
        button(0, "Go left", "Send while typing")
        screenshot(ui, "8-composer-send.png")
        ui.xdo("keydown", "ctrl", "keydown", "a", "sleep", "0.1", "keyup", "a", "keyup", "ctrl", "sleep", "0.1")
        ui.key("BackSpace")
        state = button(1, "", "Stop with an empty draft")
        ui.key("Return")  # Enter does not stop a turn.
        ui.xdo("sleep", "0.2")
        assert request(build, GET, id).agent(id).busy
        press(state)
        until(lambda: not request(build, GET, id).agent(id).busy, "Stop ends the turn")
        reply = request(build, GET, id)
        assert b"[Turn cancelled]" in reply.transcript and reply.agent(id).running
        button(0, "", "Send after the turn")

        # A prompt during the turn steers it.
        assert request(build, PROMPT, id, prompt=PI_HOLD.encode()).ok
        button(1, "", "Stop during the next turn")
        ui.type_text("Go right")
        press(button(0, "Go right", "Send to steer"))
        until(lambda: b"Go right" in request(build, GET, id).transcript, "steering prompt")
        assert request(build, GET, id).transcript.count(b"[Turn cancelled]") == 1


def main():
    for test in (test_harnesses, test_buttons, test_composer):
        with chat_window() as (work, display, state_home):
            test(work, display, state_home)
    print("PASS: Stop and Stop All end the processes in all harnesses, keep chats and sessions, and prompts and messages resume. "
          "The composer button changes between Send and Stop")


if __name__ == "__main__":
    main()
