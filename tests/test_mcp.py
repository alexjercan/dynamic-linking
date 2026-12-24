"""Exercise the live Clanker MCP listener with fake CLIs and an Xvfb window."""

from contextlib import closing, contextmanager
from hashlib import sha256
from http.client import HTTPConnection
from itertools import count
import json
import os
import re
import shutil
import subprocess
import sys
from urllib.parse import urlsplit

from test_chat import (
    ANSWER, CANCEL, CHAT_FIXTURE, COMPACT, COMPACTION_DONE, COMPACTION_RUNNING, CREATE, DELETE, DISMISS_QUESTION,
    GET, LIST, PROMPT, STATE_VERSION,
    QuestionAnswer, chat_window,
    completed, launches, publish, register_chat, request, until,
)
from test_reload import FIXTURES, send, wait_for


LIST_AGENTS = "list_agents"
LIST_SKILLS = "list_skills"
SEND = "send_message"
CREATE_AGENT = "create_agent"
DELETE_AGENT = "delete_agent"
EDIT_AGENT = "edit_agent"
ASK_USER = "ask_user"
ATTACH_FILES = "attach_files"
PREVIEW_FILE = "preview_file"
BACKGROUND_START = "background_start"
BACKGROUND_LIST = "background_list"
BACKGROUND_OUTPUT = "background_output"
BACKGROUND_STOP = "background_stop"
BACKGROUND_DELETE = "background_delete"
TODO_CREATE = "todo_create"
TODO_LIST = "todo_list"
TODO_GET = "todo_get"
TODO_CLAIM = "todo_claim"
TODO_UPDATE = "todo_update"
TODO_DELETE = "todo_delete"
VERSION = "2025-03-26"
UNSET = object()
QUEUE_LIMIT = 16
HTTP_HEADER_LIMIT = 8 * 1024
HTTP_BODY_LIMIT = 128 * 1024
MCP_VERSION_HEADER = "MCP-Protocol-Version"
HOLD_BUILD = "hold-chat-build"
BUILD_HELD = "chat-build-held"
BUILD_GATE = "hold-chat-build.sh"
PI_HOLD = "Hold for MCP steering"
PI_EXIT = "Exit for MCP revocation"
CLAUDE_HOLD = "Hold while UI reloads"
PI = dict(harness="pi", model_id="test/gpt", thinking="minimal")
AGY = dict(harness="agy", model_id="gemini-4-neon", thinking="xhigh")
CLAUDE = dict(harness="claude", model_id="test-opus", thinking="max")


class Mcp:
    def __init__(self, path, launch_index, harness, timeout=5):
        self.timeout = timeout

        def launch():
            try:
                return launches(path)[launch_index]
            except (FileNotFoundError, IndexError):
                return None

        name, pid = until(launch, f"{harness} CLI launch").split()
        assert name == harness
        self.pid = int(pid)
        record = path / f"mcp-launch-{pid}.json"
        until(record.exists, f"validated MCP config for {harness}")
        data = json.loads(record.read_text())
        self.url = urlsplit(data["url"])
        self.authorization = data["authorization"]
        self.ids = count(1)

    @contextmanager
    def open_post(self, length, headers):
        with closing(HTTPConnection(self.url.hostname, self.url.port, timeout=self.timeout)) as connection:
            connection.putrequest("POST", self.url.path, skip_host="Host" in headers)
            connection.putheader("Content-Length", str(length))
            for name, value in headers.items():
                connection.putheader(name, value)
            connection.endheaders()
            yield connection

    def post(self, method, params, *, notification=False, authorization=UNSET, status=200, extra_headers=None):
        frame = {"jsonrpc": "2.0", "method": method, "params": params}
        if not notification:
            frame["id"] = next(self.ids)
        headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream"}
        if authorization is UNSET:
            authorization = self.authorization
        if authorization is not None:
            headers["Authorization"] = authorization
        headers.update(extra_headers or {})
        payload = json.dumps(frame).encode()
        with self.open_post(len(payload), headers) as connection:
            connection.send(payload)
            response = connection.getresponse()
            body = response.read()
            assert response.status == status, (method, response.status, body)
        if status != 200:
            if status == 202:
                assert not body
            return None
        result = json.loads(body)
        assert result["jsonrpc"] == "2.0" and result["id"] == frame["id"], result
        return result

    def initialize(self):
        response = self.post("initialize", {"protocolVersion": VERSION, "capabilities": {},
                                          "clientInfo": {"name": "offline-test", "version": "1"}})
        assert response["result"]["protocolVersion"] == VERSION
        assert "tools" in response["result"]["capabilities"]
        instructions = response["result"]["instructions"]
        for tool in (TODO_LIST, LIST_AGENTS, CREATE_AGENT, SEND, BACKGROUND_START, BACKGROUND_OUTPUT):
            assert tool in instructions
        for guidance in ("independent work", "Avoid overlapping edits", "without polling", "Only agents without a parent_id"):
            assert guidance in instructions
        self.post("notifications/initialized", {}, notification=True, status=202)

    def tool(self, name, args, *, error=False):
        response = self.post("tools/call", {"name": name, "arguments": args})
        if error:
            assert "error" in response or response["result"].get("isError") is True, response
            return response["error"]["message"] if "error" in response else response["result"]["content"][0]["text"]
        assert "error" not in response and not response["result"].get("isError"), response
        return response["result"]["structuredContent"]

    def agents(self, self_id):
        result = self.tool(LIST_AGENTS, {})
        assert result["self_id"] == self_id
        return {agent["agent_id"]: agent for agent in result["agents"]}

    def revoked(self):
        self.post("tools/list", {}, status=401)


def check_transport(client):
    method = "tools/list"
    headers = {"Content-Type": "application/json", "Authorization": client.authorization}
    # Transport rejections must not wait for the request body.
    for overrides, length, status in (
        ({"Host": "example.invalid"}, 1, 400),
        ({"Origin": f"http://{client.url.netloc}"}, 1, 400),
        ({MCP_VERSION_HEADER: "1900-01-01"}, 1, 400),
        ({"X-Test-Padding": "x" * HTTP_HEADER_LIMIT}, 1, 431),
        ({}, HTTP_BODY_LIMIT + 1, 413),
    ):
        with client.open_post(length, headers | overrides) as connection:
            response = connection.getresponse()
            assert response.status == status, (tuple(overrides), response.status)
            response.read()
    client.post(method, {}, extra_headers={MCP_VERSION_HEADER: VERSION})


def check_schema(client, pi_id, target):
    fields = {
        LIST_AGENTS: ({}, set()),
        LIST_SKILLS: ({}, set()),
        SEND: ({"agent_id": "integer", "message": "string", "reply_to": "integer"}, {"agent_id", "message"}),
        CREATE_AGENT: ({"name": "string", "harness": None, "model_id": "string", "thinking": "string",
                        "provider": "string", "initial_prompt": "string"}, {"name", "harness", "model_id", "thinking"}),
        DELETE_AGENT: ({"agent_id": "integer"}, {"agent_id"}),
        ASK_USER: ({"questions": "array"}, {"questions"}),
        ATTACH_FILES: ({"paths": "array"}, {"paths"}),
        PREVIEW_FILE: ({"path": "string"}, {"path"}),
        BACKGROUND_START: ({"argv": "array", "timeout_seconds": "integer"}, {"argv"}),
        BACKGROUND_LIST: ({}, set()),
        BACKGROUND_OUTPUT: ({"job_id": "integer"}, {"job_id"}),
        BACKGROUND_STOP: ({"job_id": "integer"}, {"job_id"}),
        BACKGROUND_DELETE: ({"job_id": "integer"}, {"job_id"}),
        TODO_CREATE: ({"title": "string", "description": "string", "assigned_to": "nullable_id",
                      "status": "todo_status", "parent_id": "integer"}, {"title"}),
        TODO_LIST: ({"assigned_to": "nullable_id", "status": "todo_status", "parent_id": "nullable_id",
                    "root_id": "integer"}, set()),
        TODO_GET: ({"id": "integer"}, {"id"}),
        TODO_CLAIM: ({"id": "integer"}, {"id"}),
        TODO_UPDATE: ({"id": "integer", "title": "string", "description": "string", "assigned_to": "nullable_id",
                      "status": "todo_status"}, {"id"}),
        TODO_DELETE: ({"id": "integer", "recursive": "boolean"}, {"id"}),
    }
    fields[EDIT_AGENT] = (fields[CREATE_AGENT][0] | {"agent_id": "integer"}, {"agent_id"})
    tools = client.post("tools/list", {})["result"]["tools"]
    assert len(tools) == len(fields) and {tool["name"] for tool in tools} == fields.keys()
    by_name = {tool["name"]: tool for tool in tools}
    for name in (TODO_CREATE, TODO_UPDATE):
        title = by_name[name]["inputSchema"]["properties"]["title"]
        assert title["minLength"] == 1 and title["maxLength"] == 256
        assert "256 UTF-8 bytes" in by_name[name]["description"]
    readonly = {LIST_AGENTS, LIST_SKILLS, BACKGROUND_LIST, BACKGROUND_OUTPUT, TODO_LIST, TODO_GET}
    destructive = {DELETE_AGENT, BACKGROUND_STOP, BACKGROUND_DELETE, TODO_DELETE}
    for name in by_name:
        expected = {"readOnlyHint": True} if name in readonly else {}
        if name in destructive:
            expected = {"destructiveHint": True}
        assert by_name[name].get("annotations", {}) == expected
    questions = by_name[ASK_USER]["inputSchema"]["properties"]["questions"]
    assert questions["minItems"] == 1 and questions["maxItems"] == 3
    question = questions["items"]
    assert question["additionalProperties"] is False and question["required"] == ["question"]
    assert question["properties"] == {
        "question": {"type": "string", "minLength": 1},
        "options": {"type": "array", "minItems": 1, "maxItems": 4,
                    "items": {"type": "string", "minLength": 1}},
        "allowMultiple": {"type": "boolean"},
        "allowFreeform": {"type": "boolean"},
    }
    guidance = {
        CREATE_AGENT: ("independent", SEND),
        SEND: ("scope", TODO_GET),
        BACKGROUND_START: ("CI watches", BACKGROUND_OUTPUT),
        TODO_CREATE: (TODO_LIST, "parallel work"),
        TODO_LIST: ("multi-step", "existing task"),
        TODO_UPDATE: ("blockers", "verification"),
    }
    for tool in tools:
        for phrase in guidance.get(tool["name"], ()):
            assert phrase in tool["description"]
        properties, required = fields[tool["name"]]
        schema = tool["inputSchema"]
        assert schema["type"] == "object" and schema["additionalProperties"] is False
        assert set(schema.get("required", [])) == required
        assert schema["properties"].keys() == properties.keys()
        for field, kind in properties.items():
            spec = schema["properties"][field]
            if kind is None:
                assert set(spec["enum"]) == {"claude", "pi", "agy", "codex", "copilot"}
            elif kind == "todo_status":
                assert set(spec["enum"]) == {"pending", "in_progress", "completed", "blocked", "cancelled"}
            elif kind == "nullable_id":
                assert {option["type"] for option in spec["anyOf"]} == {"integer", "null"}
            else:
                assert spec["type"] == kind
    for name, args in (
        (LIST_AGENTS, {"extra": True}), (LIST_AGENTS, []),
        (LIST_SKILLS, {"agent_id": target}),
        (SEND, {"agent_id": target}), (SEND, {"agent_id": str(target), "message": "wrong ID type"}),
        (SEND, {"agent_id": target, "message": ""}),
        (SEND, {"agent_id": target, "message": "bad reply", "reply_to": 0}),
        (SEND, {"agent_id": target, "message": "spoofed sender", "sender_id": target}),
        (CREATE_AGENT, {"name": "Missing settings", "harness": "pi"}),
        (CREATE_AGENT, {"name": "Bad model", **(PI | {"model_id": "gpt"})}),
        (CREATE_AGENT, {"name": "Bad provider", **PI, "provider": "test/invalid"}),
        (DELETE_AGENT, {"agent_id": pi_id, "extra": True}),
        (DELETE_AGENT, {"agent_id": True}), (DELETE_AGENT, {"agent_id": 2**32}),
        (EDIT_AGENT, {"name": "Missing ID"}),
        (EDIT_AGENT, {"agent_id": pi_id, "name": None}),
        (EDIT_AGENT, {"agent_id": pi_id, "name": ""}),
        (EDIT_AGENT, {"agent_id": pi_id, "initial_prompt": None}),
        (EDIT_AGENT, {"agent_id": pi_id, "initial_prompt": "bad\0instructions"}),
        (EDIT_AGENT, {"agent_id": pi_id, "initial_prompt": "bad\x01instructions"}),
        (EDIT_AGENT, {"agent_id": pi_id, "model_id": "test/other-gpt", "extra": True}),
        (EDIT_AGENT, {"agent_id": target, "provider": "anthropic"}),
        (EDIT_AGENT, {"agent_id": 2**32 - 1, "name": "Unknown agent"}),
        (ATTACH_FILES, {"paths": []}),
        (ATTACH_FILES, {"paths": "notes.txt"}),
        (ATTACH_FILES, {"paths": ["notes.txt"] * 17}),
        (ATTACH_FILES, {"paths": [1]}),
        (ATTACH_FILES, {"paths": ["a\0b"]}),
        (PREVIEW_FILE, {"path": []}),
        (PREVIEW_FILE, {"path": ""}),
        (PREVIEW_FILE, {"path": "."}),
        (PREVIEW_FILE, {"path": "does-not-exist.txt"}),
        (PREVIEW_FILE, {"path": "notes.txt", "agent_id": target}),
        (BACKGROUND_START, {"argv": []}),
        (BACKGROUND_START, {"argv": [" "]}),
        (BACKGROUND_START, {"argv": ["tool", "a\0b"]}),
        (BACKGROUND_START, {"argv": ["tool"], "timeout_seconds": 21601}),
        (BACKGROUND_START, {"argv": ["tool"], "agent_id": target}),
        (BACKGROUND_LIST, {"agent_id": target}),
        (BACKGROUND_OUTPUT, {"job_id": 0}),
        (TODO_LIST, {"namespace_id": 2}), (TODO_LIST, {"assigned_to": "1"}),
        (TODO_GET, {"id": True}),
        (TODO_CLAIM, {}), (TODO_CLAIM, {"id": 1, "assigned_to": 2}),
        (TODO_UPDATE, {"id": 1, "parent_id": 1}), (TODO_DELETE, {"id": 1, "recursive": 1}),
        (ASK_USER, {"questions": []}),
        (ASK_USER, {"questions": [{"question": "No input", "allowFreeform": False}]}),
        (ASK_USER, {"questions": [{"question": "Idle agent cannot ask"}]}),
    ):
        client.tool(name, args, error=True)
    entry = {"question": "Which one?"}
    for name, args, error in (
        (EDIT_AGENT, {"agent_id": pi_id, "initial_prompt": 1}, "Invalid initial_prompt: use a string"),
        (SEND, {"agent_id": target, "message": " "}, "Invalid message: the text is empty."),
        (SEND, {"agent_id": target, "message": "a\0b"}, "Invalid message: the text has a NUL character."),
        (ASK_USER, {}, "use an array of 1 to 3 questions"),
        (ASK_USER, {"questions": [entry] * 4}, "use an array of 1 to 3 questions"),
        (ASK_USER, {"questions": [entry], "extra": 1}, "Unknown argument"),
        (ASK_USER, {"questions": ["Which one?"]}, "Question 1: use an object."),
        (ASK_USER, {"questions": [entry, {}]}, "Question 2: question is missing."),
        (ASK_USER, {"questions": [{"question": ""}]}, "Question 1: invalid question: the text is empty."),
        (ASK_USER, {"questions": [entry | {"options": ["A"] * 5}]}, "Question 1: options must be an array of 1 to 4 strings."),
        (ASK_USER, {"questions": [entry | {"options": ["A", "B\nC"]}]}, "Question 1, option 2: use one line"),
        (ASK_USER, {"questions": [entry | {"allowMultiple": 1}]}, "Question 1: allowMultiple must be true or false."),
        (ASK_USER, {"questions": [entry | {"allowMultiple": True}]}, "Question 1: allowMultiple needs options."),
        (ASK_USER, {"questions": [entry | {"allowFreeform": False}]}, "Question 1: give options or allow"),
        (ASK_USER, {"questions": [entry | {"hint": "x"}]}, "Question 1: unknown field."),
    ):
        answer = client.tool(name, args, error=True)
        assert error in answer, (name, args, answer)


def peer_prompt(message_id, sender, name, text, reply_to=None):
    reply = f" (reply to message #{reply_to})" if reply_to is not None else ""
    return f"Clanker message #{message_id} from agent #{sender}{reply}\nSender name: {name}\n\n{text}"


def queue(client, target, text, **kwargs):
    result = client.tool(SEND, {"agent_id": target, "message": text, **kwargs})
    assert result.keys() == {"message_id", "state"} and result["state"] == "queued"
    assert type(result["message_id"]) is int and result["message_id"] > 0
    return result["message_id"]


def edit(client, target, **settings):
    assert client.tool(EDIT_AGENT, {"agent_id": target, **settings}) == {"agent_id": target, "state": "edited"}


def create_claude(path, pi, pi_id, agy_id):
    config = {"name": "Claude", **CLAUDE}
    initial_launches = launches(path)
    pi.post("tools/call", {"name": CREATE_AGENT, "arguments": config}, authorization=None, status=401)
    pi.tool(CREATE_AGENT, config | {"model_id": "--invalid"}, error=True)
    pi.tool(CREATE_AGENT, config | {"thinking": "off"}, error=True)
    assert pi.agents(pi_id).keys() == {pi_id, agy_id}
    assert launches(path) == initial_launches

    result = pi.tool(CREATE_AGENT, config)
    claude_id = result["agent_id"]
    assert result == {"agent_id": claude_id, "state": "created"}
    assert request(path, LIST).agent(claude_id).compact_threshold == 250_000
    assert pi.agents(pi_id).keys() == {pi_id, agy_id, claude_id}
    claude = Mcp(path, len(initial_launches), "claude")
    claude.initialize()
    assert claude.agents(claude_id)[claude_id] == {
        "agent_id": claude_id, "name": "Claude", **CLAUDE, "provider": "anthropic", "state": "idle",
        "parent_id": pi_id,
    }
    return claude, claude_id


def check_reload(app, log, work, active, pi, pi_id, claude, claude_id):
    path = work / "build"
    assert request(path, PROMPT, claude_id, prompt=CLAUDE_HOLD.encode()).ok
    wait_for(app, path / "chat-held", "ready")
    texts = ["First line\nSender name: not the actual sender"]
    texts += [f"Deferred {index}" for index in range(1, QUEUE_LIMIT)]
    ids = [queue(pi, claude_id, text) for text in texts]
    assert ids == sorted(set(ids))
    pi.tool(SEND, {"agent_id": claude_id, "message": "Queue overflow"}, error=True)
    expected = [peer_prompt(id, pi_id, "Pi", text).encode() for id, text in zip(ids, texts)]
    header = work / STATE_VERSION
    original = header.read_bytes()
    incompatible, n = re.subn(rb"(?m)^(#define AGENT_MANAGER_STATE_VERSION )(\d+)u$",
                              lambda match: match[1] + str(int(match[2]) + 1).encode() + b"u", original)
    assert n == 1
    initial_launches = launches(path)
    publish(header, incompatible)
    rejected_at = wait_for(app, log, f"{CHAT_FIXTURE}: New module rejected live state", start=active)
    assert f"{CHAT_FIXTURE}: Activated generation 2" not in log.read_text()
    assert claude.agents(claude_id)[claude_id]["state"] == "active"
    assert pi.agents(pi_id)[pi_id]["state"] == "idle"
    assert expected[0] not in request(path, GET, claude_id).transcript
    # Keep one HTTP request open with an incomplete JSON body as the module swaps.
    frame = {"jsonrpc": "2.0", "id": next(pi.ids), "method": "tools/call",
             "params": {"name": LIST_AGENTS, "arguments": {}}}
    payload = json.dumps(frame).encode()
    headers = {"Content-Type": "application/json", "Authorization": pi.authorization}
    # Hold the compiler after linking. A slow build must not consume the HTTP request deadline.
    gate = path / HOLD_BUILD
    gate.touch()
    try:
        publish(header, original)
        wait_for(app, path / BUILD_HELD, "ready")
        with pi.open_post(len(payload), headers) as connection:
            connection.send(payload[:-1])
            request(path, LIST)  # The old module pumps HTTP before answering the mailbox.
            gate.unlink()
            wait_for(app, log, f"{CHAT_FIXTURE}: Activated generation 3", start=rejected_at)
            connection.send(payload[-1:])
            response = connection.getresponse()
            assert response.status == 200
            result = json.loads(response.read())
            assert result["id"] == frame["id"]
            assert result["result"]["structuredContent"]["self_id"] == pi_id
    finally:
        gate.unlink(missing_ok=True)
    assert claude.agents(claude_id)[claude_id]["state"] == "active"
    assert pi.agents(pi_id)[pi_id]["state"] == "idle"
    before = pi.agents(pi_id)[claude_id]
    pi.tool(EDIT_AGENT, {"agent_id": claude_id, "name": "Must not change", "thinking": "high"}, error=True)
    assert pi.agents(pi_id)[claude_id] == before
    edit(claude, claude_id, name="  Busy Claude  ")
    assert pi.agents(pi_id)[claude_id] == before | {"name": "Busy Claude"}
    edit(pi, claude_id, name="Claude", provider="anthropic", thinking="max")
    assert claude.agents(claude_id)[claude_id] == before
    assert launches(path) == initial_launches
    assert expected[0] not in request(path, GET, claude_id).transcript
    (path / "chat-release").touch()
    answers = [f"claude turn {turn}: ".encode() + prompt for turn, prompt in enumerate(expected, 2)]
    until(lambda: completed(path, claude_id, answers[-1]), "queued peer messages after reload")
    transcript = request(path, GET, claude_id).transcript
    assert all(transcript.count(answer) == 1 for answer in answers)
    assert b"Queue overflow" not in transcript
    return ids[0]


def check_queue(path, pi, pi_id, claude, claude_id, reply_to):
    assert request(path, PROMPT, pi_id, prompt=PI_HOLD.encode()).ok
    reply = "x" * 4095 + "!"
    first = queue(claude, pi_id, reply, reply_to=reply_to)
    expected = [["prompt", PI_HOLD], ["steer", peer_prompt(first, claude_id, "Claude", reply, reply_to)]]
    input_log = path / f"mcp-input-{pi.pid}.jsonl"

    def inputs():
        return [json.loads(line) for line in input_log.read_text().splitlines()]

    until(lambda: input_log.exists() and len(inputs()) >= 2, "one Pi steer")
    assert inputs() == expected
    text = "Wait for idle"
    deferred_id = queue(claude, pi_id, text)
    assert deferred_id > first
    deferred = peer_prompt(deferred_id, claude_id, "Claude", text)
    assert pi.agents(pi_id)[pi_id]["state"] == "active"
    assert deferred.encode() not in request(path, GET, pi_id).transcript
    (path / "mcp-release").touch()
    until(lambda: completed(path, pi_id, deferred.encode()), "Pi queue drains after idle")
    assert inputs() == expected + [["prompt", deferred]]


def check_questions(app, log, path, pi, pi_id, child, child_id):
    long_question = "Which items? " + "Details of the items. " * 200 + "End."
    questions = {"questions": [
        {"question": long_question, "options": ["Alpha", "Beta" * 60], "allowMultiple": True},
        {"question": "Any notes?"},
    ]}
    denied = child.post("tools/call", {"name": ASK_USER, "arguments": questions})["result"]
    assert denied["isError"] and "parent agent" in denied["content"][0]["text"]
    assert child.agents(child_id)[child_id]["parent_id"] == pi_id
    assert request(path, PROMPT, pi_id, prompt=PI_HOLD.encode()).ok
    pending = pi.tool(ASK_USER, questions)
    qid = pending["question_id"]
    assert pending == {"question_id": qid, "state": "waiting_for_user"}
    until(lambda: not request(path, GET, pi_id).agent(pi_id).busy, "question ends the turn")
    waiting = request(path, GET, pi_id)
    assert waiting.agent(pi_id).waiting and waiting.question.id == qid and waiting.question.count == 2
    assert waiting.question.texts == [long_question.encode(), b"Any notes?"]
    assert pi.agents(pi_id)[pi_id]["state"] == "waiting_for_user"
    assert not request(path, PROMPT, pi_id, prompt=b"Cannot interrupt question").ok
    pi.tool(ASK_USER, questions, error=True)
    serial = queue(child, pi_id, "Peer waits behind the question")
    message = peer_prompt(serial, child_id, "Claude", "Peer waits behind the question").encode()
    send(app, f"reload {CHAT_FIXTURE}\n")
    wait_for(app, log, f"{CHAT_FIXTURE}: Activated generation 4")
    reloaded = request(path, GET, pi_id)
    assert reloaded.question.id == qid and message not in reloaded.transcript
    assert not request(path, ANSWER, pi_id, question_id=qid).ok
    note = b"Keep both.\n" + b"Long answer line.\n" * 400 + b"Last line."
    answers = (QuestionAnswer * 3)(QuestionAnswer(3), QuestionAnswer(text=note))
    assert not request(path, ANSWER, pi_id, question_id=qid + 1, answers=answers).ok
    assert request(path, ANSWER, pi_id, question_id=qid, answers=answers).ok
    until(lambda: completed(path, pi_id, message), "queued peer message after the answer")
    result = request(path, GET, pi_id)
    assert not result.question.id and not result.agent(pi_id).waiting
    assert long_question.encode() in result.transcript
    assert b"Selected: Alpha\nSelected: " + b"Beta" * 60 in result.transcript
    assert result.transcript.index(b"Typed answer: " + note) < result.transcript.index(message)

    assert request(path, PROMPT, pi_id, prompt=PI_HOLD.encode()).ok
    again = pi.tool(ASK_USER, {"questions": [{"question": "Dismiss me?"}]})["question_id"]
    until(lambda: not request(path, GET, pi_id).agent(pi_id).busy, "second question ends turn")
    assert request(path, DISMISS_QUESTION, pi_id, question_id=again).ok
    until(lambda: completed(path, pi_id, b"The user dismissed the question"), "dismissal reaches agent")

    oversized = request(path, PROMPT, pi_id, prompt=b"/" * (4 * 1024 * 1024))
    assert not oversized.ok and b"too large" in oversized.status and oversized.agent(pi_id).running
    long_prompt = b"Long prompt line.\n" * 400 + b"End of long prompt."
    assert request(path, PROMPT, pi_id, prompt=long_prompt).ok
    until(lambda: completed(path, pi_id, b": " + long_prompt), "long prompt reaches agent")


def check_background(path, work, pi, pi_id, claude, claude_id, agy, agy_id):
    def start(program, *args, **options):
        return pi.tool(BACKGROUND_START, {"argv": [sys.executable, "-c", program, *args], **options})

    def output(job):
        return pi.tool(BACKGROUND_OUTPUT, {"job_id": job})

    def notice(job, result):
        return f"Clanker background job #{job} {result}".encode()

    def woke(job, result):
        message = notice(job, result)
        title = f"Background job #{job}: ".encode()
        until(lambda: completed(path, pi_id, title), message)
        transcript = request(path, GET, pi_id).transcript
        assert transcript.count(title) == 1
        assert b"\x1eBackground: " + message not in transcript
        assert b": " + message in transcript  # The fake harness replied to the follow-up.
        return transcript

    assert pi.tool(BACKGROUND_LIST, {}) == {"jobs": []}
    program = ("import os, sys, time; from pathlib import Path\n"
               "print(os.getcwd(), repr(sys.argv[1:]), flush=True)\n"
               "while not Path('bg-release').exists(): time.sleep(0.01)\n"
               "print('private command output', file=sys.stderr); sys.exit(7)")
    result = start(program, "", "spaces and ; literal", timeout_seconds=30)
    job = result["job_id"]
    assert result["state"] == "running"
    until(lambda: str(work) in output(job)["output"], "working directory and live output")
    assert "['', 'spaces and ; literal']" in output(job)["output"]
    idle = request(path, GET, pi_id).agent(pi_id)
    assert not idle.busy and idle.background_active == 1, "idle agent reports its running job"
    assert claude.tool(BACKGROUND_LIST, {}) == {"jobs": []}
    claude.tool(BACKGROUND_OUTPUT, {"job_id": job}, error=True)
    claude.tool(BACKGROUND_STOP, {"job_id": job}, error=True)
    running_error = pi.tool(BACKGROUND_DELETE, {"job_id": job}, error=True)
    assert "still running" in running_error
    assert output(job)["state"] == "running"
    assert request(path, PROMPT, pi_id, prompt=b"Wait for cancellation").ok
    until(lambda: b"Partial answer" in request(path, GET, pi_id).transcript, "held foreground turn")
    (work / "bg-release").touch()
    until(lambda: output(job)["state"] == "exited", "nonzero exit")
    assert output(job)["exit_code"] == 7 and "private command output" in output(job)["output"]
    assert notice(job, "exited") not in request(path, GET, pi_id).transcript
    assert request(path, CANCEL, pi_id).ok
    transcript = woke(job, "exited (exit code 7)")
    assert request(path, GET, pi_id).agent(pi_id).background_active == 0
    assert b"Background job [Failed]" in transcript and b'"output":"Exit code 7"' in transcript
    assert b"private command output" not in transcript
    claude.tool(BACKGROUND_DELETE, {"job_id": job}, error=True)
    assert pi.tool(BACKGROUND_DELETE, {"job_id": job}) == {"job_id": job, "deleted": True}
    assert job not in [item["job_id"] for item in pi.tool(BACKGROUND_LIST, {})["jobs"]]
    assert "was removed" in pi.tool(BACKGROUND_OUTPUT, {"job_id": job}, error=True)
    assert "was removed" in pi.tool(BACKGROUND_DELETE, {"job_id": job}, error=True)
    assert "not found" in pi.tool(BACKGROUND_DELETE, {"job_id": 999}, error=True)

    timeout = start("import time; time.sleep(60)", timeout_seconds=1)["job_id"]
    woke(timeout, "timed_out")
    assert output(timeout)["state"] == "timed_out"
    cancelled = start("import time; time.sleep(60)")["job_id"]
    assert pi.tool(BACKGROUND_STOP, {"job_id": cancelled})["state"] in ("cancelling", "cancelled")
    woke(cancelled, "cancelled")
    assert output(cancelled)["state"] == "cancelled"

    large = start("import sys; sys.stdout.buffer.write(b'x' * 32768 + b'\\xffTail\\n')")["job_id"]
    woke(large, "exited (exit code 0)")
    assert output(large)["truncated"] and output(large)["output"].endswith("\ufffdTail\n")
    failed = pi.tool(BACKGROUND_START, {"argv": [str(work / "not-an-executable")]})
    assert failed["state"] == "failed" and "Could not start" in output(failed["job_id"])["error"]
    assert notice(failed["job_id"], "failed") not in request(path, GET, pi_id).transcript

    sleeping = [start("import time; time.sleep(60)")["job_id"] for _ in range(4)]
    start_args = {"argv": [sys.executable, "-c", "print('other pool')"]}
    pi.tool(BACKGROUND_START, start_args, error=True)
    for other, owner in ((claude, claude_id), (agy, agy_id)):
        result = other.tool(BACKGROUND_START, start_args)
        assert result["job_id"] == 1
        until(lambda: completed(path, owner, b"Background job #1: "),
              f"agent {owner} wakes with its own job ID")
        assert other.tool(BACKGROUND_OUTPUT, {"job_id": 1})["output"] == "other pool\n"
    for job in sleeping:
        pi.tool(BACKGROUND_STOP, {"job_id": job})
    for job in sleeping:
        woke(job, "cancelled")


def test_mcp(work, display, state_home):
    env = os.environ | {
        "XDG_STATE_HOME": str(state_home),
        "DISPLAY": f":{display}", "XDG_SESSION_TYPE": "x11", "LIBGL_ALWAYS_SOFTWARE": "1",
        "PATH": f"{work / 'fake-bin'}:{os.environ['PATH']}",
        "CLANKER_MCP_URL": "invalid-inherited-url", "CLANKER_MCP_AUTHORIZATION": "invalid-inherited-auth",
    }
    env.pop("WAYLAND_DISPLAY", None)
    log = work / "app.log"
    path = work / "build"
    with log.open("wb") as output, subprocess.Popen(
        ["./build/linker"], cwd=work, env=env, stdin=subprocess.PIPE, stdout=output, stderr=output,
    ) as app:
        try:
            wait_for(app, log, "Ready:")
            shutil.copyfile(FIXTURES / BUILD_GATE, work / BUILD_GATE)
            register_chat(app, work, CHAT_FIXTURE, compiler_prefix=("sh", BUILD_GATE))
            active = wait_for(app, log, f"{CHAT_FIXTURE}: Activated generation 1")
            result = request(path, CREATE, name=b"Pi", provider=b"pi", model=b"test/gpt", thinking=b"minimal")
            assert result.ok
            pi_id = result.id
            pi = Mcp(path, 0, "pi")
            pi.initialize()
            check_transport(pi)
            for auth in (None, pi.authorization.removeprefix("Bearer "),
                         pi.authorization[:-1] + ("b" if pi.authorization.endswith("a") else "a")):
                pi.post("tools/list", {}, authorization=auth, status=401)
            assert pi.agents(pi_id) == {pi_id: {
                "agent_id": pi_id, "name": "Pi", **PI, "provider": "test", "state": "idle",
            }}

            result = pi.tool(CREATE_AGENT, {"name": "AGY", **AGY})
            agy_id = result["agent_id"]
            assert result == {"agent_id": agy_id, "state": "created"}
            assert request(path, LIST).agent(agy_id).compact_threshold == 250_000
            agy = Mcp(path, 1, "agy")
            agy.initialize()
            agy.post("notifications/roots/list_changed", {}, notification=True, status=202)
            check_schema(pi, pi_id, agy_id)
            check_todo_validation(pi)
            assert pi.agents(pi_id).keys() == {pi_id, agy_id}
            assert request(path, GET, agy_id).transcript == b""
            assert agy.agents(agy_id)[agy_id] == {
                "agent_id": agy_id, "name": "AGY", **AGY, "provider": "google", "state": "idle",
                "parent_id": pi_id,
            }
            claude, claude_id = create_claude(path, pi, pi_id, agy_id)
            assert pi.url == agy.url == claude.url
            assert len({pi.authorization, agy.authorization, claude.authorization}) == 3

            first = check_reload(app, log, work, active, pi, pi_id, claude, claude_id)
            check_queue(path, pi, pi_id, claude, claude_id, first)
            check_questions(app, log, path, pi, pi_id, claude, claude_id)

            before_compact = request(path, GET, pi_id).transcript
            assert request(path, COMPACT, pi_id, prompt=b"Hold compaction").status == b"Compacting"
            wait_for(app, path / "pi-compact-held", "ready")
            queued = queue(claude, pi_id, "After compaction")
            message = peer_prompt(queued, claude_id, "Claude", "After compaction").encode()
            pending = request(path, GET, pi_id).transcript
            assert pending.startswith(before_compact) and COMPACTION_RUNNING in pending[len(before_compact):]
            assert b"After compaction" not in pending[len(before_compact):]
            assert not request(path, PROMPT, pi_id, prompt=b"Do not start this prompt").ok
            assert not request(path, COMPACT, pi_id).ok
            (path / "pi-compact-release").touch()
            until(lambda: completed(path, pi_id, message), "queued peer message after compaction")
            transcript = request(path, GET, pi_id).transcript
            assert transcript.startswith(before_compact) and b"/compact" not in transcript
            assert transcript.index(COMPACTION_DONE, len(before_compact)) < transcript.index(b"After compaction", len(before_compact))

            check_background(path, work, pi, pi_id, claude, claude_id, agy, agy_id)

            job = agy.tool(BACKGROUND_START, {"argv": [sys.executable, "-c",
                "import os, time; print(os.getpid(), flush=True); time.sleep(60)"]})["job_id"]
            job_pid = int(until(lambda: agy.tool(BACKGROUND_OUTPUT, {"job_id": job})["output"], "job PID"))
            assert request(path, PROMPT, agy_id, prompt=b"Wait for cancellation").agent(agy_id).busy
            queue(pi, agy_id, "Discard on deletion")
            assert not request(path, DELETE, agy_id).ok
            assert agy.agents(agy_id)[agy_id]["state"] == "active"
            assert pi.tool(DELETE_AGENT, {"agent_id": agy_id}) == {"agent_id": agy_id, "state": "deleted"}
            agy.revoked()
            try:
                os.kill(job_pid, 0)
            except ProcessLookupError:
                pass
            else:
                raise AssertionError("Deleted agent's background process was not reaped")
            assert request(path, PROMPT, pi_id, prompt=PI_EXIT.encode()).ok
            until(lambda: claude.agents(claude_id)[pi_id]["state"] == "stopped", "Pi process exit")
            pi.revoked()
            assert claude.agents(claude_id).keys() == {pi_id, claude_id}

            for index, config, model in (
                (3, PI | {"provider": "test", "model_id": "other-gpt", "thinking": "high"}, "test/other-gpt"),
                (4, PI, "test/gpt"),
            ):
                name = f"Pi {index}"
                result = claude.tool(CREATE_AGENT, {"name": name, **config})
                created_id = result["agent_id"]
                assert result == {"agent_id": created_id, "state": "created"}
                assert request(path, LIST).agent(created_id).compact_threshold == 250_000
                created = Mcp(path, index, "pi")
                created.initialize()
                assert created.url == pi.url and created.authorization != pi.authorization
                assert created.agents(created_id)[created_id] == {
                    "agent_id": created_id, "name": name, **config, "provider": "test", "model_id": model,
                    "state": "idle", "parent_id": claude_id,
                }

            initial_launches = launches(path)
            before = claude.agents(claude_id)[pi_id]
            edit(claude, pi_id)
            assert claude.agents(claude_id)[pi_id] == before
            edit(claude, pi_id, provider="other")
            assert claude.agents(claude_id)[pi_id] == before | {"provider": "other", "model_id": "other/gpt"}
            edit(claude, pi_id, model_id="other-gpt")
            assert claude.agents(claude_id)[pi_id] == before | {"provider": "other", "model_id": "other/other-gpt"}
            edit(claude, pi_id, model_id="test/gpt")
            assert claude.agents(claude_id)[pi_id] == before
            assert launches(path) == initial_launches

            transcript = request(path, GET, claude_id).transcript
            assert transcript
            assert request(path, GET, pi_id).selected == pi_id
            edit(created, claude_id, harness="pi", model_id="other-gpt", provider="test", thinking="high")
            assert request(path, LIST).selected == pi_id
            claude.revoked()
            restarted = Mcp(path, len(initial_launches), "pi")
            restarted.initialize()
            assert restarted.url == claude.url and restarted.authorization != claude.authorization
            assert restarted.agents(claude_id)[claude_id] == {
                "agent_id": claude_id, "name": "Claude", "harness": "pi", "provider": "test",
                "model_id": "test/other-gpt", "thinking": "high", "state": "idle", "parent_id": pi_id,
            }
            assert request(path, GET, claude_id).transcript == b""  # Another harness starts empty.
            send(app, f"unregister {CHAT_FIXTURE}\n")
            wait_for(app, log, f"{CHAT_FIXTURE}: Unregistered")
            key = sha256(os.fsencode(work.resolve())).hexdigest()
            saved = json.loads((state_home / "clanker" / key / "agents.json").read_bytes())["agents"]
            parents = {entry["id"]: entry["parentId"] for entry in saved}
            assert parents[pi_id] == 0 and parents[claude_id] == pi_id and parents[created_id] == claude_id
        except AssertionError as error:
            error.add_note(log.read_text(errors="replace"))
            raise
        finally:
            (path / "chat-release").touch()
            (path / "mcp-release").touch()
            (path / "pi-compact-release").touch()
            if app.poll() is None:
                app.terminate()
            app.wait(timeout=5)


def check_todo_validation(client):
    title = "\u00e9" * 128
    task = client.tool(TODO_CREATE, {"title": title})
    assert task["title"] == title
    original = client.tool(TODO_GET, {"id": task["id"]})
    limit = "Invalid title: use at most 256 UTF-8 bytes."
    invalid_fields = (
        ({"title": "x" * 257}, limit),
        ({"title": title + "\u00e9"}, limit),
        ({"title": " "}, "Invalid title: the text is empty."),
        ({"title": "Two\nlines"}, "Invalid title: use one line without control characters."),
        ({"title": "Embedded\0NUL"}, "Invalid title: use a string without NUL characters."),
        ({"description": "Embedded\0NUL"}, "Invalid description: use a string without NUL characters."),
        ({"description": "Bad\x01control"},
         "Invalid description: the only control characters allowed are newline, carriage return, and tab."),
        ({"status": "done"}, "Invalid status: use pending, in_progress, completed, blocked, or cancelled."),
        ({"assigned_to": "x"}, "Invalid assigned_to: use the ID of an agent, or null."),
    )
    for fields, message in invalid_fields:
        assert client.tool(TODO_CREATE, {"title": "Rejected", **fields}, error=True) == message
        assert client.tool(TODO_UPDATE, {"id": task["id"], **fields}, error=True) == message
    assert client.tool(TODO_CREATE, {}, error=True) == "Missing title."
    assert client.tool(TODO_CREATE, {"title": title, "parent_id": 0}, error=True) == (
        "Invalid parent_id: use the ID of a to-do.")
    assert client.tool(TODO_UPDATE, {"title": title}, error=True) == "Missing id."
    assert client.tool(TODO_UPDATE, {"id": task["id"]}, error=True) == "Supply at least one field to update."
    assert client.tool(TODO_GET, {"id": task["id"]}) == original
    updated = client.tool(TODO_UPDATE, {"id": task["id"], "title": "x" * 256})
    assert updated["title"] == "x" * 256
    assert [entry["id"] for entry in client.tool(TODO_LIST, {})["tasks"]] == [task["id"]]
    client.tool(TODO_DELETE, {"id": task["id"]})


def main():
    with chat_window() as (work, display, state_home):
        test_mcp(work, display, state_home)
    print("PASS: offline MCP launch, auth, schema, questions, hierarchy, queue, background jobs, edit, deletion, and reload")


if __name__ == "__main__":
    main()
