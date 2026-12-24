"""The Office Clock tabs, using fake providers and a local dictation service."""

import json
import os
from pathlib import Path
import sys

from test_chat import until
from test_connections import FAKE, assert_stopped
from test_office_monitor import close as close_desk
from test_office_monitor import DESK_1, monitor, open_desk, press as press_desk, shown as desk_shown, speech
from test_office_sim import HARNESSES, MODULE, hire, office_window
from test_office_theme import DEFAULT, GREEN, RETRO, center, click_at, open_clock, settings
from test_office_ui import tap, windows
from test_reload import publish, wait_for
from test_voice import PCM_PATH, fake_recorder

CLOCK_TOP = (432, 5)  # The part of the clock above an open computer at 1x.
PROVIDERS = {"codex": [25, 52.5], "claude": [23, 62.5], "agy": [25, 87.5], "pi": [], "copilot": [27.5]}
CODEX_RESET = '"resetsAt": 1730947200'  # Half of the 5-hour window is over instead.
MODEL = {"id": "test-office-model", "label": "Office Test"}
CLANKER_MODELS = {"codex": [{"id": "test-clanker-model"}]}
CLANKER_VOICE = {"url": "", "model": "clanker", "keyEnv": "CLANKER_KEY"}


def write_private(path, value):
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    path.touch(mode=0o600)
    path.write_text(json.dumps(value))


def mode(work, provider, value):
    (work / f"{provider}.mode").write_text(value)


def setup(work, env):
    bin_dir = work / "fake-bin"
    env["CLANKER_CODEX_ENTRY"] = str(bin_dir / "codex")
    env.pop("CLANKER_PI_ENTRY", None)
    for name in PROVIDERS:
        command = bin_dir / name
        command.rename(command.with_suffix(".agent"))
        script = FAKE.replace('os.environ[name.upper() + "_MODE"]', 'Path(name + ".mode").read_text()')
        assert script.count(CODEX_RESET) == 1
        script = script.replace(CODEX_RESET, '"resetsAt": int(__import__("time").time()) + 9000')
        command.write_text(f"#!{sys.executable}\n{script}")
        command.chmod(0o700)
        mode(work, name, "yes")
    fake_recorder(bin_dir)
    clip = work / "quiet.pcm"
    clip.write_bytes(b"\x00\x00")
    env[PCM_PATH] = str(clip)
    env["OFFICE_TEST_KEY"] = "mock-speech-key"


def go(office, page):
    state = windows(office)["settings"]
    click_at(office, center(state["tabs"][page]))
    return settings(office, page, page=page, open=True)


def control(office, name, index=0):
    def area():
        state = windows(office)["settings"]
        matches = [c["area"] for c in state["controls"] if c["name"] == name]
        return matches[index] if len(matches) > index else None
    return until(area, name)


def press(office, name, index=0):
    click_at(office, center(control(office, name, index)))


def type_value(office, name, value):
    press(office, name)
    office.xdo("keydown", "ctrl", "sleep", "0.05", "key", "a", "sleep", "0.05", "keyup", "ctrl",
               "keydown", "BackSpace", "sleep", "0.05", "keyup", "BackSpace", "type", "--delay", "12", value)


def close(office):
    tap(office, "Escape")
    settings(office, "closed settings", open=False)


def accounts(office, check):
    return until(lambda: (result if check(result := windows(office)["settings"]["accounts"]) else None), "account results")


def check_marks(accounts):
    """The mark goes from the start to the end of the meter with the time. These three meters have the same width."""
    half, start = (quota["mark"] for quota in accounts["codex"]["quotas"])  # The weekly reset is far in the future.
    end = accounts["claude"]["quotas"][0]["mark"]  # Reset in the past.
    assert start[2] == half[2] == end[2] == 2 and start[0] < half[0] < end[0]
    assert abs(half[0] - (start[0] + end[0]) / 2) <= 2, (start, half, end)
    for account in accounts.values():
        for quota in account["quotas"]:
            x, y, width, height = quota["area"]
            mark = quota["mark"]
            assert (mark[2] > 0) == (quota["period"] > 0 and quota["reset"] > 0), quota
            assert not mark[2] or (x < mark[0] and mark[0] + mark[2] < x + width and y <= mark[1] and mark[1] + mark[3] <= y + height)


def normal_accounts(office):
    def reported(result):
        return all(result.get(name, {}).get("status") == ("Ready" if name == "pi" else "Signed in") and
                   [q["percent"] for q in result[name]["quotas"]] == wanted for name, wanted in PROVIDERS.items())
    result = accounts(office, reported)
    for provider in ("codex", "claude", "agy"):
        short, weekly = result[provider]["quotas"]
        assert (short["period"], weekly["period"]) == (18000, 604800)
        assert short["area"][1] + short["area"][3] <= weekly["area"][1]
        badge_x, badge_y, badge_width, badge_height = result[provider]["badge"]
        x, y, width, _ = short["area"]
        assert badge_x + badge_width == x + width and badge_y + badge_height == y
        assert weekly["reset"] > 0
    check_marks(result)
    return result


def test_checks_on_tab_entry(office):
    work = office.build.parent
    microphone = work / "quiet.pcm.pid"
    invocations = {name: work / f"{name}.invocations" for name in PROVIDERS}

    def counts():
        return {name: len(path.read_text().splitlines()) if path.exists() else 0
                for name, path in invocations.items()}

    go(office, "Models")
    go(office, "Office")
    assert not any(counts().values()) and not microphone.exists()

    go(office, "Accounts")
    normal_accounts(office)
    expected = {name: 2 if name == "claude" else 1 for name in PROVIDERS}
    assert counts() == expected and not microphone.exists()

    go(office, "Dictation")
    settings(office, "microphone checked on first visit", microphone="Input detected")
    recorder = microphone.read_text()
    go(office, "Accounts")
    normal_accounts(office)
    go(office, "Dictation")
    assert counts() == expected and microphone.read_text() == recorder
    go(office, "Office")


def test_screens(office):
    room_y = open_clock(office)["area"][1]
    office.xdo("windowsize", "--sync", office.window, "960", "760")
    until(lambda: windows(office)["settings"]["area"][1] > room_y, "clock moved after resize")
    test_checks_on_tab_entry(office)
    for theme in (GREEN, RETRO, DEFAULT):
        click_at(office, center(settings(office, "room", page="Office")["themes"][theme]))
        settings(office, "applied theme", theme=theme)
        office.screenshot(f"{theme}-office.png")
        go(office, "Accounts")
        normal_accounts(office)
        office.screenshot(f"{theme}-accounts.png")
        go(office, "Dictation")
        settings(office, "default endpoint and microphone", endpoint="http://127.0.0.1:10301/inference",
                 microphone="Input detected", notice="")
        office.screenshot(f"{theme}-dictation.png")
        go(office, "Models")
        office.screenshot(f"{theme}-models.png")
        go(office, "Office")
    office.xdo("windowsize", "--sync", office.window, "960", "540")
    until(lambda: windows(office)["settings"]["area"][1] == room_y, "clock in compact window")


def test_account_states(office):
    work = office.build.parent
    codex = work / "fake-bin/codex"
    codex.rename(codex.with_suffix(".offline"))
    mode(work, "agy", "out")
    mode(work, "claude", "no_limits")
    go(office, "Accounts")
    press(office, "Refresh")
    accounts(office, lambda a: a["agy"]["status"] == "Signed out" and a["claude"]["status"] == "Signed in" and
             not a["claude"]["quotas"] and "must point to an executable" in a["codex"]["status"])
    office.screenshot("account-failures.png")
    codex.with_suffix(".offline").rename(codex)
    mode(work, "agy", "yes")
    mode(work, "claude", "yes")
    press(office, "Refresh")
    normal_accounts(office)


def test_save(office, service):
    state = Path(office.env["XDG_STATE_HOME"])
    speech_path = state / "clanker-office/voice.json"
    go(office, "Dictation")
    type_value(office, "Endpoint URL", "file:///tmp/voice")
    press(office, "Save")
    settings(office, "reject URL", notice="Enter an HTTP or HTTPS endpoint URL without credentials.")
    type_value(office, "Endpoint URL", service["url"])
    type_value(office, "Model", "office-speech")
    type_value(office, "API key variable", "9INVALID")
    press(office, "Save")
    settings(office, "reject key name", notice="Enter an environment variable name for the API key.")
    type_value(office, "API key variable", "OFFICE_TEST_KEY")
    press(office, "Save")
    settings(office, "save dictation", notice="Saved.")
    assert json.loads(speech_path.read_text()) == dict(service, model="office-speech", keyEnv="OFFICE_TEST_KEY")
    assert json.loads((state / "clanker/voice.json").read_text()) == CLANKER_VOICE

    go(office, "Models")
    press(office, "Harness")
    press(office, "Pi")
    type_value(office, "Model ID", "no-provider")
    press(office, "Add model")
    settings(office, "reject Pi ID", notice="Enter a Pi model ID in provider/model format.")
    press(office, "Harness")
    press(office, "Codex")
    assert control(office, "Display name")[0] < control(office, "Model ID")[0]
    type_value(office, "Display name", MODEL["label"])
    type_value(office, "Model ID", MODEL["id"])
    press(office, "Add model")
    settings(office, "save model", notice="Model added.")
    assert MODEL in json.loads((state / "clanker-office/models.json").read_text())["codex"]
    assert json.loads((state / "clanker/models.json").read_text()) == CLANKER_MODELS


def test_model_consumers(office):
    close(office)
    open_desk(office, (80, 180), 1)
    press_desk(office, "Model")
    desk_shown(office, "new model in hire form", lambda state: any(
        c["name"] == "Choice" and c["item"] == MODEL["label"] for c in state["controls"]))
    tap(office, "Escape")
    close_desk(office)
    work = office.build.parent
    # The probe fixture has finished. Use the normal fake agent for the desk.
    codex = work / "fake-bin/codex"
    codex.rename(codex.with_suffix(".probe"))
    codex.with_suffix(".agent").rename(codex)
    try:
        hire(office.build, b"Model check", HARNESSES["codex"])
        open_desk(office, (80, 180), 1)
        press_desk(office, "Settings")
        press_desk(office, "Model")
        desk_shown(office, "new model in computer", lambda state: any(
            c["name"] == "Choice" and c["item"] == MODEL["label"] for c in state["controls"]))
        tap(office, "Escape")
        close_desk(office)
    finally:
        codex.rename(codex.with_suffix(".agent"))
        codex.with_suffix(".probe").rename(codex)


def test_lifecycle_and_reload(office):
    work = office.build.parent
    pids = work / "claude.pids"
    mode(work, "claude", "hang")
    open_clock(office)
    go(office, "Accounts")
    first = until(lambda: pids.exists() and pids.read_text(), "live provider")
    close(office)
    assert_stopped([int(pid) for pid in first.split()])

    open_clock(office)
    go(office, "Accounts")
    second = until(lambda: (value if (value := pids.read_text()) != first else None), "new live provider")
    start = len(office.log.read_text(errors="replace"))
    source = work / MODULE
    publish(source, source.read_text() + "\n// reload settings\n")
    wait_for(office.app, office.log, f"{MODULE}: Activated generation 2", start)
    assert_stopped([int(pid) for pid in second.split()])
    settings(office, "clock closed by reload", open=False)
    open_clock(office)
    go(office, "Accounts")
    third = until(lambda: (value if (value := pids.read_text()) != second else None), "live provider before exit")
    return [int(pid) for pid in third.split()]


def test_outside(office):
    """A click outside the clock or a computer closes it, and does not open the other one behind the click."""
    click_at(office, DESK_1)
    settings(office, "clock closed by a click on a desk", open=False)
    office.xdo("sleep", "0.2")
    assert monitor(office)["desk"] == 0, "the click also opened the computer"
    open_desk(office, DESK_1, 1)
    click_at(office, CLOCK_TOP)
    desk_shown(office, "computer closed by a click on the clock", lambda state: state["desk"] == 0)
    office.xdo("sleep", "0.2")
    assert not windows(office)["settings"]["open"], "the click also opened the clock"
    click_at(office, CLOCK_TOP)
    settings(office, "the same point opens the clock", open=True)


def main():
    with office_window(setup=setup) as open_office, speech("validated") as service:
        with open_office() as office:
            state = Path(office.env["XDG_STATE_HOME"])
            until(lambda: all((state / "clanker-office" / name).exists() for name in ("voice.json", "models.json")),
                  "Office settings seeded at first start")
            write_private(state / "clanker/voice.json", CLANKER_VOICE)
            write_private(state / "clanker/models.json", CLANKER_MODELS)
            test_screens(office)
            test_account_states(office)
            test_save(office, service)
            test_model_consumers(office)
            pids = test_lifecycle_and_reload(office)
            # The fixture sends a window close request without an X11 window manager.
            tap(office, "F12")
            assert office.app.wait(timeout=10) == 0
        assert_stopped(pids)
        (office.build.parent / "quiet.pcm").write_bytes(b"")
        with open_office() as office:
            open_clock(office)
            go(office, "Dictation")
            settings(office, "saved endpoint after restart", endpoint=service["url"])
            settings(office, "microphone failed", microphone="Microphone not detected. Check the default audio input.")
            office.screenshot("microphone-failure.png")
            go(office, "Models")
            press(office, "Remove", 2)
            settings(office, "remove saved model after restart", notice="Model removed.")
            catalog = Path(office.env["XDG_STATE_HOME"]) / "clanker-office/models.json"
            assert MODEL not in json.loads(catalog.read_text())["codex"]
            test_outside(office)
    print("PASS: Office Clock tabs, fake providers, isolated settings, model consumers, and probe cleanup")


if __name__ == "__main__":
    main()
