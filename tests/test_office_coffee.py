"""The coffee table of the Office: team retro, all-hands, and coffee break, with fake CLIs of all five harnesses."""

from test_chat import ANSWER, GET, LIST, PROMPT, QuestionAnswer, request, until
from test_mcp import ASK_USER, Mcp
from test_office_props import close, controls, open_prop, press, shown, write
from test_office_sim import HARNESSES, HOLD, hire, office_window
from test_office_theme import DEFAULT, GREEN, RETRO, center, click_at, open_clock, settings
from test_office_ui import tap, tooltip

TABLE = (832, 336)
NAME = "Coffee table"
QUESTION = b"Quick friendly team retro at the coffee table"
LEADS, REPORTS = b"You lead this retro", b"send it to your boss with send_message"


def feed(office):
    """The state and the reply of each agent, by name."""
    result, name = {}, None
    for line in open_feed(office).splitlines():
        head, _, state = line.partition(": ")
        if head in HARNESSES:
            name = head
            result[name] = (state, "")
        elif name:
            result[name] = (result[name][0], result[name][1] + line)
    return result


def open_feed(office):
    return shown(office, "open table", lambda state: state["open"] == NAME)["detail"]


def answered(office, names, text):
    def check():
        replies = feed(office)
        return replies if all(replies.get(name, ("", ""))[0] == "Answered" and text in replies[name][1] for name in names) else None
    try:
        return until(check, f"answers of {names}", timeout=20)
    except AssertionError as error:
        error.add_note(str(feed(office)))
        raise


def transcripts(office, ids):
    return {id: request(office.build, GET, id).transcript for id in ids.values()}


def idle(office, ids):
    until(lambda: not any(agent.busy for agent in request(office.build, LIST).agents[:len(ids)]), "all idle")


def test_break(office, ids):
    tooltip(office, TABLE, NAME, "Click for a retro")
    # One agent works. The others are idle.
    worker = ids["pi"]
    assert request(office.build, PROMPT, worker, prompt=HOLD).ok
    office.at(worker, "desk")
    before = transcripts(office, ids)
    state = open_prop(office, TABLE, NAME)
    assert not controls(state, "All-Hands"), "an empty message is not sent"
    office.screenshot("coffee-empty.png")
    press(office, "Coffee Break")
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
    press(office, "Team Retro")
    for id in ids.values():
        office.at(id, "coffee table")
    others = [name for name in ids if name != "agy"]
    answered(office, others, "turn")
    state = shown(office, "one open reply", lambda state: "agy: " in state["detail"] and "agy: Answered" not in state["detail"])
    assert not controls(state, "Team Retro"), "a running retro does not start again"
    office.screenshot("coffee-retro.png")
    (office.build / "cancel-release").touch()
    answered(office, ids, "turn")
    shown(office, "retro can start again", lambda state: controls(state, "Team Retro"))
    for name, id in ids.items():
        text = request(office.build, GET, id).transcript
        assert text.count(b"You: " + QUESTION) == 1, name
        assert (LEADS in text) == (id == boss) and (REPORTS in text) == (id != boss), name
    close(office)
    tooltip(office, TABLE, "Team Retro: 5 of 5 answered")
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
    write(office, "Message", "Release is on Friday")
    press(office, "All-Hands")
    shown(office, "refused message", lambda state: "1 of 5 agents did not get" in state["notice"])
    # The fake Codex does not repeat the message.
    answered(office, ["codex"], "Codex turn 2")
    answered(office, [name for name in others if name != "codex"], "Release is on Friday")
    assert "Answer its question first" in feed(office)["pi"][0], feed(office)
    shown(office, "sent text is gone", lambda state: not controls(state, "All-Hands"))
    office.screenshot("coffee-all-hands.png")
    question = request(office.build, GET, asker).question
    answers = (QuestionAnswer * 3)(QuestionAnswer(0, b"Blue"))
    until(lambda: request(office.build, ANSWER, asker, question_id=question.id, answers=answers).ok, "answer")
    idle(office, ids)
    # The next message replaces the feed. The text stays when the window closes.
    write(office, "Message", "Thanks")
    close(office)
    open_prop(office, TABLE, NAME)
    press(office, "All-Hands")
    answered(office, ["codex"], "Codex turn 3")
    replies = answered(office, [name for name in ids if name != "codex"], "Thanks")
    assert not any("Friday" in reply for _, reply in replies.values()), replies
    # A private message later is not part of the meeting.
    assert request(office.build, PROMPT, asker, prompt=b"Only for you").ok
    until(lambda: b"Only for you" in request(office.build, GET, asker).transcript, "private message")
    idle(office, ids)
    office.xdo("sleep", "0.5")
    assert "Only for you" not in open_feed(office)
    close(office)


def test_themes(office):
    for theme in (GREEN, RETRO, DEFAULT):
        state = open_clock(office)
        click_at(office, center(state["themes"][theme]))
        settings(office, theme, theme=theme)
        tap(office, "Escape")
        settings(office, "closed settings", open=False)
        assert "Thanks" in open_prop(office, TABLE, NAME)["detail"]
        office.screenshot(f"coffee-{theme}.png")
        close(office)


def main():
    with office_window() as open_office, open_office() as office:
        ids, clients = {}, {}
        for index, (name, config) in enumerate(HARNESSES.items()):
            ids[name] = hire(office.build, name.encode(), config, next(iter(ids.values()), 0))
            clients[name] = Mcp(office.build, index, name)
        for id in ids.values():
            office.settled(id)
        test_break(office, ids)
        test_retro(office, ids, next(iter(ids.values())))
        test_all_hands(office, ids, clients)
        test_themes(office)
    print("PASS: Office coffee table: retro, all-hands, and coffee break with all harnesses")


if __name__ == "__main__":
    main()
