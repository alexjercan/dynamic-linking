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


def wait_for(pid, log, message, start=0):
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline and pid.poll() is None:
        text = log.read_text(errors="replace")
        if message in text[start:]:
            return text.index(message, start) + len(message)
        time.sleep(0.02)
    raise AssertionError(f"Did not see {message!r}:\n{log.read_text(errors='replace')}")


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
        ["./build/clanker"], cwd=work, env=env, stdin=subprocess.PIPE,
        stdout=stream, stderr=stream,
    ) as app:
        try:
            wait_for(app, log, "Ready:")
            assert "Registered" not in log.read_text()
            send(app, "register module.c")
            time.sleep(0.1)
            assert "Registered" not in log.read_text()
            send(app, " module.h\n")
            wait_for(app, log, "module.c: Activated generation 1")

            send(app, "register overlay.cpp size.h -- c++ {source}\n")
            wait_for(app, log, "Compiler arguments need one {source} and one {output}")
            send(
                app,
                "register overlay.cpp size.h module.h -- "
                "c++ -std=c++17 -DTEST_OFFSET=2 -fPIC -shared -Wl,-z,defs "
                "{source} -o {output} -Lbuild -lclanker_test -lraylib\n",
            )
            wait_for(app, log, "overlay.cpp: Activated generation 1")
            wait_for(app, log, "Overlay width: 44")
            app.stdin.close()

            header.write_text("#error intentional test failure\n")
            failed_at = wait_for(app, log, "overlay.cpp: Build failed for generation 2")
            wait_for(app, log, "Overlay width: 44", start=failed_at)

            header.write_text("#define TEST_SIZE 30\n")
            reloaded_at = wait_for(app, log, "overlay.cpp: Activated generation 3")
            wait_for(app, log, "Overlay width: 64", start=reloaded_at)
            assert log.read_text().count("module.c: Activated generation") == 1
        finally:
            if app.poll() is None:
                app.terminate()


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-test-") as temp:
        work = Path(temp)
        for name in ("Makefile", "main.c", "module.c", "module.h"):
            shutil.copyfile(ROOT / name, work / name)
        (work / "vendor").mkdir()
        shutil.copyfile(ROOT / "vendor/aids.h", work / "vendor/aids.h")
        for name in ("overlay.cpp", "size.h", "width.c"):
            shutil.copyfile(FIXTURES / name, work / name)
        subprocess.run(["make"], cwd=work, check=True)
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
    print("PASS: default C, custom C++ flags and library, and reload after failure")


if __name__ == "__main__":
    main()
