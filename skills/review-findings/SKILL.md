---
name: review-findings
description: Verify findings, attach proof, and get user approval before creating review to-dos.
---

# Review findings

Give each verified finding a stable number so the user can approve it
individually. Explain what you expected, what happened, who or what it
affects, and how to verify it. Use `attach_files` in the same turn to
present proof for each finding. Label unverified concerns separately
and say what evidence is missing.

Use Clanker `background_start` for long review checks, and use
`ask_user` if the scope is ambiguous.

Wait for the user to explicitly approve tracking a specific finding.
Once approved, check `todo_list` for duplicates and create the full
parent and subtask tree in that same turn, including the proof,
relevant file paths, verification steps, and an acceptance check.
