---
name: background-jobs
description: How to run long commands on the office server rack.
---

# Background jobs

Long commands run on the **server rack**. Its lights blink while a job runs.
Each job belongs to the agent that started it.

## MCP tools

- `background_start`: Starts an executable and returns a `job_id`. Pass the
  command as an `argv` array. There is no shell, so use `["bash", "-c", "..."]`
  for pipes. `timeout_seconds` is optional. The default is one hour.
- `background_list`: Lists your jobs with their state and exit code.
- `background_output`: Reads the state, exit code, and recent output of a job.
- `background_stop`: Cancels a running job.
- `background_delete`: Removes a finished job from your list.

## Rules

- Use a job for builds, test suites, and other commands that take more than
  about 15 seconds. Do not use shell `&` or `nohup`.
- Do not poll. Continue with other work or end your turn. You are woken when
  the job ends.
- Read the output and the exit code before you report a result.
- Stop a job when its result is no longer necessary. Delete finished jobs
  after you read them. Your list holds at most 16 jobs.
