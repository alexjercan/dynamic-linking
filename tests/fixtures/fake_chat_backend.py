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
        if prompt == "Hold while UI reloads":
            Path("build/chat-held").write_text("ready")
            for _ in range(500):
                if Path("build/chat-release").exists():
                    break
                time.sleep(0.02)
            else:
                raise AssertionError("Chat turn was not released")
        result = reply(prompt)
        send(type="assistant", message={"content": [{"type": "text", "text": result}]})
        send(type="result", subtype="success", result=result, is_error=False)
    elif name == "pi":
        assert sys.argv[sys.argv.index("--model") + 1] in ("test/gpt", "test/other-gpt")
        assert sys.argv[sys.argv.index("--thinking") + 1] == "minimal"
        assert "--no-session" not in sys.argv
        assert request["type"] == "prompt"
        result = reply(request["message"])
        send(type="response", command="prompt", success=True)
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
                send(jsonrpc="2.0", method="session/update", params={
                    "sessionId": "test-session",
                    "update": {"sessionUpdate": "agent_message_chunk",
                               "content": {"type": "text", "text": text}},
                })
                result = {"stopReason": "end_turn"}
            case _:
                raise AssertionError(request)
        send(jsonrpc="2.0", id=request["id"], result=result)
    else:
        raise AssertionError(name)
