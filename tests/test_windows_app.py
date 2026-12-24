"""Open a packaged clanker.exe or office.exe in a fresh Wine prefix and check that it opens a folder."""

import argparse
import json
import os
from pathlib import Path
import select
import subprocess
import tempfile
import time
import zipfile

# The arguments, the file with the opened folders, and the window title of each app.
APPS = {
    "Clanker": ([], "clanker/namespaces.json", "^Clanker$"),
    "Office": (["."], "clanker-office/recent.json", "^workspace - Office$"),
}


def test_app(archive):
    name = archive.name.split("-")[0]
    arguments, saved, title = APPS[name]
    with tempfile.TemporaryDirectory(prefix="clanker-windows-app-") as temporary:
        work = Path(temporary)
        install = work / "install tést"
        workspace = work / "workspace"
        workspace.mkdir()
        with zipfile.ZipFile(archive) as package:
            package.extractall(install)
        executable = install / name / "bin" / f"{name.lower()}.exe"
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
                    ["wine", str(executable), *arguments], cwd=workspace, env=env,
                    stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                ) as app:
                    try:
                        deadline = time.monotonic() + 50
                        while time.monotonic() < deadline:
                            assert app.poll() is None, f"{name} exited before opening a workspace"
                            catalogs = list((prefix / "drive_c/users").glob(f"*/AppData/Local/{saved}"))
                            if catalogs:
                                catalog = json.dumps(json.loads(catalogs[0].read_text()))
                                assert workspace.name in catalog, catalog
                                window = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", title],
                                                        env=env, capture_output=True, timeout=5)
                                if window.returncode == 0:
                                    break
                            time.sleep(0.1)
                        else:
                            raise AssertionError(f"{name} did not open a window and save the workspace")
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
    print(f"PASS: packaged {name.lower()}.exe opens outside its install directory under Wine")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    test_app(args.archive)


if __name__ == "__main__":
    main()
