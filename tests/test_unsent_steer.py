"""A message sent during a turn is never lost: it steers, becomes the next prompt, or goes back to the draft."""

import json

from test_chat import ANSWER, CANCEL, CREATE, GET, PROMPT, STOP, QuestionAnswer, chat_window, completed, launches, prompt, request, until
from test_drafts import QUEUED, Ui
from test_mcp import ASK_USER, Mcp, peer_prompt, queue
from test_workspace import CONFIGS, start

HOLD = b"Wait for steering"
KEPT = "Queue without finishing"
LATE = "Queue after the turn"
REJECT = "Reject steering"
REJECT_LATE = "Reject after the turn"
COPILOT = dict(provider=b"copilot", model=b"auto", thinking=b"default")


def create(build, name, config):
    id = request(build, CREATE, name=name, **config).id
    until(lambda: request(build, GET, id).status == b"Ready", f"{name} ready")
    return id


def inputs(build, index):
    path = build / f"mcp-input-{launches(build)[index].split()[1]}.jsonl"
    return [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []


def hold(build, id):
    assert request(build, PROMPT, id, prompt=HOLD).ok
    until(lambda: b"Partial answer" in request(build, GET, id).transcript.rpartition(HOLD)[2], "held turn")


def steer(build, id, text):
    assert request(build, PROMPT, id, prompt=text.encode()).ok


def test_next_prompt(build, id, index):
    """Pi rejects the text, or the turn ends first. The text is the next prompt, one time."""
    for text in (LATE, REJECT_LATE):
        before = len(inputs(build, index))
        hold(build, id)
        steer(build, id, text)
        until(lambda: completed(build, id, f": {text}".encode()), f"{text!r} is the next prompt")
        assert inputs(build, index)[before:] == [["prompt", HOLD.decode()], ["steer", text], ["prompt", text]]
        assert request(build, GET, id).transcript.count(b"\x1eYou: " + text.encode()) == 1

    # The rejected text waits while a later one steers the same turn.
    before = len(inputs(build, index))
    hold(build, id)
    steer(build, id, REJECT)
    until(lambda: b"Test steering rejected" in request(build, GET, id).status, "rejected steer")
    assert QUEUED + REJECT.encode() in request(build, GET, id).transcript
    steer(build, id, "Go on")
    until(lambda: completed(build, id, f": {REJECT}".encode()), "rejected text is the next prompt")
    assert inputs(build, index)[before:] == [
        ["prompt", HOLD.decode()], ["steer", REJECT], ["steer", "Go on"], ["prompt", REJECT]]
    text = request(build, GET, id).transcript
    assert text.rindex(b"\x1eYou: Go on") < text.rindex(b"\x1eYou: " + REJECT.encode()) and QUEUED not in text


def erase(ui, text):
    ui.wait(lambda c: c["draft"] == text, f"draft {text!r}")
    ui.key("a", "ctrl")
    ui.key("BackSpace")
    ui.wait(lambda c: not c["draft"], "erased draft")


def test_cancel(build, ui, id, index, copilot):
    """Stop gives the text back to the draft, before newer text. It is not sent again."""
    for text, newer in ((REJECT, ""), (KEPT, "Newer")):
        if newer:
            ui.write(id, newer)
        before = len(inputs(build, index))
        hold(build, id)
        steer(build, id, text)
        until(lambda: ["steer", text] in inputs(build, index)[before:], "steer sent")
        assert request(build, CANCEL, id).ok
        until(lambda: completed(build, id, b"[Turn cancelled]"), "turn cancelled")
        assert QUEUED not in request(build, GET, id).transcript
        erase(ui, f"{text}\n\n{newer}" if newer else text)
        prompt(build, id, f"After cancel {text}".encode(), f": After cancel {text}".encode())
        assert inputs(build, index)[before:] == [["prompt", HOLD.decode()], ["steer", text], ["prompt", f"After cancel {text}"]]

    assert request(build, PROMPT, copilot, prompt=b"Delay cancellation").ok
    until(lambda: b"Partial answer" in request(build, GET, copilot).transcript, "held Copilot turn")
    steer(build, copilot, "Go right")
    assert request(build, CANCEL, copilot).ok
    (build / "cancel-release").touch()
    until(lambda: not request(build, GET, copilot).agent(copilot).busy, "redirect cancelled")
    (build / "cancel-release").unlink()
    erase(ui, "Go right")
    assert b"Go right" not in request(build, GET, copilot).transcript


def test_question(build, id, index):
    """A question ends the turn. The text waits for the answer."""
    before = len(inputs(build, index))
    hold(build, id)
    steer(build, id, KEPT)
    until(lambda: ["steer", KEPT] in inputs(build, index)[before:], "steer sent")
    Mcp(build, index, "pi").tool(ASK_USER, {"questions": [{"question": "Which one?", "options": ["A", "B"], "allowFreeform": True}]})
    question = until(lambda: (reply := request(build, GET, id)).question.id and not reply.agent(id).busy and reply.question.id,
                     "question")
    assert QUEUED + KEPT.encode() in request(build, GET, id).transcript
    answers = (QuestionAnswer * 3)(QuestionAnswer(1))
    assert request(build, ANSWER, id, question_id=question, answers=answers).ok
    until(lambda: completed(build, id, f": {KEPT}".encode()), "text after the answer")
    last = inputs(build, index)[before:]
    assert [kind for kind, _ in last] == ["prompt", "steer", "prompt", "prompt"] and last[-1] == ["prompt", KEPT]


def test_peer(build, id, index, sender, sender_index):
    """A message from another agent is delivered one time too."""
    client = Mcp(build, sender_index, "pi")
    for text in (LATE, REJECT_LATE):
        before = len(inputs(build, index))
        hold(build, id)
        message = peer_prompt(queue(client, id, text), sender, "Sender", text)
        until(lambda: ["prompt", message] in inputs(build, index)[before:], f"peer {text!r} is the next prompt")
        until(lambda: not request(build, GET, id).agent(id).busy, "peer turn")
        assert inputs(build, index)[before:] == [["prompt", HOLD.decode()], ["steer", message], ["prompt", message]]

    # Stop fails a message that Pi has in its queue.
    before = len(inputs(build, index))
    hold(build, id)
    message = peer_prompt(queue(client, id, KEPT), sender, "Sender", KEPT)
    until(lambda: ["steer", message] in inputs(build, index)[before:], "peer steer sent")
    assert request(build, CANCEL, id).ok
    until(lambda: not request(build, GET, id).agent(id).busy, "turn cancelled")
    prompt(build, id, b"After peer cancel", b": After peer cancel")
    assert inputs(build, index)[before:] == [["prompt", HOLD.decode()], ["steer", message], ["prompt", "After peer cancel"]]


def test_draft(build, ui, pi, copilot):
    """When the agent stops, the text goes back to the draft."""
    hold(build, pi)
    steer(build, pi, REJECT)
    steer(build, pi, KEPT)
    assert request(build, STOP, pi).ok
    ui.show(pi, f"{REJECT}\n\n{KEPT}")
    assert QUEUED not in request(build, GET, pi).transcript

    assert request(build, PROMPT, copilot, prompt=b"Delay cancellation").ok
    until(lambda: request(build, GET, copilot).transcript.count(b"Partial answer") == 2, "held Copilot turn")
    steer(build, copilot, "Go left")
    assert request(build, STOP, copilot).ok
    ui.show(copilot, "Go left")
    assert QUEUED not in request(build, GET, copilot).transcript


def main():
    with chat_window() as (work, display, state_home):
        build = work / "build"
        with start(work, display, "unsent-steer", state_home):
            pi = create(build, b"Receiver", CONFIGS["pi"])
            sender = create(build, b"Sender", CONFIGS["pi"])
            copilot = create(build, b"Copilot", COPILOT)
            test_next_prompt(build, pi, 0)
            ui = Ui(build, display)
            test_cancel(build, ui, pi, 0, copilot)
            test_question(build, pi, 0)
            test_peer(build, pi, 0, sender, 1)
            test_draft(build, ui, pi, copilot)
        # The draft survives a restart, and nothing is sent again.
        with start(work, display, "unsent-steer-restart", state_home):
            Ui(build, display).show(copilot, "Go left")
    print("PASS: a message that an agent does not take becomes the next prompt or goes back to the draft, one time")


if __name__ == "__main__":
    main()
