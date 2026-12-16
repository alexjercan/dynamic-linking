# Chat with Clanker

From the repository root, build and launch with the status bar and Agents:

```fish
nix develop path:. --command make run
```

`make run` sends both registration commands and closes the loader's command
input. For an interactive command terminal, use `nix develop path:. --command
fish`, run `make` and `./build/clanker`, then type the registration commands.
The loader itself starts empty. To register only Agents, type:

```text
register modules/agent/chat.c modules/agent/agent_ipc.h modules/agent/voice_capture.h modules/agent/voice_ipc.h src/module.h src/command.h src/ui.h
```

The chat module starts the native agent service. You do not need a second
terminal or Python. Install and sign in to the CLIs you want to use. See the
[agent settings and tools proposal](agent-settings.md) for future plans.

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

The service passes the selected model and thinking settings to the CLI. It
does not substitute other values or auto-approve permission requests.

## Talk to agents

- Enter sends the prompt. Shift+Enter adds a line break.
- The prompt wraps and grows to five rows. Use the mouse wheel over the prompt
  to scroll longer drafts. Use the wheel over the chat to scroll the message boxes.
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
  Tool calls stay in the bounded chat history after the turn ends. Long tool
  details are truncated.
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

Save changes to `modules/agent/chat.c` to reload the UI. The service keeps running
agents and their displayed transcripts alive, even during a reply. Unsent drafts
do not survive reload. Closing the loader ends its agent service and discards
its displayed transcripts. Pi still saves session files in its usual location.

## Dictate a prompt

Select an agent and press Ctrl+R to start recording from the default PipeWire
microphone. Press Ctrl+R again to stop. Text is appended to the draft as each
three-second audio chunk is transcribed. Wait for the final chunk to finish,
then review the text and press Enter to send. Dictation never sends the prompt.

This needs `pw-record` on `PATH` and Whisper running at
`http://127.0.0.1:10301/inference`. The helper sends WAV chunks as multipart
requests directly to that loopback endpoint. No API key, proxy, or audio files
are used. Reloading the chat stops dictation.

## Test

With Python 3 and Xvfb available, run:

```fish
nix develop path:. --command make test-chat-editor
nix develop path:. --command env TMPDIR=/tmp python3 tests/test_chat.py
nix develop path:. --command env TMPDIR=/tmp python3 tests/test_voice.py
```

The editor test checks text editing, selection, the five-row limit, message
layout, tool row expansion, and status filtering. The Xvfb test uses mock CLIs.
It checks creation settings, independent conversations, tool activity and
history, font loading, window resizing, and an in-flight reply across a UI reload.
The voice test checks the WAV upload and API error handling with a local mock.
