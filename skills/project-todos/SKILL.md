---
name: project-todos
description: Create actionable Clanker to-dos, keep them updated, commit verified work, and finish the queue.
---

# Project to-dos

Always check `todo_list` first. Use `todo_get` to read the task, its
parent context, and its subtasks before acting.

## Lifecycle

- **Start:** Before editing files, claim an unassigned task with
  `todo_claim` or set your assigned task `in_progress` with
  `todo_update`. For multi-part requests, create the parent and all
  subtasks immediately in the same turn — never leave an empty parent.
- **Progress:** Call `todo_update` whenever a subtask finishes, scope
  changes, or a blocker hits. Record what changed, what was verified,
  and what remains in `description` so the board always reflects reality.
- **Commit & complete:** Work directly on the current Git branch unless
  the user asks for a branch — never create feature branches unprompted.
  After verifying a task, stage only the files you touched and make a
  clean commit (group related changes logically; never push or tag
  unless asked). Immediately mark the task `completed` in the same turn.
  When all subtasks are `completed`, mark the parent `completed`.
- **Keep moving:** After finishing a task, check `todo_list` and
  continue to the next eligible pending task unless blocked or waiting
  on user feedback. If blocked on a user decision, call `ask_user` with
  concrete options instead of asking in plain text.
- **Keep code and docs in sync:** Remove superseded code/files instead
  of leaving dead fallbacks, and update docs or web pages in the same
  task when behavior changes.

## Role rules

- **Planner:** Create or update tasks only when asked. When asked, call
  `todo_create` in that same turn with a parent task and scoped
  subtasks. Include the goal, relevant code paths, agreed decisions,
  dependencies, and concrete acceptance checks so a worker can act
  without reading your chat.
- **Worker:** For direct chat requests, reuse a matching task or create
  one assigned to yourself and set it `in_progress`. When you are idle,
  Clanker starts pending tasks assigned to you, one at a time.
- **Reviewer:** Attach proof and present numbered findings first. Create
  tasks only after the user explicitly approves tracking them.

When you create a task, put the full user request under
`Original user request`, verbatim. Include relevant follow-up messages
in order. Keep interpretation and acceptance checks separate. Apply
this to subtasks too.
