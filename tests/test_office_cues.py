"""The sounds of Office events: the rules of each cue, then the real windows and agents."""

from pathlib import Path
import subprocess
import tempfile

from test_chat import ANSWER, DELETE, GET, LIST, PROMPT, RETURN, QuestionAnswer, request, until
from test_mcp import ASK_USER, ATTACH_FILES, BACKGROUND_START, TODO_CREATE, Mcp
from test_office_coffee import TABLE
from test_office_monitor import close as close_desk
from test_office_monitor import desk_point, open_desk
from test_office_props import open_prop, press
from test_office_sim import HOLD, MODULE, WALK, hire, office_window
from test_office_theme import CLOCK, center, click_at, settings
from test_office_ui import move, open_bubble, send, windows
from test_reload import FIXTURES, ROOT, publish, wait_for
from test_workspace import CONFIGS

WATER = (720, 240)
DOOR = (512, 32)


def test_rules(work):
    flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "raylib", "json-c"], text=True).split()
    program = work / "office-cues"
    subprocess.run(["clang", "-std=c17", "-Wall", "-Wextra", "-Werror", str(FIXTURES / "office_cues.c"),
                    *(str(ROOT / "modules/office" / name) for name in ("office_map.c", "office_sim.c")),
                    "-I", str(ROOT / "modules/office"), "-o", str(program), *flags, "-lm"], check=True)
    subprocess.run([program], check=True)


class Sounds:
    """The sounds since the last check."""

    def __init__(self, office):
        self.office = office
        self.before = self.now()

    def now(self):
        return windows(self.office)["cues"]

    def heard(self):
        now = self.now()
        return {cue: count - self.before[cue] for cue, count in now.items() if count != self.before[cue]}

    def expect(self, *cues, timeout=5):
        """Wait for each of these cues. Then start to count again."""
        try:
            until(lambda: set(cues) <= set(self.heard()), f"sounds {cues}", timeout=timeout)
        except AssertionError as error:
            error.add_note(str(self.heard()))
            raise
        heard = self.heard()
        self.before = self.now()
        return heard


def test_windows(office):
    sounds = Sounds(office)
    assert not any(sounds.before.values()), sounds.before  # Nothing sounds at the start.

    def once(*cues):
        office.xdo("sleep", "0.2")
        heard = {cue: count for cue, count in sounds.expect(*cues).items() if cue.startswith("ui_") and cue != "ui_hover"}
        assert heard == {cue: 1 for cue in cues if cue.startswith("ui_") and cue != "ui_hover"}, heard
    click_at(office, CLOCK)
    state = settings(office, "open settings", open=True)
    once("clock_tick")
    move(office, center(state["sounds_row"]))
    once("ui_hover")
    click_at(office, center(state["sounds_row"]))
    once("ui_click")
    office.xdo("key", "Escape")
    once("ui_close")
    open_desk(office, desk_point(1), 1)
    once("ui_open")
    # A new employee needs a name.
    control = next(c for c in windows(office)["monitor"]["controls"] if c["name"] == "Hire")
    click_at(office, (control["x"], control["y"]))
    once("ui_error")
    close_desk(office)
    once("ui_close")
    click_at(office, DOOR)
    once("door_open")
    office.xdo("key", "Escape")
    once("ui_close")
    click_at(office, WATER)
    once("water_glug")


def test_agents(office):
    build = office.build
    sounds = Sounds(office)
    ada = hire(build, b"Ada", CONFIGS["pi"], desk=3)
    client = Mcp(build, 0, "pi")
    sounds.expect("agent_hire", "agent_unpack", timeout=WALK)
    office.at(ada, "lounge")

    open_bubble(office, ada)
    sounds.expect("ui_open")
    send(office, "hi")
    sounds.expect("ui_send")
    office.xdo("key", "Escape")
    sounds.expect("ui_close")
    until(lambda: not request(build, LIST).agent(ada).busy, "end of the reply")
    assert request(build, PROMPT, ada, prompt=b"hi").ok
    sounds.expect("speech_pop")

    until(lambda: not request(build, LIST).agent(ada).busy, "end of the reply")
    assert request(build, PROMPT, ada, prompt=HOLD).ok
    sounds.expect("desk_type", timeout=WALK)
    for tool, arguments, cue in (
        (TODO_CREATE, {"title": "Office task"}, "whiteboard_write"),
        (ATTACH_FILES, {"paths": ["notes.txt"]}, "printer_print"),
        (BACKGROUND_START, {"argv": ["true"]}, "server_beep"),
    ):
        client.tool(tool, arguments)
        assert sounds.expect(cue, timeout=WALK)[cue] == 1
    client.tool(ASK_USER, {"questions": [{"question": "Which color?", "allowFreeform": True}]})
    sounds.expect("alert_question")
    until(lambda: not request(build, LIST).agent(ada).busy, "turn ended by the question")
    question = request(build, GET, ada).question
    answers = (QuestionAnswer * 3)(QuestionAnswer(0, b"Blue"))
    until(lambda: request(build, ANSWER, ada, question_id=question.id, answers=answers).ok, "answer")
    until(lambda: not request(build, LIST).agent(ada).busy, "end of the answer")
    client.tool(BACKGROUND_START, {"argv": ["sleep", "3"]})
    sounds.expect("alert_hourglass")
    sounds.expect("alert_job_done", timeout=WALK)

    office.clear(TABLE)
    open_prop(office, TABLE, "Coffee table")
    press(office, "Call Break")
    sounds.expect("coffee_gather")

    # A reload keeps the room, and nothing in it is new.
    office.at(ada, "coffee table")
    start = len(office.log.read_text(errors="replace"))
    source = build.parent / MODULE
    publish(source, source.read_text() + "\n// reload\n")
    wait_for(office.app, office.log, f"{MODULE}: Activated generation 2", start)
    wait_for(office.app, office.log, "OFFICE: Loaded", start)
    office.xdo("sleep", "0.3")
    assert not {cue for cue, count in windows(office)["cues"].items() if count} - {"clock_tick"}, windows(office)["cues"]

    sounds = Sounds(office)
    assert request(build, PROMPT, ada, prompt=b"Exit for MCP revocation").ok
    sounds.expect("alert_error")
    # An away employee is off the floor. Return before testing the ordinary walk out.
    assert request(build, RETURN, ada).ok
    until(lambda: request(build, GET, ada).status == b"Ready", "employee returned")
    assert request(build, DELETE, ada).ok
    sounds.expect("agent_fire")
    sounds.expect("door_open", timeout=WALK)


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-cues-") as folder:
        test_rules(Path(folder))
    with office_window() as open_office, open_office() as office:
        test_windows(office)
        test_agents(office)
    print("PASS: Office sounds for windows, alerts, visits, the coffee table, new and fired employees, and a reload")


if __name__ == "__main__":
    main()
