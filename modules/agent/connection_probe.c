#define _GNU_SOURCE

#include "agent_protocol.h"
#include "connections.h"
#include "platform.h"
#include "../../vendor/aids.h"

#include <errno.h>
#include <json-c/json.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CONNECTION_CLAUDE "claude"
#define CONNECTION_AGY "agy"
#define COPILOT_ARG_HEADLESS "--headless"
#define COPILOT_AUTH_METHOD "auth.getStatus"
#define COPILOT_AUTHENTICATED "isAuthenticated"
#define COPILOT_QUOTA_METHOD "account.getQuota"
#define COPILOT_QUOTA_SNAPSHOTS "quotaSnapshots"
#define COPILOT_PREMIUM_QUOTA "premium_interactions"
#define COPILOT_ENTITLEMENT "entitlementRequests"
#define COPILOT_REMAINING "remainingPercentage"
#define COPILOT_RESET_DATE "resetDate"
#define COPILOT_MONTH_FORMAT "%4d-%2d"
#define COPILOT_MONTH_START_FORMAT "%04d-%02d-01T00:00:00Z"
#define COPILOT_RPC_VERSION "2.0"
#define COPILOT_RPC_VERSION_KEY "jsonrpc"
#define COPILOT_RPC_LENGTH "Content-Length: "
#define COPILOT_RPC_SEPARATOR "\r\n\r\n"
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
#define AGY_USAGE "usage"
#define AGY_JSON "--json"
#define AGY_STATUS "status"
#define AGY_SUCCESS "SUCCESS"
#define AGY_COMMAND "command"
#define AGY_COMMAND_NAME "name"
#define AGY_DATA "data"
#define AGY_GROUPS "groups"
#define AGY_BUCKETS "buckets"
#define AGY_BUCKET_ID "id"
#define AGY_GEMINI_WEEKLY "gemini-weekly"
#define AGY_GEMINI_FIVE_HOUR "gemini-5h"
#define AGY_REMAINING "remaining_fraction"
#define AGY_RESET "reset_time"
#define AGY_SIGN_IN_ERROR "Error: Please sign in to view account usage. Launch the CLI without arguments to sign in."
#define PI_AUTH "auth"
#define PI_AUTH_CHECK "check"
#define PI_AUTH_MODEL "--model"
#define PI_AUTH_NO_REFRESH "--no-refresh"
#define PI_AUTH_JSON "--json"
#define PI_AUTH_STATUS "status"
#define PI_AUTH_READY "ready"
#define PI_AUTH_NOT_READY "not_ready"
#define PI_AUTH_NOT_READY_EXIT 1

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
#define USAGE_TIME_UTC_SHORT "Z"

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
enum { COPILOT_AUTH_ID = 1, COPILOT_QUOTA_ID };
enum { PROBE_OUTPUT_CAP = 64 * 1024, PROBE_INPUT_CAP = 1024, PROBE_READ_CAP = 16 * 1024,
       PROBE_LINES_PER_FRAME = 16, SECONDS_PER_MINUTE = 60,
       SECONDS_PER_HOUR = 60 * SECONDS_PER_MINUTE, SECONDS_PER_DAY = 24 * SECONDS_PER_HOUR };

typedef enum {
    CODEX_INIT, CODEX_ACCOUNT, CODEX_USAGE, CLAUDE_AUTH_PROBE, CLAUDE_USAGE_PROBE, AGY_USAGE_PROBE,
    PI_AUTH_PROBE, COPILOT_AUTH_PROBE, COPILOT_QUOTA_PROBE, STOPPED
} ProbePhase;

struct ConnectionProbe {
    Platform_Process *process;
    const char *directory;
    bool output_open;
    int64_t deadline_ms;
    ProbePhase phase;
    size_t sent, queued, head, end;
    char pending[PROBE_INPUT_CAP], data[PROBE_OUTPUT_CAP];
};

typedef struct ConnectionProbe Probe;

static bool probe_spawn(Probe *probe, char *const argv[], bool wants_input)
{
    if (!platform_executable_available(argv[0])) return false;
    probe->process = platform_process_start((Platform_Launch){
        .argv = argv, .directory = probe->directory, .input = wants_input ? PLATFORM_STDIN_PIPE : PLATFORM_STDIN_NULL,
        .error = probe->phase == AGY_USAGE_PROBE ? PLATFORM_STDERR_MERGE : PLATFORM_STDERR_NULL,
    });
    probe->output_open = probe->process != NULL;
    return probe->output_open;
}

static bool would_retry(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

static bool probe_read(Probe *probe)
{
    if (probe->head > 0) {
        probe->end -= probe->head;
        memmove(probe->data, probe->data + probe->head, probe->end);
        probe->head = 0;
    }
    if (!probe->output_open) return true;
    size_t room = sizeof(probe->data) - probe->end;
    if (!room) return true; // Consume buffered lines before reading more.
    ptrdiff_t n = platform_process_read(probe->process, probe->data + probe->end,
                                         room < PROBE_READ_CAP ? room : PROBE_READ_CAP);
    if (n > 0) probe->end += (size_t)n;
    if (n == 0) {
        probe->output_open = false;
        platform_process_close_output(probe->process);
    }
    return n >= 0 || would_retry();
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

static bool probe_queue_json(Probe *probe, json_object *message)
{
    const char *json = message ? json_object_to_json_string_ext(message, JSON_C_TO_STRING_PLAIN) : NULL;
    if (!json) return false;
    Aids_String_Slice line = aids_string_slice_from_cstr(json);
    if (line.len >= sizeof(probe->pending) - probe->queued) return false;
    memcpy(probe->pending + probe->queued, line.str, line.len);
    probe->queued += line.len;
    probe->pending[probe->queued++] = '\n';
    return true;
}

// Both CLIs write one JSON message per line. The slice is valid until the next read.
static bool probe_line(Probe *probe, Aids_String_Slice *line)
{
    const char *start = probe->data + probe->head;
    const char *newline = memchr(start, '\n', probe->end - probe->head);
    if (!newline) return false;
    *line = aids_string_slice_from_parts((const unsigned char *)start, (size_t)(newline - start));
    probe->head = (size_t)(newline + 1 - probe->data);
    return true;
}

static bool probe_number(json_object *object, const char *key, double *value)
{
    json_object *field;
    if (!json_object_object_get_ex(object, key, &field) ||
        (!json_object_is_type(field, json_type_int) && !json_object_is_type(field, json_type_double))) return false;
    *value = json_object_get_double(field);
    return isfinite(*value);
}

static bool codex_queue(Probe *probe, const char *method, int id, json_object *params)
{
    json_object *request = json_object_new_object();
    json_object_object_add(request, RPC_METHOD, json_object_new_string(method));
    if (id != RPC_NOTIFICATION) json_object_object_add(request, RPC_ID, json_object_new_int(id));
    if (params) json_object_object_add(request, RPC_PARAMS, params);
    bool ok = probe_queue_json(probe, request);
    json_object_put(request);
    return ok;
}

// Ignore notifications and server requests. Only use the outstanding response.
static bool probe_reply_matches(json_object *message, int id)
{
    json_object *response_id = probe_field(message, RPC_ID, json_type_int);
    return response_id && json_object_get_int64(response_id) == id &&
           !json_object_object_get_ex(message, RPC_METHOD, NULL);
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
    account->quotas[account->quota_count++] = (ConnectionQuota){percent, minutes * SECONDS_PER_MINUTE, resets_at, NULL};
}

static bool codex_start(Probe *probe)
{
    char *entry = getenv(CODEX_ENTRY_ENV);
    if (entry && !platform_path_is_absolute(entry)) return false;
    char *argv[] = {entry ? entry : CODEX_BIN, CODEX_COMMAND_APP_SERVER, CODEX_ARG_STDIO,
                    CODEX_ARG_CONFIG, CODEX_STARTUP_SANDBOX, NULL};
    json_object *params = json_object_new_object();
    json_object *client = json_object_new_object();
    json_object_object_add(client, RPC_NAME, json_object_new_string(RPC_CLIENT_NAME));
    json_object_object_add(client, RPC_VERSION, json_object_new_string(RPC_CLIENT_VERSION));
    json_object_object_add(params, RPC_CLIENT_INFO, client);
    return codex_queue(probe, RPC_INITIALIZE, RPC_INITIALIZE_ID, params) && probe_spawn(probe, argv, true);
}

// False means the probe is complete or the current request failed.
static bool codex_message(Probe *probe, ConnectionAccount *account, json_object *message)
{
    int id = probe->phase == CODEX_INIT ? RPC_INITIALIZE_ID :
             probe->phase == CODEX_ACCOUNT ? RPC_ACCOUNT_ID : RPC_RATE_LIMITS_ID;
    if (!probe_reply_matches(message, id)) return true;
    json_object *result = probe_field(message, RPC_RESULT, json_type_object);
    if (!result || json_object_object_get_ex(message, RPC_ERROR, NULL)) return false;
    if (probe->phase == CODEX_INIT) {
        if (!codex_queue(probe, RPC_INITIALIZED, RPC_NOTIFICATION, json_object_new_object())) return false;
        json_object *params = json_object_new_object();
        json_object_object_add(params, RPC_REFRESH_TOKEN, json_object_new_boolean(false));
        probe->phase = CODEX_ACCOUNT;
        return codex_queue(probe, RPC_ACCOUNT_READ, RPC_ACCOUNT_ID, params);
    }
    if (probe->phase == CODEX_ACCOUNT) {
        json_object *identity;
        if (!json_object_object_get_ex(result, RPC_ACCOUNT, &identity)) return false;
        if (json_object_is_type(identity, json_type_null)) {
            account->status = CONNECTION_SIGNED_OUT;
            return false;
        }
        json_object *type = probe_field(identity, RPC_ACCOUNT_TYPE, json_type_string);
        if (!type || json_object_get_string_len(type) == 0) return false;
        account->status = CONNECTION_CONNECTED;
        probe->phase = CODEX_USAGE;
        return codex_queue(probe, RPC_RATE_LIMITS_READ, RPC_RATE_LIMITS_ID, NULL);
    }
    json_object *limits = probe_field(result, RPC_RATE_LIMITS, json_type_object);
    codex_window(account, limits, RPC_PRIMARY);
    codex_window(account, limits, RPC_SECONDARY);
    return false;
}

// The CLIs report UTC with either +00:00 or Z. Round to the nearest second.
static bool usage_time(const char *text, int64_t *unix_seconds)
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
    if (strcmp(text, USAGE_TIME_UTC) != 0 && strcmp(text, USAGE_TIME_UTC_SHORT) != 0) return false;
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
        !usage_time(json_object_get_string(reset), &resets_at)) return;
    account->quotas[account->quota_count++] = (ConnectionQuota){percent, period, resets_at, NULL};
}

static bool probe_string_is(json_object *object, const char *key, const char *expected)
{
    json_object *field = probe_field(object, key, json_type_string);
    return field && strcmp(json_object_get_string(field), expected) == 0;
}

// get_usage is a control request, not a prompt. It does not use tokens.
static bool claude_usage_start(Probe *probe)
{
    // Safe mode keeps user hooks, plugins and MCP servers from starting.
    char *argv[] = {CONNECTION_CLAUDE, CLAUDE_PRINT, CLAUDE_INPUT_FORMAT, CLAUDE_STREAM_JSON,
                    CLAUDE_OUTPUT_FORMAT, CLAUDE_STREAM_JSON, CLAUDE_VERBOSE, CLAUDE_SAFE_MODE,
                    CLAUDE_NO_SESSION, NULL};
    probe->head = probe->end = 0;
    probe->phase = CLAUDE_USAGE_PROBE;
    json_object *request = json_object_new_object();
    json_object *body = json_object_new_object();
    json_object_object_add(body, CONTROL_SUBTYPE, json_object_new_string(CONTROL_GET_USAGE));
    json_object_object_add(request, CONTROL_TYPE, json_object_new_string(CONTROL_REQUEST));
    json_object_object_add(request, CONTROL_REQUEST_ID, json_object_new_string(CONTROL_USAGE_ID));
    json_object_object_add(request, CONTROL_REQUEST_BODY, body);
    bool queued = probe_queue_json(probe, request);
    json_object_put(request);
    return queued && probe_spawn(probe, argv, true);
}

static bool claude_usage_message(ConnectionAccount *account, json_object *message)
{
    json_object *response = probe_field(message, CONTROL_RESPONSE_BODY, json_type_object);
    if (!probe_string_is(message, CONTROL_TYPE, CONTROL_RESPONSE) ||
        !probe_string_is(response, CONTROL_REQUEST_ID, CONTROL_USAGE_ID)) return true;
    if (probe_string_is(response, CONTROL_SUBTYPE, CONTROL_SUCCESS)) {
        json_object *result = probe_field(response, CONTROL_RESPONSE_BODY, json_type_object);
        json_object *limits = probe_field(result, USAGE_RATE_LIMITS, json_type_object);
        claude_window(account, limits, USAGE_FIVE_HOUR, 5 * SECONDS_PER_HOUR);
        claude_window(account, limits, USAGE_SEVEN_DAY, 7 * SECONDS_PER_DAY);
    }
    return false;
}

static bool claude_auth_start(Probe *probe)
{
    char *argv[] = {CONNECTION_CLAUDE, CLAUDE_AUTH, CLAUDE_STATUS, CLAUDE_JSON, NULL};
    return probe_spawn(probe, argv, false);
}

static void probe_kill(Probe *probe)
{
    platform_process_stop(probe->process, true);
    if (probe->process) platform_process_close_streams(probe->process);
    probe->output_open = false;
}

static void agy_window(ConnectionAccount *account, json_object *groups, const char *id, int64_t period)
{
    for (size_t i = 0; i < json_object_array_length(groups); i++) {
        json_object *group = json_object_array_get_idx(groups, i);
        json_object *buckets = probe_field(group, AGY_BUCKETS, json_type_array);
        if (!buckets) continue;
        for (size_t j = 0; j < json_object_array_length(buckets); j++) {
            json_object *bucket = json_object_array_get_idx(buckets, j);
            if (!probe_string_is(bucket, AGY_BUCKET_ID, id)) continue;
            double remaining;
            if (!probe_number(bucket, AGY_REMAINING, &remaining) || remaining < 0 || remaining > 1) return;
            int64_t reset_unix = 0;
            json_object *reset = probe_field(bucket, AGY_RESET, json_type_string);
            if (reset) usage_time(json_object_get_string(reset), &reset_unix);
            account->quotas[account->quota_count++] = (ConnectionQuota){100 * (1 - remaining), period, reset_unix, NULL};
            return;
        }
    }
}

static bool agy_start(Probe *probe)
{
    char *argv[] = {CONNECTION_AGY, AGY_USAGE, AGY_JSON, NULL};
    return probe_spawn(probe, argv, false);
}

static bool pi_start(Probe *probe, const char *model)
{
    char *entry = getenv(PI_ENTRY_ENV);
    if (entry && !platform_path_is_absolute(entry)) return false;
    char *argv[] = {PI_NODE_BIN, entry ? entry : PI_BIN, PI_AUTH, PI_AUTH_CHECK, PI_AUTH_MODEL,
                    (char *)model, PI_AUTH_NO_REFRESH, PI_AUTH_JSON, NULL};
    return probe_spawn(probe, entry ? argv : argv + 1, false);
}

static bool copilot_queue(Probe *probe, int id, const char *method)
{
    char request[256];
    int length = snprintf(request, sizeof request, "{\"" COPILOT_RPC_VERSION_KEY "\":\"" COPILOT_RPC_VERSION
                          "\",\"" RPC_ID "\":%d,\"" RPC_METHOD "\":\"%s\",\"" RPC_PARAMS "\":{}}", id, method);
    if (length < 0 || (size_t)length >= sizeof request) return false;
    int bytes = snprintf(probe->pending, sizeof probe->pending,
                         COPILOT_RPC_LENGTH "%d" COPILOT_RPC_SEPARATOR "%s", length, request);
    if (bytes < 0 || (size_t)bytes >= sizeof probe->pending) return false;
    probe->queued = (size_t)bytes;
    return true;
}

static bool copilot_start(Probe *probe)
{
    char *argv[] = {COPILOT_BIN, COPILOT_ARG_HEADLESS, COPILOT_ARG_STDIO, NULL};
    return copilot_queue(probe, COPILOT_AUTH_ID, COPILOT_AUTH_METHOD) && probe_spawn(probe, argv, true);
}

static void copilot_quota(ConnectionAccount *account, json_object *result)
{
    json_object *snapshots = probe_field(result, COPILOT_QUOTA_SNAPSHOTS, json_type_object);
    json_object *quota = probe_field(snapshots, COPILOT_PREMIUM_QUOTA, json_type_object);
    double entitlement, remaining;
    if (!probe_number(quota, COPILOT_ENTITLEMENT, &entitlement) || entitlement <= 0 ||
        !probe_number(quota, COPILOT_REMAINING, &remaining) || remaining < 0 || remaining > 100) return;

    ConnectionQuota window = {.percent_used = 100 - remaining, .label = "Monthly allowance"};
    json_object *reset = probe_field(quota, COPILOT_RESET_DATE, json_type_string);
    int64_t deadline;
    int year, month;
    time_t now = time(NULL);
    const char *date = reset ? json_object_get_string(reset) : NULL;
    // Older CLIs may report the fetch time as the reset. Copilot quotas reset at midnight UTC on day one.
    if (date && usage_time(date, &deadline) && now != (time_t)-1 && deadline > now &&
        sscanf(date, COPILOT_MONTH_FORMAT, &year, &month) == 2) {
        char boundary[32];
        int64_t end, start;
        snprintf(boundary, sizeof boundary, COPILOT_MONTH_START_FORMAT, year, month);
        if (usage_time(boundary, &end) && end == deadline) {
            if (--month == 0) { year--; month = 12; }
            snprintf(boundary, sizeof boundary, COPILOT_MONTH_START_FORMAT, year, month);
            if (usage_time(boundary, &start)) {
                window.reset_unix = end;
                window.period_seconds = end - start;
            }
        }
    }
    account->quotas[account->quota_count++] = window;
}

static bool copilot_frame(Probe *probe, ConnectionAccount *account)
{
    // The SDK server uses a Content-Length frame, with no trailing newline on its JSON body.
    size_t prefix = sizeof COPILOT_RPC_LENGTH - 1, separator = sizeof COPILOT_RPC_SEPARATOR - 1;
    if (probe->end < prefix) return probe->output_open;
    if (memcmp(probe->data, COPILOT_RPC_LENGTH, prefix) != 0) return false;
    size_t at = prefix, size = 0;
    while (at < probe->end && probe->data[at] >= '0' && probe->data[at] <= '9') {
        size = size * 10 + (size_t)(probe->data[at++] - '0');
        if (size > PROBE_OUTPUT_CAP) return false;
    }
    if (probe->end - at < separator) return probe->output_open && probe->end < sizeof probe->data;
    if (at == prefix || !size || memcmp(probe->data + at, COPILOT_RPC_SEPARATOR, separator) != 0) return false;
    at += separator;
    if (size > sizeof probe->data - at) return false;
    if (probe->end - at < size) return probe->output_open;
    json_object *root = probe_json(aids_string_slice_from_parts((const unsigned char *)probe->data + at, size));
    probe->head = at + size;
    bool checking_auth = probe->phase == COPILOT_AUTH_PROBE;
    int id = checking_auth ? COPILOT_AUTH_ID : COPILOT_QUOTA_ID;
    if (!probe_reply_matches(root, id) || !probe_string_is(root, COPILOT_RPC_VERSION_KEY, COPILOT_RPC_VERSION)) {
        json_object_put(root);
        return probe->output_open || probe->head < probe->end;
    }
    json_object *result = probe_field(root, RPC_RESULT, json_type_object);
    if (checking_auth) {
        json_object *auth = probe_field(result, COPILOT_AUTHENTICATED, json_type_boolean);
        if (auth) account->status = json_object_get_boolean(auth) ? CONNECTION_CONNECTED : CONNECTION_SIGNED_OUT;
    } else {
        copilot_quota(account, result);
    }
    json_object_put(root);
    if (!checking_auth || account->status != CONNECTION_CONNECTED) return false;
    probe->phase = COPILOT_QUOTA_PROBE;
    return copilot_queue(probe, COPILOT_QUOTA_ID, COPILOT_QUOTA_METHOD);
}

static void agy_usage_document(ConnectionAccount *account, Aids_String_Slice text, int exit_status)
{
    if (exit_status != 0) {
        while (text.len && (text.str[text.len - 1] == '\n' || text.str[text.len - 1] == '\r')) text.len--;
        if (text.len == sizeof AGY_SIGN_IN_ERROR - 1 && memcmp(text.str, AGY_SIGN_IN_ERROR, text.len) == 0)
            account->status = CONNECTION_SIGNED_OUT;
        return;
    }
    json_object *result = probe_json(text);
    json_object *command = probe_field(result, AGY_COMMAND, json_type_object);
    json_object *data = probe_field(command, AGY_DATA, json_type_object);
    json_object *groups = probe_field(data, AGY_GROUPS, json_type_array);
    if (groups && probe_string_is(result, AGY_STATUS, AGY_SUCCESS) && probe_string_is(command, AGY_COMMAND_NAME, AGY_USAGE)) {
        account->status = CONNECTION_CONNECTED;
        // The AGY harness uses Gemini models, not AGY's third-party pool.
        agy_window(account, groups, AGY_GEMINI_FIVE_HOUR, 5 * SECONDS_PER_HOUR);
        agy_window(account, groups, AGY_GEMINI_WEEKLY, 7 * SECONDS_PER_DAY);
    }
    json_object_put(result);
}

static bool probe_document(Probe *probe, ConnectionAccount *account)
{
    if (probe->end == sizeof(probe->data)) return false;
    if (probe->output_open) return true;
    // Require EOF and inspect the exit before stopping any remaining descendants.
    int code;
    int exited = platform_process_exit(probe->process, &code);
    if (exited < 0) {
        int error = errno;
        if (error == ECHILD) platform_process_reap(&probe->process, false);
        return error == EINTR;
    }
    if (!exited) return true;
    probe_kill(probe);
    if (!platform_process_reap(&probe->process, false)) return true;
    if (code < 0) return false;
    Aids_String_Slice text = aids_string_slice_from_parts((const unsigned char *)probe->data, probe->end);
    if (probe->phase == AGY_USAGE_PROBE) {
        agy_usage_document(account, text, code);
        return false;
    }
    json_object *result = probe_json(text);
    if (probe->phase == PI_AUTH_PROBE) {
        if (code == 0 && probe_string_is(result, PI_AUTH_STATUS, PI_AUTH_READY)) account->status = CONNECTION_CONNECTED;
        if (code == PI_AUTH_NOT_READY_EXIT && probe_string_is(result, PI_AUTH_STATUS, PI_AUTH_NOT_READY))
            account->status = CONNECTION_SIGNED_OUT;
        json_object_put(result);
        return false;
    }
    json_object *logged_in = probe_field(result, CLAUDE_LOGGED_IN, json_type_boolean);
    if (logged_in) {
        bool connected = json_object_get_boolean(logged_in);
        if (connected && code == 0) account->status = CONNECTION_CONNECTED;
        if (!connected && code == CLAUDE_SIGNED_OUT_EXIT) account->status = CONNECTION_SIGNED_OUT;
    }
    json_object_put(result);
    return account->status == CONNECTION_CONNECTED && claude_usage_start(probe);
}

static bool probe_frame(Probe *probe, ConnectionAccount *account, int64_t now)
{
    if (now < 0 || now >= probe->deadline_ms) return false;
    if (probe->queued > 0) {
        ptrdiff_t n = platform_process_write(probe->process, probe->pending + probe->sent, probe->queued - probe->sent);
        if (n < 0 && !would_retry()) return false;
        if (n > 0) probe->sent += (size_t)n;
        if (probe->sent == probe->queued) probe->sent = probe->queued = 0;
    }
    if (!probe_read(probe)) return false;
    if (probe->phase == COPILOT_AUTH_PROBE || probe->phase == COPILOT_QUOTA_PROBE)
        return probe->queued ? probe->output_open : copilot_frame(probe, account);
    if (probe->phase == CLAUDE_AUTH_PROBE || probe->phase == AGY_USAGE_PROBE || probe->phase == PI_AUTH_PROBE)
        return probe_document(probe, account);
    if (probe->queued > 0) return probe->output_open;
    for (unsigned int i = 0; i < PROBE_LINES_PER_FRAME; i++) {
        Aids_String_Slice line;
        if (!probe_line(probe, &line)) {
            return probe->output_open && probe->end - probe->head < sizeof(probe->data);
        }
        json_object *message = probe_json(line);
        bool keep = probe->phase == CLAUDE_USAGE_PROBE ? claude_usage_message(account, message) :
                                                        codex_message(probe, account, message);
        json_object_put(message);
        if (!keep) return false;
        if (probe->queued > 0) break;
    }
    return true;
}

static void probe_start(Probe **slot, ConnectionAccount *account, ProbePhase phase, int64_t now, const char *model,
                        const char *directory)
{
    if (*slot) return;
    *account = (ConnectionAccount){0};
    if (now < 0) return;
    Probe *probe = calloc(1, sizeof(*probe));
    if (!probe) return;
    probe->deadline_ms = now + CONNECTION_TIMEOUT_MS;
    probe->phase = phase;
    probe->directory = directory;
    bool started = false;
    switch (phase) {
    case CODEX_INIT: started = codex_start(probe); break;
    case CLAUDE_AUTH_PROBE: started = claude_auth_start(probe); break;
    case AGY_USAGE_PROBE: started = agy_start(probe); break;
    case PI_AUTH_PROBE: started = pi_start(probe, model); break;
    case COPILOT_AUTH_PROBE: started = copilot_start(probe); break;
    default: break;
    }
    if (!started) {
        free(probe);
        return;
    }
    account->status = CONNECTION_CHECKING;
    *slot = probe;
}

static void probe_pump(Probe **slot, ConnectionAccount *account, int64_t now)
{
    Probe *probe = *slot;
    if (!probe) return;
    if (probe->phase != STOPPED && !probe_frame(probe, account, now)) {
        probe_kill(probe);
        probe->phase = STOPPED;
        if (account->status == CONNECTION_CHECKING) account->status = CONNECTION_UNAVAILABLE;
    }
    if (probe->phase == STOPPED && platform_process_reap(&probe->process, false)) {
        free(probe);
        *slot = NULL;
    }
}

static void pi_advance(Connections *state, int64_t now)
{
    if (state->pi_probe || !state->pi_count || state->pi.status == CONNECTION_CONNECTED) return;
    if (state->pi.status == CONNECTION_SIGNED_OUT) state->pi_signed_out = true;
    if (state->pi_next < state->pi_count) {
        probe_start(&state->pi_probe, &state->pi, PI_AUTH_PROBE, now, state->pi_models[state->pi_next++], NULL);
        if (state->pi_probe) return;
        state->pi_next = state->pi_count;
    }
    state->pi.status = state->pi_signed_out ? CONNECTION_SIGNED_OUT : CONNECTION_UNAVAILABLE;
}

void connections_check_pi(Connections *state, const Model_List *models)
{
    size_t count = models ? models->count : 0;
    if (state->pi_probe && count == state->pi_count) {
        size_t i = 0;
        while (i < count && strcmp(models->items[i].id, state->pi_models[i]) == 0) ++i;
        if (i == count) return;
    }
    if (state->pi_probe && state->pi_probe->phase != STOPPED) {
        probe_kill(state->pi_probe);
        state->pi_probe->phase = STOPPED;
    }
    state->pi_count = count;
    state->pi_next = 0;
    state->pi_signed_out = false;
    state->pi = (ConnectionAccount){.status = count ? CONNECTION_CHECKING : CONNECTION_UNAVAILABLE};
    for (size_t i = 0; i < count; ++i) strcpy(state->pi_models[i], models->items[i].id);
    pi_advance(state, platform_monotonic_ms());
}

void connections_start(Connections *state, const Model_List *pi_models)
{
    int64_t now = platform_monotonic_ms();
    probe_start(&state->codex_probe, &state->codex, CODEX_INIT, now, NULL, NULL);
    probe_start(&state->claude_probe, &state->claude, CLAUDE_AUTH_PROBE, now, NULL, NULL);
    probe_start(&state->agy_probe, &state->agy, AGY_USAGE_PROBE, now, NULL, NULL);
    probe_start(&state->copilot_probe, &state->copilot, COPILOT_AUTH_PROBE, now, NULL, NULL);
    connections_check_pi(state, pi_models);
}

void connections_pump(Connections *state)
{
    if (!state->codex_probe && !state->claude_probe && !state->agy_probe && !state->pi_probe && !state->copilot_probe) return;
    int64_t now = platform_monotonic_ms();
    probe_pump(&state->codex_probe, &state->codex, now);
    probe_pump(&state->claude_probe, &state->claude, now);
    probe_pump(&state->agy_probe, &state->agy, now);
    probe_pump(&state->copilot_probe, &state->copilot, now);
    probe_pump(&state->pi_probe, &state->pi, now);
    pi_advance(state, now);
}

bool connection_probe_running(const ConnectionProbe *probe)
{
    return probe && probe->phase != STOPPED;
}

ConnectionProbe *connection_account_start(ConnectionAccount *account, const char *provider, const char *model,
                                          const char *directory)
{
    Probe *probe = NULL;
    int64_t now = platform_monotonic_ms();
    if (strcmp(provider, AGENT_PROVIDER_CODEX) == 0) probe_start(&probe, account, CODEX_INIT, now, NULL, directory);
    else if (strcmp(provider, AGENT_PROVIDER_CLAUDE) == 0) probe_start(&probe, account, CLAUDE_AUTH_PROBE, now, NULL, directory);
    else if (strcmp(provider, AGENT_PROVIDER_AGY) == 0) probe_start(&probe, account, AGY_USAGE_PROBE, now, NULL, directory);
    else if (strcmp(provider, AGENT_PROVIDER_PI) == 0) probe_start(&probe, account, PI_AUTH_PROBE, now, model, directory);
    else if (strcmp(provider, AGENT_PROVIDER_COPILOT) == 0) probe_start(&probe, account, COPILOT_AUTH_PROBE, now, NULL, directory);
    return probe;
}

void connection_account_pump(ConnectionProbe **probe, ConnectionAccount *account)
{
    probe_pump(probe, account, platform_monotonic_ms());
}

void connection_account_stop(ConnectionProbe **probe)
{
    if (!*probe) return;
    if ((*probe)->phase != STOPPED) probe_kill(*probe);
    platform_process_reap(&(*probe)->process, true);
    free(*probe);
    *probe = NULL;
}

void connections_destroy(Connections *state)
{
    Probe *probes[] = {state->codex_probe, state->claude_probe, state->agy_probe, state->pi_probe, state->copilot_probe};
    for (size_t i = 0; i < sizeof(probes) / sizeof(*probes); i++) {
        if (probes[i] && probes[i]->phase != STOPPED) probe_kill(probes[i]);
    }
    // The groups have been killed. This waits only for reaping at unload.
    for (size_t i = 0; i < sizeof(probes) / sizeof(*probes); i++) {
        if (!probes[i]) continue;
        platform_process_reap(&probes[i]->process, true);
        free(probes[i]);
    }
    *state = (Connections){0};
}
