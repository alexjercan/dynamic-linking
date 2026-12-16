"""Exercise both add-module buttons using Xvfb and xdotool."""

import os
from pathlib import Path
import select
import shutil
import subprocess
import tempfile

from test_reload import FIXTURES, copy_loader, wait_for


def test_ui(work, display):
    env = os.environ | {"DISPLAY": f":{display}", "XDG_SESSION_TYPE": "x11",
                        "LIBGL_ALWAYS_SOFTWARE": "1"}
    env.pop("WAYLAND_DISPLAY", None)
    log = work / "app.log"
    with log.open("wb") as output, subprocess.Popen(
        ["./build/clanker"], cwd=work, env=env, stdin=subprocess.DEVNULL,
        stdout=output, stderr=output,
    ) as app:
        try:
            wait_for(app, log, "Ready:")
            window = subprocess.check_output(
                ["xdotool", "search", "--onlyvisible", "--name", "^Clanker$"],
                env=env, text=True, timeout=5,
            ).strip()

            def click(x, y):
                subprocess.run(["xdotool", "mousemove", "--window", window, str(x), str(y),
                                "sleep", "0.1", "mousedown", "1", "sleep", "0.1", "mouseup", "1"],
                               env=env, check=True, timeout=5)

            click(480, 320)  # Empty-state Add module button.
            click(100, 118)  # First C source.
            wait_for(app, log, "00 first module.c: Activated generation 1")
            click(940, 625)  # Status-bar plus button.
            click(100, 146)  # Second C source.
            wait_for(app, log, "01 second module.c: Activated generation 1")
            source = work / "00 first module.c"
            source.write_text(source.read_text() + "\n// reload\n")
            wait_for(app, log, "00 first module.c: Activated generation 2")
        finally:
            if app.poll() is None:
                app.terminate()
            app.wait(timeout=5)


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-loader-ui-") as temp:
        work = Path(temp)
        copy_loader(work)
        for name in ("00 first module.c", "01 second module.c"):
            shutil.copyfile(FIXTURES / "plain_module.c", work / name)
        subprocess.run(["make", "build/clanker"], cwd=work, check=True)
        with subprocess.Popen(
            ["Xvfb", "-displayfd", "1", "-screen", "0", "1280x800x24", "-nolisten", "tcp"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        ) as xvfb:
            try:
                if not select.select([xvfb.stdout], [], [], 5)[0]:
                    raise RuntimeError("Xvfb did not start")
                display = xvfb.stdout.readline().strip()
                if not display:
                    raise RuntimeError("Xvfb did not report a display")
                test_ui(work, display)
            finally:
                if xvfb.poll() is None:
                    xvfb.terminate()
    print("PASS: empty-state picker, status-bar picker, and UI-registered module reload")


if __name__ == "__main__":
    main()
