"""Open a packaged clanker.exe in a fresh Wine prefix and check workspace startup."""

import argparse
import json
import os
from pathlib import Path
import select
import subprocess
import tempfile
import time
import zipfile


def test_app(archive):
    with tempfile.TemporaryDirectory(prefix="clanker-windows-app-") as temporary:
        work = Path(temporary)
        install = work / "install tést"
        workspace = work / "workspace"
        workspace.mkdir()
        with zipfile.ZipFile(archive) as package:
            package.extractall(install)
        executable = install / "Clanker/bin/clanker.exe"
        prefix = work / "wine"
        with subprocess.Popen(
            ["Xvfb", "-displayfd", "1", "-screen", "0", "1280x800x24", "-nolisten", "tcp"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        ) as xvfb:
            try:
                assert select.select([xvfb.stdout], [], [], 5)[0], "Xvfb did not start"
                display = xvfb.stdout.readline().strip()
                assert display, "Xvfb did not report a display"
                env = os.environ | {
                    "DISPLAY": f":{display}", "XDG_SESSION_TYPE": "x11", "LIBGL_ALWAYS_SOFTWARE": "1",
                    "WINEPREFIX": str(prefix), "WINEDEBUG": os.environ.get("WINEDEBUG", "-all"),
                    "WINEDLLOVERRIDES": "mscoree,mshtml=",
                }
                env.pop("WAYLAND_DISPLAY", None)
                log = work / "app.log"
                with log.open("wb") as output, subprocess.Popen(
                    ["wine", str(executable)], cwd=workspace, env=env,
                    stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                ) as app:
                    try:
                        deadline = time.monotonic() + 50
                        while time.monotonic() < deadline:
                            assert app.poll() is None, "Clanker exited before opening a workspace"
                            catalogs = list((prefix / "drive_c/users").glob("*/AppData/Local/clanker/namespaces.json"))
                            if catalogs:
                                catalog = json.dumps(json.loads(catalogs[0].read_text()))
                                assert workspace.name in catalog, catalog
                                window = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "^Clanker$"],
                                                        env=env, capture_output=True, timeout=5)
                                if window.returncode == 0:
                                    break
                            time.sleep(0.1)
                        else:
                            raise AssertionError("Clanker did not open a window and create a workspace catalog")
                    except AssertionError as error:
                        error.add_note(log.read_text(errors="replace"))
                        raise
                    finally:
                        if app.poll() is None:
                            app.terminate()
                        app.wait(timeout=10)
                subprocess.run(["wineserver", "-w"], env=env, check=True, timeout=30)
            finally:
                if xvfb.poll() is None:
                    xvfb.terminate()
                xvfb.wait(timeout=5)
    print("PASS: packaged clanker.exe opens outside its install directory under Wine")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    test_app(args.archive)


if __name__ == "__main__":
    main()
