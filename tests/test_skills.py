"""Exercise the native skill picker, draft edits and caller-scoped MCP playbooks."""

import json
import os
from pathlib import Path
import shutil
import subprocess

from test_chat import GET, LIST, chat_window, launches, request, until
from test_mcp import CREATE_AGENT, EDIT_AGENT, LIST_SKILLS, Mcp, PI
from test_workspace import start, state_file

# The picker lists packaged and user skills sorted by ID. The test owns both folders, so
# shipped skill changes do not move picker rows. background-jobs sorts third, and seven
# skills make the result list scroll.
PACKAGED_SKILLS = ["background-jobs", "code-review", "handoff", "release-notes"]
USER_SKILLS = ["api-checklist", "api-design", "workflow-notes"]
ATTACHED = ["api-checklist", "api-design", "background-jobs"]
LAST = "workflow-notes"
REVIEWER = "This review prompt comes from an edited Markdown file."


def test_skills(work, display, state_home):
    build = work / "build"
    env = os.environ | {"DISPLAY": f":{display}"}
    config = work.parent / "user-config"
    override = config / "clanker" / "skills" / "background-jobs" / "SKILL.md"
    override.parent.mkdir(parents=True)
    skill = ("---\nname: background-jobs\ndescription: Check long-running commands with custom proof.\n---\n"
             "\nFirst custom playbook.\n")
    override.write_text(skill)
    packaged = work / "assets" / "skills"
    shutil.rmtree(packaged)
    for root, names in ((packaged, PACKAGED_SKILLS), (config / "clanker" / "skills", USER_SKILLS)):
        for name in names:
            folder = root / name
            folder.mkdir(parents=True, exist_ok=True)
            if not (folder / "SKILL.md").exists():
                (folder / "SKILL.md").write_text(f"---\nname: {name}\ndescription: Skill {name}.\n---\n\nUse {name}.\n")
    prompt = config / "clanker" / "prompts" / "reviewer.md"
    prompt.parent.mkdir(parents=True)
    prompt.write_text(REVIEWER + "\n")

    def xdo(*args):
        return subprocess.check_output(["xdotool", *args], env=env, text=True, timeout=5)

    def locate():
        return xdo("search", "--onlyvisible", "--name", "^Linker$").strip()

    def frame():
        # The app answers requests from its frame loop. The second reply follows a full frame,
        # so a slow renderer cannot merge or miss input.
        for _ in range(2):
            request(build, LIST)

    def click(x, y):
        xdo("mousemove", "--window", window, str(x), str(y))
        frame()
        xdo("mousedown", "1", "sleep", "0.05")
        frame()
        xdo("mouseup", "1", "sleep", "0.05")
        frame()

    def key(name):
        xdo("keydown", name, "sleep", "0.05")
        frame()
        xdo("keyup", name, "sleep", "0.05")
        frame()

    def type_text(text):
        xdo("type", "--delay", "45", text)
        frame()

    def scroll(x, y, clicks):
        xdo("mousemove", "--window", window, str(x), str(y))
        frame()
        for _ in range(abs(clicks)):  # Raylib keeps only the last wheel event in a frame.
            xdo("click", "5" if clicks > 0 else "4", "sleep", "0.03")
            frame()

    def capture(name):
        if folder := os.environ.get("CLANKER_EDITOR_SCREENSHOTS"):
            xdo("sleep", "0.12")
            subprocess.run(["import", "-window", window, str(Path(folder) / name)],
                           env=env, check=True, timeout=5)

    def skills(client):
        return client.tool(LIST_SKILLS, {})["skills"]

    with start(work, display, "create-skills", state_home, config_home=config):
        window = locate()
        xdo("windowfocus", window)
        click(895, 115)
        type_text("Skill owner")
        click(732, 467)
        click(480, 217)
        click(480, 217)
        type_text("CUSTOM PROOF")  # Search includes the edited description and stays focused after an attachment.
        click(480, 217)
        click(645, 481)  # Done closes the picker and keeps the attached skills in the draft.

        click(220, 308)  # Selecting a template leaves attached skills in place.
        key("Down")
        key("Down")
        key("Return")
        if os.environ.get("CLANKER_EDITOR_SCREENSHOTS"):
            key("End")
            type_text(" ")  # A draft edit reveals the inline name field and Save button.
            click(465, 308)
            type_text("Review checklist")
            capture("agent-editor.png")
        click(755, 576)
        owner = until(lambda: (reply if (reply := request(build, LIST)).count else None), "create agent with skills").id
        owner_mcp = Mcp(build, 0, "codex")
        assert [skill["id"] for skill in skills(owner_mcp)] == ATTACHED
        assert all(skill["name"] and skill["description"] and skill["playbook"] for skill in skills(owner_mcp))
        assert skills(owner_mcp)[2]["playbook"] == "First custom playbook."
        override.write_text(skill.replace("First custom playbook.", "Edited while Clanker is running."))
        assert skills(owner_mcp)[2]["playbook"] == "Edited while Clanker is running."
        override.write_text("invalid frontmatter")
        owner_mcp.tool(LIST_SKILLS, {}, error=True)
        override.write_text(skill)
        other = owner_mcp.tool(CREATE_AGENT, PI | {"name": "Other agent"})["agent_id"]
        other_mcp = Mcp(build, 1, "pi")
        assert skills(other_mcp) == []
        other_mcp.tool(LIST_SKILLS, {"agent_id": owner}, error=True)

        def remove_two():
            click(929, 154)
            click(330, 467)  # Remove the first skill by clicking the row.
            click(774, 497)  # Remove Background jobs by clicking its X.

        remove_two()
        click(211, 558)  # Cancel discards both removals.
        assert [skill["id"] for skill in skills(owner_mcp)] == ATTACHED

        click(929, 154)
        click(730, 437)
        click(675, 129)  # Close the picker with X, with the original skills still attached.
        click(330, 467)
        click(774, 497)
        click(755, 558)
        until(lambda: [skill["id"] for skill in skills(owner_mcp)] == [ATTACHED[1]], "save removals")
        owner_mcp.tool(EDIT_AGENT, {"agent_id": owner, "name": "Skill owner"})
        assert [skill["id"] for skill in skills(owner_mcp)] == [ATTACHED[1]]

        click(929, 193)  # Edit the separate agent with an empty skill list.
        click(732, 467)
        # Drag from beside the scrollbar. The press must not add the skill of the row next to it.
        xdo("mousemove", "--window", window, "690", "400")
        frame()
        xdo("mousedown", "1", "sleep", "0.05")
        frame()
        xdo("mousemove", "--window", window, "480", "600")
        frame()
        xdo("mouseup", "1", "sleep", "0.05")
        frame()
        click(480, 437)  # The last skill is accessible after scrolling the results.
        click(645, 481)
        click(755, 558)
        until(lambda: [skill["id"] for skill in skills(other_mcp)] == [LAST], "attach a scrolled result")
        assert [skill["id"] for skill in skills(owner_mcp)] == [ATTACHED[1]]

        xdo("windowsize", window, "960", "360", "sleep", "0.2")
        frame()
        click(895, 115)
        type_text("Short window")
        key("Tab")
        key("Tab")  # Reveal the prompt and focus it via the keyboard.
        lines = [f"Instruction line {i}" for i in range(1, 9)]
        for i, line in enumerate(lines):
            if i:
                key("Return")
            type_text(line)
        scroll(480, 230, 3)  # The prompt is at its last line, so the body receives the wheel.
        click(732, 238)
        key("Return")  # The search field owns this key, even though Create Agent is underneath.
        assert request(build, LIST).count == 2
        scroll(480, 250, 6)
        capture("agent-skills-short.png")
        click(480, 252)
        click(645, 296)
        click(755, 305)

        def find_short_agent():
            listing = request(build, LIST)
            return next((agent.id for agent in listing.agents[:listing.count] if agent.name == b"Short window"), None)

        short = until(find_short_agent, "create agent from the short editor")
        request(build, GET, owner)
        resume_index = len(launches(build))

    saved = {agent["id"]: agent for agent in json.loads(state_file(state_home, work).read_text())["agents"]}
    assert saved[owner]["skills"] == [ATTACHED[1]]
    assert saved[owner]["initialPrompt"]["text"].startswith(REVIEWER)
    assert saved[other]["skills"] == [LAST]
    assert saved[short]["initialPrompt"]["text"] == "\n".join(lines)
    assert saved[short]["skills"] == [LAST]

    with start(work, display, "resume-skills", state_home, config_home=config):
        request(build, GET, owner)
        owner_mcp = Mcp(build, resume_index, "codex")
        assert [skill["id"] for skill in skills(owner_mcp)] == [ATTACHED[1]]

    # A saved agent keeps a skill whose folder is gone. The workspace still loads,
    # and list_skills names the missing skill.
    (config / "clanker" / "skills" / ATTACHED[1] / "SKILL.md").unlink()
    missing_index = len(launches(build))
    with start(work, display, "missing-skill", state_home, config_home=config):
        assert request(build, GET, owner).ok
        owner_mcp = Mcp(build, missing_index, "codex")
        error = owner_mcp.tool(LIST_SKILLS, {}, error=True)
        assert "api-design is missing" in error, error


if __name__ == "__main__":
    with chat_window() as args:
        test_skills(*args)
    print("PASS: native skill picker, short-window scrolling, attachment, search, draft removal, persistence and MCP")
