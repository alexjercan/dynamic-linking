"""Browser review in the Office: delivery, first come first served with Clanker, takeover, and old pins."""

import base64
from contextlib import suppress
import json
import os
from pathlib import Path
import struct
import subprocess
import uuid
import zlib

from test_browser_review import EXTENSION, EXTENSION_ID, HOST, HOST_NAME, INSTALLED_EXTENSION, prompts
from test_chat import CREATE, chat_window, launches, request, until
from test_office_directory import directory, open_door
from test_office_props import write
from test_office_sim import hire, office_window
from test_office_theme import open_clock, settings
from test_office_ui import tap
from test_workspace import CONFIGS, start

TAKEOVER = 10  # CLAIM_INTERVAL_MS in agent_browser.c, and time for a busy machine.
REFUSED = "The pinned agent is not in the connected app. Choose an agent for this tab again."


def png():
    chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(b"\0\xff\0\0")) + chunk(b"IEND", b"")


class Browser:
    """Starts the registered native host for each exchange, as the extension does."""

    def __init__(self, state_home):
        self.env = os.environ | {"XDG_STATE_HOME": str(state_home)}
        self.manifest = Path(os.environ["XDG_CONFIG_HOME"]) / "chromium/NativeMessagingHosts" / f"{HOST_NAME}.json"

    def host(self):
        return json.loads(self.manifest.read_text())["path"]

    def exchange(self, message, done):
        with subprocess.Popen([self.host(), f"chrome-extension://{EXTENSION_ID}/"], env=self.env,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as host:
            try:
                body = json.dumps(message).encode()
                try:
                    host.stdin.write(struct.pack("<I", len(body)) + body)
                    host.stdin.flush()
                except BrokenPipeError:  # The host ends early while no app has the connection.
                    with suppress(BrokenPipeError):
                        host.stdin.close()
                while len(header := host.stdout.read(4)) == 4:
                    frame = json.loads(host.stdout.read(*struct.unpack("<I", header)))
                    if frame["type"] == "error" or done(frame):
                        return frame
                return {"type": "error", "error": "closed"}
            finally:
                host.kill()

    def agents(self):
        return self.exchange({"type": "agents"}, lambda frame: frame["type"] == "agents")

    def connected(self, app, path):
        """Wait for the app and its folder. Returns the pin of its only agent."""
        def check():
            frame = self.agents() if self.manifest.exists() else {}
            spaces = [space for space in frame.get("workspaces", ()) if space["path"] == str(path) and space["agents"]]
            return spaces[0] if frame.get("app") == app and spaces else None
        space = until(check, f"browser review in {app}", timeout=TAKEOVER)
        assert len(space["agents"]) == 1
        return {"workspace": space["id"], "path": space["path"], "agent": space["agents"][0]["id"]}

    def send(self, pin, prompt, **fields):
        message = {"type": "send", "nonce": str(uuid.uuid4()), "prompt": prompt, "url": "http://127.0.0.1/page",
                   "target": {"kind": "element", "selector": "#red", "label": "Red card"}, **pin, **fields}
        return self.exchange(message, lambda frame: frame["type"] == "status" and frame["status"] in ("sent", "failed"))

    def refused(self, pin):
        frame = self.send(pin, "For another agent")
        assert frame["status"] == "failed" and frame["error"] == REFUSED, frame


def received(build, text):
    sent = [prompt for line in launches(build) for prompt in prompts(build, int(line.split()[1]))]
    assert not any("For another agent" in prompt for prompt in sent), sent
    return [prompt for prompt in sent if text in prompt]


def delivered(browser, build, pin, text, **fields):
    frame = browser.send(pin, text, **fields)
    assert frame["status"] == "sent", frame
    prompt, = until(lambda: received(build, text), text)
    return prompt


def open_folder(office, folder):
    # An employee at the door, or what it says, would get the click.
    for id in office.workers():
        office.at(id, "lounge")
    open_door(office)
    write(office, "Path", str(folder))
    directory(office, "typed path", path=str(folder))
    tap(office, "Return")
    directory(office, "other office", open=False, current=str(folder))


def build_review(work, _env=None):
    subprocess.run(["make", str(HOST), str(EXTENSION / "manifest.json")], cwd=work, check=True)


def test_office_browser(open_office, clanker_work, display):
    """Clanker runs in its own copy of the project and shares the state directory with the Office."""
    (Path(os.environ["XDG_CONFIG_HOME"]) / "chromium").mkdir()
    with open_office() as office:
        home, state_home = office.build.parent, Path(office.env["XDG_STATE_HOME"])
        browser = Browser(state_home)
        hire(office.build, b"Ada", CONFIGS["pi"])
        ada = browser.connected("Office", home)
        assert browser.host() == str((home / HOST).resolve())
        assert (Path(os.environ["XDG_DATA_HOME"]) / INSTALLED_EXTENSION / "manifest.json").exists()
        image = "data:image/png;base64," + base64.b64encode(png()).decode()
        prompt = delivered(browser, office.build, ada, "Make this box blue", image=image)
        assert "Element: #red\n" in prompt and "Element text:\n> Red card\n" in prompt
        capture = Path(prompt.split("Screenshot: ")[1].split("\n")[0])
        assert capture.read_bytes() == png() and capture.is_relative_to(state_home / "clanker-office")

        # Another folder has the same workspace and agent IDs, and other employees.
        other = home.parent / "other"  # The fake CLI writes to its build folder.
        (other / "build").mkdir(parents=True)
        open_folder(office, other)
        hire(office.build, b"Grace", CONFIGS["pi"])
        grace = browser.connected("Office", other)
        assert (grace["workspace"], grace["agent"]) == (ada["workspace"], ada["agent"])
        browser.refused(ada)
        open_folder(office, home)
        assert browser.connected("Office", home) == ada
        browser.refused(grace)

        # The first app keeps the connection.
        clanker = start(clanker_work, display, "browser", state_home)
        app, log = clanker.__enter__()
        until(lambda: "Another app has browser review" in log.read_text(errors="replace"), "Clanker without the connection")
        assert request(clanker_work / "build", CREATE, name=b"First", **CONFIGS["pi"]).ok
        delivered(browser, office.build, ada, "Still in the Office")

    try:
        # The Office is closed. Clanker takes over with its own files and refuses the pin of the Office.
        first = browser.connected("Clanker", clanker_work)
        assert browser.host() == str((clanker_work / HOST).resolve())
        browser.refused(ada)
        browser.refused(ada | {"path": first["path"]})
        delivered(browser, clanker_work / "build", first, "Now in Clanker")

        with open_office() as office:
            until(lambda: "Another app has browser review" in office.log.read_text(errors="replace"), "Office without the connection")
            assert browser.connected("Clanker", clanker_work) == first
            open_clock(office)
            settings(office, "no connection in the settings", browser="Another app has browser review.")
            office.screenshot("browser-other-app.png")
            app.kill()  # A crash also frees the connection.
            app.wait(timeout=5)
            assert browser.connected("Office", home) == ada
            settings(office, "connection in the settings", open=True, browser="")
            tap(office, "Escape")
            browser.refused(first)
            browser.refused(first | {"path": ada["path"]})
            delivered(browser, office.build, ada, "Back in the Office")
    finally:
        clanker.gen.close()


def main():
    with office_window(build_review) as open_office, chat_window() as (work, display, _):
        build_review(work)
        test_office_browser(open_office, work, display)
    print("PASS: browser review in the Office, first come first served, takeover after a close and a crash, and old pins")


if __name__ == "__main__":
    main()
