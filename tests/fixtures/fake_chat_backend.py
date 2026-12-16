#!/usr/bin/env python3
"""Stand in for the three CLIs without credentials or network access."""

import json
from pathlib import Path
import sys
import time


name = Path(sys.argv[0]).name
turn = 0


def send(**message):
    print(json.dumps(message), flush=True)


def reply(prompt):
    global turn
    turn += 1
    return f"{name} turn {turn}: {prompt}"


for line in sys.stdin:
    request = json.loads(line)
    if name == "claude":
        assert "--dangerously-skip-permissions" not in sys.argv
        assert sys.argv[sys.argv.index("--model") + 1] == "test-opus"
        assert sys.argv[sys.argv.index("--effort") + 1] == "max"
        assert request["type"] == "user"
        prompt = request["message"]["content"]
        send(type="assistant", message={"content": [
            {"type": "tool_use", "id": "claude-read", "name": "Read", "input": {"path": "notes.txt"}},
        ]})
        if prompt == "Hold while UI reloads":
            Path("build/chat-held").write_text("ready")
            for _ in range(500):
                if Path("build/chat-release").exists():
                    break
                time.sleep(0.02)
            else:
                raise AssertionError("Chat turn was not released")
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
        assert request["type"] == "prompt"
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
            case "session/prompt":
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
