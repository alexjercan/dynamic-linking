#define _GNU_SOURCE

#define AIDS_IMPLEMENTATION
#include "agent_manager.h"
#undef AIDS_IMPLEMENTATION
#include "agent_protocol.h"
#include "agent_mcp.h"
#include "agent_mcp_http.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define IO_CHUNK 8192
#define LINE_LIMIT (8u * 1024u * 1024u)
#define SHUTDOWN_GRACE_MS 300
#define AGENT_TIMEOUT_MS 600000
#define PEER_ENVELOPE_CAP (AGENT_PROMPT_CAP + AGENT_NAME_CAP + 160)
#define PEER_HEADER "Clanker message #%" PRIu32 " from agent #%" PRIu32
#define PEER_REPLY " (reply to message #%" PRIu32 ")"

#define TRANSCRIPT_NO_TEXT "[No text]"
#define HISTORY_ERROR "Could not allocate chat history."
#define TRANSCRIPT_INTERRUPTED "\n[Turn interrupted]"
#define TRANSCRIPT_CANCELLED "[Turn cancelled]"
#define PROMPT_NOT_SENT "Agent is not ready to accept a prompt"
#define INVALID_AGENT_NAME "Enter a non-blank name on one line."
#define INVALID_AGENT_CONFIG "Invalid agent configuration"
#define AGENT_LIMIT_REACHED "Agent limit reached"
#define AGENT_ALLOCATION_FAILED "Could not allocate agent"
#define UNKNOWN_AGENT "Unknown agent"

extern char **environ;

typedef struct {
    uint64_t serial;
    Agent_Tool_State state;
    char *id, *input, *output;
    char name[AGENT_TOOL_NAME_CAP], preview[AGENT_TOOL_PREVIEW_CAP];
} Tool_Call;

typedef struct Child {
    struct Child *next;
    pid_t pid;
    int64_t kill_at;
} Child;

typedef struct {
    uint32_t id, sender, reply_to;
    char name[AGENT_NAME_CAP], text[AGENT_PROMPT_CAP];
} Agent_Message;

// Keep the version 2 allocation and offsets. The former approval tail is opaque.
enum { MANAGER_V2_RESERVED_OFFSET = 4160, MANAGER_V2_SIZE = 8576 };

struct Agent_Manager {
    Aids_Array agents;
    uint32_t selected, last_id, last_message;
    char cwd[PATH_MAX];
    Child *retired;
    Agent_Mcp_Http *mcp;
    unsigned char reserved[MANAGER_V2_SIZE - MANAGER_V2_RESERVED_OFFSET];
};

_Static_assert(offsetof(Agent_Manager, reserved) == MANAGER_V2_RESERVED_OFFSET &&
               sizeof(Agent_Manager) == MANAGER_V2_SIZE, "Agent manager version 2 layout changed");

typedef struct {
    Agent_Summary info;
    char status[AGENT_STATUS_CAP];
    char redirect[AGENT_PROMPT_CAP];
    Aids_String_Builder transcript, answer;
    Aids_Array tools, messages;
    char authorization[AGENT_MCP_AUTH_CAP];
    bool peer_steered;
    bool history_failed;
    uint64_t tool_serial;
    Agent_Manager *manager;
    Agent_Protocol protocol;
    Child *child;
    int input, output;
    bool failed;
    bool starting;
    int64_t last_output;
    Aids_String_Builder line;    // Partial CLI output line.
    Aids_String_Builder pending; // Queued CLI input; bytes before pending_at are sent.
    unsigned long pending_at;
} Agent;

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

static void history_error(Agent *a) {
    a->failed = a->history_failed = true;
    status(a, HISTORY_ERROR);
}

static bool append_slice(Aids_String_Builder *dst, Aids_String_Slice text) {
    return !text.len || aids_string_builder_append_slice(dst, text) == AIDS_OK;
}

static bool append_text(Aids_String_Builder *dst, const char *text) {
    return append_slice(dst, aids_string_slice_from_cstr(text));
}

static void answer(void *context, const char *text, bool append) {
    Agent *a = context;
    if (!append) aids_string_builder_clear(&a->answer);
    if (!append_text(&a->answer, text)) history_error(a);
}

static void sanitize_body(Aids_String_Builder *dst, size_t start) {
    for (size_t i = start; i < dst->items.count; ++i) {
        if (dst->items.items[i] == AGENT_RECORD_SEPARATOR) dst->items.items[i] = '?';
    }
}

static bool append_record(Aids_String_Builder *dst, const char *prefix, Aids_String_Slice body) {
    size_t start = dst->items.count;
    if (!append_text(dst, prefix) || !append_slice(dst, body)) {
        dst->items.count = start;
        return false;
    }
    sanitize_body(dst, start + strlen(prefix));
    return true;
}

static bool append_answer(Aids_String_Builder *dst, const Agent *a) {
    Aids_String_Slice body = a->answer.items.count ?
        aids_string_slice_from_parts(a->answer.items.items, a->answer.items.count) :
        aids_string_slice_from_cstr(TRANSCRIPT_NO_TEXT);
    return append_record(dst, AGENT_TRANSCRIPT_ASSISTANT, body);
}

static bool replace_detail(char **dst, const char *text) {
    if (!text) return true;
    char *copy = strdup(text);
    if (!copy) return false;
    free(*dst);
    *dst = copy;
    return true;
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

static bool append_tool(Aids_String_Builder *transcript, const Tool_Call *call, bool busy) {
    static const char *const states[] = {
        [AGENT_TOOL_RUNNING] = " [Running]", [AGENT_TOOL_COMPLETE] = " [Done]",
        [AGENT_TOOL_FAILED] = AGENT_TOOL_FAILED_LABEL, [AGENT_TOOL_UNFINISHED] = " [Unfinished]",
    };
    Agent_Tool_State state = !busy && call->state == AGENT_TOOL_RUNNING ? AGENT_TOOL_UNFINISHED : call->state;
    bool input = call->input && *call->input, output = call->output && *call->output;
    size_t start = transcript->items.count;
    if (!append_text(transcript, AGENT_TRANSCRIPT_TOOL) ||
        aids_string_builder_append(transcript, "%" PRIu64 " %s%s\n%s\n", call->serial, call->name,
                                   states[state], call->preview) != AIDS_OK ||
        (input && (!append_text(transcript, "Input:\n") || !append_text(transcript, call->input))) ||
        (input && output && !append_text(transcript, "\n\n")) ||
        (output && (!append_text(transcript, "Output:\n") || !append_text(transcript, call->output)))) {
        transcript->items.count = start;
        return false;
    }
    sanitize_body(transcript, start + sizeof AGENT_TRANSCRIPT_TOOL - 1);
    return true;
}

static void record_tool(void *context, const char *id, const char *name, Agent_Tool_State state,
                        const char *preview, const char *input, const char *output) {
    Agent *a = context;
    if (!a->info.busy) return;
    Tool_Call *tools = (Tool_Call *)a->tools.items;
    size_t index = 0;
    while (index < a->tools.count && strcmp(tools[index].id, id)) ++index;
    if (index == a->tools.count) {
        if (!name || !*name) return;
        Tool_Call entry = {.serial = ++a->tool_serial, .id = strdup(id)};
        if (!entry.id || aids_array_append(&a->tools, &entry) != AIDS_OK) {
            free(entry.id);
            history_error(a);
            return;
        }
    }
    Tool_Call *call = &((Tool_Call *)a->tools.items)[index];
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
    if (!replace_detail(&call->input, input) || !replace_detail(&call->output, output)) history_error(a);
}

static void ready(void *context) {
    Agent *a = context;
    a->starting = false;
    if (!a->info.busy) status(a, AGENT_STATUS_READY);
}

static void finish_turn(Agent *a) {
    if (!a->info.busy) return;
    Tool_Call *tools = (Tool_Call *)a->tools.items;
    for (size_t i = 0; i < a->tools.count; ++i) {
        if (!append_tool(&a->transcript, &tools[i], false)) history_error(a);
        free(tools[i].id);
        free(tools[i].input);
        free(tools[i].output);
    }
    a->tools.count = 0;
    if (!append_answer(&a->transcript, a)) history_error(a);
    aids_string_builder_clear(&a->answer);
    a->info.busy = AGENT_IDLE;
    a->peer_steered = false;
}

static int64_t now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static const char *submit_prompt(Agent *a, const char *prompt, bool steer, const char *origin) {
    size_t start = a->transcript.items.count;
    if (!append_record(&a->transcript, origin, aids_string_slice_from_cstr(prompt))) {
        history_error(a);
        return HISTORY_ERROR;
    }
    bool sent = steer ? agent_protocol_steer(&a->protocol, prompt) : agent_protocol_prompt(&a->protocol, prompt);
    if (!sent) {
        a->transcript.items.count = start;
        return a->failed ? a->status : PROMPT_NOT_SENT;
    }
    a->info.busy = AGENT_ACTIVE;
    a->last_output = now_ms();
    status(a, AGENT_STATUS_WORKING);
    return NULL;
}

static void done(void *context, bool cancelled) {
    Agent *a = context;
    if (cancelled) {
        if (a->answer.items.count) answer(a, "\n", true);
        answer(a, TRANSCRIPT_CANCELLED, true);
    }
    finish_turn(a);
    if (!a->history_failed) {
        status(a, AGENT_STATUS_READY);
        if (a->redirect[0]) {
            const char *error = submit_prompt(a, a->redirect, false, AGENT_TRANSCRIPT_USER);
            if (error && error != a->status) status(a, error);
        }
    }
    a->redirect[0] = '\0';
}

static void control_error(void *context, bool cancel_rejected, const char *message) {
    Agent *a = context;
    if (cancel_rejected) {
        if (a->info.busy) a->info.busy = AGENT_ACTIVE;
        if (a->redirect[0]) {
            a->redirect[0] = '\0';
            snprintf(a->status, sizeof a->status, "Steering not sent: %s", message);
            return;
        }
    }
    status(a, message);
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

static Agent_Protocol_IO protocol_io(Agent *a) {
    return (Agent_Protocol_IO){.context = a, .send = queue_json, .text = answer,
                              .ready = ready, .done = done, .control_error = control_error,
                              .error = protocol_error, .usage = context_usage, .tool = record_tool};
}

static void stop_agent(Agent *a) {
    explicit_bzero(a->authorization, sizeof a->authorization);
    a->messages.count = 0;
    if (a->info.busy) {
        answer(a, TRANSCRIPT_INTERRUPTED, true);
        finish_turn(a);
    }
    if (a->child) {
        close(a->input);
        close(a->output);
        Child *child = a->child;
        kill(-child->pid, SIGTERM);
        child->kill_at = now_ms() + SHUTDOWN_GRACE_MS;
        child->next = a->manager->retired;
        a->manager->retired = child;
        a->child = NULL;
    }
    a->redirect[0] = '\0';
    a->info.running = 0;
    context_usage(a, 0, 0);
    a->failed = false;
    a->starting = false;
    aids_string_builder_clear(&a->pending);
    a->pending_at = 0;
    aids_string_builder_clear(&a->line);
    agent_protocol_free(&a->protocol);
}

static void free_agent(Agent *a) {
    aids_string_builder_free(&a->line);
    aids_string_builder_free(&a->pending);
    aids_string_builder_free(&a->transcript);
    aids_string_builder_free(&a->answer);
    aids_array_free(&a->tools);
    aids_array_free(&a->messages);
    free(a);
}

static int spawn_backend(Agent *a, const Agent_Launch *launch, pid_t *pid) {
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
    int err = 0;
    if (fcntl(input[1], F_SETFL, O_NONBLOCK) < 0 || fcntl(output[0], F_SETFL, O_NONBLOCK) < 0) {
        err = errno;
    } else {
        err = posix_spawn_file_actions_init(&actions);
    }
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
            if (err == 0) err = posix_spawnp(pid, launch->argv[0], &actions, &attrs, launch->argv, launch->envp);
            posix_spawnattr_destroy(&attrs);
        }
        posix_spawn_file_actions_destroy(&actions);
    }
    close(input[0]);
    close(output[1]);
    if (err != 0) {
        close(input[1]);
        close(output[0]);
    } else {
        a->input = input[1];
        a->output = output[0];
    }
    return err;
}

static bool issue_credential(Agent *a) {
    static const char hex[] = "0123456789abcdef";
    unsigned char secret[AGENT_MCP_SECRET_BYTES];
    bool ok = getrandom(secret, sizeof secret, GRND_NONBLOCK) == (ssize_t)sizeof secret;
    if (ok) {
        memcpy(a->authorization, AGENT_MCP_BEARER, sizeof AGENT_MCP_BEARER - 1);
        char *token = a->authorization + sizeof AGENT_MCP_BEARER - 1;
        for (size_t i = 0; i < sizeof secret; ++i) {
            token[2 * i] = hex[secret[i] >> 4];
            token[2 * i + 1] = hex[secret[i] & 15];
        }
        token[2 * sizeof secret] = '\0';
    }
    explicit_bzero(secret, sizeof secret);
    return ok;
}

static bool start_agent(Agent *a) {
    if (!issue_credential(a)) {
        status(a, "Could not generate an agent credential");
        return false;
    }
    Agent_Mcp mcp = {agent_mcp_http_url(a->manager->mcp), a->authorization};
    Agent_Launch launch = {0};
    if (!agent_protocol_prepare_launch(&launch, a->info.provider, a->info.model, a->info.thinking,
                                       a->manager->cwd, mcp, environ)) {
        status(a, "Could not prepare CLI launch and MCP registration");
        stop_agent(a);
        return false;
    }
    Child *child = calloc(1, sizeof *child);
    int err = child ? spawn_backend(a, &launch, &child->pid) : ENOMEM;
    agent_protocol_free_launch(&launch);
    if (err != 0) {
        free(child);
        snprintf(a->status, sizeof a->status, "Cannot start %s: %s", a->info.provider, strerror(err));
        stop_agent(a);
        return false;
    }
    a->child = child;
    status(a, AGENT_STATUS_STARTING);
    a->starting = true;
    a->info.running = 1;
    a->last_output = now_ms();
    if (!agent_protocol_start(&a->protocol, a->info.provider, a->info.model,
                              a->info.thinking, a->manager->cwd, mcp, protocol_io(a)) && !a->failed) {
        protocol_error(a, "Could not initialize CLI protocol");
    }
    a->protocol.io = (Agent_Protocol_IO){0};
    if (!a->failed) return true;
    stop_agent(a);
    return false;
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

/* A failed write must not raise SIGPIPE in the host or change its signal policy. */
static ssize_t write_pipe(int fd, const void *bytes, size_t count) {
    sigset_t pipe_signal, previous, pending;
    sigemptyset(&pipe_signal);
    sigaddset(&pipe_signal, SIGPIPE);
    int error = pthread_sigmask(SIG_BLOCK, &pipe_signal, &previous);
    if (error != 0) {
        errno = error;
        return -1;
    }
    if (sigpending(&pending) < 0) {
        error = errno;
        pthread_sigmask(SIG_SETMASK, &previous, NULL);
        errno = error;
        return -1;
    }
    ssize_t n = write(fd, bytes, count);
    error = errno;
    if (n < 0 && error == EPIPE && !sigismember(&pending, SIGPIPE)) {
        struct timespec no_wait = {0};
        while (sigtimedwait(&pipe_signal, NULL, &no_wait) < 0 && errno == EINTR) {}
    }
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    errno = error;
    return n;
}

static bool child_exited(const Child *child) {
    // Keep the leader unreaped so stop_agent retains the process group ID.
    siginfo_t exited = {0};
    return waitid(P_PID, (id_t)child->pid, &exited, WEXITED | WNOWAIT | WNOHANG) == 0 && exited.si_pid != 0;
}

static void poll_agent(Agent *a, int64_t now) {
    if (!a->child) return;
    a->protocol.io = protocol_io(a);
    if (!a->failed && a->pending_at < a->pending.items.count) {
        ssize_t n = write_pipe(a->input, a->pending.items.items + a->pending_at,
                               a->pending.items.count - a->pending_at);
        if (n > 0) a->pending_at += (size_t)n;
        else if (n < 0 && errno != EAGAIN && errno != EINTR) protocol_error(a, "CLI input closed");
    }
    char bytes[IO_CHUNK];
    ssize_t n = a->failed ? -1 : read(a->output, bytes, sizeof bytes);
    if (!a->failed && n == 0) protocol_error(a, "CLI exited; check the terminal");
    if (!a->failed && n < 0 && errno != EAGAIN && errno != EINTR) protocol_error(a, strerror(errno));
    if (n > 0) a->last_output = now;
    else if (!a->failed && (a->info.busy || a->starting) &&
             now - a->last_output >= AGENT_TIMEOUT_MS) protocol_error(a, "Timed out waiting for the CLI");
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
    // A descendant can keep stdout open after the CLI leader exits.
    if (!a->failed && child_exited(a->child)) protocol_error(a, "CLI exited; check the terminal");
    a->protocol.io = (Agent_Protocol_IO){0};
    if (a->failed) stop_agent(a);
}

static void deliver_message(Agent *a) {
    if (!a->info.running || a->starting || !a->messages.count ||
        a->pending_at != a->pending.items.count) return;
    bool steer = a->info.busy == AGENT_ACTIVE && !a->peer_steered && agent_protocol_can_steer(&a->protocol);
    if (a->info.busy != AGENT_IDLE && !steer) return;
    Agent_Message *m = (Agent_Message *)a->messages.items;
    char prompt[PEER_ENVELOPE_CAP];
    int n = snprintf(prompt, sizeof prompt, PEER_HEADER, m->id, m->sender);
    if (m->reply_to) n += snprintf(prompt + n, sizeof prompt - (size_t)n, PEER_REPLY, m->reply_to);
    snprintf(prompt + n, sizeof prompt - (size_t)n, "\nSender name: %s\n\n%s", m->name, m->text);
    a->protocol.io = protocol_io(a);
    const char *error = submit_prompt(a, prompt, steer, AGENT_TRANSCRIPT_PEER);
    a->protocol.io = (Agent_Protocol_IO){0};
    // Never re-send a message if the CLI may already have received it.
    if (error && error != a->status) status(a, error);
    if (steer) a->peer_steered = true;
    --a->messages.count;
    memmove(m, m + 1, a->messages.count * sizeof *m);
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

static Agent *find_agent(const Aids_Array *agents, uint32_t id) {
    Agent **items = (Agent **)agents->items;
    for (size_t i = 0; i < agents->count; ++i) {
        if (items[i]->info.id == id) return items[i];
    }
    return NULL;
}

static const char *validate_create(const Agent_Manager *manager, const Agent_Request *r) {
    if (manager->agents.count >= AGENT_LIMIT || manager->last_id == UINT32_MAX) {
        return AGENT_LIMIT_REACHED;
    }
    if (!submitted_name(r->name).len) return INVALID_AGENT_NAME;
    if (!agent_protocol_valid_config(r->provider, r->model, r->thinking)) return INVALID_AGENT_CONFIG;
    return NULL;
}

static Agent *create_agent(Agent_Manager *manager, const Agent_Request *r, uint32_t id) {
    Agent *a = calloc(1, sizeof *a);
    if (!a || aids_array_append(&manager->agents, &a) != AIDS_OK) {
        free(a);
        return NULL;
    }
    a->info.id = id;
    a->manager = manager;
    aids_string_builder_init(&a->line);
    aids_string_builder_init(&a->pending);
    aids_string_builder_init(&a->transcript);
    aids_string_builder_init(&a->answer);
    aids_array_init(&a->tools, sizeof(Tool_Call));
    aids_array_init(&a->messages, sizeof(Agent_Message));
    set_name(a, submitted_name(r->name));
    set_config(a, r);
    start_agent(a);
    return a;
}

static void remove_agent(Agent_Manager *manager, Agent *a) {
    Agent **items = (Agent **)manager->agents.items;
    size_t i = 0;
    while (items[i] != a) ++i;
    --manager->agents.count;
    memmove(&items[i], &items[i + 1], (manager->agents.count - i) * sizeof(*items));
    if (manager->selected == a->info.id) {
        manager->selected = manager->agents.count ? items[0]->info.id : AGENT_SELECTED_ID;
    }
    stop_agent(a);
    free_agent(a);
}

uint32_t agent_mcp_authenticate(Agent_Manager *manager, const char *authorization) {
    if (!authorization || strlen(authorization) != AGENT_MCP_AUTH_CAP - 1) return 0;
    Agent **items = (Agent **)manager->agents.items;
    for (size_t i = 0; i < manager->agents.count; ++i) {
        Agent *a = items[i];
        if (!a->info.running || !a->authorization[0]) continue;
        unsigned diff = 0;
        for (size_t j = 0; j < AGENT_MCP_AUTH_CAP - 1; ++j) {
            diff |= (unsigned char)a->authorization[j] ^ (unsigned char)authorization[j];
        }
        if (!diff) return a->child && !child_exited(a->child) ? a->info.id : 0;
    }
    return 0;
}

void agent_mcp_list(Agent_Manager *manager, Agent_Reply *reply) {
    Agent **items = (Agent **)manager->agents.items;
    reply->count = (uint32_t)manager->agents.count;
    for (size_t i = 0; i < manager->agents.count; ++i) reply->agents[i] = items[i]->info;
}

const char *agent_mcp_send(Agent_Manager *manager, uint32_t sender, uint32_t target,
                           const char *text, uint32_t reply_to, uint32_t *message_id) {
    Agent *from = find_agent(&manager->agents, sender), *to = find_agent(&manager->agents, target);
    if (!from || !to) return UNKNOWN_AGENT;
    if (from == to) return "Send messages to another agent";
    if (!to->info.running) return "Destination agent is not running";
    if (reply_to > manager->last_message) return "Unknown reply_to message ID";
    if (manager->last_message == UINT32_MAX) return "Message ID limit reached";
    if (to->messages.count >= AGENT_MCP_QUEUE_LIMIT) return "Destination message queue is full";
    Agent_Message message = {.id = manager->last_message + 1, .sender = sender, .reply_to = reply_to};
    memcpy(message.name, from->info.name, sizeof message.name);
    snprintf(message.text, sizeof message.text, "%s", text);
    if (aids_array_append(&to->messages, &message) != AIDS_OK) return "Could not queue message";
    *message_id = manager->last_message = message.id;
    return NULL;
}

const char *agent_mcp_create(Agent_Manager *manager, uint32_t sender, const Agent_Request *r,
                             uint32_t *id) {
    if (!find_agent(&manager->agents, sender)) return UNKNOWN_AGENT;
    const char *error = validate_create(manager, r);
    if (error) return error;
    *id = ++manager->last_id;
    Agent *a = create_agent(manager, r, *id);
    if (!a) return AGENT_ALLOCATION_FAILED;
    if (!a->info.running) {
        aids_log(AIDS_ERROR, "Agents: %s", a->status);
        remove_agent(manager, a);
        return "Could not launch agent; see the Clanker terminal";
    }
    return NULL;
}

const char *agent_mcp_delete(Agent_Manager *manager, uint32_t id) {
    Agent *a = find_agent(&manager->agents, id);
    if (!a) return UNKNOWN_AGENT;
    remove_agent(manager, a);
    return NULL;
}

static Agent *handle(Agent_Manager *manager, const Agent_Request *r, Agent_Reply *reply) {
    Aids_Array *agents = &manager->agents;
    uint32_t *selected = &manager->selected, *last_id = &manager->last_id;
    const char *error = NULL;
    uint32_t id = r->id != AGENT_SELECTED_ID ? r->id : *selected;
    Agent *a = find_agent(agents, id);
    if (a) a->protocol.io = protocol_io(a);
    if (!valid_request(r)) {
        error = "Invalid request";
    } else if (r->command == AGENT_CREATE) {
        error = validate_create(manager, r);
        if (!error) {
            Agent *created = create_agent(manager, r, ++*last_id);
            if (!created) error = AGENT_ALLOCATION_FAILED;
            else {
                a = created;
                *selected = id = a->info.id;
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
    } else if (r->command == AGENT_DELETE) {
        if (r->id == AGENT_SELECTED_ID || a == NULL) error = "Unknown agent";
        else if (a->info.busy) error = "Wait for the agent to stop before deleting it.";
        else remove_agent(manager, a);
        id = *selected;
        a = find_agent(agents, id);
    } else if (a == NULL) {
        error = "Select an agent first";
    } else if (r->command == AGENT_CANCEL) {
        if (a->info.busy == AGENT_REDIRECTING) {
            a->redirect[0] = '\0';
            a->info.busy = AGENT_CANCELLING;
            status(a, AGENT_STATUS_CANCELLING);
        } else if (a->info.busy == AGENT_ACTIVE && !agent_protocol_cancel(&a->protocol)) {
            error = a->failed ? a->status : "Agent could not cancel the turn";
        } else if (a->info.busy == AGENT_ACTIVE) {
            a->info.busy = AGENT_CANCELLING;
            status(a, AGENT_STATUS_CANCELLING);
        }
    } else if (r->command == AGENT_PROMPT) {
        if (a->history_failed) error = HISTORY_ERROR;
        else if (!a->info.running) error = "Agent is not running";
        else if (r->prompt[0] == '\0') error = "Enter a prompt first";
        else if (a->info.busy == AGENT_IDLE) error = submit_prompt(a, r->prompt, false, AGENT_TRANSCRIPT_USER);
        else if (a->info.busy != AGENT_ACTIVE) error = "Wait for the agent to stop";
        else if (agent_protocol_can_steer(&a->protocol)) error = submit_prompt(a, r->prompt, true, AGENT_TRANSCRIPT_USER);
        // Claude and AGY redirect within the same session after the active turn stops.
        else if (!agent_protocol_cancel(&a->protocol)) error = a->failed ? a->status : "Agent could not redirect";
        else {
            memcpy(a->redirect, r->prompt, strlen(r->prompt) + 1);
            a->info.busy = AGENT_REDIRECTING;
            status(a, AGENT_STATUS_REDIRECTING);
        }
    } else error = "Unknown command";
    Agent **items = (Agent **)agents->items;
    // Editing any agent leaves the selected agent and its visible transcript unchanged.
    if (r->command == AGENT_EDIT) {
        id = *selected;
        a = find_agent(agents, id);
    }
    if (a != NULL) {
        reply->id = id;
        memcpy(reply->status, a->status, sizeof reply->status);
        reply->history_end = a->transcript.items.count;
        if (r->history_id == id && r->history_at <= reply->history_end) reply->history_at = r->history_at;
    }
    for (size_t i = 0; i < agents->count; ++i) {
        // Reloadable code addresses must not persist between manager calls.
        items[i]->protocol.io = (Agent_Protocol_IO){0};
        reply->agents[i] = items[i]->info;
    }
    reply->count = (uint32_t)agents->count;
    reply->selected = *selected;
    reply->ok = error == NULL;
    if (error != NULL) snprintf(reply->status, sizeof reply->status, "%s", error);
    return a;
}

Agent_Manager *agent_manager_create(void) {
    Agent_Manager *manager = calloc(1, sizeof *manager);
    if (!manager) {
        aids_log(AIDS_ERROR, "Agents: Could not allocate the registry");
        return NULL;
    }
    if (!getcwd(manager->cwd, sizeof manager->cwd)) {
        aids_log(AIDS_ERROR, "Agents: Could not get working directory: %s", strerror(errno));
        free(manager);
        return NULL;
    }
    manager->mcp = agent_mcp_http_open();
    if (!manager->mcp) {
        aids_log(AIDS_ERROR, "Agents: Could not start the loopback MCP listener: %s", strerror(errno));
        free(manager);
        return NULL;
    }
    aids_array_init(&manager->agents, sizeof(Agent *));
    return manager;
}

bool agent_manager_adopt(Agent_Manager *manager, uint32_t version) {
    if (!manager || version != AGENT_MANAGER_STATE_VERSION) return false;
    memset(manager->reserved, 0, sizeof manager->reserved);
    return true;
}

void agent_manager_tick(Agent_Manager *manager) {
    int64_t now = now_ms();
    Agent **items = (Agent **)manager->agents.items;
    for (size_t i = 0; i < manager->agents.count; ++i) poll_agent(items[i], now);
    agent_mcp_http_tick(manager->mcp, now, agent_mcp_dispatch, manager);
    items = (Agent **)manager->agents.items;
    for (size_t i = 0; i < manager->agents.count; ++i) deliver_message(items[i]);
    Child **link = &manager->retired;
    while (*link) {
        Child *child = *link;
        // Keep the leader's PID reserved until the group has had time to exit.
        // If a descendant ignored SIGTERM, kill it before reaping the leader.
        if (now < child->kill_at) {
            link = &child->next;
            continue;
        }
        kill(-child->pid, SIGKILL);
        pid_t result = waitpid(child->pid, NULL, WNOHANG);
        if (result > 0 || (result < 0 && errno == ECHILD)) {
            *link = child->next;
            free(child);
        } else {
            link = &child->next;
        }
    }
}

bool agent_manager_request(Agent_Manager *manager, const Agent_Request *request,
                           Agent_Reply *reply, Aids_String_Builder *history) {
    *reply = (Agent_Reply){0};
    aids_string_builder_clear(history);
    Agent *a = handle(manager, request, reply);
    if (!a) return true;
    size_t committed_size = reply->history_end - reply->history_at;
    if (committed_size && !append_slice(history, aids_string_slice_from_parts(
            a->transcript.items.items + reply->history_at, committed_size))) goto failed;
    Tool_Call *tools = (Tool_Call *)a->tools.items;
    for (size_t i = 0; i < a->tools.count; ++i) {
        if (!append_tool(history, &tools[i], true)) goto failed;
    }
    if (a->answer.items.count && !append_answer(history, a)) goto failed;
    reply->live_size = history->items.count - committed_size;
    return true;

failed:
    aids_string_builder_free(history);
    aids_string_builder_init(history);
    return false;
}

void agent_manager_destroy(Agent_Manager *manager) {
    if (!manager) return;
    agent_mcp_http_close(manager->mcp);
    Agent **items = (Agent **)manager->agents.items;
    for (size_t i = 0; i < manager->agents.count; ++i) {
        stop_agent(items[i]);
        free_agent(items[i]);
    }
    for (Child *child = manager->retired; child; child = child->next) {
        kill(-child->pid, SIGKILL);
    }
    while (manager->retired) {
        Child *child = manager->retired;
        manager->retired = child->next;
        while (waitpid(child->pid, NULL, 0) < 0 && errno == EINTR) {}
        free(child);
    }
    aids_array_free(&manager->agents);
    free(manager);
}
