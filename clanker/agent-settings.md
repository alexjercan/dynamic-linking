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

## Clanker tools through MCP

See [Clanker MCP](agent-mcp.md) for the tools, message queues, and
session-local setup for Codex, Pi, Claude Code, and AGY.
