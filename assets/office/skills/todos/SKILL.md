---
name: todos
description: How to plan and track work on the office whiteboard.
---

# To-dos

The **whiteboard** shows the to-dos of the office. The user and all agents see
the same list. Tasks have numeric IDs and can have subtasks.

## MCP tools

- `todo_list`: Lists tasks. Filter by status, assignee, parent, or root.
- `todo_get`: Reads one task with its description, ancestors, and subtasks.
- `todo_create`: Adds a task. Pass a `title`, and optionally `description`,
  `parent_id`, `assigned_to`, and `status`. Fails under a completed or
  cancelled task.
- `todo_claim`: Assigns a pending task to you and sets it to `in_progress`.
  Start the work only if the claim succeeds.
- `todo_update`: Changes the title, description, status, or assignee. Null
  removes the assignee.
- `todo_delete`: Deletes a task. A task with subtasks needs `recursive: true`.

The statuses are `pending`, `in_progress`, `completed`, `blocked`, and
`cancelled`.

## Rules

- Look at the whiteboard before you add a task, so that there are no
  duplicates.
- Write each description so that a teammate can do the work without your chat:
  the request, the goal, the files, the decisions, and how to check the result.
- Keep the status correct. Set `blocked` with the reason. Set `completed` only
  after you checked the result.
- An idle agent gets its assigned pending tasks automatically, one at a time.
  An agent with auto-claim also takes tasks that nobody has.
