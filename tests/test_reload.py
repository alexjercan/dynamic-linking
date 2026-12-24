"""Exercise stdin registration and hot reload in a real window under Xvfb."""

import os
from pathlib import Path
import select
import shutil
import subprocess
import tempfile
import time


ROOT = Path(__file__).resolve().parents[1]
FIXTURES = Path(__file__).resolve().with_name("fixtures")
# Clanker registers its browser host in Chromium profiles under the config home and in ~/.mozilla,
# and copies the Chromium extension to the data home. Keep tests out of the real ones.
CONFIG_HOME = tempfile.TemporaryDirectory(prefix="clanker-config-")
os.environ["XDG_CONFIG_HOME"] = CONFIG_HOME.name
DATA_HOME = tempfile.TemporaryDirectory(prefix="clanker-data-")
os.environ["XDG_DATA_HOME"] = DATA_HOME.name
USER_HOME = tempfile.TemporaryDirectory(prefix="clanker-home-")
os.environ["HOME"] = USER_HOME.name
# Do not play the sounds of a test on the speakers.
os.environ["PULSE_SERVER"] = f"unix:{USER_HOME.name}/no-pulse"


def copy_loader(work):
    for name in ("Makefile", "src/main.c", "src/module.h", "src/ui.h", "src/command.h",
                 "src/command_parse.h", "vendor/aids.h", "assets/Iosevka-Term.ttf", "projects/reload-module.sh"):
        target = work / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / name, target)


BUILD_TIMEOUT = 90  # Seconds. Most waits include compiling a module and loading its fonts, also on a busy machine.


def wait_for(pid, log, message, start=0, *, timeout=BUILD_TIMEOUT):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline and pid.poll() is None:
        text = log.read_text(errors="replace") if log.exists() else ""
        if message in text[start:]:
            return text.index(message, start) + len(message)
        time.sleep(0.02)
    text = log.read_text(errors="replace") if log.exists() else ""
    raise AssertionError(f"Did not see {message!r}:\n{text}")


def publish(path, text):
    # The watcher must see a complete source file, not both truncate and write.
    staging = path.with_suffix(path.suffix + ".staged")
    staging.write_text(text)
    staging.replace(path)


def send(app, command):
    app.stdin.write(command.encode())
    app.stdin.flush()


def test_reload(work, display):
    env = os.environ | {
        "DISPLAY": f":{display}",
        "XDG_SESSION_TYPE": "x11",
        "LIBGL_ALWAYS_SOFTWARE": "1",
    }
    env.pop("WAYLAND_DISPLAY", None)
    log = work / "clanker.log"
    header = work / "size.h"
    with log.open("wb") as stream, subprocess.Popen(
        ["./build/linker"], cwd=work, env=env, stdin=subprocess.PIPE,
        stdout=stream, stderr=stream,
    ) as app:
        try:
            wait_for(app, log, "Ready:")
            assert "Registered" not in log.read_text()
            send(app, " \t\r\nstatus\textra\r\n")
            wait_for(app, log, "Usage: status")
            send(app, "\t register\tmodule.c" + " " * 4096)
            time.sleep(0.1)
            assert "Registered" not in log.read_text()
            send(app, " \t src/module.h\r\n")
            active_at = wait_for(app, log, "module.c: Activated generation 1")
            send(app, "status" + " " * 16384 + "\nstatus\n")
            dropped_at = wait_for(app, log, "Ignoring invalid or overlong command", start=active_at)
            wait_for(app, log, "module.c: active (module running)", start=dropped_at)

            state_version = work / "state_version.h"
            publish(state_version, "#define STATE_VERSION 1u\n")
            send(app, "register handoff.c state_version.h src/module.h\n")
            wait_for(app, log, "State version 1 advanced to 2")
            publish(state_version, "#define STATE_VERSION 2u\n")
            rejected_at = wait_for(app, log, "handoff.c: New module rejected live state")
            wait_for(app, log, "State version 1 advanced to", rejected_at)
            publish(state_version, "#define STATE_VERSION 1u\n")
            adopted_at = wait_for(app, log, "Adopted counter ", rejected_at)
            assert int(log.read_text()[adopted_at:].splitlines()[0]) >= 2
            wait_for(app, log, "handoff.c: Activated generation 3", adopted_at)
            assert log.read_text().count("Initialized handoff state") == 1
            send(app, "unregister handoff.c\n")
            wait_for(app, log, "handoff.c: Unregistered")

            send(app, "register overlay.cpp size.h\t--\r\n")
            wait_for(app, log, "Missing compiler after --")
            send(app, "register overlay.cpp size.h\t--\tc++ {source}\n")
            wait_for(app, log, "Compiler arguments need one {source} and one {output}")
            send(
                app,
                "register overlay.cpp size.h src/module.h -- "
                "c++ -std=c++17 -Isrc -DTEST_OFFSET=2 -fPIC -shared -Wl,-z,defs "
                "{source} -o {output} -Lbuild -lclanker_test -lraylib\n",
            )
            wait_for(app, log, "overlay.cpp: Activated generation 1")
            checked_at = wait_for(app, log, "Rejected malformed overlay registrations")
            wait_for(app, log, "overlay.cpp: active (module running)", checked_at)
            wait_for(app, log, "Overlay width: 44")

            publish(header, "#error intentional test failure\n")
            failed_at = wait_for(app, log, "overlay.cpp: Build failed for generation 2")
            wait_for(app, log, "Overlay width: 44", start=failed_at)

            publish(header, "#define TEST_SIZE 30\n")
            reloaded_at = wait_for(app, log, "overlay.cpp: Activated generation 3")
            wait_for(app, log, "Overlay width: 64", start=reloaded_at)
            send(app, "reload overlay.cpp\n")
            wait_for(app, log, "overlay.cpp: Activated generation 4")
            send(app, "re-register overlay.cpp size.h -- no-such-clanker-cc {source} {output}\n")
            error_at = wait_for(app, log, "Could not start no-such-clanker-cc")
            send(app, "status\n")
            wait_for(app, log, "overlay.cpp: could not start compiler (module running)", error_at)
            wait_for(app, log, "Overlay width: 64", error_at)
            send(app, "unregister overlay.cpp\nstatus\n")
            stopped_at = wait_for(app, log, "overlay.cpp: Unregistered")
            wait_for(app, log, "module.c: active (module running)", stopped_at)
            assert "Overlay width:" not in log.read_text()[stopped_at:]

            send(app, "register pending.c src/module.h\n")
            wait_for(app, log, "pending.c: Waiting for pending.c")
            publish(work / "pending.c", "#error intentional first build failure\n")
            wait_for(app, log, "pending.c: Build failed for generation 1")
            publish(work / "pending.c", (work / "module.c").read_text())
            active_at = wait_for(app, log, "pending.c: Activated generation 2")
            (work / "pending.c").rename(work / "pending.saved")
            missing_at = wait_for(app, log, "pending.c: Waiting for pending.c", active_at)
            send(app, "status\n")
            wait_for(app, log, "pending.c: missing file (module running)", missing_at)
            (work / "pending.saved").rename(work / "pending.c")
            wait_for(app, log, "pending.c: Activated generation 3")

            send(app, "register deferred.c -- sh deferred-cc.sh {source} {output}\n")
            wait_for(app, log, "Deferred compiler started")
            send(app, "unregister deferred.c\nregister deferred.c\n")
            wait_for(app, log, "deferred.c: Unregistered")
            wait_for(app, log, "deferred.c: Activated generation 1")
            (work / "build/release-compiler").touch()
            wait_for(app, log, "Deferred compiler exiting")
            deadline = time.monotonic() + 3
            while list((work / "build").glob("session.*/*.so")) and time.monotonic() < deadline:
                time.sleep(0.02)
            assert not list((work / "build").glob("session.*/*.so"))
            assert log.read_text().count("deferred.c: Activated generation") == 1
            assert log.read_text().count("module.c: Activated generation") == 1
            app.stdin.close()
        finally:
            if app.poll() is None:
                app.terminate()


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-test-") as temp:
        work = Path(temp)
        copy_loader(work)
        shutil.copyfile(FIXTURES / "plain_module.c", work / "module.c")
        for name in ("overlay.cpp", "size.h", "width.c", "deferred-cc.sh", "handoff.c"):
            shutil.copyfile(FIXTURES / name, work / name)
        shutil.copyfile(work / "module.c", work / "deferred.c")
        subprocess.run(["make", "build/linker"], cwd=work, check=True)
        subprocess.run(
            ["cc", "-fPIC", "-c", "width.c", "-o", "build/width.o"],
            cwd=work, check=True,
        )
        subprocess.run(
            ["ar", "rcs", "build/libclanker_test.a", "build/width.o"],
            cwd=work, check=True,
        )
        with subprocess.Popen(
            ["Xvfb", "-displayfd", "1", "-screen", "0", "800x600x24",
             "-nolisten", "tcp"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        ) as xvfb:
            try:
                if not select.select([xvfb.stdout], [], [], 5)[0]:
                    raise RuntimeError("Xvfb did not start")
                display = xvfb.stdout.readline().strip()
                if not display:
                    raise RuntimeError("Xvfb did not report a display")
                test_reload(work, display)
            finally:
                if xvfb.poll() is None:
                    xvfb.terminate()
    print("PASS: C/C++ builds, reload, missing files, replacement, and unregister")


if __name__ == "__main__":
    main()
