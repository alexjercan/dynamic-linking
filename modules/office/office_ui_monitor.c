#include "office_ui_monitor.h"

#include "../agent/agent_options.h"
#include "../agent/agent_protocol.h"
#include "../agent/chat_tool.h"
#include "../agent/chat_transcript.h"
#include "../agent/platform.h"
#include "office_tooltip.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

/* Largest size in text cells. */
#define SCREEN_COLUMNS 116
#define SCREEN_ROWS 27
#define DIM_ALPHA 0.6f
#define SCANLINE_ALPHA 0.12f
#define SCANLINE_STEP 3
#define GAP 6
#define FIELD_PAD 4
#define PROMPT_ROWS 5
#define PORTRAIT_SIZE 32
#define LIST_COLUMNS_PERCENT 44 // Width of the lists on the Activity page.
#define TOOLS_PERCENT 62        // Height of the tool list. The rest is for the jobs.
#define REFRESH_SECONDS 0.25
#define DETAIL_LIMIT 32768      // Bytes of output on the screen.
#define CONTEXT_HIGH 90
#define CONTEXT_WARNING 70
#define MENU_ROWS 8

#define CUT_START "(The start of the output is not shown.)\n"
#define CUT_END "\n(The rest of the output is not shown.)"

static const Color bezel = {0xb8, 0xb0, 0x9a, 255}, bezel_shadow = {0x7c, 0x75, 0x65, 255};
static const Color lamp_on = {0x73, 0xc9, 0x36, 255}, failure = {0xf4, 0x38, 0x41, 255};

typedef enum { PAGE_ACTIVITY, PAGE_SETTINGS } Page;
typedef enum { MENU_NONE, MENU_PARENT, MENU_HARNESS, MENU_MODEL, MENU_PROMPT } Menu;
typedef enum { SELECT_NEWEST, SELECT_TOOL, SELECT_JOB } Selection;

typedef struct {
    uint64_t serial;
    size_t at;  // Offset of the record in the transcript.
} Tool_Row;

typedef struct {
    char name[AGENT_NAME_CAP], threshold[AGENT_THRESHOLD_TEXT_CAP], prompt[AGENT_INITIAL_PROMPT_CAP];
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

/* The computer is closed after a reload of the module. */
static struct {
    uint32_t desk, agent, folder;  // A zero desk means closed. A zero agent means hiring.
    const Office_Monitor_Host *host;
    Page page;
    bool accept;  // This frame takes input. False in the frame that opened the computer.
    bool fresh;
    char notice[AGENT_STATUS_CAP];
    bool notice_good;
    Form form;
    /* Activity */
    Aids_String_Builder transcript, delta, detail;
    uint64_t history_end, history_revision;
    bool history_known;
    Aids_Array tools;  // Tool_Row, oldest first.
    double refresh_at;
    Selection selection;
    uint64_t selected;  // Serial of a tool call, or job ID.
    int tool_scroll, job_scroll;
    Editor detail_edit;
} monitor;

/* Choices of the form. Loaded when a computer opens. */
static Model_Catalog catalog;
static const char *unavailable[MODEL_HARNESS_COUNT];
static Agent_Content prompts[AGENT_PROMPT_TEMPLATE_COUNT];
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

static void clear_activity(void) {
    aids_string_builder_free(&monitor.transcript);
    aids_string_builder_free(&monitor.delta);
    aids_string_builder_free(&monitor.detail);
    aids_array_free(&monitor.tools);
}

static void clear_choices(void) {
    for (size_t i = 0; i < AGENT_PROMPT_TEMPLATE_COUNT; ++i) agent_content_clear(&prompts[i]);
    aids_array_free(&user_prompts);
    agent_skills_clear(skills, &skill_count);
}

void office_monitor_close(void) {
    clear_activity();
    clear_choices();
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
    const char *problem = model_catalog_load(&catalog);
    report_first(problem);
    for (size_t i = 0; i < MODEL_HARNESS_COUNT; ++i)
        unavailable[i] = agent_protocol_unavailable(agent_harnesses[i].id, resources);
    problem = agent_user_prompts_load(&user_prompts);
    report_first(problem);
    for (size_t i = 0; i < AGENT_PROMPT_TEMPLATE_COUNT; ++i)
        if (!agent_content_read(resources, agent_prompt_templates[i].id, false, &prompts[i]))
            report_first(TextFormat("Could not load prompt %s.md.", agent_prompt_templates[i].id));
    problem = agent_skills_load(resources, skills, &skill_count);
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
    *form = (Form){.avatar = agent ? agent->avatar : monitor.desk};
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
    memcpy(form->name, agent->name, sizeof form->name);
    form->name_edit.caret = form->name_edit.anchor = strlen(form->name);
    form->parent = agent->parent_id;
    form->auto_claim = agent->auto_claim_todos;
    form->harness = agent_harness_index(agent->provider);
    form->thinking = agent_thinking_index(form->harness, agent->thinking);
    snprintf(form->prompt, sizeof form->prompt, "%s", agent_namespaces_initial_prompt(spaces, monitor.folder, agent->id));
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
    aids_string_builder_init(&monitor.transcript);
    aids_string_builder_init(&monitor.delta);
    aids_string_builder_init(&monitor.detail);
    aids_array_init(&monitor.tools, sizeof(Tool_Row));
    load_choices(host->resources);
    fill_form(spaces, agent->id ? agent : NULL);
}

/* Send a command to the agent manager. The reply of a command does not hold the wanted history. */
static bool command(Agent_Namespaces *spaces, Agent_Request request, const char *done) {
    Agent_Reply reply;
    request.namespace_id = monitor.folder;
    monitor.delta.items.count = 0;
    if (!agent_namespaces_request(spaces, &request, &reply, &monitor.delta)) {
        say("The command ran, but its reply did not fit in memory.", false);
        return false;
    }
    say(reply.ok ? done : reply.status[0] ? reply.status : "The office refused the command.", reply.ok);
    monitor.refresh_at = 0;
    return reply.ok;
}

static bool submit(Agent_Namespaces *spaces) {
    Form *form = &monitor.form;
    Agent_Request request = {
        .command = monitor.agent ? AGENT_EDIT : AGENT_CREATE, .id = monitor.agent,
        .auto_claim_todos = form->auto_claim, .initial_prompt = form->prompt, .skills = &form->skills,
        .set_parent = 1, .parent_id = form->parent, .avatar = form->avatar, .desk = monitor.agent ? 0 : monitor.desk,
    };
    Aids_String_Slice name = aids_string_slice_from_cstr(form->name);
    aids_string_slice_trim(&name);
    if (!name.len) {
        say("Enter a name.", false);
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
    memcpy(request.name, form->name, sizeof request.name);
    const Agent_Harness *harness = &agent_harnesses[form->harness];
    snprintf(request.provider, sizeof request.provider, "%s", harness->id);
    snprintf(request.model, sizeof request.model, "%s", model_id(form->model));
    snprintf(request.thinking, sizeof request.thinking, "%s", harness->levels[form->thinking]);
    return command(spaces, request, monitor.agent ? "Saved." : "");
}

static bool store_history(const Agent_Reply *reply) {
    Aids_Array *text = &monitor.transcript.items;
    size_t kept = text->count ? text->count - 1 : 0;
    if (kept < reply->history_at) return false;
    text->count = reply->history_at;
    if (monitor.delta.items.count &&
        aids_string_builder_append_slice(&monitor.transcript, aids_string_slice_from_parts(
            monitor.delta.items.items, monitor.delta.items.count)) != AIDS_OK) return false;
    static const unsigned char end = '\0';
    return aids_string_builder_append_slice(&monitor.transcript, aids_string_slice_from_parts(&end, 1)) == AIDS_OK;
}

static bool find_tools(void) {
    size_t before = monitor.tools.count;
    monitor.tools.count = 0;
    const char *start = (const char *)monitor.transcript.items.items;
    for (const char *cursor = start; *cursor;) {
        Tool_Row row = {.at = (size_t)(cursor - start)};
        Chat_Message message = chat_next_message(&cursor);
        if (!message.tool_name.len) continue;
        row.serial = message.tool_serial;
        if (aids_array_append(&monitor.tools, &row) != AIDS_OK) return false;
    }
    // Keep the visible rows in place when new calls come in above them.
    if (monitor.tool_scroll > 0 && monitor.tools.count > before) monitor.tool_scroll += (int)(monitor.tools.count - before);
    return true;
}

/* LIST reads the history of an agent. GET would start the CLI of a stopped agent. */
static void read_history(Agent_Namespaces *spaces) {
    if (GetTime() < monitor.refresh_at) return;
    monitor.refresh_at = GetTime() + REFRESH_SECONDS;
    Agent_Request request = {.command = AGENT_LIST, .id = monitor.agent, .namespace_id = monitor.folder};
    if (monitor.history_known) {
        request.history_id = monitor.agent;
        request.history_namespace = monitor.folder;
        request.history_at = monitor.history_end;
        request.history_revision = monitor.history_revision;
    }
    Agent_Reply reply;
    monitor.history_known = agent_namespaces_request(spaces, &request, &reply, &monitor.delta) && reply.ok &&
                            store_history(&reply) && find_tools();
    if (!monitor.history_known) {
        monitor.transcript.items.count = monitor.tools.count = 0;
        say("Could not read the tool calls.", false);
        return;
    }
    monitor.history_end = reply.history_end;
    monitor.history_revision = reply.history_revision;
}

static Chat_Message tool_message(const Tool_Row *row) {
    const char *cursor = (const char *)monitor.transcript.items.items + row->at;
    return chat_next_message(&cursor);
}

static bool add_slice(Aids_String_Slice text) {
    return !text.len || aids_string_builder_append_slice(&monitor.detail, text) == AIDS_OK;
}

static bool add_text(const char *text) {
    return add_slice(aids_string_slice_from_cstr(text));
}

/* Cut long text between two characters, and end it with a zero byte. */
static bool finish_detail(size_t body, bool keep_end) {
    Aids_Array *text = &monitor.detail.items;
    bool ok = true;
    if (text->count - body > DETAIL_LIMIT) {
        unsigned char *bytes = text->items;
        size_t mark = sizeof CUT_START - 1;
        // Remove at least as much as the mark needs.
        size_t cut = keep_end ? text->count - DETAIL_LIMIT + mark : body + DETAIL_LIMIT;
        while (cut < text->count && (bytes[cut] & 0xc0) == 0x80) ++cut;
        if (keep_end) {
            memmove(bytes + body + mark, bytes + cut, text->count - cut);
            memcpy(bytes + body, CUT_START, mark);
            text->count -= cut - body - mark;
        } else {
            text->count = cut;
            ok = add_text(CUT_END);
        }
    }
    static const unsigned char end = '\0';
    return ok && add_slice(aids_string_slice_from_parts(&end, 1));
}

static const char *tool_state(Agent_Tool_State state) {
    switch (state) {
    case AGENT_TOOL_RUNNING: return "running";
    case AGENT_TOOL_COMPLETE: return "done";
    case AGENT_TOOL_FAILED: return "failed";
    case AGENT_TOOL_UNFINISHED: break;
    }
    return "unfinished";
}

static bool describe_tool(const Tool_Row *row) {
    Chat_Message message = tool_message(row);
    Tool_Display display;
    Aids_String_Builder output;
    aids_string_builder_init(&output);
    bool ok = chat_tool_display(message.text, chat_tool_icon(message.tool_name), message.tool_state == AGENT_TOOL_FAILED,
                                &display, &output);
    ok = ok && add_slice(message.tool_name) && add_text(TextFormat(", %s", tool_state(message.tool_state))) &&
         (!display.timed || add_text(TextFormat(", %.1fs", display.seconds))) &&
         (!display.meta[0] || (add_text(", ") && add_text(display.meta))) && add_text("\n") &&
         (!message.preview.len || (add_slice(message.preview) && add_text("\n")));
    size_t body = monitor.detail.items.count;
    ok = ok && (!output.items.count || (add_text("\n") && add_slice(aids_string_slice_from_parts(output.items.items, output.items.count)))) &&
         finish_detail(body, false);
    aids_string_builder_free(&output);
    return ok;
}

static const Background_Job *find_job(const Background_Pool *pool, uint32_t id) {
    const Background_Job *job = pool ? background_first(pool) : NULL;
    while (job && background_job_view(job, 0).id != id) job = background_next(job);
    return job;
}

static bool describe_job(const Background_Job *job) {
    Background_Job_View view = background_job_view(job, platform_monotonic_ms());
    bool ok = add_text(TextFormat("Job #%u, %s", view.id, office_job_state(view.state))) &&
              (!view.has_exit_code || add_text(TextFormat(", exit code %d", view.exit_code))) && add_text("\n") &&
              add_text(view.command) && add_text("\n") && (!view.error || (add_text(view.error) && add_text("\n")));
    size_t body = monitor.detail.items.count;
    return ok && add_text("\n") && (!view.truncated || add_text(CUT_START)) && background_append_output(job, &monitor.detail) &&
           finish_detail(body, true);
}

static const Tool_Row *selected_tool(void) {
    const Tool_Row *rows = (const Tool_Row *)monitor.tools.items;
    if (monitor.selection == SELECT_NEWEST && monitor.tools.count) return &rows[monitor.tools.count - 1];
    for (size_t i = monitor.tools.count; monitor.selection == SELECT_TOOL && i-- > 0;)
        if (rows[i].serial == monitor.selected) return &rows[i];
    return NULL;
}

static const char *detail_text(const Background_Pool *pool) {
    monitor.detail.items.count = 0;
    const Tool_Row *tool = selected_tool();
    const Background_Job *job = monitor.selection == SELECT_JOB ? find_job(pool, (uint32_t)monitor.selected) : NULL;
    if (!tool && !job) {
        monitor.selection = SELECT_NEWEST;
        return monitor.tools.count ? "" : "This agent has not used a tool.";
    }
    if (!(tool ? describe_tool(tool) : describe_job(job))) return "Could not read this output.";
    return (const char *)monitor.detail.items.items;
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
    return inside(area) && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static bool button(const Office_UI *ui, const char *label, Rectangle area, bool enabled) {
    if (enabled) remember(label, NULL, area);
    return office_ui_button(ui, label, area, enabled && monitor.accept) && inside(area);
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

static void text_slice(const Office_UI *ui, Aids_String_Slice value, Rectangle area, Color color) {
    text(ui, TextFormat("%.*s", (int)(value.len > 512 ? 512 : value.len), (const char *)value.str), area, color);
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
    Text_Layout layout = {.rect = {.x = area.x, .height = area.height}};
    remember(name, NULL, area);
    if (monitor.accept) editor_update(&ui->editing, editor, (Text_Buffer){.fixed = value, .capacity = capacity}, &layout,
                                      (int)area.y, (int)area.width, true, false, NULL);
    else editor_layout(&ui->editing, &layout, value, (int)area.y, (int)area.width, false, NULL);
    DrawRectangleRec(area, clanker_gruber.bg);
    DrawRectangleLinesEx(area, 1, editor->focused ? clanker_gruber.accent : clanker_gruber.border);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, &layout, value, placeholder, true);
    editor_free_layout(&layout);
    return editor->focused;
}

/* A text area. Without a capacity, the user can only select and copy the text. */
static void text_area(Office_UI *ui, const char *name, Editor *editor, char *value, const char *read_only,
                      size_t capacity, Rectangle area, const char *placeholder) {
    Text_Layout layout = {.rect.x = area.x, .fixed_multiline_height = (int)area.height};
    int bottom = (int)(area.y + area.height), width = (int)area.width;
    const char *shown = read_only ? read_only : value;
    remember(name, NULL, area);
    Text_Buffer buffer = {.fixed = value, .capacity = capacity, .read_only = read_only, .enter_inserts_newline = true};
    if (monitor.accept) editor_update(&ui->editing, editor, buffer, &layout, bottom, width, true, true, NULL);
    else editor_layout(&ui->editing, &layout, shown, bottom, width, true, NULL);
    DrawRectangleRec(area, clanker_gruber.bg);
    DrawRectangleLinesEx(area, 1, editor->focused && !read_only ? clanker_gruber.accent : clanker_gruber.border);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, &layout, shown, placeholder, true);
    editor_free_layout(&layout);
}

static void scroll_bar(Rectangle area, int first, int visible, int count) {
    if (count <= visible) return;
    float height = area.height * visible / count;
    DrawRectangleRec((Rectangle){area.x + area.width - 3, area.y + (area.height - height) * first / (count - visible), 3, height},
                     clanker_gruber.border);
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
    DrawRectangleRec(area, clanker_gruber.bg);
    DrawRectangleLinesEx(area, 1, open || (enabled && inside(area)) ? clanker_gruber.accent : clanker_gruber.border);
    text(ui, value, (Rectangle){area.x + FIELD_PAD, area.y, area.width - 3 * ui->editing.cell_width, area.height},
         enabled || open ? clanker_gruber.text : clanker_gruber.muted);
    if (enabled || open) text(ui, open ? "^" : "v", (Rectangle){area.x + area.width - 2 * ui->editing.cell_width, area.y,
                                                                ui->editing.cell_width, area.height}, clanker_gruber.muted);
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

/* The bosses that do not make a loop. Zero means nobody. */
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
    if (!id) return "Nobody (Boss)";
    const Office_Worker *worker = office_sim_worker(sim, id);
    return worker ? worker->info.name : "Someone who left. Select again.";
}

#define BUILT_IN_PROMPTS (AGENT_PROMPT_TEMPLATE_COUNT - 1) // The last one is for the Clanker overseer.

static size_t prompt_choices(const Agent_Namespaces *spaces, const Agent_Prompt_Preset **project) {
    size_t count;
    *project = agent_namespaces_presets(spaces, monitor.folder, &count);
    return BUILT_IN_PROMPTS + user_prompts.count + count;
}

static void prompt_choice(const Agent_Prompt_Preset *project, size_t index, const char **name, const char **value) {
    if (index < BUILT_IN_PROMPTS) {
        *name = agent_prompt_templates[index].name;
        *value = prompts[index].text;
        return;
    }
    index -= BUILT_IN_PROMPTS;
    const Agent_Prompt_Preset *preset = index < user_prompts.count ? (const Agent_Prompt_Preset *)user_prompts.items + index
                                                                   : project + (index - user_prompts.count);
    *name = preset->name;
    *value = preset->text;
}

static void choose_prompt(const char *value) {
    Form *form = &monitor.form;
    if (!value) {
        say("Could not load this prompt.", false);
        return;
    }
    snprintf(form->prompt, sizeof form->prompt, "%s", value);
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
    Rectangle popup = {box.x, box.y + box.height, box.width, shown * row_height + 2};
    if (popup.y + popup.height > screen.y + screen.height) popup.y = box.y - popup.height;
    monitor.accept = !monitor.fresh;  // Only the menu takes input.
    clip = popup;
    info.control_count = 0;
    scroll_rows((Rectangle){popup.x, popup.y, popup.width, shown * row_height}, row_height, (int)count, &form->menu_scroll);
    DrawRectangleRec(popup, clanker_gruber.panel);
    size_t picked = count;
    for (size_t i = form->menu_scroll; i < count && (int)i < form->menu_scroll + shown; ++i) {
        Rectangle row = {popup.x + 1, popup.y + 1 + ((int)i - form->menu_scroll) * row_height, popup.width - 2, row_height};
        const char *name = NULL, *value;
        switch (form->menu) {
        case MENU_NONE: break;
        case MENU_PARENT: name = parent_label(sim, parents[i]); break;
        case MENU_HARNESS: name = agent_harnesses[harnesses[i]].label; break;
        case MENU_MODEL: name = model_label(i); break;
        case MENU_PROMPT: prompt_choice(project, i, &name, &value); break;
        }
        bool hover = inside(row);
        if (hover) DrawRectangleRec(row, clanker_gruber.hover);
        text(ui, name, (Rectangle){row.x + FIELD_PAD, row.y, row.width - 2 * FIELD_PAD, row.height},
             hover ? clanker_gruber.accent : clanker_gruber.text);
        if (clicked("Choice", name, row)) picked = i;
    }
    scroll_bar(popup, form->menu_scroll, shown, (int)count);
    DrawRectangleLinesEx(popup, 1, clanker_gruber.accent);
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
    if (monitor.accept && (ui_mouse_pressed(MOUSE_BUTTON_LEFT) || ui_key_pressed(KEY_ESCAPE))) form->menu = MENU_NONE;
}

static void toggle_box(const Office_UI *ui, const char *name, bool *value, Rectangle area) {
    bool hover = inside(area);
    text(ui, TextFormat("[%c] %s", *value ? 'x' : ' ', name), area,
         hover ? clanker_gruber.accent : *value ? clanker_gruber.text : clanker_gruber.muted);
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
    DrawRectangleRec(area, clanker_gruber.bg);
    DrawRectangleLinesEx(area, 1, clanker_gruber.border);
    Rectangle rows = {area.x + FIELD_PAD, area.y + 1, area.width - 2 * FIELD_PAD, area.height - 2};
    int height = ui->editing.line_height, visible = scroll_rows(rows, height, (int)count, &form->skill_scroll);
    if (!count) text(ui, "No skills found", (Rectangle){rows.x, rows.y, rows.width, height}, clanker_gruber.muted);
    const char *toggled = NULL;
    for (size_t i = form->skill_scroll; i < count && (int)i < form->skill_scroll + visible; ++i) {
        Rectangle row = {rows.x, rows.y + ((int)i - form->skill_scroll) * height, rows.width, height};
        bool on = agent_skill_set_has(&form->skills, ids[i]);
        text(ui, TextFormat("[%c] %s%s", on ? 'x' : ' ', ids[i], i < missing ? " (file is missing)" : ""), row,
             i < missing ? failure : inside(row) ? clanker_gruber.accent : on ? clanker_gruber.text : clanker_gruber.muted);
        if (clicked("Skill", ids[i], row)) toggled = ids[i];
    }
    scroll_bar(area, form->skill_scroll, visible, (int)count);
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
        DrawRectangleRec(box, chosen ? clanker_gruber.selected : clanker_gruber.surface);
        monitor.host->portrait(i + 1, box);
        DrawRectangleLinesEx(box, chosen ? ui->border : 1, chosen || inside(box) ? clanker_gruber.accent : clanker_gruber.border);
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
        DrawRectangleRec(box, chosen ? clanker_gruber.selected : clanker_gruber.surface);
        if (chosen || inside(box)) DrawRectangleLinesEx(box, 1, clanker_gruber.accent);
        int width = office_ui_columns(label) * ui->editing.cell_width;
        if (width > box.width) width = (int)box.width;
        text(ui, label, (Rectangle){box.x + (int)(box.width - width) / 2, box.y, width, box.height},
             chosen ? clanker_gruber.accent : clanker_gruber.text);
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
    text(column->ui, label, (Rectangle){column->x, column->y, column->width, line}, clanker_gruber.muted);
    Rectangle area = {column->x, column->y + line, column->width, height};
    column->y += line + height + GAP;
    return area;
}

static void focus_next(void) {
    Form *form = &monitor.form;
    Editor *order[] = {&form->name_edit, &form->threshold_edit, &form->prompt_edit};
    size_t count = sizeof order / sizeof *order, at = count - 1;
    for (size_t i = 0; i < count; ++i) {
        if (order[i]->focused) at = i;
        order[i]->focused = false;
    }
    Editor *next = order[(at + 1) % count];
    next->focused = true;
    next->blink_start = GetTime();
}

/* The same form hires and edits. Only a new agent can choose its harness. */
static void draw_form(Office_UI *ui, const Agent_Namespaces *spaces, const Office_Sim *sim, Rectangle area, Rectangle screen) {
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

    field(ui, "Name", &form->name_edit, form->name, sizeof form->name, next_row(&left, "Name", field_height), "Employee name");
    boxes[MENU_PARENT] = next_row(&left, "Reports to", field_height);
    select_box(ui, "Reports to", parent_label(sim, form->parent), boxes[MENU_PARENT], MENU_PARENT, true);
    draw_avatars(ui, next_row(&left, "Look", avatar));
    boxes[MENU_HARNESS] = next_row(&left, monitor.agent ? "Harness (fire and hire again to change it)" : "Harness", field_height);
    select_box(ui, "Harness", form->harness < MODEL_HARNESS_COUNT ? agent_harnesses[form->harness].label : "No harness CLI found",
               boxes[MENU_HARNESS], MENU_HARNESS, !monitor.agent);
    boxes[MENU_MODEL] = next_row(&left, "Model", field_height);
    size_t models = model_count();
    select_box(ui, "Model", form->model < models ? model_label(form->model) : "Add models in the Clanker settings",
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
    text_area(ui, "Instructions", &form->prompt_edit, form->prompt, NULL, sizeof form->prompt, prompt, "What this agent does");
    right.y += prompt.height + GAP;
    float space = area.y - form->scroll + content - right.y - line;
    Rectangle skill_box = next_row(&right, TextFormat("Skills (%u)", form->skills.count), space);
    draw_skills(ui, skill_box);

    Vector2 mouse = ui_mouse_position();
    if (form_wheel && !menu_open && !CheckCollisionPointRec(mouse, prompt) && !CheckCollisionPointRec(mouse, skill_box))
        form->scroll -= (int)(ui_mouse_wheel() * 2 * line);
    if (monitor.accept && ui_key_pressed(KEY_TAB)) focus_next();
    end_clip(ui, screen);
    scroll_bar(area, form->scroll, (int)area.height, content);
    if (menu_open) draw_menu(ui, spaces, sim, boxes[form->menu], screen);
}

/* Activity */

static void draw_context(const Office_UI *ui, const Agent_Summary *agent, Rectangle row) {
    char value[80];
    double percent = agent_context_text(value, sizeof value, agent);
    Color color = percent >= CONTEXT_HIGH ? failure : percent >= CONTEXT_WARNING ? clanker_gruber.accent : lamp_on;
    int cell = ui->editing.cell_width, label = 8 * cell, value_width = office_ui_columns(value) * cell;
    text(ui, "Context", (Rectangle){row.x, row.y, label, row.height}, clanker_gruber.muted);
    Rectangle bar = {row.x + label, row.y + row.height / 2 - 4, row.width - label - value_width - 2 * GAP, 8};
    if (bar.width > 0) {
        DrawRectangleRec(bar, clanker_gruber.surface);
        // Blocks, as on an old terminal.
        int blocks = (int)bar.width / 8, filled = percent >= 100 ? blocks : (int)(blocks * percent / 100 + 0.5);
        for (int i = 0; i < filled; ++i) DrawRectangle((int)bar.x + i * 8, (int)bar.y, 6, 8, color);
    }
    text(ui, value, (Rectangle){row.x + row.width - value_width, row.y, value_width, row.height}, clanker_gruber.text);
}

static Color tool_color(Agent_Tool_State state) {
    return state == AGENT_TOOL_FAILED ? failure : state == AGENT_TOOL_RUNNING ? clanker_gruber.accent :
           state == AGENT_TOOL_COMPLETE ? lamp_on : clanker_gruber.muted;
}

static void select_detail(Selection selection, uint64_t id) {
    monitor.selection = selection;
    monitor.selected = id;
    monitor.detail_edit = (Editor){0};
}

static Rectangle list_frame(Office_UI *ui, const char *title, Rectangle area) {
    int line = ui->editing.line_height;
    text(ui, title, (Rectangle){area.x, area.y, area.width, line}, clanker_gruber.muted);
    Rectangle box = {area.x, area.y + line, area.width, area.height - line};
    DrawRectangleRec(box, clanker_gruber.bg);
    DrawRectangleLinesEx(box, 1, clanker_gruber.border);
    return (Rectangle){box.x + 2, box.y + 2, box.width - 4, box.height - 4};
}

static void draw_tools(Office_UI *ui, Rectangle area) {
    int count = (int)monitor.tools.count, line = ui->editing.line_height, cell = ui->editing.cell_width;
    Rectangle rows = list_frame(ui, TextFormat("Tool calls (%d), newest first", count), area);
    int visible = scroll_rows(rows, line, count, &monitor.tool_scroll);
    const Tool_Row *selected = selected_tool(), *tools = (const Tool_Row *)monitor.tools.items;
    if (!count) text(ui, "None", (Rectangle){rows.x + GAP, rows.y, rows.width, line}, clanker_gruber.muted);
    for (int i = monitor.tool_scroll; i < count && i < monitor.tool_scroll + visible; ++i) {
        const Tool_Row *tool = &tools[count - 1 - i];
        Chat_Message message = tool_message(tool);
        Rectangle row = {rows.x, rows.y + (i - monitor.tool_scroll) * line, rows.width, line};
        if (tool == selected) DrawRectangleRec(row, clanker_gruber.selected);
        else if (inside(row)) DrawRectangleRec(row, clanker_gruber.hover);
        DrawRectangle((int)row.x + 3, (int)row.y + line / 2 - 3, 6, 6, tool_color(message.tool_state));
        float x = row.x + 2 * cell, end = row.x + row.width - cell;
        int name = office_ui_columns(TextFormat("%.*s", (int)message.tool_name.len, (const char *)message.tool_name.str)) * cell;
        if (name > end - x) name = (int)(end - x);
        text_slice(ui, message.tool_name, (Rectangle){x, row.y, name, line}, clanker_gruber.text);
        x += name + cell;
        if (x < end) text_slice(ui, message.preview, (Rectangle){x, row.y, end - x, line}, clanker_gruber.muted);
        if (clicked("Tool", NULL, row)) select_detail(i == 0 ? SELECT_NEWEST : SELECT_TOOL, tool->serial);
    }
    scroll_bar(rows, monitor.tool_scroll, visible, count);
}

static void draw_jobs(Office_UI *ui, Agent_Namespaces *spaces, const Background_Pool *pool, Rectangle area) {
    const Background_Job *jobs[BACKGROUND_HISTORY_LIMIT];
    int count = 0, line = ui->editing.line_height, cell = ui->editing.cell_width;
    for (const Background_Job *job = pool ? background_first(pool) : NULL; job && count < BACKGROUND_HISTORY_LIMIT; job = background_next(job))
        jobs[count++] = job;
    info.jobs = (size_t)count;
    Rectangle rows = list_frame(ui, TextFormat("Background jobs (%d), newest first", count), area);
    int visible = scroll_rows(rows, line, count, &monitor.job_scroll);
    if (!count) text(ui, "None", (Rectangle){rows.x + GAP, rows.y, rows.width, line}, clanker_gruber.muted);
    int64_t now = platform_monotonic_ms();
    uint32_t act_on = 0;
    bool stop = false;
    for (int i = monitor.job_scroll; i < count && i < monitor.job_scroll + visible; ++i) {
        Background_Job_View job = background_job_view(jobs[count - 1 - i], now);
        Rectangle row = {rows.x, rows.y + (i - monitor.job_scroll) * line, rows.width, line};
        bool active = job.state < BACKGROUND_DONE;
        if (monitor.selection == SELECT_JOB && monitor.selected == job.id) DrawRectangleRec(row, clanker_gruber.selected);
        else if (inside(row)) DrawRectangleRec(row, clanker_gruber.hover);
        Color color = active ? clanker_gruber.accent : job.state == BACKGROUND_DONE && !(job.has_exit_code && job.exit_code) ? lamp_on : failure;
        DrawRectangle((int)row.x + 3, (int)row.y + line / 2 - 3, 6, 6, color);
        const char *label = active ? "Stop" : "Remove";
        int width = (office_ui_columns(label) + 1) * cell;
        Rectangle action = {row.x + row.width - width - cell, row.y, width, line};
        bool can_act = !active || job.state == BACKGROUND_RUNNING;
        int64_t seconds = job.duration_ms > 0 ? job.duration_ms / 1000 : 0;
        text(ui, TextFormat("#%u %s %" PRId64 "s  %s", job.id, office_job_state(job.state), seconds, job.command),
             (Rectangle){row.x + 2 * cell, row.y, action.x - row.x - 3 * cell, line}, clanker_gruber.text);
        if (can_act) {
            text(ui, label, action, inside(action) ? clanker_gruber.accent : clanker_gruber.muted);
            if (clicked(active ? "Stop job" : "Remove job", NULL, action)) {
                act_on = job.id;
                stop = active;
            }
        }
        if (!act_on && clicked("Job", NULL, (Rectangle){row.x, row.y, action.x - row.x - 1, row.height}))
            select_detail(SELECT_JOB, job.id);
    }
    scroll_bar(rows, monitor.job_scroll, visible, count);
    // The rows point into the pool, so change it after the last one.
    if (act_on) {
        const char *error = agent_namespaces_background_action(spaces, monitor.folder, monitor.agent, act_on, stop);
        say(error ? error : "", !error);
    }
}

static void draw_activity(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle area) {
    int line = ui->editing.line_height;
    draw_context(ui, agent, (Rectangle){area.x, area.y, area.width, line});
    area.y += line + GAP;
    area.height -= line + GAP;
    Rectangle left = {area.x, area.y, (int)(area.width * LIST_COLUMNS_PERCENT / 100), area.height};
    Rectangle tools = {left.x, left.y, left.width, (int)(left.height * TOOLS_PERCENT / 100)};
    draw_tools(ui, tools);
    draw_jobs(ui, spaces, agent_namespaces_background(spaces, monitor.folder, monitor.agent),
              (Rectangle){left.x, tools.y + tools.height + GAP, left.width, left.height - tools.height - GAP});
    // Read the pool again, because a button can remove a job.
    const char *detail = detail_text(agent_namespaces_background(spaces, monitor.folder, monitor.agent));
    float x = left.x + left.width + GAP;
    text(ui, monitor.selection == SELECT_NEWEST ? "Details of the newest call" : "Details", (Rectangle){x, area.y, area.x + area.width - x, line},
         clanker_gruber.muted);
    // The text can become shorter while a part of it is selected.
    size_t length = strlen(detail);
    if (monitor.detail_edit.caret > length || monitor.detail_edit.anchor > length) monitor.detail_edit = (Editor){0};
    text_area(ui, "Details", &monitor.detail_edit, NULL, detail, 0,
              (Rectangle){x, area.y + line, area.x + area.width - x, area.height - line}, "");
    info.detail = detail;
    info.tools = monitor.tools.count;
}

/* Frame */

static Rectangle draw_case(const Office_UI *ui) {
    int rim = 5 * ui->border, cell = ui->editing.cell_width, line = ui->editing.line_height;
    int chin = line + 2 * ui->border;
    float width = GetScreenWidth() - 2 * OFFICE_UI_MARGIN, height = GetScreenHeight() - 2 * OFFICE_UI_MARGIN;
    if (width > SCREEN_COLUMNS * cell + 2 * rim) width = SCREEN_COLUMNS * cell + 2 * rim;
    if (height > SCREEN_ROWS * line + rim + chin) height = SCREEN_ROWS * line + rim + chin;
    Rectangle outer = {(int)(GetScreenWidth() - width) / 2, (int)(GetScreenHeight() - height) / 2, width, height};
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, DIM_ALPHA));
    office_ui_panel(ui, outer, bezel_shadow);
    DrawRectangleRec((Rectangle){outer.x + ui->border, outer.y + ui->border, width - 2 * ui->border, height - 2 * ui->border}, bezel);
    Rectangle screen = {outer.x + rim, outer.y + rim, width - 2 * rim, height - rim - chin};
    DrawRectangleRec((Rectangle){screen.x - ui->border, screen.y - ui->border, screen.width + 2 * ui->border, screen.height + 2 * ui->border},
                     bezel_shadow);
    DrawRectangleRec(screen, clanker_gruber.panel);
    int middle = (int)(outer.y + height - (chin + ui->border) / 2);
    office_ui_text(ui, TextFormat("CLANKER PC  DESK %u", monitor.desk), (int)screen.x, middle - line / 2, SCREEN_COLUMNS, bezel_shadow);
    DrawRectangle((int)(screen.x + screen.width) - 4 * ui->border, middle - ui->border, 4 * ui->border, 2 * ui->border, lamp_on);
    info.area = outer;
    return screen;
}

static bool tab(const Office_UI *ui, const char *label, Rectangle area, bool active) {
    bool hover = inside(area);
    if (active || hover) DrawRectangleRec(area, active ? clanker_gruber.selected : clanker_gruber.hover);
    text(ui, label, (Rectangle){area.x + ui->editing.cell_width, area.y, area.width - ui->editing.cell_width, area.height},
         active ? clanker_gruber.accent : clanker_gruber.text);
    return clicked(label, NULL, area);
}

/* Returns the height. Sets closed if the user closed the computer. */
static float draw_header(Office_UI *ui, const Agent_Summary *agent, Rectangle screen, bool *closed) {
    int line = ui->editing.line_height, cell = ui->editing.cell_width;
    float height = 2 * line, right = screen.x + screen.width, row = office_ui_button_height(ui);
    Rectangle portrait = {screen.x, screen.y, height, height};
    monitor.host->portrait(monitor.form.avatar, portrait);
    *closed = button(ui, "X", from_right(ui, &right, screen.y, "X"), true);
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
    float x = portrait.x + portrait.width + cell, width = right - x;
    if (agent) {
        text(ui, TextFormat("%s, %s", agent->name, office_agent_state(agent)), (Rectangle){x, screen.y, width, line}, clanker_gruber.accent);
        size_t harness = agent_harness_index(agent->provider);
        text(ui, TextFormat("%s, %s, %s", harness < MODEL_HARNESS_COUNT ? agent_harnesses[harness].label : agent->provider,
                            agent->model, agent_thinking_label(agent->thinking)),
             (Rectangle){x, screen.y + line, width, line}, clanker_gruber.muted);
    } else {
        text(ui, "Hire an agent", (Rectangle){x, screen.y, width, line}, clanker_gruber.accent);
        text(ui, TextFormat("Desk %u is free", monitor.desk), (Rectangle){x, screen.y + line, width, line}, clanker_gruber.muted);
    }
    return height;
}

static size_t agents_below(const Office_Sim *sim, uint32_t agent) {
    size_t count = 0;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        uint32_t id = sim->workers[i].info.id;
        count += id && id != agent && reports_to(sim, id, agent);
    }
    return count;
}

/* Returns true if the computer must close. */
static bool draw_footer(Office_UI *ui, Agent_Namespaces *spaces, const Office_Sim *sim, const Agent_Summary *agent, Rectangle row) {
    Form *form = &monitor.form;
    float right = row.x + row.width;
    const char *message = monitor.notice;
    Color color = monitor.notice_good ? lamp_on : failure;
    bool close = false;
    if (!agent) {
        if (button(ui, "Hire", from_right(ui, &right, row.y, "Hire"), true)) close = submit(spaces);
    } else if (monitor.page == PAGE_ACTIVITY) {
        bool busy = agent->busy == AGENT_ACTIVE || agent->busy == AGENT_REDIRECTING;
        if (button(ui, "Cancel turn", from_right(ui, &right, row.y, "Cancel turn"), busy))
            command(spaces, (Agent_Request){.command = AGENT_CANCEL, .id = agent->id}, "");
    } else if (form->confirm_fire) {
        size_t below = agents_below(sim, agent->id);
        if (button(ui, "Yes, fire", from_right(ui, &right, row.y, "Yes, fire"), true)) {
            close = command(spaces, (Agent_Request){.command = AGENT_DELETE, .id = agent->id}, "");
            form->confirm_fire = false;
        }
        if (button(ui, "Keep", from_right(ui, &right, row.y, "Keep"), true)) form->confirm_fire = false;
        message = !below ? TextFormat("Fire %s? This deletes its chat.", agent->name) :
                  TextFormat("Fire %s and %zu agent%s below it? This deletes their chats.", agent->name, below, below == 1 ? "" : "s");
        color = failure;
    } else {
        if (button(ui, "Save", from_right(ui, &right, row.y, "Save"), true)) submit(spaces);
        Rectangle fire = from_right(ui, &right, row.y, "Fire...");
        if (button(ui, "Fire...", fire, true)) {
            form->confirm_fire = true;
            say("", true);
        }
        DrawRectangleLinesEx(fire, 1, failure);
    }
    if (close) return true;
    text(ui, message, (Rectangle){row.x, row.y, right - row.x, row.height}, color);
    return false;
}

void office_monitor_update(Office_UI *ui, Agent_Namespaces *spaces, const Office_Sim *sim) {
    if (!monitor.desk) return;
    const Office_Worker *worker = monitor.agent ? office_sim_worker(sim, monitor.agent) : NULL;
    // Another agent can delete this one, or hire someone for this desk.
    if (monitor.agent ? worker == NULL : sim->workers[monitor.desk - 1].info.id != 0) {
        office_monitor_close();
        return;
    }
    const Agent_Summary *agent = worker ? &worker->info : NULL;
    monitor.accept = !monitor.fresh;
    info.control_count = info.tools = info.jobs = 0;
    info.agent = monitor.agent;
    info.detail = "";
    if (agent) read_history(spaces);
    // Escape closes an open menu first.
    bool closed = monitor.accept && monitor.form.menu == MENU_NONE && ui_key_pressed(KEY_ESCAPE);

    Rectangle screen = draw_case(ui), content = {screen.x + GAP, screen.y + GAP, screen.width - 2 * GAP, screen.height - 2 * GAP};
    clip = screen;
    // A menu covers the other controls.
    monitor.accept = monitor.accept && monitor.form.menu == MENU_NONE;
    bool pressed_close;
    float header = draw_header(ui, agent, content, &pressed_close) + GAP, footer = office_ui_button_height(ui);
    Rectangle bottom = {content.x, content.y + content.height - footer, content.width, footer};
    if (draw_footer(ui, spaces, sim, agent, bottom) || closed || pressed_close) {
        office_monitor_close();
        return;
    }
    // A command can change the list of agents. The next frame shows it.
    monitor.accept = !monitor.fresh;
    Rectangle body = {content.x, content.y + header, content.width, content.height - header - footer - GAP};
    if (agent && monitor.page == PAGE_ACTIVITY) draw_activity(ui, spaces, agent, body);
    else draw_form(ui, spaces, sim, body, screen);
    if (*ui->editing.notice) {
        say(*ui->editing.notice, false);
        *ui->editing.notice = NULL;
    }
    for (int y = (int)screen.y; y < screen.y + screen.height; y += SCANLINE_STEP)
        DrawRectangle((int)screen.x, y, (int)screen.width, 1, Fade(BLACK, SCANLINE_ALPHA));
    info.notice = monitor.notice;
    monitor.fresh = false;
}

uint32_t office_monitor_hire_button(const Office_UI *ui, const Office_Sim *sim, bool enabled, Rectangle *area) {
    static const char label[] = "+ Hire";
    uint32_t desk = 0;
    for (uint32_t i = OFFICE_DESK_COUNT; i > 0; --i)
        if (!sim->workers[i - 1].info.id) desk = i;
    *area = (Rectangle){OFFICE_UI_MARGIN, OFFICE_UI_MARGIN, office_ui_button_width(ui, label), office_ui_button_height(ui)};
    return office_ui_button(ui, label, *area, enabled && desk) ? desk : 0;
}
