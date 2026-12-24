"""The cards of agents, files, and jobs, and the Copy buttons, on the computer of an Office desk."""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from test_chat import GET, PROMPT, request, until
from test_office_monitor import chat, close, desk_point, idle, monitor, open_desk, press_row, write_field
from test_office_props import desktop, png
from test_office_sim import HARNESSES, hire, office_window
from test_office_theme import DEFAULT, GREEN, RETRO
from test_office_tools import all_cards, reveal, scroll, select_theme
from test_office_ui import click, move

NAMES = {"pi": b"Mark", "claude": b"Emma", "agy": b"Zoe", "codex": b"Leo", "copilot": b"Mia"}
RECORD = b"\x1e"  # Starts each record of a transcript.
TIME = b"\x1f"    # Starts the time at the end of a record.
NOTICE = b"Background job #1"


def rewind(office):
    while scroll(office, False):
        pass


def press_action(office, label, index=-1):
    action = until(lambda: ([action for action in monitor(office)["chat"]["actions"] if action["label"] == label] or [None])[index], label)
    move(office, (action["x"], action["y"]))
    office.xdo("sleep", "0.05")
    click(office)


def pasted(office, text):
    """Read the clipboard with the text field."""
    office.xdo("keydown", "ctrl", "sleep", "0.05", "key", "v", "sleep", "0.05", "keyup", "ctrl")
    chat(office, "pasted text", lambda state: state["draft"] == text)
    write_field(office, "")


def items(state):
    """The visible agents and jobs. A printed file has no pill."""
    return {item["title"]: item["pill"] for item in state["items"] if item["pill"]}


def card_items(office, title, picture=None):
    """Open a card, read its items, and close it."""
    reveal(office, title)
    press_row(office, title)
    if picture:
        office.xdo("click", "5", "sleep", "0.1")  # The card opens below its row.
        office.screenshot(picture)
    rewind(office)
    found = items(monitor(office)["chat"])
    while scroll(office, True):
        found |= items(monitor(office)["chat"])
    reveal(office, title)
    press_row(office, title)
    return found


def share(office, id, picture):
    assert request(office.build, PROMPT, id, prompt=f"Share results of {picture}".encode()).ok
    until(lambda: NOTICE in request(office.build, GET, id).transcript, "finished job")
    idle(office, id)


def test_results(office, harness, desk, id, picture):
    share(office, id, picture)
    open_desk(office, desk_point(desk), desk)
    chat(office, "conversation", lambda state: state["messages"] >= 2)
    if any(row["title"] == "Group" for row in monitor(office)["chat"]["rows"]):
        press_row(office, "Group")
    found = all_cards(office)
    # The skills and the note about the instructions tell the user nothing. Each file has one card.
    assert not {"list_skills", "attach_files", "preview_file", "Initial instructions applied"} & found.keys(), (harness, found)
    assert found["list_agents"] == ("DIRECTORY", "5 employees"), (harness, found)
    assert found["1 file"] == ("PRINTER", picture.name), (harness, found)
    assert found["background_list"][0] == found["Background job"][0] == "SERVER RACK", (harness, found)

    agents = card_items(office, "list_agents", f"results-{harness}-directory.png")
    assert agents.keys() == {name.decode() for name in NAMES.values()}, (harness, agents)
    assert agents[NAMES[harness].decode()] == "ACTIVE", (harness, agents)
    started = card_items(office, "background_start")
    assert started.keys() == {"sh -c exit 3"}, (harness, started)
    # The lists of jobs have only the name of the program.
    jobs = card_items(office, "background_list", f"results-{harness}-jobs.png")
    assert jobs.keys() == {"sh"} and jobs["sh"] in ("RUN", "EXIT 3", "FINISHING"), (harness, jobs)
    assert card_items(office, "Background job") == {"sh": "EXIT 3"}, harness
    close(office)


def test_open(office, folder, picture):
    open_desk(office, desk_point(1), 1)
    chat(office, "conversation", lambda state: state["messages"] >= 2)
    if any(row["title"] == "Group" for row in monitor(office)["chat"]["rows"]):
        press_row(office, "Group")
    reveal(office, "1 file")
    office.screenshot("results-printer.png")
    press_action(office, "Open")
    opened = folder / "opened"
    until(lambda: opened.exists() and opened.read_text() == str(picture), "opened in the default application")
    # Open is not a click on the card, which copies the path.
    assert monitor(office)["chat"]["notice"] == ""
    close(office)


def test_copy(office, boss, picture):
    """Every message and memo has a Copy button."""
    assert request(office.build, PROMPT, boss, prompt=b"Use every tool").ok
    idle(office, boss)
    open_desk(office, desk_point(1), 1)
    chat(office, "conversation", lambda state: state["messages"] >= 4)
    rewind(office)
    messages = request(office.build, GET, boss).transcript
    press_action(office, "Copy")
    chat(office, "Copied!", lambda state: any(action["label"] == "Copied!" for action in state["actions"]))
    office.screenshot("results-copied.png")
    chat(office, "Copy again", lambda state: all(action["label"] != "Copied!" for action in state["actions"]))
    pasted(office, messages.rsplit(b"Agent: ", 1)[1].split(RECORD)[0].split(TIME)[0].strip().decode())
    # The first message of the user.
    while scroll(office, True):
        pass
    press_action(office, "Copy", 0)
    pasted(office, f"Share results of {picture}")
    close(office)


def test_themes(office):
    for theme in (GREEN, RETRO, DEFAULT):
        select_theme(office, theme)
        open_desk(office, desk_point(1), 1)
        chat(office, "conversation", lambda state: state["messages"] >= 2)
        while scroll(office, True):
            pass
        if any(row["title"] == "Group" and not row["open"] for row in monitor(office)["chat"]["rows"]):
            press_row(office, "Group")
        press_row(office, "list_agents")
        office.screenshot(f"results-{theme}.png")
        press_row(office, "list_agents")
        close(office)


def hire_all(office, harnesses):
    ids = {}
    for harness in harnesses:
        ids[harness] = hire(office.build, NAMES[harness], HARNESSES[harness], next(iter(ids.values()), 0))
    return ids


def check_harnesses(open_office, picture):
    with open_office() as office:
        for desk, (harness, id) in enumerate(hire_all(office, NAMES).items(), 1):
            test_results(office, harness, desk, id, picture)


def check_controls(open_office, folder, picture):
    with open_office() as office:
        boss = hire_all(office, ["pi", "claude"])["pi"]
        share(office, boss, picture)
        test_open(office, folder, picture)
        test_themes(office)
        test_copy(office, boss, picture)


def main():
    with TemporaryDirectory(prefix="office-results-") as temp:
        folder = Path(temp)
        picture = folder / "picture.png"
        png(picture, 120, 80)
        with patch.dict(os.environ, desktop(folder)), office_window() as first, office_window() as second, ThreadPoolExecutor() as pool:
            for check in [pool.submit(check_harnesses, first, picture), pool.submit(check_controls, second, folder, picture)]:
                check.result()
    print("PASS: Office directory, printed files, jobs, hidden calls, and Copy buttons with every harness and theme")


if __name__ == "__main__":
    main()
