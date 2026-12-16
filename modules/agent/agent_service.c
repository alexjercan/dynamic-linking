// Native agent service. The chat module starts it as build/agent-service <socket>.
#define _GNU_SOURCE

#include "agent_ipc.h"
#include "agent_protocol.h"
#define AIDS_IMPLEMENTATION
#include "../../vendor/aids.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CLIENT_LIMIT 16
#define IO_CHUNK 8192
#define LINE_LIMIT (8u * 1024u * 1024u)
#define SERVICE_TICK_MS 15
#define CLIENT_TICKS 120
#define SHUTDOWN_TICKS 20
#define AGENT_TIMEOUT_MS 600000u
#define AGENT_TIMEOUT_TICKS (AGENT_TIMEOUT_MS / SERVICE_TICK_MS)
#define LOCK_MODE 0600

#define TRANSCRIPT_NO_TEXT "[No text]"
#define TOOL_LIMIT 32
#define TOOL_ID_CAP 256
#define TOOL_DETAIL_CAP 2048
#define TOOL_TRUNCATED "\n[Detail truncated]"
#define TRANSCRIPT_INTERRUPTED "\n[Turn interrupted]"
#define INVALID_AGENT_NAME "Enter a non-blank name on one line."
#define INVALID_AGENT_CONFIG "Invalid agent configuration"

extern char **environ;

typedef struct {
    uint64_t serial;
    Agent_Tool_State state;
    char id[TOOL_ID_CAP], name[AGENT_TOOL_NAME_CAP], preview[AGENT_TOOL_PREVIEW_CAP];
    char input[TOOL_DETAIL_CAP], output[TOOL_DETAIL_CAP];
} Tool_Call;

typedef struct {
    Agent_Summary info;
    char status[AGENT_STATUS_CAP];
    char transcript[AGENT_TRANSCRIPT_CAP];
    char answer[AGENT_TRANSCRIPT_CAP];
    Tool_Call tools[TOOL_LIMIT];
    size_t tool_count;
    uint64_t tool_serial;
    const char *cwd;
    Agent_Protocol protocol;
    pid_t pid;
    int input, output;
    bool failed;
    bool starting;
    unsigned idle;
    Aids_String_Builder line;    // Partial CLI output line.
    Aids_String_Builder pending; // Queued CLI input; bytes before pending_at are sent.
    unsigned long pending_at;
} Agent;

typedef struct {
    int fd;
    unsigned age;
} Client;

static void tail_append(char *dst, size_t cap, const char *text) {
    size_t len = strlen(text), old = strlen(dst);
    if (len >= cap) {
        text += len - cap + 1;
        while (((unsigned char)*text & 0xc0) == 0x80) ++text;
        len = strlen(text);
        old = 0;
    } else if (old + len >= cap) {
        size_t start = old + len - cap + 1;
        while (start < old && ((unsigned char)dst[start] & 0xc0) == 0x80) ++start;
        old -= start;
        memmove(dst, dst + start, old);
    }
    memcpy(dst + old, text, len + 1);
}

static void status(Agent *a, const char *text) {
    snprintf(a->status, sizeof a->status, "%s", text);
}

static bool queue_json(void *context, const char *line) {
    Agent *a = context;
    // Drop the bytes already written so the queue holds only unsent input.
    size_t len = strlen(line), left = a->pending.items.count - a->pending_at;
    if (left) memmove(a->pending.items.items, a->pending.items.items + a->pending_at, left);
    a->pending.items.count = left;
    a->pending_at = 0;
    if (len >= LINE_LIMIT || left + len + 1 > LINE_LIMIT) return false;
    return aids_string_builder_append_slice(&a->pending, aids_string_slice_from_parts(
               (const unsigned char *)line, len)) == AIDS_OK &&
           aids_string_builder_appendc(&a->pending, '\n') == AIDS_OK;
}

static void answer(void *context, const char *text, bool append) {
    Agent *a = context;
    if (!append) a->answer[0] = '\0';
    tail_append(a->answer, sizeof a->answer, text);
}

/* Keep only complete records so a trimmed tool result cannot appear as reply text. */
static void append_record(char *dst, const char *prefix, const char *text) {
    Aids_String_Slice body = aids_string_slice_from_cstr(text);
    size_t prefix_len = strlen(prefix), old = strlen(dst);
    size_t limit = AGENT_TRANSCRIPT_CAP - 1 - prefix_len;
    if (body.len > limit) {
        size_t skip = body.len - limit;
        while ((body.str[skip] & 0xc0) == 0x80) ++skip;
        body.str += skip;
        body.len -= skip;
    }
    size_t need = prefix_len + body.len;
    if (old + need >= AGENT_TRANSCRIPT_CAP) {
        const char *keep = strchr(dst + old + need - (AGENT_TRANSCRIPT_CAP - 1), AGENT_RECORD_SEPARATOR);
        old = keep ? strlen(keep) : 0;
        if (old) memmove(dst, keep, old);
    }
    memcpy(dst + old, prefix, prefix_len);
    old += prefix_len;
    for (size_t i = 0; i < body.len; ++i) {
        dst[old + i] = body.str[i] == AGENT_RECORD_SEPARATOR ? '?' : (char)body.str[i];
    }
    dst[old + body.len] = '\0';
}

static void copy_detail(char dst[TOOL_DETAIL_CAP], const char *text) {
    size_t len = strlen(text);
    if (len < TOOL_DETAIL_CAP) {
        memcpy(dst, text, len + 1);
        return;
    }
    len = TOOL_DETAIL_CAP - sizeof TOOL_TRUNCATED;
    while (((unsigned char)text[len] & 0xc0) == 0x80) --len;
    memcpy(dst, text, len);
    memcpy(dst + len, TOOL_TRUNCATED, sizeof TOOL_TRUNCATED);
}

static void copy_preview(char dst[AGENT_TOOL_PREVIEW_CAP], const char *text) {
    static const char ellipsis[] = "...";
    size_t len = strcspn(text, "\r\n");
    while (len && (text[len - 1] == ' ' || text[len - 1] == '\t')) --len;
    bool clipped = len >= AGENT_TOOL_PREVIEW_CAP;
    if (clipped) {
        len = AGENT_TOOL_PREVIEW_CAP - sizeof ellipsis;
        while (((unsigned char)text[len] & 0xc0) == 0x80) --len;
    }
    for (size_t i = 0; i < len; ++i) dst[i] = (unsigned char)text[i] < ' ' ? ' ' : text[i];
    if (clipped) memcpy(dst + len, ellipsis, sizeof ellipsis);
    else dst[len] = '\0';
}

static void append_tool(char *transcript, const Tool_Call *call, bool busy) {
    static const char *const states[] = {
        [AGENT_TOOL_RUNNING] = " [Running]", [AGENT_TOOL_COMPLETE] = " [Done]",
        [AGENT_TOOL_FAILED] = AGENT_TOOL_FAILED_LABEL, [AGENT_TOOL_UNFINISHED] = " [Unfinished]",
    };
    Agent_Tool_State state = !busy && call->state == AGENT_TOOL_RUNNING ? AGENT_TOOL_UNFINISHED : call->state;
    char body[AGENT_TOOL_HEADING_CAP + AGENT_TOOL_PREVIEW_CAP + 2 * TOOL_DETAIL_CAP + 64];
    snprintf(body, sizeof body, "%" PRIu64 " %s%s\n%s\n%s%s%s%s%s", call->serial, call->name,
             states[state], call->preview, call->input[0] ? "Input:\n" : "", call->input,
             call->input[0] && call->output[0] ? "\n\n" : "", call->output[0] ? "Output:\n" : "", call->output);
    append_record(transcript, AGENT_TRANSCRIPT_TOOL, body);
}

static void record_tool(void *context, const char *id, const char *name, Agent_Tool_State state,
                        const char *preview, const char *input, const char *output) {
    Agent *a = context;
    if (!a->info.busy || strlen(id) >= TOOL_ID_CAP) return;
    size_t index = 0;
    while (index < a->tool_count && strcmp(a->tools[index].id, id)) ++index;
    if (index == a->tool_count) {
        if (!name || !*name) return;
        if (index == TOOL_LIMIT) {
            append_tool(a->transcript, &a->tools[0], false);
            memmove(a->tools, a->tools + 1, (TOOL_LIMIT - 1) * sizeof a->tools[0]);
            --index;
        } else ++a->tool_count;
        a->tools[index] = (Tool_Call){.serial = ++a->tool_serial};
        memcpy(a->tools[index].id, id, strlen(id) + 1);
    }
    Tool_Call *call = &a->tools[index];
    if (name && *name) {
        size_t len = strlen(name);
        if (len >= sizeof call->name) {
            len = sizeof call->name - 1;
            while (((unsigned char)name[len] & 0xc0) == 0x80) --len;
        }
        for (size_t i = 0; i < len; ++i) call->name[i] = (unsigned char)name[i] < ' ' ? ' ' : name[i];
        call->name[len] = '\0';
    }
    if (state != AGENT_TOOL_RUNNING) call->state = state;
    if (preview) copy_preview(call->preview, preview);
    if (input) copy_detail(call->input, input);
    if (output) copy_detail(call->output, output);
}

static void ready(void *context) {
    Agent *a = context;
    a->starting = false;
    if (!a->info.busy) status(a, AGENT_STATUS_READY);
}

static void finish_turn(Agent *a) {
    if (!a->info.busy) return;
    for (size_t i = 0; i < a->tool_count; ++i) append_tool(a->transcript, &a->tools[i], false);
    a->tool_count = 0;
    append_record(a->transcript, AGENT_TRANSCRIPT_ASSISTANT, a->answer[0] ? a->answer : TRANSCRIPT_NO_TEXT);
    a->answer[0] = '\0';
    a->info.busy = 0;
}

static void done(void *context) {
    Agent *a = context;
    finish_turn(a);
    status(a, AGENT_STATUS_READY);
}

static void context_usage(void *context, uint64_t used, uint64_t capacity) {
    Agent *a = context;
    a->info.context_used = used;
    a->info.context_capacity = capacity;
}

static void protocol_error(void *context, const char *text) {
    Agent *a = context;
    a->failed = true;
    status(a, text);
}

static void pause_tick(void) {
    poll(NULL, 0, SERVICE_TICK_MS);
}

static void stop_agent(Agent *a) {
    if (a->info.busy) {
        tail_append(a->answer, sizeof a->answer, TRANSCRIPT_INTERRUPTED);
        finish_turn(a);
    }
    if (a->pid > 0) {
        close(a->input);
        close(a->output);
        kill(-a->pid, SIGTERM);
        pid_t result = 0;
        for (unsigned i = 0; i < SHUTDOWN_TICKS && result == 0; ++i) {
            result = waitpid(a->pid, NULL, WNOHANG);
            if (result == 0) pause_tick();
        }
        if (result <= 0) {
            kill(-a->pid, SIGKILL);
            while (waitpid(a->pid, NULL, 0) < 0 && errno == EINTR) {}
        }
    }
    a->pid = 0;
    a->info.running = 0;
    context_usage(a, 0, 0);
    a->failed = false;
    a->starting = false;
    aids_string_builder_clear(&a->pending);
    a->pending_at = 0;
    aids_string_builder_clear(&a->line);
    agent_protocol_free(&a->protocol);
}

static int spawn_backend(Agent *a, char **argv) {
    int input[2], output[2];
    if (pipe2(input, O_CLOEXEC) != 0) return errno;
    if (pipe2(output, O_CLOEXEC) != 0) {
        int err = errno;
        close(input[0]);
        close(input[1]);
        return err;
    }
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attrs;
    int err = posix_spawn_file_actions_init(&actions);
    if (err == 0) {
        err = posix_spawnattr_init(&attrs);
        if (err == 0) {
            sigset_t defaults;
            sigemptyset(&defaults);
            sigaddset(&defaults, SIGPIPE);
            sigaddset(&defaults, SIGINT);
            err = posix_spawnattr_setsigdefault(&attrs, &defaults);
            if (err == 0) err = posix_spawnattr_setpgroup(&attrs, 0);
            if (err == 0) err = posix_spawnattr_setflags(&attrs, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
            if (err == 0) err = posix_spawn_file_actions_adddup2(&actions, input[0], STDIN_FILENO);
            if (err == 0) err = posix_spawn_file_actions_adddup2(&actions, output[1], STDOUT_FILENO);
            if (err == 0) err = posix_spawnp(&a->pid, argv[0], &actions, &attrs, argv, environ);
            posix_spawnattr_destroy(&attrs);
        }
        posix_spawn_file_actions_destroy(&actions);
    }
    close(input[0]);
    close(output[1]);
    if (err != 0) {
        close(input[1]);
        close(output[0]);
        a->pid = 0;
    } else {
        a->input = input[1];
        a->output = output[0];
        if (fcntl(a->input, F_SETFL, O_NONBLOCK) < 0 || fcntl(a->output, F_SETFL, O_NONBLOCK) < 0) {
            err = errno;
            stop_agent(a);
        }
    }
    return err;
}

static void start_agent(Agent *a) {
    char *argv[AGENT_ARGV_CAP];
    if (!agent_protocol_argv(a->info.provider, a->info.model, a->info.thinking, argv)) {
        status(a, "Invalid provider, model, or thinking level");
        return;
    }
    int err = spawn_backend(a, argv);
    if (err != 0) {
        snprintf(a->status, sizeof a->status, "Cannot start %s: %s", argv[0], strerror(err));
        return;
    }
    status(a, AGENT_STATUS_STARTING);
    a->starting = true;
    a->info.running = 1;
    a->idle = 0;
    Agent_Protocol_IO io = { .context = a, .send = queue_json, .text = answer,
                             .ready = ready, .done = done, .error = protocol_error,
                             .usage = context_usage, .tool = record_tool };
    if (!agent_protocol_start(&a->protocol, a->info.provider, a->info.model,
                              a->info.thinking, a->cwd, io) && !a->failed) {
        protocol_error(a, "Could not initialize CLI protocol");
    }
}

static bool accept_line_bytes(Agent *a, const char *bytes, size_t len) {
    return a->line.items.count + len < LINE_LIMIT &&
           aids_string_builder_append_slice(&a->line, aids_string_slice_from_parts(
               (const unsigned char *)bytes, len)) == AIDS_OK;
}

static void dispatch_line(Agent *a) {
    if (a->line.items.count != 0) {
        if (aids_string_builder_appendc(&a->line, '\0') != AIDS_OK) {
            protocol_error(a, aids_failure_reason());
            return;
        }
        agent_protocol_line(&a->protocol, (const char *)a->line.items.items);
    }
    aids_string_builder_clear(&a->line);
}

static void poll_agent(Agent *a) {
    if (a->pid <= 0) return;
    if (!a->failed && a->pending_at < a->pending.items.count) {
        ssize_t n = write(a->input, a->pending.items.items + a->pending_at,
                          a->pending.items.count - a->pending_at);
        if (n > 0) a->pending_at += (size_t)n;
        else if (n < 0 && errno != EAGAIN && errno != EINTR) protocol_error(a, "CLI input closed");
    }
    char bytes[IO_CHUNK];
    ssize_t n = a->failed ? -1 : read(a->output, bytes, sizeof bytes);
    if (!a->failed && n == 0) protocol_error(a, "CLI exited; check the terminal");
    if (!a->failed && n < 0 && errno != EAGAIN && errno != EINTR) protocol_error(a, strerror(errno));
    if (n > 0) a->idle = 0;
    else if (!a->failed && (a->info.busy || a->starting) &&
             ++a->idle >= AGENT_TIMEOUT_TICKS) protocol_error(a, "Timed out waiting for the CLI");
    for (size_t i = 0; !a->failed && n > 0 && i < (size_t)n;) {
        const char *newline = memchr(bytes + i, '\n', (size_t)n - i);
        size_t len = newline == NULL ? (size_t)n - i : (size_t)(newline - (bytes + i));
        if (!accept_line_bytes(a, bytes + i, len)) {
            protocol_error(a, "CLI message exceeded the input budget");
            break;
        }
        if (newline != NULL) dispatch_line(a);
        i += len + (newline != NULL);
    }
    if (a->failed) stop_agent(a);
}

static bool valid_request(const Agent_Request *r) {
    return memchr(r->provider, 0, sizeof r->provider) && memchr(r->model, 0, sizeof r->model) &&
           memchr(r->thinking, 0, sizeof r->thinking) && memchr(r->prompt, 0, sizeof r->prompt) &&
           memchr(r->name, 0, sizeof r->name);
}

static Aids_String_Slice submitted_name(const char *text) {
    Aids_String_Slice name = aids_string_slice_from_cstr(text);
    for (size_t i = 0; i < name.len; ++i) {
        if (name.str[i] < ' ' || name.str[i] == 127) return (Aids_String_Slice){0};
    }
    aids_string_slice_trim(&name);
    return name;
}

static void set_name(Agent *a, Aids_String_Slice name) {
    memcpy(a->info.name, name.str, name.len);
    a->info.name[name.len] = '\0';
}

static void set_config(Agent *a, const Agent_Request *r) {
    snprintf(a->info.provider, sizeof a->info.provider, "%s", r->provider);
    snprintf(a->info.model, sizeof a->info.model, "%s", r->model);
    snprintf(a->info.thinking, sizeof a->info.thinking, "%s", r->thinking);
}

static bool config_changed(const Agent *a, const Agent_Request *r) {
    return strcmp(a->info.provider, r->provider) != 0 || strcmp(a->info.model, r->model) != 0 ||
           strcmp(a->info.thinking, r->thinking) != 0;
}

static void handle(Agent_Request *r, Agent_Reply *reply, Aids_Array *agents,
                   uint32_t *selected, const char *cwd) {
    const char *error = NULL;
    uint32_t id = r->id != AGENT_SELECTED_ID ? r->id : *selected;
    Agent **items = (Agent **)agents->items;
    Agent *a = id > 0 && id <= agents->count ? items[id - 1] : NULL;
    if (!valid_request(r)) {
        error = "Invalid request";
    } else if (r->command == AGENT_CREATE) {
        Aids_String_Slice name = submitted_name(r->name);
        if (agents->count >= AGENT_LIMIT) error = "Agent limit reached";
        else if (!name.len) error = INVALID_AGENT_NAME;
        else if (!agent_protocol_valid_config(r->provider, r->model, r->thinking)) error = INVALID_AGENT_CONFIG;
        else {
            Agent *created = calloc(1, sizeof *created);
            if (created == NULL || aids_array_append(agents, &created) != AIDS_OK) {
                free(created);
                error = "Could not allocate agent";
            } else {
                a = created;
                *selected = id = (uint32_t)agents->count;
                a->cwd = cwd;
                aids_string_builder_init(&a->line);
                aids_string_builder_init(&a->pending);
                set_name(a, name);
                set_config(a, r);
                start_agent(a);
            }
        }
    } else if (r->command == AGENT_LIST || r->command == AGENT_GET) {
        if (a != NULL && r->command == AGENT_GET) *selected = id;
        else if (r->id != AGENT_SELECTED_ID && a == NULL) error = "Unknown agent";
    } else if (r->command == AGENT_EDIT) {
        Aids_String_Slice name = submitted_name(r->name);
        if (a == NULL) error = "Unknown agent";
        else if (!name.len) error = INVALID_AGENT_NAME;
        else if (!agent_protocol_valid_config(r->provider, r->model, r->thinking)) error = INVALID_AGENT_CONFIG;
        else {
            bool restart = config_changed(a, r);
            if (restart && a->info.busy) error = "Cannot change configuration while the agent is working.";
            else {
                set_name(a, name);
                if (restart) {
                    stop_agent(a);
                    set_config(a, r);
                    start_agent(a);
                }
            }
        }
    } else if (a == NULL) {
        error = "Select an agent first";
    } else if (r->command == AGENT_PROMPT) {
        if (!a->info.running) error = "Agent is not running";
        else if (a->info.busy) error = "Agent is already working";
        else if (r->prompt[0] == '\0') error = "Enter a prompt first";
        else if (!agent_protocol_prompt(&a->protocol, r->prompt)) error = "Agent is not ready to accept a prompt";
        else {
            a->info.busy = 1;
            a->idle = 0;
            status(a, AGENT_STATUS_WORKING);
            append_record(a->transcript, AGENT_TRANSCRIPT_USER, r->prompt);
        }
    } else error = "Unknown command";
    items = (Agent **)agents->items;
    // Editing any agent leaves the selected agent and its visible transcript unchanged.
    if (r->command == AGENT_EDIT) {
        id = *selected;
        a = id ? items[id - 1] : NULL;
    }
    if (a != NULL) {
        reply->id = id;
        memcpy(reply->status, a->status, sizeof reply->status);
        memcpy(reply->transcript, a->transcript, sizeof reply->transcript);
        for (size_t i = 0; i < a->tool_count; ++i) append_tool(reply->transcript, &a->tools[i], true);
        if (a->answer[0]) append_record(reply->transcript, AGENT_TRANSCRIPT_ASSISTANT, a->answer);
    }
    for (size_t i = 0; i < agents->count; ++i) reply->agents[i] = items[i]->info;
    reply->count = (uint32_t)agents->count;
    reply->selected = *selected;
    reply->ok = error == NULL;
    if (error != NULL) snprintf(reply->status, sizeof reply->status, "%s", error);
}

static int open_lock(const char *lock_path) {
    int lock = open(lock_path, O_CREAT | O_CLOEXEC | O_WRONLY | O_NOFOLLOW, LOCK_MODE);
    if (lock < 0) {
        aids_log(AIDS_ERROR, "Agent service: Could not open %s: %s", lock_path, strerror(errno));
        return -1;
    }
    if (flock(lock, LOCK_EX | LOCK_NB) != 0) {
        int err = errno;
        if (err == EWOULDBLOCK) aids_log(AIDS_INFO, "Agent service: Already running for %s", lock_path);
        else aids_log(AIDS_ERROR, "Agent service: Could not lock %s: %s", lock_path, strerror(err));
        close(lock);
        return -1;
    }
    return lock;
}

/* Build a NUL-terminated string. */
static boolean build_text(Aids_String_Builder *sb, Aids_String_Slice text) {
    return aids_string_builder_append_slice(sb, text) == AIDS_OK &&
           aids_string_builder_appendc(sb, '\0') == AIDS_OK;
}

static const char *text_of(const Aids_String_Builder *sb) {
    return (const char *)sb->items.items;
}

/* Serve requests until the owner exits. */
static void serve(int server, pid_t owner, const char *cwd) {
    Aids_Array agents;
    aids_array_init(&agents, sizeof(Agent *));
    uint32_t selected = 0; // No agent is selected yet.
    Client clients[CLIENT_LIMIT];
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) clients[i].fd = -1;
    while (getppid() == owner) {
        for (size_t i = 0; i < CLIENT_LIMIT; ++i) {
            Client *c = &clients[i];
            if (c->fd < 0) {
                c->fd = accept4(server, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
                c->age = 0;
                if (c->fd < 0) continue;
            }
            Agent_Request request;
            ssize_t n = recv(c->fd, &request, sizeof request, MSG_TRUNC);
            if (n < 0 && (errno == EAGAIN || errno == EINTR) && ++c->age < CLIENT_TICKS) continue;
            if (n == sizeof request) {
                Agent_Reply reply = {0};
                handle(&request, &reply, &agents, &selected, cwd);
                send(c->fd, &reply, sizeof reply, MSG_NOSIGNAL);
            } else if (n >= 0) {
                aids_log(AIDS_WARNING, "Agent service: Rejected %zd-byte request; expected %zu",
                         n, sizeof request);
            }
            close(c->fd);
            c->fd = -1;
        }
        Agent **items = (Agent **)agents.items;
        for (unsigned long i = 0; i < agents.count; ++i) poll_agent(items[i]);
        pause_tick();
    }
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) if (clients[i].fd >= 0) close(clients[i].fd);
    Agent **items = (Agent **)agents.items;
    for (unsigned long i = 0; i < agents.count; ++i) {
        stop_agent(items[i]);
        aids_string_builder_free(&items[i]->line);
        aids_string_builder_free(&items[i]->pending);
        free(items[i]);
    }
    aids_array_free(&agents);
}

int main(int argc, char **argv) {
    if (argc != 2 || argv[1][0] == '\0') {
        aids_log(AIDS_ERROR, "Usage: %s socket-path", AGENT_SERVICE_PATH);
        return EXIT_FAILURE;
    }
    const char *path = argv[1];
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof address.sun_path) {
        aids_log(AIDS_ERROR, "Agent service: Socket path is too long: %s", path);
        return EXIT_FAILURE;
    }
    memcpy(address.sun_path, path, strlen(path) + 1);
    const char *slash = strrchr(path, '/');
    if (slash == NULL || slash == path || slash[1] == '\0') {
        aids_log(AIDS_ERROR, "Agent service: Socket path needs a directory and a name: %s", path);
        return EXIT_FAILURE;
    }
    pid_t owner = getppid();
    if (owner == 1) {
        aids_log(AIDS_ERROR, "Agent service: The loader already exited");
        return EXIT_FAILURE;
    }
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof cwd) == NULL) {
        aids_log(AIDS_ERROR, "Agent service: Could not get working directory: %s", strerror(errno));
        return EXIT_FAILURE;
    }

    int status = EXIT_FAILURE;
    int lock = -1, server = -1;
    Aids_String_Builder dir_name, lock_name;
    aids_string_builder_init(&dir_name);
    aids_string_builder_init(&lock_name);
    if (!build_text(&dir_name, aids_string_slice_from_parts((const unsigned char *)path,
                                                            (unsigned long)(slash - path))) ||
        aids_string_builder_append(&lock_name, "%.*s/%s", (int)(slash - path), path,
                                   AGENT_LOCK_NAME) != AIDS_OK ||
        aids_string_builder_appendc(&lock_name, '\0') != AIDS_OK) {
        aids_log(AIDS_ERROR, "Agent service: %s", aids_failure_reason());
        goto done;
    }
    const char *dir = text_of(&dir_name), *lock_path = text_of(&lock_name);
    if (mkdir(dir, AGENT_DIR_MODE) != 0 && errno != EEXIST) {
        aids_log(AIDS_ERROR, "Agent service: Could not create %s: %s", dir, strerror(errno));
        goto done;
    }
    if (!agent_private_dir(dir)) {
        aids_log(AIDS_ERROR, "Agent service: %s is not a private directory owned by this user", dir);
        goto done;
    }
    lock = open_lock(lock_path);
    if (lock < 0) goto done;

    server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    unlink(path); // The lock proves that no live service owns this socket.
    if (server < 0 || bind(server, (struct sockaddr *)&address, sizeof address) != 0 ||
        listen(server, CLIENT_LIMIT) != 0) {
        aids_log(AIDS_ERROR, "Agent service: Could not listen on %s: %s", path, strerror(errno));
    } else {
        signal(SIGPIPE, SIG_IGN);
        // Ctrl+C reaches the whole foreground group. Exit when the loader exits instead.
        signal(SIGINT, SIG_IGN);
        serve(server, owner, cwd);
        status = EXIT_SUCCESS;
    }
    if (server >= 0) close(server);
    unlink(path);
    unlink(lock_path);
    close(lock);
    rmdir(dir);
done:
    aids_string_builder_free(&lock_name);
    aids_string_builder_free(&dir_name);
    return status;
}
