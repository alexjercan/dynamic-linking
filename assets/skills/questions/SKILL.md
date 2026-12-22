---
name: questions
description: Reference for Clanker's structured user-question MCP tool (ask_user).
---

# Questions

Clanker provides a structured question dialog in the chat UI so an agent
can gather decisions from the user without parsing free-form replies.

## MCP tool

- `ask_user`: Accepts a `questions` array (1 to 3 items) and pauses the
  calling agent's turn until the user submits answers or dismisses the
  dialog.
  - `question` (required): The prompt text shown to the user.
  - `options` (optional): 1 to 4 selectable choices.
  - `allowMultiple` (optional, boolean): Lets the user select multiple
    options.
  - `allowFreeform` (optional, boolean): Lets the user type a custom
    answer alongside or instead of options.

## Routing rules

- Only user-created agents (`parent_id` is null in `list_agents`) can
  call `ask_user`.
- Child agents spawned by another agent must send questions to their
  `parent_id` via `send_message` and end their turn instead.
