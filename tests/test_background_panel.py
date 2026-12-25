"""Exercise the background jobs panel with real processes and Xvfb clicks."""

import json
import os
import subprocess
import sys
from pathlib import Path

from test_chat import ADD_FOLDER, CANCEL, CREATE, GET, PROMPT, chat_window, package_flags, request, until
from test_mcp import BACKGROUND_LIST, BACKGROUND_OUTPUT, BACKGROUND_START, CREATE_AGENT, Mcp, PI
from test_reload import FIXTURES, ROOT
from test_workspace import CONFIGS, start


def test_panel(work, display, state_home):
    build = work / "build"
    probe = build / "job-panel.probe"
    reply = build / "job-panel.json"
    env = os.environ | {"DISPLAY": f":{display}"}

    def snapshot():
        reply.unlink(missing_ok=True)
        probe.touch()
        until(reply.exists, "panel layout probe")
        return json.loads(reply.read_text())

    def panel(test, label):
        try:
            return until(lambda: (result if test(result := snapshot()) else None), label)
        except AssertionError as error:
            result = snapshot()
            for row in result["rows"]:
                row["details"] = row["details"][:250]
            error.add_note(repr(result))
            raise

    def job(client, id):
        return client.tool(BACKGROUND_OUTPUT, {"job_id": id})

    def launch(client, command):
        return client.tool(BACKGROUND_START, {"argv": [sys.executable, "-c", command], "timeout_seconds": 40})["job_id"]

    with start(work, display, "background-panel", state_home):
        window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"], env=env, text=True, timeout=5,
        ).strip()

        def xdo(*args):
            subprocess.run(["xdotool", *args], env=env, check=True, timeout=5)

        def click(x, y):
            xdo("mousemove", "--window", window, str(x), str(y),
                "mousedown", "1", "sleep", "0.10", "mouseup", "1")

        def choose(id, y):
            click(737, y)
            panel(lambda p: p["agent"] == id, f"selected agent {id}")

        def row(id):
            result = panel(lambda p: p.get("body_height") and any(r["id"] == id for r in p["rows"]), f"visible job {id}")
            return next(r for r in result["rows"] if r["id"] == id)

        xdo("windowfocus", window)
        owner = request(build, CREATE, name=b"Owner", **CONFIGS["pi"]).id
        root = Mcp(build, 0, "pi")
        child_id = root.tool(CREATE_AGENT, PI | {"name": "Child"})["agent_id"]
        child = Mcp(build, 1, "pi")
        choose(owner, 154)
        assert "header_y" not in snapshot()
        held = launch(root, "import time; print('initial output \\u03a9', end='', flush=True); time.sleep(60)")
        assert held == 1
        p = panel(lambda p: p.get("running") == 1 and p.get("body_height"), "new job automatically visible")
        first = p["rows"][0]
        assert "time.sleep(60)" in first["command"] and first["status"] == "Running"
        panel(lambda p: p["rows"][0]["duration"] > first["duration"], "running duration updates")

        # A truncated command shows its tooltip directly above the hovered row, inside the panel.
        xdo("mousemove", "--window", window, str(p["command_x"] + 40), str(first["y"]))
        tip = panel(lambda p: p["tip_height"] > 0, "command tooltip")
        gap = tip["rows"][0]["top"] - (tip["tip_y"] + tip["tip_height"])
        assert gap == 4, (gap, tip)
        assert tip["panel_x"] <= tip["tip_x"] and tip["tip_x"] + tip["tip_width"] <= tip["panel_right"], tip
        if folder := os.environ.get("CLANKER_PANEL_SCREENSHOTS"):
            xdo("sleep", "0.5")  # Let Xvfb present a frame after the hover.
            subprocess.run(["import", "-window", window, str(Path(folder) / "job-tooltip.png")],
                           env=env, check=True, timeout=5)
        xdo("mousemove", "--window", window, "190", "40")
        panel(lambda p: p["tip_height"] == 0, "tooltip hides when the pointer leaves")

        click(190, first["y"])
        panel(lambda p: p["rows"][0]["expanded"] and p["rows"][0]["details"].endswith("initial output \u03a9"),
              "expanded live output preserves its last character")
        click(190, snapshot()["header_y"])
        panel(lambda p: p["body_height"] == 0, "entire panel collapsed")

        choose(child_id, 193)
        assert "header_y" not in snapshot()
        command = ("import time; from pathlib import Path\n"
                   "print('child only', flush=True)\n"
                   "while not Path('panel-release').exists(): time.sleep(0.01)\n"
                   "print('live update\\n' * 200, flush=True)\n"
                   "while not Path('panel-finish').exists(): time.sleep(0.01)")
        child_job = launch(child, command)
        assert child_job == held  # IDs overlap across owners.
        child_row = row(child_job)
        assert "child only" in child_row["command"] and "initial output" not in child_row["command"]
        click(190, child_row["y"])
        panel(lambda p: "child only\n" in p["rows"][0]["details"], "child output visible")
        (work / "panel-release").touch()
        p = panel(lambda p: "live update\nlive update" in p["rows"][0]["details"] and
                  p["rows"][0]["full_height"] > p["rows"][0]["height"], "live output grows in bounded view")
        xdo("mousemove", "--window", window, "220", str(p["rows"][0]["detail_y"] + 12), "click", "5")
        panel(lambda p: p["rows"][0]["scroll"] > 0, "inner output scrolling")
        # Drag the scrollbar of the output. The drag goes on beside the bar.
        output = snapshot()["rows"][0]
        top, end = output["detail_y"], output["detail_y"] + output["height"]
        xdo("mousemove", "--window", window, str(output["bar_x"]), str(top + 3), "mousedown", "1", "sleep", "0.1")
        xdo("mousemove", "--window", window, "300", str(end + 20))
        panel(lambda p: p["rows"][0]["scroll"] == output["full_height"] - output["height"], "drag to the end of the output")
        xdo("mousemove", "--window", window, "300", str(top - 20))
        panel(lambda p: p["rows"][0]["scroll"] == 0, "drag to the start of the output")
        xdo("mouseup", "1")
        assert snapshot()["rows"][0]["expanded"], "the drag clicks no row"

        choose(owner, 154)
        assert snapshot()["body_height"] == 0  # Child expansion did not open the owner's panel.
        click(190, snapshot()["header_y"])
        owner_row = row(held)
        assert owner_row["expanded"] and owner_row["status"] == "Running"
        click(owner_row["action_x"], owner_row["y"])
        panel(lambda p: p["confirm"] == held, "stop confirmation")
        xdo("keydown", "Escape", "sleep", "0.10", "keyup", "Escape")
        panel(lambda p: not p["confirm"], "cancel confirmation")
        assert job(root, held)["state"] == "running" and row(held)["expanded"]

        (build / "job-panel.fail-stop").touch()
        click(owner_row["action_x"], owner_row["y"])
        confirm = panel(lambda p: p["confirm"] == held, "confirm stop for failure test")
        click(confirm["stop_x"], confirm["stop_y"])
        panel(lambda p: not p["confirm"] and "Could not stop background job" in p["rows"][0]["details"],
              "termination failure reported")
        assert job(root, held)["state"] == "running" and job(child, child_job)["state"] == "running"

        owner_row = row(held)
        click(owner_row["action_x"], owner_row["y"])
        confirm = panel(lambda p: p["confirm"] == held, "retry stop confirmation")
        click(confirm["stop_x"], confirm["stop_y"])
        panel(lambda p: p["rows"][0]["status"] == "Stopped", "process reaped before showing Stopped")
        assert job(child, child_job)["state"] == "running"
        failed = launch(root, "raise SystemExit(4)")
        panel(lambda p: any(r["id"] == failed and r["status"] == "Failed" for r in p["rows"]), "failed job status")
        assert job(root, failed)["exit_code"] == 4
        for id in (held, failed):
            state = "Unfinished" if id == held else "Failed"
            marker = f"Background job [{state}]\nBackground job #{id}:".encode()
            until(lambda: marker in request(build, GET, owner).transcript, "completion recorded in chat")
            done = row(id)
            click(done["action_x"], done["y"])
            panel(lambda p: all(r["id"] != id for r in p["rows"]), "remove finished job only")
            assert marker in request(build, GET, owner).transcript
        assert root.tool(BACKGROUND_LIST, {}) == {"jobs": []} and "header_y" not in snapshot()

        other = work.parent / "other workspace"
        (other / "build").mkdir(parents=True)
        assert request(build, ADD_FOLDER, prompt=os.fsencode(other)).ok
        assert request(build, CREATE, name=b"Other owner", namespace_id=2, **CONFIGS["pi"]).ok
        p = panel(lambda p: p["namespace"] == 2, "selected another workspace")
        assert "header_y" not in p and job(child, child_job)["state"] == "running"
        assert request(build, GET, owner, namespace_id=1).ok
        panel(lambda p: p["namespace"] == 1, "returned to first workspace")

        assert request(build, PROMPT, child_id, prompt=b"Wait for cancellation").ok
        until(lambda: b"Partial answer" in request(build, GET, child_id).transcript, "child still in a foreground turn")
        (work / "panel-finish").touch()
        choose(child_id, 193)
        panel(lambda p: p["rows"][0]["status"] == "Done", "child finished while not selected")
        done = row(child_job)
        assert done["expanded"] and done["duration"] >= 0
        click(done["action_x"], done["y"])
        panel(lambda p: "header_y" not in p, "last completed job removed")
        assert child.tool(BACKGROUND_LIST, {}) == {"jobs": []}
        assert b"Background job [Done]" not in request(build, GET, child_id).transcript
        assert request(build, CANCEL, child_id).ok
        until(lambda: b"Background job [Done]" in request(build, GET, child_id).transcript,
              "completion still reaches chat after removing the panel entry")


def test_pool(work, name):
    """Run a fixture of the job pool with sanitizers."""
    program = work / f"build/test-{name}"
    subprocess.run([
        "clang", "-std=c17", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
        FIXTURES / f"{name}.c", ROOT / "modules/agent/agent_background.c",
        ROOT / "modules/agent/platform_process_linux.c", ROOT / "modules/agent/platform_file_linux.c",
        "-o", program, *package_flags(work, "json-c", "gio-2.0"),
    ], check=True)
    subprocess.run([program], check=True, timeout=30)


def main():
    with chat_window() as (work, display, state_home):
        test_pool(work, "background_duration")
        test_pool(work, "background_retention")
        test_panel(work, display, state_home)
    print("PASS: background panel ownership, live updates, expansion, scroll, confirmed stop, failure, and removal")


if __name__ == "__main__":
    main()
