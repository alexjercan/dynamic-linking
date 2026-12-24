---
name: todos
description: Reference for Clanker's shared project to-do tree and to-do MCP tools.
---

# To-dos

Clanker maintains a shared, project-scoped to-do tree visible to the
user and all agents in the workspace. Tasks have numeric IDs and can be
nested into parent tasks and subtasks.

## MCP tools

- `todo_list`: Lists tasks in the current project with their ID, title,
  status, parent ID, and assignee.
- `todo_get`: Returns a task's full description, ancestor chain, and
  direct subtasks.
- `todo_create`: Creates a task or subtask (`title`, optional
  `description`, `parent_id`, `assigned_to`, `status`). Fails under a
  completed or cancelled task.
- `todo_claim`: Atomically assigns an eligible unassigned task to the
  calling agent and marks it `in_progress`.
- `todo_update`: Updates any subset of `title`, `description`, `status`,
  or `assigned_to` (`null` unassigns).
- `todo_delete`: Removes a task. Deleting a task that has subtasks
  requires `recursive: true` and removes the entire subtree.

## Statuses and scheduling

Valid statuses are `pending`, `in_progress`, `completed`, `blocked`, and
`cancelled`.

- When an agent is idle with no active background jobs, Clanker
  automatically starts pending tasks assigned to that agent, one at a
  time.
- Agents with auto-claim enabled also pick up eligible unassigned
  pending tasks.
- Task descriptions are the shared handoff record across agents; any
  agent can inspect them with `todo_get`.
