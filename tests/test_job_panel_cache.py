"""An expanded background job with 16 KB of unchanged output is not wrapped again each frame."""

import json
import sys
import time

from test_chat import CREATE, GET, chat_window, request, until
from test_drafts import Ui
from test_mcp import BACKGROUND_START, Mcp
from test_workspace import CONFIGS, start

# 210 lines of 80 bytes fill the 16 KB output tail. A finished job keeps its header and output.
OUTPUT = "import sys; sys.stdout.write(('x' * 79 + '\\n') * 210)"
SAMPLE_SECONDS = 2
# Panel layout of an expanded job with unchanged output: a cache lookup, not a 16 KB wrap.
MEASURE_US = 10
MEASURE_SAMPLES = 20


def test_job_panel_cache(work, display, state_home):
    build = work / "build"
    with start(work, display, "job-panel-cache", state_home):
        ui = Ui(build, display)
        agent = request(build, CREATE, name=b"Jobs", **CONFIGS["pi"]).id
        until(lambda: request(build, GET, agent).status == b"Ready", "agent ready")
        client = Mcp(build, 0, "pi")
        client.tool(BACKGROUND_START, {"argv": [sys.executable, "-c", OUTPUT], "timeout_seconds": 60})

        def panel():
            reply = build / "job-panel.json"
            reply.unlink(missing_ok=True)
            (build / "job-panel.probe").touch()
            until(reply.exists, "panel probe")
            return json.loads(reply.read_text())

        def row():
            return until(lambda: (p["rows"][0] if (p := panel()).get("body_height") and p["rows"] else None),
                         "visible job row")

        def click_row():
            y = row()["y"]
            ui.xdo("mousemove", "--window", ui.window, "190", str(y), "mousedown", "1", "sleep", "0.1", "mouseup", "1")

        def frame_cost():
            ui.composer()
            time.sleep(SAMPLE_SECONDS)
            state = ui.composer()
            return state["sum_update_us"] / state["update_frames"], state["max_update_us"]

        until(lambda: row()["status"] == "Done", "job done")
        collapsed = frame_cost()
        click_row()
        until(lambda: row()["expanded"] and row()["details"].count("x" * 79) >= 200, "expanded 16 KB output")
        expanded = frame_cost()
        measure = sorted(panel()["measure_us"] for _ in range(MEASURE_SAMPLES))[MEASURE_SAMPLES // 2]
        assert measure < MEASURE_US, measure
    return collapsed, expanded, measure


def main():
    with chat_window() as (work, display, state_home):
        collapsed, expanded, measure = test_job_panel_cache(work, display, state_home)
    print(f"PASS: expanded 16 KB job panel layout takes {measure} us (median); frames avg "
          f"{collapsed[0]:.0f} us collapsed, {expanded[0]:.0f} us expanded, max {expanded[1]} us")


if __name__ == "__main__":
    main()
