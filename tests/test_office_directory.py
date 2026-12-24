"""The building directory behind the door: switch and cancel, recent offices, browsing, and eviction in two steps."""

from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

from test_chat import GET, LIST, request, until
from test_office_props import controls, press, props, shown, write
from test_office_sim import MODULE, hire, office_window
from test_office_theme import DEFAULT, GREEN, RETRO, center, click_at, open_clock, settings
from test_office_ui import open_bubble, tap, tooltip, windows
from test_reload import publish, wait_for
from test_workspace import CONFIGS

DOOR = (512, 32)
ENTER, EVICT, YES = "Enter Office \u2192", "Evict...", "Yes, evict"


def directory(office, label, **fields):
    def check():
        state = windows(office)["directory"]
        return state if all(state[key] == value for key, value in fields.items()) else None
    try:
        return until(check, label, timeout=15)
    except AssertionError as error:
        error.add_note(str(windows(office)["directory"]))
        raise


def open_door(office):
    click_at(office, DOOR)
    directory(office, "open directory", open=True)
    return shown(office, "directory controls", lambda state: controls(state, ENTER))


def recent_file(office):
    return Path(office.env["XDG_STATE_HOME"]) / "clanker-office/recent.json"


def recent(office):
    return json.loads(recent_file(office).read_text())["folders"]


def names(state, name):
    return [control["item"] for control in controls(state, name)]


def running(office, agent):
    until(lambda: (worker := office.workers().get(agent)) and worker["running"], "running agent")


def test_cancel(office, home):
    tooltip(office, DOOR, "Door", "switch to another office")
    # X, Escape, and a click outside close the directory. The room does not get the click or a desk number.
    for leave in (lambda: press(office, "X"), lambda: tap(office, "Escape"), lambda: click_at(office, (2, 2))):
        open_door(office)
        directory(office, "the open office is the choice", path=str(home), current=str(home), recent=1)
        tap(office, "1")
        assert windows(office)["monitor"]["desk"] == 0
        leave()
        directory(office, "closed directory", open=False)
    # The folder of the open office only closes the window.
    start = len(office.log.read_text(errors="replace"))
    open_door(office)
    press(office, ENTER)
    directory(office, "same office", open=False, current=str(home))
    assert "OFFICE: Opened" not in office.log.read_text(errors="replace")[start:]


def test_switch(office, home, other, agent):
    """The other office has its own agents and theme. The first one gets its agents, theme, and unsent text back."""
    state = open_clock(office)
    click_at(office, center(state["themes"][RETRO]))
    settings(office, "retro theme", theme=RETRO)
    tap(office, "Escape")
    open_bubble(office, agent)
    office.xdo("type", "--delay", "15", "Unsent words")
    until(lambda: windows(office)["draft"] == "Unsent words", "draft")
    tap(office, "Escape")
    until(lambda: not windows(office)["bubble"], "closed bubble")

    # Browse: up, into a folder, and by typing. Hidden folders are not in the list.
    open_door(office)
    press(office, "Up")
    directory(office, "parent", path=str(home.parent))
    press(office, "Folder", "teams")
    state = shown(office, "subfolders", lambda state: names(state, "Folder") == ["blue", "red"])
    office.screenshot("directory-browse.png")
    write(office, "Path", str(other))
    directory(office, "typed path", path=str(other))
    shown(office, "list of the typed path", lambda state: names(state, "Folder") == ["build"])
    tap(office, "Return")
    directory(office, "other office", open=False, current=str(other))
    assert not office.workers() and recent(office) == [str(other), str(home)]
    settings(office, "theme of a new office", theme=DEFAULT)
    second = hire(office.build, b"Grace", CONFIGS["pi"])
    running(office, second)

    # A reload keeps the office that is open now.
    start = len(office.log.read_text(errors="replace"))
    source = office.build.parent / MODULE
    publish(source, source.read_text() + "\n// reload\n")
    wait_for(office.app, office.log, "OFFICE: Kept the office state", start)
    wait_for(office.app, office.log, "OFFICE: Loaded", start)
    directory(office, "office after a reload", current=str(other))

    state = open_door(office)
    assert names(state, "Recent") == [other.name, home.name]
    tap(office, "Down")
    directory(office, "recent office from the keyboard", path=str(home))
    office.screenshot("directory-recent.png")
    press(office, ENTER)
    directory(office, "first office", open=False, current=str(home))
    settings(office, "saved theme", theme=RETRO)
    running(office, agent)
    assert [worker for worker in office.workers()] == [agent] and request(office.build, LIST).agents[0].name == b"Ada"
    until(lambda: request(office.build, GET, agent).status == b"Ready", "agent of the first office")
    open_bubble(office, agent)
    until(lambda: windows(office)["draft"] == "Unsent words", "kept draft")
    tap(office, "Escape")
    until(lambda: not windows(office)["bubble"], "closed bubble")


def test_themes(office):
    for theme in (DEFAULT, GREEN, RETRO):
        state = open_clock(office)
        click_at(office, center(state["themes"][theme]))
        settings(office, theme, theme=theme)
        tap(office, "Escape")
        settings(office, "closed settings", open=False)
        open_door(office)
        office.screenshot(f"directory-{theme}.png")
        press(office, EVICT)
        shown(office, "question", lambda state: controls(state, YES))
        office.screenshot(f"directory-{theme}-evict.png")
        tap(office, "Escape")
        directory(office, "kept", open=True, confirms=False)
        tap(office, "Escape")
        directory(office, "closed", open=False)


def test_evict(office, home, other):
    saved = recent(office)
    assert saved == [str(home), str(other)]
    state = open_door(office)
    ask, enter = controls(state, EVICT)[0], controls(state, ENTER)[0]
    assert ask["left"] < 200 and enter["left"] > 700, "the two buttons are at opposite ends"
    press(office, "Recent", other.name)
    directory(office, "chosen", path=str(other))
    press(office, EVICT)
    directory(office, "question", confirms=True)
    state = shown(office, "answers", lambda state: controls(state, YES) and controls(state, "Keep"))
    yes, keep = controls(state, YES)[0], controls(state, "Keep")[0]
    assert yes["left"] - keep["left"] - keep["width"] >= 36 and yes["left"] > ask["left"] + ask["width"]
    assert not controls(state, ENTER) and not controls(state, EVICT)
    # A second click at the same place, Enter, Keep, and another choice do not evict.
    click_at(office, (ask["x"], ask["y"]))
    tap(office, "Return")
    directory(office, "still a question", confirms=True, open=True, current=str(home))
    press(office, "Keep")
    directory(office, "kept", confirms=False)
    press(office, EVICT)
    directory(office, "second question", confirms=True)
    press(office, "Recent", home.name)
    directory(office, "another choice", confirms=False, path=str(home))
    assert recent(office) == saved
    # Only a recent office has the button.
    write(office, "Path", str(home.parent))
    shown(office, "no eviction of a folder", lambda state: not controls(state, EVICT))

    press(office, "Recent", other.name)
    press(office, EVICT)
    press(office, YES)
    directory(office, "evicted", confirms=False, recent=1, path=str(home))
    assert recent(office) == [str(home)] and other.is_dir(), "an eviction deletes nothing on the disk"
    tap(office, "Escape")
    directory(office, "closed", open=False)


def test_errors(office, home):
    """An office that does not open keeps the old one open. A bad file is an error and stays as it is."""
    gone = home.parent / "gone"
    recent_file(office).write_text(json.dumps({"folders": [str(home), str(gone)]}) + "\n\t")
    open_door(office)
    press(office, "Recent", "gone")
    press(office, ENTER)
    directory(office, "missing folder", open=True, notice="This folder does not exist.", current=str(home))
    office.screenshot("directory-missing.png")
    write(office, "Path", "relative")
    tap(office, "Return")
    directory(office, "relative path", open=True, notice="The path must start at the root folder.")
    # The path field has the keys now, so Backspace edits the text.
    tap(office, "BackSpace")
    directory(office, "edited path", path="relativ", notice="")
    tap(office, "Escape")
    directory(office, "closed", open=False)
    valid = json.dumps({"folders": [str(home)]})
    for text in ("", valid[:-1], valid + " extra", valid + "{}", '{"folders": ["relative"]}'):
        recent_file(office).write_text(text)
        open_door(office)
        directory(office, "bad file", notice="Could not read the recent offices.", recent=0)
        tap(office, "Escape")
        directory(office, "closed", open=False)
        assert recent_file(office).read_text() == text


def test_long_list(office, home):
    folders = [str(home)] + [str(home.parent / f"team-{i:02}") for i in range(31)]
    recent_file(office).write_text(json.dumps({"folders": folders}))
    state = open_door(office)
    visible = len(names(state, "Recent"))
    assert 3 <= visible < 10, state
    for i in range(1, visible + 2):
        tap(office, "Down")
        directory(office, f"choice {i}", path=folders[i])
    shown(office, "scrolled list", lambda state: Path(folders[visible + 1]).name in names(state, "Recent"))
    office.screenshot("directory-long.png")
    office.xdo("windowsize", "--sync", office.window, "640", "388")
    shown(office, "small window", lambda state: controls(state, ENTER) and controls(state, ENTER)[0]["x"] < 640)
    office.screenshot("directory-small.png")
    tap(office, "Escape")
    directory(office, "closed", open=False)
    # A full list loses its oldest folder.
    office.xdo("windowsize", "--sync", office.window, "960", "540")
    new = home.parent / "teams/red"
    open_door(office)
    write(office, "Path", str(new))
    tap(office, "Return")
    directory(office, "new office", open=False, current=str(new))
    assert recent(office) == [str(new)] + folders[:-1]


def test_life():
    with office_window() as open_office, open_office() as office:
        home = office.build.parent
        other = home.parent / "teams/blue"
        for folder in ("teams/blue/build", "teams/red", "teams/.hidden"):
            (home.parent / folder).mkdir(parents=True)
        test_cancel(office, home)
        agent = hire(office.build, b"Ada", CONFIGS["pi"])
        test_switch(office, home, other, agent)
        test_evict(office, home, other)


def test_looks():
    with office_window() as open_office, open_office() as office:
        home = office.build.parent
        (home.parent / "teams/red").mkdir(parents=True)
        test_themes(office)
        test_errors(office, home)
        test_long_list(office, home)


def main():
    with ThreadPoolExecutor() as pool:
        for part in [pool.submit(test_life), pool.submit(test_looks)]:
            part.result()
    print("PASS: Office building directory with switch, cancel, browsing, recent offices, eviction, errors, and themes")


if __name__ == "__main__":
    main()
