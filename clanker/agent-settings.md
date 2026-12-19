# Agent settings and tools

## Login and settings

Open **Settings** from the Projects sidebar. Clanker checks connections once
when the dialog opens. Close and reopen it to check again. If a probe is still
running, Clanker continues it instead of starting another. Clanker does not
poll provider accounts in the background.

The Agents module starts the provider CLIs directly. It stops them after a
result or timeout, and cancels them when the module unloads.

Codex usage and connection status come from the Codex CLI account. Claude Code reports its own
sign-in state, 5-hour limit, and weekly limit. AGY reports sign-in state and
Gemini quotas through `agy usage --json`. The probes do not send prompts or use
model tokens. Clanker shows limits only when the CLI reports them. The fill
shows usage. If a reset time is available, the white mark shows elapsed time
in the window, not a forecast. Reset times use the local clock.

The CLIs own credentials. Sign in through the relevant CLI and reopen
Settings. A GUI sign-in flow is future work.

Settings lists Codex, Claude Code, AGY, and Pi. An unavailable harness shows
the missing CLI or setup step. Install it separately and reopen Settings or
the agent editor to check again. New agents can use any available harness.
Saved agents keep their history and configuration if their CLI is unavailable.

## Choose a harness

For GPT, select **Codex** and sign in with `codex login`. Clanker starts the
Codex app server for each agent. It does not import Pi sessions into Codex.
Existing agents keep their saved harness and history.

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

## Dictation

On Linux, Clanker records from the default microphone with PipeWire's
`pw-record`. Install the PipeWire utilities if Settings shows the recorder
as unavailable. The Windows ZIP does not include a recorder.

In **Settings > Dictation**, enter the full speech-to-text URL and click
**Save**. Leave the URL blank to disable dictation. For a local whisper.cpp
server, an example URL is `http://127.0.0.1:10301/inference`. For an
OpenAI-compatible cloud API, enter its HTTPS transcription URL and the
model it requires. If the service uses bearer authentication, enter the
name of the environment variable that contains the API key. Start Clanker
from an environment that provides that variable. Clanker saves the
variable name and reads the key from the process environment.

The endpoint must accept a multipart POST with a WAV `file`,
`response_format=json`, and an optional `model` field. It must return
JSON with a string `text` field. **Test Endpoint** sends one second of
silence and shows the result or error in Settings. It can run without a
microphone. Dictation sends recorded audio to the saved endpoint.

## Clanker tools through MCP

See [Clanker MCP](agent-mcp.md) for the tools, message queues, and
session-local setup for Codex, Pi, Claude Code, and AGY.
