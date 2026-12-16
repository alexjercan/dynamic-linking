# Chat with Clanker

From the repository root, build and launch with the status bar and Agents:

```fish
nix develop --command make run
```

`make run` sends both registration commands and closes the loader's command
input. For an interactive command terminal, use `nix develop --command
fish`, run `make` and `./build/clanker`, then type the registration commands.
The loader itself starts empty. To register only Agents, type:

```text
register modules/agent/chat.c modules/agent/agent_manager.c modules/agent/agent_protocol.c modules/agent/agent_mcp.c modules/agent/agent_mcp_http.c modules/agent/voice_transcribe.c modules/agent/connection_probe.c modules/agent/agent_manager.h modules/agent/agent_protocol.h modules/agent/agent_mcp.h modules/agent/agent_mcp_http.h modules/agent/agent-mcp.ts modules/agent/voice_capture.h modules/agent/voice_transcribe.h modules/agent/connections.h src/module.h src/command.h src/ui.h vendor/aids.h -- clang -std=c17 -Wall -Wextra -Werror -O2 -fPIC -shared -Wl,-z,defs {source} modules/agent/agent_manager.c modules/agent/agent_protocol.c modules/agent/agent_mcp.c modules/agent/agent_mcp_http.c modules/agent/voice_transcribe.c modules/agent/connection_probe.c -o {output} -lraylib -ljson-c -lcurl -lllhttp -pthread
```

The Agents module owns the registry inside Clanker and launches each provider
CLI as a child process. The development shell provides the CLIs from
`llm-agents.nix`. Sign in to the CLIs you want to use. See the
[agent settings and tools notes](agent-settings.md) for details. Clanker agents
can also use [Clanker MCP](agent-mcp.md) to work with each other.

## Create an agent

1. Open the Agents menu on the right and click **+ New Agent**.
2. Enter a name, then select Pi, Claude Code, or AGY under **Harness**.
3. Select a model from that harness's list and choose a thinking level.
4. Click **Create Agent**.

Click the three dots on a card to open **Edit Agent**. Name changes keep the
live session. Changing the harness, model, or thinking level starts a fresh
session and keeps the visible messages. The fresh session does not get the
old conversation as input. Wait until the current turn finishes before
changing the session settings.

The module passes the selected model and thinking settings to the CLI without
substituting other values. It starts Claude Code with
`--dangerously-skip-permissions`, which bypasses Claude Code permission checks.
Claude Code can run commands and modify files without asking. Use it only in
an environment where you trust the agent to act without approval. Pi and AGY
are unchanged.

## Talk to agents

- Enter sends the prompt. Shift+Enter adds a line break.
- While the selected agent works, press Esc or click the square stop button
  next to the return arrow to stop the turn. The session, partial reply, and unsent draft
  stay open. Cancel does not undo changes the agent already made.
- To steer the agent, send another message while it works. Pi uses the message
  before its next model call. Claude Code and AGY stop the current turn, then
  use the new message in the same session. The chat shows **Redirecting...**
  while they stop. Click the stop button or press Esc during that step to
  discard the redirect.
- The prompt wraps and grows to five rows. Use the mouse wheel over the prompt
  to scroll longer drafts.
- To scroll the chat, use the mouse wheel, Page Up and Page Down, or the thin
  scrollbar on the right. Click the track to jump or drag the thumb to the top
  or bottom. New replies follow the bottom only when you are already there.
  The top shows the oldest message in the current agent's transcript.
- Click to place the caret. Drag or use Shift+Arrow to select text. Ctrl+Left
  and Ctrl+Right move by word. Ctrl+Backspace deletes the previous word.
- Ctrl+A selects all. Ctrl+C copies, Ctrl+X cuts, and Ctrl+V pastes.
- Click a message to copy its text to the clipboard. Use Ctrl+V to paste it.
- While an agent works, an animated **Thinking...** indicator appears above
  the prompt. Tool rows show the name, status, and a short preview from the
  tool input, such as a description, the first line of a command, or a file
  path. Clanker does not call a model to make the preview. Rows are green
  unless the harness reports a failure, in which case they are red.
- Click a tool row to inspect the input and result the harness reported. Click
  again to collapse it, or use Ctrl+O to expand or collapse all tool rows.
  Tool calls stay in the transcript after the turn ends.
- Use the three-line menu button to show or hide the Agents sidebar. Click a
  card to select it. Hover over the card for status and configuration details.
  Use the wheel over the sidebar to scroll its list.
- The line above the prompt shows the agent, status, model, thinking, provider,
  and harness. The line below shows context use in tokens and as a percentage.
  It shows `n/a` when the harness does not report context use and capacity.
- Resize the window to change the visible transcript area.

The chat uses the [Gruber Darker](https://github.com/blazkowolf/gruber-darker.nvim)
color palette. The chat and loader use Iosevka Term Regular from v34.9.0, subset
to Latin text, common punctuation, arrows, and box drawing. Its SIL Open Font
License is in [`assets/`](../assets/).

Save changes to `modules/agent/chat.c` to reload Agents. On successful reload,
Clanker keeps the same provider processes, in-progress turns, and transcripts.
If the new module cannot accept the live state, Clanker keeps the old module
running. Unsent drafts and local editor dialogs do not survive a successful
reload. Unregistering Agents or closing Clanker stops the provider processes and
clears the displayed transcripts. Pi still saves session files in its usual
location.

## Dictate a prompt

Select an agent and press Ctrl+R to start recording from the default PipeWire
microphone. Press Ctrl+R again to stop. Text is appended to the draft as each
three-second audio chunk is transcribed. Wait for the final chunk to finish,
then review the text and press Enter to send. Dictation never sends the prompt.

This needs `pw-record` on `PATH` and Whisper running at
`http://127.0.0.1:10301/inference`. Agents sends WAV chunks as multipart
requests directly to that loopback endpoint. It advances the upload and
response once per frame without waiting on the network. It uses no API key,
proxy, or audio files. Changing the selected agent or unloading Agents, including
on a successful reload, stops the recorder and cancels any active request.

## Test

With Python 3 and Xvfb available, run:

```fish
nix develop . --command make test-chat-editor
nix develop . --command env TMPDIR=/tmp python3 tests/test_chat.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_mcp.py
nix develop . --command env TMPDIR=/tmp python3 tests/test_voice.py
```

The editor test checks text editing, selection, the five-row limit, message
layout, tool row expansion, and status filtering. The Xvfb test uses mock CLIs.
It checks creation settings, independent conversations, tool activity and
history, font loading, window resizing, and an in-flight reply across a UI reload.
The MCP test checks per-harness registration, immediate Claude creation,
authorization, message queues, and reload with a live session. The voice test
uses a mock recorder and local HTTP server. It checks WAV uploads, API errors,
and cancellation on selection changes and module unload while the server holds
the response.
