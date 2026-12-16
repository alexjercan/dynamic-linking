#define _POSIX_C_SOURCE 200809L

#include "connections.h"

#include <limits.h>

#define AIDS_IMPLEMENTATION
#include "../../vendor/aids.h"
#undef AIDS_IMPLEMENTATION

#include <json-c/json.h>
#include <math.h>
#include <poll.h>
#include <string.h>

#define CODEX_APP_SERVER "app-server"
#define CODEX_LISTEN "--listen"
#define CODEX_STDIO "stdio://"
#define CLAUDE_AUTH "auth"
#define CLAUDE_STATUS "status"
#define CLAUDE_JSON "--json"
#define CLAUDE_LOGGED_IN "loggedIn"
#define CLAUDE_SIGNED_OUT_EXIT 1
#define CLAUDE_PRINT "--print"
#define CLAUDE_INPUT_FORMAT "--input-format"
#define CLAUDE_OUTPUT_FORMAT "--output-format"
#define CLAUDE_STREAM_JSON "stream-json"
#define CLAUDE_VERBOSE "--verbose"
#define CLAUDE_SAFE_MODE "--safe-mode"
#define CLAUDE_NO_SESSION "--no-session-persistence"

#define CONTROL_TYPE "type"
#define CONTROL_REQUEST "control_request"
#define CONTROL_RESPONSE "control_response"
#define CONTROL_REQUEST_ID "request_id"
#define CONTROL_REQUEST_BODY "request"
#define CONTROL_RESPONSE_BODY "response"
#define CONTROL_SUBTYPE "subtype"
#define CONTROL_SUCCESS "success"
#define CONTROL_GET_USAGE "get_usage"
#define CONTROL_USAGE_ID "clanker-usage"
#define USAGE_RATE_LIMITS "rate_limits"
#define USAGE_FIVE_HOUR "five_hour"
#define USAGE_SEVEN_DAY "seven_day"
#define USAGE_UTILIZATION "utilization"
#define USAGE_RESETS_AT "resets_at"
#define USAGE_TIME_FORMAT "%4d-%2d-%2dT%2d:%2d:%2d%n"
#define USAGE_TIME_UTC "+00:00"

#define RPC_METHOD "method"
#define RPC_PARAMS "params"
#define RPC_ID "id"
#define RPC_RESULT "result"
#define RPC_ERROR "error"
#define RPC_INITIALIZE "initialize"
#define RPC_INITIALIZED "initialized"
#define RPC_CLIENT_INFO "clientInfo"
#define RPC_NAME "name"
#define RPC_VERSION "version"
#define RPC_CLIENT_NAME "clanker"
#define RPC_CLIENT_VERSION "1.0.0"
#define RPC_ACCOUNT_READ "account/read"
#define RPC_REFRESH_TOKEN "refreshToken"
#define RPC_ACCOUNT "account"
#define RPC_ACCOUNT_TYPE "type"
#define RPC_RATE_LIMITS_READ "account/rateLimits/read"
#define RPC_RATE_LIMITS "rateLimits"
#define RPC_PRIMARY "primary"
#define RPC_SECONDARY "secondary"
#define RPC_USED_PERCENT "usedPercent"
#define RPC_DURATION_MINUTES "windowDurationMins"
#define RPC_RESETS_AT "resetsAt"

enum { RPC_NOTIFICATION, RPC_INITIALIZE_ID, RPC_ACCOUNT_ID, RPC_RATE_LIMITS_ID };
enum { PROBE_OUTPUT_CAP = 64 * 1024, PROBE_REAP_INTERVAL_MS = 20, SECONDS_PER_MINUTE = 60,
       SECONDS_PER_HOUR = 60 * SECONDS_PER_MINUTE, SECONDS_PER_DAY = 24 * SECONDS_PER_HOUR };

typedef struct {
    pid_t pid;
    int fd;
    int64_t deadline_ms;
    unsigned long head, end;
    char data[PROBE_OUTPUT_CAP];
} Probe;

// The loader's endpoint never sends input. Readiness on this side means cancel.
// This also catches loader exit without a destructor (for example, SIGKILL).
static bool probe_wait(const Probe *probe, int fd, short events, int max_ms)
{
    struct pollfd fds[] = {{STDIN_FILENO, POLLIN, 0}, {fd, events, 0}};
    for (;;) {
        int64_t now = connection_now_ms();
        if (now < 0 || now >= probe->deadline_ms) return false;
        int timeout = (int)(probe->deadline_ms - now);
        if (max_ms >= 0 && max_ms < timeout) timeout = max_ms;
        int ready = poll(fds, 2, timeout);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || fds[0].revents) return false;
        return fd < 0 ? ready == 0 : fds[1].revents != 0;
    }
}

static bool probe_spawn(Probe *probe, char *const argv[], bool wants_input)
{
    int pair[2];
    if (!connection_socket_pair(SOCK_STREAM, pair)) return false;
    posix_spawn_file_actions_t actions;
    pid_t child;
    int result = posix_spawn_file_actions_init(&actions);
    if (result == 0) {
        if (wants_input) {
            result = posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
        } else {
            result = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO,
                                                       CONNECTION_DEV_NULL, O_RDONLY, 0);
        }
        if (result == 0) result = posix_spawn_file_actions_adddup2(&actions, pair[1], STDOUT_FILENO);
        if (result == 0) result = posix_spawnp(&child, argv[0], &actions, NULL, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(pair[1]);
    if (result != 0) {
        close(pair[0]);
        return false;
    }
    probe->pid = child;
    probe->fd = pair[0];
    return true;
}

static ssize_t probe_read(Probe *probe)
{
    if (probe->head > 0) {
        probe->end -= probe->head;
        memmove(probe->data, probe->data + probe->head, probe->end);
        probe->head = 0;
    }
    if (probe->end == sizeof(probe->data)) return -1;
    while (probe_wait(probe, probe->fd, POLLIN, -1)) {
        ssize_t n = recv(probe->fd, probe->data + probe->end, sizeof(probe->data) - probe->end,
                         MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (n > 0) probe->end += (unsigned long)n;
        return n;
    }
    return -1;
}

static bool probe_report(ConnectionAccount account)
{
    // There are at most two records. Never block if the loader stops reading.
    return send(STDOUT_FILENO, &account, sizeof(account), MSG_DONTWAIT | MSG_NOSIGNAL) ==
           (ssize_t)sizeof(account);
}

static json_object *probe_json(Aids_String_Slice text)
{
    struct json_tokener *parser = json_tokener_new();
    if (!parser) return NULL;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    json_object *object = json_tokener_parse_ex(parser, (const char *)text.str, (int)text.len);
    if (json_tokener_get_error(parser) != json_tokener_success ||
        json_tokener_get_parse_end(parser) != text.len ||
        !json_object_is_type(object, json_type_object)) {
        json_object_put(object);
        object = NULL;
    }
    json_tokener_free(parser);
    return object;
}

static json_object *probe_field(json_object *object, const char *key, enum json_type type)
{
    json_object *field;
    if (!json_object_object_get_ex(object, key, &field) || !json_object_is_type(field, type)) {
        return NULL;
    }
    return field;
}

static bool probe_send(Probe *probe, Aids_String_Slice text)
{
    while (text.len && probe_wait(probe, probe->fd, POLLOUT, -1)) {
        ssize_t n = send(probe->fd, text.str, text.len, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (n <= 0) return false;
        aids_string_slice_skip(&text, (unsigned long)n);
    }
    return text.len == 0;
}

static bool probe_send_json(Probe *probe, json_object *message)
{
    Aids_String_Slice line = aids_string_slice_from_cstr(
        json_object_to_json_string_ext(message, JSON_C_TO_STRING_PLAIN));
    return probe_send(probe, line) && probe_send(probe, aids_string_slice_from_cstr("\n"));
}

// Both CLIs write one JSON message per line. The slice is valid until the next read.
static bool probe_line(Probe *probe, Aids_String_Slice *line)
{
    for (;;) {
        const char *start = probe->data + probe->head;
        const char *newline = memchr(start, '\n', probe->end - probe->head);
        if (newline) {
            *line = aids_string_slice_from_parts((const unsigned char *)start,
                                                 (unsigned long)(newline - start));
            probe->head = (unsigned long)(newline + 1 - probe->data);
            return true;
        }
        if (probe_read(probe) <= 0) return false;
    }
}

static bool probe_number(json_object *object, const char *key, double *value)
{
    json_object *field;
    if (!json_object_object_get_ex(object, key, &field) ||
        (!json_object_is_type(field, json_type_int) && !json_object_is_type(field, json_type_double))) return false;
    *value = json_object_get_double(field);
    return isfinite(*value);
}

static bool codex_send(Probe *probe, const char *method, int id, json_object *params)
{
    json_object *request = json_object_new_object();
    json_object_object_add(request, RPC_METHOD, json_object_new_string(method));
    if (id != RPC_NOTIFICATION) json_object_object_add(request, RPC_ID, json_object_new_int(id));
    if (params) json_object_object_add(request, RPC_PARAMS, params);
    bool ok = probe_send_json(probe, request);
    json_object_put(request);
    return ok;
}

// Ignore notifications and server requests. Only use the result of the outstanding read or handshake.
static json_object *codex_result(Probe *probe, int id)
{
    Aids_String_Slice line;
    while (probe_line(probe, &line)) {
        json_object *message = probe_json(line);
        json_object *response_id = probe_field(message, RPC_ID, json_type_int);
        if (response_id && json_object_get_int64(response_id) == id &&
            !json_object_object_get_ex(message, RPC_METHOD, NULL)) {
            json_object *result = NULL;
            if (!json_object_object_get_ex(message, RPC_ERROR, NULL)) {
                result = json_object_get(probe_field(message, RPC_RESULT, json_type_object));
            }
            json_object_put(message);
            return result;
        }
        json_object_put(message);
    }
    return NULL;
}

static void codex_window(ConnectionAccount *account, json_object *limits, const char *key)
{
    json_object *window = probe_field(limits, key, json_type_object);
    double percent;
    if (!probe_number(window, RPC_USED_PERCENT, &percent)) return;
    json_object *period = probe_field(window, RPC_DURATION_MINUTES, json_type_int);
    json_object *reset = probe_field(window, RPC_RESETS_AT, json_type_int);
    int64_t minutes = json_object_get_int64(period);
    int64_t resets_at = json_object_get_int64(reset);
    if (percent < 0 || minutes <= 0 || resets_at <= 0 ||
        minutes > INT64_MAX / SECONDS_PER_MINUTE || json_object_get_uint64(reset) > INT64_MAX) return;
    account->quotas[account->quota_count++] = (ConnectionQuota){percent, minutes * SECONDS_PER_MINUTE, resets_at};
}

static void codex_probe(Probe *probe)
{
    char *argv[] = {CONNECTION_CODEX, CODEX_APP_SERVER, CODEX_LISTEN, CODEX_STDIO, NULL};
    if (!probe_spawn(probe, argv, true)) return;

    json_object *params = json_object_new_object();
    json_object *client = json_object_new_object();
    json_object_object_add(client, RPC_NAME, json_object_new_string(RPC_CLIENT_NAME));
    json_object_object_add(client, RPC_VERSION, json_object_new_string(RPC_CLIENT_VERSION));
    json_object_object_add(params, RPC_CLIENT_INFO, client);
    if (!codex_send(probe, RPC_INITIALIZE, RPC_INITIALIZE_ID, params)) return;
    json_object *init = codex_result(probe, RPC_INITIALIZE_ID);
    if (!init) return;
    json_object_put(init);
    if (!codex_send(probe, RPC_INITIALIZED, RPC_NOTIFICATION, json_object_new_object())) return;

    params = json_object_new_object();
    json_object_object_add(params, RPC_REFRESH_TOKEN, json_object_new_boolean(false));
    if (!codex_send(probe, RPC_ACCOUNT_READ, RPC_ACCOUNT_ID, params)) return;
    json_object *result = codex_result(probe, RPC_ACCOUNT_ID);
    json_object *identity;
    ConnectionAccount account = {0};
    if (json_object_object_get_ex(result, RPC_ACCOUNT, &identity)) {
        if (json_object_is_type(identity, json_type_null)) {
            account.status = CONNECTION_SIGNED_OUT;
        } else {
            json_object *type = probe_field(identity, RPC_ACCOUNT_TYPE, json_type_string);
            if (type && json_object_get_string_len(type) > 0) account.status = CONNECTION_CONNECTED;
        }
    }
    json_object_put(result);
    if (account.status == CONNECTION_UNAVAILABLE || !probe_report(account) ||
        account.status != CONNECTION_CONNECTED) return;

    if (!codex_send(probe, RPC_RATE_LIMITS_READ, RPC_RATE_LIMITS_ID, NULL)) return;
    result = codex_result(probe, RPC_RATE_LIMITS_ID);
    json_object *limits = probe_field(result, RPC_RATE_LIMITS, json_type_object);
    codex_window(&account, limits, RPC_PRIMARY);
    codex_window(&account, limits, RPC_SECONDARY);
    json_object_put(result);
    if (account.quota_count) probe_report(account);
}

static bool probe_exit_status(Probe *probe, int *exit_status)
{
    do {
        int status;
        pid_t finished = waitpid(probe->pid, &status, WNOHANG);
        if (finished > 0) {
            probe->pid = 0;
            if (!WIFEXITED(status)) return false;
            *exit_status = WEXITSTATUS(status);
            return true;
        }
        if (finished < 0 && errno != EINTR) return false;
    } while (probe_wait(probe, -1, 0, PROBE_REAP_INTERVAL_MS));
    return false;
}

// The CLI reports UTC times such as 2026-01-02T03:04:05.678901+00:00.
// Round to the nearest second. Reject other forms.
static bool claude_time(const char *text, int64_t *unix_seconds)
{
    static const int month_days[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int year, month, day, hour, minute, second, length = 0;
    if (sscanf(text, USAGE_TIME_FORMAT, &year, &month, &day, &hour, &minute, &second, &length) != 6 ||
        year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 ||
        minute < 0 || minute > 59 || second < 0 || second > 60) return false;
    text += length;
    bool round_up = false;
    if (*text == '.') {
        round_up = text[1] >= '5' && text[1] <= '9';
        text++;
        text += strspn(text, "0123456789");
    }
    if (strcmp(text, USAGE_TIME_UTC) != 0) return false;
    // Count leap days through the previous year, or this year after February.
    int leap_year = month > 2 ? year : year - 1;
    int64_t days = (int64_t)(year - 1970) * 365 + month_days[month - 1] + day - 1 +
                   leap_year / 4 - leap_year / 100 + leap_year / 400 - 477;
    *unix_seconds = days * SECONDS_PER_DAY + hour * SECONDS_PER_HOUR +
                    minute * SECONDS_PER_MINUTE + second + round_up;
    return true;
}

static void claude_window(ConnectionAccount *account, json_object *limits, const char *key, int64_t period)
{
    json_object *window = probe_field(limits, key, json_type_object);
    json_object *reset = probe_field(window, USAGE_RESETS_AT, json_type_string);
    double percent;
    int64_t resets_at;
    if (!reset || !probe_number(window, USAGE_UTILIZATION, &percent) || percent < 0 ||
        !claude_time(json_object_get_string(reset), &resets_at)) return;
    account->quotas[account->quota_count++] = (ConnectionQuota){percent, period, resets_at};
}

static bool claude_string_is(json_object *object, const char *key, const char *expected)
{
    json_object *field = probe_field(object, key, json_type_string);
    return field && strcmp(json_object_get_string(field), expected) == 0;
}

// get_usage is a control request, not a prompt. It does not use tokens.
static void claude_usage(Probe *probe, ConnectionAccount *account)
{
    // Safe mode keeps user hooks, plugins and MCP servers from starting.
    char *argv[] = {CONNECTION_CLAUDE, CLAUDE_PRINT, CLAUDE_INPUT_FORMAT, CLAUDE_STREAM_JSON,
                    CLAUDE_OUTPUT_FORMAT, CLAUDE_STREAM_JSON, CLAUDE_VERBOSE, CLAUDE_SAFE_MODE,
                    CLAUDE_NO_SESSION, NULL};
    close(probe->fd);
    probe->fd = -1;
    probe->head = probe->end = 0;
    if (!probe_spawn(probe, argv, true)) return;

    json_object *request = json_object_new_object();
    json_object *body = json_object_new_object();
    json_object_object_add(body, CONTROL_SUBTYPE, json_object_new_string(CONTROL_GET_USAGE));
    json_object_object_add(request, CONTROL_TYPE, json_object_new_string(CONTROL_REQUEST));
    json_object_object_add(request, CONTROL_REQUEST_ID, json_object_new_string(CONTROL_USAGE_ID));
    json_object_object_add(request, CONTROL_REQUEST_BODY, body);
    bool sent = probe_send_json(probe, request);
    json_object_put(request);

    Aids_String_Slice line;
    bool answered = false;
    while (sent && !answered && probe_line(probe, &line)) {
        json_object *message = probe_json(line);
        json_object *response = probe_field(message, CONTROL_RESPONSE_BODY, json_type_object);
        answered = claude_string_is(message, CONTROL_TYPE, CONTROL_RESPONSE) &&
                   claude_string_is(response, CONTROL_REQUEST_ID, CONTROL_USAGE_ID);
        if (answered && claude_string_is(response, CONTROL_SUBTYPE, CONTROL_SUCCESS)) {
            json_object *result = probe_field(response, CONTROL_RESPONSE_BODY, json_type_object);
            json_object *limits = probe_field(result, USAGE_RATE_LIMITS, json_type_object);
            claude_window(account, limits, USAGE_FIVE_HOUR, 5 * SECONDS_PER_HOUR);
            claude_window(account, limits, USAGE_SEVEN_DAY, 7 * SECONDS_PER_DAY);
        }
        json_object_put(message);
    }
}

static void claude_probe(Probe *probe)
{
    char *argv[] = {CONNECTION_CLAUDE, CLAUDE_AUTH, CLAUDE_STATUS, CLAUDE_JSON, NULL};
    if (!probe_spawn(probe, argv, false)) return;
    ssize_t n;
    do { n = probe_read(probe); } while (n > 0);
    int status;
    if (n < 0 || !probe_exit_status(probe, &status)) return;
    json_object *result = probe_json(aids_string_slice_from_parts((const unsigned char *)probe->data,
                                                                 probe->end));
    json_object *logged_in = probe_field(result, CLAUDE_LOGGED_IN, json_type_boolean);
    ConnectionAccount account = {0};
    if (logged_in) {
        bool connected = json_object_get_boolean(logged_in);
        if (connected && status == 0) account.status = CONNECTION_CONNECTED;
        if (!connected && status == CLAUDE_SIGNED_OUT_EXIT) account.status = CONNECTION_SIGNED_OUT;
    }
    json_object_put(result);
    if (account.status == CONNECTION_UNAVAILABLE || !probe_report(account) ||
        account.status != CONNECTION_CONNECTED) return;
    claude_usage(probe, &account);
    if (account.quota_count) probe_report(account);
}

int main(int argc, char **argv)
{
    // Only the loader may start this helper, in its own process group.
    if (argc != 2 || getpgrp() != getpid()) return 1;
    int64_t now = connection_now_ms();
    if (now < 0) return 1;
    Probe probe = {.fd = -1, .deadline_ms = now + CONNECTION_TIMEOUT_MS};
    if (strcmp(argv[1], CONNECTION_CODEX) == 0) codex_probe(&probe);
    else if (strcmp(argv[1], CONNECTION_CLAUDE) == 0) claude_probe(&probe);
    if (probe.fd >= 0) close(probe.fd);
    if (probe.pid > 0) {
        kill(probe.pid, SIGKILL);
        while (waitpid(probe.pid, NULL, 0) < 0 && errno == EINTR) {}
    }
    // The CLI may have launched subprocesses. Clean up the group even if the
    // loader is gone. It receives data via the socket, not this exit status.
    kill(-getpid(), SIGKILL);
    return 1;
}
