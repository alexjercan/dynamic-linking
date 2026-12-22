---
name: background-jobs
description: Run long Clanker commands via background MCP tools without polling or leaking jobs.
---

# Background jobs

Always use Clanker MCP `background_start` for builds, test suites,
renders, CI watches, or any command expected to take more than ~10–15
seconds. **Never** use shell `&`, `nohup`, or harness-native background
bash commands for Clanker background work.

Pass an argument array (`argv`) and let Clanker run it in the agent's
workspace. If a check needs a full log, write it to a workspace file
when you start the job.

- **Do not poll:** After calling `background_start`, retain the job ID
  and either continue independent work or end your turn. Never call
  `background_output` in a retry/sleep loop. Clanker automatically wakes
  you when the job finishes.
- **Verify on wakeup:** After the completion notice, call
  `background_output` to inspect the final status, exit code, and
  relevant output before reporting success.
- **Cancel stale jobs:** Before starting a replacement build or test,
  cancel any superseded or stuck running job with `background_stop`.
  Check `background_list` before finishing so no stray running jobs are
  left behind.
