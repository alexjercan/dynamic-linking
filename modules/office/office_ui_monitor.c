#include "office_ui_monitor.h"
#include "office_cues.h"

#include "../agent/agent_workspace.h"
#include "../agent/agent_options.h"
#include "../agent/agent_protocol.h"
#include "office_theme.h"
#include "office_tooltip.h"
#include "office_ui_chat.h"

#include <stdio.h>
#include <string.h>

/* Largest size in text cells. */
#define SCREEN_COLUMNS 116
#define SCREEN_ROWS 27
#define GAP 6
#define FIELD_PAD 4
#define BAR_WIDTH 3
#define BAR_SPACE 10
#define PROMPT_ROWS 4
#define PORTRAIT_SIZE 32
#define CONTEXT_BLOCK 8         // Width of one block of the context bar.
#define FIRE_GAP_COLUMNS 12     // Between Keep and Yes, fire. A wrong click deletes an agent.
#define HOVER_LIGHT 0.12f
#define EDGE_SHADE -0.35f
#define LOCK_LINE_PARTS 9       // A padlock is 7 parts of the line height.
#define LOCKED_FADE 0.45f       // Of the panel color over a locked picture.
#define CONTEXT_HIGH 90
#define CONTEXT_WARNING 70
#define MENU_ROWS 8
#define NO_PROMPT_MEMORY "Could not allocate the instructions."

typedef enum { PAGE_ACTIVITY, PAGE_SETTINGS } Page;
typedef enum { MENU_NONE, MENU_PARENT, MENU_HARNESS, MENU_MODEL, MENU_PROMPT } Menu;
typedef enum { BUTTON_PLAIN, BUTTON_PRIMARY, BUTTON_DANGER, BUTTON_DANGER_SOLID } Button_Kind;

typedef struct {
    char name[AGENT_NAME_CAP], threshold[AGENT_THRESHOLD_TEXT_CAP];
    Aids_String_Builder prompt;
    bool prompt_missing;  // The saved instructions did not load.
    char used_model[AGENT_MODEL_CAP];  // The model of the agent, if the catalog does not have it.
    uint32_t parent, avatar;
    size_t harness, model, thinking;
    bool auto_claim;
    Agent_Skill_Set skills;
    Editor name_edit, threshold_edit, prompt_edit;
    Menu menu;
    int menu_scroll, scroll, skill_scroll;
    bool confirm_fire;
} Form;

/* The computer is closed after a reload of the module. The unsent text of the chat is saved. */
static struct {
    uint32_t desk, agent, folder;  // A zero desk means closed. A zero agent means hiring.
    const Office_Monitor_Host *host;
    const Office_Sim *sim;         // Only during an update.
    Page page;
    bool accept;  // This frame takes input. False in the frame that opened the computer.
    bool fresh;
    char notice[AGENT_STATUS_CAP];
    bool notice_good;
    Form form;
} monitor;

/* Choices of the form. Loaded when a computer opens. */
static Model_Catalog catalog;
static const char *unavailable[MODEL_HARNESS_COUNT];
static Agent_Content prompts[AGENT_OFFICE_TEMPLATE_COUNT];
static Aids_Array user_prompts = {.item_size = sizeof(Agent_Prompt_Preset)};
static Agent_Skill skills[AGENT_SKILL_LIMIT];
static size_t skill_count;

static Office_Monitor_Info info;

/* Controls inside this area only. Outside it they are invisible. */
static Rectangle clip;

static int limit_int(int value, int low, int high) {
    return value > high ? (high < low ? low : high) : value < low ? low : value;
}

static void say(const char *text, bool good) {
    snprintf(monitor.notice, sizeof monitor.notice, "%s", text ? text : "");
    monitor.notice_good = good;
}

/* Data */

static void clear_choices(void) {
    for (size_t i = 0; i < AGENT_OFFICE_TEMPLATE_COUNT; ++i) agent_content_clear(&prompts[i]);
    agent_user_prompts_clear(&user_prompts);
    agent_skills_clear(skills, &skill_count);
}

void office_monitor_save(const Agent_Namespaces *spaces) {
    if (monitor.agent) office_chat_save(spaces);
}

void office_monitor_close(void) {
    if (monitor.agent) office_chat_close();
    clear_choices();
    aids_string_builder_free(&monitor.form.prompt);
    memset(&monitor, 0, sizeof monitor);
    info = (Office_Monitor_Info){0};
}

uint32_t office_monitor_desk(void) {
    return monitor.desk;
}

const Office_Monitor_Info *office_monitor_info(void) {
    return &info;
}

/* Report the first problem. The form still works with the choices that did load. */
static void report_first(const char *problem) {
    if (problem && !monitor.notice[0]) say(problem, false);
}

static void load_choices(const char *resources) {
    const char *problem = model_catalog_load(AGENT_OFFICE_STATE_DIRECTORY, &catalog);
    report_first(problem);
    for (size_t i = 0; i < MODEL_HARNESS_COUNT; ++i)
        unavailable[i] = agent_protocol_unavailable(agent_harnesses[i].id, resources);
    problem = agent_user_prompts_load(&agent_content_office, &user_prompts);
    report_first(problem);
    for (size_t i = 0; i < AGENT_OFFICE_TEMPLATE_COUNT; ++i)
        if (!agent_content_read(&agent_content_office, resources, agent_office_templates[i].id, false, &prompts[i]))
            report_first(TextFormat("Could not load prompt %s.md.", agent_office_templates[i].id));
    problem = agent_skills_load(&agent_content_office, resources, skills, &skill_count);
    report_first(problem);
}

static size_t model_count(void) {
    if (monitor.form.harness >= MODEL_HARNESS_COUNT) return 0;
    return catalog.lists[monitor.form.harness].count + (monitor.form.used_model[0] != '\0');
}

static const char *model_id(size_t index) {
    const Model_List *list = &catalog.lists[monitor.form.harness];
    return index < list->count ? list->items[index].id : monitor.form.used_model;
}

static const char *model_label(size_t index) {
    const Model_List *list = &catalog.lists[monitor.form.harness];
    return index < list->count && list->items[index].label[0] ? list->items[index].label : model_id(index);
}

static void choose_harness(size_t harness) {
    Form *form = &monitor.form;
    form->harness = harness;
    form->model = 0;
    form->thinking = agent_thinking_index(harness, harness == MODEL_HARNESS_COPILOT ? AGENT_THINKING_DEFAULT
                                                                                    : AGENT_THINKING_MEDIUM);
}

static void fill_form(const Agent_Namespaces *spaces, const Agent_Summary *agent) {
    Form *form = &monitor.form;
    aids_string_builder_free(&form->prompt);
    *form = (Form){.avatar = monitor.desk};
    agent_threshold_text(form->threshold, sizeof form->threshold, agent ? agent->compact_threshold : AGENT_AUTO_COMPACT_DEFAULT);
    if (agent && !agent->compact_threshold) form->threshold[0] = '\0';
    form->threshold_edit.caret = form->threshold_edit.anchor = strlen(form->threshold);
    if (!agent) {
        size_t harness = MODEL_HARNESS_CODEX;
        if (unavailable[harness])
            for (harness = 0; harness < MODEL_HARNESS_COUNT && unavailable[harness];) ++harness;
        choose_harness(harness);
        form->name_edit = (Editor){.focused = true, .blink_start = GetTime()};
        return;
    }
    form->parent = agent->parent_id;
    form->auto_claim = agent->auto_claim_todos;
    form->harness = agent_harness_index(agent->provider);
    form->thinking = agent_thinking_index(form->harness, agent->thinking);
    if (!builder_set_text(&form->prompt, agent_namespaces_initial_prompt(spaces, monitor.folder, agent->id))) {
        form->prompt_missing = true;
        say(NO_PROMPT_MEMORY, false);
    }
    const Agent_Skill_Set *attached = agent_namespaces_skills(spaces, monitor.folder, agent->id);
    if (attached) form->skills = *attached;
    if (form->harness >= MODEL_HARNESS_COUNT) return;
    const Model_List *list = &catalog.lists[form->harness];
    while (form->model < list->count && strcmp(list->items[form->model].id, agent->model) != 0) ++form->model;
    if (form->model == list->count) memcpy(form->used_model, agent->model, sizeof form->used_model);
}

void office_monitor_open(const Office_Monitor_Host *host, const Agent_Namespaces *spaces, uint32_t folder,
                         const Office_Sim *sim, uint32_t desk) {
    office_monitor_close();
    const Agent_Summary *agent = &sim->workers[desk - 1].info;
    monitor.desk = desk;
    monitor.agent = agent->id;
    monitor.folder = folder;
    monitor.host = host;
    monitor.fresh = true;
    load_choices(host->resources);
    fill_form(spaces, agent->id ? agent : NULL);
    if (agent->id) office_chat_open(spaces, folder, agent->id);
}

/* Send a command to the agent manager. */
static bool command(Agent_Namespaces *spaces, Agent_Request request, const char *done) {
    Agent_Reply reply;
    Aids_String_Builder history;  // The chat reads the history itself.
    request.namespace_id = monitor.folder;
    aids_string_builder_init(&history);
    bool fits = agent_namespaces_request(spaces, &request, &reply, &history);
    aids_string_builder_free(&history);
    if (!fits) {
        say("The command ran, but its reply did not fit in memory.", false);
        return false;
    }
    say(reply.ok ? done : reply.status[0] ? reply.status : "The office refused the command.", reply.ok);
    return reply.ok;
}

/* agent is NULL for a new agent. An edit keeps the name, the look, and the harness. */
static bool submit(Agent_Namespaces *spaces, const Agent_Summary *agent) {
    Form *form = &monitor.form;
    Agent_Request request = {
        .command = agent ? AGENT_EDIT : AGENT_CREATE, .id = monitor.agent,
        .auto_claim_todos = form->auto_claim, .skills = &form->skills,
        // Instructions that did not load stay as they are, unless the user writes new ones.
        .initial_prompt = form->prompt_missing && !*builder_text(&form->prompt) ? NULL : builder_text(&form->prompt),
        .set_parent = 1, .parent_id = form->parent, .avatar = agent ? 0 : form->avatar, .desk = agent ? 0 : monitor.desk,
    };
    Aids_String_Slice name = aids_string_slice_from_cstr(agent ? agent->name : form->name);
    aids_string_slice_trim(&name);
    if (!name.len) {
        say("Enter a name.", false);
        return false;
    }
    if (agent && agent_harness_index(agent->provider) != form->harness) {
        say("The harness changed. Open the computer again.", false);
        return false;
    }
    if (form->harness >= MODEL_HARNESS_COUNT || form->model >= model_count() ||
        form->thinking >= agent_harnesses[form->harness].level_count) {
        say("Select a harness, a model, and a thinking level.", false);
        return false;
    }
    if (!agent_threshold_read(form->threshold, &request.compact_threshold)) {
        say("Enter a token count such as 250K, or leave it blank.", false);
        return false;
    }
    memcpy(request.name, agent ? agent->name : form->name, sizeof request.name);
    const Agent_Harness *harness = &agent_harnesses[form->harness];
    snprintf(request.provider, sizeof request.provider, "%s", harness->id);
    snprintf(request.model, sizeof request.model, "%s", model_id(form->model));
    snprintf(request.thinking, sizeof request.thinking, "%s", harness->levels[form->thinking]);
    return command(spaces, request, agent ? "Saved." : "");
}

/* Controls */

static bool inside(Rectangle area) {
    return monitor.accept && CheckCollisionPointRec(ui_mouse_position(), clip) &&
           CheckCollisionPointRec(ui_mouse_position(), area);
}

static void remember(const char *name, const char *item, Rectangle area) {
    Rectangle visible = GetCollisionRec(area, clip);
    if (!monitor.accept || visible.width < area.width / 2 || visible.height < area.height / 2 ||
        info.control_count == OFFICE_MONITOR_CONTROLS) return;
    info.controls[info.control_count].name = name;
    info.controls[info.control_count].item = item;
    info.controls[info.control_count++].area = visible;
}

/* An invisible button. */
static bool clicked(const char *name, const char *item, Rectangle area) {
    remember(name, item, area);
    if (inside(area)) office_cues_point(area);
    return inside(area) && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static bool button(const Office_UI *ui, const char *label, Rectangle area, bool enabled, Button_Kind kind) {
    const Office_Theme *theme = office_theme();
    const struct { Color fill, border, text; } looks[] = {
        [BUTTON_PLAIN] = {theme->button, theme->button_border, theme->text},
        [BUTTON_PRIMARY] = {theme->primary, theme->primary_border, theme->primary_text},
        [BUTTON_DANGER] = {theme->danger, theme->danger_border, theme->danger_text},
        [BUTTON_DANGER_SOLID] = {theme->danger_solid, theme->danger_border, theme->primary_text},
    }, *look = &looks[enabled ? kind : BUTTON_PLAIN];
    if (enabled) remember(label, NULL, area);
    bool hover = enabled && inside(area);
    if (hover) office_cues_point(area);
    int b = ui->border, columns = office_ui_columns(label);
    Color fill = hover ? ColorBrightness(look->fill, HOVER_LIGHT) : look->fill;
    office_ui_box(ui, area, look->border, fill);
    // A dark lower edge, as on a real key.
    DrawRectangle((int)area.x + b, (int)(area.y + area.height) - 2 * b, (int)area.width - 2 * b, b, ColorBrightness(fill, EDGE_SHADE));
    office_ui_text(ui, label, (int)(area.x + (area.width - columns * ui->editing.cell_width) / 2),
                   (int)(area.y + (area.height - ui->editing.line_height) / 2), columns, enabled ? look->text : theme->button_border);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static bool chat_button(const Office_UI *ui, const char *label, Rectangle area, bool enabled, Office_Chat_Button kind) {
    static const Button_Kind kinds[] = {
        [OFFICE_CHAT_BUTTON] = BUTTON_PLAIN, [OFFICE_CHAT_BUTTON_PRIMARY] = BUTTON_PRIMARY,
        [OFFICE_CHAT_BUTTON_DANGER] = BUTTON_DANGER_SOLID,
    };
    return button(ui, label, area, enabled, kinds[kind]);
}

/* A field or a list. */
static void sunken_box(const Office_UI *ui, Rectangle area, bool active) {
    office_ui_box(ui, area, active ? office_theme()->border_active : office_theme()->border, office_theme()->input);
}

/* One of several choices. */
static void choice_box(const Office_UI *ui, Rectangle area, bool chosen) {
    const Office_Theme *theme = office_theme();
    office_ui_box(ui, area, chosen ? theme->accent_border : inside(area) ? theme->border_active : theme->border,
                  chosen ? theme->accent : theme->panel);
}

/* Draw from the right edge and move the edge. */
static Rectangle from_right(const Office_UI *ui, float *right, float y, const char *label) {
    Rectangle area = {.y = y, .width = office_ui_button_width(ui, label), .height = office_ui_button_height(ui)};
    area.x = *right - area.width;
    *right = area.x - GAP;
    return area;
}

static void text(const Office_UI *ui, const char *value, Rectangle area, Color color) {
    office_ui_text(ui, value, area.x, area.y + (area.height - ui->editing.line_height) / 2,
                   (int)area.width / ui->editing.cell_width, color);
}

static void set_clip(Office_UI *ui, Rectangle area) {
    clip = area;
    ui->editing.clip = &clip;
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
}

static void end_clip(Office_UI *ui, Rectangle outer) {
    EndScissorMode();
    ui->editing.clip = NULL;
    clip = outer;
}

static bool field(Office_UI *ui, const char *name, Editor *editor, char *value, size_t capacity, Rectangle area,
                  const char *placeholder) {
    int b = ui->border, width = (int)area.width - 2 * b;
    Text_Layout layout = {.rect = {.x = area.x + b, .height = area.height}};
    remember(name, NULL, area);
    if (monitor.accept) editor_update(&ui->editing, editor, (Text_Buffer){.fixed = value, .capacity = capacity}, &layout,
                                      (int)area.y, width, true, false, NULL);
    else editor_layout(&ui->editing, &layout, value, (int)area.y, width, false, NULL);
    sunken_box(ui, area, editor->focused);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, &layout, value, placeholder, true);
    editor_free_layout(&layout);
    return editor->focused;
}

static void text_area(Office_UI *ui, const char *name, Editor *editor, Aids_String_Builder *value, Rectangle area,
                      const char *placeholder) {
    Text_Layout layout = {.rect.x = area.x + ui->border, .fixed_multiline_height = (int)area.height};
    int bottom = (int)(area.y + area.height), width = (int)area.width - 2 * ui->border;
    remember(name, NULL, area);
    Text_Buffer buffer = {.grow = value, .enter_inserts_newline = true};
    if (monitor.accept) editor_update(&ui->editing, editor, buffer, &layout, bottom, width, true, true, NULL);
    else editor_layout(&ui->editing, &layout, builder_text(value), bottom, width, true, NULL);
    sunken_box(ui, area, editor->focused);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, &layout, builder_text(value), placeholder, true);
    editor_free_layout(&layout);
}

/* A bar at the right end of area. The pointer can grab it in a space of this width. Returns true if the pointer is there. */
static bool draw_bar(const Office_UI *ui, Rectangle area, int space, int visible, int count, int *first) {
    if (count <= visible) return false;
    Rectangle track = {area.x + area.width - space, area.y, space, area.height};
    bool hover = inside(track);
    Rectangle thumb = scroll_bar(track, visible, count, ui->editing.line_height, hover, first, count - visible);
    DrawRectangleRec((Rectangle){thumb.x + space - BAR_WIDTH, thumb.y, BAR_WIDTH, thumb.height}, office_theme()->border_active);
    return hover;
}

/* Scroll rows with the wheel. Returns the number of visible rows. */
static int scroll_rows(Rectangle area, int row_height, int count, int *first) {
    int visible = limit_int((int)area.height / row_height, 1, count > 1 ? count : 1);
    if (inside(area)) *first -= (int)ui_mouse_wheel();
    *first = limit_int(*first, 0, count - visible);
    return visible;
}

static void select_box(Office_UI *ui, const char *name, const char *value, Rectangle area, Menu menu, bool enabled) {
    bool open = monitor.form.menu == menu;
    sunken_box(ui, area, open || (enabled && inside(area)));
    text(ui, value, (Rectangle){area.x + ui->border + FIELD_PAD, area.y, area.width - 3 * ui->editing.cell_width, area.height},
         enabled || open ? office_theme()->text : office_theme()->muted);
    if (enabled || open) text(ui, open ? "^" : "v", (Rectangle){area.x + area.width - 2 * ui->editing.cell_width, area.y,
                                                                ui->editing.cell_width, area.height}, office_theme()->muted);
    if (enabled && clicked(name, NULL, area)) {
        monitor.form.menu = menu;
        monitor.form.menu_scroll = 0;
    }
}

/* Form */

static uint32_t parent_of(const Office_Sim *sim, uint32_t agent) {
    const Office_Worker *worker = agent ? office_sim_worker(sim, agent) : NULL;
    return worker ? worker->info.parent_id : 0;
}

/* True if agent is the root or reports to it, also through other agents. */
static bool reports_to(const Office_Sim *sim, uint32_t agent, uint32_t root) {
    for (size_t steps = 0; agent && steps <= OFFICE_DESK_COUNT; ++steps, agent = parent_of(sim, agent))
        if (agent == root) return true;
    return false;
}

/* The bosses that do not make a loop. Zero means the user. */
static size_t parent_choices(const Office_Sim *sim, uint32_t *choices) {
    size_t count = 0;
    choices[count++] = 0;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        uint32_t id = sim->workers[i].info.id;
        if (id && !(monitor.agent && reports_to(sim, id, monitor.agent))) choices[count++] = id;
    }
    return count;
}

static const char *parent_label(const Office_Sim *sim, uint32_t id) {
    if (!id) return "You (Boss)";
    const Office_Worker *worker = office_sim_worker(sim, id);
    return worker ? worker->info.name : "Someone who left. Select again.";
}

static size_t prompt_choices(const Agent_Namespaces *spaces, const Agent_Prompt_Preset **project) {
    size_t count;
    *project = agent_namespaces_presets(spaces, monitor.folder, &count);
    return AGENT_OFFICE_TEMPLATE_COUNT + user_prompts.count + count;
}

static void prompt_choice(const Agent_Prompt_Preset *project, size_t index, const char **name, const char **value) {
    if (index < AGENT_OFFICE_TEMPLATE_COUNT) {
        *name = agent_office_templates[index].name;
        *value = prompts[index].text;
        return;
    }
    index -= AGENT_OFFICE_TEMPLATE_COUNT;
    const Agent_Prompt_Preset *preset = index < user_prompts.count ? (const Agent_Prompt_Preset *)user_prompts.items + index
                                                                   : project + (index - user_prompts.count);
    *name = preset->name;
    *value = builder_text(&preset->text);
}

static void choose_prompt(const char *value) {
    Form *form = &monitor.form;
    if (!value) {
        say("Could not load this prompt.", false);
        return;
    }
    if (!builder_set_text(&form->prompt, value)) {
        say(NO_PROMPT_MEMORY, false);
        return;
    }
    form->prompt_edit = (Editor){0};
}

static void draw_menu(Office_UI *ui, const Agent_Namespaces *spaces, const Office_Sim *sim, Rectangle box, Rectangle screen) {
    Form *form = &monitor.form;
    uint32_t parents[OFFICE_DESK_COUNT + 1];
    size_t harnesses[MODEL_HARNESS_COUNT], count = 0;
    const Agent_Prompt_Preset *project = NULL;
    switch (form->menu) {
    case MENU_NONE: return;
    case MENU_PARENT: count = parent_choices(sim, parents); break;
    case MENU_MODEL: count = model_count(); break;
    case MENU_PROMPT: count = prompt_choices(spaces, &project); break;
    case MENU_HARNESS:
        for (size_t i = 0; i < MODEL_HARNESS_COUNT; ++i)
            if (!unavailable[i]) harnesses[count++] = i;
        break;
    }
    int row_height = ui->editing.line_height + 2;
    int shown = limit_int((int)count, 1, MENU_ROWS);
    int b = ui->border;
    Rectangle popup = {box.x, box.y + box.height, box.width, shown * row_height + 2 * b};
    if (popup.y + popup.height > screen.y + screen.height) popup.y = box.y - popup.height;
    monitor.accept = !monitor.fresh;  // Only the menu takes input.
    clip = popup;
    info.control_count = 0;
    scroll_rows((Rectangle){popup.x, popup.y, popup.width, shown * row_height}, row_height, (int)count, &form->menu_scroll);
    office_ui_panel(ui, popup, office_theme()->border_active);
    Rectangle rows = {popup.x + b, popup.y + b, popup.width - 2 * b, shown * row_height};
    bool over_bar = draw_bar(ui, rows, BAR_SPACE, shown, (int)count, &form->menu_scroll);
    if ((int)count > shown) rows.width -= BAR_SPACE;
    size_t picked = count;
    for (size_t i = form->menu_scroll; i < count && (int)i < form->menu_scroll + shown; ++i) {
        Rectangle row = {rows.x, rows.y + ((int)i - form->menu_scroll) * row_height, rows.width, row_height};
        const char *name = NULL, *value;
        switch (form->menu) {
        case MENU_NONE: break;
        case MENU_PARENT: name = parent_label(sim, parents[i]); break;
        case MENU_HARNESS: name = agent_harnesses[harnesses[i]].label; break;
        case MENU_MODEL: name = model_label(i); break;
        case MENU_PROMPT: prompt_choice(project, i, &name, &value); break;
        }
        bool hover = inside(row);
        if (hover) DrawRectangleRec(row, office_theme()->accent);
        text(ui, name, (Rectangle){row.x + FIELD_PAD, row.y, row.width - 2 * FIELD_PAD, row.height},
             hover ? office_theme()->heading : office_theme()->text);
        if (clicked("Choice", name, row)) picked = i;
    }
    if (picked < count) {
        const char *name, *value;
        switch (form->menu) {
        case MENU_NONE: break;
        case MENU_PARENT: form->parent = parents[picked]; break;
        case MENU_HARNESS: choose_harness(harnesses[picked]); break;
        case MENU_MODEL: form->model = picked; break;
        case MENU_PROMPT:
            prompt_choice(project, picked, &name, &value);
            choose_prompt(value);
            break;
        }
    }
    if (monitor.accept && ((ui_mouse_pressed(MOUSE_BUTTON_LEFT) && !over_bar) || ui_key_pressed(KEY_ESCAPE))) form->menu = MENU_NONE;
}

static void toggle_box(const Office_UI *ui, const char *name, bool *value, Rectangle area) {
    bool hover = inside(area);
    text(ui, TextFormat("[%c] %s", *value ? 'x' : ' ', name), area,
         hover ? office_theme()->heading : *value ? office_theme()->text : office_theme()->muted);
    if (clicked(name, NULL, area)) *value = !*value;
}

static bool attached_and_missing(size_t index) {
    for (size_t i = 0; i < skill_count; ++i)
        if (!strcmp(skills[i].id, monitor.form.skills.ids[index])) return false;
    return true;
}

static void draw_skills(Office_UI *ui, Rectangle area) {
    Form *form = &monitor.form;
    // Attached skills without a file come first, so that the user can remove them.
    const char *ids[2 * AGENT_SKILL_LIMIT];
    size_t missing = 0, count = 0;
    for (uint32_t i = 0; i < form->skills.count; ++i)
        if (attached_and_missing(i)) ids[count++] = form->skills.ids[i];
    missing = count;
    for (size_t i = 0; i < skill_count; ++i) ids[count++] = skills[i].id;
    int pad = ui->border + FIELD_PAD;
    sunken_box(ui, area, false);
    Rectangle rows = {area.x + pad, area.y + ui->border, area.width - 2 * pad, area.height - 2 * ui->border};
    int height = ui->editing.line_height, visible = scroll_rows(rows, height, (int)count, &form->skill_scroll);
    draw_bar(ui, (Rectangle){area.x + ui->border, rows.y, area.width - 2 * ui->border, rows.height}, BAR_SPACE, visible, (int)count, &form->skill_scroll);
    if ((int)count > visible) rows.width -= BAR_SPACE - FIELD_PAD;
    if (!count) text(ui, "No skills found", (Rectangle){rows.x, rows.y, rows.width, height}, office_theme()->muted);
    const char *toggled = NULL;
    for (size_t i = form->skill_scroll; i < count && (int)i < form->skill_scroll + visible; ++i) {
        Rectangle row = {rows.x, rows.y + ((int)i - form->skill_scroll) * height, rows.width, height};
        bool on = agent_skill_set_has(&form->skills, ids[i]);
        text(ui, TextFormat("[%c] %s%s", on ? 'x' : ' ', ids[i], i < missing ? " (file is missing)" : ""), row,
             i < missing ? office_theme()->danger_border : inside(row) ? office_theme()->heading : on ? office_theme()->text : office_theme()->muted);
        if (clicked("Skill", ids[i], row)) toggled = ids[i];
    }
    if (!toggled) return;
    uint32_t at = 0;
    while (at < form->skills.count && strcmp(form->skills.ids[at], toggled) != 0) ++at;
    if (at < form->skills.count) agent_skill_set_remove(&form->skills, at);
    else if (!agent_skill_set_add(&form->skills, toggled)) say("This agent has too many skills.", false);
}

static void draw_avatars(const Office_UI *ui, Rectangle row) {
    static const char *const numbers[AGENT_OFFICE_AVATARS] = {"1", "2", "3", "4", "5", "6", "7", "8"};
    float step = row.width / AGENT_OFFICE_AVATARS, size = row.height < step - 2 ? row.height : step - 2;
    for (uint32_t i = 0; i < AGENT_OFFICE_AVATARS; ++i) {
        Rectangle box = {row.x + i * step, row.y, size, size};
        bool chosen = monitor.form.avatar == i + 1;
        choice_box(ui, box, chosen);
        monitor.host->portrait(i + 1, box);
        if (clicked("Avatar", numbers[i], box)) monitor.form.avatar = i + 1;
    }
}

static void draw_thinking(const Office_UI *ui, Rectangle row) {
    Form *form = &monitor.form;
    if (form->harness >= MODEL_HARNESS_COUNT) return;
    const Agent_Harness *harness = &agent_harnesses[form->harness];
    float step = row.width / harness->level_count;
    for (size_t i = 0; i < harness->level_count; ++i) {
        Rectangle box = {row.x + (int)(i * step), row.y, (int)step - 2, row.height};
        const char *label = agent_thinking_label(harness->levels[i]);
        bool chosen = form->thinking == i;
        choice_box(ui, box, chosen);
        int width = office_ui_columns(label) * ui->editing.cell_width;
        if (width > box.width) width = (int)box.width;
        text(ui, label, (Rectangle){box.x + (int)(box.width - width) / 2, box.y, width, box.height},
             chosen ? office_theme()->accent_text : office_theme()->text);
        if (clicked("Thinking", label, box)) form->thinking = i;
    }
}

/* One column of labeled rows, from the top. */
typedef struct {
    Office_UI *ui;
    float x, y, width;
} Column;

static Rectangle next_row(Column *column, const char *label, float height) {
    int line = column->ui->editing.line_height;
    text(column->ui, label, (Rectangle){column->x, column->y, column->width, line}, office_theme()->muted);
    Rectangle area = {column->x, column->y + line, column->width, height};
    column->y += line + height + GAP;
    return area;
}

static void focus_next(void) {
    Form *form = &monitor.form;
    Editor *order[] = {&form->name_edit, &form->threshold_edit, &form->prompt_edit};
    size_t first = monitor.agent ? 1 : 0, count = sizeof order / sizeof *order, at = count - 1;
    for (size_t i = first; i < count; ++i) {
        if (order[i]->focused) at = i;
        order[i]->focused = false;
    }
    Editor *next = order[at + 1 < count ? at + 1 : first];
    next->focused = true;
    next->blink_start = GetTime();
}

/* A small padlock in the middle of a text line. */
static void draw_lock(const Office_UI *ui, float x, float y, Color color) {
    int p = ui->editing.line_height / LOCK_LINE_PARTS, left = (int)x, top = (int)y + (ui->editing.line_height - 7 * p) / 2;
    DrawRectangle(left + p, top, 3 * p, p, color);
    DrawRectangle(left + p, top + p, p, 2 * p, color);
    DrawRectangle(left + 3 * p, top + p, p, 2 * p, color);
    DrawRectangle(left, top + 3 * p, 5 * p, 4 * p, color);
    DrawRectangle(left + 2 * p, top + 4 * p, p, 2 * p, office_theme()->screen);
}

/* A row that the user can only read, with a padlock after its label. */
static Rectangle locked_row(Column *column, const char *label, float height) {
    const Editor_Context *editing = &column->ui->editing;
    draw_lock(column->ui, column->x + (office_ui_columns(label) + 1) * editing->cell_width, column->y, office_theme()->muted);
    return next_row(column, label, height);
}

static void locked_text(Column *column, const char *label, const char *value, float height) {
    Rectangle row = locked_row(column, label, height);
    int pad = column->ui->border + FIELD_PAD;
    office_ui_box(column->ui, row, office_theme()->border, office_theme()->panel);
    text(column->ui, value, (Rectangle){row.x + pad, row.y, row.width - 2 * pad, row.height}, office_theme()->muted);
}

static void locked_avatar(Column *column, uint32_t avatar, float size) {
    Rectangle row = locked_row(column, "Look", size), box = {row.x, row.y, size, size};
    office_ui_box(column->ui, box, office_theme()->border, office_theme()->panel);
    monitor.host->portrait(avatar, box);
    DrawRectangleRec(box, Fade(office_theme()->panel, LOCKED_FADE));
}

/* The same form hires and edits. agent is NULL for a new agent. Only a new agent can choose its name, look, and harness. */
static void draw_form(Office_UI *ui, const Agent_Namespaces *spaces, const Office_Sim *sim, const Agent_Summary *agent, Rectangle area, Rectangle screen) {
    Form *form = &monitor.form;
    int line = ui->editing.line_height, field_height = line + 2 * FIELD_PAD, avatar = PORTRAIT_SIZE * ui->scale;
    int left_height = 5 * (line + GAP + field_height) + line + GAP + avatar;
    bool form_wheel = monitor.accept && CheckCollisionPointRec(ui_mouse_position(), area);
    int content = left_height > area.height ? left_height : (int)area.height;
    form->scroll = limit_int(form->scroll, 0, content - (int)area.height);
    bool menu_open = form->menu != MENU_NONE;
    if (menu_open) monitor.accept = false;
    set_clip(ui, area);
    float half = (area.width - 2 * GAP) / 2;
    Column left = {ui, area.x, area.y - form->scroll, half}, right = {ui, area.x + half + 2 * GAP, area.y - form->scroll, half - GAP};
    Rectangle boxes[MENU_PROMPT + 1] = {0};

    if (agent) locked_text(&left, "Name", agent->name, field_height);
    else field(ui, "Name", &form->name_edit, form->name, sizeof form->name, next_row(&left, "Name", field_height), "Employee name");
    boxes[MENU_PARENT] = next_row(&left, "Reports to", field_height);
    select_box(ui, "Reports to", parent_label(sim, form->parent), boxes[MENU_PARENT], MENU_PARENT, true);
    if (agent) locked_avatar(&left, agent->avatar, avatar);
    else draw_avatars(ui, next_row(&left, "Look", avatar));
    const char *harness = form->harness < MODEL_HARNESS_COUNT ? agent_harnesses[form->harness].label : "No harness CLI found";
    if (agent) locked_text(&left, "Harness", harness, field_height);
    else {
        boxes[MENU_HARNESS] = next_row(&left, "Harness", field_height);
        select_box(ui, "Harness", harness, boxes[MENU_HARNESS], MENU_HARNESS, true);
    }
    boxes[MENU_MODEL] = next_row(&left, "Model", field_height);
    size_t models = model_count();
    select_box(ui, "Model", form->model < models ? model_label(form->model) : "Add models in the clock settings",
               boxes[MENU_MODEL], MENU_MODEL, models > 0);
    draw_thinking(ui, next_row(&left, "Thinking", field_height));

    Rectangle row = next_row(&right, "Auto-compact at", field_height);
    Rectangle threshold = {row.x, row.y, (int)(row.width * 0.36f), row.height};
    field(ui, "Auto-compact at", &form->threshold_edit, form->threshold, sizeof form->threshold, threshold, "Off");
    toggle_box(ui, "Auto-claim to-dos", &form->auto_claim, (Rectangle){threshold.x + threshold.width + 2 * GAP, row.y,
               row.width - threshold.width - 2 * GAP, row.height});
    boxes[MENU_PROMPT] = next_row(&right, "Instructions", field_height);
    select_box(ui, "Preset", "Use a preset...", boxes[MENU_PROMPT], MENU_PROMPT, true);
    right.y -= GAP - 2;
    Rectangle prompt = {right.x, right.y, right.width, (PROMPT_ROWS - 1) * line + FIELD_HEIGHT};
    text_area(ui, "Instructions", &form->prompt_edit, &form->prompt, prompt, "What this agent does");
    right.y += prompt.height + GAP;
    float space = area.y - form->scroll + content - right.y - line;
    Rectangle skill_box = next_row(&right, TextFormat("Skills (%u)", form->skills.count), space);
    draw_skills(ui, skill_box);

    Vector2 mouse = ui_mouse_position();
    if (form_wheel && !menu_open && !CheckCollisionPointRec(mouse, prompt) && !CheckCollisionPointRec(mouse, skill_box))
        form->scroll -= (int)(ui_mouse_wheel() * 2 * line);
    if (monitor.accept && ui_key_pressed(KEY_TAB)) focus_next();
    end_clip(ui, screen);
    info.form = area;
    info.form_scroll = form->scroll;
    draw_bar(ui, area, GAP, (int)area.height, content, &form->scroll);
    if (menu_open) draw_menu(ui, spaces, sim, boxes[form->menu], screen);
}

/* Activity */

static void draw_context(const Office_UI *ui, const Agent_Summary *agent, Rectangle row) {
    char value[80];
    double percent = agent_context_text(value, sizeof value, agent);
    Color color = percent >= CONTEXT_HIGH ? office_theme()->danger_border : percent >= CONTEXT_WARNING ? office_theme()->heading : office_theme()->led;
    int cell = ui->editing.cell_width, label = 8 * cell, value_width = office_ui_columns(value) * cell;
    text(ui, "Context", (Rectangle){row.x, row.y, label, row.height}, office_theme()->muted);
    Rectangle bar = {row.x + label, row.y + row.height / 2 - 4, row.width - label - value_width - 2 * GAP, 8};
    if (bar.width > 0) {
        // Blocks, as on an old terminal.
        int blocks = (int)bar.width / CONTEXT_BLOCK, filled = percent >= 100 ? blocks : (int)(blocks * percent / 100 + 0.5);
        for (int i = 0; i < blocks; ++i)
            DrawRectangle((int)bar.x + i * CONTEXT_BLOCK, (int)bar.y, CONTEXT_BLOCK - 2, (int)bar.height, i < filled ? color : office_theme()->panel);
    }
    text(ui, value, (Rectangle){row.x + row.width - value_width, row.y, value_width, row.height}, office_theme()->text);
}

static bool draw_face(const char *name, Rectangle area) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *agent = &monitor.sim->workers[i].info;
        if (!agent->id || strcmp(agent->name, name) != 0) continue;
        monitor.host->portrait(agent->avatar, area);
        return true;
    }
    return false;
}

static const char *agent_name(uint32_t id) {
    const Office_Worker *worker = office_sim_worker(monitor.sim, id);
    return worker != NULL ? worker->info.name : NULL;
}

static uint32_t agent_desk(uint32_t id) {
    const Office_Worker *worker = office_sim_worker(monitor.sim, id);
    return worker != NULL ? worker->info.desk : 0;
}

/* The conversation looks like the rest of the computer. */
static Office_Chat_Style chat_style(void) {
    const Office_Theme *theme = office_theme();
    return (Office_Chat_Style){
        .text = theme->text, .muted = theme->muted, .strong = theme->heading, .link = theme->border_active,
        .code = theme->screen, .rule = theme->border, .thumb = theme->border,
        .agent_fill = theme->panel, .agent_border = theme->border,
        .user_fill = theme->accent, .user_border = theme->accent_border, .user_text = theme->accent_text, .user_code = theme->screen,
        .field = theme->input, .field_border = theme->border, .field_active = theme->border_active,
        .card = theme->panel, .card_border = theme->accent_border, .card_text = theme->text,
        .card_hover = theme->button, .card_chosen = theme->accent,
        .memo_in = {theme->memo_in, theme->memo_in_border, theme->memo_in_head, theme->memo_in_text},
        .memo_out = {theme->memo_out, theme->memo_out_border, theme->memo_out_head, theme->memo_out_text},
        .work = true, .button = chat_button, .icon = monitor.host->icon, .portrait = draw_face, .agent_name = agent_name,
        .agent_desk = agent_desk,
    };
}

static void draw_activity(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle area) {
    int row = office_ui_button_height(ui), bottom = (int)(area.y + area.height);
    bool enabled = monitor.accept;
    draw_context(ui, agent, (Rectangle){area.x, area.y, area.width, row});
    area.y += row + GAP;

    int input = office_chat_input_height(ui, (int)area.width);
    const char *notice = office_chat_notice() ? office_chat_notice() : monitor.notice;
    int message = notice[0] ? office_ui_wrapped_height(ui, notice, (int)area.width) + GAP : 0;
    Rectangle frame = {area.x, area.y, area.width, bottom - input - GAP - message - area.y};
    int pad = ui->border + FIELD_PAD;
    Rectangle history = {frame.x + pad, frame.y + pad, frame.width - 2 * pad, frame.height - 2 * pad};
    if (history.height > 0) sunken_box(ui, frame, false);
    if (message) office_ui_draw_wrapped(ui, notice, (int)area.x, (int)(frame.y + frame.height) + GAP, (int)area.width, office_theme()->heading);
    office_chat_history_height(ui, (int)history.width);
    office_chat_update(ui, spaces, agent, history, (Rectangle){area.x, bottom - input, area.width, input}, enabled);
}

/* Frame */

static bool tab(const Office_UI *ui, const char *label, Rectangle area, bool active) {
    choice_box(ui, area, active);
    text(ui, label, (Rectangle){area.x + ui->editing.cell_width, area.y, area.width - ui->editing.cell_width, area.height},
         active ? office_theme()->accent_text : office_theme()->text);
    return clicked(label, NULL, area);
}

/* Returns the height. Sets closed if the user closed the computer. */
static float draw_header(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle screen, bool *closed) {
    int line = ui->editing.line_height, cell = ui->editing.cell_width;
    float height = 2 * line, right = screen.x + screen.width, row = office_ui_button_height(ui);
    Rectangle portrait = {screen.x, screen.y, height, height};
    monitor.host->portrait(agent ? agent->avatar : monitor.form.avatar, portrait);
    *closed = button(ui, "X", from_right(ui, &right, screen.y, "X"), true, BUTTON_PLAIN);
    if (agent) {
        static const char *const labels[] = {[PAGE_ACTIVITY] = "Activity", [PAGE_SETTINGS] = "Settings"};
        for (int i = PAGE_SETTINGS; i >= PAGE_ACTIVITY; --i) {
            Rectangle area = from_right(ui, &right, screen.y, labels[i]);
            area.height = row;
            if (tab(ui, labels[i], area, monitor.page == (Page)i)) {
                monitor.page = (Page)i;
                monitor.form.confirm_fire = false;
                say("", true);
            }
        }
    }
    if (agent && agent->away && button(ui, "Return", from_right(ui, &right, screen.y, "Return"), true, BUTTON_PRIMARY))
        command(spaces, (Agent_Request){.command = AGENT_RETURN, .id = agent->id}, "");
    float x = portrait.x + portrait.width + cell, width = right - x;
    if (agent) {
        text(ui, TextFormat("%s, %s", agent->name, office_agent_state(agent)), (Rectangle){x, screen.y, width, line}, office_theme()->heading);
        size_t harness = agent_harness_index(agent->provider);
        const char *setup = TextFormat("%s \u00b7 %s \u00b7 %s", harness < MODEL_HARNESS_COUNT ? agent_harnesses[harness].label : agent->provider,
                                       agent->model, agent_thinking_label(agent->thinking));
        if (agent->away) setup = TextFormat("%s. %s", office_agent_return(agent), agent_away_reason(agent));
        text(ui, !agent->away && agent->failed ? agent_namespaces_status(spaces, monitor.folder, agent->id) : setup,
             (Rectangle){x, screen.y + line, width, line}, agent->failed ? office_theme()->danger_border : office_theme()->muted);
    } else {
        text(ui, "Hire an agent", (Rectangle){x, screen.y, width, height}, office_theme()->heading);
    }
    return height;
}

/* Returns true if the computer must close. */
static bool draw_footer(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle row) {
    Form *form = &monitor.form;
    float left = row.x, right = row.x + row.width;
    const char *message = monitor.notice;
    Color color = monitor.notice_good ? office_theme()->heading : office_theme()->danger_text;
    bool close = false;
    if (!agent) {
        if (button(ui, "Hire", from_right(ui, &right, row.y, "Hire"), true, BUTTON_PRIMARY)) close = submit(spaces, agent);
    } else if (form->confirm_fire) {
        if (button(ui, "Yes, fire", from_right(ui, &right, row.y, "Yes, fire"), true, BUTTON_DANGER_SOLID)) {
            close = command(spaces, (Agent_Request){.command = AGENT_DELETE, .id = agent->id}, "");
            form->confirm_fire = false;
        }
        right -= FIRE_GAP_COLUMNS * ui->editing.cell_width;
        if (button(ui, "Keep", from_right(ui, &right, row.y, "Keep"), true, BUTTON_PLAIN)) form->confirm_fire = false;
        message = TextFormat("Fire %s?", agent->name);
        color = office_theme()->danger_text;
    } else {
        if (button(ui, "Save", from_right(ui, &right, row.y, "Save"), true, BUTTON_PRIMARY)) submit(spaces, agent);
        Rectangle fire = {row.x, row.y, office_ui_button_width(ui, "Fire..."), row.height};
        left += fire.width + 2 * GAP;
        if (button(ui, "Fire...", fire, true, BUTTON_DANGER)) {
            form->confirm_fire = true;
            say("", true);
        }
    }
    if (close) return true;
    text(ui, message, (Rectangle){left, row.y, right - left, row.height}, color);
    return false;
}

/* A line between the parts of the screen. */
static void draw_rule(const Office_UI *ui, Rectangle content, float y) {
    DrawRectangle((int)content.x, (int)y, (int)content.width, ui->border, office_theme()->border);
}

void office_monitor_update(Office_UI *ui, Agent_Namespaces *spaces, const Office_Sim *sim) {
    if (!monitor.desk) return;
    const Office_Worker *worker = monitor.agent ? office_sim_worker(sim, monitor.agent) : NULL;
    // Another agent can delete this one, or hire someone for this desk.
    if (monitor.agent ? worker == NULL : sim->workers[monitor.desk - 1].info.id != 0) {
        office_monitor_save(spaces);
        office_monitor_close();
        return;
    }
    const Agent_Summary *agent = worker ? &worker->info : NULL;
    monitor.sim = sim;
    monitor.accept = !monitor.fresh;
    info.control_count = 0;
    info.agent = monitor.agent;
    if (agent) {
        const Office_Chat_Style style = chat_style();
        office_chat_begin(ui, spaces, &style);
    }

    const char *label = TextFormat("CLANKER PC \u00b7 DESK %u", monitor.desk);
    if (agent) label = TextFormat("%s \u00b7 %s", label, TextToUpper(agent->name));
    Office_UI_Case box = office_ui_case(ui, label,
                                        SCREEN_COLUMNS * ui->editing.cell_width, SCREEN_ROWS * ui->editing.line_height);
    info.area = box.outer;
    bool outside = ui_mouse_pressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(ui_mouse_position(), box.outer);
    // Escape or a click outside closes an open menu first.
    bool closed = monitor.accept && monitor.form.menu == MENU_NONE && (ui_key_pressed(KEY_ESCAPE) || outside);
    Rectangle screen = box.screen, content = {screen.x + GAP, screen.y + GAP, screen.width - 2 * GAP, screen.height - 2 * GAP};
    clip = screen;
    // A menu covers the other controls.
    monitor.accept = monitor.accept && monitor.form.menu == MENU_NONE;
    bool pressed_close;
    bool chatting = agent && monitor.page == PAGE_ACTIVITY;
    float header = draw_header(ui, spaces, agent, content, &pressed_close) + GAP;
    draw_rule(ui, content, content.y + header);
    header += ui->border + GAP;
    // The chat has its own buttons at the bottom.
    float footer = chatting ? 0 : office_ui_button_height(ui), rule = chatting ? 0 : ui->border + 2 * GAP;
    Rectangle bottom = {content.x, content.y + content.height - footer, content.width, footer};
    bool finished = closed || pressed_close;
    if (!chatting) {
        draw_rule(ui, content, bottom.y - GAP - ui->border);
        finished = draw_footer(ui, spaces, agent, bottom) || finished;
    }
    if (finished) {
        office_monitor_save(spaces);
        office_monitor_close();
        return;
    }
    // A command can change the list of agents. The next frame shows it.
    monitor.accept = !monitor.fresh;
    Rectangle body = {content.x, content.y + header, content.width, content.height - header - footer - rule};
    // The header can change the page.
    if (chatting) draw_activity(ui, spaces, agent, body);
    else draw_form(ui, spaces, sim, agent, body, screen);
    if (*ui->editing.notice) {
        say(*ui->editing.notice, false);
        *ui->editing.notice = NULL;
    }
    office_ui_scanlines(ui, screen);
    info.notice = monitor.notice;
    info.prompt_row = monitor.form.prompt_edit.top;
    if (!monitor.notice_good) office_cues_error(monitor.notice);
    monitor.fresh = false;
}
