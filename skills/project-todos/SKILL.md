---
name: project-todos
description: Create actionable Clanker to-dos and track work through verification.
---

# Project to-dos

Check `todo_list` for matching work. Use `todo_get` to read the task,
its parent context, and its subtasks before acting.

- **Planner:** Create or update tasks only on request. For work with
  distinct outcomes, use a parent task and scoped subtasks. Include the
  goal, relevant code paths, agreed decisions, dependencies, and concrete
  acceptance checks so a worker can act without reading your chat.
- **Worker:** For direct chat work, reuse a matching task or create one
  assigned to yourself and set it in progress. Use `todo_claim` to take
  an eligible unassigned task before starting. When you are idle, Clanker
  starts pending tasks assigned to you, one at a time. Record significant progress
  and blockers. Mark it complete after verifying the requested outcome.
- **Reviewer:** Attach proof and present the finding first. Create a task
  only after the user explicitly approves tracking that specific finding.

When you create a task, put the full user request under
`Original user request`, verbatim. Include relevant follow-up messages
in order. Keep interpretation and acceptance checks separate. Apply
this to subtasks too.
