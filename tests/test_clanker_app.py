"""Smoke-test a packaged Clanker executable from a folder with no resources."""

import argparse
import json
import os
import signal
import subprocess
from pathlib import Path

from test_chat import chat_window, until


# AppImage extract-and-run can unpack hundreds of MiB before the app starts.
STARTUP_TIMEOUT = 60
EXIT_TIMEOUT = 10


def group_alive(group):
    try:
        os.killpg(group, 0)
    except ProcessLookupError:
        return False
    return True


# The AppImage runtime starts Clanker as a child and does not pass on SIGTERM.
# Stop the whole process group, so no Clanker writes state while the test folder is removed.
def stop_group(app):
    if group_alive(app.pid):
        os.killpg(app.pid, signal.SIGTERM)
    app.wait(timeout=EXIT_TIMEOUT)
    until(lambda: not group_alive(app.pid), "packaged Clanker processes to exit", timeout=EXIT_TIMEOUT)


def test_app(executable):
    with chat_window() as (work, display, state_home):
        workspace = work.parent / "standalone-workspace"
        workspace.mkdir()
        env = os.environ | {
            "DISPLAY": f":{display}",
            "XDG_SESSION_TYPE": "x11",
            "XDG_STATE_HOME": str(state_home),
            "LIBGL_ALWAYS_SOFTWARE": "1",
        }
        env.pop("WAYLAND_DISPLAY", None)
        log = work / "app.log"
        catalog = state_home / "clanker" / "namespaces.json"
        with log.open("wb") as output, subprocess.Popen(
            [executable], cwd=workspace, env=env, stdin=subprocess.DEVNULL,
            stdout=output, stderr=subprocess.STDOUT, start_new_session=True,
        ) as app:
            def ready():
                assert app.poll() is None, "Clanker exited before the first frame"
                if not catalog.exists():
                    return False
                window = subprocess.run(
                    ["xdotool", "search", "--onlyvisible", "--name", "^Clanker$"],
                    env=env, capture_output=True, timeout=5,
                )
                return window.returncode == 0

            try:
                until(ready, "standalone Clanker window and workspace catalog", timeout=STARTUP_TIMEOUT)
                assert str(workspace) in json.dumps(json.loads(catalog.read_text()))
                assert "register source" not in log.read_text()
            except AssertionError as error:
                error.add_note(log.read_text(errors="replace"))
                raise
            finally:
                stop_group(app)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    test_app(args.executable.absolute())
    print("PASS: standalone Clanker starts outside the source tree")


if __name__ == "__main__":
    main()
