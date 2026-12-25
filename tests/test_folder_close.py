"""Closing a folder with running agents does not stall frames and still reaps the providers."""

import os
from pathlib import Path
import tempfile

from test_chat import CLI_LAUNCH_LOG, ADD_FOLDER, CREATE, GET, STOP_CLOSE_FOLDER, chat_window, launches, request, until
from test_drafts import Ui
from test_workspace import CONFIGS, start

# 60 frames per second leave 16.7 ms per frame.
FRAME_BUDGET_US = 16_700


def launch_count(build):
    return len(launches(build)) if (build / CLI_LAUNCH_LOG).exists() else 0


def provider_pids(build, start_index):
    return [int(line.split()[1]) for line in launches(build)[start_index:]]


def reaped(pid):
    # A zombie keeps its /proc entry until the parent reaps it.
    return not Path(f"/proc/{pid}").exists()


def create_ready(build, name):
    """Create an agent in the first folder. Its launch is in the log before the launch of the next agent."""
    # A reopened folder is not selected, so name it in each request.
    agent = request(build, CREATE, name=name, namespace_id=1, **CONFIGS["pi"]).id
    until(lambda: request(build, GET, agent, namespace_id=1).status == b"Ready", "agent ready")
    return agent


def running_folder(build):
    start_index = launch_count(build)
    for name in (b"First", b"Second"):
        create_ready(build, name)
    pids = provider_pids(build, start_index)
    assert len(pids) == 2 and not any(map(reaped, pids)), pids
    return pids


def test_folder_close(work, display, state_home):
    build = work / "build"
    with start(work, display, "folder-close", state_home):
        ui = Ui(build, display)
        pids = running_folder(build)
        ui.composer()  # Reset the longest update.
        assert request(build, STOP_CLOSE_FOLDER, namespace_id=1).ok
        until(lambda: all(map(reaped, pids)), "providers reaped after close")
        close_us = ui.composer()["max_update_us"]
        assert close_us < FRAME_BUDGET_US, close_us

        # Reopen while the old providers are still in their grace period.
        assert request(build, ADD_FOLDER, prompt=os.fsencode(work)).ok
        pids = running_folder(build)
        assert request(build, STOP_CLOSE_FOLDER, namespace_id=1).ok
        assert request(build, ADD_FOLDER, prompt=os.fsencode(work)).ok
        assert all(map(reaped, pids)), pids
        assert request(build, GET, namespace_id=1).ok
    return close_us


def main():
    # Closing saves the state on the frame. Keep it in memory, so a slow disk does not look like a wait for a provider.
    with chat_window() as (work, display, _), tempfile.TemporaryDirectory(dir="/dev/shm") as state_home:
        close_us = test_folder_close(work, display, Path(state_home))
    print(f"PASS: closing a folder with 2 running providers took at most {close_us / 1000:.2f} ms per frame; "
          "providers reaped, and an immediate reopen waits for them")


if __name__ == "__main__":
    main()
