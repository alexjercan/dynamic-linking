"""Send point-and-click feedback from the Clanker Review Chromium extension to a pinned agent."""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import threading
import zlib

from test_chat import CREATE, GET, PROMPT, chat_window, launches, request, until
from test_reload import ROOT
from test_workspace import CONFIGS, start

HOST_NAME = "com.clanker.review"
EXTENSION_ID = "jmonmdfmfkbjgekejhagfofcmlocpjdg"
EXTENSION = Path("build/extensions/chromium")
INSTALLED_EXTENSION = Path("clanker/extensions/chromium")
HOST = Path("build/clanker-browser-host")
PAGE = "browser_review.html"
BRIDGE_STATE = Path("clanker/browser.json")
# #tall in the fixture: CSS size, and the color each band shows above its end row.
# The fixed banner covers the first rows in the first tile only.
TALL_SIZE = (200, 2500)
TALL_BANDS = ((30, (255, 136, 0)), (900, (0, 255, 0)), (1700, (255, 0, 255)), (2500, (0, 255, 255)))
WINDOW_HEIGHT = 600


def prompts(build, pid):
    log = build / f"mcp-input-{pid}.jsonl"
    entries = [json.loads(line) for line in log.read_text().splitlines()] if log.exists() else []
    return [value for kind, value in entries if kind in ("prompt", "steer")]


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


def check_tall(data):
    """Check a stitched #tall screenshot: full height, exact bands at the seams, and the banner only on top."""
    width, height, pixel = decode_png(data)
    scale = width / TALL_SIZE[0]
    assert height == round(TALL_SIZE[1] * scale) and height > WINDOW_HEIGHT * scale, (width, height)
    edges = [round(end * scale) for end, _ in TALL_BANDS]
    for y in range(height):
        # Scaled rows at a band edge can blend two colors.
        if scale != 1 and any(abs(y - edge) <= 1 for edge in edges):
            continue
        expected = next(color for end, color in TALL_BANDS if y < end * scale)
        for x in (1, width // 2, width - 2):
            assert pixel(x, y)[:3] == expected and pixel(x, y)[3:] in ((), (255,)), (x, y, pixel(x, y))


def check_invalid_bridge(host, state_home):
    bridge = state_home / BRIDGE_STATE
    valid = until(lambda: bridge.exists() and bridge.read_bytes(), "browser bridge state")
    scratch = state_home.parent / "invalid-bridge"
    state = scratch / BRIDGE_STATE
    state.parent.mkdir(mode=0o700, parents=True)
    state.touch(mode=0o600)
    env = os.environ | {"XDG_STATE_HOME": str(scratch)}
    for data in (b"", valid[:-1], valid + b" extra", valid + b"{}"):
        state.write_bytes(data)
        result = subprocess.run([host, f"chrome-extension://{EXTENSION_ID}/"], env=env,
                                input=b"", capture_output=True, timeout=5)
        assert result.returncode == 1, (result.returncode, result.stderr)
        length, = struct.unpack_from("<I", result.stdout)
        body = result.stdout[4:]
        assert len(body) == length and json.loads(body)["type"] == "error"
        assert state.read_bytes() == data


def test_browser_review(work, display, state_home):
    build = work / "build"
    subprocess.run(["make", str(HOST), str(EXTENSION / "manifest.json")], cwd=work, check=True)
    config = work.parent / "config"
    (config / "chromium").mkdir(parents=True)
    site = work.parent / "site"
    site.mkdir()
    shutil.copy(ROOT / "tests" / "fixtures" / PAGE, site / PAGE)
    server = ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(site)))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_address[1]}/{PAGE}"
    # Only the test copy may script pages without a click on the extension button.
    extension = work.parent / "extension"
    shutil.copytree(work / EXTENSION, extension)
    manifest = json.loads((extension / "manifest.json").read_text())
    manifest["host_permissions"] = ["<all_urls>"]
    (extension / "manifest.json").write_text(json.dumps(manifest))
    profile = work.parent / "chromium-profile"
    launch = partial(start, work, display, "browser-review", state_home, config_home=config)
    session = launch()
    session.__enter__()
    try:
        first = request(build, CREATE, name=b"First", **CONFIGS["pi"]).id
        second = request(build, CREATE, name=b"Second", **CONFIGS["pi"]).id
        log = build / "chat-cli-launches"
        until(lambda: log.exists() and len(launches(build)) == 2, "both agents launch")
        registered = config / "chromium" / "NativeMessagingHosts" / f"{HOST_NAME}.json"
        host = json.loads(until(lambda: registered.exists() and registered.read_text(), "host registration"))
        assert host["path"] == str((work / HOST).resolve()) and host["type"] == "stdio"
        assert host["allowed_origins"] == [f"chrome-extension://{EXTENSION_ID}/"]
        check_invalid_bridge(work / HOST, state_home)
        # Clanker keeps a copy in a fixed folder so Load unpacked survives updates.
        installed = Path(os.environ["XDG_DATA_HOME"]) / INSTALLED_EXTENSION
        for built in (work / EXTENSION).iterdir():
            assert (installed / built.name).read_bytes() == built.read_bytes(), built.name
        (profile / "NativeMessagingHosts").mkdir(parents=True)
        shutil.copy(registered, profile / "NativeMessagingHosts")
        env = os.environ | {"XDG_STATE_HOME": str(state_home), "XDG_CONFIG_HOME": str(config)}
        with subprocess.Popen(["chromium", "--headless=new", "--disable-gpu", "--no-first-run",
                               "--no-default-browser-check", "--remote-debugging-port=0", "--window-size=800,600",
                               f"--user-data-dir={profile}", f"--load-extension={extension}", url],
                              env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as browser:
            try:
                port_file = profile / "DevToolsActivePort"
                until(port_file.exists, "Chromium debugging socket", timeout=20)
                port = port_file.read_text().splitlines()[0]
                with subprocess.Popen(["node", str(ROOT / "tests" / "browser_review.mjs"), port, url, EXTENSION_ID],
                                      stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as driver:
                    for line in driver.stdout:
                        line = line.strip()
                        if line == "DONE":
                            break
                        assert line.startswith("STEP "), line
                        step = line.split()[1]
                        if step == "switch-agent":
                            assert request(build, GET, second).selected == second
                        elif step == "element-sent":
                            # Pi takes the next comment too late, so Clanker sends it as a prompt.
                            until(lambda: not request(build, GET, first).agent(first).busy, "element turn")
                            (build / "pi-steer-late").touch()
                            assert request(build, PROMPT, first, prompt=b"Wait for steering").ok
                            until(lambda: b"Partial answer" in request(build, GET, first).transcript, "held turn")
                        elif step == "no-screenshot-sent":
                            (build / "pi-steer-late").unlink()
                        elif step in ("text-sent", "reconnected-sent", "tall-sent"):
                            pass
                        elif step == "stop-clanker":
                            session.__exit__(None, None, None)
                            session = None
                        elif step == "start-clanker":
                            session = launch()
                            session.__enter__()
                            assert request(build, GET, first).ok
                        driver.stdin.write("ok\n")
                        driver.stdin.flush()
                    assert driver.wait(timeout=30) == 0
            finally:
                browser.terminate()
                browser.wait(timeout=10)
        # Launch order does not identify agents. Transcripts below show which agent received each prompt.
        sent = [p for line in launches(build) for p in prompts(build, int(line.split()[1]))]
        element = [p for p in sent if "Make this box blue\nand round its corners" in p]
        assert len(element) == 1, sent
        assert f"URL: {url}\n" in element[0] and "Element: #red\n" in element[0]
        assert "Page title: Browser review fixture\n" in element[0]
        assert "Element text:\n> Red card\n" in element[0]
        capture = Path(element[0].split("Screenshot: ")[1].split("\n")[0])
        assert capture.read_bytes().startswith(b"\x89PNG") and capture.is_relative_to(state_home)
        plain = [p for p in sent if "No screenshot here" in p]
        assert len(plain) == 2 and plain[0] == plain[1] and "Screenshot:" not in plain[0] and "Element: #blue\n" in plain[0]
        selected = [p for p in sent if "Use a calmer tone" in p]
        assert len(selected) == 1 and "Selection in: #copy\n" in selected[0], selected
        assert "Selected text:\n> quick brown\n" in selected[0] and "Nearby text:\n> The quick brown fox" in selected[0]
        assert "Screenshot:" not in selected[0]
        assert len([p for p in sent if "Sent after reconnecting" in p]) == 1, sent
        assert not any("Discarded draft" in p for p in sent)
        tall = [p for p in sent if "Stitch this tall card" in p]
        assert len(tall) == 1 and "Element: #tall\n" in tall[0], tall
        check_tall(Path(tall[0].split("Screenshot: ")[1].split("\n")[0]).read_bytes())
        def user_rows(agent):
            rows = request(build, GET, agent).transcript.split(b"\x1e")
            return [row for row in rows if row.startswith(b"You: ")]
        history, other = user_rows(first), user_rows(second)
        for text in (b"Make this box blue", b"No screenshot here", b"Use a calmer tone", b"Sent after reconnecting",
                     b"Stitch this tall card"):
            assert len([row for row in history if text in row]) == 1 and not any(text in row for row in other), text
    finally:
        if session:
            session.__exit__(None, None, None)
        server.shutdown()


def main():
    with chat_window() as args:
        test_browser_review(*args)
    print("PASS: browser review pins an agent, outlines, crops, stitches tall elements, sends elements and text, reconnects, pauses, and stops")


if __name__ == "__main__":
    main()
