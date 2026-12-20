"""Check one-shot connection probes with fake CLI executables only."""

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
TIMEOUT_MS = 1200
HANDSHAKE = ["initialize", "initialized", "account/read"]
RATE_LIMITS = "account/rateLimits/read"

FAKE = r'''
import json
import os
from pathlib import Path
import signal
import sys
import time

name = Path(sys.argv[0]).name
mode = os.environ[name.upper() + "_MODE"]
with open(name + ".invocations", "a") as out:
    out.write("started\n")
if mode == "hang":
    child = os.fork()
    if child:
        Path(name + ".tmp").write_text(f"{os.getpid()} {child}")
        Path(name + ".tmp").rename(name + ".pids")
    while True:
        signal.pause()
if name == "copilot":
    assert sys.argv[1:] == ["--headless", "--stdio"]
    stream = sys.stdin.buffer
    def expect_request(id_, method):
        header = stream.readline()
        assert header.startswith(b"Content-Length: ") and stream.readline() == b"\r\n"
        request = json.loads(stream.read(int(header.split(b":", 1)[1])))
        assert request == {"jsonrpc": "2.0", "id": id_, "method": method, "params": {}}
        with open("copilot.methods", "a") as out:
            print(method, file=out)

    def frame_for(**message):
        body = json.dumps(dict(jsonrpc="2.0", **message))
        return f"Content-Length: {len(body)}\r\n\r\n{body}"

    def send_frame(**message):
        frame = frame_for(**message)
        for offset in range(0, len(frame), 17):
            print(frame[offset:offset + 17], end="", flush=True)
            time.sleep(0.01)

    expect_request(1, "auth.getStatus")
    auth = mode != "out" if mode != "bad" else "unexpected"
    send_frame(id=1, result={"isAuthenticated": auth})
    if auth is True:
        expect_request(2, "account.getQuota")
        if mode == "quota_hang":
            signal.pause()
        if mode == "quota_error":
            send_frame(id=2, error={"code": -32601, "message": "Method not found"})
        else:
            quota = {"entitlementRequests": 1500, "remainingPercentage": 72.5, "resetDate": "2099-01-01T00:00:00.000Z"}
            if mode == "exhausted":
                quota.update(remainingPercentage=0, resetDate="2099-01-15T12:52:11Z")
            if mode == "unlimited":
                quota.update(entitlementRequests=-1)
            if mode == "invalid_quota":
                quota.update(remainingPercentage=200)
            reply = {"quotaSnapshots": {"premium_interactions": quota}}
            if mode == "buffered_eof":
                notification = frame_for(method="probe/update", params={})
                print(notification * 2 + frame_for(id=2, result=reply), end="", flush=True)
            else:
                send_frame(id=2, result=reply)
    sys.exit(0)
if name == "pi":
    assert sys.argv[1:4] == ["auth", "check", "--model"]
    assert sys.argv[5:] == ["--no-refresh", "--json"]
    model = sys.argv[4]
    with open("pi.models", "a") as out:
        print(model, file=out)
    if mode == "custom":
        mode = {"example/missing": "out", "example/ready": "yes"}[model]
    else:
        assert model == "gemma/gemma-4-12B-it-qat"
    assert not sys.stdin.read()
    status, code = {"yes": ("ready", 0), "out": ("not_ready", 1), "bad": ("invalid", 2)}[mode]
    print(json.dumps({"status": status, "provider": "gemma"}))
    sys.exit(code)
if name == "agy":
    assert sys.argv[1:] == ["usage", "--json"]
    assert not sys.stdin.read()
    if mode == "out":
        print("Error: Please sign in to view account usage. Launch the CLI without arguments to sign in.", file=sys.stderr)
        sys.exit(1)
    if mode == "bad":
        print("Could not load usage", file=sys.stderr)
        sys.exit(1)
    weekly = {"id": "gemini-weekly", "remaining_fraction": 0.125, "reset_time": "2028-03-01T00:00:00Z"}
    five_hour = {"id": "gemini-5h", "remaining_fraction": 0.75}
    if mode == "partial":
        five_hour.pop("remaining_fraction")
    groups = [{"buckets": [{"id": "3p-weekly", "remaining_fraction": 0.1}]},
              {"buckets": [weekly, five_hour]}]
    print(json.dumps({"status": "SUCCESS", "command": {"name": "usage", "data": {"groups": groups}}}))
    sys.exit(0)
if name == "claude" and sys.argv[1] != "auth":
    assert sys.argv[1:] == ["--print", "--input-format", "stream-json", "--output-format", "stream-json",
                            "--verbose", "--safe-mode", "--no-session-persistence"]
    request = json.loads(sys.stdin.readline())
    assert request["type"] == "control_request" and request["request"] == {"subtype": "get_usage"}
    with open("claude.usage", "a") as out:
        out.write("get_usage\n")
    if mode == "quota_hang":
        signal.pause()
    weekly = {"utilization": 62.5, "resets_at": "2028-03-01T00:00:00.243297+00:00"}
    if mode == "partial":
        weekly["resets_at"] = "2028-03-01T00:00:00+02:00"  # Not UTC.
    limits = {"five_hour": {"utilization": 23, "resets_at": "2026-12-16T16:59:59.943256+00:00"},
              "seven_day": weekly, "seven_day_opus": None}
    response = {"subtype": "success", "request_id": request["request_id"],
                "response": {"rate_limits": None if mode == "no_limits" else limits}}
    if mode == "quota_error":
        response = {"subtype": "error", "request_id": request["request_id"], "error": "offline"}
    print(json.dumps({"type": "system", "subtype": "init"}), flush=True)
    print(json.dumps({"type": "control_response", "response": {**response, "request_id": "other"}}), flush=True)
    line = json.dumps({"type": "control_response", "response": response})
    print(line[:10], end="", flush=True)
    time.sleep(0.01)
    print(line[10:], flush=True)
    sys.stdin.read()
    sys.exit(0)
if name == "claude":
    assert sys.argv[1:] == ["auth", "status", "--json"]
    assert not sys.stdin.read()
    if mode == "bad":
        print('{"loggedIn":true}extra')
        sys.exit(0)
    logged_in = mode != "out"
    print(json.dumps({"loggedIn": logged_in, "authMethod": "claude.ai" if logged_in else "none"}, indent=2), flush=True)
    if mode == "auth_hang":
        os.close(1)
        signal.pause()
    sys.exit(0 if logged_in else 1)

assert name == "codex" and sys.argv[1:] == ["app-server", "--stdio", "--config", 'sandbox_mode="danger-full-access"']
for line in sys.stdin:
    request = json.loads(line)
    assert "jsonrpc" not in request
    method = request["method"]
    with open("codex.methods", "a") as out:
        out.write(method + "\n")
    if method == "initialized":
        assert "id" not in request
        continue
    request_id = request["id"]
    if method == "initialize":
        assert request["params"]["clientInfo"]["name"] == "clanker"
        if mode == "drop_input":
            os.close(0)
        reply = {"userAgent": "fake-codex"}
    elif method == "account/read":
        assert request["params"] == {"refreshToken": False}
        if mode == "bad":
            reply = {}  # Missing account is a failure, not signed out.
        else:
            reply = {"account": None if mode == "out" else {"type": "chatgpt"}}
    else:
        assert method == "account/rateLimits/read"
        if mode == "quota_error":
            print(json.dumps({"id": request_id, "error": {"code": -32603, "message": "offline"}}), flush=True)
            continue
        if mode == "oversize":
            print("{" + " " * (64 * 1024), flush=True)
            continue
        if mode == "quota_hang":
            signal.pause()
        secondary = {"usedPercent": 52.5, "windowDurationMins": 10080, "resetsAt": 4000000000}
        if mode == "partial":
            secondary["resetsAt"] = None
        reply = {"rateLimits": {
            "primary": {"usedPercent": 25, "windowDurationMins": 300, "resetsAt": 1730947200},
            "secondary": secondary,
        }}
        print(json.dumps({"method": "account/rateLimits/updated", "params": {"rateLimits": None}}), flush=True)
    # Methods from the server with the same ID are not responses. Split the real
    # response across writes to exercise framing independently of line parsing.
    print(json.dumps({"id": request_id, "method": "fake/serverRequest"}), flush=True)
    response = json.dumps({"id": request_id, "result": reply})
    print(response[:10], end="", flush=True)
    time.sleep(0.01)
    print(response[10:], flush=True)
    if mode == "drop_input":
        signal.pause()
'''


def build(work):
    cc = shlex.split(os.environ.get("CC", "clang"))
    pkg_config = shlex.split(os.environ.get("PKG_CONFIG", "pkg-config"))
    flags_from_packages = shlex.split(subprocess.check_output([*pkg_config, "--cflags", "--libs", "json-c", "gio-2.0"], text=True))
    flags = ["-std=c17", "-Wall", "-Wextra", "-Werror", "-O2", f"-DCONNECTION_TIMEOUT_MS={TIMEOUT_MS}"]
    harness = work / "test-connections"
    subprocess.run([*cc, *flags, ROOT / "tests/fixtures/connections.c", ROOT / "modules/agent/connection_probe.c",
                    ROOT / "modules/agent/platform_process_linux.c", ROOT / "modules/agent/platform_file_linux.c",
                    "-o", harness, "-pthread", *flags_from_packages], check=True)
    return harness


def fixture(work, codex, claude, agy, pi, copilot):
    (work / "bin").mkdir(parents=True)
    for name, mode in (("codex", codex), ("claude", claude), ("agy", agy), ("pi", pi), ("copilot", copilot)):
        if mode != "missing":
            script = work / "bin" / name
            script.write_text(f"#!{sys.executable}\n{FAKE}")
            script.chmod(0o700)
    # The sole PATH entry makes accidental real account calls impossible.
    env = {**os.environ, "PATH": str(work / "bin"), "CODEX_MODE": codex,
           "CLAUDE_MODE": claude, "AGY_MODE": agy, "PI_MODE": pi, "COPILOT_MODE": copilot}
    env.pop("CLANKER_CODEX_ENTRY", None)
    env.pop("CLANKER_PI_ENTRY", None)
    return env


def pids(work):
    return [int(pid) for name in ("codex", "claude", "agy") for pid in (work / f"{name}.pids").read_text().split()]


def assert_stopped(pids, timeout=2):
    deadline = time.monotonic() + timeout
    while True:
        alive = []
        for pid in pids:
            state = Path(f"/proc/{pid}/stat")
            try:
                info = state.read_text().rsplit(")", 1)[1].split()
            except FileNotFoundError:
                continue
            # PID 1 may not immediately reap orphaned grandchildren.
            if info[0] not in {"Z", "X"}:
                alive.append(pid)
        if not alive:
            return
        assert time.monotonic() < deadline, alive
        time.sleep(0.01)


def check_connections(work):
    harness = build(work)

    def run(case, codex, claude, *args, agy="missing", pi="missing", copilot="missing"):
        path = work / case
        env = fixture(path, codex, claude, agy, pi, copilot)
        with subprocess.Popen([harness, *args], env=env, cwd=path, text=True, stdout=subprocess.PIPE) as app:
            try:
                output, _ = app.communicate(timeout=5)
            except subprocess.TimeoutExpired:
                app.kill()
                app.communicate()
                raise
            assert app.returncode == 0
        assert not (path / "build").exists()
        lines = output.splitlines()
        accounts = 5
        assert len(lines) % accounts == 0
        copilot_status = {"yes": "3 1 27.5 2678400 4070908800", "buffered_eof": "3 1 27.5 2678400 4070908800",
                          "out": "2 0", "exhausted": "3 1 100 0 0",
                          "quota_error": "3 0", "quota_hang": "3 0", "unlimited": "3 0", "invalid_quota": "3 0"}.get(copilot, "0 0")
        assert lines[accounts - 1::accounts] == [copilot_status] * (len(lines) // accounts)
        return [line for index, line in enumerate(lines, 1) if index % accounts], path

    windows = "3 2 25 18000 1730947200 52.5 604800 4000000000"
    claude_session = "3 2 23 18000 1797440400"
    claude_windows = claude_session + " 62.5 604800 1835481600"
    agy_weekly = "87.5 604800 1835481600"
    result, path = run("normal", "yes", "yes", "reopen", agy="yes", pi="yes", copilot="yes")
    assert result == [windows, claude_windows, "3 2 25 18000 0 " + agy_weekly, "3 0"] * 2
    assert (path / "pi.invocations").read_text().splitlines() == ["started"] * 2
    assert (path / "copilot.invocations").read_text().splitlines() == ["started"] * 2
    assert (path / "copilot.methods").read_text().splitlines() == ["auth.getStatus", "account.getQuota"] * 2
    assert (path / "agy.invocations").read_text().splitlines() == ["started"] * 2
    assert (path / "codex.methods").read_text().splitlines() == [*HANDSHAKE, RATE_LIMITS] * 2
    assert (path / "claude.invocations").read_text().splitlines() == ["started"] * 4
    assert (path / "codex.invocations").read_text().splitlines() == ["started"] * 2

    result, path = run("custom-pi", "missing", "missing", "pi-models", pi="custom")
    assert result == ["0 0", "0 0", "0 0", "3 0"]
    assert (path / "pi.models").read_text().splitlines() == ["example/missing", "example/ready"]

    result, path = run("out", "out", "out", agy="out", pi="out", copilot="out")
    assert result == ["2 0"] * 4
    assert (path / "copilot.methods").read_text().splitlines() == ["auth.getStatus"]
    assert not (path / "claude.usage").exists()
    assert (path / "codex.methods").read_text().splitlines() == HANDSHAKE
    result, path = run("bad", "bad", "bad", agy="bad", pi="bad", copilot="bad")
    assert result == ["0 0"] * 4
    assert (path / "codex.methods").read_text().splitlines() == HANDSHAKE

    result, _ = run("partial", "partial", "partial", agy="partial")
    assert result == ["3 1 25 18000 1730947200", "3 1 23 18000 1797440400", "3 1 " + agy_weekly, "0 0"]
    result, _ = run("quota-error", "quota_error", "quota_error", copilot="quota_error")
    assert result == ["3 0", "3 0", "0 0", "0 0"]
    result, path = run("closed-pipes", "drop_input", "auth_hang")
    assert result == ["0 0"] * 4 and not (path / "claude.usage").exists()
    assert (path / "codex.methods").read_text().splitlines() == ["initialize"]
    result, _ = run("no-limits", "missing", "no_limits")
    assert result == ["0 0", "3 0", "0 0", "0 0"]
    result, _ = run("oversize", "oversize", "missing")
    assert result == ["3 0", "0 0", "0 0", "0 0"]
    result, _ = run("quota-timeout", "quota_hang", "quota_hang", copilot="quota_hang")
    assert result == ["3 0", "3 0", "0 0", "0 0"]
    for mode in ("exhausted", "unlimited", "invalid_quota", "buffered_eof"):
        run("copilot-" + mode, "missing", "missing", copilot=mode)
    result, _ = run("missing-providers", "missing", "missing")
    assert result == ["0 0"] * 4

    result, path = run("timeout", "hang", "hang", agy="hang")
    assert result == ["0 0"] * 4
    assert_stopped(pids(path))
    result, path = run("destroy", "hang", "hang", "destroy", agy="hang")
    assert result == []
    assert_stopped(pids(path))

    result, path = run("exit", "hang", "hang", "exit", agy="hang")
    assert result == []
    assert_stopped(pids(path))


def test_connections():
    with tempfile.TemporaryDirectory(prefix="clanker-connections-") as temp:
        check_connections(Path(temp))


if __name__ == "__main__":
    test_connections()
    print("PASS: one-shot CLI probes, status and usage parsing, failure and process cleanup")
