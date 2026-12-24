"""The computer on an Office desk: hire, watch, edit, and fire agents with real clicks and typing."""

from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

from test_chat import GET, LIST, PROMPT, request, until
from test_mcp import BACKGROUND_START, SEND, TODO_CREATE, Mcp
from test_office_sim import HARNESSES, HOLD, hire, office_window
from test_office_ui import click, move, open_bubble
from test_office_ui import shown as shown_window
from test_workspace import CONFIGS

DESK_1, DESK_2 = (80, 180), (240, 180)  # The front of the desks at 1x.
LABELS = {"pi": "Pi", "claude": "Claude Code", "agy": "AGY", "codex": "Codex", "copilot": "GitHub Copilot"}


LEVELS = {"pi": "Minimal", "claude": "Max", "agy": "XHigh", "codex": "Medium", "copilot": "Default"}  # Thinking levels.


def write_catalog(office):
    """The model list of Clanker, with the models that the fake CLIs accept."""
    folder = Path(office.env["XDG_STATE_HOME"]) / "clanker"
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
    # Hold Ctrl for some frames. A shorter press can end before the window reads it.
    office.xdo("keydown", "ctrl", "sleep", "0.05", "key", "a", "sleep", "0.05", "keyup", "ctrl", "sleep", "0.05",
               "type", "--delay", "15", text)


def open_desk(office, point, desk):
    move(office, point)
    office.xdo("sleep", "0.05")
    click(office)
    return shown(office, f"computer of desk {desk}", lambda state: state["desk"] == desk and state["controls"])


def close(office):
    office.xdo("key", "Escape")
    shown(office, "closed computer", lambda state: state["desk"] == 0)


def agents(office):
    reply = request(office.build, LIST)
    return {agent.name.decode(): agent for agent in reply.agents[:reply.count]}


def ready(office, name):
    id = agents(office)[name].id
    until(lambda: request(office.build, GET, id).status == b"Ready", f"{name} ready")
    return id


def test_hire(office):
    """Every harness can be hired from the computer or the Hire button."""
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
        move(office, (35, 20))  # The Hire button takes the first free desk.
        office.xdo("sleep", "0.05")
        click(office)
        shown(office, f"hire at desk {desk}", lambda state: state["desk"] == desk and state["controls"])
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
    for point, desk in ((DESK_1, 1), ((35, 20), 6)):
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
    """Edits keep the conversation. The harness is locked, and the hierarchy cannot have a loop."""
    team = agents(office)
    ada, claude = team["Ada"], team["claude"]
    assert open_desk(office, DESK_1, 1)["agent"] == ada.id
    press(office, "Settings")
    names = {control["name"] for control in shown(office, "settings", lambda state: any(
        control["name"] == "Save" for control in state["controls"]))["controls"]}
    assert "Harness" not in names and {"Name", "Reports to", "Model", "Fire..."} <= names
    press(office, "Reports to")
    choices = shown(office, "bosses", lambda state: any(control["name"] == "Choice" for control in state["controls"]))
    assert [control["item"] for control in choices["controls"]] == ["Nobody (Boss)"], "everybody else is below Ada"
    office.xdo("key", "Escape")
    # The first Escape closed only the menu.
    write(office, "Name", "Grace")
    press(office, "Avatar", "2")
    press(office, "Skill", "todos")
    office.screenshot("3-settings.png")
    pids = (office.build / "chat-cli-launches").read_text()
    press(office, "Save")
    shown(office, "saved", lambda state: state["notice"] == "Saved.")
    grace = agents(office)["Grace"]
    assert (grace.id, grace.avatar, grace.desk, grace.compact_threshold, grace.auto_claim_todos) == (ada.id, 2, 1, 90000, 1)
    assert (office.build / "chat-cli-launches").read_text() == pids, "no restart"
    close(office)

    open_desk(office, DESK_2, 2)
    press(office, "Settings")
    choose(office, "Reports to", "codex")
    press(office, "Save")
    shown(office, "saved", lambda state: state["notice"] == "Saved.")
    assert agents(office)["claude"].parent_id == team["codex"].id
    close(office)
    return grace.id, claude.id


def test_activity(office, boss):
    """The computer shows tool calls, jobs, and their output while the agent works."""
    client = Mcp(office.build, 0, "pi")
    open_desk(office, DESK_1, 1)
    assert request(office.build, PROMPT, boss, prompt=HOLD).ok
    client.tool(TODO_CREATE, {"title": "Watch the screen"})
    first = client.tool(BACKGROUND_START, {"argv": ["sh", "-c", "echo hello from the job; sleep 60"]})["job_id"]
    shown(office, "tool calls and job", lambda state: state["tools"] >= 1 and state["jobs"] == 1)
    press(office, "Tool")
    shown(office, "details of a call", lambda state: ", done" in state["detail"] or ", running" in state["detail"])
    press(office, "Job")
    shown(office, "job output", lambda state: f"Job #{first}, running" in state["detail"] and "hello from the job" in state["detail"])
    office.screenshot("4-activity.png")
    press(office, "Stop job")
    shown(office, "stopped job", lambda state: f"Job #{first}, stopped" in state["detail"])
    until(lambda: agents(office)["Grace"].busy, "turn")
    press(office, "Cancel turn")
    until(lambda: not agents(office)["Grace"].busy, "cancelled turn", timeout=15)
    press(office, "Remove job")
    shown(office, "removed job", lambda state: state["jobs"] == 0)
    close(office)


def test_fire(office, boss, claude):
    """Fire asks first, names the agents below, and frees the desks."""
    open_desk(office, DESK_2, 2)
    press(office, "Settings")
    press(office, "Fire...")
    press(office, "Keep")
    press(office, "Fire...")
    office.screenshot("5-fire.png")
    press(office, "Yes, fire")
    shown(office, "fired", lambda state: state["desk"] == 0)
    assert claude not in {agent.id for agent in agents(office).values()}
    assert open_desk(office, DESK_2, 2)["agent"] == 0, "the desk is free"
    close(office)
    # A busy agent stays, and the computer says why.
    assert request(office.build, PROMPT, boss, prompt=HOLD).ok
    until(lambda: agents(office)["Grace"].busy, "turn")
    open_desk(office, DESK_1, 1)
    press(office, "Settings")
    press(office, "Fire...")
    press(office, "Yes, fire")
    shown(office, "refused", lambda state: "Wait for the agent to stop" in state["notice"])
    press(office, "Activity")
    press(office, "Cancel turn")
    until(lambda: not agents(office)["Grace"].busy, "cancelled turn", timeout=15)
    press(office, "Settings")
    press(office, "Fire...")
    press(office, "Yes, fire")
    shown(office, "fired", lambda state: state["desk"] == 0)
    until(lambda: not office.workers(), "empty office")


def test_stopped(open_office):
    """Opening the computer does not start a stopped agent. A small window and a model outside the list still work."""
    with open_office() as office:
        config = CONFIGS["pi"] | {"model": b"test/other-gpt"}
        hire(office.build, b"Sleeper", config)
    with open_office() as office:
        until(lambda: office.workers(), "agent")
        launches = (office.build / "chat-cli-launches").read_text()
        open_desk(office, DESK_1, 1)
        press(office, "Settings")
        office.xdo("windowsize", "--sync", office.window, "640", "360")
        press(office, "Name")
        office.screenshot("6-small.png")
        press(office, "Save")
        shown(office, "saved", lambda state: state["notice"] == "Saved.")
        agent = agents(office)["Sleeper"]
        assert agent.model == config["model"] and not agent.running
        assert (office.build / "chat-cli-launches").read_text() == launches
        office.xdo("windowsize", "--sync", office.window, "1920", "1080")
        press(office, "Name")
        office.screenshot("7-large.png")


def test_life():
    with office_window() as open_office, open_office() as office:
        test_hire(office)
        test_one_window(office)
        boss, claude = test_settings(office)
        test_activity(office, boss)
        test_fire(office, boss, claude)


def test_sleep():
    with office_window() as open_office:
        test_stopped(open_office)


def main():
    with ThreadPoolExecutor() as pool:
        for part in [pool.submit(test_life), pool.submit(test_sleep)]:
            part.result()
    print("PASS: Office computer hires, shows work, edits, and fires with all harnesses")


if __name__ == "__main__":
    main()
