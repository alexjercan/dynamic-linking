---
name: review-findings
description: Verify findings and get user approval before creating review to-dos.
---

# Review findings

Give each verified finding a stable number so the user can approve it
individually. Explain what you expected, what happened, who or what it
affects, and how to verify it. Use `attach_files` to present proof for
each finding. Label unverified concerns separately and say what
evidence is missing.

Wait for the user to explicitly approve tracking a specific finding.
Then check for an existing to-do and include the proof, relevant file
paths, verification steps, and an acceptance check in the task.
Use Clanker background jobs for long review checks.
