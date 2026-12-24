"""The Office settings behind the clock: themes with live colors, sounds, the saved choices, bad files, and desk names."""

import json
from pathlib import Path
import re

from test_chat import DELETE, request, until
from test_office_monitor import close as close_desk
from test_office_monitor import desk_point, open_desk
from test_office_sim import MODULE, hire, office_window
from test_office_ui import click, move, open_bubble, tooltip, windows
from test_reload import publish, wait_for
from test_workspace import CONFIGS

THEMES = "assets/office/themes"
CLOCK = (432, 16)
DEFAULT, GREEN, RETRO = "warm-amber", "phosphor-green", "retro-90s"


def settings(office, label, **fields):
    def check():
        state = windows(office)["settings"]
        return state if all(state.get(key) == value for key, value in fields.items()) else None
    try:
        return until(check, label)
    except AssertionError as error:
        error.add_note(str(windows(office)["settings"]))
        raise


def colors(office, theme):
    return json.loads((office.build.parent / THEMES / f"{theme}.json").read_text())["colors"]


def case_shows(office, theme):
    """The case on the screen has the light casing color of the theme file."""
    settings(office, f"case with {theme}", edge=colors(office, theme)["casing_light"])


def click_at(office, point):
    move(office, point)
    office.xdo("sleep", "0.05")
    click(office)


def center(area):
    return area[0] + area[2] // 2, area[1] + area[3] // 2


def open_clock(office):
    click_at(office, CLOCK)
    return settings(office, "open settings", open=True)


def test_names(office):
    long = "An agent with a very long name"
    ids = [hire(office.build, name, CONFIGS["pi"], desk=desk) for name, desk in ((b"Mark", 1), (long.encode(), 2), (b"Ada", 7))]

    def plates():
        areas = windows(office)["settings"]["nameplates"]
        return areas if [index + 1 for index, area in enumerate(areas) if area[2]] == [1, 2, 7] else None
    areas = until(plates, "names on the taken desks")
    for desk in (1, 2, 7):
        x, y, width, height = areas[desk - 1]
        assert x + width / 2 == desk_point(desk)[0] and width < 160 and y + height < desk_point(desk)[1], areas
    office.screenshot("theme-names.png")
    assert request(office.build, DELETE, ids[0]).ok
    until(lambda: not windows(office)["settings"]["nameplates"][0][2], "no name on a free desk")
    return ids[2]


def test_switch(office, agent):
    # The button at the top left is gone: a click there opens nothing.
    click_at(office, (35, 20))
    tooltip(office, CLOCK, "Clock", "settings")
    assert not windows(office)["monitor"]["desk"]
    state = open_clock(office)
    assert state["theme"] == DEFAULT and set(state["themes"]) == {DEFAULT, GREEN, RETRO}
    for theme in (GREEN, RETRO, DEFAULT):
        click_at(office, center(state["themes"][theme]))
        settings(office, theme, theme=theme, open=True)
        case_shows(office, theme)
        office.screenshot(f"theme-{theme}-settings.png")
        office.xdo("key", "Escape")
        settings(office, "closed settings", open=False)
        # The other windows have the same colors.
        open_desk(office, desk_point(1), 1)
        office.screenshot(f"theme-{theme}-computer.png")
        close_desk(office)
        desk = office.workers()[agent]["desk"]
        open_desk(office, desk_point(desk), desk)
        office.screenshot(f"theme-{theme}-chat.png")
        close_desk(office)
        open_bubble(office, agent)
        office.screenshot(f"theme-{theme}-bubble.png")
        office.xdo("key", "Escape")
        until(lambda: not windows(office)["bubble"], "closed bubble")
        open_clock(office)
    # The keyboard selects too. X and a click outside close the window, and the room does not get that click.
    office.xdo("key", "Up")
    settings(office, "theme from the keyboard", theme=RETRO)
    click_at(office, center(state["close"]))
    settings(office, "closed by X", open=False)
    open_clock(office)
    click_at(office, desk_point(1))
    settings(office, "closed by a click outside", open=False)
    assert not windows(office)["monitor"]["desk"]


def test_sounds(office):
    """The switch is on at first. A click changes and saves it."""
    state = open_clock(office)
    assert state["sounds"], state
    last = max(area[1] + area[3] for area in state["themes"].values())
    assert last < state["sounds_row"][1] < state["area"][1] + state["area"][3], state
    office.screenshot("sounds-on.png")
    row = center(state["sounds_row"])
    for on in (False, True, False):
        click_at(office, row)
        settings(office, f"sounds {on}", sounds=on, open=True)
    office.screenshot("sounds-off.png")
    office.xdo("key", "Escape")
    settings(office, "closed settings", open=False)


def test_reload(office):
    """A reload keeps the theme, and a changed file shows in the open window."""
    work = office.build.parent
    start = len(office.log.read_text(errors="replace"))
    path = work / THEMES / f"{RETRO}.json"
    original = path.read_text()
    publish(path, original.replace(colors(office, RETRO)["casing_light"], "#12ab34"))
    active = wait_for(office.app, office.log, f"{MODULE}: Activated generation", start)
    wait_for(office.app, office.log, "OFFICE: Loaded", active)
    settings(office, "kept settings", theme=RETRO, sounds=False)
    open_clock(office)
    case_shows(office, RETRO)
    office.xdo("key", "Escape")
    # A bad file is an error with its name. There is no other theme in its place.
    for text, message in (("{", "is not valid JSON"), (original.replace('"led"', '"lamp"'), 'has no color "led"'),
                          (re.sub(r'"led": "[^"]*"', '"led": "green"', original), 'the color "led" must be #rrggbb'),
                          (original.replace('"colors": {', '"colors": {"extra": "#000000",'), "has an unknown color")):
        start = len(office.log.read_text(errors="replace"))
        publish(path, text)
        wait_for(office.app, office.log, f"OFFICE: {THEMES}/{RETRO}.json", start)
        assert message in office.log.read_text(errors="replace")[start:]
    start = len(office.log.read_text(errors="replace"))
    publish(path, original)
    wait_for(office.app, office.log, "OFFICE: Loaded", start)
    settings(office, "theme after the repair", theme=RETRO)


def test_life():
    with office_window() as open_office:
        with open_office() as office:
            agent = test_names(office)
            test_switch(office, agent)
            test_sounds(office)
        with open_office() as office:
            settings(office, "settings after a restart", theme=RETRO, sounds=False, open=False)
            test_reload(office)
        # A saved theme that is gone opens the settings with an error.
        saved, = Path(office.env["XDG_STATE_HOME"]).glob("clanker-office/*/theme")
        assert saved.read_text() == RETRO
        saved.write_text("gone")
        with open_office() as office:
            settings(office, "settings with the error", theme=DEFAULT, open=True)
            assert "The theme gone does not exist" in office.log.read_text(errors="replace")
            office.screenshot("theme-missing.png")
        # So does a bad sound setting.
        saved.write_text(GREEN)
        sounds = saved.with_name("sounds")
        assert sounds.read_text() == "off"
        sounds.write_text("loud")
        with open_office() as office:
            settings(office, "settings with the sound error", theme=GREEN, sounds=True, open=True)
            assert "The saved sound setting is not on or off" in office.log.read_text(errors="replace")
            office.screenshot("sounds-error.png")


def main():
    test_life()
    print("PASS: Office themes, sounds, settings behind the clock, saved choices, bad files, and desk names")


if __name__ == "__main__":
    main()
