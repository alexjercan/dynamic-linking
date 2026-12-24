"""The coffee table of the Office: team, retro, and all-hands, with fake CLIs of all five harnesses."""

import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory

from test_chat import ANSWER, GET, LIST, PROMPT, QuestionAnswer, request, until
from test_mcp import ASK_USER, Mcp
from test_office_monitor import speech
from test_office_props import close, controls, open_prop, press, props, shown, write
from test_office_sim import HARNESSES, HOLD, hire, office_window
from test_office_theme import DEFAULT, GREEN, RETRO, center, click_at, open_clock, settings
from test_office_ui import tap, tooltip
from test_voice import PCM, PCM_PATH, TAIL, fake_recorder

TABLE = (832, 336)
NAME = "Coffee table"
QUESTION = b"Quick friendly team retro at the coffee table"
COMBINE = b"You combine the notes of the team retro"


def feed(office):
    """The messages of the open tab: name, state, and text. The takeaways have the name "<agent> combines"."""
    result = []
    for line in open_feed(office).splitlines():
        head, _, state = line.partition(": ")
        if head.removesuffix(" combines") in HARNESSES or head == "You":
            result.append((head, state, ""))
        elif result:
            result[-1] = (*result[-1][:2], result[-1][2] + line)
    return result


def open_feed(office):
    return shown(office, "open table", lambda state: state["open"] == NAME)["detail"]


def answered(office, names, text):
    """The newest message of each agent is complete and has the text."""
    def check():
        newest = {name: (state, reply) for name, state, reply in feed(office)}
        return newest if all(newest.get(name, ("", ""))[0] == "Done" and text in newest[name][1] for name in names) else None
    try:
        return until(check, f"answers of {names}", timeout=20)
    except AssertionError as error:
        error.add_note(str(feed(office)))
        raise


def tab(office, name):
    press(office, "Tab", name)
    office.xdo("sleep", "0.1")


def window_size(office):
    """The corner controls move when the window changes its size."""
    state = shown(office, "close button", lambda state: controls(state, "X"))
    control = controls(state, "X")[0]
    return control["x"], control["y"]


def transcripts(office, ids):
    return {id: request(office.build, GET, id).transcript for id in ids.values()}


def idle(office, ids):
    until(lambda: not any(agent.busy for agent in request(office.build, LIST).agents[:len(ids)]), "all idle")


def test_team(office, ids):
    tooltip(office, TABLE, NAME, "Click for the team")
    # One agent works. The others are idle.
    worker = ids["pi"]
    assert request(office.build, PROMPT, worker, prompt=HOLD).ok
    office.at(worker, "desk")
    before = transcripts(office, ids)
    state = open_prop(office, TABLE, NAME)
    names = {control["name"] for control in state["controls"]}
    assert names == {"X", "Tab", "Call Break", "Employees"}, "the cards of the employees are not buttons"
    office.screenshot("coffee-team.png")
    size = window_size(office)
    for name, hidden in ("Team Retro", ("Send", "Call Break")), ("All-Hands", ("Send", "Start Retro")), ("Team", ("Message", "Mic")):
        tab(office, name)
        state = props(office)
        assert not any(controls(state, control) for control in hidden), (name, state)
        assert window_size(office) == size, "all tabs have the same size"
    press(office, "Call Break")
    shown(office, "room is visible", lambda state: not state["open"])
    for name, id in ids.items():
        if id != worker:
            office.at(id, "coffee table")
    office.screenshot("coffee-break.png")
    assert office.workers()[worker]["place"] == "desk"
    assert transcripts(office, ids) == before, "a break sends no messages"
    spots = {(worker["x"], worker["y"]) for worker in office.workers().values()}
    assert len(spots) == len(ids), "everybody has a spot"
    # The break ends without a click.
    for id in ids.values():
        if id != worker:
            office.at(id, "lounge")


def test_retro(office, ids, boss):
    # Three agents work. pi takes the message in its turn. claude and agy stop their turns first, and agy is slow.
    assert request(office.build, LIST).agent(ids["pi"]).busy
    assert request(office.build, PROMPT, ids["claude"], prompt=HOLD).ok
    assert request(office.build, PROMPT, ids["agy"], prompt=b"Delay cancellation").ok
    open_prop(office, TABLE, NAME)
    tab(office, "Team Retro")
    press(office, "Start Retro")
    for id in ids.values():
        office.at(id, "coffee table")
    others = [name for name in ids if name != "agy"]
    answered(office, others, "turn")
    state = props(office)
    assert not controls(state, "Start Retro"), "a running retro does not start again"
    assert not any(name.endswith(" combines") for name, *_ in feed(office)), "the takeaways need all answers"
    office.screenshot("coffee-retro.png")
    (office.build / "cancel-release").touch()
    answered(office, ids, "turn")
    lead = next(name for name, id in ids.items() if id == boss)
    answered(office, [f"{lead} combines"], "turn")
    shown(office, "retro can start again", lambda state: controls(state, "Start Retro"))
    for name, id in ids.items():
        text = request(office.build, GET, id).transcript
        assert text.count(b"You: " + QUESTION) == 1, name
        assert text.count(b"You: " + COMBINE) == (id == boss), name
        # The boss gets the answers of the others.
        assert all(f"\n\n{other}: ".encode() in text for other in ids) == (id == boss), name
    office.screenshot("coffee-takeaways.png")
    # A reply goes only to the agent that has the takeaways.
    write(office, "Message", "Apply them to AGENTS.md")
    tap(office, "Return")
    if lead == "codex":
        answered(office, [lead], "Codex turn")
    else:
        answered(office, [lead], "Apply them to AGENTS.md")
    assert [entry[2] for entry in feed(office) if entry[0] == "You"] == ["Apply them to AGENTS.md"]
    for name, id in ids.items():
        assert (b"Apply them" in request(office.build, GET, id).transcript) == (id == boss), name
    close(office)
    tooltip(office, TABLE, "Team Retro: 1 of 1 answered")
    for id in ids.values():
        office.at(id, "lounge")


def test_all_hands(office, ids, clients):
    # The boss has a question, so it cannot take a message. The window says so, and the others get it.
    asker = ids["pi"]
    assert request(office.build, PROMPT, asker, prompt=HOLD).ok
    clients["pi"].tool(ASK_USER, {"questions": [{"question": "Which color?", "allowFreeform": True}]})
    until(lambda: request(office.build, LIST).agent(asker).waiting, "open question")
    others = [name for name in ids if name != "pi"]
    open_prop(office, TABLE, NAME)
    tab(office, "All-Hands")
    write(office, "Message", "Release is on Friday")
    press(office, "Send")
    shown(office, "refused message", lambda state: "1 of 5 agents did not get" in state["notice"])
    # The fake Codex does not repeat the message.
    answered(office, ["codex"], "Codex turn")
    answered(office, [name for name in others if name != "codex"], "Release is on Friday")
    assert any(name == "pi" and "Answer its question first" in state for name, state, _ in feed(office)), feed(office)
    shown(office, "sent text is gone", lambda state: not controls(state, "Send"))
    office.screenshot("coffee-all-hands.png")
    question = request(office.build, GET, asker).question
    answers = (QuestionAnswer * 3)(QuestionAnswer(0, b"Blue"))
    until(lambda: request(office.build, ANSWER, asker, question_id=question.id, answers=answers).ok, "answer")
    idle(office, ids)
    # The next message comes below. The text stays when the window closes or another tab opens.
    write(office, "Message", "Thanks")
    close(office)
    open_prop(office, TABLE, NAME)
    tab(office, "Team Retro")
    assert "Friday" not in open_feed(office)
    tab(office, "All-Hands")
    press(office, "Send")
    answered(office, [name for name in ids if name != "codex"], "Thanks")
    messages = [entry[2] for entry in feed(office) if entry[0] == "You"]
    assert messages == ["Release is on Friday", "Thanks"], messages
    assert len(feed(office)) == 2 * (len(ids) + 1), feed(office)
    # A private message later is not part of the meeting.
    assert request(office.build, PROMPT, asker, prompt=b"Only for you").ok
    until(lambda: b"Only for you" in request(office.build, GET, asker).transcript, "private message")
    idle(office, ids)
    office.xdo("sleep", "0.5")
    assert "Only for you" not in open_feed(office)
    close(office)


def test_dictation(office, ids, service):
    """The microphone writes into the message. Closing the window stops it."""
    path = Path(office.env["XDG_STATE_HOME"]) / "clanker-office/voice.json"
    path.parent.mkdir(mode=0o700, exist_ok=True)
    path.write_text(json.dumps({"url": "", "model": "", "keyEnv": ""}))
    path.chmod(0o600)
    open_prop(office, TABLE, NAME)
    press(office, "Mic")
    shown(office, "missing speech-to-text service", lambda state: "Open the clock settings and select Dictation." in state["notice"])
    path.write_text(json.dumps(service))
    path.chmod(0o600)
    press(office, "Mic")
    shown(office, "recording", lambda state: controls(state, "Rec"))
    office.xdo("sleep", "0.5")
    office.screenshot("coffee-recording.png")
    press(office, "Rec")
    # Both parts of the speech are in the message.
    press(office, "Send")
    answered(office, [name for name in ids if name != "codex"], "hello world again")
    # Enter stops the recording and sends the message after the last text.
    idle(office, ids)
    press(office, "Mic")
    shown(office, "recording before Enter", lambda state: controls(state, "Rec"))
    office.xdo("sleep", "0.5")
    tap(office, "Return")
    answered(office, [name for name in ids if name != "codex"], "send this now")
    press(office, "Mic")
    shown(office, "last recording", lambda state: controls(state, "Rec"))
    close(office)
    state = open_prop(office, TABLE, NAME)
    assert controls(state, "Mic") and not controls(state, "Send"), state
    close(office)


def test_themes(office):
    for theme in (GREEN, RETRO, DEFAULT):
        state = open_clock(office)
        click_at(office, center(state["themes"][theme]))
        settings(office, theme, theme=theme)
        tap(office, "Escape")
        settings(office, "closed settings", open=False)
        assert "Thanks" in open_prop(office, TABLE, NAME)["detail"]
        for name in ("Team", "Team Retro", "All-Hands"):
            tab(office, name)
            office.screenshot(f"coffee-{theme}-{name}.png".lower().replace(" ", "-"))
        close(office)


def main():
    with TemporaryDirectory(prefix="clanker-speech-") as folder:
        os.environ[PCM_PATH] = str(Path(folder) / "clip.pcm")
        Path(os.environ[PCM_PATH]).write_bytes(PCM + TAIL)
        with office_window() as open_office, speech("hello world", "again", "send this", "now") as service, open_office() as office:
            fake_recorder(Path(office.env["PATH"].split(os.pathsep)[0]))
            ids, clients = {}, {}
            for index, (name, config) in enumerate(HARNESSES.items()):
                ids[name] = hire(office.build, name.encode(), config, next(iter(ids.values()), 0))
                clients[name] = Mcp(office.build, index, name)
            for id in ids.values():
                office.settled(id)
            test_team(office, ids)
            test_retro(office, ids, next(iter(ids.values())))
            test_all_hands(office, ids, clients)
            test_dictation(office, ids, service)
            test_themes(office)
    print("PASS: Office coffee table: team, break, retro, all-hands, and dictation with all harnesses")


if __name__ == "__main__":
    main()
