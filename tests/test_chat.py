"""Exercise the in-process Agents manager and live Clanker reloads under Xvfb."""

from collections import namedtuple
from contextlib import contextmanager
from ctypes import Structure, c_char, c_char_p, c_uint32, c_uint64, c_void_p, sizeof
import json
import os
from pathlib import Path
import re
import select
import shutil
from struct import calcsize, unpack_from
import subprocess
import tempfile
import time

from test_reload import FIXTURES, ROOT, copy_loader, send, wait_for


(LIST, GET, CREATE, PROMPT, EDIT, CANCEL, DELETE, ANSWER, DISMISS_QUESTION, COMPACT,
 ADD_FOLDER, TOGGLE_FOLDER, TOGGLE_TREE, CLOSE_FOLDER, STOP_CLOSE_FOLDER,
 MOVE_FOLDER, MOVE_AGENT, RESET, BTW, STOP, STOP_FOLDER) = range(1, 22)
AGENT_LIMIT = 32
NAME_CAP = 64
CHAT_FIXTURE = "tests/fixtures/chat_manager.c"
CHAT_MAILBOX = "tests/fixtures/agent_mailbox.h"
AGENT_MODULE = Path("modules/agent")
STATE_VERSION = AGENT_MODULE / "agent_manager.h"
CLI_LAUNCH_LOG = "chat-cli-launches"
REQUEST_FILE = "chat-test.request"
REPLY_FILE = "chat-test.reply"
CONFIG_FIELDS = [("provider", c_char * 8), ("model", c_char * 128), ("thinking", c_char * 16)]


Question = namedtuple("Question", "id count texts", defaults=(0, 0, ()))


class QuestionAnswer(Structure):
    _fields_ = [("choices", c_uint32), ("text", c_char_p)]


class Request(Structure):
    _fields_ = [("command", c_uint32), ("id", c_uint32), *CONFIG_FIELDS,
                ("prompt", c_char_p), ("name", c_char * NAME_CAP),
                ("history_id", c_uint32), ("history_at", c_uint64),
                ("question_id", c_uint32), ("answers", QuestionAnswer * 3), ("compact_threshold", c_uint32),
                ("namespace_id", c_uint32), ("history_namespace", c_uint32), ("history_revision", c_uint64),
                ("auto_claim_todos", c_uint32), ("initial_prompt", c_char_p),
                ("skills", c_void_p), ("take_unsent", c_uint32), ("before", c_uint32),
                ("set_parent", c_uint32), ("parent_id", c_uint32), ("desk", c_uint32), ("avatar", c_uint32)]


class Summary(Structure):
    _fields_ = [("id", c_uint32), ("running", c_uint32), ("busy", c_uint32),
                ("context_used", c_uint64), ("context_capacity", c_uint64),
                ("name", c_char * NAME_CAP), *CONFIG_FIELDS,
                ("waiting", c_uint32), ("parent_id", c_uint32), ("compact_threshold", c_uint32),
                ("collapsed", c_uint32), ("auto_claim_todos", c_uint32), ("background_active", c_uint32),
                ("starting", c_uint32), ("failed", c_uint32), ("desk", c_uint32), ("avatar", c_uint32)]


class Reply(Structure):
    _fields_ = [(name, c_uint32) for name in ("id", "count", "selected", "ok")]
    _fields_ += [("agents", Summary * AGENT_LIMIT), ("status", c_char * 160),
                 *[(name, c_uint64) for name in ("history_at", "history_end", "live_size")], ("question_pointer", c_void_p),
                 ("namespace_id", c_uint32), ("history_revision", c_uint64),
                 ("opening_queued", c_uint32), ("unsent_size", c_uint64)]


    def agent(self, id):
        return next(agent for agent in self.agents[:self.count] if agent.id == id)


def publish(path, data):
    staged = path.with_suffix(path.suffix + ".tmp")
    staged.write_bytes(data)
    staged.replace(path)


def request(path, command, id=0, **kwargs):
    response = path / REPLY_FILE
    assert not response.exists(), "Unconsumed chat reply"
    answers = kwargs.pop("answers", (QuestionAnswer * 3)())
    initial_prompt = kwargs.pop("initial_prompt", None)
    texts = [kwargs.pop("prompt", b""), *(answer.text or b"" for answer in answers), initial_prompt or b""]
    assert all(b"\0" not in text for text in texts)
    wire_answers = (QuestionAnswer * 3)(*(QuestionAnswer(answer.choices) for answer in answers))
    header = Request(command, id, answers=wire_answers, initial_prompt=b"" if initial_prompt is not None else None, **kwargs)
    publish(path / REQUEST_FILE, bytes(header) + b"\0".join(texts) + b"\0")
    until(response.exists, f"chat reply to command {command}, agent {id}")
    data = response.read_bytes()
    response.unlink()
    reply = Reply.from_buffer_copy(data)
    body = data[sizeof(Reply):]
    reply.question = Question()
    if reply.question_pointer:
        id, count = unpack_from("=II", body)
        *texts, body = body[calcsize("=II"):].split(b"\0", count)
        reply.question = Question(id, count, texts)
    assert len(body) == reply.history_end - reply.history_at + reply.live_size + reply.unsent_size
    reply.transcript = body[:len(body) - reply.unsent_size]
    reply.unsent = body[len(reply.transcript):]
    return reply


def until(check, label, *, timeout=8):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(0.02)
    raise AssertionError(f"Timed out waiting for {label}")


def completed(path, id, text):
    reply = request(path, GET, id)
    return not reply.agent(id).busy and text in reply.transcript


def prompt(path, id, text, answer):
    assert request(path, PROMPT, id, prompt=text).ok
    until(lambda: completed(path, id, answer), answer)


COMPACTION_RUNNING = b" Compact context [Running]\n"
COMPACTION_DONE = b" Compact context [Done]\n"
COMPACTION_FAILED = b" Compact context [Failed]\n"


def wait_for_compaction(path, id, previous_count):
    def finished():
        reply = request(path, GET, id)
        return reply if not reply.agent(id).busy and reply.transcript.count(COMPACTION_DONE) == previous_count + 1 else None

    reply = until(finished, f"agent {id} completed compaction")
    assert reply.status == b"Ready"
    return reply


def context_of(reply, id):
    summary = reply.agent(id)
    return summary.context_used, summary.context_capacity


def expect_context(path, id, used, capacity):
    until(lambda: context_of(request(path, LIST), id) == (used, capacity), f"agent {id} context")


def package_flags(work, *packages):
    return subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", *packages], cwd=work, text=True,
    ).split()


def register_chat(app, work, source, compiler_prefix=()):
    runtime = [AGENT_MODULE / name for name in (
        "agent_manager.c", "agent_content.c", "agent_protocol.c", "agent_protocol_launch.c", "agent_protocol_claude.c",
        "agent_protocol_pi.c", "agent_protocol_codex.c", "agent_protocol_acp.c",
        "agent_mcp.c", "agent_mcp_http.c", "agent_background.c", "agent_fork.c", "agent_browser.c", "agent_todo.c", "state_writer.c",
        "agent_workspace.c", "platform_process_linux.c", "platform_file_linux.c", "platform_socket_linux.c",
        "voice_capture.c", "voice_transcribe.c", "connection_probe.c", "model_catalog.c", "chat_editor.c", "chat_input.c", "chat_settings.c",
        "chat_markdown.c", "chat_tool.c", "chat_transcript.c", "agent_options.c", "chat_file.c", "chat_video.c",
    )]
    watch = (*runtime, STATE_VERSION, *(AGENT_MODULE / name for name in (
        "agent_protocol.h", "agent_protocol_internal.h", "agent_mcp.h", "agent_mcp_http.h", "agent_background.h", "agent_fork.h", "agent_browser.h", "agent_todo.h", "state_writer.h", "agent-mcp.ts", "voice_capture.h",
        "agent_workspace.h", "agent_content.h", "platform.h", "voice_recorder.h", "voice_transcribe.h", "connections.h", "model_catalog.h", "chat.h",
        "chat_editor.h", "chat_input.h", "chat_settings.h", "chat_markdown.h", "chat_tool.h", "chat_transcript.h", "agent_options.h", "chat_file.h", "chat_video.h",
    )), "src/module.h", "src/command.h", "src/ui.h", "vendor/aids.h")
    if source == CHAT_FIXTURE:
        watch += (AGENT_MODULE / "chat.c",)
    flags = package_flags(work, "raylib", "glfw3", "json-c", "libcurl", "libcrypto", "libllhttp", "md4c", "stb", "libwebp", "gio-2.0", "mpv") + ["-lm"]
    if source == CHAT_FIXTURE:
        flags += ["-Wl,--wrap=platform_process_stop", "-Wl,--wrap=platform_state_replace", "-Wl,--wrap=platform_state_remove"]
    command = ("register", source, *watch, "--", *compiler_prefix, "clang", "-std=c17", "-Wall", "-Wextra", "-Werror", "-O2",
               "-fPIC", "-shared", "-Wl,-z,defs", "{source}", *runtime, "-o", "{output}", "-pthread", *flags)
    send(app, " ".join(map(str, command)) + "\n")


def assert_no_registry_socket(build):
    assert not (build / "agent-service").exists()
    assert not any(path.is_socket() for path in build.rglob("*"))


def launches(build):
    return (build / CLI_LAUNCH_LOG).read_text().splitlines()


def session_open(build, index):
    _, pid = launches(build)[index].split()
    return json.loads((build / f"session-open-{pid}.json").read_text())


def test_chat(work, display, state_home):
    env = os.environ | {
        "XDG_STATE_HOME": str(state_home),
        "DISPLAY": f":{display}",
        "XDG_SESSION_TYPE": "x11",
        "LIBGL_ALWAYS_SOFTWARE": "1",
        "PATH": f"{work / 'fake-bin'}:{os.environ['PATH']}",
    }
    env.pop("WAYLAND_DISPLAY", None)
    app_log = work / "app.log"
    with app_log.open("wb") as app_out, subprocess.Popen(
        ["./build/linker"], cwd=work, env=env, stdin=subprocess.PIPE,
        stdout=app_out, stderr=app_out,
    ) as app:
        path = work / "build"
        try:
            started = wait_for(app, app_log, "Ready:")
            assert_no_registry_socket(path)
            # Register the uninstrumented module too. It must load without a registry service.
            production = AGENT_MODULE / "chat.c"
            register_chat(app, work, production)
            active = wait_for(app, app_log, f"{production}: Activated generation 1", start=started)
            wait_for(app, app_log, "Iosevka-Term.ttf", start=active)
            assert_no_registry_socket(path)
            send(app, f"unregister {production}\n")
            wait_for(app, app_log, f"{production}: Unregistered", start=active)

            register_chat(app, work, CHAT_FIXTURE)
            active = wait_for(app, app_log, f"{CHAT_FIXTURE}: Activated generation 1")
            assert request(path, LIST).count == 0
            assert_no_registry_socket(path)
            claude = dict(provider=b"claude", model=b"test-opus", thinking=b"max")
            pi = dict(provider=b"pi", model=b"test/gpt", thinking=b"minimal")
            agy = dict(provider=b"agy", model=b"gemini-4-neon", thinking=b"xhigh")
            other_pi = pi | {"model": b"test/other-gpt"}
            assert not request(path, CREATE, name=b"Pi", provider=b"pi", thinking=b"low").ok
            assert not request(path, CREATE, name=b"Pi", **(pi | {"model": b"gpt"})).ok
            assert not request(path, CREATE, name=b"AGY", **(agy | {"thinking": b"max"})).ok
            for name in (b"", b"  ", b"Bad\nname"):
                assert not request(path, CREATE, name=name, **pi).ok
            assert request(path, LIST).count == 0

            settings = ((b"Claude", claude), (b"Pi", pi), (b"AGY", agy), (b"Other Pi", other_pi))
            for id, (name, config) in enumerate(settings, 1):
                created = request(path, CREATE, name=b" " + name + b" ", **config)
                agent = created.agent(id)
                assert created.ok and created.id == created.selected == id and agent.running
                assert agent.name == name and all(getattr(agent, key) == value for key, value in config.items())
                assert context_of(created, id) == (0, 0)
                until(lambda: request(path, GET, id).status == b"Ready", f"ready agent {id}")
                if id == 1:
                    assert request(path, COMPACT, id).ok
                    until(lambda: completed(path, id, COMPACTION_FAILED),
                          "Claude local command failure without a compaction boundary")
                    failed = request(path, GET, id)
                    assert failed.status == b"Ready" and b"No messages to compact" in failed.transcript
                    assert failed.transcript.count(b"\x1e") == 1
                prompt(path, id, b"First message", config["provider"] + b" turn 1: First message")
            for id, title, preview, output in (
                (1, b"Read [Done]", b"notes.txt", b"Claude tool output"),
                (2, b"bash [Done]", b"head notes.txt", b"Pi tool output"),
                (3, b"Read files [Failed]", b"notes.txt", b"AGY tool output"),
                (4, b"bash [Done]", b"head notes.txt", b"Pi tool output"),
            ):
                transcript = request(path, GET, id).transcript
                transcript = transcript[transcript.index(b"\x1eYou: First message"):]
                assert transcript.count(b"\x1eTool: ") == 1
                assert title + b"\n" + preview + b"\n@tool\n" in transcript
                assert output in transcript
                assert transcript.count(b"\x1eAgent: Before the tool.") == 1
                assert transcript.index(b"\x1eAgent: Before the tool.") < transcript.index(b"\x1eTool: ")
                assert transcript.index(b"\x1eTool: ") < transcript.index(b" turn 1: First message")
            assert b'"startLine":12,"numLines":1,"content":"line from file"' in request(path, GET, 1).transcript
            assert b'"durationMs":1200' in request(path, GET, 2).transcript
            assert b'"text":"ACP result body"' in request(path, GET, 3).transcript
            expect_context(path, 1, 160, 200000)
            expect_context(path, 2, 123, 300000)
            expect_context(path, 3, 314, 1048576)
            expect_context(path, 4, 123, 100000)
            assert b"permission" in request(path, GET, 3).transcript.lower()
            assert b"First message" in request(path, GET, 4).transcript

            assert request(path, PROMPT, 1, prompt=b"Hold while UI reloads").ok
            assert not request(path, COMPACT, 1).ok
            wait_for(app, path / "chat-held", "ready")
            busy_reset = request(path, RESET, 1)
            assert not busy_reset.ok and b"idle" in busy_reset.status and busy_reset.agent(1).busy
            assert b"First message" in busy_reset.transcript
            until(lambda: b"Read [Running]\nnotes.txt\n" in request(path, GET, 1).transcript, "live tool call")
            live_before = request(path, GET, 1)
            assert live_before.transcript.rindex(b"\x1eAgent: Before the tool.") < live_before.transcript.rindex(b"\x1eTool: ")
            delta = request(path, GET, 1, history_id=1, history_namespace=live_before.namespace_id,
                            history_at=live_before.history_end)
            assert delta.history_at == delta.history_end == live_before.history_end
            assert delta.transcript == live_before.transcript[live_before.history_end:]
            original_children = launches(path)
            assert len(original_children) == 4
            request(path, GET, 4)  # Restore selection before editing an unselected agent.
            rejected = request(path, EDIT, 1, name=b"Not applied", **pi)
            assert not rejected.ok and b"working" in rejected.status
            assert rejected.agent(1).name == b"Claude" and rejected.agent(1).busy
            assert rejected.agent(1).provider == b"claude" and context_of(rejected, 1) == (160, 200000)
            assert not request(path, DELETE, 1).ok
            assert request(path, LIST).selected == 4
            renamed = request(path, EDIT, 1, name=b" Working Claude ", **claude)
            assert renamed.ok and renamed.id == renamed.selected == 4
            assert renamed.agent(1).name == b"Working Claude" and renamed.agent(1).busy
            flags = " ".join(package_flags(work, "raylib"))
            send(app, "register resize_window.c src/module.h -- "
                      "cc -shared -fPIC -Isrc {source} -o {output} " + flags + "\n")
            wait_for(app, app_log, "Test window resized")
            version_header = work / STATE_VERSION
            compatible = version_header.read_bytes()
            incompatible, changed = re.subn(
                rb"(?m)^(#define AGENT_MANAGER_STATE_VERSION )(\d+)u$",
                lambda match: match[1] + str(int(match[2]) + 1).encode() + b"u", compatible,
            )
            assert changed == 1
            publish(version_header, incompatible)
            rejected_at = wait_for(app, app_log, f"{CHAT_FIXTURE}: New module rejected live state", start=active)
            assert f"{CHAT_FIXTURE}: Activated generation 2" not in app_log.read_text()
            assert request(path, LIST).selected == 4
            still_live = request(path, GET, 1)
            assert still_live.agent(1).busy and still_live.agent(1).name == b"Working Claude"
            assert still_live.transcript == live_before.transcript
            prompt(path, 3, b"After rejected reload", b"agy turn 2: After rejected reload")
            assert launches(path) == original_children

            publish(version_header, compatible)
            wait_for(app, app_log, f"{CHAT_FIXTURE}: Activated generation 3", start=rejected_at)
            assert request(path, LIST).selected == 3
            adopted = request(path, GET, 1)
            assert adopted.agent(1).busy and adopted.agent(1).name == b"Working Claude"
            assert adopted.transcript == live_before.transcript
            assert launches(path) == original_children
            assert_no_registry_socket(path)
            (path / "chat-release").touch()
            until(lambda: completed(path, 1, b"claude turn 2: Hold while UI reloads"), "reply after reload")
            transcript = request(path, GET, 1).transcript
            assert transcript.count(b"Read [Done]") == transcript.count(b"Claude tool output") == 2
            assert b"[Running]" not in transcript
            for id, answer in ((2, b"pi turn 2"), (3, b"agy turn 3"), (4, b"pi turn 2")):
                prompt(path, id, b"After UI reload", answer + b": After UI reload")
            assert launches(path) == original_children

            before = request(path, GET, 2)
            assert b"First message" in before.transcript and b"After UI reload" in before.transcript
            assert request(path, LIST).selected == 2
            expect_context(path, 1, 260, 200000)
            expect_context(path, 2, 246, 300000)
            expect_context(path, 3, 942, 1048576)
            expect_context(path, 4, 246, 100000)

            assert not request(path, EDIT, 2, name=b"Incomplete").ok
            assert not request(path, EDIT, 2, name=b" ", **pi).ok
            assert not request(path, EDIT, 2, name=b"Invalid config", **(pi | {"thinking": b"invalid"})).ok
            assert not request(path, EDIT, AGENT_LIMIT, name=b"Unknown", **pi).ok
            assert request(path, GET, 2).agent(2).name == b"Pi"
            renamed = request(path, EDIT, name=b"Primary Pi", **pi)
            assert renamed.ok and renamed.agent(2).name == b"Primary Pi"
            assert renamed.transcript == before.transcript and context_of(renamed, 2) == (246, 300000)
            prompt(path, 2, b"After rename", b"pi turn 3: After rename")
            expect_context(path, 2, 369, 300000)

            for config, message, turn, expected in (
                (other_pi, b"New model", b"4", (492, 100000)),
                (other_pi | {"thinking": b"high"}, b"New thinking", b"5", (715, 100000)),
                (agy, b"New harness", b"1", (314, 1048576)),
            ):
                before = request(path, GET, 2)
                edited = request(path, EDIT, 2, name=b"Primary agent", **config)
                summary = edited.agent(2)
                assert edited.ok and edited.id == edited.selected == 2 and edited.count == 4
                assert summary.name == b"Primary agent" and summary.running
                assert all(getattr(summary, key) == value for key, value in config.items())
                # Only another harness clears the conversation.
                assert edited.transcript == (b"" if config is agy else before.transcript)
                assert context_of(edited, 2) == (0, 0)
                until(lambda: request(path, GET, 2).status == b"Ready", "edited agent ready")
                prompt(path, 2, message, config["provider"] + b" turn " + turn + b": " + message)
                expect_context(path, 2, *expected)
            expect_context(path, 4, 246, 100000)

            for id, provider in ((1, b"claude"), (2, b"agy"), (4, b"pi")):
                live = request(path, PROMPT, id, prompt=b"Wait for cancellation")
                assert live.ok and live.agent(id).busy
                until(lambda: b"Partial answer" in request(path, GET, id).transcript, "partial answer")
                if provider == b"pi":
                    pending = request(path, PROMPT, id, prompt=b"Queue without finishing")
                    assert pending.ok and b"\x1eQueued: Queue without finishing" in pending.transcript
                    assert b"\x1eYou: Queue without finishing" not in pending.transcript
                assert request(path, CANCEL, id).ok
                until(lambda: completed(path, id, b"[Turn cancelled]"), "turn cancelled")
                cancelled = request(path, GET, id)
                partial = cancelled.transcript.rindex(b"Partial answer")
                marker = cancelled.transcript.rindex(b"[Turn cancelled]")
                assert partial < marker and cancelled.agent(id).running
                if provider == b"pi":
                    assert b"Queue without finishing" not in cancelled.transcript
                assert request(path, CANCEL, id).ok  # The turn may already be done when Cancel arrives.

                assert request(path, PROMPT, id, prompt=b"Wait for steering").ok
                direction = b"Change direction:\n" + b"Keep this line.\n" * 400 + b"End of redirect."
                if provider == b"pi":
                    (path / "pi-hold-steering").touch()
                pending = request(path, PROMPT, id, prompt=direction)
                assert pending.ok and b"\x1eQueued: " + direction in pending.transcript
                assert b"\x1eYou: " + direction not in pending.transcript
                if provider == b"pi":
                    waiting = request(path, GET, id)
                    assert b"\x1eQueued: " + direction in waiting.transcript
                    assert b"\x1eYou: " + direction not in waiting.transcript
                    (path / "pi-deliver-steering").touch()
                until(lambda: completed(path, id, b": " + direction), "long steered or redirected answer")
                transcript = request(path, GET, id).transcript
                assert transcript.count(b"\x1eYou: " + direction) == 1
                assert b"\x1eQueued: " + direction not in transcript
                assert transcript.count(b"[Turn cancelled]") == (1 if provider == b"pi" else 2)
                prompt(path, id, b"Next prompt", b": Next prompt")

            for id, instructions in ((1, b"Keep decisions"), (4, b"Keep pending work"), (3, b"")):
                before = request(path, GET, id)
                result = request(path, COMPACT, id, prompt=instructions)
                assert result.ok and result.status == b"Compacting" and result.agent(id).busy, (id, result.status)
                assert result.transcript.startswith(before.transcript)
                assert COMPACTION_RUNNING in result.transcript[len(before.transcript):]
                done = wait_for_compaction(path, id, before.transcript.count(COMPACTION_DONE))
                row = done.transcript[len(before.transcript):]
                assert row.startswith(b"\x1eTool: ") and row.count(b"\x1e") == 1
                assert not instructions or instructions in row
            assert context_of(request(path, GET, 1), 1) == (100, 200000)
            assert context_of(request(path, GET, 4), 4) == (100, 100000)
            assert context_of(request(path, GET, 3), 3) == (100, 1048576)
            for id, config in ((1, claude), (3, agy)):
                before = launches(path)
                assert request(path, EDIT, id, name=b"Auto compact", compact_threshold=200, **config).ok
                count = request(path, GET, id).transcript.count(COMPACTION_DONE)
                prompt(path, id, b"Cross the threshold", b": Cross the threshold")
                wait_for_compaction(path, id, count)
                assert launches(path) == before
                assert context_of(request(path, GET, id), id)[0] == 100
            assert not request(path, COMPACT, 3, prompt=b"Focus on tests").ok
            (path / "agy-compact-unconfirmed").touch()
            assert request(path, COMPACT, 3).ok
            until(lambda: completed(path, 3, COMPACTION_FAILED), "unconfirmed AGY compaction")
            unconfirmed = request(path, GET, 3)
            assert b"did not confirm" in unconfirmed.transcript
            assert unconfirmed.agent(3).running and unconfirmed.status == b"Ready"
            unavailable = request(path, COMPACT, 3)
            assert not unavailable.ok and b"did not advertise" in unavailable.status
            assert request(path, EDIT, 3, name=b"AGY threshold", compact_threshold=50, **agy).ok
            prompt(path, 3, b"No native command advertised", b": No native command advertised")
            assert request(path, GET, 3).status == b"Ready"

            assert request(path, PROMPT, 2, prompt=b"Delay cancellation").ok
            redirected = request(path, PROMPT, 2, prompt=b"Discard this redirect")
            assert redirected.ok and redirected.status == b"Redirecting..."
            assert b"\x1eQueued: Discard this redirect" in redirected.transcript
            assert b"\x1eYou: Discard this redirect" not in redirected.transcript
            stopped = request(path, CANCEL, 2)
            assert stopped.ok and stopped.status == b"Cancelling..."
            (path / "cancel-release").touch()
            until(lambda: not request(path, GET, 2).agent(2).busy, "redirect cancelled")
            assert b"Discard this redirect" not in request(path, GET, 2).transcript

            other_history = request(path, GET, 4).transcript
            selected_history = request(path, GET, 2).transcript
            removed = request(path, DELETE, 1)
            assert removed.ok and removed.selected == 2 and removed.transcript == selected_history
            assert [agent.id for agent in removed.agents[:removed.count]] == [2, 3, 4]
            assert not request(path, GET, 1).ok
            assert not request(path, DELETE, 1).ok
            sparse = request(path, GET, 4)
            assert sparse.ok and sparse.id == sparse.selected == 4 > sparse.count
            assert sparse.transcript == other_history
            renamed = request(path, EDIT, 4, name=b"Sparse ID", **other_pi)
            assert renamed.ok and renamed.agent(4).name == b"Sparse ID"
            assert renamed.transcript == other_history
            removed_selected = request(path, DELETE, 4)
            assert removed_selected.ok and removed_selected.id == removed_selected.selected == 2
            assert removed_selected.transcript == selected_history
            assert [agent.id for agent in removed_selected.agents[:removed_selected.count]] == [2, 3]
            new = request(path, CREATE, name=b"New Pi", compact_threshold=246, **pi)
            assert new.ok and new.id == new.selected == 5 > new.count
            assert [agent.id for agent in new.agents[:new.count]] == [2, 3, 5]
            assert new.agent(5).compact_threshold == 246
            prompt(path, 5, b"Below threshold", b"pi turn 1: Below threshold")
            assert request(path, GET, 5).status == b"Ready"
            for n in (2, 3):
                message = f"Pi crosses threshold {n}".encode()
                prompt(path, 5, message, message)
                wait_for_compaction(path, 5, n - 2)
                assert context_of(request(path, GET, 5), 5)[0] == 100
            (path / "pi-compact-high-estimate").touch()
            prompt(path, 5, b"Compaction stays above threshold", b"pi turn 4:")
            wait_for_compaction(path, 5, 2)
            assert context_of(request(path, GET, 5), 5)[0] == 999
            prompt(path, 5, b"Do not loop", b"pi turn 5: Do not loop")
            assert request(path, GET, 5).status == b"Ready"
            pid = launches(path)[-1].split()[1]
            inputs = (path / f"mcp-input-{pid}.jsonl").read_text().splitlines()
            assert inputs.count('["compact", null]') == 3
            assert_no_registry_socket(path)

            before = request(path, GET, 5)
            count = len(launches(path))
            old_session = session_open(path, count - 1)["session"]
            # The client holds old history, so the delta must restart from zero.
            cleared = request(path, RESET, 5, history_id=5, history_namespace=before.namespace_id,
                              history_at=before.history_end, history_revision=before.history_revision)
            assert cleared.ok and cleared.id == cleared.selected == 5 and cleared.agent(5).running
            assert cleared.transcript == b"" and cleared.history_at == cleared.history_end == 0
            assert cleared.history_revision == before.history_revision + 1
            assert context_of(cleared, 5) == (0, 0) and cleared.agent(5).compact_threshold == 246
            until(lambda: request(path, GET, 5).status == b"Ready", "ready after reset")
            assert len(launches(path)) == count + 1
            fresh = session_open(path, count)
            assert not fresh["resume"] and fresh["session"] != old_session
            prompt(path, 5, b"Start over", b"pi turn 1: Start over")
            assert b"Do not loop" not in request(path, GET, 5).transcript
            assert not request(path, RESET, 1).ok

            pids = [int(line.split()[1]) for line in launches(path)]
            send(app, f"unregister {CHAT_FIXTURE}\n")
            wait_for(app, app_log, f"{CHAT_FIXTURE}: Unregistered")
            until(lambda: not any(Path(f"/proc/{pid}").exists() for pid in pids), "provider CLI cleanup")
            assert_no_registry_socket(path)
        except AssertionError as error:
            error.add_note(app_log.read_text(errors="replace"))
            raise
        finally:
            # Let held fake CLIs finish and see EOF even if an assertion fails.
            (path / "chat-release").touch()
            (path / "cancel-release").touch()
            (path / "pi-deliver-steering").touch()
            if app.poll() is None:
                app.terminate()
            app.wait(timeout=5)


def prepare_chat_workspace(work):
    copy_loader(work)
    shutil.copytree(ROOT / AGENT_MODULE, work / AGENT_MODULE)
    for folder in ("assets/skills", "assets/prompts"):
        shutil.copytree(ROOT / folder, work / folder)
    (work / CHAT_FIXTURE).parent.mkdir(parents=True)
    shutil.copyfile(ROOT / CHAT_FIXTURE, work / CHAT_FIXTURE)
    shutil.copyfile(ROOT / CHAT_MAILBOX, work / CHAT_MAILBOX)
    shutil.copyfile(FIXTURES / "resize_window.c", work / "resize_window.c")
    fake_bin = work / "fake-bin"
    fake_bin.mkdir()
    fixture = fake_bin / "backend"
    shutil.copyfile(FIXTURES / "fake_chat_backend.py", fixture)
    fixture.chmod(0o755)
    for name in ("claude", "pi", "agy", "codex", "copilot"):
        (fake_bin / name).symlink_to(fixture)
    subprocess.run(["make"], cwd=work, check=True)


@contextmanager
def chat_window():
    with tempfile.TemporaryDirectory(prefix="clanker-chat-") as temp:
        work = Path(temp) / "workspace"
        state_home = Path(temp) / "xdg" / "state"
        prepare_chat_workspace(work)
        with subprocess.Popen(
            ["Xvfb", "-displayfd", "1", "-screen", "0", "1280x800x24",
             "-nolisten", "tcp"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        ) as xvfb:
            try:
                if not select.select([xvfb.stdout], [], [], 5)[0]:
                    raise RuntimeError("Xvfb did not start")
                display = xvfb.stdout.readline().strip()
                if not display:
                    raise RuntimeError("Xvfb did not report a display")
                yield work, display, state_home
            finally:
                if xvfb.poll() is None:
                    xvfb.terminate()


def main():
    with chat_window() as (work, display, state_home):
        test_chat(work, display, state_home)
    print("PASS: agent lifecycle, stable IDs, context, tools, resize, live reload and rollback, cancellation, and steering")


if __name__ == "__main__":
    main()
