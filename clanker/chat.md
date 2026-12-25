# Chat with Clanker

Run the [standalone Clanker app](packaging.md) with `nix run .#clanker`.
For hot reload during development, launch the loader with the status bar and
Agents from the repository root:

```fish
nix develop --command make run-clanker
```

`make run-clanker` sends both registration commands and closes the loader's command
input. For an interactive command terminal, use `nix develop --command
fish`, run `make` and `./build/linker`, then type the registration commands.
The loader itself starts empty. Run `make chat-register` in the development
shell to print the Agents registration command, then paste it into the loader.
Run the loader in the source checkout. Its registration command uses GNU Make
and `flock`, both available in the Linux development shell. Each save rebuilds
the affected objects and links a fresh module. A compiler error leaves the
last working module active.
After restoring a source or header with its original timestamp, run `touch`
on the file so Make rebuilds the affected objects. Pass custom compiler flags
to `make run-clanker` or set `MAKEFLAGS` before starting an interactive loader.

The Agents module owns the registry inside Clanker and launches each provider
CLI as a child process. The development shell provides the CLIs from
`llm-agents.nix`. Sign in to the CLIs you want to use. See the
[agent settings and tools notes](agent-settings.md) for details. Clanker agents
can also use [Clanker MCP](agent-mcp.md) to work with each other.

## Initial instructions

Enter optional multiline **Initial instructions** when creating or editing
an agent. Choose **Planner**, **Worker**, **Reviewer**, or a saved template
from the toolbar to copy its text into the editor. Choose **Custom** to keep
your draft and show the template name field and **Save** button. Save under
the same name to update a saved template for future use. Saved templates
are shared across projects. The **Orchestrator** template is offered only for
the [Clanker agent](#clanker-agent). Existing templates stored with a project
remain in its picker. Agent instructions are separate copies in private
workspace state.

Clanker sends the instructions with the first real request in a provider
conversation. A changed save or confirmed context compaction schedules a
resend with the next request. The transcript marks **Initial instructions
applied** and keeps the original request. A failed submission leaves the
instructions pending. Clear the field and save to stop sending them.

## Agent skills

Use **Add skill** in Create Agent or Edit Agent. Search by name or
description and click a result to attach it. The picker stays open so you
can add more skills. Close it with **Done** or **X**. Click an attached row
to remove that skill. **Create Agent** or **Save Changes** saves the
selection for that agent.

Skills and instruction templates are independent. Agents can read their
attached playbooks with the Clanker MCP tool `list_skills`.

The picker lists every `<id>/SKILL.md` it finds in the shipped skills
folder and in the user skills folder (see below), sorted by ID, up to 32
skills. A skill ID is its folder name: lowercase letters, digits and
single hyphens. The frontmatter `name` must match it. To add a skill, add
a folder with a `SKILL.md`. To remove one, delete its folder.

An agent keeps the IDs of its attached skills. If a skill folder is gone,
the editor shows that skill in red, and `list_skills` returns an error
that names the missing skill. Remove it in Edit Agent.

### Edit the shipped files

The app ships skills in `share/clanker/assets/skills/<id>/SKILL.md` and the
Planner, Worker, Reviewer, and Orchestrator (`clanker.md`) templates in `share/clanker/assets/prompts/*.md`.
The repository keeps them in `assets/skills/` and `assets/prompts/`.
To customize a file per user, copy it without the `assets/` prefix under
`$XDG_CONFIG_HOME/clanker` (normally `~/.config/clanker` on Linux or
`%LOCALAPPDATA%\clanker` on Windows). Keep the skill folder name and the
frontmatter `name` unchanged. Use a single-line `description` and write
the playbook below the frontmatter. Prompt files contain the instructions
as plain Markdown. **Save** writes custom templates under
`clanker/prompts/custom/<template name>.md` in the same user configuration
directory. You can edit those files or add your own `.md` files there.
A prompt or skill file can have at most 32 KiB.
[GLib configuration directory](https://docs.gtk.org/glib/func.get_user_config_dir.html)

Open the **Template** dropdown or the skill picker again to see file
changes, including new or deleted skill folders. The MCP tool reads the current skill files each time it runs.
Agents keep their own copies of any prompt they have already saved.

## File attachments and previews

To comment on an HTML file or any other page in Chromium or Firefox, use the
[Clanker Review extension](browser-extension.md).

Agents can use `attach_files` to show compact file chips or `preview_file` to
show one file inline. Hover over a chip to see its full path. Click it to open
or close the preview. Only one chip in each set can be open at a time.

Use the preview header to copy the absolute path, open the file in its default
app, or enlarge the preview. You can also click an image to enlarge it. Press
Escape to close the enlarged preview. Use the mouse wheel over long text to
scroll within the preview, or drag its scrollbar. A click on the scrollbar
track moves the text there.

Choose **Play video** to watch a local MP4, WebM, MOV, or other supported
video in the enlarged preview. Use the progress bar to seek, Space to pause
or resume, and **Mute** to silence audio. Closing the preview stops playback.

Clanker keeps file references in chat history, not copies of the files. A
preview shows the current file at that path. If the file is gone or no longer
readable, the path remains available to copy. Supported previews include PNG,
JPEG, WebP, GIF (first frame), UTF-8 text and logs, common source files with
basic highlighting, and Markdown. Markdown previews display leading YAML
frontmatter below the rendered body. Open the file to see its original
source. Other file types show metadata and file actions. Text previews show
at most 64 KiB. Images up to 16 MiB and 12 Mi pixels
can be previewed, subject to a maximum dimension of 8192 pixels.

## Clanker agent

The **Clanker** row stays directly below the **Projects** title, above the project
list, and does not scroll. It is one agent for all projects. You cannot drag, rename, or delete it.

A red status dot means that it is not set up. Click the row to set it up. Choose a harness, model, and
thinking level as for other agents. **Initial instructions** start with the
**Orchestrator** template. You can edit them or choose another template. Click
**Start Clanker** to save. After that, click the row to open its chat, or its
`...` to edit it. To start over, send `/new` or `/clear`, or change the harness.

Clanker can open and close projects, manage the agents in them, send them work,
and answer their questions. It can also ask an agent for its status without a
trace in the agent's chat, also while the agent works. See
[Clanker agent tools](agent-mcp.md#clanker-agent-tools).

While its CLI runs, Clanker gets a **Project update** when an agent in any open
project ends its work, asks a question, or fails. It decides if the update is
related to its work and stays quiet if it is not. Each update starts a Clanker
turn, which uses its model and account. Agents that you stop, and agents that
wait for a background job, cause no update. See
[Project updates](agent-mcp.md#project-updates).

Clanker runs in an empty directory, not in a project. It has no to-do list or
background jobs panel. If another Clanker instance uses it, the row is dimmed
and shows **Unavailable**.

## Folders and agents

Clanker adds the launch directory to the Agents sidebar the first time you
launch from it. Click **+ Add Folder**, browse to a directory, and click
**Add Folder** in the picker. Aliases and symlinks to the same folder do not
add another entry. Click a folder header to expand or collapse it. Hover over
the header for its full path. Agents run in their folder, not in the Clanker
launch directory.

Use the three dots on a folder header to open it in your file manager, copy its
absolute path, stop its agents, or close the folder. **Close Folder** hides
the entire tree. If any agents in that folder are running, Clanker asks before
stopping them. If
the folder contains the selected agent, closing it clears the chat selection.
Closed folders stay hidden after restart. Add the same folder again to restore
its agents, hierarchy, and conversations. Closing a folder does not delete its
files or its agent state.

1. Open the Agents menu on the right and click **+** on the folder header.
2. Enter a name, then select Codex, Pi, Claude Code, or AGY under **Harness**.
3. Select a model from that harness's list and choose a thinking level.
4. Keep the default **Auto-compact at** threshold of `250K`, or change it.
5. Click **Create Agent**.

The folder's **+** button creates a root agent. Workers created by an agent
appear under that agent in the same folder. Click an agent's name to select
its conversation. Only the chevron expands or collapses its workers, without
changing the selected conversation. Folding a row or folder does not
stop any agent or reset its children's expansion states. Expansion states
are saved with the workspace.

To reorder the sidebar, hold a folder header or an agent row and drag it.
A drag starts after the pointer moves 6 px. A shorter press is a normal click,
which acts on release. An accent line shows where the row will land. Agents
move only among siblings: rows in the same folder with the same parent. A
parent takes its workers with it. Drag near the top or bottom of the list to
scroll it. Press Esc, or release outside a valid position, to cancel. Clanker
saves the folder order in the shared folder catalog and the agent order in
`agents.json`, so both stay after restart.

Click the three dots on a card to open **Edit Agent**. Name and
**Auto-compact at** changes keep the current process. Model and thinking
changes restart the CLI and reopen its saved conversation with the new
settings, so the conversation stays complete. Changing the harness clears the
conversation and starts a fresh provider session, because each harness stores
conversations in its own format. **Edit Agent** shows a warning before you
save. The chat is empty after the save. Wait until the current turn finishes
before changing session settings. A stopped agent stays stopped.

To remove an agent and its chat history, click the three dots on its card,
click **Delete**, then confirm with **Delete Agent**. Stop the agent's current
turn or wait for it to finish before deleting it. If the agent has workers,
this also stops and deletes every descendant, including workers that are
still running or hidden in a collapsed subtree.

To free the memory of an agent that you do not need now, click the three dots
on its card, then click **Stop**. This ends the CLI process and interrupts the
current turn. The chat, session, settings, to-dos, and background jobs stay.
**Stop All** in **Edit Project** does this for each agent of the project, and
the project stays open. Click a stopped agent to read its chat. A prompt or a
message from another agent starts it again in the same session. A stop is not
saved: after a restart of Clanker, a click on the agent starts it.

The module passes the selected model and thinking settings to the CLI without
substituting other values. It starts Claude Code with
`--dangerously-skip-permissions`, which bypasses Claude Code permission checks.
Claude Code can run commands and modify files without asking. Use it only in
an environment where you trust the agent to act without approval. Clanker
sets `danger-full-access` when it starts the Codex app server and when it
opens or resumes a Codex thread. It sets the thread approval policy to
`never`. Codex can run commands and modify files with your OS permissions.

Clanker starts AGY with `--sandbox=false` and
`--dangerously-skip-permissions`. AGY can run commands and modify files
with the permissions of your OS user.

Clanker starts GitHub Copilot CLI in ACP mode with the selected model and
thinking setting. **Default** uses Copilot's reasoning setting for the model.
Clanker passes `--allow-all-tools` and `--allow-all-paths` so Copilot can run
tools and access files outside the workspace without individual approvals.
Copilot still applies its deny rules and managed policy.

## Talk to agents

- Enter sends the prompt. Shift+Enter adds a line break.
- While the selected agent works and the prompt is empty, the return arrow is a
  red square. Click it to stop the turn. Esc stops the turn also when there is a
  draft. The session, partial reply, and unsent draft stay open. A stop does not
  undo changes the agent already made.
- To steer the agent, send another message while it works. The return arrow comes
  back when you type. Pi uses the message
  before its next model call. Codex, Claude Code, AGY, and Copilot stop the current
  turn, then use the new message in the same session. The new message is marked
  **Queued** until it is delivered. Click the red square or press Esc to stop
  the turn. A queued message then goes back to the draft, before newer text.
- If the turn ends before the agent takes the message, Clanker sends it as the next
  prompt. If the agent asks a question first, the message waits for your answer. If
  the agent stops, or Clanker cannot send the message, the text goes back to the draft.
- The prompt wraps and grows to five rows. Use the mouse wheel over the prompt
  to scroll longer drafts. Drop files onto the prompt to insert their paths at
  the caret. Multiple paths go on separate lines. Dropping files does not
  upload them or send the prompt.
- To scroll the chat, use the mouse wheel, Page Up and Page Down, or the thin
  scrollbar on the right. Scroll up to hold your place while new replies arrive.
  Click the floating **Resume autoscroll** button or scroll back to the bottom
  to jump to the latest reply and follow new output.
- Click to place the caret. Drag or use Shift+Arrow to select text. Ctrl+Left
  and Ctrl+Right move by word. Ctrl+Backspace deletes the previous word.
- Ctrl+A selects all. Ctrl+C copies, Ctrl+X cuts, and Ctrl+V pastes.
- Keys, text, and clicks that arrive during a slow frame keep their order. A key
  or a click also keeps the Ctrl and Shift that you held at that time.
- Messages display Markdown headings, lists, task lists, quotes, code, emphasis,
  links, and tables. Links are labels, and images show their alt text. Clanker
  does not open links, fetch images, or render HTML. Tool details stay plain text.
- Drag across text in a message and press Ctrl+C to copy what you selected.
  Use Ctrl+V to paste in the composer or another application. The copy button
  in the top-right corner still copies the whole message as Markdown.
- Consecutive tool calls form a collapsed group. Assistant text starts a new
  segment. While a group is active, its header shows the latest call and a
  spinner, even between calls. A finished group shows the call count, status,
  and the sum of call durations when all timings are known. Interrupted calls
  do not count as successful.
- Click the group header to show or hide its tool rows. Click a tool row to
  expand its details separately. Hover over its left or right icon to see the
  tool name or status. Where the harness provides the data, the row
  shows line ranges, match counts, command duration, or edit counts. Failed
  commands also show a reported nonzero exit code. `~` marks elapsed time
  observed by Clanker, not reported by the harness.
  Expanded rows show readable file or command output. Diffs use colored rows
  and separate old and new line numbers when the patch includes a range. Diffs
  use only the tool's reported patch or before-and-after text. Clanker does not
  reread files or check the worktree to guess a diff. Saved tool rows are
  converted on workspace reopen. Ctrl+O toggles all groups and details.
- Messages between agents appear as cards that are always open. They are not
  part of a tool group. **SENT** (yellow) is a message of this agent, and
  **MEMO** (green) is a message to it. The header shows the sender and the
  recipient, and the message is below. Select its text or use the copy button,
  as in other messages. **Sending** means that delivery is pending, and
  **Not delivered** means that it failed. No label means that Clanker handed the
  message to the recipient's harness, not that the recipient read it. Older
  messages keep their saved format.
- MCP tools use a connector icon.
- Use the three-line menu button to show or hide the Agents sidebar. Click a
  card to select it. Hover over the card for status and configuration details.
  Use the wheel over the sidebar to scroll its list, or drag its scrollbar.
- The line above the prompt shows the agent, status, model, thinking, provider,
  and harness. The line below shows context use in tokens and as a percentage
  of the auto-compact threshold, or of the model's window if no threshold is set.
  The percentage can exceed 100%, but the bar stays full. It shows `n/a` for
  unavailable values. A `~` marks Pi's estimated count.
- Resize the window to change the visible transcript area.

### Manage project to-dos

The **Projects** sidebar places a **To-dos** section below each project's
agents. Use its **+** button to create a root to-do. A task's three-dot menu
lets you add a subtask, edit the task, assign an agent in the same project,
change its status, or delete it. Clanker asks for confirmation before deleting
a task and all its descendants. A completed or cancelled task, and each task
below it, takes no new subtasks. The form shows the error and keeps your text.

The check box left of the **+** button in the header hides completed tasks and
all tasks below them, in all projects. Click it again to show them. A line
through the box means that they are hidden. The filter changes only the sidebar:
the tasks, the counter, and the agents' tools stay the same. A restart or a
module reload turns it off.

The counter and progress bar count leaf tasks only. A parent has its own
status, even when every descendant is completed. Tasks, their order, and
expansion states are saved in the project. Humans and agents see the same
tree. See [the MCP to-do tools](agent-mcp.md#share-a-project-plan).

### Manage background jobs

When the selected agent has jobs, **Background jobs** appears above the agent
status and prompt. Click its header to expand or collapse that agent's panel.
Click a job to see the full command, duration, result, and live combined
output. Scroll inside the output or the job list to see more, or drag its
scrollbar. Hover over a truncated command to read it.

Use the square stop button to request termination, then confirm. Clanker
shows **Stopped** only after the process has ended. The trash button removes
one finished job from the list without removing its chat entry or changing
any project files. Clanker does the same one hour after the agent received the
result of a job. Switching agents leaves their jobs running. Agents start
jobs through [Clanker MCP](agent-mcp.md#run-a-background-command).

### Start a new conversation

Type `/new` or `/clear` in an idle agent's prompt field and press Enter. Both
commands do the same thing. Clanker removes all messages from the chat and
starts a fresh provider session. You cannot undo this. The agent keeps its
name, settings, workers, to-dos, and background jobs. Clanker sends the
initial instructions again with the next request. Agent messages that still
wait in the queue fail.

Clanker rejects the command while the agent works, waits for an answer, or
holds a first prompt for a starting CLI. The command must be the only text in
the field. Other text, such as `/clear the table`, goes to the agent as a
prompt. A stopped agent stays stopped until the next prompt.

### Ask a side question

Type `/btw` and a question, for example `/btw What is left to do?`. Clanker
asks a temporary copy of the agent's session. The agent does not see the
question or the answer, and its turn continues. You can ask while the agent
works, waits, or is stopped. A stopped agent stays stopped.

The chat shows a `/btw` row with the question and its state. Click the row to
read the full question and the answer. The copy button copies only the answer.
Clanker saves the row with the chat. To tell the agent about the answer, paste
it into a prompt.

When the agent asks you a question, type `/btw` in the answer field. The
agent's question stays open. A question without an answer field does not
accept `/btw`.

- The copy uses the agent's model and account. It is told not to edit files or
  run commands. See [Clanker agent tools](agent-mcp.md#clanker-agent-tools) for
  the limits of each harness.
- The copy starts from the last saved state of the session. During a turn, it
  can miss the newest work.
- The agent must have a conversation. An answer can take at most two minutes.
  Four side questions can run at the same time.
- `/new`, `/clear`, and closing the project or Clanker stop a running question.

### Compact a conversation

Type `/compact` in a running, idle agent's prompt field. Clanker runs the
harness's compaction command and adds a **Compact context** tool row to the
chat. The row runs while the status is **Compacting** and incoming agent
messages wait. Expand the row for details, including any error. Pi and Claude
Code also accept one line of optional instructions, for
example `/compact Keep decisions and open tasks`. Pi reports an estimate after
compaction. If you reopen that session before another reply and Pi no longer
has a count, Clanker shows the window capacity with `n/a` for the count.
Claude Code refreshes the meter with a context query after compaction.

Codex uses native `thread/compact/start`, without custom instructions.
AGY must advertise `compact` for the live ACP session. AGY does not report a
compaction completion event, so Clanker checks for a decrease in reported
context usage. If that cannot be confirmed, Clanker reports it. Clanker does
not run offline compaction or send an ordinary model prompt as a substitute.

All harnesses default to **Auto-compact at** `250K` (250,000 tokens), including
agents with no saved threshold. To change it, enter a whole token count or use
`K` for thousands or `M` for millions. The context meter shows this threshold
as its limit. It does not change the model's context window. Leave the field
blank or enter `0` to leave compaction timing to the harness.

Clanker checks the reported usage when the agent is idle and not waiting for an
answer. It tries once when usage reaches or exceeds the threshold, before
delivering queued agent messages. It does not keep retrying if compaction fails
or the count stays high. The next reported count below the threshold re-enables
the trigger. AGY must advertise live compaction before Clanker tries it.

The chat uses the [Gruber Darker](https://github.com/blazkowolf/gruber-darker.nvim)
color palette. The chat and loader use Iosevka Term Regular from v34.9.0, subset
to Latin text, common punctuation, arrows, and box drawing. Its SIL Open Font
License is in [`assets/`](../assets/).

Save changes to `modules/agent/chat.c` to reload Agents. On successful reload,
Clanker keeps the same provider processes, in-progress turns, and transcripts.
If the new module cannot accept the live state, Clanker keeps the old module
running. Unsent drafts and local editor dialogs do not survive a successful
reload.

## Reopen a workspace

Unregistering Agents or closing Clanker normally stops the providers and saves
agent IDs, settings, the selected agent, transcripts, and provider session IDs.
An in-progress reply is kept with an interruption marker. Your drafts and your
queued messages are saved, and a queued message goes back to the draft. Queued
peer messages, credentials, and child process state are not saved.

Clanker stores state in `$XDG_STATE_HOME/clanker`. If `XDG_STATE_HOME` is unset,
empty, or relative, it uses `~/.local/state/clanker`. `namespaces.json` holds
one folder list for all launch directories, with the expanded state of each
folder and the last active folder for each launch directory. Use a separate
state directory to test without using your normal folders or sessions:

```fish
set -l clanker_state (mktemp -d)
env XDG_STATE_HOME=$clanker_state nix develop --command make run-clanker
```

Each folder keeps its existing private subdirectory, named for the SHA-256
hash of its canonical absolute path. Launching through a symlink uses the
same folder. Moving the folder gives it a new state directory. Each folder
has its own agent IDs and MCP group. A workspace lock prevents a second
instance from opening the same agent store. A listed folder that Clanker
cannot open, such as a missing or locked folder, is dimmed.

The **Clanker** overseer agent is separate from the folders. Its state is in the
`overseer/` subdirectory, and its harness runs in the empty `overseer/cwd/`
directory, not in a project. There is only one, and it cannot be deleted.
Opening, closing, or moving folders does not affect it. Only one Clanker
instance can use it at a time. In a second instance, projects still work, but
the overseer is unavailable.

Clanker saves sidebar changes when they occur. It replaces each folder's
`agents.json` atomically on clean exit. These files contain chat text and tool
details; do not share them. Clanker reports save errors in the terminal.

Restart Clanker to switch from the old workspace-local state location. Clanker
does not read, import, or delete an old `.clanker/` directory in the workspace.
Git no longer ignores that directory, so take care not to add its contents.

On reopen, Clanker starts the selected agent right away. Other restored agents
start when you first select them or send them a message. The harness resumes
the exact saved session without sending a prompt or replaying the transcript.
The context meter updates when the harness reports usage. If the saved session
is invalid or unavailable, Clanker reports an error instead of starting a new
conversation.

## Dictate a prompt

Select an agent and click the microphone beside Send or press Ctrl+R to record
from the default microphone. The button turns red during recording. Click it
or press Ctrl+R to stop. Text is appended to the draft as each
three-second audio chunk is transcribed. Wait for the final chunk to finish,
then review the text and press Enter to send.

Press Enter during the recording to stop it and send the prompt after the final
chunk. Clanker keeps the text and does not send it if the transcription fails or
gives no text, or if you press Esc before the end. In an answer to a question,
Enter does not stop the recording or send.

Dictation needs a configured [speech-to-text endpoint](agent-settings.md#dictation).
Linux also needs `pw-record` on `PATH`. Windows uses built-in audio capture.
Clanker streams WAV
chunks to that endpoint without writing audio files. Changing the selected
agent or unloading Agents stops the recorder and cancels any active request.

## Test

With Python 3 and Xvfb available, run:

```fish
nix develop . --command make test-chat-editor
nix develop . --command env TMPDIR=/tmp python3 tests/test_chat.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_workspace.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_mcp.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_voice.py
```

The editor test checks text editing, selection, the five-row limit, message
layout, tool row expansion, and status filtering. The Xvfb test uses mock CLIs.
It checks creation settings, independent conversations, tool activity and
history, font loading, window resizing, and an in-flight reply across a UI reload.
The workspace test checks XDG paths, shared folder lists, canonical folder
deduplication, working directory isolation for all three harnesses, separate
agent and MCP groups, private atomic saves, workspace locks, and exact session
continuation.
The MCP test checks per-harness registration, immediate Claude creation,
authorization, message queues, and reload with a live session. The voice test
uses a mock recorder and local HTTP server. It checks WAV uploads, API errors,
and cancellation on selection changes and module unload while the server holds
the response.
