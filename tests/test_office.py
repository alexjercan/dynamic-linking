"""The Office hooks of the agent manager: own state root, messages along the tree, and activity events."""

from contextlib import contextmanager
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from test_chat import (
    ADD_FOLDER, CLOSE_FOLDER, CREATE, DELETE, EDIT, GET, LIST, MOVE_FOLDER, STOP_CLOSE_FOLDER, TOGGLE_FOLDER,
    prompt, request, until,
)
from test_mcp import (
    ASK_USER, ATTACH_FILES, BACKGROUND_DELETE, BACKGROUND_LIST, BACKGROUND_OUTPUT, BACKGROUND_START, BACKGROUND_STOP,
    CREATE_AGENT, DELETE_AGENT, EDIT_AGENT, LIST_AGENTS, LIST_SKILLS, PI, PREVIEW_FILE, SEND, TODO_CLAIM, TODO_CREATE,
    TODO_DELETE, TODO_GET, TODO_UPDATE, TODO_LIST, VERSION, Mcp,
)
from test_office_sim import HARNESSES
from test_reload import FIXTURES, ROOT
from test_workspace import CONFIGS

HOST = ROOT / "build/test-office"
EVENT_LIMIT = 256  # In agent_manager.c.
OFFICE_SKILLS = ["attachments", "background-jobs", "questions", "todos"]
OFFICE_TOOLS = {
    ASK_USER, ATTACH_FILES, BACKGROUND_DELETE, BACKGROUND_LIST, BACKGROUND_OUTPUT, BACKGROUND_START, BACKGROUND_STOP,
    EDIT_AGENT, LIST_AGENTS, LIST_SKILLS, PREVIEW_FILE, SEND, TODO_CLAIM, TODO_CREATE, TODO_DELETE, TODO_GET, TODO_LIST,
    TODO_UPDATE,
}
NEIGHBORS_ONLY = "only your parent, your children, and agents with the same parent"


def prepare(folder):
    """A project folder where the fake CLIs run. They write their records below build."""
    (folder / "build").mkdir(parents=True)
    (folder / "notes.txt").write_text("Notes")
    fake_bin = folder / "fake-bin"
    fake_bin.mkdir()
    backend = fake_bin / "backend"
    shutil.copyfile(FIXTURES / "fake_chat_backend.py", backend)
    backend.chmod(0o755)
    for name in HARNESSES:
        (fake_bin / name).symlink_to(backend)
    # The fake CLIs find the MCP extension relative to themselves.
    shutil.copytree(ROOT / "modules/agent", folder / "modules/agent")
    for assets in ("assets/skills", "assets/prompts", "assets/office/skills", "assets/office/prompts"):
        shutil.copytree(ROOT / assets, folder / assets)


@contextmanager
def host(cwd, folder, temp, *, office=True):
    """Run the manager without a window. cwd holds the request mailbox."""
    (cwd / "build").mkdir(parents=True, exist_ok=True)
    env = os.environ | {"XDG_STATE_HOME": str(temp / "state"), "HOME": str(temp / "home"),
                        "XDG_CONFIG_HOME": str(temp / "config"),
                        "PATH": f"{folder / 'fake-bin'}:{os.environ['PATH']}"}
    log = cwd / "host.log"
    command = [HOST, folder, *([folder] if office else [])]
    with log.open("ab") as errors, subprocess.Popen(
        command, cwd=cwd, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors, text=True,
    ) as process:
        try:
            assert process.stdout.readline() == "Ready\n", log.read_text()
            yield cwd / "build"
            process.stdin.close()
            assert process.wait(timeout=10) == 0
        except AssertionError as error:
            error.add_note(log.read_text(errors="replace"))
            raise
        finally:
            if process.poll() is None:
                process.kill()


def hire(build, name, parent=0):
    reply = request(build, CREATE, name=name, set_parent=1, parent_id=parent, **CONFIGS["pi"])
    assert reply.ok, reply.status
    assert reply.agent(reply.id).parent_id == parent
    return reply.id


def reparent(build, id, parent):
    agent = request(build, LIST).agent(id)
    return request(build, EDIT, id, name=agent.name, set_parent=1, parent_id=parent, **CONFIGS["pi"])


def events(build):
    path = build / "office-events.jsonl"
    return [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []


def files(folder):
    return {path.relative_to(folder): path.read_bytes() for path in folder.rglob("*") if path.is_file()}


def clanker_files(folder):
    """Without the address of browser review, which is of the app that has the connection."""
    return {path: data for path, data in files(folder).items() if path != Path("browser.json")}


def test_isolation(folder, temp):
    """Clanker and an Office can use one folder at the same time, and neither sees the other's agents or to-dos."""
    key = sha256(str(folder).encode()).hexdigest()
    clanker, office = temp / "state/clanker", temp / "state/clanker-office"
    with host(folder, folder, temp, office=False) as projects:
        assert request(projects, CREATE, name=b"Project agent", **CONFIGS["pi"]).ok
        project_agent = Mcp(projects, 0, "pi")
        project_agent.tool(TODO_CREATE, {"title": "Project task"})
        refused = request(projects, EDIT, 1, name=b"Project agent", set_parent=1, **CONFIGS["pi"])
        assert not refused.ok and b"Only an office" in refused.status
        until(lambda: (clanker / key / "agents.json").exists(), "Clanker state")
        assert not office.exists()

        with host(temp / "office", folder, temp) as build:
            first = request(build, LIST)
            assert first.ok and first.namespace_id == 1 and not first.count
            assert sorted(path.name for path in office.iterdir()) == [key]
            boss = hire(build, b"Boss")
            assert boss == 1
            boss_client = Mcp(projects, 1, "pi")  # The CLIs of both hosts run in the project folder.
            assert not boss_client.tool(TODO_LIST, {})["tasks"]
            boss_client.tool(TODO_CREATE, {"title": "Office task"})
            for command in (ADD_FOLDER, CLOSE_FOLDER, STOP_CLOSE_FOLDER, MOVE_FOLDER, TOGGLE_FOLDER):
                refused = request(build, command, prompt=str(temp).encode())
                assert not refused.ok and refused.status == b"The office has one folder.", refused.status
                assert refused.namespace_id == 1 and refused.count == 1

            # A second Office on the same folder must not share the state.
            second = subprocess.run([HOST, folder, folder], cwd=temp, stdin=subprocess.DEVNULL, capture_output=True,
                                    env=os.environ | {"XDG_STATE_HOME": str(temp / "state")}, timeout=10)
            assert second.returncode == 1 and b"Could not lock workspace state" in second.stdout + second.stderr

            assert [task["title"] for task in project_agent.tool(TODO_LIST, {})["tasks"]] == ["Project task"]
            assert request(projects, LIST).agents[0].name == b"Project agent"

    saved = clanker_files(clanker)
    with host(temp / "office", folder, temp) as build:
        reopened = request(build, LIST)
        assert [agent.name for agent in reopened.agents[:reopened.count]] == [b"Boss"]
        assert request(build, DELETE, 1).ok
    assert clanker_files(clanker) == saved
    assert sorted(path.name for path in office.iterdir()) == [key]


def test_tree(folder, temp):
    cwd = temp / "office"
    with host(cwd, folder, temp) as build:
        records = folder / "build"
        ids, clients = {}, {}
        for index, (name, parent) in enumerate((("boss", None), ("lead", "boss"), ("peer", "boss"), ("worker", "lead"),
                                               ("rival", None))):
            ids[name] = hire(build, name.encode(), ids.get(parent, 0))
            clients[name] = Mcp(records, index, "pi")

        # The rule is in the instructions, so that agents do not learn it from errors.
        hello = clients["boss"].post("initialize", {"protocolVersion": VERSION, "capabilities": {},
                                                    "clientInfo": {"name": "test", "version": "1"}})
        assert "same parent_id as you" in hello["result"]["instructions"]

        def allowed():
            pairs = set()
            for sender in ids:
                for target in ids:
                    if sender == target:
                        continue
                    args = {"agent_id": ids[target], "message": f"{sender} to {target}"}
                    response = clients[sender].post("tools/call", {"name": SEND, "arguments": args})["result"]
                    if not response.get("isError"):
                        pairs.add((sender, target))
                    else:
                        assert NEIGHBORS_ONLY in response["content"][0]["text"], response
            return pairs

        def both(*pairs):
            return {pair for a, b in pairs for pair in ((a, b), (b, a))}

        # Two agents without a parent are not siblings.
        assert allowed() == both(("boss", "lead"), ("boss", "peer"), ("lead", "peer"), ("lead", "worker"))
        sent = [(event["agent"], event["target"]) for event in events(build) if event["kind"] == "peer"]
        assert len(sent) == 8 and (ids["boss"], ids["lead"]) in sent and not any(ids["rival"] in pair for pair in sent)

        # A cycle, an unknown parent, and the agent itself are refused. Nothing else of the edit applies.
        for id, parent, text in ((ids["boss"], ids["worker"], b"below it"), (ids["lead"], ids["lead"], b"below it"),
                                 (ids["lead"], 99, b"does not exist")):
            agent = request(build, LIST).agent(id)
            refused = request(build, EDIT, id, name=b"Changed", set_parent=1, parent_id=parent, **CONFIGS["pi"])
            assert not refused.ok and text in refused.status, refused.status
            assert refused.agent(id).name == agent.name and refused.agent(id).parent_id == agent.parent_id
        refused = request(build, CREATE, name=b"Lost", set_parent=1, parent_id=99, **CONFIGS["pi"])
        assert not refused.ok and refused.count == len(ids)

        # A move below a newer agent changes who can talk, without a restart of the CLI.
        until(lambda: not any(agent.busy for agent in request(build, LIST).agents[:5]), "messages handled")
        assert reparent(build, ids["lead"], ids["rival"]).ok
        assert allowed() == both(("boss", "peer"), ("rival", "lead"), ("lead", "worker"))
        assert clients["lead"].agents(ids["lead"])[ids["lead"]]["parent_id"] == ids["rival"]
        # Other edits keep the parent. An agent can also stop reporting to anyone.
        assert request(build, EDIT, ids["lead"], name=b"lead", **CONFIGS["pi"]).agent(ids["lead"]).parent_id == ids["rival"]
        until(lambda: not any(agent.busy for agent in request(build, LIST).agents[:5]), "messages handled")
        assert reparent(build, ids["peer"], 0).agent(ids["peer"]).parent_id == 0

    # The tree survives a restart although a parent is newer than its child.
    with host(cwd, folder, temp) as build:
        saved = request(build, LIST)
        assert {agent.name.decode(): agent.parent_id for agent in saved.agents[:saved.count]} == {
            "boss": 0, "lead": ids["rival"], "peer": 0, "worker": ids["lead"], "rival": 0}

    # A saved cycle is refused, not repaired.
    state_file, = (temp / "state/clanker-office").glob("*/agents.json")
    state = json.loads(state_file.read_text())
    next(agent for agent in state["agents"] if agent["name"] == "rival")["parentId"] = ids["worker"]
    state_file.write_text(json.dumps(state))
    damaged = subprocess.run([HOST, folder, folder], cwd=cwd, stdin=subprocess.DEVNULL, capture_output=True,
                             env=os.environ | {"XDG_STATE_HOME": str(temp / "state")}, timeout=10)
    assert damaged.returncode == 1 and b"Could not decode workspace state" in damaged.stdout + damaged.stderr


def all_ready(build):
    """Wait until the CLIs of all agents take prompts."""
    def ready():
        reply = request(build, LIST)
        return all(agent.running and not agent.starting for agent in reply.agents[:reply.count])
    until(ready, "all agents ready")


def test_content(folder, temp):
    """Agents of each harness get the Office skills, and cannot hire or fire."""
    assert sorted(path.parent.name for path in (ROOT / "assets/office/skills").glob("*/SKILL.md")) == OFFICE_SKILLS
    # Files of the Clanker user folder do not reach the Office. Those of the Office folder do.
    for app in ("clanker", "clanker-office"):
        skill = temp / "config" / app / "skills/todos/SKILL.md"
        skill.parent.mkdir(parents=True)
        skill.write_text(f"---\nname: todos\ndescription: From {app}.\n---\n\nPlaybook of {app}.\n")
    cwd, records = temp / "office", folder / "build"
    with host(cwd, folder, temp) as build:
        for name, config in HARNESSES.items():
            assert request(build, CREATE, name=name.encode(), **config).ok
        all_ready(build)
    state_file, = (temp / "state/clanker-office").glob("*/agents.json")
    state = json.loads(state_file.read_text())
    for agent in state["agents"]:
        agent["skills"] = OFFICE_SKILLS
    state["agents"][0]["skills"] = ["subagents"]
    state_file.write_text(json.dumps(state))

    first = len((records / "chat-cli-launches").read_text().splitlines())
    with host(cwd, folder, temp) as build:
        # All agents start with the office, in any order. Nobody selects them.
        started = until(lambda: (names := [line.split()[0] for line in (
            records / "chat-cli-launches").read_text().splitlines()[first:]]) and len(names) == len(HARNESSES) and names, "all CLIs")
        all_ready(build)
        for index, name in enumerate(HARNESSES):
            client = Mcp(records, first + started.index(name), name)
            listed = client.post("tools/list", {})["result"]["tools"]
            assert {tool["name"] for tool in listed} == OFFICE_TOOLS, name
            hello = client.post("initialize", {"protocolVersion": VERSION, "capabilities": {},
                                               "clientInfo": {"name": "test", "version": "1"}})
            guide = hello["result"]["instructions"]
            assert "Do not start subagents" in guide and CREATE_AGENT not in guide
            for tool, args in ((CREATE_AGENT, PI | {"name": "Hidden"}), (DELETE_AGENT, {"agent_id": 1})):
                assert client.tool(tool, args, error=True) == "Invalid tool name or arguments"
            if index == 0:  # A skill of Clanker does not exist here.
                assert "subagents is missing" in client.tool(LIST_SKILLS, {}, error=True)
                continue
            skills = client.tool(LIST_SKILLS, {})["skills"]
            assert [skill["id"] for skill in skills] == OFFICE_SKILLS
            assert "printer" in skills[0]["playbook"] and "server rack" in skills[1]["playbook"]
            assert skills[3]["playbook"] == "Playbook of clanker-office."
        assert request(build, LIST).count == len(HARNESSES)


def test_start(folder, temp):
    """An agent with auto-claim takes work after the office opens, and agents can message each other at once."""
    cwd, records = temp / "office", folder / "build"
    with host(cwd, folder, temp) as build:
        boss = hire(build, b"Boss")
        child = hire(build, b"Child", boss)
        client = Mcp(records, 0, "pi")
        task = client.tool(TODO_CREATE, {"title": "Unassigned"})["id"]
        all_ready(build)
    state_file, = (temp / "state/clanker-office").glob("*/agents.json")
    state = json.loads(state_file.read_text())
    state["agents"][1]["autoClaimTodos"] = True
    state_file.write_text(json.dumps(state))
    launched = len((records / "chat-cli-launches").read_text().splitlines())
    with host(cwd, folder, temp) as build:
        clients = [Mcp(records, launched + index, "pi") for index in range(2)]
        until(lambda: clients[0].tool(TODO_GET, {"id": task}).get("assigned_to") == child, "claimed to-do")
        agents = {agent["name"]: agent for agent in clients[0].tool(LIST_AGENTS, {})["agents"]}
        assert all(agent["state"] != "stopped" for agent in agents.values()), agents


def test_events(folder, temp):
    with host(temp / "office", folder, temp) as build:
        boss = hire(build, b"Boss")
        client = Mcp(folder / "build", 0, "pi")
        child = hire(build, b"Child", boss)
        until(lambda: request(build, GET, child).status == b"Ready", "child ready")
        seen = len(events(build))

        def expect(*expected):
            """The Clanker tool events since the last call, without the replies. The fake CLI also runs its own bash tool in each turn."""
            nonlocal seen
            until(lambda: not any(agent.busy for agent in request(build, LIST).agents[:2]), "both idle")
            new = events(build)[seen:]
            seen += len(new)
            assert {event["tool"] for event in new if event["kind"] == "work"} <= {"bash"}, new
            assert [(event["kind"], event["agent"], event["target"], event["tool"])
                    for event in new if event["kind"] not in ("work", "reply")] == list(expected), new
            return [event["agent"] for event in new if event["kind"] == "work"]

        def said(*fields):
            """The newest event with a text."""
            event = [event for event in events(build) if event.get("text")][-1]
            assert (event["kind"], event["agent"], event["target"], event["direct"]) == fields, event
            return event["text"]

        client.tool(TODO_CREATE, {"title": "Task"})
        client.tool(SEND, {"agent_id": child, "message": "Hello"})
        until(lambda: any(event["kind"] == "reply" and event["agent"] == child for event in events(build)), "reply to the peer")
        # The message of another agent is not from the user.
        assert "Hello" in said("reply", child, 0, False)
        assert [event["text"] for event in events(build) if event["kind"] == "peer"] == ["Hello"]
        client.tool(ATTACH_FILES, {"paths": ["notes.txt"]})
        client.tool(PREVIEW_FILE, {"path": "notes.txt"})
        client.tool(BACKGROUND_START, {"argv": ["true"]})
        client.tool(BACKGROUND_LIST, {})
        # Refused calls, and tools without a place in the office, cause no event.
        client.tool(LIST_AGENTS, {})
        client.tool(TODO_CREATE, {}, error=True)
        client.tool(SEND, {"agent_id": 99, "message": "Nobody"}, error=True)
        client.tool(ATTACH_FILES, {"paths": ["missing.txt"]}, error=True)
        client.tool(ASK_USER, {"questions": [{"question": "Idle?"}]}, error=True)
        expect(("todo", boss, 0, TODO_CREATE), ("peer", boss, child, SEND), ("attach", boss, 0, ATTACH_FILES),
               ("attach", boss, 0, PREVIEW_FILE), ("background", boss, 0, BACKGROUND_START),
               ("background", boss, 0, BACKGROUND_LIST))
        # The end of the background job starts a turn. The fake CLI repeats the message in its reply.
        until(lambda: b": Clanker background job #1 exited" in request(build, GET, boss).transcript, "job turn")
        expect()
        assert "background job #1" in said("reply", boss, 0, False)

        # The event has the start of a long Markdown reply, in one line.
        prompt(build, child, b"## Plan\n\n**Fix** `main` and #12\n" + "\u00e9".encode() * 200, b"Plan")
        expect()
        text = said("reply", child, 0, True)
        assert " Plan Fix main and #12 \u00e9" in text and text.endswith("\u00e9...") and "\n" not in text, text
        assert 155 < len(text.encode()) <= 160

        # A harness reports its own tools and Clanker's. Each call gives one event.
        prompt(build, boss, b"Present deliverable", b"Before file")
        assert boss in expect(("attach", boss, 0, ATTACH_FILES))
        prompt(build, boss, b"Create a project to-do", b"Recorded in chat")
        expect(("todo", boss, 0, TODO_CREATE))

        # A reader that stops learns how many events it missed, and gets the newest ones.
        hold = build / "office-events.hold"
        hold.touch()
        for _ in range(EVENT_LIMIT + 5):
            client.tool(TODO_LIST, {})
        client.tool(BACKGROUND_LIST, {})
        hold.unlink()
        until(lambda: len(events(build)) >= seen + EVENT_LIMIT + 1, "events after the hold")
        late = events(build)[seen:]
        assert late[0] == {"lost": 6} and len(late) == EVENT_LIMIT + 1
        assert late[-1]["tool"] == BACKGROUND_LIST


def main():
    subprocess.run(["make", str(HOST.relative_to(ROOT))], cwd=ROOT, check=True)
    for test in (test_isolation, test_tree, test_content, test_start, test_events):
        with tempfile.TemporaryDirectory(prefix="clanker-office-") as temp:
            temp = Path(temp).resolve()
            folder = temp / "project"
            prepare(folder)
            test(folder, temp)
    print("PASS: office state isolation, messages along the tree, automatic start, parent changes, and activity events, skills, and tools")


if __name__ == "__main__":
    main()
