---
name: background-jobs
description: Reference for Clanker's per-agent background job MCP tools.
---

# Background jobs

Each Clanker agent has its own background job runner for executing
long-running commands asynchronously in the agent's workspace without
blocking the turn.

## MCP tools

- `background_start`: Starts an executable using an `argv` array (no
  shell wrapper) and optional `timeout_seconds`, returning a numeric
  `job_id` immediately. If a full log is needed, redirect or write it to
  a file from the command.
- `background_list`: Lists the calling agent's background jobs with
  their ID, command, state, and exit code.
- `background_output`: Reads the current status, exit code, and recent
  output for a `job_id`.
- `background_stop`: Cancels a running background job.
- `background_delete`: Removes a finished (exited or stopped) job from
  the agent's job list. A running job must be stopped and finished
  first.

## Behavior

- Clanker wakes the owning agent automatically when a job finishes, so
  polling `background_output` in a loop is unnecessary.
- While a job is active, the agent's LLM turn can remain idle while
  Clanker holds off auto-dispatching new to-dos until the job completes.
- Each agent retains at most 16 jobs in its history; `background_delete`
  frees slots once output has been read.
