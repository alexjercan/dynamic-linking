"""The tool calls and the messages between agents on the computer of an Office desk, in every theme."""

from test_chat import GET, PROMPT, request, until
from test_office_monitor import chat, close, desk_point, idle, monitor, open_desk, press_row
from test_office_sim import HARNESSES, hire, office_window
from test_office_theme import CLOCK, DEFAULT, GREEN, RETRO, center, click_at, settings
from test_office_ui import SPOKEN, move, open_bubble, shown, tap

USE_TOOLS = b"Use every tool"
# The name of the call in the transcript, and what its card shows.
PI_CARDS = {
    "read": ("READ", "office_theme.c"),
    "edit": ("EDIT", "office.c"),
    "todo_create": ("WHITEBOARD", "Create to-do: Draw the tool icons"),
    "todo_list": ("WHITEBOARD", "List project to-dos"),
    "background_start": ("SERVER RACK", "Start a job"),
    "github/search_issues": ("MCP", "github/search_issues"),
}
AGY_CARDS = {
    "run_command": ("EXEC", "ls -l"),
    "write_file": ("WRITE", "new.py"),
    "todo_list": ("WHITEBOARD", "List project to-dos"),
    "Read files": ("READ", "notes.txt"),
}
COPILOT_CARDS = {
    "Show the files": ("EXEC", "ls -l"),
    "todo_list": ("WHITEBOARD", "List project to-dos"),
}


def scroll(office, up):
    """Move by one page. Returns false at the end."""
    before = monitor(office)["chat"]
    if before["scroll"] == (before["scroll_limit"] if up else 0):
        return False
    tap(office, "Page_Up" if up else "Page_Down")
    chat(office, "scrolled conversation", lambda state: state["scroll"] != before["scroll"])
    return True


def reveal(office, title):
    """Scroll up from the newest message until a card is in view."""
    while scroll(office, False):
        pass
    while not any(row["title"] == title for row in monitor(office)["chat"]["rows"]):
        assert scroll(office, True), title


def all_cards(office):
    """What all cards show, from the newest to the oldest."""
    while scroll(office, False):
        pass
    found = {}
    while True:
        found |= {row["title"]: (row["label"], row["target"]) for row in monitor(office)["chat"]["rows"]}
        if not scroll(office, True):
            return found


def select_theme(office, theme):
    click_at(office, CLOCK)
    state = settings(office, "open settings", open=True)
    if state["theme"] != theme:
        click_at(office, center(state["themes"][theme]))
    settings(office, theme, theme=theme)
    office.xdo("key", "Escape")
    settings(office, "closed settings", open=False)


def test_cards(office):
    # Agents can send messages only to their boss and to their own team.
    boss = hire(office.build, b"Mark", HARNESSES["pi"])
    ids = {"pi": boss} | {name: hire(office.build, display, HARNESSES[name], boss) for name, display in (("agy", b"Emma"), ("copilot", b"Zoe"))}
    for name in ids:
        assert request(office.build, PROMPT, ids[name], prompt=USE_TOOLS).ok
        idle(office, ids[name])
    # The message of AGY starts a turn of the agent that gets it.
    until(lambda: b"To-do #1 is **done**." in request(office.build, GET, ids["pi"]).transcript, "message")
    idle(office, ids["pi"])

    for desk, wanted in ((1, PI_CARDS), (2, AGY_CARDS), (3, COPILOT_CARDS)):
        open_desk(office, desk_point(desk), desk)
        state = chat(office, "conversation", lambda state: state["tools"] >= len(wanted))
        if desk == 1:  # A memo is not a call, so it ends a run of calls.
            reveal(office, "Group")
            press_row(office, "Group")
        found = all_cards(office)
        assert wanted.items() <= found.items(), found
        # A message between agents is always open, so it is not a card that opens.
        assert state["memos"] == (0 if desk == 3 else 1), state
        assert not {"call_mcp_tool", "send_message"} & found.keys(), found
        while scroll(office, False):
            pass
        office.screenshot(f"tools-desk-{desk}.png")
        close(office)

    # The bubble of both agents shows the message, without the calls.
    for name in ("pi", "agy"):
        open_bubble(office, ids[name])
        spoken = len(SPOKEN.findall(request(office.build, GET, ids[name]).transcript))
        shown(office, "memo in the bubble", memos=1, tools=0, messages=spoken, notice=None)
        office.screenshot(f"bubble-memo-{name}.png")
        tap(office, "Page_Up")
        office.screenshot(f"bubble-memo-{name}-up.png")
        tap(office, "Escape")
        shown(office, "closed bubble", bubble=0)

    for theme in (GREEN, RETRO, DEFAULT):
        select_theme(office, theme)
        open_desk(office, desk_point(1), 1)
        chat(office, "memo", lambda state: state["memos"] == 1 and state["scroll"] == 0)
        move(office, (476, 300))
        for _ in range(2):
            office.xdo("click", "4", "sleep", "0.1")
        chat(office, "scrolled memo", lambda state: state["scroll"])
        office.screenshot(f"tools-{theme}-memo.png")
        reveal(office, "Group")
        press_row(office, "Group")
        for title in ("edit", "bash", "todo_create", "todo_list", "background_start"):
            reveal(office, title)
            press_row(office, title, 0)
            office.screenshot(f"tools-{theme}-{title}.png")
            press_row(office, title, 0)
        close(office)


def main():
    with office_window() as open_office, open_office() as office:
        test_cards(office)
    print("PASS: Office tool cards, to-do tickets, and memos with Pi, AGY, and Copilot in every theme")


if __name__ == "__main__":
    main()
