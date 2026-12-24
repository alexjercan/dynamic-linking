"""The Clanker overseer's MCP tools: list, open, and close projects, and manage the agents in them."""

from test_chat import CREATE, GET, LIST, PROMPT, chat_window, completed, launches, prepare_chat_workspace, request, until
from test_mcp import (
    ASK_USER, ATTACH_FILES, BACKGROUND_START, CREATE_AGENT, DELETE_AGENT, EDIT_AGENT, LIST_AGENTS, LIST_SKILLS, PI,
    PREVIEW_FILE, SEND, TODO_CREATE, TODO_LIST, VERSION, Mcp,
)
from test_peer_messages import peers
from test_overseer import NAME, OVERSEER, overseer, ready
from test_workspace import CONFIGS, start

LIST_PROJECTS = "list_projects"
OPEN_PROJECT = "open_project"
CLOSE_PROJECT = "close_project"
ANSWER = "answer_agent_question"
CHECK = "check_agent_status"
QUEUE_LIMIT = 16
PENDING, DELIVERED, FAILED = range(3)  # Peer row states.
SETTINGS = {"name", "harness", "model_id", "thinking", "provider", "initial_prompt", "auto_claim_todos"}
TARGET = {"project_id", "agent_id"}
CREATE_REQUIRED = {"project_id", "name", "harness", "model_id", "thinking"}
SCHEMAS = {  # Properties and required properties.
    LIST_PROJECTS: (set(), set()), OPEN_PROJECT: ({"path"}, {"path"}),
    CLOSE_PROJECT: ({"project_id", "stop_running"}, {"project_id"}),
    CREATE_AGENT: (SETTINGS | {"project_id"}, CREATE_REQUIRED), EDIT_AGENT: (SETTINGS | TARGET, TARGET),
    DELETE_AGENT: (TARGET, TARGET), SEND: (TARGET | {"message"},) * 2, ANSWER: (TARGET | {"question_id", "answers"},) * 2,
    CHECK: (TARGET | {"prompt"}, TARGET),
    ASK_USER: ({"questions"},) * 2, LIST_SKILLS: (set(), set()),
    ATTACH_FILES: ({"paths"},) * 2, PREVIEW_FILE: ({"path"},) * 2,
}


def projects(client):
    return {project["project_id"]: project for project in client.tool(LIST_PROJECTS, {})["projects"]}


def agent(client, project, id):
    return next(entry for entry in projects(client)[project]["agents"] if entry["agent_id"] == id)


def wait_state(client, project, id, state):
    return until(lambda: (entry if (entry := agent(client, project, id))["state"] == state else None), f"agent {state}")


def check_surface(client, project_client):
    result = client.post("initialize", {"protocolVersion": VERSION, "capabilities": {}, "clientInfo": {"name": "t", "version": "1"}})
    instructions = result["result"]["instructions"]
    assert all(name in instructions for name in (LIST_PROJECTS, ANSWER, SEND, CHECK))
    assert "todo_" not in instructions and "background_" not in instructions
    tools = {tool["name"]: tool for tool in client.post("tools/list", {})["result"]["tools"]}
    assert tools.keys() == SCHEMAS.keys()
    for name, (properties, required) in SCHEMAS.items():
        schema = tools[name]["inputSchema"]
        assert schema["properties"].keys() == properties and set(schema.get("required", [])) == required, name
    for name in (LIST_PROJECTS, CHECK):
        assert tools[name]["annotations"] == {"readOnlyHint": True}
    for name in (CLOSE_PROJECT, DELETE_AGENT):
        assert tools[name]["annotations"] == {"destructiveHint": True}
    # Hidden tools cannot be called, on either side.
    for name, args in ((LIST_AGENTS, {}), (TODO_LIST, {}), (TODO_CREATE, {"title": "X"}), (BACKGROUND_START, {"argv": ["true"]})):
        assert "Invalid tool" in client.tool(name, args, error=True)
    for name, args in ((LIST_PROJECTS, {}), (CLOSE_PROJECT, {"project_id": 1}), (CREATE_AGENT, {"project_id": 1, "name": "X", **PI}),
                       (SEND, {"project_id": OVERSEER, "agent_id": 1, "message": "Hi"}),
                       (CHECK, {"project_id": 1, "agent_id": 1})):
        assert "Invalid tool" in project_client.tool(name, args, error=True)


def check_agents(client, build):
    """Create, edit, and delete in another project. The user's selection does not change."""
    selected = request(build, GET)
    count = len(launches(build))
    created = client.tool(CREATE_AGENT, {"project_id": 1, "name": "Worker", **PI, "auto_claim_todos": True})
    worker = created["agent_id"]
    assert created == {"project_id": 1, "agent_id": worker, "state": "created"}
    now = request(build, GET)
    assert (now.namespace_id, now.id) == (selected.namespace_id, selected.id)
    entry = wait_state(client, 1, worker, "idle")
    assert entry == {"agent_id": worker, "name": "Worker", **PI, "provider": "test", "state": "idle", "status": "Ready",
                     "auto_claim_todos": True}  # No parent_id: it can ask the user.
    worker_client = Mcp(build, count, "pi")
    assert client.tool(EDIT_AGENT, {"project_id": 1, "agent_id": worker, "name": "Renamed"})["state"] == "edited"
    entry = agent(client, 1, worker)
    assert entry["name"] == "Renamed" and entry["auto_claim_todos"]
    client.tool(EDIT_AGENT, {"project_id": 1, "agent_id": worker, "auto_claim_todos": False})
    assert not agent(client, 1, worker)["auto_claim_todos"]

    child = worker_client.tool(CREATE_AGENT, {"name": "Child", **PI})["agent_id"]
    assert agent(client, 1, child)["parent_id"] == worker
    assert client.tool(DELETE_AGENT, {"project_id": 1, "agent_id": worker})["state"] == "deleted"
    assert not {worker, child} & {entry["agent_id"] for entry in projects(client)[1]["agents"]}
    for args, error in (({"project_id": 1, "agent_id": worker}, "Unknown agent"), ({"project_id": 9, "agent_id": 1}, "Unknown project"),
                        ({"project_id": OVERSEER, "agent_id": 1}, "Unknown project")):
        assert client.tool(DELETE_AGENT, args, error=True) == error
        assert client.tool(EDIT_AGENT, args | {"name": "X"}, error=True) == error
    for name, args in (
        (LIST_PROJECTS, {"project_id": 1}), (OPEN_PROJECT, {}), (CLOSE_PROJECT, {"project_id": 1, "stop_running": 1}),
        (CLOSE_PROJECT, {"project_id": "1"}), (CREATE_AGENT, {"name": "No project", **PI}),
        (CREATE_AGENT, {"project_id": 1, "name": "X", **PI, "auto_claim_todos": "yes"}), (EDIT_AGENT, {"agent_id": 1, "name": "X"}),
        (EDIT_AGENT, {"project_id": 1, "agent_id": 1, "extra": True}), (DELETE_AGENT, {"project_id": 1, "agent_id": 1, "extra": True}),
    ):
        assert "Invalid tool" in client.tool(name, args, error=True), (name, args)


def check_states(client, project_client, build, project):
    """The state names tell a question, a background job, and a turn apart. Clanker can answer the question."""
    assert request(build, PROMPT, project, namespace_id=1, prompt=b"Wait for steering").ok
    wait_state(client, 1, project, "working")
    asked = project_client.tool(ASK_USER, {"questions": [
        {"question": "Which checks?", "options": ["Unit", "UI"], "allowMultiple": True},
        {"question": "Which branch?", "options": ["main", "next"], "allowFreeform": True},
    ]})["question_id"]
    entry = wait_state(client, 1, project, "blocked")
    assert entry["question"] == {"question_id": asked, "questions": [
        {"question": "Which checks?", "options": ["Unit", "UI"], "allowMultiple": True, "allowFreeform": False},
        {"question": "Which branch?", "options": ["main", "next"], "allowMultiple": False, "allowFreeform": True},
    ]}
    until(lambda: not request(build, GET, project, namespace_id=1).agent(project).busy, "question ends the turn")
    assert ANSWER in client.tool(SEND, {"project_id": 1, "agent_id": project, "message": "Blocked"}, error=True)
    target = {"project_id": 1, "agent_id": project, "question_id": asked}
    first = {"selected": ["Unit", "UI"]}
    for answers, error in (
        ([first], "one answer for each"), ([first, {"selected": ["other"]}], "exact option text"),
        ([first, {"selected": ["main", "next"]}], ""), ([{"text": "Unit"}, {"text": "main"}], ""),
        ([first, {}], "Answer 2: give selected"), ([], "one answer for each"), ([first, {"text": 1}], "Answer 2: invalid text"),
    ):
        assert error in client.tool(ANSWER, target | {"answers": answers}, error=True), answers
    good = {"answers": [first, {"text": "release"}]}
    assert "no longer pending" in client.tool(ANSWER, target | good | {"question_id": asked + 1}, error=True)
    assert agent(client, 1, project)["state"] == "blocked"
    assert client.tool(ANSWER, target | good) == {"project_id": 1, "agent_id": project, "state": "answered"}
    until(lambda: completed(build, project, b"Typed answer: release"), "the answer starts a turn")
    transcript = request(build, GET, project, namespace_id=1).transcript
    assert b"Selected: Unit\nSelected: UI" in transcript and "question" not in agent(client, 1, project)
    assert "no longer pending" in client.tool(ANSWER, target | good, error=True)

    wait_state(client, 1, project, "idle")
    project_client.tool(BACKGROUND_START, {"argv": ["sleep", "120"]})
    wait_state(client, 1, project, "waiting_background")


def check_projects(client, build, other):
    """Open, close, and reopen folders, also the selected one. IDs stay the same."""
    link = other.parent / "link to other"
    link.symlink_to(other)
    opened = client.tool(OPEN_PROJECT, {"path": str(link)})
    assert opened == {"project_id": 2, "state": "opened"}
    assert client.tool(OPEN_PROJECT, {"path": str(other)}) == {"project_id": 2, "state": "already_open"}
    assert projects(client)[2] == {"project_id": 2, "path": str(other.resolve()), "available": True, "agents": []}
    assert "absolute" in client.tool(OPEN_PROJECT, {"path": "relative"}, error=True)
    assert "Could not open" in client.tool(OPEN_PROJECT, {"path": str(other / "missing")}, error=True)

    # The first agent of a project becomes its selection, and closing the project on screen is safe.
    first = client.tool(CREATE_AGENT, {"project_id": 2, "name": "First", **PI})["agent_id"]
    assert request(build, GET, first, namespace_id=2).namespace_id == 2
    wait_state(client, 2, first, "idle")
    assert "stop_running" in client.tool(CLOSE_PROJECT, {"project_id": 2}, error=True)
    assert 2 in projects(client)
    assert client.tool(CLOSE_PROJECT, {"project_id": 2, "stop_running": True}) == {"project_id": 2, "state": "closed"}
    assert projects(client).keys() == {1}
    shown = request(build, LIST)
    assert shown.ok and not shown.namespace_id
    for name, args in ((CLOSE_PROJECT, {}), (CREATE_AGENT, {"name": "X", **PI}), (DELETE_AGENT, {"agent_id": first})):
        assert client.tool(name, {"project_id": 2} | args, error=True) == "Unknown project"
    assert client.tool(OPEN_PROJECT, {"path": str(other)}) == {"project_id": 2, "state": "opened"}
    assert [entry["name"] for entry in projects(client)[2]["agents"]] == ["First"]


def outgoing(build, text):
    """The (state, recipient) of each row for this message in Clanker's chat."""
    return [(state, row["recipient"]) for _, state, row in peers(overseer(build, GET).transcript, "out")
            if row["text"] == text and row["sender"] == NAME.decode()]


def check_send(client, project_client, build, project, other):
    """Work reaches idle, stopped, and busy agents in all projects. Both chats show it."""
    def delivered(space, id, name, text):
        until(lambda: outgoing(build, text) == [(DELIVERED, name)], f"{text}: sender row")
        history = request(build, GET, id, namespace_id=space).transcript
        assert [(state, row["sender"], row["recipient"]) for _, state, row in peers(history, "in") if row["text"] == text] == [
            (DELIVERED, NAME.decode(), name.split(" / ")[1])], text

    here, there = f"{build.parent.name} / Project", f"{other.name} / First"
    first = projects(client)[2]["agents"][0]["agent_id"]
    stopped = {"project_id": 2, "agent_id": first}
    assert agent(client, 2, first)["state"] == "stopped"
    selected = request(build, GET)
    assert client.tool(SEND, stopped | {"message": "Start and work"}) == stopped | {"state": "queued"}
    wait_state(client, 2, first, "idle")
    now = request(build, GET)  # Before delivered(), which selects the agent that it reads.
    assert (now.namespace_id, now.id) == (selected.namespace_id, selected.id)
    delivered(2, first, there, "Start and work")
    assert client.tool(SEND, {"project_id": 1, "agent_id": project, "message": "Work here"})["state"] == "queued"
    delivered(1, project, here, "Work here")

    # The CLI also reports the tool call. Each message still has one row. Both targets have agent ID 1.
    assert first == project == 1
    until(lambda: not request(build, GET, project, namespace_id=1).agent(project).busy, "work ends")
    assert overseer(build, PROMPT, 1, prompt=b"Exercise project dispatch").ok
    delivered(1, project, here, "Early dispatch")
    delivered(2, first, there, "Late dispatch")
    until(lambda: outgoing(build, "Rejected dispatch") == [(FAILED, "Unknown agent")], "rejected row")
    ready(build)

    # A busy agent keeps its turn until the queue is full.
    busy = client.tool(CREATE_AGENT, {"project_id": 1, "name": "Busy", "harness": "claude", "model_id": "test-opus",
                                      "thinking": "max"})["agent_id"]
    wait_state(client, 1, busy, "idle")
    assert request(build, PROMPT, busy, namespace_id=1, prompt=b"Wait for cancellation").ok
    wait_state(client, 1, busy, "working")
    target = {"project_id": 1, "agent_id": busy}
    for i in range(QUEUE_LIMIT):
        client.tool(SEND, target | {"message": f"Queued {i}"})
    assert "full" in client.tool(SEND, target | {"message": "Too many"}, error=True)
    assert agent(client, 1, busy)["state"] == "working"
    label = f"{build.parent.name} / Busy"
    assert outgoing(build, "Queued 0") == [(PENDING, label)] and outgoing(build, "Too many") == [(FAILED, label)]
    client.tool(DELETE_AGENT, target)
    assert outgoing(build, "Queued 0") == [(FAILED, label)]

    for args, error in ((target, "Unknown agent"), ({"project_id": 9, "agent_id": 1}, "Unknown project"),
                        ({"project_id": OVERSEER, "agent_id": 1}, "Unknown project"), ({"agent_id": project}, "Invalid tool"),
                        (stopped | {"reply_to": 1}, "Invalid tool"), (stopped | {"message": ""}, "Invalid message: the text is empty")):
        assert error in client.tool(SEND, {"message": "Rejected"} | args, error=True), args
    # A project agent cannot address Clanker.
    assert project_client.tool(SEND, {"agent_id": OVERSEER, "message": "Hi"}, error=True) == "Unknown agent"
    assert not peers(overseer(build, GET).transcript, "in")


def main():
    with chat_window() as (work, display, state_home):
        build = work / "build"
        other = work.parent / "other project"
        prepare_chat_workspace(other)
        records = state_home / "clanker/overseer/cwd/build"
        with start(work, display, "overseer-mcp", state_home):
            project = request(build, CREATE, name=b"Project", **CONFIGS["pi"]).id
            records.mkdir()  # For the fake CLI records.
            assert overseer(build, CREATE, name=NAME, **CONFIGS["pi"]).ok
            ready(build)
            client, project_client = Mcp(records, 0, "pi"), Mcp(build, 0, "pi")
            check_surface(client, project_client)
            assert projects(client).keys() == {1} and projects(client)[1]["path"] == str(work.resolve())
            check_agents(client, build)
            check_states(client, project_client, build, project)
            check_projects(client, build, other)
            check_send(client, project_client, build, project, other)
            assert overseer(build, GET).agent(1).running
    print("PASS: overseer MCP tools list, open, and close projects, manage agents, send them work, tell states apart, and answer questions")


if __name__ == "__main__":
    main()
