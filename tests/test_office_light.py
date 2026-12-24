"""The light of the day in the Office and the clock on the wall, at times that the test sets."""

from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timedelta, timezone
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from test_chat import package_flags, until
from test_office_directory import directory, open_door
from test_office_props import write
from test_office_sim import MODULE, hire, office_window
from test_office_theme import CLOCK, open_clock, settings
from test_office_ui import tap, tooltip, windows
from test_reload import FIXTURES, ROOT, publish, wait_for
from test_workspace import CONFIGS

OFFICE = ROOT / "modules/office"
# Points of the room: the floor far from the lights, the ends of the hands at 3 o'clock, and the case of the clock.
FLOOR, MINUTE, HOUR = (480, 300), (431, 8), (436, 16)
MINUTE_COLOR, HOUR_COLOR = (208, 72, 72), (52, 54, 72)
WHITE = (255, 255, 255)
LOOKS = {  # The time, the tint, and how bright the lamps are.
    "morning": ("08:00", (255, 240, 226), 0),
    "day": ("12:00", WHITE, 0),
    "fade": ("17:45", (247, 228, 221), 128),
    "evening": ("19:30", (238, 200, 186), 255),
    "night": ("23:30", (118, 118, 162), 255),
}


def test_rules(work):
    program = work / "office-light"
    subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
                    FIXTURES / "office_light.c", OFFICE / "office_light.c", "-I", OFFICE, "-o", program,
                    *package_flags(ROOT, "raylib"), "-lm"], check=True)
    hours = (0, 5, -7)
    lines = subprocess.run([program], input="\n".join(map(str, hours)), check=True, timeout=30,
                           capture_output=True, text=True).stdout.split()
    now = datetime.now(timezone.utc)
    for hour, line in zip(hours, lines, strict=True):
        local = now + timedelta(hours=hour)
        late = (local.hour * 60 + local.minute - int(line)) % (24 * 60)
        assert late <= 1, (hour, line, local)


def rgb(color):
    return tuple(bytes.fromhex(color[1:]))


def near(color, expected, error=2):
    return all(abs(a - b) <= error for a, b in zip(color, expected, strict=True))


def set_time(office, time, *points):
    """Set the time and return the light, with the colors at the points."""
    file = office.build / "office-time"
    temporary = file.with_suffix(".tmp")
    temporary.write_text("\n".join([time, *(f"{x},{y}" for x, y in points)]))
    temporary.rename(file)
    hour, minute = map(int, time.split(":"))

    def check():
        light = windows(office).get("light")
        return light if light and light["time"] == hour * 60 + minute and len(light["colors"]) == len(points) else None
    light = until(check, f"light at {time}")
    return rgb(light["tint"]), light["lamps"], [rgb(color) for color in light["colors"]]


def test_looks(office):
    plate = until(lambda: windows(office)["settings"]["nameplates"][0][2] and windows(office)["settings"]["nameplates"][0], "name on the desk")
    border = (plate[0], plate[1] + plate[3] // 2)  # The panel has no corners.
    _, _, (floor, name) = set_time(office, "12:00", FLOOR, border)
    for look, (time, tint, lamps) in LOOKS.items():
        light = set_time(office, time, FLOOR, border)
        assert light[:2] == (tint, lamps), (look, light)
        # The light multiplies the room, but not the names.
        assert near(light[2][0], [a * b / 255 for a, b in zip(floor, tint)]), (look, floor, light)
        assert light[2][1] == name, (look, name, light)
        office.screenshot(f"light-{look}.png")


def test_clock(office):
    # The clock is as easy to read at night as by day.
    for time in ("15:00", "03:00"):
        _, _, colors = set_time(office, time, MINUTE, HOUR)
        assert near(colors[0], MINUTE_COLOR) and near(colors[1], HOUR_COLOR), (time, colors)
    for time in ("00:00", "06:30", "23:59"):
        set_time(office, time)
        assert time in tooltip(office, CLOCK, "Clock", "settings", time)
        office.screenshot(f"light-clock-{time.replace(':', '')}.png")
    open_clock(office)
    tap(office, "Escape")
    settings(office, "closed settings", open=False)


def test_reload(office):
    """A hot reload and another folder keep the light."""
    time, tint, lamps = LOOKS["night"]
    before = set_time(office, time, FLOOR)
    assert before[:2] == (tint, lamps)
    start = len(office.log.read_text(errors="replace"))
    source = office.build.parent / MODULE
    publish(source, source.read_text() + "\n// reload\n")
    wait_for(office.app, office.log, "OFFICE: Loaded", start)
    until(lambda: windows(office)["light"]["colors"], "light after the reload")
    assert set_time(office, time, FLOOR) == before
    other = office.build.parent.parent / "other"
    other.mkdir()
    open_door(office)
    write(office, "Path", str(other))
    directory(office, "typed path", path=str(other))
    tap(office, "Return")
    directory(office, "other office", open=False, current=str(other))
    # The last frame of the directory window is still in front of the room.
    until(lambda: set_time(office, time, FLOOR) == before, "same light in the other office")


def test_room():
    with office_window() as open_office, open_office() as office:
        hire(office.build, b"Ada", CONFIGS["pi"], desk=1)
        test_looks(office)
        test_clock(office)
        test_reload(office)


def main():
    with TemporaryDirectory(prefix="office-light-") as work, ThreadPoolExecutor() as pool:
        for part in [pool.submit(test_rules, Path(work)), pool.submit(test_room)]:
            part.result()
    print("PASS: Office light in four looks and a fade, clock hands and tooltip, time zone change, hot reload, and folder change")


if __name__ == "__main__":
    main()
