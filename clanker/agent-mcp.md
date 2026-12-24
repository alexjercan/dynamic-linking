# Clanker MCP

Start Clanker from the repository root with `make run-clanker`, or register the Agents
module as described in [Chat with Clanker](chat.md). Create the first agent in
that window. Only CLIs launched by this Agents module receive its MCP
registration. The loader does not register Agents or start its listener.

## Tools

These are the tools of project agents. The [Clanker agent](#clanker-agent-tools)
has its own list.

| Tool | Arguments | Result |
| --- | --- | --- |
| `list_agents` | None | Your `self_id` and the registry of Clanker agents, with their `agent_id`, name, harness, model provider, model ID, thinking level, and state. |
| `list_skills` | None | Your attached `skills`, with each skill's ID, name, description, and playbook. |
| `send_message` | `agent_id`, `message`, optional `reply_to` | A `message_id` and `queued`. This is not a delivery or reply receipt. |
| `create_agent` | `name`, `harness`, `model_id`, `thinking`, optional `provider`, `initial_prompt` | A new `agent_id` and `created`. |
| `edit_agent` | `agent_id` and optional `name`, `harness`, `model_id`, `thinking`, `provider`, `initial_prompt` | The same `agent_id` and `edited`. |
| `delete_agent` | `agent_id` | `deleted`. This stops the agent and all descendants, removes them from the registry, and drops their queues. |
| `ask_user` | `questions`: a batch of one to three questions | A `question_id` and `waiting_for_user`. The user's answer starts a new turn, not an MCP response. |
| `attach_files` | `paths`: one to 16 file paths | `presented`; adds compact, expandable attachments to the caller's chat. |
| `preview_file` | `path`: one file path | `presented`; adds an inline preview to the caller's chat. |
| `background_start` | `argv`: executable and arguments, optional `timeout_seconds` | A `job_id` and start status. Returns without waiting for the command. |
| `background_list` | None | Your agent's jobs and their status. |
| `background_output` | `job_id` | Your job's status and retained combined output, with a truncation flag. |
| `background_stop` | `job_id` | Requests cancellation of your job and returns its current status. |
| `background_delete` | `job_id` | Removes your finished job from your job list. Returns an error for a running or unknown job. |
| `todo_create` | `title`, optional `description`, `parent_id`, `assigned_to`, `status` | The created project to-do with its ID. |
| `todo_list` | Optional `assigned_to`, `status`, `parent_id`, `root_id` | A compact, ordered list with parent IDs and project leaf progress. |
| `todo_get` | `id` | The task, description, ancestors (nearest first), direct subtasks, and descendant leaf progress. |
| `todo_claim` | `id` | The task assigned to the caller and set to `in_progress`, or an error if it cannot be claimed. |
| `todo_update` | `id` and one or more of `title`, `description`, `assigned_to`, `status` | The updated task. Omitted fields are unchanged. |
| `todo_delete` | `id`, optional `recursive` | `deleted`; `recursive: true` is required when the task has subtasks. |

Use a registry ID, not a name, as the destination. IDs stay stable across
successful reloads and name changes. They are not settings in the editor.

`harness` is `codex`, `pi`, `claude`, or `agy`. For Pi, supply `provider`
separately or qualify `model_id` as `provider/model`. The list returns
qualified Pi model IDs. Codex, Claude, and AGY use their native model IDs and
fixed providers (`openai`, `anthropic`, and `google`). The same thinking
levels apply as in the GUI.

`create_agent` starts the requested CLI without confirmation in the window,
including Claude Code. The worker inherits the caller's namespace and appears
under the caller in the sidebar tree when it starts.

Clanker-managed Claude Code sessions delegate through `create_agent` and
`send_message`. Clanker disables Claude Code's native delegation tools,
including the Skill tool, which can run skills in separate agents.
Clanker-managed AGY sessions also delegate through MCP. A bundled Antigravity
hook blocks native subagents, swarms, and workflows that can launch agents.

`edit_agent` leaves omitted settings unchanged. For Pi, an unqualified model
keeps the current Pi provider unless you supply another. A qualified model ID
can change both. To change only the Pi provider, supply `provider` alone.
If you change the harness, supply any other settings the new harness needs.

`initial_prompt` accepts multiline instructions. It has no limit of its own.
The request limit of 128 KiB applies.
On edit, omit it to keep the current instructions or pass an empty string
to clear them. The next chat request, peer handoff, or auto-claimed to-do
carries the latest instructions if the conversation is new, the instructions
have changed, or the provider confirmed context compaction. Routine background
notices leave any pending instructions in place. See [Initial instructions](chat.md#initial-instructions).

As in the editor, a rename keeps the current process. Model or thinking
changes restart the CLI and reopen its saved conversation. A harness change
clears the conversation and starts a fresh provider session. Wait until the
current turn finishes before changing session settings. A restart rotates the
credential and drops waiting messages. A stopped agent stays stopped. The
registry ID and window selection stay the same. `edited` confirms the settings change.
Check the agent's state before sending new work.

A compatible hot reload updates the server's tool list without stopping active
sessions. Clients that cache the list may need to refresh it to see new tools.

## Clanker agent tools

The [Clanker agent](chat.md#clanker-agent) manages all open projects. It gets
these tools instead of the project tools. It has no `todo_*` or `background_*`
tools, and it cannot manage itself.

| Tool | Arguments | Result |
| --- | --- | --- |
| `list_projects` | None | The open `projects` in sidebar order, each with `project_id`, `path`, `available`, and its `agents`. |
| `open_project` | `path`: an absolute folder path | The `project_id` and `opened` or `already_open`. |
| `close_project` | `project_id`, optional `stop_running` | `closed`. Fails if an agent's CLI runs, also an idle one, unless `stop_running` is true. |
| `create_agent` | `project_id`, the project tool's arguments, optional `auto_claim_todos` | The new `agent_id` and `created`. |
| `edit_agent` | `project_id`, `agent_id`, the project tool's arguments, optional `auto_claim_todos` | `edited`. |
| `delete_agent` | `project_id`, `agent_id` | `deleted`. Stops and removes the agent and its descendants, also during a turn. |
| `send_message` | `project_id`, `agent_id`, `message` | `queued`. This is not a delivery receipt. |
| `check_agent_status` | `project_id`, `agent_id`, optional `prompt` | The agent's `state`, `status`, a `summary` in its own words, and its `question` if it is blocked. |
| `answer_agent_question` | `project_id`, `agent_id`, `question_id`, `answers` | `answered`. The answer starts the agent's next turn. |

`ask_user`, `list_skills`, `attach_files`, and `preview_file` work as for
project agents. Relative file paths start at Clanker's empty directory, so use
absolute paths.

Agent IDs are unique only within a project. Project IDs stay the same while
Clanker runs, but can change after a restart. A folder that Clanker cannot open
has `available: false` and no agents.

`list_projects` gives the same agent settings as `list_agents`, and also
`auto_claim_todos`, the `status` text, and one of these states:

| State | Meaning |
| --- | --- |
| `idle` | Ready for work. |
| `working` | Starting, in a turn, or compacting. |
| `waiting_background` | The turn ended, and background jobs still run. |
| `blocked` | Waits for an answer. `question` has the `question_id` and the `questions` with their options. |
| `stopped` | The CLI does not run. |

`list_projects` cuts each question at 256 bytes and each option at 96 bytes, so
that many long questions cannot make the list too large to send. The `question`
then has `shortened: true`. `check_agent_status` gives the full text, which
`answer_agent_question` needs for `selected`.

`send_message` follows the [message rules](#messages) with these differences:

- An agent that waits for an answer rejects the message.
- There is no `reply_to`. Project agents cannot send messages to Clanker. The
  delivered prompt tells the agent to end its turn with a short report.
- Clanker's chat shows the recipient as `folder / agent`. The agent's chat
  shows **Clanker** as the sender.

### Status checks

`check_agent_status` asks a temporary copy of the agent's conversation. It works
in every state, also during a turn and for a stopped agent. The agent does not
see the question, its chat and session do not change, and its turn continues.
A stopped agent stays stopped. Without `prompt`, the copy gives a short summary
of its status, the work done, and any blockers.

The copy runs in its own CLI process without the Clanker MCP server. It is told
not to edit files or run commands, and it has these limits:

| Harness | Copy | Limits |
| --- | --- | --- |
| Claude | `--resume` with `--fork-session` and `--no-session-persistence` | No tools. |
| Pi | `--fork` with a new `--session-id` | No tools. |
| Codex | `thread/fork` with `ephemeral` | Read-only sandbox, no approvals. |
| AGY | `session/fork`, then `session/close` | Permission requests are rejected. |
| Copilot | A new session with the end of the Clanker chat (96 KiB) in the prompt, then `session/close` | Permission requests are rejected. |

Pi cannot fork without a session file. Clanker deletes the file of the copy
after its CLI exits. If Clanker crashes during a check, that file stays.
Copilot cannot copy a session, so its copy knows only what the chat shows.

The call returns when the copy answers, or fails after two minutes. Up to four
checks can run at the same time. If the caller disconnects, the copy stops.
Each check is a provider request and uses the agent's model and account.

### Project updates

Clanker watches the agents in all open projects. These changes start a turn of
the Clanker agent:

| `new_state` | When |
| --- | --- |
| `idle` | The agent ended its work, and no background job or queued message continues it. |
| `blocked` | The agent asked a new question. |
| `stopped` | The CLI failed. A stop by the user or by Clanker causes no update. |

An agent in `waiting_background` causes no update. Its update comes when it is
`idle` after the job. The prompt has one JSON line for each agent:

```json
{"project_id":1,"path":"/home/me/app","agent_id":2,"name":"Worker","old_state":"working","new_state":"idle","status":"Ready"}
```

A blocked agent also has its `question`. An update never interrupts a turn or a
pending question of Clanker. It waits until Clanker is idle, and one turn gets
the updates of up to 16 agents. Only the last change of each agent is kept, and
it is dropped if the agent works again before the delivery. Changes that occur
while the Clanker agent's CLI does not run are not kept. Clanker's chat shows
each update as a **Project update** row, not as a user message.

### Answers

Send one answer for each question, in order. Use the exact option text in
`selected`, and `text` for a free-text answer. For example:

```json
{"project_id":1,"agent_id":2,"question_id":3,"answers":[{"selected":["Unit tests"]},{"text":"Use the release branch"}]}
```

An agent that Clanker creates has no parent. It appears at the top level of the
project and can ask the user directly. Clanker's actions do not change which
agent the window shows, unless they close or delete it.

## Recommended agent workflow

Clanker sends workflow guidance in the MCP `initialize` response and repeats
key advice in tool descriptions. This is guidance, not an enforced workflow.

1. For multi-step work, look for a matching project to-do before creating one.
2. Delegate independent subtasks when it saves time. Give each agent a clear,
   non-overlapping scope and send its to-do ID. Keep working or end the turn
   instead of polling. Integrate and verify the results when agents reply.
3. Run long builds, test suites, and CI watches in the background. After the
   completion notice, check the job result before reporting success.
4. Record blockers in the shared plan and mark tasks complete after verification.

## Share a project plan

To-dos belong to the calling agent's project. Agents and nested subagents in
that project use the same tree and project-local IDs. For delegation, send
another agent the task ID (for example, `Implement task #12`) so it can call
`todo_get` for the description, parent context, and subtasks.

Create independent root tasks or set `parent_id` when creating a subtask.
A subtask cannot go under a to-do that is completed or cancelled, or that has
such an ancestor: `todo_create` returns an error. Set that to-do to another
status first, or create a root task.
Reparenting is not supported. Status can be `pending`, `in_progress`,
`completed`, `blocked`, or `cancelled`; a new task defaults to `pending`.
Leaf progress does not change a parent's explicit status. In `todo_list`,
`parent_id: null` returns root tasks only, and `assigned_to: null` filters for
unassigned tasks. In `todo_update`, `assigned_to: null` unassigns a task and
an empty `description` clears it.

Use `todo_claim` to take a pending task with no subtasks. It must be
unassigned or already assigned to you. Its
ancestors must be pending or in progress. Clanker checks and saves the claim
in one operation. If two agents claim the same task, only one succeeds.
Continue work only after a successful claim.

Clanker saves tasks with the existing private, locked project state. Closing
or reopening a project preserves its tasks. Deleting an agent or its subtree
unassigns its tasks without deleting them.

## Run a background command

Clanker-managed Claude Code sessions use `background_start` for background
commands. Clanker turns off Claude Code's native shell backgrounding,
background sessions, and Monitor tool. Foreground shell commands are available.

Codex, Pi, Claude Code, and AGY can start jobs directly. For example, use
`background_start` to watch a GitHub Actions run without blocking the turn:

```json
{"argv":["gh","run","watch","123456","--exit-status"],"timeout_seconds":1800}
```

Clanker starts the executable in the agent's workspace with no terminal and
no standard input. It passes the arguments as supplied and does not add a
shell. For shell syntax, explicitly invoke an installed interpreter with its
arguments. On Windows, use a native executable, not a `.cmd` shim.

Each agent has its own IDs, up to four running jobs, and a 16-job history.
Finished jobs stay in the selected agent's **Background jobs** panel until
removed there or with `background_delete`, or for one hour after Clanker
delivered their completion. The output goes away with the job, and
`background_output` then says that the job was removed. If the history is full,
remove a finished job before starting another. A removed job with an undelivered
completion releases its slot only after Clanker delivers that completion.
The default timeout is one hour. Set `timeout_seconds` from 1 to 21600 seconds.
`background_output` returns up to the last 16 KiB of combined stdout and
stderr, even while the job runs. Final status distinguishes normal exit
(with `exit_code`), process termination, failure, cancellation, and timeout.
A start failure is reported in the tool result and does not wake the agent.

For a started job, Clanker wakes the owning agent at its next idle turn and
shows an expandable **Background job** tool row with the command and result.
It does not show the wake-up prompt in chat, interrupt active turns or
questions, or put raw command output into the follow-up prompt.
The job is independent of the harness process. If the harness stops, its
notices wait until that agent runs again. Jobs and retained output are held
in memory. Deleting the agent or closing its workspace or Clanker stops
tracked jobs on normal shutdown. Clanker does not recover jobs or their
output after an app restart or crash.

## Present files

Prefer `attach_files` for supporting files and deliverables. Use `preview_file`
when the content should be visible immediately. For example:

```json
{"paths":["artifacts/screenshot.webp","src/chat_editor.c"]}
```

```json
{"path":"artifacts/screenshot.webp"}
```

Relative paths start at the calling agent's namespace. Absolute paths can
point outside that namespace. The files must be readable by Clanker and must
be regular files. If any path in an attachment batch fails validation, none
are attached. `presented` confirms that the references were added, not that
the contents could be decoded. Clanker returns no file contents to the agent.
See [File attachments and previews](chat.md#file-attachments-and-previews).

## Questions and delegation

Use `ask_user` during an active turn. Each entry has a `question` string and
can have up to four `options` (strings). `allowMultiple` is false by default.
`allowFreeform` defaults to true for text-only questions and false for questions
with options. There can be one pending batch per agent. The texts have no
limit of their own, but the whole request can have at most 128 KiB. An option
is one line. The chat shows at most three rows of an option, so keep it short.
A long question scrolls. If a field is wrong, the error names the question,
the option, and the problem. Example:

```json
{"questions":[{"question":"Which checks should I run?","options":["Unit tests","UI tests"],"allowMultiple":true},{"question":"Any other instructions?"}]}
```

Clanker ends the turn and marks the agent as Waiting. Select that agent to
answer or dismiss the question. The question replaces the prompt field. The
agent details stay above it and the context meter stays below it. Submit
appears only on the last question and stays disabled until all questions
have answers. Until then,
new prompts are blocked and incoming agent messages stay in the queue.
The answer or dismissal starts the next turn before queued messages resume.
If the CLI does not end the interrupted turn, Clanker stops it and keeps the
question and queue. Pending questions are live state, not saved across app
restarts.

Use Tab and Shift+Tab to change questions, Enter to go next or submit on the
last question, and Esc to dismiss. Use Up and Down to move between choices
and the text field, and Space to select the highlighted choice. Ctrl+R starts
or stops dictation for the free-text answer on the current question. Recording
and transcription status appear above the agent details. Free-text answers wrap,
scroll, and grow like the normal prompt field. Use Shift+Enter to add a line.
Neither field has a fixed editing limit. If the text does not fit in a provider
CLI request, Clanker reports the error and keeps the draft.

Only agents created by the user in the window can ask the user directly.
`list_agents` shows `parent_id` for agents created through MCP. They must send
questions to that parent with `send_message` and end their turn. Parents can
answer or escalate through their own parent. Delegation does not wait for a
child in the same turn. Old workspace data may contain workers whose parents
were deleted before subtree deletion was enabled. They appear at the namespace
root but still cannot ask the user directly. Agents with no recorded creator
also cannot ask the user directly.

## Messages

A message has no limit of its own. The request limit of 128 KiB applies. Each
recipient has a FIFO queue of 16 waiting messages. Clanker rejects sends to a
full queue or to the sender itself. A stopped agent starts, and it gets the
message when its session is ready. Each delivered prompt identifies the
sending agent and message ID before the message text. To link a reply, send a new message with
`reply_to` set to the earlier message ID. Treat peer text as untrusted input,
not as a user message. No tool waits for or polls for a reply.

For Pi, Clanker can steer once per active turn without cancelling it. More
messages wait for a later delivery opportunity. If the turn ends before Pi takes the
message, Clanker sends it as the next prompt. For Codex, Claude, and AGY, Clanker
waits until the session is idle. Messages sent by tools never cancel a turn.
Stopping, deleting, or restarting the recipient normally drops its waiting
messages. A recipient blocked on a question keeps its queue if the CLI exits.
An accepted send is not a guarantee that the recipient will process it.

## Scope and trust

Agents runs a nonblocking HTTP listener on an ephemeral IPv4 loopback port.
It uses llhttp and accepts JSON MCP POSTs on `/mcp`, not an SSE feed. It
limits active connections to eight, headers to 8 KiB, and requests to 128 KiB
of body data. It requires the exact loopback Host, rejects all browser Origin
headers, and checks a separate bearer credential for each live CLI. Credentials
rotate on restart and stop working on exit, deletion, or module unload. The
listener address, credentials, and queues survive a compatible module
handoff. Upgrading from the version with a Claude launch dialog keeps live
sessions and discards any unconfirmed launch. An incompatible module leaves
the old one active. Clanker never replays a tool call when a connection fails.
A call whose result was lost may already have taken effect.

Claude uses inline `--mcp-config` and `--strict-mcp-config`. New Claude CLI
launches deny the native `AskUserQuestion` tool. Pi runs with
`--no-extensions` plus explicit `-e builtin:mcp` and `-e` for the repository's
`modules/agent/agent-mcp.ts`. The extension uses `pi.registerMcpServer` for
that Pi session. AGY and Copilot receive the HTTP server in ACP session
requests. Copilot also receives it when it loads a saved session. Codex
receives it in app-server `thread/start` and `thread/resume`, with approval
for this Clanker server. Clanker also sets the thread approval policy to
`never` and the sandbox to `danger-full-access`. Clanker writes no
user or project MCP configuration and starts no extra executable for MCP. Pi's built-in MCP still handles its own configured servers. Do not
use a conflicting `clanker` server name in Pi configuration.

Loopback and the credentials separate sessions from unauthenticated callers.
They do not isolate processes that run as the same OS user. A local process
with sufficient access to a CLI's arguments, environment, or memory can read
its credentials. An agent can also relay messages or disclose its own access.
Never treat this as a sandbox. The existing CLI permissions still apply to
native harness tools, including Claude Code's `--dangerously-skip-permissions`.
`background_start` runs an executable with Clanker's OS user permissions and
environment. It does not ask for confirmation or enforce a harness's own tool
approval settings. Only run agents you trust with that access.

## Test

With Xvfb available, run:

```fish
nix develop . --command env TMPDIR=/tmp python3 tests/test_mcp.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_overseer_mcp.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_overseer_status.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_overseer_updates.py
```

The tests use mock CLIs, not live provider accounts.
