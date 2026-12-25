"""Drag each scrollbar of the Office with a real pointer."""

from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re

from test_chat import GET, PROMPT, request, until
from test_mcp import ASK_USER, ATTACH_FILES, TODO_CREATE, Mcp
from test_office_directory import open_door, recent_file
from test_office_monitor import DESK_1, DESK_2, monitor, open_desk, resize
from test_office_monitor import close as close_desk, press as press_desk, shown as shown_desk
from test_office_props import PRINTER, WHITEBOARD, close, controls, open_prop, props, shown
from test_office_sim import HARNESSES, HOLD, hire, office_window
from test_office_ui import move
from test_workspace import CONFIGS

COUNT = 30  # Rows, more than each list shows.
BESIDE = 5  # From the end of the rows to the middle of their bar.


def drag(office, name, bar, position):
    """Drag a bar at (x, top, bottom). position is 0 at the start and grows to the end."""
    x, top, bottom = bar

    def reach(label, check):
        try:
            return until(lambda: (lambda at: [at] if check(at) else None)(position()), f"{name}: {label}")[0]
        except AssertionError as error:
            error.add_note(f"bar {bar}, position {position()}")
            raise

    middle = top + (bottom - top) // 5  # A long thumb has a short way.
    move(office, (x, top + 3))
    office.xdo("mousedown", "1", "sleep", "0.1")
    reach("start", lambda at: at == 0)
    # The drag goes on beside the bar.
    move(office, (x - 60, middle))
    half = reach("middle", lambda at: at > 0)
    office.screenshot(f"scroll-{name}.png")
    move(office, (x - 60, bottom + 30))
    last = reach("end", lambda at: at > half)
    office.xdo("mouseup", "1", "sleep", "0.1")
    move(office, (x, (top + bottom) // 2))
    office.xdo("sleep", "0.1")
    assert position() == last, f"{name}: no drag after the release"
    # A click on the track jumps there.
    move(office, (x, top + 3))
    office.xdo("mousedown", "1", "sleep", "0.1", "mouseup", "1")
    reach("click on the track", lambda at: at == 0)


def drag_rows(office, name, rows):
    """Drag the bar beside a list. The names of the rows have numbers. rows returns the visible ones."""
    def number(row):
        found = re.search(r"\d\d", row["item"])
        return int(found[0]) if found else COUNT  # Another row at the end of the list.
    shown_rows = rows()
    assert 1 < len(shown_rows) < COUNT, shown_rows
    first, half = number(shown_rows[0]), shown_rows[0]["height"] // 2
    right = max(row["right"] if "right" in row else row["left"] + row["width"] for row in shown_rows)
    drag(office, name, (right + BESIDE, shown_rows[0]["y"] - half + 1, shown_rows[-1]["y"] + half - 1),
         lambda: abs(number(rows()[0]) - first))


def desk_rows(office, name):
    return [control for control in monitor(office)["controls"] if control["name"] == name]


def test_form(office):
    open_desk(office, DESK_2, 2)
    press_desk(office, "Model")
    shown_desk(office, "models", lambda state: any(control["name"] == "Choice" for control in state["controls"]))
    drag_rows(office, "menu", lambda: desk_rows(office, "Choice"))
    office.xdo("key", "Escape")
    shown_desk(office, "closed menu", lambda state: any(control["name"] == "Skill" for control in state["controls"]))
    drag_rows(office, "skills", lambda: desk_rows(office, "Skill"))

    press_desk(office, "Instructions")
    for i in range(COUNT):
        office.xdo("type", "--delay", "5", f"line {i}")
        office.xdo("key", "Return")
    shown_desk(office, "long instructions", lambda state: state["prompt_row"] > 5)
    box = desk_rows(office, "Instructions")[0]
    half = box["height"] // 2
    drag(office, "instructions", (box["right"] - 5, box["y"] - half + 4, box["y"] + half - 4), lambda: monitor(office)["prompt_row"])

    # A small window scrolls the whole form.
    resize(office, 640, 388)
    x, y, width, height = shown_desk(office, "small form", lambda state: state["form"][2] < 640)["form"]
    drag(office, "form", (x + width - 3, y, y + height), lambda: monitor(office)["form_scroll"])
    resize(office, 960, 540)
    close_desk(office)


def test_computer(office, ada, client):
    for i in range(3):
        assert request(office.build, PROMPT, ada, prompt=f"Line {i}\n\n".encode() + b"- item\n" * 14).ok
        until(lambda: not request(office.build, GET, ada).agent(ada).busy, "long reply")

    def chat():
        return monitor(office)["chat"]

    def bar(name):
        x, y, width, height = chat()[name]
        return x + width - 3, y + 3, y + height - 3

    open_desk(office, DESK_1, 1)
    shown_desk(office, "long conversation", lambda state: state["chat"]["scroll_limit"])
    drag(office, "conversation", bar("bar"), lambda: chat()["scroll_limit"] - chat()["scroll"])
    for i in range(COUNT):
        office.xdo("type", "--delay", "5", f"line {i}")
        office.xdo("keydown", "shift", "sleep", "0.03", "key", "Return", "sleep", "0.03", "keyup", "shift")
    shown_desk(office, "long draft", lambda state: state["chat"]["draft_row"] > 5)
    drag(office, "message", bar("field"), lambda: chat()["draft_row"])

    assert request(office.build, PROMPT, ada, prompt=HOLD).ok
    client.tool(ASK_USER, {"questions": [{"question": "Which wall? " + "A long question scrolls. " * 60,
                                          "options": ["North", "South"], "allowFreeform": False}]})
    shown_desk(office, "question", lambda state: state["chat"]["question"] and state["chat"]["question_bar"][3])
    drag(office, "question", bar("question_bar"), lambda: chat()["question_scroll"])
    close_desk(office)


def test_lists(office, client):
    files = [office.build.parent / f"file-{i:02}.txt" for i in range(COUNT)]
    for path in files:
        path.write_text(path.name)
    for i in range(0, COUNT, 10):
        client.tool(ATTACH_FILES, {"paths": [str(path) for path in files[i:i + 10]]})
    for i in range(COUNT):
        client.tool(TODO_CREATE, {"title": f"Task {i:02}"})

    def prop_rows(name):
        return lambda: controls(props(office), name)

    open_prop(office, PRINTER, "Printer")
    detail = shown(office, "files", lambda state: len(controls(state, "File")) > 3)["detail"]
    # The button at the end of each row is beside the bar.
    detach = prop_rows("\u00d7 Detach")
    files_shown = prop_rows("File")
    drag_rows(office, "printer", lambda: [row | {"left": button["left"], "width": button["width"]}
                                          for row, button in zip(files_shown(), detach())])
    assert props(office)["detail"] == detail and len(files_shown()) > 3, "the drag clicks no row"
    close(office)
    open_prop(office, WHITEBOARD, "Whiteboard")
    shown(office, "to-dos", lambda state: len(controls(state, "To-do")) > 3)
    drag_rows(office, "whiteboard", prop_rows("To-do"))
    close(office)


def test_folders(office):
    home = office.build.parent
    (home / "many").mkdir()
    for i in range(COUNT):
        (home / f"many/team-{i:02}").mkdir()
    recent_file(office).write_text(json.dumps({"folders": [str(home)] + [f"/tmp/office-{i:02}" for i in range(COUNT)]}))
    open_door(office)
    state = shown(office, "recent offices", lambda state: len(controls(state, "Recent")) > 1)
    rows = controls(state, "Recent")
    right, half = rows[0]["left"] + rows[0]["width"], rows[0]["height"] // 2
    order = [home.name] + [f"office-{i:02}" for i in range(COUNT)]
    drag(office, "recent", (right + BESIDE, rows[0]["y"] - half, rows[-1]["y"] + half),
         lambda: order.index(controls(props(office), "Recent")[0]["item"]))
    office.xdo("key", "Escape")


def catalog(work, env):
    """Many models and skills."""
    folder = Path(env["XDG_STATE_HOME"]) / "clanker-office"
    folder.mkdir(mode=0o700, parents=True)
    models = folder / "models.json"
    models.touch(mode=0o600)
    models.write_text(json.dumps({name: [{"id": f"{config['model'].decode()}-{i}", "label": f"Model {i:02}"} for i in range(COUNT)]
                                  for name, config in HARNESSES.items()}))
    skills = Path(os.environ["XDG_CONFIG_HOME"]) / "clanker-office/skills"
    for i in range(COUNT - 6):  # The Office has some more. The limit is 32.
        skill = skills / f"a-{i:02}"
        skill.mkdir(parents=True)
        (skill / "SKILL.md").write_text(f"---\nname: a-{i:02}\ndescription: Test\n---\nText\n")


def run_desk():
    with office_window(catalog) as open_office, open_office() as office:
        test_form(office)


def run_agent():
    with office_window() as open_office, open_office() as office:
        ada = hire(office.build, b"Ada", CONFIGS["pi"])
        client = Mcp(office.build, 0, "pi")
        test_lists(office, client)
        test_computer(office, ada, client)
        test_folders(office)


def main():
    with ThreadPoolExecutor() as pool:
        for part in [pool.submit(run_desk), pool.submit(run_agent)]:
            part.result()
    print("PASS: drag of all scrollbars of the Office")


if __name__ == "__main__":
    main()
