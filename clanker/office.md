# Office

Office is a pixel-art room that shows agents at work. Each employee in the room is one agent of the folder. A new
office is empty. Click a desk to hire the first agent.

The code is in `modules/office/`. It runs as a standalone program or as a
hot-reload module. Both use the same agents for the same folder, but only one of
them can have the folder open at a time.

## Standalone program

```fish
nix run .#office -- /path/to/project
```

The standalone program links against `office.so` and loads resources from
`../share/office` relative to the executable. Use `make install-office` to
install it under `PREFIX`. Use `nix build .#office` to build the Nix package
or `make office-appimage` to build `build/Office.AppImage`.
See [packaging](packaging.md) for the install layout and the Windows ZIP.

Without a folder, for example from an application launcher, the program first
shows the [building directory](#building-directory). It never opens an office on
its own. The last office is selected, so Enter opens it.

Escape does not close the program. Close its window.

## Hot reload

```fish
nix develop --command make run-office OFFICE_FOLDER=/path/to/project
```

This starts the loader with the Office and the status bar. Save a source file or
a PNG file to see the change in the open window. The default folder is this
repository. The module reads the folder from `CLANKER_OFFICE_FOLDER`. It shows
an error if the variable is not set.

`make office-register` prints the registration command for a loader that
already runs in the source checkout. On Linux, the development shell provides
GNU Make and `flock`. The loader reuses the same object files as `make office`
and shares the common objects with Clanker. When both modules reload, one waits
for the other to finish its build.

## Room

The room is 30 x 16 tiles of 32 x 32 pixels. It uses the largest whole-number
scale that fits the window and stays centered. In the loader, the room and its
windows stay above the status bar. There is no pan. A window
smaller than 960 x 512 shows the center of the room at 1x.

`office_map.c` is the source for the prop positions, the blocked tiles, and
the spots where agents stand or sit. It also converts screen points to tiles
and props.

A plate on the monitor of each taken desk shows the name of its agent. A name
longer than 16 characters is cut.

### Light and time

The light of the room follows the local time of the computer. It also follows a
change of the system time or the time zone. There is no setting for it.

| Look | Starts at | Lamps |
| --- | --- | --- |
| Morning | 06:00 | Off |
| Day | 09:00 | Off. The room has its plain colors. |
| Evening | 17:00 | On |
| Night | 21:00 | On |

Each look fades in over 1.5 hours. The sky in the windows and the lamps fade too.
The hands of the clock on the wall show the time.

`office_light.c` has the times, the colors, and the angles of the hands.
`office.c` draws the lights into one texture and multiplies the room by it. It
draws the texture again only when the light changes or an employee sits down or
stands up. Names, badges, popups, tooltips, and windows are drawn after the light,
so they keep their colors.

## Building directory

Click the door to go to another office. The building directory has the recent
offices on the left and the folders of the disk on the right. The path field has
the choice: a recent office, a folder that you go into, or a path that you type.

| Control | Action |
| --- | --- |
| Click a recent office | Select it |
| Click a folder, or Right | Go into the folder |
| **Up**, or Backspace | Go to the parent folder |
| Up, Down, mouse wheel | Move in the list |
| Tab | Change the list that has the keys. Its title is bright. |
| Enter, or **Enter Office** | Open the office in the path field |
| **Evict...** | Take the selected office out of the list, after a question |
| Escape, **X**, or a click outside | Stay in the open office. At the start of the program there is none, so these do nothing. |

When you enter another office, the Office saves the unsent text of the open one
and stops its agents. Then the room shows the new office with its agents. If the
new office cannot open, the old one stays open and the window shows the error. If
you enter the folder that is already open, only the window closes.

**Evict...** changes only the list. It does not delete the folder, the agents, or
their chats. Enter the folder again to get everything back.

The list is in `$XDG_STATE_HOME/clanker-office/recent.json`, newest first, with at
most 32 folders. The newest one has the highest floor number. The file must
contain one complete JSON object. If the file is invalid, the window shows an
error and the Office does not change the file.
`office_recent.c` reads and writes it, and `office_ui_folder.c` is the window. The
folder list hides names that start with a dot.

At the start of the program, the window has the theme and the sound setting of the
last office.

## Settings and themes

Click the clock on the wall to open the settings. On the **Office** tab,
click a color theme or use Up and Down. All windows and the desk plates change
at once. The chat bubble always has the colors of paper. Escape, **X**, or a
click outside closes the settings. Below **Audio Settings**, click **Sounds** to turn the
[sounds](#sounds) on or off. They are on at first.

The office saves the theme ID in the file `theme` of its state folder, and `on` or
`off` in the file `sounds`, so each folder can have its own settings. A bad
`sounds` file opens the settings with a message, and the sounds are on.

The tab also says when the Office has no
[browser review](browser-extension.md#clanker-and-the-office), for example because
Clanker has the connection.

- **Accounts** shows each provider's sign-in state. The usage windows show the
  percent used and the reset time when the CLI reports them. The vertical mark
  on a usage bar shows how much of the window is over. If the bar goes past the
  mark, the use is faster than an even pace. The checks start
  on the first visit to this tab each time you open the Clock. Click **Refresh**
  to check again.
- **Dictation** checks the recorder and microphone on the first visit to this
  tab each time you open the Clock. Enter an HTTP or HTTPS
  endpoint, an optional model, and the name of the API key environment
  variable if the service requires one. The default endpoint is
  `http://127.0.0.1:10301/inference`. **Save** applies the settings and checks
  the endpoint.
- **Models** shows the catalog for the selected harness. Enter an optional
  display name and the model ID, then click **Add model**. **Remove** takes an
  entry out of the list. Existing agents keep their configured model IDs.

Dictation and model settings apply to all Office rooms. Office saves
`voice.json` and `models.json` in `$XDG_STATE_HOME/clanker-office` (by default
`~/.local/state/clanker-office`). The Accounts tab uses the provider CLIs'
existing credentials and the Office Pi model list.

When Office first opens a room, it copies each missing settings file from
Clanker if it can read and validate that file. When that file is absent, Office saves its
built-in defaults. When that file is damaged or unreadable, Office shows a
warning and uses its defaults for the session. It retries the copy the next time
it loads that setting. After Office saves its own file, it reads only that file.
Clanker keeps its original files.

Each file in `assets/office/themes/` is a theme. The file name without `.json` is
its ID, and `name` is the text in the settings. `colors` needs all keys of
`OFFICE_THEME_COLORS` in `office_theme.h`, as `#rrggbb` or `#rrggbbaa`. To add a
theme, copy a file, change it, and restart the loader. There can be 16 themes. A
saved change to a file that is already in the list shows in the open window.

The default is `warm-amber`. A theme with a missing, unknown, or bad color is an
error in place of the room. If the saved theme does not exist, the settings open
with a message and the default colors.

`office_theme()` returns the selected colors. Use it for all windows of the
Office except the chat bubble. `office_ui_case` in `office_ui.c` draws the
computer around a screen, and `office_ui_scanlines` draws the lines over it.

## What the employees do

An agent never moves its employee. `office_sim.c` finds the place from the state
of the agent and from its tool calls. It works in the same way for all harnesses.

| Agent | Employee |
| --- | --- |
| Starts a turn | Stays where it is, looks at you, and shows `...` |
| Uses a tool such as `bash`, or the turn takes more than 6 seconds | Goes to its desk and works with the monitor on |
| Has an open question | Sits at its desk |
| Idle for less than a minute after work | Stays at its desk. A new turn starts the minute again. |
| Idle for longer | Stands in the lounge |
| Uses a to-do tool | Goes to the whiteboard |
| Sends a message | Goes to the other employee and talks |
| Uses a background job tool | Goes to the server rack |
| Presents a file | Goes to the printer |
| Called to the coffee table | Goes there at once. See [Coffee table](#coffee-table) |
| Away | Leaves the floor. The desk keeps its name and shows the reason and return time |

The four before the last are errands. An employee does its errands in order. Then it goes to
its desk if it has a turn or a question, and to the lounge if not. Many calls of
the same kind in a row are one errand. An employee keeps the current errand and
the three newest ones. If all spots of a place are taken, it waits at its desk or
in the lounge.

The lights of the server rack blink while a background job runs. An idle agent
that waits for its job shows an hourglass. Its employee does not wait at the
desk: from the lounge, it goes to the server rack every 15 to 20 seconds, looks at
the lights, and returns. The agent is not blocked. You can send it a prompt, and
the hourglass comes back after the turn if the job still runs. Work, a question,
the end of the job, and a call to the coffee table end the walk at once. `DESK_THINK_SECONDS` and
`DESK_IDLE_SECONDS` in `office_sim.c` set the two times.

The CLIs of all agents start when the Office opens, so each agent can take
messages and to-dos at once. An agent with auto-claim, or with an assigned
pending to-do, starts to work without a click. No agent is stopped: its CLI runs,
or it failed. After a failure, hover the employee or open its computer to read
the reason. A prompt or `/new` starts the CLI again. Clanker still starts an
agent only when you open it.

A `?` means that the agent asks you a question. A `!` means that its CLI failed.
Hover an employee to see lines to its boss (yellow) and to the agents that report
to it (purple).

The room has eight desks, so an office has at most eight agents. An agent keeps
its desk until it is deleted. `desk` in an `AGENT_CREATE` request selects a free
desk. Zero takes the first one. `avatar` selects one of the eight looks, also in
an `AGENT_EDIT` request. Without it, a new agent gets the look with its desk
number.

A reload keeps the agents, their turns, and their positions. Change
`OFFICE_LAYOUT_VERSION` in `office.c` when you change `Office_State` or
`Office_Sim`. The old module then refuses the reload and continues to run.
Restart the loader to use the new one.

### New and fired employees

When you hire an agent, its employee enters through the door with a box, walks to
its desk, and unpacks. Then it starts its normal behavior. A message or an errand
waits until the box is unpacked. Only new agents do this: after a restart, all
employees are in the lounge, and a reload keeps their positions.

When you fire an agent, it is deleted at once and its desk is free. Its employee
walks to the desk, packs its things in a box, and carries the box out through the
door. The agents below it are deleted too, so their employees leave in the same
way. An employee that still carries its box goes back to the door at once. You
cannot click an employee that leaves. It packs beside the chair, so a new agent
can use the desk at the same time. `Office_Leaver` in `office_sim.h` has the
steps.

## Tooltips

Hover a prop or an employee to see its live state. The tooltip stays inside the
window. `office_tooltip.c` writes the text.

| Hover | Tooltip |
| --- | --- |
| Whiteboard | Progress and the open to-dos of the folder |
| Desk | The agent, its state, its current to-do, its jobs, and its context use |
| Server rack | Background jobs of all agents, active ones first |
| Employee | Name, state, boss, harness, model, and thinking level |
| Printer, door | What a click opens |
| Clock | The time, and what a click opens |
| Coffee table | How many agents answered in the last meeting, and what a click opens |
| Other prop | Name |

## Chat bubble

Click an employee to talk to its agent. The bubble opens above the employee, or
below it if there is more space, and moves with it. It shows what you and
the agent said, and the messages between it and other agents: `SENT` is from
this agent and `MEMO` is to it. It does not show tool calls or files.

- Press Enter or click **Send** to send. Shift+Enter starts a new line. You can
  also send during a turn.
- Click **Mic** or press Ctrl+R to dictate, and again to stop. See
  [Dictation](#dictation).
- `/new` and `/clear` start a new conversation. `/compact` compacts it. The
  bubble refuses `/btw`, because it cannot show the answer.
- Use the mouse wheel, Page Up, or Page Down to scroll, or drag the scrollbar.
  You can drag each scrollbar of the Office, or click its track to jump there.
- During a turn, **Send** is a red **Stop** while the text field is empty. Click it
  to end the turn. Type a prompt to get **Send** back, and to steer the turn. If you
  stop the turn before the agent takes a prompt, the prompt goes back to the text field.
- Press Escape, click outside, or click the employee again to close the bubble.

A question from the agent replaces the text field. Click the options, or use
Up, Down, and Space. Enter goes to the next question and submits the last one.
Tab and Shift+Tab change the question. You can submit when the turn has ended
and all questions have an answer.
While the turn still runs, **Dismiss** is **Stop**.

The bubble saves unsent text when it closes and before a reload. After a reload,
the same bubble is open. Answers that you did not submit are lost.

`office_ui_paper.c` draws the frame and the tail from square blocks, so they
stay sharp at each scale. The popups use it too. `office_ui_bubble.c` is the bubble. `office_ui_chat.c` is the conversation: the messages,
the tool calls, the questions, and the text field. The computer uses it too, with
other colors. `office_ui.c` has the font, the panels, and the buttons for all
windows of the Office.

### Popups

An employee that speaks shows the start of the text in a popup above its head,
in one or two lines.

| Popup | When |
| --- | --- |
| `-> Emma: Please verify...` | The agent sends a message to another agent |
| The last text of the turn | A turn of a boss ends, or a turn of another agent that you prompted, steered, or answered |

Other turns of an agent with a boss are quiet, because the agents give each
other much work. A turn that you stop is quiet too.

A popup fades after 7 seconds. A new one of the same agent replaces it. It stays
while the mouse is on it, also when the employee walks away. Click it to open the
chat bubble. An agent has no popup while its bubble or its computer is open.
Popups are behind all windows.

`office_sim.c` has the text and the time. `office_ui_toast.c` draws the popups.

### Dictation

The button shows `Rec` during a recording, and `...` while it waits for the last
text. The text goes to the end of the prompt, or of the answer where the
recording started. You cannot send before the last text is there. Press Enter
during a recording of a prompt to stop it, and to send the prompt after the last
text. If there is an error or no text, the prompt stays in the field. In an
answer, Enter goes to the next question. The recording stops without the last text when the window closes,
at a reload, and when a question opens or ends.

Set the speech-to-text service on the **Dictation** tab. The Office reads these
settings at the start of each recording. All Office windows use
`office_ui_voice.c` and share one recording at a time. See
[Settings and themes](#settings-and-themes).

## Computer

Click a desk to open its computer, or press its number, `1` to `8`, also on the
keypad. The number keys work only when no window or bubble is open, and not with
Ctrl, Alt, or Super. Escape, **X**, or a click outside closes the computer. If a
menu is open, Escape or the click closes only the menu. The computer and the
chat bubble are never open at the same time.

**Hire.** A free desk opens the hire form. Set the name, who the agent reports to, its look, harness,
model, thinking level, instructions, skills, the token count for auto-compact,
and auto-claim of to-dos. The model list comes from the **Models** tab of the
clock settings. A preset replaces the instructions.
See [Skills and prompts](#skills-and-prompts).

**Activity.** The desk of an agent opens this page. It is the full conversation,
as in Clanker, with the context use above it.

- Each tool call is one card with an icon, the kind of work, its target, and
  `RUN`, `OK`, `ERR`, or `OFF` (stopped). Click it to open a terminal with the
  result, and click the terminal to copy the text. A changed file is a diff, and
  a to-do is a ticket. Four or more calls in a row are one card that you can open.
- A message between agents is a memo. It is always open. `SENT` is from this
  agent and `MEMO` is to it.
- Each message and memo shows its time, and also the date if it is from another
  day. The time is when the message started or arrived. Messages of an older
  version have no time. The agents do not get the times.
- **Copy** on a message or a memo copies its text without the time, and shows
  `Copied!`.
- `DIRECTORY` is the list of agents: the face, the state, the desk, the manager,
  the harness, and the model of each one. `YOU` is the agent that asked.
- `SERVER RACK` shows background jobs with `RUN` or the exit code. A list of jobs
  has only the name of the program. The card that starts a job has the full
  command.
- `PRINTER` shows printed files. It is open from the start, and **Open** opens a
  file in its default application. The call that printed the files has no card
  of its own, unless it failed.
- Reads of the skills and the note that the instructions were applied are
  hidden. A failed read is visible.
- `/btw` answers are cards too.
- The text field, **Mic**, the commands, and questions work as in the
  [chat bubble](#chat-bubble), also **Stop**. `/btw` works only here.
- Background jobs are not here. They belong to the server rack.

**Settings.** This page changes the agent and keeps its chat. The name, the
look, and the harness are locked. They have a padlock, and only the hire form
can set them. "Reports to" does not list the agents below this agent, so a loop
is not possible. **Fire...** asks first, then deletes the agent, all agents
below it, and their chats. Their desks are free again. The buttons that delete
are away from the others.

A module reload closes the computer. The unsent text of the chat is saved.
Settings that you did not save are lost.

`office_ui_chat.c` draws the cards and memos. `office_tool.c` chooses the icon,
the words, and the text of a tool call in the same way for all harnesses. The
icons are in `tool_icons.png`, in the order of `Office_Icon`.
`office_ui_monitor.c` is the computer. `modules/agent/agent_options.c` has the
harnesses and thinking levels, which the chat window also uses.

## Whiteboard, printer, and server rack

Click one of these props to open its window. Escape, **X**, or a click outside
closes it. Up and Down select a row when no text field has the focus. A module
reload closes the window.

**Whiteboard.** The to-dos of the folder. Agents see each change in their to-do
tools at once.

- **New to-do** and **Add subtask** open an empty form. Enter in the title, or
  **Add**, adds the to-do. A pending to-do of an idle agent starts at once.
- A completed or cancelled to-do, and each to-do below it, takes no new
  subtasks. The window shows the error and keeps your text.
- Click a row to change its title, status, agent, or description. **Save** sends
  only the fields that you changed, so it keeps the changes of the agents.
- Click the box of a row to complete the to-do, or to open it again.
- **Hide completed** removes completed to-dos, and each to-do below them, from the
  list. **Show completed** brings them back. The to-dos do not change, and the
  count in the header still includes them. A module reload turns the filter off.
- **Delete...** asks first. It also deletes the subtasks.
- Unsaved text stays when the window closes. A module reload loses it.

| Box | Status |
| --- | --- |
| `[ ]` | Pending |
| `[~]` | In progress |
| `[x]` | Completed |
| `[!]` | Blocked |
| `[-]` | Cancelled |

**Printer.** The files that the agents presented with `attach_files` or
`preview_file`, newest first. The list comes from the conversations,
so `/new`, `/clear`, and firing an agent remove its files from the list. The
files stay on the disk. An icon before each name shows the type of the file: web
page, image, video, sound, text, PDF, data, code, archive, or other. The row
shows when the agent last presented the file: the time for today, or else the
date. The panel on the right shows the type and the full date and time.

The window shows images and the first 64 KB of text.
Scroll the text with the mouse wheel, or drag its scrollbar.
**Open** uses the default application, also for videos. **Detach** removes a
file from the list of its agent, also after a restart. It does not delete the
file or change the chat. If the agent presents the file again, it is back in the
list.

A file also leaves the list 24 hours after its agent last presented it. A file in
the temporary folder (`/tmp` or `$TMPDIR`) leaves the list as soon as it is gone
from the disk. A project file that is gone stays for the 24 hours, because a build
can make it again.

**Server rack.** The background jobs of all agents with their live output.
Active jobs are first. In both groups, the job that started last is at the top.
The time of a job looks like `12.3s`, `5m 00s`, or `1h 05m`. A job that did not
start shows no time. The row also shows when the job started: the time for
today, or else the date. The panel on the right shows the full date and time of
the start and the end. **Stop** ends a job. **Delete** removes a finished job
from the list of its agent. A finished job leaves the list one hour after its
agent received the result.

The buttons that remove or stop something are red, at the right end of each row,
and solid red under the mouse. A click in the gap next to them does nothing.
**Open** and the output are in the panel on the right.

`office_ui_props.c` opens and closes the windows. `office_ui_todos.c`,
`office_ui_files.c`, and `office_ui_jobs.c` have their content, and
`office_ui_window.c` has their controls.

## Coffee table

Click the coffee table in the lounge to meet the team. The window opens and
closes like the one of the printer, and has the same size in each tab.

| Tab | What it does |
| --- | --- |
| **Team** | Shows the boss, the desk, and the state of each employee. **Call Break** calls the idle ones to the table, also from their desks. It sends no messages and closes the window |
| **Team Retro** | **Start Retro** asks everybody what went well, what was the blocker, what fixed it, and what belongs in `AGENTS.md` or the docs |
| **All-Hands** | Sends your message to everybody. The answers come below it |

Away employees stay on the Team tab with their reason and return time, or
**Manual Return** if the reset time is unknown. A break, retro, or all-hands
skips them. If an employee goes away during a meeting, its pending reply ends
so the team can continue. Team shows the temporary lead and the current
reporting lines.

When reporting switches, the Office asks the available employees for a short
status update in All-Hands. Failures close together share one check-in. The
temporary leads get the grouped replies. On a lead's return, the former
temporary lead gets one request for a short handover. The Office passes that
reply to the returning lead. Automatic prompts wait for the employee to finish
its startup, current turn, or question. A check-in moves on after 15 minutes
without a reply. If an employee is fired or goes Away while a response is
pending, the Office moves on without their reply.

A retro has three steps:

1. Everybody answers. Nobody edits files.
2. After the last answer, one agent gets all of them and combines them into a
   list of takeaways. This is a boss that others report to, or else an agent
   without a boss. The box below the list has the Markdown files that it names.
3. You reply to the list, for example "Apply 1 and 3". The reply goes only to that
   agent, so two agents do not write the same lines.

`RETRO_QUESTION` and `RETRO_COMBINE` in `office_ui_coffee.c` have the text.

Enter sends a message, and Shift+Enter starts a new line. **Mic** or Ctrl+R writes
what you say into the field, as in the chat bubble. Enter during a recording stops
it, and sends after the last text. Another tab or a closed window
stops the recording.

A retro and an all-hands start a turn in each agent, so they use tokens. An agent
that works gets the message like one from its chat: it takes it in its turn, or
stops the turn first (Claude and Antigravity). An agent with an open question
does not get the message, and the window says so. Only the takeaways wait until
the question has an answer.

The window reads the answers also while it is closed. An answer is complete when
the turn ends, so later messages are not in it. If the agent gets a newer message
from the table first, the older answer stays as it is. The next retro replaces the
last one. A module reload and another office remove both feeds. The conversations
of the agents keep everything.

In a meeting, an employee stays at the table while it answers and 10 seconds
more. After 2 minutes, it continues at its desk. A break is 30 seconds, and work
ends it. The times are in `office_sim.c`, and `coffee_spots` in `office_map.c` has
one spot for each desk.

## Skills and prompts

The Office does not use the skills and prompts of Clanker. It has its own:

- Skills in `assets/office/skills/<id>/SKILL.md`: `attachments` (printer),
  `background-jobs` (server rack), `questions`, and `todos` (whiteboard).
- Prompts in `assets/office/prompts/*.md`: Team Lead, Engineer, and Reviewer.

To replace a file or add a skill for your user, use the same path below
`$XDG_CONFIG_HOME/clanker-office` (normally `~/.config/clanker-office`), without
the `assets/office/` prefix. Your own prompts are in `prompts/custom/*.md` there.
The rules for the files are the same as in [Clanker](chat.md). The computer reads
the files each time it opens, and `list_skills` each time it runs.

## Art

`modules/office/gen_assets.py` draws the PNG files in `assets/office/`. It needs
only the Python standard library. Edit the script, not the PNG files.

```fish
make office-assets
python3 modules/office/gen_assets.py --check
```

The loader watches the PNG files, so new art appears in the open window.
Restart the loader after you add a file, because the watch list is fixed at
registration. Image sizes and frame order must match `office_map.h` and the
sheet table in `office.c`. A missing image or a wrong size is an error.

Each employee sheet has four frames per row. The rows are walk, idle, and talk
(down, left, right, up for each), then type.

## Sounds

`modules/office/gen_sfx.py` writes the sounds in `assets/office/sfx/`. The file
name is the cue, for example `ui_click.wav`. All files are mono, 16-bit, and
44100 Hz. The script needs only the Python standard library. Edit the script, not
the WAV files.

```fish
make office-assets
python3 modules/office/gen_sfx.py --check
```

`office_sfx.c` plays them. `office_sfx_play(OFFICE_SFX_ui_click)` starts one.
`OFFICE_SFX_CUES` in `office_sfx.h` is the list of the cues, each with its cooldown
of 80 to 150 ms. In that time the same sound does not start again. Each playback
has a random pitch, up to 4% lower or higher.

`office_cues.c` selects the sound. It compares each frame with the frame before, so
an event makes one sound. After a start, a reload, or a change of the office, the
first frame makes no sound.

| Cue | When |
|---|---|
| `ui_hover`, `ui_click` | The mouse moves to a control of a window, or clicks it. |
| `ui_open`, `ui_close` | A computer, a chat bubble, or another window opens or closes. |
| `ui_send` | A prompt, an answer, or a meeting message goes to an agent. |
| `ui_error` | A window shows a new error. |
| `alert_question` | An agent asks the user a question. |
| `alert_error` | An agent stops because of an error. |
| `alert_hourglass` | An idle agent starts to wait for its background job. |
| `alert_job_done` | A background job ends. |
| `speech_pop` | A popup appears above an employee. |
| `door_open` | The building directory opens, or a fired employee walks out. |
| `desk_type` | Somebody types. At most one time in 20 seconds. |
| `whiteboard_write`, `printer_print`, `server_beep` | An employee arrives there because its agent used a tool. A look at a running job is silent. |
| `water_glug` | The user clicks the water dispenser. |
| `coffee_gather` | The user calls a meeting or a coffee break. |
| `clock_tick` | The settings open, and each 5 minutes. |
| `agent_hire`, `agent_unpack`, `agent_fire` | A new employee comes in, unpacks its box, or is fired. |

The windows start at most one sound in a frame: an error is first, then send, open,
close, click, and hover. A new control calls `office_cues_point` while the mouse is
on it.

If a file is missing or bad, or there is no audio device, the log has an error and
the Office continues without that sound. If the sounds are off, the audio device is
closed. The tests do not use the speakers.

To listen to five proposals for each cue, open `clanker/office-sfx-audition.html`
in a browser. The page and the script have the same synth. The page plays at 70%
volume by default, which is about half of the level in the files. The Office has the
same volume.

## Agents

The agent manager in `modules/agent/` has the functions that connect agents to
the room.

### Open an Office

Call `agent_office_open(resources, folder)` instead of `agent_namespaces_open`.
The other `agent_namespaces_*` functions work in the same way. An Office has
one folder. It has no Clanker agent and no folder list.
[Browser review](browser-extension.md) sends comments from a web page to an employee.
Commands that add, close, move, or fold a folder return an error.

State is in `$XDG_STATE_HOME/clanker-office/<key>/`. The key is the SHA-256 of
the folder path. Clanker uses `$XDG_STATE_HOME/clanker/`, so both can have the
same folder open. They do not share agents, chats, or to-dos. Only one Office
can have a folder open at a time.

### Who can talk to whom

An agent without a parent is a boss. `send_message` works only between:

- an agent and its parent
- an agent and its children
- agents with the same parent

Two bosses do not have the same parent, so they cannot message each other. The
MCP instructions tell the agents about this rule. `list_agents` shows all
agents.

To change who an agent reports to, set `set_parent` and `parent_id` in an
`AGENT_CREATE` or `AGENT_EDIT` request. A zero `parent_id` makes the agent a
boss. This does not restart the CLI, and it also works during a turn. The
manager rejects an unknown parent and a change that makes a cycle. Clanker
rejects `set_parent`.

### Away and Return

A missing or non-starting harness, a CLI exit, or confirmed sign-out marks an
employee Away. For a provider failure, the Office checks account status in the
background. It marks the employee Away for a usage limit only if an exhausted
quota window applies to its model. When multiple applicable windows are
exhausted, the Office uses the latest reset. Codex and Claude report account
windows. Antigravity's Gemini quota applies to Gemini models, and an empty
Antigravity turn can trigger a quota check. Without quota confirmation, a
normal empty answer does not count as a failure. Pi gives no quota data.
Copilot's premium quota does not identify which models it covers.

Two consecutive unclassified turn failures also mark the employee Away. A
successful turn clears the count. Cancelling a turn or using Stop does not
count. The Office saves availability with the employee and shows a notice when
it changes. `list_agents` includes the Away reason and the reset time if known.

An away employee keeps its desk, chat history, draft, and assignments. The
Office stops new work for it. Running jobs can finish and save their output.
New messages to that employee are refused with the reason and expected return
time, if known. Queued messages fail and the sender gets a delivery notice. Your own
queued prompt goes back to the draft and is not sent on Return.

If a lead goes away, the available direct report with the lowest desk number
becomes the temporary lead. If none are available, the Office checks reports
one level lower. If nobody qualifies, the Office keeps the normal reporting
lines and says so. It saves the substitute and keeps it until the original lead
returns or the substitute goes Away, leaves the team, or is fired. A temporary lead reports to the absent lead's supervisor, if there is one.
Messaging and `ask_user` follow the effective reporting lines during the change. The saved reporting lines are restored when the lead returns.

The Office attempts Return at a known reset time. You can also click **Return**
on the Team tab or the employee's computer at any time. The employee starts
again with its saved history and draft. If its next turn fails, it goes Away
again.

### No subagents

Only the user hires and fires, so all agents are in the room. An Office does not
have the `create_agent` and `delete_agent` MCP tools. The MCP instructions tell
the agents not to start subagents of their own harness. Claude Code and AGY also
block them. Codex and Copilot do not, so for them it is only an instruction.

### Activity events

`agent_namespaces_events` returns what the agents did since the last call,
oldest first. Call it in each frame, after `agent_namespaces_tick`.

| Event | Cause |
| --- | --- |
| `AGENT_EVENT_TODO` | Any to-do tool, also one that only reads |
| `AGENT_EVENT_PEER_MSG` | `send_message`. `target` is the recipient, and `text` is the start of the message. |
| `AGENT_EVENT_BACKGROUND` | Any background job tool |
| `AGENT_EVENT_ATTACH_PREVIEW` | `attach_files` or `preview_file` |
| `AGENT_EVENT_ASK_USER` | `ask_user` |
| `AGENT_EVENT_WORK_TOOL` | The start of a tool of the harness, such as `bash` |
| `AGENT_EVENT_REPLY` | A turn is complete. `text` is the start of its last text, and `direct` tells if the user took part in the turn. A stopped turn makes no event. |

A rejected Clanker tool call makes no event. The manager keeps 256 events. If
nobody reads them in time, it drops the oldest ones and reports how many. Use
the agent summaries for the current state: events are not saved, and they show
only what happened.

## Test

```fish
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_room.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_sim.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_ui.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_toast.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_monitor.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_theme.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_light.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_sfx.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_tools.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_results.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_props.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_coffee.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_directory.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office_app.py
```

| Test | Checks |
| --- | --- |
| `test_office_room` | The room |
| `test_office` | The agent functions |
| `test_office_sim` | What the employees do |
| `test_office_ui` | The tooltips and the chat bubble, with a fake recorder |
| `test_office_toast` | The popups |
| `test_office_monitor` | The computer |
| `test_office_theme` | The themes, the settings, and the names on the desks |
| `test_office_light` | The light and the clock at fixed times, a time zone change, a reload, and another folder |
| `test_office_settings` | The clock tabs, account probes, dictation and model settings, and process cleanup |
| `test_office_sfx` | The sound player, without a window |
| `test_office_tools` | The tool cards, the to-do tickets, and the memos in every theme |
| `test_office_results` | The cards of agents, files, and jobs, the hidden calls, and **Copy** |
| `test_office_props` | The whiteboard, the printer, and the server rack |
| `test_office_coffee` | The team, the retro, the all-hands, and the dictation at the coffee table |
| `test_office_directory` | The building directory |
| `test_office_app` | The installed standalone program, its start window, and the status bar of `make run-office` |

The tests of the employees, the bubble, the popups, the computer, the cards, and
the coffee table use fake CLIs of all five harnesses.

The tests of the window stop the time at 12:00. To set another time, write `HH:MM`
to `build/office-time` in the folder of the test.

To save screenshots, set `OFFICE_SCREENSHOT_DIR` for the room test or
`OFFICE_SIM_SCREENSHOT_DIR` for the other window tests. This needs ImageMagick.
