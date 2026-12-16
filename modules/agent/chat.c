#define _POSIX_C_SOURCE 200809L

#include "../../module.h"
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
#define FOOTER_SPACE 34
#define FIELD_HEIGHT 30
#define STATUS_GAP 6
#define BUTTON_GAP 8
#define SEND_WIDTH 118
#define BASE_TEXT_SIZE 18
#define BASE_LINE_HEIGHT 24
#define BASE_WINDOW_WIDTH 960.0f
#define MIN_UI_SCALE 0.8f
#define MAX_UI_SCALE 1.4f
#define FONT_ATLAS_SIZE 36
#define FONT_PATH "modules/agent/assets/Iosevka-Chat.ttf"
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
    int top, left;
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
    // These are the Unicode ranges included in the vendored Iosevka face.
    static const int ranges[][2] = {{0x20, 0x24f}, {0x2000, 0x206f},
                                    {0x2190, 0x21ff}, {0x2500, 0x259f}};
    int codepoints[(0x24f - 0x20 + 1) + (0x206f - 0x2000 + 1) +
                   (0x21ff - 0x2190 + 1) + (0x259f - 0x2500 + 1)];
    int count = 0;
    for (size_t i = 0; i < sizeof ranges / sizeof ranges[0]; ++i) {
        for (int cp = ranges[i][0]; cp <= ranges[i][1]; ++cp) codepoints[count++] = cp;
    }
    chat_font = LoadFontEx(FONT_PATH, FONT_ATLAS_SIZE, codepoints, count);
    font_ready = IsFontValid(chat_font) && chat_font.texture.id != GetFontDefault().texture.id;
    if (font_ready) SetTextureFilter(chat_font.texture, TEXTURE_FILTER_BILINEAR);
    else TraceLog(LOG_ERROR, "Could not load the chat font: %s", FONT_PATH);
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

static bool button(Rectangle rect, const char *text, bool enabled) {
    DrawRectangleRec(rect, enabled ? MAROON : LIGHTGRAY);
    int width = (int)MeasureTextEx(chat_font, text, text_size, 0).x;
    draw_text(text, (int)rect.x + ((int)rect.width - width) / 2,
              (int)rect.y + ((int)rect.height - text_size) / 2, enabled ? WHITE : GRAY);
    return enabled && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
           CheckCollisionPointRec(GetMousePosition(), rect);
}

static void edit_text(char *text, size_t capacity, bool enabled) {
    size_t length = strlen(text);
    for (int cp = GetCharPressed(); cp != 0; cp = GetCharPressed()) {
        if (!enabled || cp < 32 || cp == 127) continue;
        int bytes;
        const char *utf8 = CodepointToUTF8(cp, &bytes);
        if ((size_t)bytes < capacity - length) {
            memcpy(text + length, utf8, (size_t)bytes);
            length += (size_t)bytes;
            text[length] = '\0';
        }
    }
    if (enabled && length > 0 && (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE))) {
        do {
            --length;
        } while (length > 0 && ((unsigned char)text[length] & 0xC0) == 0x80);
        text[length] = '\0';
    }
}

static void text_field(int y, int width, const char *text, const char *placeholder) {
    int height = ui(FIELD_HEIGHT), padding = ui(6);
    DrawRectangle(chat_margin, y, width, height, LIGHTGRAY);
    BeginScissorMode(chat_margin + padding, y, width - 2 * padding, height);
    int excess = (int)MeasureTextEx(chat_font, text, text_size, 0).x - (width - 2 * padding);
    draw_text(*text ? text : placeholder, chat_margin + padding - (excess > 0 ? excess : 0),
              y + (height - text_size) / 2, *text ? BLACK : DARKGRAY);
    EndScissorMode();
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

static void draw_transcript(void) {
    if (!view.transcript[0]) {
        draw_text(view.id ? "No transcript yet." : "Choose New to create an agent.",
                  chat_margin, transcript_top, DARKGRAY);
        return;
    }
    scroll += (int)GetMouseWheelMove();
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
    bool cancel = button(cancel_box, "Cancel F2", editable);
    if (editable && (cancel || IsKeyPressed(KEY_F2))) {
        creating = false;
        notice = NULL;
        return;
    }
    draw_text("New agent", chat_margin, ui(15), DARKGRAY);
    bool change_provider = button(control(CHAT_MARGIN, 50, 206),
                                  TextFormat("Provider: %s  F3", providers[provider].name), editable);
    if (editable && (change_provider || IsKeyPressed(KEY_F3))) {
        provider = (provider + 1) % (sizeof providers / sizeof providers[0]);
        thinking = 0;
        model[0] = '\0';
        notice = NULL;
    }
    bool change_thinking = button(control(230, 50, 206),
                                  TextFormat("Thinking: %s  F4", providers[provider].levels[thinking]),
                                  editable);
    if (editable && (change_thinking || IsKeyPressed(KEY_F4))) {
        thinking = (thinking + 1) % providers[provider].count;
        notice = NULL;
    }
    edit_text(model, sizeof model, editable);
    draw_text("Model", chat_margin, ui(96), DARKGRAY);
    text_field(ui(122), chat_width, model, providers[provider].model_hint);
    bool create = button(control(CHAT_MARGIN, 164, 132), "Create Enter", editable && connected);
    if (editable && connected && (create || IsKeyPressed(KEY_ENTER))) {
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
    bool prev = button(control(CHAT_MARGIN, 10, 62), "Prev", cycle);
    bool next = button(control(86, 10, 62), "Next", cycle);
    bool add = button(control(156, 10, 94), "New F2", editable);
    draw_text(TextFormat("Agent %u / %u", (unsigned)view.id, (unsigned)view.count),
              ui(268), ui(15), DARKGRAY);
    if (editable && (add || IsKeyPressed(KEY_F2))) {
        creating = true;
        model[0] = '\0';
        notice = NULL;
        return;
    }
    if (cycle && (prev || next || IsKeyPressed(KEY_TAB))) {
        bool backwards = prev || (!next && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)));
        uint32_t id = backwards ? (view.id > 1 ? view.id - 1 : view.count) :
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
    draw_transcript();
    edit_text(draft, sizeof draft, view.id && !action_pending());
    bool can_send = ready && view.id && view.running && !view.busy && draft[0] != '\0';
    int send_width = ui(SEND_WIDTH);
    int field_width = chat_width - send_width - ui(BUTTON_GAP);
    Rectangle send_box = {GetScreenWidth() - chat_margin - send_width, prompt_y,
                          send_width, ui(FIELD_HEIGHT)};
    bool send_prompt = button(send_box, "Send Enter", can_send);
    if (can_send && (send_prompt || IsKeyPressed(KEY_ENTER)) && queue_action(AGENT_PROMPT, view.id)) {
        memcpy(queued.prompt, draft, strlen(draft) + 1);
    }
    draw_status(status_y, "Tab: select agent   Wheel: scroll transcript");
    text_field(prompt_y, field_width, draft, !view.id ? "Create an agent first" :
               !view.running ? "Agent is not running" : "Type a prompt");
}

static void update(float delta_seconds) {
    (void)delta_seconds;
    if (!load_chat_font()) return;
    layout_chat();
    double now = GetTime();
    reap_service();
    pump_request(now);
    if (creating) draw_create();
    else draw_chat();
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
    static const struct ClankerModule module = {CLANKER_ABI, update};
    return &module;
}
