#!/usr/bin/env python3
"""Stand in for the harness CLIs without credentials or remote network access."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
from urllib.parse import urlsplit
from urllib.request import Request, urlopen
from uuid import UUID, uuid4


name = Path(sys.argv[0]).name
turn = 0
held = None
queued = []
HOLD_PROMPTS = ("Wait for cancellation", "Wait for steering", "Delay cancellation")
PARTIAL = {"type": "text", "text": "Partial answer"}
BUILD = Path("build")
# Pi takes these steers too late, or not at all. A queued one stays in its queue until the next prompt.
STEER_LATE = "Queue after the turn"
STEER_LATE_FILE = BUILD / "pi-steer-late"  # Each steer is late while this file exists.
STEER_REJECT = "Reject steering"
STEER_REJECT_LATE = "Reject after the turn"
CLI_LAUNCH_LOG = BUILD / "chat-cli-launches"
PID = os.getpid()
MCP_URL = "CLANKER_MCP_URL"
MCP_AUTH = "CLANKER_MCP_AUTHORIZATION"
AUTHORIZATION = "Authorization"
MCP_EXTENSION = Path(__file__).resolve().parents[1] / "modules/agent/agent-mcp.ts"
AGY_POLICY = MCP_EXTENSION.parent / "agy-policy/linux"
MCP_HOLD = "Hold for MCP steering"
# Pi streams a long reply: STREAM_DELTAS text deltas, STREAM_DELAY seconds apart.
STREAM_PROMPT = "Stream a long reply"
STREAM_DELTAS = 4000
STREAM_DELAY = 0.03
MCP_EXIT = "Exit for MCP revocation"
OFFICE_FAIL_TURN = "Fail this Office turn"
OFFICE_DELAYED_FAIL = "Wait before failing this Office turn"
OFFICE_FAIL_DETAIL = "Test provider error"
OFFICE_EMPTY_TURN = "End an Office turn without an answer"
MCP_RELEASE = BUILD / "mcp-release"
RELOAD_HOLD_SECONDS = 45
# A new Copilot session waits for release while the hold file exists, then fails if asked.
OPEN_HOLD = BUILD / "copilot-open-hold"
OPEN_RELEASE = BUILD / "copilot-open-release"
OPEN_FAIL = BUILD / "copilot-open-fail"
SESSIONS = BUILD / "fake-provider-sessions"
SESSIONS.mkdir(exist_ok=True)
session = None
resume = False
credential = None
mcp_url = None
codex_thread_id = None
codex_turn_id = None
codex_fork = None


def clanker_call(tool, arguments):
    payload = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": tool, "arguments": arguments}}
    headers = {AUTHORIZATION: credential, "Content-Type": "application/json"}
    with urlopen(Request(mcp_url, json.dumps(payload).encode(), headers), timeout=5) as response:
        return json.load(response)["result"]


def share_results(prompt, start, end):
    """Call the tools that the Office shows as cards. The prompt ends with a file.

    A harness can report a call before or after its effect, so the file is attached both ways."""
    prefix = "Share results of "
    if not prompt.startswith(prefix):
        return
    path = prompt.removeprefix(prefix)
    for id, tool, args in (("skills", "list_skills", {}), ("team", "list_agents", {}), ("file", "attach_files", {"paths": [path]}),
                           ("job", "background_start", {"argv": ["sh", "-c", "exit 3"]}), ("jobs", "background_list", {})):
        start(f"share-{id}", tool, args)
        end(f"share-{id}", tool, args, clanker_call(tool, args))
    result = clanker_call("preview_file", {"path": path})
    start("share-late", "preview_file", {"path": path})
    end("share-late", "preview_file", {"path": path}, result)


def option(flag):
    assert sys.argv.count(flag) == 1
    return sys.argv[sys.argv.index(flag) + 1]


def record_mcp(url, authorization):
    global credential, mcp_url
    credential, mcp_url = authorization, url
    parsed = urlsplit(url)
    assert parsed.scheme == "http" and parsed.hostname == "127.0.0.1" and parsed.port
    assert parsed.path == "/mcp" and not (parsed.query or parsed.fragment or parsed.username)
    assert re.fullmatch(r"Bearer [0-9a-f]{64}", authorization)
    path = BUILD / f"mcp-launch-{PID}.json"
    staged = path.with_suffix(".tmp")
    staged.write_text(json.dumps({"url": url, "authorization": authorization}))
    staged.replace(path)


def record_input(command, message):
    with (BUILD / f"mcp-input-{PID}.jsonl").open("a") as log:
        log.write(json.dumps([command, message]) + "\n")


def open_session(id, reopening):
    global session, turn
    assert str(UUID(id)) == id
    path = SESSIONS / f"{name}-{id}"
    with (BUILD / f"session-open-{PID}.json").open("w") as log:
        json.dump({"session": id, "resume": reopening}, log)
    if reopening:
        if not path.exists():
            return False
        turn = int(path.read_text())
    elif name != "copilot":
        with path.open("x") as output:
            output.write("0")
    session = path
    return True


def send(**message):
    print(json.dumps(message), flush=True)


def answer_fork(source, prompt):
    """The text of one answer from a copy of a session. The source session file does not change."""
    turns = (SESSIONS / f"{name}-{source}").read_text() if source else "transcript"
    (BUILD / f"fork-{PID}.json").write_text(json.dumps({"name": name, "source": source, "prompt": prompt}))
    if "Hold the fork" in prompt:
        wait_for_file(BUILD / "fork-release", timeout=30)
    if "Fail the fork" in prompt:
        sys.exit(1)
    return "" if "Empty fork answer" in prompt else f"{name} fork after {turns}"


def run_fork():
    """A temporary copy of a session: one question, no MCP server, and no permissions. Codex forks in its main loop."""
    assert MCP_URL not in os.environ and "clanker" not in " ".join(sys.argv[1:]).replace(str(AGY_POLICY), "")
    if name == "claude":
        source = option("--resume")
        assert option("--tools") == "" and "--no-session-persistence" in sys.argv and "--strict-mcp-config" in sys.argv
        assert not {"--mcp-config", "--dangerously-skip-permissions", "--session-id"} & set(sys.argv)
        assert (option("--model"), option("--effort")) == ("test-opus", "max")
        for line in sys.stdin:
            request = json.loads(line)
            if request["type"] == "control_request":
                send(type="control_response", response={"request_id": request["request_id"], "subtype": "success",
                                                         "response": {"totalTokens": 1, "maxTokens": 200000}})
                continue
            text = answer_fork(source, request["message"]["content"])
            if text:
                send(type="assistant", message={"content": [{"type": "text", "text": "Discarded first message"}]})
                send(type="assistant", message={"content": [{"type": "text", "text": text}]})
            send(type="result", subtype="success", result=text, is_error=False)
    elif name == "pi":
        source, id = option("--fork"), option("--session-id")
        assert "--no-tools" in sys.argv and not {"-e", "--session", "--no-session"} & set(sys.argv)
        copy = SESSIONS / f"copy_{id}.jsonl"
        copy.write_text("Pi keeps a file for the copy")
        for line in sys.stdin:
            request = json.loads(line)
            if request["type"] == "prompt":
                text = answer_fork(source, request["message"])
                send(type="response", command="prompt", success=True)
                send(type="message_end", message={"role": "assistant", "content": [{"type": "text", "text": text}] if text else []})
                send(type="agent_settled", aborted=False)
                continue
            data = {"get_state": {"sessionId": id, "sessionFile": str(copy.absolute())},
                    "get_session_stats": {"tokens": {"total": 1}, "contextUsage": {"tokens": 1, "contextWindow": 300000}}}
            send(type="response", id=request["id"], command=request["type"], success=True, data=data[request["type"]])
    else:
        expected = {"agy": ["acp", "--stdio", "--sandbox=false", "--add-dir", str(AGY_POLICY)],
                    "copilot": ["--acp", "--stdio", "--model", "auto"]}[name]
        assert sys.argv[1:] == expected, sys.argv
        id, source = str(uuid4()), None
        for line in sys.stdin:
            request = json.loads(line)
            method, params, result = request["method"], request["params"], {}
            if method == "initialize":
                capabilities = {"close": {}} | ({"fork": {}} if name == "agy" else {})
                result = {"protocolVersion": 1, "agentCapabilities": {"sessionCapabilities": capabilities}}
            elif method in ("session/fork", "session/new"):
                assert method == ("session/fork" if name == "agy" else "session/new")
                assert params["mcpServers"] == [] and Path(params["cwd"]) == Path.cwd()
                source = params.get("sessionId")
                result = {"sessionId": id}
            elif method == "session/set_config_option":
                result = {"configOptions": [{"id": params["configId"], "currentValue": params["value"]}]}
            elif method == "session/prompt":
                assert params["sessionId"] == id
                send(jsonrpc="2.0", id="permission", method="session/request_permission", params={
                    "sessionId": id, "options": [{"optionId": "yes", "kind": "allow_once"}, {"optionId": "no", "kind": "reject_once"}]})
                outcome = json.loads(sys.stdin.readline())["result"]["outcome"]
                assert outcome == {"outcome": "selected", "optionId": "no"}
                send(jsonrpc="2.0", method="session/update", params={"sessionId": id, "update": {
                    "sessionUpdate": "agent_message_chunk",
                    "content": {"type": "text", "text": answer_fork(source, params["prompt"][0]["text"])},
                }})
                result = {"stopReason": "end_turn"}
            else:
                assert method == "session/close" and params["sessionId"] == id, request
                (BUILD / f"fork-closed-{PID}").touch()
            send(jsonrpc="2.0", id=request["id"], result=result)


def wait_for_file(path, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if Path(path).exists():
            return
        time.sleep(0.02)
    raise AssertionError(f"Chat turn was not released: {path}")


FORK = {"claude": "--fork-session" in sys.argv, "pi": "--fork" in sys.argv, "codex": False,
        "agy": "--dangerously-skip-permissions" not in sys.argv, "copilot": "--allow-all-tools" not in sys.argv}
if FORK[name]:
    run_fork()
    sys.exit()

with CLI_LAUNCH_LOG.open("a") as log:
    log.write(f"{name} {PID}\n")

if name == "claude":
    assert sys.argv.count("--strict-mcp-config") == 1
    assert set(option("--disallowed-tools").split(",")) == {
        "AskUserQuestion", "Agent", "TeamCreate", "SendMessage", "Workflow", "Skill", "Monitor",
    }
    assert os.environ["CLAUDE_CODE_DISABLE_BACKGROUND_TASKS"] == "1"
    assert os.environ["CLAUDE_CODE_DISABLE_AGENT_VIEW"] == "1"
    config = json.loads(option("--mcp-config"))
    assert config.keys() == {"mcpServers"} and config["mcpServers"].keys() == {"clanker"}
    server = config["mcpServers"]["clanker"]
    assert server.keys() == {"type", "url", "headers"} and server["type"] == "http"
    assert server["headers"].keys() == {AUTHORIZATION}
    record_mcp(server["url"], server["headers"][AUTHORIZATION])
elif name == "pi":
    assert sys.argv.count("--no-extensions") == 1 and "--no-session" not in sys.argv
    extensions = [sys.argv[i + 1] for i, arg in enumerate(sys.argv) if arg == "-e"]
    assert extensions == ["builtin:mcp", str(MCP_EXTENSION)] and MCP_EXTENSION.is_file()
    record_mcp(os.environ[MCP_URL], os.environ[MCP_AUTH])
elif name == "agy":
    assert sys.argv[1:] == ["acp", "--stdio", "--sandbox=false", "--dangerously-skip-permissions",
                            "--add-dir", str(AGY_POLICY)]
    policy = json.loads((AGY_POLICY / ".agents/hooks.json").read_text())
    gate, = policy["clanker-delegation"]["PreToolUse"]
    for tool in ("invoke_subagent", "start_subagent", "define_subagent", "manage_subagents",
                 "send_message", "run_workflow", "swarm"):
        assert re.fullmatch(gate["matcher"], tool)
    for tool in ("call_mcp_tool", "mcp_clanker_create_agent", "mcp_clanker_send_message", "run_command"):
        assert not re.fullmatch(gate["matcher"], tool)
    handler, = gate["hooks"]
    assert handler["type"] == "command"
    decision = subprocess.check_output(handler["command"], shell=True)
    assert json.loads(decision)["decision"] == "deny"

if name in ("pi", "claude"):
    resume_flag = {"pi": "--session", "claude": "--resume"}[name]
    resume = resume_flag in sys.argv
    assert resume != ("--session-id" in sys.argv)
    session_id = option(resume_flag if resume else "--session-id")
    if not open_session(session_id, resume) and name == "claude":
        send(type="result", subtype="error_during_execution", is_error=True, errors=["Session not found"])
        sys.exit(1)


def reply(prompt):
    global turn
    turn += 1
    session.write_text(str(turn))
    session.with_suffix(".compacted").unlink(missing_ok=True)
    return f"{name} turn {turn}: {prompt}"


for line in sys.stdin:
    request = json.loads(line)
    if name == "claude":
        assert "--dangerously-skip-permissions" in sys.argv
        assert "--permission-mode" not in sys.argv
        assert sys.argv[sys.argv.index("--model") + 1] == "test-opus"
        assert sys.argv[sys.argv.index("--effort") + 1] == "max"
        if request["type"] == "control_request":
            if request["request"]["subtype"] == "get_context_usage":
                used = 100 if session.with_suffix(".compacted").exists() else turn * 100 + 60
                send(type="control_response", response={"request_id": request["request_id"], "subtype": "success",
                                                         "response": {"totalTokens": used, "maxTokens": 200000}})
                continue
            assert held and request["request"]["subtype"] == "interrupt"
            send(type="control_response", response={"request_id": request["request_id"], "subtype": "success"})
            send(type="result", subtype="error_during_execution", is_error=True, terminal_reason="aborted_streaming")
            held = None
            continue
        assert request["type"] == "user" and not held
        prompt = request["message"]["content"]
        record_input("prompt", prompt)
        if prompt in (OFFICE_FAIL_TURN, OFFICE_DELAYED_FAIL):
            if prompt == OFFICE_DELAYED_FAIL:
                send(type="assistant", message={"content": [PARTIAL]})
                wait_for_file(BUILD / "office-release-failure")
            send(type="result", subtype="error_during_execution", is_error=True, errors=[OFFICE_FAIL_DETAIL])
            continue
        if prompt == "/compact" or prompt.startswith("/compact "):
            if turn:
                session.with_suffix(".compacted").touch()
                send(type="system", subtype="compact_boundary")
                result = "Compacted"
            else:
                result = "Error: No messages to compact"
            send(type="result", subtype="success", result=result, is_error=False)
            continue
        if prompt == "Hold with private text":
            held = prompt
            send(type="assistant", message={"content": [PARTIAL, {"type": "text", "text": credential}]})
            continue
        if prompt in HOLD_PROMPTS:
            held = prompt
            send(type="assistant", message={"content": [PARTIAL]})
            continue
        content = [{"type": "tool_use", "id": "claude-read", "name": "Read", "input": {"path": "notes.txt"}}]
        if prompt in ("First message", "Hold while UI reloads"):
            send(type="stream_event", event={"type": "message_start"})
            send(type="stream_event", event={"type": "content_block_delta",
                                              "delta": {"type": "text_delta", "text": "Before the tool."}})
            content.insert(0, {"type": "text", "text": "Before the tool."})
        share_results(prompt, lambda id, tool, args: send(type="assistant", message={"content": [
            {"type": "tool_use", "id": id, "name": f"mcp__clanker__{tool}", "input": args}]}),
            lambda id, tool, args, result: send(type="user", message={"content": [
                {"type": "tool_result", "tool_use_id": id, "content": result["content"]}]}))
        send(type="assistant", message={"content": content})
        tool_result = {"type": "user", "message": {"content": [
            {"type": "tool_result", "tool_use_id": "claude-read", "content": "Claude tool output"},
        ]}, "tool_use_result": {"type": "text", "file": {"startLine": 12, "numLines": 1, "content": "line from file"}}}
        if prompt == "Hold while UI reloads":
            # Leave half a protocol line in the manager when the loader swaps generations.
            line = json.dumps(tool_result)
            split = len(line) // 2
            print(line[:split], end="", flush=True)
            Path("build/chat-held").write_text("ready")
            # The test compiles both a rejected and an accepted module before releasing this turn.
            wait_for_file("build/chat-release", RELOAD_HOLD_SECONDS)
            print(line[split:], flush=True)
        else:
            send(**tool_result)
        result = reply(prompt)
        if prompt in ("First message", "Hold while UI reloads"):
            send(type="stream_event", event={"type": "message_start"})
        send(type="assistant", message={
            "model": "claude-test-opus", "content": [{"type": "text", "text": result}],
            "usage": {"input_tokens": turn * 100, "output_tokens": 30,
                      "cache_read_input_tokens": 20, "cache_creation_input_tokens": 10},
        })
        send(type="assistant", parent_tool_use_id="test-tool", message={
            "model": "claude-test-subagent", "content": [],
            "usage": {"input_tokens": 800, "output_tokens": 80},
        })
        send(type="result", subtype="success", result=result, is_error=False,
             usage={"input_tokens": 500, "output_tokens": 50},
             modelUsage={"claude-test-subagent": {"contextWindow": 40000},
                         "claude-test-opus": {"contextWindow": 200000}})
    elif name == "pi":
        model = option("--model")
        thinking = option("--thinking")
        assert option("--provider") == "test"
        capacity = {"gpt": 300000, "other-gpt": 100000}[model]
        assert thinking in ("minimal", "high")
        if request["type"] == "get_state":
            assert resume
            # Simulate the CLI opening the wrong session when the old one is gone.
            send(type="response", id=request["id"], command="get_state", success=True,
                 data={"sessionId": session_id if session else str(uuid4()),
                       "sessionFile": str(Path.cwd() / (session or SESSIONS / "wrong-session"))})
            continue
        if request["type"] == "get_session_stats":
            send(type="response", id=request["id"], command="get_session_stats", success=True,
                 data={"tokens": {"total": 9999}, "contextUsage": {
                     "tokens": turn * 123 + (100 if thinking == "high" else 0)
                     if turn and not session.with_suffix(".compacted").exists() else None,
                     "contextWindow": capacity,
                 }})
            continue
        if request["type"] == "compact":
            instructions = request.get("customInstructions")
            record_input("compact", instructions)
            if instructions == "Hold compaction":
                Path("build/pi-compact-held").write_text("ready")
                wait_for_file("build/pi-compact-release")
            if turn and instructions != "Reject test compaction":
                session.with_suffix(".compacted").touch()
                estimate = 999 if (BUILD / "pi-compact-high-estimate").exists() else 100
                send(type="response", id=request["id"], command="compact", success=True,
                     data={"tokensBefore": 800, "estimatedTokensAfter": estimate})
            else:
                send(type="response", id=request["id"], command="compact", success=False, error="Nothing to compact")
            continue
        if request["type"] == "clear_queue":
            assert held or queued
            send(type="response", command="clear_queue", success=True, data={"steering": queued, "followUp": []})
            queued.clear()
            continue
        if request["type"] == "abort":
            assert held and not queued
            send(type="response", command="abort", success=True)
            send(type="agent_settled", aborted=True)
            held = None
            continue
        if request["type"] == "steer":
            assert held
            message = request["message"]
            record_input("steer", message)
            late = message.endswith(STEER_LATE) or STEER_LATE_FILE.exists()
            if late or message.endswith(STEER_REJECT_LATE):
                send(type="agent_settled", aborted=False)
                held = None
            if message.endswith((STEER_REJECT, STEER_REJECT_LATE)):
                send(type="response", id=request["id"], command="steer", success=False, error="Test steering rejected")
                continue
            send(type="response", id=request["id"], command="steer", success=True, data={"disposition": "queued"})
            if message.endswith("Queue without finishing") or late:
                queued.append(message)
            else:
                if held == MCP_HOLD:
                    wait_for_file(MCP_RELEASE)
                elif (BUILD / "pi-hold-steering").exists():
                    wait_for_file(BUILD / "pi-deliver-steering")
                send(type="message_start", message={"role": "user", "content": message})
                send(type="message_end", message={"role": "assistant", "content": [
                    {"type": "text", "text": reply(message)},
                ]})
                send(type="agent_settled", aborted=False)
                held = None
            continue
        assert request["type"] == "prompt" and not held and session
        record_input("prompt", request["message"])
        if request["message"] == MCP_EXIT:
            sys.exit(0)
        if request["message"] == OFFICE_FAIL_TURN:
            send(type="response", command="prompt", success=False, error=OFFICE_FAIL_DETAIL)
            continue
        if request["message"].endswith("\nRequest:\nReject initial request"):
            send(type="response", command="prompt", success=False, error="Test prompt rejected")
            continue
        send(type="message_start", message={"role": "user", "content": request["message"]})
        for message in queued:
            record_input("late steer", message)
            send(type="message_start", message={"role": "user", "content": message})
        queued.clear()
        if request["message"] in (*HOLD_PROMPTS, MCP_HOLD):
            held = request["message"]
            send(type="response", command="prompt", success=True)
            send(type="message_end", message={"role": "assistant", "content": [PARTIAL]})
            continue
        result = reply(request["message"])
        send(type="response", command="prompt", success=True)
        if request["message"] == "First message":
            send(type="message_start", message={"role": "assistant"})
            send(type="message_update", assistantMessageEvent={"type": "text_delta", "contentIndex": 0,
                                                                "delta": "Before the tool."})
            send(type="message_end", message={"role": "assistant", "content": [
                {"type": "text", "text": "Before the tool."},
            ]})
        if request["message"] == STREAM_PROMPT:
            send(type="message_start", message={"role": "assistant"})
            streamed = ""
            for i in range(STREAM_DELTAS):
                delta = f"Streamed line {i}: " + "word " * 12 + "\n"
                streamed += delta
                send(type="message_update", assistantMessageEvent={"type": "text_delta", "contentIndex": 0,
                                                                    "delta": delta})
                time.sleep(STREAM_DELAY)
            send(type="message_end", message={"role": "assistant", "content": [{"type": "text", "text": streamed}]})
        if request["message"] == "Present deliverable":
            send(type="message_end", message={"role": "assistant", "content": [{"type": "text", "text": "Before file"}]})
            send(type="tool_execution_start", toolCallId="pi-prepare", toolName="bash", args={"command": "Prepare artifact"})
            send(type="tool_execution_end", toolCallId="pi-prepare", toolName="bash", result={"content": []}, isError=False)
            assert clanker_call("attach_files", {"paths": ["notes.txt"]})["structuredContent"] == {"state": "presented"}
        if request["message"] == "Create a project to-do":
            args = {"title": "Recorded in chat"}
            send(type="tool_execution_start", toolCallId="pi-todo", toolName="mcp__clanker__todo_create", args=args)
            result_frame = clanker_call("todo_create", args)
            assert not result_frame.get("isError", False)
            send(type="tool_execution_end", toolCallId="pi-todo", toolName="mcp__clanker__todo_create",
                 result=result_frame, isError=False)
        auto_todo = re.search(r"^Clanker automatically claimed project to-do #(\d+) for you\.", request["message"], re.M)
        if auto_todo:
            id = int(auto_todo[1])
            task = clanker_call("todo_get", {"id": id})["structuredContent"]
            own_id = clanker_call("list_agents", {})["structuredContent"]["self_id"]
            assert task["assigned_to"] == own_id and task["status"] == "in_progress"
            if task["description"] == "Complete automatically":
                updated = clanker_call("todo_update", {"id": id, "status": "completed"})["structuredContent"]
                assert updated["status"] == "completed"
            result = f"Started to-do #{id}"
        if request["message"] == "Exercise peer tools":
            for i, (tool, target, content, early) in enumerate((
                ("mcp__clanker__send_message", 2, "**First handoff**\nA second line", True),
                ("clanker_send_message", 2, "Second handoff", False),
                ("send_message", 999, "Rejected handoff", True),
                ("mcp__clanker__send_message", 2, "Transport failure", True),
            )):
                args = {"agent_id": target, "message": content}
                call_id = f"peer-{i}"
                if early:
                    send(type="tool_execution_start", toolCallId=call_id, toolName=tool, args=args)
                report = clanker_call("send_message", args) if i < 3 else {"isError": True}
                if not early:
                    send(type="tool_execution_start", toolCallId=call_id, toolName=tool, args=args)
                send(type="tool_execution_end", toolCallId=call_id, toolName=tool, result=report,
                     isError=report.get("isError", False))
        if request["message"] == "Exercise project dispatch":
            for i, (project, content, early) in enumerate(((1, "Early dispatch", True), (2, "Late dispatch", False),
                                                           (9, "Rejected dispatch", True))):
                args = {"project_id": project, "agent_id": 1, "message": content}
                frame = {"toolCallId": f"dispatch-{i}", "toolName": "mcp__clanker__send_message"}
                if early:
                    send(type="tool_execution_start", args=args, **frame)
                report = clanker_call("send_message", args)
                if not early:
                    send(type="tool_execution_start", args=args, **frame)
                send(type="tool_execution_end", result=report, isError=report.get("isError", False), **frame)
        if request["message"] == "Use every tool":
            def call(id, tool, args, isError=False, **result):
                send(type="tool_execution_start", toolCallId=id, toolName=tool, args=args)
                send(type="tool_execution_end", toolCallId=id, toolName=tool, isError=isError, result=result, durationMs=1200)
            def clanker(id, tool, args):
                call(id, f"mcp__clanker__{tool}", args, **clanker_call(tool, args))
            def text(value):
                return [{"type": "text", "text": value}]
            own_id = clanker_call("list_agents", {})["structuredContent"]["self_id"]
            call("read", "read", {"path": "modules/office/office_theme.c"}, content=text("#include <raylib.h>\n\nint main(void) {\n    return 0;\n}"))
            call("edit", "edit", {"path": "modules/office/office.c"}, content=text("Edited"),
                 details={"diff": "@@ -10,3 +10,3 @@\n int wide = 4;\n-int old_value = 1;\n+int new_value = 2;\n return wide;"})
            call("bash", "bash", {"command": "make test-linux"}, isError=True, content=text("tests/test_chat.py failed\n\nCommand exited with code 2"))
            clanker("create", "todo_create", {"title": "Draw the tool icons", "assigned_to": own_id, "status": "in_progress",
                                              "description": "The icons need:\n\n- 16 x 16 pixels\n- `tool_icons.png` as the file"})
            clanker("list", "todo_list", {})
            clanker("job", "background_start", {"argv": ["sleep", "60"]})
            call("other", "mcp__github__search_issues", {"query": "crash"}, content=text("No issues"))
        share_results(request["message"],
                      lambda id, tool, args: send(type="tool_execution_start", toolCallId=id, toolName=f"mcp__clanker__{tool}", args=args),
                      lambda id, tool, args, result: send(type="tool_execution_end", toolCallId=id, toolName=f"mcp__clanker__{tool}",
                                                          result=result, isError=False))
        if request["message"] == "Make many calls":
            for i in range(5):
                send(type="tool_execution_start", toolCallId=f"pi-many-{i}", toolName="bash", args={"command": f"echo {i}"})
                send(type="tool_execution_end", toolCallId=f"pi-many-{i}", toolName="bash", isError=i == 4,
                     result={"content": [{"type": "text", "text": f"Output {i}"}]})
        send(type="tool_execution_start", toolCallId="pi-bash", toolName="bash",
             args={"command": "head notes.txt\nprintf 'done\\n'"})
        send(type="tool_execution_end", toolCallId="pi-bash", toolName="bash",
             result={"content": [{"type": "text", "text": "Pi tool output"}],
                     "structuredContent": {"exit_code": 0, "wall_time_seconds": 1.2}}, durationMs=1200, isError=False)
        send(type="message_end", message={
            "role": "assistant", "content": [{"type": "text", "text": result}],
        })
        send(type="agent_end")
        send(type="agent_settled")
    elif name == "codex":
        assert sys.argv[1:] == ["app-server", "--stdio", "--config", 'sandbox_mode="danger-full-access"']
        assert "jsonrpc" not in request
        method, params, id = request["method"], request.get("params", {}), request.get("id")
        if method == "initialize":
            assert params["clientInfo"]["name"] == "clanker"
            (BUILD / f"codex-rust-log-{PID}.txt").write_text(os.environ.get("RUST_LOG", ""))
            send(id=id, result={"userAgent": "offline-codex"})
        elif method == "initialized":
            assert id is None
        elif method == "thread/fork":
            assert params["ephemeral"] is True and params["excludeTurns"] is True and params["cwd"] == str(Path.cwd())
            assert params["approvalPolicy"] == "never" and params["sandbox"] == "read-only"
            assert "mcp_servers.clanker" not in params["config"]
            codex_fork, codex_thread_id = params["threadId"], str(uuid4())
            send(id=id, result={"thread": {"id": codex_thread_id}})
        elif method == "turn/start" and codex_fork:
            scope = {"threadId": codex_thread_id, "turnId": "fork-turn"}
            active = {"id": "fork-turn", "status": "inProgress"}
            send(id=id, result={"turn": active})
            send(method="turn/started", params={"threadId": codex_thread_id, "turn": active})
            text = answer_fork(codex_fork, params["input"][0]["text"])
            send(method="item/completed", params=scope | {"item": {"type": "agentMessage", "id": "reply", "text": text}})
            send(method="turn/completed", params={"threadId": codex_thread_id, "turn": active | {"status": "completed"}})
        elif method in ("thread/start", "thread/resume"):
            assert params["cwd"] == str(Path.cwd())
            assert params["modelProvider"] == "openai"
            config = params["config"]
            assert (params["model"], config["model_reasoning_effort"]) in (
                ("gpt-6.2-sol", "medium"), ("gpt-6.2-luna", "high"),
            )
            server = config["mcp_servers.clanker"]
            assert server["default_tools_approval_mode"] == "approve" and server["tool_timeout_sec"] == 150
            assert params["approvalPolicy"] == "never" and params["sandbox"] == "danger-full-access"
            record_mcp(server["url"], server["http_headers"][AUTHORIZATION])
            reopening = method == "thread/resume"
            codex_thread_id = params["threadId"] if reopening else str(uuid4())
            if reopening:
                assert params["excludeTurns"] is True
            assert open_session(codex_thread_id, reopening)
            (BUILD / f"codex-settings-{PID}.json").write_text(json.dumps({
                "model": params["model"], "thinking": config["model_reasoning_effort"],
            }))
            send(id=id, result={"thread": {"id": codex_thread_id}})
        elif method in ("turn/start", "thread/compact/start"):
            assert params["threadId"] == codex_thread_id
            codex_turn_id = str(uuid4())
            active = {"id": codex_turn_id, "status": "inProgress"}
            scope = {"threadId": codex_thread_id, "turnId": codex_turn_id}
            send(id=id, result={"turn": active} if method == "turn/start" else {})
            send(method="turn/started", params={"threadId": codex_thread_id, "turn": active})
            if method == "thread/compact/start":
                send(method="item/completed", params=scope | {"item": {"type": "contextCompaction", "id": "compact"}})
                used = 120
            else:
                message = params["input"][0]["text"]
                turn += 1
                session.write_text(str(turn))
                record_input(method, message)
                if message == OFFICE_FAIL_TURN:
                    send(method="turn/completed", params={"threadId": codex_thread_id, "turn": active |
                         {"status": "failed", "error": {"message": OFFICE_FAIL_DETAIL}}})
                    continue
                if message == HOLD_PROMPTS[0]:
                    send(method="item/agentMessage/delta", params=scope | {"itemId": "held", "delta": "Codex partial"})
                    continue
                def shared(method, id, tool, args, **fields):
                    send(method=method, params=scope | {"item": {"id": id, "type": "mcpToolCall", "server": "clanker", "tool": tool,
                                                                 "arguments": args, **fields}})
                share_results(message, lambda id, tool, args: shared("item/started", id, tool, args, status="inProgress"),
                              lambda id, tool, args, result: shared("item/completed", id, tool, args, status="completed", result=result))
                if message == "Track a to-do":
                    args = {"title": "Codex work"}
                    item = {"id": "mcp", "type": "mcpToolCall", "server": "clanker", "tool": "todo_create", "arguments": args}
                    send(method="item/started", params=scope | {"item": item | {"status": "inProgress"}})
                    result = clanker_call("todo_create", args)
                    assert not result.get("isError", False)
                    send(method="item/completed", params=scope | {"item": item | {"status": "completed", "result": result}})
                send(method="item/agentMessage/delta", params=scope | {"itemId": "reply", "delta": "Codex turn "})
                send(method="item/agentMessage/delta", params=scope | {"itemId": "reply", "delta": str(turn)})
                send(method="item/completed", params=scope | {"item": {"type": "agentMessage", "id": "reply", "text": f"Codex turn {turn}"}})
                used = 900
            send(method="thread/tokenUsage/updated", params=scope | {"tokenUsage": {
                "last": {"totalTokens": used}, "modelContextWindow": 100000,
            }})
            send(method="turn/completed", params={"threadId": codex_thread_id, "turn": active | {"status": "completed"}})
        elif method == "turn/interrupt":
            assert params == {"threadId": codex_thread_id, "turnId": codex_turn_id}
            send(id=id, result={})
            send(method="turn/completed", params={"threadId": codex_thread_id, "turn": {"id": codex_turn_id, "status": "interrupted"}})
        else:
            raise AssertionError(request)
    elif name in ("agy", "copilot"):
        if name == "copilot":
            assert sys.argv[1:6] == ["--acp", "--stdio", "--allow-all-tools", "--allow-all-paths", "--model"]
            assert sys.argv[6] in ("auto", "gpt-5.4")
            assert sys.argv[7:] in ([], ["--effort", "high"])
        assert request["jsonrpc"] == "2.0"
        params = request.get("params", {})
        match request["method"]:
            case "initialize":
                result = {"protocolVersion": 1}
                if name == "copilot":
                    result["agentCapabilities"] = {"loadSession": True}
            case "session/new" | "session/resume" | "session/load":
                if name == "copilot" and request["method"] == "session/new" and OPEN_HOLD.exists():
                    wait_for_file(OPEN_RELEASE, timeout=30)
                    OPEN_RELEASE.unlink()
                    if OPEN_FAIL.exists():
                        OPEN_FAIL.unlink()
                        sys.exit(1)
                assert Path(params["cwd"]) == Path.cwd()
                server, = params["mcpServers"]
                assert server.keys() == {"name", "type", "url", "headers"}
                assert (server["name"], server["type"]) == ("clanker", "http")
                header, = server["headers"]
                assert header.keys() == {"name", "value"} and header["name"] == AUTHORIZATION
                record_mcp(server["url"], header["value"])
                resume = request["method"] == ("session/load" if name == "copilot" else "session/resume")
                assert resume == ("sessionId" in params)
                session_id = params["sessionId"] if resume else str(uuid4())
                if not open_session(session_id, resume):
                    send(jsonrpc="2.0", id=request["id"], error={"code": -32602, "message": "Session not found"})
                    continue
                if resume:
                    # Resume may report old messages before it returns. These are not new chat turns.
                    send(jsonrpc="2.0", method="session/update", params={"sessionId": session_id, "update": {
                        "sessionUpdate": "agent_message_chunk", "content": {"type": "text", "text": "Replayed AGY text"},
                    }})
                opened = {} if name == "copilot" and resume else {"sessionId": session_id}
                if name == "copilot" and sys.argv[6] == "gpt-5.4":
                    opened["configOptions"] = [{"id": "reasoning_effort", "currentValue": "high"}]
                send(jsonrpc="2.0", id=request["id"], result=opened)
                if resume:
                    send(jsonrpc="2.0", method="session/update", params={"sessionId": session_id, "update": {
                        "sessionUpdate": "usage_update", "used": turn * 314, "size": 1048576,
                    }})
                send(jsonrpc="2.0", method="session/update", params={"sessionId": session_id, "update": {
                    "sessionUpdate": "available_commands_update",
                    "availableCommands": [{"name": "compact", "description": "Compact the conversation"}],
                }})
                continue
            case "session/set_config_option":
                assert params["sessionId"] == session_id and session
                config = params["configId"]
                if name == "copilot":
                    assert config == "reasoning_effort" and params["value"] == "default"
                    record_input("set_config_option", params["value"])
                    result = {"configOptions": [{"id": config, "currentValue": "medium"}]}
                else:
                    assert params["value"] == {"model": "gemini-4-neon", "thought_level": "xhigh"}[config]
                    result = {"configOptions": [{"id": config, "currentValue": params["value"]}]}
            case "session/cancel":
                assert held and "id" not in request and params["sessionId"] == session_id
                held_id, held_text = held
                if held_text == "Delay cancellation":
                    wait_for_file("build/cancel-release")
                send(jsonrpc="2.0", id=held_id, result={"stopReason": "cancelled"})
                held = None
                continue
            case "session/prompt":
                assert not held and params["sessionId"] == session_id and session
                record_input("prompt", params["prompt"][0]["text"])
                if params["prompt"][0]["text"] == OFFICE_FAIL_TURN:
                    send(jsonrpc="2.0", id=request["id"], error={"code": -32603, "message": OFFICE_FAIL_DETAIL})
                    continue
                if params["prompt"][0]["text"] == OFFICE_EMPTY_TURN:
                    send(jsonrpc="2.0", id=request["id"], result={"stopReason": "end_turn"})
                    continue
                if params["prompt"][0]["text"] == "/compact":
                    if Path("build/agy-compact-unconfirmed").exists():
                        send(jsonrpc="2.0", method="session/update", params={"sessionId": session_id, "update": {
                            "sessionUpdate": "available_commands_update", "availableCommands": [],
                        }})
                    elif turn:
                        send(jsonrpc="2.0", method="session/update", params={"sessionId": session_id, "update": {
                            "sessionUpdate": "usage_update", "used": 100, "size": 1048576,
                        }})
                    send(jsonrpc="2.0", id=request["id"], result={"stopReason": "end_turn"})
                    continue
                if params["prompt"][0]["text"] in HOLD_PROMPTS:
                    held = (request["id"], params["prompt"][0]["text"])
                    send(jsonrpc="2.0", method="session/update", params={
                        "sessionId": session_id,
                        "update": {"sessionUpdate": "agent_message_chunk", "content": PARTIAL},
                    })
                    continue
                if name == "agy" or params["prompt"][0]["text"] == "Request restricted permission":
                    send(jsonrpc="2.0", id="permission", method="session/request_permission", params={})
                    response = json.loads(sys.stdin.readline())
                    assert response["id"] == "permission"
                    assert response["result"]["outcome"]["outcome"] == "cancelled"
                if params["prompt"][0]["text"] == "Use every tool":
                    def call(id, title, raw_input, raw_output, content=()):
                        for update in ({"sessionUpdate": "tool_call", "title": title, "status": "in_progress", "rawInput": raw_input},
                                       {"sessionUpdate": "tool_call_update", "title": title, "status": "completed",
                                        "rawOutput": raw_output, "content": list(content)}):
                            send(jsonrpc="2.0", method="session/update", params={
                                "sessionId": session_id, "update": {"toolCallId": id, **update}})
                    if name == "agy":
                        def clanker(id, tool, args):
                            result = clanker_call(tool, args)["structuredContent"]
                            call(id, "call_mcp_tool", {"ServerName": "clanker", "ToolName": tool, "Arguments": args}, json.dumps(result))
                        call("agy-run", "run_command", {"CommandLine": "ls -l", "WaitMsBeforeAsync": 500},
                             {"output": "Command exited with code 0.\r\nnotes.txt\r\n", "exit_code": 0})
                        call("agy-write", "write_file", {"Path": "src/new.py", "Content": "print(1)\n"}, {},
                             [{"type": "diff", "path": "src/new.py", "newText": "print(1)\n"}])
                        clanker("agy-list", "todo_list", {})
                        clanker("agy-send", "send_message", {"agent_id": 1, "message": "To-do #1 is **done**.\n\n- No files changed.\n- `make test` passed."})
                    else:
                        call("copilot-run", "Show the files", {"command": "ls -l"}, {"content": "notes.txt"})
                        result = clanker_call("todo_list", {})["structuredContent"]
                        call("copilot-list", "clanker-todo_list", {}, {"content": json.dumps(result), "structuredContent": result})
                def shared(id, tool, args, **fields):
                    title, raw = ("call_mcp_tool", {"ServerName": "clanker", "ToolName": tool, "Arguments": args}) if name == "agy" else (f"clanker-{tool}", args)
                    send(jsonrpc="2.0", method="session/update", params={"sessionId": session_id, "update": {
                        "toolCallId": id, "title": title, "rawInput": raw, **fields}})
                share_results(params["prompt"][0]["text"],
                              lambda id, tool, args: shared(id, tool, args, sessionUpdate="tool_call", status="in_progress"),
                              lambda id, tool, args, result: shared(
                                  id, tool, args, sessionUpdate="tool_call_update", status="completed",
                                  rawOutput=json.dumps(result["structuredContent"]) if name == "agy" else
                                  {"content": json.dumps(result["structuredContent"]), "structuredContent": result["structuredContent"]}))
                text = reply(params["prompt"][0]["text"])
                if params["prompt"][0]["text"] == "First message":
                    send(jsonrpc="2.0", method="session/update", params={"sessionId": session_id, "update": {
                        "sessionUpdate": "agent_message_chunk", "content": {"type": "text", "text": "Before the tool."},
                    }})
                for update in (
                    {"sessionUpdate": "tool_call", "toolCallId": "agy-read", "title": "Read files",
                     "status": "in_progress", "rawInput": {"path": "notes.txt"}},
                    {"sessionUpdate": "tool_call_update", "toolCallId": "agy-read",
                     "status": "failed", "rawOutput": "AGY tool output",
                     "content": [{"type": "content", "content": {"type": "text", "text": "ACP result body"}}]},
                ):
                    send(jsonrpc="2.0", method="session/update", params={
                        "sessionId": session_id, "update": update,
                    })
                send(jsonrpc="2.0", method="session/update", params={
                    "sessionId": session_id,
                    "update": {"sessionUpdate": "agent_message_chunk",
                               "content": {"type": "text", "text": text}},
                })
                send(jsonrpc="2.0", method="session/update", params={
                    "sessionId": session_id,
                    "update": {"sessionUpdate": "usage_update", "used": turn * 314, "size": 1048576},
                })
                send(jsonrpc="2.0", method="session/update", params={
                    "sessionId": "wrong-session",
                    "update": {"sessionUpdate": "usage_update", "used": 42, "size": 99},
                })
                result = {"stopReason": "end_turn"}
            case _:
                raise AssertionError(request)
        send(jsonrpc="2.0", id=request["id"], result=result)
    else:
        raise AssertionError(name)
