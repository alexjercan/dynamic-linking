"""Exercise the Codex app-server adapter and its authenticated Clanker MCP connection."""

import json
import os
from unittest.mock import patch

from test_chat import (
    CANCEL, COMPACT, CREATE, EDIT, GET, PROMPT, chat_window, expect_context, launches, prompt, request, until,
    wait_for_compaction,
)
from test_mcp import CREATE_AGENT, DELETE_AGENT, LIST_AGENTS, Mcp, TODO_LIST
from test_workspace import session_open, start


SETTINGS = {"provider": b"codex", "model": b"gpt-6.2-sol", "thinking": b"medium"}


def main():
    with chat_window() as (work, display, state_home):
        build = work / "build"
        with patch.dict(os.environ, {"RUST_LOG": ""}), start(work, display, "codex", state_home):
            owner = request(build, CREATE, name=b"Codex owner", **SETTINGS).id
            assert owner
            client = Mcp(build, 0, "codex")
            client.initialize()
            assert client.tool(LIST_AGENTS, {})["agents"][0]["provider"] == "openai"
            first = session_open(build, 0)
            pid = launches(build)[0].split()[1]
            assert (build / f"codex-rust-log-{pid}.txt").read_text().split(",") == [
                "error", "codex_app_server::legacy_cli=warn", "codex_core::tools::router=off",
            ]
            prompt(build, owner, b"Track a to-do", b"Codex turn 1")
            result = request(build, GET, owner)
            assert result.transcript.count(b"Codex turn 1") == 1
            assert b"Create to-do: Codex work" in result.transcript
            assert client.tool(TODO_LIST, {})["tasks"][0]["title"] == "Codex work"
            expect_context(build, owner, 900, 100000)
            assert request(build, COMPACT, owner).ok
            wait_for_compaction(build, owner, 0)
            expect_context(build, owner, 120, 100000)
            assert not request(build, COMPACT, owner, prompt=b"With instructions").ok
            assert request(build, PROMPT, owner, prompt=b"Wait for cancellation").ok
            until(lambda: b"Codex partial" in request(build, GET, owner).transcript, "Codex partial reply")
            assert request(build, CANCEL, owner).ok
            until(lambda: not request(build, GET, owner).agent(owner).busy, "Codex interrupt")
            changed = SETTINGS | {"model": b"gpt-6.2-luna", "thinking": b"high"}
            before = request(build, GET, owner).transcript
            assert request(build, EDIT, owner, name=b"Codex owner", **changed).ok
            until(lambda: request(build, GET, owner).status == b"Ready", "Codex settings applied")
            assert session_open(build, 1) == first | {"resume": True}
            pid = launches(build)[1].split()[1]
            assert json.loads((build / f"codex-settings-{pid}.json").read_text()) == {
                field: changed[field].decode() for field in ("model", "thinking")
            }
            after = request(build, GET, owner)
            assert after.transcript == before and after.agent(owner).model == changed["model"]
            prompt(build, owner, b"After settings change", b"Codex turn 3")

        index = len(launches(build))
        with patch.dict(os.environ, {"RUST_LOG": "debug"}), start(work, display, "codex-resumed", state_home):
            assert request(build, GET, owner).ok
            prompt(build, owner, b"Continue", b"Codex turn 4")
            assert session_open(build, index) == {"session": first["session"], "resume": True}
            pid = launches(build)[index].split()[1]
            assert (build / f"codex-rust-log-{pid}.txt").read_text() == "debug"
            resumed = Mcp(build, index, "codex")
            assert resumed.tool(TODO_LIST, {})["tasks"][0]["title"] == "Codex work"
            worker = {"name": "Codex worker", "harness": "codex", "model_id": "gpt-6.2-sol", "thinking": "medium"}
            resumed.tool(CREATE_AGENT, worker | {"provider": "anthropic"}, error=True)
            child = resumed.tool(CREATE_AGENT, worker | {"provider": "openai"})["agent_id"]
            child_info = next(a for a in resumed.tool(LIST_AGENTS, {})["agents"] if a["agent_id"] == child)
            assert child_info["harness"] == "codex" and child_info["parent_id"] == owner
            resumed.tool(DELETE_AGENT, {"agent_id": child})

        with patch.dict(os.environ, {"CLANKER_CODEX_ENTRY": str(work / "missing-codex")}), \
                start(work, display, "codex-unavailable", state_home):
            saved = request(build, GET, owner)
            assert b"Codex turn 4" in saved.transcript and not saved.agent(owner).running
            assert b"CLANKER_CODEX_ENTRY" in saved.status
            rejected = request(build, CREATE, name=b"Unavailable Codex", **SETTINGS)
            assert not rejected.ok and rejected.count == 1
            pi = request(build, CREATE, name=b"Available Pi", provider=b"pi", model=b"test/gpt", thinking=b"minimal")
            assert pi.ok and pi.count == 2
            prompt(build, pi.id, b"Continue with Pi", b"pi turn 1")

        malformed = work / "malformed-codex"
        malformed.write_text("#!/bin/sh\nprintf '{}\\000trailing\\n'\nexec cat >/dev/null\n")
        malformed.chmod(0o755)
        with patch.dict(os.environ, {"CLANKER_CODEX_ENTRY": str(malformed)}), \
                start(work, display, "codex-malformed-frame", state_home):
            assert request(build, PROMPT, owner, prompt=b"Reject malformed frame").ok
            until(lambda: b"Backend returned invalid JSON object" in request(build, GET, owner).status,
                  "rejected frame with bytes after a NUL")
    print("PASS: Codex launch, streaming, MCP, native compaction, cancellation, and resume")


if __name__ == "__main__":
    main()
