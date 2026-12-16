#define _POSIX_C_SOURCE 200809L

#include "../../src/module.h"
#include "../../src/ui.h"
#include "agent_ipc.h"
#include "voice_capture.h"
#include "../../vendor/aids.h"

#include <errno.h>
#include <fcntl.h>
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
#include <unistd.h>

#define CHAT_MARGIN 16
#define FOOTER_GAP 6
#define FIELD_HEIGHT 30
#define STATUS_GAP 6
#define BUBBLE_PADDING 10
#define BUBBLE_GAP 8
#define COPY_NOTICE_SECONDS 1.5
#define TRANSCRIPT_SCROLL_STEP 48
#define SIDEBAR_WIDTH 300
#define TOOLTIP_COLUMNS 42
#define SIDEBAR_PADDING 10
#define SIDEBAR_ROW_GAP 4
#define MENU_ICON_WIDTH 16
#define MENU_ICON_SPACING 5
#define FOOTER_TEXT_SIZE 14
#define ACTIVITY_DOT_SECONDS 0.35
#define BASE_TEXT_SIZE 18
#define BASE_LINE_HEIGHT 24
#define BASE_WINDOW_WIDTH 960.0f
#define MIN_UI_SCALE 0.8f
#define MAX_UI_SCALE 1.4f
#define REFRESH_SECONDS 0.25
#define RETRY_SECONDS 1.0
#define REQUEST_SECONDS 3.0
#define NULL_DEVICE "/dev/null"
#define MODEL_FORBIDDEN_CHARS " \t"
#define PROMPT_MAX_ROWS 5
#define FIELD_PADDING 6
#define CONTROL_FADE_RATE 12.0f
#define CARET_PERIOD 1.0

extern char **environ;

// Palette: https://github.com/blazkowolf/gruber-darker.nvim

// The service owns the agents, selection, and transcripts. This state is disposable.
static Agent_Reply view;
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
    enum { CONNECTING, SENDING, RECEIVING } phase;
    Agent_Request request;
    double deadline;
} ipc = {.fd = -1};
static Agent_Request queued;
static Voice_Capture voice = {.capture = -1, .request = -1};
static char voice_notice[AGENT_STATUS_CAP];

static char draft[AGENT_PROMPT_CAP];
static char model[AGENT_MODEL_CAP];
typedef struct {
    size_t caret, anchor;
    int top, left, columns;
    bool focused, dragging, row_end;
    float highlight;
    double blink_start;
} Editor;

static Editor draft_edit = {.focused = true}, model_edit, name_edit;
static char agent_name[AGENT_NAME_CAP];
static uint32_t renaming;

static const Agent_Summary *selected_agent(void) {
    static const Agent_Summary none;
    return view.id ? &view.agents[view.id - 1] : &none;
}
static bool creating, sidebar_open;
static int sidebar_top;
static size_t provider, thinking;
static int scroll;
static Font chat_font;
static bool tried_font, font_ready;
static float ui_scale;
static int chat_width, chat_margin, text_size, line_height, cell_width;
static int sidebar_width;
static float animation_step;
static bool over_field, over_message;
static double copy_notice_until;

static bool load_chat_font(void) {
    if (tried_font) return font_ready;
    tried_font = true;
    font_ready = clanker_load_ui_font(&chat_font);
    return font_ready;
}

static int ui(int pixels) {
    return (int)(pixels * ui_scale + 0.5f);
}

static void layout_chat(void) {
    ui_scale = (float)GetScreenWidth() / BASE_WINDOW_WIDTH;
    if (ui_scale < MIN_UI_SCALE) ui_scale = MIN_UI_SCALE;
    if (ui_scale > MAX_UI_SCALE) ui_scale = MAX_UI_SCALE;
    chat_margin = ui(CHAT_MARGIN);
    sidebar_width = ui(SIDEBAR_WIDTH);
    if (sidebar_width > GetScreenWidth() / 3) sidebar_width = GetScreenWidth() / 3;
    chat_width = GetScreenWidth() - 2 * chat_margin;
    if (sidebar_open && !creating && !renaming) chat_width -= sidebar_width;
    text_size = ui(BASE_TEXT_SIZE);
    line_height = ui(BASE_LINE_HEIGHT);
    cell_width = (int)MeasureTextEx(chat_font, "M", text_size, 0).x + 1;
}

static void draw_text(const char *text, int x, int y, Color color) {
    DrawTextEx(chat_font, text, (Vector2){x, y}, text_size, 0, color);
}

static Rectangle control(int x, int y, int width) {
    return (Rectangle){ui(x), ui(y), ui(width), ui(FIELD_HEIGHT)};
}

#define LEVEL_COUNT(...) (sizeof (const char *[]){__VA_ARGS__} / sizeof(const char *))
#define PROVIDER(name, hint, slash, levels) \
    {name, hint, slash, {levels}, LEVEL_COUNT(levels)}

static const struct {
    const char *name;
    const char *model_hint;
    bool slash_model; // The model ID must be provider/model.
    const char *levels[AGENT_THINKING_LEVEL_LIMIT];
    size_t count;
} providers[] = {
    PROVIDER(AGENT_PROVIDER_CLAUDE, "Model ID", false, AGENT_CLAUDE_THINKING_LEVELS),
    PROVIDER(AGENT_PROVIDER_PI, "provider/model", true, AGENT_PI_THINKING_LEVELS),
    PROVIDER(AGENT_PROVIDER_AGY, "Model ID", false, AGENT_AGY_THINKING_LEVELS),
};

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
    voice_cancel(&voice);
    close_request();
    reap_service();
    if (font_ready) UnloadFont(chat_font);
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
        notice = ipc.phase == RECEIVING ? "No reply; action may have run. Not retried." : message;
    } else if (queued.command != 0) {
        notice = "Connection lost before action was sent.";
        queued.command = 0;
    }
    close_request();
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
    if (reply->count > AGENT_LIMIT || reply->id > reply->count) {
        request_failed("Invalid agent list.", now);
        return;
    }
    for (uint32_t i = 0; i < reply->count; ++i) {
        Agent_Summary *agent = &reply->agents[i];
        agent->name[sizeof agent->name - 1] = '\0';
        agent->provider[sizeof agent->provider - 1] = '\0';
        agent->model[sizeof agent->model - 1] = '\0';
        agent->thinking[sizeof agent->thinking - 1] = '\0';
    }
    reply->status[sizeof reply->status - 1] = '\0';
    reply->transcript[sizeof reply->transcript - 1] = '\0';
    if (reply->id != view.id) {
        if (voice_active(&voice)) {
            voice_cancel(&voice);
            notice = "Dictation stopped because the selected agent changed.";
        }
        scroll = 0;
        draft[0] = '\0';
    }
    if (reply->id != view.id || (reply->ok && ipc.request.command == AGENT_PROMPT)) {
        draft_edit = (Editor){.focused = true, .blink_start = now};
    }
    if (reply->ok && ipc.request.command == AGENT_CREATE) creating = false;
    if (reply->ok && ipc.request.command == AGENT_RENAME) renaming = 0;
    if (reply->ok && ipc.request.command == AGENT_PROMPT) {
        draft[0] = '\0';
        scroll = 0;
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
    Agent_Reply reply;
    ssize_t size = recv(ipc.fd, &reply, sizeof reply, MSG_TRUNC);
    if (size < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (size != (ssize_t)sizeof reply) {
        request_failed("Agent reply missing or invalid.", now);
        return;
    }
    accept_reply(&reply, now);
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

enum Button_Id { SIDEBAR, NEW, CANCEL, PROVIDER_BUTTON, THINKING_BUTTON, CREATE,
                 RENAME_CANCEL, RENAME_SAVE, BUTTON_COUNT };

static float approach(float value, float target) {
    float distance = target - value;
    if (distance > animation_step) return value + animation_step;
    if (distance < -animation_step) return value - animation_step;
    return target;
}

static bool button(enum Button_Id id, Rectangle rect, const char *text, bool enabled,
                   bool shortcut) {
    static float hover[BUTTON_COUNT], press[BUTTON_COUNT];
    bool inside = enabled && CheckCollisionPointRec(GetMousePosition(), rect);
    bool clicked = enabled && (shortcut || (inside && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)));
    hover[id] = approach(hover[id], inside);
    press[id] = clicked ? 1.0f : approach(press[id], inside && IsMouseButtonDown(MOUSE_BUTTON_LEFT));
    Color base = id == SIDEBAR ? clanker_gruber.panel : clanker_gruber.surface;
    Color fill = ColorLerp(base, clanker_gruber.hover, hover[id]);
    fill = ColorLerp(fill, clanker_gruber.selected, press[id]);
    if (id != SIDEBAR) rect.y += ui(2) * press[id];
    DrawRectangleRec(rect, enabled ? fill : clanker_gruber.panel);
    if (id == SIDEBAR) {
        int width = ui(MENU_ICON_WIDTH), height = ui(2);
        int x = (int)(rect.x + (rect.width - width) / 2);
        int center_y = (int)(rect.y + (rect.height - height) / 2);
        for (int line = -1; line <= 1; ++line) {
            DrawRectangle(x, center_y + line * ui(MENU_ICON_SPACING), width, height,
                          sidebar_open ? clanker_gruber.accent : clanker_gruber.text);
        }
    } else {
        int width = (int)MeasureTextEx(chat_font, text, text_size, 0).x;
        draw_text(text, (int)rect.x + ((int)rect.width - width) / 2,
                  (int)rect.y + ((int)rect.height - text_size) / 2,
                  enabled ? clanker_gruber.text : clanker_gruber.disabled);
    }
    return clicked;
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
    if (!creating && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_R)) {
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
    l->columns = clamp((width - 2 * ui(FIELD_PADDING) - ui(2)) / cell_width, 1, AGENT_PROMPT_CAP);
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
    int height = ui(FIELD_HEIGHT) + (l->visible - 1) * line_height;
    l->rect = (Rectangle){chat_margin, multiline ? y - height : y, width, height};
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
        float x = mouse.x - l->rect.x - ui(FIELD_PADDING);
        float y_in = mouse.y - l->rect.y - (ui(FIELD_HEIGHT) - line_height) / 2;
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
    } else {
        while (GetCharPressed()) {}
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
    DrawRectangleRec(r, ColorLerp(clanker_gruber.panel, clanker_gruber.surface, e->highlight));
    DrawRectangleLinesEx(r, 1 + e->highlight,
                         ColorLerp(clanker_gruber.border, clanker_gruber.accent, e->highlight));
    int x = (int)r.x + ui(FIELD_PADDING), y = (int)r.y + (ui(FIELD_HEIGHT) - text_size) / 2;
    BeginScissorMode(x, (int)r.y, (int)r.width - 2 * ui(FIELD_PADDING), (int)r.height);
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
            DrawTextCodepoint(chat_font, cp, (Vector2){px, y}, text_size,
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
    Aids_String_Slice text;
    bool user;
} Chat_Message;

// The service sends a bounded text tail, which can start inside a message.
static Chat_Message next_message(const char **cursor) {
    const char *start = *cursor;
    bool user = strncmp(start, AGENT_TRANSCRIPT_USER, sizeof AGENT_TRANSCRIPT_USER - 1) == 0;
    if (user) start += sizeof AGENT_TRANSCRIPT_USER - 1;
    else if (strncmp(start, AGENT_TRANSCRIPT_ASSISTANT, sizeof AGENT_TRANSCRIPT_ASSISTANT - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_ASSISTANT - 1;
    }
    const char *next_user = strstr(start, AGENT_TRANSCRIPT_USER);
    const char *next_agent = strstr(start, AGENT_TRANSCRIPT_ASSISTANT);
    const char *end = next_agent && (!next_user || next_agent < next_user) ? next_agent : next_user;
    if (!end) end = start + strlen(start);
    *cursor = end;
    if (!user && end > start && (*end || !selected_agent()->busy) && end[-1] == '\n') --end;
    return (Chat_Message){{(unsigned char *)start, (size_t)(end - start)}, user};
}

static size_t bubble_row(const char *text, size_t pos, size_t end, int columns) {
    for (int col = 0; col < columns && pos < end && text[pos] != '\n'; ++col) {
        pos = next_char(text, pos);
    }
    return pos;
}

static bool handle_message_hover(Aids_String_Slice text, Rectangle box, int top, int bottom) {
    Vector2 mouse = GetMousePosition();
    if (mouse.y < top || mouse.y >= bottom || !CheckCollisionPointRec(mouse, box)) return false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        char copy[AGENT_TRANSCRIPT_CAP];
        memcpy(copy, text.str, text.len);
        copy[text.len] = '\0';
        SetClipboardText(copy);
        copy_notice_until = GetTime() + COPY_NOTICE_SECONDS;
    }
    return true;
}

static int layout_bubble(Chat_Message message, int y, int top, int bottom, bool draw) {
    if (!message.text.len) return 0;
    const char *text = (const char *)message.text.str;
    int padding = ui(BUBBLE_PADDING);
    int columns = clamp((chat_width - 2 * padding) / cell_width, 1, AGENT_TRANSCRIPT_CAP);
    int rows = 0;
    for (size_t pos = 0; pos < message.text.len; ++rows) {
        pos = bubble_row(text, pos, message.text.len, columns);
        if (pos < message.text.len && text[pos] == '\n') ++pos;
    }
    int height = rows * line_height + 2 * padding;
    if (draw && y + height > top && y < bottom) {
        int x = chat_margin;
        Rectangle box = {x, y, chat_width, height};
        bool hover = handle_message_hover(message.text, box, top, bottom);
        over_message |= hover;
        Color fill = message.user ? clanker_gruber.user : clanker_gruber.surface;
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
                    if (cp >= 32) DrawTextCodepoint(chat_font, cp, (Vector2){px, y}, text_size, clanker_gruber.text);
                    pos += (size_t)bytes;
                }
            }
            pos = end;
            if (pos < message.text.len && text[pos] == '\n') ++pos;
        }
    }
    return height + ui(BUBBLE_GAP);
}

static void draw_transcript(int top, int bottom) {
    if (bottom <= top || !view.transcript[0]) return;
    Rectangle area = {chat_margin, top, chat_width, bottom - top};
    if (CheckCollisionPointRec(GetMousePosition(), area)) {
        scroll += (int)(GetMouseWheelMove() * ui(TRANSCRIPT_SCROLL_STEP));
    }
    int height = 0;
    for (const char *p = view.transcript; *p;) {
        height += layout_bubble(next_message(&p), 0, top, bottom, false);
    }
    int max_scroll = height > bottom - top ? height - (bottom - top) : 0;
    scroll = clamp(scroll, 0, max_scroll);
    BeginScissorMode(chat_margin, top, chat_width, bottom - top);
    int y = top - max_scroll + scroll;
    for (const char *p = view.transcript; *p && y < bottom;) {
        y += layout_bubble(next_message(&p), y, top, bottom, true);
    }
    EndScissorMode();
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

static void draw_create(void) {
    bool editable = !action_pending();
    Rectangle cancel_box = control(0, 10, 112);
    cancel_box.x = GetScreenWidth() - chat_margin - cancel_box.width;
    if (button(CANCEL, cancel_box, "Cancel F2", editable, IsKeyPressed(KEY_F2))) {
        creating = false;
        draft_edit.focused = true;
        draft_edit.blink_start = GetTime();
        notice = NULL;
        return;
    }
    draw_text("New agent", chat_margin, ui(15), clanker_gruber.text);
    bool change_provider = button(PROVIDER_BUTTON, control(CHAT_MARGIN, 50, 206),
        TextFormat("Provider: %s  F3", providers[provider].name), editable, IsKeyPressed(KEY_F3));
    if (change_provider) {
        provider = (provider + 1) % (sizeof providers / sizeof providers[0]);
        thinking = 0;
        model[0] = '\0';
        model_edit = (Editor){.focused = true, .blink_start = GetTime()};
        notice = NULL;
    }
    bool change_thinking = button(THINKING_BUTTON, control(230, 50, 206),
        TextFormat("Thinking: %s  F4", providers[provider].levels[thinking]), editable, IsKeyPressed(KEY_F4));
    if (change_thinking) {
        thinking = (thinking + 1) % providers[provider].count;
        notice = NULL;
    }
    Text_Layout layout;
    update_field(&model_edit, model, sizeof model, &layout, ui(122), chat_width, editable, false);
    if (change_provider || change_thinking) {
        model_edit.focused = true;
        model_edit.blink_start = GetTime();
    }
    draw_text("Model", chat_margin, ui(96), clanker_gruber.text);
    text_field(&model_edit, &layout, model, providers[provider].model_hint, editable);
    if (button(CREATE, control(CHAT_MARGIN, 164, 132), "Create Enter", editable && connected,
               IsKeyPressed(KEY_ENTER))) {
        bool slash_model = providers[provider].slash_model;
        const char *slash = strchr(model, AGENT_PI_MODEL_SEPARATOR);
        if (model[0] == '\0' || strpbrk(model, MODEL_FORBIDDEN_CHARS) != NULL ||
            (slash_model && (slash == NULL || slash == model || slash[1] == '\0'))) {
            notice = slash_model ? "Enter the model as provider/model (no spaces)." :
                                   "Enter a model ID with no spaces.";
        } else if (queue_action(AGENT_CREATE, 0)) {
            snprintf(queued.provider, sizeof queued.provider, "%s", providers[provider].name);
            snprintf(queued.model, sizeof queued.model, "%s", model);
            snprintf(queued.thinking, sizeof queued.thinking, "%s", providers[provider].levels[thinking]);
        }
    }
    const char *status = status_message();
    draw_status(ui(208), status ? status : "Set provider, model, and thinking, then create.");
}

static void draw_rename(void) {
    bool editable = !action_pending();
    Rectangle cancel_box = control(0, 10, 112);
    cancel_box.x = GetScreenWidth() - chat_margin - cancel_box.width;
    if (button(RENAME_CANCEL, cancel_box, "Cancel Esc", editable, IsKeyPressed(KEY_ESCAPE))) {
        renaming = 0;
        notice = NULL;
        return;
    }
    draw_text("Rename agent", chat_margin, ui(15), clanker_gruber.text);
    Text_Layout layout;
    update_field(&name_edit, agent_name, sizeof agent_name, &layout, ui(50), chat_width, editable, false);
    text_field(&name_edit, &layout, agent_name, "Agent name", editable);
    if (button(RENAME_SAVE, control(CHAT_MARGIN, 92, 130), "Save Enter", editable && connected,
               IsKeyPressed(KEY_ENTER)) && queue_action(AGENT_RENAME, renaming)) {
        memcpy(queued.name, agent_name, strlen(agent_name) + 1);
    }
    const char *status = status_message();
    if (status) draw_status(ui(134), status);
}

static void sidebar_label(const char *text, int x, int center_y, int width, int size, Color color) {
    if (width <= 0) return;
    int y = center_y - size / 2;
    BeginScissorMode(x, y, width, size);
    DrawTextEx(chat_font, text, (Vector2){x, y}, size, 0, color);
    EndScissorMode();
}

static void draw_agent_activity(const Agent_Summary *agent, int x, int y) {
    if (connected && agent->running && agent->busy) {
        float angle = (float)GetTime() * 360;
        DrawRing((Vector2){x, y}, ui(3), ui(5), angle, angle + 250, 12, clanker_gruber.accent);
    } else {
        DrawCircle(x, y, ui(3), connected && agent->running ? clanker_gruber.accent : clanker_gruber.disabled);
    }
}

static bool draw_sidebar(Rectangle toggle, int bottom, bool editable, uint32_t *hovered) {
    if (!sidebar_open) return false;
    int padding = ui(SIDEBAR_PADDING), gap = ui(SIDEBAR_ROW_GAP);
    int x = GetScreenWidth() - sidebar_width;
    int header = (int)toggle.height;
    Rectangle panel = {x, 0, sidebar_width, bottom};
    DrawRectangle(x, 0, (int)toggle.x - x, header, clanker_gruber.panel);
    DrawRectangle(x, header, sidebar_width, bottom - header, clanker_gruber.panel);
    sidebar_label("Agents", x + padding, header / 2, (int)toggle.x - x - padding,
                  text_size, clanker_gruber.text);

    int list_y = header + padding;
    int stride = ui(FIELD_HEIGHT) + gap;
    int total = (int)view.count + 1; // New Agent is the last row in the list.
    int rows = clamp((bottom - padding - list_y + gap) / stride, 0, total);
    if (!rows) return false;
    Vector2 mouse = GetMousePosition();
    float wheel = CheckCollisionPointRec(mouse, panel) ? GetMouseWheelMove() : 0;
    if (wheel) sidebar_top += wheel > 0 ? -1 : 1;
    sidebar_top = clamp(sidebar_top, 0, total - rows);
    if (rows < total) {
        int track = rows * stride - gap;
        float thumb = (float)track * rows / total;
        float offset = (track - thumb) * sidebar_top / (total - rows);
        DrawRectangleRec((Rectangle){x + sidebar_width - padding / 2, list_y + offset, ui(2), thumb},
                         clanker_gruber.muted);
    }
    for (int i = 0; i < rows; ++i) {
        uint32_t id = (uint32_t)(sidebar_top + i + 1);
        Rectangle row = {x + padding, list_y + i * stride, sidebar_width - 2 * padding, ui(FIELD_HEIGHT)};
        if (id > view.count) return button(NEW, row, "New Agent", editable, false);
        const Agent_Summary *agent = &view.agents[id - 1];
        Rectangle meta = row;
        row.width = (int)(row.width * 0.43f);
        meta.x += row.width + gap;
        meta.width -= row.width + gap;
        bool selected = id == view.id;
        bool pick = connected && editable && CheckCollisionPointRec(mouse, row);
        bool details = CheckCollisionPointRec(mouse, meta);
        DrawRectangleRec(row, selected ? clanker_gruber.selected : pick ? clanker_gruber.hover : clanker_gruber.surface);
        DrawRectangleRec(meta, details ? clanker_gruber.hover : clanker_gruber.surface);
        int cy = (int)(row.y + row.height / 2), size = ui(FOOTER_TEXT_SIZE);
        draw_agent_activity(agent, (int)row.x + padding, cy);
        sidebar_label(agent->name, (int)row.x + 2 * padding, cy, (int)row.width - 2 * padding - gap,
                      size, selected ? clanker_gruber.accent : clanker_gruber.text);
        const char *short_model = strcmp(agent->provider, AGENT_PROVIDER_PI) == 0 ?
            strchr(agent->model, AGENT_PI_MODEL_SEPARATOR) : NULL;
        int icon = (int)(meta.x + meta.width - padding);
        sidebar_label(short_model ? short_model + 1 : agent->model, (int)meta.x + gap, cy,
                      icon - (int)meta.x - padding, size, clanker_gruber.text);
        DrawLineEx((Vector2){icon - ui(4), cy + ui(4)}, (Vector2){icon + ui(4), cy - ui(4)},
                   ui(3), clanker_gruber.muted);
        DrawPixel(icon - ui(5), cy + ui(5), clanker_gruber.text);
        if (details) *hovered = id;
        if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) continue;
        if (pick && !selected) queue_action(AGENT_GET, id);
        if (details && connected && editable) {
            renaming = id;
            memcpy(agent_name, agent->name, sizeof agent_name);
            name_edit = (Editor){.focused = true, .caret = strlen(agent_name), .blink_start = GetTime()};
            notice = NULL;
        }
    }
    return false;
}

static void draw_agent_tooltip(uint32_t id, int bottom) {
    const Agent_Summary *agent = &view.agents[id - 1];
    const char *activity = !connected ? "Service disconnected" : !agent->running ? "Stopped" :
        agent->busy ? "Running (working)" : "Running (idle)";
    char text[AGENT_NAME_CAP + AGENT_PROVIDER_CAP + AGENT_MODEL_CAP + AGENT_THINKING_CAP + AGENT_STATUS_CAP];
    int len = snprintf(text, sizeof text, "%s\n%s / %s\nThinking: %s\n%s\nClick to rename",
                       agent->name, agent->provider, agent->model, agent->thinking, activity);
    if (len < 0 || (size_t)len >= sizeof text) return;
    int padding = ui(SIDEBAR_PADDING), right = GetScreenWidth() - sidebar_width - padding;
    int cols = clamp((right - 2 * padding) / cell_width, 1, TOOLTIP_COLUMNS);
    int width = cols * cell_width + 2 * padding;
    Text_Layout layout;
    layout_field(&layout, text, 0, cols * cell_width + 2 * ui(FIELD_PADDING) + ui(2), true);
    int height = 2 * padding + layout.count * line_height;
    int x = right - width, y = clamp((int)GetMousePosition().y, 0, clamp(bottom - height, 0, bottom));
    Rectangle tip = {x, y, width, height};
    DrawRectangleRec(tip, clanker_gruber.surface);
    DrawRectangleLinesEx(tip, 1, clanker_gruber.border);
    for (int i = 0; i < layout.count; ++i) {
        Text_Row row = layout.rows[i];
        draw_text(TextFormat("%.*s", (int)(row.end - row.start), text + row.start),
                  x + padding, y + padding + i * line_height, clanker_gruber.text);
    }
}

static void draw_footer(int y, int size) {
    const Agent_Summary *agent = selected_agent();
    const char *details = TextFormat("Thinking: %s  |  Context / limit: n/a", agent->thinking);
    int detail_width = (int)MeasureTextEx(chat_font, details, size, 0).x + 1;
    int model_width = chat_width - detail_width - ui(STATUS_GAP);
    if (model_width > 0) {
        BeginScissorMode(chat_margin, y, model_width, size);
        DrawTextEx(chat_font, TextFormat("%s  %s", agent->provider, agent->model),
                   (Vector2){chat_margin, y}, size, 0, clanker_gruber.muted);
        EndScissorMode();
    }
    int detail_x = model_width > 0 ? chat_margin + model_width + ui(STATUS_GAP) : chat_margin;
    BeginScissorMode(chat_margin, y, chat_width, size);
    DrawTextEx(chat_font, details, (Vector2){detail_x, y}, size, 0, clanker_gruber.muted);
    EndScissorMode();
}

static const char *chat_status(void) {
    if (voice.recording) return "Recording voice... Ctrl+R to stop";
    if (voice_active(&voice)) return "Finishing dictation...";
    const char *status = status_message();
    if (status || !selected_agent()->busy) return status;
    int dots = (int)(GetTime() / ACTIVITY_DOT_SECONDS) % 3 + 1;
    return TextFormat("Thinking%.*s", dots, "...");
}

static void draw_chat(void) {
    bool dictating = voice_active(&voice);
    bool editable = !action_pending() && !dictating;
    Rectangle toggle = control(0, 0, FIELD_HEIGHT);
    toggle.x = GetScreenWidth() - toggle.width;
    bool toggled = button(SIDEBAR, toggle, NULL, true, false);
    bool draft_was_focused = draft_edit.focused;
    if (toggled) {
        sidebar_open = !sidebar_open;
        if (sidebar_open) sidebar_top = view.id ? (int)view.id - 1 : 0;
        layout_chat();
    }
    int top = (int)(toggle.y + toggle.height) + ui(BUBBLE_GAP);
    int workspace_bottom = GetScreenHeight() - CLANKER_STATUS_HEIGHT;
    int bottom = workspace_bottom - ui(FOOTER_GAP);
    uint32_t hovered = 0;
    bool add = draw_sidebar(toggle, workspace_bottom, editable, &hovered);
    if (renaming) return;
    if (add || (editable && IsKeyPressed(KEY_F2))) {
        creating = true;
        model[0] = '\0';
        model_edit = (Editor){.focused = true, .blink_start = GetTime()};
        notice = NULL;
        return;
    }
    int footer_size = ui(FOOTER_TEXT_SIZE);
    int footer_y = bottom - footer_size;
    int prompt_bottom = view.id ? footer_y - ui(FOOTER_GAP) : bottom;
    bool draft_enabled = view.id && !action_pending();
    Text_Layout layout;
    update_field(&draft_edit, draft, sizeof draft, &layout, prompt_bottom, chat_width, draft_enabled, true);
    if (toggled) draft_edit.focused = draft_was_focused;
    const char *status = chat_status();
    int status_y = (int)layout.rect.y - ui(STATUS_GAP) - (status ? line_height : 0);
    draw_transcript(top, status_y);
    if (GetTime() < copy_notice_until) {
        draw_text("Message copied", chat_margin, (int)toggle.y, clanker_gruber.muted);
    }
    if (status) draw_status(status_y, status);
    const Agent_Summary *agent = selected_agent();
    bool can_send = connected && draft_enabled && !dictating && agent->running && !agent->busy && draft[0] != '\0';
    if (can_send && !shift_down() && IsKeyPressed(KEY_ENTER) && queue_action(AGENT_PROMPT, view.id)) {
        memcpy(queued.prompt, draft, strlen(draft) + 1);
    }
    text_field(&draft_edit, &layout, draft, !view.id ? "Create an agent first" : "Type a prompt", draft_enabled);
    if (view.id) draw_footer(footer_y, footer_size);
    if (hovered) draw_agent_tooltip(hovered, workspace_bottom);
}

static void update(float delta_seconds) {
    if (!load_chat_font()) return;
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight() - CLANKER_STATUS_HEIGHT, clanker_gruber.bg);
    animation_step = delta_seconds * CONTROL_FADE_RATE;
    over_field = over_message = false;
    layout_chat();
    double now = GetTime();
    reap_service();
    pump_request(now);
    poll_voice();
    if (creating) draw_create();
    else if (renaming) draw_rename();
    else draw_chat();
    SetMouseCursor(over_field ? MOUSE_CURSOR_IBEAM : over_message ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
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
