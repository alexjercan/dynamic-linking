---
name: project-cleanup
description: Remove completed Clanker to-dos, stale background jobs, and finished workers on request.
---

# Project cleanup

Clean up Clanker state only when the user asks. Use `todo_list`,
`todo_get`, `background_list`, and `list_agents` to check the requested
scope.

- Delete completed to-dos in scope. Preserve incomplete descendants.
  Before deleting a parent recursively, check that its entire subtree
  is complete and in scope.
- Stop any stale running background jobs in scope with
  `background_stop`. Remove finished jobs whose output you have read
  with `background_delete`.
- Remove only finished workers you spawned for that work. Collect their
  results first. Check for active work and descendants before using
  `delete_agent`, which also deletes the agent's descendants.

Report what you removed and what remains active.
