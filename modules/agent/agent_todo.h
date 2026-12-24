#ifndef CLANKER_AGENT_TODO_H
#define CLANKER_AGENT_TODO_H

#include <stdbool.h>
#include <stdint.h>
#include <json-c/json.h>
#include "agent_text.h"

#define TODO_CREATE_TOOL "todo_create"
#define TODO_LIST_TOOL "todo_list"
#define TODO_GET_TOOL "todo_get"
#define TODO_CLAIM_TOOL "todo_claim"
#define TODO_UPDATE_TOOL "todo_update"
#define TODO_DELETE_TOOL "todo_delete"
#define TODO_ID "id"
#define TODO_TITLE "title"
#define TODO_DESCRIPTION "description"
#define TODO_PARENT "parent_id"
#define TODO_ASSIGNED "assigned_to"
#define TODO_STATUS "status"
#define TODO_ROOT "root_id"
#define TODO_RECURSIVE "recursive"
#define TODO_TITLE_MAX 256 // UTF-8 bytes.
#define TODO_LIMIT 512
#define TODO_HIDE_LABEL "Hide completed"
#define TODO_SHOW_LABEL "Show completed"

typedef enum { TODO_PENDING, TODO_IN_PROGRESS, TODO_COMPLETED, TODO_BLOCKED, TODO_CANCELLED, TODO_STATUS_COUNT } Todo_Status;
typedef enum { TODO_CREATE, TODO_CLAIM, TODO_UPDATE, TODO_DELETE, TODO_TOGGLE_TASK, TODO_TOGGLE_SECTION } Todo_Operation;

typedef struct {
    uint32_t id, parent_id, assigned_to, created_by;
    Todo_Status status;
    bool collapsed;
    char title[TODO_TITLE_MAX + 1];
    Aids_String_Builder description; // Ends with NUL, or has no items if it is empty. Read it with todo_description.
    // Derived from creation order and parent IDs. Not serialized.
    uint32_t child, sibling, depth, root, completed, leaves;
} Todo;

typedef struct Todo_Tree {
    Aids_Array tasks;
    uint32_t last_id, first, completed, leaves;
    bool collapsed;
} Todo_Tree;

typedef struct Todo_Change {
    Todo_Operation op;
    uint32_t id, parent_id, assigned_to, created_by;
    const char *title, *description; // NULL leaves the field unchanged on update.
    Todo_Status status;
    bool set_status, set_assignment, recursive;
} Todo_Change;

typedef struct {
    uint32_t assigned_to, parent_id, root_id;
    Todo_Status status;
    bool assigned, parent, has_status;
} Todo_Filter;

const char *todo_status_id(Todo_Status);
const char *todo_status_label(Todo_Status);
bool todo_parse_status(const char *, Todo_Status *);
const char *todo_description(const Todo *);
const Todo *todo_find(const Todo_Tree *, uint32_t id);
const Todo *todo_next(const Todo_Tree *, const Todo *, bool skip_children);
/* The same walk for a list on the screen. With hide_completed, it leaves out completed tasks and all tasks below them. */
const Todo *todo_next_shown(const Todo_Tree *, const Todo *, bool skip_children, bool hide_completed);
/* Choose the next task for an idle agent: its own pending work first, then unassigned work if allowed. */
uint32_t todo_claim_candidate(const Todo_Tree *, uint32_t agent, bool unassigned);
bool todo_clone(Todo_Tree *out, const Todo_Tree *source);
void todo_clear(Todo_Tree *);
const char *todo_apply(Todo_Tree *, const Todo_Change *, uint32_t *id);
bool todo_load(Todo_Tree *, struct json_object *);
struct json_object *todo_save(const Todo_Tree *);
struct json_object *todo_json(const Todo_Tree *, const Todo *, bool detail);
struct json_object *todo_list(const Todo_Tree *, Todo_Filter);

#endif
