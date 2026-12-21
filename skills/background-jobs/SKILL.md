---
name: background-jobs
description: Run long Clanker commands in the background and verify their results.
---

# Background jobs

Use `background_start` for long builds, test suites, and review checks.
Pass an argument array and let Clanker run it in the agent's workspace.
Retain the job ID and continue independent work while the job runs.

Clanker sends a completion notice when the owning agent is idle. After
the notice, use `background_output` to check the final status, exit
code, and relevant output. If a check needs a full log, write it to a
workspace file when you start the job.
