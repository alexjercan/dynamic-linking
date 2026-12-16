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
register modules/agent/chat.c modules/agent/agent_ipc.h module.h
```

The chat module starts the native agent service. You do not need a second
terminal or Python. Install and sign in to the CLIs you want to use.

## Create an agent

1. Press F2 or click **New**.
2. Press F3 or click **Provider** to select Claude Code, Pi, or AGY.
3. Enter the model ID. For Pi, enter `provider/model`.
4. Press F4 or click **Thinking** to select the effort. Press Enter to create.

Example models are `opus` for Claude Code, `openai-codex/gpt-6.2-sol` for Pi,
and `gemini-4-neon` for AGY. Use model IDs available to your account. The service
passes your model and thinking settings to the selected CLI. It does not
substitute other values. Clanker does not auto-approve permission requests.

## Talk to agents

- Enter sends the prompt. The mouse wheel scrolls the transcript.
- Tab and Shift+Tab select the next and previous agent.
- Resize the window to change the text size and the visible transcript area.

The chat uses Iosevka Regular from the v34.9.0 release, subset to Latin text,
common punctuation, arrows, and box drawing. Its SIL Open Font License is in
[`modules/agent/assets/`](../modules/agent/assets/).

Save changes to `modules/agent/chat.c` to reload the UI. The service keeps running
agents and their displayed transcripts alive, even during a reply. Unsent drafts
do not survive reload. Closing the loader ends its agent service and discards
its displayed transcripts. Pi still saves session files in its usual location.

## Test

With Python 3 and Xvfb available, run:

```fish
nix develop path:. --command python3 tests/test_chat.py
```

The test uses mock CLIs. It checks creation settings, independent conversations,
font loading, window resizing, and an in-flight reply across a UI reload.
