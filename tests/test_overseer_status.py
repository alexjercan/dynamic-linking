"""check_agent_status asks a temporary copy of a session, in every harness and state, and leaves no trace."""

from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

from test_chat import CREATE, GET, PROMPT, chat_window, launches, request, until
from test_codex import SETTINGS as CODEX
from test_mcp import ASK_USER, CREATE_AGENT, PI, Mcp
from test_overseer import NAME, OVERSEER, overseer, ready
from test_overseer_mcp import CHECK, CLOSE_PROJECT, OPEN_PROJECT, agent, wait_state
from test_workspace import CONFIGS, start, state_file

HARNESSES = CONFIGS | {"codex": CODEX, "copilot": {"provider": b"copilot", "model": b"auto", "thinking": b"default"}}
HOLD = "Hold the fork"
CHECK_LIMIT = 4


def snapshot(build, id):
    """Everything of the agent and its provider sessions that a check must not change."""
    reply = request(build, GET, id, namespace_id=1)
    summary = reply.agent(id)
    sessions = {path.name: path.read_bytes() for path in (build / "fake-provider-sessions").iterdir()}
    inputs = {path.name: path.read_bytes() for path in build.glob("mcp-input-*")}
    return reply.transcript, reply.status, bool(summary.running), bool(summary.busy), sessions, inputs


def forks(build):
    return {path: json.loads(path.read_text()) for path in build.glob("fork-*.json")}


def alive(record):
    return Path(f"/proc/{record.stem.rpartition('-')[2]}").exists()


def answer(build, seen):
    """The fake CLI answers with the turn count of the session it copied."""
    if seen["name"] == "copilot":
        return "copilot fork after transcript"
    turns = (build / "fake-provider-sessions" / f"{seen['name']}-{seen['source']}").read_text()
    return f"{seen['name']} fork after {turns}"


def check(client, build, id, state, **args):
    """One check with a snapshot around it. Returns the result and what the copy saw."""
    before, old = snapshot(build, id), forks(build)
    result = client.tool(CHECK, {"project_id": 1, "agent_id": id} | args)
    assert (result["project_id"], result["agent_id"], result["state"]) == (1, id, state), result
    (path, seen), = ((path, seen) for path, seen in forks(build).items() if path not in old)
    until(lambda: not alive(path), "the copy exits")
    # The file of a Pi copy goes after the CLI exits.
    until(lambda: not list((build / "fake-provider-sessions").glob("copy_*")), "Pi copy deleted")
    assert snapshot(build, id) == before
    assert result["summary"] == answer(build, seen), (result, seen)
    return result, seen


def check_harness(client, build, id, harness):
    assert request(build, PROMPT, id, namespace_id=1, prompt=b"Do the task").ok
    until(lambda: b"turn 1" in request(build, GET, id, namespace_id=1).transcript, f"{harness} turn")
    wait_state(client, 1, id, "idle")
    result, seen = check(client, build, id, "idle")
    assert result["status"] == "Ready" and "question" not in result, result
    assert "Do not edit files or run commands" in seen["prompt"] and "Briefly summarize" in seen["prompt"]
    assert "still working" not in seen["prompt"]
    # Copilot cannot copy a session, so its prompt has the chat. The others have it in the copy.
    assert ("You: Do the task" in seen["prompt"]) == ("<transcript>" in seen["prompt"]) == (harness == "copilot")
    assert (seen["source"] is None) == (harness == "copilot")

    assert request(build, PROMPT, id, namespace_id=1, prompt=b"Wait for cancellation").ok
    wait_state(client, 1, id, "working")
    until(lambda: b"artial" in request(build, GET, id, namespace_id=1).transcript, f"{harness} partial reply")
    _, seen = check(client, build, id, "working", prompt="Which file is open?")
    assert seen["prompt"].endswith("Which file is open?") and "Briefly summarize" not in seen["prompt"]
    assert "still working" in seen["prompt"]
    if harness == "copilot":
        assert "Partial answer" in seen["prompt"]  # The live turn is included.


def check_stopped(client, build, state_home, ids):
    """A stopped agent stays stopped. A GET would start it, so compare the saved state."""
    work = build.parent
    client.tool(CLOSE_PROJECT, {"project_id": 1, "stop_running": True})
    assert client.tool(OPEN_PROJECT, {"path": str(work)})["project_id"] == 1

    def saved():
        sessions = {path.name: path.read_bytes() for path in (build / "fake-provider-sessions").iterdir()}
        # A Codex copy has the same command as an agent, so the fake CLI logs it as a launch.
        copies = {path.stem.rpartition("-")[2] for path in forks(build)}
        started = [line for line in launches(build) if line.split()[1] not in copies]
        return state_file(state_home, work).read_bytes(), sessions, started

    for name, id in ids.items():
        wait_state(client, 1, id, "stopped")
        before, old = saved(), forks(build).keys()
        result = client.tool(CHECK, {"project_id": 1, "agent_id": id})
        assert result["state"] == "stopped"
        path, = forks(build).keys() - old
        assert forks(build)[path]["name"] == name and result["summary"] == answer(build, forks(build)[path])
        until(lambda: not list((build / "fake-provider-sessions").glob("copy_*")), "Pi copy deleted")
        after = saved()
        assert after == before, (name, [(a, b) for a, b in zip(after, before) if a != b])
        assert agent(client, 1, id)["state"] == "stopped"


def check_question(client, build, id, index):
    assert request(build, PROMPT, id, namespace_id=1, prompt=b"Wait for steering").ok
    wait_state(client, 1, id, "working")
    # Quotes grow most in JSON. The project list shortens long texts, and the status check has all of them.
    text, option = '"' * 30000, "x" * 95 + "\u00e9" * 20
    question = {"question": text, "options": [option, "B"], "allowMultiple": False, "allowFreeform": False}
    asked = Mcp(build, index, "pi").tool(ASK_USER, {"questions": [question]})
    wait_state(client, 1, id, "blocked")
    until(lambda: not request(build, GET, id, namespace_id=1).agent(id).busy, "question ends the turn")
    result, _ = check(client, build, id, "blocked")
    assert result["question"]["question_id"] == asked["question_id"]
    assert result["question"]["questions"] == [question] and "shortened" not in result["question"]
    assert agent(client, 1, id)["question"] == {"question_id": asked["question_id"], "shortened": True, "questions": [
        question | {"question": text[:256] + "...", "options": ["x" * 95 + "...", "B"]}]}


def check_errors(client, build, id, empty):
    target = {"project_id": 1, "agent_id": id}
    for args, error in (
        ({"project_id": 9, "agent_id": 1}, "Unknown project"), ({"project_id": OVERSEER, "agent_id": 1}, "Unknown project"),
        ({"project_id": 1, "agent_id": 99}, "Unknown agent"), ({"project_id": 1, "agent_id": empty}, "no conversation"),
        ({"project_id": 1}, "Invalid tool"), (target | {"prompt": ""}, "Invalid prompt: the text is empty"), (target | {"prompt": 1}, "Invalid prompt: use a string"),
        (target | {"extra": 1}, "Invalid tool"),
        (target | {"prompt": "Fail the fork"}, "CLI exited"), (target | {"prompt": "Empty fork answer"}, "empty answer"),
    ):
        assert error in client.tool(CHECK, args, error=True), args


def check_parallel(client, records, build, id):
    """The window and other calls continue during a check. A disconnect stops the copy."""
    target = {"project_id": 1, "agent_id": id, "prompt": HOLD}
    held = [Mcp(records, 0, "pi", timeout=30) for _ in range(CHECK_LIMIT)]
    old = forks(build).keys()
    with ThreadPoolExecutor(CHECK_LIMIT) as pool:
        results = [pool.submit(other.tool, CHECK, target) for other in held]
        def copied():
            assert not any(result.done() for result in results), [result.exception() for result in results if result.done()]
            return len(forks(build).keys() - old) == CHECK_LIMIT

        until(copied, "parallel copies")
        assert "Too many" in client.tool(CHECK, target, error=True)
        assert agent(client, 1, id)["state"] == "idle"
        (build / "fork-release").touch()
        assert all(result.result()["summary"] == "claude fork after 1" for result in results)
    (build / "fork-release").unlink()

    old = forks(build).keys()
    try:
        Mcp(records, 0, "pi", timeout=1.5).tool(CHECK, target)
        raise AssertionError("the held check returned")
    except TimeoutError:
        pass
    path, = forks(build).keys() - old
    until(lambda: not alive(path), "disconnect stops the copy")
    until(lambda: client.tool(CHECK, target | {"prompt": "Again"})["summary"], "the next check works")

    return held[0], target


def main():
    with chat_window() as (work, display, state_home):
        build = work / "build"
        records = state_home / "clanker/overseer/cwd/build"
        pool = ThreadPoolExecutor(1)
        with start(work, display, "overseer-status", state_home):
            ids = {}
            for name, config in HARNESSES.items():
                ids[name] = request(build, CREATE, name=name.encode(), **config).id
                until(lambda: request(build, GET, ids[name]).status == b"Ready", f"{name} starts")
            records.mkdir()  # For the fake CLI records.
            assert overseer(build, CREATE, name=NAME, **CONFIGS["pi"]).ok
            ready(build)
            client = Mcp(records, 0, "pi", timeout=30)
            for name, id in ids.items():
                check_harness(client, build, id, name)
            check_stopped(client, build, state_home, ids)
            index = len(launches(build))
            asker, empty = (client.tool(CREATE_AGENT, {"project_id": 1, "name": name, **PI})["agent_id"] for name in ("Asker", "Empty"))
            for id in (asker, empty):
                wait_state(client, 1, id, "idle")
            assert request(build, PROMPT, asker, namespace_id=1, prompt=b"Do the task").ok
            until(lambda: b"turn 1" in request(build, GET, asker, namespace_id=1).transcript, "asker turn")
            wait_state(client, 1, asker, "idle")
            check_question(client, build, asker, index)
            check_errors(client, build, ids["claude"], empty)
            claude = client.tool(CREATE_AGENT, {"project_id": 1, "name": "Parallel", "harness": "claude",
                                                "model_id": "test-opus", "thinking": "max"})["agent_id"]
            wait_state(client, 1, claude, "idle")
            assert request(build, PROMPT, claude, namespace_id=1, prompt=b"Do the task").ok
            until(lambda: b"turn 1" in request(build, GET, claude, namespace_id=1).transcript, "parallel turn")
            wait_state(client, 1, claude, "idle")
            # Closing the app stops a running check.
            last, target = check_parallel(client, records, build, claude)
            old = forks(build).keys()
            final = pool.submit(last.tool, CHECK, target)
            path, = until(lambda: forks(build).keys() - old, "check during exit")
        assert final.exception(timeout=10) and not alive(path)
        pool.shutdown()
    print("PASS: status checks work in all harnesses and states, and leave no trace")


if __name__ == "__main__":
    main()
