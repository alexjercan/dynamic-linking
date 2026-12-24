# Agent settings and tools

## Login and settings

Open **Settings** from the Projects sidebar to check provider and dictation
health. Close and reopen Settings to refresh the checks. If a check is still
running, Clanker continues it instead of starting another.

The Agents module starts the provider CLIs directly. It stops them after a
result or timeout, and cancels them when the module unloads.

Codex usage and connection status come from the Codex CLI account. Claude Code reports its own
sign-in state, 5-hour limit, and weekly limit. AGY reports sign-in state and
Gemini quotas through `agy usage --json`. GitHub Copilot reports the monthly
allowance used through its CLI. The probes do not send prompts or use model
tokens. Clanker shows limits only when the CLI reports them. The fill
shows usage. If a reset time is available, the white mark shows elapsed time
in the window, not a forecast. Reset times use the local clock.

The CLIs own credentials. Sign in through the relevant CLI and reopen
Settings. A GUI sign-in flow is future work.

An unhealthy provider shows the missing CLI or setup step. Pi is healthy when
at least one model in Clanker's Pi list is configured and ready to authenticate.
Usage limits are shown separately from health. Install a missing CLI and reopen
Settings or the agent editor to check again. Saved agents keep their history and
configuration if their CLI is missing.

Office uses the same provider CLIs. It keeps its own dictation settings and
model catalog in the `clanker-office` state directory. See
[Office settings and themes](office.md#settings-and-themes).

## Pick up to-dos when idle

When a running agent is idle, Clanker starts the oldest pending to-do with no
subtasks that is assigned to it. Clanker sets the task to **In progress** and
starts a turn for it. This happens for every agent, so assign a to-do to a
worker to hand it over.

To also take unassigned work, open the agent's edit dialog and enable
**Auto-claim to-dos**. This option is off by default. The agent then claims the
oldest pending, unassigned to-do with no subtasks when it has no assigned work.
To-dos under blocked, cancelled, or completed parent tasks are skipped.

The worker takes one task at a time. It waits while any of its tasks are in
progress and gives user questions, incoming messages, and background jobs
priority. If a turn is interrupted, its task stays assigned and in progress.
You can ask the agent to resume it, or set it to **Pending** and unassign it
to put it back in the queue. Turning off **Auto-claim to-dos** stops future
pickups of unassigned work. To keep an assigned task from starting, set it to
**Blocked** or unassign it.

## Choose a harness

For GPT, select **Codex** and sign in with `codex login`. Clanker starts the
Codex app server for each agent. It does not import Pi sessions into Codex.
Existing agents keep their saved harness and history.

For **GitHub Copilot**, run `copilot login` and select **GitHub Copilot** in
the agent editor. The default Nix development shell provides the `copilot`
executable where the package is supported. For a standalone build, install
GitHub Copilot CLI and put `copilot` on PATH. Settings checks the CLI's
GitHub sign-in state without sending a prompt.

Use the `auto` model or add a model ID available to your Copilot account.
Select **Default** thinking to use the model's built-in setting, including
models that do not accept explicit reasoning levels. If you already have a
Clanker model catalog, add `auto` in **Settings > Models > GitHub Copilot**.

For local inference, select **Pi** and **Gemma 4 12B (llama.cpp)**. This picker
entry uses the Pi model ID `gemma/gemma-4-12B-it-qat`. Configure that model on
the `gemma` provider in Pi's `models.json`, using the OpenAI-compatible
`/v1` endpoint of your llama.cpp server. For example:

```json
{
  "providers": {
    "gemma": {
      "baseUrl": "http://127.0.0.1:10302/v1",
      "api": "openai-completions",
      "apiKey": "local",
      "models": [{"id": "gemma-4-12B-it-qat", "contextWindow": 32768, "maxTokens": 16384}]
    }
  }
}
```

Merge this entry with your existing configuration. Use the URL and context
limits of your own server. Use the actual API key if the server requires one.
Clanker does not start llama.cpp or edit Pi settings.

## Edit the model dropdowns

The **Models** health card in **Settings** shows whether Clanker can read and
validate its model catalog. Click the card and select a harness. Enter the
model ID that the harness accepts and an optional display name. Click **OK**
to add the entry to that harness's model dropdown. Use the trash icon to take an
entry out of the dropdown. Existing agents keep their saved model IDs.

Clanker creates `models.json` with the initial choices in its state directory.
On Linux this is `$XDG_STATE_HOME/clanker`, or `~/.local/state/clanker` by
default. On Windows it is `%LOCALAPPDATA%\clanker`. You can edit the file
directly. Keep its permissions private (`0600` on Linux). Reopen Settings or
the agent editor to load your changes.

```json
{
  "codex": [
    { "id": "gpt-6.2-sol", "label": "GPT 6.2 Sol" }
  ],
  "claude": [
    { "id": "sonnet" }
  ],
  "agy": [
    { "id": "gemini-4-neon", "label": "Gemini 4 Neon" }
  ],
  "pi": [
    { "id": "gemma/gemma-4-12B-it-qat", "label": "Gemma 4 12B (llama.cpp)" }
  ],
  "copilot": [
    { "id": "auto", "label": "Copilot Auto" }
  ]
}
```

Each list accepts up to 32 unique IDs. An omitted or empty list gives that
harness no dropdown choices. When a label is omitted, the dropdown shows
the ID. Pi IDs use `provider/model` format. A custom Pi model also needs to
be configured in Pi's own `models.json`. All harnesses still need access to
the model ID you enter.

## Dictation

On Linux, Clanker records from the default microphone with PipeWire's
`pw-record`. Install the PipeWire utilities if Settings reports a missing
recorder. On Windows, Clanker uses the built-in Windows audio recorder.
If the microphone check fails, check the default input and allow desktop
apps to access the microphone in Windows settings.

Click the **Dictation** card in Settings to see recorder, microphone, and
speech-to-text health. Enter the full speech-to-text URL and click **Save**.
Leave the URL blank to disable dictation. For a local whisper.cpp
server, an example URL is `http://127.0.0.1:10301/inference`. For an
OpenAI-compatible cloud API, enter its HTTPS transcription URL and the
model it requires. If the service uses bearer authentication, enter the
name of the environment variable that contains the API key. Start Clanker
from an environment that provides that variable. Clanker saves the
variable name and reads the key from the process environment.

The endpoint must accept a multipart POST with a WAV `file`,
`response_format=json`, and an optional `model` field. It must return
JSON with a string `text` field. Clanker checks the endpoint after saving
and when Settings opens. The check sends one second of generated silence
and shows any error in Settings. The microphone check reads a sample and
discards it locally. Dictation sends recorded audio to the saved endpoint.

## Clanker tools through MCP

See [Clanker MCP](agent-mcp.md) for the tools, message queues, and
session-local setup for Codex, Pi, Claude Code, and AGY.
