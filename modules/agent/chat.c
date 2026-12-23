#define _POSIX_C_SOURCE 200809L

#include "../../src/module.h"
#include "../../src/ui.h"
#include "agent_background.h"
#include "agent_manager.h"
#include "agent_protocol.h"
#include "agent_todo.h"
#include "chat.h"
#include "chat_editor.h"
#include "state_writer.h"
#include "chat_settings.h"
#include "chat_file.h"
#include "chat_markdown.h"
#include "chat_tool.h"
#include "chat_video.h"
#include "platform.h"
#include "voice_capture.h"

#include <inttypes.h>
#include <glib.h>
#include <json-c/json.h>
#include <limits.h>
#include <math.h>
#include <raylib.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHAT_MARGIN 18
#define COMPACT_MARGIN 12
#define COMPACT_WIDTH 700
#define NARROW_WIDTH 520
#define STATUS_GAP 6
#define BUBBLE_PADDING 10
#define MESSAGE_COPY_SIZE 26
#define MESSAGE_COPY_INSET 6
#define MESSAGE_COPY_FEEDBACK_SECONDS 1.5
#define BUBBLE_GAP 8
#define FILE_CHIP_HEIGHT 30
#define FILE_CHIP_GAP 6
#define FILE_CHIP_PAD 8
#define FILE_HEADER_HEIGHT 30
#define FILE_IMAGE_HEIGHT 420
#define FILE_TEXT_HEIGHT 220
#define FILE_VIDEO_HEIGHT 56
#define FILE_VIDEO_CONTROLS 36
#define FILE_ACTION_WIDTH 26
#define FILE_ICON_SIZE 16
#define FILE_PREVIEW_PENDING "Loading preview..."
#define TOOL_ROW_HEIGHT 30
#define TOOL_ICON_SLOT 24
#define TOOL_ROW_PAD 8
#define BTW_PREVIEW_LIMIT 512u // Bytes. A row shows one line.
#define TOOL_DETAILS_PAD 6
#define TOOL_DIFF_NUMBER_CELLS 6
#define TOOL_DIFF_SIGN_CELLS 2
#define TOOL_SPINNER_PERIOD 1.1
#define TRANSCRIPT_SCROLL_STEP 48
#define TRANSCRIPT_SCROLLBAR_WIDTH 4
#define TRANSCRIPT_THUMB_MIN 24
#define TRANSCRIPT_RESUME_WIDTH 242
#define TRANSCRIPT_RESUME_HEIGHT 34
#define TRANSCRIPT_RESUME_MARGIN 10
#define SIDEBAR_WIDTH 360
#define COMPACT_SIDEBAR_WIDTH 280
#define NARROW_SIDEBAR_WIDTH 220
#define SIDEBAR_PADDING 12
#define SIDEBAR_ROW_HEIGHT 36
#define SIDEBAR_DOTS_WIDTH 21
#define SIDEBAR_DOTS_HEIGHT 26
#define SIDEBAR_DOTS_INSET 8
#define SIDEBAR_FOLDER_INDENT 16
#define SIDEBAR_TREE_STEP 18
#define SIDEBAR_TREE_STEP_NARROW 12
#define SIDEBAR_CHEVRON_WIDTH 23
#define SIDEBAR_CHEVRON_GAP 6
#define SIDEBAR_TREE_MIN_CONTENT 124
#define FOLDER_PICKER_ROW_HEIGHT 30
#define FOLDER_PICKER_MAX_ROWS 10
#define QUESTION_ROW_HEIGHT 27
#define QUESTION_PAD 8
#define QUESTION_BUTTON_WIDTH 74
#define QUESTION_TEXT_ROWS 4
#define SIDEBAR_ROW_GAP 3
#define SIDEBAR_DRAG_THRESHOLD 6.0f // Pointer travel in px that turns a held press into a drag.
#define SIDEBAR_DRAG_LINE 2
#define SIDEBAR_DRAG_SCROLL_SECONDS 0.08
#define SIDEBAR_SLOT_LIMIT 256
#define MENU_WIDTH 31
#define MENU_HEIGHT 28
#define TOOLTIP_WIDTH 320
#define COMPACT_TOOLTIP_WIDTH 250
#define NARROW_TOOLTIP_WIDTH 190
#define COMPOSER_GAP 8
#define COMPOSER_ICON_WIDTH 30
#define COMPOSER_BUTTON_SIZE 26
#define COMPOSER_STOP_ICON_SIZE 10
enum {
    CHAT_TEXT_SIZE = 17,
    SMALL_TEXT_SIZE = CHAT_TEXT_SIZE,
    LABEL_SIZE = 19,
    BUTTON_TEXT_SIZE = LABEL_SIZE,
    SIDEBAR_TITLE_SIZE = 23,
    CLOSE_ICON_SIZE = 26,
};
#define METADATA_SIZE CHAT_TEXT_SIZE
#define CONTEXT_SIZE CHAT_TEXT_SIZE
#define DIALOG_WIDTH 450
#define AGENT_DIALOG_WIDTH 650
#define SKILL_PICKER_WIDTH 460
#define DIALOG_PADDING 18
#define DIALOG_LABEL_SIZE SMALL_TEXT_SIZE
#define DIALOG_ROW_HEIGHT 42
#define SKILL_ROW_HEIGHT 26
#define SKILLS_HEADER_HEIGHT 34
#define SKILL_RESULT_HEIGHT 42
#define COMPACT_THRESHOLD_TEXT_CAP 16
#define TOKENS_PER_K 1000u
#define TOKENS_PER_M 1000000u
#define SETTINGS_WIDTH 640
#define SETTINGS_BUTTON_HEIGHT 39
#define SETTINGS_GAP 8
#define SETTINGS_CARD_PADDING 14
#define SETTINGS_QUOTA_HEIGHT 40
#define QUEUED_LABEL_HEIGHT (SMALL_TEXT_SIZE + 6)
#define BASE_LINE_HEIGHT (CHAT_TEXT_SIZE + 7)
#define BASE_WINDOW_WIDTH 960.0f
#define MIN_UI_SCALE 0.8f
#define MAX_UI_SCALE 1.4f
#define REFRESH_SECONDS 0.25
#define UNSENT_SEPARATOR "\n\n"
#define DRAFT_SAVE_SECONDS 0.5
#define DRAFT_SAVE_FAILED "Could not save the draft."
#define DRAFT_LOAD_FAILED "Could not load the saved draft."
#define OPENING_STATUS_FORMAT "Waiting for %s"
#define CONTROL_FADE_RATE 12.0f
#define PROVIDER_ERROR_HTTP_PREFIX "HTTP "
#define PROVIDER_ERROR_BODY_PREFIX ": "
#define PROVIDER_ERROR_CODE_KEY "code"

// Palette: https://github.com/blazkowolf/gruber-darker.nvim

static Agent_Namespaces *manager;
static bool tried_manager;
// The manager owns the registry and transcripts. The UI cache is disposable.
static Agent_Reply view;
static bool provider_error_expanded;
static uint32_t question_draft_id, question_page, question_cursor;
static int question_text_top;
typedef struct {
    uint32_t choices;
    Aids_String_Builder text;
} Question_Draft;
static Question_Draft question_answers[AGENT_QUESTION_LIMIT];
static Aids_String_Builder transcript = {.items.item_size = 1};
static Aids_String_Builder history_delta = {.items.item_size = 1};
// SIZE_MAX means the layout matches the transcript.
static size_t transcript_dirty_at;
typedef struct {
    uint64_t serial;
    size_t latest, latest_running, count, timed;
    double seconds;
    Agent_Tool_State state;
    bool expanded, observed;
} Tool_Group;

typedef struct {
    size_t byte, end, glyph_at, glyph_count, tool_at, tool_len;
    struct json_object *payload;
    int y, height, markdown_rows;
    enum { TRANSCRIPT_TEXT, TRANSCRIPT_GROUP, TRANSCRIPT_TOOL, TRANSCRIPT_BACKGROUND, TRANSCRIPT_FILES, TRANSCRIPT_BTW } kind;
    union {
        Tool_Group group;
        struct { size_t header; Tool_Display display; } call;
    };
} Transcript_Row;
typedef struct { size_t byte, end, anchor, caret; bool dragging; } Message_Selection;
static Message_Selection message_selection;
typedef struct { size_t byte; int selected, scroll; } File_Row_State;
static Aids_Array file_states = {.item_size = sizeof(File_Row_State)};
static Aids_Array file_scroll_areas = {.item_size = sizeof(Rectangle)};
static char enlarged_file[PATH_MAX];
static int enlarged_file_scroll;

static void close_enlarged_file(void);
static struct { char text[PATH_MAX]; int x, y; } file_tip;
static Aids_Array transcript_rows = {.item_size = sizeof(Transcript_Row)};
static Aids_String_Builder fitted_text = {.items.item_size = 1};
static Aids_Array transcript_glyphs = {.item_size = sizeof(Markdown_Glyph)};
static Aids_String_Builder transcript_tool_text = {.items.item_size = 1};
static int transcript_layout_width, transcript_height;
static const char *registry_notice;
static const char *notice;
static Editor_Context editing = {.notice = &notice};
static char action_status[AGENT_STATUS_CAP];
static double next_refresh;
static Agent_Request queued;
static Voice_Capture voice;
static uint32_t voice_question_id, voice_question_page;
static char voice_notice[AGENT_STATUS_CAP];

static Aids_String_Builder draft;
static void free_composer_layouts(void);
static bool flush_draft(void);

static Editor draft_edit = {.focused = true};
static Editor question_edit;
enum { TEMPLATE_NONE, TEMPLATE_CUSTOM, TEMPLATE_FIRST };
static Agent_Content builtin_prompts[AGENT_PROMPT_TEMPLATE_COUNT];
static Aids_Array user_prompts = {.item_size = sizeof(Agent_Prompt_Preset)};
static const char *user_prompts_error;
static char builtin_prompt_error[AGENT_STATUS_CAP];
static Agent_Skill skill_catalog[AGENT_SKILL_LIMIT];
static size_t skill_catalog_count;
static char editor_content_error[AGENT_STATUS_CAP];
static struct {
    bool open, confirm_delete, auto_claim_todos, skill_picker;
    uint32_t id, namespace_id;
    Agent_Skill_Set skills;
    int body_scroll, skill_scroll;
    size_t harness, model, thinking, menu_cursor, template_choice;
    enum { NO_MENU, HARNESS_MENU, MODEL_MENU, TEMPLATE_MENU } menu;
    char name[AGENT_NAME_CAP];
    char compact_threshold[COMPACT_THRESHOLD_TEXT_CAP];
    char existing_model[AGENT_MODEL_CAP];
    char initial_prompt[AGENT_INITIAL_PROMPT_CAP];
    char preset_name[AGENT_NAME_CAP];
    char skill_search[AGENT_NAME_CAP];
    size_t existing_harness;
    Editor name_edit, threshold_edit, prompt_edit, preset_name_edit, skill_search_edit;
} agent_editor;
static Chat_Settings settings;
static struct {
    bool open;
    enum { SETTINGS_HEALTH, SETTINGS_DICTATION, SETTINGS_MODELS } page;
    int scroll, overview_scroll, card_focus;
    struct {
        Voice_Settings draft;
        Editor fields[3];
        const char *save_error;
    } voice;
    struct {
        Model_Harness harness;
        Catalog_Model draft;
        Editor id_edit, label_edit;
        const char *error;
    } models;
} settings_view;
static struct {
    char *path;
    FilePathList files;
    unsigned int count;
    int top, selected;
} folder_picker;

static void close_folder_picker(void) {
    if (!folder_picker.path) return;
    UnloadDirectoryFiles(folder_picker.files);
    free(folder_picker.path);
    memset(&folder_picker, 0, sizeof folder_picker);
}

static struct {
    uint32_t id;
    bool confirm_close;
    Editor path;
} project_editor;

typedef struct {
    uint32_t id;
    int scroll;
} Job_Details;

typedef struct {
    uint32_t ns, agent;
    bool collapsed;
    int scroll;
    Job_Details details[BACKGROUND_HISTORY_LIMIT];
} Job_Panel;

static Aids_Array job_panels = {.item_size = sizeof(Job_Panel)};
static struct { uint32_t ns, agent, job; } job_confirm;
static struct { uint32_t ns, agent, job; bool stop; } job_action;

typedef enum { TODO_DIALOG_NONE, TODO_DIALOG_FORM, TODO_DIALOG_DELETE } Todo_Dialog;
static struct {
    Todo_Dialog mode;
    uint32_t ns, id, parent, assigned;
    Todo_Status status;
    Todo original;
    bool assign_open, status_open;
    int scroll;
    Editor title_edit, description_edit;
    char title[TODO_TITLE_MAX + 1], description[TODO_DESCRIPTION_MAX + 1];
    char error[AGENT_STATUS_CAP], delete_error[AGENT_STATUS_CAP];
} todo_editor;
static struct { uint32_t ns; Todo_Change change; bool from_dialog; } todo_action;

static bool chat_modal_open(void) {
    return agent_editor.open || settings_view.open || folder_picker.path || enlarged_file[0] ||
           project_editor.id || job_confirm.job || todo_editor.mode;
}

static const Agent_Summary *agent_summary(uint32_t id) {
    for (size_t i = 0; i < view.count; ++i) {
        if (view.agents[i].id == id) return &view.agents[i];
    }
    return NULL;
}

static const Agent_Summary *selected_agent(void) {
    static const Agent_Summary none;
    const Agent_Summary *agent = agent_summary(view.id);
    return agent ? agent : &none;
}
static bool sidebar_open = true;
static int sidebar_top;
static struct {
    int offset;
    float grab;
    bool detached, dragging, over_resume;
} transcript_scroll;

static void follow_transcript(void) {
    transcript_scroll.offset = 0;
    transcript_scroll.detached = transcript_scroll.dragging = false;
}

static bool all_tools_open;
static uint64_t tool_override;
static Aids_Array group_overrides = {.item_size = sizeof(uint64_t)};
static const Color tool_accent = {0x9b, 0xd1, 0x9f, 255};
static const Color tool_rule = {0x38, 0x38, 0x38, 255};
static const Color tool_hover = {0x2b, 0x2b, 0x2b, 255};
static const Color error_color = {0xf4, 0x38, 0x41, 255};
static Font chat_fonts[CLOSE_ICON_SIZE + 1];
static const int chat_font_sizes[] = {
    CHAT_TEXT_SIZE, LABEL_SIZE, SIDEBAR_TITLE_SIZE, CLOSE_ICON_SIZE,
};
static bool tried_font, font_ready, shut_down;
static const char *chat_resources = ".";
static int host_bottom_inset = CLANKER_STATUS_HEIGHT;
static float ui_scale;
static int chat_width, chat_margin;
static int sidebar_width;
static bool over_message, over_control;
static struct { size_t byte; double until; } copied_message;

static bool load_chat_fonts(void) {
    if (tried_font) return font_ready;
    tried_font = true;
    char path[PATH_MAX];
    int len = snprintf(path, sizeof path, "%s/%s", chat_resources, CLANKER_FONT_PATH);
    if (len < 0 || (size_t)len >= sizeof path) {
        TraceLog(LOG_ERROR, "Chat font path is too long");
        return false;
    }
    // Rasterize each size directly instead of shrinking a large glyph atlas.
    for (size_t i = 0; i < sizeof chat_font_sizes / sizeof chat_font_sizes[0]; ++i) {
        int size = chat_font_sizes[i];
        Font font;
        if (!clanker_load_ui_font(&font, size, path)) return false;
        SetTextureFilter(font.texture, TEXTURE_FILTER_POINT);
        chat_fonts[size] = font;
    }
    font_ready = true;
    return true;
}

static int ui(int pixels) {
    return (int)(pixels * ui_scale + 0.5f);
}

static int chat_cell_advance(Font font) {
    // Match DrawTextEx with zero spacing, as used for tool titles.
    return (int)MeasureTextEx(font, "M", CHAT_TEXT_SIZE, 0).x;
}

static void layout_chat(void) {
    ui_scale = (float)GetScreenWidth() / BASE_WINDOW_WIDTH;
    if (ui_scale < MIN_UI_SCALE) ui_scale = MIN_UI_SCALE;
    if (ui_scale > MAX_UI_SCALE) ui_scale = MAX_UI_SCALE;
    int width = GetScreenWidth();
    chat_margin = width <= COMPACT_WIDTH ? COMPACT_MARGIN : CHAT_MARGIN;
    sidebar_width = width <= NARROW_WIDTH ? NARROW_SIDEBAR_WIDTH :
                    width <= COMPACT_WIDTH ? COMPACT_SIDEBAR_WIDTH : SIDEBAR_WIDTH;
    chat_width = width - 2 * chat_margin - (sidebar_open ? sidebar_width : 0);
    editing.line_height = BASE_LINE_HEIGHT;
    editing.cell_width = chat_cell_advance(chat_fonts[CHAT_TEXT_SIZE]);
}

static void draw_text(const char *text, int x, int y, Color color) {
    DrawTextEx(chat_fonts[CHAT_TEXT_SIZE], text, (Vector2){x, y}, CHAT_TEXT_SIZE, 0, color);
}

#define COUNT_OF(array) (sizeof (array) / sizeof (array)[0])
#define HARNESS(id, label, provider, levels) \
    {id, label, provider, {levels}, COUNT_OF(((const char *[]){levels}))}

typedef struct {
    const char *id, *label;
} Model_Option;

static const struct {
    const char *id, *label, *model_provider;
    const char *levels[AGENT_THINKING_LEVEL_LIMIT];
    size_t level_count;
} harnesses[MODEL_HARNESS_COUNT] = {
    [MODEL_HARNESS_PI] = HARNESS(AGENT_PROVIDER_PI, "Pi", NULL, AGENT_PI_THINKING_LEVELS),
    [MODEL_HARNESS_CLAUDE] = HARNESS(AGENT_PROVIDER_CLAUDE, "Claude Code", AGENT_MODEL_PROVIDER_CLAUDE,
                                    AGENT_CLAUDE_THINKING_LEVELS),
    [MODEL_HARNESS_AGY] = HARNESS(AGENT_PROVIDER_AGY, "AGY", AGENT_MODEL_PROVIDER_AGY, AGENT_AGY_THINKING_LEVELS),
    [MODEL_HARNESS_CODEX] = HARNESS(AGENT_PROVIDER_CODEX, "Codex", AGENT_MODEL_PROVIDER_CODEX, AGENT_CODEX_THINKING_LEVELS),
    [MODEL_HARNESS_COPILOT] = HARNESS(AGENT_PROVIDER_COPILOT, "GitHub Copilot", AGENT_MODEL_PROVIDER_COPILOT,
                                     AGENT_COPILOT_THINKING_LEVELS),
};

static const char *harness_unavailable[COUNT_OF(harnesses)];
static size_t available_harnesses[COUNT_OF(harnesses)], available_harness_count;

typedef struct {
    Aids_String_Slice provider;
    const char *model;
} Model_Info;

static size_t harness_index(const char *id) {
    for (size_t i = 0; i < COUNT_OF(harnesses); ++i) {
        if (strcmp(harnesses[i].id, id) == 0) return i;
    }
    return COUNT_OF(harnesses);
}

static void check_harnesses(void) {
    available_harness_count = 0;
    for (size_t i = 0; i < COUNT_OF(harnesses); ++i) {
        harness_unavailable[i] = agent_protocol_unavailable(harnesses[i].id, chat_resources);
        if (!harness_unavailable[i]) available_harnesses[available_harness_count++] = i;
    }
}

static Model_Info model_info(const Agent_Summary *agent) {
    if (strcmp(agent->provider, AGENT_PROVIDER_PI) == 0) {
        const char *slash = strchr(agent->model, AGENT_PI_MODEL_SEPARATOR);
        if (slash) return (Model_Info){
            aids_string_slice_from_parts((const unsigned char *)agent->model,
                                         (size_t)(slash - agent->model)), slash + 1};
    } else {
        size_t h = harness_index(agent->provider);
        if (h < COUNT_OF(harnesses)) return (Model_Info){
            aids_string_slice_from_cstr(harnesses[h].model_provider), agent->model};
    }
    return (Model_Info){aids_string_slice_from_cstr("n/a"), agent->model};
}

static void trim_transcript_rows(size_t count) {
    Transcript_Row *rows = (Transcript_Row *)transcript_rows.items;
    for (size_t i = count; i < transcript_rows.count; ++i) json_object_put(rows[i].payload);
    transcript_rows.count = count;
}

static void free_job_texts(void);

void clanker_chat_shutdown(void) {
    if (shut_down) return;
    shut_down = true;
    chat_input_release();
    flush_draft();
    chat_settings_shutdown(&settings);
    close_enlarged_file();
    chat_file_clear();
    aids_array_free(&file_states);
    aids_array_free(&file_scroll_areas);
    voice_cancel(&voice);
    close_folder_picker();
    aids_array_free(&user_prompts);
    for (size_t i = 0; i < COUNT_OF(builtin_prompts); ++i) agent_content_clear(&builtin_prompts[i]);
    agent_skills_clear(skill_catalog, &skill_catalog_count);
    agent_namespaces_destroy(manager);
    state_writer_stop();
    aids_string_builder_free(&history_delta);
    aids_string_builder_free(&transcript);
    aids_string_builder_free(&draft);
    free_composer_layouts();
    for (size_t i = 0; i < COUNT_OF(question_answers); ++i) aids_string_builder_free(&question_answers[i].text);
    trim_transcript_rows(0);
    aids_array_free(&transcript_rows);
    aids_string_builder_free(&fitted_text);
    aids_array_free(&group_overrides);
    aids_array_free(&job_panels);
    free_job_texts();
    aids_array_free(&transcript_glyphs);
    aids_string_builder_free(&transcript_tool_text);
    for (size_t i = 0; i < COUNT_OF(chat_font_sizes); ++i) {
        Font font = chat_fonts[chat_font_sizes[i]];
        if (font.texture.id) UnloadFont(font);
    }
}

__attribute__((destructor)) static void unload(void) {
    clanker_chat_shutdown();
}

bool clanker_chat_start_standalone(const char *resources) {
    chat_resources = resources;
    host_bottom_inset = 0;
    return load_chat_fonts();
}

static void *reload_state(uint32_t *version) {
    chat_input_release();
    flush_draft();
    // The writer thread runs code from this module, so it must finish before the module unloads.
    state_writer_stop();
    *version = AGENT_MANAGER_STATE_VERSION;
    return manager;
}

static bool adopt_state(void *state, uint32_t version) {
    // Both generations run on the window thread. The manager holds no callbacks.
    if (manager || !state || version != AGENT_MANAGER_STATE_VERSION) return false;
    manager = state;
    return true;
}

static void release_state(void) {
    manager = NULL;
}

// A refresh is a GET of the selected agent. Every other request is a user action.
static bool is_action(const Agent_Request *request) {
    return request->command != AGENT_GET || request->id != AGENT_SELECTED_ID;
}

static bool closes_editor(enum Agent_Command command) {
    return command == AGENT_CREATE || command == AGENT_EDIT || command == AGENT_DELETE;
}

/* The composer draft belongs to one agent and is saved in its workspace state folder. */
typedef struct {
    uint32_t ns, id;
    uint64_t revision;
    bool dirty;
    double save_at;
} Draft_Store;
static Draft_Store draft_store;

static void report_write_error(void) {
    static char text[AGENT_STATUS_CAP];
    char name[64];
    int error = state_writer_take_error(name, sizeof name);
    if (!error) return;
    snprintf(text, sizeof text, "Could not save %s: %s", name, strerror(error));
    aids_log(AIDS_ERROR, "Agents: %s", text);
    notice = text;
}

static bool flush_draft(void) {
    if (!draft_store.dirty) return true;
    if (!manager || !draft_store.id) {
        draft_store.dirty = false;
        return true;
    }
    Aids_String_Slice text = builder_slice(&draft);
    if (!agent_namespaces_draft_save(manager, draft_store.ns, draft_store.id, (const char *)text.str, text.len)) {
        notice = DRAFT_SAVE_FAILED;
        draft_store.save_at = GetTime() + DRAFT_SAVE_SECONDS;
        return false;
    }
    draft_store.dirty = false;
    return true;
}

/* Save shortly after the text stops changing. */
static void track_draft(double now) {
    if (editing.revision != draft_store.revision) {
        draft_store.revision = editing.revision;
        draft_store.dirty = true;
        draft_store.save_at = now + DRAFT_SAVE_SECONDS;
    }
    if (draft_store.dirty && now >= draft_store.save_at) flush_draft();
}

static void save_draft_now(void) {
    draft_store.revision = editing.revision;
    draft_store.dirty = true;
    flush_draft();
}

/* Replace the composer with the saved draft of the shown agent. */
static void load_draft(uint32_t ns, uint32_t id) {
    draft_store = (Draft_Store){.ns = ns, .id = id};
    editor_clear_text(&editing, &draft);
    char *text = NULL;
    size_t size = 0;
    if (manager && id && !agent_namespaces_draft_load(manager, ns, id, &text, &size)) notice = DRAFT_LOAD_FAILED;
    if (text) {
        draft_edit.caret = draft_edit.anchor = 0;
        if (!editor_replace_selection(&editing, &draft_edit, (Text_Buffer){.grow = &draft},
                                      aids_string_slice_from_parts((const unsigned char *)text, size)))
            notice = DRAFT_LOAD_FAILED;
        free(text);
    }
    draft_store.revision = editing.revision;
}

/* Put a prompt that startup could not submit back before any newer draft text. */
static void restore_unsent(Aids_String_Slice unsent) {
    Text_Buffer field = {.grow = &draft};
    bool ok = true;
    if (builder_slice(&draft).len) {
        draft_edit.caret = draft_edit.anchor = 0;
        ok = editor_replace_selection(&editing, &draft_edit, field, aids_string_slice_from_cstr(UNSENT_SEPARATOR));
    }
    draft_edit.caret = draft_edit.anchor = 0;
    if (ok && editor_replace_selection(&editing, &draft_edit, field, unsent)) draft_edit.focused = true;
    else notice = "Could not restore the unsent prompt.";
}

/* A side question with a question ID came from the answer field, not from the composer. */
static bool clears_draft(const Agent_Request *request) {
    return request->command == AGENT_PROMPT || request->command == AGENT_COMPACT || request->command == AGENT_RESET ||
           (request->command == AGENT_BTW && !request->question_id);
}

static void clear_answer(const Agent_Request *request) {
    if (request->command != AGENT_BTW || !request->question_id || request->question_id != question_draft_id) return;
    editor_clear_text(&editing, &question_answers[question_page].text);
    question_edit = (Editor){.focused = true, .blink_start = GetTime()};
}

/* Forget view state that refers to rows of the previous transcript. */
static void reset_transcript_view(void) {
    trim_transcript_rows(0);
    message_selection = (Message_Selection){0};
    all_tools_open = false;
    tool_override = 0;
    group_overrides.count = 0;
    copied_message.until = 0;
    file_states.count = file_scroll_areas.count = 0;
    close_enlarged_file();
    chat_file_invalidate();
    follow_transcript();
}

static void accept_reply(const Agent_Request *request, const Agent_Reply *reply, Aids_String_Slice unsent, double now) {
    bool switched = reply->id != view.id || reply->namespace_id != view.namespace_id;
    if (switched || strcmp(reply->status, view.status) != 0) provider_error_expanded = false;
    if (voice_active(&voice) && (switched || reply->question.id != view.question.id)) {
        voice_cancel(&voice);
        notice = "Dictation stopped because the active text field changed.";
    }
    // Committed history becomes empty only when the conversation is cleared.
    if (switched || (view.history_end && !reply->history_end)) reset_transcript_view();
    if (switched) {
        question_draft_id = 0;
        flush_draft();
    }
    if (switched || (reply->ok && (clears_draft(request) ||
            request->command == AGENT_ANSWER || request->command == AGENT_DISMISS_QUESTION))) {
        draft_edit = (Editor){.focused = true, .blink_start = now};
    }
    if (switched) load_draft(reply->namespace_id, reply->id);
    if (reply->ok && closes_editor(request->command)) {
        agent_editor.open = false;
        draft_edit.focused = true;
        draft_edit.blink_start = now;
    }
    if (reply->ok) clear_answer(request);
    if (reply->ok && clears_draft(request)) {
        editor_clear_text(&editing, &draft);
        save_draft_now();
    }
    if (unsent.len) {
        restore_unsent(unsent);
        save_draft_now();
    }
    if (reply->ok && request->command == AGENT_ADD_FOLDER) close_folder_picker();
    if (is_action(request) && !reply->ok) {
        snprintf(action_status, sizeof action_status, "%s",
                 reply->status[0] ? reply->status : "Agent did not confirm the action.");
        notice = action_status;
    }
    view = *reply;
}

static bool update_transcript(const Agent_Reply *reply) {
    size_t at = reply->history_at, count = history_delta.items.count;
    if (count >= SIZE_MAX - at) return false;
    size_t size = at + count + 1;
    bool switched = reply->id != view.id || reply->namespace_id != view.namespace_id;
    bool changed = switched || reply->history_at != reply->history_end ||
                   size != transcript.items.count ||
                   (count && memcmp(transcript.items.items + at, history_delta.items.items, count));
    if (!changed) return true;
    if (size > transcript.items.capacity) {
        // Preserve the last valid transcript on allocation failure.
        void *bytes = realloc(transcript.items.items, size);
        if (!bytes) return false;
        transcript.items.items = bytes;
        transcript.items.capacity = size;
    }
    if (switched || at < message_selection.end) message_selection = (Message_Selection){0};
    if (count) memcpy(transcript.items.items + at, history_delta.items.items, count);
    transcript.items.items[size - 1] = '\0';
    transcript.items.count = size;
    size_t dirty_at = switched ? 0 : at;
    if (dirty_at < transcript_dirty_at) transcript_dirty_at = dirty_at;
    return true;
}

static void refresh_registry(Agent_Request request, double now) {
    Agent_Reply reply;
    request.history_id = view.id;
    request.history_namespace = view.namespace_id;
    request.history_at = view.history_end;
    request.history_revision = view.history_revision;
    request.take_unsent = 1;
    next_refresh = now + REFRESH_SECONDS;
    if (!agent_namespaces_request(manager, &request, &reply, &history_delta)) {
        registry_notice = "Could not read agent history.";
    } else {
        // The manager hands back the unsent prompt once, after the transcript bytes.
        history_delta.items.count -= reply.unsent_size;
        Aids_String_Slice unsent = aids_string_slice_from_parts(
            history_delta.items.items + history_delta.items.count, reply.unsent_size);
        if (!update_transcript(&reply)) {
            registry_notice = "Could not allocate chat transcript.";
            if (unsent.len) notice = "Could not restore the unsent prompt.";
        } else {
            registry_notice = NULL;
            accept_reply(&request, &reply, unsent, now);
            return;
        }
    }
    if (is_action(&request)) {
        // The command already ran. Do not retry it on snapshot failure.
        notice = reply.ok ? "Action applied, but chat history could not be displayed." : NULL;
        if (!reply.ok) {
            snprintf(action_status, sizeof action_status, "%s", reply.status);
            notice = action_status;
        }
        if (reply.ok) clear_answer(&request);
        if (reply.ok && clears_draft(&request)) editor_clear_text(&editing, &draft);
        if (reply.ok && closes_editor(request.command)) {
            agent_editor.open = false;
        }
    }
}

static bool action_pending(void) {
    return queued.command != 0;
}

static bool queue_action(enum Agent_Command command, uint32_t id) {
    if (!manager || action_pending()) return false;
    queued = (Agent_Request){.command = command, .id = id};
    notice = NULL;
    return true;
}

static int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

static void focus_question_page(uint32_t page) {
    question_page = page;
    question_cursor = 0;
    question_text_top = 0;
    const Agent_Question_Item *item = &view.question.items[page];
    size_t tail = strlen(builder_text(&question_answers[page].text));
    question_edit = (Editor){.focused = item->freeform && !item->count,
                             .caret = tail, .anchor = tail, .blink_start = GetTime()};
}

static void sync_question_draft(void) {
    if (view.question.id && view.question.id != question_draft_id) {
        question_draft_id = view.question.id;
        for (size_t i = 0; i < COUNT_OF(question_answers); ++i) {
            question_answers[i].choices = 0;
            editor_clear_text(&editing, &question_answers[i].text);
        }
        focus_question_page(0);
    }
}

static bool append_dictation(const char *text) {
    Text_Buffer field = {.grow = &draft};
    Editor *editor = &draft_edit;
    if (voice_question_id) {
        if (view.question.id != voice_question_id || voice_question_page >= view.question.count) return false;
        field.grow = &question_answers[voice_question_page].text;
        editor = voice_question_page == question_page ? &question_edit : NULL;
    }
    const char *end = text + strlen(text);
    while (text < end && (*text == ' ' || *text == '\n' || *text == '\r' || *text == '\t')) ++text;
    while (end > text && (end[-1] == ' ' || end[-1] == '\n' || end[-1] == '\r' || end[-1] == '\t')) --end;
    if (text == end) return true;
    const char *before = editor_buffer_text(field);
    size_t tail = strlen(before), len = (size_t)(end - text);
    bool separator = tail && before[tail - 1] != ' ' && before[tail - 1] != '\n' && before[tail - 1] != '\t';
    unsigned char *normalized = malloc(len + separator);
    if (!normalized) return false;
    if (separator) normalized[0] = ' ';
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)text[i];
        normalized[i + separator] = c < 32 || c == 127 ? ' ' : c;
    }
    Editor append = {.caret = tail, .anchor = tail};
    bool inserted = editor_replace_selection(&editing, &append, field, (Aids_String_Slice){normalized, len + separator});
    free(normalized);
    if (inserted && editor && editor->caret == tail && editor->anchor == tail) {
        editor->caret = editor->anchor = append.caret;
        editor->row_end = false;
        editor->columns = 0; // Reveal the new end on the next layout.
    }
    return inserted;
}

static bool dictation_shortcut_pressed(void) {
    return (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && ui_key_pressed(KEY_R);
}

static void toggle_dictation(void) {
    if (voice.recording) {
        voice_stop(&voice);
        return;
    }
    if (voice_active(&voice)) return;
    if (!view.id || action_pending()) {
        notice = "Select an agent before starting dictation.";
        return;
    }
    if (view.question.id && !view.question.items[question_page].freeform) {
        notice = "This question does not accept a typed answer.";
        return;
    }
    const char *unavailable = voice_capture_unavailable();
    if (!unavailable) unavailable = voice_service_unavailable(&settings.speech);
    if (unavailable) {
        notice = unavailable;
        return;
    }
    int result = voice_start(&voice, &settings.speech);
    if (result) {
        snprintf(voice_notice, sizeof voice_notice, "Could not start %s recording: %s", VOICE_RECORDER_NAME, strerror(result));
        notice = voice_notice;
        return;
    }
    notice = NULL;
    voice_question_id = view.question.id;
    voice_question_page = question_page;
    Editor *editor = voice_question_id ? &question_edit : &draft_edit;
    editor->focused = true;
    editor->blink_start = GetTime();
}

static void poll_voice(void) {
    sync_question_draft();
    if (!chat_modal_open() && dictation_shortcut_pressed()) toggle_dictation();
    Voice_Reply reply = {0};
    const char *error = voice_poll(&voice, &reply);
    if (!error && reply.ok && !append_dictation(reply.text)) error = "Could not insert dictation into the text field.";
    if (error) {
        snprintf(voice_notice, sizeof voice_notice, "%s", error);
        notice = voice_notice;
        voice_cancel(&voice);
    }
}

static Text_Layout composer_layout, question_input_layout;

static void free_composer_layouts(void) {
    editor_free_layout(&composer_layout);
    editor_free_layout(&question_input_layout);
}

typedef struct {
    Aids_String_Slice text, tool_name, preview;
    uint64_t tool_serial;
    Agent_Tool_State tool_state;
    bool user, queued, files, inline_preview, peer, peer_out, btw, background;
} Chat_Message;

static Chat_Message next_message(const char **cursor) {
    const char *start = *cursor;
    Chat_Message result = {0};
    bool is_tool = strncmp(start, AGENT_TRANSCRIPT_TOOL, sizeof AGENT_TRANSCRIPT_TOOL - 1) == 0;
    result.user = strncmp(start, AGENT_TRANSCRIPT_USER, sizeof AGENT_TRANSCRIPT_USER - 1) == 0;
    result.queued = strncmp(start, AGENT_TRANSCRIPT_QUEUED, sizeof AGENT_TRANSCRIPT_QUEUED - 1) == 0;
    result.inline_preview = strncmp(start, AGENT_TRANSCRIPT_PREVIEW, sizeof AGENT_TRANSCRIPT_PREVIEW - 1) == 0;
    result.files = result.inline_preview || strncmp(start, AGENT_TRANSCRIPT_ATTACH, sizeof AGENT_TRANSCRIPT_ATTACH - 1) == 0;
    result.peer_out = strncmp(start, AGENT_TRANSCRIPT_PEER_OUT, sizeof AGENT_TRANSCRIPT_PEER_OUT - 1) == 0;
    result.peer = result.peer_out || strncmp(start, AGENT_TRANSCRIPT_PEER_IN, sizeof AGENT_TRANSCRIPT_PEER_IN - 1) == 0;
    result.btw = strncmp(start, AGENT_TRANSCRIPT_BTW, sizeof AGENT_TRANSCRIPT_BTW - 1) == 0;
    if (is_tool) start += sizeof AGENT_TRANSCRIPT_TOOL - 1;
    else if (result.btw) start += sizeof AGENT_TRANSCRIPT_BTW - 1;
    else if (result.peer) start += result.peer_out ? sizeof AGENT_TRANSCRIPT_PEER_OUT - 1 : sizeof AGENT_TRANSCRIPT_PEER_IN - 1;
    else if (result.files) start += result.inline_preview ? sizeof AGENT_TRANSCRIPT_PREVIEW - 1 : sizeof AGENT_TRANSCRIPT_ATTACH - 1;
    else if (result.user) start += sizeof AGENT_TRANSCRIPT_USER - 1;
    else if (result.queued) start += sizeof AGENT_TRANSCRIPT_QUEUED - 1;
    else if (strncmp(start, AGENT_TRANSCRIPT_BACKGROUND, sizeof AGENT_TRANSCRIPT_BACKGROUND - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_BACKGROUND - 1;
    } else if (strncmp(start, AGENT_TRANSCRIPT_PEER, sizeof AGENT_TRANSCRIPT_PEER - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_PEER - 1;
    } else if (strncmp(start, AGENT_TRANSCRIPT_ASSISTANT, sizeof AGENT_TRANSCRIPT_ASSISTANT - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_ASSISTANT - 1;
    } else if (*start == AGENT_RECORD_SEPARATOR) ++start;
    const char *end = strchr(start, AGENT_RECORD_SEPARATOR);
    if (!end) end = start + strlen(start);
    *cursor = end;
    if (result.peer || result.btw) {
        char *state;
        uint64_t serial = strtoull(start, &state, 10);
        if (!serial || end - state < 3 || state[0] != ' ' || state[2] != '\n' ||
            state[1] < '0' || state[1] > '0' + AGENT_TOOL_UNFINISHED) return result;
        result.tool_serial = serial;
        result.tool_state = (Agent_Tool_State)(state[1] - '0');
        start = state + 3;
    } else if (is_tool) {
        char *heading;
        uint64_t serial = strtoull(start, &heading, 10);
        const char *nl = memchr(heading, '\n', (size_t)(end - heading));
        if (!serial || *heading != ' ' || !nl) return result;
        ++heading;
        const char *preview = nl + 1;
        const char *details = memchr(preview, '\n', (size_t)(end - preview));
        if (!details) return result;
        static const char *const labels[] = {
            [AGENT_TOOL_RUNNING] = AGENT_TOOL_RUNNING_LABEL, [AGENT_TOOL_COMPLETE] = AGENT_TOOL_DONE_LABEL,
            [AGENT_TOOL_FAILED] = AGENT_TOOL_FAILED_LABEL, [AGENT_TOOL_UNFINISHED] = AGENT_TOOL_UNFINISHED_LABEL,
        };
        result.tool_serial = serial;
        result.tool_state = AGENT_TOOL_UNFINISHED;
        result.tool_name = aids_string_slice_from_parts((const unsigned char *)heading, (size_t)(nl - heading));
        for (size_t i = 0; i < COUNT_OF(labels); ++i) {
            size_t len = strlen(labels[i]);
            if (result.tool_name.len < len || memcmp(nl - len, labels[i], len) != 0) continue;
            result.tool_name.len -= len;
            result.tool_state = (Agent_Tool_State)i;
            break;
        }
        result.background = result.tool_name.len == sizeof BACKGROUND_TOOL_NAME - 1 &&
                            memcmp(result.tool_name.str, BACKGROUND_TOOL_NAME, result.tool_name.len) == 0;
        result.preview = aids_string_slice_from_parts((const unsigned char *)preview, (size_t)(details - preview));
        start = details + 1;
    }
    result.text = aids_string_slice_from_parts((const unsigned char *)start, (size_t)(end - start));
    return result;
}

typedef struct {
    const char *from, *to;
    Aids_String_Slice body;
} Peer_Display;

static const char *payload_field(struct json_object *payload, const char *key) {
    struct json_object *field;
    if (!json_object_object_get_ex(payload, key, &field) || !json_object_is_type(field, json_type_string)) return NULL;
    return json_object_get_string(field);
}

static struct json_object *parse_transcript_payload(Aids_String_Slice text) {
    if (!text.len || text.len > INT_MAX) return NULL;
    struct json_tokener *parser = json_tokener_new();
    if (!parser) return NULL;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    struct json_object *payload = json_tokener_parse_ex(parser, (const char *)text.str, (int)text.len);
    bool ok = json_tokener_get_error(parser) == json_tokener_success &&
              json_tokener_get_parse_end(parser) == text.len;
    json_tokener_free(parser);
    if (ok) return payload;
    json_object_put(payload);
    return NULL;
}

static Peer_Display peer_display(struct json_object *payload) {
    Peer_Display peer = {0};
    peer.from = payload_field(payload, AGENT_PEER_SENDER);
    peer.to = payload_field(payload, AGENT_PEER_RECIPIENT);
    const char *body = payload_field(payload, AGENT_PEER_TEXT);
    if (body) peer.body = aids_string_slice_from_cstr(body);
    return peer;
}

static size_t bubble_row(const char *text, size_t pos, size_t end, int columns) {
    for (int col = 0; col < columns && pos < end && text[pos] != '\n'; ++col) {
        pos = editor_next_char(text, pos);
    }
    return pos;
}

static Rectangle sidebar_toggle(void) {
    return (Rectangle){GetScreenWidth() - SIDEBAR_PADDING - MENU_WIDTH, SIDEBAR_PADDING,
                       MENU_WIDTH, MENU_HEIGHT};
}

static bool copy_transcript_text(Aids_String_Slice text) {
    char *copy;
    if (aids_string_slice_to_cstr(&text, &copy) != AIDS_OK) {
        notice = "Could not copy text.";
        return false;
    }
    SetClipboardText(copy);
    free(copy);
    return true;
}

static bool handle_tool_output_copy(Aids_String_Slice text, Rectangle box, int top, int bottom) {
    Vector2 mouse = ui_mouse_position();
    if (mouse.y < top || mouse.y >= bottom || !CheckCollisionPointRec(mouse, box)) return false;
    if (ui_mouse_pressed(MOUSE_BUTTON_LEFT)) copy_transcript_text(text);
    return true;
}

static int bubble_text_right(void) {
    return chat_margin + chat_width - ui(MESSAGE_COPY_SIZE + 2 * MESSAGE_COPY_INSET);
}

static int bubble_columns(void) {
    return clamp((bubble_text_right() - chat_margin - ui(BUBBLE_PADDING)) / editing.cell_width, 1, INT_MAX);
}

static const Markdown_Glyph *message_glyphs(const Transcript_Row *row) {
    return (const Markdown_Glyph *)transcript_glyphs.items + row->glyph_at;
}

static void message_selection_bounds(size_t *first, size_t *end) {
    size_t anchor = message_selection.anchor, caret = message_selection.caret;
    *first = anchor < caret ? anchor : caret;
    *end = anchor < caret ? caret : anchor;
}

static void draw_bubble_box(Chat_Message message, int y, int height) {
    Rectangle box = {chat_margin, y, chat_width, height};
    Color fill = message.queued ? clanker_gruber.panel : message.user ? clanker_gruber.user : clanker_gruber.surface;
    DrawRectangleRec(box, fill);
    if (message.queued) DrawRectangleLinesEx(box, 1, clanker_gruber.border);
    else if (message.user) DrawRectangle(chat_margin, y, ui(3), height, clanker_gruber.user_accent);
}

static int text_width(const char *text, int size);
static void fitted_label(const char *text, int x, int cy, int width, int size, Color color);

static Rectangle message_copy_button(int y) {
    int size = ui(MESSAGE_COPY_SIZE), inset = ui(MESSAGE_COPY_INSET);
    return (Rectangle){chat_margin + chat_width - size - inset, y + inset, size, size};
}

static bool message_copy_input(Aids_String_Slice text, size_t byte, Rectangle button, int top, int bottom) {
    Vector2 mouse = ui_mouse_position();
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(mouse, sidebar_toggle());
    if (chat_modal_open() || under_toggle || transcript_scroll.over_resume ||
        mouse.y < top || mouse.y >= bottom || !CheckCollisionPointRec(mouse, button)) return false;
    if (ui_mouse_pressed(MOUSE_BUTTON_LEFT) && copy_transcript_text(text)) {
        copied_message.byte = byte;
        copied_message.until = GetTime() + MESSAGE_COPY_FEEDBACK_SECONDS;
    }
    return true;
}

static bool message_copy_confirmed(size_t byte) {
    return copied_message.byte == byte && GetTime() < copied_message.until;
}

static void draw_message_copy(Aids_String_Slice text, size_t byte, int y, int top, int bottom) {
    Rectangle button = message_copy_button(y);
    if (button.y >= bottom || button.y + button.height <= top) return;
    bool hover = message_copy_input(text, byte, button, top, bottom);
    bool copied = message_copy_confirmed(byte);
    over_control |= hover;
    if (hover || copied) {
        DrawRectangleRec(button, clanker_gruber.panel);
        DrawRectangleLinesEx(button, 1, clanker_gruber.border);
    }
    int x = (int)(button.x + button.width / 2), cy = (int)(button.y + button.height / 2);
    if (copied) {
        DrawLine(x - 5, cy, x - 1, cy + 4, tool_accent);
        DrawLine(x - 1, cy + 4, x + 6, cy - 4, tool_accent);
    } else {
        Color ink = hover ? clanker_gruber.text : clanker_gruber.muted;
        DrawRectangleLines(x - 2, cy - 2, 9, 10, ink);
        DrawLine(x - 6, cy + 4, x - 6, cy - 6, ink);
        DrawLine(x - 6, cy - 6, x + 3, cy - 6, ink);
        DrawLine(x + 3, cy - 6, x + 3, cy - 4, ink);
    }
    if (hover) {
        const char *label = copied ? "Copied!" : "Copy message";
        int padding = ui(6), width = text_width(label, SMALL_TEXT_SIZE);
        int left = (int)button.x - width - 3 * padding;
        if (left >= chat_margin) {
            Rectangle tip = {left, button.y, width + 2 * padding, button.height};
            DrawRectangleRec(tip, clanker_gruber.panel);
            DrawRectangleLinesEx(tip, 1, clanker_gruber.border);
            fitted_label(label, left + padding, cy, width, SMALL_TEXT_SIZE, clanker_gruber.text);
        }
    }
}

static void diff_gutter_number(size_t line, int x, int y, int cell) {
    if (!line) return;
    char number[TOOL_DIFF_NUMBER_CELLS + 1];
    const char *label = number;
    if (snprintf(number, sizeof number, "%zu", line) >= (int)sizeof number) label = "...";
    DrawTextEx(chat_fonts[SMALL_TEXT_SIZE], label,
               (Vector2){x + (TOOL_DIFF_NUMBER_CELLS - 1 - (int)strlen(label)) * cell, y},
               SMALL_TEXT_SIZE, 0, clanker_gruber.disabled);
}

typedef struct {
    int left, width, gutter, columns;
} Detail_Geometry;

static Detail_Geometry detail_geometry(bool diff) {
    Detail_Geometry g = {.left = chat_margin + TOOL_ROW_PAD + TOOL_ICON_SLOT};
    int cell = editing.cell_width;
    g.width = chat_margin + chat_width - TOOL_ROW_PAD - g.left;
    g.gutter = diff ? (2 * TOOL_DIFF_NUMBER_CELLS + TOOL_DIFF_SIGN_CELLS) * cell : 0;
    if (g.width - 2 * TOOL_DETAILS_PAD - g.gutter < 8 * cell) g.gutter = 0;
    g.columns = clamp((g.width - 2 * TOOL_DETAILS_PAD - g.gutter) / cell, 1, INT_MAX);
    return g;
}

/* Wrapped rows of plain (not diff) details. starts holds the first byte of each row. */
typedef struct {
    const size_t *starts;
    int count;
} Detail_Rows;

static int layout_tool_details_rows(Aids_String_Slice body, bool diff, int y, int top, int bottom, bool draw,
                                    const Detail_Rows *wrapped) {
    if (!body.len) return 0;
    const char *text = (const char *)body.str;
    Detail_Geometry g = detail_geometry(diff);
    int left = g.left, width = g.width, gutter = g.gutter, columns = g.columns;
    int padding = TOOL_DETAILS_PAD;
    int cell = editing.cell_width;
    int detail_line = SMALL_TEXT_SIZE + 4;
    int rows = 0;
    if (wrapped) rows = wrapped->count;
    else for (size_t pos = 0; pos < body.len; ++rows) {
        pos = bubble_row(text, pos, body.len, columns);
        if (pos < body.len && text[pos] == '\n') ++pos;
    }
    int height = rows * detail_line + 2 * padding;
    if (draw && width > 0 && y + height > top && y < bottom) {
        Rectangle box = {left, y, width, height};
        bool under_toggle = !sidebar_open && CheckCollisionPointRec(ui_mouse_position(), sidebar_toggle());
        bool hover = !chat_modal_open() && !under_toggle && !transcript_scroll.over_resume &&
                     handle_tool_output_copy(body, box, top, bottom);
        over_message |= hover;
        DrawRectangleRec(box, hover ? tool_hover : clanker_gruber.bg);
        DrawRectangle(left, y, 2, height, tool_rule);
        y += padding;
        Tool_Diff_Line style = DIFF_CONTEXT;
        size_t old_line = 0, new_line = 0;
        bool hunk = false;
        size_t start = 0;
        // Known row starts skip the rows above the visible area without wrapping them.
        if (wrapped && y + detail_line <= top) {
            int skip = clamp((top - y) / detail_line, 0, rows);
            y += skip * detail_line;
            start = skip < rows ? wrapped->starts[skip] : body.len;
        }
        for (size_t pos = start; pos < body.len && y < bottom; y += detail_line) {
            size_t end = bubble_row(text, pos, body.len, columns);
            size_t old_number = 0, new_number = 0;
            if (diff && (!pos || text[pos - 1] == '\n')) {
                const char *newline = memchr(text + pos, '\n', body.len - pos);
                size_t len = newline ? (size_t)(newline - text - pos) : body.len - pos;
                style = chat_tool_diff_line(aids_string_slice_from_parts(body.str + pos, len));
                if (style == DIFF_HEADER) {
                    char header[128];
                    size_t n = len < sizeof header ? len : sizeof header - 1;
                    memcpy(header, text + pos, n);
                    header[n] = '\0';
                    hunk = sscanf(header, "@@ -%zu%*[,0123456789] +%zu", &old_line, &new_line) == 2 ||
                           sscanf(header, "@@ -%zu +%zu", &old_line, &new_line) == 2;
                } else if (hunk && len) {
                    if (text[pos] == ' ' || style == DIFF_REMOVED) old_number = old_line++;
                    if (text[pos] == ' ' || style == DIFF_ADDED) new_number = new_line++;
                }
            }
            if (y + detail_line > top) {
                Color ink = clanker_gruber.muted;
                if (style == DIFF_ADDED || style == DIFF_REMOVED) {
                    static const Color added = {0x1c, 0x30, 0x23, 255}, removed = {0x38, 0x23, 0x23, 255};
                    DrawRectangle(left + 2, y, width - 2, detail_line, style == DIFF_ADDED ? added : removed);
                    ink = style == DIFF_ADDED ? tool_accent : error_color;
                } else if (style == DIFF_HEADER) {
                    DrawRectangle(left + 2, y, width - 2, detail_line, clanker_gruber.surface);
                    ink = clanker_gruber.disabled;
                }
                int px = left + padding;
                if (gutter && style != DIFF_HEADER) {
                    int slot = TOOL_DIFF_NUMBER_CELLS * cell;
                    diff_gutter_number(old_number, px, y, cell);
                    diff_gutter_number(new_number, px + slot, y, cell);
                    DrawRectangle(px + slot - cell / 2, y, 1, detail_line, tool_rule);
                    DrawRectangle(px + 2 * slot - cell / 2, y, 1, detail_line, tool_rule);
                    px += gutter - TOOL_DIFF_SIGN_CELLS * cell;
                }
                for (; pos < end; px += cell) {
                    int bytes;
                    int cp = GetCodepointNext(text + pos, &bytes);
                    if (cp >= 32) DrawTextCodepoint(chat_fonts[SMALL_TEXT_SIZE], cp, (Vector2){px, y}, SMALL_TEXT_SIZE, ink);
                    pos += (size_t)bytes;
                }
            }
            pos = end;
            if (pos < body.len && text[pos] == '\n') ++pos;
        }
    }
    return height + TOOL_DETAILS_PAD;
}

static int layout_tool_details(Aids_String_Slice body, bool diff, int y, int top, int bottom, bool draw) {
    return layout_tool_details_rows(body, diff, y, top, bottom, draw, NULL);
}

static void draw_markdown_bubble(Chat_Message message, const Transcript_Row *row, int y, int top, int bottom) {
    int padding = ui(BUBBLE_PADDING);
    int header = message.queued ? QUEUED_LABEL_HEIGHT : 0;
    int height = row->markdown_rows * editing.line_height + 2 * padding + header;
    if (y + height <= top || y >= bottom) return;
    draw_bubble_box(message, y, height);
    int bubble_y = y;
    y += padding;
    if (message.queued) DrawTextEx(chat_fonts[SMALL_TEXT_SIZE], "Queued", (Vector2){chat_margin + padding, y},
                                  SMALL_TEXT_SIZE, 0, clanker_gruber.accent);
    if (!row->glyph_count) {
        draw_message_copy(message.text, row->byte, bubble_y, top, bottom);
        return;
    }
    y += header;
    const Markdown_Glyph *glyphs = message_glyphs(row);
    size_t selected_first = 0, selected_end = 0;
    if (row->kind == TRANSCRIPT_TEXT && row->byte == message_selection.byte && row->end == message_selection.end)
        message_selection_bounds(&selected_first, &selected_end);
    int first_row = top > y ? (top - y) / editing.line_height : 0;
    size_t lo = 0, hi = row->glyph_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (glyphs[mid].row < first_row) lo = mid + 1;
        else hi = mid;
    }
    for (size_t i = lo; i < row->glyph_count; ++i) {
        Markdown_Glyph g = glyphs[i];
        int px = chat_margin + padding + g.column * editing.cell_width, py = y + g.row * editing.line_height;
        if (py >= bottom) break;
        int width = bubble_text_right() - px;
        if (g.style & MARKDOWN_CODE_ROW) {
            DrawRectangle(px, py, width, editing.line_height, clanker_gruber.bg);
            continue;
        }
        if (g.style & MARKDOWN_RULE) {
            DrawRectangle(px, py + editing.line_height / 2, width, 1, clanker_gruber.border);
            continue;
        }
        Color color = g.style & (MARKDOWN_HEADING | MARKDOWN_EM) ? clanker_gruber.accent :
                      g.style & (MARKDOWN_CODE | MARKDOWN_LINK) ? tool_accent :
                      g.style & MARKDOWN_DIM ? clanker_gruber.muted : clanker_gruber.text;
        if (g.style & MARKDOWN_CODE) {
            DrawRectangle(px, py, editing.cell_width, editing.line_height, clanker_gruber.bg);
        }
        if (i >= selected_first && i < selected_end && !(g.style & MARKDOWN_DECORATION))
            DrawRectangle(px, py, editing.cell_width, editing.line_height, clanker_gruber.selected);
        Vector2 pos = {px, py};
        // Split the line's leading above and below the ink instead of leaving it below.
        pos.y += (editing.line_height - CHAT_TEXT_SIZE) / 2;
        DrawTextCodepoint(chat_fonts[CHAT_TEXT_SIZE], g.codepoint, pos, CHAT_TEXT_SIZE, color);
        if (g.style & MARKDOWN_STRONG) {
            pos.x += 1;
            DrawTextCodepoint(chat_fonts[CHAT_TEXT_SIZE], g.codepoint, pos, CHAT_TEXT_SIZE, color);
        }
        if (g.style & MARKDOWN_LINK) DrawRectangle(px, (int)pos.y + CHAT_TEXT_SIZE, editing.cell_width, 1, color);
        if (g.style & MARKDOWN_STRIKE) DrawRectangle(px, (int)pos.y + CHAT_TEXT_SIZE / 2, editing.cell_width, 1, color);
    }
    draw_message_copy(message.text, row->byte, bubble_y, top, bottom);
}

static bool click(bool hover);

static File_Row_State *file_row_state(size_t byte, bool create) {
    File_Row_State *states = (File_Row_State *)file_states.items;
    for (size_t i = 0; i < file_states.count; ++i)
        if (states[i].byte == byte) return &states[i];
    if (!create) return NULL;
    File_Row_State state = {.byte = byte, .selected = -1};
    if (aids_array_append(&file_states, &state) == AIDS_OK)
        return (File_Row_State *)file_states.items + file_states.count - 1;
    notice = "Could not save file preview state.";
    return NULL;
}

static File_Row_State *toggle_file_chip(size_t byte, int index) {
    File_Row_State *state = file_row_state(byte, true);
    if (state) {
        state->selected = state->selected == index ? -1 : index;
        state->scroll = 0;
        if (byte < transcript_dirty_at) transcript_dirty_at = byte;
    }
    return state;
}

static struct json_object *file_references(Chat_Message message) {
    struct json_object *paths = parse_transcript_payload(message.text);
    if (!json_object_is_type(paths, json_type_array) ||
        !json_object_array_length(paths) || json_object_array_length(paths) > AGENT_ATTACHMENT_LIMIT) {
        json_object_put(paths);
        return NULL;
    }
    for (size_t i = 0; i < json_object_array_length(paths); ++i) {
        struct json_object *entry = json_object_array_get_idx(paths, i);
        if (json_object_is_type(entry, json_type_string)) {
            const char *path = json_object_get_string(entry);
            size_t len = (size_t)json_object_get_string_len(entry);
            if (len < PATH_MAX && strlen(path) == len && platform_path_is_absolute(path)) continue;
        }
        // Keep the original indexes for chip selection.
        json_object_array_put_idx(paths, i, NULL);
    }
    return paths;
}

static const char *file_reference(struct json_object *paths, size_t i) {
    return json_object_get_string(json_object_array_get_idx(paths, i));
}

static bool file_hover(Rectangle r, int top, int bottom, bool enabled) {
    Vector2 mouse = ui_mouse_position();
    return enabled && mouse.y >= top && mouse.y < bottom && CheckCollisionPointRec(mouse, r);
}

static void file_type_icon(Chat_File_Type type, int x, int cy, Color ink) {
    if (type == FILE_SOURCE) {
        DrawLine(x + 5, cy - 4, x + 1, cy, ink);
        DrawLine(x + 1, cy, x + 5, cy + 4, ink);
        DrawLine(x + 10, cy - 4, x + 14, cy, ink);
        DrawLine(x + 14, cy, x + 10, cy + 4, ink);
    } else {
        DrawRectangleLines(x + 1, cy - 6, 13, 12, ink);
        if (type == FILE_IMAGE) {
            DrawCircle(x + 5, cy - 2, 1, ink);
            DrawLine(x + 2, cy + 4, x + 8, cy, ink);
            DrawLine(x + 8, cy, x + 13, cy + 4, ink);
        } else if (type == FILE_VIDEO) {
            DrawLine(x + 5, cy - 3, x + 5, cy + 3, ink);
            DrawLine(x + 5, cy + 3, x + 10, cy, ink);
            DrawLine(x + 10, cy, x + 5, cy - 3, ink);
        } else {
            DrawLine(x + 4, cy - 2, x + 10, cy - 2, ink);
            DrawLine(x + 4, cy + 2, x + 10, cy + 2, ink);
        }
    }
}

static void file_chevron(int x, int cy, bool down, Color ink) {
    if (down) {
        DrawLine(x - 4, cy - 2, x, cy + 2, ink);
        DrawLine(x, cy + 2, x + 4, cy - 2, ink);
    } else {
        DrawLine(x - 2, cy - 4, x + 2, cy, ink);
        DrawLine(x + 2, cy, x - 2, cy + 4, ink);
    }
}

static int file_text_layout(Chat_File *file, int width);

static int file_body_height(Chat_File *file, int width, int max_height, bool enlarged) {
    if (file && file->available && file->type == FILE_VIDEO)
        return enlarged ? max_height : clamp(ui(FILE_VIDEO_HEIGHT), 1, max_height);
    if (file && file->texture.id) {
        float scale = (float)width / file->width;
        if (scale > (float)max_height / file->height) scale = (float)max_height / file->height;
        if (scale > 1) scale = 1;
        return clamp((int)(file->height * scale), 1, max_height);
    }
    if (file && file->text) {
        int rows = file_text_layout(file, width);
        int cap = enlarged ? max_height : clamp(ui(FILE_TEXT_HEIGHT), 1, max_height);
        int line = SMALL_TEXT_SIZE + 4;
        int pad = ui(FILE_CHIP_PAD);
        int wanted = clamp(rows, 1, cap / line + 1) * line + 2 * pad + 1;
        return clamp(wanted, 1, cap);
    }
    return ui(FILE_HEADER_HEIGHT);
}

static void set_file_tip(const char *text, Rectangle r) {
    snprintf(file_tip.text, sizeof file_tip.text, "%s", text);
    file_tip.x = (int)r.x;
    file_tip.y = (int)(r.y + r.height);
}

static void draw_file_tip(int left, int width, int top, int bottom) {
    if (!file_tip.text[0]) return;
    int pad = ui(FILE_CHIP_PAD), size = SMALL_TEXT_SIZE, line = size + 4;
    int cell = editing.cell_width;
    int cols = clamp((width - 2 * pad) / cell, 1, INT_MAX);
    size_t len = strlen(file_tip.text);
    int rows = 0, longest = 1;
    for (size_t i = 0; i < len; ++rows) {
        size_t end = bubble_row(file_tip.text, i, len, cols);
        int count = editor_column_at(file_tip.text, i, end);
        if (count > longest) longest = count;
        i = end + (end < len && file_tip.text[end] == '\n');
    }
    int h = rows * line + 2 * pad, w = clamp(longest * cell + 2 * pad, 1, width);
    int x = clamp(file_tip.x, left, left + width - w);
    int y = clamp(file_tip.y, top, bottom - h > top ? bottom - h : top);
    Rectangle r = {x, y, w, h};
    DrawRectangleRec(r, clanker_gruber.panel);
    DrawRectangleLinesEx(r, 1, clanker_gruber.border);
    for (size_t i = 0; i < len && y < bottom; y += line) {
        size_t end = bubble_row(file_tip.text, i, len, cols);
        int px = x + pad;
        while (i < end) {
            int bytes, cp = GetCodepointNext(file_tip.text + i, &bytes);
            DrawTextCodepoint(chat_fonts[size], cp < 32 ? '?' : cp, (Vector2){px, y + pad}, size, clanker_gruber.text);
            px += cell;
            i += bytes;
        }
        if (i < len && file_tip.text[i] == '\n') ++i;
    }
}

typedef enum { FILE_COPY, FILE_OPEN, FILE_EXPAND, FILE_CLOSE } File_Action;

static void draw_copy_icon(int x, int y, Color ink) {
    DrawRectangleLines(x - 2, y - 2, 8, 9, ink);
    DrawLine(x - 5, y + 3, x - 5, y - 5, ink);
    DrawLine(x - 5, y - 5, x + 3, y - 5, ink);
}

static bool file_action(Rectangle r, File_Action action, int top, int bottom, bool enabled) {
    static const char *const tips[] = {
        [FILE_COPY] = "Copy file path", [FILE_OPEN] = "Open in default app",
        [FILE_EXPAND] = "Enlarge preview", [FILE_CLOSE] = "Close preview",
    };
    bool hover = file_hover(r, top, bottom, enabled);
    over_control |= hover;
    if (hover) { DrawRectangleRec(r, clanker_gruber.hover); set_file_tip(tips[action], r); }
    Color ink = !enabled ? clanker_gruber.disabled : hover ? clanker_gruber.accent : clanker_gruber.muted;
    int x = (int)(r.x + r.width / 2), y = (int)(r.y + r.height / 2);
    if (action == FILE_COPY) {
        draw_copy_icon(x, y, ink);
    } else if (action == FILE_CLOSE) {
        DrawLine(x - 4, y - 4, x + 4, y + 4, ink);
        DrawLine(x + 4, y - 4, x - 4, y + 4, ink);
    } else {
        DrawLine(x + 1, y - 5, x + 5, y - 5, ink);
        DrawLine(x + 5, y - 5, x + 5, y - 1, ink);
        DrawLine(x + 5, y - 5, x, y, ink);
        if (action == FILE_OPEN) {
            DrawLine(x - 5, y - 3, x - 5, y + 5, ink);
            DrawLine(x - 5, y + 5, x + 3, y + 5, ink);
            DrawLine(x + 3, y + 5, x + 3, y + 1, ink);
        } else {
            DrawLine(x - 5, y + 5, x - 5, y + 1, ink);
            DrawLine(x - 5, y + 5, x - 1, y + 5, ink);
            DrawLine(x - 5, y + 5, x, y, ink);
        }
    }
    return click(hover);
}

static int plain_file_layout(Chat_File *file, int columns) {
    int row = 0, col = 0;
    unsigned quote = 0;
    bool comment = false, escaped = false;
    for (const char *p = file->text; *p;) {
        int bytes, cp = GetCodepointNext(p, &bytes);
        bool comment_start = cp == '/' && p[1] == '/';
        p += bytes;
        if (cp == '\r' && *p == '\n') continue;
        if (cp == '\n' || cp == '\r') { ++row; col = 0; comment = escaped = false; quote = 0; continue; }
        if (col >= columns) { ++row; col = 0; }
        if (cp == '\t') { col = clamp(col + 4 - col % 4, 0, columns); continue; }
        unsigned style = 0;
        if (file->type == FILE_SOURCE) {
            if (!quote && (comment_start || (cp == '#' && !col))) comment = true;
            if (comment) style = MARKDOWN_DIM;
            else if (quote || cp == '\'' || cp == '"') {
                style = MARKDOWN_CODE;
                if (!quote) quote = (unsigned)cp;
                else if (quote == (unsigned)cp && !escaped) quote = 0;
                escaped = cp == '\\' && !escaped;
            } else if (cp >= '0' && cp <= '9') style = MARKDOWN_HEADING;
        }
        Markdown_Glyph glyph = {cp, row, col++, style};
        if (aids_array_append(&file->glyphs, &glyph) != AIDS_OK) return -1;
    }
    return row + 1;
}

static int file_text_layout(Chat_File *file, int width) {
    int columns = clamp((width - 3 * ui(FILE_CHIP_PAD)) / editing.cell_width, 1, INT_MAX);
    if (file->columns != columns) {
        file->glyphs.count = 0;
        file->glyphs.item_size = sizeof(Markdown_Glyph);
        file->text_rows = file->type == FILE_MARKDOWN ?
            chat_markdown_file_layout(aids_string_slice_from_cstr(file->text), columns, &file->glyphs) : plain_file_layout(file, columns);
        file->columns = columns;
    }
    return file->text_rows;
}

static void draw_file_text(Chat_File *file, Rectangle box, int top, int bottom, bool enabled, int *scroll) {
    int size = CHAT_TEXT_SIZE, line = size + 4, pad = ui(FILE_CHIP_PAD);
    int cell = editing.cell_width;
    int visible = clamp(((int)box.height - 2 * pad) / line, 1, INT_MAX);
    int count = file_text_layout(file, (int)box.width);
    if (count < 0) {
        fitted_label("Could not lay out file text.", (int)box.x + pad, (int)box.y + line, (int)box.width - 2 * pad, size,
                     clanker_gruber.muted);
        return;
    }
    int max_scroll = clamp(count - visible, 0, INT_MAX);
    if (scroll && max_scroll) {
        Rectangle visible_box = box;
        if (visible_box.y < top) { visible_box.height -= top - visible_box.y; visible_box.y = top; }
        if (visible_box.y + visible_box.height > bottom) visible_box.height = bottom - visible_box.y;
        if (!enlarged_file[0] && visible_box.height > 0) (void)aids_array_append(&file_scroll_areas, &visible_box);
        if (file_hover(box, top, bottom, enabled)) *scroll -= (int)(ui_mouse_wheel() * 3);
    }
    int offset = scroll ? (*scroll = clamp(*scroll, 0, max_scroll)) : 0;
    const Markdown_Glyph *glyphs = (const Markdown_Glyph *)file->glyphs.items;
    size_t lo = 0, hi = file->glyphs.count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (glyphs[mid].row < offset) lo = mid + 1;
        else hi = mid;
    }
    for (size_t i = lo; i < file->glyphs.count; ++i) {
        Markdown_Glyph g = glyphs[i];
        if (g.row < offset) continue;
        if (g.row >= offset + visible) break;
        int x = (int)box.x + pad + g.column * cell, y = (int)box.y + pad + (g.row - offset) * line;
        if (y + line <= top || y >= bottom || x + cell > box.x + box.width - pad) continue;
        if (g.style & MARKDOWN_CODE_ROW) {
            DrawRectangle(x, y, (int)(box.x + box.width) - pad - x, line, clanker_gruber.surface);
            continue;
        }
        if (g.style & MARKDOWN_RULE) {
            DrawRectangle(x, y + line / 2, (int)(box.x + box.width) - pad - x, 1, clanker_gruber.border);
            continue;
        }
        Color ink = g.style & (MARKDOWN_HEADING | MARKDOWN_EM) ? clanker_gruber.accent :
                    g.style & (MARKDOWN_CODE | MARKDOWN_LINK) ? tool_accent :
                    g.style & MARKDOWN_DIM ? clanker_gruber.muted : clanker_gruber.text;
        if (file->type == FILE_MARKDOWN && g.style & MARKDOWN_CODE)
            DrawRectangle(x, y, cell, line, clanker_gruber.surface);
        DrawTextCodepoint(chat_fonts[size], g.codepoint, (Vector2){x, y}, size, ink);
        if (g.style & MARKDOWN_STRONG) DrawTextCodepoint(chat_fonts[size], g.codepoint, (Vector2){x + 1, y}, size, ink);
        if (g.style & MARKDOWN_LINK) DrawRectangle(x, y + size, cell, 1, ink);
        if (g.style & MARKDOWN_STRIKE) DrawRectangle(x, y + size / 2, cell, 1, ink);
    }
    if (max_scroll) {
        int h = clamp((int)box.height * visible / count, 4, (int)box.height);
        int y = (int)box.y + ((int)box.height - h) * offset / max_scroll;
        DrawRectangle((int)(box.x + box.width) - 4, y, 2, h, clanker_gruber.muted);
    }
}

static void close_enlarged_file(void) {
    if (enlarged_file[0] && chat_file_type(enlarged_file) == FILE_VIDEO) chat_video_close();
    enlarged_file[0] = 0;
}

static void enlarge_file(const char *path) {
    Aids_String_Slice file = aids_string_slice_from_cstr(path);
    if (file.len >= sizeof enlarged_file) {
        notice = "File path is too long to preview.";
        return;
    }
    memcpy(enlarged_file, file.str, file.len + 1);
    enlarged_file_scroll = 0;
    if (chat_file_type(path) == FILE_VIDEO) chat_video_open(path);
}

static void draw_file_video(const char *path, Rectangle box, int top, int bottom, bool enabled, bool enlarged);

static int layout_file_preview(const char *path, int x, int y, int width, int max_height, int top, int bottom,
                               bool draw, bool enabled, bool enlarged, int *scroll) {
    Chat_File *file = chat_file_find(path);
    Chat_File_Type type = chat_file_type(path);
    int header = ui(FILE_HEADER_HEIGHT);
    int body = enlarged && type == FILE_VIDEO ? max_height : file_body_height(file, width - 2, max_height, enlarged);
    if (!draw || y >= bottom || y + header + body <= top) return header + body;
    chat_file_request(path);
    Rectangle panel = {x, y, width, header + body};
    DrawRectangleRec(panel, clanker_gruber.panel);
    DrawRectangleLinesEx(panel, 1, clanker_gruber.border);
    int pad = ui(FILE_CHIP_PAD), cy = y + header / 2;
    file_type_icon(type, x + pad, cy, clanker_gruber.muted);
    int left = x + 2 * pad + FILE_ICON_SIZE, action = ui(FILE_ACTION_WIDTH);
    int right = x + width - pad - action;
    bool video = file && file->available && file->type == FILE_VIDEO;
    if (file_action((Rectangle){right, y + 1, action, header - 2}, enlarged ? FILE_CLOSE : FILE_EXPAND, top, bottom,
                    enabled && (enlarged || video || (file && (file->texture.id || file->text))))) {
        if (enlarged) { close_enlarged_file(); return header + body; }
        enlarge_file(path);
    }
    right -= action;
    if (file_action((Rectangle){right, y + 1, action, header - 2}, FILE_OPEN, top, bottom, enabled && file && file->available) &&
        !chat_file_open_external(path)) notice = "Could not open file in its default application.";
    right -= action;
    if (file_action((Rectangle){right, y + 1, action, header - 2}, FILE_COPY, top, bottom, enabled) &&
        copy_transcript_text(aids_string_slice_from_cstr(path))) notice = "File path copied.";
    if (file && file->available) {
        char meta[96];
        if (file->width) snprintf(meta, sizeof meta, "%d x %d | %" PRIu64 " B", file->width, file->height, file->size);
        else snprintf(meta, sizeof meta, "%" PRIu64 " B%s", file->size, file->truncated ? " | Truncated" : "");
        int mw = text_width(meta, SMALL_TEXT_SIZE);
        if (right - left > mw + ui(112)) {
            right -= mw + pad;
            fitted_label(meta, right, cy, mw, SMALL_TEXT_SIZE, clanker_gruber.muted);
        }
    }
    fitted_label(enlarged ? path : chat_file_name(path), left, cy, right - left - pad, SMALL_TEXT_SIZE, clanker_gruber.text);
    Rectangle box = {x + 1, y + header, width - 2, body - 1};
    DrawRectangleRec(box, clanker_gruber.bg);
    if (file && file->texture.id) {
        float scale = (float)body / file->height;
        if (scale > box.width / file->width) scale = box.width / file->width;
        float w = file->width * scale;
        Rectangle dest = {box.x + (box.width - w) / 2, box.y, w, file->height * scale};
        DrawTexturePro(file->texture, (Rectangle){0, 0, file->width, file->height}, dest, (Vector2){0}, 0, WHITE);
        if (!enlarged) {
            bool hover = file_hover(dest, top, bottom, enabled);
            over_control |= hover;
            if (click(hover)) enlarge_file(path);
        }
    } else if (video || (enlarged && type == FILE_VIDEO))
        draw_file_video(path, box, top, bottom, enabled, enlarged);
    else if (file && file->text) draw_file_text(file, box, top, bottom, enabled, scroll);
    else fitted_label(file && file->status ? file->status : FILE_PREVIEW_PENDING, x + pad, (int)box.y + body / 2,
                      width - 2 * pad, SMALL_TEXT_SIZE, clanker_gruber.muted);
    return header + body;
}

static int layout_file_row(struct json_object *paths, bool inline_preview, size_t byte,
                           int y, int top, int bottom, bool draw) {
    int height = ui(FILE_CHIP_HEIGHT), gap = ui(FILE_CHIP_GAP), pad = ui(FILE_CHIP_PAD);
    if (!paths) {
        if (draw) fitted_label("Invalid file reference.", chat_margin + pad, y + height / 2,
                               chat_width - 2 * pad, SMALL_TEXT_SIZE, clanker_gruber.muted);
        return height + gap;
    }
    File_Row_State *state = file_row_state(byte, false);
    size_t count = json_object_array_length(paths);
    int selected = inline_preview ? 0 : state ? state->selected : -1;
    int x = chat_margin, right = x + chat_width, dy = 0;
    bool enabled = draw && !chat_modal_open() && !transcript_scroll.over_resume &&
                   (sidebar_open || !CheckCollisionPointRec(ui_mouse_position(), sidebar_toggle()));
    if (!inline_preview) {
        for (size_t i = 0; i < count; ++i) {
            const char *path = file_reference(paths, i);
            if (!path) continue;
            const char *name = chat_file_name(path);
            int adorn = 3 * pad + 2 * FILE_ICON_SIZE;
            int w = clamp(text_width(name, SMALL_TEXT_SIZE) + adorn, 1, chat_width);
            if (x != chat_margin && x + w > right) { x = chat_margin; dy += height + gap; }
            Rectangle chip = {x, y + dy, w, height};
            if (draw && chip.y + chip.height > top && chip.y < bottom) {
                bool hover = file_hover(chip, top, bottom, enabled);
                bool open = selected == (int)i;
                if (hover) set_file_tip(path, chip);
                if (click(hover)) state = toggle_file_chip(byte, (int)i);
                over_control |= hover;
                DrawRectangleRec(chip, hover ? clanker_gruber.hover : clanker_gruber.panel);
                DrawRectangleLinesEx(chip, 1, open ? clanker_gruber.accent : clanker_gruber.border);
                int cy = (int)chip.y + height / 2;
                Color ink = open ? clanker_gruber.accent : clanker_gruber.muted;
                file_type_icon(chat_file_type(path), x + pad, cy, ink);
                fitted_label(name, x + 2 * pad + FILE_ICON_SIZE, cy, w - adorn, SMALL_TEXT_SIZE, clanker_gruber.text);
                file_chevron(x + w - pad - FILE_ICON_SIZE / 2, cy, open, ink);
            }
            x += w + gap;
        }
        dy += height + gap;
    }
    if (selected >= 0 && (size_t)selected < count) {
        const char *path = file_reference(paths, (size_t)selected);
        if (path) {
            if (draw && !state && y + dy < bottom && y + dy + ui(FILE_HEADER_HEIGHT + FILE_IMAGE_HEIGHT) > top)
                state = file_row_state(byte, true);
            dy += layout_file_preview(path, chat_margin, y + dy, chat_width, ui(FILE_IMAGE_HEIGHT), top, bottom,
                                      draw, enabled, false, state ? &state->scroll : NULL) + gap;
        }
    }
    return dy > 0 ? dy : height + gap;
}

static void draw_enlarged_file(int bottom) {
    if (!enlarged_file[0]) return;
    if (ui_key_pressed(KEY_ESCAPE)) { close_enlarged_file(); return; }
    DrawRectangle(0, 0, GetScreenWidth(), bottom, Fade(clanker_gruber.bg, 0.9f));
    int margin = ui(CHAT_MARGIN), width = GetScreenWidth() - 2 * margin;
    int height = bottom - 2 * margin - ui(FILE_HEADER_HEIGHT);
    if (width <= 0 || height <= 0) return;
    int total = layout_file_preview(enlarged_file, margin, 0, width, height, margin, bottom - margin,
                                    false, true, true, NULL);
    BeginScissorMode(margin, margin, width, bottom - 2 * margin);
    file_tip.text[0] = 0;
    layout_file_preview(enlarged_file, margin, (bottom - total) / 2, width, height, margin, bottom - margin,
                        true, true, true, &enlarged_file_scroll);
    if (enlarged_file[0]) draw_file_tip(margin, width, margin, bottom - margin);
    EndScissorMode();
}

static bool tool_is_open(uint64_t serial) {
    return all_tools_open != (tool_override == serial);
}

static size_t group_override_index(uint64_t serial) {
    const uint64_t *ids = (const uint64_t *)group_overrides.items;
    size_t i = 0;
    while (i < group_overrides.count && ids[i] != serial) ++i;
    return i;
}

static bool group_is_open(uint64_t serial) {
    return all_tools_open != (group_override_index(serial) < group_overrides.count);
}

static void toggle_group(uint64_t serial, size_t byte) {
    size_t i = group_override_index(serial);
    if (i < group_overrides.count) {
        uint64_t *ids = (uint64_t *)group_overrides.items;
        ids[i] = ids[--group_overrides.count];
    } else if (aids_array_append(&group_overrides, &serial) != AIDS_OK) {
        notice = "Could not toggle the tool group.";
        return;
    }
    if (byte < transcript_dirty_at) transcript_dirty_at = byte;
}

static void draw_tool_icon(Tool_Icon icon, int x, int y) {
    Color c = clanker_gruber.muted;
    switch (icon) {
    case TOOL_READ:
        DrawRectangleLines(x - 7, y - 5, 15, 11, c);
        DrawLine(x, y - 5, x, y + 5, c);
        break;
    case TOOL_EDIT:
        DrawLine(x - 6, y + 6, x + 5, y - 5, c);
        DrawLine(x - 6, y + 6, x - 6, y + 2, c);
        DrawLine(x - 6, y + 2, x + 2, y - 7, c);
        DrawLine(x + 2, y - 7, x + 5, y - 5, c);
        DrawLine(x - 2, y + 6, x + 7, y + 6, c);
        break;
    case TOOL_SHELL:
        DrawRectangleLines(x - 8, y - 6, 17, 13, c);
        DrawLine(x - 5, y - 3, x - 2, y, c);
        DrawLine(x - 2, y, x - 5, y + 3, c);
        DrawLine(x, y + 3, x + 5, y + 3, c);
        break;
    case TOOL_SEARCH:
        DrawCircleLines(x - 2, y - 2, 5, c);
        DrawLine(x + 2, y + 2, x + 6, y + 6, c);
        break;
    case TOOL_WRITE:
        DrawRectangleLines(x - 5, y - 7, 11, 15, c);
        DrawLine(x - 3, y, x + 3, y, c);
        DrawLine(x, y - 3, x, y + 3, c);
        break;
    case TOOL_MAIL:
        DrawRectangleLines(x - 8, y - 6, 17, 13, c);
        DrawLine(x - 7, y - 4, x, y + 1, c);
        DrawLine(x, y + 1, x + 7, y - 4, c);
        break;
    case TOOL_MCP:
        DrawLine(x - 7, y, x + 7, y, c);
        DrawLine(x, y, x, y - 6, c);
        DrawCircle(x - 7, y, 2, c);
        DrawCircle(x + 7, y, 2, c);
        DrawCircle(x, y - 6, 2, c);
        DrawCircleLines(x, y, 3, c);
        break;
    case TOOL_TODO:
        for (int dy = -5; dy <= 5; dy += 5) {
            DrawRectangle(x - 7, y + dy, 2, 2, c);
            DrawLine(x - 2, y + dy + 1, x + 7, y + dy + 1, c);
        }
        break;
    case TOOL_GENERIC:
        DrawRectangleLines(x - 5, y - 5, 11, 11, c);
        break;
    }
}

static void draw_tool_wrench(int x, int y) {
    static const Vector2 outline[] = {
        {5, -8}, {1, -8}, {-2, -5}, {-2, -2}, {-8, 4}, {-8, 6}, {-6, 8}, {-4, 8},
        {2, 2}, {5, 2}, {8, -1}, {8, -5}, {4, -1}, {1, -4}, {5, -8},
    };
    for (size_t i = 1; i < COUNT_OF(outline); ++i) {
        DrawLineEx((Vector2){x + outline[i - 1].x, y + outline[i - 1].y},
                   (Vector2){x + outline[i].x, y + outline[i].y}, 1.4f, clanker_gruber.muted);
    }
}

static const char *draw_tool_state(Agent_Tool_State state, int x, int y) {
    switch (state) {
    case AGENT_TOOL_COMPLETE:
        DrawLine(x - 5, y, x - 1, y + 4, tool_accent);
        DrawLine(x - 1, y + 4, x + 6, y - 4, tool_accent);
        return "Completed";
    case AGENT_TOOL_FAILED:
        DrawLine(x - 4, y - 4, x + 5, y + 5, error_color);
        DrawLine(x - 4, y + 4, x + 5, y - 5, error_color);
        return "Failed";
    case AGENT_TOOL_RUNNING: {
        double rotations = GetTime() / TOOL_SPINNER_PERIOD;
        float angle = (float)(rotations - (uint64_t)rotations) * 360.0f;
        Vector2 center = {x, y};
        DrawRing(center, 5, 7, 0, 360, 32, clanker_gruber.border);
        DrawRing(center, 5, 7, angle, angle + 125, 12, clanker_gruber.accent);
        return "Running";
    }
    case AGENT_TOOL_UNFINISHED:
        DrawLine(x - 4, y, x + 4, y, clanker_gruber.muted);
        return "Unfinished";
    }
    return "Unknown status";
}

static void draw_tool_chevron(int x, int y, bool expanded) {
    Color c = clanker_gruber.muted;
    if (expanded) {
        DrawLine(x - 4, y - 2, x, y + 2, c);
        DrawLine(x, y + 2, x + 4, y - 2, c);
    } else {
        DrawLine(x - 2, y - 4, x + 2, y, c);
        DrawLine(x + 2, y, x - 2, y + 4, c);
    }
}

static void draw_tool_target(Chat_Message message, Tool_Icon icon, int x, int y, int width) {
    if (!message.preview.len) {
        fitted_label(TextFormat("%.*s", (int)message.tool_name.len, message.tool_name.str),
                     x, y, width, SMALL_TEXT_SIZE, clanker_gruber.text);
        return;
    }
    Aids_String_Slice preview = message.preview;
    if (preview.len >= AGENT_TOOL_PREVIEW_CAP) preview.len = AGENT_TOOL_PREVIEW_CAP - 1;
    if (icon == TOOL_READ || icon == TOOL_EDIT || icon == TOOL_WRITE) {
        size_t at = preview.len;
        while (at && !platform_path_is_separator(preview.str[at - 1])) --at;
        if (at && at < preview.len) {
            const char *base = TextFormat("%.*s", (int)(preview.len - at), preview.str + at);
            const char *prefix = TextFormat("%.*s", (int)at, preview.str);
            int prefix_width = clamp(width - text_width(base, SMALL_TEXT_SIZE), 0, width);
            prefix_width = clamp(text_width(prefix, SMALL_TEXT_SIZE), 0, prefix_width);
            fitted_label(prefix, x, y, prefix_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
            fitted_label(base, x + prefix_width, y, width - prefix_width, SMALL_TEXT_SIZE, clanker_gruber.text);
            return;
        }
    } else if (icon == TOOL_SHELL) {
        size_t at = 0;
        while (at < preview.len && preview.str[at] != ' ' && preview.str[at] != '\t') ++at;
        const char *cmd = TextFormat("%.*s", (int)at, preview.str);
        const char *args = TextFormat("%.*s", (int)(preview.len - at), preview.str + at);
        int cmd_width = clamp(text_width(cmd, SMALL_TEXT_SIZE), 0, width);
        fitted_label(cmd, x, y, cmd_width, SMALL_TEXT_SIZE, clanker_gruber.accent);
        fitted_label(args, x + cmd_width, y, width - cmd_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
        return;
    }
    fitted_label(TextFormat("%.*s", (int)preview.len, preview.str), x, y, width, SMALL_TEXT_SIZE, clanker_gruber.text);
}

static int draw_tool_meta(const Tool_Display *info, int right, int cy, int max_width) {
    if (info->diff && !info->counts_incomplete) {
        const char *added = TextFormat("+%zu", info->added), *removed = TextFormat("-%zu", info->removed);
        int a = text_width(added, SMALL_TEXT_SIZE), r = text_width(removed, SMALL_TEXT_SIZE);
        int width = a + r + TOOL_ROW_PAD;
        if (width > max_width) return 0;
        fitted_label(added, right - width, cy, a, SMALL_TEXT_SIZE, tool_accent);
        fitted_label(removed, right - r, cy, r, SMALL_TEXT_SIZE, error_color);
        return width + TOOL_ROW_PAD;
    }
    if (!info->meta[0]) return 0;
    int width = text_width(info->meta, SMALL_TEXT_SIZE);
    if (width > max_width) return 0;
    fitted_label(info->meta, right - width, cy, width, SMALL_TEXT_SIZE, clanker_gruber.muted);
    return width + TOOL_ROW_PAD;
}

static bool tool_row_hover(Rectangle box, int top, int bottom) {
    Vector2 mouse = ui_mouse_position();
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(mouse, sidebar_toggle());
    return !chat_modal_open() && !under_toggle && !transcript_scroll.over_resume &&
           mouse.y >= top && mouse.y < bottom && CheckCollisionPointRec(mouse, box);
}

static void toggle_tool_details(uint64_t serial) {
    tool_override = tool_override == serial ? 0 : serial;
    transcript_dirty_at = 0;
}

static void draw_tool_border(int y, int height, bool last) {
    int right = chat_margin + chat_width;
    DrawRectangle(chat_margin, y, 1, height, tool_rule);
    DrawRectangle(right - 1, y, 1, height, tool_rule);
    DrawRectangle(chat_margin + (last ? 0 : 1), y + height - 1, chat_width - (last ? 0 : 2), 1, tool_rule);
}

static void draw_peer_route(Peer_Display peer, int x, int cy, int width) {
    const char *from = peer.from ? peer.from : "Unknown agent";
    const char *to = peer.to ? peer.to : "Unknown agent";
    int arrow_width = 2 * TOOL_ROW_PAD + 12;
    int available = width - arrow_width;
    if (available < 2 * editing.cell_width) return;
    int from_width = text_width(from, CHAT_TEXT_SIZE), to_width = text_width(to, CHAT_TEXT_SIZE);
    int from_max = clamp(available - to_width, available / 2, available - editing.cell_width);
    int used = clamp(from_width, 1, from_max);
    fitted_label(from, x, cy, used, CHAT_TEXT_SIZE, clanker_gruber.text);
    int arrow = x + used + TOOL_ROW_PAD;
    DrawLine(arrow, cy, arrow + 11, cy, clanker_gruber.muted);
    DrawLine(arrow + 7, cy - 4, arrow + 11, cy, clanker_gruber.muted);
    DrawLine(arrow + 11, cy, arrow + 7, cy + 4, clanker_gruber.muted);
    fitted_label(to, x + used + arrow_width, cy, available - used, CHAT_TEXT_SIZE, clanker_gruber.text);
}

static void draw_peer_row(Chat_Message event, const Transcript_Row *row, int y, int top, int bottom, bool first, bool last) {
    if (y + row->height <= top || y >= bottom) return;
    int header = ui(TOOL_ROW_HEIGHT), cy = y + header / 2;
    Rectangle box = {chat_margin, y, chat_width, header};
    bool expanded = tool_is_open(event.tool_serial);
    bool hover = tool_row_hover(box, top, bottom);
    Peer_Display peer = peer_display(row->payload);
    bool expandable = peer.body.len != 0;
    if (hover && expandable) {
        over_control = true;
        if (click(true)) toggle_tool_details(event.tool_serial);
    }
    if (hover || (expanded && expandable)) DrawRectangleRec(box, tool_hover);
    if (first) DrawRectangle(chat_margin, y, chat_width, 1, tool_rule);
    int left = chat_margin + TOOL_ROW_PAD;
    int state = chat_margin + chat_width - TOOL_ROW_PAD - TOOL_ICON_SLOT / 2;
    int target = left + 2 * TOOL_ICON_SLOT;
    if (expandable) draw_tool_chevron(left + TOOL_ICON_SLOT / 2, cy, expanded);
    draw_tool_icon(TOOL_MAIL, left + TOOL_ICON_SLOT * 3 / 2, cy);
    draw_peer_route(peer, target, cy, state - TOOL_ICON_SLOT - target);
    draw_tool_state(event.tool_state, state, cy);
    if (expanded && row->markdown_rows) {
        draw_markdown_bubble((Chat_Message){.text = peer.body}, row, y + header, top, bottom);
        DrawRectangle(chat_margin, y + header, chat_width, 1, tool_rule);
    }
    draw_tool_border(y, row->height, last);
}

static void draw_btw_row(Chat_Message message, const Transcript_Row *row, int y, int top, int bottom) {
    if (y + row->height <= top || y >= bottom) return;
    int header = ui(TOOL_ROW_HEIGHT), cy = y + header / 2;
    Rectangle box = {chat_margin, y, chat_width, header};
    bool hover = tool_row_hover(box, top, bottom);
    const char *question = payload_field(row->payload, AGENT_BTW_QUESTION);
    const char *answer = payload_field(row->payload, AGENT_BTW_ANSWER);
    if (hover) {
        over_control = true;
        if (click(true)) toggle_tool_details(message.tool_serial);
    }
    if (hover || row->markdown_rows) DrawRectangleRec(box, tool_hover);
    DrawRectangle(chat_margin, y, chat_width, 1, tool_rule);
    int left = chat_margin + TOOL_ROW_PAD, command = left + TOOL_ICON_SLOT;
    int state = chat_margin + chat_width - TOOL_ROW_PAD - TOOL_ICON_SLOT / 2;
    int command_width = text_width(AGENT_BTW_COMMAND, CHAT_TEXT_SIZE), target = command + command_width + TOOL_ROW_PAD;
    draw_tool_chevron(left + TOOL_ICON_SLOT / 2, cy, row->markdown_rows != 0);
    fitted_label(AGENT_BTW_COMMAND, command, cy, command_width, CHAT_TEXT_SIZE, clanker_gruber.accent);
    if (question) {
        question += strspn(question, " \t\r\n");
        size_t size = strcspn(question, "\r\n");
        if (size > BTW_PREVIEW_LIMIT) {
            size = BTW_PREVIEW_LIMIT;
            while (size && ((unsigned char)question[size] & 0xC0) == 0x80) --size;
        }
        fitted_label(TextFormat("%.*s", (int)size, question), target, cy, state - TOOL_ICON_SLOT - target,
                     CHAT_TEXT_SIZE, clanker_gruber.text);
    }
    if (message.tool_state == AGENT_TOOL_UNFINISHED) DrawLine(state - 4, cy, state + 4, cy, clanker_gruber.accent);
    else draw_tool_state(message.tool_state, state, cy);
    if (row->markdown_rows) {
        // The text has the question too. The copy button gives only the answer.
        const char *copy = answer ? answer : question ? question : "";
        draw_markdown_bubble((Chat_Message){.text = aids_string_slice_from_cstr(copy)}, row, y + header, top, bottom);
        DrawRectangle(chat_margin, y + header, chat_width, 1, tool_rule);
    }
    draw_tool_border(y, row->height, true);
}

static bool measure_btw(Chat_Message message, Transcript_Row *row) {
    row->kind = TRANSCRIPT_BTW;
    row->height = ui(TOOL_ROW_HEIGHT);
    row->payload = parse_transcript_payload(message.text);
    if (!tool_is_open(message.tool_serial)) return true;
    const char *question = payload_field(row->payload, AGENT_BTW_QUESTION);
    const char *answer = payload_field(row->payload, AGENT_BTW_ANSWER);
    Aids_String_Builder text;
    aids_string_builder_init(&text);
    int padding = 2 * ui(BUBBLE_PADDING);
    bool ok = aids_string_builder_append(&text, "%s", question ? question : "") == AIDS_OK &&
              (!answer || aids_string_builder_append(&text, "\n\n---\n\n%s", answer) == AIDS_OK);
    if (ok) {
        row->markdown_rows = chat_markdown_layout(aids_string_slice_from_parts(text.items.items, text.items.count),
                                                  bubble_columns(), &transcript_glyphs);
        ok = row->markdown_rows >= 0 && row->markdown_rows <= (INT_MAX - row->height - padding) / editing.line_height;
    }
    aids_string_builder_free(&text);
    if (!ok) {
        json_object_put(row->payload);
        return false;
    }
    if (row->markdown_rows) row->height += row->markdown_rows * editing.line_height + padding;
    row->glyph_count = transcript_glyphs.count - row->glyph_at;
    return true;
}

static int layout_tool_row(Chat_Message message, Aids_String_Slice details, const Tool_Display *info,
                           int y, int top, int bottom, bool draw, bool first, bool last) {
    int height = ui(TOOL_ROW_HEIGHT);
    bool expandable = details.len != 0, expanded = expandable && tool_is_open(message.tool_serial);
    if (!draw) return height + (expanded ? layout_tool_details(details, info->diff, 0, top, bottom, false) : 0);
    Rectangle box = {chat_margin, y, chat_width, height};
    Vector2 mouse = ui_mouse_position();
    bool hover = tool_row_hover(box, top, bottom);
    if (hover && expandable) {
        over_message = true;
        if (click(true)) toggle_tool_details(message.tool_serial);
    }
    int left = chat_margin, right = chat_margin + chat_width;
    if (y + height > top && y < bottom) {
        if (hover || expanded) DrawRectangleRec(box, tool_hover);
        if (first) DrawRectangle(left, y, chat_width, 1, tool_rule);
        int x = left + TOOL_ROW_PAD, cy = y + height / 2;
        int arrow = right - TOOL_ROW_PAD - TOOL_ICON_SLOT / 2;
        int state = arrow - TOOL_ICON_SLOT;
        Tool_Icon icon = chat_tool_icon(message.tool_name);
        draw_tool_icon(icon, x + TOOL_ICON_SLOT / 2, cy);
        int target_x = x + TOOL_ICON_SLOT, target_right = state - TOOL_ICON_SLOT / 2 - TOOL_ROW_PAD;
        int target_width = clamp(target_right - target_x, 0, chat_width);
        target_width -= draw_tool_meta(info, target_right, cy, clamp(target_width - TOOL_ICON_SLOT, 0, chat_width));
        const char *status = draw_tool_state(message.tool_state, state, cy);
        if (hover && mouse.x >= x && mouse.x < target_x) {
            fitted_label(TextFormat("%.*s", (int)message.tool_name.len, message.tool_name.str),
                         target_x, cy, target_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
        } else if (hover && mouse.x >= state - TOOL_ICON_SLOT / 2 && mouse.x < state + TOOL_ICON_SLOT / 2) {
            fitted_label(status, target_x, cy, target_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
        } else draw_tool_target(message, icon, target_x, cy, target_width);
        if (expandable) draw_tool_chevron(arrow, cy, expanded);
    }
    if (expanded) height += layout_tool_details(details, info->diff, y + height, top, bottom, true);
    draw_tool_border(y, height, last);
    return height;
}

static void draw_tool_group(const Transcript_Row *row, const char *transcript_text, int y, int top, int bottom) {
    const Tool_Group *group = &row->group;
    if (y + row->height <= top || y >= bottom) return;
    Rectangle box = {chat_margin, y, chat_width, row->height};
    Vector2 mouse = ui_mouse_position();
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(mouse, sidebar_toggle());
    bool hover = !chat_modal_open() && !under_toggle && !transcript_scroll.over_resume &&
                 mouse.y >= top && mouse.y < bottom && CheckCollisionPointRec(mouse, box);
    if (hover) {
        over_control = true;
        if (ui_mouse_pressed(MOUSE_BUTTON_LEFT)) toggle_group(group->serial, row->byte);
    }
    DrawRectangleRec(box, hover ? tool_hover : clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, tool_rule);
    int x = chat_margin + TOOL_ROW_PAD, cy = y + row->height / 2;
    int state_x = chat_margin + chat_width - TOOL_ROW_PAD - TOOL_ICON_SLOT / 2;
    int target_x = x + 2 * TOOL_ICON_SLOT, target_right = state_x - TOOL_ICON_SLOT / 2 - TOOL_ROW_PAD;
    draw_tool_chevron(x + TOOL_ICON_SLOT / 2, cy, group->expanded);
    bool active = group->state == AGENT_TOOL_RUNNING;
    char meta[TOOL_METADATA_CAP] = {0};
    if (active && !group->expanded && group->count > 1)
        snprintf(meta, sizeof meta, "+%zu %s", group->count - 1, group->count == 2 ? "call" : "calls");
    else if (!active && group->timed == group->count)
        snprintf(meta, sizeof meta, "%s%.2fs", group->observed ? "~" : "", group->seconds);
    int meta_width = text_width(meta, SMALL_TEXT_SIZE);
    if (meta_width > 0 && meta_width + TOOL_ICON_SLOT < target_right - target_x) {
        fitted_label(meta, target_right - meta_width, cy, meta_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
        target_right -= meta_width + TOOL_ROW_PAD;
    }
    if (group->state == AGENT_TOOL_UNFINISHED) DrawLine(state_x - 4, cy, state_x + 4, cy, clanker_gruber.accent);
    else draw_tool_state(group->state, state_x, cy);
    if (active) {
        size_t active_byte = group->latest_running == SIZE_MAX ? group->latest : group->latest_running;
        const char *latest = transcript_text + active_byte;
        Chat_Message call = next_message(&latest);
        if (call.peer) {
            draw_tool_icon(TOOL_MAIL, x + TOOL_ICON_SLOT * 3 / 2, cy);
            draw_peer_route(peer_display(row->payload), target_x, cy, target_right - target_x);
        } else {
            Tool_Icon icon = chat_tool_icon(call.tool_name);
            draw_tool_icon(icon, x + TOOL_ICON_SLOT * 3 / 2, cy);
            Aids_String_Slice title = call.preview.len ? call.preview : call.tool_name;
            fitted_label(TextFormat("%.*s", (int)title.len, title.str), target_x, cy, target_right - target_x,
                         CHAT_TEXT_SIZE, clanker_gruber.text);
        }
    } else {
        draw_tool_wrench(x + TOOL_ICON_SLOT * 3 / 2, cy);
        const char *title = TextFormat("%zu tool %s", group->count, group->count == 1 ? "call" : "calls");
        if (hover && group->state == AGENT_TOOL_UNFINISHED && mouse.x >= state_x - TOOL_ICON_SLOT / 2) title = "Interrupted";
        fitted_label(title, target_x, cy, target_right - target_x, CHAT_TEXT_SIZE, clanker_gruber.text);
    }
}

static Rectangle scroll_thumb(Rectangle track, int content_height, int offset, int max_offset) {
    Rectangle thumb = track;
    float height = track.height * track.height / content_height;
    float minimum = ui(TRANSCRIPT_THUMB_MIN);
    // Leave room to drag, even when the viewport is very short.
    if (minimum > track.height / 2) minimum = track.height / 2;
    thumb.height = height < minimum ? minimum : height;
    thumb.y += (track.height - thumb.height) * offset / max_offset;
    return thumb;
}

static void set_transcript_offset(int offset, int max_offset) {
    transcript_scroll.offset = clamp(offset, 0, max_offset);
    transcript_scroll.detached = transcript_scroll.offset < max_offset;
}

static bool update_transcript_scroll(Rectangle area, Rectangle gutter, Rectangle track,
                                     int content_height, bool enabled) {
    int max_offset = content_height > (int)area.height ? content_height - (int)area.height : 0;
    if (!max_offset) { follow_transcript(); return false; }
    transcript_scroll.offset = transcript_scroll.detached ? clamp(transcript_scroll.offset, 0, max_offset) : max_offset;
    if (!enabled || !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) transcript_scroll.dragging = false;
    if (!enabled) return false;

    Vector2 mouse = ui_mouse_position();
    bool hover = CheckCollisionPointRec(mouse, gutter);
    float wheel = hover || CheckCollisionPointRec(mouse, area) ? ui_mouse_wheel() : 0;
    const Rectangle *file_areas = (const Rectangle *)file_scroll_areas.items;
    for (size_t i = 0; wheel && i < file_scroll_areas.count; ++i)
        if (CheckCollisionPointRec(mouse, file_areas[i])) wheel = 0;
    if (wheel) set_transcript_offset(transcript_scroll.offset - (int)(wheel * ui(TRANSCRIPT_SCROLL_STEP)), max_offset);
    if (editor_key_step(KEY_PAGE_UP)) set_transcript_offset(transcript_scroll.offset - (int)area.height, max_offset);
    if (editor_key_step(KEY_PAGE_DOWN)) set_transcript_offset(transcript_scroll.offset + (int)area.height, max_offset);

    Rectangle thumb = scroll_thumb(track, content_height, transcript_scroll.offset, max_offset);
    if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) {
        transcript_scroll.dragging = true;
        transcript_scroll.grab = mouse.y >= thumb.y && mouse.y < thumb.y + thumb.height ?
                                 mouse.y - thumb.y : thumb.height / 2;
    }
    if (transcript_scroll.dragging) {
        float fraction = (mouse.y - track.y - transcript_scroll.grab) / (track.height - thumb.height);
        int offset = fraction <= 0 ? 0 : fraction >= 1 ? max_offset : (int)(fraction * max_offset + 0.5f);
        set_transcript_offset(offset, max_offset);
    }
    return hover || transcript_scroll.dragging;
}

static Rectangle transcript_resume_button(Rectangle area) {
    int margin = ui(TRANSCRIPT_RESUME_MARGIN), height = ui(TRANSCRIPT_RESUME_HEIGHT);
    if (!transcript_scroll.detached || area.width <= 2 * margin || area.height < height + 2 * margin)
        return (Rectangle){0};
    int width = clamp(ui(TRANSCRIPT_RESUME_WIDTH), 1, (int)area.width - 2 * margin);
    return (Rectangle){area.x + (area.width - width) / 2, area.y + area.height - height - margin, width, height};
}

static bool resume_transcript_on_click(Rectangle button, int max_offset, bool enabled) {
    if (!enabled || transcript_scroll.dragging || !button.width || !CheckCollisionPointRec(ui_mouse_position(), button))
        return false;
    if (ui_mouse_pressed(MOUSE_BUTTON_LEFT)) set_transcript_offset(max_offset, max_offset);
    return true;
}

static void draw_transcript_resume(Rectangle button, bool hover) {
    DrawRectangleRec((Rectangle){button.x, button.y + 3, button.width, button.height}, (Color){0, 0, 0, 120});
    DrawRectangleRec(button, hover ? clanker_gruber.hover : clanker_gruber.panel);
    DrawRectangleLinesEx(button, 1, hover ? clanker_gruber.accent : clanker_gruber.border);
    int x = (int)button.x + 17, y = (int)(button.y + button.height / 2);
    DrawLine(x, y - 5, x, y + 4, clanker_gruber.accent);
    DrawLine(x - 4, y, x, y + 4, clanker_gruber.accent);
    DrawLine(x, y + 4, x + 4, y, clanker_gruber.accent);
    fitted_label("Resume autoscroll", x + 13, y, (int)button.width - 40, SMALL_TEXT_SIZE, clanker_gruber.accent);
}

static bool append_transcript_row(const Transcript_Row *row) {
    if (row->height > INT_MAX - row->y || aids_array_append(&transcript_rows, row) != AIDS_OK) {
        json_object_put(row->payload);
        return false;
    }
    transcript_height = row->y + row->height;
    return true;
}

static bool measure_tool_group(const char *text, const char **cursor, Chat_Message message, Transcript_Row head,
                               int top, int bottom) {
    head.kind = TRANSCRIPT_GROUP;
    head.height = ui(TOOL_ROW_HEIGHT);
    Tool_Group group = {.serial = message.tool_serial, .latest_running = SIZE_MAX, .expanded = group_is_open(message.tool_serial)};
    size_t index = transcript_rows.count, byte = head.byte;
    bool live = view.live_size != 0 && byte >= view.history_end;
    bool failed = false, running = false, pending_peer = false, unfinished = false, trailing;
    if (!append_transcript_row(&head)) return false;
    for (;;) {
        group.latest = byte;
        ++group.count;
        failed |= message.tool_state == AGENT_TOOL_FAILED;
        if (message.tool_state == AGENT_TOOL_RUNNING) { running = true; group.latest_running = byte; }
        pending_peer |= message.peer && message.tool_state == AGENT_TOOL_RUNNING;
        unfinished |= message.tool_state == AGENT_TOOL_UNFINISHED;
        Transcript_Row call = {.kind = TRANSCRIPT_TOOL, .byte = byte, .end = (size_t)(*cursor - text),
            .y = transcript_height, .glyph_at = transcript_glyphs.count, .tool_at = transcript_tool_text.items.count,
            .call.header = index};
        Tool_Display *info = &call.call.display;
        if (!message.peer && !chat_tool_display(message.text, chat_tool_icon(message.tool_name), message.tool_state == AGENT_TOOL_FAILED,
                                                info, group.expanded ? &transcript_tool_text : NULL)) return false;
        if (info->timed) {
            ++group.timed;
            group.seconds += info->seconds;
            group.observed |= info->observed;
        }
        if (group.expanded) {
            call.tool_len = transcript_tool_text.items.count - call.tool_at;
            Aids_String_Slice details = call.tool_len ? aids_string_slice_from_parts(
                transcript_tool_text.items.items + call.tool_at, call.tool_len) : (Aids_String_Slice){0};
            if (message.peer) {
                call.payload = parse_transcript_payload(message.text);
                call.height = ui(TOOL_ROW_HEIGHT);
                if (tool_is_open(message.tool_serial)) {
                    Peer_Display peer = peer_display(call.payload);
                    call.markdown_rows = chat_markdown_layout(peer.body, bubble_columns(), &transcript_glyphs);
                    int padding = 2 * ui(BUBBLE_PADDING);
                    if (call.markdown_rows < 0 ||
                        call.markdown_rows > (INT_MAX - call.height - padding) / editing.line_height) {
                        json_object_put(call.payload);
                        return false;
                    }
                    if (call.markdown_rows) call.height += call.markdown_rows * editing.line_height + padding;
                    call.glyph_count = transcript_glyphs.count - call.glyph_at;
                }
            } else call.height = layout_tool_row(message, details, info, 0, top, bottom, false, false, false);
            if (!append_transcript_row(&call)) return false;
        }
        // A queue preview is not a delivered message and does not close a live group.
        const char *next = *cursor;
        Chat_Message following = next_message(&next);
        trailing = !**cursor || following.queued;
        byte = (size_t)(*cursor - text);
        bool next_live = view.live_size != 0 && byte >= view.history_end;
        if (!following.tool_serial || following.background || following.btw ||
            (view.live_size && live != next_live && !message.peer && !following.peer)) break;
        live |= next_live;
        message = following;
        *cursor = next;
    }
    group.state = pending_peer || (live && (trailing || running)) ? AGENT_TOOL_RUNNING : failed ? AGENT_TOOL_FAILED :
                  unfinished || running ? AGENT_TOOL_UNFINISHED : AGENT_TOOL_COMPLETE;
    if (group.state == AGENT_TOOL_RUNNING) {
        const char *active = text + (group.latest_running == SIZE_MAX ? group.latest : group.latest_running);
        Chat_Message call = next_message(&active);
        if (call.peer) head.payload = parse_transcript_payload(call.text);
    }
    head.group = group;
    // Expanded headers precede their children in the layout cache. Keep row ends sorted.
    if (!group.expanded) head.end = (size_t)(*cursor - text);
    ((Transcript_Row *)transcript_rows.items)[index] = head;
    return true;
}

static bool measure_transcript(const char *text, int top, int bottom) {
    size_t keep = 0, byte = 0;
    bool previous_tool = false;
    transcript_height = 0;
    transcript_glyphs.count = 0;
    transcript_tool_text.items.count = 0;
    if (transcript_layout_width != chat_width) message_selection = (Message_Selection){0};
    if (transcript_layout_width == chat_width) {
        const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
        size_t hi = transcript_rows.count;
        while (keep < hi) {
            size_t mid = keep + (hi - keep) / 2;
            if (rows[mid].end < transcript_dirty_at) keep = mid + 1;
            else hi = mid;
        }
        if (keep < transcript_rows.count && rows[keep].kind == TRANSCRIPT_TOOL) keep = rows[keep].call.header;
        if (keep) {
            Transcript_Row last = rows[keep - 1];
            byte = last.end;
            previous_tool = last.kind != TRANSCRIPT_TEXT;
            transcript_glyphs.count = last.glyph_at + last.glyph_count;
            transcript_tool_text.items.count = last.tool_at + last.tool_len;
            transcript_height = last.y + last.height;
        }
    }
    trim_transcript_rows(keep);
    for (const char *p = text + byte; *p;) {
        Transcript_Row row = {.byte = (size_t)(p - text), .y = transcript_height,
                              .glyph_at = transcript_glyphs.count, .tool_at = transcript_tool_text.items.count};
        Chat_Message message = next_message(&p);
        row.end = (size_t)(p - text);
        if (message.background) {
            row.kind = TRANSCRIPT_BACKGROUND;
            Tool_Display *info = &row.call.display;
            if (!chat_tool_display(message.text, TOOL_MCP, message.tool_state == AGENT_TOOL_FAILED,
                                   info, &transcript_tool_text)) goto failed;
            row.tool_len = transcript_tool_text.items.count - row.tool_at;
            Aids_String_Slice details = row.tool_len ? aids_string_slice_from_parts(
                transcript_tool_text.items.items + row.tool_at, row.tool_len) : (Aids_String_Slice){0};
            row.height = layout_tool_row(message, details, info, 0, top, bottom, false, true, true);
            if (!append_transcript_row(&row)) goto failed;
            previous_tool = true;
            continue;
        }
        if (message.btw) {
            if (!measure_btw(message, &row) || !append_transcript_row(&row)) goto failed;
            previous_tool = true;
            continue;
        }
        if (message.tool_serial) {
            if (!measure_tool_group(text, &p, message, row, top, bottom)) goto failed;
            previous_tool = true;
            continue;
        }
        if (message.files) {
            row.kind = TRANSCRIPT_FILES;
            if (previous_tool) row.y += ui(BUBBLE_GAP);
            row.payload = file_references(message);
            row.height = layout_file_row(row.payload, message.inline_preview, row.byte, 0, top, bottom, false);
            if (!append_transcript_row(&row)) goto failed;
            previous_tool = true;
            continue;
        }
        row.markdown_rows = chat_markdown_layout(message.text, bubble_columns(), &transcript_glyphs);
        int chrome = 2 * ui(BUBBLE_PADDING) + ui(BUBBLE_GAP) + (message.queued ? QUEUED_LABEL_HEIGHT : 0);
        if (row.markdown_rows < 0 || row.markdown_rows > (INT_MAX - chrome) / editing.line_height) goto failed;
        if (!row.markdown_rows) continue;
        row.glyph_count = transcript_glyphs.count - row.glyph_at;
        row.height = row.markdown_rows * editing.line_height + chrome;
        int gap = previous_tool ? ui(BUBBLE_GAP) : 0;
        if (gap > INT_MAX - row.y) goto failed;
        row.y += gap;
        if (!append_transcript_row(&row)) goto failed;
        previous_tool = false;
    }
    transcript_layout_width = chat_width;
    transcript_dirty_at = SIZE_MAX;
    return true;

failed:
    trim_transcript_rows(0);
    transcript_dirty_at = 0;
    notice = "Could not lay out chat transcript.";
    return false;
}

static size_t first_visible_row(const Transcript_Row *rows, size_t count, int offset) {
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (rows[mid].y <= offset) lo = mid + 1;
        else hi = mid;
    }
    return lo ? lo - 1 : 0;
}

static Rectangle message_text_box(const Transcript_Row *row, int y) {
    int x = chat_margin + ui(BUBBLE_PADDING), height = row->markdown_rows * editing.line_height;
    return (Rectangle){x, y + row->height - ui(BUBBLE_GAP) - ui(BUBBLE_PADDING) - height,
                       bubble_text_right() - x, height};
}

static size_t message_caret(const Transcript_Row *row, Rectangle box, Vector2 mouse) {
    if (mouse.y < box.y) return 0;
    if (mouse.y >= box.y + box.height) return row->glyph_count;
    int line = (int)((mouse.y - box.y) / editing.line_height);
    float column = (mouse.x - box.x) / editing.cell_width;
    const Markdown_Glyph *glyphs = message_glyphs(row);
    size_t lo = 0, hi = row->glyph_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const Markdown_Glyph *glyph = &glyphs[mid];
        if (glyph->row < line || (glyph->row == line && glyph->column + 0.5f <= column)) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static const Transcript_Row *selected_message(void) {
    if (!message_selection.end) return NULL;
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    size_t lo = 0, hi = transcript_rows.count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (rows[mid].byte < message_selection.byte) lo = mid + 1;
        else hi = mid;
    }
    if (lo == transcript_rows.count || rows[lo].kind != TRANSCRIPT_TEXT ||
        rows[lo].byte != message_selection.byte || rows[lo].end != message_selection.end) return NULL;
    return rows + lo;
}

static void copy_message_selection(const Transcript_Row *row) {
    size_t first, end;
    message_selection_bounds(&first, &end);
    if (first == end || end > row->glyph_count) return;
    Aids_String_Builder text = {.items.item_size = 1};
    if (!chat_markdown_selection(message_glyphs(row) + first, end - first, &text)) notice = "Could not copy text.";
    else if (text.items.count) copy_transcript_text(aids_string_slice_from_parts(text.items.items, text.items.count));
    aids_string_builder_free(&text);
}

static void update_message_selection(Rectangle area, bool enabled, bool modal) {
    if (modal) {
        message_selection.dragging = false;
        return;
    }
    Vector2 mouse = ui_mouse_position();
    int origin = (int)area.y - transcript_scroll.offset;
    bool pressed = ui_mouse_pressed(MOUSE_BUTTON_LEFT);
    if (pressed) message_selection = (Message_Selection){0};
    if (enabled && transcript_rows.count && CheckCollisionPointRec(mouse, area)) {
        const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
        const Transcript_Row *row = rows + first_visible_row(rows, transcript_rows.count, (int)mouse.y - origin);
        Rectangle box = message_text_box(row, origin + row->y);
        if (row->kind == TRANSCRIPT_TEXT && row->glyph_count && CheckCollisionPointRec(mouse, box)) {
            editing.over_field = true;
            if (pressed) {
                size_t caret = message_caret(row, box, mouse);
                message_selection = (Message_Selection){row->byte, row->end, caret, caret, true};
                draft_edit.focused = question_edit.focused = false;
            }
        }
    }
    const Transcript_Row *row = selected_message();
    if (!row) {
        message_selection = (Message_Selection){0};
        return;
    }
    if (message_selection.dragging) {
        message_selection.caret = message_caret(row, message_text_box(row, origin + row->y), mouse);
        message_selection.dragging = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        editing.over_field |= message_selection.dragging;
    }
    bool editor_focused = view.question.id ? question_edit.focused : draft_edit.focused;
    if (!editor_focused && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && ui_key_pressed(KEY_C))
        copy_message_selection(row);
}

static void draw_transcript(int top, int bottom) {
    transcript_scroll.over_resume = false;
    const char *text = (const char *)transcript.items.items;
    bool empty = !transcript.items.count || !*text;
    if (bottom <= top || empty) {
        if (empty) trim_transcript_rows(0);
        transcript_scroll.dragging = false;
        message_selection.dragging = false;
        return;
    }
    bool modal = chat_modal_open();
    if (!modal && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && ui_key_pressed(KEY_O)) {
        all_tools_open = !all_tools_open;
        tool_override = 0;
        group_overrides.count = 0;
        transcript_dirty_at = 0;
    }
    if ((transcript_dirty_at != SIZE_MAX || transcript_layout_width != chat_width) && !measure_transcript(text, top, bottom)) return;
    Rectangle area = {chat_margin, top, chat_width, bottom - top};
    Rectangle gutter = {area.x + area.width, top, chat_margin, area.height};
    Rectangle track = {gutter.x + (chat_margin - ui(TRANSCRIPT_SCROLLBAR_WIDTH)) / 2, top,
                       ui(TRANSCRIPT_SCROLLBAR_WIDTH), area.height};
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(ui_mouse_position(), sidebar_toggle());
    bool active = update_transcript_scroll(area, gutter, track, transcript_height,
                                           !modal && (!under_toggle || transcript_scroll.dragging));
    Rectangle resume = transcript_resume_button(area);
    transcript_scroll.over_resume = resume_transcript_on_click(resume, transcript_height - (bottom - top), !modal);
    over_control |= active || transcript_scroll.over_resume;
    update_message_selection(area, !under_toggle && !active && !transcript_scroll.over_resume, modal);
    file_scroll_areas.count = 0;
    file_tip.text[0] = 0;
    BeginScissorMode(chat_margin, top, chat_width, bottom - top);
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    size_t first = first_visible_row(rows, transcript_rows.count, transcript_scroll.offset);
    for (size_t i = first; i < transcript_rows.count; ++i) {
        int y = top - transcript_scroll.offset + rows[i].y;
        if (y >= bottom) break;
        const Transcript_Row *row = &rows[i];
        if (row->kind == TRANSCRIPT_GROUP) {
            draw_tool_group(row, text, y, top, bottom);
            continue;
        }
        const char *p = text + row->byte;
        Chat_Message message = next_message(&p);
        if (row->kind == TRANSCRIPT_TOOL || row->kind == TRANSCRIPT_BACKGROUND) {
            bool first_tool = message.background || i == row->call.header + 1;
            bool last_tool = message.background || i + 1 == transcript_rows.count || rows[i + 1].kind != TRANSCRIPT_TOOL;
            Aids_String_Slice details = row->tool_len ? aids_string_slice_from_parts(
                transcript_tool_text.items.items + row->tool_at, row->tool_len) : (Aids_String_Slice){0};
            if (message.peer) draw_peer_row(message, row, y, top, bottom, first_tool, last_tool);
            else layout_tool_row(message, details, &row->call.display, y, top, bottom, true, first_tool, last_tool);
        } else if (row->kind == TRANSCRIPT_BTW) {
            draw_btw_row(message, row, y, top, bottom);
        } else if (row->kind == TRANSCRIPT_FILES) {
            if (!enlarged_file[0] && y + row->height > top)
                layout_file_row(row->payload, message.inline_preview, row->byte, y, top, bottom, true);
        } else draw_markdown_bubble(message, row, y, top, bottom);
    }
    draw_file_tip(chat_margin, chat_width, top, bottom);
    if (resume.width && transcript_scroll.detached) draw_transcript_resume(resume, transcript_scroll.over_resume);
    EndScissorMode();
    if (transcript_height > bottom - top) {
        DrawRectangleRec(track, clanker_gruber.panel);
        DrawRectangleRec(scroll_thumb(track, transcript_height, transcript_scroll.offset, transcript_height - (bottom - top)),
                         active ? clanker_gruber.muted : clanker_gruber.border);
    }
}

static const char *opening_status(void) {
    static char text[AGENT_STATUS_CAP];
    if (!view.opening_queued) return NULL;
    const Agent_Summary *agent = selected_agent();
    size_t harness = harness_index(agent->provider);
    snprintf(text, sizeof text, OPENING_STATUS_FORMAT,
             harness < COUNT_OF(harnesses) ? harnesses[harness].label : agent->provider);
    return text;
}

static const char *status_message(void) {
    if (notice) return notice;
    if (registry_notice) return registry_notice;
    if (view.opening_queued) return opening_status();
    if (view.status[0] && strcmp(view.status, AGENT_STATUS_READY) && strcmp(view.status, AGENT_STATUS_STARTING) &&
        strcmp(view.status, AGENT_STATUS_WORKING) && strcmp(view.status, AGENT_STATUS_STOPPED) &&
        strcmp(view.status, AGENT_STATUS_REDIRECTING) && strcmp(view.status, AGENT_STATUS_CANCELLING)) {
        return view.status;
    }
    return NULL;
}

static void draw_status(int y, const char *status) {
    BeginScissorMode(chat_margin, y, chat_width, editing.line_height);
    draw_text(status, chat_margin, y, clanker_gruber.muted);
    EndScissorMode();
}

static int text_width(const char *text, int size) {
    return (int)(MeasureTextEx(chat_fonts[size], text, size, 0).x + 0.5f);
}

static void label(const char *text, int x, int cy, int size, Color color) {
    DrawTextEx(chat_fonts[size], text, (Vector2){x, cy - size / 2}, size, 0, color);
}

static const char *fit_label_suffix(const char *text, Font font, int width, int size, const char *ellipsis) {
    if (width <= 0) return NULL;
    if (!font.texture.id || !*text) return text;
    // MeasureTextEx sums glyph advances at zero spacing and uses the widest line.
    float limit = (width + 0.5f) * font.baseSize / size;
    float tail = MeasureTextEx(font, ellipsis, font.baseSize, 0).x;
    float line = 0, widest = 0;
    const char *end = text;
    for (const char *p = text; *p;) {
        int bytes;
        int codepoint = GetCodepointNext(p, &bytes);
        p += bytes;
        if (codepoint == '\n') {
            if (line > widest) widest = line;
            if (widest >= limit) break;
            line = 0;
        } else {
            int i = GetGlyphIndex(font, codepoint);
            const GlyphInfo *glyph = &font.glyphs[i];
            line += glyph->advanceX > 0 ? glyph->advanceX : font.recs[i].width + glyph->offsetX;
        }
        if (line + tail < limit) end = p;
    }
    if (widest < limit && line < limit) return text;
    if (tail >= limit) return NULL;
    aids_string_builder_clear(&fitted_text);
    Aids_String_Slice prefix = aids_string_slice_from_parts((const unsigned char *)text, (size_t)(end - text));
    if (aids_string_builder_append_slice(&fitted_text, prefix) != AIDS_OK ||
        aids_string_builder_append_slice(&fitted_text, aids_string_slice_from_parts(
            (const unsigned char *)ellipsis, strlen(ellipsis) + 1)) != AIDS_OK) {
        notice = "Could not fit a label.";
        return NULL;
    }
    return (const char *)fitted_text.items.items;
}

static const char *fit_label(const char *text, Font font, int width, int size) {
    return fit_label_suffix(text, font, width, size, "\xe2\x80\xa6");
}

static void fitted_label(const char *text, int x, int cy, int width, int size, Color color) {
    const char *fitted = fit_label(text, chat_fonts[size], width, size);
    if (fitted) label(fitted, x, cy, size, color);
}

static const Rectangle *control_clip;

static bool control_hover(Rectangle box, bool enabled) {
    Vector2 mouse = ui_mouse_position();
    bool hover = enabled && CheckCollisionPointRec(mouse, box) &&
                 (!control_clip || CheckCollisionPointRec(mouse, *control_clip));
    over_control |= hover;
    return hover;
}

static bool click(bool hover) {
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

typedef enum { BUTTON_NORMAL, BUTTON_PRIMARY, BUTTON_DANGER, BUTTON_INACTIVE_PRIMARY } Button_Style;

static bool action_button(Rectangle box, const char *text, bool enabled, Button_Style style) {
    bool hover = control_hover(box, enabled);
    bool emphasized = enabled && style != BUTTON_NORMAL;
    Color accent = style == BUTTON_DANGER ? error_color : clanker_gruber.accent;
    Color fill = style == BUTTON_INACTIVE_PRIMARY ? ColorLerp(clanker_gruber.bg, accent, 0.25f) :
                 emphasized ? accent : hover ? clanker_gruber.hover : clanker_gruber.surface;
    if (emphasized && hover) fill = ColorLerp(fill, clanker_gruber.text, 0.15f);
    DrawRectangleRec(box, fill);
    label(text, (int)(box.x + (box.width - text_width(text, BUTTON_TEXT_SIZE)) / 2),
          (int)(box.y + box.height / 2), BUTTON_TEXT_SIZE, !enabled ? clanker_gruber.disabled :
          emphasized ? clanker_gruber.bg : clanker_gruber.text);
    return click(hover);
}

typedef struct { bool cancel, submit, remove; } Editor_Actions;

static int editor_footer_height(int bottom) {
    return bottom < 500 ? 44 : 64;
}

static Editor_Actions draw_editor_footer(Rectangle dialog, int bottom, const char *submit_text,
                                         Button_Style style, const char *remove_text, bool accept, bool ready) {
    int footer = editor_footer_height(bottom);
    int height = bottom < 500 ? 30 : 38;
    int edge = (int)(dialog.y + dialog.height) - footer;
    int y = edge + (footer - height) / 2;
    int left = (int)dialog.x + DIALOG_PADDING, right = (int)(dialog.x + dialog.width) - DIALOG_PADDING;
    int width = 80, gap = 8, submit_width = text_width(submit_text, BUTTON_TEXT_SIZE) + 30;
    DrawRectangle((int)dialog.x + 1, edge, (int)dialog.width - 2, footer - 1, clanker_gruber.bg);
    DrawLine((int)dialog.x, edge, (int)(dialog.x + dialog.width) - 1, edge, clanker_gruber.border);
    Editor_Actions result;
    result.cancel = action_button((Rectangle){left, y, width, height}, "Cancel", accept, BUTTON_NORMAL);
    result.submit = action_button((Rectangle){right - submit_width, y, submit_width, height},
                                  submit_text, accept && ready, style);
    result.remove = remove_text && action_button((Rectangle){left + width + gap, y, width, height},
                                                 remove_text, accept, BUTTON_DANGER);
    return result;
}

static int editor_width(void) { return clamp(GetScreenWidth() - 32, 1, DIALOG_WIDTH); }
static int agent_editor_width(void) { return clamp(GetScreenWidth() - 32, 1, AGENT_DIALOG_WIDTH); }

typedef struct { int header, label_gap, label_row, field, pad_bottom; } Editor_Metrics;

static Editor_Metrics editor_metrics(int bottom) {
    bool compact = bottom < 500;
    int label_gap = compact ? 3 : 8;
    return (Editor_Metrics){.header = compact ? 36 : 50, .label_gap = label_gap,
        .label_row = (compact ? 6 : 18) + DIALOG_LABEL_SIZE + label_gap,
        .field = compact ? 30 : DIALOG_ROW_HEIGHT, .pad_bottom = compact ? 8 : 22};
}

static bool draw_editor_header(Rectangle dialog, int bottom, int header, const char *title,
                               const char *scope, bool accept) {
    int x = (int)dialog.x, y = (int)dialog.y;
    int left = x + DIALOG_PADDING, right = x + (int)dialog.width - DIALOG_PADDING;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 153});
    DrawRectangleRec(dialog, clanker_gruber.bg);
    DrawRectangle(x, y, (int)dialog.width, header, clanker_gruber.panel);
    label(title, left, y + header / 2, LABEL_SIZE, clanker_gruber.text);
    Rectangle close = {right - 24, y + (header - 24) / 2, 24, 24};
    int scope_x = left + text_width(title, LABEL_SIZE) + DIALOG_PADDING;
    if (scope) fitted_label(scope, scope_x, y + header / 2, (int)close.x - scope_x,
                            SMALL_TEXT_SIZE, clanker_gruber.muted);
    bool hover = control_hover(close, accept);
    label("\xc3\x97", (int)close.x + 6, y + header / 2, CLOSE_ICON_SIZE,
          hover ? clanker_gruber.accent : clanker_gruber.muted);
    return click(hover);
}

static float editor_dialog_scale(int bottom) {
    return fminf(ui_scale, bottom / 410.0f);
}

static int dialog_pixels(int pixels, float scale) { return (int)(pixels * scale + 0.5f); }

static void draw_dialog_heading(const char *heading, uint32_t id, int left, int width, int cy) {
    int w = text_width(heading, LABEL_SIZE);
    fitted_label(heading, left, cy, width, LABEL_SIZE, clanker_gruber.accent);
    if (id) fitted_label(TextFormat("#%" PRIu32, id), left + w + 10, cy, width - w - 10,
                         SMALL_TEXT_SIZE, clanker_gruber.muted);
}

static void draw_dialog_frame(Rectangle dialog, int bottom) {
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 145});
    DrawRectangleRec(dialog, clanker_gruber.panel);
    DrawRectangleLinesEx(dialog, 1, clanker_gruber.border);
}

typedef struct {
    uint32_t id;
    const char *heading, *name, *warning, *error, *button;
    bool affects_subtree, ready;
} Editor_Confirmation;

static Editor_Actions draw_editor_confirmation(int bottom, bool accept, Editor_Confirmation info) {
    float scale = editor_dialog_scale(bottom);
    int width = clamp(ui(540), 1, GetScreenWidth() - 2 * chat_margin);
    int height = dialog_pixels(124, scale) + editor_footer_height(bottom);
    int x = (GetScreenWidth() - width) / 2, y = (bottom - height) / 2;
    int pad = dialog_pixels(16, scale), left = x + pad, inner = width - 2 * pad;
    Rectangle dialog = {x, y, width, height};
    draw_dialog_frame(dialog, bottom);
    draw_dialog_heading(info.heading, info.id, left, inner, y + dialog_pixels(24, scale));
    if (info.name) fitted_label(info.name, left, y + dialog_pixels(56, scale), inner, SMALL_TEXT_SIZE, clanker_gruber.text);
    fitted_label(info.warning, left, y + dialog_pixels(81, scale), inner, SMALL_TEXT_SIZE,
                 info.affects_subtree ? error_color : clanker_gruber.muted);
    if (info.error && *info.error)
        fitted_label(info.error, left, y + dialog_pixels(105, scale), inner, SMALL_TEXT_SIZE, error_color);
    Editor_Actions buttons = draw_editor_footer(dialog, bottom, info.button, BUTTON_DANGER, NULL, accept, info.ready);
    buttons.cancel |= accept && ui_key_pressed(KEY_ESCAPE);
    return buttons;
}

static void draw_video_controls(Rectangle row, const Chat_Video *video, bool enabled) {
    const char *play = video->ended ? "Replay" : video->paused ? "Play" : "Pause";
    int button = ui(76), gap = ui(8);
    if (action_button((Rectangle){row.x, row.y, button, row.height}, play, enabled, BUTTON_NORMAL) ||
        (enabled && ui_key_pressed(KEY_SPACE))) chat_video_toggle_play();
    if (action_button((Rectangle){row.x + button + gap, row.y, button, row.height},
                      video->muted ? "Unmute" : "Mute", enabled, BUTTON_NORMAL)) chat_video_toggle_mute();
    if (video->duration <= 0) return;
    int duration = (int)fmin(video->duration, INT_MAX), position = (int)fmin(video->position, duration);
    char time[64];
    snprintf(time, sizeof time, "%d:%02d / %d:%02d", position / 60, position % 60, duration / 60, duration % 60);
    int time_width = text_width(time, SMALL_TEXT_SIZE);
    int x = (int)row.x + 2 * (button + gap), cy = (int)(row.y + row.height / 2);
    int width = (int)(row.x + row.width) - x - gap - time_width;
    if (width <= 0) return;
    bool hover = control_hover((Rectangle){x, row.y, width, row.height}, enabled);
    DrawRectangle(x, cy - 2, width, 4, hover ? clanker_gruber.hover : clanker_gruber.border);
    double fraction = fmin(1.0, video->position / video->duration);
    DrawRectangle(x, cy - 2, (int)(width * fraction), 4, clanker_gruber.accent);
    if (click(hover)) chat_video_seek((ui_mouse_position().x - x) / width);
    label(time, x + width + gap, cy, SMALL_TEXT_SIZE, clanker_gruber.muted);
}

static void draw_file_video(const char *path, Rectangle box, int top, int bottom, bool enabled, bool enlarged) {
    int pad = ui(FILE_CHIP_PAD), height = ui(FILE_VIDEO_CONTROLS);
    if (!enlarged) {
        Rectangle play = {box.x + pad, box.y + (box.height - height) / 2, ui(116), height};
        if (action_button(play, "Play video", enabled, BUTTON_NORMAL) && file_hover(play, top, bottom, true))
            enlarge_file(path);
        return;
    }

    const Chat_Video *video = chat_video_update();
    int visible_height = (int)box.height - height - 2 * pad;
    if (visible_height <= 0) return;
    if (video->texture.id) {
        Texture2D texture = video->texture;
        float scale = fminf(box.width / texture.width, (float)visible_height / texture.height);
        float width = texture.width * scale, frame_height = texture.height * scale;
        Rectangle dest = {box.x + (box.width - width) / 2, box.y + (visible_height - frame_height) / 2,
                          width, frame_height};
        DrawTexturePro(texture, (Rectangle){0, 0, texture.width, texture.height}, dest, (Vector2){0}, 0, WHITE);
    } else {
        fitted_label(video->error ? video->error : "Loading video...", (int)box.x + pad,
                     (int)box.y + visible_height / 2, (int)box.width - 2 * pad, SMALL_TEXT_SIZE,
                     video->error ? error_color : clanker_gruber.muted);
    }
    if (!video->error) {
        Rectangle row = {box.x + pad, box.y + visible_height + pad, box.width - 2 * pad, height};
        draw_video_controls(row, video, enabled && video->ready);
    }
}

static bool stop_button(Rectangle box, bool enabled) {
    bool hover = control_hover(box, enabled);
    DrawRectangleRec(box, hover ? clanker_gruber.hover : clanker_gruber.surface);
    DrawRectangleLinesEx(box, 1, hover ? error_color : clanker_gruber.border);
    Rectangle icon = {box.x + (box.width - COMPOSER_STOP_ICON_SIZE) / 2,
                      box.y + (box.height - COMPOSER_STOP_ICON_SIZE) / 2,
                      COMPOSER_STOP_ICON_SIZE, COMPOSER_STOP_ICON_SIZE};
    DrawRectangleRec(icon, !enabled ? clanker_gruber.border : hover ? error_color : clanker_gruber.text);
    return click(hover);
}

static bool draw_dictation_button(Rectangle box, bool enabled) {
    bool hover = control_hover(box, enabled && (voice.recording || !voice_active(&voice)));
    bool pressed = click(hover);
    if (pressed && !dictation_shortcut_pressed()) toggle_dictation();
    bool recording = voice.recording;
    Color ink = recording ? error_color : hover ? clanker_gruber.accent :
                enabled && !voice_active(&voice) ? clanker_gruber.muted : clanker_gruber.disabled;
    if (recording || hover) DrawRectangleRec(box, clanker_gruber.hover);
    if (recording) DrawRectangleLinesEx(box, 1, error_color);
    int x = (int)(box.x + box.width / 2), y = (int)(box.y + box.height / 2);
    DrawRectangleRounded((Rectangle){x - 3, y - 8, 6, 11}, 1.0f, 4, ink);
    DrawLine(x - 5, y, x - 5, y + 3, ink);
    DrawLine(x - 5, y + 3, x - 2, y + 6, ink);
    DrawLine(x - 2, y + 6, x + 2, y + 6, ink);
    DrawLine(x + 2, y + 6, x + 5, y + 3, ink);
    DrawLine(x + 5, y + 3, x + 5, y, ink);
    DrawLine(x, y + 6, x, y + 9, ink);
    DrawLine(x - 3, y + 9, x + 3, y + 9, ink);
    return pressed;
}

static size_t thinking_index(size_t h, const char *level) {
    if (h >= COUNT_OF(harnesses)) return AGENT_THINKING_LEVEL_LIMIT;
    for (size_t i = 0; i < harnesses[h].level_count; ++i) {
        if (strcmp(harnesses[h].levels[i], level) == 0) return i;
    }
    return AGENT_THINKING_LEVEL_LIMIT;
}

static const char *folder_name(const char *path) {
    const char *name = platform_path_name(path);
    return *name ? name : path;
}

static void load_prompt_templates(void) {
    user_prompts_error = agent_user_prompts_load(&user_prompts);
    builtin_prompt_error[0] = '\0';
    for (size_t i = 0; i < COUNT_OF(builtin_prompts); ++i) {
        agent_content_clear(&builtin_prompts[i]);
        if (!agent_content_read(chat_resources, agent_prompt_templates[i].id, false, &builtin_prompts[i]) &&
            !builtin_prompt_error[0])
            snprintf(builtin_prompt_error, sizeof builtin_prompt_error, "Could not load prompt %s.md.",
                     agent_prompt_templates[i].id);
    }
}

static void load_skill_content(void) {
    const char *problem = agent_skills_load(chat_resources, skill_catalog, &skill_catalog_count);
    snprintf(editor_content_error, sizeof editor_content_error, "%s", problem ? problem : "");
}

static const Agent_Skill *catalog_skill(const char *id) {
    for (size_t i = 0; i < skill_catalog_count; ++i)
        if (!strcmp(skill_catalog[i].id, id)) return &skill_catalog[i];
    return NULL;
}

static bool editing_overseer(void) {
    return agent_editor.namespace_id == AGENT_OVERSEER_NAMESPACE;
}

/* Built-in templates offered in the open editor. Only the overseer gets the last one. */
static size_t prompt_template_count(void) {
    return AGENT_PROMPT_TEMPLATE_COUNT - !editing_overseer();
}

static void select_template(const Agent_Prompt_Preset *saved, size_t index, size_t count);

static void open_editor(uint32_t namespace_id, const Agent_Summary *agent) {
    load_prompt_templates();
    load_skill_content();
    check_harnesses();
    settings.models_error = model_catalog_load(&settings.models);
    agent_editor.open = true;
    agent_editor.confirm_delete = false;
    agent_editor.skill_picker = false;
    agent_editor.body_scroll = 0;
    const Agent_Skill_Set *attached = agent ? agent_namespaces_skills(manager, namespace_id, agent->id) : NULL;
    agent_editor.skills = attached ? *attached : (Agent_Skill_Set){0};
    agent_editor.template_choice = TEMPLATE_NONE;
    agent_editor.auto_claim_todos = agent && agent->auto_claim_todos;
    agent_editor.id = agent ? agent->id : 0;
    agent_editor.namespace_id = namespace_id;
    agent_editor.menu = NO_MENU;
    agent_editor.harness = harness_index(AGENT_PROVIDER_CODEX);
    if (harness_unavailable[agent_editor.harness]) {
        agent_editor.harness = available_harness_count ? available_harnesses[0] : COUNT_OF(harnesses);
    }
    agent_editor.model = 0;
    agent_editor.existing_model[0] = '\0';
    agent_editor.name[0] = '\0';
    agent_editor.compact_threshold[0] = '\0';
    agent_editor.threshold_edit = (Editor){0};
    agent_editor.initial_prompt[0] = '\0';
    agent_editor.prompt_edit = (Editor){0};
    agent_editor.preset_name[0] = '\0';
    agent_editor.preset_name_edit = (Editor){0};
    uint32_t threshold = agent ? agent->compact_threshold : AGENT_AUTO_COMPACT_DEFAULT;
    if (threshold) {
        uint32_t unit = threshold % TOKENS_PER_M == 0 ? TOKENS_PER_M :
                        threshold % TOKENS_PER_K == 0 ? TOKENS_PER_K : 1;
        const char *suffix = unit == TOKENS_PER_M ? "M" : unit == TOKENS_PER_K ? "K" : "";
        snprintf(agent_editor.compact_threshold, sizeof agent_editor.compact_threshold,
                 "%" PRIu32 "%s", threshold / unit, suffix);
        agent_editor.threshold_edit.caret = agent_editor.threshold_edit.anchor = strlen(agent_editor.compact_threshold);
    }
    agent_editor.thinking = thinking_index(agent_editor.harness, agent_editor.harness == MODEL_HARNESS_COPILOT ?
                                           AGENT_THINKING_DEFAULT : AGENT_THINKING_MEDIUM);
    if (agent) {
        size_t h = harness_index(agent->provider);
        agent_editor.harness = agent_editor.existing_harness = h;
        agent_editor.thinking = thinking_index(h, agent->thinking);
        memcpy(agent_editor.name, agent->name, sizeof agent_editor.name);
        const char *instructions = agent_namespaces_initial_prompt(manager, namespace_id, agent->id);
        memcpy(agent_editor.initial_prompt, instructions, strlen(instructions) + 1);
        if (h < COUNT_OF(harnesses)) {
            const Model_List *list = &settings.models.lists[h];
            size_t i = 0;
            while (i < list->count && strcmp(agent->model, list->items[i].id)) ++i;
            agent_editor.model = i;
            // Preserve explicit IDs already in use, even if they are not in the catalog.
            if (i == list->count) {
                memcpy(agent_editor.existing_model, agent->model, sizeof agent_editor.existing_model);
            }
        }
    }
    size_t end = strlen(agent_editor.name);
    agent_editor.name_edit = (Editor){.focused = true, .caret = end, .anchor = end, .blink_start = GetTime()};
    if (editing_overseer()) {
        memcpy(agent_editor.name, AGENT_OVERSEER_NAME, sizeof AGENT_OVERSEER_NAME);
        if (!agent) select_template(NULL, prompt_template_count() - 1, prompt_template_count());
        // The name is fixed. Without a focused field, Enter submits.
        agent_editor.name_edit.focused = agent_editor.prompt_edit.focused = false;
        agent_editor.prompt_edit.caret = agent_editor.prompt_edit.anchor = 0;
    }
    notice = NULL;
}

static void close_editor(void) {
    agent_editor.open = false;
    draft_edit.focused = true;
    draft_edit.blink_start = GetTime();
    notice = NULL;
}

static size_t model_count(void) {
    size_t h = agent_editor.harness;
    if (h >= COUNT_OF(harnesses)) return 0;
    return settings.models.lists[h].count + (h == agent_editor.existing_harness && agent_editor.existing_model[0]);
}

static Model_Option model_option(size_t i) {
    size_t h = agent_editor.harness;
    if (i >= model_count()) return (Model_Option){NULL, "Select a model"};
    if (i < settings.models.lists[h].count) {
        const Catalog_Model *model = &settings.models.lists[h].items[i];
        return (Model_Option){model->id, model->label[0] ? model->label : model->id};
    }
    return (Model_Option){agent_editor.existing_model, agent_editor.existing_model};
}

static void select_harness(size_t h) {
    size_t old = agent_editor.harness;
    if (old == h || h >= COUNT_OF(harnesses)) return;
    const char *level = old < COUNT_OF(harnesses) && agent_editor.thinking < harnesses[old].level_count ?
                        harnesses[old].levels[agent_editor.thinking] : AGENT_THINKING_MEDIUM;
    agent_editor.harness = h;
    notice = NULL; // An older message must not hide the harness warning.
    agent_editor.model = 0;
    if (h == MODEL_HARNESS_COPILOT) level = AGENT_THINKING_DEFAULT;
    agent_editor.thinking = thinking_index(h, level);
    if (agent_editor.thinking >= harnesses[h].level_count) {
        agent_editor.thinking = thinking_index(h, AGENT_THINKING_MEDIUM);
    }
}

#define HARNESS_CHANGE_WARNING "Changing the harness will clear this conversation."

static const char *harness_change_warning(void) {
    return agent_editor.id && agent_editor.harness != agent_editor.existing_harness ? HARNESS_CHANGE_WARNING : NULL;
}

static bool read_compact_threshold(const char *text, uint32_t *threshold) {
    Aids_String_Slice value = aids_string_slice_from_cstr(text);
    aids_string_slice_trim(&value);
    *threshold = 0;
    if (!value.len) return true;
    uint32_t unit = 1;
    unsigned char suffix = value.str[value.len - 1];
    if (suffix == 'K' || suffix == 'k') unit = TOKENS_PER_K;
    if (suffix == 'M' || suffix == 'm') unit = TOKENS_PER_M;
    if (unit != 1 && !--value.len) return false;
    uint32_t tokens = 0, max = AGENT_AUTO_COMPACT_MAX / unit;
    for (size_t i = 0; i < value.len; ++i) {
        unsigned digit = value.str[i] - (unsigned)'0';
        if (digit > 9 || tokens > (max - digit) / 10) return false;
        tokens = tokens * 10 + digit;
    }
    *threshold = tokens * unit;
    return true;
}

static void focus_agent_field(Editor *field) {
    agent_editor.name_edit.focused = field == &agent_editor.name_edit;
    agent_editor.threshold_edit.focused = field == &agent_editor.threshold_edit;
    agent_editor.prompt_edit.focused = field == &agent_editor.prompt_edit;
    agent_editor.preset_name_edit.focused = field == &agent_editor.preset_name_edit;
    field->blink_start = GetTime();
}

static void submit_editor(void) {
    size_t h = agent_editor.harness, t = agent_editor.thinking;
    const char *model = model_option(agent_editor.model).id;
    Aids_String_Slice name = aids_string_slice_from_cstr(agent_editor.name);
    aids_string_slice_trim(&name);
    uint32_t threshold;
    if (!name.len) {
        notice = "Enter a name.";
        focus_agent_field(&agent_editor.name_edit);
    } else if (h >= COUNT_OF(harnesses) || !model || t >= harnesses[h].level_count) {
        notice = "Select a harness, model, and thinking level.";
    } else if (!read_compact_threshold(agent_editor.compact_threshold, &threshold)) {
        notice = "Enter a token count such as 250K, or leave it blank.";
        focus_agent_field(&agent_editor.threshold_edit);
    } else if (queue_action(agent_editor.id ? AGENT_EDIT : AGENT_CREATE, agent_editor.id)) {
        queued.namespace_id = agent_editor.namespace_id;
        queued.compact_threshold = threshold;
        queued.auto_claim_todos = agent_editor.auto_claim_todos;
        queued.initial_prompt = agent_editor.initial_prompt;
        queued.skills = &agent_editor.skills;
        memcpy(queued.name, name.str, name.len);

        snprintf(queued.provider, sizeof queued.provider, "%s", harnesses[h].id);
        snprintf(queued.model, sizeof queued.model, "%s", model);
        snprintf(queued.thinking, sizeof queued.thinking, "%s", harnesses[h].levels[t]);
    }
}

static bool select_box(Rectangle box, const char *text, bool enabled, bool open) {
    bool hover = control_hover(box, enabled);
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, open ? clanker_gruber.accent : clanker_gruber.border);
    int cy = (int)(box.y + box.height / 2), arrow_x = (int)(box.x + box.width - 14);
    fitted_label(text, (int)box.x + 10, cy, arrow_x - (int)box.x - 20, LABEL_SIZE,
                 enabled || open ? clanker_gruber.text : clanker_gruber.disabled);
    int direction = open ? -1 : 1;
    Color color = hover || open ? clanker_gruber.accent : clanker_gruber.muted;
    DrawLine(arrow_x - 4, cy - 2 * direction, arrow_x, cy + 2 * direction, color);
    DrawLine(arrow_x, cy + 2 * direction, arrow_x + 4, cy - 2 * direction, color);
    return click(hover);
}

static const char *thinking_label(const char *level) {
    static const struct { const char *id, *label; } levels[] = {
        {AGENT_THINKING_DEFAULT, "Default"},
        {AGENT_THINKING_OFF, "Off"}, {AGENT_THINKING_MINIMAL, "Minimal"},
        {AGENT_THINKING_LOW, "Low"}, {AGENT_THINKING_MEDIUM, "Medium"},
        {AGENT_THINKING_HIGH, "High"}, {AGENT_THINKING_XHIGH, "XHigh"},
        {AGENT_THINKING_MAX, "Max"},
    };
    for (size_t i = 0; i < COUNT_OF(levels); ++i) {
        if (strcmp(level, levels[i].id) == 0) return levels[i].label;
    }
    return level;
}

typedef struct {
    const char *name, *text;
    bool project;
} Prompt_Choice;

static Prompt_Choice template_at(const Agent_Prompt_Preset *saved, size_t index) {
    if (index < prompt_template_count())
        return (Prompt_Choice){agent_prompt_templates[index].name, builtin_prompts[index].text, false};
    index -= prompt_template_count();
    if (index < user_prompts.count) {
        const Agent_Prompt_Preset *prompt = (const Agent_Prompt_Preset *)user_prompts.items + index;
        return (Prompt_Choice){prompt->name, prompt->text, false};
    }
    const Agent_Prompt_Preset *prompt = saved + (index - user_prompts.count);
    return (Prompt_Choice){prompt->name, prompt->text, true};
}

static const char *template_label(const Agent_Prompt_Preset *saved, size_t index) {
    Prompt_Choice prompt = template_at(saved, index);
    if (index < prompt_template_count()) return prompt.name;
    return TextFormat("%s (%s)", prompt.name, prompt.project ? "project" : "saved");
}

static size_t refresh_prompt_choices(const Agent_Prompt_Preset *saved, size_t count) {
    size_t choice = agent_editor.template_choice;
    char name[AGENT_NAME_CAP] = {0};
    bool project = false;
    bool builtin = choice >= TEMPLATE_FIRST && choice - TEMPLATE_FIRST < prompt_template_count();
    if (choice >= TEMPLATE_FIRST) {
        Prompt_Choice before = template_at(saved, choice - TEMPLATE_FIRST);
        g_strlcpy(name, before.name, sizeof name);
        project = before.project;
    }
    load_prompt_templates();
    size_t total = prompt_template_count() + user_prompts.count + count;
    if (choice == TEMPLATE_NONE) return 0;
    for (size_t i = 0; choice >= TEMPLATE_FIRST && i < total; ++i) {
        Prompt_Choice after = template_at(saved, i);
        if (project == after.project && builtin == (i < prompt_template_count()) &&
            !strcmp(name, after.name) && after.text && !strcmp(after.text, agent_editor.initial_prompt)) {
            agent_editor.template_choice = TEMPLATE_FIRST + i;
            return i;
        }
    }
    agent_editor.template_choice = TEMPLATE_CUSTOM;
    return total;
}

static void select_template(const Agent_Prompt_Preset *saved, size_t index, size_t count) {
    if (index == count) {
        agent_editor.template_choice = TEMPLATE_CUSTOM;
        size_t length = strlen(agent_editor.preset_name);
        agent_editor.preset_name_edit = (Editor){.caret = length, .anchor = length};
        focus_agent_field(&agent_editor.preset_name_edit);
    } else {
        Prompt_Choice prompt = template_at(saved, index);
        const char *text = prompt.text;
        if (!text) {
            notice = "Could not load that prompt file.";
            return;
        }
        agent_editor.template_choice = TEMPLATE_FIRST + index;
        size_t length = strlen(text);
        memcpy(agent_editor.initial_prompt, text, length + 1);
        agent_editor.preset_name[0] = '\0';
        if (index >= prompt_template_count()) {
            g_strlcpy(agent_editor.preset_name, prompt.name, sizeof agent_editor.preset_name);
        }
        agent_editor.prompt_edit = (Editor){.caret = length, .anchor = length};
        focus_agent_field(&agent_editor.prompt_edit);
    }
    notice = NULL;
}

static void draw_dropdown(Rectangle select, bool handle_input, int bottom) {
    bool harness = agent_editor.menu == HARNESS_MENU;
    bool templates = agent_editor.menu == TEMPLATE_MENU;
    size_t preset_count;
    const Agent_Prompt_Preset *presets = agent_namespaces_presets(manager, agent_editor.namespace_id, &preset_count);
    size_t template_count = prompt_template_count() + user_prompts.count + preset_count;
    size_t count = harness ? available_harness_count : templates ? template_count + 1 : model_count();
    if (!count) return;
    const int row_height = 30;
    int below_y = (int)(select.y + select.height);
    int below = bottom - below_y, above = (int)select.y;
    bool upward = (int)count * row_height > below && above > below;
    int rows = clamp((upward ? above : below) / row_height, 1, (int)count);
    int height = rows * row_height, y = upward ? above - height : below_y;
    int menu_width = (int)select.width;
    if (templates) {
        for (size_t i = 0; i < template_count; ++i) {
            int width = text_width(template_label(presets, i), LABEL_SIZE) + 20;
            if (width > menu_width) menu_width = width;
        }
        menu_width = clamp(menu_width, (int)select.width, agent_editor_width() - 2 * DIALOG_PADDING);
    }
    Rectangle popup = {select.x, y, menu_width, height};
    int cursor = (int)agent_editor.menu_cursor;
    if (handle_input) {
        cursor += editor_key_step(KEY_DOWN) - editor_key_step(KEY_UP);
        if (CheckCollisionPointRec(ui_mouse_position(), popup) && rows < (int)count)
            cursor -= (int)ui_mouse_wheel();
    }
    cursor = clamp(cursor, 0, (int)count - 1);
    agent_editor.menu_cursor = (size_t)cursor;
    int first = clamp(cursor - rows / 2, 0, (int)count - rows);
    DrawRectangleRec(popup, clanker_gruber.panel);
    bool picked = handle_input && ui_enter_pressed();
    for (int i = first; i < first + rows; ++i) {
        Rectangle row = {popup.x + 1, y + (i - first) * row_height + 1, popup.width - 2, row_height - 1};
        bool hover = control_hover(row, handle_input);
        if (hover || i == cursor) DrawRectangleRec(row, hover ? clanker_gruber.hover : clanker_gruber.selected);
        const char *name = harness ? harnesses[available_harnesses[i]].label :
            templates ? ((size_t)i == template_count ? "Custom" : template_label(presets, (size_t)i)) : model_option(i).label;
        fitted_label(name, (int)row.x + 10,
                     (int)(row.y + row.height / 2), (int)row.width - 20, LABEL_SIZE,
                     i == cursor ? clanker_gruber.accent : clanker_gruber.text);
        if (handle_input && click(hover)) {
            cursor = i;
            picked = true;
        }
    }
    DrawRectangleLinesEx(popup, 1, clanker_gruber.border);
    if (picked) {
        if (harness) select_harness(available_harnesses[cursor]);
        else if (templates) select_template(presets, (size_t)cursor, template_count);
        else agent_editor.model = cursor;
    }
    if (handle_input && (picked || ui_mouse_pressed(MOUSE_BUTTON_LEFT))) agent_editor.menu = NO_MENU;
}

static void editor_field(Editor *editor, char *text, size_t capacity, const char *placeholder, Rectangle box,
                         bool accept_input, bool controls, bool editable) {
    Text_Layout layout = {.rect = {.x = box.x + 6, .height = box.height}};
    if (accept_input) editor_update(&editing, editor, (Text_Buffer){.fixed = text, .capacity = capacity}, &layout,
                                   (int)box.y, (int)box.width - 12, controls, false, NULL);
    else editor_layout(&editing, &layout, text, (int)box.y, (int)box.width - 12, false, NULL);
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, controls && editor->focused ? clanker_gruber.accent : clanker_gruber.border);
    editor_draw(&editing, chat_fonts[CHAT_TEXT_SIZE], ui_scale, editor, &layout, text, placeholder, editable);
    editor_free_layout(&layout);
}

static void multiline_editor_field(Editor *editor, Text_Buffer field, const char *placeholder,
                                   Rectangle area, bool controls, bool editable) {
    Text_Layout layout = {.rect.x = area.x, .fixed_multiline_height = (int)area.height};
    int bottom = (int)(area.y + area.height), width = (int)area.width;
    if (controls) editor_update(&editing, editor, field, &layout, bottom, width, true, true, NULL);
    else editor_layout(&editing, &layout, editor_buffer_text(field), bottom, width, true, NULL);
    DrawRectangleRec(area, clanker_gruber.bg);
    DrawRectangleLinesEx(area, 1, controls && editor->focused ? clanker_gruber.accent : clanker_gruber.border);
    editor_draw(&editing, chat_fonts[CHAT_TEXT_SIZE], ui_scale, editor, &layout, editor_buffer_text(field),
                placeholder, editable);
    editor_free_layout(&layout);
}

static void save_prompt_template(void) {
    notice = agent_user_prompt_save(agent_editor.preset_name, agent_editor.initial_prompt, agent_editor.preset_name);
    if (notice) return;
    user_prompts_error = agent_user_prompts_load(&user_prompts);
    const Agent_Prompt_Preset *prompts = (const Agent_Prompt_Preset *)user_prompts.items;
    for (size_t i = 0; i < user_prompts.count; ++i) {
        if (strcmp(prompts[i].name, agent_editor.preset_name)) continue;
        agent_editor.template_choice = TEMPLATE_FIRST + prompt_template_count() + i;
        focus_agent_field(&agent_editor.prompt_edit);
        break;
    }
}

static Rectangle draw_template_toolbar(Rectangle bar, bool controls, bool editable, bool save_on_enter) {
    size_t count;
    const Agent_Prompt_Preset *presets = agent_namespaces_presets(manager, agent_editor.namespace_id, &count);
    size_t choice = agent_editor.template_choice;
    if (choice >= TEMPLATE_FIRST && agent_editor.menu != TEMPLATE_MENU) {
        const char *text = template_at(presets, choice - TEMPLATE_FIRST).text;
        if (!text || strcmp(text, agent_editor.initial_prompt))
            choice = agent_editor.template_choice = TEMPLATE_CUSTOM;
    }
    bool custom = choice == TEMPLATE_CUSTOM;
    const char *selected = custom ? "Custom" : choice >= TEMPLATE_FIRST ?
                           template_label(presets, choice - TEMPLATE_FIRST) : "Template";
    const int gap = 6, pad = 4;
    int width = custom ? text_width("Custom", LABEL_SIZE) + 35 : (int)(bar.width * 0.60f);
    Rectangle select = {bar.x + pad, bar.y + 2, width, bar.height - 4};
    DrawRectangleRec(bar, clanker_gruber.panel);
    DrawRectangleLinesEx(bar, 1, clanker_gruber.border);
    if (select_box(select, selected, controls, agent_editor.menu == TEMPLATE_MENU)) {
        agent_editor.menu = TEMPLATE_MENU;
        agent_editor.menu_cursor = refresh_prompt_choices(presets, count);
    }
    if (custom) {
        int save_width = text_width("Save", BUTTON_TEXT_SIZE) + 18;
        Rectangle save = {bar.x + bar.width - pad - save_width, select.y, save_width, select.height};
        int name_x = (int)(select.x + select.width) + gap;
        Rectangle name = {name_x, select.y, (int)save.x - gap - name_x, select.height};
        editor_field(&agent_editor.preset_name_edit, agent_editor.preset_name, sizeof agent_editor.preset_name,
                     "Template name", name, controls, controls, editable);
        Aids_String_Slice label = aids_string_slice_from_cstr(agent_editor.preset_name);
        aids_string_slice_trim(&label);
        bool ready = label.len && agent_editor.initial_prompt[0];
        if (action_button(save, "Save", controls && ready, BUTTON_PRIMARY) || (save_on_enter && ready))
            save_prompt_template();
    }
    return select;
}

static const Agent_Summary *project_agent(uint32_t ns, uint32_t id);

static size_t agent_descendant_count(uint32_t ns, uint32_t id, size_t count) {
    size_t descendants = 0;
    for (size_t i = 0; i < count; ++i) {
        const Agent_Summary *agent = agent_namespaces_agent(manager, ns, i);
        if (agent && agent->parent_id == id) descendants += 1 + agent_descendant_count(ns, agent->id, count);
    }
    return descendants;
}

static void draw_agent_delete(int bottom, bool accept) {
    uint32_t ns = agent_editor.namespace_id, id = agent_editor.id;
    const Agent_Summary *agent = project_agent(ns, id);
    size_t descendants = agent ? agent_descendant_count(ns, id, agent_namespaces_view(manager, ns).count) : 0;
    const char *warning = descendants ? TextFormat("This also deletes %zu sub-agent%s.", descendants,
        descendants == 1 ? "" : "s") : "This action cannot be undone.";
    Editor_Actions buttons = draw_editor_confirmation(bottom, accept, (Editor_Confirmation){
        .id = id, .heading = descendants ? "Delete Agent and sub-agents?" : "Delete Agent?",
        .name = agent ? agent->name : NULL, .warning = warning,
        .error = agent ? notice : "Agent no longer exists.", .button = "Delete Agent",
        .affects_subtree = descendants > 0, .ready = agent != NULL});
    if (buttons.cancel) {
        agent_editor.confirm_delete = false;
        notice = NULL;
    } else if (buttons.submit && queue_action(AGENT_DELETE, id)) {
        queued.namespace_id = ns;
    }
}

static int attached_skill_rows(void) {
    return (int)agent_editor.skills.count;
}

static void skill_description(const char *text, int x, int center, int width) {
    const char *fitted = fit_label_suffix(text, chat_fonts[SMALL_TEXT_SIZE], width, SMALL_TEXT_SIZE, "...");
    if (fitted) label(fitted, x, center, SMALL_TEXT_SIZE, clanker_gruber.muted);
}

static void draw_attached_skills(int x, int y, int width, bool controls) {
    int right = x + width;
    DrawLine(x, y, right, y, clanker_gruber.border);
    label("Skills", x, y + SKILLS_HEADER_HEIGHT / 2, DIALOG_LABEL_SIZE, clanker_gruber.muted);
    const char *add = "+ Add skill";
    int add_width = text_width(add, BUTTON_TEXT_SIZE) + 18;
    if (action_button((Rectangle){right - add_width, y + 4, add_width, SKILLS_HEADER_HEIGHT - 8}, add,
                      controls, BUTTON_NORMAL)) {
        load_skill_content();
        agent_editor.skill_picker = true;
        agent_editor.skill_search[0] = '\0';
        agent_editor.skill_search_edit = (Editor){.focused = true, .blink_start = GetTime()};
        agent_editor.skill_scroll = 0;
    }
    y += SKILLS_HEADER_HEIGHT;
    for (uint32_t i = 0; i < agent_editor.skills.count; ++i) {
        const char *id = agent_editor.skills.ids[i];
        const Agent_Skill *skill = catalog_skill(id);
        Rectangle row = {x, y, width, SKILL_ROW_HEIGHT};
        bool hover = control_hover(row, controls);
        if (hover) DrawRectangleRec(row, clanker_gruber.hover);
        int cy = y + SKILL_ROW_HEIGHT / 2, name_width = width * 42 / 100;
        fitted_label(id, x + 3, cy, name_width - 8, SMALL_TEXT_SIZE, skill ? clanker_gruber.accent : error_color);
        skill_description(skill ? skill->content.description : "Skill file is missing or could not be read.",
                          x + name_width, cy, width - name_width - 24);
        label("\xc3\x97", right - 16, cy, SMALL_TEXT_SIZE, hover ? error_color : clanker_gruber.muted);
        DrawLine(x, y + SKILL_ROW_HEIGHT - 1, right, y + SKILL_ROW_HEIGHT - 1, clanker_gruber.border);
        y += SKILL_ROW_HEIGHT;
        if (click(hover)) agent_skill_set_remove(&agent_editor.skills, i--);
    }
}

static bool skill_matches(const char *text, Aids_String_Slice query) {
    if (!query.len) return true;
    for (const char *at = text; *at; ++at)
        if (g_ascii_strncasecmp(at, (const char *)query.str, query.len) == 0) return true;
    return false;
}

static void draw_agent_scrollbar(Rectangle area, int offset, int content_height) {
    if (content_height <= (int)area.height) return;
    Rectangle track = {area.x + area.width - 4, area.y, 3, area.height};
    DrawRectangleRec(track, clanker_gruber.panel);
    Rectangle thumb = track;
    thumb.height = fmaxf(10, track.height * track.height / content_height);
    thumb.y += (track.height - thumb.height) * offset / (content_height - area.height);
    DrawRectangleRec(thumb, clanker_gruber.border);
}

static void draw_skill_picker(int bottom, bool controls) {
    const int header = 42, search_height = 30, search_gap = 8, footer = 46, pad = 12;
    int height = clamp(bottom - 24, 1, 396);
    int width = clamp(GetScreenWidth() - 24, 1, SKILL_PICKER_WIDTH);
    int x = (GetScreenWidth() - width) / 2, y = (bottom - height) / 2;
    Rectangle dialog = {x, y, width, height};
    bool close = draw_editor_header(dialog, bottom, header, "Add skills", NULL, controls);
    Rectangle search = {x + pad, y + header + search_gap, width - 2 * pad, search_height};
    editor_field(&agent_editor.skill_search_edit, agent_editor.skill_search, sizeof agent_editor.skill_search,
                 "Find a skill", search, controls, controls, true);
    Aids_String_Slice query = aids_string_slice_from_cstr(agent_editor.skill_search);
    aids_string_slice_trim(&query);
    size_t matches[AGENT_SKILL_LIMIT], count = 0, available = 0;
    for (size_t i = 0; i < skill_catalog_count; ++i) {
        const Agent_Skill *skill = &skill_catalog[i];
        if (agent_skill_set_has(&agent_editor.skills, skill->id)) continue;
        ++available;
        if (skill_matches(skill->id, query) || skill_matches(skill->content.description, query)) matches[count++] = i;
    }
    int footer_y = y + height - footer;
    int results_y = (int)(search.y + search.height) + search_gap;
    Rectangle results = {search.x, results_y, search.width, footer_y - results_y};
    bool inside = controls && CheckCollisionPointRec(ui_mouse_position(), results);
    if (inside) agent_editor.skill_scroll -= (int)(ui_mouse_wheel() * SKILL_RESULT_HEIGHT);
    int full_height = (int)count * SKILL_RESULT_HEIGHT;
    agent_editor.skill_scroll = clamp(agent_editor.skill_scroll, 0,
                                     full_height > results.height ? full_height - (int)results.height : 0);
    BeginScissorMode((int)results.x, (int)results.y, (int)results.width, (int)results.height);
    if (!count) label(!available && skill_catalog_count ? "All skills attached." :
                      skill_catalog_count ? "No matching skills." : "No skills found.",
                      (int)results.x + 4, (int)results.y + 16, SMALL_TEXT_SIZE, clanker_gruber.muted);
    for (size_t i = 0; i < count; ++i) {
        const Agent_Skill *skill = &skill_catalog[matches[i]];
        Rectangle row = {results.x, results.y + (int)i * SKILL_RESULT_HEIGHT - agent_editor.skill_scroll,
                         results.width - 6, SKILL_RESULT_HEIGHT};
        bool hover = control_hover(row, inside);
        if (hover) DrawRectangleRec(row, clanker_gruber.hover);
        fitted_label(skill->id, (int)row.x + 4, (int)row.y + 11, (int)row.width - 26,
                     LABEL_SIZE, hover ? clanker_gruber.accent : clanker_gruber.text);
        skill_description(skill->content.description, (int)row.x + 4, (int)row.y + 30, (int)row.width - 26);
        label("+", (int)(row.x + row.width - 18), (int)row.y + SKILL_RESULT_HEIGHT / 2,
              LABEL_SIZE, hover ? clanker_gruber.accent : clanker_gruber.muted);
        DrawLine((int)row.x, (int)(row.y + row.height - 1), (int)(row.x + row.width),
                 (int)(row.y + row.height - 1), clanker_gruber.border);
        if (click(hover)) {
            agent_skill_set_add(&agent_editor.skills, skill->id);
            agent_editor.skill_search_edit.focused = true;
        }
    }
    EndScissorMode();
    draw_agent_scrollbar(results, agent_editor.skill_scroll, full_height);
    DrawLine(x, footer_y, x + width, footer_y, clanker_gruber.border);
    bool done = action_button((Rectangle){x + width - pad - 76, footer_y + 8, 76, footer - 16},
                              "Done", controls, BUTTON_PRIMARY);
    DrawRectangleLinesEx(dialog, 1, clanker_gruber.border);
    if (close || done || (controls && ui_key_pressed(KEY_ESCAPE))) agent_editor.skill_picker = false;
}

static void draw_editor(int bottom, bool accept_input) {
    bool editable = !action_pending();
    if (agent_editor.confirm_delete) {
        draw_agent_delete(bottom, accept_input && editable);
        return;
    }
    bool menu_open = agent_editor.menu != NO_MENU, picker_open = agent_editor.skill_picker;
    bool controls = accept_input && editable && !menu_open && !picker_open;
    if (accept_input && editable && !picker_open && ui_key_pressed(KEY_ESCAPE)) {
        if (!menu_open) {
            close_editor();
            return;
        }
        agent_editor.menu = NO_MENU;
    }
    Editor_Metrics metrics = editor_metrics(bottom < 620 ? 499 : bottom);
    int header = metrics.header, footer = editor_footer_height(bottom);
    int field = metrics.field, segment = bottom < 500 ? 27 : 36;
    int label_row = metrics.label_row, label_gap = metrics.label_gap, pad_bottom = metrics.pad_bottom;
    const char *status = notice ? notice : registry_notice;
    int status_space = SMALL_TEXT_SIZE + 4; // Keep footer buttons in place when a message appears.
    bool compact_fields = bottom < 435;
    if (compact_fields) label_row -= 3;
    int toolbar_height = bottom < 500 ? 26 : 32;
    int instructions_label_height = compact_fields ? 16 : 22;
    int chrome = header + 4 * label_row + 3 * field + segment + toolbar_height + instructions_label_height +
                 pad_bottom + status_space + footer;
    if (compact_fields) chrome -= label_row + field;
    int prompt_height = clamp(bottom - chrome - 8, 66, 88);
    int skills_height = SKILLS_HEADER_HEIGHT + attached_skill_rows() * SKILL_ROW_HEIGHT + 8;
    int content_height = chrome + prompt_height + skills_height;
    int height = clamp(content_height, 1, bottom - 8);
    int w = agent_editor_width(), x = (GetScreenWidth() - w) / 2;
    int y = clamp((bottom - height) / 2, 0, bottom);
    int left = x + DIALOG_PADDING, right = x + w - DIALOG_PADDING, inner = right - left;
    int actions_y = y + height - footer;
    Rectangle body = {x + 1, y + header, w - 2, actions_y - pad_bottom - status_space - y - header};
    int prompt_top = y + content_height - footer - pad_bottom - status_space - skills_height - prompt_height;
    bool prompt_owns_wheel = false;
    Vector2 mouse = ui_mouse_position();
    float wheel = controls && CheckCollisionPointRec(mouse, body) ? ui_mouse_wheel() : 0;
    if (wheel) {
        Rectangle active_prompt = {left, prompt_top - agent_editor.body_scroll, inner, prompt_height};
        if (CheckCollisionPointRec(mouse, active_prompt)) {
            Text_Layout layout = {.fixed_multiline_height = prompt_height};
            if (editor_layout(&editing, &layout, agent_editor.initial_prompt, 0, inner, true, NULL))
                prompt_owns_wheel = wheel > 0 ? agent_editor.prompt_edit.top > 0 :
                                    agent_editor.prompt_edit.top < layout.count - layout.visible;
            editor_free_layout(&layout);
        }
        if (!prompt_owns_wheel) agent_editor.body_scroll -= (int)(wheel * 36);
    }
    if (controls && ui_key_pressed(KEY_TAB)) {
        Editor *next = agent_editor.name_edit.focused ? &agent_editor.threshold_edit :
                       agent_editor.threshold_edit.focused ? &agent_editor.prompt_edit :
                       agent_editor.prompt_edit.focused && agent_editor.template_choice == TEMPLATE_CUSTOM ?
                           &agent_editor.preset_name_edit :
                       editing_overseer() ? &agent_editor.threshold_edit : &agent_editor.name_edit;
        focus_agent_field(next);
        int top = y + header + label_row, span = field;
        if (next == &agent_editor.prompt_edit) {
            top = prompt_top;
            span = prompt_height;
        } else if (next == &agent_editor.preset_name_edit) {
            top = prompt_top - toolbar_height;
            span = toolbar_height;
        }
        int first = top - agent_editor.body_scroll;
        int last = first + span;
        if (first < body.y) agent_editor.body_scroll -= (int)body.y - first;
        else if (last > body.y + body.height) agent_editor.body_scroll += last - (int)(body.y + body.height);
    }
    agent_editor.body_scroll = clamp(agent_editor.body_scroll, 0, content_height - height);
    int first_y = y + header + label_row - agent_editor.body_scroll;
    Rectangle harness = {left, first_y + field + label_row, inner, field};
    Rectangle model = {left, harness.y + field + label_row, inner, field};
    if (compact_fields) {
        int gap = 12;
        harness.width = (inner - gap) / 2;
        model = (Rectangle){harness.x + harness.width + gap, harness.y, inner - harness.width - gap, field};
    }
    int effort_y = (int)model.y + field + label_row;
    Rectangle dialog = {x, y, w, height};
    bool overseer = editing_overseer();
    const char *title = overseer ? agent_editor.id ? "Edit Clanker" : "Set Up Clanker" :
                        agent_editor.id ? "Edit Agent" : "New Agent";
    const char *scope = overseer ? NULL : agent_namespaces_view(manager, agent_editor.namespace_id).path;
    bool closed = draw_editor_header(dialog, bottom, header, title, scope ? folder_name(scope) : NULL, controls);
    BeginScissorMode((int)body.x, (int)body.y, (int)body.width, (int)body.height);
    control_clip = editing.clip = &body;

    const char *threshold_label = "Auto-compact at";
    int threshold_width = text_width(threshold_label, DIALOG_LABEL_SIZE) + DIALOG_PADDING;
    int threshold_x = right - threshold_width;
    editor_field(&agent_editor.name_edit, agent_editor.name, sizeof agent_editor.name, "Agent name",
                 (Rectangle){left, first_y, threshold_x - left - 12, field}, controls && !overseer,
                 controls && !overseer, editable && !overseer);
    editor_field(&agent_editor.threshold_edit, agent_editor.compact_threshold, sizeof agent_editor.compact_threshold, "Off",
                 (Rectangle){threshold_x, first_y, threshold_width, field}, controls, controls, editable);
    label(threshold_label, threshold_x, first_y - label_gap - DIALOG_LABEL_SIZE / 2,
          DIALOG_LABEL_SIZE, clanker_gruber.muted);
    const struct { const char *name; int x, y; } fields[] = {
        {"Name", left, first_y}, {"Harness", (int)harness.x, (int)harness.y},
        {"Model", (int)model.x, (int)model.y}, {"Thinking", left, effort_y},
    };
    for (size_t i = 0; i < COUNT_OF(fields); ++i) {
        label(fields[i].name, fields[i].x, fields[i].y - label_gap - DIALOG_LABEL_SIZE / 2,
              DIALOG_LABEL_SIZE, clanker_gruber.muted);
    }
    if (!overseer) { // Clanker has no to-dos.
        const char *auto_claim = agent_editor.auto_claim_todos ? "[x] Auto-claim to-dos" : "[ ] Auto-claim to-dos";
        int auto_width = text_width(auto_claim, SMALL_TEXT_SIZE);
        int auto_y = effort_y - label_gap - DIALOG_LABEL_SIZE / 2;
        int auto_height = DIALOG_LABEL_SIZE + 4;
        Rectangle auto_box = {right - auto_width, auto_y - auto_height / 2, auto_width, auto_height};
        bool auto_hover = control_hover(auto_box, controls);
        label(auto_claim, (int)auto_box.x, auto_y, SMALL_TEXT_SIZE,
              auto_hover || agent_editor.auto_claim_todos ? clanker_gruber.accent : clanker_gruber.muted);
        if (click(auto_hover)) agent_editor.auto_claim_todos = !agent_editor.auto_claim_todos;
    }
    size_t h = agent_editor.harness;
    const char *unavailable = h < COUNT_OF(harnesses) ? harness_unavailable[h] :
                              "No harness CLI available. See Settings.";
    const char *harness_label = h < COUNT_OF(harnesses) ? harnesses[h].label : "No harness available";
    if (select_box(harness, harness_label, controls && available_harness_count,
                   agent_editor.menu == HARNESS_MENU)) {
        agent_editor.menu = HARNESS_MENU;
        agent_editor.menu_cursor = 0;
        for (size_t i = 0; i < available_harness_count; ++i) {
            if (available_harnesses[i] == h) agent_editor.menu_cursor = i;
        }
    }
    bool has_models = model_count() > 0;
    const char *model_label = !has_models && !unavailable ? "Add models in Settings" : model_option(agent_editor.model).label;
    if (select_box(model, model_label, controls && has_models && !unavailable,
                   agent_editor.menu == MODEL_MENU)) {
        agent_editor.menu = MODEL_MENU;
        agent_editor.menu_cursor = agent_editor.model < model_count() ? agent_editor.model : 0;
    }
    if (h < COUNT_OF(harnesses)) {
        int count = (int)harnesses[h].level_count, gap = 4, space = inner + gap;
        for (int i = 0; i < count; ++i) {
            Rectangle box = {left + i * space / count, effort_y,
                             (i + 1) * space / count - i * space / count - gap, segment};
            bool hover = control_hover(box, controls && !unavailable);
            if (click(hover)) agent_editor.thinking = (size_t)i;
            bool active = agent_editor.thinking == (size_t)i;
            DrawRectangleRec(box, active ? clanker_gruber.selected : hover ? clanker_gruber.hover : clanker_gruber.surface);
            if (active) DrawRectangleLinesEx(box, 1, clanker_gruber.accent);
            const char *text = thinking_label(harnesses[h].levels[i]);
            label(text, (int)(box.x + (box.width - text_width(text, SMALL_TEXT_SIZE)) / 2), effort_y + segment / 2,
                  SMALL_TEXT_SIZE, active ? clanker_gruber.accent : clanker_gruber.text);
        }
    }
    int instructions_y = effort_y + segment;
    int toolbar_y = instructions_y + instructions_label_height;
    int prompt_y = toolbar_y + toolbar_height;
    label("Initial instructions", left, instructions_y + instructions_label_height / 2,
          DIALOG_LABEL_SIZE, clanker_gruber.muted);
    bool template_enter = controls && agent_editor.preset_name_edit.focused && ui_enter_pressed();
    Rectangle templates = draw_template_toolbar((Rectangle){left, toolbar_y, inner, toolbar_height},
                                                controls, editable, template_enter);
    editing.suppress_wheel = !prompt_owns_wheel;
    multiline_editor_field(&agent_editor.prompt_edit,
                           (Text_Buffer){.fixed = agent_editor.initial_prompt, .capacity = sizeof agent_editor.initial_prompt,
                                         .enter_inserts_newline = true},
                           "Optional", (Rectangle){left, prompt_y, inner, prompt_height}, controls, editable);
    editing.suppress_wheel = false;
    draw_attached_skills(left, prompt_y + prompt_height + 8, inner, controls);
    control_clip = editing.clip = NULL;
    EndScissorMode();
    draw_agent_scrollbar(body, agent_editor.body_scroll, (int)body.height + content_height - height);
    const char *warning = status ? NULL : harness_change_warning();
    if (!status) status = warning;
    if (!status) status = user_prompts_error;
    if (!status && builtin_prompt_error[0]) status = builtin_prompt_error;
    if (!status && editor_content_error[0]) status = editor_content_error;
    if (!status) status = unavailable;
    if (status) {
        fitted_label(status, left, actions_y - pad_bottom / 2 - SMALL_TEXT_SIZE / 2,
                     inner, SMALL_TEXT_SIZE, warning ? clanker_gruber.accent : clanker_gruber.muted);
    }
    const char *submit_text = agent_editor.id ? "Save Changes" : overseer ? "Start Clanker" : "Create Agent";
    bool can_submit = manager && (agent_editor.id || (!unavailable && has_models));
    Editor_Actions buttons = draw_editor_footer(dialog, bottom, submit_text,
        BUTTON_PRIMARY, agent_editor.id && !overseer ? "Delete" : NULL, controls, can_submit);
    DrawRectangleLinesEx((Rectangle){x, y, w, height}, 1, clanker_gruber.border);
    if (agent_editor.menu != NO_MENU) {
        draw_dropdown(agent_editor.menu == HARNESS_MENU ? harness :
                      agent_editor.menu == TEMPLATE_MENU ? templates : model, menu_open, bottom);
    } else if (closed || buttons.cancel) {
        close_editor();
    } else if (buttons.remove) {
        agent_editor.confirm_delete = true;
        notice = NULL;
    } else if (buttons.submit || (controls && can_submit && !template_enter &&
                                  !agent_editor.prompt_edit.focused && ui_enter_pressed())) {
        submit_editor();
    }
    if (agent_editor.skill_picker) draw_skill_picker(bottom, accept_input && editable && picker_open);
}

// State colors from the reference that are not in the shared palette.
static const Color green_color = {0x73, 0xc9, 0x36, 255};
typedef struct { const char *label; Color color; } Activity;

static Activity agent_activity(const Agent_Summary *agent) {
    if (agent->waiting) return (Activity){AGENT_STATUS_QUESTION, RED};
    if (!agent->running) return (Activity){AGENT_STATUS_STOPPED, clanker_gruber.muted};
    if (agent->busy == AGENT_COMPACTING) return (Activity){AGENT_STATUS_COMPACTING, clanker_gruber.accent};
    if (agent->busy) return (Activity){AGENT_STATUS_WORKING, clanker_gruber.accent};
    if (agent->background_active) return (Activity){AGENT_STATUS_WAITING, clanker_gruber.accent};
    return (Activity){AGENT_STATUS_IDLE, green_color};
}

static void open_settings(void) {
    settings_view.open = true;
    settings_view.page = SETTINGS_HEALTH;
    settings_view.scroll = 0;
    settings_view.card_focus = -1;
    check_harnesses();
    chat_settings_refresh(&settings, !harness_unavailable[MODEL_HARNESS_PI]);
}

static void open_dictation_settings(void) {
    settings_view.overview_scroll = settings_view.scroll;
    settings_view.scroll = 0;
    settings_view.page = SETTINGS_DICTATION;
    settings_view.voice.draft = settings.speech;
    memset(settings_view.voice.fields, 0, sizeof settings_view.voice.fields);
    settings_view.voice.save_error = NULL;
}

static void reset_model_fields(void) {
    settings_view.models.draft = (Catalog_Model){0};
    settings_view.models.id_edit = settings_view.models.label_edit = (Editor){0};
    settings_view.models.error = NULL;
}

static void open_model_settings(void) {
    settings_view.overview_scroll = settings_view.scroll;
    settings_view.scroll = 0;
    settings_view.page = SETTINGS_MODELS;
    settings_view.models.harness = MODEL_HARNESS_CODEX;
    reset_model_fields();
}

static void save_model_change(const char *id, const char *label) {
    settings_view.models.error = chat_settings_save_model(&settings, settings_view.models.harness, id, label,
                                                          !harness_unavailable[MODEL_HARNESS_PI]);
    if (!settings_view.models.error && label) reset_model_fields();
}

static void close_settings(void) {
    settings_view.open = false;
    chat_settings_close_view(&settings);
}

static void leave_settings_page(void) {
    if (settings_view.page == SETTINGS_HEALTH) {
        close_settings();
    } else {
        settings_view.page = SETTINGS_HEALTH;
        settings_view.scroll = settings_view.overview_scroll;
    }
}

static void format_quota_period(char *out, size_t cap, int64_t seconds) {
    enum { MINUTE = 60, HOUR = 60 * MINUTE, DAY = 24 * HOUR, WEEK = 7 * DAY };
    if (seconds <= 0) snprintf(out, cap, "Usage limit");
    else if (seconds == WEEK) snprintf(out, cap, "Weekly limit");
    else if (seconds % DAY == 0) snprintf(out, cap, "%" PRId64 "-day limit", seconds / DAY);
    else if (seconds % HOUR == 0) snprintf(out, cap, "%" PRId64 "-hour limit", seconds / HOUR);
    else if (seconds % MINUTE == 0) snprintf(out, cap, "%" PRId64 "-min limit", seconds / MINUTE);
    else snprintf(out, cap, "%" PRId64 "-sec limit", seconds);
}

static bool format_quota_reset(char *out, size_t cap, int64_t reset_unix, time_t now) {
    if (reset_unix <= 0) return false;
    time_t deadline = (time_t)reset_unix;
    struct tm reset, today;
    if ((int64_t)deadline != reset_unix || !localtime_r(&deadline, &reset)) return false;
    const char *format = "Resets %Y-%m-%d %H:%M";
    if (now != (time_t)-1 && localtime_r(&now, &today) && reset.tm_year == today.tm_year) {
        format = reset.tm_yday == today.tm_yday ? "Resets at %H:%M" : "Resets %a, %b %d %H:%M";
    }
    return strftime(out, cap, format, &reset) != 0;
}

static void draw_quota(int x, int y, int width, const ConnectionQuota *quota, time_t now) {
    double percent = quota->percent_used;
    int64_t period = quota->period_seconds, reset = quota->reset_unix;
    char period_label[48], reset_label[96], used[24];
    if (!quota->label) format_quota_period(period_label, sizeof period_label, period);
    snprintf(used, sizeof used, "%.0f%% used", percent);
    int left_width = width * 46 / 100;
    int used_width = text_width("100% used", SMALL_TEXT_SIZE);
    int track_x = x + left_width + SETTINGS_GAP;
    int track_width = width - left_width - used_width - 2 * SETTINGS_GAP;
    int cy = y + SMALL_TEXT_SIZE / 2;
    fitted_label(quota->label ? quota->label : period_label, x, cy, left_width, SMALL_TEXT_SIZE, clanker_gruber.text);
    if (format_quota_reset(reset_label, sizeof reset_label, reset, now)) {
        fitted_label(reset_label, x, cy + SMALL_TEXT_SIZE + 4, left_width,
                     SMALL_TEXT_SIZE, clanker_gruber.muted);
    }
    label(used, x + width - text_width(used, SMALL_TEXT_SIZE), cy, SMALL_TEXT_SIZE, clanker_gruber.muted);
    if (track_width <= 0) return;
    DrawRectangle(track_x, cy - 3, track_width, 6, clanker_gruber.panel);
    DrawRectangle(track_x, cy - 3, (int)(track_width * percent / 100 + 0.5), 6, clanker_gruber.accent);
    if (period > 0 && reset > 0 && now != (time_t)-1) {
        // The deadline is the end of the reported window, not the probe time.
        double elapsed = 1.0 - ((double)reset - (double)now) / (double)period;
        int offset = elapsed <= 0 ? 0 : elapsed >= 1 ? track_width - 1 :
                     (int)(elapsed * (track_width - 1) + 0.5);
        DrawRectangle(track_x + offset, cy - 7, 2, 14, WHITE);
    }
}

static int dialog_paragraph(const char *text, int x, int y, int width, bool draw, Color ink);

static const char *recorder_name(void) {
    return settings.microphone.recorder_name ? TextFormat("Recorder \xc2\xb7 %s", settings.microphone.recorder_name) :
                                           "Recorder";
}

static void draw_health_row(const char *name, Settings_Health health, int x, int y, int width) {
    const char *status = health.issue ? "Unhealthy" : "Healthy";
    Color ink = health.issue ? error_color : green_color;
    int right = x + width - text_width(status, SMALL_TEXT_SIZE);
    int cy = y + LABEL_SIZE / 2;
    fitted_label(name, x, cy, right - x - 22, LABEL_SIZE, clanker_gruber.text);
    DrawCircle(right - 10, cy, 3.5f, ink);
    label(status, right, cy, SMALL_TEXT_SIZE, ink);
}

static int layout_health_row(const char *name, Settings_Health health, int x, int y, int width, bool draw) {
    if (draw) draw_health_row(name, health, x, y, width);
    if (!health.issue) return LABEL_SIZE;
    return LABEL_SIZE + SETTINGS_GAP +
           dialog_paragraph(health.issue, x, y + LABEL_SIZE + SETTINGS_GAP, width, draw,
                            health.checking ? clanker_gruber.muted : error_color);
}

static int layout_health_card(const char *name, Settings_Health health, const ConnectionAccount *account,
                              Rectangle box, time_t now, Rectangle area, bool draw, bool controls,
                              bool focused, bool *activated) {
    int x = (int)box.x + SETTINGS_CARD_PADDING, y = (int)box.y + SETTINGS_CARD_PADDING;
    int width = (int)box.width - 2 * SETTINGS_CARD_PADDING;
    int row = layout_health_row(name, health, x, y, width, false);
    const ConnectionQuota *quotas[CONNECTION_QUOTA_CAP];
    size_t count = 0;
    if (!health.issue && account) {
        for (size_t i = 0; i < account->quota_count && i < COUNT_OF(account->quotas); ++i) {
            const ConnectionQuota *quota = &account->quotas[i];
            if (quota->percent_used >= 0 && quota->percent_used <= 100) quotas[count++] = quota;
        }
    }
    int usage = count ? SETTINGS_GAP + (int)count * SETTINGS_QUOTA_HEIGHT : 0;
    box.height = 2 * SETTINGS_CARD_PADDING + row + usage;
    if (draw) {
        bool hover = control_hover(box, controls && activated && CheckCollisionPointRec(ui_mouse_position(), area));
        DrawRectangleRec(box, clanker_gruber.surface);
        DrawRectangleLinesEx(box, 1, hover || focused ? clanker_gruber.accent : clanker_gruber.border);
        layout_health_row(name, health, x, y, width, true);
        for (size_t i = 0; i < count; ++i) {
            draw_quota(x, y + row + SETTINGS_GAP + (int)i * SETTINGS_QUOTA_HEIGHT, width, quotas[i], now);
        }
        if (activated) *activated = click(hover) ||
            (controls && focused && (ui_enter_pressed() || ui_key_pressed(KEY_SPACE)));
    }
    return (int)box.height;
}

static void save_dictation_settings(void) {
    if (settings.validation.request) return;
    settings_view.voice.save_error = chat_settings_save_speech(&settings, &settings_view.voice.draft);
}

static int layout_dictation_page(int x, int y, int width, Rectangle area, bool draw, bool controls) {
    const int row = 33, gap = SETTINGS_GAP, pad = SETTINGS_CARD_PADDING;
    int start = y, left = x + pad, inner = width - 2 * pad;
    int recorder_y = y + pad;
    Settings_Health recorder = chat_settings_recorder_health(&settings), mic = chat_settings_microphone_health(&settings);
    int mic_y = recorder_y + layout_health_row(recorder_name(), recorder, left, recorder_y, inner, false) + gap;
    int audio_end = mic_y + layout_health_row("Microphone", mic, left, mic_y, inner, false) + pad;
    if (draw) {
        Rectangle audio = {x, y, width, audio_end - y};
        DrawRectangleRec(audio, clanker_gruber.surface);
        DrawRectangleLinesEx(audio, 1, clanker_gruber.border);
        layout_health_row(recorder_name(), recorder, left, recorder_y, inner, true);
        layout_health_row("Microphone", mic, left, mic_y, inner, true);
    }
    y = audio_end + gap;
    Settings_Health speech = chat_settings_speech_health(&settings);
    int speech_y = y + pad;
    int fields_y = speech_y + layout_health_row("Speech-to-text", speech, left, speech_y, inner, false) + gap;
    const struct { const char *label, *hint; char *text; size_t capacity; } fields[] = {
        {"Endpoint", "https://service.example/v1/audio/transcriptions", settings_view.voice.draft.url, sizeof settings_view.voice.draft.url},
        {"Model (optional)", "", settings_view.voice.draft.model, sizeof settings_view.voice.draft.model},
        {"API key environment variable (optional)", "", settings_view.voice.draft.key_env, sizeof settings_view.voice.draft.key_env},
    };
    int field_height = SMALL_TEXT_SIZE + row + 2 * gap;
    int buttons_y = fields_y + (int)COUNT_OF(fields) * field_height;
    int end = buttons_y + row + pad;
    if (settings_view.voice.save_error)
        end += gap + dialog_paragraph(settings_view.voice.save_error, left, buttons_y + row + gap, inner, false, error_color);
    if (draw) {
        Rectangle card = {x, y, width, end - y};
        DrawRectangleRec(card, clanker_gruber.surface);
        DrawRectangleLinesEx(card, 1, clanker_gruber.border);
        layout_health_row("Speech-to-text", speech, left, speech_y, inner, true);
        for (size_t i = 0; i < COUNT_OF(fields); ++i) {
            int field_y = fields_y + (int)i * field_height;
            label(fields[i].label, left, field_y + SMALL_TEXT_SIZE / 2, SMALL_TEXT_SIZE, clanker_gruber.muted);
            Rectangle box = {left, field_y + SMALL_TEXT_SIZE + gap, inner, row};
            bool visible = box.y >= area.y && box.y + box.height <= area.y + area.height;
            editor_field(&settings_view.voice.fields[i], fields[i].text, fields[i].capacity, fields[i].hint,
                         box, controls, controls && visible, true);
        }
        bool visible = buttons_y >= area.y && buttons_y + row <= area.y + area.height;
        int button_width = text_width("Save", BUTTON_TEXT_SIZE) + 24;
        if (settings_view.voice.save_error)
            dialog_paragraph(settings_view.voice.save_error, left, buttons_y + row + gap, inner, true, error_color);
        if (action_button((Rectangle){left, buttons_y, button_width, row}, "Save",
                          controls && visible && !settings.validation.request, BUTTON_PRIMARY))
            save_dictation_settings();
    }
    return end - start;
}

static bool settings_row_visible(Rectangle row, Rectangle area) {
    return row.y >= area.y && row.y + row.height <= area.y + area.height;
}

static void draw_model_chip(int x, int y) {
    Color ink = clanker_gruber.muted;
    DrawRectangleLines(x - 5, y - 5, 11, 11, ink);
    DrawRectangleLines(x - 2, y - 2, 5, 5, ink);
    for (int pin = -2; pin <= 2; pin += 4) {
        DrawLine(x + pin, y - 8, x + pin, y - 5, ink);
        DrawLine(x + pin, y + 5, x + pin, y + 8, ink);
        DrawLine(x - 8, y + pin, x - 5, y + pin, ink);
        DrawLine(x + 5, y + pin, x + 8, y + pin, ink);
    }
}

static void draw_trash_icon(int x, int y, Color ink) {
    DrawLine(x - 7, y - 4, x + 7, y - 4, ink);
    DrawRectangleLines(x - 2, y - 7, 5, 4, ink);
    DrawLine(x - 5, y - 4, x - 4, y + 7, ink);
    DrawLine(x + 5, y - 4, x + 4, y + 7, ink);
    DrawLine(x - 4, y + 7, x + 4, y + 7, ink);
    DrawLine(x - 2, y - 1, x - 2, y + 4, ink);
    DrawLine(x + 2, y - 1, x + 2, y + 4, ink);
}

static bool model_trash_button(Rectangle box, bool enabled) {
    bool hover = control_hover(box, enabled);
    draw_trash_icon((int)(box.x + box.width / 2), (int)(box.y + box.height / 2),
                    hover ? error_color : clanker_gruber.muted);
    return click(hover);
}

static int layout_models_page(int x, int y, int width, Rectangle area, bool draw, bool controls) {
    enum {
        TAB_HEIGHT = 42, TAB_GAP = 24, ROW_HEIGHT = 35, INPUT_HEIGHT = 30,
        COLUMN_GAP = 12, ICON_WIDTH = 20, ACTION_WIDTH = 42, SECTION_GAP = 16,
    };
    const Model_List *list = &settings.models.lists[settings_view.models.harness];
    const char *error = settings.models_error ? settings.models_error : settings_view.models.error;
    bool editable = !settings.models_error;

    int tabs_y = y - DIALOG_PADDING, tabs_bottom = tabs_y + TAB_HEIGHT;
    int list_heading = tabs_bottom + SECTION_GAP;
    int list_y = list_heading + LABEL_SIZE + SETTINGS_GAP;
    int list_rows = list->count ? (int)list->count : 1;
    int add_heading = list_y + list_rows * ROW_HEIGHT + SECTION_GAP;
    int form_y = add_heading + SMALL_TEXT_SIZE + SETTINGS_GAP;
    int form_bottom = form_y + INPUT_HEIGHT + SETTINGS_GAP;
    int error_y = form_bottom + SETTINGS_GAP;
    int end = error ? error_y + dialog_paragraph(error, x, error_y, width, false, error_color) : form_bottom;
    if (!draw) return end - y;

    Color separator = clanker_gruber.surface;
    DrawLine(x - DIALOG_PADDING, tabs_bottom, x + width + DIALOG_PADDING, tabs_bottom, separator);
    const Model_Harness tabs[] = {
        MODEL_HARNESS_CODEX, MODEL_HARNESS_CLAUDE, MODEL_HARNESS_AGY, MODEL_HARNESS_PI, MODEL_HARNESS_COPILOT,
    };
    int tab_x = x;
    for (size_t i = 0; i < COUNT_OF(tabs); ++i) {
        const char *name = harnesses[tabs[i]].label;
        int tab_width = text_width(name, LABEL_SIZE);
        Rectangle tab = {tab_x, tabs_y, tab_width, TAB_HEIGHT};
        bool active = settings_view.models.harness == tabs[i];
        bool hover = control_hover(tab, controls && CheckCollisionPointRec(ui_mouse_position(), area));
        label(name, tab_x, tabs_y + TAB_HEIGHT / 2, LABEL_SIZE, active ? clanker_gruber.accent :
              hover ? clanker_gruber.text : clanker_gruber.muted);
        if (active) DrawRectangle(tab_x, tabs_bottom - 1, tab_width, 2, clanker_gruber.accent);
        if (!active && click(hover)) {
            settings_view.models.harness = tabs[i];
            reset_model_fields();
            return end - y;
        }
        tab_x += tab_width + TAB_GAP;
    }

    int text_width_total = width - ICON_WIDTH - ACTION_WIDTH - 3 * COLUMN_GAP;
    int name_width = text_width_total * 20 / 43;
    int id_width = text_width_total - name_width;
    int icon_x = x + ICON_WIDTH / 2, name_x = x + ICON_WIDTH + COLUMN_GAP;
    int id_x = name_x + name_width + COLUMN_GAP, action_x = x + width - ACTION_WIDTH;

    label(TextFormat("Models (%zu)", list->count), x, list_heading + LABEL_SIZE / 2, LABEL_SIZE, clanker_gruber.text);
    if (!list->count && editable)
        label("No models configured.", x, list_y + ROW_HEIGHT / 2, SMALL_TEXT_SIZE, clanker_gruber.muted);
    for (size_t i = 0; i < list->count; ++i) {
        int row_y = list_y + (int)i * ROW_HEIGHT, cy = row_y + ROW_HEIGHT / 2;
        if (row_y + ROW_HEIGHT < area.y || row_y > area.y + area.height) continue;
        Rectangle row = {x, row_y, width, ROW_HEIGHT};
        Vector2 mouse = ui_mouse_position();
        if (controls && CheckCollisionPointRec(mouse, area) && CheckCollisionPointRec(mouse, row))
            DrawRectangleRec(row, clanker_gruber.surface);
        DrawLine(x, row_y + ROW_HEIGHT - 1, x + width, row_y + ROW_HEIGHT - 1, separator);
        const Catalog_Model *model = &list->items[i];
        draw_model_chip(icon_x, cy);
        fitted_label(model->label[0] ? model->label : model->id, name_x, cy, name_width, LABEL_SIZE, clanker_gruber.text);
        fitted_label(model->id, id_x, cy, id_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
        Rectangle remove = {action_x, row_y, ACTION_WIDTH, ROW_HEIGHT};
        if (model_trash_button(remove, controls && settings_row_visible(remove, area))) {
            save_model_change(model->id, NULL);
            return end - y;
        }
    }

    label("Add model", x, add_heading + SMALL_TEXT_SIZE / 2, SMALL_TEXT_SIZE, clanker_gruber.muted);
    draw_model_chip(icon_x, form_y + INPUT_HEIGHT / 2);
    DrawLine(x, form_bottom, x + width, form_bottom, separator);
    bool form_enabled = controls && editable;
    if (form_enabled && ui_key_pressed(KEY_TAB)) {
        settings_view.models.id_edit.focused = settings_view.models.label_edit.focused;
        settings_view.models.label_edit.focused = !settings_view.models.id_edit.focused;
    }
    Rectangle name = {name_x, form_y, name_width, INPUT_HEIGHT};
    Rectangle id = {id_x, form_y, id_width, INPUT_HEIGHT};
    bool visible = settings_row_visible(name, area);
    editor_field(&settings_view.models.label_edit, settings_view.models.draft.label, sizeof settings_view.models.draft.label,
                 "Display name (optional)", name, form_enabled, form_enabled && visible, editable);
    editor_field(&settings_view.models.id_edit, settings_view.models.draft.id, sizeof settings_view.models.draft.id,
                 "Model ID", id, form_enabled, form_enabled && visible, editable);
    if (error) dialog_paragraph(error, x, error_y, width, true, error_color);
    Rectangle save = {action_x, form_y, ACTION_WIDTH, INPUT_HEIGHT};
    if (action_button(save, "OK", form_enabled && visible && settings_view.models.draft.id[0], BUTTON_PRIMARY)) {
        save_model_change(settings_view.models.draft.id, settings_view.models.draft.label);
        if (!settings_view.models.error && list->count > (size_t)list_rows)
            settings_view.scroll += ROW_HEIGHT;
    }
    return end - y;
}

static int layout_settings_body(int x, int y, int width, time_t now, Rectangle area, bool draw, bool controls) {
    if (settings_view.page == SETTINGS_DICTATION) return layout_dictation_page(x, y, width, area, draw, controls);
    if (settings_view.page == SETTINGS_MODELS) return layout_models_page(x, y, width, area, draw, controls);
    const struct {
        const char *id, *name;
        const ConnectionAccount *account;
    } providers[] = {
        {AGENT_PROVIDER_CODEX, "Codex", &settings.accounts.codex},
        {AGENT_PROVIDER_CLAUDE, "Claude Code", &settings.accounts.claude},
        {AGENT_PROVIDER_AGY, "AGY", &settings.accounts.agy},
        {AGENT_PROVIDER_PI, "Pi", &settings.accounts.pi},
        {AGENT_PROVIDER_COPILOT, "GitHub Copilot", &settings.accounts.copilot},
    };
    int top = y;
    for (size_t i = 0; i < COUNT_OF(providers); ++i) {
        size_t harness = harness_index(providers[i].id);
        Settings_Health health = chat_settings_provider_health(&settings, providers[i].id,
                                                              harness_unavailable[harness], providers[i].account);
        y += layout_health_card(providers[i].name, health, providers[i].account,
                                (Rectangle){x, y, width, 0}, now, area, draw, false, false, NULL) + SETTINGS_GAP;
    }
    const struct {
        const char *name;
        Settings_Health health;
        void (*open)(void);
    } cards[] = {
        {"Dictation", chat_settings_dictation_health(&settings), open_dictation_settings},
        {"Models", chat_settings_models_health(&settings), open_model_settings},
    };
    if (draw && controls && ui_key_pressed(KEY_TAB))
        settings_view.card_focus = (settings_view.card_focus + 1) % (int)COUNT_OF(cards);
    for (int i = 0; i < (int)COUNT_OF(cards); ++i) {
        if (i) y += SETTINGS_GAP;
        bool activated = false;
        y += layout_health_card(cards[i].name, cards[i].health, NULL, (Rectangle){x, y, width, 0},
                                now, area, draw, controls, settings_view.card_focus == i, &activated);
        if (activated) cards[i].open();
    }
    return y - top;
}

static void draw_settings(int bottom, bool accept_input) {
    const int margin = 16, header = 44, footer = 54;
    bool overview = settings_view.page == SETTINGS_HEALTH;
    const char *title = overview ? "Settings" : settings_view.page == SETTINGS_MODELS ? "Models" : "Dictation";
    int w = clamp(GetScreenWidth() - 2 * margin, 1, SETTINGS_WIDTH), x = (GetScreenWidth() - w) / 2;
    int left = x + DIALOG_PADDING, right = x + w - DIALOG_PADDING;
    int inner = right - left;
    time_t now = time(NULL);
    int content = layout_settings_body(left, 0, inner, now, (Rectangle){0}, false, false);
    int body = clamp(bottom - 2 * margin - header - footer, 1, content + 2 * DIALOG_PADDING);
    int height = header + body + footer, y = (bottom - height) / 2;
    int body_y = y + header, actions_y = body_y + body;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 153});
    DrawRectangle(x, y, w, height, clanker_gruber.bg);
    DrawRectangle(x, y, w, header, clanker_gruber.panel);
    label(title, left, y + header / 2, LABEL_SIZE, clanker_gruber.text);
    Rectangle close = {right - 24, y + (header - 24) / 2, 24, 24};
    bool close_hover = control_hover(close, accept_input);
    label("\xc3\x97", (int)close.x + 6, y + header / 2, CLOSE_ICON_SIZE,
          close_hover ? clanker_gruber.accent : clanker_gruber.muted);

    int max_scroll = content + 2 * DIALOG_PADDING - body;
    Rectangle area = {x, body_y, w, body};
    if (accept_input && max_scroll > 0) {
        if (CheckCollisionPointRec(ui_mouse_position(), area)) {
            settings_view.scroll -= (int)(ui_mouse_wheel() * SETTINGS_QUOTA_HEIGHT);
        }
        if (editor_key_step(KEY_UP)) settings_view.scroll -= SETTINGS_QUOTA_HEIGHT;
        if (editor_key_step(KEY_DOWN)) settings_view.scroll += SETTINGS_QUOTA_HEIGHT;
        if (editor_key_step(KEY_PAGE_UP)) settings_view.scroll -= body;
        if (editor_key_step(KEY_PAGE_DOWN)) settings_view.scroll += body;
    }
    settings_view.scroll = clamp(settings_view.scroll, 0, max_scroll);
    int content_y = body_y + DIALOG_PADDING - settings_view.scroll;
    BeginScissorMode(x + 1, body_y, w - 2, body);
    layout_settings_body(left, content_y, inner, now, area, true, accept_input);
    EndScissorMode();
    if (max_scroll > 0) {
        float thumb = (float)body * body / (body + max_scroll);
        float offset = (body - thumb) * settings_view.scroll / max_scroll;
        DrawRectangleRec((Rectangle){right + DIALOG_PADDING / 2, body_y + offset, 2, thumb},
                         clanker_gruber.muted);
    }

    DrawLine(x, actions_y, x + w, actions_y, clanker_gruber.border);
    bool done = action_button((Rectangle){right - 80, actions_y + (footer - 36) / 2, 80, 36},
                              overview ? "Done" : "Back", accept_input, BUTTON_NORMAL);
    DrawRectangleLinesEx((Rectangle){x, y, w, height}, 1, clanker_gruber.border);
    if (click(close_hover) || (accept_input && ui_key_pressed(KEY_ESCAPE))) close_settings();
    else if (done) leave_settings_page();
}

static int folder_path_order(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void open_folder_picker(Aids_String_Slice path) {
    char *copy = NULL;
    if (!path.len || aids_string_slice_to_cstr(&path, &copy) != AIDS_OK || !DirectoryExists(copy)) {
        free(copy);
        notice = "Could not open the folder.";
        return;
    }
    close_folder_picker();
    folder_picker.path = copy;
    folder_picker.files = LoadDirectoryFiles(copy);
    char **paths = folder_picker.files.paths;
    for (unsigned int i = 0; i < folder_picker.files.count; ++i) {
        if (!DirectoryExists(paths[i])) continue;
        char *entry = paths[i];
        paths[i] = paths[folder_picker.count];
        paths[folder_picker.count++] = entry;
    }
    if (folder_picker.count > 1) qsort(paths, folder_picker.count, sizeof *paths, folder_path_order);
    notice = NULL;
}

static void draw_folder_picker(int bottom, bool accept_input) {
    int width = clamp(GetScreenWidth() - 32, 1, DIALOG_WIDTH), x = (GetScreenWidth() - width) / 2;
    int header = 52, footer = 86;
    int rows = clamp((bottom - header - footer - 76) / FOLDER_PICKER_ROW_HEIGHT, 1, FOLDER_PICKER_MAX_ROWS);
    int height = header + 48 + rows * FOLDER_PICKER_ROW_HEIGHT + footer;
    int y = clamp((bottom - height) / 2, 0, bottom), left = x + DIALOG_PADDING, right = x + width - DIALOG_PADDING;
    int list_y = y + header + 48, inner = right - left;
    bool enabled = accept_input && !action_pending();
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 153});
    DrawRectangle(x, y, width, height, clanker_gruber.bg);
    DrawRectangle(x, y, width, header, clanker_gruber.panel);
    DrawRectangleLinesEx((Rectangle){x, y, width, height}, 1, clanker_gruber.border);
    label("Add Project", left, y + header / 2, LABEL_SIZE, clanker_gruber.text);
    Aids_String_Slice parent = aids_string_slice_from_cstr(folder_picker.path);
    parent.len = platform_path_parent_length((const char *)parent.str, parent.len);
    bool up = action_button((Rectangle){left, y + header + 7, 48, 34}, "Up", enabled && parent.len, BUTTON_NORMAL);
    if (parent.len && (up || (enabled && ui_key_pressed(KEY_BACKSPACE)))) {
        open_folder_picker(parent);
        return;
    }
    fitted_label(folder_picker.path, left + 58, y + header + 24, inner - 58, SMALL_TEXT_SIZE, clanker_gruber.muted);
    if (enabled && folder_picker.count) {
        int last = (int)folder_picker.count - 1;
        int movement = ui_key_pressed(KEY_DOWN) - ui_key_pressed(KEY_UP);
        folder_picker.selected = clamp(folder_picker.selected + movement, 0, last);
        if (movement) folder_picker.top = clamp(folder_picker.top, folder_picker.selected - rows + 1, folder_picker.selected);
        if (ui_key_pressed(KEY_RIGHT)) {
            open_folder_picker(aids_string_slice_from_cstr(folder_picker.files.paths[folder_picker.selected]));
            return;
        }
        if (CheckCollisionPointRec(ui_mouse_position(), (Rectangle){left, list_y, inner, rows * FOLDER_PICKER_ROW_HEIGHT}))
            folder_picker.top -= (int)ui_mouse_wheel();
        folder_picker.top = clamp(folder_picker.top, 0, clamp(last + 1 - rows, 0, last));
    }
    if (!folder_picker.count) label("No subfolders", left, list_y + FOLDER_PICKER_ROW_HEIGHT / 2,
                                    SMALL_TEXT_SIZE, clanker_gruber.muted);
    for (int i = 0; i < rows && (unsigned int)(folder_picker.top + i) < folder_picker.count; ++i) {
        int index = folder_picker.top + i;
        const char *path = folder_picker.files.paths[index];
        Rectangle row = {left, list_y + i * FOLDER_PICKER_ROW_HEIGHT, inner, FOLDER_PICKER_ROW_HEIGHT};
        bool hover = control_hover(row, enabled), selected = index == folder_picker.selected;
        if (hover || selected) DrawRectangleRec(row, hover ? clanker_gruber.hover : clanker_gruber.surface);
        fitted_label(folder_name(path), left + 8, (int)row.y + FOLDER_PICKER_ROW_HEIGHT / 2, inner - 16,
                     SMALL_TEXT_SIZE, selected ? clanker_gruber.accent : clanker_gruber.text);
        if (click(hover)) { open_folder_picker(aids_string_slice_from_cstr(path)); return; }
    }
    int buttons_y = y + height - 46;
    if (notice) fitted_label(notice, left, buttons_y - 15, inner, SMALL_TEXT_SIZE, clanker_gruber.accent);
    bool cancel = action_button((Rectangle){left, buttons_y, 84, 34}, "Cancel", enabled, BUTTON_NORMAL);
    bool add = action_button((Rectangle){right - 132, buttons_y, 132, 34}, "Add Project", enabled, BUTTON_PRIMARY);
    if (cancel || (enabled && ui_key_pressed(KEY_ESCAPE))) { close_folder_picker(); notice = NULL; }
    else if ((add || (enabled && ui_enter_pressed())) && queue_action(AGENT_ADD_FOLDER, 0)) {
        queued.prompt = folder_picker.path;
        notice = NULL;
    }
}

typedef struct {
    const Agent_Summary *agent;
    const char *text;
    const Todo *task;
    const Agent_Summary *assignee;
    int y;
    // Zero right means a sidebar tip: right-aligned at the sidebar, top edge at y.
    // Otherwise the bottom edge sits TOOLTIP_GAP above y, near anchor and within [left, right].
    int left, right, anchor;
} Agent_Tooltip;

#define TOOLTIP_GAP 4

static Rectangle sidebar_dots(int right, int cy) {
    return (Rectangle){right - SIDEBAR_DOTS_INSET - SIDEBAR_DOTS_WIDTH, cy - SIDEBAR_DOTS_HEIGHT / 2,
                       SIDEBAR_DOTS_WIDTH, SIDEBAR_DOTS_HEIGHT};
}

static void draw_sidebar_dots(Rectangle dots, bool hover) {
    int x = (int)(dots.x + dots.width / 2), cy = (int)(dots.y + dots.height / 2);
    for (int j = -1; j <= 1; ++j)
        DrawCircle(x, cy + j * 5, 1.4f, hover ? clanker_gruber.accent : clanker_gruber.muted);
}

static void draw_folder_outline(int x, int cy, Color ink) {
    DrawRectangleLines(x, cy - 3, 14, 9, ink);
    DrawLine(x, cy - 5, x + 5, cy - 5, ink);
    DrawLine(x, cy - 5, x, cy - 3, ink);
}

static int dialog_paragraph(const char *text, int x, int y, int width, bool draw, Color ink) {
    int columns = clamp(width / editing.cell_width, 1, INT_MAX), line = SMALL_TEXT_SIZE + 5;
    size_t len = strlen(text);
    int height = 0;
    for (size_t at = 0; at < len; height += line) {
        size_t end = bubble_row(text, at, len, columns);
        if (end < len && text[end] != '\n' && text[end] != ' ') {
            size_t word = end;
            while (word > at && text[word] != ' ') --word;
            if (word > at) end = word;
        }
        if (draw && end > at) label(TextFormat("%.*s", (int)(end - at), text + at), x, y + height + line / 2,
                                    SMALL_TEXT_SIZE, ink);
        at = end;
        while (at < len && (text[at] == ' ' || text[at] == '\n')) ++at;
    }
    return height;
}

static void close_project_editor(void) {
    project_editor.id = 0;
    notice = NULL;
}

static void draw_project_close(int bottom, bool accept, Agent_Namespace_View folder) {
    const char *warning = folder.running ? TextFormat("Stops %zu running agent%s. Project files stay on disk.",
        folder.running, folder.running == 1 ? "" : "s") : "Project files stay on disk.";
    Editor_Actions buttons = draw_editor_confirmation(bottom, accept, (Editor_Confirmation){
        .heading = "Close Project?", .name = folder_name(folder.path), .warning = warning,
        .error = notice, .button = "Close Project", .affects_subtree = folder.running > 0, .ready = true});
    if (buttons.cancel) {
        project_editor.confirm_close = false;
        notice = NULL;
    } else if (buttons.submit && queue_action(AGENT_STOP_CLOSE_FOLDER, 0)) {
        queued.namespace_id = project_editor.id;
    }
}

static void draw_project_path(Rectangle box, const char *path, bool accept) {
    Rectangle copy = {box.x + box.width - box.height, box.y + 1, box.height - 1, box.height - 2};
    Text_Layout layout = {.rect = {.x = box.x + 6, .height = box.height}};
    Editor *editor = &project_editor.path;
    int width = (int)(copy.x - layout.rect.x);
    editor_update(&editing, editor, (Text_Buffer){.read_only = path}, &layout, (int)box.y, width, accept, false, NULL);
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, accept && editor->focused ? clanker_gruber.accent : clanker_gruber.border);
    editor_draw(&editing, chat_fonts[CHAT_TEXT_SIZE], ui_scale, editor, &layout, path, "", true);
    editor_free_layout(&layout);
    bool hover = control_hover(copy, accept);
    if (hover) DrawRectangleRec(copy, clanker_gruber.hover);
    draw_copy_icon((int)(copy.x + copy.width / 2), (int)(copy.y + copy.height / 2),
                   hover ? clanker_gruber.accent : clanker_gruber.muted);
    if (click(hover) && copy_transcript_text(aids_string_slice_from_cstr(path))) notice = "Folder path copied.";
}

static void draw_project_editor(int bottom, bool accept_input) {
    Agent_Namespace_View folder = agent_namespaces_view(manager, project_editor.id);
    if (!folder.path || folder.closed) { close_project_editor(); return; }
    bool accept = accept_input && !action_pending();
    if (project_editor.confirm_close) {
        draw_project_close(bottom, accept, folder);
        return;
    }
    Editor_Metrics metrics = editor_metrics(bottom);
    int footer = editor_footer_height(bottom), status_space = SMALL_TEXT_SIZE + 4;
    int width = editor_width(), x = (GetScreenWidth() - width) / 2;
    int height = metrics.header + metrics.label_row + 2 * metrics.field + DIALOG_PADDING +
                 metrics.pad_bottom + status_space + footer;
    int y = clamp((bottom - height) / 2, 0, bottom);
    int left = x + DIALOG_PADDING, inner = width - 2 * DIALOG_PADDING;
    int path_y = y + metrics.header + metrics.label_row;
    Rectangle dialog = {x, y, width, height};
    bool closed = draw_editor_header(dialog, bottom, metrics.header, "Edit Project", folder_name(folder.path), accept);
    label("Folder path", left, path_y - metrics.label_gap - DIALOG_LABEL_SIZE / 2,
          DIALOG_LABEL_SIZE, clanker_gruber.muted);
    draw_project_path((Rectangle){left, path_y, inner, metrics.field}, folder.path, accept);
    if (action_button((Rectangle){left, path_y + metrics.field + DIALOG_PADDING, inner, metrics.field},
                      "Open in File Manager", accept, BUTTON_NORMAL)) {
        notice = chat_folder_open_external(folder.path) ? NULL : "Could not open the folder in the default file manager.";
    }
    if (notice)
        fitted_label(notice, left, y + height - footer - metrics.pad_bottom / 2 - SMALL_TEXT_SIZE / 2,
                     inner, SMALL_TEXT_SIZE, clanker_gruber.muted);
    Editor_Actions buttons = draw_editor_footer(dialog, bottom, "Save Changes", BUTTON_INACTIVE_PRIMARY,
                                                "Close", accept, false);
    DrawRectangleLinesEx(dialog, 1, clanker_gruber.border);
    if (closed || buttons.cancel || (accept && ui_key_pressed(KEY_ESCAPE))) close_project_editor();
    else if (buttons.remove) {
        project_editor.confirm_close = true;
        notice = NULL;
    }
}

static void namespace_header_click(uint32_t ns, Agent_Namespace_View folder, bool dot, bool add) {
    if (dot) {
        project_editor.id = ns;
        project_editor.confirm_close = false;
        project_editor.path = (Editor){0};
        notice = NULL;
    } else if (add) {
        if (folder.available) open_editor(ns, NULL);
    } else if (queue_action(AGENT_TOGGLE_FOLDER, 0)) queued.namespace_id = ns;
}

typedef enum { DRAG_NONE, DRAG_PENDING, DRAG_ACTIVE } Sidebar_Drag_Phase;

/* A press on a project or agent row waits for release (click) or SIDEBAR_DRAG_THRESHOLD of travel (drag). */
typedef struct {
    Sidebar_Drag_Phase phase;
    uint32_t ns, agent, parent; // Zero agent drags the project ns.
    Vector2 start;
    double scrolled_at;
    // Drop target of the last drawn frame, for tests.
    bool valid, noop;
    uint32_t before;
    int line_y;
} Sidebar_Drag;

static Sidebar_Drag sidebar_drag;
static bool sidebar_drag_took_escape; // Esc of this frame cancelled a drag.

typedef enum { SLOT_FOLDER, SLOT_AGENT } Sidebar_Slot_Kind;

typedef struct {
    Sidebar_Slot_Kind kind;
    int y, depth;
    uint32_t ns, agent, parent;
} Sidebar_Slot;

static Sidebar_Slot sidebar_slots[SIDEBAR_SLOT_LIMIT];
static int sidebar_slot_count;

static void sidebar_slot(Sidebar_Slot slot) {
    if (sidebar_slot_count < SIDEBAR_SLOT_LIMIT) sidebar_slots[sidebar_slot_count++] = slot;
}

static bool escape_for_chat(void) {
    return !sidebar_drag_took_escape && sidebar_drag.phase != DRAG_ACTIVE && ui_key_pressed(KEY_ESCAPE);
}

static void sidebar_row_click(uint32_t ns, uint32_t agent) {
    if (!agent) {
        namespace_header_click(ns, agent_namespaces_view(manager, ns), false, false);
    } else if (!(ns == view.namespace_id && agent == view.id)) {
        if (queue_action(AGENT_GET, agent)) queued.namespace_id = ns;
    }
}

// The row action runs on release. A tap that is already released when it is delivered acts at once.
static void sidebar_row_press(uint32_t ns, uint32_t agent, uint32_t parent) {
    sidebar_drag = (Sidebar_Drag){.phase = DRAG_PENDING, .ns = ns, .agent = agent, .parent = parent,
                                  .start = ui_mouse_position()};
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !action_pending()) {
        sidebar_drag.phase = DRAG_NONE;
        sidebar_row_click(ns, agent);
    }
}

static void sidebar_drag_begin_frame(bool enabled) {
    if (chat_input_suppressed() || sidebar_drag.phase != DRAG_PENDING) return;
    if (!enabled) { sidebar_drag.phase = DRAG_NONE; return; }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (action_pending()) return;
        sidebar_drag.phase = DRAG_NONE;
        sidebar_row_click(sidebar_drag.ns, sidebar_drag.agent);
    } else if (hypotf(GetMousePosition().x - sidebar_drag.start.x, GetMousePosition().y - sidebar_drag.start.y) >=
               SIDEBAR_DRAG_THRESHOLD) {
        sidebar_drag.phase = DRAG_ACTIVE;
        sidebar_drag.scrolled_at = GetTime();
    }
}

// Find where the dragged row would land among the visible rows of its sibling group.
static void sidebar_drop_target(float y, int list_top, int list_bottom, int stride, bool more_below) {
    Sidebar_Drag *drag = &sidebar_drag;
    drag->valid = drag->noop = false;
    drag->before = 0;
    uint32_t dragged = drag->agent ? drag->agent : drag->ns, ids[SIDEBAR_SLOT_LIMIT];
    int group_top = 0, group_bottom = 0, source = -1, members = 0, target = -1, member_depth = 0;
    bool in_group = false;
    for (int i = 0; i < sidebar_slot_count; ++i) {
        const Sidebar_Slot *slot = &sidebar_slots[i];
        bool member = drag->agent ? slot->kind == SLOT_AGENT && slot->ns == drag->ns && slot->parent == drag->parent :
                                    slot->kind == SLOT_FOLDER;
        if (member) {
            uint32_t id = drag->agent ? slot->agent : slot->ns;
            if (id == dragged) source = members;
            if (target < 0 && y < slot->y + SIDEBAR_ROW_HEIGHT / 2) {
                target = members;
                drag->line_y = slot->y - (SIDEBAR_ROW_GAP + SIDEBAR_DRAG_LINE) / 2;
            }
            if (!members) group_top = slot->y;
            ids[members++] = id;
            in_group = true;
            member_depth = slot->depth;
        } else if (drag->agent) {
            // Subagents belong to the block of the sibling above them.
            in_group = in_group && slot->kind == SLOT_AGENT && slot->ns == drag->ns && slot->depth > member_depth;
        }
        if (in_group) group_bottom = slot->y + SIDEBAR_ROW_HEIGHT;
    }
    if (!members) return;
    if (drag->agent ? y < group_top - stride / 2 || y > group_bottom + stride / 2 : y < list_top || y > list_bottom)
        return;
    if (target < 0) {
        // Rows below the view may hold more of the group. Auto-scroll shows them first.
        if (more_below) return;
        target = members;
        drag->line_y = group_bottom + (SIDEBAR_ROW_GAP - SIDEBAR_DRAG_LINE) / 2;
    }
    drag->valid = true;
    drag->before = target < members ? ids[target] : 0;
    drag->noop = source >= 0 && (target == source || target == source + 1);
}

static void sidebar_drag_end_frame(bool enabled, Rectangle panel, int left, int width, int list_top, int list_bottom,
                                   int stride, int total, int rows) {
    Sidebar_Drag *drag = &sidebar_drag;
    if (drag->phase != DRAG_ACTIVE) return;
    if (!enabled) { drag->phase = DRAG_NONE; return; }
    Vector2 mouse = GetMousePosition();
    bool inside = CheckCollisionPointRec(mouse, panel);
    if (inside) sidebar_drop_target(mouse.y, list_top, list_bottom, stride, sidebar_top + rows < total);
    else drag->valid = false;
    // Dim the dragged row and the workers that move with it.
    int source_depth = -1;
    for (int i = 0; i < sidebar_slot_count; ++i) {
        const Sidebar_Slot *slot = &sidebar_slots[i];
        bool source = drag->agent ? slot->kind == SLOT_AGENT && slot->agent == drag->agent && slot->ns == drag->ns :
                                    slot->kind == SLOT_FOLDER && slot->ns == drag->ns;
        if (source) source_depth = slot->depth;
        else if (source_depth >= 0 && !(drag->agent && slot->kind == SLOT_AGENT && slot->ns == drag->ns &&
                                        slot->depth > source_depth)) source_depth = -1;
        if (source_depth >= 0) DrawRectangle(left, slot->y, width, SIDEBAR_ROW_HEIGHT, Fade(clanker_gruber.panel, 0.6f));
    }
    if (drag->valid && !drag->noop)
        DrawRectangle(left, drag->line_y, width, SIDEBAR_DRAG_LINE, clanker_gruber.accent);
    if (chat_input_suppressed()) return;
    if (ui_key_pressed(KEY_ESCAPE)) {
        drag->phase = DRAG_NONE;
        sidebar_drag_took_escape = true;
        return;
    }
    double now = GetTime();
    if (inside && now - drag->scrolled_at >= SIDEBAR_DRAG_SCROLL_SECONDS) {
        int edge = stride / 2;
        if (mouse.y < list_top + edge && sidebar_top > 0) { --sidebar_top; drag->scrolled_at = now; }
        else if (mouse.y > list_bottom - edge && sidebar_top < total - rows) { ++sidebar_top; drag->scrolled_at = now; }
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
    drag->phase = DRAG_NONE;
    if (!drag->valid || drag->noop) return;
    if (drag->agent && queue_action(AGENT_MOVE_AGENT, drag->agent)) {
        queued.namespace_id = drag->ns;
        queued.before = drag->before;
    } else if (!drag->agent && queue_action(AGENT_MOVE_FOLDER, 0)) {
        queued.namespace_id = drag->ns;
        queued.before = drag->before;
    }
}

static Agent_Tooltip draw_namespace_header(int left, int y, int width, uint32_t id, Agent_Namespace_View folder,
                                           bool enabled, bool interactive) {
    Rectangle row = {left, y, width, SIDEBAR_ROW_HEIGHT};
    int cy = y + SIDEBAR_ROW_HEIGHT / 2;
    Rectangle dots = sidebar_dots(left + width, cy);
    Rectangle plus = {dots.x - 34, dots.y, 30, dots.height};
    bool hover = control_hover(row, interactive), add_hover = hover && CheckCollisionPointRec(ui_mouse_position(), plus);
    bool dot_hover = hover && CheckCollisionPointRec(ui_mouse_position(), dots);
    if (hover) DrawRectangleRec(row, clanker_gruber.hover);
    if (add_hover && folder.available) DrawRectangleRec(plus, clanker_gruber.surface);
    Color color = id == view.namespace_id ? clanker_gruber.accent :
                  folder.available ? clanker_gruber.text : clanker_gruber.disabled;
    int arrow_x = left + 9, folder_x = left + 21;
    if (folder.expanded) {
        DrawLine(arrow_x - 3, cy - 2, arrow_x, cy + 2, color);
        DrawLine(arrow_x, cy + 2, arrow_x + 3, cy - 2, color);
    } else {
        DrawLine(arrow_x - 2, cy - 4, arrow_x + 2, cy, color);
        DrawLine(arrow_x + 2, cy, arrow_x - 2, cy + 4, color);
    }
    draw_folder_outline(folder_x, cy, color);
    fitted_label(folder_name(folder.path), left + 42, cy, (int)plus.x - left - 46,
                 GetScreenWidth() <= NARROW_WIDTH ? SMALL_TEXT_SIZE : LABEL_SIZE, color);
    label("+", (int)plus.x + ((int)plus.width - text_width("+", LABEL_SIZE)) / 2, cy, LABEL_SIZE,
          !folder.available ? clanker_gruber.disabled : add_hover ? clanker_gruber.accent : clanker_gruber.muted);
    draw_sidebar_dots(dots, dot_hover || project_editor.id == id);
    sidebar_slot((Sidebar_Slot){.kind = SLOT_FOLDER, .y = y, .ns = id});
    if (enabled && click(hover)) {
        if (dot_hover || add_hover) namespace_header_click(id, folder, dot_hover, add_hover);
        else sidebar_row_press(id, 0, 0);
    }
    return hover && !dot_hover ? (Agent_Tooltip){.text = add_hover && folder.available ? "New Agent" : folder.path, .y = y} :
                   (Agent_Tooltip){0};
}

typedef struct {
    const Agent_Summary *agent;
    int depth;
    bool branch;
} Sidebar_Agent_Row;

typedef struct {
    Sidebar_Agent_Row rows[AGENT_LIMIT];
    int count, max_depth;
} Sidebar_Agent_Tree;

static void sidebar_tree_walk(Sidebar_Agent_Tree *tree, const Agent_Summary *const *agents,
                              size_t count, uint32_t parent_id, int depth, bool visible) {
    for (size_t i = 0; i < count; ++i) {
        const Agent_Summary *agent = agents[i];
        if (agent->parent_id != parent_id) continue;
        bool branch = false;
        for (size_t j = 0; j < count; ++j) branch |= agents[j]->parent_id == agent->id;
        if (depth > tree->max_depth) tree->max_depth = depth;
        if (visible) tree->rows[tree->count++] = (Sidebar_Agent_Row){agent, depth, branch};
        if (branch) sidebar_tree_walk(tree, agents, count, agent->id, depth + 1, visible && !agent->collapsed);
    }
}

static Sidebar_Agent_Tree sidebar_agent_tree(uint32_t ns, Agent_Namespace_View folder) {
    Sidebar_Agent_Tree tree = {0};
    const Agent_Summary *agents[AGENT_LIMIT];
    for (size_t i = 0; i < folder.count; ++i) agents[i] = agent_namespaces_agent(manager, ns, i);
    sidebar_tree_walk(&tree, agents, folder.count, 0, 0, folder.expanded);
    return tree;
}

static Agent_Tooltip draw_sidebar_agent(Sidebar_Agent_Row entry, uint32_t ns, int left, int y, int width,
                                        int step, bool narrow, bool enabled, bool interactive) {
    const Agent_Summary *agent = entry.agent;
    int root = left + SIDEBAR_FOLDER_INDENT, indent = root + entry.depth * step;
    int cy = y + SIDEBAR_ROW_HEIGHT / 2, gap = narrow ? 4 : 9;
    Rectangle row = {indent, y, left + width - indent, SIDEBAR_ROW_HEIGHT};
    Rectangle chevron = {indent, y, SIDEBAR_CHEVRON_WIDTH, SIDEBAR_ROW_HEIGHT};
    Rectangle dots = sidebar_dots(left + width, cy);
    Vector2 mouse = ui_mouse_position();
    bool hover = interactive && CheckCollisionPointRec(mouse, row);
    bool dot_hover = hover && CheckCollisionPointRec(mouse, dots);
    bool arrow_hover = hover && entry.branch && CheckCollisionPointRec(mouse, chevron);
    bool selected = ns == view.namespace_id && agent->id == view.id;
    over_control |= enabled && hover;
    if (selected || hover) DrawRectangleRec(row, selected ? clanker_gruber.selected : clanker_gruber.hover);
    Color guide = ColorLerp(clanker_gruber.panel, clanker_gruber.border, 0.45f);
    for (int level = 0; level < entry.depth; ++level) {
        int x = root + level * step + step / 2;
        DrawLine(x, y - SIDEBAR_ROW_GAP / 2, x, y + SIDEBAR_ROW_HEIGHT + (SIDEBAR_ROW_GAP + 1) / 2, guide);
    }
    if (entry.branch) {
        if (arrow_hover) DrawRectangleRec(chevron, clanker_gruber.surface);
        draw_tool_chevron(indent + SIDEBAR_CHEVRON_WIDTH / 2, cy, !agent->collapsed);
    }
    int status_x = indent + SIDEBAR_CHEVRON_WIDTH + SIDEBAR_CHEVRON_GAP;
    DrawCircle(status_x, cy, 3.5f, agent_activity(agent).color);
    const char *model = model_info(agent).model;
    int name_x = status_x + 4 + gap, model_size = SMALL_TEXT_SIZE;
    int available = (int)dots.x - gap - name_x;
    int model_width = clamp(text_width(model, model_size), 0, available > gap ? (available - gap) / 2 : 0);
    int model_x = (int)dots.x - gap - model_width;
    fitted_label(agent->name, name_x, cy, model_x - gap - name_x, narrow ? SMALL_TEXT_SIZE : LABEL_SIZE,
                 selected ? clanker_gruber.accent : clanker_gruber.text);
    fitted_label(model, model_x, cy, model_width, model_size, clanker_gruber.muted);
    draw_sidebar_dots(dots, dot_hover);
    sidebar_slot((Sidebar_Slot){.kind = SLOT_AGENT, .y = y, .depth = entry.depth, .ns = ns, .agent = agent->id,
                                .parent = agent->parent_id});
    if (enabled && click(hover)) {
        if (dot_hover) open_editor(ns, agent);
        else if (arrow_hover) {
            if (queue_action(AGENT_TOGGLE_TREE, agent->id)) queued.namespace_id = ns;
        } else sidebar_row_press(ns, agent->id, agent->parent_id);
    }
    return hover && !dot_hover && !arrow_hover ? (Agent_Tooltip){.agent = agent, .y = y} : (Agent_Tooltip){0};
}

static bool queue_todo(uint32_t ns, Todo_Change change, bool dialog) {
    if (todo_action.ns) return false;
    todo_action.ns = ns;
    todo_action.change = change;
    todo_action.from_dialog = dialog;
    return true;
}

static void open_todo_editor(uint32_t ns, uint32_t id, uint32_t parent) {
    const Todo_Tree *tree = agent_namespaces_todos(manager, ns);
    const Todo *task = todo_find(tree, id);
    if ((id && !task) || (parent && !todo_find(tree, parent))) return;
    memset(&todo_editor, 0, sizeof todo_editor);
    todo_editor.ns = ns;
    todo_editor.id = id;
    todo_editor.parent = parent;
    todo_editor.mode = TODO_DIALOG_FORM;
    if (task) {
        todo_editor.original = *task;
        memcpy(todo_editor.title, task->title, sizeof todo_editor.title);
        memcpy(todo_editor.description, task->description, sizeof todo_editor.description);
        todo_editor.assigned = task->assigned_to;
        todo_editor.status = task->status;
    }
    size_t end = strlen(todo_editor.title);
    todo_editor.title_edit = (Editor){.focused = true, .caret = end, .anchor = end, .blink_start = GetTime()};
}

static int todo_sidebar_count(const Todo_Tree *tree) {
    if (!tree) return 0;
    int count = 1;
    if (!tree->collapsed) for (const Todo *t = todo_next(tree, NULL, false); t; t = todo_next(tree, t, t->collapsed)) ++count;
    return count;
}

static const Agent_Summary *project_agent(uint32_t ns, uint32_t id) {
    Agent_Namespace_View folder = agent_namespaces_view(manager, ns);
    for (size_t i = 0; id && i < folder.count; ++i) {
        const Agent_Summary *agent = agent_namespaces_agent(manager, ns, i);
        if (agent && agent->id == id) return agent;
    }
    return NULL;
}

static void draw_todo_status(Todo_Status status, int x, int cy) {
    Color color = status == TODO_COMPLETED ? green_color : status == TODO_BLOCKED ? error_color : clanker_gruber.muted;
    if (status == TODO_IN_PROGRESS) { draw_tool_state(AGENT_TOOL_RUNNING, x, cy); return; }
    if (status == TODO_BLOCKED) {
        DrawTriangleLines((Vector2){x, cy - 6}, (Vector2){x - 6, cy + 5}, (Vector2){x + 6, cy + 5}, color);
        DrawLine(x, cy - 2, x, cy + 1, color);
        DrawPixel(x, cy + 3, color);
        return;
    }
    DrawRectangleLines(x - 5, cy - 5, 11, 11, color);
    if (status == TODO_COMPLETED) {
        DrawLine(x - 3, cy, x - 1, cy + 2, color);
        DrawLine(x - 1, cy + 2, x + 3, cy - 3, color);
    } else if (status == TODO_CANCELLED) DrawLine(x - 3, cy + 3, x + 3, cy - 3, color);
}

static Rectangle todo_add_button(Rectangle dots) {
    return (Rectangle){dots.x - dots.width - 4, dots.y, dots.width, dots.height};
}

static void draw_todo_plus(Rectangle plus, bool hover) {
    if (hover) DrawRectangleRec(plus, clanker_gruber.surface);
    label("+", (int)(plus.x + (plus.width - text_width("+", LABEL_SIZE)) / 2),
          (int)(plus.y + plus.height / 2), LABEL_SIZE, hover ? clanker_gruber.accent : clanker_gruber.muted);
}

static void draw_todo_header(const Todo_Tree *tree, uint32_t ns, int left, int width, int y, bool enabled) {
    int indent = SIDEBAR_FOLDER_INDENT, cy = y + SIDEBAR_ROW_HEIGHT / 2;
    Rectangle row = {left + indent, y, width - indent, SIDEBAR_ROW_HEIGHT};
    Rectangle plus = todo_add_button(sidebar_dots(left + width, cy));
    bool hover = control_hover(row, enabled), add = control_hover(plus, enabled);
    if (hover) DrawRectangleRec(row, clanker_gruber.hover);
    draw_tool_chevron(left + indent + 10, cy, !tree->collapsed);
    draw_tool_icon(TOOL_TODO, left + indent + 29, cy);
    const char *count = TextFormat("%u/%u", tree->completed, tree->leaves);
    int count_x = (int)plus.x - text_width(count, SMALL_TEXT_SIZE) - 6;
    fitted_label("To-dos", left + indent + 42, cy, count_x - left - indent - 48, SMALL_TEXT_SIZE, clanker_gruber.text);
    label(count, count_x, cy, SMALL_TEXT_SIZE, clanker_gruber.muted);
    draw_todo_plus(plus, add);
    int bar_width = width - indent - 7;
    DrawRectangle(left + indent + 3, y + SIDEBAR_ROW_HEIGHT - 2, bar_width, 2, tool_rule);
    if (tree->leaves) DrawRectangle(left + indent + 3, y + SIDEBAR_ROW_HEIGHT - 2,
                                   bar_width * (int)tree->completed / (int)tree->leaves, 2, green_color);
    if (click(add)) open_todo_editor(ns, 0, 0);
    else if (click(hover)) queue_todo(ns, (Todo_Change){.op = TODO_TOGGLE_SECTION}, false);
}

static Agent_Tooltip draw_todo_row(const Todo *task, uint32_t ns, int left, int width, int y, int step, bool enabled) {
    int cy = y + SIDEBAR_ROW_HEIGHT / 2, size = SMALL_TEXT_SIZE;
    Rectangle dots = sidebar_dots(left + width, cy), plus = todo_add_button(dots);
    const char *progress = task->child ? TextFormat("%u/%u", task->completed, task->leaves) : NULL;
    const char *id = TextFormat("#%" PRIu32, task->id);
    int progress_x = (int)plus.x - 6 - (progress ? text_width(progress, size) : 0);
    int right = progress_x - (progress ? 6 : 0), id_width = text_width(id, size);
    int inset_limit = right - left - SIDEBAR_FOLDER_INDENT - SIDEBAR_CHEVRON_WIDTH - 26 - id_width;
    int inset = SIDEBAR_FOLDER_INDENT + clamp((int)task->depth * step, 0,
        clamp(inset_limit, 0, clamp(width - SIDEBAR_TREE_MIN_CONTENT, 0, width) / 2));
    Rectangle row = {left + inset, y, width - inset, SIDEBAR_ROW_HEIGHT};
    Rectangle arrow = {row.x, y, SIDEBAR_CHEVRON_WIDTH, SIDEBAR_ROW_HEIGHT};
    bool hover = control_hover(row, enabled), arrow_hover = task->child && control_hover(arrow, enabled);
    bool dots_hover = control_hover(dots, enabled), add_hover = control_hover(plus, enabled);
    if (hover) DrawRectangleRec(row, clanker_gruber.hover);
    for (int guide = SIDEBAR_FOLDER_INDENT + 4; guide < inset; guide += step)
        DrawLine(left + guide, y - SIDEBAR_ROW_GAP / 2, left + guide, y + SIDEBAR_ROW_HEIGHT + SIDEBAR_ROW_GAP / 2, tool_rule);
    if (task->child) draw_tool_chevron((int)arrow.x + 10, cy, !task->collapsed);
    int icon_x = (int)arrow.x + SIDEBAR_CHEVRON_WIDTH + 7, id_x = icon_x + 13;
    draw_todo_status(task->status, icon_x, cy);
    if (progress) label(progress, progress_x, cy, size, clanker_gruber.muted);
    fitted_label(id, id_x, cy, right - id_x, size, clanker_gruber.muted);
    int title_x = id_x + id_width + 6;
    const Agent_Summary *assigned = project_agent(ns, task->assigned_to);
    if (assigned) {
        int name_w = clamp((right - title_x) / 3, 0, text_width(assigned->name, size));
        if (name_w >= 2 * editing.cell_width) {
            fitted_label(assigned->name, right - name_w, cy, name_w, size, clanker_gruber.muted);
            right -= name_w + 6;
        }
    }
    int title_w = right - title_x;
    bool completed = task->status == TODO_COMPLETED;
    Color color = completed ? clanker_gruber.muted : clanker_gruber.text;
    fitted_label(task->title, title_x, cy, title_w, size, color);
    if (completed && title_w > 0) DrawLine(title_x, cy, title_x + clamp(text_width(task->title, size), 0, title_w), cy, color);
    draw_todo_plus(plus, add_hover);
    draw_sidebar_dots(dots, dots_hover);
    if (click(add_hover)) open_todo_editor(ns, 0, task->id);
    else if (click(dots_hover)) open_todo_editor(ns, task->id, 0);
    else if (click(arrow_hover)) queue_todo(ns, (Todo_Change){.op = TODO_TOGGLE_TASK, .id = task->id}, false);
    return hover && !dots_hover && !add_hover && !arrow_hover ?
        (Agent_Tooltip){.task = task, .assignee = assigned, .y = y} : (Agent_Tooltip){0};
}

/* The pinned row between the Projects title and the scrolling list. It is not a sidebar slot, so it cannot be dragged or be a drop target. */
static Agent_Tooltip draw_overseer_row(int left, int right, int y, bool enabled, bool interactive) {
    int cy = y + SIDEBAR_ROW_HEIGHT / 2;
    bool narrow = GetScreenWidth() <= NARROW_WIDTH, available = agent_namespaces_view(manager, AGENT_OVERSEER_NAMESPACE).available;
    const Agent_Summary *agent = agent_namespaces_agent(manager, AGENT_OVERSEER_NAMESPACE, 0);
    bool selected = agent && view.namespace_id == AGENT_OVERSEER_NAMESPACE;
    Rectangle row = {left, y, right - left, SIDEBAR_ROW_HEIGHT}, dots = sidebar_dots(right, cy);
    bool hover = control_hover(row, interactive);
    bool dot_hover = available && hover && CheckCollisionPointRec(ui_mouse_position(), dots);
    if (selected || (hover && available)) DrawRectangleRec(row, selected ? clanker_gruber.selected : clanker_gruber.hover);
    int gap = narrow ? 4 : 9, status_x = left + 9, name_x = status_x + 4 + gap;
    DrawCircle(status_x, cy, 3.5f, agent ? agent_activity(agent).color : available ? RED : clanker_gruber.disabled);
    const char *detail = agent ? model_info(agent).model : available ? "" : "Unavailable";
    int end = available ? (int)dots.x - gap : right - gap, name_width = text_width(AGENT_OVERSEER_NAME, LABEL_SIZE);
    int detail_width = clamp(text_width(detail, SMALL_TEXT_SIZE), 0, clamp(end - name_x - name_width - gap, 0, INT_MAX));
    fitted_label(AGENT_OVERSEER_NAME, name_x, cy, end - name_x, LABEL_SIZE,
                 selected ? clanker_gruber.accent : available ? clanker_gruber.text : clanker_gruber.disabled);
    fitted_label(detail, end - detail_width, cy, detail_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
    if (available) draw_sidebar_dots(dots, dot_hover);
    if (enabled && available && click(hover)) {
        if (!agent || dot_hover) open_editor(AGENT_OVERSEER_NAMESPACE, agent);
        else if (!selected && queue_action(AGENT_GET, agent->id)) queued.namespace_id = AGENT_OVERSEER_NAMESPACE;
    }
    if (!hover || dot_hover) return (Agent_Tooltip){0};
    if (agent) return (Agent_Tooltip){.agent = agent, .y = y};
    return (Agent_Tooltip){.text = available ? "Set up the agent that works across all projects." :
                                   "Another Clanker instance may be using it. See the terminal.", .y = y};
}

static Agent_Tooltip draw_sidebar(int bottom, bool interactive) {
    Agent_Tooltip tip = {0};
    if (!sidebar_open) { sidebar_drag.phase = DRAG_NONE; return tip; }
    int x = GetScreenWidth() - sidebar_width, left = x + SIDEBAR_PADDING;
    int stride = SIDEBAR_ROW_HEIGHT + SIDEBAR_ROW_GAP;
    int overseer_y = SIDEBAR_PADDING + MENU_HEIGHT + 18;
    int list_y = overseer_y + stride, width = sidebar_width - 2 * SIDEBAR_PADDING;
    size_t namespaces = agent_namespaces_count(manager);
    int total = 0, max_depth = 0;
    for (size_t index = 0; index < namespaces; ++index) {
        uint32_t id = agent_namespaces_at(manager, index);
        Agent_Namespace_View folder = agent_namespaces_view(manager, id);
        if (folder.closed) continue;
        Sidebar_Agent_Tree tree = sidebar_agent_tree(id, folder);
        total += 1 + tree.count;
        if (folder.expanded) total += todo_sidebar_count(agent_namespaces_todos(manager, id));
        if (tree.max_depth > max_depth) max_depth = tree.max_depth;
    }
    int reserved = SIDEBAR_PADDING + 2 * (SETTINGS_GAP + SETTINGS_BUTTON_HEIGHT);
    int rows = clamp((bottom - reserved - list_y) / stride, 0, total);
    Rectangle panel = {x, 0, sidebar_width, bottom};
    DrawRectangleRec(panel, clanker_gruber.panel);
    label("Projects", left, SIDEBAR_PADDING + MENU_HEIGHT / 2, SIDEBAR_TITLE_SIZE, clanker_gruber.text);
    bool enabled = manager && interactive && !action_pending() && !voice_active(&voice);
    sidebar_drag_begin_frame(manager && interactive && !voice_active(&voice));
    sidebar_slot_count = 0;
    if (manager) tip = draw_overseer_row(left, left + width, overseer_y, enabled, interactive);
    int add_y = list_y + rows * stride + SETTINGS_GAP;
    if (action_button((Rectangle){left, add_y, width, SETTINGS_BUTTON_HEIGHT},
                      "+ Add Project", enabled, BUTTON_NORMAL)) open_folder_picker(aids_string_slice_from_cstr(GetWorkingDirectory()));
    if (action_button((Rectangle){left, add_y + SETTINGS_BUTTON_HEIGHT + SETTINGS_GAP, width, SETTINGS_BUTTON_HEIGHT},
                      "Settings", interactive, BUTTON_NORMAL)) open_settings();
    if (!rows) { sidebar_drag.phase = DRAG_NONE; return tip; }
    Vector2 mouse = ui_mouse_position();
    float wheel = interactive && CheckCollisionPointRec(mouse, panel) ? ui_mouse_wheel() : 0;
    if (wheel) sidebar_top += wheel > 0 ? -1 : 1;
    sidebar_top = clamp(sidebar_top, 0, total - rows);
    if (rows < total) {
        int track = rows * stride - SIDEBAR_ROW_GAP;
        float thumb = (float)track * rows / total;
        float offset = (track - thumb) * sidebar_top / (total - rows);
        DrawRectangleRec((Rectangle){x + sidebar_width - SIDEBAR_PADDING / 2, list_y + offset, 2, thumb},
                         clanker_gruber.muted);
    }
    bool narrow = GetScreenWidth() <= NARROW_WIDTH;
    int step = narrow ? SIDEBAR_TREE_STEP_NARROW : SIDEBAR_TREE_STEP;
    if (max_depth) step = clamp((width - SIDEBAR_FOLDER_INDENT - SIDEBAR_TREE_MIN_CONTENT) / max_depth, 1, step);
    int first = sidebar_top, end = first + rows, item = 0;
    for (size_t index = 0; index < namespaces && item < end; ++index) {
        uint32_t ns = agent_namespaces_at(manager, index);
        Agent_Namespace_View folder = agent_namespaces_view(manager, ns);
        if (folder.closed) continue;
        if (item >= first) {
            Agent_Tooltip header = draw_namespace_header(left, list_y + (item - first) * stride, width, ns, folder,
                                                          enabled, interactive);
            if (header.text) tip = header;
        }
        ++item;
        if (!folder.expanded) continue;
        Sidebar_Agent_Tree tree = sidebar_agent_tree(ns, folder);
        for (int i = 0; i < tree.count && item < end; ++i, ++item) {
            if (item < first) continue;
            Agent_Tooltip agent_tip = draw_sidebar_agent(tree.rows[i], ns, left, list_y + (item - first) * stride,
                                                        width, step, narrow, enabled, interactive);
            if (agent_tip.agent) tip = agent_tip;
        }
        const Todo_Tree *todos = agent_namespaces_todos(manager, ns);
        if (!todos || item >= end) continue;
        if (item >= first) draw_todo_header(todos, ns, left, width, list_y + (item - first) * stride, enabled);
        ++item;
        if (todos->collapsed) continue;
        int todo_step = narrow ? SIDEBAR_TREE_STEP_NARROW : SIDEBAR_TREE_STEP;
        for (const Todo *t = todo_next(todos, NULL, false); t && item < end; t = todo_next(todos, t, t->collapsed), ++item) {
            if (item < first) continue;
            Agent_Tooltip task_tip = draw_todo_row(t, ns, left, width, list_y + (item - first) * stride, todo_step, enabled);
            if (task_tip.task) tip = task_tip;
        }
    }
    sidebar_drag_end_frame(manager && interactive && !voice_active(&voice), panel, left, width, list_y,
                           list_y + rows * stride - SIDEBAR_ROW_GAP, stride, total, rows);
    return tip;
}

// Bounds of the last text tooltip, for tests.
static Rectangle text_tooltip;

static void draw_agent_tooltip(Agent_Tooltip tip, int bottom) {
    const Agent_Summary *agent = tip.agent;
    if (!agent) {
        char task_text[TODO_TITLE_MAX + AGENT_NAME_CAP + 40];
        if (tip.task) {
            snprintf(task_text, sizeof task_text, "#%" PRIu32 " %s\nAssigned: %s", tip.task->id, tip.task->title,
                     tip.assignee ? tip.assignee->name : "Unassigned");
            tip.text = task_text;
        }
        int size = SMALL_TEXT_SIZE, padding = 8, step = size + 4;
        bool sidebar = !tip.right;
        int left = sidebar ? 0 : tip.left, right = sidebar ? GetScreenWidth() - sidebar_width : tip.right;
        int cell = editing.cell_width;
        int width = clamp(text_width(tip.text, size) + 2 * padding, 1, clamp(right - left, 1, INT_MAX));
        int columns = clamp((width - 2 * padding) / cell, 1, INT_MAX);
        size_t length = strlen(tip.text), pos = 0;
        int lines = 0;
        while (pos < length) {
            pos = bubble_row(tip.text, pos, length, columns);
            if (pos < length && tip.text[pos] == '\n') ++pos;
            ++lines;
        }
        int height = 2 * padding + lines * step;
        int x = sidebar ? right - width : clamp(tip.anchor, left, right - width);
        int y = clamp(sidebar ? tip.y : tip.y - TOOLTIP_GAP - height, 0, clamp(bottom - height, 0, bottom));
        text_tooltip = (Rectangle){x, y, width, height};
        DrawRectangle(x, y, width, height, clanker_gruber.surface);
        DrawRectangleLinesEx((Rectangle){x, y, width, height}, 1, clanker_gruber.border);
        for (pos = 0, y += padding; pos < length; y += step) {
            size_t end = bubble_row(tip.text, pos, length, columns);
            label(TextFormat("%.*s", (int)(end - pos), tip.text + pos), x + padding, y + size / 2, size, clanker_gruber.text);
            pos = end;
            if (pos < length && tip.text[pos] == '\n') ++pos;
        }
        return;
    }
    Model_Info info = model_info(agent);
    Activity activity = agent_activity(agent);
    int screen = GetScreenWidth();
    int right = screen - sidebar_width;
    int width = screen <= NARROW_WIDTH ? NARROW_TOOLTIP_WIDTH :
                screen <= COMPACT_WIDTH ? COMPACT_TOOLTIP_WIDTH : TOOLTIP_WIDTH;
    width = clamp(width, 1, right);
    int size = SMALL_TEXT_SIZE;
    int padding = 15, header = 44, step = size + 12;
    int height = header + 2 * padding + 4 * step - 10;
    int x = right - width, y = clamp(tip.y, 0, clamp(bottom - height, 0, bottom));
    Rectangle box = {x, y, width, height};
    DrawRectangle(x - 4, y + 5, width + 8, height + 5, (Color){0, 0, 0, 51});
    DrawRectangleRec(box, clanker_gruber.surface);
    DrawRectangleLinesEx(box, 1, clanker_gruber.border);
    DrawLine(x, y + header, x + width, y + header, clanker_gruber.border);
    int state_x = x + width - padding - text_width(activity.label, LABEL_SIZE);
    fitted_label(agent->name, x + padding, y + header / 2, state_x - x - padding - 22,
                 LABEL_SIZE, clanker_gruber.accent);
    DrawCircle(state_x - 10, y + header / 2, 3.5f, activity.color);
    label(activity.label, state_x, y + header / 2, LABEL_SIZE, activity.color);
    const char *keys[] = {"Harness", "Provider", "Model", "Thinking"};
    const char *values[] = {agent->provider, TextFormat("%.*s", (int)info.provider.len, info.provider.str),
                            info.model, agent->thinking};
    int col = screen <= COMPACT_WIDTH ? 75 : 100;
    for (size_t i = 0; i < COUNT_OF(keys); ++i) {
        int cy = y + header + padding + size / 2 + (int)i * step;
        label(keys[i], x + padding, cy, size, clanker_gruber.muted);
        fitted_label(values[i], x + padding + col, cy, width - 2 * padding - col, size, clanker_gruber.text);
    }
}

static void draw_burger(Rectangle toggle, bool interactive) {
    bool hover = control_hover(toggle, interactive);
    if (hover || !sidebar_open) DrawRectangleRec(toggle, hover ? clanker_gruber.hover : clanker_gruber.panel);
    for (int line = -1; line <= 1; ++line) {
        DrawRectangle((int)toggle.x + 4, (int)toggle.y + 13 + line * 8, 23, 2,
                      sidebar_open ? clanker_gruber.accent : clanker_gruber.text);
    }
}

static void format_tokens(char *out, size_t cap, uint64_t tokens) {
    if (tokens < 1000) {
        snprintf(out, cap, "%" PRIu64, tokens);
        return;
    }
    bool millions = tokens >= 1000000;
    snprintf(out, cap, "%.*f", millions ? 2 : 1, (double)tokens / (millions ? 1000000 : 1000));
    size_t end = strlen(out);
    while (end && out[end - 1] == '0') --end;
    if (end && out[end - 1] == '.') --end;
    if (end + 1 < cap) {
        out[end++] = millions ? 'M' : 'K';
        out[end] = '\0';
    }
}

static double format_context(char *out, size_t size, const Agent_Summary *agent) {
    uint64_t limit = agent->compact_threshold ? agent->compact_threshold : agent->context_capacity;
    if (!limit) {
        snprintf(out, size, "n/a");
        return 0;
    }
    char total[24];
    format_tokens(total, sizeof total, limit);
    if (!agent->context_capacity || agent->context_used == AGENT_CONTEXT_UNKNOWN) {
        snprintf(out, size, "n/a / %s", total);
        return 0;
    }
    double percent = 100.0 * agent->context_used / limit;
    if (percent < 100) percent = (int)(percent + 0.5);
    char used[24];
    format_tokens(used, sizeof used, agent->context_used);
    const char *estimate = strcmp(agent->provider, AGENT_PROVIDER_PI) == 0 ? "~" : "";
    snprintf(out, size, "%s%s / %s (%.0f%%)", estimate, used, total, percent);
    return percent;
}

static void draw_context(int cy, const Agent_Summary *agent) {
    char context[80];
    double percent = format_context(context, sizeof context, agent);
    float fill = percent >= 100 ? 1.0f : (float)(percent / 100);
    Color color = percent >= 90 ? error_color : percent >= 70 ? clanker_gruber.accent : clanker_gruber.muted;
    int left = chat_margin, right = left + chat_width;
    int track_x = left + text_width("Context", CONTEXT_SIZE) + 10;
    int value_x = right - text_width(context, CONTEXT_SIZE);
    int track_width = clamp(value_x - track_x - 10, 0, chat_width);
    label("Context", left, cy, CONTEXT_SIZE, clanker_gruber.muted);
    DrawRectangle(track_x, cy - 2, track_width, 4, clanker_gruber.surface);
    DrawRectangle(track_x, cy - 2, (int)(track_width * fill + 0.5f), 4, color);
    label(context, value_x, cy, CONTEXT_SIZE, color);
}

static int prompt_metadata(int bottom, const Agent_Summary *agent, bool draw) {
    if (!view.id) return bottom;
    int size = METADATA_SIZE;
    int cy = bottom - size / 2;
    Model_Info info = model_info(agent);
    Activity activity = agent_activity(agent);
    char left[AGENT_NAME_CAP + AGENT_MODEL_CAP + AGENT_THINKING_CAP + 64];
    snprintf(left, sizeof left, "%s / %s  |  %s [%s]", agent->name, activity.label, info.model, agent->thinking);
    const char *right = TextFormat("%.*s / %s", (int)info.provider.len, info.provider.str, agent->provider);
    int right_width = text_width(right, CONTEXT_SIZE);
    int content_x = chat_margin + 14;
    bool wrap = 14 + text_width(left, size) + 10 + right_width > chat_width;
    int left_cy = wrap ? cy - CONTEXT_SIZE - 4 : cy;
    if (draw) {
        fitted_label(right, chat_margin + (wrap ? 0 : chat_width - right_width), cy,
                     chat_width, CONTEXT_SIZE, clanker_gruber.muted);
        DrawCircle(chat_margin + 4, left_cy, 3.5f, activity.color);
        int end = chat_margin + chat_width - (wrap ? 0 : right_width + 10);
        BeginScissorMode(content_x, left_cy - size / 2, clamp(end - content_x, 1, chat_width), size + 2);
        label(agent->name, content_x, left_cy, size, clanker_gruber.accent);
        content_x += text_width(agent->name, size);
        const char *state = TextFormat(" / %s", activity.label);
        label(state, content_x, left_cy, size, clanker_gruber.muted);
        content_x += text_width(state, size);
        const char *sep = " \xe2\x94\x82 ";
        label(sep, content_x, left_cy, size, clanker_gruber.border);
        content_x += text_width(sep, size);
        label(info.model, content_x, left_cy, size, clanker_gruber.text);
        label(TextFormat(" [%s]", agent->thinking), content_x + text_width(info.model, size),
              left_cy, size, clanker_gruber.muted);
        EndScissorMode();
    }
    return bottom - size - (wrap ? CONTEXT_SIZE + 4 : 0);
}

static const char *dictation_status(void) {
    if (voice.recording) return "Recording voice... Ctrl+R to stop";
    if (voice_active(&voice)) return "Finishing dictation...";
    return NULL;
}

static const char *chat_status(void) {
    const char *status = dictation_status();
    if (view.question.id) return status ? status : notice; // Do not repeat the activity label.
    if (!status && selected_agent()->busy == AGENT_COMPACTING) return notice ? notice : registry_notice;
    return status ? status : status_message();
}

typedef struct {
    int code;
    const char *summary, *hint, *cause;
} Provider_Error;

static int provider_http_code(Aids_String_Slice text) {
    const size_t prefix_length = sizeof PROVIDER_ERROR_HTTP_PREFIX - 1;
    aids_string_slice_trim_left(&text);
    if (aids_string_slice_starts_with(&text, aids_string_slice_from_cstr(PROVIDER_ERROR_HTTP_PREFIX))) {
        text.str += prefix_length;
        text.len -= prefix_length;
    }
    if (text.len < 3 || text.str[0] < '4' || text.str[0] > '5' ||
        text.str[1] < '0' || text.str[1] > '9' || text.str[2] < '0' || text.str[2] > '9' ||
        (text.len > 3 && text.str[3] != ':' && text.str[3] != ' ')) return 0;
    return (text.str[0] - '0') * 100 + (text.str[1] - '0') * 10 + (text.str[2] - '0');
}

static Provider_Error describe_provider_error(const char *status) {
    if (!status) return (Provider_Error){0};
    Aids_String_Slice text = aids_string_slice_from_cstr(status);
    aids_string_slice_trim_left(&text);
    int code = provider_http_code(text);
    // The status buffer can truncate a JSON body. Read the HTTP prefix without parsing or displaying the body.
    const char *separator = strstr(status, PROVIDER_ERROR_BODY_PREFIX "{");
    const char *body = separator ? separator + sizeof PROVIDER_ERROR_BODY_PREFIX - 1 :
                       text.len && text.str[0] == '{' ? (const char *)text.str : NULL;
    if (!code && separator && separator - status >= 3 && (separator - status == 3 || separator[-4] == ' '))
        code = provider_http_code(aids_string_slice_from_cstr(separator - 3));
    if (!code && body) {
        json_object *root = json_tokener_parse(body), *field;
        if (json_object_object_get_ex(root, PROVIDER_ERROR_CODE_KEY, &field) && json_object_is_type(field, json_type_int)) {
            int value = json_object_get_int(field);
            if (value >= 400 && value < 600) code = value;
        }
        json_object_put(root);
    }
    if (!code && !body) return (Provider_Error){0};
    enum { HTTP_UNAUTHORIZED = 401, HTTP_FORBIDDEN = 403, HTTP_NOT_FOUND = 404, HTTP_TOO_MANY_REQUESTS = 429,
           HTTP_SERVER_ERROR = 500 };
    switch (code) {
    case HTTP_TOO_MANY_REQUESTS:
        return (Provider_Error){code, "Rate limited.", "Try again shortly.",
                                "The upstream provider is temporarily limiting requests."};
    case HTTP_UNAUTHORIZED:
    case HTTP_FORBIDDEN:
        return (Provider_Error){code, "Access denied.", "Check sign-in and model access.",
                                "The provider rejected the request credentials or permissions."};
    case HTTP_NOT_FOUND:
        return (Provider_Error){code, "Model or endpoint unavailable.", "Check the selected model.",
                                "The provider could not find the requested resource."};
    default:
        if (code >= HTTP_SERVER_ERROR)
            return (Provider_Error){code, "Provider error.", "Try again shortly.",
                                    "The upstream provider could not complete the request."};
        return (Provider_Error){.code = code, .summary = "Provider request failed.",
                                .cause = "The provider rejected the request."};
    }
}

static Provider_Error cached_provider_error(const char *status) {
    static char previous[AGENT_STATUS_CAP];
    static Provider_Error error;
    if (!status) return (Provider_Error){0};
    if (strcmp(status, previous) != 0) {
        error = describe_provider_error(status);
        snprintf(previous, sizeof previous, "%s", status);
    }
    return error;
}

static int layout_error_details(Provider_Error error, const Agent_Summary *agent, int x, int y, int width, bool draw) {
    const int gap = 6, key_width = 72;
    char status[24] = {0}, provider[AGENT_MODEL_CAP] = {0};
    if (error.code) snprintf(status, sizeof status, PROVIDER_ERROR_HTTP_PREFIX "%d", error.code);
    Model_Info model = model_info(agent);
    if (agent->provider[0]) snprintf(provider, sizeof provider, "%.*s", (int)model.provider.len,
                                     (const char *)model.provider.str);
    const struct { const char *key, *value; } rows[] = {
        {"Status", status},
        {"Provider", provider},
        {"Model", model.model},
        {"Cause", error.cause},
    };
    int height = gap;
    for (size_t i = 0; i < COUNT_OF(rows); ++i) {
        if (!rows[i].value || !rows[i].value[0]) continue;
        if (draw) label(rows[i].key, x, y + height + (SMALL_TEXT_SIZE + 5) / 2, SMALL_TEXT_SIZE, clanker_gruber.muted);
        height += dialog_paragraph(rows[i].value, x + key_width, y + height, width - key_width, draw, clanker_gruber.text);
    }
    return height + gap;
}

static int layout_provider_error(Provider_Error error, const Agent_Summary *agent, int y, bool draw, bool controls) {
    const int pad = 10, gap = 6;
    const int header = editing.line_height + 2 * pad, x = chat_margin, width = chat_width;
    int height = header;
    if (provider_error_expanded)
        height += layout_error_details(error, agent, x + pad, y + header, width - 2 * pad, false);
    if (draw) {
        const char *toggle = provider_error_expanded ? "Hide details -" : "Show details +";
        int toggle_width = text_width(toggle, SMALL_TEXT_SIZE);
        Rectangle box = {x, y, width, header};
        bool hover = control_hover(box, controls);
        Rectangle panel = {x, y, width, height};
        DrawRectangleRec(panel, clanker_gruber.panel);
        if (hover) DrawRectangleRec(box, clanker_gruber.surface);
        DrawRectangleLinesEx(panel, 1, clanker_gruber.border);
        int cy = y + header / 2, toggle_x = x + width - pad - toggle_width;
        int summary_width = toggle_x - x - 2 * pad;
        fitted_label(error.summary, x + pad, cy, summary_width, CHAT_TEXT_SIZE, error_color);
        int hint_x = x + pad + text_width(error.summary, CHAT_TEXT_SIZE) + gap;
        if (error.hint) fitted_label(error.hint, hint_x, cy, toggle_x - gap - hint_x, SMALL_TEXT_SIZE, clanker_gruber.muted);
        label(toggle, toggle_x, cy, SMALL_TEXT_SIZE, hover ? clanker_gruber.text : clanker_gruber.muted);
        if (provider_error_expanded) {
            DrawLine(x, y + header, x + width, y + header, clanker_gruber.border);
            layout_error_details(error, agent, x + pad, y + header, width - 2 * pad, true);
        }
        if (click(hover)) provider_error_expanded = !provider_error_expanded;
    }
    return height;
}

/* The text after the command, or NULL if text does not start with it. */
static const char *command_text(Aids_String_Slice text, const char *name) {
    aids_string_slice_trim_left(&text);
    const Aids_String_Slice command = aids_string_slice_from_cstr(name);
    if (!aids_string_slice_starts_with(&text, command)) return NULL;
    const char *args = (const char *)text.str + command.len;
    size_t whitespace = strspn(args, " \t\r\n");
    if (!args[whitespace]) return args + whitespace;
    return whitespace ? args + strspn(args, " \t") : NULL;
}

/* Text after the command is an ordinary prompt, so "/clear the table" still reaches the agent. */
static bool reset_requested(void) {
    Aids_String_Slice text = builder_slice(&draft);
    aids_string_slice_trim(&text);
    static const char *const commands[] = {AGENT_NEW_COMMAND, AGENT_CLEAR_COMMAND};
    for (size_t i = 0; i < COUNT_OF(commands); ++i) {
        size_t length = strlen(commands[i]);
        if (text.len == length && !memcmp(text.str, commands[i], length)) return true;
    }
    return false;
}

static void composer_action(bool can_send, bool can_cancel, bool focused, bool send_clicked, bool cancel_clicked) {
    if (can_cancel && (cancel_clicked || escape_for_chat())) {
        queue_action(AGENT_CANCEL, view.id);
    } else if (can_send && (send_clicked || (focused && !editor_shift_down() && ui_enter_pressed()))) {
        if (reset_requested()) {
            queue_action(AGENT_RESET, view.id);
            return;
        }
        const char *question = command_text(builder_slice(&draft), AGENT_BTW_COMMAND);
        if (question) {
            if (queue_action(AGENT_BTW, view.id)) queued.prompt = question;
            return;
        }
        const char *instructions = command_text(builder_slice(&draft), AGENT_COMPACT_COMMAND);
        if (queue_action(instructions ? AGENT_COMPACT : AGENT_PROMPT, view.id)) {
            queued.prompt = instructions ? instructions : builder_text(&draft);
        }
    }
}

static void toggle_question_choice(const Agent_Question_Item *item, Question_Draft *answer, uint32_t index) {
    uint32_t bit = 1u << index;
    answer->choices = item->multiple ? answer->choices ^ bit : (answer->choices & bit) ? 0 : bit;
}

static void question_choice_keys(const Agent_Question_Item *item, Question_Draft *answer) {
    if (!item->count) return;
    if (editor_key_step(KEY_UP)) {
        if (question_edit.focused) {
            if (editor_shift_down() || question_edit.caret != 0) return;
            question_edit.focused = false;
            question_cursor = item->count - 1;
        } else if (question_cursor) --question_cursor;
    } else if (!question_edit.focused && editor_key_step(KEY_DOWN)) {
        if (question_cursor + 1 < item->count) ++question_cursor;
        else if (item->freeform) {
            question_edit.focused = true;
            question_edit.blink_start = GetTime();
        }
    }
    if (!question_edit.focused && ui_key_pressed(KEY_SPACE)) toggle_question_choice(item, answer, question_cursor);
}

static bool question_complete(void) {
    for (uint32_t i = 0; i < view.question.count; ++i) {
        Aids_String_Slice typed = builder_slice(&question_answers[i].text);
        aids_string_slice_trim(&typed);
        if (!question_answers[i].choices && !typed.len) return false;
    }
    return true;
}

/* A side question typed in the answer field, or NULL. */
static const char *answer_btw(void) {
    if (!view.question.items[question_page].freeform || voice_active(&voice)) return NULL;
    return command_text(builder_slice(&question_answers[question_page].text), AGENT_BTW_COMMAND);
}

static void question_action(bool enabled, bool dismiss, bool back, bool next, bool send) {
    if (!enabled) return;
    const char *btw = answer_btw();
    if (btw && (send || (!editor_shift_down() && ui_enter_pressed()))) {
        if (queue_action(AGENT_BTW, view.id)) {
            queued.prompt = btw;
            queued.question_id = view.question.id;
        }
        return;
    }
    bool has_next = question_page + 1 < view.question.count;
    bool ready = !selected_agent()->busy;
    bool can_send = ready && !voice_active(&voice) && question_complete();
    bool enter = !editor_shift_down() && ui_enter_pressed();
    bool tab = ui_key_pressed(KEY_TAB);
    dismiss = ready && (dismiss || escape_for_chat());
    send = !has_next && can_send && (send || enter);
    if (dismiss || send) {
        if (queue_action(dismiss ? AGENT_DISMISS_QUESTION : AGENT_ANSWER, view.id)) {
            if (dismiss && voice_active(&voice)) voice_cancel(&voice);
            queued.question_id = view.question.id;
            for (size_t i = 0; i < COUNT_OF(question_answers); ++i) {
                queued.answers[i] = (Agent_Question_Answer){question_answers[i].choices,
                                                           builder_text(&question_answers[i].text)};
            }
        }
    } else if (question_page && (back || (tab && editor_shift_down()))) {
        focus_question_page(question_page - 1);
    } else if (has_next && (next || enter || (tab && !editor_shift_down()))) {
        focus_question_page(question_page + 1);
    }
}

static int draw_question(int bottom, bool enabled) {
    const Agent_Question *q = &view.question;
    if (!q->id) return bottom;
    const Agent_Question_Item *item = &q->items[question_page];
    Question_Draft *answer = &question_answers[question_page];
    bool was_focused = question_edit.focused;
    bool show_microphone = item->freeform || voice_active(&voice);
    if (enabled) question_choice_keys(item, answer);
    int left = chat_margin + QUESTION_PAD, width = chat_width - 2 * QUESTION_PAD;
    Text_Layout text = {0};
    editor_layout(&editing, &text, item->text, 0, width, true, NULL);
    int nav_y = bottom - QUESTION_PAD - QUESTION_ROW_HEIGHT;
    int fixed_height = 2 * QUESTION_PAD + QUESTION_ROW_HEIGHT * (2 + (int)item->count);
    int footer_room = COMPOSER_GAP + METADATA_SIZE + CONTEXT_SIZE + 4 + ui(STATUS_GAP) + editing.line_height;
    int base_input = item->freeform ? FIELD_HEIGHT : 0;
    int available_rows = (bottom - chat_margin - footer_room - fixed_height - base_input) / editing.line_height;
    int rows = clamp(text.count, 1, clamp(available_rows, 1, QUESTION_TEXT_ROWS));
    Text_Layout *input = &question_input_layout;
    if (item->freeform) {
        input->rect.x = left;
        input->max_visible = clamp(1 + available_rows - rows, 1, PROMPT_MAX_ROWS);
        editor_update(&editing, &question_edit, (Text_Buffer){.grow = &answer->text}, input, nav_y, width, enabled, true, NULL);
    }
    int height = fixed_height + rows * editing.line_height + (item->freeform ? (int)input->rect.height : 0);
    int top = bottom - height, y = top + QUESTION_PAD;
    Rectangle panel = {chat_margin, top, chat_width, height};
    DrawRectangleRec(panel, clanker_gruber.panel);
    DrawRectangleLinesEx(panel, 1, clanker_gruber.border);
    fitted_label(TextFormat("Question %u of %u%s", question_page + 1, q->count, rows < text.count ? " (scroll)" : ""),
                 left, y + QUESTION_ROW_HEIGHT / 2, width - (show_microphone ? COMPOSER_ICON_WIDTH : 0),
                 SMALL_TEXT_SIZE, clanker_gruber.accent);
    if (show_microphone && draw_dictation_button(
            (Rectangle){left + width - COMPOSER_BUTTON_SIZE, y, COMPOSER_BUTTON_SIZE, COMPOSER_BUTTON_SIZE},
            (enabled && item->freeform) || (!chat_modal_open() && voice.recording))) question_edit.focused |= was_focused;
    y += QUESTION_ROW_HEIGHT;
    if (enabled && CheckCollisionPointRec(ui_mouse_position(), (Rectangle){left, y, width, rows * editing.line_height})) {
        float wheel = ui_mouse_wheel();
        if (wheel) question_text_top += wheel > 0 ? -1 : 1;
    }
    question_text_top = clamp(question_text_top, 0, text.count - rows);
    for (int i = 0; i < rows; ++i) {
        const Text_Row *row = &text.rows[question_text_top + i];
        fitted_label(TextFormat("%.*s", (int)(row->end - row->start), item->text + row->start),
                     left, y + editing.line_height / 2, width, CHAT_TEXT_SIZE, clanker_gruber.text);
        y += editing.line_height;
    }
    editor_free_layout(&text);
    for (uint32_t i = 0; i < item->count; ++i) {
        Rectangle row = {left, y, width, QUESTION_ROW_HEIGHT};
        bool hover = control_hover(row, enabled);
        if (click(hover)) {
            question_cursor = i;
            question_edit.focused = false;
            toggle_question_choice(item, answer, i);
        }
        bool chosen = (answer->choices & (1u << i)) != 0;
        bool focused = enabled && !question_edit.focused && question_cursor == i;
        if (chosen || hover || focused) DrawRectangleRec(row, chosen ? clanker_gruber.selected : clanker_gruber.hover);
        if (focused || hover) DrawRectangleLinesEx(row, 1, focused ? clanker_gruber.accent : clanker_gruber.border);
        fitted_label(TextFormat("[%s] %s", chosen ? "x" : " ", item->options[i]), left + QUESTION_PAD,
                     y + QUESTION_ROW_HEIGHT / 2, width - 2 * QUESTION_PAD, CHAT_TEXT_SIZE, clanker_gruber.text);
        y += QUESTION_ROW_HEIGHT;
    }
    if (item->freeform) {
        DrawRectangleLinesEx(input->rect, 1, question_edit.focused && enabled ? clanker_gruber.accent : clanker_gruber.border);
        editor_draw(&editing, chat_fonts[CHAT_TEXT_SIZE], ui_scale, &question_edit, input,
                    builder_text(&answer->text), "Type an answer... (Ctrl+R to dictate)", enabled);
    }
    y = nav_y;
    int button = clamp(width / 3 - 2, 1, QUESTION_BUTTON_WIDTH), right = left + width;
    bool ready = enabled && !selected_agent()->busy;
    bool dismiss = action_button((Rectangle){left, y, button, QUESTION_ROW_HEIGHT}, "Dismiss", ready, BUTTON_NORMAL);
    bool back = question_page > 0 && action_button((Rectangle){left + button + 2, y, button, QUESTION_ROW_HEIGHT},
                                                  "Back", enabled, BUTTON_NORMAL);
    Rectangle advance = {right - button, y, button, QUESTION_ROW_HEIGHT};
    bool btw = answer_btw() != NULL, has_next = !btw && question_page + 1 < q->count;
    bool next = has_next && action_button(advance, "Next", enabled, BUTTON_NORMAL);
    bool send = !has_next && action_button(advance, btw ? "Ask " AGENT_BTW_COMMAND : "Submit",
                                           btw ? enabled : ready && !voice_active(&voice) && question_complete(),
                                           BUTTON_NORMAL);
    question_action(enabled, dismiss, back, next, send);
    return top - COMPOSER_GAP;
}

/* A starting CLI accepts one opening prompt. The manager holds it until the session is ready.
 * A side question does not go to the agent, so it can be sent at any time. */
static bool composer_can_send(const Agent_Summary *agent, Aids_String_Slice prompt) {
    if (command_text(prompt, AGENT_BTW_COMMAND)) return !voice_active(&voice);
    return !voice_active(&voice) && !view.opening_queued &&
           (agent->busy == AGENT_IDLE || agent->busy == AGENT_ACTIVE) && prompt.len;
}

static void draw_composer(Editor *editor, const Text_Layout *layout, const Agent_Summary *agent,
                          bool draft_enabled, bool modal, bool was_focused) {
    Rectangle box = {chat_margin, layout->rect.y, chat_width, layout->rect.height};
    bool focused = draft_enabled && editor->focused;
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, focused ? clanker_gruber.accent : clanker_gruber.border);
    int cy = (int)box.y + FIELD_HEIGHT / 2, chevron_x = chat_margin + 13;
    DrawLineEx((Vector2){chevron_x, cy - 5}, (Vector2){chevron_x + 4, cy}, 2, clanker_gruber.accent);
    DrawLineEx((Vector2){chevron_x + 4, cy}, (Vector2){chevron_x, cy + 5}, 2, clanker_gruber.accent);
    if (modal) editor->focused = false;
    const char *text = builder_text(&draft);
    editor_draw(&editing, chat_fonts[CHAT_TEXT_SIZE], ui_scale, editor, layout,
                text, view.id ? "Type a prompt..." : "Create an agent", draft_enabled);
    Aids_String_Slice prompt = builder_slice(&draft);
    aids_string_slice_trim(&prompt);
    bool controls = !modal && manager && draft_enabled;
    bool can_send = controls && composer_can_send(agent, prompt);
    bool can_cancel = controls && agent->running &&
                      (agent->busy == AGENT_ACTIVE || agent->busy == AGENT_REDIRECTING);
    Rectangle send = {box.x + box.width - COMPOSER_ICON_WIDTH, cy - COMPOSER_BUTTON_SIZE / 2,
                      COMPOSER_BUTTON_SIZE, COMPOSER_BUTTON_SIZE};
    bool send_hover = control_hover(send, can_send);
    if (send_hover) DrawRectangleRec(send, clanker_gruber.hover);
    if (view.id) {
        label("\xe2\x86\xb5", (int)send.x + 7, cy, LABEL_SIZE,
              send_hover ? clanker_gruber.accent : clanker_gruber.muted);
        Rectangle microphone = {send.x - COMPOSER_ICON_WIDTH, send.y, COMPOSER_BUTTON_SIZE, COMPOSER_BUTTON_SIZE};
        if (draw_dictation_button(microphone, controls || (!modal && voice.recording))) editor->focused |= was_focused;
    }
    bool cancel_clicked = false;
    if (agent->busy) {
        Rectangle stop = {send.x - 2 * COMPOSER_ICON_WIDTH, send.y, COMPOSER_BUTTON_SIZE, COMPOSER_BUTTON_SIZE};
        cancel_clicked = stop_button(stop, can_cancel);
    }
    composer_action(can_send, can_cancel, focused, click(send_hover), cancel_clicked);
}

#define JOB_PANEL_HEIGHT_PERCENT 42
#define JOB_DETAILS_HEIGHT 150
#define JOB_SCROLL_WIDTH 5
#define JOB_SCROLL_STEP 36
#define JOB_STATUS_CELLS 11
#define JOB_DURATION_CELLS 7
#define JOB_ID_CELLS 6

typedef struct {
    Background_Job_View view;
    Job_Details *details;
    Aids_String_Slice text; // Borrowed from job_texts until the next frame.
    Detail_Rows wrapped;
    int top, height, full_height;
} Job_Panel_Row;

/* Expanded job details, wrapped once per change of output, header or width, not every frame. */
typedef struct {
    uint32_t ns, agent, id;
    uint64_t revision, frame;
    int columns, full_height;
    size_t header_size;
    Aids_String_Builder text; // Header, then valid UTF-8 output, then NUL.
    Aids_Array starts;        // size_t row starts in text.
    bool valid;
} Job_Text;

static Job_Text job_texts[BACKGROUND_HISTORY_LIMIT];
static Aids_String_Builder job_header;
static uint64_t ui_frame;

typedef struct {
    Job_Panel *prefs;
    Job_Panel_Row rows[BACKGROUND_HISTORY_LIMIT];
    size_t count, running;
    int body_height, content_height, header_height;
} Job_Panel_Layout;

static bool job_running(Background_State state) {
    return state == BACKGROUND_RUNNING || state == BACKGROUND_STOPPING ||
           state == BACKGROUND_TIMING_OUT || state == BACKGROUND_FINISHING;
}

static const char *job_label(Background_State state) {
    static const char *const labels[] = {
        [BACKGROUND_RUNNING] = "Running", [BACKGROUND_STOPPING] = "Stopping",
        [BACKGROUND_TIMING_OUT] = "Timing out", [BACKGROUND_FINISHING] = "Finishing",
        [BACKGROUND_DONE] = "Done", [BACKGROUND_STOPPED] = "Stopped",
        [BACKGROUND_TIMED_OUT] = "Timed out", [BACKGROUND_TERMINATED] = "Terminated", [BACKGROUND_FAILED] = "Failed",
    };
    return labels[state];
}

static void job_duration(char *text, size_t cap, int64_t ms) {
    if (ms < 0) { *text = 0; return; }
    int64_t seconds = ms / 1000;
    if (seconds >= 3600) snprintf(text, cap, "%" PRId64 "h %02" PRId64 "m", seconds / 3600, seconds / 60 % 60);
    else if (seconds >= 60) snprintf(text, cap, "%" PRId64 "m %02" PRId64 "s", seconds / 60, seconds % 60);
    else snprintf(text, cap, "%" PRId64 ".%" PRId64 "s", seconds, ms / 100 % 10);
}

static Job_Panel *find_job_panel(void) {
    Job_Panel *panels = (Job_Panel *)job_panels.items;
    for (size_t i = 0; i < job_panels.count; ++i)
        if (panels[i].ns == view.namespace_id && panels[i].agent == view.id) return &panels[i];
    return NULL;
}

static void prune_job_panels(void) {
    Job_Panel *panels = (Job_Panel *)job_panels.items;
    size_t kept = 0;
    for (size_t i = 0; i < job_panels.count; ++i)
        if (agent_namespaces_background(manager, panels[i].ns, panels[i].agent)) panels[kept++] = panels[i];
    job_panels.count = kept;
}

static Job_Panel *job_panel_prefs(void) {
    Job_Panel *existing = find_job_panel();
    if (existing) return existing;
    Job_Panel panel = {.ns = view.namespace_id, .agent = view.id};
    if (aids_array_append(&job_panels, &panel) != AIDS_OK) return NULL;
    return (Job_Panel *)job_panels.items + job_panels.count - 1;
}

static Job_Details *job_detail_slot(Job_Panel *panel, uint32_t id, bool create) {
    Job_Details *empty = NULL;
    for (size_t i = 0; i < COUNT_OF(panel->details); ++i) {
        Job_Details *item = &panel->details[i];
        if (item->id == id) return item;
        if (!empty && !item->id) empty = item;
    }
    if (!create || !empty) return NULL;
    empty->id = id;
    return empty;
}

static bool job_detail_header(const Background_Job_View *j, Aids_String_Builder *out) {
    char duration[32];
    job_duration(duration, sizeof duration, j->duration_ms);
    return aids_string_builder_append(out, "%s\n%s", j->command, job_label(j->state)) == AIDS_OK &&
           (!*duration || aids_string_builder_append(out, " | %s", duration) == AIDS_OK) &&
           (!j->has_exit_code || aids_string_builder_append(out, " | Exit code %d", j->exit_code) == AIDS_OK) &&
           (!*j->error || aids_string_builder_append(out, "\n%s", j->error) == AIDS_OK) &&
           aids_string_builder_append(out, "\nCombined output%s:\n", j->truncated ? " (tail)" : "") == AIDS_OK;
}

static void free_job_texts(void) {
    for (size_t i = 0; i < COUNT_OF(job_texts); ++i) {
        aids_string_builder_free(&job_texts[i].text);
        aids_array_free(&job_texts[i].starts);
        job_texts[i] = (Job_Text){0};
    }
    aids_string_builder_free(&job_header);
}

static Job_Text *job_text_slot(uint32_t ns, uint32_t agent, uint32_t id) {
    Job_Text *oldest = NULL;
    for (size_t i = 0; i < COUNT_OF(job_texts); ++i) {
        Job_Text *t = &job_texts[i];
        if (t->valid && t->ns == ns && t->agent == agent && t->id == id) return t;
        // A panel shows at most BACKGROUND_HISTORY_LIMIT jobs, so one slot is free of this frame.
        if (t->frame != ui_frame && (!oldest || !t->valid || (oldest->valid && t->frame < oldest->frame))) oldest = t;
    }
    return oldest;
}

static bool job_text_wrap(Job_Text *t, int columns) {
    t->starts.count = 0;
    Aids_String_Slice body = builder_slice(&t->text);
    const char *text = (const char *)body.str;
    for (size_t pos = 0; pos < body.len;) {
        if (aids_array_append(&t->starts, &pos) != AIDS_OK) return false;
        pos = bubble_row(text, pos, body.len, columns);
        if (pos < body.len && text[pos] == '\n') ++pos;
    }
    t->columns = columns;
    Detail_Rows wrapped = {(const size_t *)t->starts.items, (int)t->starts.count};
    t->full_height = layout_tool_details_rows(body, false, 0, 0, 0, false, &wrapped);
    return true;
}

static Job_Text *job_detail_text(uint32_t ns, uint32_t agent, const Background_Job *job, const Background_Job_View *j) {
    if (!job_header.items.item_size) aids_string_builder_init(&job_header);
    aids_string_builder_clear(&job_header);
    if (!job_detail_header(j, &job_header)) return NULL;
    Job_Text *t = job_text_slot(ns, agent, j->id);
    if (!t) return NULL;
    size_t header_size = job_header.items.count;
    bool same = t->valid && t->ns == ns && t->agent == agent && t->id == j->id;
    bool output_same = same && t->revision == j->output_revision;
    bool header_same = same && t->header_size == header_size &&
                       !memcmp(t->text.items.items, job_header.items.items, header_size);
    if (!output_same || !header_same) {
        if (!t->starts.item_size) aids_array_init(&t->starts, sizeof(size_t));
        if (!t->text.items.item_size) aids_string_builder_init(&t->text);
        t->valid = false;
        aids_string_builder_clear(&t->text);
        if (aids_array_append_many(&t->text.items, job_header.items.items, header_size) != AIDS_OK ||
            !background_append_output(job, &t->text) || aids_string_builder_appendc(&t->text, '\0') != AIDS_OK)
            return NULL;
        *t = (Job_Text){.ns = ns, .agent = agent, .id = j->id, .revision = j->output_revision,
                        .header_size = header_size, .text = t->text, .starts = t->starts, .columns = -1};
    }
    int columns = detail_geometry(false).columns;
    if (t->columns != columns && !job_text_wrap(t, columns)) return NULL;
    t->valid = true;
    t->frame = ui_frame;
    return t;
}

static void measure_job_panel(Job_Panel_Layout *panel, int bottom, int workspace_bottom) {
    if (view.namespace_id == AGENT_OVERSEER_NAMESPACE) return; // Clanker has no background jobs.
    const Background_Pool *pool = agent_namespaces_background(manager, view.namespace_id, view.id);
    const Background_Job *first = background_first(pool);
    if (!first) {
        Job_Panel *prefs = find_job_panel();
        if (prefs) {
            memset(prefs->details, 0, sizeof prefs->details);
            prefs->scroll = 0;
        }
        return;
    }
    if (bottom <= chat_margin + ui(TOOL_ROW_HEIGHT) || !(panel->prefs = job_panel_prefs())) return;
    bool present[BACKGROUND_HISTORY_LIMIT] = {0};
    int64_t now = platform_monotonic_ms();
    panel->header_height = ui(TOOL_ROW_HEIGHT);
    for (const Background_Job *job = first; job; job = background_next(job)) {
        Job_Panel_Row *row = &panel->rows[panel->count++];
        row->view = background_job_view(job, now);
        panel->running += job_running(row->view.state);
        row->details = job_detail_slot(panel->prefs, row->view.id, false);
        if (row->details) present[row->details - panel->prefs->details] = true;
        if (panel->prefs->collapsed) continue;
        row->top = panel->content_height;
        Job_Text *t = row->details ? job_detail_text(panel->prefs->ns, panel->prefs->agent, job, &row->view) : NULL;
        if (t) {
            row->text = builder_slice(&t->text);
            row->wrapped = (Detail_Rows){(const size_t *)t->starts.items, (int)t->starts.count};
            row->full_height = t->full_height;
            row->height = clamp(row->full_height, 0, ui(JOB_DETAILS_HEIGHT));
            row->details->scroll = clamp(row->details->scroll, 0, row->full_height - row->height);
        }
        panel->content_height += panel->header_height + row->height;
    }
    for (size_t i = 0; i < COUNT_OF(present); ++i) if (!present[i]) panel->prefs->details[i] = (Job_Details){0};
    int room = clamp(bottom - chat_margin - ui(BUBBLE_GAP), 0, workspace_bottom * JOB_PANEL_HEIGHT_PERCENT / 100);
    panel->body_height = clamp(panel->content_height, 0, clamp(room - panel->header_height, 0, room));
    if (!panel->prefs->collapsed)
        panel->prefs->scroll = clamp(panel->prefs->scroll, 0, panel->content_height - panel->body_height);
}

static void draw_job_action_icon(int x, int y, bool stop, Color color) {
    if (stop) {
        DrawRectangle(x - 4, y - 4, 9, 9, color);
        return;
    }
    DrawLine(x - 6, y - 4, x + 6, y - 4, color);
    DrawLine(x - 2, y - 6, x + 2, y - 6, color);
    DrawLine(x - 4, y - 2, x - 3, y + 6, color);
    DrawLine(x + 4, y - 2, x + 3, y + 6, color);
    DrawLine(x - 3, y + 6, x + 3, y + 6, color);
    DrawLine(x, y - 2, x, y + 4, color);
}

static bool job_click(Rectangle box, Vector2 mouse, int top, int bottom, bool enabled) {
    bool hover = enabled && mouse.y >= top && mouse.y < bottom && control_hover(box, true);
    over_control |= hover;
    return hover;
}

static void queue_job_action(uint32_t ns, uint32_t agent, uint32_t job, bool stop) {
    job_action.ns = ns;
    job_action.agent = agent;
    job_action.job = job;
    job_action.stop = stop;
}

static void draw_job_panel(Job_Panel_Layout *panel, int bottom, bool enabled) {
    if (!panel->count) return;
    Job_Panel *prefs = panel->prefs;
    int x = chat_margin, width = chat_width, height = panel->header_height;
    int body_top = bottom - panel->body_height, header_y = body_top - height;
    Rectangle header = {x, header_y, width, height};
    Vector2 mouse = ui_mouse_position();
    bool hover = job_click(header, mouse, header_y, body_top, enabled);
    DrawRectangleRec(header, hover ? tool_hover : clanker_gruber.panel);
    DrawRectangleLinesEx(header, 1, tool_rule);
    int cy = header_y + height / 2;
    draw_tool_chevron(x + TOOL_ROW_PAD + TOOL_ICON_SLOT / 2, cy, !prefs->collapsed);
    draw_tool_icon(TOOL_MCP, x + TOOL_ROW_PAD + TOOL_ICON_SLOT * 3 / 2, cy);
    const char *title = "Background jobs";
    int title_x = x + TOOL_ROW_PAD + TOOL_ICON_SLOT * 2;
    const char *running = TextFormat("%zu running", panel->running);
    int count_width = text_width(running, SMALL_TEXT_SIZE);
    fitted_label(title, title_x, cy, x + width - count_width - 2 * TOOL_ROW_PAD - title_x, SMALL_TEXT_SIZE, clanker_gruber.text);
    label(running, x + width - TOOL_ROW_PAD - count_width, cy, SMALL_TEXT_SIZE,
          panel->running ? clanker_gruber.accent : clanker_gruber.muted);
    if (click(hover)) prefs->collapsed = !prefs->collapsed;
    if (!panel->body_height) return;

    Rectangle body = {x, body_top, width, panel->body_height};
    int wheel = (int)(ui_mouse_wheel() * ui(JOB_SCROLL_STEP));
    if (enabled && wheel && CheckCollisionPointRec(mouse, body)) {
        bool inner = false;
        for (size_t i = 0; i < panel->count; ++i) {
            Job_Panel_Row *row = &panel->rows[i];
            int detail_y = body_top + row->top - prefs->scroll + height;
            if (row->details && row->height < row->full_height && mouse.y >= detail_y && mouse.y < detail_y + row->height) {
                int next = clamp(row->details->scroll - wheel, 0, row->full_height - row->height);
                inner = next != row->details->scroll;
                row->details->scroll = next;
                break;
            }
        }
        if (!inner) prefs->scroll = clamp(prefs->scroll - wheel, 0, panel->content_height - panel->body_height);
    }

    const char *tip = NULL;
    int tip_y = header_y, tip_x = x;
    bool scrolling = panel->content_height > panel->body_height;
    BeginScissorMode(x, body_top, width, panel->body_height);
    DrawRectangleRec(body, clanker_gruber.bg);
    for (size_t i = 0; i < panel->count; ++i) {
        Job_Panel_Row *row = &panel->rows[i];
        int y = body_top + row->top - prefs->scroll;
        if (y >= bottom || y + height + row->height <= body_top) continue;
        cy = y + height / 2;
        Background_Job_View j = row->view;
        bool busy = job_running(j.state), stop = j.state == BACKGROUND_RUNNING;
        Rectangle box = {x, y, width, height};
        bool row_hover = job_click(box, mouse, body_top, bottom, enabled);
        if (row_hover || row->details) DrawRectangleRec(box, tool_hover);
        DrawRectangle(x, y, width, 1, tool_rule);
        DrawRectangle(x, y, 1, height, tool_rule);
        DrawRectangle(x + width - 1, y, 1, height, tool_rule);
        int at = x + TOOL_ROW_PAD + TOOL_ICON_SLOT / 2;
        draw_tool_chevron(at, cy, row->details != NULL);
        at += TOOL_ICON_SLOT;
        Color color = busy ? clanker_gruber.accent : j.state == BACKGROUND_DONE ? green_color :
                      j.state == BACKGROUND_STOPPED ? clanker_gruber.muted : error_color;
        if (j.state == BACKGROUND_STOPPED) DrawRectangle(at - 3, cy - 3, 7, 7, color);
        else draw_tool_state(busy ? AGENT_TOOL_RUNNING : j.state == BACKGROUND_DONE ? AGENT_TOOL_COMPLETE : AGENT_TOOL_FAILED, at, cy);
        at += TOOL_ICON_SLOT / 2;
        int small_cell = text_width("M", SMALL_TEXT_SIZE);
        int id_width = JOB_ID_CELLS * small_cell, status_width = JOB_STATUS_CELLS * small_cell;
        int duration_width = JOB_DURATION_CELLS * small_cell;
        int right = x + width - TOOL_ROW_PAD - (scrolling ? JOB_SCROLL_WIDTH : 0);
        Rectangle action = {right - TOOL_ICON_SLOT, y + 1, TOOL_ICON_SLOT, height - 2};
        bool action_hit = (stop || !busy) && job_click(action, mouse, body_top, bottom, enabled);
        if (stop || !busy) {
            if (action_hit) DrawRectangleRec(action, clanker_gruber.surface);
            draw_job_action_icon((int)action.x + TOOL_ICON_SLOT / 2, cy, stop,
                                 stop ? error_color : action_hit ? clanker_gruber.text : clanker_gruber.muted);
        }
        right = (int)action.x - TOOL_ROW_PAD;
        char duration[32];
        job_duration(duration, sizeof duration, j.duration_ms);
        label(duration, right - text_width(duration, SMALL_TEXT_SIZE), cy, SMALL_TEXT_SIZE, clanker_gruber.muted);
        right -= duration_width + TOOL_ROW_PAD;
        const char *state = job_label(j.state);
        label(state, right - text_width(state, SMALL_TEXT_SIZE), cy, SMALL_TEXT_SIZE, color);
        right -= status_width + TOOL_ROW_PAD;
        fitted_label(TextFormat("#%" PRIu32, j.id), at, cy, id_width, SMALL_TEXT_SIZE, clanker_gruber.muted);
        at += id_width;
        fitted_label(j.command, at, cy, right - at, SMALL_TEXT_SIZE, clanker_gruber.text);
        if (row_hover && mouse.x >= at && mouse.x <= right && text_width(j.command, SMALL_TEXT_SIZE) > right - at) {
            tip = j.command;
            tip_y = y;
            tip_x = at;
        }
        if (click(action_hit)) {
            if (stop) {
                job_confirm.ns = prefs->ns;
                job_confirm.agent = prefs->agent;
                job_confirm.job = j.id;
            } else queue_job_action(prefs->ns, prefs->agent, j.id, false);
        } else if (click(row_hover)) {
            if (row->details) *row->details = (Job_Details){0};
            else job_detail_slot(prefs, j.id, true);
        }
        if (row->height && row->details) {
            int detail_y = y + height;
            int top = detail_y > body_top ? detail_y : body_top;
            int end = detail_y + row->height < bottom ? detail_y + row->height : bottom;
            if (top < end) {
                EndScissorMode();
                BeginScissorMode(x, top, width, end - top);
                layout_tool_details_rows(row->text, false, detail_y - row->details->scroll, top, end, true, &row->wrapped);
                if (row->full_height > row->height) {
                    Rectangle track = {x + width - TOOL_ROW_PAD - JOB_SCROLL_WIDTH, detail_y, JOB_SCROLL_WIDTH, row->height};
                    DrawRectangleRec(scroll_thumb(track, row->full_height, row->details->scroll,
                                                       row->full_height - row->height), tool_rule);
                }
                EndScissorMode();
                BeginScissorMode(x, body_top, width, panel->body_height);
            }
        }
    }
    if (scrolling) {
        Rectangle track = {x + width - JOB_SCROLL_WIDTH, body_top, JOB_SCROLL_WIDTH, panel->body_height};
        DrawRectangleRec(scroll_thumb(track, panel->content_height, prefs->scroll,
                                           panel->content_height - panel->body_height), tool_rule);
    }
    EndScissorMode();
    DrawRectangleLinesEx(body, 1, tool_rule);
    if (tip && !chat_modal_open())
        draw_agent_tooltip((Agent_Tooltip){.text = tip, .y = tip_y, .left = x, .right = x + width, .anchor = tip_x}, bottom);
}

static Rectangle job_confirmation_bounds(int bottom) {
    int width = clamp(ui(440), 1, GetScreenWidth() - 2 * chat_margin), height = ui(122);
    return (Rectangle){(GetScreenWidth() - width) / 2, (bottom - height) / 2, width, height};
}

static Rectangle job_confirmation_button(Rectangle box, bool stop) {
    int pad = ui(15), height = ui(30), width = ui(100);
    return (Rectangle){stop ? box.x + box.width - pad - width : box.x + pad,
                       box.y + box.height - pad - height, width, height};
}

static void draw_job_confirmation(int bottom, bool accept) {
    Rectangle box = job_confirmation_bounds(bottom);
    int x = (int)box.x, y = (int)box.y, width = (int)box.width;
    int pad = ui(15), text_x = x + pad, inner = width - 2 * pad;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 145});
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, clanker_gruber.border);
    fitted_label(TextFormat("Stop background job #%" PRIu32 "?", job_confirm.job), text_x,
                 y + ui(26), inner, LABEL_SIZE, clanker_gruber.accent);
    fitted_label("The running process will be terminated.", text_x, y + ui(55), inner, SMALL_TEXT_SIZE, clanker_gruber.text);
    bool cancel = action_button(job_confirmation_button(box, false), "Cancel", accept, BUTTON_NORMAL);
    bool stop = action_button(job_confirmation_button(box, true), "Stop job", accept, BUTTON_DANGER);
    if (accept && (cancel || stop || ui_key_pressed(KEY_ESCAPE))) {
        if (stop) queue_job_action(job_confirm.ns, job_confirm.agent, job_confirm.job, true);
        job_confirm.job = 0;
    }
}

static void todo_dropdown(Rectangle select, int bottom, bool accept, bool assignment) {
    Agent_Namespace_View folder = agent_namespaces_view(manager, todo_editor.ns);
    int count = assignment ? (int)folder.count + 1 : TODO_STATUS_COUNT;
    int row_h = ui(27), visible = clamp(count, 1, 7);
    int height = visible * row_h + 2;
    int y = clamp((int)(select.y + select.height), 0, clamp(bottom - height, 0, bottom));
    if (y < select.y + select.height) y = clamp((int)select.y - height, 0, bottom);
    Rectangle box = {select.x, y, select.width, height};
    bool inside = CheckCollisionPointRec(ui_mouse_position(), box);
    if (accept && inside) todo_editor.scroll -= (int)ui_mouse_wheel();
    todo_editor.scroll = clamp(todo_editor.scroll, 0, count - visible);
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, clanker_gruber.border);
    for (int j = 0; j < visible; ++j) {
        int i = j + todo_editor.scroll;
        const Agent_Summary *agent = assignment && i ? agent_namespaces_agent(manager, todo_editor.ns, (size_t)i - 1) : NULL;
        if (assignment && i && !agent) continue;
        uint32_t id = agent ? agent->id : 0;
        const char *text = assignment ? agent ? agent->name : "Unassigned" : todo_status_label((Todo_Status)i);
        Rectangle row = {box.x + 1, y + 1 + j * row_h, box.width - 2, row_h};
        bool selected = assignment ? todo_editor.assigned == id : todo_editor.status == (Todo_Status)i;
        bool hover = control_hover(row, accept);
        if (hover || selected) DrawRectangleRec(row, hover ? clanker_gruber.hover : clanker_gruber.selected);
        fitted_label(text, (int)row.x + 8, (int)row.y + row_h / 2, (int)row.width - 16,
                     SMALL_TEXT_SIZE, selected ? clanker_gruber.accent : clanker_gruber.text);
        if (click(hover)) {
            if (assignment) todo_editor.assigned = id;
            else todo_editor.status = (Todo_Status)i;
        }
    }
    if (accept && (ui_key_pressed(KEY_ESCAPE) || ui_mouse_pressed(MOUSE_BUTTON_LEFT)))
        todo_editor.assign_open = todo_editor.status_open = false;
}

static void submit_todo_editor(void) {
    bool create = !todo_editor.id;
    Todo_Change change = {.id = todo_editor.id, .parent_id = todo_editor.parent,
        .op = create ? TODO_CREATE : TODO_UPDATE,
        .assigned_to = todo_editor.assigned, .status = todo_editor.status,
        .set_assignment = create || todo_editor.assigned != todo_editor.original.assigned_to,
        .set_status = create || todo_editor.status != todo_editor.original.status};
    if (create || strcmp(todo_editor.title, todo_editor.original.title)) change.title = todo_editor.title;
    if (create || strcmp(todo_editor.description, todo_editor.original.description)) change.description = todo_editor.description;
    if (change.op == TODO_UPDATE && !change.title && !change.description && !change.set_assignment && !change.set_status)
        todo_editor.mode = TODO_DIALOG_NONE;
    else queue_todo(todo_editor.ns, change, true);
}

static void draw_todo_delete(int bottom, bool accept, const Todo_Tree *tree, const Todo *task) {
    size_t descendants = 0;
    for (const Todo *child = task && task->child ? todo_next(tree, task, false) : NULL;
         child && child->depth > task->depth; child = todo_next(tree, child, false)) ++descendants;
    const char *warning = descendants ? TextFormat("This also deletes %zu descendant%s.", descendants,
        descendants == 1 ? "" : "s") : "This action cannot be undone.";
    Editor_Actions buttons = draw_editor_confirmation(bottom, accept, (Editor_Confirmation){
        .id = todo_editor.id, .heading = descendants ? "Delete to-do and subtasks?" : "Delete to-do?",
        .name = task ? task->title : todo_editor.original.title, .warning = warning,
        .error = todo_editor.delete_error, .button = "Delete to-do", .affects_subtree = descendants > 0, .ready = true});
    if (buttons.cancel) todo_editor.mode = TODO_DIALOG_FORM;
    else if (buttons.submit) queue_todo(todo_editor.ns, (Todo_Change){.op = TODO_DELETE, .id = todo_editor.id,
                                                                     .recursive = descendants > 0}, true);
}

static void draw_todo_description(Rectangle area, bool controls) {
    multiline_editor_field(&todo_editor.description_edit,
        (Text_Buffer){.fixed = todo_editor.description, .capacity = sizeof todo_editor.description},
        "Task details", area, controls, true);
}

static void draw_todo_editor(int bottom, bool accept) {
    const Todo_Tree *tree = agent_namespaces_todos(manager, todo_editor.ns);
    const Todo *task = todo_find(tree, todo_editor.id);
    if (todo_editor.mode == TODO_DIALOG_DELETE) {
        draw_todo_delete(bottom, accept, tree, task);
        return;
    }
    float scale = editor_dialog_scale(bottom);
    const Todo *parent = todo_find(tree, todo_editor.parent);
    bool edit = todo_editor.id != 0, progress = task && task->child;
    bool open = todo_editor.assign_open || todo_editor.status_open, controls = accept && !open;
    if (controls && ui_key_pressed(KEY_ESCAPE)) { todo_editor.mode = TODO_DIALOG_NONE; return; }
    int parent_space = todo_editor.parent ? 24 : 0;
    int width = clamp(ui(540), 1, GetScreenWidth() - 2 * chat_margin);
    int body = dialog_pixels(310 + parent_space + (progress ? 34 : 0), scale);
    int height = body + editor_footer_height(bottom);
    int x = (GetScreenWidth() - width) / 2, y = (bottom - height) / 2;
    int pad = dialog_pixels(16, scale), left = x + pad, inner = width - 2 * pad;
    int form_y = y + dialog_pixels(parent_space, scale);
    Rectangle dialog = {x, y, width, height};
    draw_dialog_frame(dialog, bottom);
    draw_dialog_heading(edit ? "Edit to-do" : todo_editor.parent ? "Add sub-to-do" : "Add to-do",
                      todo_editor.id, left, inner, y + dialog_pixels(24, scale));
    if (todo_editor.parent)
        fitted_label(TextFormat("Parent: #%" PRIu32 "  %s", todo_editor.parent, parent ? parent->title : ""),
                     left, y + dialog_pixels(49, scale), inner, SMALL_TEXT_SIZE, clanker_gruber.muted);

    label("Title", left, form_y + dialog_pixels(56, scale), SMALL_TEXT_SIZE, clanker_gruber.muted);
    Rectangle title = {left, form_y + dialog_pixels(69, scale), inner, dialog_pixels(34, scale)};
    editor_field(&todo_editor.title_edit, todo_editor.title, sizeof todo_editor.title, "Task title", title, controls, controls, true);
    fitted_label("Description (optional, Shift+Enter for a new line)", left, form_y + dialog_pixels(119, scale),
                 inner, SMALL_TEXT_SIZE, clanker_gruber.muted);
    draw_todo_description((Rectangle){left, form_y + dialog_pixels(132, scale), inner, dialog_pixels(95, scale)}, controls);

    int gap = dialog_pixels(12, scale), select_w = (inner - gap) / 2;
    Rectangle assignment = {left, form_y + dialog_pixels(255, scale), select_w, dialog_pixels(30, scale)};
    Rectangle state = {left + select_w + gap, assignment.y, inner - select_w - gap, assignment.height};
    int label_y = form_y + dialog_pixels(242, scale);
    fitted_label("Assigned agent", left, label_y, select_w, SMALL_TEXT_SIZE, clanker_gruber.muted);
    fitted_label("Status", (int)state.x, label_y, (int)state.width, SMALL_TEXT_SIZE, clanker_gruber.muted);
    const Agent_Summary *agent = project_agent(todo_editor.ns, todo_editor.assigned);
    bool open_assignment = select_box(assignment, agent ? agent->name : "Unassigned",
                                      controls, todo_editor.assign_open);
    bool open_status = select_box(state, todo_status_label(todo_editor.status), controls, todo_editor.status_open);
    if (progress) {
        int cy = form_y + dialog_pixels(303, scale);
        const char *count = TextFormat("%u/%u completed", task->completed, task->leaves);
        int count_w = text_width(count, SMALL_TEXT_SIZE);
        fitted_label("Sub-to-dos", left, cy, inner - count_w - gap, SMALL_TEXT_SIZE, clanker_gruber.muted);
        label(count, left + inner - count_w, cy, SMALL_TEXT_SIZE, clanker_gruber.muted);
        int bar_y = form_y + dialog_pixels(316, scale);
        DrawRectangle(left, bar_y, inner, 3, tool_rule);
        DrawRectangle(left, bar_y, inner * (int)task->completed / (int)task->leaves, 3, green_color);
    }

    Editor_Actions buttons = draw_editor_footer(dialog, bottom, edit ? "Save Changes" : "Add",
                                                BUTTON_PRIMARY, edit ? "Delete" : NULL, controls, true);
    if (todo_editor.error[0])
        fitted_label(todo_editor.error, left, y + body - SMALL_TEXT_SIZE / 2, inner, SMALL_TEXT_SIZE, error_color);

    if (buttons.remove) {
        todo_editor.delete_error[0] = '\0';
        todo_editor.mode = TODO_DIALOG_DELETE;
    } else if (buttons.cancel) todo_editor.mode = TODO_DIALOG_NONE;
    else if (buttons.submit || (controls && todo_editor.title_edit.focused && ui_enter_pressed())) submit_todo_editor();
    if (todo_editor.assign_open) todo_dropdown(assignment, bottom, accept, true);
    if (todo_editor.status_open) todo_dropdown(state, bottom, accept, false);
    if (open_assignment || open_status) {
        todo_editor.assign_open = open_assignment;
        todo_editor.status_open = open_status;
        todo_editor.scroll = 0;
    }
}

static void draw_chat(int workspace_bottom, const FilePathList *dropped) {
    Rectangle toggle = sidebar_toggle();
    bool toggled = !chat_modal_open() && click(CheckCollisionPointRec(ui_mouse_position(), toggle));
    bool draft_was_focused = draft_edit.focused;
    if (toggled) {
        sidebar_open = !sidebar_open;
        layout_chat();
    }
    Agent_Tooltip tip = draw_sidebar(workspace_bottom, !chat_modal_open());
    bool modal = chat_modal_open(), showing_question = view.question.id != 0;
    int context_bottom = workspace_bottom - chat_margin;
    int panel_bottom = context_bottom - (view.id ? CONTEXT_SIZE + COMPOSER_GAP : 0);
    bool draft_enabled = view.id && !action_pending();
    const Agent_Summary *agent = selected_agent();
    Text_Layout *layout = &composer_layout;
    layout->rect.x = chat_margin + COMPOSER_ICON_WIDTH;
    // A click on the sidebar or transcript removes focus from the composer. Text typed after it
    // goes back to the composer: no other text field is open outside a modal.
    if (!modal && !action_pending() && chat_input_typed()) {
        if (!showing_question) draft_edit.focused |= draft_enabled;
        // With choices, an unfocused answer field means keyboard choice selection (Space toggles).
        else if (view.question.items[question_page].freeform && !view.question.items[question_page].count)
            question_edit.focused = true;
    }
    Editor preview = draft_edit;
    Editor *editor = modal ? &preview : &draft_edit;
    int meta_bottom;
    if (showing_question) {
        meta_bottom = draw_question(panel_bottom, !modal && !action_pending());
    } else {
        int field_width = chat_width - (view.id ? 4 : 2) * COMPOSER_ICON_WIDTH;
        editor_update(&editing, editor, (Text_Buffer){.grow = &draft}, layout, panel_bottom, field_width,
                     draft_enabled && !modal, true, dropped);
        if (toggled) draft_edit.focused = draft_was_focused;
        meta_bottom = (int)layout->rect.y - COMPOSER_GAP;
    }
    int meta_top = prompt_metadata(meta_bottom, agent, false);
    const char *status = chat_status();
    Provider_Error error = cached_provider_error(status == view.status || status == action_status ? status : NULL);
    int status_height = error.summary ? layout_provider_error(error, agent, 0, false, false) : status ? editing.line_height : 0;
    int status_y = meta_top - ui(STATUS_GAP) - status_height;
    Job_Panel_Layout jobs = {0};
    int jobs_bottom = status_y - ui(BUBBLE_GAP);
    measure_job_panel(&jobs, jobs_bottom, workspace_bottom);
    int transcript_bottom = jobs.count ? jobs_bottom - jobs.header_height - jobs.body_height : status_y;
    draw_transcript(chat_margin, transcript_bottom);
    draw_job_panel(&jobs, jobs_bottom, !modal && !action_pending());
    if (error.summary) layout_provider_error(error, agent, status_y, true, !modal);
    else if (status) draw_status(status_y, status);
    prompt_metadata(meta_bottom, agent, true);
    if (view.id) draw_context(context_bottom - CONTEXT_SIZE / 2, agent);
    if (!showing_question) draw_composer(editor, layout, agent, draft_enabled, modal, draft_was_focused);
    draw_burger(toggle, !modal);
    if ((tip.agent || tip.text || tip.task) && !modal) draw_agent_tooltip(tip, workspace_bottom);
}

static void paint(float delta_seconds, bool take_drop);
static void run_actions(double now);

static void update(float delta_seconds) {
    ++ui_frame;
    chat_input_begin_frame();
    if (!tried_manager) {
        tried_manager = true;
        if (!manager) manager = agent_namespaces_open(chat_resources);
        chat_settings_load(&settings);
        if (!manager) registry_notice = "Could not initialize the agent registry. See the terminal.";
    }
    if (manager) agent_namespaces_tick(manager);
    track_draft(GetTime());
    report_write_error();
    chat_settings_poll(&settings);
    poll_voice();
    if (!load_chat_fonts()) return;
    if (chat_file_poll()) {
        const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
        for (size_t i = 0; i < transcript_rows.count; ++i) {
            if (rows[i].kind != TRANSCRIPT_FILES) continue;
            if (rows[i].byte < transcript_dirty_at) transcript_dirty_at = rows[i].byte;
            break;
        }
    }
    paint(delta_seconds, true);
    if (!manager) return;
    // Input of this frame changed state after parts of the frame were drawn, and actions run
    // after the draw. Paint again with input off so that the result shows on this frame.
    bool acted = todo_action.ns || job_action.job || queued.command;
    double now = GetTime();
    run_actions(now);
    if (acted || chat_input_had_input()) {
        chat_input_suppress(true);
        paint(0, false);
        chat_input_suppress(false);
    }
}

static void paint(float delta_seconds, bool take_drop) {
    int bottom = GetScreenHeight() - host_bottom_inset;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, clanker_gruber.bg);
    editing.animation_step = delta_seconds * CONTROL_FADE_RATE;
    editing.over_field = over_message = over_control = false;
    text_tooltip = (Rectangle){0};
    sidebar_drag_took_escape = false;
    layout_chat();
    bool editor_was_open = agent_editor.open, settings_was_open = settings_view.open, picker_was_open = folder_picker.path != NULL;
    // Consume this frame's drop even if it missed the composer.
    bool has_drop = take_drop && IsFileDropped();
    FilePathList dropped = has_drop ? LoadDroppedFiles() : (FilePathList){0};
    bool file_was_enlarged = enlarged_file[0] != 0;
    bool project_editor_was_open = project_editor.id != 0;
    bool job_confirm_was_open = job_confirm.job != 0;
    bool todo_editor_was_open = todo_editor.mode != TODO_DIALOG_NONE;
    draw_chat(bottom, has_drop ? &dropped : NULL);
    if (has_drop) UnloadDroppedFiles(dropped);
    if (file_was_enlarged || chat_modal_open()) over_control = over_message = editing.over_field = false;
    if (file_was_enlarged) {
        draw_enlarged_file(bottom);
    } else if (todo_editor.mode) {
        draw_todo_editor(bottom, todo_editor_was_open);
    } else if (job_confirm.job) {
        draw_job_confirmation(bottom, job_confirm_was_open);
    } else if (project_editor.id) {
        draw_project_editor(bottom, project_editor_was_open);
    } else if (settings_view.open) {
        draw_settings(bottom, settings_was_open);
    } else if (folder_picker.path) {
        draw_folder_picker(bottom, picker_was_open);
    } else if (agent_editor.open) {
        draw_editor(bottom, editor_was_open);
    }
    while (GetCharPressed()) {}
    SetMouseCursor(editing.over_field ? MOUSE_CURSOR_IBEAM :
                   over_message || over_control ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
}

static void run_actions(double now) {
    if (todo_action.ns) {
        const char *error = agent_namespaces_todo_change(manager, todo_action.ns, &todo_action.change);
        if (todo_action.from_dialog) {
            if (error && todo_action.change.op == TODO_DELETE)
                snprintf(todo_editor.delete_error, sizeof todo_editor.delete_error, "%s", error);
            else if (error) snprintf(todo_editor.error, sizeof todo_editor.error, "%s", error);
            else todo_editor.mode = TODO_DIALOG_NONE;
        } else if (error) {
            snprintf(action_status, sizeof action_status, "%s", error);
            notice = action_status;
        }
        todo_action.ns = 0;
    }
    if (job_action.job) {
        const char *error = agent_namespaces_background_action(manager, job_action.ns, job_action.agent,
                                                               job_action.job, job_action.stop);
        if (error) {
            snprintf(action_status, sizeof action_status, "%s", error);
            notice = action_status;
        }
        job_action.job = 0;
    }
    if (queued.command != 0) {
        refresh_registry(queued, now);
        prune_job_panels();
        queued.command = 0;
    } else if (now >= next_refresh) {
        refresh_registry((Agent_Request){.command = AGENT_GET, .id = AGENT_SELECTED_ID}, now);
        prune_job_panels();
    }
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {
        .abi = CLANKER_ABI, .update = update,
        .reload_state = reload_state, .adopt_state = adopt_state, .release_state = release_state,
    };
    return &module;
}
