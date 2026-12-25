"""The windows behind the whiteboard, the printer, and the server rack, with real clicks and real agent tool calls."""

import json
import os
from pathlib import Path
import re
import struct
import sys
import time
from tempfile import TemporaryDirectory
from unittest.mock import patch
import zlib

from test_chat import GET, LIST, RESET, request, until
from test_mcp import (
    ATTACH_FILES, BACKGROUND_DELETE, BACKGROUND_LIST, BACKGROUND_OUTPUT, BACKGROUND_START, BACKGROUND_STOP, LIST_AGENTS,
    PREVIEW_FILE, TODO_CREATE, TODO_DELETE, TODO_GET, TODO_LIST, TODO_UPDATE, Mcp, launches,
)
from test_office_sim import MODULE, hire, office_window
from test_office_theme import DEFAULT, GREEN, RETRO, center, click_at, colors, open_clock, settings
from test_office_ui import HEIGHT, POINTS, WHEEL_UP, move, open_bubble, tap, tooltip, windows
from test_reload import publish, wait_for
from test_workspace import CONFIGS

WHITEBOARD, RACK, PRINTER = POINTS["whiteboard"], POINTS["server rack"], (704, 80)
PRESENTED, DAY = "presentedFiles", 24 * 60 * 60
TIME = r"[A-Z][a-z]{2} \d\d, \d\d:\d\d"  # Such as "Dec 24, 14:32".
DETACH, DELETE, STOP = "\u00d7 Detach", "\u00d7 Delete", "Stop"


def props(office):
    return windows(office)["props"]


def shown(office, label, check):
    try:
        return until(lambda: (lambda state: state if check(state) else None)(props(office)), label)
    except AssertionError as error:
        error.add_note(json.dumps(props(office)))
        raise


def controls(state, name, item=None):
    return [control for control in state["controls"] if control["name"] == name and item in (None, control["item"])]


def press(office, name, item=None, index=0):
    state = shown(office, f"control {name} {item or ''}", lambda state: controls(state, name, item))
    control = controls(state, name, item)[index]
    click_at(office, (control["x"], control["y"]))


def write(office, name, text):
    press(office, name)
    office.xdo("keydown", "ctrl", "sleep", "0.05", "key", "a", "sleep", "0.05", "keyup", "ctrl", "sleep", "0.05",
               "type", "--delay", "15", text)


def open_prop(office, point, name):
    office.clear(point)
    click_at(office, point)
    return shown(office, f"open {name}", lambda state: state["open"] == name and state["controls"])


def close(office):
    tap(office, "Escape")
    shown(office, "closed window", lambda state: not state["open"])


def tasks(client):
    return {task["title"]: task for task in client.tool(TODO_LIST, {})["tasks"]}


def task(client, label, title, **fields):
    """The to-do that an agent sees."""
    def check():
        found = tasks(client).get(title)
        return found if found and all(found.get(key) == value for key, value in fields.items()) else None
    try:
        return until(check, label)
    except AssertionError as error:
        error.add_note(str(tasks(client)))
        raise


def test_whiteboard(office, ada, client):
    state = open_prop(office, WHITEBOARD, "Whiteboard")
    assert not controls(state, "To-do") and not controls(state, "Add")
    # Escape, X, and a click outside close the window. The room does not get that click.
    close(office)
    open_prop(office, WHITEBOARD, "Whiteboard")
    press(office, "X")
    shown(office, "closed by X", lambda state: not state["open"])
    open_prop(office, WHITEBOARD, "Whiteboard")
    click_at(office, (2, 2))
    shown(office, "closed by a click outside", lambda state: not state["open"])

    # Add a to-do with all fields, and one with only the keyboard.
    open_prop(office, WHITEBOARD, "Whiteboard")
    press(office, "New to-do")
    shown(office, "form", lambda state: controls(state, "Title"))
    office.xdo("type", "--delay", "15", "Paint the wall")
    write(office, "Description", "Use blue")
    press(office, "Status", "Blocked")
    press(office, "Assignee", "Ada")
    press(office, "Add")
    wall = task(client, "added to-do", "Paint the wall", status="blocked", assigned_to=ada)["id"]
    assert client.tool(TODO_GET, {"id": wall})["description"] == "Use blue"
    press(office, "Add subtask")
    # The form of the parent has a title too. Only the new form can be discarded.
    shown(office, "subtask form", lambda state: controls(state, "Discard"))
    office.xdo("type", "--delay", "15", "Buy paint")
    tap(office, "Return")
    paint = task(client, "subtask", "Buy paint", status="pending", parent_id=wall)
    assert "assigned_to" not in paint

    # A change of an agent shows, and does not replace what the user types.
    write(office, "Title", "Buy blue paint")
    client.tool(TODO_UPDATE, {"id": paint["id"], "description": "Two cans", "status": "in_progress"})
    press(office, "To-do", "Paint the wall")
    shown(office, "unsaved text", lambda state: "Save or discard" in state["notice"])
    office.screenshot("props-whiteboard.png")
    # The text stays when the window closes.
    close(office)
    tooltip(office, WHITEBOARD, "Buy paint", "In progress")
    open_prop(office, WHITEBOARD, "Whiteboard")
    press(office, "Save")
    saved = task(client, "saved title", "Buy blue paint", status="in_progress")
    assert client.tool(TODO_GET, {"id": saved["id"]})["description"] == "Two cans"
    write(office, "Title", "Nothing")
    press(office, "Discard")
    shown(office, "discarded", lambda state: controls(state, "Delete..."))
    assert "Buy blue paint" in tasks(client)

    # The box in the list finishes a to-do and opens it again.
    press(office, "Mark", "Buy blue paint")
    task(client, "finished", "Buy blue paint", status="completed")
    press(office, "Mark", "Buy blue paint")
    task(client, "open again", "Buy blue paint", status="pending")

    # A finished to-do takes no new subtasks. The form keeps the text.
    press(office, "To-do", "Paint the wall")
    press(office, "Status", "Completed")
    press(office, "Save")
    task(client, "finished parent", "Paint the wall", status="completed")
    press(office, "Add subtask")
    shown(office, "subtask form", lambda state: controls(state, "Discard"))
    office.xdo("type", "--delay", "15", "Too late")
    press(office, "Add")
    shown(office, "refused subtask", lambda state: "completed or cancelled" in state["notice"])
    office.screenshot("props-refused.png")
    assert "Too late" not in tasks(client)
    client.tool(TODO_UPDATE, {"id": wall, "status": "blocked"})
    press(office, "Add")
    task(client, "subtask after the parent is open", "Too late", parent_id=wall)

    # Deletion asks first. Escape is a No.
    press(office, "To-do", "Paint the wall")
    press(office, "Delete...")
    shown(office, "question", lambda state: controls(state, "Yes, delete"))
    tap(office, "Escape")
    shown(office, "no deletion", lambda state: state["open"] and controls(state, "Delete..."))
    press(office, "Delete...")
    press(office, "Yes, delete")
    until(lambda: not tasks(client), "deleted with the subtask")
    client.tool(TODO_CREATE, {"title": "From an agent"})
    shown(office, "to-do of an agent", lambda state: controls(state, "To-do", "From an agent"))
    close(office)


def test_filter(office, client):
    """The filter changes only the list on the whiteboard, not the to-dos."""
    def create(title, **fields):
        return client.tool(TODO_CREATE, {"title": title, **fields})["id"]

    shipped = create("Shipped", status="blocked")
    create("Below shipped", parent_id=shipped, status="blocked")
    client.tool(TODO_UPDATE, {"id": shipped, "status": "completed"})
    dropped, last = create("Dropped", status="cancelled"), create("Last one", status="blocked")
    before = client.tool(TODO_LIST, {})["tasks"]

    def rows(state):
        return {control["item"] for control in controls(state, "To-do")}

    open_prop(office, WHITEBOARD, "Whiteboard")
    # The filter does not drop the text of a to-do that it hides.
    press(office, "To-do", "Shipped")
    write(office, "Title", "Shipped today")
    press(office, "Hide completed")
    state = shown(office, "unsaved text", lambda state: "Save or discard" in state["notice"])
    assert controls(state, "Hide completed") and "Shipped" in rows(state)
    press(office, "Discard")
    press(office, "Hide completed")
    state = shown(office, "hidden to-dos", lambda state: controls(state, "Show completed"))
    state = shown(office, "rows without completed to-dos", lambda state: "Shipped" not in rows(state))
    assert "Below shipped" not in rows(state) and {"Dropped", "Last one"} <= rows(state)
    assert not controls(state, "Title"), "the hidden to-do is no longer selected"
    # The filter stays after a click on a row and after the window closes.
    press(office, "To-do", "Last one")
    shown(office, "form with the filter", lambda state: controls(state, "Title") and controls(state, "Show completed"))
    close(office)
    state = open_prop(office, WHITEBOARD, "Whiteboard")
    assert controls(state, "Show completed") and "Shipped" not in rows(state)
    office.screenshot("props-filter.png")
    assert client.tool(TODO_LIST, {})["tasks"] == before
    # A to-do that the user completes goes away, but its form stays.
    press(office, "Mark", "Last one")
    state = shown(office, "completed to-do", lambda state: "Last one" not in rows(state))
    assert controls(state, "Title")
    press(office, "Show completed")
    shown(office, "all to-dos", lambda state: {"Shipped", "Below shipped", "Dropped", "Last one"} <= rows(state))
    for id in (shipped, dropped, last):
        client.tool(TODO_DELETE, {"id": id, "recursive": True})
    shown(office, "deleted to-dos", lambda state: not {"Shipped", "Dropped", "Last one"} & rows(state))
    close(office)


def next_second():
    """The lists sort by the time in seconds."""
    second = int(time.time())
    while int(time.time()) == second:
        time.sleep(0.02)


def job_order(office, clients):
    """Active jobs first, and the last start first in both groups, across all agents."""
    ada, bob = clients
    jobs = []
    for client, argv in ((ada, ["true", "1"]), (bob, ["sleep", "301"]), (ada, ["sleep", "302"]), (bob, ["true", "2"])):
        next_second()
        jobs.append((client, client.tool(BACKGROUND_START, {"argv": argv})["job_id"]))
    names = ["sleep 302", "sleep 301", "true 2", "true 1"]
    shown(office, "jobs by time", lambda state: [control["item"] for control in controls(state, "Job")] == names)
    office.screenshot("props-rack-order.png")
    for client, id in jobs[1:3]:
        client.tool(BACKGROUND_STOP, {"job_id": id})
    # Without active jobs, the starts decide.
    names = ["true 2", "sleep 302", "sleep 301", "true 1"]
    shown(office, "finished jobs by time", lambda state: [control["item"] for control in controls(state, "Job")] == names)
    for client, id in jobs:
        client.tool(BACKGROUND_DELETE, {"job_id": id})


def test_rack(office, clients):
    ada, bob = clients
    open_prop(office, RACK, "Server rack")
    shown(office, "no jobs", lambda state: not controls(state, "Job"))
    job_order(office, clients)
    shown(office, "no jobs again", lambda state: not controls(state, "Job"))
    script = "import time\nfor i in range(400): print('line', i, flush=True)\ntime.sleep(1)\nprint('late', flush=True)\ntime.sleep(300)"
    ada.tool(BACKGROUND_START, {"argv": [sys.executable, "-c", script]})
    bob.tool(BACKGROUND_START, {"argv": [sys.executable, "-c", "print('bob was here'); raise SystemExit(3)"]})
    # The active job is first and selected. Its output is live.
    shown(office, "live output", lambda state: len(controls(state, "Job")) == 2 and "late" in state["detail"])
    assert re.fullmatch(f"Started {TIME}", props(office)["facts"]), props(office)
    office.screenshot("props-rack.png")
    finished = shown(office, "finished job", lambda state: controls(state, DELETE))
    assert len(controls(finished, STOP)) == 1
    tap(office, "Down")
    state = shown(office, "job of the other agent", lambda state: "bob was here" in state["detail"] and "late" not in state["detail"])
    assert re.fullmatch(f"Started {TIME}, ended {TIME}", state["facts"]), state
    office.screenshot("props-rack-ended.png")
    press(office, DELETE)
    until(lambda: not bob.tool(BACKGROUND_LIST, {})["jobs"], "deleted job")
    press(office, STOP)
    shown(office, "stopped job", lambda state: controls(state, DELETE) and not controls(state, STOP))
    assert ada.tool(BACKGROUND_LIST, {})["jobs"][0]["state"] == "cancelled"
    close(office)
    office.clear(RACK)
    lines = tooltip(office, RACK, "Ada, stopped")
    assert any(re.match(r"Ada, stopped, \d+\.\ds: ", line) for line in lines), lines
    open_prop(office, RACK, "Server rack")
    press(office, DELETE)
    shown(office, "empty rack", lambda state: not controls(state, "Job"))
    close(office)
    tooltip(office, RACK, "No jobs")


def png(path, width, height):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + bytes((x * 255 // width, y * 255 // height, 90)[i] for x in range(width) for i in range(3)) for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def drag_preview(office):
    """The scrollbar of the preview follows the pointer, also outside the window."""
    view = controls(props(office), "Preview")[0]
    bar = view["left"] + view["width"] - 5
    top, bottom = view["y"] - view["height"] // 2, view["y"] + view["height"] // 2
    move(office, (bar, top + 6))
    office.xdo("mousedown", "1", "sleep", "0.1")
    assert props(office)["scroll"] == 0
    move(office, (bar, view["y"]))
    half = shown(office, "half of the text", lambda state: state["scroll"] > 50)["scroll"]
    office.screenshot("props-printer-drag.png")
    move(office, (5, HEIGHT - 5))
    last = shown(office, "end of the text", lambda state: state["scroll"] > 1.8 * half)["scroll"]
    move(office, (5, 5))
    shown(office, "start of the text", lambda state: state["scroll"] == 0)
    office.xdo("mouseup", "1", "sleep", "0.1")
    move(office, (bar, view["y"]))
    office.xdo("sleep", "0.1")
    state = props(office)
    assert state["scroll"] == 0 and state["open"] == "Printer", state
    click_at(office, (bar, bottom - 4))  # A click on the track jumps there.
    shown(office, "jump to the end", lambda state: state["scroll"] == last)
    office.xdo("click", WHEEL_UP)
    shown(office, "wheel", lambda state: 0 < state["scroll"] < last)


def file_kinds(office, ada, folder):
    """The side panel names the type of the file and the time when the agent presented it."""
    kinds = {"page.html": "Web page", "drawing.svg": "Image", "clip.mp4": "Video", "bell.wav": "Sound", "notes.txt": "Text",
             "paper.pdf": "PDF", "table.csv": "Data", "tool.py": "Code", "source.zip": "Archive", "blob.bin": "File"}
    files = [folder / name for name in kinds]
    for path in files:
        path.write_text("Example\n")
    before = int(time.time()) // 60 * 60
    ada.tool(ATTACH_FILES, {"paths": [str(path) for path in files]})
    for name, kind in kinds.items():
        press(office, "File", name)
        state = shown(office, f"type of {name}", lambda state: state["facts"].startswith(f"{kind}, presented "))
        assert re.fullmatch(f"{kind}, presented {TIME}", state["facts"]), state
        shown_at = time.strptime(f"{time.localtime().tm_year} {state['facts'].split('presented ')[1]}", "%Y %b %d, %H:%M")
        assert before <= time.mktime(shown_at) <= time.time(), state
    office.screenshot("props-printer-kinds.png")
    for path in files:
        path.unlink()
    shown(office, "list without the examples", lambda state: not set(kinds) & {control["item"] for control in controls(state, "File")})


def test_printer(office, clients, folder):
    ada, bob = clients
    tooltip(office, PRINTER, "Printer", "files of all agents")
    open_prop(office, PRINTER, "Printer")
    shown(office, "no files", lambda state: not controls(state, "File"))
    # The project of the test is also in the temporary folder. Its files are not temporary.
    report, picture, lost = office.build.parent / "report.md", folder / "picture.png", folder / "lost.txt"
    report.write_text("# Report\n" + "".join(f"Line {i}\n" for i in range(200)))
    png(picture, 120, 80)
    ada.tool(ATTACH_FILES, {"paths": [str(report), str(picture)]})
    ada.tool(ATTACH_FILES, {"paths": [str(report)]})
    next_second()
    bob.tool(PREVIEW_FILE, {"path": str(picture)})
    state = shown(office, "files of both agents", lambda state: len(controls(state, "File")) == 3)
    # Newest first across all agents, and each file once for each agent.
    assert [control["item"] for control in controls(state, "File")] == ["picture.png", "report.md", "picture.png"]
    press(office, "File", "report.md")
    shown(office, "text", lambda state: state["detail"].startswith("# Report"))
    office.screenshot("props-printer-text.png")
    drag_preview(office)
    press(office, "File", "picture.png")
    shown(office, "image", lambda state: state["image"] == 120)
    office.screenshot("props-printer-image.png")
    # Detach removes one entry of one agent. The file stays on the disk.
    press(office, DETACH, "report.md")
    state = shown(office, "detached report", lambda state: not controls(state, "File", "report.md"))
    assert len(controls(state, "File", "picture.png")) == 2 and state["notice"] == "", state
    assert report.is_file()
    press(office, DETACH, "picture.png", 1)  # The entry of Ada. Bob presented it later.
    shown(office, "one entry", lambda state: len(controls(state, "File")) == 1 and state["image"] == 120)
    office.screenshot("props-printer-detach.png")
    close(office)
    open_prop(office, PRINTER, "Printer")
    assert len(controls(props(office), "File")) == 1, "still detached"
    # A file that the agent presents again is back at the top, and its other files are not.
    next_second()
    ada.tool(ATTACH_FILES, {"paths": [str(report)]})
    shown(office, "attached again", lambda state: [control["item"] for control in controls(state, "File")] == ["report.md", "picture.png"])
    press(office, "File", "picture.png")
    shown(office, "image of Bob", lambda state: state["image"] == 120)
    opened = folder / "opened"
    press(office, "Open")
    until(lambda: opened.exists() and opened.read_text() == str(picture), "opened in the default application")
    # A project file that is gone stays, and has no Open button.
    press(office, "File", "report.md")
    report.unlink()
    shown(office, "missing file", lambda state: not state["detail"] and not controls(state, "Open"))
    # A temporary file that is gone leaves the list, also while it is open.
    lost.write_text("Lost")
    ada.tool(ATTACH_FILES, {"paths": [str(lost)]})
    press(office, "File", "lost.txt")
    shown(office, "temporary file", lambda state: state["detail"] == "Lost")
    lost.unlink()
    state = shown(office, "lost temporary file", lambda state: not controls(state, "File", "lost.txt"))
    assert [control["item"] for control in controls(state, "File")] == ["report.md", "picture.png"], state
    lost.write_text("Found")
    ada.tool(ATTACH_FILES, {"paths": [str(lost)]})
    press(office, "File", "lost.txt")
    shown(office, "temporary file again", lambda state: state["detail"] == "Found")
    press(office, DETACH, "lost.txt")
    shown(office, "detached temporary file", lambda state: not controls(state, "File", "lost.txt"))
    file_kinds(office, ada, folder)
    close(office)


def test_danger(office, ids, clients):
    """In each theme, the buttons that remove something are red. A click next to a button does nothing."""
    ada, bob = clients
    running = ada.tool(BACKGROUND_START, {"argv": ["sleep", "300"]})["job_id"]
    finished = bob.tool(BACKGROUND_START, {"argv": ["true"]})["job_id"]

    def answered():
        """The end of the job starts a turn, and its reply makes a popup that can cover a prop."""
        reply = request(office.build, GET, ids[1])
        return f"Clanker background job #{finished} ".encode() in reply.transcript and not reply.agent(ids[1]).busy
    until(answered, "reply to the end of the job")
    office.xdo("sleep", "0.3")  # Let the popup come up. open_prop waits for its end.
    for theme in (GREEN, RETRO, DEFAULT):
        click_at(office, center(open_clock(office)["themes"][theme]))
        settings(office, theme, theme=theme)
        tap(office, "Escape")
        settings(office, "closed settings", open=False)
        palette = colors(office, theme)
        for point, window, row, labels in ((RACK, "Server rack", "Job", (STOP, DELETE)), (PRINTER, "Printer", "File", (DETACH,))):
            open_prop(office, point, window)
            move(office, (5, 5))
            for label in labels:
                state = shown(office, f"red {label}", lambda state: controls(state, label) and all(
                    button["fill"] == palette["danger"] for button in controls(state, label)))
                button = controls(state, label)[0]
                rows = len(controls(state, row))
                click_at(office, (button["left"] - 3, button["y"]))
                office.xdo("sleep", "0.2")
                state = props(office)
                assert len(controls(state, row)) == rows and state["open"] == window and not state["notice"], state
                move(office, (button["x"], button["y"]))
                shown(office, f"solid {label}", lambda state: controls(state, label)[0]["fill"] == palette["danger_solid"])
                office.screenshot(f"danger-{theme}-{label.split()[-1].lower()}.png")
            close(office)
    # A large window has larger buttons in the same style.
    open_prop(office, RACK, "Server rack")
    office.xdo("windowsize", "--sync", office.window, "1920", "1080")
    move(office, (5, 5))
    shown(office, "large buttons", lambda state: state["controls"][0]["x"] > 960 and controls(state, DELETE)[0]["fill"] == palette["danger"])
    office.screenshot("danger-large.png")
    office.xdo("windowsize", "--sync", office.window, "960", "540")
    close(office)
    ada.tool(BACKGROUND_STOP, {"job_id": running})
    until(lambda: ada.tool(BACKGROUND_LIST, {})["jobs"][0]["state"] == "cancelled", "stopped job")
    ada.tool(BACKGROUND_DELETE, {"job_id": running})
    bob.tool(BACKGROUND_DELETE, {"job_id": finished})


def test_windows(office, ada):
    """One window at a time, and a reload closes it."""
    open_bubble(office, ada)
    click_at(office, WHITEBOARD)
    until(lambda: not windows(office)["bubble"], "closed bubble")
    open_prop(office, WHITEBOARD, "Whiteboard")
    click_at(office, RACK)  # A click outside only closes the window.
    shown(office, "closed whiteboard", lambda state: not state["open"])
    office.xdo("sleep", "0.2")
    assert not props(office)["open"]
    open_prop(office, RACK, "Server rack")
    source = office.build.parent / MODULE
    start = len(office.log.read_text(errors="replace"))
    publish(source, source.read_text() + "\n// reload\n")
    wait_for(office.app, office.log, f"{MODULE}: Activated generation 2", start)
    wait_for(office.app, office.log, "OFFICE: Loaded", start)
    shown(office, "closed by a reload", lambda state: not state["open"])
    open_prop(office, WHITEBOARD, "Whiteboard")
    shown(office, "to-do after a reload", lambda state: controls(state, "To-do", "From an agent"))
    close(office)
    open_prop(office, PRINTER, "Printer")
    shown(office, "files after a reload", lambda state: len(controls(state, "File")) == 2)
    close(office)


def test_restart(office, ada, picture):
    """Detached files stay away after a restart. A new conversation forgets them."""
    until(lambda: (team := request(office.build, LIST)).count == 2 and all(
        request(office.build, GET, agent.id).status == b"Ready" for agent in team.agents[:2]), "agents ready")
    open_prop(office, PRINTER, "Printer")
    state = shown(office, "files after a restart", lambda state: controls(state, "File"))
    assert [control["item"] for control in controls(state, "File")] == ["report.md", "picture.png"]
    index = len(launches(office.build))
    assert request(office.build, RESET, ada).ok
    shown(office, "new conversation", lambda state: [control["item"] for control in controls(state, "File")] == ["picture.png"])
    Mcp(office.build, index, "pi").tool(ATTACH_FILES, {"paths": [str(picture)]})
    shown(office, "first file of the new conversation", lambda state: len(controls(state, "File", "picture.png")) == 2)
    close(office)


def age_files(office, ada, bob):
    """Make the file of Bob one day old, and remove the saved times of Ada, as in an older workspace."""
    path, = (Path(office.env["XDG_STATE_HOME"]) / "clanker-office").glob("*/agents.json")
    state = json.loads(path.read_text())
    agents = {agent["id"]: agent for agent in state["agents"]}
    now = time.time()
    assert all(now - 600 < at <= now for id in (ada, bob) for at in agents[id][PRESENTED].values()), agents
    assert len(agents[bob][PRESENTED]) == 1
    del agents[ada][PRESENTED]
    agents[bob][PRESENTED] = {file: int(now) - DAY for file in agents[bob][PRESENTED]}
    path.write_text(json.dumps(state))


def shorten_job_time(work):
    """The next start builds an office that removes a finished job after 4 seconds."""
    header = work / "modules/agent/agent_background.h"
    text, hour = header.read_text(), "#define BACKGROUND_RETENTION_MS (60 * 60 * 1000)"
    assert text.count(hour) == 1
    publish(header, text.replace(hour, "#define BACKGROUND_RETENTION_MS 4000"))


def test_retention(office, bob, picture):
    """An old job leaves the rack, also when it is open. A file leaves the printer after one day, and can come back."""
    open_prop(office, RACK, "Server rack")
    job = bob.tool(BACKGROUND_START, {"argv": [sys.executable, "-c", "print('old job')"]})["job_id"]
    shown(office, "open finished job", lambda state: "old job" in state["detail"] and controls(state, DELETE))
    shown(office, "old job left", lambda state: not controls(state, "Job") and not state["detail"])
    assert "removed after one hour" in bob.tool(BACKGROUND_OUTPUT, {"job_id": job}, error=True)
    close(office)
    open_prop(office, PRINTER, "Printer")
    state = shown(office, "files after one day", lambda state: len(controls(state, "File")) == 1)
    office.screenshot("props-printer-retention.png")
    assert picture.is_file() and state["image"] == 120, state
    bob.tool(ATTACH_FILES, {"paths": [str(picture)]})
    shown(office, "presented again", lambda state: len(controls(state, "File")) == 2)
    close(office)


def desktop(folder):
    """A default application for PNG files that writes the path of the file. Returns the environment."""
    script, config, data = folder / "open-file", folder / "config", folder / "data"
    script.write_text(f'#!/bin/sh\nprintf "%s" "$1" > "{folder}/opened.tmp"\nmv "{folder}/opened.tmp" "{folder}/opened"\n')
    script.chmod(0o755)
    config.mkdir()
    (data / "applications").mkdir(parents=True)
    (data / "applications/office-test.desktop").write_text(
        f"[Desktop Entry]\nType=Application\nName=Office test\nExec={script} %f\nMimeType=image/png;\nTerminal=false\n")
    (config / "mimeapps.list").write_text("[Default Applications]\nimage/png=office-test.desktop;\n")
    return {"XDG_CONFIG_HOME": str(config), "XDG_DATA_HOME": str(data)}


def main():
    with TemporaryDirectory(prefix="office-props-") as temp:
        folder = Path(temp)
        with patch.dict(os.environ, desktop(folder)), office_window() as open_office:
            with open_office() as office:
                ids = [hire(office.build, name, CONFIGS["pi"]) for name in (b"Ada", b"Bob")]
                clients = [Mcp(office.build, index, "pi") for index in range(2)]
                for id in ids:
                    office.settled(id)
                test_whiteboard(office, ids[0], clients[0])
                test_filter(office, clients[0])
                test_rack(office, clients)
                test_printer(office, clients, folder)
                test_danger(office, ids, clients)
                test_windows(office, ids[0])
            with open_office() as office:
                test_restart(office, ids[0], folder / "picture.png")
            age_files(office, *ids)
            shorten_job_time(office.build.parent)
            started = len(launches(office.build))
            with open_office() as office:
                for id in ids:
                    office.settled(id)
                # The agents start at the same time, so the order of their launches can change.
                clients = [Mcp(office.build, started + index, "pi") for index in range(2)]
                bob, = (client for client in clients if client.tool(LIST_AGENTS, {})["self_id"] == ids[1])
                test_retention(office, bob, folder / "picture.png")
    print("PASS: Office whiteboard, server rack, and printer windows")


if __name__ == "__main__":
    main()
