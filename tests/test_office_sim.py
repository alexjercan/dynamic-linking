"""The Office simulation: walking and errands, then real agent events of all five harnesses in the window."""

from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from test_chat import (
    ANSWER, CANCEL, CREATE, DELETE, EDIT, GET, LIST, PROMPT, RETURN, QuestionAnswer, chat_window, request, until,
)
from test_mcp import ASK_USER, ATTACH_FILES, BACKGROUND_LIST, BACKGROUND_START, BACKGROUND_STOP, SEND, TODO_CREATE, Mcp
from test_reload import FIXTURES, ROOT, publish, send, wait_for
from test_workspace import CONFIGS

MODULE = "tests/fixtures/office_module.c"
SCREENSHOT_ENV = "OFFICE_SIM_SCREENSHOT_DIR"
HARNESSES = CONFIGS | {
    "codex": {"provider": b"codex", "model": b"gpt-6.2-sol", "thinking": b"medium"},
    "copilot": {"provider": b"copilot", "model": b"auto", "thinking": b"default"},
}
HOLD = b"Wait for cancellation"
STATUS_HEIGHT = 28  # The office keeps this space free for the status bar of the loader.
# Seconds. The test module runs the room four times as fast as normal.
WALK = 15
DESK_IDLE = 60 / 4
REACH = 150  # Pixels. An employee, and the popup above it, can walk this far before a click arrives.


def test_rules(work):
    flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "raylib", "json-c"], text=True).split()
    program = work / "office-sim"
    subprocess.run(["clang", "-std=c17", "-Wall", "-Wextra", "-Werror", str(FIXTURES / "office_sim.c"),
                    *(str(ROOT / "modules/office" / name) for name in ("office_map.c", "office_sim.c")),
                    "-I", str(ROOT / "modules/office"), "-o", str(program), *flags, "-lm"], check=True)
    subprocess.run([program], check=True)


class Office:
    def __init__(self, app, log, build, env):
        self.app, self.log, self.build, self.env = app, log, build, env
        self.window = subprocess.check_output(["xdotool", "search", "--onlyvisible", "--name", "^Linker$"],
                                              env=env, text=True, timeout=5).strip()
        self.xdo("windowmove", "--sync", self.window, "0", "0", "windowsize", "--sync", self.window, "960", str(512 + STATUS_HEIGHT))

    def xdo(self, *command):
        subprocess.run(["xdotool", *command], env=self.env, check=True, timeout=5)

    def workers(self):
        return {worker["id"]: worker for worker in json.loads((self.build / "office-sim.json").read_text())["workers"]}

    def at(self, id, place, **fields):
        def check():
            worker = self.workers()[id]
            return worker if worker["arrived"] and worker["place"] == place and \
                all(worker[key] == value for key, value in fields.items()) else None
        try:
            return until(check, f"agent {id} at {place} {fields}", timeout=WALK + (DESK_IDLE if place == "lounge" else 0))
        except AssertionError as error:
            error.add_note(str(self.workers()))
            raise

    def settled(self, id):
        """The agent stands or sits, and has no reason to leave in the next seconds."""
        def check():
            worker = self.workers()[id]
            stays = worker["place"] == "lounge" or (worker["place"] == "desk" and worker["desk_left"] > 40)
            return worker if worker["arrived"] and stays else None
        return until(check, f"agent {id} settled", timeout=WALK + DESK_IDLE)

    def clear(self, point):
        """Wait until no employee and no popup is in front of the point, or can get there before a click.
        A click on them opens the chat bubble."""
        def covers(area, reach=0):
            x, y, width, height = area
            return x - reach <= point[0] < x + width + reach and y - reach <= point[1] < y + height + reach

        def free():
            return not any((not worker["away"] and covers((worker["x"], worker["y"], 32, 32), REACH if worker["walking"] else 0)) or
                           (worker["toast"] and covers(worker["toast_area"], REACH))
                           for worker in self.workers().values())
        self.xdo("sleep", "0.2")  # A turn that ended now makes a popup in the next frames.
        if not free():
            self.xdo("mousemove", "--window", self.window, "5", "5")  # A popup stays while the mouse is on it.
            until(free, f"free way to {point}")

    def screenshot(self, name):
        directory = os.environ.get(SCREENSHOT_ENV)
        if directory:
            self.xdo("sleep", "0.3")  # Let Xvfb present the frame.
            subprocess.run(["magick", "import", "-window", self.window, str(Path(directory) / name)],
                           env=self.env, check=True, timeout=20)

    def hover(self, worker):
        self.xdo("mousemove", "--window", self.window, str(worker["x"] + 16), str(worker["y"] + 16))


def hire(build, name, config, parent=0, **kwargs):
    reply = request(build, CREATE, name=name, set_parent=1, parent_id=parent, **config, **kwargs)
    assert reply.ok, reply.status
    until(lambda: request(build, GET, reply.id).status == b"Ready", f"{name} ready")
    return reply.id


def test_events(office):
    """Each harness shows the same behavior, because it follows from the agent state and Clanker tool calls."""
    build = office.build
    clients = {}
    boss = None
    for index, (name, config) in enumerate(HARNESSES.items()):
        id = hire(build, name.encode(), config, boss or 0)
        boss = boss or id
        assert office.workers()[id]["desk"] == index + 1
        clients[id] = Mcp(build, index, name)
    team = [id for id in clients if id != boss]
    for id in clients:
        office.at(id, "lounge", running=1)
    assert not any(worker["box"] for worker in office.workers().values())
    office.screenshot("1-lounge.png")

    # A quick reply without a tool needs no desk.
    codex = list(clients)[list(HARNESSES).index("codex")]
    spot = office.workers()[codex]
    assert request(build, PROMPT, codex, prompt=b"hi").ok
    def replied():
        worker = office.workers()[codex]
        assert (worker["place"], worker["x"], worker["y"]) == ("lounge", spot["x"], spot["y"]), worker
        return b"Codex turn" in request(build, GET, codex).transcript and not request(build, LIST).agent(codex).busy
    until(replied, "quick reply")
    assert office.workers()[codex]["desk_left"] == 0

    for id in clients:
        assert request(build, PROMPT, id, prompt=HOLD).ok
        until(lambda: office.workers()[id]["thinking"], "thinks in the lounge")
        if id == boss:
            office.screenshot("2-think.png")
    # The turns are long, so they need the desk.
    for id in clients:
        office.at(id, "desk")
    office.screenshot("2-work.png")

    for tool, arguments, place in (
        (TODO_CREATE, {"title": "Office task"}, "whiteboard"),
        (ATTACH_FILES, {"paths": ["notes.txt"]}, "printer"),
        (BACKGROUND_START, {"argv": ["true"]}, "server"),
    ):
        # The printer and the server rack have two spots. The other workers wait for their turn.
        for client in clients.values():
            client.tool(tool, arguments)
        arrived = set()

        def everyone():
            workers = office.workers()
            arrived.update(id for id in clients if workers[id]["arrived"] and workers[id]["place"] == place)
            if len(arrived) == 1:
                office.screenshot(f"3-{place}.png")
            return arrived == set(clients)
        until(everyone, f"everyone at the {place}", timeout=2 * WALK)
        for id in clients:
            office.at(id, "desk")

    for id in team:
        clients[id].tool(SEND, {"agent_id": boss, "message": "Report"})
        speaker, listener = office.at(id, "agent", target=boss), office.workers()[boss]
        assert abs(speaker["x"] - listener["x"]) <= 32 and abs(speaker["y"] - listener["y"]) <= 42, (speaker, listener)
        if id == team[0]:
            office.screenshot("4-talk.png")
        office.at(id, "desk")
    clients[boss].tool(SEND, {"agent_id": team[0], "message": "Thanks"})
    office.at(boss, "agent", target=team[0])
    return clients, boss, team


def test_question(office, clients, boss):
    """A question shows a badge at the desk until the user answers."""
    build = office.build
    # The messages of the team ended the first turn.
    until(lambda: not request(build, LIST).agent(boss).busy, "boss idle")
    assert request(build, PROMPT, boss, prompt=HOLD).ok
    office.at(boss, "desk")
    clients[boss].tool(ASK_USER, {"questions": [{"question": "Which color?", "allowFreeform": True}]})
    office.hover(office.at(boss, "desk", waiting=1))
    office.screenshot("5-question.png")
    until(lambda: not request(build, LIST).agent(boss).busy, "turn ended by the question")
    question = request(build, GET, boss).question
    answers = (QuestionAnswer * 3)(QuestionAnswer(0, b"Blue"))
    until(lambda: request(build, ANSWER, boss, question_id=question.id, answers=answers).ok, "answer")
    office.at(boss, "desk", waiting=0)
    office.at(boss, "lounge", waiting=0)

    # The job runs, but the agent is free. It goes from the server rack to the lounge.
    clients[boss].tool(BACKGROUND_START, {"argv": ["sleep", "600"]})
    office.at(boss, "server")
    until(lambda: not office.workers()[boss]["toast"], "end of the popup")
    assert office.at(boss, "lounge", badge="hourglass")["desk_left"] == 0
    assert request(build, LIST).agent(boss).background_active, "the job still runs"
    office.screenshot("5-job.png")
    # It looks at the server rack from time to time.
    office.at(boss, "server", badge="hourglass")
    office.screenshot("5-check.png")
    office.at(boss, "lounge", badge="hourglass")
    # A prompt hides the hourglass until the end of the turn.
    assert request(build, PROMPT, boss, prompt=HOLD).ok
    office.at(boss, "desk", badge="")
    assert request(build, CANCEL, boss).ok
    office.at(boss, "desk", badge="hourglass")
    office.at(boss, "lounge", badge="hourglass")
    office.at(boss, "server", badge="hourglass")
    jobs = clients[boss].tool(BACKGROUND_LIST, {})["jobs"]
    clients[boss].tool(BACKGROUND_STOP, {"job_id": jobs[-1]["job_id"]})


def test_reload(office, boss, team):
    """New code keeps the agents, their turns, and their positions."""
    request(office.build, PROMPT, boss, prompt=HOLD)
    office.at(boss, "desk")
    pids = (office.build / "chat-cli-launches").read_text()
    before, start = office.workers(), len(office.log.read_text(errors="replace"))
    source = office.build.parent / MODULE
    publish(source, source.read_text() + "\n// reload\n")
    wait_for(office.app, office.log, f"{MODULE}: Activated generation 2", start)
    wait_for(office.app, office.log, "OFFICE: Kept the office state", start)
    wait_for(office.app, office.log, "OFFICE: Loaded", start)
    after = office.workers()
    assert not any(worker["box"] and not before[id]["box"] for id, worker in after.items()), "nobody arrives again"
    assert after[boss] == before[boss] and after[boss]["place"] == "desk", (before[boss], after[boss])
    assert {id: worker["desk"] for id, worker in after.items()} == {id: worker["desk"] for id, worker in before.items()}
    assert request(office.build, LIST).agent(boss).busy
    assert (office.build / "chat-cli-launches").read_text() == pids

    # A new state layout is refused. The old code keeps the agents.
    header = office.build.parent / "modules/office/office.c"
    text = header.read_text()
    changed, count = re.subn(r"(?m)^(#define OFFICE_LAYOUT_VERSION )(\d+)u$", lambda m: f"{m[1]}{int(m[2]) + 1}u", text)
    assert count == 1
    publish(header, changed)
    wait_for(office.app, office.log, f"{MODULE}: New module rejected live state", start)
    assert request(office.build, LIST).agent(boss).busy
    publish(header, text)
    wait_for(office.app, office.log, f"{MODULE}: Activated generation 4", start)
    assert request(office.build, LIST).agent(boss).busy


def leaving(office, id):
    """What a fired employee does, or None after it left."""
    state = json.loads((office.build / "office-sim.json").read_text())
    return next((leaver["stage"] for leaver in state["leavers"] if leaver["id"] == id), None)


def test_desks(office, boss, team):
    """Eight desks, one agent each. A desk belongs to its agent until the agent is fired."""
    build, pi = office.build, CONFIGS["pi"]
    assert request(build, CANCEL, boss).ok
    for id in team:
        request(build, CANCEL, id)
    until(lambda: not any(agent.busy for agent in request(build, LIST).agents[:len(team) + 1]), "all idle")
    refused = request(build, CREATE, name=b"Taken", desk=1, **pi)
    assert not refused.ok and refused.status == b"This desk is taken."
    refused = request(build, CREATE, name=b"Outside", desk=9, **pi)
    assert not refused.ok and refused.status == b"The office does not have this desk."
    refused = request(build, CREATE, name=b"Strange", avatar=9, **pi)
    assert not refused.ok and refused.status == b"The office does not have this avatar."
    chosen = request(build, CREATE, name=b"Chosen", set_parent=1, parent_id=boss, desk=8, avatar=3, **pi).id
    # The new employee brings its things to its desk.
    until(lambda: chosen in office.workers(), "new employee")
    assert office.workers()[chosen]["box"]
    office.screenshot("6-hired-box.png")
    until(lambda: office.workers()[chosen]["unpacks"], "employee unpacks", timeout=WALK)
    until(lambda: not office.workers()[chosen]["box"], "box is unpacked")
    until(lambda: request(build, GET, chosen).status == b"Ready", "Chosen ready")
    assert request(build, LIST).agent(chosen).avatar == 3
    assert request(build, EDIT, chosen, name=b"Chosen", avatar=5, **pi).ok
    assert request(build, EDIT, chosen, name=b"Chosen", **pi).ok
    assert request(build, LIST).agent(chosen).avatar == 5, "an edit without an avatar keeps the look"
    first = hire(build, b"First free", pi, boss)
    child = hire(build, b"Child", pi, boss)
    until(lambda: child in office.workers(), "child in the room")
    assert [office.workers()[id]["desk"] for id in (chosen, first, child)] == [8, 6, 7]
    refused = request(build, CREATE, name=b"Ninth", **pi)
    assert not refused.ok and refused.status == b"All desks of the office are taken."
    office.at(child, "lounge")
    office.hover(office.at(boss, "lounge"))
    office.screenshot("6-hierarchy.png")
    start = len(office.log.read_text(errors="replace"))
    office.xdo("mousedown", "1", "sleep", "0.1", "mouseup", "1")
    wait_for(office.app, office.log, f"OFFICE: Clicked agent {boss}\n", start, timeout=5)

    until(lambda: request(build, GET, team[0]).status == b"Ready", "ready to fire")
    assert request(build, DELETE, team[0]).ok
    # The desk is free at once. The employee gets its things and leaves through the door.
    until(lambda: team[0] not in office.workers(), "fired agent")
    until(lambda: leaving(office, team[0]) == "packs", "employee packs")
    office.screenshot("6-fired-packs.png")
    until(lambda: leaving(office, team[0]) == "to door", "employee carries its box")
    office.screenshot("6-fired-box.png")
    until(lambda: leaving(office, team[0]) is None, "employee is gone", timeout=WALK)
    # An unexpected CLI exit keeps the desk but requires an explicit Return.
    assert request(build, PROMPT, first, prompt=b"Exit for MCP revocation").ok
    until(lambda: office.workers()[first]["away"], "away after a CLI exit")
    worker = office.workers()[first]
    assert worker["failed"] and not worker["running"] and not worker["walking"] and worker["desk"] == 6
    office.screenshot("7-failed.png")
    refused = request(build, PROMPT, first, prompt=b"Hello")
    assert not refused.ok and b"is away: CLI exited" in refused.status and b"Click Return" in refused.status
    assert request(build, RETURN, first).ok
    until(lambda: request(build, GET, first).status == b"Ready", "CLI started again")
    assert request(build, PROMPT, first, prompt=b"Hello").ok
    return {agent.id: (agent.desk, agent.avatar) for agent in request(build, LIST).agents[:len(office.workers())]}


@contextmanager
def office_window(setup=None):
    """A private display, folder, and state. Yields a function that opens the office."""
    with chat_window() as (work, display, state_home):
        for folder in ("modules/office", "assets/office"):
            shutil.copytree(ROOT / folder, work / folder)
        shutil.copyfile(ROOT / MODULE, work / MODULE)
        (work / "notes.txt").write_text("Notes")
        env = os.environ | {
            "DISPLAY": f":{display}", "XDG_SESSION_TYPE": "x11", "LIBGL_ALWAYS_SOFTWARE": "1",
            "XDG_STATE_HOME": str(state_home), "CLANKER_OFFICE_FOLDER": str(work),
            "PATH": f"{work / 'fake-bin'}:{os.environ['PATH']}",
        }
        env.pop("WAYLAND_DISPLAY", None)
        if setup:
            setup(work, env)
        register = subprocess.check_output(["make", "-s", "office-register", f"OFFICE_ENTRY={MODULE}"], cwd=work, text=True)
        log, state = work / "office.log", work / "build/office-sim.json"

        @contextmanager
        def open_office():
            state.unlink(missing_ok=True)  # An earlier start in this folder also wrote it.
            with log.open("wb") as output, subprocess.Popen(
                ["./build/linker"], cwd=work, env=env, stdin=subprocess.PIPE, stdout=output, stderr=output,
            ) as app:
                try:
                    wait_for(app, log, "Ready:")
                    send(app, register)
                    wait_for(app, log, "OFFICE: Loaded")
                    until(state.exists, "state of the first frame")
                    yield Office(app, log, work / "build", env)
                    if app.poll() is None:
                        send(app, f"unregister {MODULE}\n")
                        wait_for(app, log, f"{MODULE}: Unregistered")
                    else:
                        assert app.returncode == 0
                except AssertionError as error:
                    error.add_note(log.read_text(errors="replace")[-6000:])
                    raise
                finally:
                    if app.poll() is None:
                        app.terminate()
                    app.wait(timeout=5)
        yield open_office


def test_harnesses():
    with office_window() as open_office, open_office() as office:
        clients, boss, _ = test_events(office)
        test_question(office, clients, boss)


def test_lifetime():
    with office_window() as open_office:
        with open_office() as office:
            boss = hire(office.build, b"Boss", CONFIGS["pi"])
            team = [hire(office.build, name, CONFIGS["pi"], boss) for name in (b"One", b"Two", b"Three", b"Four")]
            test_reload(office, boss, team)
            desks = test_desks(office, boss, team)
        with open_office() as office:
            # After a restart, everybody runs without a click, has the same desk, and rests until there is work.
            until(lambda: (team := office.workers()) and all(worker["running"] for worker in team.values()), "all agents run")
            workers = office.workers()
            assert {agent.id: (agent.desk, agent.avatar)
                    for agent in request(office.build, LIST).agents[:len(workers)]} == desks
            assert not any(worker["failed"] or worker["walking"] or worker["box"] for worker in workers.values())
            office.screenshot("8-restart.png")


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-office-sim-") as temp:
        test_rules(Path(temp))
    # Each part has its own display and state, so they can run at the same time.
    with ThreadPoolExecutor() as pool:
        for part in [pool.submit(test_harnesses), pool.submit(test_lifetime)]:
            part.result()
    print("PASS: Office walking, errands, desks, questions, failures, and hot reload with all harnesses")


if __name__ == "__main__":
    main()
