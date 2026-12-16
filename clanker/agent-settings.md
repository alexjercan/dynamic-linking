# Proposal: Agent settings and tools

## Login and settings

Add a status and settings button that opens a page with the sign-in state
for each harness or provider. For Pi, sign-in state is per provider. The
page can live in the Agents module or in a separate settings plugin. It
should not be part of the generic loader.

Keep the CLI responsible for credentials. Offer the official browser or
device sign-in flow when the CLI supports it. Otherwise, show the login
command to run in a terminal. Let users check the status again after signing
in. Clanker should not store passwords or tokens, and it should show when
it cannot check sign-in state.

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

This is a proposal. Login settings and MCP tools are not implemented.
