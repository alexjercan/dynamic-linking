#define _POSIX_C_SOURCE 200809L

#include "../../src/module.h"
#include "../../src/ui.h"
#include "agent_ipc.h"
#include "connections.h"
#include "voice_capture.h"

#include <limits.h>

#define AIDS_IMPLEMENTATION
#include "../../vendor/aids.h"
#undef AIDS_IMPLEMENTATION

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <raylib.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CHAT_MARGIN 18
#define COMPACT_MARGIN 12
#define COMPACT_WIDTH 700
#define NARROW_WIDTH 520
#define STATUS_GAP 6
#define BUBBLE_PADDING 10
#define BUBBLE_GAP 8
#define COPY_NOTICE_SECONDS 1.5
#define TRANSCRIPT_SCROLL_STEP 48
#define TRANSCRIPT_SCROLLBAR_WIDTH 4
#define TRANSCRIPT_THUMB_MIN 24
#define SIDEBAR_WIDTH 360
#define COMPACT_SIDEBAR_WIDTH 280
#define NARROW_SIDEBAR_WIDTH 220
#define SIDEBAR_PADDING 12
#define SIDEBAR_ROW_HEIGHT 36
#define SIDEBAR_ROW_GAP 3
#define MENU_WIDTH 31
#define MENU_HEIGHT 28
#define TOOLTIP_WIDTH 320
#define COMPACT_TOOLTIP_WIDTH 250
#define NARROW_TOOLTIP_WIDTH 190
#define COMPOSER_GAP 8
#define COMPOSER_ICON_WIDTH 30
#define COMPOSER_CANCEL_WIDTH 68
#define COMPOSER_CANCEL_LABEL "Cancel"
enum {
    SMALL_TEXT_SIZE = 17,
    LABEL_SIZE = 19,
    BASE_TEXT_SIZE = 22,
    SIDEBAR_TITLE_SIZE = 23,
    CLOSE_ICON_SIZE = 26,
};
#define METADATA_SIZE SMALL_TEXT_SIZE
#define CONTEXT_SIZE SMALL_TEXT_SIZE
#define FIELD_HEIGHT 43
#define DIALOG_WIDTH 450
#define DIALOG_PADDING 18
#define DIALOG_LABEL_SIZE SMALL_TEXT_SIZE
#define DIALOG_ROW_HEIGHT 42
#define SETTINGS_WIDTH 640
#define SETTINGS_BUTTON_HEIGHT 39
#define SETTINGS_GAP 8
#define SETTINGS_CARD_PADDING 14
#define SETTINGS_QUOTA_HEIGHT 48
#define ACTIVITY_DOT_SECONDS 0.35
#define BASE_LINE_HEIGHT 29
#define BASE_WINDOW_WIDTH 960.0f
#define MIN_UI_SCALE 0.8f
#define MAX_UI_SCALE 1.4f
#define REFRESH_SECONDS 0.25
#define RETRY_SECONDS 1.0
#define REQUEST_SECONDS 3.0
#define AGENT_HISTORY_PACKETS_PER_PUMP 16
#define NULL_DEVICE "/dev/null"
#define PROMPT_MAX_ROWS 5
#define FIELD_PADDING 4
#define CONTROL_FADE_RATE 12.0f
#define CARET_PERIOD 1.0

extern char **environ;

// Palette: https://github.com/blazkowolf/gruber-darker.nvim

// The service owns the agents, selection, and transcripts. This state is disposable.
static Agent_Reply view;
static Aids_String_Builder transcript = {.items.item_size = 1};
static bool transcript_loading;
static bool transcript_layout_dirty = true;
typedef struct { size_t byte; int y; } Transcript_Row;
static Aids_Array transcript_rows = {.item_size = sizeof(Transcript_Row)};
static int transcript_layout_width, transcript_height;
static bool connected;
static const char *transport_notice;
static const char *notice;
static const char text_limit_notice[] = "Text field is full.";
static char action_status[AGENT_STATUS_CAP];
static char transport_detail[AGENT_STATUS_CAP];
static double next_refresh, next_spawn;
static pid_t service_child;

// Every generation runs in the loader process, so getpid() names the same directory.
static char agent_dir[sizeof ((struct sockaddr_un *)0)->sun_path];
static char agent_socket[sizeof ((struct sockaddr_un *)0)->sun_path];

static struct {
    int fd;
    enum { CONNECTING, SENDING, RECEIVING, RECEIVING_HISTORY } phase;
    Agent_Request request;
    Agent_Reply reply;
    size_t history_left, live_left;
    bool history_changed;
    double deadline;
} ipc = {.fd = -1};
static Agent_Request queued;
static Voice_Capture voice = {.capture = -1, .request = -1};
static char voice_notice[AGENT_STATUS_CAP];

static char draft[AGENT_PROMPT_CAP];
typedef struct {
    size_t caret, anchor;
    int top, left, columns;
    bool focused, dragging, row_end;
    float highlight;
    double blink_start;
} Editor;

static Editor draft_edit = {.focused = true};
static struct {
    bool open;
    uint32_t id;
    size_t harness, model, thinking, menu_cursor;
    enum { NO_MENU, HARNESS_MENU, MODEL_MENU } menu;
    char name[AGENT_NAME_CAP];
    char existing_model[AGENT_MODEL_CAP];
    size_t existing_harness;
    Editor name_edit;
} agent_editor;
static Connections connections;
static bool settings_open;
static int settings_scroll;

static bool chat_modal_open(void) {
    return agent_editor.open || settings_open;
}

static const Agent_Summary *selected_agent(void) {
    static const Agent_Summary none;
    return view.id ? &view.agents[view.id - 1] : &none;
}
static bool sidebar_open = true;
static int sidebar_top;
static struct {
    int offset;
    float grab;
    bool detached, dragging;
} transcript_scroll;

static void follow_transcript(void) {
    transcript_scroll.offset = 0;
    transcript_scroll.detached = transcript_scroll.dragging = false;
}

static bool all_tools_open;
static uint64_t tool_override;
static const Color tool_fill = {0x1d, 0x2d, 0x23, 255};
static const Color tool_accent = {0x9b, 0xd1, 0x9f, 255};
static const Color failed_tool_fill = {0x38, 0x22, 0x24, 255};
static const Color error_color = {0xf4, 0x38, 0x41, 255};
static Font chat_fonts[CLOSE_ICON_SIZE + 1];
static const int chat_font_sizes[] = {
    SMALL_TEXT_SIZE, LABEL_SIZE, BASE_TEXT_SIZE, SIDEBAR_TITLE_SIZE, CLOSE_ICON_SIZE,
};
static bool tried_font, font_ready;
static float ui_scale;
static int chat_width, chat_margin, text_size, line_height, cell_width;
static int sidebar_width;
static float animation_step;
static bool over_field, over_message, over_control;
static double copy_notice_until;

static bool load_chat_fonts(void) {
    if (tried_font) return font_ready;
    tried_font = true;
    // Rasterize each size directly instead of shrinking a large glyph atlas.
    for (size_t i = 0; i < sizeof chat_font_sizes / sizeof chat_font_sizes[0]; ++i) {
        int size = chat_font_sizes[i];
        Font font;
        if (!clanker_load_ui_font(&font, size)) return false;
        SetTextureFilter(font.texture, TEXTURE_FILTER_POINT);
        chat_fonts[size] = font;
    }
    font_ready = true;
    return true;
}

static int ui(int pixels) {
    return (int)(pixels * ui_scale + 0.5f);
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
    text_size = BASE_TEXT_SIZE;
    line_height = BASE_LINE_HEIGHT;
    cell_width = (int)MeasureTextEx(chat_fonts[text_size], "M", text_size, 0).x + 1;
}

static void draw_text(const char *text, int x, int y, Color color) {
    DrawTextEx(chat_fonts[text_size], text, (Vector2){x, y}, text_size, 0, color);
}

#define COUNT_OF(array) (sizeof (array) / sizeof (array)[0])
#define OPENAI_CODEX_PROVIDER "openai-codex"
#define HARNESS(id, label, provider, models, levels) \
    {id, label, provider, models, COUNT_OF(models), {levels}, \
     COUNT_OF(((const char *[]){levels}))}

typedef struct {
    const char *id, *label;
} Model_Option;

static const Model_Option pi_models[] = {
    {OPENAI_CODEX_PROVIDER "/gpt-6.2-sol", "GPT 6.2 Sol"},
    {OPENAI_CODEX_PROVIDER "/gpt-6-luna", "GPT 6 Luna"},
};
static const Model_Option claude_models[] = {
    {"opus", "Claude Opus"}, {"sonnet", "Claude Sonnet"}, {"haiku", "Claude Haiku"},
};
static const Model_Option agy_models[] = {{"gemini-4-neon", "Gemini 4 Neon"}};

static const struct {
    const char *id, *label, *model_provider;
    const Model_Option *models;
    size_t model_count;
    const char *levels[AGENT_THINKING_LEVEL_LIMIT];
    size_t level_count;
} harnesses[] = {
    HARNESS(AGENT_PROVIDER_PI, "pi", NULL, pi_models, AGENT_PI_THINKING_LEVELS),
    HARNESS(AGENT_PROVIDER_CLAUDE, "Claude Code", "anthropic", claude_models,
            AGENT_CLAUDE_THINKING_LEVELS),
    HARNESS(AGENT_PROVIDER_AGY, "AGY", "google", agy_models, AGENT_AGY_THINKING_LEVELS),
};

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

static void reap_service(void) {
    if (service_child <= 0) return;
    pid_t result = waitpid(service_child, NULL, WNOHANG);
    if (result == service_child || (result < 0 && errno == ECHILD)) {
        service_child = 0;
    }
}

static void close_request(void) {
    if (ipc.fd >= 0) close(ipc.fd);
    ipc.fd = -1;
}

__attribute__((destructor)) static void unload(void) {
    connections_destroy(&connections);
    voice_cancel(&voice);
    close_request();
    aids_string_builder_free(&transcript);
    aids_array_free(&transcript_rows);
    reap_service();
    for (size_t i = 0; i < COUNT_OF(chat_font_sizes); ++i) {
        Font font = chat_fonts[chat_font_sizes[i]];
        if (font.texture.id) UnloadFont(font);
    }
}

static bool set_agent_paths(void) {
    long loader = (long)getpid();
    int dir = snprintf(agent_dir, sizeof agent_dir, AGENT_DIR_FORMAT, loader);
    int path = snprintf(agent_socket, sizeof agent_socket, AGENT_DIR_FORMAT "/" AGENT_SOCKET_NAME,
                        loader);
    return dir > 0 && (size_t)dir < sizeof agent_dir && path > 0 && (size_t)path < sizeof agent_socket;
}

static void start_service(double now) {
    if (service_child > 0 || now < next_spawn) return;
    next_spawn = now + REQUEST_SECONDS;
    posix_spawn_file_actions_t actions;
    int result = posix_spawn_file_actions_init(&actions);
    if (result == 0) {
        result = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO,
                                                 NULL_DEVICE, O_RDONLY, 0);
        if (result == 0) {
            char *argv[] = {AGENT_SERVICE_PATH, agent_socket, NULL};
            pid_t child;
            result = posix_spawn(&child, AGENT_SERVICE_PATH, &actions, NULL, argv, environ);
            if (result == 0) service_child = child;
        }
        posix_spawn_file_actions_destroy(&actions);
    }
    if (result == 0) {
        transport_notice = "Starting agent service...";
    } else {
        snprintf(transport_detail, sizeof transport_detail, "Could not start %s: %s",
                 AGENT_SERVICE_PATH, strerror(result));
        transport_notice = transport_detail;
    }
}

// A refresh is a GET of the selected agent. Every other request is a user action.
static bool is_action(const Agent_Request *request) {
    return request->command != AGENT_GET || request->id != AGENT_SELECTED_ID;
}

static void request_failed(const char *message, double now) {
    if (is_action(&ipc.request)) {
        notice = ipc.phase >= RECEIVING ? "No reply; action may have run. Not retried." : message;
    } else if (queued.command != 0) {
        notice = "Connection lost before action was sent.";
        queued.command = 0;
    }
    close_request();
    if (transcript_loading) {
        aids_string_builder_clear(&transcript);
        transcript_loading = false;
        transcript_layout_dirty = true;
    }
    view.history_end = 0;
    connected = false;
    transport_notice = message;
    next_refresh = now + RETRY_SECONDS;
}

static void connect_failed(int error, double now) {
    request_failed("Agent service unavailable.", now);
    // These errors mean there was no listener. A full listen queue is not absence.
    if (error == ENOENT || error == ECONNREFUSED) start_service(now);
}

static void open_request(const Agent_Request *request, double now) {
    ipc.request = *request;
    ipc.request.history_id = view.id;
    ipc.request.history_at = view.history_end;
    ipc.phase = CONNECTING;
    ipc.deadline = now + REQUEST_SECONDS;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (!set_agent_paths()) {
        request_failed("Agent socket path is too long.", now);
        return;
    }
    // A missing directory means no service yet. Anything else must be private to this user.
    struct stat info;
    if (lstat(agent_dir, &info) == 0 ? !agent_private_dir(agent_dir) : errno != ENOENT) {
        snprintf(transport_detail, sizeof transport_detail,
                 "%s is not a private directory owned by this user.", agent_dir);
        request_failed(transport_detail, now);
        return;
    }
    memcpy(address.sun_path, agent_socket, strlen(agent_socket) + 1);
    ipc.fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (ipc.fd < 0) {
        request_failed("Could not open agent socket.", now);
        return;
    }
    if (connect(ipc.fd, (const struct sockaddr *)&address, sizeof address) == 0) {
        ipc.phase = SENDING;
    } else if (errno != EINPROGRESS) {
        connect_failed(errno, now);
    }
}

static void accept_reply(Agent_Reply *reply, double now) {
    for (uint32_t i = 0; i < reply->count; ++i) {
        Agent_Summary *agent = &reply->agents[i];
        agent->name[sizeof agent->name - 1] = '\0';
        agent->provider[sizeof agent->provider - 1] = '\0';
        agent->model[sizeof agent->model - 1] = '\0';
        agent->thinking[sizeof agent->thinking - 1] = '\0';
    }
    reply->status[sizeof reply->status - 1] = '\0';
    if (reply->id != view.id) {
        all_tools_open = false;
        tool_override = 0;
        if (voice_active(&voice)) {
            voice_cancel(&voice);
            notice = "Dictation stopped because the selected agent changed.";
        }
        follow_transcript();
        draft[0] = '\0';
    }
    if (reply->id != view.id || (reply->ok && ipc.request.command == AGENT_PROMPT)) {
        draft_edit = (Editor){.focused = true, .blink_start = now};
    }
    if (reply->ok && (ipc.request.command == AGENT_CREATE || ipc.request.command == AGENT_EDIT)) {
        agent_editor.open = false;
        draft_edit.focused = true;
        draft_edit.blink_start = now;
    }
    if (reply->ok && ipc.request.command == AGENT_PROMPT) {
        draft[0] = '\0';
        follow_transcript();
    }
    if (is_action(&ipc.request) && !reply->ok) {
        snprintf(action_status, sizeof action_status, "%s",
                 reply->status[0] ? reply->status : "Agent did not confirm the action.");
        notice = action_status;
    }
    view = *reply;
    close_request();
    connected = true;
    transport_notice = NULL;
    next_refresh = now + REFRESH_SECONDS;
}

static void pump_request(double now) {
    if (ipc.fd < 0) return;
    if (now >= ipc.deadline) {
        request_failed("Agent request timed out.", now);
        return;
    }
    if (ipc.phase == CONNECTING) {
        struct pollfd poll_fd = {.fd = ipc.fd, .events = POLLOUT};
        if (poll(&poll_fd, 1, 0) <= 0) return;
        int error = 0;
        socklen_t size = sizeof error;
        if (getsockopt(ipc.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0) error = errno;
        if (error != 0) {
            connect_failed(error, now);
            return;
        }
        ipc.phase = SENDING;
    }
    if (ipc.phase == SENDING) {
        ssize_t size = send(ipc.fd, &ipc.request, sizeof ipc.request, MSG_NOSIGNAL);
        if (size < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (size != (ssize_t)sizeof ipc.request) {
            if (size >= 0) ipc.phase = RECEIVING;
            request_failed("Could not send agent request.", now);
            return;
        }
        // Never send this packet again, even if the peer closes without a reply.
        ipc.phase = RECEIVING;
    }
    if (ipc.phase == RECEIVING) {
        Agent_Reply *r = &ipc.reply;
        ssize_t size = recv(ipc.fd, r, sizeof *r, MSG_TRUNC);
        if (size < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (size != (ssize_t)sizeof *r || r->count > AGENT_LIMIT || r->id > r->count ||
            r->history_at > r->history_end || r->history_end >= SIZE_MAX ||
            r->live_size >= SIZE_MAX - r->history_end ||
            (r->history_at && (r->id != view.id || r->history_at != view.history_end ||
                              r->history_at >= transcript.items.count))) {
            request_failed("Agent reply missing or invalid. Restart Clanker after rebuilding.", now);
            return;
        }
        ipc.history_changed = r->id != view.id || r->history_end != r->history_at ||
                              r->history_at + r->live_size + 1 != transcript.items.count;
        ipc.history_left = r->history_end - r->history_at;
        ipc.live_left = r->live_size;
        transcript.items.count = r->history_at;
        transcript_loading = true;
        ipc.phase = RECEIVING_HISTORY;
    }
    for (unsigned i = 0; i < AGENT_HISTORY_PACKETS_PER_PUMP && (ipc.history_left || ipc.live_left); ++i) {
        unsigned char bytes[AGENT_HISTORY_CHUNK];
        size_t *left = ipc.history_left ? &ipc.history_left : &ipc.live_left;
        size_t expected = *left > sizeof bytes ? sizeof bytes : *left;
        ssize_t size = recv(ipc.fd, bytes, sizeof bytes, MSG_TRUNC);
        if (size < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (size != (ssize_t)expected || (transcript.items.count == 0 && bytes[0] != AGENT_RECORD_SEPARATOR) ||
            memchr(bytes, 0, expected)) {
            request_failed("Agent transcript packet missing or invalid.", now);
            return;
        }
        if (!ipc.history_changed) {
            ipc.history_changed = memcmp(transcript.items.items + transcript.items.count, bytes, expected) != 0;
        }
        if (aids_string_builder_append_slice(&transcript, aids_string_slice_from_parts(bytes, expected)) != AIDS_OK) {
            request_failed("Could not allocate chat transcript.", now);
            return;
        }
        *left -= expected;
        ipc.deadline = now + REQUEST_SECONDS;
    }
    if (ipc.history_left || ipc.live_left) return;
    if (aids_string_builder_appendc(&transcript, '\0') != AIDS_OK) {
        request_failed("Could not allocate chat transcript.", now);
        return;
    }
    transcript_loading = false;
    transcript_layout_dirty |= ipc.history_changed;
    accept_reply(&ipc.reply, now);
}

static bool action_pending(void) {
    return queued.command != 0 || (ipc.fd >= 0 && is_action(&ipc.request));
}

static bool queue_action(enum Agent_Command command, uint32_t id) {
    if (!connected || action_pending()) return false;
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

static bool replace_selection(Editor *e, char *text, size_t capacity, Aids_String_Slice insert) {
    size_t start = selection_start(e), end = selection_end(e), length = strlen(text);
    if (insert.len >= capacity - (length - (end - start))) {
        notice = text_limit_notice;
        return false;
    }
    if (notice == text_limit_notice) notice = NULL;
    memmove(text + start + insert.len, text + end, length - end + 1);
    if (insert.len) memcpy(text + start, insert.str, insert.len);
    e->caret = e->anchor = start + insert.len;
    e->row_end = false;
    return true;
}

static bool append_dictation(const char *text) {
    const char *end = text + strlen(text);
    while (text < end && (*text == ' ' || *text == '\n' || *text == '\r' || *text == '\t')) ++text;
    while (end > text && (end[-1] == ' ' || end[-1] == '\n' || end[-1] == '\r' || end[-1] == '\t')) --end;
    if (text == end) return true;
    size_t tail = strlen(draft);
    bool separator = tail && draft[tail - 1] != ' ' && draft[tail - 1] != '\n' && draft[tail - 1] != '\t';
    size_t len = (size_t)(end - text);
    if (len + separator >= sizeof draft - tail) return false;
    size_t start = tail + separator;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)text[i];
        draft[start + i] = c < 32 || c == 127 ? ' ' : (char)c;
    }
    if (separator) draft[tail] = ' ';
    draft[start + len] = '\0';
    if (draft_edit.caret == tail && draft_edit.anchor == tail) {
        draft_edit.caret = draft_edit.anchor = start + len;
        draft_edit.row_end = false;
        draft_edit.columns = 0; // Reveal the new end on the next layout.
    }
    return true;
}

static void poll_voice(void) {
    if (!chat_modal_open() && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) &&
        IsKeyPressed(KEY_R)) {
        if (voice.recording) {
            voice_stop(&voice);
        } else if (!voice_active(&voice)) {
            if (!view.id || action_pending()) {
                notice = "Select an agent before starting dictation.";
            } else {
                int result = voice_start(&voice);
                if (result) {
                    snprintf(voice_notice, sizeof voice_notice, "Could not start %s: %s",
                             VOICE_CAPTURE_COMMAND, strerror(result));
                    notice = voice_notice;
                } else {
                    notice = NULL;
                    draft_edit.focused = true;
                    draft_edit.blink_start = GetTime();
                }
            }
        }
    }
    Voice_Reply reply = {0};
    const char *error = voice_poll(&voice, &reply);
    if (!error && reply.ok && !append_dictation(reply.text)) error = "Dictation stopped: prompt is full.";
    if (error) {
        snprintf(voice_notice, sizeof voice_notice, "%s", error);
        notice = voice_notice;
        voice_cancel(&voice);
    }
}

static void paste(Editor *e, char *text, size_t capacity, bool multiline) {
    const char *clipboard = GetClipboardText();
    if (!clipboard) return;
    // Normalize line endings and keep only complete UTF-8 codepoints.
    unsigned char buffer[AGENT_PROMPT_CAP];
    size_t available = capacity - 1 - strlen(text) + selection_end(e) - selection_start(e);
    size_t length = 0;
    for (const char *p = clipboard; *p;) {
        int bytes;
        int cp = GetCodepointNext(p, &bytes);
        if (cp == '\r' || cp == '\n' || cp == '\t') {
            if (length == available) {
                notice = text_limit_notice;
                return;
            }
            buffer[length++] = multiline && cp != '\t' ? '\n' : ' ';
            if (cp == '\r' && p[1] == '\n') ++p;
        } else if (cp >= 32 && cp != 127 && (cp != '?' || *p == '?')) {
            if ((size_t)bytes > available - length) {
                notice = text_limit_notice;
                return;
            }
            memcpy(buffer + length, p, (size_t)bytes);
            length += (size_t)bytes;
        }
        p += bytes;
    }
    if (length) replace_selection(e, text, capacity, (Aids_String_Slice){buffer, length});
}

typedef struct { size_t start, end; } Text_Row;
typedef struct {
    Text_Row rows[AGENT_PROMPT_CAP];
    int count, columns, visible;
    Rectangle rect;
} Text_Layout;

static void layout_field(Text_Layout *l, const char *text, int y, int width, bool multiline) {
    l->columns = clamp((width - 2 * FIELD_PADDING - 2) / cell_width, 1, AGENT_PROMPT_CAP);
    size_t start = 0, end = 0;
    l->count = 0;
    for (int col = 0;;) {
        if (!text[end] || text[end] == '\n' || (multiline && col == l->columns)) {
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
    l->visible = clamp(l->count, 1, multiline ? PROMPT_MAX_ROWS : 1);
    int height = (l->rect.height > 0 && !multiline ? (int)l->rect.height : FIELD_HEIGHT) +
                 (l->visible - 1) * line_height;
    l->rect.y = multiline ? y - height : y;
    l->rect.width = width;
    l->rect.height = height;
}

static int caret_row(const Text_Layout *l, const Editor *e) {
    // A soft wrap shares one byte offset between the end of one row and the next start.
    int row = 0;
    while (row + 1 < l->count && l->rows[row + 1].start <= e->caret) {
        if (e->row_end && l->rows[row].end == e->caret) break;
        ++row;
    }
    return row;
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

static bool edit_keys(Editor *e, char *text, size_t capacity, const Text_Layout *l, bool multiline) {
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
            char selection[AGENT_PROMPT_CAP];
            memcpy(selection, text + start, end - start);
            selection[end - start] = '\0';
            SetClipboardText(selection);
            if (IsKeyPressed(KEY_X)) replace_selection(e, text, capacity, (Aids_String_Slice){0});
            else changed = false;
        }
    } else if (ctrl && IsKeyPressed(KEY_V)) {
        paste(e, text, capacity, multiline);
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
        replace_selection(e, text, capacity, (Aids_String_Slice){0});
    } else if (multiline && shift && key_step(KEY_ENTER)) {
        unsigned char newline = '\n';
        replace_selection(e, text, capacity, (Aids_String_Slice){&newline, 1});
    } else {
        changed = false;
    }
    for (int cp = GetCharPressed(); cp; cp = GetCharPressed()) {
        if (ctrl || cp < 32 || cp == 127) continue;
        int bytes;
        const char *utf8 = CodepointToUTF8(cp, &bytes);
        changed |= replace_selection(e, text, capacity, (Aids_String_Slice){
            (unsigned char *)utf8, (size_t)bytes});
    }
    return changed;
}

static void update_field(Editor *e, char *text, size_t capacity, Text_Layout *l,
                         int y, int width, bool enabled, bool multiline) {
    layout_field(l, text, y, width, multiline);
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
    if (enabled && e->focused) {
        if (edit_keys(e, text, capacity, l, multiline)) {
            layout_field(l, text, y, width, multiline);
            reveal = true;
        }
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
    int x = (int)r.x + FIELD_PADDING, y = (int)r.y + (first_height - text_size) / 2;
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
            DrawTextCodepoint(chat_fonts[text_size], cp, (Vector2){px, y}, text_size,
                              enabled ? clanker_gruber.text : clanker_gruber.muted);
            pos += (size_t)bytes;
        }
        if (text[line.end] == '\n' && line.end >= start && line.end < end) {
            DrawRectangle(px, y - 1, cell_width, line_height, selection);
        }
        if (show_caret && row == cursor_row) {
            int col = column_at(text, line.start, e->caret) - e->left;
            DrawRectangle(x + col * cell_width, y - 1, ui(2), text_size + 2, clanker_gruber.accent);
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
    Aids_String_Slice text, heading, preview;
    uint64_t tool_serial;
    bool user, tool_failed;
} Chat_Message;

static Chat_Message next_message(const char **cursor) {
    const char *start = *cursor;
    Chat_Message result = {0};
    bool is_tool = strncmp(start, AGENT_TRANSCRIPT_TOOL, sizeof AGENT_TRANSCRIPT_TOOL - 1) == 0;
    result.user = strncmp(start, AGENT_TRANSCRIPT_USER, sizeof AGENT_TRANSCRIPT_USER - 1) == 0;
    if (is_tool) start += sizeof AGENT_TRANSCRIPT_TOOL - 1;
    else if (result.user) start += sizeof AGENT_TRANSCRIPT_USER - 1;
    else if (strncmp(start, AGENT_TRANSCRIPT_ASSISTANT, sizeof AGENT_TRANSCRIPT_ASSISTANT - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_ASSISTANT - 1;
    } else if (*start == AGENT_RECORD_SEPARATOR) ++start;
    const char *end = strchr(start, AGENT_RECORD_SEPARATOR);
    if (!end) end = start + strlen(start);
    *cursor = end;
    if (is_tool) {
        char *heading;
        uint64_t serial = strtoull(start, &heading, 10);
        const char *nl = memchr(heading, '\n', (size_t)(end - heading));
        if (!serial || *heading != ' ' || !nl) return result;
        ++heading;
        const char *preview = nl + 1;
        const char *details = memchr(preview, '\n', (size_t)(end - preview));
        if (!details) return result;
        size_t heading_len = (size_t)(nl - heading);
        size_t failed_len = sizeof AGENT_TOOL_FAILED_LABEL - 1;
        result.tool_serial = serial;
        result.tool_failed = heading_len >= failed_len &&
                             memcmp(nl - failed_len, AGENT_TOOL_FAILED_LABEL, failed_len) == 0;
        result.heading = aids_string_slice_from_parts((const unsigned char *)heading, heading_len);
        result.preview = aids_string_slice_from_parts((const unsigned char *)preview, (size_t)(details - preview));
        start = details + 1;
    }
    result.text = aids_string_slice_from_parts((const unsigned char *)start, (size_t)(end - start));
    return result;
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

static bool handle_message_hover(Aids_String_Slice text, Rectangle box, int top, int bottom) {
    Vector2 mouse = GetMousePosition();
    if (mouse.y < top || mouse.y >= bottom || !CheckCollisionPointRec(mouse, box)) return false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        char *copy;
        if (aids_string_slice_to_cstr(&text, &copy) == AIDS_OK) {
            SetClipboardText(copy);
            free(copy);
            copy_notice_until = GetTime() + COPY_NOTICE_SECONDS;
        } else notice = "Could not copy message.";
    }
    return true;
}

static int layout_bubble(Chat_Message message, int y, int top, int bottom, bool draw) {
    if (!message.text.len) return 0;
    const char *text = (const char *)message.text.str;
    int padding = ui(BUBBLE_PADDING);
    int columns = clamp((chat_width - 2 * padding) / cell_width, 1, INT_MAX);
    int rows = 0;
    for (size_t pos = 0; pos < message.text.len; ++rows) {
        pos = bubble_row(text, pos, message.text.len, columns);
        if (pos < message.text.len && text[pos] == '\n') ++pos;
    }
    int height = rows * line_height + 2 * padding;
    if (draw && y + height > top && y < bottom) {
        int x = chat_margin;
        Rectangle box = {x, y, chat_width, height};
        bool under_toggle = !sidebar_open && CheckCollisionPointRec(GetMousePosition(), sidebar_toggle());
        bool hover = !chat_modal_open() && !under_toggle &&
                     handle_message_hover(message.text, box, top, bottom);
        over_message |= hover;
        Color fill = message.tool_serial ? (message.tool_failed ? failed_tool_fill : tool_fill) :
                     message.user ? clanker_gruber.user : clanker_gruber.surface;
        DrawRectangleRec(box, hover ? clanker_gruber.hover : fill);
        if (message.user) DrawRectangle(x, y, ui(3), height, clanker_gruber.user_accent);
        y += padding;
        for (size_t pos = 0; pos < message.text.len && y < bottom; y += line_height) {
            size_t end = bubble_row(text, pos, message.text.len, columns);
            if (y + line_height > top) {
                int px = x + padding;
                for (; pos < end; px += cell_width) {
                    int bytes;
                    int cp = GetCodepointNext(text + pos, &bytes);
                    if (cp >= 32) DrawTextCodepoint(chat_fonts[text_size], cp, (Vector2){px, y}, text_size, clanker_gruber.text);
                    pos += (size_t)bytes;
                }
            }
            pos = end;
            if (pos < message.text.len && text[pos] == '\n') ++pos;
        }
    }
    return height + ui(BUBBLE_GAP);
}

static void fitted_label(const char *text, int x, int cy, int width, int size, Color color);

static bool tool_is_open(uint64_t serial) {
    return all_tools_open != (tool_override == serial);
}

static int layout_transcript_row(Chat_Message message, int y, int top, int bottom, bool draw) {
    if (!message.tool_serial) return layout_bubble(message, y, top, bottom, draw);
    int padding = ui(BUBBLE_PADDING), gap = ui(BUBBLE_GAP);
    int height = line_height + padding;
    bool expanded = tool_is_open(message.tool_serial) && message.text.len;
    if (draw && y + height > top && y < bottom) {
        Rectangle box = {chat_margin, y, chat_width, height};
        Vector2 mouse = GetMousePosition();
        bool under_toggle = !sidebar_open && CheckCollisionPointRec(mouse, sidebar_toggle());
        bool hover = message.text.len && !chat_modal_open() && !under_toggle &&
                     mouse.y >= top && mouse.y < bottom && CheckCollisionPointRec(mouse, box);
        over_message |= hover;
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            tool_override = tool_override == message.tool_serial ? 0 : message.tool_serial;
            transcript_layout_dirty = true;
        }
        Color fill = message.tool_failed ? failed_tool_fill : tool_fill;
        Color accent = message.tool_failed ? error_color : tool_accent;
        DrawRectangleRec(box, hover ? clanker_gruber.hover : fill);
        DrawRectangle(chat_margin, y, ui(3), height, accent);
        const char *indicator = !message.text.len ? "" : expanded ? "- " : "+ ";
        char heading[AGENT_TOOL_HEADING_CAP + AGENT_TOOL_PREVIEW_CAP + 8];
        snprintf(heading, sizeof heading, "%sTool: %.*s%s%.*s", indicator,
                 (int)message.heading.len, message.heading.str, message.preview.len ? ": " : "",
                 (int)message.preview.len, message.preview.str);
        fitted_label(heading, chat_margin + padding, y + height / 2, chat_width - 2 * padding,
                     SMALL_TEXT_SIZE, accent);
    }
    return height + gap + (expanded ? layout_bubble(message, y + height + gap, top, bottom, draw) : 0);
}

static Rectangle transcript_thumb(Rectangle track, int content_height, int max_offset) {
    Rectangle thumb = track;
    float height = track.height * track.height / content_height;
    float minimum = ui(TRANSCRIPT_THUMB_MIN);
    // Leave room to drag, even when the viewport is very short.
    if (minimum > track.height / 2) minimum = track.height / 2;
    thumb.height = height < minimum ? minimum : height;
    thumb.y += (track.height - thumb.height) * transcript_scroll.offset / max_offset;
    return thumb;
}

static void set_transcript_offset(int offset, int max_offset) {
    transcript_scroll.offset = clamp(offset, 0, max_offset);
    transcript_scroll.detached = transcript_scroll.offset < max_offset;
}

static bool update_transcript_scroll(Rectangle area, Rectangle gutter, Rectangle track,
                                     int content_height, bool enabled) {
    int max_offset = content_height > (int)area.height ? content_height - (int)area.height : 0;
    transcript_scroll.offset = transcript_scroll.detached ? clamp(transcript_scroll.offset, 0, max_offset) : max_offset;
    if (!enabled || !max_offset || !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) transcript_scroll.dragging = false;
    if (!enabled || !max_offset) return false;

    Vector2 mouse = GetMousePosition();
    bool hover = CheckCollisionPointRec(mouse, gutter);
    float wheel = hover || CheckCollisionPointRec(mouse, area) ? GetMouseWheelMove() : 0;
    if (wheel) set_transcript_offset(transcript_scroll.offset - (int)(wheel * ui(TRANSCRIPT_SCROLL_STEP)), max_offset);
    if (key_step(KEY_PAGE_UP)) set_transcript_offset(transcript_scroll.offset - (int)area.height, max_offset);
    if (key_step(KEY_PAGE_DOWN)) set_transcript_offset(transcript_scroll.offset + (int)area.height, max_offset);

    Rectangle thumb = transcript_thumb(track, content_height, max_offset);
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

static bool measure_transcript(const char *text, int top, int bottom) {
    transcript_rows.count = 0;
    transcript_height = 0;
    for (const char *p = text; *p;) {
        Transcript_Row row = {.byte = (size_t)(p - text), .y = transcript_height};
        int height = layout_transcript_row(next_message(&p), 0, top, bottom, false);
        if (!height) continue;
        if (aids_array_append(&transcript_rows, &row) != AIDS_OK) {
            notice = "Could not lay out chat transcript.";
            return false;
        }
        transcript_height += height;
    }
    transcript_layout_width = chat_width;
    transcript_layout_dirty = false;
    return true;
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

static void draw_transcript(int top, int bottom) {
    if (transcript_loading) return;
    const char *text = (const char *)transcript.items.items;
    if (bottom <= top || !transcript.items.count || !*text) {
        transcript_scroll.dragging = false;
        return;
    }
    bool modal = chat_modal_open();
    if (!modal && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_O)) {
        all_tools_open = !all_tools_open;
        tool_override = 0;
        transcript_layout_dirty = true;
    }
    if ((transcript_layout_dirty || transcript_layout_width != chat_width) && !measure_transcript(text, top, bottom)) return;
    Rectangle area = {chat_margin, top, chat_width, bottom - top};
    Rectangle gutter = {area.x + area.width, top, chat_margin, area.height};
    Rectangle track = {gutter.x + (chat_margin - ui(TRANSCRIPT_SCROLLBAR_WIDTH)) / 2, top,
                       ui(TRANSCRIPT_SCROLLBAR_WIDTH), area.height};
    bool under_toggle = !sidebar_open && CheckCollisionPointRec(GetMousePosition(), sidebar_toggle());
    bool active = update_transcript_scroll(area, gutter, track, transcript_height,
                                           !modal && (!under_toggle || transcript_scroll.dragging));
    over_control |= active;
    BeginScissorMode(chat_margin, top, chat_width, bottom - top);
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    size_t first = first_visible_row(rows, transcript_rows.count, transcript_scroll.offset);
    for (size_t i = first; i < transcript_rows.count; ++i) {
        int y = top - transcript_scroll.offset + rows[i].y;
        if (y >= bottom) break;
        const char *p = text + rows[i].byte;
        layout_transcript_row(next_message(&p), y, top, bottom, true);
    }
    EndScissorMode();
    if (transcript_height > bottom - top) {
        DrawRectangleRec(track, clanker_gruber.panel);
        DrawRectangleRec(transcript_thumb(track, transcript_height, transcript_height - (bottom - top)),
                         active ? clanker_gruber.muted : clanker_gruber.border);
    }
}

static const char *status_message(void) {
    if (notice) return notice;
    if (transport_notice) return transport_notice;
    if (view.status[0] && strcmp(view.status, AGENT_STATUS_READY) &&
        strcmp(view.status, AGENT_STATUS_WORKING) && strcmp(view.status, AGENT_STATUS_STARTING)) {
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

static bool action_button(Rectangle box, const char *text, bool enabled, bool primary) {
    bool hover = control_hover(box, enabled);
    Color fill = primary && enabled ? clanker_gruber.accent :
                 hover ? clanker_gruber.hover : clanker_gruber.surface;
    if (primary && hover) fill = ColorLerp(fill, clanker_gruber.text, 0.15f);
    DrawRectangleRec(box, fill);
    label(text, (int)(box.x + (box.width - text_width(text, LABEL_SIZE)) / 2),
          (int)(box.y + box.height / 2), LABEL_SIZE, !enabled ? clanker_gruber.disabled :
          primary ? clanker_gruber.bg : clanker_gruber.text);
    return click(hover);
}

static size_t thinking_index(size_t h, const char *level) {
    if (h >= COUNT_OF(harnesses)) return AGENT_THINKING_LEVEL_LIMIT;
    for (size_t i = 0; i < harnesses[h].level_count; ++i) {
        if (strcmp(harnesses[h].levels[i], level) == 0) return i;
    }
    return AGENT_THINKING_LEVEL_LIMIT;
}

static void open_editor(uint32_t id) {
    agent_editor.open = true;
    agent_editor.id = id;
    agent_editor.menu = NO_MENU;
    agent_editor.harness = harness_index(AGENT_PROVIDER_PI);
    agent_editor.model = 0;
    agent_editor.existing_model[0] = '\0';
    agent_editor.name[0] = '\0';
    agent_editor.thinking = thinking_index(agent_editor.harness, AGENT_THINKING_MEDIUM);
    if (id) {
        const Agent_Summary *agent = &view.agents[id - 1];
        size_t h = harness_index(agent->provider);
        agent_editor.harness = agent_editor.existing_harness = h;
        agent_editor.thinking = thinking_index(h, agent->thinking);
        memcpy(agent_editor.name, agent->name, sizeof agent_editor.name);
        if (h < COUNT_OF(harnesses)) {
            size_t i = 0;
            while (i < harnesses[h].model_count && strcmp(agent->model, harnesses[h].models[i].id)) ++i;
            agent_editor.model = i;
            // Preserve explicit IDs already in use, even if they are not in the catalog.
            if (i == harnesses[h].model_count) {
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
    return harnesses[h].model_count + (h == agent_editor.existing_harness && agent_editor.existing_model[0]);
}

static Model_Option model_option(size_t i) {
    size_t h = agent_editor.harness;
    if (i >= model_count()) return (Model_Option){NULL, "Select a model"};
    if (i < harnesses[h].model_count) return harnesses[h].models[i];
    return (Model_Option){agent_editor.existing_model, agent_editor.existing_model};
}

static void select_harness(size_t h) {
    size_t old = agent_editor.harness;
    if (old == h) return;
    const char *level = old < COUNT_OF(harnesses) && agent_editor.thinking < harnesses[old].level_count ?
                        harnesses[old].levels[agent_editor.thinking] : AGENT_THINKING_MEDIUM;
    agent_editor.harness = h;
    agent_editor.model = 0;
    agent_editor.thinking = thinking_index(h, level);
    if (agent_editor.thinking >= harnesses[h].level_count) {
        agent_editor.thinking = thinking_index(h, AGENT_THINKING_MEDIUM);
    }
}

static void submit_editor(void) {
    size_t h = agent_editor.harness, t = agent_editor.thinking;
    const char *model = model_option(agent_editor.model).id;
    Aids_String_Slice name = aids_string_slice_from_cstr(agent_editor.name);
    aids_string_slice_trim(&name);
    if (!name.len) {
        notice = "Enter a name.";
        agent_editor.name_edit.focused = true;
        agent_editor.name_edit.blink_start = GetTime();
    } else if (h >= COUNT_OF(harnesses) || !model || t >= harnesses[h].level_count) {
        notice = "Select a harness, model, and thinking level.";
    } else if (queue_action(agent_editor.id ? AGENT_EDIT : AGENT_CREATE, agent_editor.id)) {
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
    size_t count = harness ? COUNT_OF(harnesses) : model_count();
    if (!count) return;
    size_t cursor = agent_editor.menu_cursor;
    if (handle_input && key_step(KEY_DOWN) && cursor + 1 < count) ++cursor;
    if (handle_input && key_step(KEY_UP) && cursor > 0) --cursor;
    agent_editor.menu_cursor = cursor;
    int row_height = 30, height = (int)count * row_height;
    int y = (int)(select.y + select.height);
    if (y + height > bottom) y = (int)select.y - height;
    Rectangle popup = {select.x, y, select.width, height};
    DrawRectangleRec(popup, clanker_gruber.panel);
    bool picked = handle_input && IsKeyPressed(KEY_ENTER);
    for (size_t i = 0; i < count; ++i) {
        Rectangle row = {select.x + 1, y + (int)i * row_height + 1, select.width - 2, row_height - 1};
        bool hover = control_hover(row, true);
        if (hover || i == cursor) DrawRectangleRec(row, hover ? clanker_gruber.hover : clanker_gruber.selected);
        fitted_label(harness ? harnesses[i].label : model_option(i).label, (int)row.x + 10,
                     (int)(row.y + row.height / 2), (int)row.width - 20, LABEL_SIZE,
                     i == cursor ? clanker_gruber.accent : clanker_gruber.text);
        if (handle_input && click(hover)) {
            cursor = i;
            picked = true;
        }
    }
    DrawRectangleLinesEx(popup, 1, clanker_gruber.border);
    if (picked) {
        if (harness) select_harness(cursor);
        else agent_editor.model = cursor;
    }
    if (handle_input && (picked || IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) agent_editor.menu = NO_MENU;
}

static void draw_editor(int bottom, bool accept_input) {
    bool editable = !action_pending();
    bool menu_open = agent_editor.menu != NO_MENU;
    if (accept_input && editable && IsKeyPressed(KEY_ESCAPE)) {
        if (!menu_open) {
            close_editor();
            return;
        }
        agent_editor.menu = NO_MENU;
    }
    bool controls = accept_input && editable && !menu_open;
    bool compact = bottom < 500;
    int header = compact ? 36 : 50, footer = compact ? 44 : 64;
    int label_top = compact ? 6 : 18, label_gap = compact ? 3 : 8;
    int field = compact ? 30 : DIALOG_ROW_HEIGHT, segment = compact ? 27 : 36;
    int label_row = label_top + DIALOG_LABEL_SIZE + label_gap;
    int pad_bottom = compact ? 8 : 22;
    const char *status = notice ? notice : transport_notice;
    int status_space = status ? SMALL_TEXT_SIZE + 4 : 0;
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
    label(agent_editor.id ? "Edit Agent" : "New Agent", left, y + header / 2, LABEL_SIZE, clanker_gruber.text);
    Rectangle close = {right - 24, y + (header - 24) / 2, 24, 24};
    bool close_hover = control_hover(close, controls);
    label("\xc3\x97", (int)close.x + 6, y + header / 2, CLOSE_ICON_SIZE,
          close_hover ? clanker_gruber.accent : clanker_gruber.muted);

    Text_Layout name = {.rect = {.x = left + 6, .height = field}};
    if (accept_input) {
        update_field(&agent_editor.name_edit, agent_editor.name, sizeof agent_editor.name, &name,
                     first_y, inner - 12, controls, false);
    } else {
        layout_field(&name, agent_editor.name, first_y, inner - 12, false);
    }
    DrawRectangle(left, first_y, inner, field, clanker_gruber.panel);
    DrawRectangleLinesEx((Rectangle){left, first_y, inner, field}, 1,
                         editable && !menu_open && agent_editor.name_edit.focused ?
                         clanker_gruber.accent : clanker_gruber.border);
    text_field(&agent_editor.name_edit, &name, agent_editor.name, "Agent name", editable);
    const char *keys[] = {"Name", "Harness", "Model", "Thinking"};
    for (size_t i = 0; i < COUNT_OF(keys); ++i) {
        label(keys[i], left, first_y - label_gap - DIALOG_LABEL_SIZE / 2 + (int)i * (field + label_row),
              DIALOG_LABEL_SIZE, clanker_gruber.muted);
    }
    size_t h = agent_editor.harness;
    if (select_box(harness, h < COUNT_OF(harnesses) ? harnesses[h].label : "Select a harness", controls,
                   agent_editor.menu == HARNESS_MENU)) {
        agent_editor.menu = HARNESS_MENU;
        agent_editor.menu_cursor = h < COUNT_OF(harnesses) ? h : 0;
    }
    bool has_models = model_count() > 0;
    if (select_box(model, model_option(agent_editor.model).label, controls && has_models,
                   agent_editor.menu == MODEL_MENU)) {
        agent_editor.menu = MODEL_MENU;
        agent_editor.menu_cursor = agent_editor.model < model_count() ? agent_editor.model : 0;
    }
    if (h < COUNT_OF(harnesses)) {
        int count = (int)harnesses[h].level_count, gap = 4, space = inner + gap;
        for (int i = 0; i < count; ++i) {
            Rectangle box = {left + i * space / count, effort_y,
                             (i + 1) * space / count - i * space / count - gap, segment};
            bool hover = control_hover(box, controls);
            if (click(hover)) agent_editor.thinking = (size_t)i;
            bool active = agent_editor.thinking == (size_t)i;
            DrawRectangleRec(box, active ? clanker_gruber.selected : hover ? clanker_gruber.hover : clanker_gruber.surface);
            if (active) DrawRectangleLinesEx(box, 1, clanker_gruber.accent);
            const char *text = thinking_label(harnesses[h].levels[i]);
            label(text, (int)(box.x + (box.width - text_width(text, SMALL_TEXT_SIZE)) / 2), effort_y + segment / 2,
                  SMALL_TEXT_SIZE, active ? clanker_gruber.accent : clanker_gruber.text);
        }
    }
    if (status) {
        fitted_label(status, left, actions_y - pad_bottom / 2 - SMALL_TEXT_SIZE / 2,
                     inner, SMALL_TEXT_SIZE, clanker_gruber.muted);
    }
    DrawLine(x, actions_y, x + w, actions_y, clanker_gruber.border);
    int button_height = compact ? 30 : 38, button_y = actions_y + (footer - button_height) / 2;
    bool cancel = action_button((Rectangle){left, button_y, 80, button_height}, "Cancel", controls, false);
    const char *save = agent_editor.id ? "Save Changes" : "Create Agent";
    int save_width = text_width(save, LABEL_SIZE) + 30;
    bool submit = action_button((Rectangle){right - save_width, button_y, save_width, button_height},
                                save, controls && connected, true);
    DrawRectangleLinesEx((Rectangle){x, y, w, height}, 1, clanker_gruber.border);
    if (agent_editor.menu != NO_MENU) {
        draw_dropdown(agent_editor.menu == HARNESS_MENU ? harness : model, menu_open, bottom);
    } else if (click(close_hover) || cancel) {
        close_editor();
    } else if (submit || (controls && connected && IsKeyPressed(KEY_ENTER))) {
        submit_editor();
    }
}

// State colors from the reference that are not in the shared palette.
static const Color working_color = {0x73, 0xc9, 0x36, 255};
typedef struct { const char *label; Color color; } Activity;

static Activity agent_activity(const Agent_Summary *agent) {
    if (!connected) return (Activity){"Disconnected", clanker_gruber.disabled};
    if (!agent->running) return (Activity){"Error", error_color};
    if (agent->busy) return (Activity){"Working", working_color};
    return (Activity){"Idle", clanker_gruber.accent};
}

static void open_settings(void) {
    settings_open = true;
    settings_scroll = 0;
    connections_start(&connections);
}

static Activity connection_activity(const ConnectionAccount *account) {
    switch (account->status) {
        case CONNECTION_CHECKING: return (Activity){"Checking...", clanker_gruber.muted};
        case CONNECTION_SIGNED_OUT: return (Activity){"Sign-in required", clanker_gruber.accent};
        case CONNECTION_CONNECTED: return (Activity){"Connected", working_color};
        case CONNECTION_UNAVAILABLE: break;
    }
    return (Activity){"Unavailable", clanker_gruber.muted};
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
    format_quota_period(period_label, sizeof period_label, period);
    snprintf(used, sizeof used, "%.0f%% used", percent);
    int left_width = width * 46 / 100;
    int used_width = text_width("100% used", SMALL_TEXT_SIZE);
    int track_x = x + left_width + SETTINGS_GAP;
    int track_width = width - left_width - used_width - 2 * SETTINGS_GAP;
    int cy = y + SMALL_TEXT_SIZE / 2;
    fitted_label(period_label, x, cy, left_width, SMALL_TEXT_SIZE, clanker_gruber.text);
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

static int layout_settings_body(int x, int y, int width, time_t now, bool draw) {
    static const struct {
        const char *name, *meta;
        const ConnectionAccount *account;
        const ConnectionProbe *probe;
    } accounts[] = {
        {"OpenAI Codex", "Pi / openai-codex", &connections.codex, &connections.codex_probe},
        {"Claude Code", "Claude Code / Anthropic", &connections.claude, &connections.claude_probe},
        {"Gemini (AGY)", "AGY / Google", &connections.agy, NULL},
    };
    int top = y;
    if (draw) label("Connections", x, y + LABEL_SIZE / 2, LABEL_SIZE, clanker_gruber.text);
    y += LABEL_SIZE + SETTINGS_GAP;
    int left = x + SETTINGS_CARD_PADDING, inner = width - 2 * SETTINGS_CARD_PADDING;
    for (size_t i = 0; i < COUNT_OF(accounts); ++i) {
        const ConnectionAccount *account = accounts[i].account;
        const ConnectionQuota *quotas[COUNT_OF(account->quotas)];
        int count = 0;
        if (account->status == CONNECTION_CONNECTED) {
            for (size_t j = 0; j < account->quota_count && j < COUNT_OF(account->quotas); ++j) {
                const ConnectionQuota *quota = &account->quotas[j];
                if (quota->percent_used >= 0 && quota->percent_used <= 100) quotas[count++] = quota;
            }
        }
        const char *message = NULL;
        if (!count && account->status != CONNECTION_CHECKING) {
            message = account->status == CONNECTION_CONNECTED && !account->quota_count ?
                      "Usage limits not reported" : "Usage limits unavailable";
            if (account->status == CONNECTION_CONNECTED && accounts[i].probe &&
                connection_probe_running(accounts[i].probe)) message = "Checking usage limits...";
        }
        int usage_y = y + SETTINGS_CARD_PADDING + LABEL_SIZE + SMALL_TEXT_SIZE + SETTINGS_GAP;
        int height = usage_y - y + (message ? SMALL_TEXT_SIZE + 4 : count * SETTINGS_QUOTA_HEIGHT) +
                     SETTINGS_CARD_PADDING;
        if (draw) {
            Rectangle card = {x, y, width, height};
            DrawRectangleRec(card, clanker_gruber.surface);
            DrawRectangleLinesEx(card, 1, clanker_gruber.border);
            Activity activity = connection_activity(account);
            int cy = y + SETTINGS_CARD_PADDING + LABEL_SIZE / 2;
            int state_x = left + inner - text_width(activity.label, SMALL_TEXT_SIZE);
            fitted_label(accounts[i].name, left, cy, state_x - left - 22, LABEL_SIZE, clanker_gruber.text);
            DrawCircle(state_x - 10, cy, 3.5f, activity.color);
            label(activity.label, state_x, cy, SMALL_TEXT_SIZE, activity.color);
            label(accounts[i].meta, left, cy + LABEL_SIZE, SMALL_TEXT_SIZE, clanker_gruber.muted);
            if (message) label(message, left, usage_y + SMALL_TEXT_SIZE / 2,
                               SMALL_TEXT_SIZE, clanker_gruber.muted);
            for (int j = 0; j < count; ++j) {
                draw_quota(left, usage_y + j * SETTINGS_QUOTA_HEIGHT, inner, quotas[j], now);
            }
        }
        y += height + SETTINGS_GAP;
    }
    return y - SETTINGS_GAP - top;
}

static void draw_settings(int bottom, bool accept_input) {
    const int margin = 16, header = 44, footer = 54;
    int w = clamp(GetScreenWidth() - 2 * margin, 1, SETTINGS_WIDTH), x = (GetScreenWidth() - w) / 2;
    int left = x + DIALOG_PADDING, right = x + w - DIALOG_PADDING;
    int inner = right - left;
    time_t now = time(NULL);
    int content = layout_settings_body(left, 0, inner, now, false);
    int body = clamp(bottom - 2 * margin - header - footer, 1, content + 2 * DIALOG_PADDING);
    int height = header + body + footer, y = (bottom - height) / 2;
    int body_y = y + header, actions_y = body_y + body;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, (Color){0, 0, 0, 153});
    DrawRectangle(x, y, w, height, clanker_gruber.bg);
    DrawRectangle(x, y, w, header, clanker_gruber.panel);
    label("Settings", left, y + header / 2, LABEL_SIZE, clanker_gruber.text);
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
    layout_settings_body(left, content_y, inner, now, true);
    EndScissorMode();
    if (max_scroll > 0) {
        float thumb = (float)body * body / (body + max_scroll);
        float offset = (body - thumb) * settings_scroll / max_scroll;
        DrawRectangleRec((Rectangle){right + DIALOG_PADDING / 2, body_y + offset, 2, thumb},
                         clanker_gruber.muted);
    }

    DrawLine(x, actions_y, x + w, actions_y, clanker_gruber.border);
    bool done = action_button((Rectangle){right - 80, actions_y + (footer - 36) / 2, 80, 36},
                              "Done", accept_input, false);
    DrawRectangleLinesEx((Rectangle){x, y, w, height}, 1, clanker_gruber.border);
    if (done || click(close_hover) || (accept_input && IsKeyPressed(KEY_ESCAPE))) settings_open = false;
}

typedef struct { uint32_t id; int y; } Agent_Tooltip;

static Agent_Tooltip draw_sidebar(int bottom, bool interactive) {
    Agent_Tooltip tip = {0};
    if (!sidebar_open) return tip;
    int x = GetScreenWidth() - sidebar_width, left = x + SIDEBAR_PADDING;
    int list_y = SIDEBAR_PADDING + MENU_HEIGHT + 18, width = sidebar_width - 2 * SIDEBAR_PADDING;
    int stride = SIDEBAR_ROW_HEIGHT + SIDEBAR_ROW_GAP;
    int total = (int)view.count + 1; // The last entry is New Agent.
    int reserved = SIDEBAR_PADDING + 2 * SETTINGS_GAP + SETTINGS_BUTTON_HEIGHT;
    int rows = clamp((bottom - reserved - list_y) / stride, 0, total);
    Rectangle panel = {x, 0, sidebar_width, bottom};
    DrawRectangleRec(panel, clanker_gruber.panel);
    label("Agents", left, SIDEBAR_PADDING + MENU_HEIGHT / 2, SIDEBAR_TITLE_SIZE, clanker_gruber.text);
    int settings_y = list_y + rows * stride + 2 * SETTINGS_GAP;
    if (action_button((Rectangle){left, settings_y, width, SETTINGS_BUTTON_HEIGHT},
                      "Settings", interactive, false)) open_settings();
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
    bool editable = interactive && !action_pending() && !voice_active(&voice);
    bool enabled = connected && editable;
    bool narrow = GetScreenWidth() <= NARROW_WIDTH;
    int gap = narrow ? 4 : 9;
    for (int i = 0; i < rows; ++i) {
        uint32_t id = (uint32_t)(sidebar_top + i + 1);
        int y = list_y + i * stride;
        if (id > view.count) {
            if (action_button((Rectangle){left, y + 8, width, 39}, "+ New Agent", editable, false)) open_editor(0);
            break;
        }
        const Agent_Summary *agent = &view.agents[id - 1];
        Rectangle row = {left, y, width, SIDEBAR_ROW_HEIGHT};
        int cy = y + SIDEBAR_ROW_HEIGHT / 2;
        Rectangle dots = {left + width - 8 - 21, cy - 13, 21, 26};
        bool hover = interactive && CheckCollisionPointRec(mouse, row);
        bool dot_hover = hover && CheckCollisionPointRec(mouse, dots);
        bool selected = id == view.id;
        over_control |= enabled && hover;
        if (selected || hover) DrawRectangleRec(row, selected ? clanker_gruber.selected : clanker_gruber.hover);
        DrawCircle(left + 12, cy, 3.5f, agent_activity(agent).color);
        const char *model = model_info(agent).model;
        int name_x = left + 16 + gap, model_size = SMALL_TEXT_SIZE;
        int model_width = clamp(text_width(model, model_size), 0, width / 2);
        int model_x = (int)dots.x - gap - model_width;
        fitted_label(agent->name, name_x, cy, model_x - gap - name_x, narrow ? SMALL_TEXT_SIZE : LABEL_SIZE,
                     selected ? clanker_gruber.accent : clanker_gruber.text);
        fitted_label(model, model_x, cy, model_width, model_size, clanker_gruber.muted);
        for (int j = -1; j <= 1; ++j) {
            DrawCircle((int)dots.x + 10, cy + j * 5, 1.4f, dot_hover ? clanker_gruber.accent : clanker_gruber.muted);
        }
        if (hover && !dot_hover) tip = (Agent_Tooltip){id, y};
        if (enabled && click(hover)) {
            if (dot_hover) open_editor(id);
            else if (!selected) queue_action(AGENT_GET, id);
        }
    }
    return tip;
}

static void draw_agent_tooltip(Agent_Tooltip tip, int bottom) {
    const Agent_Summary *agent = &view.agents[tip.id - 1];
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

static void draw_context(int cy, const Agent_Summary *agent) {
    char context[80] = "n/a";
    Color color = clanker_gruber.muted;
    float fill = 0;
    if (agent->context_capacity) {
        long double p = 100.0L * agent->context_used / agent->context_capacity;
        // Round the label and use the same percentage for the fill and its color.
        if (p < 100) p = (int)(p + 0.5L);
        fill = p > 100 ? 1.0f : (float)(p / 100);
        color = p >= 90 ? error_color : p >= 70 ? clanker_gruber.accent : clanker_gruber.muted;
        char used[24], capacity[24];
        format_tokens(used, sizeof used, agent->context_used);
        format_tokens(capacity, sizeof capacity, agent->context_capacity);
        snprintf(context, sizeof context, "%s / %s (%.0Lf%%)", used, capacity, p);
    }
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

static const char *chat_status(void) {
    if (voice.recording) return "Recording voice... Ctrl+R to stop";
    if (voice_active(&voice)) return "Finishing dictation...";
    const char *status = status_message();
    if (status || !selected_agent()->busy) return status;
    int dots = (int)(GetTime() / ACTIVITY_DOT_SECONDS) % 3 + 1;
    return TextFormat("Thinking%.*s", dots, "...");
}

static void composer_action(bool can_send, bool can_cancel, bool focused, bool send_clicked, bool cancel_clicked) {
    if (can_cancel && (cancel_clicked || IsKeyPressed(KEY_ESCAPE))) {
        queue_action(AGENT_CANCEL, view.id);
    } else if (can_send && (send_clicked || (focused && !shift_down() && IsKeyPressed(KEY_ENTER))) &&
               queue_action(AGENT_PROMPT, view.id)) {
        memcpy(queued.prompt, draft, strlen(draft) + 1);
    }
}

static void draw_chat(int workspace_bottom) {
    Rectangle toggle = sidebar_toggle();
    bool toggled = !chat_modal_open() && click(CheckCollisionPointRec(GetMousePosition(), toggle));
    bool draft_was_focused = draft_edit.focused;
    if (toggled) {
        sidebar_open = !sidebar_open;
        layout_chat();
    }
    Agent_Tooltip tip = draw_sidebar(workspace_bottom, !chat_modal_open());
    bool modal = chat_modal_open();
    int context_bottom = workspace_bottom - chat_margin;
    int prompt_bottom = context_bottom - (view.id ? CONTEXT_SIZE + COMPOSER_GAP : 0);
    bool draft_enabled = view.id && !action_pending();
    const Agent_Summary *agent = selected_agent();
    Text_Layout layout = {.rect.x = chat_margin + COMPOSER_ICON_WIDTH};
    int field_width = chat_width - 2 * COMPOSER_ICON_WIDTH - (view.id ? COMPOSER_CANCEL_WIDTH : 0);
    Editor preview = draft_edit;
    Editor *editor = modal ? &preview : &draft_edit;
    update_field(editor, draft, sizeof draft, &layout, prompt_bottom, field_width, draft_enabled && !modal, true);
    if (toggled) draft_edit.focused = draft_was_focused;
    int meta_bottom = (int)layout.rect.y - COMPOSER_GAP;
    int meta_top = prompt_metadata(meta_bottom, agent, false);
    const char *status = chat_status();
    int status_y = meta_top - ui(STATUS_GAP) - (status ? line_height : 0);
    bool copy_notice = GetTime() < copy_notice_until;
    int transcript_top = chat_margin + (copy_notice ? line_height + ui(BUBBLE_GAP) : 0);
    draw_transcript(transcript_top, status_y);
    if (copy_notice) draw_status(chat_margin, "Message copied");
    if (status) draw_status(status_y, status);
    prompt_metadata(meta_bottom, agent, true);
    if (view.id) draw_context(context_bottom - CONTEXT_SIZE / 2, agent);

    Rectangle box = {chat_margin, layout.rect.y, chat_width, layout.rect.height};
    bool focused = draft_enabled && editor->focused;
    DrawRectangleRec(box, clanker_gruber.panel);
    DrawRectangleLinesEx(box, 1, focused ? clanker_gruber.accent : clanker_gruber.border);
    int cy = (int)box.y + FIELD_HEIGHT / 2, chevron_x = chat_margin + 13;
    DrawLineEx((Vector2){chevron_x, cy - 5}, (Vector2){chevron_x + 4, cy}, 2, clanker_gruber.accent);
    DrawLineEx((Vector2){chevron_x + 4, cy}, (Vector2){chevron_x, cy + 5}, 2, clanker_gruber.accent);
    if (modal) preview.focused = false;
    text_field(editor, &layout, draft, view.id ? "Type a prompt..." : "Create an agent", draft_enabled);
    Aids_String_Slice prompt = aids_string_slice_from_cstr(draft);
    aids_string_slice_trim(&prompt);
    bool controls = !modal && connected && draft_enabled && agent->running;
    bool can_send = controls && !voice_active(&voice) &&
                    (agent->busy == AGENT_IDLE || agent->busy == AGENT_ACTIVE) && prompt.len;
    bool can_cancel = controls && (agent->busy == AGENT_ACTIVE || agent->busy == AGENT_REDIRECTING);
    Rectangle send = {box.x + box.width - COMPOSER_ICON_WIDTH, cy - 13, COMPOSER_ICON_WIDTH - 4, 26};
    bool send_hover = control_hover(send, can_send);
    if (send_hover) DrawRectangleRec(send, clanker_gruber.hover);
    if (view.id) {
        label("\xe2\x86\xb5", (int)send.x + 7, cy, LABEL_SIZE,
              send_hover ? clanker_gruber.accent : clanker_gruber.muted);
    }
    bool cancel_clicked = false;
    if (agent->busy) {
        Rectangle cancel = {send.x - COMPOSER_CANCEL_WIDTH, send.y, COMPOSER_CANCEL_WIDTH - 4, send.height};
        cancel_clicked = action_button(cancel, COMPOSER_CANCEL_LABEL, can_cancel, false);
    }
    composer_action(can_send, can_cancel, focused, click(send_hover), cancel_clicked);
    draw_burger(toggle, !modal);
    if (tip.id && !modal) draw_agent_tooltip(tip, workspace_bottom);
}

static void update(float delta_seconds) {
    connections_pump(&connections);
    if (!load_chat_fonts()) return;
    int bottom = GetScreenHeight() - CLANKER_STATUS_HEIGHT;
    DrawRectangle(0, 0, GetScreenWidth(), bottom, clanker_gruber.bg);
    animation_step = delta_seconds * CONTROL_FADE_RATE;
    over_field = over_message = over_control = false;
    layout_chat();
    double now = GetTime();
    reap_service();
    pump_request(now);
    poll_voice();
    bool editor_was_open = agent_editor.open, settings_was_open = settings_open;
    draw_chat(bottom);
    if (settings_open) {
        over_control = false;
        draw_settings(bottom, settings_was_open);
    } else if (agent_editor.open) {
        over_control = false;
        draw_editor(bottom, editor_was_open);
    }
    while (GetCharPressed()) {}
    SetMouseCursor(over_field ? MOUSE_CURSOR_IBEAM :
                   over_message || over_control ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
    if (ipc.fd < 0) {
        if (queued.command != 0) {
            open_request(&queued, now);
            queued.command = 0;
        } else if (now >= next_refresh) {
            const Agent_Request refresh = {.command = AGENT_GET, .id = AGENT_SELECTED_ID};
            open_request(&refresh, now);
        }
        pump_request(now);
    }
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {.abi = CLANKER_ABI, .update = update};
    return &module;
}
