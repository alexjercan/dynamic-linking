# Agent settings and tools

## Login and settings

Open **Settings** from the Agents sidebar. Clanker checks connections once
when the dialog opens. Close and reopen it to check again. If a probe is still
running, Clanker continues it instead of starting another. Clanker does not
poll provider accounts in the background.

The Agents module starts the provider CLIs directly. It stops them after a
result or timeout, and cancels them when the module unloads.

Codex usage and connection status come from the Codex CLI account. This may
not be the same account that Pi uses for Codex. Claude Code reports its own
sign-in state, 5-hour limit, and weekly limit. AGY reports sign-in state and
Gemini quotas through `agy usage --json`. The probes do not send prompts or use
model tokens. Clanker shows limits only when the CLI reports them. The fill
shows usage. If a reset time is available, the white mark shows elapsed time
in the window, not a forecast. Reset times use the local clock.

The CLIs own credentials. Sign in through the relevant CLI and reopen
Settings. A GUI sign-in flow is future work.

## Clanker tools through MCP

See [Clanker MCP](agent-mcp.md) for the tools, message queues, and
session-local setup for Pi, Claude Code, and AGY.
