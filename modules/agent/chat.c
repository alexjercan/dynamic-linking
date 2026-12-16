#define _POSIX_C_SOURCE 200809L

#include "../../module.h"
#include "../../ui.h"
#include "agent_ipc.h"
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
#define TRANSCRIPT_TOP 72
#define FOOTER_GAP 6
#define FIELD_HEIGHT 30
#define STATUS_GAP 6
#define BUTTON_GAP 8
#define SEND_WIDTH 118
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

static char draft[AGENT_PROMPT_CAP];
static char model[AGENT_MODEL_CAP];
typedef struct {
    size_t caret, anchor;
    int top, left, columns;
    bool focused, dragging, row_end;
    float highlight;
    double blink_start;
} Editor;

static Editor draft_edit = {.focused = true}, model_edit;
static bool creating;
static size_t provider, thinking;
static int scroll;
static Font chat_font;
static bool tried_font, font_ready;
static float ui_scale;
static int chat_width, chat_margin, text_size, line_height, cell_width;
static int transcript_top, transcript_rows, status_y;
static float animation_step;
static bool over_field;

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
    chat_width = GetScreenWidth() - 2 * chat_margin;
    text_size = ui(BASE_TEXT_SIZE);
    line_height = ui(BASE_LINE_HEIGHT);
    cell_width = (int)MeasureTextEx(chat_font, "M", text_size, 0).x + 1;
    transcript_top = ui(TRANSCRIPT_TOP);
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
    reply->provider[sizeof reply->provider - 1] = '\0';
    reply->model[sizeof reply->model - 1] = '\0';
    reply->thinking[sizeof reply->thinking - 1] = '\0';
    reply->status[sizeof reply->status - 1] = '\0';
    reply->transcript[sizeof reply->transcript - 1] = '\0';
    if (reply->id != view.id) {
        scroll = 0;
        draft[0] = '\0';
    }
    if (reply->id != view.id || (reply->ok && ipc.request.command == AGENT_PROMPT)) {
        draft_edit = (Editor){.focused = true, .blink_start = now};
    }
    if (reply->ok && ipc.request.command == AGENT_CREATE) creating = false;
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

enum Button_Id { PREV, NEXT, NEW, CANCEL, PROVIDER_BUTTON, THINKING_BUTTON, CREATE, SEND,
                 BUTTON_COUNT };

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
    Color fill = ColorLerp(MAROON, (Color){222, 72, 96, 255}, hover[id]);
    fill = ColorLerp(fill, (Color){116, 22, 49, 255}, press[id]);
    rect.y += ui(2) * press[id];
    DrawRectangleRec(rect, enabled ? fill : LIGHTGRAY);
    int width = (int)MeasureTextEx(chat_font, text, text_size, 0).x;
    draw_text(text, (int)rect.x + ((int)rect.width - width) / 2,
              (int)rect.y + ((int)rect.height - text_size) / 2, enabled ? WHITE : GRAY);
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

static bool update_field(Editor *e, char *text, size_t capacity, Text_Layout *l,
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
    return hover && wheel != 0;
}

static void text_field(const Editor *e, const Text_Layout *l, const char *text,
                       const char *placeholder, bool enabled) {
    Rectangle r = l->rect;
    DrawRectangleRec(r, ColorLerp(LIGHTGRAY, (Color){250, 245, 248, 255}, e->highlight));
    DrawRectangleLinesEx(r, 1 + e->highlight, ColorLerp(GRAY, MAROON, e->highlight));
    int x = (int)r.x + ui(FIELD_PADDING), y = (int)r.y + (ui(FIELD_HEIGHT) - text_size) / 2;
    BeginScissorMode(x, (int)r.y, (int)r.width - 2 * ui(FIELD_PADDING), (int)r.height);
    if (!*text) draw_text(placeholder, x, y, DARKGRAY);
    size_t start = selection_start(e), end = selection_end(e);
    Color selection = ColorLerp(GRAY, (Color){215, 159, 181, 255}, e->highlight);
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
            DrawTextCodepoint(chat_font, cp, (Vector2){px, y}, text_size, BLACK);
            pos += (size_t)bytes;
        }
        if (text[line.end] == '\n' && line.end >= start && line.end < end) {
            DrawRectangle(px, y - 1, cell_width, line_height, selection);
        }
        if (show_caret && row == cursor_row) {
            int col = column_at(text, line.start, e->caret) - e->left;
            DrawRectangle(x + col * cell_width, y - 1, ui(2), text_size + 2, MAROON);
        }
    }
    EndScissorMode();
    if (l->count > l->visible) {
        float track = r.height - 4;
        float thumb = track * l->visible / l->count;
        if (thumb < ui(8)) thumb = ui(8);
        float offset = (track - thumb) * e->top / (l->count - l->visible);
        DrawRectangleRec((Rectangle){r.x + r.width - ui(4), r.y + 2 + offset, ui(2), thumb}, MAROON);
    }
}

static const char *next_row(const char *text, int y, bool draw) {
    for (int col = 0; col < chat_width / cell_width && *text && *text != '\n'; ++col) {
        int bytes;
        int cp = GetCodepointNext(text, &bytes);
        if (draw && cp >= 32) {
            DrawTextCodepoint(chat_font, cp, (Vector2){chat_margin + col * cell_width, y},
                              text_size, DARKGRAY);
        }
        text += bytes;
    }
    return *text == '\n' ? text + 1 : text;
}

static void draw_transcript(bool scroll_transcript) {
    if (transcript_rows <= 0) return;
    if (!view.transcript[0]) {
        draw_text(view.id ? "No transcript yet." : "Choose New to create an agent.",
                  chat_margin, transcript_top, DARKGRAY);
        return;
    }
    if (scroll_transcript) scroll += (int)GetMouseWheelMove();
    int rows = 0;
    for (const char *p = view.transcript; *p; p = next_row(p, 0, false)) ++rows;
    int max_scroll = rows > transcript_rows ? rows - transcript_rows : 0;
    if (scroll < 0) scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    const char *line = view.transcript;
    for (int i = max_scroll - scroll; i > 0; --i) line = next_row(line, 0, false);
    BeginScissorMode(chat_margin, transcript_top, chat_width, transcript_rows * line_height);
    for (int i = 0; i < transcript_rows && *line; ++i) {
        line = next_row(line, transcript_top + i * line_height, true);
    }
    EndScissorMode();
}

static void draw_status(int y, const char *hint) {
    const char *status = notice ? notice : transport_notice ? transport_notice :
                         action_pending() ? "Waiting for agent service..." :
                         view.status[0] ? view.status : hint;
    BeginScissorMode(chat_margin, y, chat_width, line_height);
    draw_text(status, chat_margin, y, DARKGRAY);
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
    draw_text("New agent", chat_margin, ui(15), DARKGRAY);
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
    draw_text("Model", chat_margin, ui(96), DARKGRAY);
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
    draw_status(ui(208), "Set provider, model, and thinking, then create.");
}

static void draw_chat(void) {
    bool editable = !action_pending();
    bool ready = editable && connected;
    bool cycle = ready && view.count > 1;
    bool tab = IsKeyPressed(KEY_TAB), shift = shift_down();
    bool prev = button(PREV, control(CHAT_MARGIN, 10, 62), "Prev", cycle, tab && shift);
    bool next = button(NEXT, control(86, 10, 62), "Next", cycle, tab && !shift);
    bool add = button(NEW, control(156, 10, 94), "New F2", editable, IsKeyPressed(KEY_F2));
    draw_text(TextFormat("Agent %u / %u", (unsigned)view.id, (unsigned)view.count),
              ui(268), ui(15), DARKGRAY);
    if (add) {
        creating = true;
        model[0] = '\0';
        model_edit = (Editor){.focused = true, .blink_start = GetTime()};
        notice = NULL;
        return;
    }
    if (prev || next) {
        uint32_t id = prev ? (view.id > 1 ? view.id - 1 : view.count) :
                                  (view.id < view.count ? view.id + 1 : 1);
        queue_action(AGENT_GET, id);
    }
    int info_y = ui(44);
    BeginScissorMode(chat_margin, info_y, chat_width, line_height);
    if (view.id) {
        draw_text(TextFormat("%s  %s  [%s]  %s", view.provider, view.model, view.thinking,
                            !view.running ? "not running" : view.busy ? "busy" : "ready"),
                  chat_margin, info_y, DARKGRAY);
    }
    EndScissorMode();
    int send_width = ui(SEND_WIDTH);
    int field_width = chat_width - send_width - ui(BUTTON_GAP);
    int prompt_bottom = GetScreenHeight() - CLANKER_STATUS_HEIGHT - FOOTER_GAP;
    bool draft_enabled = view.id && !action_pending();
    Text_Layout layout;
    bool draft_wheel = update_field(&draft_edit, draft, sizeof draft, &layout, prompt_bottom,
                                    field_width, draft_enabled, true);
    status_y = (int)layout.rect.y - line_height - ui(STATUS_GAP);
    transcript_rows = (status_y - transcript_top) / line_height;
    draw_transcript(!draft_wheel);
    bool can_send = ready && draft_enabled && view.running && !view.busy && draft[0] != '\0';
    Rectangle send_box = {GetScreenWidth() - chat_margin - send_width, prompt_bottom - ui(FIELD_HEIGHT),
                          send_width, ui(FIELD_HEIGHT)};
    if (button(SEND, send_box, "Send Enter", can_send, !shift && IsKeyPressed(KEY_ENTER)) &&
        queue_action(AGENT_PROMPT, view.id)) {
        memcpy(queued.prompt, draft, strlen(draft) + 1);
    }
    draw_status(status_y, "Shift+Enter: new line   Tab: select agent");
    text_field(&draft_edit, &layout, draft, !view.id ? "Create an agent first" :
               !view.running ? "Agent is not running" : "Type a prompt", draft_enabled);
}

static void update(float delta_seconds) {
    if (!load_chat_font()) return;
    animation_step = delta_seconds * CONTROL_FADE_RATE;
    over_field = false;
    layout_chat();
    double now = GetTime();
    reap_service();
    pump_request(now);
    if (creating) draw_create();
    else draw_chat();
    SetMouseCursor(over_field ? MOUSE_CURSOR_IBEAM : MOUSE_CURSOR_DEFAULT);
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
