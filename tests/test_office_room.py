"""Exercise the Office room: generated art, map, scaling, hit tests and hot reload."""

import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import tempfile

from test_reload import FIXTURES, ROOT, copy_loader, publish, send, wait_for


OFFICE = "modules/office/office.c"
ROOM_WIDTH, ROOM_HEIGHT, TILE = 960, 512, 32
STATUS_HEIGHT = 28  # The office keeps this space free for the status bar of the loader.
# Room tile, expected prop. Office window sizes give 1x and 2x.
CLICKS = (((8, 0), "Whiteboard 0"), ((2, 4), "Desk 1"), ((17, 10), "Desk 8"),
          ((22, 1), "Printer 0"), ((27, 2), "Server rack 0"), ((22, 6), "Water dispenser 0"),
          ((4, 8), "Floor 0"))
SCREENSHOT_ENV = "OFFICE_SCREENSHOT_DIR"


def test_generator(work, name):
    """The files are up to date, and two runs write the same files."""
    generator = work / "modules/office" / name
    subprocess.run([sys.executable, generator, "--check"], check=True)
    first, second = work / f"first-{name}", work / f"second-{name}"
    for directory in (first, second):
        subprocess.run([sys.executable, generator, directory], check=True)
    names = sorted(path.name for path in first.iterdir())
    assert names == sorted(path.name for path in second.iterdir())
    assert all((first / name).read_bytes() == (second / name).read_bytes() for name in names)


def test_map(work):
    cflags = subprocess.check_output(["pkg-config", "--cflags", "raylib"], text=True).split()
    program = work / "office-map"
    subprocess.run(["clang", "-std=c17", "-Wall", "-Wextra", "-Werror", *cflags,
                    str(FIXTURES / "office_map.c"), str(ROOT / "modules/office/office_map.c"),
                    "-I", str(ROOT / "modules/office"), "-o", str(program)], check=True)
    subprocess.run([program], check=True)


def objects(work):
    return {path: path.stat().st_mtime_ns for path in (work / "build/obj").rglob("*.o")}


def changed_objects(work, before):
    return {path for path, stamp in objects(work).items() if before.get(path) != stamp}


def test_window(work, display):
    env = os.environ | {"DISPLAY": f":{display}", "XDG_SESSION_TYPE": "x11",
                        "LIBGL_ALWAYS_SOFTWARE": "1", "CLANKER_OFFICE_FOLDER": str(work),
                        "XDG_STATE_HOME": str(work / "state")}
    env.pop("WAYLAND_DISPLAY", None)
    register = subprocess.check_output(["make", "-s", "office-register"], cwd=work, text=True)
    log = work / "app.log"
    with log.open("wb") as output, subprocess.Popen(
        ["./build/linker"], cwd=work, env=env, stdin=subprocess.PIPE,
        stdout=output, stderr=output,
    ) as app:
        try:
            wait_for(app, log, "Ready:")
            send(app, register)
            wait_for(app, log, "OFFICE: Loaded")
            window = subprocess.check_output(
                ["xdotool", "search", "--onlyvisible", "--name", "^Linker$"],
                env=env, text=True, timeout=5).strip()

            # Keep the enlarged window inside the virtual screen.
            subprocess.run(["xdotool", "windowmove", "--sync", window, "0", "0"],
                           env=env, check=True, timeout=5)

            def click(size, scale, tile, expected):
                x = (size[0] - ROOM_WIDTH * scale) // 2 + (tile[0] * TILE + TILE // 2) * scale
                y = (size[1] - STATUS_HEIGHT - ROOM_HEIGHT * scale) // 2 + (tile[1] * TILE + TILE // 2) * scale
                start = len(log.read_text(errors="replace"))
                subprocess.run(["xdotool", "mousemove", "--window", window, str(x), str(y),
                                "sleep", "0.1", "mousedown", "1", "sleep", "0.1", "mouseup", "1"],
                               env=env, check=True, timeout=5)
                wait_for(app, log, f"OFFICE: Clicked tile {tile[0]},{tile[1]}: {expected}\n",
                         start, timeout=5)
                # A desk opens its computer, which covers the room.
                subprocess.run(["xdotool", "keydown", "Escape", "sleep", "0.1", "keyup", "Escape"],
                               env=env, check=True, timeout=5)

            def screenshot(name):
                directory = os.environ.get(SCREENSHOT_ENV)
                if directory:
                    subprocess.run(["magick", "import", "-window", window,
                                    str(Path(directory) / name)], env=env, check=True, timeout=20)

            for size, scale in (((960, 640), 1), ((1930, 1070), 2)):
                subprocess.run(["xdotool", "windowsize", "--sync", window, *map(str, size)],
                               env=env, check=True, timeout=5)
                for tile, expected in CLICKS:
                    click(size, scale, tile, expected)
                screenshot(f"office-{scale}x.png")

            # A click outside the room does not report a tile.
            start = len(log.read_text(errors="replace"))
            subprocess.run(["xdotool", "mousemove", "--window", window, "2", "2", "click", "1"],
                           env=env, check=True, timeout=5)

            source = work / OFFICE
            before = objects(work)
            publish(source, source.read_text() + "\n// reload\n")
            active = wait_for(app, log, f"{OFFICE}: Activated generation 2", start)
            assert "Clicked" not in log.read_text(errors="replace")[start:]
            assert "OFFICE: Kept the office state at 0.00" not in log.read_text(errors="replace")
            wait_for(app, log, "OFFICE: Kept the office state at", start)
            wait_for(app, log, "OFFICE: Loaded", active)
            assert changed_objects(work, before) == {work / "build/obj" / Path(OFFICE).with_suffix(".o")}

            # New art reloads the module too. A missing image is an error.
            image = work / "assets/office/plant.png"
            objects_before_art = objects(work)
            shutil.copyfile(work / "assets/office/lamp.png", image)
            active = wait_for(app, log, f"{OFFICE}: Activated generation 3", active)
            wait_for(app, log, "OFFICE: Loaded", active)
            shutil.copyfile(work / "assets/office/clock.png", image)
            missing = wait_for(app, log, "OFFICE: Missing image or wrong size: assets/office/plant.png", active)
            shutil.copyfile(ROOT / "assets/office/plant.png", image)
            active = wait_for(app, log, "OFFICE: Loaded", missing)
            assert not changed_objects(work, objects_before_art)

            # A compiler error leaves Office live. Correcting a shared header
            # recompiles its consumers without recompiling unrelated objects.
            header = Path("modules/office/office_theme.h")
            original = (work / header).read_text()
            before = objects(work)
            users = {path for path in before if str(header) in path.with_suffix(".d").read_text()}
            assert 1 < len(users) < len(before)
            publish(work / header, original + "\n#error intentional Office reload failure\n")
            failure = wait_for(app, log, "Build failed for generation", active)
            assert "intentional Office reload failure" in log.read_text(errors="replace")[active:failure]
            send(app, "status\n")
            failure = wait_for(app, log, f"{OFFICE}: build failed (module running)", failure)
            publish(work / header, original)
            wait_for(app, log, "OFFICE: Loaded", failure)
            assert changed_objects(work, before) == users

            # Recreate the object and generation directories after a clean.
            start = len(log.read_text(errors="replace"))
            (work / "build").rename(work / "old-build")
            publish(source, source.read_text() + "\n// reload after a clean\n")
            active = wait_for(app, log, f"{OFFICE}: Activated generation", start)
            wait_for(app, log, "OFFICE: Loaded", active)
            assert (work / "build/obj" / Path(OFFICE).with_suffix(".o")).stat().st_size
            send(app, f"unregister {OFFICE}\n")
            wait_for(app, log, f"{OFFICE}: Unregistered")
            assert app.poll() is None
        finally:
            if app.poll() is None:
                app.terminate()
            app.wait(timeout=5)


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-office-room-") as temp:
        work = Path(temp)
        copy_loader(work)
        for folder in ("modules/agent", "modules/office", "assets/office", "assets/skills", "assets/prompts"):
            shutil.copytree(ROOT / folder, work / folder)
        for generator in ("gen_assets.py", "gen_sfx.py"):
            test_generator(work, generator)
        test_map(work)
        subprocess.run(["make", "build/linker"], cwd=work, check=True)
        with subprocess.Popen(
            ["Xvfb", "-displayfd", "1", "-screen", "0", "2000x1200x24", "-nolisten", "tcp"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        ) as xvfb:
            try:
                if not select.select([xvfb.stdout], [], [], 5)[0]:
                    raise RuntimeError("Xvfb did not start")
                display = xvfb.stdout.readline().strip()
                if not display:
                    raise RuntimeError("Xvfb did not report a display")
                test_window(work, display)
            finally:
                if xvfb.poll() is None:
                    xvfb.terminate()
    print("PASS: Office art, map, integer scaling, hit tests and hot reload")


if __name__ == "__main__":
    main()
