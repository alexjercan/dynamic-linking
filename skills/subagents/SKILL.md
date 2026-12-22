---
name: subagents
description: Reference for Clanker's agent management, messaging, and user-question MCP tools.
---

# Subagents

Clanker supports running multiple agents in the same workspace, each
with its own harness, model, thinking level, prompt, and attached
skills.

## MCP tools

- `list_agents`: Lists agents in the current workspace with their ID,
  name, harness, model, state, and `parent_id`.
- `create_agent`: Spawns a new agent in the workspace. Agents spawned by
  another agent record the caller as their `parent_id`.
- `edit_agent`: Updates an agent's configuration (name, model, thinking,
  prompt, skills, or auto-claim).
- `send_message`: Sends a message to another agent by ID, waking it if
  idle or queuing/steering it if busy. Messages are asynchronous;
  Clanker wakes the sender when a reply arrives, so no polling is
  needed.
- `delete_agent`: Stops and removes an agent and all of its descendants.
- `ask_user`: Presents structured questions (up to 3 questions with
  optional choices) to the user in Clanker and pauses the turn until
  answered. Only user-created agents (`parent_id` is null) can call
  `ask_user`; child agents send questions to their parent via
  `send_message`.
