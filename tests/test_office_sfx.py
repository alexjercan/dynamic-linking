"""The Office sound player: cooldown, pitch, and the switch with a fake device, then the real files through raylib."""

from pathlib import Path
import shutil
import subprocess
import tempfile

from test_reload import FIXTURES, ROOT

SOUNDS = "assets/office/sfx"


def build(program, *sources, libraries=()):
    flags = subprocess.check_output(["pkg-config", "--cflags", "raylib"], text=True).split()
    subprocess.run(["clang", "-std=c17", "-Wall", "-Wextra", "-Werror", *map(str, sources), "-I", str(ROOT / "modules/office"),
                    "-o", str(program), *flags, *libraries], check=True)


def test_rules(work):
    program = work / "rules"
    build(program, FIXTURES / "office_sfx.c")
    subprocess.run([program], check=True)


def test_files(work):
    program = work / "device"
    libraries = subprocess.check_output(["pkg-config", "--libs", "raylib"], text=True).split()
    build(program, FIXTURES / "office_sfx_device.c", ROOT / "modules/office/office_sfx.c", libraries=libraries)

    def load():
        return subprocess.run([program], cwd=work, check=True, capture_output=True, text=True, timeout=20).stdout
    shutil.copytree(ROOT / SOUNDS, work / SOUNDS)
    names = sorted((work / SOUNDS).glob("*.wav"))
    log = load()
    assert f"OFFICE: Loaded {len(names)} of {len(names)} sounds" in log, log
    (work / SOUNDS / "ui_open.wav").write_text("This is not a sound")
    (work / SOUNDS / "door_open.wav").unlink()
    log = load()
    assert f"OFFICE: Loaded {len(names) - 2} of {len(names)} sounds" in log, log
    for name in ("ui_open", "door_open"):
        assert f"OFFICE: Could not load the sound {SOUNDS}/{name}.wav" in log, log


def main():
    with tempfile.TemporaryDirectory(prefix="clanker-sfx-") as folder:
        work = Path(folder)
        test_rules(work)
        test_files(work)
    print("PASS: Office sounds: cooldown, pitch, switch, missing and bad files, and no audio device")


if __name__ == "__main__":
    main()
