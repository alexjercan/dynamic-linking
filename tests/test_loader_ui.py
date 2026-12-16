"""Exercise the loader and manually registered status plugin under Xvfb."""

import os
from pathlib import Path
import select
import shutil
import subprocess
import tempfile

from test_reload import FIXTURES, ROOT, copy_loader, send, wait_for


STATUS = "modules/status/status.c"


def test_ui(work, display):
    env = os.environ | {"DISPLAY": f":{display}", "XDG_SESSION_TYPE": "x11",
                        "LIBGL_ALWAYS_SOFTWARE": "1"}
    env.pop("WAYLAND_DISPLAY", None)
    log = work / "app.log"
    with log.open("wb") as output, subprocess.Popen(
        ["./build/clanker"], cwd=work, env=env, stdin=subprocess.PIPE,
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

            subprocess.run(["xdotool", "windowfocus", window], env=env, check=True, timeout=5)

            def key(name):
                subprocess.run(["xdotool", "keydown", name, "sleep", "0.1", "keyup", name],
                               env=env, check=True, timeout=5)

            key("Escape")  # The application must stay open.
            assert app.poll() is None
            click(480, 320)  # The host no longer has a picker button.
            key("Return")
            send(app, "status\n")
            wait_for(app, log, "No registered modules")
            send(app, f"register {STATUS} src/module.h src/command.h src/ui.h\n")
            active = wait_for(app, log, f"{STATUS}: Activated generation 1")
            wait_for(app, log, "Iosevka-Term.ttf", start=active)
            click(910, 625)  # Former command button position.
            subprocess.run(["xdotool", "type", "--delay", "25", f"unregister {STATUS}"],
                           env=env, check=True, timeout=5)
            key("Return")
            click(940, 625)  # Open the plugin's picker.
            key("Escape")
            click(940, 625)
            click(100, 118)  # First C source, including spaces in its name.
            wait_for(app, log, "00 first module.c: Activated generation 1")
            click(940, 625)
            click(100, 146)  # Second C source.
            wait_for(app, log, "01 second module.c: Activated generation 1")
            source = work / "00 first module.c"
            source.write_text(source.read_text() + "\n// reload\n")
            wait_for(app, log, "00 first module.c: Activated generation 2")

            send(app, "status\n")
            wait_for(app, log, "01 second module.c: active (module running)")
            header = work / "src/module.h"
            header.write_text(header.read_text() + "\n// reload modules that watch this header\n")
            wait_for(app, log, "00 first module.c: Activated generation 3")
            wait_for(app, log, "01 second module.c: Activated generation 2")
            wait_for(app, log, f"{STATUS}: Activated generation 2")
            status_source = work / STATUS
            status_source.write_text(status_source.read_text() + "\n// reload the status UI\n")
            reloaded = wait_for(app, log, f"{STATUS}: Activated generation 3")
            wait_for(app, log, "Iosevka-Term.ttf", start=reloaded)
            assert f"{STATUS}: Unregistered" not in log.read_text()
            click(940, 625)  # Unload the plugin while it owns an open picker.
            send(app, f"unregister {STATUS}\n")
            wait_for(app, log, f"{STATUS}: Unregistered", start=reloaded)
            assert app.poll() is None
        finally:
            if app.poll() is None:
                app.terminate()
            app.wait(timeout=5)


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-loader-ui-") as temp:
        work = Path(temp)
        copy_loader(work)
        (work / STATUS).parent.mkdir(parents=True)
        shutil.copyfile(ROOT / STATUS, work / STATUS)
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
    print("PASS: plugin picker, source and ABI header watches, hot reload, and unregister")


if __name__ == "__main__":
    main()
