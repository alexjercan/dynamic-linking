"""Exercise clean unload and provider continuation with offline CLIs."""

from contextlib import contextmanager
from hashlib import sha256
import base64
import json
import os
from pathlib import Path
import stat
import subprocess

from test_chat import (
    ADD_FOLDER, CANCEL, CHAT_FIXTURE, COMPACT, CREATE, DELETE, EDIT, GET, LIST, PROMPT, TOGGLE_FOLDER, chat_window,
    context_of, expect_context, launches, prepare_chat_workspace, prompt, publish, register_chat, request, until,
    wait_for_compaction,
)
from test_mcp import ATTACH_FILES, LIST_AGENTS, Mcp, PREVIEW_FILE, SEND
from test_reload import send, wait_for


CONFIGS = {
    "pi": {"provider": b"pi", "model": b"test/gpt", "thinking": b"minimal"},
    "claude": {"provider": b"claude", "model": b"test-opus", "thinking": b"max"},
    "agy": {"provider": b"agy", "model": b"gemini-4-neon", "thinking": b"xhigh"},
}
FIRST = b"First turn before shutdown"
NEXT = b"First turn after reopening"
CHAT_ACTIVATION_TIMEOUT = 30  # Includes compiling the chat fixture and loading its fonts.


@contextmanager
def start(work, display, label, state_home, *, home=None):
    env = os.environ | {
        "DISPLAY": f":{display}", "XDG_SESSION_TYPE": "x11", "LIBGL_ALWAYS_SOFTWARE": "1",
        "PATH": f"{work / 'fake-bin'}:{os.environ['PATH']}",
    }
    env.pop("WAYLAND_DISPLAY", None)
    assert (state_home is not None and Path(state_home).is_absolute()) or (home and home.is_absolute())
    if state_home is None:
        env.pop("XDG_STATE_HOME", None)
    else:
        env["XDG_STATE_HOME"] = str(state_home)
    if home is not None:
        env["HOME"] = str(home)
    log = work / f"workspace-{label}.log"
    with log.open("wb") as output, subprocess.Popen(
        ["./build/clanker"], cwd=work, env=env, stdin=subprocess.PIPE, stdout=output, stderr=output,
    ) as app:
        try:
            wait_for(app, log, "Ready:")
            register_chat(app, work, CHAT_FIXTURE)
            wait_for(app, log, f"{CHAT_FIXTURE}: Activated generation 1", timeout=CHAT_ACTIVATION_TIMEOUT)
            yield app, log
            send(app, f"unregister {CHAT_FIXTURE}\n")
            wait_for(app, log, f"{CHAT_FIXTURE}: Unregistered")
        except AssertionError as error:
            error.add_note(log.read_text(errors="replace"))
            raise
        finally:
            if app.poll() is None:
                app.terminate()
            app.wait(timeout=5)


def session_open(build, index):
    _, pid = launches(build)[index].split()
    return json.loads((build / f"session-open-{pid}.json").read_text())


def state_file(state_home, work):
    key = sha256(os.fsencode(work.resolve())).hexdigest()
    return state_home / "clanker" / key / "agents.json"


def test_isolation(work, display, state_home, source):
    # The same final path component must not share state, even in one XDG root.
    other = work.parent / "other" / work.name
    prepare_chat_workspace(other)
    legacy = other / ".clanker" / "agents.json"
    legacy.parent.mkdir(mode=0o700)
    legacy.write_bytes(source)
    legacy.chmod(0o600)
    build = other / "build"
    with start(other, display, "independent", state_home):
        assert request(build, LIST).count == 0
        assert request(build, CREATE, name=b"Independent", **CONFIGS["pi"]).selected == 1
        prompt(build, 1, b"Other workspace prompt", b"pi turn 1:")
    with start(other, display, "independent-reopen", state_home):
        reopened = request(build, GET)
        assert reopened.count == 1 and reopened.agent(1).running
        assert reopened.agent(1).name == b"Independent"
        assert b"Other workspace prompt" in reopened.transcript and FIRST not in reopened.transcript
    assert state_file(state_home, other).is_file()
    assert list(legacy.parent.iterdir()) == [legacy] and legacy.read_bytes() == source


def test_default_path(work, display):
    home = work.parent / "home"
    home.mkdir()
    build = work / "build"
    expected = state_file(home / ".local/state", work)
    with start(work, display, "default", None, home=home):
        assert request(build, LIST).count == 0
        assert request(build, CREATE, name=b"Default path", **CONFIGS["pi"]).selected == 1
    assert expected.is_file()
    for value in ("", "relative-state"):
        with start(work, display, f"default-{value}", value, home=home):
            reopened = request(build, GET)
            assert reopened.count == 1 and reopened.agent(1).running
            assert reopened.agent(1).name == b"Default path"
    unsafe = work.parent / "unsafe-state"
    app_dir = unsafe / "clanker"
    app_dir.mkdir(parents=True)
    app_dir.chmod(0o755)
    saved = expected.read_bytes()
    with start(work, display, "unsafe-state", unsafe, home=home) as (app, log):
        wait_for(app, log, "Could not load the shared namespace catalog")
    assert not any(app_dir.iterdir()) and expected.read_bytes() == saved
    assert not (work / "relative-state").exists()
    assert not (work / ".clanker").exists()


def test_workspace(work, display, state_home):
    build = work / "build"
    state_path = state_file(state_home, work)
    old_history = {}
    with start(work, display, "initial", state_home):
        for id, (provider, config) in enumerate(CONFIGS.items(), 1):
            created = request(build, CREATE, name=provider.upper().encode(),
                              compact_threshold=250_000 if provider == "pi" else 0, **config)
            assert created.ok and created.selected == id
            until(lambda: request(build, GET, id).status == b"Ready", f"ready {provider}")
            prompt(build, id, FIRST, f"{provider} turn 1:".encode())
            old_history[id] = request(build, GET, id).transcript
        # An unused ID must not be reused even if its agent was deleted before shutdown.
        extra = request(build, CREATE, name=b"Delete me", **CONFIGS["pi"])
        assert extra.ok and extra.selected == 4 and request(build, DELETE, 4).ok

        assert request(build, COMPACT, 1).ok
        compacted = wait_for_compaction(build, 1, 0)
        assert context_of(compacted, 1) == (100, 300000)
        old_history[1] = compacted.transcript
        assert request(build, PROMPT, 1, prompt=b"Wait for steering").ok
        until(lambda: b"Partial answer" in request(build, GET, 1).transcript, "live Pi reply")
        assert request(build, PROMPT, 1, prompt=b"Queue without finishing").ok
        pi_pid = launches(build)[0].split()[1]
        pi_inputs = build / f"mcp-input-{pi_pid}.jsonl"
        until(lambda: '["steer", "Queue without finishing"]' in pi_inputs.read_text(), "queued Pi steering")

        claude = Mcp(build, 1, "claude")
        claude.initialize()
        assert request(build, PROMPT, 2, prompt=b"Hold with private text").ok
        until(lambda: claude.authorization.encode() in request(build, GET, 2).transcript, "live partial reply")
        assert request(build, PROMPT, 3, prompt=b"Delay cancellation").ok
        until(lambda: b"Partial answer" in request(build, GET, 3).transcript, "live AGY reply")
        assert request(build, PROMPT, 3, prompt=b"Do not send this redirect").status == b"Redirecting..."
        claude.tool(SEND, {"agent_id": 3, "message": "Do not send this peer message"})

    saved = state_path.read_bytes()
    saved_inode = state_path.stat().st_ino
    assert stat.S_IMODE(state_path.stat().st_mode) == 0o600
    assert stat.S_IMODE((state_path.parent / "agents.lock").stat().st_mode) == 0o600
    assert stat.S_IMODE(state_path.parent.stat().st_mode) == 0o700
    assert stat.S_IMODE(state_path.parent.parent.stat().st_mode) == 0o700
    assert not (work / ".clanker").exists()
    assert claude.authorization.split()[1].encode() not in saved
    assert b"Do not send this redirect" not in saved
    assert not (state_path.parent / "agents.tmp").exists()
    entries = json.loads(saved)["agents"]
    assert [entry["id"] for entry in entries] == [1, 2, 3]
    # The sender history records the failed handoff, but the recipient never received it.
    sent = entries[1]["transcript"].split("\x1ePeer out: ")[-1].split("\x1e", 1)[0]
    heading, payload = sent.split("\n", 1)
    assert heading.endswith(" 2") and json.loads(payload)["text"] == "Do not send this peer message"
    assert "Do not send this peer message" not in entries[2]["transcript"]
    for i, entry in enumerate(entries):
        assert session_open(build, i) == {"session": entry["session"], "resume": False}
    for pid in (line.split()[1] for line in launches(build)):
        assert not Path(f"/proc/{pid}").exists()

    # An existing workspace can contain tool rows saved as Input/Output text.
    legacy_state = json.loads(saved)
    legacy_agent = legacy_state["agents"][0]
    assert legacy_state["agents"][2]["compactThreshold"] == 0  # Explicit Off survives restart.
    legacy_state["agents"][1].pop("compactThreshold")  # Old state without a threshold gets the default.
    legacy_agent["toolSerial"] += 1
    legacy_agent["transcript"] += (
        f'\x1eTool: {legacy_agent["toolSerial"]} edit [Done]\nnotes.txt\nInput:\n{{"path":"notes.txt"}}\nOutput:\n'
        + json.dumps({"details": {"diff": "-1 old\n+1 new"}}, indent=2)
    )
    saved = json.dumps(legacy_state).encode()
    state_path.write_bytes(saved)

    initial_launches = launches(build)
    with start(work, display, "resumed", state_home):
        reopened = request(build, GET)
        assert reopened.ok and reopened.count == 3 and reopened.selected == reopened.id == 3
        alias = work.parent / "alias"
        alias.symlink_to(work, target_is_directory=True)
        with start(alias, display, "contender", state_home) as (app, log):
            wait_for(app, log, "Could not lock workspace state")
        test_isolation(work, display, state_home, saved)
        assert state_path.read_bytes() == saved
        assert not reopened.agent(1).running and not reopened.agent(2).running
        for offset, (id, provider, used, capacity) in enumerate((
            (3, "agy", 314, 1048576), (1, "pi", (1 << 64) - 1, 300000), (2, "claude", 160, 200000),
        )):
            request(build, GET, id)
            until(lambda: request(build, GET, id).status == b"Ready", f"ready before prompting {provider}")
            expect_context(build, id, used, capacity)
            view = request(build, GET, id)
            agent = view.agent(id)
            assert agent.running and not agent.busy and not view.live_size
            assert agent.compact_threshold == (0 if provider == "agy" else 250_000)
            assert agent.name == provider.upper().encode()
            assert all(getattr(agent, key) == value for key, value in CONFIGS[provider].items())
            assert view.transcript.startswith(old_history[id])
            assert b"Partial answer" in view.transcript and b"[Turn interrupted]" in view.transcript
            if id == 1:
                assert b'edit [Done]\nnotes.txt\n@tool\n' in view.transcript
                assert b'"diff":"-1 old\\n+1 new"' in view.transcript
                assert b'\nInput:\n' not in view.transcript
            index = len(initial_launches) + offset
            assert len(launches(build)) == index + 1
            assert session_open(build, index) == {"session": entries[id - 1]["session"], "resume": True}
            assert Mcp(build, index, provider).authorization != Mcp(build, id - 1, provider).authorization
            pid = launches(build)[index].split()[1]
            assert not (build / f"mcp-input-{pid}.jsonl").exists()
            prompt(build, id, NEXT, f"{provider} turn 2:".encode())
            view = request(build, GET, id)
            assert view.transcript.startswith(old_history[id])
            assert view.transcript.count(FIRST) == 2  # User prompt and fake provider echo.
            assert b"Replayed AGY text" not in view.transcript
            inputs = (build / f"mcp-input-{pid}.jsonl").read_text().splitlines()
            assert list(map(json.loads, inputs)) == [["prompt", NEXT.decode()]]
        assert request(build, CREATE, name=b"New ID", **CONFIGS["pi"]).selected == 5
        assert request(build, GET, 3).selected == 3
    assert state_path.stat().st_ino != saved_inode

    # Keep Clanker state, but remove the provider's corresponding conversation.
    for entry in entries:
        (build / "fake-provider-sessions" / f"{entry['provider']}-{entry['session']}").unlink()
    before_failures = len(launches(build))
    with start(work, display, "unavailable", state_home):
        for offset, (id, error) in enumerate(((3, b"AGY session/resume failed"),
                                               (1, b"Pi did not open the saved session"),
                                               (2, b"Session not found"))):
            until(lambda: error in request(build, GET, id).status, f"visible error for agent {id}")
            assert not request(build, GET, id).agent(id).running
            index = before_failures + offset
            assert len(launches(build)) == index + 1
            assert session_open(build, index) == {"session": entries[id - 1]["session"], "resume": True}
            pid = launches(build)[index].split()[1]
            assert not (build / f"mcp-input-{pid}.jsonl").exists()
    assert [agent["session"] for agent in json.loads(state_path.read_bytes())["agents"][:3]] == [
        entry["session"] for entry in entries
    ]

    state = json.loads(state_path.read_bytes())
    state["agents"][0]["session"] = "not-a-uuid"
    del state["agents"][1]["session"]
    state["agents"][2]["session"] = None
    publish(state_path, json.dumps(state).encode())
    state_path.chmod(0o600)
    before_failures = launches(build)
    with start(work, display, "invalid-identities", state_home):
        assert request(build, LIST).count == 4
        for id in range(1, 4):
            refused = request(build, PROMPT, id, prompt=b"Do not launch")
            assert not refused.ok and b"missing or invalid" in refused.status
        assert launches(build) == before_failures

    bad_state = b'{"version":1} garbage'
    state_path.write_bytes(bad_state)
    with start(work, display, "invalid-state", state_home) as (app, log):
        wait_for(app, log, "Could not read workspace state")
    assert state_path.read_bytes() == bad_state
    assert launches(build) == before_failures


def test_namespaces(root, display, state_home):
    extra = root.parent / "extra namespace"
    alias = root.parent / "extra alias"
    prepare_chat_workspace(root)
    prepare_chat_workspace(extra)
    alias.symlink_to(extra, target_is_directory=True)
    root_build, extra_build = root / "build", extra / "build"
    catalog = state_home / "clanker" / "namespaces.json"
    root_artifact = root / "notes.txt"
    extra_artifact = extra / "notes.txt"
    root_artifact.write_text("private-test-root-file-body")
    extra_artifact.write_text("private-test-extra-file-body")
    binary = extra / "artifact.bin"
    binary.write_bytes(b"\0\xff")
    os.mkfifo(extra / "pipe.txt")
    image = extra / "artifact.webp"
    image.write_bytes(base64.b64decode("UklGRjgAAABXRUJQVlA4ICwAAACQAQCdASoMAAcAAgA0JaACdLoAA5gA/vjdX/+Rx/+Rx/+Rx/8jj9SMMXMgAA=="))
    with start(root, display, "namespaces", state_home) as (app, log):
        first = request(root_build, LIST)
        assert first.ok and first.namespace_id == 1 and not first.count
        before = json.loads(catalog.read_bytes())["folders"]
        assert before == [{"path": str(root), "expanded": True}]
        added = request(root_build, ADD_FOLDER, prompt=os.fsencode(alias))
        assert added.ok and added.namespace_id == 1
        duplicate = request(root_build, ADD_FOLDER, prompt=os.fsencode(extra))
        assert not duplicate.ok and b"already" in duplicate.status
        assert not request(root_build, ADD_FOLDER, prompt=os.fsencode(root / "missing")).ok
        assert request(root_build, TOGGLE_FOLDER, namespace_id=2).ok

        a = request(root_build, CREATE, name=b"Root Pi", namespace_id=1, **CONFIGS["pi"])
        assert a.ok and a.id == 1 and a.namespace_id == 1
        prompt(root_build, 1, b"Only in root", b"pi turn 1: Only in root")
        prompt(root_build, 1, b"Present deliverable", b"pi turn 2: Present deliverable")
        old = request(root_build, GET, 1)
        live_order = old.transcript.split(b"\x1eYou: Present deliverable", 1)[1]
        markers = (b"Before file", b"Prepare artifact", b"\x1eAttach: ", b"head notes.txt", b"pi turn 2: Present deliverable")
        assert [live_order.index(marker) for marker in markers] == sorted(live_order.index(marker) for marker in markers)
        for id, (provider, config) in enumerate(CONFIGS.items(), 1):
            child = request(root_build, CREATE, name=provider.encode(), namespace_id=2, **config)
            assert child.ok and child.namespace_id == 2 and child.id == id
            prompt(root_build, id, b"Only in extra", f"{provider} turn 1: Only in extra".encode())
        assert len(launches(root_build)) == 1
        assert [line.split()[0] for line in launches(extra_build)] == list(CONFIGS)
        root_client = Mcp(root_build, 0, "pi")
        extra_client = Mcp(extra_build, 0, "pi")
        assert [a["name"] for a in root_client.tool(LIST_AGENTS, {})["agents"]] == ["Root Pi"]
        assert [a["name"] for a in extra_client.tool(LIST_AGENTS, {})["agents"]] == list(CONFIGS)
        assert root_client.tool(ATTACH_FILES, {"paths": ["notes.txt"]}) == {"state": "presented"}
        # Batch failure is atomic. Absolute paths outside the namespace are allowed.
        extra_client.tool(ATTACH_FILES, {"paths": ["notes.txt", "not-found.txt"]}, error=True)
        extra_client.tool(PREVIEW_FILE, {"path": "pipe.txt"}, error=True)
        assert extra_client.tool(ATTACH_FILES, {"paths": ["notes.txt", str(root_artifact), "artifact.bin"]}) == {"state": "presented"}
        assert extra_client.tool(PREVIEW_FILE, {"path": "artifact.webp"}) == {"state": "presented"}
        assert request(root_build, GET, 1, namespace_id=2).ok
        wait_for(app, log, "Texture loaded successfully (12x7 | R8G8B8A8 | 1 mipmaps)")
        saved = json.loads(catalog.read_bytes())["folders"]
        assert [entry["path"] for entry in saved] == [str(root), str(extra)]
        assert saved[1]["expanded"] is False

        same_id = request(root_build, GET, 1, namespace_id=2, history_namespace=1,
                          history_id=1, history_at=old.history_end)
        assert same_id.namespace_id == 2 and same_id.history_at == 0
        assert b"Only in extra" in same_id.transcript and b"Only in root" not in same_id.transcript
        assert same_id.transcript.count(b"\x1eAttach: ") == 1
        assert b"\x1eAttach: " + json.dumps([str(extra_artifact), str(root_artifact), str(binary)], separators=(",", ":")).encode() in same_id.transcript
        assert b"\x1ePreview: " + json.dumps([str(image)]).encode() in same_id.transcript
        assert b"private-test-" not in same_id.transcript
        root_again = request(root_build, GET, 1, namespace_id=1)
        assert b"Only in root" in root_again.transcript and b"Only in extra" not in root_again.transcript
        assert b"\x1eAttach: " + json.dumps([str(root_artifact)]).encode() in root_again.transcript
        assert b"artifact.webp" not in root_again.transcript
        edited = request(root_build, EDIT, 1, namespace_id=2, name=b"Extra Pi", **CONFIGS["pi"])
        assert edited.ok and edited.namespace_id == 1 and edited.agent(1).name == b"Root Pi"
        assert request(root_build, GET, 1, namespace_id=2).agent(1).name == b"Extra Pi"

    assert stat.S_IMODE(catalog.stat().st_mode) == 0o600
    assert len(json.loads(state_file(state_home, root).read_bytes())["agents"]) == 1
    assert len(json.loads(state_file(state_home, extra).read_bytes())["agents"]) == 3
    with start(root, display, "namespaces-reopened", state_home):
        opened = request(root_build, GET)
        assert opened.ok and opened.namespace_id == 2 and opened.id == 1 and opened.agent(1).name == b"Extra Pi"
        assert b"Only in extra" in opened.transcript
        assert b"\x1eAttach: " in opened.transcript and b"\x1ePreview: " in opened.transcript
        assert b"private-test-" not in opened.transcript
        assert json.loads(catalog.read_bytes())["folders"][1]["expanded"] is False
        prompt(root_build, 1, b"Resume extra", b"pi turn 2: Resume extra")
        assert session_open(extra_build, 3) == {**session_open(extra_build, 0), "resume": True}
    with start(extra, display, "namespaces-shared", state_home):
        opened = request(extra_build, GET)
        assert opened.namespace_id == 2 and opened.agent(1).name == b"Extra Pi"
        other = request(extra_build, GET, 1, namespace_id=1)
        assert other.namespace_id == 1 and b"Only in root" in other.transcript


def test_copilot(work, display, state_home):
    prepare_chat_workspace(work)
    build = work / "build"
    config = dict(provider=b"copilot", model=b"auto", thinking=b"default")
    with start(work, display, "copilot", state_home):
        used = request(build, CREATE, name=b"Copilot conversation", **config).id
        prompt(build, used, b"First message", b"copilot turn 1: First message")
        assert b"requested permission" not in request(build, GET, used).transcript
        idle = request(build, CREATE, name=b"Unused Copilot agent", **config).id
        until(lambda: request(build, GET, idle).status == b"Ready", "empty Copilot session ready")
        used_session, idle_session = session_open(build, 0), session_open(build, 1)
        assert not used_session["resume"] and not idle_session["resume"]
        client = Mcp(build, 0, "copilot")
        copilot = next(agent for agent in client.tool(LIST_AGENTS, {})["agents"] if agent["agent_id"] == used)
        assert copilot["harness"] == "copilot" and copilot["provider"] == "github"
    with start(work, display, "copilot-reopen", state_home):
        prompt(build, idle, b"Start fresh", b"copilot turn 1: Start fresh")
        prompt(build, used, b"Continue", b"copilot turn 2: Continue")
        assert session_open(build, 2)["resume"] is False
        assert session_open(build, 2)["session"] != idle_session["session"]
        assert session_open(build, 3) == used_session | {"resume": True}
        assert b"Replayed AGY text" not in request(build, GET, used).transcript
        prompt(build, used, b"Request restricted permission", b"copilot turn 3: Request restricted permission")
        assert b"Copilot requested permission" in request(build, GET, used).transcript
        assert request(build, PROMPT, used, prompt=b"Wait for cancellation").ok
        until(lambda: b"Partial answer" in request(build, GET, used).transcript, "Copilot partial reply")
        assert request(build, CANCEL, used).ok
        until(lambda: request(build, GET, used).status == b"Ready", "Copilot turn cancelled")

        edited = config | {"model": b"gpt-5.4", "thinking": b"high"}
        assert request(build, EDIT, used, name=b"Copilot conversation", **edited).ok
        until(lambda: request(build, GET, used).status == b"Ready", "Copilot model change")
        assert session_open(build, 4) == used_session | {"resume": True}
        prompt(build, used, b"After model change", b"copilot turn 4: After model change")
        assert request(build, EDIT, used, name=b"Copilot conversation", **(edited | {"thinking": b"default"})).ok
        until(lambda: request(build, GET, used).status == b"Ready", "Copilot reset to Default")
        assert session_open(build, 5) == used_session | {"resume": True}
        prompt(build, used, b"After thinking change", b"copilot turn 5: After thinking change")
        pid = launches(build)[5].split()[1]
        assert (build / f"mcp-input-{pid}.jsonl").read_text().splitlines() == [
            '["set_config_option", "default"]', '["prompt", "After thinking change"]',
        ]


def main():
    with chat_window() as (work, display, state_home):
        test_workspace(work, display, state_home)
        test_default_path(work, display)
        test_namespaces(work.parent / "namespace root", display, state_home / "namespace-tests")
        test_copilot(work.parent / "copilot workspace", display, state_home / "copilot-tests")
    print("PASS: workspace and namespace persistence, canonical deduplication, working directory isolation, and provider resume")


if __name__ == "__main__":
    main()
