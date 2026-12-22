"""Send point-and-click feedback from the Clanker Review Firefox extension to a pinned agent."""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import threading
import zlib

from test_browser_review import HOST, HOST_NAME, PAGE, prompts
from test_chat import CREATE, GET, chat_window, launches, request, until
from test_reload import ROOT
from test_workspace import CONFIGS, start

EXTENSION_ID = "clanker-review@clanker"
EXTENSION = Path("build/extensions/firefox")
TEST_PIN = ROOT / "tests" / "fixtures" / "browser_review_pin.js"
# The driver's send steps, and text that shows Clanker delivered each one.
DELIVERED = {"element-sent": "Make this box blue\nand round its corners", "text-sent": "Use a calmer tone"}
BIDI_READY = re.compile(r"WebDriver BiDi listening on ws://127\.0\.0\.1:(\d+)")


def decode_png(data):
    """Return width, height, and an RGBA pixel reader for an 8-bit RGB or RGBA PNG."""
    assert data.startswith(b"\x89PNG\r\n\x1a\n")
    at, idat, header = 8, b"", None
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBB", body[:10])
        elif kind == b"IDAT":
            idat += body
        at += 12 + length
    width, height, depth, color = header
    assert depth == 8 and color in (2, 6), header
    channels = 4 if color == 6 else 3
    raw, stride = zlib.decompress(idat), width * channels
    rows, previous = [], bytearray(stride)
    for y in range(height):
        kind, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up, corner = previous[i], previous[i - channels] if i >= channels else 0
            if kind == 1:
                line[i] = (line[i] + left) & 255
            elif kind == 2:
                line[i] = (line[i] + up) & 255
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 255
            elif kind == 4:
                p = left + up - corner
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                line[i] = (line[i] + (left if pa <= pb and pa <= pc else up if pb <= pc else corner)) & 255
        rows.append(line)
        previous = line
    return width, height, lambda x, y: tuple(rows[y][x * channels:x * channels + channels])


def test_browser_review_firefox(work, display, state_home):
    build = work / "build"
    subprocess.run(["make", str(HOST), "extensions"], cwd=work, check=True)
    home = Path(os.environ["HOME"])
    (home / ".mozilla").mkdir(exist_ok=True)
    site = work.parent / "site"
    site.mkdir()
    shutil.copy(ROOT / "tests" / "fixtures" / PAGE, site / PAGE)
    server = ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(site)))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_address[1]}/{PAGE}"
    # Only the test copy may script pages without a click on the extension button.
    extension = work.parent / "firefox-extension"
    shutil.copytree(work / EXTENSION, extension)
    manifest = json.loads((extension / "manifest.json").read_text())
    manifest["host_permissions"] = ["<all_urls>"]
    # BiDi cannot open extension pages, so the test copy pins the fixture tab as the popup would.
    manifest["background"]["scripts"].append(TEST_PIN.name)
    (extension / "manifest.json").write_text(json.dumps(manifest))
    (extension / TEST_PIN.name).write_text(TEST_PIN.read_text().replace("FIXTURE_URL", json.dumps(url)))
    profile = work.parent / "firefox-profile"
    profile.mkdir()
    (profile / "user.js").write_text('user_pref("browser.shell.checkDefaultBrowser", false);\n')
    sent_prompts = lambda: [p for line in launches(build) for p in prompts(build, int(line.split()[1]))]
    with start(work, display, "browser-review-firefox", state_home):
        first = request(build, CREATE, name=b"First", **CONFIGS["pi"]).id
        second = request(build, CREATE, name=b"Second", **CONFIGS["pi"]).id
        until(lambda: (build / "chat-cli-launches").exists() and len(launches(build)) == 2, "both agents launch")
        registered = home / ".mozilla" / "native-messaging-hosts" / f"{HOST_NAME}.json"
        host = json.loads(until(lambda: registered.exists() and registered.read_text(), "Firefox host registration"))
        assert host["path"] == str((work / HOST).resolve()) and host["type"] == "stdio"
        assert host["allowed_extensions"] == [EXTENSION_ID] and "allowed_origins" not in host
        env = os.environ | {"XDG_STATE_HOME": str(state_home), "MOZ_HEADLESS": "1"}
        with subprocess.Popen(["firefox", "--headless", "--no-remote", "--profile", str(profile),
                               "--remote-debugging-port=0", "--width=800", "--height=600"],
                              env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True) as browser:
            console = []
            try:
                port = None
                for line in browser.stderr:
                    match = BIDI_READY.search(line)
                    if match:
                        port = match.group(1)
                        break
                assert port, "Firefox did not start WebDriver BiDi"
                threading.Thread(target=lambda: console.extend(browser.stderr), daemon=True).start()
                with subprocess.Popen(["node", str(ROOT / "tests" / "browser_review_firefox.mjs"), port, url,
                                       str(extension), EXTENSION_ID],
                                      stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as driver:
                    for line in driver.stdout:
                        line = line.strip()
                        if line == "DONE":
                            break
                        assert line.startswith("STEP "), line
                        step = line.split()[1]
                        if step == "switch-agent":
                            assert request(build, GET, second).selected == second
                        elif step in DELIVERED:
                            until(lambda: any(DELIVERED[step] in p for p in sent_prompts()), f"{step} delivery")
                        driver.stdin.write("ok\n")
                        driver.stdin.flush()
                    assert driver.wait(timeout=30) == 0
            except BaseException:
                print("Firefox stderr:\n" + "".join(console[-60:]))
                raise
            finally:
                browser.terminate()
                browser.wait(timeout=10)
                server.shutdown()
        sent = sent_prompts()
        element = [p for p in sent if "Make this box blue\nand round its corners" in p]
        assert len(element) == 1, sent
        assert f"URL: {url}\n" in element[0] and "Element: #red\n" in element[0]
        assert "Page title: Browser review fixture\n" in element[0] and "Element text:\n> Red card\n" in element[0]
        capture = Path(element[0].split("Screenshot: ")[1].split("\n")[0])
        assert capture.is_relative_to(state_home)
        width, height, pixel = decode_png(capture.read_bytes())
        assert (width, height) == (120, 80), (width, height)
        for x, y in ((1, 1), (width - 2, 1), (1, height - 2), (width - 2, height - 2)):
            assert pixel(x, y)[:3] == (255, 0, 0) and pixel(x, y)[3:] in ((), (255,)), (x, y, pixel(x, y))
        selected = [p for p in sent if "Use a calmer tone" in p]
        assert len(selected) == 1 and "Selection in: #copy\n" in selected[0], selected
        assert "Selected text:\n> quick brown\n" in selected[0] and "Screenshot:" not in selected[0]
        assert not any("Discarded draft" in p for p in sent)
        rows = lambda agent: [r for r in request(build, GET, agent).transcript.split(b"\x1e") if r.startswith(b"You: ")]
        history, other = rows(first), rows(second)
        for text in (b"Make this box blue", b"Use a calmer tone"):
            assert len([row for row in history if text in row]) == 1 and not any(text in row for row in other), text


def main():
    with chat_window() as args:
        test_browser_review_firefox(*args)
    print("PASS: Firefox review pins an agent, crops, sends elements and text, and drops an Esc draft")


if __name__ == "__main__":
    main()
