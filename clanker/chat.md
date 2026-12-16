# Chat with Clanker

From the repository root, enter the development shell, build, and run the
loader:

```fish
nix develop path:. --command fish
make
./build/clanker
```

The loader starts empty. Type this command into its terminal:

```text
register modules/agent/chat.c modules/agent/agent_ipc.h modules/agent/voice_capture.h modules/agent/voice_ipc.h src/module.h src/command.h src/ui.h
```

The chat module starts the native agent service. You do not need a second
terminal or Python. Install and sign in to the CLIs you want to use.

## Create an agent

1. Open the menu on the right and click **New Agent**, or press F2.
2. Press F3 or click **Provider** to select Claude Code, Pi, or AGY.
3. Enter the model ID. For Pi, enter `provider/model`.
4. Press F4 or click **Thinking** to select the effort. Press Enter to create.

Example models are `opus` for Claude Code, `openai-codex/gpt-6.2-sol` for Pi,
and `gemini-4-neon` for AGY. Use model IDs available to your account. The service
passes your model and thinking settings to the selected CLI. It does not
substitute other values. Clanker does not auto-approve permission requests.

## Talk to agents

- Enter sends the prompt. Shift+Enter adds a line break.
- The prompt wraps and grows to five rows. Use the mouse wheel over the prompt
  to scroll longer drafts. Use the wheel over the chat to scroll the message boxes.
- Click to place the caret. Drag or use Shift+Arrow to select text. Ctrl+Left
  and Ctrl+Right move by word. Ctrl+Backspace deletes the previous word.
- Ctrl+A selects all. Ctrl+C copies, Ctrl+X cuts, and Ctrl+V pastes.
- Click a message to copy its text to the clipboard. Use Ctrl+V to paste it.
- While an agent works, an animated **Thinking...** indicator appears above
  the prompt.
- The right sidebar starts collapsed. Use the three-line menu button to open
  it and select an agent. The current agent is highlighted. Use the wheel over
  the sidebar to scroll its list.
- The single-line footer shows the selected provider, model, and thinking level.
  Context and compaction limits are marked `n/a` because the service does not
  report them.
- Resize the window to change the text size and the visible transcript area.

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
layout, and status filtering. The Xvfb test uses mock CLIs. It checks creation settings, independent conversations,
font loading, window resizing, and an in-flight reply across a UI reload.
The voice test checks the WAV upload and API error handling with a local mock.
