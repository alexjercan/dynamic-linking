#include "office_ui_todos.h"

#include "../agent/agent_todo.h"
#include "office_theme.h"

#include <stdio.h>
#include <string.h>

#define LIST_PERCENT 48
#define MARK_COLUMNS 4
#define ASSIGNEE_COLUMNS 12
#define ASSIGNEE_LIST_COLUMNS 3  // Of the choices in the form.
#define NOBODY "Nobody"
#define NO_MEMORY "Not enough memory for the description."
#define EMPTY "The board is empty."
#define ALL_HIDDEN "All to-dos are completed."
#define UNSAVED "Save or discard your changes first."

typedef struct {
    char title[TODO_TITLE_MAX + 1];
    Aids_String_Builder description;
    Todo_Status status;
    uint32_t assignee;
} Fields;

/* The form shows the selected to-do. With creating, it shows a new one. */
static struct {
    uint32_t selected, parent;  // parent is of the new to-do, or zero.
    bool creating, confirm_delete;
    bool focus_title;  // After the click that opened the form, which removes the focus.
    int scroll;
    Fields saved, form;  // saved is what the form started from.
    Editor title, description;
} board;

static bool hide_completed;  // Not in board: the filter stays when the form changes.

void office_todos_unload(void) {
    aids_string_builder_free(&board.saved.description);
    aids_string_builder_free(&board.form.description);
    memset(&board, 0, sizeof board);
}

bool office_todos_escape(void) {
    bool open = board.confirm_delete;
    board.confirm_delete = false;
    return open;
}

static bool same_description(const Fields *a, const Fields *b) {
    return strcmp(builder_text(&a->description), builder_text(&b->description)) == 0;
}

static bool changed(void) {
    const Fields *saved = &board.saved, *form = &board.form;
    return strcmp(saved->title, form->title) != 0 || !same_description(saved, form) ||
           saved->status != form->status || saved->assignee != form->assignee;
}

static void show(uint32_t id) {
    int scroll = board.scroll;
    office_todos_unload();
    board.scroll = scroll;
    board.selected = id;
}

static void start_new(uint32_t parent) {
    show(0);
    board.creating = true;
    board.parent = parent;
    board.focus_title = true;
}

/* Take changes of other people into the fields that the user did not change. */
static void refresh(const Todo *todo) {
    Fields *saved = &board.saved, *form = &board.form;
    if (strcmp(saved->title, form->title) == 0) memcpy(form->title, todo->title, sizeof form->title);
    const char *description = todo_description(todo);
    if (strcmp(builder_text(&saved->description), description) != 0) {
        // The form is first. If only this copy fails, the next frame tries again.
        bool copied = !same_description(saved, form) || builder_set_text(&form->description, description);
        if (!copied || !builder_set_text(&saved->description, description)) office_window_say(NO_MEMORY);
    }
    if (saved->status == form->status) form->status = todo->status;
    if (saved->assignee == form->assignee) form->assignee = todo->assigned_to;
    memcpy(saved->title, todo->title, sizeof saved->title);
    saved->status = todo->status;
    saved->assignee = todo->assigned_to;
}

static bool apply(const Office_Window *window, const Todo_Change *change) {
    const char *error = agent_namespaces_todo_change(window->spaces, window->folder, change);
    office_window_say(error);
    return error == NULL;
}

/* Send only the fields that the user changed. */
static void save(const Office_Window *window) {
    const Fields *saved = &board.saved, *form = &board.form;
    Todo_Change change = {
        .op = board.creating ? TODO_CREATE : TODO_UPDATE, .id = board.selected, .parent_id = board.parent,
        .title = board.creating || strcmp(saved->title, form->title) != 0 ? form->title : NULL,
        .description = same_description(saved, form) ? NULL : builder_text(&form->description),
        .status = form->status, .set_status = saved->status != form->status,
        .assigned_to = form->assignee, .set_assignment = saved->assignee != form->assignee,
    };
    if (!apply(window, &change)) return;
    // The newest to-do has the last ID.
    show(board.creating ? agent_namespaces_todos(window->spaces, window->folder)->last_id : board.selected);
}

static const char *agent_name(const Office_Window *window, uint32_t id) {
    const Office_Worker *worker = id ? office_sim_worker(window->sim, id) : NULL;
    return worker != NULL ? worker->info.name : NOBODY;
}

static Color status_color(Todo_Status status) {
    const Office_Theme *theme = office_theme();
    const Color colors[TODO_STATUS_COUNT] = {
        [TODO_PENDING] = theme->text, [TODO_IN_PROGRESS] = theme->heading, [TODO_COMPLETED] = theme->led,
        [TODO_BLOCKED] = theme->danger_border, [TODO_CANCELLED] = theme->muted,
    };
    return colors[status];
}

static bool listed(const Todo_Tree *tree, uint32_t id) {
    const Todo *todo = NULL;
    while ((todo = todo_next_shown(tree, todo, false, hide_completed)) != NULL && todo->id != id) {}
    return todo != NULL;
}

static void toggle_filter(const Todo_Tree *tree) {
    hide_completed = !hide_completed;
    bool loses_selection = hide_completed && board.selected && !listed(tree, board.selected);
    if (loses_selection && changed()) {
        hide_completed = false;
        office_window_say(UNSAVED);
        return;
    }
    if (loses_selection) show(0);
    board.scroll = 0;
    office_window_say(NULL);
}

static void draw_list(const Office_Window *window, const Todo_Tree *tree, Rectangle area) {
    static const char *const marks[TODO_STATUS_COUNT] = {
        [TODO_PENDING] = "[ ]", [TODO_IN_PROGRESS] = "[~]", [TODO_COMPLETED] = "[x]", [TODO_BLOCKED] = "[!]", [TODO_CANCELLED] = "[-]",
    };
    const Todo *order[TODO_LIMIT];
    int count = 0, selected = -1, cell = window->ui->editing.cell_width;
    for (const Todo *todo = NULL; (todo = todo_next_shown(tree, todo, false, hide_completed)) != NULL && count < TODO_LIMIT;) {
        if (!board.creating && todo->id == board.selected) selected = count;
        order[count++] = todo;
    }
    int next = selected;
    Office_Window_List list = office_window_list(window, area, count, false, &board.scroll, &next,
                                                 !board.title.focused && !board.description.focused);
    if (count == 0) {
        Rectangle row = office_window_row(&list, 0);
        row.x += cell;
        office_window_text(window, tree->first ? ALL_HIDDEN : EMPTY, row, office_theme()->muted);
    }
    uint32_t toggled = 0;
    for (int i = list.first; i < list.end; ++i) {
        const Todo *todo = order[i];
        Rectangle row = office_window_row(&list, i), mark = row;
        office_window_draw_row(window, row, i == selected);
        mark.x += cell * (1 + 2 * (int)todo->depth);
        mark.width = MARK_COLUMNS * cell;
        office_window_text(window, marks[todo->status], mark, status_color(todo->status));
        Rectangle title = {mark.x + mark.width, row.y, row.x + row.width - mark.x - mark.width - cell, row.height};
        if (todo->assigned_to) {
            title.width -= (ASSIGNEE_COLUMNS + 1) * cell;
            Rectangle name = {title.x + title.width + cell, row.y, ASSIGNEE_COLUMNS * cell, row.height};
            office_window_text(window, agent_name(window, todo->assigned_to), name, office_theme()->muted);
        }
        bool finished = todo->status == TODO_COMPLETED || todo->status == TODO_CANCELLED;
        office_window_text(window, TextFormat("#%u %s", todo->id, todo->title), title,
                           i == selected ? office_theme()->accent_text : finished ? office_theme()->muted : office_theme()->text);
        if (office_window_clicked(window, "Mark", todo->title, mark)) toggled = todo->id;
        else if (office_window_clicked(window, "To-do", todo->title, (Rectangle){title.x, row.y, row.x + row.width - title.x, row.height})) next = i;
    }
    if (next != selected && next >= 0) {
        if (changed()) office_window_say(UNSAVED);
        else {
            show(order[next]->id);
            office_window_say(NULL);
        }
    }
    // The rows point into the tree, so change it after the last one.
    const Todo *todo = toggled ? todo_find(tree, toggled) : NULL;
    if (todo != NULL) {
        bool finished = todo->status == TODO_COMPLETED || todo->status == TODO_CANCELLED;
        apply(window, &(Todo_Change){.op = TODO_UPDATE, .id = toggled, .set_status = true,
                                     .status = finished ? TODO_PENDING : TODO_COMPLETED});
    }
}

static void draw_label(const Office_Window *window, const char *text, Rectangle *space) {
    int line = window->ui->editing.line_height;
    office_window_text(window, text, (Rectangle){space->x, space->y, space->width, line}, office_theme()->muted);
    space->y += line;
    space->height -= line;
}

static Rectangle take_row(Rectangle *space, float height, float gap) {
    Rectangle row = {space->x, space->y, space->width, height};
    space->y += height + gap;
    space->height -= height + gap;
    return row;
}

/* Draw from the top of the space and take the rows from it. */
static void draw_assignees(const Office_Window *window, Rectangle *space, float row_height) {
    uint32_t agents[OFFICE_DESK_COUNT + 1] = {0};
    int count = 1;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
        if (window->sim->workers[i].info.id) agents[count++] = window->sim->workers[i].info.id;
    int rows = (count + ASSIGNEE_LIST_COLUMNS - 1) / ASSIGNEE_LIST_COLUMNS;
    Rectangle area = take_row(space, rows * row_height, OFFICE_WINDOW_GAP);
    float width = area.width / ASSIGNEE_LIST_COLUMNS;
    for (int i = 0; i < count; ++i) {
        Rectangle box = {area.x + (int)(i % ASSIGNEE_LIST_COLUMNS * width), area.y + i / ASSIGNEE_LIST_COLUMNS * row_height,
                         (int)width - 2, row_height - 2};
        if (office_window_choice(window, "Assignee", agent_name(window, agents[i]), box, board.form.assignee == agents[i]))
            board.form.assignee = agents[i];
    }
}

static uint32_t tasks_below(const Todo_Tree *tree, const Todo *root) {
    uint32_t count = 0;
    for (const Todo *todo = root; (todo = todo_next(tree, todo, false)) != NULL && todo->depth > root->depth;) ++count;
    return count;
}

static void draw_buttons(const Office_Window *window, const Todo_Tree *tree, const Todo *todo, Rectangle row) {
    float right = row.x + row.width;
    if (board.confirm_delete && todo != NULL) {
        uint32_t below = tasks_below(tree, todo);
        bool confirmed = office_window_button(window, "Yes, delete", office_window_from_right(window, &right, row.y, "Yes, delete"),
                                              true, OFFICE_BUTTON_DANGER);
        if (office_window_button(window, "Keep", office_window_from_right(window, &right, row.y, "Keep"), true, OFFICE_BUTTON_PLAIN))
            board.confirm_delete = false;
        const char *question = below ? TextFormat("Delete #%u and %u subtask%s?", todo->id, below, below == 1 ? "" : "s")
                                     : TextFormat("Delete #%u?", todo->id);
        office_window_text(window, question, (Rectangle){row.x, row.y, right - row.x, row.height}, office_theme()->danger_text);
        if (confirmed && apply(window, &(Todo_Change){.op = TODO_DELETE, .id = todo->id, .recursive = true})) show(0);
        return;
    }
    const char *submit = board.creating ? "Add" : "Save";
    bool ready = board.creating ? board.form.title[strspn(board.form.title, " \t")] != '\0' : changed();
    bool submitted = office_window_button(window, submit, office_window_from_right(window, &right, row.y, submit), ready, OFFICE_BUTTON_PRIMARY);
    bool enter = window->accept && ready && board.title.focused && ui_key_pressed(KEY_ENTER);
    if ((board.creating || changed()) &&
        office_window_button(window, "Discard", office_window_from_right(window, &right, row.y, "Discard"), true, OFFICE_BUTTON_PLAIN)) {
        show(board.creating ? board.parent : board.selected);
        office_window_say(NULL);
        return;
    }
    if (todo != NULL && !changed()) {
        uint32_t id = todo->id;
        if (office_window_button(window, "Add subtask", office_window_from_right(window, &right, row.y, "Add subtask"), true, OFFICE_BUTTON_PLAIN)) {
            start_new(id);
            return;
        }
        Rectangle erase = {row.x, row.y, office_ui_button_width(window->ui, "Delete..."), row.height};
        if (office_window_button(window, "Delete...", erase, true, OFFICE_BUTTON_DANGER)) board.confirm_delete = true;
    }
    if (submitted || enter) save(window);
}

static void draw_form(const Office_Window *window, const Todo_Tree *tree, Rectangle area) {
    const Todo *todo = board.selected ? todo_find(tree, board.selected) : NULL;
    if (todo == NULL && board.selected) {
        show(0);
        office_window_say("Someone deleted this to-do.");
    }
    if (todo == NULL && !board.creating) {
        office_window_text(window, "Select a to-do, or add a new one.", (Rectangle){area.x, area.y, area.width, window->ui->editing.line_height},
                           office_theme()->muted);
        return;
    }
    if (todo != NULL) refresh(todo);
    // The agent of a new to-do can be gone.
    if (board.form.assignee && office_sim_worker(window->sim, board.form.assignee) == NULL) board.form.assignee = 0;
    const int gap = OFFICE_WINDOW_GAP;
    float button = office_ui_button_height(window->ui), field = window->ui->editing.line_height + 2 * OFFICE_WINDOW_FIELD_PAD;
    Rectangle space = {area.x, area.y, area.width, area.height - button - gap}, buttons = {area.x, area.y + area.height - button, area.width, button};
    draw_label(window, todo != NULL ? TextFormat("To-do #%u", todo->id) : board.parent ? TextFormat("New subtask of #%u", board.parent) : "New to-do", &space);
    office_window_field(window, "Title", &board.title, board.form.title, sizeof board.form.title, take_row(&space, field, gap), false, "What to do");
    draw_label(window, "Status", &space);
    Rectangle row = take_row(&space, button, gap);
    // Longer labels get wider boxes.
    int columns = 0;
    for (int i = 0; i < TODO_STATUS_COUNT; ++i) columns += office_ui_columns(todo_status_label((Todo_Status)i));
    float spare = (row.width - columns * window->ui->editing.cell_width) / TODO_STATUS_COUNT, x = row.x;
    for (int i = 0; i < TODO_STATUS_COUNT; ++i) {
        float width = office_ui_columns(todo_status_label((Todo_Status)i)) * window->ui->editing.cell_width + spare;
        Rectangle box = {(int)x, row.y, (int)width - 2, row.height};
        x += width;
        if (office_window_choice(window, "Status", todo_status_label((Todo_Status)i), box, board.form.status == (Todo_Status)i))
            board.form.status = (Todo_Status)i;
    }
    draw_label(window, "Assigned to", &space);
    draw_assignees(window, &space, button);
    draw_label(window, "Description", &space);
    office_window_grow_field(window, "Description", &board.description, &board.form.description, space, "Details for the agent");
    if (board.focus_title) {
        board.focus_title = false;
        board.title = (Editor){.focused = true, .blink_start = GetTime()};
    }
    if (window->accept && ui_key_pressed(KEY_TAB)) {
        bool title = !board.title.focused;
        board.title.focused = title;
        board.description.focused = !title;
        (title ? &board.title : &board.description)->blink_start = GetTime();
    }
    draw_buttons(window, tree, todo, buttons);
}

void office_todos_update(const Office_Window *window, Rectangle header, Rectangle body) {
    const Todo_Tree *tree = agent_namespaces_todos(window->spaces, window->folder);
    if (tree == NULL) {
        office_window_text(window, "Could not read the to-dos.", header, office_theme()->danger_text);
        return;
    }
    const char *label = "New to-do";
    Rectangle add = {header.x, header.y, office_ui_button_width(window->ui, label), header.height};
    if (office_window_button(window, label, add, true, OFFICE_BUTTON_PRIMARY)) {
        if (changed()) office_window_say(UNSAVED);
        else start_new(0);
    }
    const char *filter = hide_completed ? TODO_SHOW_LABEL : TODO_HIDE_LABEL;
    Rectangle toggle = {add.x + add.width + OFFICE_WINDOW_GAP, header.y, office_ui_button_width(window->ui, filter), header.height};
    if (office_window_button(window, filter, toggle, true, OFFICE_BUTTON_PLAIN)) toggle_filter(tree);
    float x = toggle.x + toggle.width + 2 * OFFICE_WINDOW_GAP;
    office_window_text(window, TextFormat("%u of %u done", tree->completed, tree->leaves),
                       (Rectangle){x, header.y, header.x + header.width - x, header.height}, office_theme()->heading);
    Rectangle left = {body.x, body.y, (int)(body.width * LIST_PERCENT / 100), body.height};
    draw_list(window, tree, left);
    // A click in the list can replace the tree.
    tree = agent_namespaces_todos(window->spaces, window->folder);
    x = left.x + left.width + 2 * OFFICE_WINDOW_GAP;
    draw_form(window, tree, (Rectangle){x, body.y, body.x + body.width - x, body.height});
}
