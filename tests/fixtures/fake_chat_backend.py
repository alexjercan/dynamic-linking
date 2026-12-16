#!/usr/bin/env python3
"""Stand in for the three CLIs without credentials or network access."""

import json
from pathlib import Path
import sys
import time


name = Path(sys.argv[0]).name
turn = 0
held = None
queued = []
HOLD_PROMPTS = ("Wait for cancellation", "Wait for steering", "Delay cancellation")
PARTIAL = {"type": "text", "text": "Partial answer"}


def send(**message):
    print(json.dumps(message), flush=True)


def wait_for_file(path):
    for _ in range(500):
        if Path(path).exists():
            return
        time.sleep(0.02)
    raise AssertionError(f"Chat turn was not released: {path}")


def reply(prompt):
    global turn
    turn += 1
    return f"{name} turn {turn}: {prompt}"


for line in sys.stdin:
    request = json.loads(line)
    if name == "claude":
        assert "--dangerously-skip-permissions" in sys.argv
        assert "--permission-mode" not in sys.argv
        assert sys.argv[sys.argv.index("--model") + 1] == "test-opus"
        assert sys.argv[sys.argv.index("--effort") + 1] == "max"
        if request["type"] == "control_request":
            assert held and request["request"]["subtype"] == "interrupt"
            send(type="control_response", response={"request_id": request["request_id"], "subtype": "success"})
            send(type="result", subtype="error_during_execution", is_error=True, terminal_reason="aborted_streaming")
            held = None
            continue
        assert request["type"] == "user" and not held
        prompt = request["message"]["content"]
        if prompt in HOLD_PROMPTS:
            held = prompt
            send(type="assistant", message={"content": [PARTIAL]})
            continue
        send(type="assistant", message={"content": [
            {"type": "tool_use", "id": "claude-read", "name": "Read", "input": {"path": "notes.txt"}},
        ]})
        if prompt == "Hold while UI reloads":
            Path("build/chat-held").write_text("ready")
            wait_for_file("build/chat-release")
        send(type="user", message={"content": [
            {"type": "tool_result", "tool_use_id": "claude-read", "content": "Claude tool output"},
        ]})
        result = reply(prompt)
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
        model = sys.argv[sys.argv.index("--model") + 1]
        thinking = sys.argv[sys.argv.index("--thinking") + 1]
        capacity = {"test/gpt": 300000, "test/other-gpt": 100000}[model]
        assert thinking in ("minimal", "high")
        assert "--no-session" not in sys.argv
        if request["type"] == "get_session_stats":
            send(type="response", id=request["id"], command="get_session_stats", success=True,
                 data={"tokens": {"total": 9999}, "contextUsage": {
                     "tokens": turn * 123 + (100 if thinking == "high" else 0) if turn else None,
                     "contextWindow": capacity,
                 }})
            continue
        if request["type"] == "clear_queue":
            assert held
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
            send(type="response", command="steer", success=True, data={"disposition": "queued"})
            if message == "Queue without finishing":
                queued.append(message)
            else:
                send(type="message_end", message={"role": "assistant", "content": [
                    {"type": "text", "text": reply(message)},
                ]})
                send(type="agent_settled", aborted=False)
                held = None
            continue
        assert request["type"] == "prompt" and not held
        if request["message"] in HOLD_PROMPTS:
            held = request["message"]
            send(type="response", command="prompt", success=True)
            send(type="message_end", message={"role": "assistant", "content": [PARTIAL]})
            continue
        result = reply(request["message"])
        send(type="response", command="prompt", success=True)
        send(type="tool_execution_start", toolCallId="pi-bash", toolName="bash",
             args={"command": "head notes.txt\nprintf 'done\\n'"})
        send(type="tool_execution_end", toolCallId="pi-bash", toolName="bash",
             result={"content": [{"type": "text", "text": "Pi tool output"}]}, isError=False)
        send(type="message_end", message={
            "role": "assistant", "content": [{"type": "text", "text": result}],
        })
        send(type="agent_end")
        send(type="agent_settled")
    elif name == "agy":
        assert "--dangerously-skip-permissions" not in sys.argv
        assert request["jsonrpc"] == "2.0"
        params = request.get("params", {})
        match request["method"]:
            case "initialize":
                result = {"protocolVersion": 1}
            case "session/new":
                result = {"sessionId": "test-session"}
            case "session/set_config_option":
                config = params["configId"]
                assert params["value"] == {"model": "gemini-4-neon", "thought_level": "xhigh"}[config]
                result = {"configOptions": [{"id": config, "currentValue": params["value"]}]}
            case "session/cancel":
                assert held and "id" not in request and params["sessionId"] == "test-session"
                held_id, held_text = held
                if held_text == "Delay cancellation":
                    wait_for_file("build/cancel-release")
                send(jsonrpc="2.0", id=held_id, result={"stopReason": "cancelled"})
                held = None
                continue
            case "session/prompt":
                assert not held
                if params["prompt"][0]["text"] in HOLD_PROMPTS:
                    held = (request["id"], params["prompt"][0]["text"])
                    send(jsonrpc="2.0", method="session/update", params={
                        "sessionId": "test-session",
                        "update": {"sessionUpdate": "agent_message_chunk", "content": PARTIAL},
                    })
                    continue
                send(jsonrpc="2.0", id="permission", method="session/request_permission", params={})
                response = json.loads(sys.stdin.readline())
                assert response["id"] == "permission"
                assert response["result"]["outcome"]["outcome"] == "cancelled"
                text = reply(params["prompt"][0]["text"])
                for update in (
                    {"sessionUpdate": "tool_call", "toolCallId": "agy-read", "title": "Read files",
                     "status": "in_progress", "rawInput": {"path": "notes.txt"}},
                    {"sessionUpdate": "tool_call_update", "toolCallId": "agy-read",
                     "status": "failed", "rawOutput": "AGY tool output"},
                ):
                    send(jsonrpc="2.0", method="session/update", params={
                        "sessionId": "test-session", "update": update,
                    })
                send(jsonrpc="2.0", method="session/update", params={
                    "sessionId": "test-session",
                    "update": {"sessionUpdate": "agent_message_chunk",
                               "content": {"type": "text", "text": text}},
                })
                send(jsonrpc="2.0", method="session/update", params={
                    "sessionId": "test-session",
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
