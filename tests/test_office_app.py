"""Test installed Office or, with no executable argument, also test the loader."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess

from test_chat import GET, request, until
from test_office_sim import SCREENSHOT_ENV, STATUS_HEIGHT, hire, office_window
from test_reload import ROOT, wait_for
from test_workspace import CONFIGS

WIDTH, HEIGHT = 960, 512
DESK_1 = (80, 180)
DOOR = (512, 32)


class App:
    """A window with the Office. It has its own process group, because make starts children."""
    def __init__(self, process, log, env, title):
        self.process, self.log, self.env = process, log, env
        self.window = until(lambda: self.find(title), f"window {title}", timeout=20)
        self.xdo("windowmove", "--sync", self.window, "0", "0")

    def find(self, title):
        assert self.process.poll() is None, self.log.read_text(errors="replace")[-3000:]
        found = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", f"^{title}$"],
                               env=self.env, capture_output=True, text=True, timeout=5)
        return found.stdout.split()[0] if found.returncode == 0 else None

    def xdo(self, *command):
        subprocess.run(["xdotool", *map(str, command)], env=self.env, check=True, timeout=5)

    def key(self, name):
        self.xdo("keydown", name, "sleep", "0.1", "keyup", name, "sleep", "0.1")

    def click(self, point):
        self.xdo("mousemove", "--window", self.window, *point, "sleep", "0.1",
                 "mousedown", "1", "sleep", "0.1", "mouseup", "1")

    def expect(self, message, start=0):
        return wait_for(self.process, self.log, message, start)

    def size(self):
        return len(self.log.read_text(errors="replace"))

    def colors(self):
        """All colors on the screen, with their counts."""
        return subprocess.run(["magick", "import", "-window", self.window, "-depth", "8", "-format", "%c", "histogram:info:-"],
                              env=self.env, check=True, capture_output=True, text=True, timeout=20).stdout

    def screenshot(self, name):
        directory = os.environ.get(SCREENSHOT_ENV)
        if directory:
            self.xdo("sleep", "0.3")
            subprocess.run(["magick", "import", "-window", self.window, str(Path(directory) / name)],
                           env=self.env, check=True, timeout=20)


@contextmanager
def run(command, cwd, env, title, log="app.log"):
    log = Path(env["XDG_STATE_HOME"]).parent / log
    with log.open("wb") as output, subprocess.Popen(
        command, cwd=cwd, env=env, stdin=subprocess.DEVNULL, stdout=output, stderr=output, start_new_session=True,
    ) as process:
        try:
            yield App(process, log, env, title)
        except AssertionError as error:
            error.add_note(log.read_text(errors="replace")[-3000:])
            raise
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGTERM)
            process.wait(timeout=10)
            # The program can be a child of the launcher of an AppImage. Its window must be gone too.
            until(lambda: not group_alive(process.pid), "end of the program")


def group_alive(group):
    try:
        os.killpg(group, 0)
    except ProcessLookupError:
        return False
    return True


def state_folder(env, folder):
    """Where the Office keeps the agents of a folder."""
    return Path(env["XDG_STATE_HOME"]) / "clanker-office" / sha256(str(folder).encode()).hexdigest()


def library(app):
    """An AppImage has no library next to it."""
    return app.parent.parent / "lib/office.so"


def test_arguments(app, work, env):
    for arguments, message in ((["missing"], "Could not open the folder missing"), (["one", "two"], "Usage: ")):
        result = subprocess.run([app, *arguments], cwd=work, env=env, capture_output=True, text=True, timeout=10)
        assert result.returncode == 1 and message in result.stderr, result
    if not library(app).exists():
        return  # An AppImage always has its resources.
    gone = work.parent / "gone"
    gone.mkdir()
    result = subprocess.run(["sh", "-c", 'rmdir "$1" && exec "$2"', "sh", gone, app], cwd=gone, env=env,
                            capture_output=True, text=True, timeout=10)
    assert result.returncode == 1 and "Could not open the folder ." in result.stderr, result
    # Keep the library in place so the executable can reach its resource check.
    alone = work.parent / "alone"
    (alone / "bin").mkdir(parents=True)
    (alone / "lib").mkdir()
    shutil.copy(app, alone / "bin/office")
    shutil.copy(library(app), alone / "lib/office.so")
    result = subprocess.run([alone / "bin/office", work], cwd=alone, env=env,
                            capture_output=True, text=True, timeout=10)
    assert result.returncode == 1 and "Could not locate the installed resources" in result.stderr, result


def test_folder(app, work, env, sleeper):
    """A relative folder works from any place. The agent of this folder gets a prompt from its bubble."""
    prompts = lambda: "".join(path.read_text() for path in (work / "build").glob("mcp-input-*.jsonl"))
    with run([app, work.name], work.parent, env, f"{work.name} - Office") as office:
        office.expect("OFFICE: Loaded")
        # The window is the room. There is no status bar.
        start = office.size()
        office.click((WIDTH - 200, HEIGHT - 3))
        office.expect("OFFICE: Clicked tile 23,15: Floor 0", start)
        office.click((sleeper["x"] + 16, sleeper["y"] + 16))
        office.expect("OFFICE: Clicked agent 1", start)
        # An AppImage has its own /nix, so it cannot start a CLI that needs the /nix of the system.
        if library(app).exists():
            office.xdo("type", "--delay", "20", "Standalone hello")
            office.key("Return")
            until(lambda: "Standalone hello" in prompts(), "prompt at the CLI")
        office.screenshot("app-room.png")
        # Escape closes the bubble, not the program.
        office.key("Escape")
        start = office.size()
        office.click(DESK_1)
        office.expect("OFFICE: Clicked tile 2,5: Desk 1", start)
        office.key("Escape")
        assert office.process.poll() is None
        # One office has a folder open at a time.
        second = subprocess.run([app, work], env=env, capture_output=True, text=True, timeout=20)
        assert second.returncode == 1, second


def test_choose(app, work, env):
    """Without a folder, the program shows the directory, and it never opens an office on its own."""
    env = env | {"XDG_STATE_HOME": str(work.parent / "state-choose")}
    recent = Path(env["XDG_STATE_HOME"]) / "clanker-office/recent.json"
    places = work.parent / "places"
    alpha, beta = places / "alpha", places / "beta"
    for name in ("alpha", "beta/inner", ".hidden"):
        (places / name).mkdir(parents=True)
    # The first start has no recent office, so the list starts at the current folder.
    with run([app], places, env, "Office") as office:
        office.xdo("sleep", "0.5")
        office.screenshot("app-first.png")
        office.key("Escape")  # There is no way out.
        for key in ("Down", "Down", "Right", "Down", "Right", "BackSpace"):  # beta, inner, beta. The list hides .hidden.
            office.key(key)
        assert not state_folder(env, places).exists(), "A folder opened before the choice"
        office.key("Return")
        until(lambda: office.find("beta - Office"), "title with the folder", timeout=20)
        office.expect("OFFICE: Loaded")
        assert state_folder(env, beta).is_dir()
        assert not state_folder(env, beta / "inner").exists()
    with run([app, alpha], work, env, "alpha - Office") as office:
        office.expect("OFFICE: Loaded")
        assert json.loads(recent.read_text()) == {"folders": [str(alpha), str(beta)]}
        # The door goes to the other office. The first one is free then.
        office.click(DOOR)
        office.key("Down")
        office.key("Return")
        until(lambda: office.find("beta - Office"), "title after the switch", timeout=20)
        with run([app, alpha], work, env, "alpha - Office", log="second.log"):
            pass
    # The directory starts at the last office, with its theme.
    for theme in ("warm-amber", "phosphor-green", "retro-90s"):
        saved = state_folder(env, alpha) / "theme"
        saved.touch(mode=0o600)
        saved.write_text(theme)
        with run([app], places, env, "Office") as office:
            office.xdo("sleep", "0.5")
            office.screenshot(f"app-start-{theme}.png")
            colors = json.loads((ROOT / f"assets/office/themes/{theme}.json").read_text())["colors"]
            assert colors["casing"].upper() in office.colors(), theme
            assert "OFFICE: Opened" not in office.log.read_text(errors="replace")
            if theme == "retro-90s":
                office.key("Return")
                until(lambda: office.find("alpha - Office"), "last office", timeout=20)


def test_run_office(work, env):
    """The loader shows its status bar below the room."""
    folder = work.parent / "hot"
    folder.mkdir()
    with run(["make", "run-office", f"OFFICE_FOLDER={folder}"], work, env, "Linker") as office:
        office.expect("modules/status/status.c: Activated generation 1")
        office.expect("OFFICE: Loaded")
        office.xdo("windowsize", "--sync", office.window, WIDTH, HEIGHT + STATUS_HEIGHT)
        start = office.size()
        office.click((5, HEIGHT + 5))
        office.click((5, HEIGHT - 5))
        office.expect("OFFICE: Clicked tile 0,15: Floor 0", start)
        assert office.log.read_text(errors="replace")[start:].count("OFFICE: Clicked") == 1
        office.screenshot("app-status.png")
        # In a smaller window, the bar covers a part of the room. A click on the bar is not for the room.
        office.xdo("windowsize", "--sync", office.window, "640", "360")
        start = office.size()
        office.click((300, 350))
        office.click((300, 320))
        office.expect("OFFICE: Clicked tile", start)
        assert office.log.read_text(errors="replace")[start:].count("OFFICE: Clicked") == 1


def standalone(work, env):
    shutil.copytree(ROOT / "projects/office", work / "projects/office")
    shutil.copyfile(ROOT / "assets/Iosevka-LICENSE.md", work / "assets/Iosevka-LICENSE.md")
    prefix = work.parent / "installed"
    subprocess.run(["make", "install-office", f"PREFIX={prefix}"], cwd=work, env=env, check=True)
    return prefix / "bin/office"


def test_app(app=None):
    with office_window() as open_office:
        with open_office() as office:
            env = office.env | {"CLANKER_OFFICE_FOLDER": ""}
            id = hire(office.build, b"Sleeper", CONFIGS["claude"])
            assert id == 1 and request(office.build, GET, id).ok
            work = office.build.parent
        with open_office() as office:
            # A stopped agent has the same place in each new window.
            until(lambda: office.workers(), "agent")
            sleeper = office.at(id, "lounge")
        if app is None:
            app = standalone(work, env)
        test_arguments(app, work, env)
        test_folder(app, work, env, sleeper)
        test_choose(app, work, env)


def test_loader():
    with office_window() as open_office:
        with open_office() as office:
            work, env = office.build.parent, office.env
        shutil.copytree(ROOT / "projects/office", work / "projects/office")
        shutil.copytree(ROOT / "modules/status", work / "modules/status")
        test_run_office(work, env)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", nargs="?", type=Path, help="path to an installed bin/office or an AppImage")
    args = parser.parse_args()
    if args.executable is not None:
        test_app(args.executable.absolute())
        print("PASS: standalone Office and its folder window")
        return
    with ThreadPoolExecutor() as pool:
        for part in [pool.submit(test_app), pool.submit(test_loader)]:
            part.result()
    print("PASS: standalone Office, its folder window, and the status bar of make run-office")


if __name__ == "__main__":
    main()
