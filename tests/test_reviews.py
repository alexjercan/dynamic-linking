"""Exercise browser review registration, live assets and authenticated feedback routing."""

import json
import os
from http.client import HTTPConnection
from pathlib import Path
import shutil
import subprocess
import sys
from unittest.mock import patch
from urllib.parse import urlsplit
from uuid import uuid4

from test_chat import CANCEL, CREATE, GET, PROMPT, chat_window, request, until
from test_mcp import CREATE_AGENT, Mcp, OPEN_FILE, PI, PI_HOLD
from test_workspace import CONFIGS, start

ENTRY = "artifacts/checkout.html"


class Review:
    def __init__(self, url):
        self.url = urlsplit(url)

    def call(self, route="", *, data=None, status=200, origin=None, headers=None):
        headers = dict(headers or {})
        if data is not None:
            headers |= {"Content-Type": "application/json", "Origin": origin or f"http://{self.url.netloc}"}
        # Entries are absolute URLs on the content origin.
        url = urlsplit(route) if route.startswith("http://") else self.url._replace(path=self.url.path + route)
        connection = HTTPConnection(url.hostname, url.port, timeout=8)
        try:
            connection.request("POST" if data is not None else "GET", url.path + ("?" + url.query if url.query else ""),
                               None if data is None else json.dumps(data), headers)
            reply = connection.getresponse()
            body = reply.read()
            assert reply.status == status, (route, reply.status, body)
            return reply, body
        finally:
            connection.close()

    def state(self):
        return json.loads(self.call("state")[1])

    def event(self, revision):
        response, body = self.call(f"events?{revision}")
        assert response.getheader("Content-Type").startswith("text/event-stream")
        return json.loads(body.removeprefix(b"data: "))

    def send(self, data):
        return json.loads(self.call("comment", data=data)[1])


def desktop_handler(work):
    config, desktop = work.parent / "config", work.parent / "desktop"
    config.mkdir()
    (desktop / "applications").mkdir(parents=True)
    opened = work.parent / "review-url"
    script = work.parent / "browser.py"
    script.write_text(
        f"from pathlib import Path\nimport sys\nPath({str(opened)!r}).write_text(sys.argv[1])\n"
    )
    app = "clanker-test-browser.desktop"
    (desktop / "applications" / app).write_text(
        "[Desktop Entry]\nType=Application\nName=Clanker Test Browser\n"
        f"Exec={sys.executable} {script} %u\nMimeType=x-scheme-handler/http;\nTerminal=false\n"
    )
    (config / "mimeapps.list").write_text(f"[Default Applications]\nx-scheme-handler/http={app};\n")
    return opened, {"XDG_CONFIG_HOME": str(config), "XDG_DATA_HOME": str(desktop)}


def test_reviews(work, display, state_home):
    build = work / "build"
    source = work / ENTRY
    source.parent.mkdir()
    source.write_text(
        '<!doctype html><link rel="stylesheet" href="style.css">'
        '<a href="https://example.invalid/">Link</a><a href="#pay">Jump</a>'
        '<button id="pay" onclick="ignore()">Pay</button><script>window.executed = true</script>'
    )
    clip = bytes(range(256)) * 40000  # Larger than the HTML limit, so it must stream from disk.
    (source.parent / "clip.mp4").write_bytes(clip)
    (source.parent / "clip.webm").write_bytes(b"")
    (source.parent / "notes.txt").write_text("Not a page asset")
    style = source.parent / "style.css"
    style.write_text("#pay { color: red }")
    outside = work.parent / "outside.css"
    outside.write_text("Outside the workspace")
    (source.parent / "outside.css").symlink_to(outside)
    opened, desktop = desktop_handler(work)
    with patch.dict(os.environ, desktop), start(work, display, "browser-review", state_home):
        root = request(build, CREATE, name=b"Owner", **CONFIGS["pi"]).id
        root_mcp = Mcp(build, 0, "pi")
        worker = root_mcp.tool(CREATE_AGENT, PI | {"name": "Worker"})["agent_id"]
        worker_mcp = Mcp(build, 1, "pi")
        worker_mcp.agents(worker)
        worker_mcp.tool(OPEN_FILE, {"path": "../outside.css"}, error=True)
        assert worker_mcp.tool(OPEN_FILE, {"path": ENTRY}) == {"review_id": 1}
        assert b"\x1eReview: " + ENTRY.encode() in request(build, GET, worker).transcript
        url = until(lambda: opened.read_text() if opened.exists() else "", "default browser launch")
        review = Review(url)
        assert review.url.hostname == "127.0.0.1" and review.url.port != root_mcp.url.port
        _, shell = review.call()
        assert b'sandbox="allow-scripts allow-same-origin allow-forms"' in shell
        state = review.state()
        assert state["worker"] == "Worker" and state["path"] == ENTRY and state["revision"] == 1
        entry = state["entry"]
        content = urlsplit(entry)
        assert content.port not in (review.url.port, root_mcp.url.port)
        token = review.url.path.split("/")[2]
        assert token not in entry  # Page scripts can read this URL.
        headers, page = review.call(entry)
        bridge = f'<script src="/content/{content.path.split("/")[2]}/bridge.js"></script>'.encode()
        assert page.replace(bridge, b"", 1) == source.read_bytes() and page.startswith(b"<!doctype html>" + bridge)
        policy = headers.getheader("Content-Security-Policy")
        assert "sandbox allow-scripts" in policy and "default-src 'none'" in policy and "connect-src" not in policy
        assert f"frame-ancestors http://{review.url.netloc};" in policy
        base = entry.rsplit("/", 1)[0]
        assert review.call(base + "/style.css")[1] == b"#pay { color: red }"
        for missing in ("/outside.css", "/%2e%2e/%2e%2e/outside.css", "/notes.txt"):
            review.call(base + missing, status=404)
        # Neither the content token nor the content origin gives access to review state or comments.
        forged = {"nonce": str(uuid4()), "revision": 1, "target": "button#pay", "text": "Forged by the page"}
        content_root = f"http://{content.netloc}"
        content_token = content.path.split("/")[2]
        review.call(f"{content_root}/review/{token}/state", status=404)
        review.call(f"{content_root}/review/{token}/comment", data=forged, origin=content_root, status=404)
        review.call(f"{content_root}/content/{content_token}/comment", data=forged, origin=content_root, status=405)
        review.call(f"http://{review.url.netloc}/review/{content_token}/comment", data=forged, status=404)
        review.call("comment", data=forged, origin=content_root, status=403)

        video = base + "/clip.mp4"
        headers, body = review.call(video)
        assert body == clip and headers.getheader("Content-Type") == "video/mp4"
        assert headers.getheader("Accept-Ranges") == "bytes"
        assert review.call(base + "/clip.webm")[0].getheader("Content-Type") == "video/webm"
        size = len(clip)
        for value, first, last in [("bytes=0-", 0, size - 1), ("bytes=700000-700099", 700000, 700099),
                                   ("bytes=-300", size - 300, size - 1), (f"bytes={size - 5}-{size * 9}", size - 5, size - 1)]:
            headers, body = review.call(video, headers={"Range": value}, status=206)
            assert body == clip[first:last + 1], value
            assert headers.getheader("Content-Range") == f"bytes {first}-{last}/{size}"
        for value in (f"bytes={size}-", "bytes=-0", "bytes=99999999999999999999999-"):
            headers, body = review.call(video, headers={"Range": value}, status=416)
            assert not body and headers.getheader("Content-Range") == f"bytes */{size}"
        for value in ("items=0-4", "bytes=0-1,4-5", "bytes=9-4", "bytes=-", "bytes=x-2"):
            assert review.call(video, headers={"Range": value})[1] == clip, value
        assert request(build, GET, root).ok  # Selecting another agent does not reroute feedback.

        replacement = style.with_suffix(".tmp")
        replacement.write_text("#pay { color: blue }")
        replacement.replace(style)
        next_state = review.event(1)
        assert next_state["revision"] == 2  # A stylesheet-only save advances the revision.
        assert review.event(0) == next_state  # A freshly reconnected browser sees the current revision.
        # The pinned revision can still load media, but not the changed stylesheet or its own HTML.
        assert review.call(video, headers={"Range": "bytes=5-9"}, status=206)[1] == clip[5:10]
        review.call(base + "/style.css", status=409)
        review.call(entry, status=409)
        first = {"nonce": str(uuid4()), "revision": 1, "target": "button#pay", "text": "Make the button wider"}
        review.call("comment", data=first, origin="http://example.invalid", status=403)
        comment = review.send(first)  # The composer was opened at revision 1.
        assert review.send(first)["id"] == comment["id"]  # An ambiguous retry must never send twice.
        until(lambda: json.loads(review.call("state?" + str(comment["id"]))[1])["status"] == "Feedback sent.",
              "first comment delivered")
        entry = next_state["entry"]
        review.call(entry)
        assert review.call(entry.rsplit("/", 1)[0] + "/style.css")[1] == b"#pay { color: blue }"

        until(lambda: request(build, GET, worker).status == b"Ready", "worker ready after first feedback")
        assert request(build, PROMPT, worker, prompt=PI_HOLD.encode()).ok
        until(lambda: b"Partial answer" in request(build, GET, worker).transcript, "worker busy for Pi steering")
        second = {"nonce": str(uuid4()), "revision": 2, "target": 'Text "Pay" at button#pay', "text": "The spacing is now correct"}
        second_id = review.send(second)["id"]
        assert second_id == comment["id"] + 1
        until(lambda: json.loads(review.call("state?" + str(second_id))[1])["status"].startswith("Sending"),
              "Pi feedback queued for steering")
        (build / "mcp-release").touch()
        until(lambda: json.loads(review.call("state?" + str(second_id))[1])["status"] == "Feedback sent.",
              "second comment steered to the worker")
        lines = (build / f"mcp-input-{worker_mcp.pid}.jsonl").read_text().splitlines()
        messages = [json.loads(line) for line in lines]
        first_prompt = next(text for kind, text in messages if kind == "prompt" and first["text"] in text)
        second_prompt = next(text for kind, text in messages if kind == "steer" and second["text"] in text)
        assert f"Path: {ENTRY}\nRevision: 1\nTarget: button#pay" in first_prompt
        assert f"Path: {ENTRY}\nRevision: 2\nTarget: " + second["target"] in second_prompt
        assert sum(first["text"] in (text or "") for _, text in messages) == 1
        assert first["text"].encode() not in request(build, GET, root).transcript
        assert second["text"].encode() not in request(build, GET, root).transcript

        source.write_text('<!doctype html><link rel="stylesheet" href="style.css"><button id="pay">Checkout</button>')
        after_html = review.event(2)
        assert after_html["revision"] == 3 and b">Checkout<" in review.call(after_html["entry"])[1]

        opened.unlink()
        codex = root_mcp.tool(CREATE_AGENT, {"name": "Codex worker", "harness": "codex",
                                            "model_id": "gpt-6.2-sol", "thinking": "medium"})["agent_id"]
        codex_mcp = Mcp(build, 2, "codex")
        assert codex_mcp.tool(OPEN_FILE, {"path": ENTRY}) == {"review_id": 2}
        url = until(lambda: opened.read_text() if opened.exists() else "", "Codex worker browser launch")
        queued_review = Review(url)
        assert request(build, PROMPT, codex, prompt=b"Wait for cancellation").ok
        until(lambda: b"Codex partial" in request(build, GET, codex).transcript, "busy non-steerable worker")
        queued = {"nonce": str(uuid4()), "revision": 1, "target": "button#pay", "text": "Deliver at turn boundary"}
        queued_id = queued_review.send(queued)["id"]
        assert json.loads(queued_review.call(f"state?{queued_id}")[1])["status"].startswith("Queued")
        assert queued["text"].encode() not in request(build, GET, codex).transcript
        assert request(build, CANCEL, codex).ok
        until(lambda: queued["text"].encode() in request(build, GET, codex).transcript, "queued feedback delivered")


def test_browser(work, display, state_home):
    source = work / ENTRY
    source.parent.mkdir()
    fixtures = Path(__file__).with_name("fixtures")
    shutil.copy(fixtures / "review.html", source)
    shutil.copy(fixtures / "review.webm", source.parent)
    style = source.with_name("style.css")
    style.write_text("#pay { color: red }")
    opened, desktop = desktop_handler(work)
    build = work / "build"
    with patch.dict(os.environ, desktop), start(work, display, "real-browser-review", state_home):
        root = request(build, CREATE, name=b"Owner", **CONFIGS["pi"]).id
        worker = Mcp(build, 0, "pi").tool(CREATE_AGENT, PI | {"name": "Worker"})["agent_id"]
        client = Mcp(build, 1, "pi")
        client.agents(worker)
        assert client.tool(OPEN_FILE, {"path": ENTRY}) == {"review_id": 1}
        url = until(lambda: opened.read_text() if opened.exists() else "", "desktop review URL")
        assert request(build, GET, root).ok
        profile = work.parent / "chromium-profile"
        with subprocess.Popen(["chromium", "--headless", "--disable-gpu", "--no-first-run",
                               "--no-default-browser-check", "--remote-debugging-port=0",
                               f"--user-data-dir={profile}", "about:blank"],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as browser:
            try:
                port_file = profile / "DevToolsActivePort"
                until(port_file.exists, "Chromium debugging socket")
                port = port_file.read_text().splitlines()[0]
                subprocess.run(["node", str(Path(__file__).with_name("review_browser.mjs")), port, url, str(style),
                                *sys.argv[2:3]],
                               timeout=60, check=True)
            finally:
                browser.terminate()
                browser.wait(timeout=10)
        messages = [json.loads(line) for line in (build / f"mcp-input-{client.pid}.jsonl").read_text().splitlines()]
        prompts = [value for kind, value in messages if kind in ("prompt", "steer")]
        for revision, text, target in [(1, "First browser comment\nsecond line", "button#pay"),
                                       (2, "Selected browser comment", 'Text "Selected text" at p#copy'),
                                       (3, "Clip browser comment", "video#clip | at 2.")]:
            delivered = [value for value in prompts if text in value]
            assert len(delivered) == 1 and f"Revision: {revision}\nTarget: {target}" in delivered[0], messages
            assert text.encode() not in request(build, GET, root).transcript
        assert len([value for value in prompts if "User feedback on review" in value]) == 3, prompts
        assert all("Discarded browser comment" not in value for value in prompts)


def main():
    with chat_window() as args:
        test_reviews(*args)
    print("PASS: browser review, isolated content origin, media ranges, CSS-only reload, pinned revision, once-only delivery and Pi steering")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--browser"]:  # An optional path saves a screenshot.
        with chat_window() as args:
            test_browser(*args)
    else:
        main()
