"""The computer on an Office desk: hire, watch, edit, and fire agents with real clicks and typing."""

from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import re
from threading import Thread
import time

from test_chat import GET, LIST, PROMPT, RESET, request, until
from test_input_latch import slow_frame
from test_mcp import ASK_USER, BACKGROUND_START, SEND, Mcp
from test_office_sim import HARNESSES, HOLD, hire, office_window
from test_office_ui import POINTS, click, move, open_bubble, tap, tooltip, windows
from test_office_ui import shown as shown_window
from test_voice import PCM, PCM_PATH, TAIL, fake_recorder
from test_workspace import CONFIGS


def desk_point(desk):
    """The front of a desk at 1x."""
    return 80 + 160 * ((desk - 1) % 4), 180 + 160 * ((desk - 1) // 4)


DESK_1, DESK_2 = desk_point(1), desk_point(2)
STOP_AFTER_SEND = "0.5"  # STOP_AFTER_SEND_SECONDS. Stop ignores an earlier click after Send.
OUTSIDE = (40, 256)  # Left of the computer at 1x.
LABELS = {"pi": "Pi", "claude": "Claude Code", "agy": "AGY", "codex": "Codex", "copilot": "GitHub Copilot"}


LEVELS = {"pi": "Minimal", "claude": "Max", "agy": "XHigh", "codex": "Medium", "copilot": "Default"}  # Thinking levels.


def write_catalog(office):
    """The model list of Office, with the models that the fake CLIs accept."""
    folder = Path(office.env["XDG_STATE_HOME"]) / "clanker-office"
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    models = folder / "models.json"
    models.touch(mode=0o600)
    models.write_text(json.dumps({
        name: [{"id": config["model"].decode(), "label": f"Test {name}"}] for name, config in HARNESSES.items()}))


def monitor(office):
    return json.loads((office.build / "office-sim.json").read_text())["monitor"]


def shown(office, label, check):
    try:
        return until(lambda: (lambda state: state if check(state) else None)(monitor(office)), label)
    except AssertionError as error:
        error.add_note(json.dumps(monitor(office)))
        raise


def press(office, name, item=None, index=0):
    def find():
        found = [control for control in monitor(office)["controls"]
                 if control["name"] == name and (item is None or control.get("item") == item)]
        return found[index] if len(found) > index else None
    try:
        control = until(find, f"control {name} {item or ''}")
    except AssertionError as error:
        error.add_note(json.dumps(monitor(office)))
        raise
    move(office, (control["x"], control["y"]))
    office.xdo("sleep", "0.05")
    click(office)


def choose(office, name, item):
    press(office, name)
    press(office, "Choice", item)
    until(lambda: not any(control["name"] == "Choice" for control in monitor(office)["controls"]), "closed menu")


def write(office, name, text):
    press(office, name)
    office.xdo("key", "ctrl+a", "type", "--delay", "15", text)


def open_desk(office, point, desk):
    office.clear(point)
    move(office, point)
    office.xdo("sleep", "0.05")
    click(office)
    return shown(office, f"computer of desk {desk}", lambda state: state["desk"] == desk and state["controls"])


def close(office):
    office.xdo("key", "Escape")
    shown(office, "closed computer", lambda state: state["desk"] == 0)


def resize(office, width, height):
    """Resize the window and wait for the new layout. A click on an old position can close the computer."""
    controls = monitor(office)["controls"]
    office.xdo("windowsize", "--sync", office.window, str(width), str(height))
    shown(office, "new layout", lambda state: state["controls"] and state["controls"] != controls)


def agents(office):
    reply = request(office.build, LIST)
    return {agent.name.decode(): agent for agent in reply.agents[:reply.count]}


def ready(office, name):
    id = agents(office)[name].id
    until(lambda: request(office.build, GET, id).status == b"Ready", f"{name} ready")
    return id


def test_hire(office):
    """Every harness can be hired from the computer on a free desk."""
    write_catalog(office)
    # A free desk opens the hire form. It refuses a missing name.
    assert open_desk(office, DESK_1, 1)["agent"] == 0
    press(office, "Hire")
    shown(office, "missing name", lambda state: state["notice"] == "Enter a name.")
    write(office, "Name", "Ada")
    choose(office, "Harness", "Pi")
    press(office, "Avatar", "6")
    press(office, "Thinking", "Minimal")
    # The Office has its own prompts and skills.
    press(office, "Preset")
    state = shown(office, "presets", lambda state: any(control["name"] == "Choice" for control in state["controls"]))
    assert [control["item"] for control in state["controls"] if control["name"] == "Choice"] == [
        "Team Lead", "Engineer", "Reviewer"]
    press(office, "Choice", "Engineer")
    state = shown(office, "skills", lambda state: any(control["name"] == "Skill" for control in state["controls"]))
    assert {control["item"] for control in state["controls"] if control["name"] == "Skill"} == {
        "attachments", "background-jobs", "questions", "todos"}
    write(office, "Auto-compact at", "many")
    press(office, "Hire")
    shown(office, "wrong limit", lambda state: "token count" in state["notice"])
    write(office, "Auto-compact at", "90K")
    press(office, "Auto-claim to-dos")
    press(office, "Skill", "todos")
    office.screenshot("1-hire.png")
    press(office, "Hire")
    shown(office, "hired", lambda state: state["desk"] == 0)
    boss = agents(office)["Ada"]
    assert (boss.desk, boss.avatar, boss.parent_id, boss.provider, boss.thinking) == (1, 6, 0, b"pi", b"minimal")
    assert (boss.compact_threshold, boss.auto_claim_todos) == (90000, 1)
    ready(office, "Ada")

    for desk, (harness, label) in enumerate(list(LABELS.items())[1:], 2):
        open_desk(office, desk_point(desk), desk)
        write(office, "Name", harness)
        choose(office, "Harness", label)
        press(office, "Thinking", LEVELS[harness])
        choose(office, "Reports to", "Ada")
        press(office, "Hire")
        shown(office, "hired", lambda state: state["desk"] == 0)
        agent = agents(office)[harness]
        assert (agent.desk, agent.avatar, agent.parent_id, agent.provider) == (desk, desk, boss.id, harness.encode())
        ready(office, harness)
    office.screenshot("2-team.png")


def test_one_window(office):
    """A click outside an open bubble only closes it. The next click opens the computer."""
    for point, desk in ((DESK_1, 1), (desk_point(6), 6)):
        open_bubble(office, agents(office)["Ada"].id)
        move(office, point)
        office.xdo("sleep", "0.05")
        click(office)
        shown_window(office, "closed bubble", bubble=0)
        office.xdo("sleep", "0.2")
        assert monitor(office)["desk"] == 0, "the click also opened the computer"
        open_desk(office, point, desk)
        close(office)


def test_settings(office):
    """Edits keep the conversation. Name, look, and harness are locked, and the hierarchy cannot have a loop."""
    # The free desk has the same form. It shows where the locked rows are.
    open_desk(office, desk_point(8), 8)
    base = control(office, "Reports to")
    spots = [(spot["x"] - base["x"], spot["y"] - base["y"]) for spot in (
        control(office, "Name"), control(office, "Avatar", "2"), control(office, "Harness"))]
    close(office)
    team = agents(office)
    ada, claude = team["Ada"], team["claude"]
    assert open_desk(office, DESK_1, 1)["agent"] == ada.id
    press(office, "Settings")
    names = {control["name"] for control in shown(office, "settings", lambda state: any(
        control["name"] == "Save" for control in state["controls"]))["controls"]}
    assert not names & {"Name", "Avatar", "Harness"}, "locked"
    assert {"Reports to", "Model", "Thinking", "Preset", "Skill", "Fire..."} <= names
    press(office, "Reports to")
    choices = shown(office, "bosses", lambda state: any(control["name"] == "Choice" for control in state["controls"]))
    assert [control["item"] for control in choices["controls"]] == ["You (Boss)"], "everybody else is below Ada"
    office.xdo("key", "Escape")
    # The first Escape closed only the menu.
    # Clicks and typing do nothing on the locked rows.
    shown(office, "closed menu", lambda state: any(control["name"] == "Reports to" for control in state["controls"]))
    base = control(office, "Reports to")
    for x, y in spots:
        move(office, (base["x"] + x, base["y"] + y))
        office.xdo("sleep", "0.05")
        click(office)
        office.xdo("type", "--delay", "15", "Grace")
        assert not any(control["name"] == "Choice" for control in monitor(office)["controls"]), "no menu"
    write(office, "Auto-compact at", "80K")
    press(office, "Auto-claim to-dos")
    write(office, "Instructions", "Lead the team.")
    press(office, "Skill", "todos")
    office.screenshot("3-settings.png")
    pids = (office.build / "chat-cli-launches").read_text()
    press(office, "Save")
    shown(office, "saved", lambda state: state["notice"] == "Saved.")
    saved = agents(office)["Ada"]
    assert (saved.id, saved.avatar, saved.provider, saved.desk) == (ada.id, ada.avatar, ada.provider, 1)
    assert (saved.compact_threshold, saved.auto_claim_todos) == (80000, 0)
    assert (office.build / "chat-cli-launches").read_text() == pids, "no restart"
    close(office)

    open_desk(office, DESK_2, 2)
    press(office, "Settings")
    choose(office, "Reports to", "codex")
    press(office, "Save")
    shown(office, "saved", lambda state: state["notice"] == "Saved.")
    assert agents(office)["claude"].parent_id == team["codex"].id
    close(office)
    return ada.id, claude.id


def control(office, name, item=None):
    return next(control for control in monitor(office)["controls"]
                if control["name"] == name and (item is None or control.get("item") == item))


def chat(office, label, check):
    return shown(office, label, lambda state: check(state["chat"]))["chat"]


def press_row(office, title, index=-1):
    """Open or close a row of the conversation."""
    row = until(lambda: ([row for row in monitor(office)["chat"]["rows"] if row["title"] == title] or [None])[index], f"row {title}")
    move(office, (row["x"], row["y"]))
    office.xdo("sleep", "0.05")
    click(office)
    chat(office, f"changed row {title}", lambda chat: any(
        now["title"] == title and now["open"] != row["open"] for now in chat["rows"]))


def say(office, text):
    office.xdo("type", "--delay", "15", text)
    chat(office, "typed text", lambda chat: chat["draft"] == text)
    press(office, "Send")


def idle(office, id):
    until(lambda: not request(office.build, GET, id).agent(id).busy, "end of the turn")


def test_keys(office, boss):
    """1 to 8 open the computers from the room. An open window or bubble gets the digits as text."""
    for prefix in ("", "KP_"):
        for desk in range(1, 9):
            tap(office, f"{prefix}{desk}")
            state = shown(office, f"desk {prefix}{desk}", lambda state: state["desk"] == desk and state["controls"])
            assert state["agent"] == (boss if desk == 1 else 0)
            close(office)
    for modifier in ("ctrl", "alt", "super"):
        office.xdo("keydown", modifier, "sleep", "0.1", "keydown", "2", "sleep", "0.1", "keyup", "2", "sleep", "0.1", "keyup", modifier)
        office.xdo("sleep", "0.2")
        assert monitor(office)["desk"] == 0, modifier

    # The key that opens the computer is not text in its draft. The next digits are.
    tap(office, "1")
    shown(office, "computer", lambda state: state["desk"] == 1 and state["controls"])
    office.xdo("sleep", "0.2")
    assert monitor(office)["chat"]["draft"] == ""
    office.xdo("type", "--delay", "30", "234")
    chat(office, "digits in the draft", lambda chat: chat["draft"] == "234")
    assert monitor(office)["desk"] == 1
    # The keys of one slow frame keep their order, and their Ctrl and Shift.
    with slow_frame(office.app):
        office.xdo("key", "ctrl+a", "key", "5", "key", "shift+Return", "key", "6")
    chat(office, "keys of a slow frame", lambda chat: chat["draft"] == "5\n6")
    write_field(office, "")
    press(office, "Settings")
    write(office, "Auto-compact at", "80000")
    press(office, "Save")
    shown(office, "saved digits", lambda state: state["notice"] == "Saved." and state["desk"] == 1)
    assert agents(office)["Grace"].compact_threshold == 80000
    close(office)

    open_bubble(office, boss)
    office.xdo("type", "--delay", "30", "56")
    shown_window(office, "digits in the bubble", draft="56", bubble=boss)
    assert monitor(office)["desk"] == 0
    tap(office, "BackSpace", "BackSpace")
    shown_window(office, "empty bubble", draft="")
    tap(office, "Escape")
    shown_window(office, "closed bubble", bubble=0)

    move(office, POINTS["whiteboard"])
    office.xdo("sleep", "0.05")
    click(office)
    until(lambda: windows(office)["props"]["open"] == "Whiteboard", "open whiteboard")
    tap(office, "3")
    office.xdo("sleep", "0.2")
    assert windows(office)["props"]["open"] == "Whiteboard" and monitor(office)["desk"] == 0
    tap(office, "Escape")
    until(lambda: not windows(office)["props"]["open"], "closed whiteboard")


def test_activity(office, boss):
    """The computer shows the conversation, with a row for each tool call, and accepts prompts."""
    client = Mcp(office.build, 0, "pi")
    open_desk(office, DESK_1, 1)
    say(office, "Hello from the desk")
    # The prompt, the call, and the reply.
    chat(office, "reply", lambda chat: chat["messages"] >= 2 and chat["tools"] == 1 and chat["draft"] == "")
    idle(office, boss)
    title = monitor(office)["chat"]["rows"][-1]["title"]
    press_row(office, title)
    office.screenshot("4-activity.png")
    press_row(office, title)

    # A long run of calls is one row.
    say(office, "Make many calls")
    chat(office, "group", lambda chat: chat["tools"] == 7 and any(row["title"] == "Group" for row in chat["rows"]))
    idle(office, boss)
    press_row(office, "Group")
    office.screenshot("4-activity-group.png")
    press_row(office, "Group")

    # A background job is not here. It is at the server rack.
    before = monitor(office)["chat"]
    client.tool(BACKGROUND_START, {"argv": ["sleep", "60"]})
    office.xdo("sleep", "0.5")
    after = monitor(office)["chat"]
    assert (after["tools"], len(after["rows"])) == (before["tools"], len(before["rows"]))

    # Send is Stop during a turn, until there is text to send.
    say(office, HOLD.decode())
    shown(office, "Stop", lambda state: "Stop" in names(state) and "Send" not in names(state))
    office.screenshot("4-activity-stop.png")
    write_field(office, "Go left")
    shown(office, "Send", lambda state: "Send" in names(state) and "Stop" not in names(state))
    office.screenshot("4-activity-steer.png")
    write_field(office, "")
    office.xdo("sleep", STOP_AFTER_SEND)
    press(office, "Stop")
    idle(office, boss)

    # A question takes the place of the text field.
    assert request(office.build, PROMPT, boss, prompt=HOLD).ok
    client.tool(ASK_USER, {"questions": [{"question": "Which color?", "options": ["Red", "Blue"], "allowFreeform": True}]})
    chat(office, "question", lambda chat: chat["question"])
    idle(office, boss)
    office.screenshot("4-activity-question.png")
    tap(office, "Down", "Down")  # From the options to the text field.
    office.xdo("type", "--delay", "15", "Green")
    press(office, "Submit")
    chat(office, "answered question", lambda chat: not chat["question"])
    until(lambda: b"Green" in request(office.build, GET, boss).transcript, "answer")
    idle(office, boss)

    # The page and the window keep the unsent text.
    office.xdo("type", "--delay", "15", "Not sent")
    chat(office, "typed text", lambda chat: chat["draft"] == "Not sent")
    press(office, "Settings")
    press(office, "Activity")
    chat(office, "kept text", lambda chat: chat["draft"] == "Not sent")
    close(office)
    open_desk(office, DESK_1, 1)
    chat(office, "saved text", lambda chat: chat["draft"] == "Not sent")
    write_field(office, "")
    close(office)


def click_outside(office, point=OUTSIDE):
    move(office, point)
    office.xdo("sleep", "0.05")
    click(office)


def test_outside(office):
    """A click outside closes each page, but first an open menu. The room does not get the click."""
    def closed(label):
        shown(office, label, lambda state: state["desk"] == 0)
        office.xdo("sleep", "0.2")
        assert monitor(office)["desk"] == 0, "the click also opened another computer"

    open_desk(office, DESK_2, 2)
    click_outside(office, DESK_1)
    closed("closed hire form")

    # A drag that starts in the window does not close it.
    open_desk(office, DESK_2, 2)
    write(office, "Name", "Selected")
    name = control(office, "Name")
    move(office, (name["x"], name["y"]))
    office.xdo("mousedown", "1", "sleep", "0.1")
    move(office, OUTSIDE)
    office.xdo("sleep", "0.1", "mouseup", "1", "sleep", "0.2")
    assert monitor(office)["desk"] == 2, "the end of a selection closed the computer"

    press(office, "Reports to")
    shown(office, "open menu", lambda state: "Choice" in names(state))
    click_outside(office)
    shown(office, "closed menu", lambda state: "Choice" not in names(state))
    office.xdo("sleep", "0.2")
    assert monitor(office)["desk"] == 2, "the click closed more than the menu"
    click_outside(office)
    closed("closed hire form after the menu")

    open_desk(office, DESK_1, 1)
    office.xdo("type", "--delay", "15", "Not sent")
    chat(office, "typed text", lambda chat: chat["draft"] == "Not sent")
    click_outside(office, desk_point(5))
    closed("closed activity")
    open_desk(office, DESK_1, 1)
    chat(office, "saved text", lambda chat: chat["draft"] == "Not sent")
    write_field(office, "")
    press(office, "Settings")
    shown(office, "settings", lambda state: "Save" in names(state))
    click_outside(office)
    closed("closed settings")


def names(state):
    return [control["name"] for control in state["controls"]]


def write_field(office, text):
    """Replace the prompt."""
    office.xdo("key", "ctrl+a", "key", "BackSpace")
    if text:
        office.xdo("type", "--delay", "15", text)
    chat(office, "replaced text", lambda chat: chat["draft"] == text)


def test_microphone(office, clip):
    """Speech goes into the text field and is not sent."""
    open_desk(office, DESK_1, 1)
    messages = monitor(office)["chat"]["messages"]
    press(office, "Mic")
    chat(office, "spoken text", lambda chat: chat["recording"] and chat["draft"] == "hello world")
    office.screenshot("4-activity-recording.png")
    press(office, "Rec")
    chat(office, "last text", lambda chat: not chat["dictating"] and chat["draft"] == "hello world again")
    assert monitor(office)["chat"]["messages"] == messages
    # Enter during a recording stops it, and sends after the last text.
    write_field(office, "")
    press(office, "Mic")
    chat(office, "text before Enter", lambda chat: chat["recording"] and chat["draft"] == "send this")
    tap(office, "Return")
    chat(office, "sent dictation", lambda chat: not chat["dictating"] and chat["draft"] == "" and chat["messages"] > messages)
    assert b"You: send this now" in request(office.build, GET, 1).transcript
    # Closing the computer stops the recorder.
    press(office, "Mic")
    chat(office, "recording", lambda chat: chat["recording"])
    recorder = int(until(lambda: Path(f"{clip}.pid").exists() and Path(f"{clip}.pid").read_text(), "recorder"))
    close(office)
    until(lambda: not Path(f"/proc/{recorder}").exists(), "stopped recorder")


def test_fire(office, boss, claude):
    """Fire asks first, far from Save and Keep, and frees the desk."""
    open_desk(office, DESK_2, 2)
    press(office, "Settings")
    until(lambda: any(control["name"] == "Save" for control in monitor(office)["controls"]), "settings")
    fire, save = control(office, "Fire..."), control(office, "Save")
    assert save["left"] - fire["right"] > 400, "Fire is far from Save"
    press(office, "Fire...")
    shown(office, "confirmation", lambda state: any(control["name"] == "Keep" for control in state["controls"]))
    keep, confirm = control(office, "Keep"), control(office, "Yes, fire")
    assert confirm["left"] - keep["right"] > 60, "Keep is far from Yes, fire"
    assert confirm["left"] > fire["right"], "a double click on Fire does not confirm"
    press(office, "Keep")
    press(office, "Fire...")
    office.screenshot("5-fire.png")
    press(office, "Yes, fire")
    shown(office, "fired", lambda state: state["desk"] == 0)
    assert claude not in {agent.id for agent in agents(office).values()}
    assert open_desk(office, DESK_2, 2)["agent"] == 0, "the desk is free"
    close(office)
    # The first turn has the instructions of the agent, so the fake CLI cannot hold it.
    assert request(office.build, PROMPT, boss, prompt=b"First").ok
    until(lambda: b"First" in (reply := request(office.build, GET, boss)).transcript and not reply.agent(boss).busy, "first turn")
    # A busy agent stays, and the computer says why.
    assert request(office.build, PROMPT, boss, prompt=HOLD).ok
    until(lambda: agents(office)["Ada"].busy, "turn")
    open_desk(office, DESK_1, 1)
    press(office, "Settings")
    press(office, "Fire...")
    press(office, "Yes, fire")
    shown(office, "refused", lambda state: "Wait for the agent to stop" in state["notice"])
    press(office, "Activity")
    press(office, "Stop")
    idle(office, boss)
    press(office, "Settings")
    press(office, "Fire...")
    press(office, "Yes, fire")
    shown(office, "fired", lambda state: state["desk"] == 0)
    until(lambda: not office.workers(), "empty office")


def test_start(open_office):
    """All agents start with the Office. A small window and a model outside the list still work."""
    with open_office() as office:
        config = CONFIGS["pi"] | {"model": b"test/other-gpt"}
        hire(office.build, b"Sleeper", config)
        hire(office.build, b"Broken", CONFIGS["pi"])
    # A session ID that the CLI cannot resume.
    state_file, = (Path(office.env["XDG_STATE_HOME"]) / "clanker-office").glob("*/agents.json")
    state = json.loads(state_file.read_text())
    state["agents"][1]["session"] = ""
    state_file.write_text(json.dumps(state))
    with open_office() as office:
        ready(office, "Sleeper")
        # One agent that cannot start does not stop the others, and the reason is visible.
        reason = "Saved provider session ID is missing or invalid"
        assert reason in office.log.read_text(errors="replace")
        assert [agent.failed for agent in agents(office).values()] == [0, 1]
        tooltip(office, DESK_1, "Idle")
        tooltip(office, DESK_2, "Broken", "Away", "Manual Return", "harness could not start", reason)
        office.screenshot("8-failed-tooltip.png")
        open_desk(office, DESK_2, 2)
        office.screenshot("9-failed.png")
        # Clearing the bad session keeps the employee Away until Return.
        broken = agents(office)["Broken"].id
        assert request(office.build, RESET, broken).ok
        assert request(office.build, GET, broken).agent(broken).away
        press(office, "Return")
        ready(office, "Broken")
        close(office)
        tooltip(office, DESK_2, "Idle")
        launches = (office.build / "chat-cli-launches").read_text()
        open_desk(office, DESK_1, 1)
        press(office, "Settings")
        shown(office, "settings", lambda state: any(control["name"] == "Auto-compact at" for control in state["controls"]))
        resize(office, 640, 360)
        press(office, "Auto-compact at")
        office.screenshot("6-small.png")
        press(office, "Save")
        shown(office, "saved", lambda state: state["notice"] == "Saved.")
        agent = agents(office)["Sleeper"]
        assert agent.model == config["model"] and agent.running
        assert (office.build / "chat-cli-launches").read_text() == launches
        resize(office, 1920, 1080)
        press(office, "Auto-compact at")
        office.screenshot("7-large.png")


@contextmanager
def speech(*replies):
    """A speech-to-text service with fixed replies, and the settings that use it. A reply can be a function."""
    texts = iter(replies)

    class Speech(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_POST(self):
            self.rfile.read(int(self.headers["Content-Length"]))
            text = next(texts, "")
            text = text() if callable(text) else text
            self.send_response(200)
            self.end_headers()
            self.wfile.write(json.dumps({"text": text}).encode())

    with HTTPServer(("127.0.0.1", 0), Speech) as server:
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            yield {"url": f"http://127.0.0.1:{server.server_port}/inference", "model": "", "keyEnv": ""}
        finally:
            server.shutdown()
            thread.join()


def test_life():
    with office_window() as open_office, open_office() as office:
        test_hire(office)
        test_one_window(office)
        boss, claude = test_settings(office)
        test_fire(office, boss, claude)


def test_talk():
    with office_window() as open_office, open_office() as office:
        boss = hire(office.build, b"Grace", CONFIGS["pi"])
        until(lambda: office.workers(), "agent")
        test_keys(office, boss)
        test_activity(office, boss)
        test_outside(office)


def test_speech():
    clip = Path(os.environ[PCM_PATH])
    clip.write_bytes(PCM + TAIL)
    with office_window() as open_office, speech("hello world", "again", "send this", "now") as service, open_office() as office:
        settings = Path(office.env["XDG_STATE_HOME"]) / "clanker-office/voice.json"
        settings.parent.mkdir(mode=0o700, exist_ok=True)
        settings.write_text(json.dumps(service))
        settings.chmod(0o600)
        fake_recorder(Path(office.env["PATH"].split(os.pathsep)[0]))
        hire(office.build, b"Ada", CONFIGS["pi"])
        until(lambda: office.workers(), "agent")
        test_microphone(office, clip)


def test_times():
    """Messages and memos show their time, also after a restart. Old records have none."""
    with office_window() as open_office:
        with open_office() as office:
            boss = hire(office.build, b"Ada", CONFIGS["pi"])
            hire(office.build, b"Bob", CONFIGS["pi"], boss)
            ready(office, "Ada")
            ready(office, "Bob")
            start = int(time.time())
            Mcp(office.build, 1, "pi").tool(SEND, {"agent_id": boss, "message": "Memo for Ada"})
            until(lambda: b"Memo for Ada" in request(office.build, GET, boss).transcript, "memo")
            idle(office, boss)
            open_desk(office, DESK_1, 1)
            say(office, "What time is it?")
            chat(office, "sent text", lambda chat: chat["draft"] == "" and chat["messages"] >= 2)
            idle(office, boss)
            state = chat(office, "times", lambda chat: len(chat["times"]) >= 3)
            assert all(start <= at <= time.time() for at in state["times"]) and state["times"] == sorted(state["times"]), state
            assert re.fullmatch(r"(\w{3} \d\d, )?\d\d:\d\d", state["newest_time"]), state  # The date only after midnight.
            office.screenshot("10-times.png")
            move(office, (480, 250))
            office.xdo("click", "4", "click", "4", "click", "4")
            top = chat(office, "memo", lambda chat: chat["scroll"] == chat["scroll_limit"] and chat["times"])
            assert start <= top["times"][0] < state["times"][-1], top
            office.screenshot("10-times-memo.png")
            close(office)
        path, = (Path(office.env["XDG_STATE_HOME"]) / "clanker-office").glob("*/agents.json")
        saved = json.loads(path.read_text())
        old = int(time.time()) - 3 * 24 * 60 * 60
        for agent in saved["agents"]:
            # Only the last message keeps a time.
            text = re.sub("\x1f\\d+(?=\x1e|$)", "", agent["transcript"])
            assert "\x1f" not in text
            agent["transcript"] = f"{text}\x1f{old}"
        path.write_text(json.dumps(saved))
        with open_office() as office:
            ready(office, "Ada")
            open_desk(office, DESK_1, 1)
            state = chat(office, "saved times", lambda chat: len(chat["times"]) >= 3)
            assert state["times"] == [0] * (len(state["times"]) - 1) + [old], state
            assert state["newest_time"] == time.strftime("%b %d, %H:%M", time.localtime(old)), state
            office.screenshot("11-old-times.png")
            close(office)


def test_sleep():
    with office_window() as open_office:
        test_start(open_office)


def main():
    with TemporaryDirectory(prefix="clanker-speech-") as folder, ThreadPoolExecutor() as pool:
        os.environ[PCM_PATH] = str(Path(folder) / "clip.pcm")
        for part in [pool.submit(test_life), pool.submit(test_talk), pool.submit(test_speech), pool.submit(test_sleep), pool.submit(test_times)]:
            part.result()
    print("PASS: Office computer hires, chats, dictates, edits, and fires with all harnesses")


if __name__ == "__main__":
    main()
