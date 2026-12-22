"""Keep each agent's composer draft across agent switches, folders, and restarts."""

import json
import os
from pathlib import Path
import subprocess

from test_chat import CREATE, GET, chat_window, launches, prepare_chat_workspace, request, until
from test_workspace import CONFIGS, start, state_file

ALPHA = "Alpha line one\nAlpha line two\n\n  indented end"
BETA = "Beta\n\nlast"
GAMMA = "Gamma in another folder"
COPILOT = dict(provider=b"copilot", model=b"auto", thinking=b"default")
QUEUED = b"\x1eQueued: "


class Ui:
    def __init__(self, build, display):
        self.build = build
        self.env = os.environ | {"DISPLAY": f":{display}"}
        self.window = subprocess.check_output(
            ["xdotool", "search", "--onlyvisible", "--name", "^Clanker$"], env=self.env, text=True, timeout=5,
        ).strip()
        self.xdo("windowfocus", self.window)
        self.xdo("mousemove", "--window", self.window, "640", "400")

    def xdo(self, *args):
        subprocess.run(["xdotool", *args], env=self.env, check=True, timeout=5)

    def key(self, name, *modifiers):
        down = [arg for modifier in modifiers for arg in ("keydown", modifier)]
        up = [arg for modifier in reversed(modifiers) for arg in ("keyup", modifier)]
        self.xdo(*down, "keydown", name, "sleep", "0.08", "keyup", name, *up, "sleep", "0.10")

    def type_text(self, text):
        for i, line in enumerate(text.split("\n")):
            if i:
                self.key("Return", "shift")
            if line:
                self.xdo("type", "--delay", "40", line)

    def composer(self):
        reply = self.build / "composer.json"
        reply.unlink(missing_ok=True)
        (self.build / "composer.probe").touch()
        until(reply.exists, "composer probe")
        return json.loads(reply.read_text())

    def wait(self, test, label):
        try:
            return until(lambda: (state if test(state := self.composer()) else None), label)
        except AssertionError as error:
            error.add_note(repr(self.composer()))
            raise

    def show(self, id, draft):
        assert request(self.build, GET, id).ok
        return self.wait(lambda c: c["agent"] == id and c["draft"] == draft, f"agent {id} shows {draft!r}")

    def write(self, id, text):
        self.show(id, "")
        self.wait(lambda c: c["focused"], f"agent {id} composer focus")
        self.type_text(text)
        self.wait(lambda c: c["draft"] == text, f"typed draft for agent {id}")


def draft_file(state_home, work, id):
    return state_file(state_home, work).parent / f"agent-{id}.draft"


def prompts(build, index):
    path = build / f"mcp-input-{launches(build)[index].split()[1]}.jsonl"
    if not path.exists():
        return []
    return [value for event, value in map(json.loads, path.read_text().splitlines()) if event == "prompt"]


def test_drafts(work, display, state_home):
    build = work / "build"
    other = work.parent / "other folder"
    prepare_chat_workspace(other)
    claude = work / "fake-bin" / "claude"
    hold, release = build / "copilot-open-hold", build / "copilot-open-release"

    with start(work, display, "drafts", state_home):
        ui = Ui(build, display)
        alpha = request(build, CREATE, name=b"Alpha", **CONFIGS["pi"]).id
        beta = request(build, CREATE, name=b"Beta", **CONFIGS["claude"]).id
        until(lambda: request(build, GET, beta).status == b"Ready", "Beta ready")
        ui.write(alpha, ALPHA)
        ui.write(beta, BETA)
        ui.show(alpha, ALPHA)
        ui.show(beta, BETA)
        until(lambda: draft_file(state_home, work, beta).exists(), "Beta draft saved")
        assert draft_file(state_home, work, alpha).read_text() == ALPHA
        assert draft_file(state_home, work, beta).read_text() == BETA

        # A Copilot prompt queued while the CLI starts survives shutdown and is not resent.
        hold.touch()
        pending = request(build, CREATE, name=b"Pending", **COPILOT).id
        ui.write(pending, "Queued before exit")
        ui.key("Return")
        ui.wait(lambda c: c["opening_queued"] and not c["draft"], "Copilot prompt queued")
        ui.type_text("Newer")
        ui.wait(lambda c: c["draft"] == "Newer", "newer Copilot draft")
        until(lambda: draft_file(state_home, work, pending).exists(), "newer Copilot draft saved")
        copilot_launch = len(launches(build)) - 1

    hold.unlink()
    assert not release.exists() and prompts(build, copilot_launch) == []
    with start(work, display, "drafts-restart", state_home):
        ui = Ui(build, display)
        ui.show(alpha, ALPHA)
        ui.show(beta, BETA)
        ui.show(pending, "Queued before exit\n\nNewer")
        assert QUEUED not in request(build, GET, pending).transcript
        assert all(prompts(build, i) == [] for i in range(len(launches(build))))
        assert not (state_file(state_home, work).parent / f"agent-{pending}.unsent").exists()

    # The same numeric agent ID in another folder has its own draft.
    with start(other, display, "drafts-other", state_home):
        ui = Ui(other / "build", display)
        same = request(other / "build", CREATE, name=b"Other", **CONFIGS["pi"]).id
        assert same == alpha
        ui.write(same, GAMMA)
        until(lambda: draft_file(state_home, other, same).exists(), "other folder draft saved")
    assert draft_file(state_home, other, alpha).read_text() == GAMMA
    assert draft_file(state_home, work, alpha).read_text() == ALPHA

    # A rejected send keeps its draft, including after restart.
    claude.rename(claude.with_name("claude-missing"))
    path = os.environ["PATH"]
    os.environ["PATH"] = os.pathsep.join(d for d in path.split(os.pathsep) if not (Path(d) / "claude").exists())
    with start(work, display, "drafts-rejected", state_home):
        ui = Ui(build, display)
        ui.show(beta, BETA)
        ui.key("Return")
        ui.wait(lambda c: "claude" in c["status"].lower() and c["draft"] == BETA, "rejected send")
    with start(work, display, "drafts-rejected-restart", state_home):
        ui = Ui(build, display)
        ui.show(beta, BETA)
    os.environ["PATH"] = path
    claude.with_name("claude-missing").rename(claude)

    # Sending one draft and erasing another clears both, also after restart.
    with start(work, display, "drafts-clear", state_home):
        ui = Ui(build, display)
        ui.show(alpha, ALPHA)
        ui.key("Return")
        until(lambda: b"pi turn 1:" in request(build, GET, alpha).transcript, "Alpha sent")
        ui.wait(lambda c: not c["draft"], "Alpha composer cleared")
        until(lambda: not draft_file(state_home, work, alpha).exists(), "Alpha draft removed")
        ui.show(beta, BETA)
        ui.key("a", "ctrl")
        ui.key("BackSpace")
        ui.wait(lambda c: not c["draft"], "Beta erased")
        until(lambda: not draft_file(state_home, work, beta).exists(), "Beta draft removed")
    with start(work, display, "drafts-clear-restart", state_home):
        ui = Ui(build, display)
        ui.show(alpha, "")
        ui.show(beta, "")


def main():
    with chat_window() as (work, display, state_home):
        test_drafts(work, display, state_home)
    print("PASS: per-agent drafts survive switches and restarts, stay per folder, clear on send or erase")


if __name__ == "__main__":
    main()
