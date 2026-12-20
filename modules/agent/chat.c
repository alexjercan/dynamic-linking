#define _POSIX_C_SOURCE 200809L

#include "../../src/module.h"
#include "../../src/ui.h"
#include "agent_background.h"
#include "agent_manager.h"
#include "agent_protocol.h"
#include "agent_todo.h"
#include "chat.h"
#include "chat_file.h"
#include "chat_markdown.h"
#include "chat_tool.h"
#include "chat_video.h"
#include "connections.h"
#include "model_catalog.h"
#include "platform.h"
#include "voice_capture.h"

#include <inttypes.h>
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
#define FOLDER_MENU_WIDTH 220
#define FOLDER_MENU_ROW_HEIGHT 30
#define FOLDER_MENU_SEPARATOR 7
#define FOLDER_CONFIRM_WIDTH 530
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
#define FIELD_HEIGHT 43
#define DIALOG_WIDTH 450
#define DIALOG_PADDING 18
#define DIALOG_LABEL_SIZE SMALL_TEXT_SIZE
#define DIALOG_ROW_HEIGHT 42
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
#define PROMPT_MAX_ROWS 5
#define FIELD_PADDING 4
#define CONTROL_FADE_RATE 12.0f
#define CARET_PERIOD 1.0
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
    long double seconds;
    Agent_Tool_State state;
    bool expanded, observed;
} Tool_Group;

typedef struct {
    size_t byte, end, glyph_at, glyph_count, tool_at, tool_len;
    int y, height, markdown_rows;
    enum { TRANSCRIPT_TEXT, TRANSCRIPT_GROUP, TRANSCRIPT_TOOL, TRANSCRIPT_BACKGROUND, TRANSCRIPT_FILES } kind;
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
static Aids_Array transcript_glyphs = {.item_size = sizeof(Markdown_Glyph)};
static Aids_String_Builder transcript_tool_text = {.items.item_size = 1};
static int transcript_layout_width, transcript_height;
static const char *registry_notice;
static const char *notice;
static const char text_limit_notice[] = "Text field is full.";
static const char text_memory_notice[] = "Could not allocate text field memory.";
static char action_status[AGENT_STATUS_CAP];
static double next_refresh;
static Agent_Request queued;
static Voice_Capture voice;
static Voice_Settings voice_settings;
static bool voice_settings_read;
static uint32_t voice_question_id, voice_question_page;
static char voice_notice[AGENT_STATUS_CAP];

static Aids_String_Builder draft;
static uint64_t editor_text_revision;
static void free_composer_layouts(void);

typedef struct {
    char *fixed;
    size_t capacity;
    Aids_String_Builder *grow;
} Text_Buffer;

static const char *builder_text(const Aids_String_Builder *text) {
    return text->items.count ? (const char *)text->items.items : "";
}

static Aids_String_Slice builder_slice(const Aids_String_Builder *text) {
    return aids_string_slice_from_parts((const unsigned char *)builder_text(text),
                                        text->items.count ? text->items.count - 1 : 0);
}

static const char *buffer_text(Text_Buffer field) {
    return field.grow ? builder_text(field.grow) : field.fixed;
}

static void clear_editor_text(Aids_String_Builder *text) {
    if (text->items.count) {
        text->items.items[0] = '\0';
        text->items.count = 1;
        ++editor_text_revision;
    }
}

/* Unlike append, a failed reserve must leave the old text intact. */
static bool reserve_editor_array(Aids_Array *array, size_t count, size_t item_size) {
    if (count <= array->capacity) return true;
    const size_t max = SIZE_MAX / item_size;
    if (count > max) return false;
    size_t cap = array->capacity ? array->capacity : 16;
    while (cap < count) cap = cap > max / 2 ? count : cap * 2;
    void *bytes = realloc(array->items, cap * item_size);
    if (!bytes) return false;
    array->items = bytes;
    array->item_size = item_size;
    array->capacity = cap;
    return true;
}
typedef struct {
    size_t caret, anchor;
    int top, left, columns;
    bool focused, dragging, row_end;
    float highlight;
    double blink_start;
} Editor;

static Editor draft_edit = {.focused = true};
static Editor question_edit;
static struct {
    bool open, confirm_delete, auto_claim_todos;
    uint32_t id, namespace_id;
    size_t harness, model, thinking, menu_cursor;
    enum { NO_MENU, HARNESS_MENU, MODEL_MENU } menu;
    char name[AGENT_NAME_CAP];
    char compact_threshold[COMPACT_THRESHOLD_TEXT_CAP];
    char existing_model[AGENT_MODEL_CAP];
    size_t existing_harness;
    Editor name_edit, threshold_edit;
} agent_editor;
static Connections connections;
static bool settings_open;
static enum { SETTINGS_HEALTH, SETTINGS_DICTATION, SETTINGS_MODELS } settings_page;
static int settings_scroll, settings_overview_scroll;
static int settings_card_focus;
static Voice_Microphone_Check microphone_check;
static Voice_Validation speech_check;
static struct {
    Voice_Settings draft;
    Editor fields[3];
    const char *save_error;
} voice_editor;
static Model_Catalog model_catalog;
static const char *model_catalog_error;
static struct {
    Model_Harness harness;
    Catalog_Model draft;
    Editor id_edit, label_edit;
    const char *error;
} model_editor;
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
    uint32_t menu, confirm;
    Rectangle anchor;
    size_t running;
} folder_context;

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

typedef enum { TODO_DIALOG_NONE, TODO_DIALOG_EDIT, TODO_DIALOG_ASSIGN, TODO_DIALOG_STATUS, TODO_DIALOG_DELETE } Todo_Dialog;
static struct {
    uint32_t ns, id;
    Rectangle anchor;
} todo_menu;
static struct {
    Todo_Dialog mode;
    uint32_t ns, id, parent, assigned;
    Todo_Status status;
    Todo original;
    bool assign_open, status_open;
    int scroll;
    Editor title_edit, description_edit;
    char title[TODO_TITLE_MAX + 1], description[TODO_DESCRIPTION_MAX + 1];
    char error[AGENT_STATUS_CAP];
} todo_editor;
static struct { uint32_t ns; Todo_Change change; bool from_dialog; } todo_action;

static bool chat_modal_open(void) {
    return agent_editor.open || settings_open || folder_picker.path || enlarged_file[0] ||
           folder_context.menu || folder_context.confirm || job_confirm.job || todo_menu.ns || todo_editor.mode;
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
static int chat_width, chat_margin, line_height, cell_width;
static int sidebar_width;
static float animation_step;
static bool over_field, over_message, over_control;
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
    line_height = BASE_LINE_HEIGHT;
    cell_width = chat_cell_advance(chat_fonts[CHAT_TEXT_SIZE]);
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

void clanker_chat_shutdown(void) {
    if (shut_down) return;
    shut_down = true;
    connections_destroy(&connections);
    voice_microphone_stop(&microphone_check, true);
    voice_transcription_cancel(&speech_check.request);
    close_enlarged_file();
    chat_file_clear();
    aids_array_free(&file_states);
    aids_array_free(&file_scroll_areas);
    voice_cancel(&voice);
    close_folder_picker();
    agent_namespaces_destroy(manager);
    aids_string_builder_free(&history_delta);
    aids_string_builder_free(&transcript);
    aids_string_builder_free(&draft);
    free_composer_layouts();
    for (size_t i = 0; i < COUNT_OF(question_answers); ++i) aids_string_builder_free(&question_answers[i].text);
    aids_array_free(&transcript_rows);
    aids_array_free(&group_overrides);
    aids_array_free(&job_panels);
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

static void accept_reply(const Agent_Request *request, const Agent_Reply *reply, double now) {
    bool switched = reply->id != view.id || reply->namespace_id != view.namespace_id;
    if (switched || strcmp(reply->status, view.status) != 0) provider_error_expanded = false;
    if (voice_active(&voice) && (switched || reply->question.id != view.question.id)) {
        voice_cancel(&voice);
        notice = "Dictation stopped because the active text field changed.";
    }
    if (switched) {
        message_selection = (Message_Selection){0};
        question_draft_id = 0;
        all_tools_open = false;
        tool_override = 0;
        group_overrides.count = 0;
        copied_message.until = 0;
        file_states.count = file_scroll_areas.count = 0;
        close_enlarged_file();
        chat_file_invalidate();
        follow_transcript();
        clear_editor_text(&draft);
    }
    if (switched || (reply->ok && (request->command == AGENT_PROMPT || request->command == AGENT_COMPACT ||
            request->command == AGENT_ANSWER || request->command == AGENT_DISMISS_QUESTION))) {
        draft_edit = (Editor){.focused = true, .blink_start = now};
    }
    if (reply->ok && closes_editor(request->command)) {
        agent_editor.open = false;
        draft_edit.focused = true;
        draft_edit.blink_start = now;
    }
    if (reply->ok && (request->command == AGENT_PROMPT || request->command == AGENT_COMPACT)) {
        clear_editor_text(&draft);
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
    next_refresh = now + REFRESH_SECONDS;
    if (!agent_namespaces_request(manager, &request, &reply, &history_delta)) {
        registry_notice = "Could not read agent history.";
    } else if (!update_transcript(&reply)) {
        registry_notice = "Could not allocate chat transcript.";
    } else {
        registry_notice = NULL;
        accept_reply(&request, &reply, now);
        return;
    }
    if (is_action(&request)) {
        // The command already ran. Do not retry it on snapshot failure.
        notice = reply.ok ? "Action applied, but chat history could not be displayed." : NULL;
        if (!reply.ok) {
            snprintf(action_status, sizeof action_status, "%s", reply.status);
            notice = action_status;
        }
        if (reply.ok && (request.command == AGENT_PROMPT || request.command == AGENT_COMPACT)) clear_editor_text(&draft);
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

static float approach(float value, float target) {
    float distance = target - value;
    if (distance > animation_step) return value + animation_step;
    if (distance < -animation_step) return value - animation_step;
    return target;
}

static int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

static size_t next_char(const char *text, size_t pos) {
    if (!text[pos]) return pos;
    int bytes;
    GetCodepointNext(text + pos, &bytes);
    return pos + (size_t)bytes;
}

static size_t prev_char(const char *text, size_t pos) {
    if (pos > 0) {
        do { --pos; } while (pos > 0 && ((unsigned char)text[pos] & 0xc0) == 0x80);
    }
    return pos;
}

enum Word_Class { SPACE, WORD, PUNCTUATION };

static enum Word_Class word_class(const char *text, size_t pos) {
    int bytes;
    int cp = GetCodepointNext(text + pos, &bytes);
    if (cp == ' ' || cp == '\n' || cp == '\t' || cp == 0xa0 ||
        (cp >= 0x2000 && cp <= 0x200a)) return SPACE;
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
        (cp >= '0' && cp <= '9') || cp == '_' || cp >= 0x80) return WORD;
    return PUNCTUATION;
}

static size_t word_left(const char *text, size_t pos) {
    while (pos && word_class(text, prev_char(text, pos)) == SPACE) pos = prev_char(text, pos);
    if (pos) {
        enum Word_Class kind = word_class(text, prev_char(text, pos));
        do { pos = prev_char(text, pos); }
        while (pos && word_class(text, prev_char(text, pos)) == kind);
    }
    return pos;
}

static size_t word_right(const char *text, size_t pos) {
    if (text[pos]) {
        enum Word_Class kind = word_class(text, pos);
        while (text[pos] && word_class(text, pos) == kind) pos = next_char(text, pos);
        while (text[pos] && word_class(text, pos) == SPACE) pos = next_char(text, pos);
    }
    return pos;
}

static size_t selection_start(const Editor *e) { return e->caret < e->anchor ? e->caret : e->anchor; }
static size_t selection_end(const Editor *e) { return e->caret > e->anchor ? e->caret : e->anchor; }

static bool replace_selection(Editor *e, Text_Buffer field, Aids_String_Slice insert) {
    size_t start = selection_start(e), end = selection_end(e);
    size_t length = field.grow ? builder_slice(field.grow).len : strlen(field.fixed);
    size_t remaining = length - (end - start);
    char *text = field.fixed;
    if (field.grow) {
        Aids_Array *bytes = &field.grow->items;
        if (insert.len >= SIZE_MAX - remaining ||
            !reserve_editor_array(bytes, remaining + insert.len + 1, sizeof(char))) {
            notice = text_memory_notice;
            return false;
        }
        text = (char *)bytes->items;
        if (!bytes->count) text[0] = '\0';
        bytes->count = remaining + insert.len + 1;
        ++editor_text_revision;
    } else if (insert.len >= field.capacity - remaining) {
        notice = text_limit_notice;
        return false;
    }
    if (notice == text_limit_notice || notice == text_memory_notice) notice = NULL;
    memmove(text + start + insert.len, text + end, length - end + 1);
    if (insert.len) memcpy(text + start, insert.str, insert.len);
    e->caret = e->anchor = start + insert.len;
    e->row_end = false;
    return true;
}

static bool insert_file_paths(Editor *editor, Text_Buffer field, const FilePathList *files) {
    if (!files || !files->count) return false;
    Aids_String_Builder paths = {.items.item_size = 1};
    const char *text = buffer_text(field);
    size_t start = selection_start(editor), end = selection_end(editor);
    char separator = files->count == 1 ? ' ' : '\n';
    bool ok = true;
    if (start && !strchr(" \t\r\n", text[start - 1]))
        ok = aids_string_builder_appendc(&paths, separator) == AIDS_OK;
    for (unsigned int i = 0; ok && i < files->count; ++i) {
        if (i) ok = aids_string_builder_appendc(&paths, separator) == AIDS_OK;
        if (ok) ok = aids_string_builder_append_slice(&paths, aids_string_slice_from_cstr(files->paths[i])) == AIDS_OK;
    }
    if (ok && text[end] && !strchr(" \t\r\n", text[end]))
        ok = aids_string_builder_appendc(&paths, separator) == AIDS_OK;
    bool inserted = false;
    if (ok) inserted = replace_selection(editor, field, aids_string_slice_from_parts(paths.items.items, paths.items.count));
    else notice = text_memory_notice;
    aids_string_builder_free(&paths);
    return inserted;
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
            clear_editor_text(&question_answers[i].text);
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
    const char *before = buffer_text(field);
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
    bool inserted = replace_selection(&append, field, (Aids_String_Slice){normalized, len + separator});
    free(normalized);
    if (inserted && editor && editor->caret == tail && editor->anchor == tail) {
        editor->caret = editor->anchor = append.caret;
        editor->row_end = false;
        editor->columns = 0; // Reveal the new end on the next layout.
    }
    return inserted;
}

static bool dictation_shortcut_pressed(void) {
    return (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_R);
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
    if (!unavailable) unavailable = voice_service_unavailable(&voice_settings);
    if (unavailable) {
        notice = unavailable;
        return;
    }
    int result = voice_start(&voice, &voice_settings);
    if (result) {
        snprintf(voice_notice, sizeof voice_notice, "Could not start %s: %s", VOICE_CAPTURE_COMMAND, strerror(result));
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

static void paste(Editor *e, Text_Buffer field, bool multiline) {
    const char *clipboard = GetClipboardText();
    if (!clipboard || !*clipboard) return;
    // Normalization never increases the byte count.
    unsigned char *buffer = malloc(strlen(clipboard));
    if (!buffer) {
        notice = text_memory_notice;
        return;
    }
    size_t length = 0;
    for (const char *p = clipboard; *p;) {
        int bytes;
        int cp = GetCodepointNext(p, &bytes);
        if (cp == '\r' || cp == '\n' || cp == '\t') {
            buffer[length++] = multiline && cp != '\t' ? '\n' : ' ';
            if (cp == '\r' && p[1] == '\n') ++p;
        } else if (cp >= 32 && cp != 127 && (cp != '?' || *p == '?')) {
            memcpy(buffer + length, p, (size_t)bytes);
            length += (size_t)bytes;
        }
        p += bytes;
    }
    if (length) replace_selection(e, field, (Aids_String_Slice){buffer, length});
    free(buffer);
}

typedef struct { size_t start, end; } Text_Row;
typedef struct {
    Aids_Array storage;
    Text_Row *rows;
    const Aids_String_Builder *source;
    uint64_t revision;
    int count, columns, visible, max_visible;
    Rectangle rect;
} Text_Layout;

static Text_Layout composer_layout, question_input_layout;

static bool reflow_field(Text_Layout *l, const char *text, bool multiline) {
    size_t start = 0, end = 0;
    l->count = 0;
    for (size_t col = 0;;) {
        if (!text[end] || text[end] == '\n' || (multiline && col == (size_t)l->columns)) {
            if (l->count == INT_MAX || !reserve_editor_array(&l->storage, (size_t)l->count + 1, sizeof(Text_Row))) {
                static Text_Row empty;
                l->rows = &empty;
                l->count = 1;
                notice = text_memory_notice;
                return false;
            }
            l->rows = (Text_Row *)l->storage.items;
            l->rows[l->count++] = (Text_Row){start, end};
            if (!text[end]) break;
            if (text[end] == '\n') ++end;
            start = end;
            col = 0;
        } else {
            end = next_char(text, end);
            ++col;
        }
    }
    return true;
}

static bool layout_field(Text_Layout *l, const char *text, int y, int width, bool multiline,
                         const Aids_String_Builder *source) {
    int columns = clamp((width - 2 * FIELD_PADDING - 2) / cell_width, 1, INT_MAX);
    bool cached = multiline && source && l->source == source && l->revision == editor_text_revision &&
                  columns == l->columns;
    l->columns = columns;
    bool ok = cached || reflow_field(l, text, multiline);
    l->source = ok && multiline ? source : NULL;
    l->revision = editor_text_revision;
    int max_rows = l->max_visible ? l->max_visible : PROMPT_MAX_ROWS;
    l->visible = clamp(l->count, 1, multiline ? max_rows : 1);
    int height = (l->rect.height > 0 && !multiline ? (int)l->rect.height : FIELD_HEIGHT) +
                 (l->visible - 1) * line_height;
    l->rect.y = multiline ? y - height : y;
    l->rect.width = width;
    l->rect.height = height;
    return ok;
}

static void free_field_layout(Text_Layout *layout) {
    aids_array_free(&layout->storage);
    *layout = (Text_Layout){0};
}

static void free_composer_layouts(void) {
    free_field_layout(&composer_layout);
    free_field_layout(&question_input_layout);
}

static int caret_row(const Text_Layout *l, const Editor *e) {
    // A soft wrap shares one byte offset between the end of one row and the next start.
    int lo = 0, hi = l->count - 1;
    while (lo < hi) {
        int mid = lo + (hi - lo + 1) / 2;
        if (l->rows[mid].start <= e->caret) lo = mid;
        else hi = mid - 1;
    }
    if (e->row_end && lo > 0 && l->rows[lo - 1].end == e->caret) --lo;
    return lo;
}

static int column_at(const char *text, size_t start, size_t end) {
    int col = 0;
    for (; start < end; start = next_char(text, start)) ++col;
    return col;
}

static void point_caret(Editor *e, const char *text, Text_Row row, int col) {
    e->caret = row.start;
    for (int i = 0; i < col && e->caret < row.end; ++i) e->caret = next_char(text, e->caret);
    e->row_end = e->caret == row.end;
}

static bool shift_down(void) { return IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT); }
static bool key_step(int key) { return IsKeyPressed(key) || IsKeyPressedRepeat(key); }

static bool edit_keys(Editor *e, Text_Buffer field, const Text_Layout *l, bool multiline) {
    const char *text = buffer_text(field);
    bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool shift = shift_down(), changed = true;
    size_t start = selection_start(e), end = selection_end(e);
    int row = caret_row(l, e);
    if (ctrl && IsKeyPressed(KEY_A)) {
        e->anchor = 0;
        e->caret = strlen(text);
        e->row_end = false;
    } else if (ctrl && (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_X))) {
        if (start != end) {
            Aids_String_Slice slice = aids_string_slice_from_parts((const unsigned char *)text + start, end - start);
            char *selection;
            if (aids_string_slice_to_cstr(&slice, &selection) == AIDS_OK) {
                SetClipboardText(selection);
                free(selection);
                if (IsKeyPressed(KEY_X)) replace_selection(e, field, (Aids_String_Slice){0});
                else changed = false;
            } else notice = text_memory_notice;
        }
    } else if (ctrl && IsKeyPressed(KEY_V)) {
        paste(e, field, multiline);
    } else if (key_step(KEY_LEFT) || key_step(KEY_RIGHT)) {
        bool left = key_step(KEY_LEFT);
        if (!shift && start != end) e->caret = left ? start : end;
        else if (left) e->caret = ctrl ? word_left(text, e->caret) : prev_char(text, e->caret);
        else e->caret = ctrl ? word_right(text, e->caret) : next_char(text, e->caret);
        e->row_end = false;
        if (!shift) e->anchor = e->caret;
    } else if (key_step(KEY_HOME) || key_step(KEY_END) ||
               (multiline && (key_step(KEY_UP) || key_step(KEY_DOWN)))) {
        if (key_step(KEY_HOME)) {
            e->caret = ctrl ? 0 : l->rows[row].start;
            e->row_end = false;
        } else if (key_step(KEY_END)) {
            e->caret = ctrl ? strlen(text) : l->rows[row].end;
            e->row_end = true;
        } else {
            int col = column_at(text, l->rows[row].start, e->caret);
            int target = clamp(row + (key_step(KEY_UP) ? -1 : 1), 0, l->count - 1);
            if (target != row) point_caret(e, text, l->rows[target], col);
        }
        if (!shift) e->anchor = e->caret;
    } else if (key_step(KEY_BACKSPACE) || key_step(KEY_DELETE)) {
        if (start == end) {
            if (key_step(KEY_BACKSPACE)) e->anchor = ctrl ? word_left(text, start) : prev_char(text, start);
            else e->anchor = ctrl ? word_right(text, end) : next_char(text, end);
        }
        replace_selection(e, field, (Aids_String_Slice){0});
    } else if (multiline && shift && (key_step(KEY_ENTER) || key_step(KEY_KP_ENTER))) {
        unsigned char newline = '\n';
        replace_selection(e, field, (Aids_String_Slice){&newline, 1});
    } else {
        changed = false;
    }
    for (int cp = GetCharPressed(); cp; cp = GetCharPressed()) {
        if (ctrl || cp < 32 || cp == 127) continue;
        int bytes;
        const char *utf8 = CodepointToUTF8(cp, &bytes);
        changed |= replace_selection(e, field, (Aids_String_Slice){
            (unsigned char *)utf8, (size_t)bytes});
    }
    return changed;
}

static void update_field(Editor *e, Text_Buffer field, Text_Layout *l,
                         int y, int width, bool enabled, bool multiline, const FilePathList *dropped) {
    const char *text = buffer_text(field);
    if (!layout_field(l, text, y, width, multiline, field.grow)) {
        e->top = e->left = 0;
        return;
    }
    Vector2 mouse = GetMousePosition();
    bool hover = enabled && CheckCollisionPointRec(mouse, l->rect);
    bool pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (pressed) e->focused = e->dragging = hover;
    if (!enabled || !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) e->dragging = false;
    int old_caret_row = caret_row(l, e);
    int max_top = l->count - l->visible;
    float wheel = hover && multiline ? GetMouseWheelMove() : 0;
    if (wheel) e->top += wheel > 0 ? -1 : 1;
    if (e->dragging && !pressed) {
        if (mouse.y < l->rect.y) --e->top;
        if (mouse.y >= l->rect.y + l->rect.height) ++e->top;
    }
    e->top = clamp(e->top, 0, max_top);
    bool reveal = e->columns != l->columns;
    e->columns = l->columns;
    if (e->dragging) {
        e->blink_start = GetTime();
        float x = mouse.x - l->rect.x - FIELD_PADDING;
        float y_in = mouse.y - l->rect.y -
                     (l->rect.height - (l->visible - 1) * line_height - line_height) / 2;
        int row = e->top + clamp((int)(y_in / line_height), 0, l->visible - 1);
        if (!multiline && !pressed) {
            if (x < 0 && e->left > 0) --e->left;
            if (x >= l->columns * cell_width) ++e->left;
        }
        int col = e->left + clamp((int)(x / cell_width + 0.5f), 0, l->columns);
        size_t before = e->caret;
        point_caret(e, text, l->rows[row], col);
        if (pressed && !shift_down()) e->anchor = e->caret;
        reveal |= pressed || before != e->caret;
    }
    bool changed = enabled && e->focused && edit_keys(e, field, l, multiline);
    if (hover && insert_file_paths(e, field, dropped)) {
        changed = true;
        e->focused = true;
        e->dragging = false;
    }
    if (changed) {
        text = buffer_text(field);
        if (!layout_field(l, text, y, width, multiline, field.grow)) {
            e->top = e->left = 0;
            return;
        }
        reveal = true;
    }
    int row = caret_row(l, e), col = column_at(text, l->rows[row].start, e->caret);
    if (reveal || row != old_caret_row) {
        if (row < e->top) e->top = row;
        if (row >= e->top + l->visible) e->top = row - l->visible + 1;
        e->blink_start = GetTime();
    }
    e->top = clamp(e->top, 0, l->count - l->visible);
    e->left = multiline ? 0 : clamp(e->left, clamp(col - l->columns, 0, col), col);
    e->highlight = approach(e->highlight, enabled && e->focused ? 1.0f : hover ? 0.45f : 0.0f);
    over_field = enabled && CheckCollisionPointRec(mouse, l->rect);
}

static void text_field(const Editor *e, const Text_Layout *l, const char *text,
                       const char *placeholder, bool enabled) {
    Rectangle r = l->rect;
    int first_height = (int)r.height - (l->visible - 1) * line_height;
    int x = (int)r.x + FIELD_PADDING, y = (int)r.y + (first_height - CHAT_TEXT_SIZE) / 2;
    BeginScissorMode(x, (int)r.y, (int)r.width - 2 * FIELD_PADDING, (int)r.height);
    if (!*text) draw_text(placeholder, x, y, enabled ? clanker_gruber.muted : clanker_gruber.disabled);
    size_t start = selection_start(e), end = selection_end(e);
    Color selection = ColorLerp(clanker_gruber.hover, clanker_gruber.selected, e->highlight);
    int cursor_row = caret_row(l, e);
    double elapsed = GetTime() - e->blink_start;
    bool show_caret = enabled && e->focused &&
        elapsed - (long)(elapsed / CARET_PERIOD) * CARET_PERIOD < CARET_PERIOD / 2;
    for (int row = e->top; row < e->top + l->visible; ++row, y += line_height) {
        Text_Row line = l->rows[row];
        int px = x - e->left * cell_width;
        for (size_t pos = line.start; pos < line.end; px += cell_width) {
            int bytes;
            int cp = GetCodepointNext(text + pos, &bytes);
            if (pos >= start && pos < end) DrawRectangle(px, y - 1, cell_width, line_height, selection);
            DrawTextCodepoint(chat_fonts[CHAT_TEXT_SIZE], cp, (Vector2){px, y}, CHAT_TEXT_SIZE,
                              enabled ? clanker_gruber.text : clanker_gruber.muted);
            pos += (size_t)bytes;
        }
        if (text[line.end] == '\n' && line.end >= start && line.end < end) {
            DrawRectangle(px, y - 1, cell_width, line_height, selection);
        }
        if (show_caret && row == cursor_row) {
            int col = column_at(text, line.start, e->caret) - e->left;
            DrawRectangle(x + col * cell_width, y - 1, ui(2), CHAT_TEXT_SIZE + 2, clanker_gruber.accent);
        }
    }
    EndScissorMode();
    if (l->count > l->visible) {
        float track = r.height - 4;
        float thumb = track * l->visible / l->count;
        if (thumb < ui(8)) thumb = ui(8);
        float offset = (track - thumb) * e->top / (l->count - l->visible);
        DrawRectangleRec((Rectangle){r.x + r.width - ui(4), r.y + 2 + offset, ui(2), thumb},
                         clanker_gruber.accent);
    }
}

typedef struct {
    Aids_String_Slice text, tool_name, preview;
    uint64_t tool_serial;
    Agent_Tool_State tool_state;
    bool user, queued, files, inline_preview, peer, peer_out, background;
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
    if (is_tool) start += sizeof AGENT_TRANSCRIPT_TOOL - 1;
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
    if (result.peer) {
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
    struct json_object *payload;
    const char *from, *to;
    Aids_String_Slice body;
} Peer_Display;

static const char *peer_field(struct json_object *payload, const char *key) {
    struct json_object *field = json_object_object_get(payload, key);
    return json_object_is_type(field, json_type_string) ? json_object_get_string(field) : NULL;
}

static Peer_Display peer_display(Chat_Message event) {
    Peer_Display peer = {0};
    char *text;
    if (aids_string_slice_to_cstr(&event.text, &text) != AIDS_OK) return peer;
    peer.payload = json_tokener_parse(text);
    free(text);
    peer.from = peer_field(peer.payload, AGENT_PEER_SENDER);
    peer.to = peer_field(peer.payload, AGENT_PEER_RECIPIENT);
    const char *body = peer_field(peer.payload, AGENT_PEER_TEXT);
    if (body) peer.body = aids_string_slice_from_cstr(body);
    return peer;
}

static size_t bubble_row(const char *text, size_t pos, size_t end, int columns) {
    for (int col = 0; col < columns && pos < end && text[pos] != '\n'; ++col) {
        pos = next_char(text, pos);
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
    Vector2 mouse = GetMousePosition();
    if (mouse.y < top || mouse.y >= bottom || !CheckCollisionPointRec(mouse, box)) return false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) copy_transcript_text(text);
    return true;
}

static int bubble_text_right(void) {
    return chat_margin + chat_width - ui(MESSAGE_COPY_SIZE + 2 * MESSAGE_COPY_INSET);
}

static int bubble_columns(void) {
    return clamp((bubble_text_right() - chat_margin - ui(BUBBLE_PADDING)) / cell_width, 1, INT_MAX);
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
    Vector2 mouse = GetMousePosition();
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(mouse, sidebar_toggle());
    if (chat_modal_open() || under_toggle || transcript_scroll.over_resume ||
        mouse.y < top || mouse.y >= bottom || !CheckCollisionPointRec(mouse, button)) return false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && copy_transcript_text(text)) {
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

static int layout_tool_details(Aids_String_Slice body, bool diff, int y, int top, int bottom, bool draw) {
    if (!body.len) return 0;
    const char *text = (const char *)body.str;
    int left = chat_margin + TOOL_ROW_PAD + TOOL_ICON_SLOT;
    int padding = TOOL_DETAILS_PAD;
    int width = chat_margin + chat_width - TOOL_ROW_PAD - left;
    int cell = cell_width;
    int gutter = diff ? (2 * TOOL_DIFF_NUMBER_CELLS + TOOL_DIFF_SIGN_CELLS) * cell : 0;
    if (width - 2 * padding - gutter < 8 * cell) gutter = 0;
    int columns = clamp((width - 2 * padding - gutter) / cell, 1, INT_MAX);
    int detail_line = SMALL_TEXT_SIZE + 4;
    int rows = 0;
    for (size_t pos = 0; pos < body.len; ++rows) {
        pos = bubble_row(text, pos, body.len, columns);
        if (pos < body.len && text[pos] == '\n') ++pos;
    }
    int height = rows * detail_line + 2 * padding;
    if (draw && width > 0 && y + height > top && y < bottom) {
        Rectangle box = {left, y, width, height};
        bool under_toggle = !sidebar_open && CheckCollisionPointRec(GetMousePosition(), sidebar_toggle());
        bool hover = !chat_modal_open() && !under_toggle && !transcript_scroll.over_resume &&
                     handle_tool_output_copy(body, box, top, bottom);
        over_message |= hover;
        DrawRectangleRec(box, hover ? tool_hover : clanker_gruber.bg);
        DrawRectangle(left, y, 2, height, tool_rule);
        y += padding;
        Tool_Diff_Line style = DIFF_CONTEXT;
        size_t old_line = 0, new_line = 0;
        bool hunk = false;
        for (size_t pos = 0; pos < body.len && y < bottom; y += detail_line) {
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

static void draw_markdown_bubble(Chat_Message message, const Transcript_Row *row, int y, int top, int bottom) {
    int padding = ui(BUBBLE_PADDING);
    int header = message.queued ? QUEUED_LABEL_HEIGHT : 0;
    int height = row->markdown_rows * line_height + 2 * padding + header;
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
    int first_row = top > y ? (top - y) / line_height : 0;
    size_t lo = 0, hi = row->glyph_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (glyphs[mid].row < first_row) lo = mid + 1;
        else hi = mid;
    }
    for (size_t i = lo; i < row->glyph_count; ++i) {
        Markdown_Glyph g = glyphs[i];
        int px = chat_margin + padding + g.column * cell_width, py = y + g.row * line_height;
        if (py >= bottom) break;
        int width = bubble_text_right() - px;
        if (g.style & MARKDOWN_CODE_ROW) {
            DrawRectangle(px, py, width, line_height, clanker_gruber.bg);
            continue;
        }
        if (g.style & MARKDOWN_RULE) {
            DrawRectangle(px, py + line_height / 2, width, 1, clanker_gruber.border);
            continue;
        }
        Color color = g.style & (MARKDOWN_HEADING | MARKDOWN_EM) ? clanker_gruber.accent :
                      g.style & (MARKDOWN_CODE | MARKDOWN_LINK) ? tool_accent :
                      g.style & MARKDOWN_DIM ? clanker_gruber.muted : clanker_gruber.text;
        if (g.style & MARKDOWN_CODE) {
            DrawRectangle(px, py, cell_width, line_height, clanker_gruber.bg);
        }
        if (i >= selected_first && i < selected_end && !(g.style & MARKDOWN_DECORATION))
            DrawRectangle(px, py, cell_width, line_height, clanker_gruber.selected);
        Vector2 pos = {px, py};
        // Split the line's leading above and below the ink instead of leaving it below.
        pos.y += (line_height - CHAT_TEXT_SIZE) / 2;
        DrawTextCodepoint(chat_fonts[CHAT_TEXT_SIZE], g.codepoint, pos, CHAT_TEXT_SIZE, color);
        if (g.style & MARKDOWN_STRONG) {
            pos.x += 1;
            DrawTextCodepoint(chat_fonts[CHAT_TEXT_SIZE], g.codepoint, pos, CHAT_TEXT_SIZE, color);
        }
        if (g.style & MARKDOWN_LINK) DrawRectangle(px, (int)pos.y + CHAT_TEXT_SIZE, cell_width, 1, color);
        if (g.style & MARKDOWN_STRIKE) DrawRectangle(px, (int)pos.y + CHAT_TEXT_SIZE / 2, cell_width, 1, color);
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
    char *text;
    if (aids_string_slice_to_cstr(&message.text, &text) != AIDS_OK) return NULL;
    struct json_object *paths = json_tokener_parse(text);
    free(text);
    if (json_object_is_type(paths, json_type_array) &&
        json_object_array_length(paths) > 0 && json_object_array_length(paths) <= AGENT_ATTACHMENT_LIMIT) return paths;
    json_object_put(paths);
    return NULL;
}

static const char *file_reference(struct json_object *paths, size_t i) {
    struct json_object *entry = json_object_array_get_idx(paths, i);
    if (!json_object_is_type(entry, json_type_string)) return NULL;
    const char *path = json_object_get_string(entry);
    size_t len = (size_t)json_object_get_string_len(entry);
    return platform_path_is_absolute(path) && len < PATH_MAX && strlen(path) == len ? path : NULL;
}

static bool file_hover(Rectangle r, int top, int bottom, bool enabled) {
    Vector2 mouse = GetMousePosition();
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
    int cell = cell_width;
    int cols = clamp((width - 2 * pad) / cell, 1, INT_MAX);
    size_t len = strlen(file_tip.text);
    int rows = 0, longest = 1;
    for (size_t i = 0; i < len; ++rows) {
        size_t end = bubble_row(file_tip.text, i, len, cols);
        int count = column_at(file_tip.text, i, end);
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
        DrawRectangleLines(x - 2, y - 2, 8, 9, ink);
        DrawLine(x - 5, y + 3, x - 5, y - 5, ink);
        DrawLine(x - 5, y - 5, x + 3, y - 5, ink);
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
    int columns = clamp((width - 3 * ui(FILE_CHIP_PAD)) / cell_width, 1, INT_MAX);
    if (file->columns != columns) {
        file->glyphs.count = 0;
        file->glyphs.item_size = sizeof(Markdown_Glyph);
        file->text_rows = file->type == FILE_MARKDOWN ?
            chat_markdown_layout(aids_string_slice_from_cstr(file->text), columns, &file->glyphs) : plain_file_layout(file, columns);
        file->columns = columns;
    }
    return file->text_rows;
}

static void draw_file_text(Chat_File *file, Rectangle box, int top, int bottom, bool enabled, int *scroll) {
    int size = CHAT_TEXT_SIZE, line = size + 4, pad = ui(FILE_CHIP_PAD);
    int cell = cell_width;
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
        if (file_hover(box, top, bottom, enabled)) *scroll -= (int)(GetMouseWheelMove() * 3);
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
        if (g.style & MARKDOWN_CODE_ROW) continue;
        if (g.style & MARKDOWN_RULE) {
            DrawRectangle(x, y + line / 2, (int)(box.x + box.width) - pad - x, 1, clanker_gruber.border);
            continue;
        }
        Color ink = g.style & (MARKDOWN_HEADING | MARKDOWN_EM) ? clanker_gruber.accent :
                    g.style & (MARKDOWN_CODE | MARKDOWN_LINK) ? tool_accent :
                    g.style & MARKDOWN_DIM ? clanker_gruber.muted : clanker_gruber.text;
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

static int layout_file_row(Chat_Message message, size_t byte, int y, int top, int bottom, bool draw) {
    struct json_object *paths = file_references(message);
    int height = ui(FILE_CHIP_HEIGHT), gap = ui(FILE_CHIP_GAP), pad = ui(FILE_CHIP_PAD);
    if (!paths) {
        if (draw) fitted_label("Invalid file reference.", chat_margin + pad, y + height / 2,
                               chat_width - 2 * pad, SMALL_TEXT_SIZE, clanker_gruber.muted);
        return height + gap;
    }
    File_Row_State *state = file_row_state(byte, false);
    size_t count = json_object_array_length(paths);
    int selected = message.inline_preview ? 0 : state ? state->selected : -1;
    int x = chat_margin, right = x + chat_width, dy = 0;
    bool enabled = draw && !chat_modal_open() && !transcript_scroll.over_resume &&
                   (sidebar_open || !CheckCollisionPointRec(GetMousePosition(), sidebar_toggle()));
    if (!message.inline_preview) {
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
    json_object_put(paths);
    return dy > 0 ? dy : height + gap;
}

static void draw_enlarged_file(int bottom) {
    if (!enlarged_file[0]) return;
    if (IsKeyPressed(KEY_ESCAPE)) { close_enlarged_file(); return; }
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
    Vector2 mouse = GetMousePosition();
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
    if (available < 2 * cell_width) return;
    int from_width = text_width(from, CHAT_TEXT_SIZE), to_width = text_width(to, CHAT_TEXT_SIZE);
    int from_max = clamp(available - to_width, available / 2, available - cell_width);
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
    Peer_Display peer = peer_display(event);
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
    json_object_put(peer.payload);
}

static int layout_tool_row(Chat_Message message, Aids_String_Slice details, const Tool_Display *info,
                           int y, int top, int bottom, bool draw, bool first, bool last) {
    int height = ui(TOOL_ROW_HEIGHT);
    bool expandable = details.len != 0, expanded = expandable && tool_is_open(message.tool_serial);
    if (!draw) return height + (expanded ? layout_tool_details(details, info->diff, 0, top, bottom, false) : 0);
    Rectangle box = {chat_margin, y, chat_width, height};
    Vector2 mouse = GetMousePosition();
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
    Vector2 mouse = GetMousePosition();
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(mouse, sidebar_toggle());
    bool hover = !chat_modal_open() && !under_toggle && !transcript_scroll.over_resume &&
                 mouse.y >= top && mouse.y < bottom && CheckCollisionPointRec(mouse, box);
    if (hover) {
        over_control = true;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) toggle_group(group->serial, row->byte);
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
        snprintf(meta, sizeof meta, "%s%.2Lfs", group->observed ? "~" : "", group->seconds);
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
            Peer_Display peer = peer_display(call);
            draw_tool_icon(TOOL_MAIL, x + TOOL_ICON_SLOT * 3 / 2, cy);
            draw_peer_route(peer, target_x, cy, target_right - target_x);
            json_object_put(peer.payload);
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

    Vector2 mouse = GetMousePosition();
    bool hover = CheckCollisionPointRec(mouse, gutter);
    float wheel = hover || CheckCollisionPointRec(mouse, area) ? GetMouseWheelMove() : 0;
    const Rectangle *file_areas = (const Rectangle *)file_scroll_areas.items;
    for (size_t i = 0; wheel && i < file_scroll_areas.count; ++i)
        if (CheckCollisionPointRec(mouse, file_areas[i])) wheel = 0;
    if (wheel) set_transcript_offset(transcript_scroll.offset - (int)(wheel * ui(TRANSCRIPT_SCROLL_STEP)), max_offset);
    if (key_step(KEY_PAGE_UP)) set_transcript_offset(transcript_scroll.offset - (int)area.height, max_offset);
    if (key_step(KEY_PAGE_DOWN)) set_transcript_offset(transcript_scroll.offset + (int)area.height, max_offset);

    Rectangle thumb = scroll_thumb(track, content_height, transcript_scroll.offset, max_offset);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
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
    if (!enabled || transcript_scroll.dragging || !button.width || !CheckCollisionPointRec(GetMousePosition(), button))
        return false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) set_transcript_offset(max_offset, max_offset);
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
    if (row->height > INT_MAX - row->y || aids_array_append(&transcript_rows, row) != AIDS_OK) return false;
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
                call.height = ui(TOOL_ROW_HEIGHT);
                if (tool_is_open(message.tool_serial)) {
                    Peer_Display peer = peer_display(message);
                    call.markdown_rows = chat_markdown_layout(peer.body, bubble_columns(), &transcript_glyphs);
                    json_object_put(peer.payload);
                    int padding = 2 * ui(BUBBLE_PADDING);
                    if (call.markdown_rows < 0 || call.markdown_rows > (INT_MAX - call.height - padding) / line_height) return false;
                    if (call.markdown_rows) call.height += call.markdown_rows * line_height + padding;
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
        if (!following.tool_serial || following.background ||
            (view.live_size && live != next_live && !message.peer && !following.peer)) break;
        live |= next_live;
        message = following;
        *cursor = next;
    }
    group.state = pending_peer || (live && (trailing || running)) ? AGENT_TOOL_RUNNING : failed ? AGENT_TOOL_FAILED :
                  unfinished || running ? AGENT_TOOL_UNFINISHED : AGENT_TOOL_COMPLETE;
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
    transcript_rows.count = keep;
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
        if (message.tool_serial) {
            if (!measure_tool_group(text, &p, message, row, top, bottom)) goto failed;
            previous_tool = true;
            continue;
        }
        if (message.files) {
            row.kind = TRANSCRIPT_FILES;
            if (previous_tool) row.y += ui(BUBBLE_GAP);
            row.height = layout_file_row(message, row.byte, 0, top, bottom, false);
            if (!append_transcript_row(&row)) goto failed;
            previous_tool = true;
            continue;
        }
        row.markdown_rows = chat_markdown_layout(message.text, bubble_columns(), &transcript_glyphs);
        int chrome = 2 * ui(BUBBLE_PADDING) + ui(BUBBLE_GAP) + (message.queued ? QUEUED_LABEL_HEIGHT : 0);
        if (row.markdown_rows < 0 || row.markdown_rows > (INT_MAX - chrome) / line_height) goto failed;
        if (!row.markdown_rows) continue;
        row.glyph_count = transcript_glyphs.count - row.glyph_at;
        row.height = row.markdown_rows * line_height + chrome;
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
    int x = chat_margin + ui(BUBBLE_PADDING), height = row->markdown_rows * line_height;
    return (Rectangle){x, y + row->height - ui(BUBBLE_GAP) - ui(BUBBLE_PADDING) - height,
                       bubble_text_right() - x, height};
}

static size_t message_caret(const Transcript_Row *row, Rectangle box, Vector2 mouse) {
    if (mouse.y < box.y) return 0;
    if (mouse.y >= box.y + box.height) return row->glyph_count;
    int line = (int)((mouse.y - box.y) / line_height);
    float column = (mouse.x - box.x) / cell_width;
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
    Vector2 mouse = GetMousePosition();
    int origin = (int)area.y - transcript_scroll.offset;
    bool pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (pressed) message_selection = (Message_Selection){0};
    if (enabled && transcript_rows.count && CheckCollisionPointRec(mouse, area)) {
        const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
        const Transcript_Row *row = rows + first_visible_row(rows, transcript_rows.count, (int)mouse.y - origin);
        Rectangle box = message_text_box(row, origin + row->y);
        if (row->kind == TRANSCRIPT_TEXT && row->glyph_count && CheckCollisionPointRec(mouse, box)) {
            over_field = true;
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
        over_field |= message_selection.dragging;
    }
    bool editor_focused = view.question.id ? question_edit.focused : draft_edit.focused;
    if (!editor_focused && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_C))
        copy_message_selection(row);
}

static void draw_transcript(int top, int bottom) {
    transcript_scroll.over_resume = false;
    const char *text = (const char *)transcript.items.items;
    if (bottom <= top || !transcript.items.count || !*text) {
        transcript_scroll.dragging = false;
        message_selection.dragging = false;
        return;
    }
    bool modal = chat_modal_open();
    if (!modal && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_O)) {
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
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(GetMousePosition(), sidebar_toggle());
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
        } else if (row->kind == TRANSCRIPT_FILES) {
            if (!enlarged_file[0] && y + row->height > top) layout_file_row(message, row->byte, y, top, bottom, true);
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

static const char *status_message(void) {
    if (notice) return notice;
    if (registry_notice) return registry_notice;
    if (view.status[0] && strcmp(view.status, AGENT_STATUS_READY) && strcmp(view.status, AGENT_STATUS_STARTING) &&
        strcmp(view.status, AGENT_STATUS_WORKING) && strcmp(view.status, AGENT_STATUS_STOPPED) &&
        strcmp(view.status, AGENT_STATUS_REDIRECTING) && strcmp(view.status, AGENT_STATUS_CANCELLING)) {
        return view.status;
    }
    return NULL;
}

static void draw_status(int y, const char *status) {
    BeginScissorMode(chat_margin, y, chat_width, line_height);
    draw_text(status, chat_margin, y, clanker_gruber.muted);
    EndScissorMode();
}

static int text_width(const char *text, int size) {
    return (int)(MeasureTextEx(chat_fonts[size], text, size, 0).x + 0.5f);
}

static void label(const char *text, int x, int cy, int size, Color color) {
    DrawTextEx(chat_fonts[size], text, (Vector2){x, cy - size / 2}, size, 0, color);
}

static void fitted_label(const char *text, int x, int cy, int width, int size, Color color) {
    if (width <= 0) return;
    static const char ellipsis[] = "\xe2\x80\xa6";
    if (text_width(text, size) <= width) {
        label(text, x, cy, size, color);
    } else {
        if (width < text_width(ellipsis, size)) return;
        // Fit complete codepoints before the ellipsis.
        char shortened[AGENT_STATUS_CAP + sizeof ellipsis];
        size_t at = strlen(text);
        do {
            at = prev_char(text, at);
            if (at + sizeof ellipsis > sizeof shortened) continue;
            memcpy(shortened, text, at);
            memcpy(shortened + at, ellipsis, sizeof ellipsis);
            if (text_width(shortened, size) <= width) {
                label(shortened, x, cy, size, color);
                return;
            }
        } while (at);
    }
}

static bool control_hover(Rectangle box, bool enabled) {
    bool hover = enabled && CheckCollisionPointRec(GetMousePosition(), box);
    over_control |= hover;
    return hover;
}

static bool click(bool hover) {
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

typedef enum { BUTTON_NORMAL, BUTTON_PRIMARY, BUTTON_DANGER } Button_Style;

static bool action_button(Rectangle box, const char *text, bool enabled, Button_Style style) {
    bool hover = control_hover(box, enabled);
    bool emphasized = enabled && style != BUTTON_NORMAL;
    Color accent = style == BUTTON_DANGER ? error_color : clanker_gruber.accent;
    Color fill = emphasized ? accent : hover ? clanker_gruber.hover : clanker_gruber.surface;
    if (emphasized && hover) fill = ColorLerp(fill, clanker_gruber.text, 0.15f);
    DrawRectangleRec(box, fill);
    label(text, (int)(box.x + (box.width - text_width(text, BUTTON_TEXT_SIZE)) / 2),
          (int)(box.y + box.height / 2), BUTTON_TEXT_SIZE, !enabled ? clanker_gruber.disabled :
          emphasized ? clanker_gruber.bg : clanker_gruber.text);
    return click(hover);
}

static void draw_video_controls(Rectangle row, const Chat_Video *video, bool enabled) {
    const char *play = video->ended ? "Replay" : video->paused ? "Play" : "Pause";
    int button = ui(76), gap = ui(8);
    if (action_button((Rectangle){row.x, row.y, button, row.height}, play, enabled, BUTTON_NORMAL) ||
        (enabled && IsKeyPressed(KEY_SPACE))) chat_video_toggle_play();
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
    if (click(hover)) chat_video_seek((GetMousePosition().x - x) / width);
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

static void open_editor(uint32_t namespace_id, const Agent_Summary *agent) {
    check_harnesses();
    model_catalog_error = model_catalog_load(&model_catalog);
    agent_editor.open = true;
    agent_editor.confirm_delete = false;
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
        if (h < COUNT_OF(harnesses)) {
            const Model_List *list = &model_catalog.lists[h];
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
    return model_catalog.lists[h].count + (h == agent_editor.existing_harness && agent_editor.existing_model[0]);
}

static Model_Option model_option(size_t i) {
    size_t h = agent_editor.harness;
    if (i >= model_count()) return (Model_Option){NULL, "Select a model"};
    if (i < model_catalog.lists[h].count) {
        const Catalog_Model *model = &model_catalog.lists[h].items[i];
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
    agent_editor.model = 0;
    if (h == MODEL_HARNESS_COPILOT) level = AGENT_THINKING_DEFAULT;
    agent_editor.thinking = thinking_index(h, level);
    if (agent_editor.thinking >= harnesses[h].level_count) {
        agent_editor.thinking = thinking_index(h, AGENT_THINKING_MEDIUM);
    }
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

static void submit_editor(void) {
    size_t h = agent_editor.harness, t = agent_editor.thinking;
    const char *model = model_option(agent_editor.model).id;
    Aids_String_Slice name = aids_string_slice_from_cstr(agent_editor.name);
    aids_string_slice_trim(&name);
    uint32_t threshold;
    if (!name.len) {
        notice = "Enter a name.";
        agent_editor.name_edit.focused = true;
        agent_editor.name_edit.blink_start = GetTime();
    } else if (h >= COUNT_OF(harnesses) || !model || t >= harnesses[h].level_count) {
        notice = "Select a harness, model, and thinking level.";
    } else if (!read_compact_threshold(agent_editor.compact_threshold, &threshold)) {
        notice = "Enter a token count such as 250K, or leave it blank.";
        agent_editor.name_edit.focused = false;
        agent_editor.threshold_edit.focused = true;
        agent_editor.threshold_edit.blink_start = GetTime();
    } else if (queue_action(agent_editor.id ? AGENT_EDIT : AGENT_CREATE, agent_editor.id)) {
        queued.namespace_id = agent_editor.namespace_id;
        queued.compact_threshold = threshold;
        queued.auto_claim_todos = agent_editor.auto_claim_todos;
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

static void draw_dropdown(Rectangle select, bool handle_input, int bottom) {
    bool harness = agent_editor.menu == HARNESS_MENU;
    size_t count = harness ? available_harness_count : model_count();
    if (!count) return;
    const int row_height = 30;
    int below_y = (int)(select.y + select.height);
    int below = bottom - below_y, above = (int)select.y;
    bool upward = (int)count * row_height > below && above > below;
    int rows = clamp((upward ? above : below) / row_height, 1, (int)count);
    int height = rows * row_height, y = upward ? above - height : below_y;
    Rectangle popup = {select.x, y, select.width, height};
    int cursor = (int)agent_editor.menu_cursor;
    if (handle_input) {
        cursor += key_step(KEY_DOWN) - key_step(KEY_UP);
        if (CheckCollisionPointRec(GetMousePosition(), popup) && rows < (int)count)
            cursor -= (int)GetMouseWheelMove();
    }
    cursor = clamp(cursor, 0, (int)count - 1);
    agent_editor.menu_cursor = (size_t)cursor;
    int first = clamp(cursor - rows / 2, 0, (int)count - rows);
    DrawRectangleRec(popup, clanker_gruber.panel);
    bool picked = handle_input && IsKeyPressed(KEY_ENTER);
    for (int i = first; i < first + rows; ++i) {
        Rectangle row = {select.x + 1, y + (i - first) * row_height + 1, select.width - 2, row_height - 1};
        bool hover = control_hover(row, true);
        if (hover || i == cursor) DrawRectangleRec(row, hover ? clanker_gruber.hover : clanker_gruber.selected);
        fitted_label(harness ? harnesses[available_harnesses[i]].label : model_option(i).label, (int)row.x + 10,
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
        else agent_editor.model = cursor;
    }
    if (handle_input && (picked || IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) agent_editor.menu = NO_MENU;
}

static void editor_field(Editor *editor, char *text, size_t capacity, const char *placeholder, Rectangle box,
                         bool accept_input, bool controls, bool editable) {
    Text_Layout layout = {.rect = {.x = box.x + 6, .height = box.height}};
    if (accept_input) update_field(editor, (Text_Buffer){text, capacity, NULL}, &layout,
                                   (int)box.y, (int)box.width - 12, controls, false, NULL);
    else layout_field(&layout, text, (int)box.y, (int)box.width - 12, false, NULL);
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, controls && editor->focused ? clanker_gruber.accent : clanker_gruber.border);
    text_field(editor, &layout, text, placeholder, editable);
    free_field_layout(&layout);
}

static void draw_editor(int bottom, bool accept_input) {
    bool editable = !action_pending();
    bool menu_open = agent_editor.menu != NO_MENU;
    bool confirming = agent_editor.confirm_delete;
    bool actions = accept_input && editable && !menu_open;
    bool escape = accept_input && editable && IsKeyPressed(KEY_ESCAPE);
    if (escape && !confirming) {
        if (!menu_open) {
            close_editor();
            return;
        }
        agent_editor.menu = NO_MENU;
    }
    bool controls = actions && !confirming;
    bool compact = bottom < 500;
    int header = compact ? 36 : 50, footer = compact ? 44 : 64;
    int label_top = compact ? 6 : 18, label_gap = compact ? 3 : 8;
    int field = compact ? 30 : DIALOG_ROW_HEIGHT, segment = compact ? 27 : 36;
    int label_row = label_top + DIALOG_LABEL_SIZE + label_gap;
    int pad_bottom = compact ? 8 : 22;
    const char *status = notice ? notice : registry_notice;
    int status_space = SMALL_TEXT_SIZE + 4; // Keep footer buttons in place when a message appears.
    int height = header + 4 * label_row + 3 * field + segment + pad_bottom + status_space + footer;
    int w = clamp(GetScreenWidth() - 32, 1, DIALOG_WIDTH), x = (GetScreenWidth() - w) / 2;
    int y = clamp((bottom - height) / 2, 0, bottom);
    int left = x + DIALOG_PADDING, right = x + w - DIALOG_PADDING, inner = right - left;
    int first_y = y + header + label_row;
    Rectangle harness = {left, first_y + field + label_row, inner, field};
    Rectangle model = {left, harness.y + field + label_row, inner, field};
    int effort_y = (int)model.y + field + label_row;
    int actions_y = y + height - footer;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 153});
    DrawRectangle(x, y, w, height, clanker_gruber.bg);
    DrawRectangle(x, y, w, header, clanker_gruber.panel);
    const char *title = confirming ? "Delete Agent?" : agent_editor.id ? "Edit Agent" : "New Agent";
    label(title, left, y + header / 2, LABEL_SIZE, clanker_gruber.text);
    Rectangle close = {right - 24, y + (header - 24) / 2, 24, 24};
    const char *scope = agent_namespaces_view(manager, agent_editor.namespace_id).path;
    int scope_x = left + text_width(title, LABEL_SIZE) + DIALOG_PADDING;
    if (scope) fitted_label(folder_name(scope), scope_x, y + header / 2, (int)close.x - scope_x,
                            SMALL_TEXT_SIZE, clanker_gruber.muted);
    bool close_hover = control_hover(close, actions);
    label("\xc3\x97", (int)close.x + 6, y + header / 2, CLOSE_ICON_SIZE,
          close_hover ? clanker_gruber.accent : clanker_gruber.muted);

    const char *threshold_label = "Auto-compact at";
    int threshold_width = text_width(threshold_label, DIALOG_LABEL_SIZE) + DIALOG_PADDING;
    int threshold_x = right - threshold_width;
    if (controls && IsKeyPressed(KEY_TAB)) {
        bool threshold_focus = !agent_editor.threshold_edit.focused;
        agent_editor.name_edit.focused = !threshold_focus;
        agent_editor.threshold_edit.focused = threshold_focus;
        (threshold_focus ? &agent_editor.threshold_edit : &agent_editor.name_edit)->blink_start = GetTime();
    }
    editor_field(&agent_editor.name_edit, agent_editor.name, sizeof agent_editor.name, "Agent name",
                 (Rectangle){left, first_y, threshold_x - left - 12, field}, accept_input, controls, editable && !confirming);
    editor_field(&agent_editor.threshold_edit, agent_editor.compact_threshold, sizeof agent_editor.compact_threshold, "Off",
                 (Rectangle){threshold_x, first_y, threshold_width, field}, accept_input, controls, editable && !confirming);
    label(threshold_label, threshold_x, first_y - label_gap - DIALOG_LABEL_SIZE / 2,
          DIALOG_LABEL_SIZE, clanker_gruber.muted);
    const char *keys[] = {"Name", "Harness", "Model", "Thinking"};
    for (size_t i = 0; i < COUNT_OF(keys); ++i) {
        label(keys[i], left, first_y - label_gap - DIALOG_LABEL_SIZE / 2 + (int)i * (field + label_row),
              DIALOG_LABEL_SIZE, clanker_gruber.muted);
    }
    const char *auto_claim = agent_editor.auto_claim_todos ? "[x] Auto-claim to-dos" : "[ ] Auto-claim to-dos";
    int auto_width = text_width(auto_claim, SMALL_TEXT_SIZE);
    int auto_y = effort_y - label_gap - DIALOG_LABEL_SIZE / 2;
    int auto_height = DIALOG_LABEL_SIZE + 4;
    Rectangle auto_box = {right - auto_width, auto_y - auto_height / 2, auto_width, auto_height};
    bool auto_hover = control_hover(auto_box, controls);
    label(auto_claim, (int)auto_box.x, auto_y, SMALL_TEXT_SIZE,
          auto_hover || agent_editor.auto_claim_todos ? clanker_gruber.accent : clanker_gruber.muted);
    if (click(auto_hover)) agent_editor.auto_claim_todos = !agent_editor.auto_claim_todos;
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
    if (confirming && !status) status = "Also stops and deletes all descendants.";
    if (!status) status = unavailable;
    if (!status && agent_editor.id && h != agent_editor.existing_harness)
        status = "New harness starts a fresh session. Chat stays visible.";
    if (status) {
        fitted_label(status, left, actions_y - pad_bottom / 2 - SMALL_TEXT_SIZE / 2,
                     inner, SMALL_TEXT_SIZE, clanker_gruber.muted);
    }
    DrawLine(x, actions_y, x + w, actions_y, clanker_gruber.border);
    int button_height = compact ? 30 : 38, button_y = actions_y + (footer - button_height) / 2;
    const char *submit_text = confirming ? "Delete Agent" : agent_editor.id ? "Save Changes" : "Create Agent";
    int submit_width = text_width(submit_text, BUTTON_TEXT_SIZE) + 30;
    int button_width = 80, button_gap = 8;
    bool cancel = action_button((Rectangle){left, button_y, button_width, button_height},
                                "Cancel", actions, BUTTON_NORMAL);
    bool can_submit = manager && (agent_editor.id || (!unavailable && has_models));
    bool submit = action_button((Rectangle){right - submit_width, button_y, submit_width, button_height},
                                submit_text, actions && can_submit, confirming ? BUTTON_DANGER : BUTTON_PRIMARY);
    bool delete = agent_editor.id && !confirming &&
                  action_button((Rectangle){left + button_width + button_gap, button_y, button_width, button_height},
                                "Delete", controls && manager, BUTTON_DANGER);
    DrawRectangleLinesEx((Rectangle){x, y, w, height}, 1, clanker_gruber.border);
    if (agent_editor.menu != NO_MENU) {
        draw_dropdown(agent_editor.menu == HARNESS_MENU ? harness : model, menu_open, bottom);
    } else if (confirming) {
        if (cancel || click(close_hover) || escape) {
            agent_editor.confirm_delete = false;
            notice = NULL;
        } else if (submit) {
            if (queue_action(AGENT_DELETE, agent_editor.id)) queued.namespace_id = agent_editor.namespace_id;
        }
    } else if (click(close_hover) || cancel) {
        close_editor();
    } else if (delete) {
        agent_editor.confirm_delete = true;
        notice = NULL;
    } else if (submit || (controls && can_submit && IsKeyPressed(KEY_ENTER))) {
        submit_editor();
    }
}

// State colors from the reference that are not in the shared palette.
static const Color green_color = {0x73, 0xc9, 0x36, 255};
typedef struct { const char *label; Color color; } Activity;

static Activity agent_activity(const Agent_Summary *agent) {
    if (agent->waiting) return (Activity){AGENT_STATUS_QUESTION, RED};
    if (!agent->running) return (Activity){AGENT_STATUS_STOPPED, clanker_gruber.muted};
    if (agent->busy == AGENT_COMPACTING) return (Activity){AGENT_STATUS_COMPACTING, clanker_gruber.accent};
    if (agent->busy) return (Activity){AGENT_STATUS_WORKING, clanker_gruber.accent};
    return (Activity){"Idle", green_color};
}

static void open_settings(void) {
    settings_open = true;
    settings_page = SETTINGS_HEALTH;
    settings_scroll = 0;
    settings_card_focus = -1;
    check_harnesses();
    model_catalog_error = model_catalog_load(&model_catalog);
    connections_start(&connections, model_catalog_error || harness_unavailable[MODEL_HARNESS_PI] ? NULL :
                      &model_catalog.lists[MODEL_HARNESS_PI]);
    voice_microphone_start(&microphone_check);
    voice_validation_start(&speech_check, &voice_settings);
}

static void open_dictation_settings(void) {
    settings_overview_scroll = settings_scroll;
    settings_scroll = 0;
    settings_page = SETTINGS_DICTATION;
    voice_editor.draft = voice_settings;
    memset(voice_editor.fields, 0, sizeof voice_editor.fields);
    voice_editor.save_error = NULL;
}

static void reset_model_fields(void) {
    model_editor.draft = (Catalog_Model){0};
    model_editor.id_edit = model_editor.label_edit = (Editor){0};
    model_editor.error = NULL;
}

static void open_model_settings(void) {
    settings_overview_scroll = settings_scroll;
    settings_scroll = 0;
    settings_page = SETTINGS_MODELS;
    model_editor.harness = MODEL_HARNESS_CODEX;
    reset_model_fields();
}

static void save_model_change(const char *id, const char *label) {
    model_editor.error = model_catalog_change(&model_catalog, model_editor.harness, id, label);
    if (!model_editor.error) {
        if (label) reset_model_fields();
        connections_check_pi(&connections, harness_unavailable[MODEL_HARNESS_PI] ? NULL :
                             &model_catalog.lists[MODEL_HARNESS_PI]);
    }
}

static void close_settings(void) {
    settings_open = false;
    voice_microphone_stop(&microphone_check, false);
}

static void leave_settings_page(void) {
    if (settings_page == SETTINGS_HEALTH) {
        close_settings();
    } else {
        settings_page = SETTINGS_HEALTH;
        settings_scroll = settings_overview_scroll;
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

typedef struct {
    const char *issue;
    bool checking;
} Settings_Health;

static Settings_Health provider_health(const char *id, const ConnectionAccount *account) {
    const char *missing = harness_unavailable[harness_index(id)];
    if (missing) return (Settings_Health){.issue = missing};
    bool pi = strcmp(id, AGENT_PROVIDER_PI) == 0;
    if (pi && model_catalog_error) return (Settings_Health){.issue = model_catalog_error};
    if (pi && !model_catalog.lists[MODEL_HARNESS_PI].count)
        return (Settings_Health){.issue = "Add a Pi model in Settings."};
    switch (account->status) {
    case CONNECTION_CONNECTED:
        return (Settings_Health){0};
    case CONNECTION_CHECKING:
        return (Settings_Health){.issue = pi ? "Checking Pi model configuration..." : "Checking sign-in...",
                                 .checking = true};
    case CONNECTION_SIGNED_OUT:
        return (Settings_Health){.issue = pi ? "Configure credentials for a listed model in Pi." :
            strcmp(id, AGENT_PROVIDER_COPILOT) == 0 ? "Run copilot login, then reopen Settings." :
            "Sign in with the CLI, then reopen Settings."};
    case CONNECTION_UNAVAILABLE:
        return (Settings_Health){.issue = pi ? "Check the listed model configuration in Pi." :
                                              "Account check failed. Check the CLI and reopen Settings."};
    }
    return (Settings_Health){.issue = "Account check failed."};
}

static const char *recorder_name(void) {
    return microphone_check.recorder_name ? TextFormat("Recorder \xc2\xb7 %s", microphone_check.recorder_name) :
                                           "Recorder";
}

static Settings_Health recorder_health(void) {
    return (Settings_Health){.issue = microphone_check.recorder_error};
}

static Settings_Health microphone_health(void) {
    if (microphone_check.checking || microphone_check.queued)
        return (Settings_Health){.issue = "Checking the default microphone...", .checking = true};
    if (microphone_check.ready) return (Settings_Health){0};
    return (Settings_Health){.issue = microphone_check.microphone_error ?
                                      microphone_check.microphone_error : "Microphone not detected."};
}

static Settings_Health speech_health(void) {
    if (!voice_settings_read)
        return (Settings_Health){.issue = "Could not read the saved speech-to-text settings."};
    if (speech_check.request)
        return (Settings_Health){.issue = "Checking speech-to-text...", .checking = true};
    if (speech_check.ready) return (Settings_Health){0};
    return (Settings_Health){.issue = speech_check.error[0] ? speech_check.error : "Speech-to-text endpoint not configured."};
}

static Settings_Health dictation_health(void) {
    Settings_Health health = recorder_health();
    if (!health.issue) health = microphone_health();
    if (!health.issue) health = speech_health();
    return health;
}

static Settings_Health models_health(void) {
    return (Settings_Health){.issue = model_catalog_error};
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
        bool hover = control_hover(box, controls && activated && CheckCollisionPointRec(GetMousePosition(), area));
        DrawRectangleRec(box, clanker_gruber.surface);
        DrawRectangleLinesEx(box, 1, hover || focused ? clanker_gruber.accent : clanker_gruber.border);
        layout_health_row(name, health, x, y, width, true);
        for (size_t i = 0; i < count; ++i) {
            draw_quota(x, y + row + SETTINGS_GAP + (int)i * SETTINGS_QUOTA_HEIGHT, width, quotas[i], now);
        }
        if (activated) *activated = click(hover) ||
            (controls && focused && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)));
    }
    return (int)box.height;
}

static void save_dictation_settings(void) {
    if (speech_check.request) return;
    voice_editor.save_error = voice_settings_error(&voice_editor.draft);
    if (voice_editor.save_error) return;
    if (!voice_settings_save(&voice_editor.draft)) {
        voice_editor.save_error = "Could not save speech-to-text settings.";
        return;
    }
    voice_settings = voice_editor.draft;
    voice_settings_read = true;
    voice_validation_start(&speech_check, &voice_settings);
    voice_microphone_start(&microphone_check);
}

static int layout_dictation_page(int x, int y, int width, Rectangle area, bool draw, bool controls) {
    const int row = 33, gap = SETTINGS_GAP, pad = SETTINGS_CARD_PADDING;
    int start = y, left = x + pad, inner = width - 2 * pad;
    int recorder_y = y + pad;
    Settings_Health recorder = recorder_health(), mic = microphone_health();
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
    Settings_Health speech = speech_health();
    int speech_y = y + pad;
    int fields_y = speech_y + layout_health_row("Speech-to-text", speech, left, speech_y, inner, false) + gap;
    const struct { const char *label, *hint; char *text; size_t capacity; } fields[] = {
        {"Endpoint", "https://service.example/v1/audio/transcriptions", voice_editor.draft.url, sizeof voice_editor.draft.url},
        {"Model (optional)", "", voice_editor.draft.model, sizeof voice_editor.draft.model},
        {"API key environment variable (optional)", "", voice_editor.draft.key_env, sizeof voice_editor.draft.key_env},
    };
    int field_height = SMALL_TEXT_SIZE + row + 2 * gap;
    int buttons_y = fields_y + (int)COUNT_OF(fields) * field_height;
    int end = buttons_y + row + pad;
    if (voice_editor.save_error)
        end += gap + dialog_paragraph(voice_editor.save_error, left, buttons_y + row + gap, inner, false, error_color);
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
            editor_field(&voice_editor.fields[i], fields[i].text, fields[i].capacity, fields[i].hint,
                         box, controls, controls && visible, true);
        }
        bool visible = buttons_y >= area.y && buttons_y + row <= area.y + area.height;
        int button_width = text_width("Save", BUTTON_TEXT_SIZE) + 24;
        if (voice_editor.save_error)
            dialog_paragraph(voice_editor.save_error, left, buttons_y + row + gap, inner, true, error_color);
        if (action_button((Rectangle){left, buttons_y, button_width, row}, "Save",
                          controls && visible && !speech_check.request, BUTTON_PRIMARY))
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

static bool model_trash_button(Rectangle box, bool enabled) {
    bool hover = control_hover(box, enabled);
    int x = (int)(box.x + box.width / 2), y = (int)(box.y + box.height / 2);
    Color ink = hover ? error_color : clanker_gruber.muted;
    DrawLine(x - 7, y - 4, x + 7, y - 4, ink);
    DrawRectangleLines(x - 2, y - 7, 5, 4, ink);
    DrawLine(x - 5, y - 4, x - 4, y + 7, ink);
    DrawLine(x + 5, y - 4, x + 4, y + 7, ink);
    DrawLine(x - 4, y + 7, x + 4, y + 7, ink);
    DrawLine(x - 2, y - 1, x - 2, y + 4, ink);
    DrawLine(x + 2, y - 1, x + 2, y + 4, ink);
    return click(hover);
}

static int layout_models_page(int x, int y, int width, Rectangle area, bool draw, bool controls) {
    enum {
        TAB_HEIGHT = 42, TAB_GAP = 24, ROW_HEIGHT = 35, INPUT_HEIGHT = 30,
        COLUMN_GAP = 12, ICON_WIDTH = 20, ACTION_WIDTH = 42, SECTION_GAP = 16,
    };
    const Model_List *list = &model_catalog.lists[model_editor.harness];
    const char *error = model_catalog_error ? model_catalog_error : model_editor.error;
    bool editable = !model_catalog_error;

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
        bool active = model_editor.harness == tabs[i];
        bool hover = control_hover(tab, controls && CheckCollisionPointRec(GetMousePosition(), area));
        label(name, tab_x, tabs_y + TAB_HEIGHT / 2, LABEL_SIZE, active ? clanker_gruber.accent :
              hover ? clanker_gruber.text : clanker_gruber.muted);
        if (active) DrawRectangle(tab_x, tabs_bottom - 1, tab_width, 2, clanker_gruber.accent);
        if (!active && click(hover)) {
            model_editor.harness = tabs[i];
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
        Vector2 mouse = GetMousePosition();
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
    if (form_enabled && IsKeyPressed(KEY_TAB)) {
        model_editor.id_edit.focused = model_editor.label_edit.focused;
        model_editor.label_edit.focused = !model_editor.id_edit.focused;
    }
    Rectangle name = {name_x, form_y, name_width, INPUT_HEIGHT};
    Rectangle id = {id_x, form_y, id_width, INPUT_HEIGHT};
    bool visible = settings_row_visible(name, area);
    editor_field(&model_editor.label_edit, model_editor.draft.label, sizeof model_editor.draft.label,
                 "Display name (optional)", name, form_enabled, form_enabled && visible, editable);
    editor_field(&model_editor.id_edit, model_editor.draft.id, sizeof model_editor.draft.id,
                 "Model ID", id, form_enabled, form_enabled && visible, editable);
    if (error) dialog_paragraph(error, x, error_y, width, true, error_color);
    Rectangle save = {action_x, form_y, ACTION_WIDTH, INPUT_HEIGHT};
    if (action_button(save, "OK", form_enabled && visible && model_editor.draft.id[0], BUTTON_PRIMARY)) {
        save_model_change(model_editor.draft.id, model_editor.draft.label);
        if (!model_editor.error && list->count > (size_t)list_rows)
            settings_scroll += ROW_HEIGHT;
    }
    return end - y;
}

static int layout_settings_body(int x, int y, int width, time_t now, Rectangle area, bool draw, bool controls) {
    if (settings_page == SETTINGS_DICTATION) return layout_dictation_page(x, y, width, area, draw, controls);
    if (settings_page == SETTINGS_MODELS) return layout_models_page(x, y, width, area, draw, controls);
    const struct {
        const char *id, *name;
        const ConnectionAccount *account;
    } providers[] = {
        {AGENT_PROVIDER_CODEX, "Codex", &connections.codex},
        {AGENT_PROVIDER_CLAUDE, "Claude Code", &connections.claude},
        {AGENT_PROVIDER_AGY, "AGY", &connections.agy},
        {AGENT_PROVIDER_PI, "Pi", &connections.pi},
        {AGENT_PROVIDER_COPILOT, "GitHub Copilot", &connections.copilot},
    };
    int top = y;
    for (size_t i = 0; i < COUNT_OF(providers); ++i) {
        Settings_Health health = provider_health(providers[i].id, providers[i].account);
        y += layout_health_card(providers[i].name, health, providers[i].account,
                                (Rectangle){x, y, width, 0}, now, area, draw, false, false, NULL) + SETTINGS_GAP;
    }
    const struct {
        const char *name;
        Settings_Health health;
        void (*open)(void);
    } cards[] = {
        {"Dictation", dictation_health(), open_dictation_settings},
        {"Models", models_health(), open_model_settings},
    };
    if (draw && controls && IsKeyPressed(KEY_TAB))
        settings_card_focus = (settings_card_focus + 1) % (int)COUNT_OF(cards);
    for (int i = 0; i < (int)COUNT_OF(cards); ++i) {
        if (i) y += SETTINGS_GAP;
        bool activated = false;
        y += layout_health_card(cards[i].name, cards[i].health, NULL, (Rectangle){x, y, width, 0},
                                now, area, draw, controls, settings_card_focus == i, &activated);
        if (activated) cards[i].open();
    }
    return y - top;
}

static void draw_settings(int bottom, bool accept_input) {
    const int margin = 16, header = 44, footer = 54;
    bool overview = settings_page == SETTINGS_HEALTH;
    const char *title = overview ? "Settings" : settings_page == SETTINGS_MODELS ? "Models" : "Dictation";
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
        if (CheckCollisionPointRec(GetMousePosition(), area)) {
            settings_scroll -= (int)(GetMouseWheelMove() * SETTINGS_QUOTA_HEIGHT);
        }
        if (key_step(KEY_UP)) settings_scroll -= SETTINGS_QUOTA_HEIGHT;
        if (key_step(KEY_DOWN)) settings_scroll += SETTINGS_QUOTA_HEIGHT;
        if (key_step(KEY_PAGE_UP)) settings_scroll -= body;
        if (key_step(KEY_PAGE_DOWN)) settings_scroll += body;
    }
    settings_scroll = clamp(settings_scroll, 0, max_scroll);
    int content_y = body_y + DIALOG_PADDING - settings_scroll;
    BeginScissorMode(x + 1, body_y, w - 2, body);
    layout_settings_body(left, content_y, inner, now, area, true, accept_input);
    EndScissorMode();
    if (max_scroll > 0) {
        float thumb = (float)body * body / (body + max_scroll);
        float offset = (body - thumb) * settings_scroll / max_scroll;
        DrawRectangleRec((Rectangle){right + DIALOG_PADDING / 2, body_y + offset, 2, thumb},
                         clanker_gruber.muted);
    }

    DrawLine(x, actions_y, x + w, actions_y, clanker_gruber.border);
    bool done = action_button((Rectangle){right - 80, actions_y + (footer - 36) / 2, 80, 36},
                              overview ? "Done" : "Back", accept_input, BUTTON_NORMAL);
    DrawRectangleLinesEx((Rectangle){x, y, w, height}, 1, clanker_gruber.border);
    if (click(close_hover) || (accept_input && IsKeyPressed(KEY_ESCAPE))) close_settings();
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
    if (parent.len && (up || (enabled && IsKeyPressed(KEY_BACKSPACE)))) {
        open_folder_picker(parent);
        return;
    }
    fitted_label(folder_picker.path, left + 58, y + header + 24, inner - 58, SMALL_TEXT_SIZE, clanker_gruber.muted);
    if (enabled && folder_picker.count) {
        int last = (int)folder_picker.count - 1;
        int movement = IsKeyPressed(KEY_DOWN) - IsKeyPressed(KEY_UP);
        folder_picker.selected = clamp(folder_picker.selected + movement, 0, last);
        if (movement) folder_picker.top = clamp(folder_picker.top, folder_picker.selected - rows + 1, folder_picker.selected);
        if (IsKeyPressed(KEY_RIGHT)) {
            open_folder_picker(aids_string_slice_from_cstr(folder_picker.files.paths[folder_picker.selected]));
            return;
        }
        if (CheckCollisionPointRec(GetMousePosition(), (Rectangle){left, list_y, inner, rows * FOLDER_PICKER_ROW_HEIGHT}))
            folder_picker.top -= (int)GetMouseWheelMove();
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
    if (cancel || (enabled && IsKeyPressed(KEY_ESCAPE))) { close_folder_picker(); notice = NULL; }
    else if ((add || (enabled && IsKeyPressed(KEY_ENTER))) && queue_action(AGENT_ADD_FOLDER, 0)) {
        queued.prompt = folder_picker.path;
        notice = NULL;
    }
}

typedef struct { const Agent_Summary *agent; const char *text; int y; } Agent_Tooltip;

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

typedef enum { FOLDER_OPEN, FOLDER_COPY, FOLDER_CLOSE, FOLDER_MENU_COUNT } Folder_Menu_Item;

static Rectangle folder_menu_bounds(Rectangle anchor, int width, int bottom) {
    int w = clamp(width - 2 * SIDEBAR_PADDING, 1, FOLDER_MENU_WIDTH);
    int height = FOLDER_MENU_COUNT * FOLDER_MENU_ROW_HEIGHT + FOLDER_MENU_SEPARATOR + 2;
    int y = (int)(anchor.y + anchor.height);
    if (y + height > bottom) y = (int)anchor.y - height;
    return (Rectangle){anchor.x + anchor.width - w, clamp(y, 0, bottom), w, height};
}

static Rectangle folder_menu_row(Rectangle menu, int index) {
    return (Rectangle){menu.x + 1, menu.y + 1 + index * FOLDER_MENU_ROW_HEIGHT +
                        (index == FOLDER_CLOSE ? FOLDER_MENU_SEPARATOR : 0), menu.width - 2, FOLDER_MENU_ROW_HEIGHT};
}

static void run_folder_menu_item(uint32_t ns, Agent_Namespace_View folder, Folder_Menu_Item item) {
    folder_context.menu = 0;
    if (!folder.path || folder.closed) return;
    switch (item) {
    case FOLDER_OPEN:
        if (!chat_folder_open_external(folder.path)) notice = "Could not open the folder in the default file manager.";
        break;
    case FOLDER_COPY:
        if (copy_transcript_text(aids_string_slice_from_cstr(folder.path))) notice = "Folder path copied.";
        break;
    case FOLDER_CLOSE:
        if (folder.running) {
            folder_context.confirm = ns;
            folder_context.running = folder.running;
        } else if (queue_action(AGENT_CLOSE_FOLDER, 0)) queued.namespace_id = ns;
        break;
    case FOLDER_MENU_COUNT: break;
    }
}

static bool folder_menu_input(Rectangle menu, bool accept, Folder_Menu_Item *item) {
    if (!accept) return false;
    if (IsKeyPressed(KEY_ESCAPE)) { *item = FOLDER_MENU_COUNT; return true; }
    if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return false;
    Vector2 mouse = GetMousePosition();
    if (!CheckCollisionPointRec(mouse, menu)) { *item = FOLDER_MENU_COUNT; return true; }
    for (int i = 0; i < FOLDER_MENU_COUNT; ++i) {
        if (CheckCollisionPointRec(mouse, folder_menu_row(menu, i))) { *item = (Folder_Menu_Item)i; return true; }
    }
    return false;
}

static void draw_folder_menu_icon(Folder_Menu_Item item, int x, int cy, Color ink) {
    if (item == FOLDER_OPEN) draw_folder_outline(x, cy, ink);
    else if (item == FOLDER_COPY) {
        DrawRectangleLines(x + 5, cy - 2, 8, 9, ink);
        DrawLine(x + 2, cy + 3, x + 2, cy - 5, ink);
        DrawLine(x + 2, cy - 5, x + 10, cy - 5, ink);
    } else {
        DrawLine(x + 3, cy - 4, x + 11, cy + 4, ink);
        DrawLine(x + 11, cy - 4, x + 3, cy + 4, ink);
    }
}

static void draw_folder_menu(int bottom, bool accept) {
    static const char *const labels[] = {"Open in File Manager", "Copy Folder Path", "Close Project"};
    uint32_t ns = folder_context.menu;
    Agent_Namespace_View folder = agent_namespaces_view(manager, ns);
    if (!folder.path || folder.closed) { folder_context.menu = 0; return; }
    Rectangle menu = folder_menu_bounds(folder_context.anchor, sidebar_width, bottom);
    DrawRectangleRec(menu, clanker_gruber.panel);
    for (int i = 0; i < FOLDER_MENU_COUNT; ++i) {
        Rectangle row = folder_menu_row(menu, i);
        bool hover = control_hover(row, true);
        if (hover) DrawRectangleRec(row, clanker_gruber.hover);
        int x = (int)row.x + 8, cy = (int)(row.y + row.height / 2);
        Color ink = hover ? clanker_gruber.accent : clanker_gruber.text;
        draw_folder_menu_icon((Folder_Menu_Item)i, x, cy, hover ? ink : clanker_gruber.muted);
        fitted_label(labels[i], x + 22, cy, (int)row.width - 38, SMALL_TEXT_SIZE, ink);
    }
    int rule = (int)folder_menu_row(menu, FOLDER_CLOSE).y - (FOLDER_MENU_SEPARATOR + 1) / 2;
    DrawRectangle((int)menu.x + 7, rule, (int)menu.width - 14, 1, clanker_gruber.border);
    DrawRectangleLinesEx(menu, 1, clanker_gruber.border);
    Folder_Menu_Item item;
    if (folder_menu_input(menu, accept, &item)) run_folder_menu_item(ns, folder, item);
}

static int dialog_paragraph(const char *text, int x, int y, int width, bool draw, Color ink) {
    int columns = clamp(width / cell_width, 1, INT_MAX), line = SMALL_TEXT_SIZE + 5;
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

static void confirm_folder_close(bool stop) {
    uint32_t ns = folder_context.confirm;
    folder_context.confirm = 0;
    if (stop && ns && queue_action(AGENT_STOP_CLOSE_FOLDER, 0)) queued.namespace_id = ns;
}

static void draw_folder_confirmation(int bottom, bool accept) {
    Agent_Namespace_View folder = agent_namespaces_view(manager, folder_context.confirm);
    if (!folder.path || folder.closed) { confirm_folder_close(false); return; }
    static const char explanation[] = "Closing this folder will stop its running agents. Conversations and agent configurations will be preserved.";
    Aids_String_Builder introduction = {.items.item_size = 1};
    size_t count = folder_context.running;
    if (aids_string_builder_append(&introduction, "The namespace %s has %zu running agent%s.",
                                   folder_name(folder.path), count, count == 1 ? "" : "s") != AIDS_OK ||
        aids_string_builder_appendc(&introduction, '\0') != AIDS_OK) {
        aids_string_builder_free(&introduction);
        notice = "Could not format the project close confirmation.";
        confirm_folder_close(false);
        return;
    }
    int width = clamp(GetScreenWidth() - 2 * SIDEBAR_PADDING, 1, FOLDER_CONFIRM_WIDTH);
    int pad = DIALOG_PADDING, x = (GetScreenWidth() - width) / 2;
    int inner = width - 2 * pad, heading = 36, button = 34, gap = 10;
    int first = dialog_paragraph(builder_text(&introduction), 0, 0, inner, false, clanker_gruber.text);
    int second = dialog_paragraph(explanation, 0, 0, inner, false, clanker_gruber.text);
    int height = heading + first + second + 3 * gap + button;
    int y = clamp((bottom - height) / 2, 0, bottom);
    Rectangle box = {x, y, width, height};
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 153});
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, clanker_gruber.border);
    fitted_label("Close Project", x + pad, y + heading / 2, inner, LABEL_SIZE, clanker_gruber.accent);
    dialog_paragraph(builder_text(&introduction), x + pad, y + heading, inner, true, clanker_gruber.text);
    aids_string_builder_free(&introduction);
    dialog_paragraph(explanation, x + pad, y + heading + first + gap, inner, true, clanker_gruber.text);
    const char *stop_text = "Stop & Close Project";
    int stop_width = text_width(stop_text, BUTTON_TEXT_SIZE) + 2 * pad;
    int button_y = y + height - button - gap;
    bool cancel = action_button((Rectangle){x + pad, button_y, text_width("Cancel", BUTTON_TEXT_SIZE) + 2 * pad, button},
                                "Cancel", accept, BUTTON_NORMAL);
    bool stop = action_button((Rectangle){x + width - pad - stop_width, button_y, stop_width, button},
                              stop_text, accept, BUTTON_DANGER);
    if (accept && (cancel || IsKeyPressed(KEY_ESCAPE))) confirm_folder_close(false);
    else if (stop) confirm_folder_close(true);
}

static void namespace_header_click(uint32_t ns, Agent_Namespace_View folder, Rectangle dots, bool dot, bool add) {
    if (dot) {
        folder_context.menu = ns;
        folder_context.anchor = dots;
    } else if (add) {
        if (folder.available) open_editor(ns, NULL);
    } else if (queue_action(AGENT_TOGGLE_FOLDER, 0)) queued.namespace_id = ns;
}

static Agent_Tooltip draw_namespace_header(int left, int y, int width, uint32_t id, Agent_Namespace_View folder,
                                           bool enabled, bool interactive) {
    Rectangle row = {left, y, width, SIDEBAR_ROW_HEIGHT};
    int cy = y + SIDEBAR_ROW_HEIGHT / 2;
    Rectangle dots = sidebar_dots(left + width, cy);
    Rectangle plus = {dots.x - 34, dots.y, 30, dots.height};
    bool hover = control_hover(row, interactive), add_hover = hover && CheckCollisionPointRec(GetMousePosition(), plus);
    bool dot_hover = hover && CheckCollisionPointRec(GetMousePosition(), dots);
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
    draw_sidebar_dots(dots, dot_hover || folder_context.menu == id);
    if (enabled && click(hover)) namespace_header_click(id, folder, dots, dot_hover, add_hover);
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
    Vector2 mouse = GetMousePosition();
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
    if (enabled && click(hover)) {
        if (dot_hover) open_editor(ns, agent);
        else if (arrow_hover) {
            if (queue_action(AGENT_TOGGLE_TREE, agent->id)) queued.namespace_id = ns;
        } else if (!selected) {
            if (queue_action(AGENT_GET, agent->id)) queued.namespace_id = ns;
        }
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

static void open_todo_editor(uint32_t ns, uint32_t id, uint32_t parent, Todo_Dialog mode) {
    const Todo *task = todo_find(agent_namespaces_todos(manager, ns), id);
    if (id && !task) return;
    memset(&todo_editor, 0, sizeof todo_editor);
    todo_editor.ns = ns;
    todo_editor.id = id;
    todo_editor.parent = parent;
    todo_editor.mode = mode;
    if (task) {
        todo_editor.original = *task;
        memcpy(todo_editor.title, task->title, sizeof todo_editor.title);
        memcpy(todo_editor.description, task->description, sizeof todo_editor.description);
        todo_editor.assigned = task->assigned_to;
        todo_editor.status = task->status;
    }
    size_t end = strlen(todo_editor.title);
    todo_editor.title_edit = (Editor){.focused = mode == TODO_DIALOG_EDIT, .caret = end, .anchor = end, .blink_start = GetTime()};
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

static void draw_todo_header(const Todo_Tree *tree, uint32_t ns, int left, int width, int y, bool enabled) {
    int indent = SIDEBAR_FOLDER_INDENT, cy = y + SIDEBAR_ROW_HEIGHT / 2;
    Rectangle row = {left + indent, y, width - indent, SIDEBAR_ROW_HEIGHT};
    Rectangle plus = {left + width - 35, y, 35, SIDEBAR_ROW_HEIGHT};
    bool hover = control_hover(row, enabled), add = control_hover(plus, enabled);
    if (hover) DrawRectangleRec(row, clanker_gruber.hover);
    if (add) DrawRectangleRec(plus, clanker_gruber.surface);
    draw_tool_chevron(left + indent + 10, cy, !tree->collapsed);
    draw_tool_icon(TOOL_TODO, left + indent + 29, cy);
    const char *count = TextFormat("%u/%u", tree->completed, tree->leaves);
    int count_x = (int)plus.x - text_width(count, SMALL_TEXT_SIZE) - 6;
    fitted_label("To-dos", left + indent + 42, cy, count_x - left - indent - 48, SMALL_TEXT_SIZE, clanker_gruber.text);
    label(count, count_x, cy, SMALL_TEXT_SIZE, clanker_gruber.muted);
    label("+", (int)plus.x + ((int)plus.width - text_width("+", LABEL_SIZE)) / 2, cy, LABEL_SIZE,
          add ? clanker_gruber.accent : clanker_gruber.muted);
    int bar_width = width - indent - 7;
    DrawRectangle(left + indent + 3, y + SIDEBAR_ROW_HEIGHT - 2, bar_width, 2, tool_rule);
    if (tree->leaves) DrawRectangle(left + indent + 3, y + SIDEBAR_ROW_HEIGHT - 2,
                                   bar_width * (int)tree->completed / (int)tree->leaves, 2, green_color);
    if (click(add)) open_todo_editor(ns, 0, 0, TODO_DIALOG_EDIT);
    else if (click(hover)) queue_todo(ns, (Todo_Change){.op = TODO_TOGGLE_SECTION}, false);
}

static Agent_Tooltip draw_todo_row(const Todo *task, uint32_t ns, int left, int width, int y, int step, bool enabled) {
    int cy = y + SIDEBAR_ROW_HEIGHT / 2;
    int inset = SIDEBAR_FOLDER_INDENT + clamp((int)task->depth * step, 0, clamp(width - SIDEBAR_TREE_MIN_CONTENT, 0, width) / 2);
    Rectangle row = {left + inset, y, width - inset, SIDEBAR_ROW_HEIGHT};
    Rectangle arrow = {row.x, y, SIDEBAR_CHEVRON_WIDTH, SIDEBAR_ROW_HEIGHT};
    Rectangle dots = sidebar_dots(left + width, cy);
    bool hover = control_hover(row, enabled), arrow_hover = task->child && control_hover(arrow, enabled);
    bool dots_hover = control_hover(dots, enabled);
    if (hover) DrawRectangleRec(row, clanker_gruber.hover);
    for (int guide = SIDEBAR_FOLDER_INDENT + 4; guide < inset; guide += step)
        DrawLine(left + guide, y - SIDEBAR_ROW_GAP / 2, left + guide, y + SIDEBAR_ROW_HEIGHT + SIDEBAR_ROW_GAP / 2, tool_rule);
    if (task->child) draw_tool_chevron((int)arrow.x + 10, cy, !task->collapsed);
    int icon_x = (int)arrow.x + SIDEBAR_CHEVRON_WIDTH + 7, title_x = icon_x + 13;
    draw_todo_status(task->status, icon_x, cy);
    int right = (int)dots.x - 6, name_x = right, name_w = 0;
    const Agent_Summary *assigned = project_agent(ns, task->assigned_to);
    if (assigned) {
        name_w = clamp(text_width(assigned->name, SMALL_TEXT_SIZE), 0, (right - title_x) / 3);
        name_x = right - name_w;
        fitted_label(assigned->name, name_x, cy, name_w, SMALL_TEXT_SIZE, clanker_gruber.muted);
        right = name_x - 8;
    }
    if (task->child) {
        const char *progress = TextFormat("%u/%u", task->completed, task->leaves);
        int w = text_width(progress, SMALL_TEXT_SIZE);
        if (right - title_x > w + 3 * cell_width) {
            right -= w;
            label(progress, right, cy, SMALL_TEXT_SIZE, clanker_gruber.muted);
            right -= 8;
        }
    }
    int title_w = right - title_x;
    bool completed = task->status == TODO_COMPLETED;
    Color color = completed ? clanker_gruber.muted : clanker_gruber.text;
    fitted_label(task->title, title_x, cy, title_w, SMALL_TEXT_SIZE, color);
    if (completed && title_w > 0) DrawLine(title_x, cy, title_x + clamp(text_width(task->title, SMALL_TEXT_SIZE), 0, title_w), cy, color);
    draw_sidebar_dots(dots, dots_hover || (todo_menu.ns == ns && todo_menu.id == task->id));
    if (click(dots_hover)) {
        todo_menu.ns = ns;
        todo_menu.id = task->id;
        todo_menu.anchor = dots;
    } else if (click(arrow_hover)) queue_todo(ns, (Todo_Change){.op = TODO_TOGGLE_TASK, .id = task->id}, false);
    if (hover && !dots_hover && !arrow_hover) {
        int mx = (int)GetMouseX();
        if (assigned && mx >= name_x && mx < name_x + name_w) return (Agent_Tooltip){.text = assigned->name, .y = y};
        if (mx >= title_x && mx < right) return (Agent_Tooltip){.text = task->title, .y = y};
    }
    return (Agent_Tooltip){0};
}

static Agent_Tooltip draw_sidebar(int bottom, bool interactive) {
    Agent_Tooltip tip = {0};
    if (!sidebar_open) return tip;
    int x = GetScreenWidth() - sidebar_width, left = x + SIDEBAR_PADDING;
    int list_y = SIDEBAR_PADDING + MENU_HEIGHT + 18, width = sidebar_width - 2 * SIDEBAR_PADDING;
    int stride = SIDEBAR_ROW_HEIGHT + SIDEBAR_ROW_GAP;
    size_t namespaces = agent_namespaces_count(manager);
    int total = 0, max_depth = 0;
    for (uint32_t id = 1; id <= namespaces; ++id) {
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
    int add_y = list_y + rows * stride + SETTINGS_GAP;
    if (action_button((Rectangle){left, add_y, width, SETTINGS_BUTTON_HEIGHT},
                      "+ Add Project", enabled, BUTTON_NORMAL)) open_folder_picker(aids_string_slice_from_cstr(GetWorkingDirectory()));
    if (action_button((Rectangle){left, add_y + SETTINGS_BUTTON_HEIGHT + SETTINGS_GAP, width, SETTINGS_BUTTON_HEIGHT},
                      "Settings", interactive, BUTTON_NORMAL)) open_settings();
    if (!rows) return tip;
    Vector2 mouse = GetMousePosition();
    float wheel = interactive && CheckCollisionPointRec(mouse, panel) ? GetMouseWheelMove() : 0;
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
    for (uint32_t ns = 1; ns <= namespaces && item < end; ++ns) {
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
            if (task_tip.text) tip = task_tip;
        }
    }
    return tip;
}

static void draw_agent_tooltip(Agent_Tooltip tip, int bottom) {
    const Agent_Summary *agent = tip.agent;
    if (!agent) {
        int size = SMALL_TEXT_SIZE, padding = 8, step = size + 4;
        int right = GetScreenWidth() - sidebar_width;
        int cell = cell_width;
        int width = clamp(text_width(tip.text, size) + 2 * padding, 1, right);
        int columns = clamp((width - 2 * padding) / cell, 1, INT_MAX);
        size_t length = strlen(tip.text), pos = 0;
        int lines = 0;
        while (pos < length) {
            pos = bubble_row(tip.text, pos, length, columns);
            if (pos < length && tip.text[pos] == '\n') ++pos;
            ++lines;
        }
        int height = 2 * padding + lines * step, x = right - width, y = clamp(tip.y, 0, clamp(bottom - height, 0, bottom));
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
    snprintf(out, cap, "%.*Lf", millions ? 2 : 1, (long double)tokens / (millions ? 1000000 : 1000));
    size_t end = strlen(out);
    while (end && out[end - 1] == '0') --end;
    if (end && out[end - 1] == '.') --end;
    if (end + 1 < cap) {
        out[end++] = millions ? 'M' : 'K';
        out[end] = '\0';
    }
}

static long double format_context(char *out, size_t size, const Agent_Summary *agent) {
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
    long double percent = 100.0L * agent->context_used / limit;
    if (percent < 100) percent = (int)(percent + 0.5L);
    char used[24];
    format_tokens(used, sizeof used, agent->context_used);
    const char *estimate = strcmp(agent->provider, AGENT_PROVIDER_PI) == 0 ? "~" : "";
    snprintf(out, size, "%s%s / %s (%.0Lf%%)", estimate, used, total, percent);
    return percent;
}

static void draw_context(int cy, const Agent_Summary *agent) {
    char context[80];
    long double percent = format_context(context, sizeof context, agent);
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
    const int header = line_height + 2 * pad, x = chat_margin, width = chat_width;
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

static const char *compaction_instructions(void) {
    Aids_String_Slice text = builder_slice(&draft);
    aids_string_slice_trim_left(&text);
    const Aids_String_Slice command = aids_string_slice_from_cstr(AGENT_COMPACT_COMMAND);
    if (!aids_string_slice_starts_with(&text, command)) return NULL;
    const char *args = (const char *)text.str + command.len;
    size_t whitespace = strspn(args, " \t\r\n");
    if (!args[whitespace]) return args + whitespace;
    return whitespace ? args + strspn(args, " \t") : NULL;
}

static void composer_action(bool can_send, bool can_cancel, bool focused, bool send_clicked, bool cancel_clicked) {
    if (can_cancel && (cancel_clicked || IsKeyPressed(KEY_ESCAPE))) {
        queue_action(AGENT_CANCEL, view.id);
    } else if (can_send && (send_clicked || (focused && !shift_down() && IsKeyPressed(KEY_ENTER)))) {
        const char *instructions = compaction_instructions();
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
    if (key_step(KEY_UP)) {
        if (question_edit.focused) {
            if (shift_down() || question_edit.caret != 0) return;
            question_edit.focused = false;
            question_cursor = item->count - 1;
        } else if (question_cursor) --question_cursor;
    } else if (!question_edit.focused && key_step(KEY_DOWN)) {
        if (question_cursor + 1 < item->count) ++question_cursor;
        else if (item->freeform) {
            question_edit.focused = true;
            question_edit.blink_start = GetTime();
        }
    }
    if (!question_edit.focused && IsKeyPressed(KEY_SPACE)) toggle_question_choice(item, answer, question_cursor);
}

static bool question_complete(void) {
    for (uint32_t i = 0; i < view.question.count; ++i) {
        Aids_String_Slice typed = builder_slice(&question_answers[i].text);
        aids_string_slice_trim(&typed);
        if (!question_answers[i].choices && !typed.len) return false;
    }
    return true;
}

static void question_action(bool enabled, bool dismiss, bool back, bool next, bool send) {
    if (!enabled) return;
    bool has_next = question_page + 1 < view.question.count;
    bool ready = !selected_agent()->busy;
    bool can_send = ready && !voice_active(&voice) && question_complete();
    bool enter = !shift_down() && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER));
    bool tab = IsKeyPressed(KEY_TAB);
    dismiss = ready && (dismiss || IsKeyPressed(KEY_ESCAPE));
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
    } else if (question_page && (back || (tab && shift_down()))) {
        focus_question_page(question_page - 1);
    } else if (has_next && (next || enter || (tab && !shift_down()))) {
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
    layout_field(&text, item->text, 0, width, true, NULL);
    int nav_y = bottom - QUESTION_PAD - QUESTION_ROW_HEIGHT;
    int fixed_height = 2 * QUESTION_PAD + QUESTION_ROW_HEIGHT * (2 + (int)item->count);
    int footer_room = COMPOSER_GAP + METADATA_SIZE + CONTEXT_SIZE + 4 + ui(STATUS_GAP) + line_height;
    int base_input = item->freeform ? FIELD_HEIGHT : 0;
    int available_rows = (bottom - chat_margin - footer_room - fixed_height - base_input) / line_height;
    int rows = clamp(text.count, 1, clamp(available_rows, 1, QUESTION_TEXT_ROWS));
    Text_Layout *input = &question_input_layout;
    if (item->freeform) {
        input->rect.x = left;
        input->max_visible = clamp(1 + available_rows - rows, 1, PROMPT_MAX_ROWS);
        update_field(&question_edit, (Text_Buffer){.grow = &answer->text}, input, nav_y, width, enabled, true, NULL);
    }
    int height = fixed_height + rows * line_height + (item->freeform ? (int)input->rect.height : 0);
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
    if (enabled && CheckCollisionPointRec(GetMousePosition(), (Rectangle){left, y, width, rows * line_height})) {
        float wheel = GetMouseWheelMove();
        if (wheel) question_text_top += wheel > 0 ? -1 : 1;
    }
    question_text_top = clamp(question_text_top, 0, text.count - rows);
    for (int i = 0; i < rows; ++i) {
        const Text_Row *row = &text.rows[question_text_top + i];
        fitted_label(TextFormat("%.*s", (int)(row->end - row->start), item->text + row->start),
                     left, y + line_height / 2, width, CHAT_TEXT_SIZE, clanker_gruber.text);
        y += line_height;
    }
    free_field_layout(&text);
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
        text_field(&question_edit, input, builder_text(&answer->text), "Type an answer... (Ctrl+R to dictate)", enabled);
    }
    y = nav_y;
    int button = clamp(width / 3 - 2, 1, QUESTION_BUTTON_WIDTH), right = left + width;
    bool ready = enabled && !selected_agent()->busy;
    bool dismiss = action_button((Rectangle){left, y, button, QUESTION_ROW_HEIGHT}, "Dismiss", ready, BUTTON_NORMAL);
    bool back = question_page > 0 && action_button((Rectangle){left + button + 2, y, button, QUESTION_ROW_HEIGHT},
                                                  "Back", enabled, BUTTON_NORMAL);
    Rectangle advance = {right - button, y, button, QUESTION_ROW_HEIGHT};
    bool has_next = question_page + 1 < q->count;
    bool next = has_next && action_button(advance, "Next", enabled, BUTTON_NORMAL);
    bool send = !has_next && action_button(advance, "Submit", ready && !voice_active(&voice) && question_complete(),
                                           BUTTON_NORMAL);
    question_action(enabled, dismiss, back, next, send);
    return top - COMPOSER_GAP;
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
    text_field(editor, layout, text, view.id ? "Type a prompt..." : "Create an agent", draft_enabled);
    Aids_String_Slice prompt = builder_slice(&draft);
    aids_string_slice_trim(&prompt);
    bool controls = !modal && manager && draft_enabled;
    bool can_send = controls && !voice_active(&voice) && strcmp(view.status, AGENT_STATUS_STARTING) &&
                    (agent->busy == AGENT_IDLE || agent->busy == AGENT_ACTIVE) && prompt.len;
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
    Aids_String_Builder text;
    int top, height, full_height;
} Job_Panel_Row;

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

static bool job_detail_text(Job_Panel_Row *row, const Background_Job *job) {
    aids_string_builder_init(&row->text);
    Background_Job_View j = row->view;
    char duration[32];
    job_duration(duration, sizeof duration, j.duration_ms);
    return aids_string_builder_append(&row->text, "%s\n%s", j.command, job_label(j.state)) == AIDS_OK &&
           (!*duration || aids_string_builder_append(&row->text, " | %s", duration) == AIDS_OK) &&
           (!j.has_exit_code || aids_string_builder_append(&row->text, " | Exit code %d", j.exit_code) == AIDS_OK) &&
           (!*j.error || aids_string_builder_append(&row->text, "\n%s", j.error) == AIDS_OK) &&
           aids_string_builder_append(&row->text, "\nCombined output%s:\n", j.truncated ? " (tail)" : "") == AIDS_OK &&
           background_append_output(job, &row->text) && aids_string_builder_appendc(&row->text, '\0') == AIDS_OK;
}

static void measure_job_panel(Job_Panel_Layout *panel, int bottom, int workspace_bottom) {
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
        if (row->details && job_detail_text(row, job)) {
            row->full_height = layout_tool_details(builder_slice(&row->text), false, 0, 0, 0, false);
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
    Vector2 mouse = GetMousePosition();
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
    int wheel = (int)(GetMouseWheelMove() * ui(JOB_SCROLL_STEP));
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
    int tip_y = header_y;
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
            tip_y = y - ui(JOB_DETAILS_HEIGHT);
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
                layout_tool_details(builder_slice(&row->text), false, detail_y - row->details->scroll, top, end, true);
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
    if (tip && !chat_modal_open()) draw_agent_tooltip((Agent_Tooltip){.text = tip, .y = tip_y}, bottom);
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
    if (accept && (cancel || stop || IsKeyPressed(KEY_ESCAPE))) {
        if (stop) queue_job_action(job_confirm.ns, job_confirm.agent, job_confirm.job, true);
        job_confirm.job = 0;
    }
}

static void draw_todo_menu(int bottom, bool accept) {
    enum { MENU_SUB, MENU_EDIT, MENU_ASSIGN, MENU_STATUS, MENU_DELETE, MENU_COUNT };
    static const char *const labels[] = {"Add sub-to-do", "Edit to-do", "Assign agent", "Change status", "Delete to-do"};
    const Todo *task = todo_find(agent_namespaces_todos(manager, todo_menu.ns), todo_menu.id);
    if (!task) { todo_menu.ns = 0; return; }
    int line = ui(30), gap = ui(6), width = ui(202), height = MENU_COUNT * line + gap + 2;
    int x = clamp((int)(todo_menu.anchor.x + todo_menu.anchor.width) - width, 0, GetScreenWidth() - width);
    int y = clamp((int)(todo_menu.anchor.y + todo_menu.anchor.height), 0, clamp(bottom - height, 0, bottom));
    Rectangle box = {x, y, width, height};
    DrawRectangleRec(box, clanker_gruber.surface);
    DrawRectangleLinesEx(box, 1, clanker_gruber.border);
    int item = -1;
    for (int i = 0; i < MENU_COUNT; ++i) {
        Rectangle row = {x + 1, y + 1 + i * line + (i == MENU_DELETE ? gap : 0), width - 2, line};
        if (i == MENU_DELETE) DrawLine(x + 5, (int)row.y - gap / 2, x + width - 5, (int)row.y - gap / 2, tool_rule);
        bool hover = control_hover(row, accept);
        if (hover) DrawRectangleRec(row, clanker_gruber.hover);
        fitted_label(labels[i], x + 10, (int)row.y + line / 2, width - 20, SMALL_TEXT_SIZE,
                     i == MENU_DELETE ? error_color : clanker_gruber.text);
        if (click(hover)) item = i;
    }
    if (!accept) return;
    if (item >= 0) {
        uint32_t ns = todo_menu.ns, id = task->id;
        todo_menu.ns = 0;
        switch (item) {
        case MENU_SUB: open_todo_editor(ns, 0, id, TODO_DIALOG_EDIT); break;
        case MENU_EDIT: open_todo_editor(ns, id, 0, TODO_DIALOG_EDIT); break;
        case MENU_ASSIGN: open_todo_editor(ns, id, 0, TODO_DIALOG_ASSIGN); break;
        case MENU_STATUS: open_todo_editor(ns, id, 0, TODO_DIALOG_STATUS); break;
        case MENU_DELETE:
            if (task->child) open_todo_editor(ns, id, 0, TODO_DIALOG_DELETE);
            else queue_todo(ns, (Todo_Change){.op = TODO_DELETE, .id = id}, false);
            break;
        }
    } else if (IsKeyPressed(KEY_ESCAPE) || (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(GetMousePosition(), box)))
        todo_menu.ns = 0;
}

static void todo_dropdown(Rectangle select, int bottom, bool accept, bool assignment) {
    Agent_Namespace_View folder = agent_namespaces_view(manager, todo_editor.ns);
    int count = assignment ? (int)folder.count + 1 : TODO_STATUS_COUNT;
    int row_h = ui(27), visible = clamp(count, 1, 7);
    int height = visible * row_h + 2;
    int y = clamp((int)(select.y + select.height), 0, clamp(bottom - height, 0, bottom));
    if (y < select.y + select.height) y = clamp((int)select.y - height, 0, bottom);
    Rectangle box = {select.x, y, select.width, height};
    bool inside = CheckCollisionPointRec(GetMousePosition(), box);
    if (accept && inside) todo_editor.scroll -= (int)GetMouseWheelMove();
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
    if (accept && (IsKeyPressed(KEY_ESCAPE) || IsMouseButtonPressed(MOUSE_BUTTON_LEFT)))
        todo_editor.assign_open = todo_editor.status_open = false;
}

static void submit_todo_editor(void) {
    bool create = !todo_editor.id;
    Todo_Change change = {.id = todo_editor.id, .parent_id = todo_editor.parent,
        .op = create ? TODO_CREATE : TODO_UPDATE};
    if (todo_editor.mode == TODO_DIALOG_DELETE) {
        change.op = TODO_DELETE;
        change.recursive = true;
    } else if (todo_editor.mode == TODO_DIALOG_EDIT) {
        if (create || strcmp(todo_editor.title, todo_editor.original.title)) change.title = todo_editor.title;
        if (create || strcmp(todo_editor.description, todo_editor.original.description)) change.description = todo_editor.description;
    }
    if (todo_editor.mode == TODO_DIALOG_EDIT || todo_editor.mode == TODO_DIALOG_ASSIGN) {
        change.assigned_to = todo_editor.assigned;
        change.set_assignment = create || todo_editor.assigned != todo_editor.original.assigned_to;
    }
    if (todo_editor.mode == TODO_DIALOG_EDIT || todo_editor.mode == TODO_DIALOG_STATUS) {
        change.status = todo_editor.status;
        change.set_status = create || todo_editor.status != todo_editor.original.status;
    }
    if (change.op == TODO_UPDATE && !change.title && !change.description && !change.set_assignment && !change.set_status)
        todo_editor.mode = TODO_DIALOG_NONE;
    else queue_todo(todo_editor.ns, change, true);
}

static int todo_pixels(int pixels, float scale) { return (int)(pixels * scale + 0.5f); }

static void draw_todo_editor(int bottom, bool accept) {
    bool full = todo_editor.mode == TODO_DIALOG_EDIT, deleting = todo_editor.mode == TODO_DIALOG_DELETE;
    bool open = todo_editor.assign_open || todo_editor.status_open, controls = accept && !open;
    if (controls && IsKeyPressed(KEY_ESCAPE)) { todo_editor.mode = TODO_DIALOG_NONE; return; }
    float scale = (float)bottom / 384.0f;
    if (scale > ui_scale) scale = ui_scale;
    int width = clamp(ui(540), 1, GetScreenWidth() - 2 * chat_margin);
    int height = todo_pixels(full ? 365 : 166, scale), x = (GetScreenWidth() - width) / 2, y = (bottom - height) / 2;
    Rectangle dialog = {x, y, width, height};
    int pad = todo_pixels(16, scale), left = x + pad, inner = width - 2 * pad;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 145});
    DrawRectangleRec(dialog, clanker_gruber.panel);
    DrawRectangleLinesEx(dialog, 1, clanker_gruber.border);
    const char *heading = full ? (todo_editor.id ? "Edit to-do" : todo_editor.parent ? "Add sub-to-do" : "New to-do") :
        deleting ? "Delete to-do and subtasks?" : todo_editor.mode == TODO_DIALOG_ASSIGN ? "Assign agent" : "Change status";
    fitted_label(heading, left, y + todo_pixels(24, scale), inner, LABEL_SIZE, clanker_gruber.accent);
    Rectangle assignment = {left, y + todo_pixels(full ? 242 : 56, scale), inner, todo_pixels(30, scale)};
    Rectangle state = {left, y + todo_pixels(full ? 280 : 56, scale), inner, todo_pixels(30, scale)};
    if (full) {
        label("Title", left, y + todo_pixels(56, scale), SMALL_TEXT_SIZE, clanker_gruber.muted);
        Rectangle title = {left, y + todo_pixels(69, scale), inner, todo_pixels(34, scale)};
        editor_field(&todo_editor.title_edit, todo_editor.title, sizeof todo_editor.title, "Task title", title, controls, controls, true);
        label("Description (optional; Shift+Enter for a new line)", left, y + todo_pixels(124, scale), SMALL_TEXT_SIZE, clanker_gruber.muted);
        Rectangle area = {left, y + todo_pixels(136, scale), inner, todo_pixels(94, scale)};
        Text_Layout layout = {.rect.x = area.x + 6,
            .max_visible = clamp(1 + ((int)area.height - FIELD_HEIGHT) / line_height, 1, 3)};
        bool desc_clicked = controls && click(CheckCollisionPointRec(GetMousePosition(), area));
        if (controls) update_field(&todo_editor.description_edit, (Text_Buffer){todo_editor.description, sizeof todo_editor.description, NULL},
                                   &layout, (int)(area.y + area.height), (int)area.width - 12, true, true, NULL);
        else layout_field(&layout, todo_editor.description, (int)(area.y + area.height), (int)area.width - 12, true, NULL);
        if (desc_clicked) todo_editor.description_edit.focused = true;
        DrawRectangleRec(area, clanker_gruber.bg);
        DrawRectangleLinesEx(area, 1, controls && todo_editor.description_edit.focused ? clanker_gruber.accent : clanker_gruber.border);
        text_field(&todo_editor.description_edit, &layout, todo_editor.description, "Task details", true);
        free_field_layout(&layout);
    }
    if (deleting) {
        fitted_label(todo_editor.original.title, left, y + todo_pixels(60, scale), inner, SMALL_TEXT_SIZE, clanker_gruber.text);
        fitted_label("This also deletes every descendant.", left, y + todo_pixels(86, scale), inner, SMALL_TEXT_SIZE, error_color);
    }
    bool open_assignment = false, open_status = false;
    if (full || todo_editor.mode == TODO_DIALOG_ASSIGN) {
        const Agent_Summary *a = project_agent(todo_editor.ns, todo_editor.assigned);
        open_assignment = select_box(assignment, TextFormat("Assigned: %s", a ? a->name : "Unassigned"), controls, todo_editor.assign_open);
    }
    if (full || todo_editor.mode == TODO_DIALOG_STATUS)
        open_status = select_box(state, TextFormat("Status: %s", todo_status_label(todo_editor.status)), controls, todo_editor.status_open);
    int button_y = y + height - todo_pixels(42, scale), button_w = todo_pixels(104, scale);
    bool cancel = action_button((Rectangle){left, button_y, button_w, todo_pixels(30, scale)}, "Cancel", controls, BUTTON_NORMAL);
    bool save = action_button((Rectangle){left + inner - button_w, button_y, button_w, todo_pixels(30, scale)},
                              deleting ? "Delete" : "Save", controls, deleting ? BUTTON_DANGER : BUTTON_PRIMARY);
    if (todo_editor.error[0]) fitted_label(todo_editor.error, left + button_w + 6, button_y + todo_pixels(15, scale),
                                          inner - 2 * button_w - 12, SMALL_TEXT_SIZE, error_color);
    if (cancel) todo_editor.mode = TODO_DIALOG_NONE;
    else if (save || (controls && full && todo_editor.title_edit.focused && IsKeyPressed(KEY_ENTER))) submit_todo_editor();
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
    bool toggled = !chat_modal_open() && click(CheckCollisionPointRec(GetMousePosition(), toggle));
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
    Editor preview = draft_edit;
    Editor *editor = modal ? &preview : &draft_edit;
    int meta_bottom;
    if (showing_question) {
        meta_bottom = draw_question(panel_bottom, !modal && !action_pending());
    } else {
        int field_width = chat_width - (view.id ? 4 : 2) * COMPOSER_ICON_WIDTH;
        update_field(editor, (Text_Buffer){.grow = &draft}, layout, panel_bottom, field_width,
                     draft_enabled && !modal, true, dropped);
        if (toggled) draft_edit.focused = draft_was_focused;
        meta_bottom = (int)layout->rect.y - COMPOSER_GAP;
    }
    int meta_top = prompt_metadata(meta_bottom, agent, false);
    const char *status = chat_status();
    Provider_Error error = describe_provider_error(status == view.status || status == action_status ? status : NULL);
    int status_height = error.summary ? layout_provider_error(error, agent, 0, false, false) : status ? line_height : 0;
    int status_y = meta_top - ui(STATUS_GAP) - status_height;
    Job_Panel_Layout jobs = {0};
    int jobs_bottom = status_y - ui(BUBBLE_GAP);
    measure_job_panel(&jobs, jobs_bottom, workspace_bottom);
    int transcript_bottom = jobs.count ? jobs_bottom - jobs.header_height - jobs.body_height : status_y;
    draw_transcript(chat_margin, transcript_bottom);
    draw_job_panel(&jobs, jobs_bottom, !modal && !action_pending());
    for (size_t i = 0; i < jobs.count; ++i) aids_string_builder_free(&jobs.rows[i].text);
    if (error.summary) layout_provider_error(error, agent, status_y, true, !modal);
    else if (status) draw_status(status_y, status);
    prompt_metadata(meta_bottom, agent, true);
    if (view.id) draw_context(context_bottom - CONTEXT_SIZE / 2, agent);
    if (!showing_question) draw_composer(editor, layout, agent, draft_enabled, modal, draft_was_focused);
    draw_burger(toggle, !modal);
    if ((tip.agent || tip.text) && !modal) draw_agent_tooltip(tip, workspace_bottom);
}

static void update(float delta_seconds) {
    if (!tried_manager) {
        tried_manager = true;
        if (!manager) manager = agent_namespaces_open(chat_resources);
        voice_settings_read = voice_settings_load(&voice_settings);
        model_catalog_error = model_catalog_load(&model_catalog);
        if (!manager) registry_notice = "Could not initialize the agent registry. See the terminal.";
    }
    if (manager) agent_namespaces_tick(manager);
    connections_pump(&connections);
    voice_microphone_poll(&microphone_check);
    voice_validation_poll(&speech_check);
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
    int bottom = GetScreenHeight() - host_bottom_inset;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, clanker_gruber.bg);
    animation_step = delta_seconds * CONTROL_FADE_RATE;
    over_field = over_message = over_control = false;
    layout_chat();
    double now = GetTime();
    bool editor_was_open = agent_editor.open, settings_was_open = settings_open, picker_was_open = folder_picker.path != NULL;
    // Consume this frame's drop even if it missed the composer.
    bool has_drop = IsFileDropped();
    FilePathList dropped = has_drop ? LoadDroppedFiles() : (FilePathList){0};
    bool file_was_enlarged = enlarged_file[0] != 0;
    bool folder_menu_was_open = folder_context.menu != 0, folder_confirm_was_open = folder_context.confirm != 0;
    bool job_confirm_was_open = job_confirm.job != 0;
    bool todo_menu_was_open = todo_menu.ns != 0, todo_editor_was_open = todo_editor.mode != TODO_DIALOG_NONE;
    draw_chat(bottom, has_drop ? &dropped : NULL);
    if (has_drop) UnloadDroppedFiles(dropped);
    if (file_was_enlarged) {
        over_control = over_message = over_field = false;
        draw_enlarged_file(bottom);
    } else if (todo_editor.mode) {
        over_control = over_message = over_field = false;
        draw_todo_editor(bottom, todo_editor_was_open);
    } else if (todo_menu.ns) {
        over_control = over_message = over_field = false;
        draw_todo_menu(bottom, todo_menu_was_open);
    } else if (job_confirm.job) {
        over_control = over_message = over_field = false;
        draw_job_confirmation(bottom, job_confirm_was_open);
    } else if (folder_context.confirm) {
        over_control = over_message = over_field = false;
        draw_folder_confirmation(bottom, folder_confirm_was_open);
    } else if (folder_context.menu) {
        over_control = false;
        draw_folder_menu(bottom, folder_menu_was_open);
    } else if (settings_open) {
        over_control = false;
        draw_settings(bottom, settings_was_open);
    } else if (folder_picker.path) {
        over_control = false;
        draw_folder_picker(bottom, picker_was_open);
    } else if (agent_editor.open) {
        over_control = false;
        draw_editor(bottom, editor_was_open);
    }
    while (GetCharPressed()) {}
    SetMouseCursor(over_field ? MOUSE_CURSOR_IBEAM :
                   over_message || over_control ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
    if (!manager) return;
    if (todo_action.ns) {
        const char *error = agent_namespaces_todo_change(manager, todo_action.ns, &todo_action.change);
        if (todo_action.from_dialog) {
            if (error) snprintf(todo_editor.error, sizeof todo_editor.error, "%s", error);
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
