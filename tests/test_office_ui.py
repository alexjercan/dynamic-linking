"""The Office tooltips and the chat bubble, with fake CLIs of all five harnesses and real input."""

from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
from pathlib import Path
import re
from tempfile import TemporaryDirectory
from threading import Thread

from test_chat import GET, PROMPT, request, until
from test_mcp import ASK_USER, BACKGROUND_START, TODO_CREATE, TODO_UPDATE, Mcp
from test_office_sim import HARNESSES, HOLD, MODULE, hire, office_window
from test_reload import publish, wait_for
from test_voice import PCM, PCM_PATH, TAIL, fake_recorder
from test_workspace import CONFIGS

WIDTH, HEIGHT = 960, 512
SPOKEN = re.compile(rb"\x1e(?:You|Agent|Queued): [^\x1e]*[^\x1e\s]")
WHEEL_UP, WHEEL_DOWN = "4", "5"
# Points in the window at 1x.
POINTS = {"desk 1": (80, 180), "desk 8": (560, 340), "whiteboard": (320, 32), "server rack": (896, 80)}


def windows(office):
    return json.loads((office.build / "office-sim.json").read_text())


def shown(office, label, **fields):
    def check():
        state = windows(office)
        return state if all(state[key] == value for key, value in fields.items()) else None
    try:
        return until(check, label)
    except AssertionError as error:
        state = windows(office)
        error.add_note(str({key: value for key, value in state.items() if key != "workers"}))
        raise


def inside(area):
    x, y, width, height = area
    assert x >= 0 and y >= 0 and x + width <= WIDTH and y + height <= HEIGHT, area


def move(office, point):
    office.xdo("mousemove", "--window", office.window, *map(str, point))


def click(office, button="1"):
    office.xdo("mousedown", button, "sleep", "0.05", "mouseup", button)


def tap(office, *keys):
    """Hold each key for a moment, because a slow frame does not see a shorter press."""
    for key in keys:
        office.xdo("keydown", key, "sleep", "0.1", "keyup", key)


def tooltip(office, point, *texts):
    move(office, point)

    def check():
        state = windows(office)
        return state if state["tooltip"] and all(any(text in line for line in state["tooltip"]) for text in texts) else None
    try:
        state = until(check, f"tooltip with {texts}")
    except AssertionError as error:
        error.add_note(str(windows(office)["tooltip"]))
        raise
    inside(state["tooltip_area"])
    return state["tooltip"]


def open_bubble(office, id):
    office.hover(office.settled(id))
    click(office)
    state = shown(office, f"bubble of {id}", bubble=id)
    inside(state["bubble_area"])
    return state


def write(office, text):
    office.xdo("type", "--delay", "15", text)


def send(office, text):
    write(office, text)
    tap(office, "Return")


def reply_to(office, id, text):
    """Wait for the end of the turn that has this prompt."""
    def check():
        reply = request(office.build, GET, id)
        _, prompt, answer = reply.transcript.rpartition(b"You: " + text)
        return reply if prompt and b"Agent: " in answer and not reply.agent(id).busy else None
    return until(check, f"reply to {text}")


def test_chat(office, id, name, client):
    """The same conversation works with each harness."""
    build = office.build
    state = open_bubble(office, id)
    assert state["messages"] == 0
    send(office, "Hello office")
    reply = reply_to(office, id, b"Hello office")
    assert f"{name} turn 1".encode() in reply.transcript.lower()
    shown(office, "two messages", messages=2, notice=None)

    # The bubble hides tool calls. The fake Codex reports a tool only for this prompt.
    if name == "codex":
        assert request(build, PROMPT, id, prompt=b"Track a to-do").ok
        until(lambda: not request(build, GET, id).agent(id).busy, "tool turn")
    assert request(build, PROMPT, id, prompt=HOLD).ok
    client.tool(TODO_CREATE, {"title": f"Task of {name}"})
    until(lambda: b"Tool: " in request(build, GET, id).transcript, "tool record")
    client.tool(ASK_USER, {"questions": [
        {"question": "Which wall? " + "A long question scrolls. " * 60 + "End.",  # Longer than one TextFormat buffer.
         "options": ["North", "South " + "with a long reason " * 20], "allowFreeform": False},
        {"question": "Which **color** do you want for it?", "options": ["Red"], "allowFreeform": True}]})
    until(lambda: windows(office)["question"], "question in the bubble")
    until(lambda: not request(build, GET, id).agent(id).busy, "end of the turn")
    inside(windows(office)["bubble_area"])
    office.screenshot(f"question-{name}.png")
    # South with the keyboard, then a typed answer.
    tap(office, "Down", "space", "Return", "Down")
    send(office, "Dark blue")
    shown(office, "answered question", question=0)
    reply = until(lambda: (r := request(build, GET, id)).agent(id).busy == 0 and b"Typed answer: Dark blue" in r.transcript and r,
                  "answer in the conversation")
    assert b"Selected: South" in reply.transcript and b"Selected: Red" not in reply.transcript
    count = len(SPOKEN.findall(reply.transcript))
    shown(office, f"{count} spoken messages", messages=count)

    # Scroll back, and keep the place while the agent writes.
    for i in range(3):
        assert request(build, PROMPT, id, prompt=f"Line {i}\n\n".encode() + b"- item\n" * 8).ok
        until(lambda: not request(build, GET, id).agent(id).busy, "long reply")
    office.settled(id)  # The bubble moves with the employee.
    state = until(lambda: (s := windows(office))["scroll_limit"] and s, "long conversation")
    x, y, width, height = state["bubble_area"]
    move(office, (x + width // 2, y + height // 3))
    office.screenshot(f"chat-{name}.png")
    for _ in range(4):
        click(office, WHEEL_UP)
    state = until(lambda: (s := windows(office))["scroll"] and s, "scrolled back")
    assert not state["tooltip"], "The bubble covers the room"
    for _ in range(80):
        if windows(office)["scroll"] == 0:
            break
        click(office, WHEEL_DOWN)
    shown(office, "newest message", scroll=0)
    tap(office, "Escape")
    shown(office, "closed bubble", bubble=0)


def test_harnesses():
    with office_window() as open_office, open_office() as office:
        agents = {}
        for index, (name, config) in enumerate(HARNESSES.items()):
            id = hire(office.build, name.encode(), config)  # Only an agent without a parent can ask the user.
            agents[id] = name, Mcp(office.build, index, name)
        for id, (name, client) in agents.items():
            test_chat(office, id, name, client)


def test_tooltips(office, boss, helper, client):
    build = office.build
    board, rack = POINTS["whiteboard"], POINTS["server rack"]
    tooltip(office, board, "The board is empty")
    tooltip(office, rack, "No jobs")
    tooltip(office, POINTS["desk 8"], "Desk 8", "Free")
    worker = office.at(helper, "lounge")
    tooltip(office, (worker["x"] + 16, worker["y"] + 16), "Helper", "Idle", "Reports to Boss", CONFIGS["pi"]["model"].decode())
    worker = office.at(boss, "lounge")
    tooltip(office, (worker["x"] + 16, worker["y"] + 16), "Boss", "Idle", "Reports to you")
    office.screenshot("tooltip-boss.png")
    tooltip(office, POINTS["desk 1"], "Desk 1: Boss", "Idle", "No to-dos")

    task = client.tool(TODO_CREATE, {"title": "Paint the wall " + "very " * 25 + "carefully"})
    id = task["id"]
    tooltip(office, board, "0 of 1 done", f"#{id} Pending: Paint the wall")
    client.tool(TODO_UPDATE, {"id": id, "status": "in_progress", "assigned_to": boss})
    tooltip(office, POINTS["desk 1"], f"Works on #{id} Paint the wall")
    office.screenshot("tooltip-desk.png")
    for number in range(14):
        client.tool(TODO_CREATE, {"title": f"Chair {number}"})
    tooltip(office, board, "0 of 15 done", "+5 more")
    office.screenshot("tooltip-whiteboard.png")
    client.tool(BACKGROUND_START, {"argv": ["sleep", "60"]})
    client.tool(BACKGROUND_START, {"argv": ["false"]})
    lines = tooltip(office, rack, "running", "failed")
    assert "running" in lines[1] and "sleep" in lines[1], lines
    office.screenshot("tooltip-rack.png")
    assert request(build, GET, boss).ok


def press(office, name):
    """Click a button of the bubble."""
    x, y, width, height = until(lambda: (area := windows(office)[name])[2] and area, f"{name} button")
    move(office, (x + width // 2, y + height // 2))
    office.xdo("sleep", "0.05")
    click(office)


def test_stop(office, id):
    """The button is Stop during a turn, and Send as soon as there is text."""
    build = office.build
    open_bubble(office, id)
    shown(office, "Send while idle", stops=False)
    assert request(build, PROMPT, id, prompt=HOLD).ok
    office.at(id, "desk")  # The bubble moves with the employee, so wait before a click.
    shown(office, "Stop during the turn", stops=True)
    office.screenshot("chat-stop.png")
    write(office, "Go left")
    shown(office, "Send while typing", stops=False, draft="Go left")
    office.screenshot("chat-steer.png")
    office.xdo("keydown", "ctrl", "keydown", "a", "sleep", "0.1", "keyup", "a", "keyup", "ctrl")
    tap(office, "BackSpace")
    shown(office, "Stop with an empty field", stops=True, draft="")
    kept = b"Queue without finishing"
    messages = windows(office)["messages"]
    assert request(build, PROMPT, id, prompt=kept).ok
    shown(office, "queued message", messages=messages + 1)  # The bubble grows, and the button moves.
    press(office, "send")
    until(lambda: not request(build, GET, id).agent(id).busy, "stopped turn")
    assert b"[Turn cancelled]" in request(build, GET, id).transcript
    shown(office, "queued message in the draft", stops=False, draft=kept.decode())
    office.xdo("keydown", "ctrl", "keydown", "a", "sleep", "0.1", "keyup", "a", "keyup", "ctrl")
    tap(office, "BackSpace")
    shown(office, "erased draft", stops=False, draft="")
    office.settled(id)
    tap(office, "Escape")
    shown(office, "closed bubble", bubble=0)


def test_window(office, helper):
    """Close and open the bubble, and keep the unsent text."""
    build = office.build
    open_bubble(office, helper)
    write(office, "Unsent words")
    move(office, (5, HEIGHT - 5))
    click(office)
    shown(office, "closed by a click outside", bubble=0)
    open_bubble(office, helper)
    # New code opens the same bubble with the same text.
    start = len(office.log.read_text(errors="replace"))
    source = office.build.parent / MODULE
    publish(source, source.read_text() + "\n// reload\n")
    wait_for(office.app, office.log, f"{MODULE}: Activated generation 2", start)
    shown(office, "bubble after a reload", bubble=helper)
    send(office, " and more")
    reply_to(office, helper, b"Unsent words and more")
    send(office, "/btw What?")
    until(lambda: windows(office)["notice"], "refused command")
    office.xdo("keydown", "ctrl", "keydown", "a", "sleep", "0.1", "keyup", "a", "keyup", "ctrl")
    send(office, "/new")
    shown(office, "new conversation", messages=0, notice=None)
    # The second click on the employee closes the bubble. It walked, so find it again.
    office.hover(office.settled(helper))
    click(office)
    shown(office, "closed by a second click", bubble=0)


def test_windows():
    with office_window() as open_office, open_office() as office:
        boss = hire(office.build, b"Boss", CONFIGS["pi"])
        helper = hire(office.build, b"Helper", CONFIGS["pi"], boss)
        client = Mcp(office.build, 0, "pi")
        test_tooltips(office, boss, helper, client)
        test_window(office, helper)
        test_stop(office, helper)


def test_dictation(office, id, clip, replies):
    """The microphone writes into the prompt or the answer. Only Enter sends the prompt."""
    build = office.build
    settings = Path(office.env["XDG_STATE_HOME"]) / "clanker-office/voice.json"
    settings.parent.mkdir(mode=0o700, exist_ok=True)
    settings.write_text(json.dumps({"url": "", "model": "", "keyEnv": ""}))
    settings.chmod(0o600)
    open_bubble(office, id)
    press(office, "microphone")
    until(lambda: "Open the clock settings and select Dictation." in (windows(office)["notice"] or ""), "missing speech-to-text service")
    settings.write_text(json.dumps({"url": replies.url, "model": "", "keyEnv": ""}))
    settings.chmod(0o600)
    write(office, "Typed")
    press(office, "microphone")
    shown(office, "first text", recording=True, draft="Typed hello world", notice=None)
    office.screenshot("chat-recording.png")
    press(office, "send")
    office.xdo("sleep", "0.2")
    shown(office, "unsent prompt", draft="Typed hello world", messages=0)
    press(office, "microphone")
    shown(office, "last text", dictating=False, draft="Typed hello world again")
    press(office, "send")
    reply_to(office, id, b"Typed hello world again")
    shown(office, "empty field", draft="")

    # Enter during a recording stops it, and sends after the last text.
    office.settled(id)
    press(office, "microphone")
    shown(office, "text before Enter", recording=True, draft="send this")
    tap(office, "Return")
    reply_to(office, id, b"send this now")
    shown(office, "sent dictation", draft="", dictating=False)
    # Without speech there is nothing to send.
    write(office, "Typed")
    office.settled(id)
    press(office, "microphone")
    # Wait for the first reply. An earlier stop leaves a blank reply for the next recording.
    until(lambda: replies.sent[-1] == "", "recording without speech")
    tap(office, "Return")
    shown(office, "unsent text", dictating=False, draft="Typed")
    office.xdo("sleep", "0.3")
    assert windows(office)["draft"] == "Typed"
    tap(office, *["BackSpace"] * 5)
    shown(office, "cleared field", draft="")

    # The text goes to the question where the recording started, also when another question is visible.
    client = Mcp(build, 0, "pi")
    assert request(build, PROMPT, id, prompt=HOLD).ok
    client.tool(ASK_USER, {"questions": [{"question": "Which color?", "allowFreeform": True},
                                         {"question": "Which wall?", "allowFreeform": True}]})
    until(lambda: windows(office)["question"], "question")
    until(lambda: not request(build, GET, id).agent(id).busy, "end of the turn")
    office.at(id, "desk")  # The bubble moves with the employee, so wait before a click.
    press(office, "microphone")
    shown(office, "spoken answer", recording=True, answer="dark blue")
    office.screenshot("question-recording.png")
    office.xdo("key", "Return")
    shown(office, "second question", recording=True, page=1, answer="")
    office.xdo("keydown", "ctrl", "keydown", "r", "sleep", "0.1", "keyup", "r", "keyup", "ctrl")
    shown(office, "finished dictation", dictating=False, answer="")
    send(office, "North")
    shown(office, "answered questions", question=0)
    reply = until(lambda: b"North" in (r := request(build, GET, id)).transcript and not r.agent(id).busy and r, "answers")
    assert b"Typed answer: dark blue sky" in reply.transcript, reply.transcript

    # A failed service stops the recording. Closing the bubble does too.
    office.settled(id)
    press(office, "microphone")
    until(lambda: "HTTP 503" in (windows(office)["notice"] or ""), "failed service")
    shown(office, "stopped recording", dictating=False, draft="")
    press(office, "microphone")
    shown(office, "text before closing", recording=True, draft="lost")
    recorder = int(Path(f"{clip}.pid").read_text())
    office.xdo("key", "Escape")
    shown(office, "closed bubble", bubble=0, dictating=False)
    until(lambda: not Path(f"/proc/{recorder}").exists(), "stopped recorder")


def test_microphone():
    replies = iter(((200, "hello world"), (200, "again"), (200, "send this"), (200, "now"), (200, ""), (200, " "), (200, "dark blue"), (200, "sky"), (503, ""), (200, "lost")))

    class Speech(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_POST(self):
            self.rfile.read(int(self.headers["Content-Length"]))
            status, text = next(replies)
            self.send_response(status)
            self.end_headers()
            self.wfile.write(json.dumps({"text": text}).encode())
            self.server.sent.append(text)

    with office_window() as open_office, HTTPServer(("127.0.0.1", 0), Speech) as server:
        server.url = f"http://127.0.0.1:{server.server_port}/inference"
        server.sent = []
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            clip = Path(os.environ[PCM_PATH])
            clip.write_bytes(PCM + TAIL)
            with open_office() as office:
                fake_recorder(Path(office.env["PATH"].split(os.pathsep)[0]))
                test_dictation(office, hire(office.build, b"Ada", CONFIGS["pi"]), clip, server)
        finally:
            server.shutdown()
            thread.join()


def main():
    with TemporaryDirectory(prefix="clanker-speech-") as folder, ThreadPoolExecutor() as pool:
        os.environ[PCM_PATH] = str(Path(folder) / "clip.pcm")
        for part in [pool.submit(test_harnesses), pool.submit(test_windows), pool.submit(test_microphone)]:
            part.result()
    print("PASS: Office tooltips, and chat bubble with prompts, questions, dictation, scrolling, and reload with all harnesses")


if __name__ == "__main__":
    main()
