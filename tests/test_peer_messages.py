"""Exercise structured peer history across RPC, harness events, and restarts."""

import json
import os
import subprocess
import time

from test_chat import CANCEL, CREATE, GET, PROMPT, chat_window, prompt, request, until
from test_drafts import Ui
from test_mcp import Mcp, SEND
from test_workspace import CONFIGS, start

SCREENSHOT_ENV = "CLANKER_PEER_SCREENSHOTS"
PENDING, DELIVERED, FAILED = 0, 1, 2
FIRST = "**First handoff**\nA second line"
SECOND = "Second handoff"
DEFERRED = "Wait for the other turn, then deliver this"


def peers(history, direction):
    prefix = f"Peer {direction}: ".encode()
    result = []
    for record in history.split(b"\x1e"):
        if record.startswith(prefix):
            header, data = record[len(prefix):].split(b"\n", 1)
            serial, state = map(int, header.split())
            data, at = data.split(b"\x1f")  # The time of the message.
            assert 0 <= time.time() - int(at) < 600
            result.append((serial, state, json.loads(data)))
    return result


def check_payload(payload, sender, recipient, text):
    assert payload == {"sender": sender, "recipient": recipient, "text": text}


def screenshot(build, display, id, name):
    """Save the chat of the agent if the user asks for screenshots."""
    folder = os.environ.get(SCREENSHOT_ENV)
    if not folder:
        return
    assert request(build, GET, id).ok
    ui = Ui(build, display)
    ui.wait(lambda state: state["agent"] == id, "agent selected")
    ui.xdo("sleep", "0.5")  # Let Xvfb present the frame.
    subprocess.run(["import", "-window", ui.window, os.path.join(folder, name)], env=ui.env, check=True, timeout=10)


def test_peers(work, display, state_home):
    build = work / "build"
    with start(work, display, "peer-messages", state_home):
        assert request(build, CREATE, name=b"Clanker", **CONFIGS["pi"]).ok
        client = Mcp(build, 0, "pi")
        for name, kind in ((b"Worker", "claude"), (b"Review", "agy")):
            assert request(build, CREATE, name=name, **CONFIGS[kind]).ok
        prompt(build, 1, b"Exercise peer tools", b"pi turn 1: Exercise peer tools")

        def sender_history():
            return request(build, GET, 1).transcript

        def received():
            items = peers(request(build, GET, 2).transcript, "in")
            return items if len(items) == 2 and all(state == DELIVERED for _, state, _ in items) else None

        try:
            incoming = until(received, "two delivered incoming events")
        except AssertionError as error:
            error.add_note(repr(sender_history()))
            error.add_note(repr(request(build, GET, 2).transcript))
            raise
        outgoing = peers(sender_history(), "out")
        assert len(outgoing) == 4, outgoing
        assert [state for _, state, _ in outgoing] == [DELIVERED, DELIVERED, FAILED, FAILED]
        for (_, _, sent), (_, _, got), text in zip(outgoing, incoming, (FIRST, SECOND)):
            check_payload(sent, "Clanker", "Worker", text)
            check_payload(got, "Clanker", "Worker", text)
        check_payload(outgoing[2][2], "Clanker", "Unknown agent", "Rejected handoff")
        check_payload(outgoing[3][2], "Clanker", "Worker", "Transport failure")
        history = sender_history()
        assert b"send_message" not in history and b'"state":"queued"' not in history
        assert history.index(b"Exercise peer tools") < history.index(b"Peer out:") < history.index(b"Tool:")

        assert request(build, PROMPT, 3, prompt=b"Wait for cancellation").ok
        until(lambda: b"Partial answer" in request(build, GET, 3).transcript, "recipient busy")
        client.tool(SEND, {"agent_id": 3, "message": DEFERRED})
        before = request(build, GET, 1)
        serial, state, payload = peers(before.transcript, "out")[-1]
        assert state == PENDING
        check_payload(payload, "Clanker", "Review", DEFERRED)
        assert not peers(request(build, GET, 3).transcript, "in")
        screenshot(build, display, 1, "peer-sent.png")
        screenshot(build, display, 2, "peer-memo.png")
        assert request(build, CANCEL, 3).ok

        def committed_update():
            reply = request(build, GET, 1, history_id=1, history_namespace=before.namespace_id,
                            history_at=before.history_end, history_revision=before.history_revision)
            return reply if reply.history_revision != before.history_revision else None

        after = until(committed_update, "committed pending event updates when recipient accepts delivery")
        assert after.history_at == before.transcript.rindex(b"\x1ePeer out: ")
        delivered = peers(before.transcript[:after.history_at] + after.transcript, "out")
        assert delivered[-1] == (serial, DELIVERED, payload)
        assert len(delivered) == 5
        check_payload(peers(request(build, GET, 3).transcript, "in")[-1][2], "Clanker", "Review", DEFERRED)

    with start(work, display, "peer-messages-reopen", state_home):
        assert peers(request(build, GET, 1).transcript, "out") == delivered
        assert peers(request(build, GET, 2).transcript, "in") == incoming


def main():
    with chat_window() as (work, display, state_home):
        test_peers(work, display, state_home)
    print("PASS: outgoing and incoming messages, duplicate tool frames, queued delivery, failures, and restore")


if __name__ == "__main__":
    main()
