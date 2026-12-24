"""Exercise the shared project to-do tree through the sidebar and MCP."""

from concurrent.futures import ThreadPoolExecutor
import json
import os
import subprocess

from test_chat import (
    ADD_FOLDER, CANCEL, CREATE, GET, LIST, PROMPT, STOP_CLOSE_FOLDER, chat_window, completed, launches, package_flags,
    prompt, request, until,
)
from test_mcp import (
    CREATE_AGENT, LIST_AGENTS, Mcp, PI, TODO_CLAIM, TODO_CREATE, TODO_DELETE, TODO_GET, TODO_LIST, TODO_UPDATE,
)
from test_reload import FIXTURES, ROOT, wait_for
from test_workspace import CONFIGS, start, state_file


SCREENSHOT_ENV = "CLANKER_TODO_SCREENSHOTS"
FILTER_X = 879  # Left of the plus in the To-dos header.
REFUSED = "below a completed or cancelled to-do"


def test_todos(work, display, state_home):
    build = work / "build"
    env = os.environ | {"DISPLAY": f":{display}"}
    other = work.parent / "other project"
    (other / "build").mkdir(parents=True)
    store = state_file(state_home, work)
    description = "Line of project details.\n" * 400
    updated_description = description + "Independent edit"

    def disk():
        return json.loads(store.read_bytes())["todos"]

    def todo(client, id):
        return client.tool(TODO_GET, {"id": id})

    def create(client, title, **fields):
        return client.tool(TODO_CREATE, {"title": title, **fields})["id"]

    def listed(client, **filters):
        return client.tool(TODO_LIST, filters)["tasks"]

    with start(work, display, "todos", state_home):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"], env=env, text=True, timeout=5,
        ).strip()

        def xdo(*args):
            subprocess.run(["xdotool", *args], env=env, check=True, timeout=5)

        def click(x, y):
            xdo("mousemove", "--window", window, str(x), str(y),
                "mousedown", "1", "sleep", "0.12", "mouseup", "1", "sleep", "0.10")

        def key(name):
            xdo("keydown", name, "sleep", "0.10", "keyup", name)

        xdo("windowfocus", window)
        owner = request(build, CREATE, name=b"Owner", **CONFIGS["pi"]).id
        root = Mcp(build, 0, "pi")
        assert listed(root) == []
        click(904, 193)  # The empty To-dos header follows the project and its first agent.
        xdo("type", "--delay", "45", "Prototype review")
        key("Return")
        plan = until(lambda: listed(root), "create a root to-do from the sidebar")[0]["id"]
        initial = todo(root, plan)
        assert initial["title"] == "Prototype review" and initial["status"] == "pending"
        assert not initial["description"] and "assigned_to" not in initial

        worker_id = root.tool(CREATE_AGENT, PI | {"name": "Worker"})["agent_id"]
        worker = Mcp(build, 1, "pi")
        # In progress, so the idle worker does not start it before it gets a subtask.
        branch = create(worker, "Branch", parent_id=plan, assigned_to=worker_id, status="in_progress",
                        description="Worker brief")
        click(904, 310)  # The nested row's plus lines up with the header plus.
        xdo("type", "--delay", "45", "Leaf")
        click(620, 399)  # Status field in Add sub-to-do.
        click(620, 484)  # Completed.
        # The task was cancelled while the form was open. The form keeps the draft.
        root.tool(TODO_UPDATE, {"id": branch, "status": "cancelled"})
        click(700, 467)  # Add.
        frames(build)
        assert not listed(root, parent_id=branch)
        if folder := os.environ.get(SCREENSHOT_ENV):
            subprocess.run(["import", "-window", window, os.path.join(folder, "todo-refused.png")], env=env, check=True, timeout=10)
        root.tool(TODO_UPDATE, {"id": branch, "status": "in_progress"})
        click(700, 467)
        leaf = until(lambda: listed(root, parent_id=branch), "add a sub-to-do from a nested row")[0]["id"]
        assert todo(root, leaf)["title"] == "Leaf" and todo(root, leaf)["status"] == "completed"
        assert [x["id"] for x in listed(worker)] == [plan, branch, leaf]
        detail = todo(worker, leaf)
        assert [p["id"] for p in detail["ancestors"]] == [branch, plan]
        assert todo(worker, plan)["progress"] == {"completed": 1, "total": 1}
        assert todo(worker, plan)["status"] == "pending"
        assert [p["id"] for p in listed(root, assigned_to=worker_id, parent_id=plan, root_id=plan)] == [branch]
        assert [p["id"] for p in listed(worker, status="completed")] == [leaf]
        assert [p["id"] for p in listed(worker, parent_id=None)] == [plan]
        root.tool(TODO_CREATE, {"title": "No parent", "parent_id": 100000}, error=True)
        root.tool(TODO_UPDATE, {"id": plan, "parent_id": leaf}, error=True)
        # No new subtasks below finished work, at any depth. Other states take them.
        before = listed(root)
        for status in ("completed", "cancelled"):
            root.tool(TODO_UPDATE, {"id": plan, "status": status})
            for parent in (plan, branch):
                assert REFUSED in worker.tool(TODO_CREATE, {"title": "Late", "parent_id": parent}, error=True)
        root.tool(TODO_UPDATE, {"id": plan, "status": "pending"})
        assert listed(root) == before
        for status in ("pending", "in_progress", "blocked"):
            above = create(root, "Open work", status=status)
            assert todo(root, create(root, "Subtask", parent_id=above, status="blocked"))["ancestors"][0]["id"] == above
            root.tool(TODO_DELETE, {"id": above, "recursive": True})
        root.tool(TODO_DELETE, {"id": plan}, error=True)

        click(715, 232)
        until(lambda: disk()["collapsed"], "collapse the selected project's task section")
        click(715, 232)
        until(lambda: not disk()["collapsed"], "expand the task section")
        click(639, 271)
        until(lambda: disk()["tasks"][0]["collapsed"], "collapse a task subtree")
        click(639, 271)
        until(lambda: not disk()["tasks"][0]["collapsed"], "expand a task subtree")

        # The filter hides a completed task and its subtasks. The rows below move up.
        shipped = create(root, "Shipped", status="blocked")
        create(root, "Below shipped", parent_id=shipped, status="blocked")
        later = create(root, "Later", status="blocked")
        create(root, "Below later", parent_id=later, status="cancelled")
        root.tool(TODO_UPDATE, {"id": shipped, "status": "completed"})
        before = listed(root)

        def collapsed(id):
            return next(task for task in disk()["tasks"] if task["id"] == id)["collapsed"]

        click(FILTER_X, 232)
        frames(build)
        if folder := os.environ.get(SCREENSHOT_ENV):
            subprocess.run(["import", "-window", window, os.path.join(folder, "todo-filter.png")], env=env, check=True, timeout=10)
        click(639, 349)  # Leaf and Shipped are hidden, so Later follows Branch.
        until(lambda: collapsed(later), "collapse the row after the hidden ones")
        assert not collapsed(shipped) and not disk()["collapsed"] and listed(root) == before
        click(FILTER_X, 232)
        frames(build)
        click(639, 388)
        until(lambda: collapsed(shipped), "the completed task is back in its row")
        assert listed(root) == before
        for id in (shipped, later):
            root.tool(TODO_DELETE, {"id": id, "recursive": True})

        click(929, 271)  # Open Edit directly.
        key("ctrl+a")
        xdo("type", "--delay", "45", "Revised prototype")
        click(240, 260)
        xdo("type", "--delay", "45", "First line")
        key("shift+Return")
        xdo("type", "--delay", "45", "Second line")
        click(350, 373)  # Assigned agent, next to Status.
        click(350, 455)  # Worker.
        click(620, 373)
        click(620, 483)  # Blocked.

        click(355, 472)  # Delete sits beside Cancel and opens confirmation.
        click(266, 362)  # Cancel deletion and return to the draft.
        assert todo(worker, leaf)["parent_id"] == branch
        assert todo(root, plan)["title"] == "Prototype review"
        click(681, 472)  # Save the entire draft in one operation.
        changed = until(lambda: (t := todo(root, plan))["title"] == "Revised prototype" and t,
                        "save revised to-do")
        assert changed["description"] == "First line\nSecond line"
        assert changed["status"] == "blocked" and changed["assigned_to"] == worker_id

        root.tool(TODO_UPDATE, {"id": plan, "description": description})
        click(929, 271)
        click(240, 260)
        key("ctrl+End")
        xdo("type", "--delay", "45", "Sidebar edit")
        click(681, 472)
        changed = until(lambda: (t := todo(root, plan))["description"] == description + "Sidebar edit" and t,
                        "append to the long description in the editor")

        click(929, 271)
        key("ctrl+a")
        xdo("type", "--delay", "45", "Discard this title")
        click(266, 472)  # Cancel the form.
        assert todo(root, plan) == changed

        temporary = create(worker, "Temporary", parent_id=branch)
        click(929, 388)  # Edit dots stay aligned across all rows.
        click(355, 455)
        click(681, 362)
        until(lambda: temporary not in [t["id"] for t in listed(root)], "confirmed leaf deletion")
        assert todo(root, leaf)["parent_id"] == branch

        click(929, 271)
        click(355, 472)
        click(681, 362)
        until(lambda: not listed(root), "confirmed subtree deletion through the sidebar")

        parent = create(root, "Project plan", description=description)
        assert todo(root, parent)["description"] == description
        peer = create(worker, "Another root")
        chain = [parent]
        for depth in range(24):
            chain.append(create(worker, f"Depth {depth + 1}", parent_id=chain[-1], assigned_to=worker_id,
                                status="in_progress"))
        deepest = chain[-1]
        with ThreadPoolExecutor(max_workers=2) as pool:
            a = pool.submit(root.tool, TODO_UPDATE, {"id": deepest, "status": "blocked"})
            b = pool.submit(worker.tool, TODO_UPDATE, {"id": deepest, "description": updated_description})
            a.result()
            b.result()
        deep = todo(root, deepest)
        assert deep["status"] == "blocked" and deep["description"] == updated_description
        assert [p["id"] for p in deep["ancestors"]] == chain[-2::-1]
        assert [t["id"] for t in listed(root, root_id=parent)] == chain
        root.tool(TODO_UPDATE, {"id": deepest, "assigned_to": None})
        assert "assigned_to" not in todo(worker, deepest)
        root.tool(TODO_UPDATE, {"id": deepest, "assigned_to": worker_id, "status": "completed"})
        assert root.tool(TODO_LIST, {})["progress"] == {"completed": 1, "total": 2}
        prompt(build, owner, b"Create a project to-do", b"Create to-do: Recorded in chat")
        assert any(t["title"] == "Recorded in chat" for t in listed(worker))

        assert request(build, ADD_FOLDER, prompt=os.fsencode(other)).ok
        namespace = request(build, CREATE, name=b"Other owner", namespace_id=2, **CONFIGS["pi"])
        outsider = Mcp(other / "build", 0, "pi")
        assert namespace.id == owner and listed(outsider) == []
        outsider.tool(TODO_GET, {"id": parent}, error=True)
        outsider.tool(TODO_CREATE, {"title": "Foreign parent", "parent_id": parent}, error=True)
        outsider.tool(TODO_CREATE, {"title": "Foreign assignment", "assigned_to": worker_id}, error=True)
        create(outsider, "Isolated")
        assert all(t["title"] != "Isolated" for t in listed(worker))
        assert request(build, GET, owner, namespace_id=1).ok

        child_id = worker.tool(CREATE_AGENT, PI | {"name": "Worker child"})["agent_id"]

        def agents():
            reply = request(build, LIST, namespace_id=1)
            return {agent.id: agent.name for agent in reply.agents[:reply.count]}

        click(929, 193)  # Edit Worker.
        key("ctrl+a")
        xdo("type", "--delay", "45", "Renamed Worker")
        click(388, 545)  # Open confirmation.
        key("Return")  # Require an explicit click on Delete Agent.
        assert agents()[worker_id] == b"Worker" and child_id in agents()
        click(266, 368)  # Cancel confirmation and restore the draft.
        click(720, 545)  # Save the retained draft.
        until(lambda: agents().get(worker_id) == b"Renamed Worker", "save the agent draft after cancelling deletion")

        click(929, 193)
        click(388, 545)
        click(681, 368)  # Confirm deletion of Worker and its child.
        until(lambda: not {worker_id, child_id} & agents().keys(), "confirm agent subtree deletion")
        assert "assigned_to" not in todo(root, deepest) and todo(root, deepest)["status"] == "completed"
        click(639, 232)  # The root task follows the To-dos header once Worker is gone.
        until(lambda: disk()["tasks"][0]["collapsed"], "save a collapsed task before closing")
        click(715, 193)
        until(lambda: disk()["collapsed"], "save a collapsed section before closing")
        saved = disk()
        assert all(not t["assigned_to"] for t in saved["tasks"])
        assert request(build, STOP_CLOSE_FOLDER, namespace_id=1).ok
        assert disk() == saved
        launch_index = len(launches(build))
        assert request(build, ADD_FOLDER, prompt=os.fsencode(work)).ok
        assert request(build, GET, owner, namespace_id=1).ok
        reopened = Mcp(build, launch_index, "pi")
        assert [t["id"] for t in listed(reopened, root_id=parent)] == chain
        assert todo(reopened, peer)["title"] == "Another root"

    launch_index = len(launches(build))
    with start(work, display, "todos-restored", state_home):
        assert request(build, GET, owner, namespace_id=1).ok
        resumed = Mcp(build, launch_index, "pi")
        assert [t["id"] for t in listed(resumed, root_id=parent)] == chain
        assert todo(resumed, parent)["description"] == description
        assert todo(resumed, deepest)["description"] == updated_description
        assert disk() == saved
        resumed.tool(TODO_DELETE, {"id": parent, "recursive": True})
        assert not any(t["id"] in chain for t in listed(resumed))
        assert create(resumed, "Stable ID after deletion") > deepest

    invalid_state = json.loads(store.read_bytes())
    del invalid_state["todos"]
    for label in ("missing", "null"):
        if label == "null":
            invalid_state["todos"] = None
        invalid_json = json.dumps(invalid_state)
        store.write_text(invalid_json)
        with start(work, display, f"todos-{label}", state_home) as (app, log):
            wait_for(app, log, "Could not decode workspace state")
        assert store.read_text() == invalid_json

# Claim test sidebar: First, Second, the To-dos header, then three finished to-dos.
# The edit dialog lists Unassigned, First, and Second.
EDITED_ROW = 388
SECOND_OPTION = 472


def frames(build):
    # LIST is answered by the app frame loop, so two replies span a full dispatch tick.
    request(build, LIST)
    request(build, LIST)


def test_todo_claim(work, display, state_home):
    build = work / "build"
    config = CONFIGS["pi"]
    with start(work, display, "todo-claim", state_home):
        env = os.environ | {"DISPLAY": f":{display}"}
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"], env=env, text=True, timeout=5,
        ).strip()

        def xdo(*args):
            subprocess.run(["xdotool", *args], env=env, check=True, timeout=5)

        def click(x, y):
            xdo("mousemove", "--window", window, str(x), str(y), "mousedown", "1",
                "sleep", "0.12", "mouseup", "1", "sleep", "0.10")

        first = request(build, CREATE, name=b"First", **config).id
        second = request(build, CREATE, name=b"Second", **config).id
        clients = [Mcp(build, 0, "pi"), Mcp(build, 1, "pi")]
        # Provider processes may log their launches in either order.
        agent_ids = [peer.tool(LIST_AGENTS, {})["self_id"] for peer in clients]
        assert set(agent_ids) == {first, second}
        client = clients[agent_ids.index(first)]

        def create(title, **fields):
            return client.tool(TODO_CREATE, {"title": title, **fields})["id"]

        def task(id):
            return client.tool(TODO_GET, {"id": id})

        contested = create("Contested")
        # Both requests target the same snapshot. The service must accept exactly one.
        with ThreadPoolExecutor(max_workers=2) as pool:
            claims = list(pool.map(lambda peer: peer.post("tools/call", {
                "name": TODO_CLAIM, "arguments": {"id": contested},
            })["result"], clients))
        winners = [i for i, result in enumerate(claims) if not result.get("isError")]
        assert len(winners) == 1
        winner = agent_ids[winners[0]]
        assert task(contested)["assigned_to"] == winner and task(contested)["status"] == "in_progress"
        assert claims[winners[0]]["structuredContent"] == task(contested)
        client.tool(TODO_UPDATE, {"id": contested, "status": "completed"})

        def started(agent, id):
            return request(build, GET, agent).transcript.count(f"Started to-do #{id}".encode())

        # Explicit assignments start with Auto-claim to-dos off, one task at a time.
        assert not any(request(build, GET, a).agent(a).auto_claim_todos for a in (first, second))
        assigned = create("Assigned already", assigned_to=second)
        queued = create("Queued for Second", assigned_to=second, description="Complete automatically")
        until(lambda: completed(build, second, f"Started to-do #{assigned}".encode()), "start assigned work")
        assert task(assigned)["assigned_to"] == second and task(assigned)["status"] == "in_progress"
        frames(build)
        assert task(queued)["status"] == "pending" and started(second, assigned) == 1
        # Another agent cannot take work assigned to Second.
        for id in (assigned, queued):
            client.tool(TODO_CLAIM, {"id": id}, error=True)
        client.tool(TODO_UPDATE, {"id": assigned, "status": "completed"})
        until(lambda: completed(build, second, f"Started to-do #{queued}".encode()), "start the next assigned task")
        assert task(queued)["status"] == "completed" and task(queued)["assigned_to"] == second
        assert started(second, assigned) == 1 and started(second, queued) == 1
        assert not started(first, assigned) and not started(first, queued)

        # An assignment saved in the native editor also wakes the worker.
        edited = create("Assign in the editor", description="Complete automatically")
        frames(build)
        assert task(edited)["status"] == "pending"
        xdo("windowfocus", window)
        click(929, EDITED_ROW)  # Edit the newest to-do.
        click(350, 389)  # Assigned agent, below the description.
        click(350, SECOND_OPTION)  # Second.
        click(668, 461)  # Save Changes.
        until(lambda: completed(build, second, f"Started to-do #{edited}".encode()), "start editor assignment")
        assert task(edited)["status"] == "completed" and task(edited)["assigned_to"] == second

        branch = create("Blocked branch", status="blocked")
        blocked = create("Under a blocked parent", parent_id=branch)
        terminal = create("Cancelled", status="cancelled")
        for id in (branch, blocked, assigned, terminal, contested):
            client.tool(TODO_CLAIM, {"id": id}, error=True)

        held = create("Requires follow-up")
        after = create("Finish automatically", description="Complete automatically")
        assert not request(build, GET, first).agent(first).auto_claim_todos
        assert task(held)["status"] == "pending"
        assert request(build, PROMPT, first, prompt=b"Wait for cancellation").ok
        until(lambda: b"Partial answer" in request(build, GET, first).transcript, "busy worker")
        xdo("windowfocus", window)
        click(929, 154)  # Edit the first agent.
        click(730, 253)  # Enable Auto-claim to-dos.
        xdo("keydown", "Return", "sleep", "0.10", "keyup", "Return")
        until(lambda: request(build, GET, first).agent(first).auto_claim_todos, "save the worker setting")
        assert task(held)["status"] == "pending"
        assert request(build, CANCEL, first).ok
        until(lambda: completed(build, first, f"Started to-do #{held}".encode()), "start the first eligible to-do")
        assert task(held)["assigned_to"] == first and task(held)["status"] == "in_progress"
        assert task(after)["status"] == "pending"
        client.tool(TODO_UPDATE, {"id": held, "status": "completed"})
        until(lambda: completed(build, first, f"Started to-do #{after}".encode()), "start the next to-do")
        assert task(after)["status"] == "completed" and task(after)["assigned_to"] == first
        assert task(blocked)["status"] == "pending" and "assigned_to" not in task(blocked)

    launch_index = len(launches(build))
    with start(work, display, "todo-claim-restored", state_home):
        reopened = request(build, GET, first)
        assert reopened.agent(first).auto_claim_todos and not reopened.agent(second).auto_claim_todos
        client = Mcp(build, launch_index, "pi")
        assert task(after)["status"] == "completed" and task(after)["assigned_to"] == first
        new = create("New work", description="Complete automatically")
        until(lambda: completed(build, first, f"Started to-do #{new}".encode()), "claim new work after reopening")
        assert task(new)["status"] == "completed"


def test_todo_memory(work):
    program = work / "build/test-todo-memory"
    subprocess.run([
        "clang", "-std=c17", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address",
        FIXTURES / "todo_memory.c", ROOT / "modules/agent/agent_todo.c", "-o", program,
        *package_flags(work, "json-c", "glib-2.0"),
    ], check=True)
    subprocess.run([program], env=os.environ | {"ASAN_OPTIONS": "detect_leaks=1"}, check=True)


def main():
    with chat_window() as (work, display, state_home):
        test_todo_memory(work)
        test_todos(work, display, state_home)
    with chat_window() as (work, display, state_home):
        test_todo_claim(work, display, state_home)
    print("PASS: project to-dos, sidebar actions, isolation, concurrent edits and claims, idle workers, and persistence")


if __name__ == "__main__":
    main()
