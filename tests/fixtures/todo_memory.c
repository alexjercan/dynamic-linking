#define _POSIX_C_SOURCE 200809L
#include <limits.h>

#define AIDS_IMPLEMENTATION
#include "../../modules/agent/agent_todo.h"

#include <assert.h>
#include <string.h>

static uint32_t add(Todo_Tree *tree, uint32_t parent, const char *description) {
    uint32_t id;
    Todo_Change change = {
        .op = TODO_CREATE, .parent_id = parent, .title = "Task", .description = description,
    };
    assert(!todo_apply(tree, &change, &id));
    return id;
}

int main(void) {
    Todo_Tree source = {0}, clone = {0};
    aids_array_init(&source.tasks, sizeof(Todo));
    char description[8193];
    memset(description, 'x', sizeof description - 1);
    description[sizeof description - 1] = '\0';

    uint32_t parent = add(&source, 0, description);
    uint32_t child = add(&source, parent, description);
    uint32_t sibling = add(&source, 0, description);
    assert(todo_clone(&clone, &source));
    const uint32_t ids[] = {parent, child, sibling};
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; ++i) {
        const char *original = todo_description(todo_find(&source, ids[i]));
        const char *copy = todo_description(todo_find(&clone, ids[i]));
        assert(original != copy && !strcmp(copy, original));
    }

    uint32_t id;
    const char invalid_utf8[] = "\xff";
    Todo_Change change = {.op = TODO_UPDATE, .id = child, .title = invalid_utf8};
    const char *error = todo_apply(&source, &change, &id);
    assert(error && !strcmp(error, "Invalid title: the text is not valid UTF-8."));
    change.title = NULL;
    change.description = invalid_utf8;
    error = todo_apply(&source, &change, &id);
    assert(error && !strcmp(error, "Invalid description: the text is not valid UTF-8."));

    change = (Todo_Change){.op = TODO_DELETE, .id = parent, .recursive = true};
    assert(!todo_apply(&source, &change, &id));
    assert(!todo_find(&source, parent) && !todo_find(&source, child));
    assert(!strcmp(todo_description(todo_find(&source, sibling)), description));
    todo_clear(&source);
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; ++i)
        assert(!strcmp(todo_description(todo_find(&clone, ids[i])), description));
    todo_clear(&clone);
    return 0;
}
