# Agent settings and tools

## Login and settings

Open **Settings** from the Agents sidebar. Clanker checks connections once
when the dialog opens. Close and reopen it to check again. It does not poll
provider accounts in the background.

Codex usage and connection status come from the Codex CLI account. This may
not be the same account that Pi uses for Codex. Claude Code reports its own
sign-in state, 5-hour limit, and weekly limit. The usage check does not send a
prompt or use tokens. Clanker shows limits only when the CLI reports them. The
fill shows usage. The white mark shows elapsed time in the window, not a
forecast. Reset times use the local clock.

The CLIs own credentials. Sign in through the relevant CLI and reopen
Settings. A GUI sign-in flow is future work.

## Clanker tools through MCP

Keep Pi extensions disabled. Do not depend on pi-subagents or other Pi
extensions. Define tools in Clanker and expose selected tools to each agent
through MCP, where the harness supports it. Grant tools explicitly per agent.
Keep tool calls visible and report errors instead of retrying silently.

A first tool could be `ask_agent`: send a question to another agent already
registered in Clanker and return one reply. The native agent service owns
agent IDs and sessions, so it can reject requests to busy agents and prevent
circular waits. Start with one hop and a timeout. Do not spawn subagents or
allow recursive delegation in the first version.

MCP tools are a proposal and are not implemented.
