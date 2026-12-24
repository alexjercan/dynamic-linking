"""Office availability uses fake provider failures and account status only."""

import os
from pathlib import Path
import signal
import sys
import time

from test_chat import CANCEL, CREATE, DELETE, DISMISS_QUESTION, EDIT, GET, PROMPT, RETURN, STOP, launches, request, until
from test_connections import FAKE
from test_mcp import ASK_USER, LIST_AGENTS, Mcp, SEND
from test_office_coffee import NAME, TABLE, open_feed, tab
from test_office_light import set_time
from test_office_monitor import close as close_monitor, press as press_monitor, shown as monitor_shown
from test_office_props import close, controls, open_prop, press, shown, write
from test_office_sim import HARNESSES, MODULE, SCREENSHOT_ENV, hire, office_window
from test_office_theme import DEFAULT, GREEN, RETRO, center, click_at
from test_office_tools import select_theme
from test_office_ui import tap, tooltip, windows
from test_reload import publish, wait_for
from test_unsent_steer import KEPT, inputs, steer

FAILED_TURN = b"Fail this Office turn"
DELAYED_FAILURE = b"Wait before failing this Office turn"
HOLD = b"Wait for cancellation"
EXIT = b"Exit for MCP revocation"
EMPTY_TURN = b"End an Office turn without an answer"
PROBE = r"""
name = Path(sys.argv[0]).name
args = sys.argv[1:]
account = {
    "codex": bool(args and args[0] == "app-server" and not os.getenv("RUST_LOG")),
    "claude": bool(args and (args[0] == "auth" or "--safe-mode" in args)),
    "agy": args == ["usage", "--json"],
    "pi": args[:2] == ["auth", "check"],
    "copilot": args == ["--headless", "--stdio"],
}[name]
if not account:
    cli = Path("sessions-bin", name).absolute()
    os.execv(cli, [str(cli), *args])
if name == "claude" and args[0] == "auth":
    time.sleep(0.35)  # Keep the shared probe open while both failed turns arrive.
"""


def setup(work, env):
    bin_dir = work / "fake-bin"
    sessions = work / "sessions-bin"
    sessions.mkdir()
    env.pop("RUST_LOG", None)
    env.pop("CLANKER_PI_ENTRY", None)
    env["CLANKER_CODEX_ENTRY"] = str(bin_dir / "codex")
    for provider in HARNESSES:
        cli = bin_dir / provider
        cli.rename(sessions / provider)
        script = FAKE.replace('name = Path(sys.argv[0]).name', PROBE)
        script = script.replace('os.environ[name.upper() + "_MODE"]', 'Path(name + ".mode").read_text()')
        script = script.replace('secondary = {"usedPercent": 52.5,',
                                'secondary = {"usedPercent": 100 if mode in ("exhausted", "timed") else 52.5,')
        script = script.replace('if mode == "partial":\n            secondary["resetsAt"] = None',
                                'if mode == "timed":\n            secondary["resetsAt"] = int(time.time()) + 4\n'
                                '        if mode == "partial":\n            secondary["resetsAt"] = None')
        script = script.replace('"usedPercent": 25, "windowDurationMins": 300, "resetsAt": 1730947200',
                                '"usedPercent": 100 if mode == "exhausted" else 25, '
                                '"windowDurationMins": 300, "resetsAt": 3900000000')
        script = script.replace('weekly = {"utilization": 62.5,', 'weekly = {"utilization": 100 if mode == "exhausted" else 62.5,')
        script = script.replace('"id": "gemini-weekly", "remaining_fraction": 0.125',
                                '"id": "gemini-weekly", "remaining_fraction": 0 if mode == "exhausted" else 0.125')
        script = script.replace('assert model == "gemma/gemma-4-12B-it-qat"', 'assert "/" in model')
        cli.write_text(f"#!{sys.executable}\n{script}")
        cli.chmod(0o700)
        (work / f"{provider}.mode").write_text("yes")


def restarted_client(build, start, id):
    """The CLI processes can log their launches in either order."""
    def client():
        for index, launch in enumerate(launches(build)[start:], start):
            if launch.startswith("pi "):
                peer = Mcp(build, index, "pi")
                if peer.tool(LIST_AGENTS, {})["self_id"] == id:
                    return peer
        return None

    return until(client, f"restarted Pi agent {id}")


def wait_ready(build, id):
    until(lambda: request(build, GET, id).status == b"Ready", f"agent {id} ready")


def fail(build, id):
    result = request(build, PROMPT, id, prompt=FAILED_TURN)
    assert result.ok, result.status
    until(lambda: b"Test provider error" in request(build, GET, id).status, "failed turn")


def away(observer, boss, id, reason):
    def listed():
        row = observer.agents(boss)[id]
        if row["state"] == "away":
            assert row["away_reason"] == reason, row
            return row
    return until(listed, f"agent {id} away: {reason}")


def test_away(open_office):
    with open_office() as office:
        build = office.build
        work = build.parent
        boss = hire(build, b"Lead", HARNESSES["pi"])
        observer = Mcp(build, 0, "pi")
        member = hire(build, b"Member", HARNESSES["claude"], boss)
        assert request(build, STOP, member).ok
        assert observer.agents(boss)[member]["state"] == "stopped"
        assert request(build, PROMPT, member, prompt=HOLD).ok
        until(lambda: b"Partial answer" in request(build, GET, member).transcript, "turn started")
        assert request(build, CANCEL, member).ok
        wait_ready(build, member)
        assert observer.agents(boss)[member]["state"] == "idle"
        fail(build, member)
        until(lambda: (work / "claude.usage").exists(), "account probe")
        assert observer.agents(boss)[member]["state"] != "away"
        until(lambda: request(build, PROMPT, member, prompt=b"Recovery check").ok, "recovery turn after probe")
        until(lambda: b": Recovery check" in request(build, GET, member).transcript, "successful recovery")
        wait_ready(build, member)
        fail(build, member)
        assert observer.agents(boss)[member]["state"] != "away"
        sibling = hire(build, b"Sibling", HARNESSES["claude"], boss)
        until(lambda: request(build, PROMPT, member, prompt=DELAYED_FAILURE).ok, "second failure after recovery")
        assert request(build, PROMPT, sibling, prompt=DELAYED_FAILURE).ok
        until(lambda: b"Partial answer" in request(build, GET, sibling).transcript, "sibling waiting")
        assert observer.tool(SEND, {"agent_id": member, "message": "Queued before failure"})["message_id"]
        invocations = work / "claude.invocations"
        checks_before = invocations.read_text().count("started")
        (build / "office-release-failure").touch()
        away(observer, boss, member, "two failed turns")
        assert observer.agents(boss)[sibling]["state"] != "away"
        assert invocations.read_text().count("started") == checks_before + 2, "one auth and one usage check"
        until(lambda: b"Clanker could not deliver message" in request(build, GET, boss).transcript,
              "sender receives a failed delivery notice")
        assert "Member is away: two failed turns" in observer.tool(
            SEND, {"agent_id": member, "message": "Do work"}, error=True)
        assert b"away" in request(build, PROMPT, member, prompt=b"Do work").status

        limited = hire(build, b"Limited", HARNESSES["codex"], boss)
        (work / "codex.mode").write_text("exhausted")
        fail(build, limited)
        assert away(observer, boss, limited, "usage limit")["away_until"] == 4_000_000_000
        assert "Expected return:" in observer.tool(
            SEND, {"agent_id": limited, "message": "Check the plan"}, error=True)

        signed_out = hire(build, b"Signed out", HARNESSES["agy"], boss)
        assert request(build, PROMPT, signed_out, prompt=EMPTY_TURN).ok
        until(lambda: (work / "agy.invocations").exists(), "first empty AGY quota check")
        def second_empty():
            return request(build, PROMPT, signed_out, prompt=EMPTY_TURN).ok
        until(second_empty, "second empty AGY turn")
        until(lambda: (work / "agy.invocations").read_text().count("started") == 2, "two AGY quota checks")
        assert observer.agents(boss)[signed_out]["state"] != "away"
        (work / "agy.mode").write_text("out")
        def fail_after_check():
            return request(build, PROMPT, signed_out, prompt=FAILED_TURN).ok
        until(fail_after_check, "failed AGY turn after empty turns")
        away(observer, boss, signed_out, "not signed in")

        exited = hire(build, b"Exited", HARNESSES["pi"], boss)
        assert request(build, PROMPT, exited, prompt=EXIT).ok
        away(observer, boss, exited, "CLI exited")

        missing = hire(build, b"Missing", HARNESSES["codex"], boss)
        assert request(build, STOP, missing).ok
        # The entry points only at the fake CLI, so no installed executable can run.
        (work / "fake-bin" / "codex").rename(work / "codex.disabled")
        assert not request(build, PROMPT, missing, prompt=b"Cannot start").ok
        away(observer, boss, missing, "harness unavailable")
        launch_count = len(launches(build))

    with open_office() as office:
        observer = restarted_client(office.build, launch_count, boss)
        for id, reason in [(member, "two failed turns"), (limited, "usage limit"),
                           (signed_out, "not signed in"), (exited, "CLI exited"),
                           (missing, "harness unavailable")]:
            away(observer, boss, id, reason)
        until(lambda: len(launches(office.build)) == launch_count + 2, "only available agents restart")


def test_reporting(open_office):
    with open_office() as office:
        build = office.build
        pi = HARNESSES["pi"]
        lead = hire(build, b"Lead", pi, desk=1)
        high = hire(build, b"High", pi, lead, desk=4)
        low = hire(build, b"Low", pi, lead, desk=2)
        grandchild = hire(build, b"Grandchild", pi, high, desk=3)
        observer = hire(build, b"Observer", pi, desk=8)
        client = Mcp(build, 4, "pi")
        low_mcp = Mcp(build, 2, "pi")

        def crash(id):
            assert request(build, PROMPT, id, prompt=EXIT).ok
            away(client, observer, id, "CLI exited")

        # A temporary lead below an available boss inherits that reporting line.
        lead_mcp = Mcp(build, 0, "pi")
        grandchild_mcp = Mcp(build, 3, "pi")
        crash(high)
        assert client.agents(observer)[grandchild]["parent_id"] == lead
        assert request(build, GET, grandchild).agent(grandchild).acting_lead
        assert lead_mcp.tool(SEND, {"agent_id": grandchild, "message": "Please cover High"})["message_id"]
        assert "Ask your parent" in grandchild_mcp.tool(
            ASK_USER, {"questions": [{"question": "Which option?", "allowFreeform": True}]}, error=True)
        assert request(build, RETURN, high).ok
        wait_ready(build, high)
        assert client.agents(observer)[grandchild]["parent_id"] == high
        wait_ready(build, lead)

        crash(lead)
        assert request(build, GET, lead).agent(lead).substitute == low
        roster = client.agents(observer)
        assert "parent_id" not in roster[low] and roster[high]["parent_id"] == low
        assert roster[grandchild]["parent_id"] == high
        start = len(office.log.read_text(errors="replace"))
        source = build.parent / MODULE
        publish(source, source.read_text() + "\n// reload with an away lead\n")
        active = wait_for(office.app, office.log, f"{MODULE}: Activated generation", start)
        wait_for(office.app, office.log, "OFFICE: Loaded", active)
        assert client.agents(observer)[high]["parent_id"] == low
        assert request(build, PROMPT, low, prompt=HOLD).ok
        until(lambda: b"Partial answer" in request(build, GET, low).transcript, "temporary lead busy")
        low_mcp.tool(ASK_USER, {"questions": [{"question": "Which option?", "allowFreeform": True}]})
        ready = until(lambda: (reply if (reply := request(build, GET, low)).question.id and
                               not reply.agent(low).busy else None), "temporary lead asks user")
        assert request(build, DISMISS_QUESTION, low, question_id=ready.question.id).ok
        wait_ready(build, low)

        added = hire(build, b"New", pi, lead, desk=5)
        assert client.agents(observer)[added]["parent_id"] == low
        assert request(build, EDIT, added, name=b"New", set_parent=1, parent_id=observer, **pi).ok
        assert client.agents(observer)[added]["parent_id"] == observer
        fired = hire(build, b"Leaving", pi, lead, desk=6)
        assert request(build, DELETE, fired).ok
        assert fired not in client.agents(observer)

        # Keep the handover pending so the next lead turn is the failure below.
        wait_ready(build, low)
        partial = request(build, GET, low).transcript.count(b"Partial answer")
        assert request(build, PROMPT, low, prompt=HOLD).ok
        until(lambda: request(build, GET, low).transcript.count(b"Partial answer") > partial, "Low is working")
        assert request(build, RETURN, lead).ok
        wait_ready(build, lead)
        assert client.agents(observer)[low]["parent_id"] == lead
        assert client.agents(observer)[added]["parent_id"] == observer

        fail(build, lead)
        away(client, observer, lead, "Test provider error")
        assert request(build, CANCEL, low).ok
        wait_ready(build, low)
        crash(low)
        assert request(build, GET, lead).agent(lead).substitute == high
        crash(high)
        assert request(build, GET, lead).agent(lead).substitute == grandchild
        crash(grandchild)
        assert not request(build, GET, lead).agent(lead).substitute
        assert client.agents(observer)[low]["parent_id"] == lead

        launch_count = len(launches(build))

    with open_office() as office:
        client = restarted_client(office.build, launch_count, observer)
        assert client.agents(observer)[low]["parent_id"] == lead
        assert request(office.build, RETURN, lead).ok
        wait_ready(office.build, lead)
        assert client.agents(observer)[lead]["state"] == "idle"


def test_substitute_persistence(open_office):
    def substitute(build, id):
        return request(build, GET, id).agent(id).substitute

    def history(build, id):
        return request(build, GET, id).transcript

    def check_in(build, id):
        return history(build, id).count(b"You: Office check-in replies for the temporary lead.")

    with open_office() as office:
        build, pi = office.build, HARNESSES["pi"]
        lead = hire(build, b"Lead", pi, desk=1)
        high = hire(build, b"High", pi, lead, desk=4)
        observer = hire(build, b"Observer", pi, desk=8)
        client = Mcp(build, 2, "pi")
        assert request(build, PROMPT, lead, prompt=EXIT).ok
        away(client, observer, lead, "CLI exited")
        assert substitute(build, lead) == high
        until(lambda: check_in(build, high) == 1, "initial check-in")

        low = hire(build, b"Low", pi, lead, desk=2)
        assert substitute(build, lead) == high
        assert request(build, PROMPT, low, prompt=EXIT).ok
        away(client, observer, low, "CLI exited")
        assert request(build, RETURN, low).ok
        wait_ready(build, low)
        assert substitute(build, lead) == high
        starting = hire(build, b"Starting", HARNESSES["copilot"], desk=7)
        launch_count = len(launches(build))
        (build / "copilot-open-hold").touch()

    with open_office() as office:
        build = office.build
        client = restarted_client(build, launch_count, observer)
        wait_ready(build, low)
        until(lambda: len(launches(build)) == launch_count + 4, "all available CLIs launched")
        startup = request(build, GET, starting).agent(starting)
        assert startup.running and startup.starting
        assert substitute(build, lead) == high
        assert check_in(build, high) == 1 and check_in(build, low) == 0

        assert request(build, EDIT, high, name=b"High", set_parent=1, parent_id=observer, **pi).ok
        assert substitute(build, lead) == low
        until(lambda: b"You: A temporary lead is covering for an away employee." in history(build, low),
              "check-in started")
        assert check_in(build, low) == 0
        assert b"You: A temporary lead is covering for an away employee." not in history(build, starting)
        (build / "copilot-open-release").touch()
        until(lambda: check_in(build, low) == 1, "check-in includes the employee that was starting")
        assert b"Starting:" in history(build, low)
        assert b"You: A temporary lead is covering for an away employee." in history(build, starting)
        assert check_in(build, high) == 1
        assert client.agents(observer)[low]["state"] != "away"


def test_waiting_messages(open_office):
    """The CLI exits while Pi has a text of the user and a message of another agent in its queue."""
    with open_office() as office:
        build = office.build
        boss = hire(build, b"Lead", HARNESSES["pi"])
        member = hire(build, b"Member", HARNESSES["pi"], boss)
        client = Mcp(build, 0, "pi")
        assert request(build, PROMPT, member, prompt=HOLD).ok
        until(lambda: b"Partial answer" in request(build, GET, member).transcript, "held turn")
        steer(build, member, KEPT)
        client.tool(SEND, {"agent_id": member, "message": KEPT})
        until(lambda: [kind for kind, _ in inputs(build, 1)] == ["prompt", "steer", "steer"], "two steers")
        os.kill(int(launches(build)[1].split()[1]), signal.SIGKILL)
        away(client, boss, member, "CLI exited")

        def notices():
            return [text for _, text in inputs(build, 0) if "Clanker could not deliver message" in text]

        until(notices, "delivery notice")
        assert request(build, GET, member, take_unsent=1).unsent == KEPT.encode()
        assert not request(build, GET, member, take_unsent=1).unsent
        assert request(build, RETURN, member).ok
        wait_ready(build, member)
        assert request(build, PROMPT, member, prompt=b"After return").ok
        until(lambda: b": After return" in request(build, GET, member).transcript, "answer after return")
        wait_ready(build, member)
        assert inputs(build, 2) == [["prompt", "After return"]]
        assert len(notices()) == 1 and not request(build, GET, member).unsent


def test_prompt_while_starting(open_office):
    """A returned text stays saved while the next prompt waits for the CLI to start."""
    newer = "Newer prompt"

    def unsent(build, id):
        return request(build, GET, id, take_unsent=1).unsent.decode()

    with open_office() as office:
        build = office.build
        hold, release = build / "copilot-open-hold", build / "copilot-open-release"
        folder = Path(office.env["XDG_STATE_HOME"]) / "clanker-office"

        def saved(text):
            def check():
                texts = [path.read_text() for path in folder.glob(f"*/agent-{id}.unsent")]
                return texts == ([text] if text else [])
            until(check, f"saved text {text!r}")

        hold.touch()
        reply = request(build, CREATE, name=b"Starter", **HARNESSES["copilot"])
        assert reply.ok, reply.status
        id = reply.id
        steer(build, id, KEPT)
        saved(KEPT)
        assert request(build, STOP, id).ok
        steer(build, id, newer)
        saved(f"{KEPT}\n\n{newer}")
        release.touch()
        until(lambda: f": {newer}".encode() in request(build, GET, id).transcript, "newer prompt sent")
        wait_ready(build, id)
        saved(KEPT)
        assert unsent(build, id) == KEPT
        saved("")

        # A chat that takes the returned text leaves the waiting prompt in the file.
        reply = request(build, CREATE, name=b"Second", **HARNESSES["copilot"])
        assert reply.ok, reply.status
        id = reply.id
        steer(build, id, KEPT)
        assert request(build, STOP, id).ok
        steer(build, id, newer)
        saved(f"{KEPT}\n\n{newer}")
        assert unsent(build, id) == KEPT
        saved(newer)
        assert request(build, STOP, id).ok
        assert unsent(build, id) == newer
        steer(build, id, KEPT)
        assert request(build, STOP, id).ok
        steer(build, id, newer)
    with open_office() as office:
        assert unsent(office.build, id) == f"{KEPT}\n\n{newer}"
        assert not unsent(office.build, id)


def test_timed_return(open_office):
    with open_office() as office:
        build = office.build
        observer = hire(build, b"Observer", HARNESSES["pi"])
        limited = hire(build, b"Limited", HARNESSES["codex"], observer)
        client = Mcp(build, 0, "pi")
        (build.parent / "codex.mode").write_text("timed")
        fail(build, limited)
        reset = away(client, observer, limited, "usage limit")["away_until"]
        assert reset > time.time()
        until(lambda: client.agents(observer)[limited]["state"] == "idle", "automatic return and ready")
        assert client.agents(observer)[limited]["parent_id"] == observer


def test_meetings_and_return(open_office):
    with open_office() as office:
        build, pi = office.build, HARNESSES["pi"]
        lead = hire(build, b"Lead", pi, desk=1)
        second = hire(build, b"Second lead", pi, desk=2)
        member = hire(build, b"Member", pi, lead, desk=3)
        second_member = hire(build, b"Other member", pi, second, desk=4)

        def history(id):
            return request(build, GET, id).transcript

        for id in (lead, second):
            assert request(build, PROMPT, id, prompt=EXIT).ok
        notice = until(lambda: office.workers()[lead]["toast"] if office.workers()[lead]["away"] else "",
                       "lead's Away toast")
        assert "CLI exited" in notice and "Member" in notice
        until(lambda: office.workers()[second]["away"], "second lead away")
        for id in (member, second_member):
            until(lambda: b"You: Office check-in replies for the temporary lead." in history(id), "check-in delivered")
            assert history(id).count(b"You: A temporary lead is covering for an away employee.") == 1
            assert b"Member:" in history(id) and b"Other member:" in history(id)
            wait_ready(build, id)

        before = {id: history(id) for id in (lead, second)}
        plate = windows(office)["settings"]["nameplates"][0]
        tooltip(office, center(plate), "Lead", "Away", "CLI exited", "Manual Return")
        if os.getenv(SCREENSHOT_ENV):
            for theme in (DEFAULT, GREEN, RETRO):
                select_theme(office, theme)
                for label, time in (("day", "12:00"), ("night", "23:30")):
                    set_time(office, time)
                    office.screenshot(f"away-desk-{theme}-{label}.png")
                open_prop(office, TABLE, NAME)
                tab(office, "Team")
                office.screenshot(f"away-team-{theme}.png")
                close(office)

        open_prop(office, TABLE, NAME)
        tab(office, "Team")
        shown(office, "away employees in the Team tab", lambda state: controls(state, "Return", "Lead") and
              controls(state, "Return", "Second lead"))
        press(office, "Call Break")
        shown(office, "break started", lambda state: not state["open"])
        assert all(not office.workers()[id]["walking"] for id in before)

        open_prop(office, TABLE, NAME)
        tab(office, "Team Retro")
        press(office, "Start Retro")
        shown(office, "retro finished", lambda state: controls(state, "Start Retro"))
        assert "Lead:" not in open_feed(office) and "Second lead:" not in open_feed(office)
        tab(office, "All-Hands")
        write(office, "Message", "An Office message")
        tap(office, "Return")
        for id in (member, second_member):
            until(lambda: b"You: An Office message" in history(id), "all-hands received")
        assert all(history(id) == transcript for id, transcript in before.items())
        close(office)

        click_at(office, center(windows(office)["settings"]["nameplates"][0]))
        monitor_shown(office, "away employee's computer", lambda state: state["desk"] == 1)
        office.xdo("type", "--delay", "15", "Keep this draft")
        monitor_shown(office, "typed draft", lambda state: state["chat"]["draft"] == "Keep this draft")
        press_monitor(office, "Send")
        monitor_shown(office, "prompt refused with instructions",
                      lambda state: "Click Return" in state["notice"] or "Click Return" in state["chat"]["notice"])
        assert b"Keep this draft" not in history(lead)
        monitor_shown(office, "refused draft kept", lambda state: state["chat"]["draft"] == "Keep this draft")
        wait_ready(build, member)
        assert request(build, PROMPT, member, prompt=HOLD).ok
        until(lambda: b"Partial answer" in history(member), "temporary lead is working")
        press_monitor(office, "Return")
        wait_ready(build, lead)
        # A handover waits for the former lead's current turn.
        assert request(build, GET, member).agent(member).busy
        assert b"You: You were the temporary lead for Lead." not in history(member)
        assert request(build, CANCEL, member).ok
        until(lambda: b"You: Office handover from Member:" in history(lead), "return handover delivered")
        wait_ready(build, lead)
        monitor_shown(office, "preserved draft ready to send",
                      lambda state: state["chat"]["draft"] == "Keep this draft" and
                      any(control["name"] == "Send" for control in state["controls"]))
        press_monitor(office, "Send")
        until(lambda: b"You: Keep this draft" in history(lead), "kept draft sent")
        close_monitor(office)
        assert history(member).count(b"You: You were the temporary lead for Lead.") == 1

        open_prop(office, TABLE, NAME)
        tab(office, "Team")
        press(office, "Return", "Second lead")
        wait_ready(build, second)
        until(lambda: b"You: Office handover from Other member:" in history(second), "second return handover delivered")
        assert history(second_member).count(b"You: You were the temporary lead for Second lead.") == 1


def main():
    with office_window(setup=setup) as open_office:
        test_away(open_office)
    with office_window(setup=setup) as open_office:
        test_reporting(open_office)
    with office_window(setup=setup) as open_office:
        test_substitute_persistence(open_office)
    with office_window(setup=setup) as open_office:
        test_waiting_messages(open_office)
    with office_window(setup=setup) as open_office:
        test_prompt_while_starting(open_office)
    with office_window(setup=setup) as open_office:
        test_timed_return(open_office)
    with office_window(setup=setup) as open_office:
        test_meetings_and_return(open_office)
    print("PASS: Office failure signals, blocked delivery, temporary reporting, reload, meetings, and Return")


if __name__ == "__main__":
    main()
