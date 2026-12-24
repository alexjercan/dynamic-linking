"""/btw asks a copy of the session in every harness and state. Only the chat keeps the question and answer."""

import json
import os
from pathlib import Path
import re
import subprocess

from test_chat import BTW, CANCEL, CREATE, GET, LIST, PROMPT, RESET, chat_window, launches, request, until
from test_mcp import ASK_USER, Mcp
from test_overseer_status import HARNESSES, alive, answer, forks
from test_sidebar_reorder import Sidebar
from test_workspace import CONFIGS, start, state_file

RUNNING, DONE, FAILED, UNFINISHED = range(4)
ROW = re.compile(rb"\x1eBtw: (\d+) (\d)\n([^\x1e]*)")
LIMIT = 4
HOLD = b"Hold the fork"


def rows(text):
    return [(int(state), json.loads(body)) for _, state, body in ROW.findall(text)]


def rest(text):
    return ROW.sub(b"", text)


def chat(build, id):
    return request(build, LIST, id).transcript  # LIST does not start a stopped agent.


def sessions(build):
    """What the providers know: their session files and all input of the real CLIs."""
    files = [*(build / "fake-provider-sessions").iterdir(), *build.glob("mcp-input-*")]
    return {path.name: path.read_bytes() for path in files if not path.name.startswith("copy_")}


def ask(build, id, question):
    old = forks(build).keys()
    reply = request(build, BTW, id, prompt=question)
    assert reply.ok, reply.status
    assert rows(reply.transcript)[-1] == (RUNNING, {"question": question.decode()})
    path, = until(lambda: forks(build).keys() - old, "the copy gets the question")
    return path, reply


def settled(build, id, count=1):
    def done():
        found = rows(chat(build, id))[-count:]
        return found if all(state != RUNNING for state, _ in found) else None
    return until(done, "answers")


def screenshot(ui, name):
    folder = os.environ.get("CLANKER_BTW_SCREENSHOTS")
    if folder:
        ui.xdo("sleep", "0.5")  # Let Xvfb present the frame.
        subprocess.run(["import", "-window", ui.window, os.path.join(folder, name)], env=ui.env, check=True, timeout=5)


def check_harness(build, id, name):
    assert b"no conversation" in request(build, BTW, id, prompt=b"Early?").status
    assert request(build, PROMPT, id, prompt=b"Do the task").ok
    until(lambda: b"turn 1" in chat(build, id) and not request(build, LIST, id).agent(id).busy, f"{name} turn")

    before, known = rest(chat(build, id)), sessions(build)
    path, _ = ask(build, id, b"What is left?")
    (state, row), = settled(build, id)
    seen = forks(build)[path]
    assert (state, row) == (DONE, {"question": "What is left?", "answer": answer(build, seen)}), (name, state, row)
    assert seen["prompt"].startswith("Side question from the user.") and seen["prompt"].endswith("What is left?")
    assert "still working" not in seen["prompt"] and "\x1f" not in seen["prompt"]
    assert rest(chat(build, id)) == before and sessions(build) == known

    # During a turn: the turn continues, and its end does not lose the running row.
    assert request(build, PROMPT, id, prompt=b"Wait for cancellation").ok
    until(lambda: b"artial" in chat(build, id), f"{name} partial reply")
    before, known = rest(chat(build, id)), sessions(build)
    path, reply = ask(build, id, HOLD)
    assert request(build, LIST, id).agent(id).busy
    assert rest(reply.transcript) == before, (before, reply.transcript)
    now = sessions(build)
    assert now == known, [(file, known.get(file), now.get(file)) for file in now if now[file] != known.get(file)]
    seen = forks(build)[path]
    assert "still working" in seen["prompt"] and "Btw:" not in seen["prompt"] and "\x1f" not in seen["prompt"]
    assert request(build, CANCEL, id).ok
    until(lambda: not request(build, LIST, id).agent(id).busy, f"{name} turn ends")
    assert rows(chat(build, id))[-1][0] == RUNNING
    (build / "fork-release").touch()
    (state, row), = settled(build, id)
    assert state == DONE and row["answer"] == answer(build, seen), (name, state, row)
    (build / "fork-release").unlink()

    # The agent does not see the questions in its next turn.
    assert request(build, PROMPT, id, prompt=b"Continue").ok
    until(lambda: not request(build, LIST, id).agent(id).busy, f"{name} next turn")
    assert not any(b"What is left?" in data or HOLD in data for data in sessions(build).values())
    until(lambda: not any(alive(path) for path in forks(build)), "copies exit")
    assert not list((build / "fake-provider-sessions").glob("copy_*"))


def check_errors(build, id):
    for question, error in ((b"", b"Type a question"), (b" \n", b"Type a question")):
        reply = request(build, BTW, id, prompt=question)
        assert not reply.ok and error in reply.status
    assert not request(build, BTW, 99, prompt=b"Who?").ok
    ask(build, id, b"Fail the fork")
    (state, row), = settled(build, id)
    assert state == FAILED and "CLI exited" in row["answer"]


def check_parallel_and_reset(build, id):
    paths = [ask(build, id, HOLD + b" %d" % i)[0] for i in range(LIMIT)]
    reply = request(build, BTW, id, prompt=b"One more")
    assert not reply.ok and b"Too many" in reply.status and len(forks(build).keys() & set(paths)) == LIMIT
    # A new conversation removes the rows and stops the copies.
    assert request(build, RESET, id).ok
    until(lambda: not any(alive(path) for path in paths), "reset stops the copies")
    assert not rows(chat(build, id))


def check_blocked(build, id, index):
    assert request(build, PROMPT, id, prompt=b"Wait for steering").ok
    Mcp(build, index, "pi").tool(ASK_USER, {"questions": [{"question": "Which one?", "options": ["A", "B"], "allowFreeform": True}]})
    until(lambda: request(build, LIST, id).question.id and not request(build, LIST, id).agent(id).busy, "question")
    question = request(build, LIST, id).question.id
    ask(build, id, b"Why do you ask?")
    assert settled(build, id)[0][0] == DONE and request(build, LIST, id).question.id == question


def check_window(build, display, id):
    assert request(build, GET, id).ok
    ui = Sidebar(build, display)
    ui.wait(lambda c: c["agent"] == id, "agent selected")
    ui.type_text("/btw Is it done?")
    ui.wait(lambda c: c["draft"] == "/btw Is it done?", "typed command")
    ui.key("Return")
    ui.wait(lambda c: not c["draft"], "command sent")
    state, row = settled(build, id)[0]
    assert state == DONE and row["question"] == "Is it done?"
    screenshot(ui, "1-row.png")
    ui.key("ctrl+o")
    screenshot(ui, "2-open.png")
    ui.key("ctrl+o")


def main():
    with chat_window() as (work, display, state_home):
        build = work / "build"
        with start(work, display, "btw", state_home):
            ids = {}
            for name, config in HARNESSES.items():
                ids[name] = request(build, CREATE, name=name.encode(), **config).id
                until(lambda: request(build, GET, ids[name]).status == b"Ready", f"{name} starts")
            for name, id in ids.items():
                check_harness(build, id, name)
            check_errors(build, ids["pi"])
            check_window(build, display, ids["pi"])
            index = len(launches(build))
            asker = request(build, CREATE, name=b"Asker", **CONFIGS["pi"]).id
            until(lambda: request(build, GET, asker).status == b"Ready", "asker starts")
            assert request(build, PROMPT, asker, prompt=b"Do the task").ok
            until(lambda: b"turn 1" in chat(build, asker) and not request(build, LIST, asker).agent(asker).busy, "asker turn")
            check_blocked(build, asker, index)
            check_parallel_and_reset(build, ids["claude"])
            answered = {name: rows(chat(build, id)) for name, id in ids.items()}
            assert request(build, GET, asker).ok  # Only this one starts again with the app.
            path, _ = ask(build, ids["codex"], HOLD)
        assert not alive(path)
        saved = {agent["id"]: agent["transcript"].encode() for agent in json.loads(state_file(state_home, work).read_text())["agents"]}
        assert all(rows(saved[ids[name]])[:len(found)] == found for name, found in answered.items())

        with start(work, display, "btw-restart", state_home):
            assert rows(chat(build, ids["codex"]))[-1] == (UNFINISHED, {"question": HOLD.decode()})
            for name in ("pi", "agy", "codex", "copilot"):
                id = ids[name]
                assert not request(build, LIST, id).agent(id).running, name
                ask(build, id, b"While stopped?")
                state, row = settled(build, id)[0]
                assert state == DONE and name in row["answer"], (name, row)
                assert not request(build, LIST, id).agent(id).running, name
    print("PASS: /btw works in all harnesses and states, stays in the chat, and leaves no trace in the session")


if __name__ == "__main__":
    main()
