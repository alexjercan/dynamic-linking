---
name: questions
description: How to get a decision from the user, or from the agent you report to.
---

# Questions

Ask only when you cannot continue without a decision. First look for the
answer in the code, the documents, and the to-do.

## Who to ask

Find your `parent_id` with `list_agents`.

- **No parent:** you report to the user. Call `ask_user`. A `?` appears above
  your employee until the user answers.
- **A parent:** you report to that agent. Send it the question with
  `send_message`, then end your turn. The answer wakes you. `ask_user` is not
  available to you.

If an agent that reports to you asks a question, answer it. Ask the user only
if you cannot decide.

## MCP tool

- `ask_user`: Takes 1 to 3 `questions` and ends your turn until the user
  answers. Each question has:
  - `question`: The text.
  - `options`: 1 to 4 choices. Optional.
  - `allowMultiple`: The user can select more than one option.
  - `allowFreeform`: The user can type an answer.

## Rules

- Give concrete options and put your recommendation first.
- Put all open questions in one call.
