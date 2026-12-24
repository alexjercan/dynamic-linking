#include "agent_todo.h"

#include <glib.h>
#include <string.h>

#define STRING_VALUE(value) #value
#define STRING(value) STRING_VALUE(value)
#define TITLE_LIMIT_TEXT STRING(TODO_TITLE_MAX)
#define NO_DESCRIPTION_MEMORY "Could not allocate the to-do description."

#define KEY_LAST "last_id"
#define KEY_TASKS "tasks"
#define KEY_COLLAPSED "collapsed"
#define KEY_CREATOR "created_by"
#define KEY_PROGRESS "progress"
#define KEY_DONE "completed"
#define KEY_TOTAL "total"
#define KEY_PARENTS "ancestors"
#define KEY_SUBTASKS "subtasks"

static const char *const status_ids[] = {"pending", "in_progress", "completed", "blocked", "cancelled"};
static const char *const status_labels[] = {"Pending", "In progress", "Completed", "Blocked", "Cancelled"};

const char *todo_status_id(Todo_Status status) { return status_ids[status]; }
const char *todo_status_label(Todo_Status status) { return status_labels[status]; }

bool todo_parse_status(const char *text, Todo_Status *status) {
    for (unsigned i = 0; text && i < TODO_STATUS_COUNT; ++i) if (!strcmp(text, status_ids[i])) {
        *status = (Todo_Status)i;
        return true;
    }
    return false;
}

bool todo_set_text(Aids_String_Builder *out, const char *text) {
    Aids_String_Builder next;
    aids_string_builder_init(&next);
    if (*text && aids_string_builder_append_slice(&next, aids_string_slice_from_parts((const unsigned char *)text, strlen(text) + 1)) != AIDS_OK) {
        aids_string_builder_free(&next);
        return false;
    }
    aids_string_builder_free(out);
    *out = next;
    return true;
}

const char *todo_description(const Todo *task) {
    return task->description.items.count ? (const char *)task->description.items.items : "";
}

static Todo *find(const Todo_Tree *tree, uint32_t id) {
    if (!tree || !id) return NULL;
    Todo *tasks = (Todo *)tree->tasks.items;
    size_t lo = 0, hi = tree->tasks.count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (tasks[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo < tree->tasks.count && tasks[lo].id == id ? tasks + lo : NULL;
}

const Todo *todo_find(const Todo_Tree *tree, uint32_t id) { return find(tree, id); }

const Todo *todo_next(const Todo_Tree *tree, const Todo *task, bool skip_children) {
    if (!task) return todo_find(tree, tree->first);
    if (!skip_children && task->child) return todo_find(tree, task->child);
    while (task && !task->sibling) task = todo_find(tree, task->parent_id);
    return task ? todo_find(tree, task->sibling) : NULL;
}

// An agent can claim unassigned work and work that is already assigned to it.
static bool claimable(const Todo_Tree *tree, const Todo *task, uint32_t agent) {
    if ((task->assigned_to && task->assigned_to != agent) || task->status != TODO_PENDING || task->child) return false;
    for (const Todo *parent = todo_find(tree, task->parent_id); parent; parent = todo_find(tree, parent->parent_id))
        if (parent->status != TODO_PENDING && parent->status != TODO_IN_PROGRESS) return false;
    return true;
}

uint32_t todo_claim_candidate(const Todo_Tree *tree, uint32_t agent, bool unassigned) {
    uint32_t assigned = 0, open = 0;
    const Todo *items = (const Todo *)tree->tasks.items;
    for (size_t i = 0; i < tree->tasks.count; ++i) {
        const Todo *task = items + i;
        if (task->assigned_to == agent && task->status == TODO_IN_PROGRESS) return 0;
        if (!claimable(tree, task, agent)) continue;
        if (task->assigned_to == agent && !assigned) assigned = task->id;
        else if (!task->assigned_to && unassigned && !open) open = task->id;
    }
    // Work assigned to the agent comes before the shared queue.
    return assigned ? assigned : open;
}

// Finished work takes no new subtasks: Clanker would never start them.
static bool finished(const Todo_Tree *tree, const Todo *task) {
    for (; task; task = todo_find(tree, task->parent_id))
        if (task->status == TODO_COMPLETED || task->status == TODO_CANCELLED) return true;
    return false;
}

static bool rebuild(Todo_Tree *tree) {
    Todo *items = (Todo *)tree->tasks.items;
    tree->completed = tree->leaves = tree->first = 0;
    for (size_t i = 0; i < tree->tasks.count; ++i) {
        Todo *t = items + i, *parent = find(tree, t->parent_id);
        if (t->parent_id && (!parent || parent->id >= t->id)) return false;
        t->child = t->sibling = t->completed = t->leaves = 0;
        t->depth = parent ? parent->depth + 1 : 0;
        t->root = parent ? parent->root : t->id;
    }
    for (size_t i = tree->tasks.count; i > 0; --i) {
        Todo *t = items + i - 1, *parent = find(tree, t->parent_id);
        if (!t->child) {
            t->leaves = 1;
            t->completed = t->status == TODO_COMPLETED;
        }
        if (parent) {
            t->sibling = parent->child;
            parent->child = t->id;
            parent->completed += t->completed;
            parent->leaves += t->leaves;
        } else {
            t->sibling = tree->first;
            tree->first = t->id;
            tree->completed += t->completed;
            tree->leaves += t->leaves;
        }
    }
    return true;
}

void todo_clear(Todo_Tree *tree) {
    Todo *items = (Todo *)tree->tasks.items;
    // A failed append leaves a count without items.
    for (size_t i = 0; items && i < tree->tasks.count; ++i) aids_string_builder_free(&items[i].description);
    aids_array_free(&tree->tasks);
    *tree = (Todo_Tree){0};
}

bool todo_clone(Todo_Tree *out, const Todo_Tree *source) {
    *out = *source;
    aids_array_init(&out->tasks, sizeof(Todo));
    if (!source->tasks.count) return true;
    if (aids_array_append_many(&out->tasks, source->tasks.items, source->tasks.count) != AIDS_OK) {
        todo_clear(out);
        return false;
    }
    Todo *items = (Todo *)out->tasks.items;
    for (size_t i = 0; i < out->tasks.count; ++i) {
        const char *text = todo_description(items + i);
        aids_string_builder_init(&items[i].description);
        if (todo_set_text(&items[i].description, text)) continue;
        out->tasks.count = i; // The source owns the other descriptions.
        todo_clear(out);
        return false;
    }
    return true;
}

static const char *title_error(const char *text) {
    if (strlen(text) > TODO_TITLE_MAX) return "Invalid " TODO_TITLE ": use at most " TITLE_LIMIT_TEXT " UTF-8 bytes.";
    if (!g_utf8_validate(text, -1, NULL)) return "Invalid " TODO_TITLE ": the text is not valid UTF-8.";
    if (!text[strspn(text, " \t")]) return "Invalid " TODO_TITLE ": the text is empty.";
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p)
        if (*p < ' ' || *p == 127) return "Invalid " TODO_TITLE ": use one line without control characters.";
    return NULL;
}

static const char *description_error(const char *text) {
    if (!g_utf8_validate(text, -1, NULL)) return "Invalid " TODO_DESCRIPTION ": the text is not valid UTF-8.";
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p)
        if ((*p < ' ' && *p != '\n' && *p != '\r' && *p != '\t') || *p == 127)
            return "Invalid " TODO_DESCRIPTION ": the only control characters allowed are newline, carriage return, and tab.";
    return NULL;
}

const char *todo_apply(Todo_Tree *tree, const Todo_Change *change, uint32_t *id) {
    *id = change->id;
    if (change->op == TODO_TOGGLE_SECTION) { tree->collapsed = !tree->collapsed; return NULL; }
    Todo *t = find(tree, change->id);
    if (change->op != TODO_CREATE && !t) return "To-do not found in this project.";
    if (change->op == TODO_CLAIM) {
        if (!claimable(tree, t, change->assigned_to))
            return "To-do cannot be claimed. It must be pending, unassigned or assigned to you, and ready to start.";
        t->assigned_to = change->assigned_to;
        t->status = TODO_IN_PROGRESS;
        return NULL; // The tree and completed leaf counts are unchanged.
    }
    if (change->op == TODO_TOGGLE_TASK) { t->collapsed = !t->collapsed; return NULL; }
    if (change->op == TODO_DELETE) {
        if (t->child && !change->recursive) return "This to-do has subtasks. Confirm recursive deletion.";
        Todo *items = (Todo *)tree->tasks.items;
        // Parents always precede descendants, so one pass marks the complete subtree.
        bool erase[TODO_LIMIT] = {0};
        erase[t - items] = true;
        for (size_t i = (size_t)(t - items) + 1; i < tree->tasks.count; ++i) {
            const Todo *parent = todo_find(tree, items[i].parent_id);
            erase[i] = parent && erase[parent - items];
        }
        size_t kept = 0;
        for (size_t i = 0; i < tree->tasks.count; ++i) {
            if (erase[i]) aids_string_builder_free(&items[i].description);
            else items[kept++] = items[i];
        }
        tree->tasks.count = kept;
    } else {
        if (change->op == TODO_CREATE && !change->title) return "Missing " TODO_TITLE ".";
        const char *error = change->title ? title_error(change->title) : NULL;
        if (!error && change->description) error = description_error(change->description);
        if (error) return error;
        if (change->set_status && (unsigned)change->status >= TODO_STATUS_COUNT) return "Invalid to-do status.";
        if (change->op == TODO_CREATE) {
            const Todo *above = todo_find(tree, change->parent_id);
            if (change->parent_id && !above) return "Parent to-do not found in this project.";
            if (finished(tree, above)) return "Cannot add a subtask below a completed or cancelled to-do.";
            if (tree->tasks.count >= TODO_LIMIT || tree->last_id == UINT32_MAX) return "Project to-do limit reached.";
            Todo entry = {.id = tree->last_id + 1, .parent_id = change->parent_id, .created_by = change->created_by};
            if (aids_array_append(&tree->tasks, &entry) != AIDS_OK) return "Could not allocate a to-do.";
            *id = tree->last_id = entry.id;
            t = find(tree, entry.id);
            Todo *parent = find(tree, t->parent_id);
            if (parent) parent->collapsed = false;
            tree->collapsed = false;
        }
        if (change->title) strcpy(t->title, change->title);
        if (change->description && !todo_set_text(&t->description, change->description)) return NO_DESCRIPTION_MEMORY;
        if (change->set_assignment) t->assigned_to = change->assigned_to;
        if (change->set_status) t->status = change->status;
    }
    return rebuild(tree) ? NULL : "Invalid project to-do tree.";
}

static struct json_object *progress(uint32_t done, uint32_t total) {
    struct json_object *obj = json_object_new_object();
    json_object_object_add(obj, KEY_DONE, json_object_new_int64(done));
    json_object_object_add(obj, KEY_TOTAL, json_object_new_int64(total));
    return obj;
}

static struct json_object *entry(const Todo *t) {
    struct json_object *obj = json_object_new_object();
    json_object_object_add(obj, TODO_ID, json_object_new_int64(t->id));
    json_object_object_add(obj, TODO_TITLE, json_object_new_string(t->title));
    json_object_object_add(obj, TODO_STATUS, json_object_new_string(todo_status_id(t->status)));
    if (t->parent_id) json_object_object_add(obj, TODO_PARENT, json_object_new_int64(t->parent_id));
    if (t->assigned_to) json_object_object_add(obj, TODO_ASSIGNED, json_object_new_int64(t->assigned_to));
    return obj;
}

static bool save_field(struct json_object *obj, const char *key, struct json_object *value) {
    if (value && json_object_object_add(obj, key, value) == 0) return true;
    json_object_put(value);
    return false;
}

static bool save_task(struct json_object *array, const Todo *t) {
    struct json_object *obj = json_object_new_object();
    if (obj && save_field(obj, TODO_ID, json_object_new_int64(t->id)) &&
        save_field(obj, TODO_TITLE, json_object_new_string(t->title)) &&
        save_field(obj, TODO_STATUS, json_object_new_string(todo_status_id(t->status))) &&
        save_field(obj, TODO_PARENT, json_object_new_int64(t->parent_id)) &&
        save_field(obj, TODO_ASSIGNED, json_object_new_int64(t->assigned_to)) &&
        save_field(obj, TODO_DESCRIPTION, json_object_new_string(todo_description(t))) &&
        save_field(obj, KEY_CREATOR, json_object_new_int64(t->created_by)) &&
        save_field(obj, KEY_COLLAPSED, json_object_new_boolean(t->collapsed)) &&
        json_object_array_add(array, obj) == 0) return true;
    json_object_put(obj);
    return false;
}

struct json_object *todo_save(const Todo_Tree *tree) {
    struct json_object *obj = json_object_new_object();
    if (!obj || !save_field(obj, KEY_LAST, json_object_new_int64(tree->last_id)) ||
        !save_field(obj, KEY_COLLAPSED, json_object_new_boolean(tree->collapsed)) ||
        !save_field(obj, KEY_TASKS, json_object_new_array())) goto fail;
    struct json_object *tasks;
    if (!json_object_object_get_ex(obj, KEY_TASKS, &tasks)) goto fail;
    const Todo *items = (const Todo *)tree->tasks.items;
    for (size_t i = 0; i < tree->tasks.count; ++i) if (!save_task(tasks, items + i)) goto fail;
    return obj;
fail:
    json_object_put(obj);
    return NULL;
}

static bool get_id(struct json_object *obj, const char *key, uint32_t *id) {
    struct json_object *v;
    if (!json_object_object_get_ex(obj, key, &v) || !json_object_is_type(v, json_type_int)) return false;
    int64_t n = json_object_get_int64(v);
    if (n < 0 || n > UINT32_MAX) return false;
    *id = (uint32_t)n;
    return true;
}

static const char *get_text(struct json_object *obj, const char *key) {
    struct json_object *v;
    if (!json_object_object_get_ex(obj, key, &v) || !json_object_is_type(v, json_type_string)) return NULL;
    const char *text = json_object_get_string(v);
    return strlen(text) == (size_t)json_object_get_string_len(v) ? text : NULL;
}

static bool load_tree(Todo_Tree *tree, struct json_object *saved) {
    if (!json_object_is_type(saved, json_type_object)) return false;
    struct json_object *tasks, *hidden;
    if (!get_id(saved, KEY_LAST, &tree->last_id) ||
        !json_object_object_get_ex(saved, KEY_COLLAPSED, &hidden) || !json_object_is_type(hidden, json_type_boolean) ||
        !json_object_object_get_ex(saved, KEY_TASKS, &tasks) || !json_object_is_type(tasks, json_type_array) ||
        json_object_array_length(tasks) > TODO_LIMIT) return false;
    tree->collapsed = json_object_get_boolean(hidden);
    uint32_t previous = 0;
    for (size_t i = 0; i < json_object_array_length(tasks); ++i) {
        struct json_object *obj = json_object_array_get_idx(tasks, i);
        if (!json_object_object_get_ex(obj, KEY_COLLAPSED, &hidden) || !json_object_is_type(hidden, json_type_boolean))
            return false;
        const char *title = get_text(obj, TODO_TITLE), *description = get_text(obj, TODO_DESCRIPTION);
        Todo t = {0};
        if (!get_id(obj, TODO_ID, &t.id) || t.id <= previous || t.id > tree->last_id ||
            !get_id(obj, TODO_PARENT, &t.parent_id) || t.parent_id >= t.id ||
            !get_id(obj, TODO_ASSIGNED, &t.assigned_to) || !get_id(obj, KEY_CREATOR, &t.created_by) ||
            !todo_parse_status(get_text(obj, TODO_STATUS), &t.status) ||
            !title || !description || title_error(title) || description_error(description)) return false;
        t.collapsed = json_object_get_boolean(hidden);
        strcpy(t.title, title);
        if (!todo_set_text(&t.description, description)) return false;
        if (aids_array_append(&tree->tasks, &t) != AIDS_OK) {
            aids_string_builder_free(&t.description);
            return false;
        }
        previous = t.id;
    }
    return rebuild(tree);
}

bool todo_load(Todo_Tree *tree, struct json_object *saved) {
    if (load_tree(tree, saved)) return true;
    todo_clear(tree);
    return false;
}

struct json_object *todo_json(const Todo_Tree *tree, const Todo *t, bool detail) {
    struct json_object *obj = entry(t);
    json_object_object_add(obj, KEY_PROGRESS, progress(t->completed, t->leaves));
    if (!detail) return obj;
    json_object_object_add(obj, TODO_DESCRIPTION, json_object_new_string(todo_description(t)));
    struct json_object *parents = json_object_new_array(), *children = json_object_new_array();
    for (const Todo *p = todo_find(tree, t->parent_id); p; p = todo_find(tree, p->parent_id))
        json_object_array_add(parents, entry(p));
    for (const Todo *c = todo_find(tree, t->child); c; c = todo_find(tree, c->sibling))
        json_object_array_add(children, todo_json(tree, c, false));
    json_object_object_add(obj, KEY_PARENTS, parents);
    json_object_object_add(obj, KEY_SUBTASKS, children);
    return obj;
}

struct json_object *todo_list(const Todo_Tree *tree, Todo_Filter filter) {
    struct json_object *obj = json_object_new_object(), *tasks = json_object_new_array();
    for (const Todo *t = todo_next(tree, NULL, false); t; t = todo_next(tree, t, false)) {
        if ((filter.assigned && t->assigned_to != filter.assigned_to) || (filter.parent && t->parent_id != filter.parent_id) ||
            (filter.root_id && t->root != filter.root_id) || (filter.has_status && t->status != filter.status)) continue;
        json_object_array_add(tasks, entry(t));
    }
    json_object_object_add(obj, KEY_TASKS, tasks);
    json_object_object_add(obj, KEY_PROGRESS, progress(tree->completed, tree->leaves));
    return obj;
}
