"""The popups above the Office employees that speak, with fake CLIs of all five harnesses and real input."""

from test_chat import CANCEL, GET, LIST, PROMPT, request, until
from test_mcp import SEND, Mcp
from test_office_sim import HARNESSES, HOLD, hire, office_window
from test_office_ui import click, inside, move, reply_to, shown, tap, tooltip
from test_office_props import close, open_prop

LONG = "Please verify the build, the tests, and the documents before you merge the branch, and then tell me what failed."
TABLE = (832, 336)
AWAY = (480, 500)  # The floor, without a prop or an employee.


def toast(office, id, *texts):
    """Wait for a popup on the screen."""
    def check():
        worker = office.workers()[id]
        return worker if worker["toast_area"][2] and all(text in worker["toast"] for text in texts) else None
    try:
        worker = until(check, f"popup of {id} with {texts}")
    except AssertionError as error:
        error.add_note(str(office.workers()))
        raise
    inside(worker["toast_area"])
    return worker


def gone(office, id):
    until(lambda: not office.workers()[id]["toast_area"][2], f"end of the popup of {id}")


def middle(area):
    x, y, width, height = area
    return x + width // 2, y + height // 2


def ask(office, id, text):
    assert request(office.build, PROMPT, id, prompt=text.encode()).ok


def test_reply(office, id, name):
    move(office, AWAY)
    office.settled(id)
    ask(office, id, "Clean the to-dos")
    worker = toast(office, id, "turn")
    if name != "codex":
        assert "Clean the to-dos" in worker["toast"], "the popup shows the reply"
    # It stays while the mouse is on it, and has no tooltip.
    move(office, middle(worker["toast_area"]))
    office.xdo("sleep", "0.3")
    left = office.workers()[id]["toast_left"]
    office.xdo("sleep", "2.5")  # Longer than a popup at the speed of the test.
    assert office.workers()[id]["toast_left"] == left > 0
    assert not shown(office, "no tooltip", bubble=0)["tooltip"]
    office.screenshot(f"toast-{name}.png")
    move(office, AWAY)
    gone(office, id)


def test_peer(office, sender, recipient, name, client):
    move(office, AWAY)
    client.tool(SEND, {"agent_id": recipient, "message": LONG})
    worker = toast(office, sender, f"-> {name}: Please verify")
    height = worker["toast_area"][3]
    move(office, middle(worker["toast_area"]))
    office.xdo("sleep", "0.2")
    office.screenshot(f"toast-peer-{sender}.png")
    move(office, AWAY)
    gone(office, sender)
    return height


def idle(office):
    until(lambda: not any(agent.busy for agent in request(office.build, LIST).agents[:len(HARNESSES)]), "all idle")


def test_quiet(office, boss, worker, clients):
    """The turn that the message of the boss starts at a worker makes no popup, but a reply of the boss does."""
    idle(office)
    move(office, AWAY)
    gone(office, worker)
    clients[boss].tool(SEND, {"agent_id": worker, "message": "Quiet work"})
    def replied():
        assert not office.workers()[worker]["toast"], office.workers()[worker]
        reply = request(office.build, GET, worker)
        _, prompt, answer = reply.transcript.rpartition(b'"Quiet work"}')
        return prompt and b"Agent: " in answer and not reply.agent(worker).busy
    try:
        until(replied, "quiet turn")
    except AssertionError as error:
        error.add_note(repr(request(office.build, GET, worker).transcript[-600:]))
        raise
    office.xdo("sleep", "0.3")
    assert not office.workers()[worker]["toast"]
    gone(office, boss)
    clients[worker].tool(SEND, {"agent_id": boss, "message": "Finished work"})
    toast(office, boss, "Finished work")
    # A cancelled turn has no final reply.
    idle(office)
    gone(office, worker)
    ask(office, worker, HOLD.decode())
    until(lambda: request(office.build, LIST).agent(worker).busy, "busy")
    assert request(office.build, CANCEL, worker).ok
    idle(office)
    office.xdo("sleep", "0.3")
    assert not office.workers()[worker]["toast"]


def test_click(office, id):
    office.settled(id)
    ask(office, id, "Open the bubble")
    move(office, middle(toast(office, id, "turn")["toast_area"]))
    office.xdo("sleep", "0.2")
    worker = toast(office, id)
    move(office, middle(worker["toast_area"]))
    click(office)
    shown(office, "bubble from the popup", bubble=id)
    gone(office, id)
    # The open bubble shows the next reply.
    ask(office, id, "Read this here")
    reply_to(office, id, b"Read this here")
    office.xdo("sleep", "0.3")
    assert not office.workers()[id]["toast"]
    tap(office, "Escape")
    shown(office, "closed bubble", bubble=0)


def test_computer(office, id):
    desk = office.workers()[id]["desk"]
    tap(office, str(desk))
    until(lambda: shown(office, "computer")["monitor"]["desk"] == desk, "open computer")
    ask(office, id, "Read this there")
    reply_to(office, id, b"Read this there")
    office.xdo("sleep", "0.3")
    assert not office.workers()[id]["toast"]
    tap(office, "Escape")
    until(lambda: shown(office, "computer")["monitor"]["desk"] == 0, "closed computer")


def test_window(office, id):
    """A window is in front of the popups and keeps the mouse."""
    open_prop(office, TABLE, "Coffee table")
    ask(office, id, "Behind the window")
    move(office, middle(toast(office, id, "turn")["toast_area"]))
    gone(office, id)
    close(office)


def test_crowd(office, ids):
    move(office, AWAY)
    for id in ids:
        ask(office, id, "Say something at the same time as all the others, please")
    for id in ids:
        toast(office, id, "turn")
    office.screenshot("toast-crowd.png")


def main():
    with office_window() as open_office, open_office() as office:
        ids, clients = {}, {}
        for index, (name, config) in enumerate(HARNESSES.items()):
            ids[name] = hire(office.build, name.encode(), config, next(iter(ids.values()), 0))
            clients[ids[name]] = Mcp(office.build, index, name)
        names = {id: name for name, id in ids.items()}
        boss, *workers = ids.values()
        for id, name in names.items():
            test_reply(office, id, name)
        for id in names:
            other = workers[0] if id == boss else boss
            test_peer(office, id, other, names[other], clients[id])
        for worker in workers:
            test_quiet(office, boss, worker, clients)
        test_click(office, workers[-1])
        test_computer(office, workers[-1])
        test_window(office, workers[-1])
        test_crowd(office, names)
    print("PASS: Office popups: replies, messages, hover, click, and quiet work with all harnesses")


if __name__ == "__main__":
    main()
