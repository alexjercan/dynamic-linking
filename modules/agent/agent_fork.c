#define _POSIX_C_SOURCE 200809L

#include "agent_fork.h"
#include "agent_mcp.h"
#include "agent_protocol.h"
#include "platform.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FORK_READ_CHUNK 8192
#define FORK_LINE_LIMIT (8u * 1024u * 1024u)
#define FORK_ANSWER_LIMIT (16u * 1024u)
#define FORK_GRACE_MS 300
#define FORK_TRUNCATED "\n[Truncated]"
#define FORK_CLI_EXITED "CLI exited; check the terminal"
#define PI_SESSION_FILE_FORMAT "_%s.jsonl"

struct Agent_Fork {
    char *provider, *model, *thinking, *cwd, *session_id, *fork_id, *prompt;
    Agent_Protocol protocol;
    Platform_Process *process;
    Aids_String_Builder input, line, answer;
    size_t sent;
    int64_t deadline, kill_at;
    Agent_Fork_State state;
    bool stopped, truncated;
    char error[AGENT_STATUS_CAP];
};

static void fork_failed(void *context, const char *message) {
    Agent_Fork *fork = context;
    fork->state = AGENT_FORK_FAILED;
    snprintf(fork->error, sizeof fork->error, "%s", message);
}

static bool append(Aids_String_Builder *builder, const char *text, size_t size) {
    return !size || aids_string_builder_append_slice(builder, aids_string_slice_from_parts((const unsigned char *)text, size)) == AIDS_OK;
}

static bool fork_send(void *context, const char *line) {
    Agent_Fork *fork = context;
    return append(&fork->input, line, strlen(line)) && append(&fork->input, "\n", 1);
}

static void fork_text(void *context, const char *text, bool same_message) {
    Agent_Fork *fork = context;
    // Only the last message is the answer.
    if (!same_message) {
        aids_string_builder_clear(&fork->answer);
        fork->truncated = false;
    }
    if (fork->truncated) return;
    size_t size = strlen(text), left = FORK_ANSWER_LIMIT - fork->answer.items.count;
    if (size > left) {
        fork->truncated = true;
        size = left;
        while (size && ((unsigned char)text[size] & 0xC0) == 0x80) --size; // Do not split a character.
    }
    if (!append(&fork->answer, text, size) ||
        (fork->truncated && !append(&fork->answer, FORK_TRUNCATED, sizeof FORK_TRUNCATED - 1)))
        fork_failed(fork, "Could not store the answer.");
}

static void fork_ready(void *context) {
    Agent_Fork *fork = context;
    if (!agent_protocol_prompt(&fork->protocol, fork->prompt) && fork->state == AGENT_FORK_RUNNING)
        fork_failed(fork, "Could not send the question.");
}

static void fork_done(void *context, bool cancelled, bool completed) {
    Agent_Fork *fork = context;
    if (fork->state != AGENT_FORK_RUNNING) return;
    if (cancelled || !completed) fork_failed(fork, "The provider did not complete the answer.");
    else if (!fork->answer.items.count) fork_failed(fork, "The provider returned an empty answer.");
    else if (aids_string_builder_appendc(&fork->answer, '\0') != AIDS_OK) fork_failed(fork, "Could not store the answer.");
    else fork->state = AGENT_FORK_DONE;
}

static void fork_control_error(void *context, bool cancel_rejected, const char *message) {
    (void)cancel_rejected;
    Agent_Fork *fork = context;
    // Codex reports the reason after the end of a failed turn.
    if (fork->state == AGENT_FORK_FAILED) fork_failed(fork, message);
    else aids_log(AIDS_ERROR, "Agents: %s fork: %s", fork->provider, message);
}

static bool fork_session(void *context, const char *id) { (void)context; (void)id; return true; }
static void fork_steer_delivered(void *context) { (void)context; }
static void fork_steer_removed(void *context, int64_t id, bool handled) { (void)context; (void)id; (void)handled; }
static void fork_usage(void *context, uint64_t used, uint64_t capacity) { (void)context; (void)used; (void)capacity; }
static void fork_compacted(void *context, bool confirmed, const char *detail) { (void)context; (void)confirmed; (void)detail; }
static void fork_tool(void *context, const char *id, const char *name, Agent_Tool_State state, const char *preview,
                      struct json_object *input, struct json_object *output, struct json_object *extra, int64_t duration) {
    (void)context; (void)id; (void)name; (void)state; (void)preview; (void)input; (void)output; (void)extra; (void)duration;
}

/* Set for each call only: a module reload moves the functions. */
static Agent_Protocol_IO fork_io(Agent_Fork *fork) {
    return (Agent_Protocol_IO){.context = fork, .send = fork_send, .text = fork_text, .ready = fork_ready,
                               .steer_delivered = fork_steer_delivered, .steer_removed = fork_steer_removed,
                               .session = fork_session, .done = fork_done, .compacted = fork_compacted,
                               .control_error = fork_control_error, .error = fork_failed, .usage = fork_usage, .tool = fork_tool};
}

static void free_fork(Agent_Fork *fork) {
    agent_protocol_free(&fork->protocol);
    aids_string_builder_free(&fork->input);
    aids_string_builder_free(&fork->line);
    aids_string_builder_free(&fork->answer);
    char *strings[] = {fork->provider, fork->model, fork->thinking, fork->cwd, fork->session_id, fork->fork_id, fork->prompt};
    for (size_t i = 0; i < sizeof strings / sizeof *strings; ++i) free(strings[i]);
    free(fork);
}

Agent_Fork *agent_fork_start(const Agent_Fork_Request *request, const char **error) {
    static char message[AGENT_STATUS_CAP];
    *error = "Could not allocate the forked session.";
    Agent_Fork *fork = calloc(1, sizeof *fork);
    if (!fork) return NULL;
    aids_string_builder_init(&fork->input);
    aids_string_builder_init(&fork->line);
    aids_string_builder_init(&fork->answer);
    fork->provider = strdup(request->provider);
    fork->model = strdup(request->model);
    fork->thinking = strdup(request->thinking);
    fork->cwd = strdup(request->cwd);
    fork->session_id = strdup(request->session_id);
    fork->fork_id = strdup(request->fork_id);
    fork->prompt = strdup(request->prompt);
    if (!fork->provider || !fork->model || !fork->thinking || !fork->cwd || !fork->session_id || !fork->fork_id || !fork->prompt) {
        free_fork(fork);
        return NULL;
    }
    Agent_Launch launch = {0};
    char **environment = platform_environment();
    if (agent_protocol_prepare_fork(&launch, fork->provider, fork->model, fork->thinking, request->resources,
                                    fork->session_id, fork->fork_id, environment)) {
        fork->process = platform_process_start((Platform_Launch){
            .argv = launch.argv, .environment = launch.envp, .directory = fork->cwd,
            .input = PLATFORM_STDIN_PIPE, .error = PLATFORM_STDERR_INHERIT,
        });
        if (!fork->process) snprintf(message, sizeof message, "Cannot start %s: %s", fork->provider, strerror(errno));
        agent_protocol_free_launch(&launch);
    } else snprintf(message, sizeof message, "Could not prepare the forked %s session.", fork->provider);
    platform_environment_free(environment);
    if (!fork->process) {
        *error = message;
        free_fork(fork);
        return NULL;
    }
    *error = NULL;
    fork->deadline = platform_monotonic_ms() + request->timeout_ms;
    if (!agent_protocol_start_fork(&fork->protocol, fork->provider, fork->model, fork->thinking, fork->cwd,
                                   fork->session_id, fork->fork_id, fork_io(fork)) && fork->state == AGENT_FORK_RUNNING)
        fork_failed(fork, "Could not initialize the CLI protocol");
    fork->protocol.io = (Agent_Protocol_IO){0};
    return fork;
}

static void fork_read(Agent_Fork *fork) {
    char bytes[FORK_READ_CHUNK];
    ptrdiff_t count = platform_process_read(fork->process, bytes, sizeof bytes);
    if (!count) fork_failed(fork, FORK_CLI_EXITED);
    else if (count < 0 && errno != EAGAIN && errno != EINTR) fork_failed(fork, strerror(errno));
    for (size_t at = 0; count > 0 && at < (size_t)count && fork->state == AGENT_FORK_RUNNING;) {
        const char *newline = memchr(bytes + at, '\n', (size_t)count - at);
        size_t size = newline ? (size_t)(newline - (bytes + at)) : (size_t)count - at;
        if (fork->line.items.count + size >= FORK_LINE_LIMIT || !append(&fork->line, bytes + at, size)) {
            fork_failed(fork, "CLI message exceeded the input budget");
            return;
        }
        if (newline) {
            if (fork->line.items.count) agent_protocol_line(&fork->protocol, (const char *)fork->line.items.items, fork->line.items.count);
            aids_string_builder_clear(&fork->line);
        }
        at += size + (newline != NULL);
    }
    // A descendant can keep stdout open after the CLI exits.
    if (count < 0 && fork->state == AGENT_FORK_RUNNING && platform_process_exit(fork->process, NULL) == 1) fork_failed(fork, FORK_CLI_EXITED);
}

Agent_Fork_State agent_fork_tick(Agent_Fork *fork, int64_t now) {
    if (fork->stopped) return fork->state;
    fork->protocol.io = fork_io(fork);
    if (fork->state == AGENT_FORK_RUNNING && fork->sent < fork->input.items.count) {
        ptrdiff_t count = platform_process_write(fork->process, fork->input.items.items + fork->sent, fork->input.items.count - fork->sent);
        if (count > 0) fork->sent += (size_t)count;
        else if (count < 0 && errno != EAGAIN && errno != EINTR) fork_failed(fork, "CLI input closed");
    }
    if (fork->state == AGENT_FORK_RUNNING) fork_read(fork);
    if (fork->state == AGENT_FORK_RUNNING && now >= fork->deadline) fork_failed(fork, "Timed out waiting for the answer.");
    fork->protocol.io = (Agent_Protocol_IO){0};
    if (fork->state != AGENT_FORK_RUNNING) agent_fork_stop(fork);
    return fork->state;
}

const char *agent_fork_text(const Agent_Fork *fork) {
    return fork->state == AGENT_FORK_DONE ? (const char *)fork->answer.items.items : fork->error;
}

void agent_fork_stop(Agent_Fork *fork) {
    if (fork->stopped) return;
    if (fork->state == AGENT_FORK_RUNNING) fork_failed(fork, "The question was cancelled.");
    fork->stopped = true;
    platform_process_close_streams(fork->process);
    platform_process_stop(fork->process, false);
    fork->kill_at = platform_monotonic_ms() + FORK_GRACE_MS;
}

/* Delete only the file of this fork: its name must end with the ID that Clanker chose. */
static void remove_session_file(const Agent_Fork *fork) {
    const char *file = agent_protocol_fork_file(&fork->protocol);
    if (!file) return;
    char suffix[AGENT_UUID_CAP + sizeof PI_SESSION_FILE_FORMAT];
    snprintf(suffix, sizeof suffix, PI_SESSION_FILE_FORMAT, fork->fork_id);
    size_t length = strlen(file), end = strlen(suffix);
    if (!platform_path_is_absolute(file) || length < end || strcmp(file + length - end, suffix))
        aids_log(AIDS_ERROR, "Agents: Did not delete an unexpected forked session file: %s", file);
    else if (!platform_file_remove(file))
        aids_log(AIDS_ERROR, "Agents: Could not delete the forked session file %s: %s", file, strerror(errno));
}

bool agent_fork_finish(Agent_Fork *fork, bool wait) {
    if (!wait && platform_monotonic_ms() < fork->kill_at) return false;
    platform_process_stop(fork->process, true);
    if (!platform_process_reap(&fork->process, wait)) return false;
    remove_session_file(fork);
    free_fork(fork);
    return true;
}
