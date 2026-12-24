#define _POSIX_C_SOURCE 200809L

#include "agent_protocol_internal.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define MCP_TYPE_HTTP "http"
#define MCP_KEY_HEADERS "headers"
#define KEY_DESCRIPTION "description"
#define KEY_PATH "path"
#define KEY_FILE_PATH "file_path"
#define KEY_FILE_PATH_CAMEL "filePath"
#define KEY_PATTERN "pattern"
#define AGY_KEY_COMMAND "CommandLine"
#define AGY_KEY_PATH "Path"

bool protocol_eq(const char *a, const char *b)
{
    return a && b && strcmp(a, b) == 0;
}

bool protocol_present(const char *value)
{
    return value && *value;
}

/* Use the first present error text from the backend, then the named description. */
const char *protocol_error_text(const char *first, const char *second, const char *description)
{
    return protocol_present(first) ? first : protocol_present(second) ? second : description;
}

static const struct {
    const char *provider;
    const char *levels[AGENT_THINKING_LEVEL_LIMIT];
} backends[] = {
    [PROTOCOL_CLAUDE] = {AGENT_PROVIDER_CLAUDE, {AGENT_CLAUDE_THINKING_LEVELS}},
    [PROTOCOL_PI] = {AGENT_PROVIDER_PI, {AGENT_PI_THINKING_LEVELS}},
    [PROTOCOL_AGY] = {AGENT_PROVIDER_AGY, {AGENT_AGY_THINKING_LEVELS}},
    [PROTOCOL_COPILOT] = {AGENT_PROVIDER_COPILOT, {AGENT_COPILOT_THINKING_LEVELS}},
    [PROTOCOL_CODEX] = {AGENT_PROVIDER_CODEX, {AGENT_CODEX_THINKING_LEVELS}},
};

Agent_Protocol_Backend protocol_backend_id(const char *provider)
{
    for (Agent_Protocol_Backend id = PROTOCOL_CLAUDE; id < sizeof backends / sizeof *backends; ++id) {
        if (protocol_eq(provider, backends[id].provider)) return id;
    }
    return PROTOCOL_BACKEND_NONE;
}

bool protocol_valid_config(Agent_Protocol_Backend backend, const char *model, const char *thinking)
{
    if (backend == PROTOCOL_BACKEND_NONE || !protocol_present(model) || model[0] == '-' || !protocol_present(thinking)) return false;
    for (const unsigned char *c = (const unsigned char *)model; *c; ++c) {
        if (*c <= ' ' || *c == 127) return false;
    }
    if (backend == PROTOCOL_PI) {
        const char *separator = strchr(model, AGENT_PI_MODEL_SEPARATOR);
        if (!separator || separator == model || !separator[1] || separator[1] == '-') return false;
    }
    for (size_t i = 0; i < AGENT_THINKING_LEVEL_LIMIT; ++i) {
        if (protocol_eq(thinking, backends[backend].levels[i])) return true;
    }
    return false;
}

bool agent_protocol_valid_config(const char *provider, const char *model, const char *thinking)
{
    return protocol_valid_config(protocol_backend_id(provider), model, thinking);
}

bool agent_protocol_needs_client_id(const char *provider)
{
    Agent_Protocol_Backend backend = protocol_backend_id(provider);
    return backend == PROTOCOL_CLAUDE || backend == PROTOCOL_PI;
}

bool agent_protocol_valid_session(const char *provider, const char *id)
{
    Agent_Protocol_Backend backend = protocol_backend_id(provider);
    if (backend == PROTOCOL_BACKEND_NONE || !protocol_present(id)) return false;
    size_t length = strnlen(id, AGENT_SESSION_CAP);
    if (backend == PROTOCOL_AGY) {
        if (length == AGENT_SESSION_CAP) return false;
        for (size_t i = 0; i < length; ++i) {
            if ((unsigned char)id[i] <= ' ' || id[i] == 127) return false;
        }
        return true;
    }
    if (length != AGENT_UUID_CAP - 1) return false;
    for (size_t i = 0; i < length; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != '-') return false;
        } else if (!strchr("0123456789abcdef", id[i])) return false;
    }
    return true;
}

bool protocol_valid_mcp(Agent_Mcp mcp)
{
    return protocol_present(mcp.url) && protocol_present(mcp.authorization);
}

/* Transfer ownership on success; release the value on failure. */
bool protocol_mcp_add(Json *obj, const char *key, Json *value)
{
    if (value && obj && json_object_object_add(obj, key, value) == 0) return true;
    json_object_put(value);
    return false;
}

bool protocol_mcp_append(Json *array, Json *value)
{
    if (value && array && json_object_array_add(array, value) == 0) return true;
    json_object_put(value);
    return false;
}

Json *protocol_mcp_headers(Agent_Mcp mcp, bool acp)
{
    if (!acp) {
        Json *headers = json_object_new_object();
        if (protocol_mcp_add(headers, AGENT_MCP_AUTH_HEADER, json_object_new_string(mcp.authorization))) return headers;
        json_object_put(headers);
        return NULL;
    }
    Json *header = json_object_new_object();
    if (!protocol_mcp_add(header, KEY_NAME, json_object_new_string(AGENT_MCP_AUTH_HEADER)) ||
        !protocol_mcp_add(header, ACP_KEY_VALUE, json_object_new_string(mcp.authorization))) {
        json_object_put(header);
        return NULL;
    }
    Json *headers = json_object_new_array();
    if (protocol_mcp_append(headers, header)) return headers;
    json_object_put(headers);
    return NULL;
}

Json *protocol_mcp_server(Agent_Mcp mcp, bool acp)
{
    Json *server = json_object_new_object();
    if (protocol_mcp_add(server, KEY_TYPE, json_object_new_string(MCP_TYPE_HTTP)) &&
        protocol_mcp_add(server, KEY_URL, json_object_new_string(mcp.url)) &&
        (!acp || protocol_mcp_add(server, KEY_NAME, json_object_new_string(AGENT_MCP_NAME))) &&
        protocol_mcp_add(server, MCP_KEY_HEADERS, protocol_mcp_headers(mcp, acp))) return server;
    json_object_put(server);
    return NULL;
}

Json *protocol_get(Json *obj, const char *key)
{
    Json *value = NULL;
    json_object_object_get_ex(obj, key, &value);
    return value;
}

const char *protocol_str(Json *obj)
{
    return json_object_is_type(obj, json_type_string) ? json_object_get_string(obj) : NULL;
}

const char *protocol_field(Json *obj, const char *key)
{
    return protocol_str(protocol_get(obj, key));
}

Json *protocol_first_field(Json *obj, const char *first, const char *second)
{
    Json *value = protocol_get(obj, first);
    return value ? value : protocol_get(obj, second);
}

const char *protocol_tool_preview(Json *input)
{
    static const char *const keys[] = {
        KEY_COMMAND, KEY_FILE_PATH, KEY_FILE_PATH_CAMEL, KEY_PATH, KEY_QUERY, KEY_PATTERN, KEY_URL, KEY_DESCRIPTION,
        AGY_KEY_COMMAND, AGY_KEY_PATH,
    };
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        const char *value = protocol_field(input, keys[i]);
        if (!value) continue;
        value += strspn(value, " \t\r\n");
        if (*value) return value;
    }
    return NULL;
}

void protocol_tool(Agent_Protocol *p, const char *id, const char *name, Agent_Tool_State state,
                 Json *input, Json *output, Json *extra, Json *duration)
{
    int64_t duration_ms = json_object_is_type(duration, json_type_int) ? json_object_get_int64(duration) : -1;
    if (protocol_present(id)) p->io.tool(p->io.context, id, name, state, protocol_tool_preview(input), input, output, extra, duration_ms);
}

bool protocol_read_count(Json *obj, const char *key, uint64_t *value)
{
    Json *number = protocol_get(obj, key);
    if (!json_object_is_type(number, json_type_int) || json_object_get_int64(number) < 0) return false;
    *value = json_object_get_uint64(number);
    return true;
}

void protocol_context_usage(Agent_Protocol *p, Json *obj, const char *used_key, const char *capacity_key)
{
    uint64_t used, capacity;
    if (protocol_read_count(obj, capacity_key, &capacity) && capacity) {
        if (!protocol_read_count(obj, used_key, &used)) used = AGENT_CONTEXT_UNKNOWN;
        p->io.usage(p->io.context, used, capacity);
    } else p->io.usage(p->io.context, 0, 0);
}

void protocol_put_string(Json *obj, const char *key, const char *value)
{
    json_object_object_add(obj, key, json_object_new_string(value));
}

const char *protocol_safe_error(const Agent_Protocol *p, const char *message)
{
    const char *authorization = p->mcp.authorization;
    if (!protocol_present(authorization)) return message;
    const char *token = authorization;
    if (strncmp(token, AGENT_MCP_BEARER, sizeof AGENT_MCP_BEARER - 1) == 0)
        token += sizeof AGENT_MCP_BEARER - 1;
    if (strstr(message, authorization) || (protocol_present(token) && strstr(message, token)))
        return "Backend error contains a private MCP credential";
    return message;
}

bool protocol_fail(Agent_Protocol *p, const char *message)
{
    p->phase = PROTOCOL_FAILED;
    p->io.error(p->io.context, protocol_safe_error(p, message));
    return false;
}

/* Takes ownership of the frame. */
bool protocol_send_frame(Agent_Protocol *p, Json *frame)
{
    const char *line = frame ? json_object_to_json_string_ext(frame, JSON_C_TO_STRING_PLAIN) : NULL;
    bool sent = line && p->io.send(p->io.context, line);
    json_object_put(frame);
    return sent || protocol_fail(p, "Could not send backend request");
}

void protocol_ready(Agent_Protocol *p)
{
    p->phase = PROTOCOL_IDLE;
    p->io.ready(p->io.context);
}

void protocol_done(Agent_Protocol *p, bool cancelled, bool completed)
{
    p->phase = PROTOCOL_IDLE;
    p->cancel_requested = false;
    p->io.done(p->io.context, cancelled, completed);
}

void protocol_compact_done(Agent_Protocol *p, bool confirmed, const char *detail)
{
    p->phase = PROTOCOL_IDLE;
    p->io.compacted(p->io.context, confirmed, detail ? protocol_safe_error(p, detail) : NULL);
}

void protocol_control_error(Agent_Protocol *p, bool cancel_rejected, const char *message)
{
    if (cancel_rejected) p->cancel_requested = false;
    p->io.control_error(p->io.context, cancel_rejected, protocol_safe_error(p, message));
}

void protocol_text(Agent_Protocol *p, const char *value, bool append)
{
    if (protocol_present(value)) {
        p->turn_has_text = true;
        p->io.text(p->io.context, value, append);
    }
}

void protocol_delta(Agent_Protocol *p, const char *value)
{
    if (!protocol_present(value)) return;
    protocol_text(p, value, p->streaming_text);
    p->streaming_text = true;
}

void protocol_format_request_id(const Agent_Protocol *p, char id[REQUEST_ID_TEXT_CAP])
{
    snprintf(id, REQUEST_ID_TEXT_CAP, "%" PRId64, p->request_id);
}

const char *protocol_session_field(Json *obj, const char *key)
{
    Json *value = protocol_get(obj, key);
    const char *id = protocol_str(value);
    return id && strlen(id) == (size_t)json_object_get_string_len(value) ? id : NULL;
}

bool agent_protocol_start(Agent_Protocol *p, const char *provider,
                          const char *model, const char *thinking,
                          const char *cwd, const char *resume_id, Agent_Mcp mcp, Agent_Protocol_IO io)
{
    if (p->backend != PROTOCOL_BACKEND_NONE || !io.send || !io.text || !io.ready || !io.done || !io.error || !io.usage ||
        !io.tool || !io.control_error || !io.session || !io.compacted || !io.steer_delivered ||
        !io.steer_removed) return false;
    Agent_Protocol_Backend backend = protocol_backend_id(provider);
    if (!protocol_valid_config(backend, model, thinking) || (!p->fork && !protocol_valid_mcp(mcp)) ||
        ((backend == PROTOCOL_AGY || backend == PROTOCOL_COPILOT || backend == PROTOCOL_CODEX) && !protocol_present(cwd)) ||
        (resume_id && !agent_protocol_valid_session(provider, resume_id))) return false;
    p->backend = backend;
    p->io = io;
    p->mcp = mcp;
    p->resume_id = resume_id;
    p->model = model;
    p->thinking = thinking;
    p->cwd = cwd;
    switch (backend) {
    case PROTOCOL_CLAUDE:
        p->state.claude = (Agent_Claude_State){0};
        return protocol_claude_start(p);
    case PROTOCOL_PI:
        p->state.pi = (Agent_Pi_State){0};
        return protocol_pi_start(p);
    case PROTOCOL_CODEX:
        p->state.codex = (Agent_Codex_State){0};
        return protocol_codex_initialize(p);
    case PROTOCOL_AGY:
    case PROTOCOL_COPILOT:
        p->state.acp = (Agent_Acp_State){0};
        return protocol_acp_start(p);
    case PROTOCOL_BACKEND_NONE: return false;
    }
    return false;
}

bool agent_protocol_can_fork(const char *provider)
{
    return protocol_backend_id(provider) != PROTOCOL_COPILOT;
}

bool agent_protocol_start_fork(Agent_Protocol *p, const char *provider, const char *model, const char *thinking,
                               const char *cwd, const char *source_id, const char *fork_id, Agent_Protocol_IO io)
{
    p->fork = true;
    // The Pi launch copies the session, so the protocol verifies the copy.
    const char *id = protocol_backend_id(provider) == PROTOCOL_PI ? fork_id : source_id;
    return agent_protocol_start(p, provider, model, thinking, cwd, agent_protocol_can_fork(provider) ? id : NULL,
                                (Agent_Mcp){0}, io);
}

const char *agent_protocol_fork_file(const Agent_Protocol *p)
{
    return protocol_str(p->session_file);
}

static bool send_prompt(Agent_Protocol *p, const char *prompt, Agent_Protocol_Phase phase)
{
    p->streaming_text = false;
    p->turn_has_text = false;
    switch (p->backend) {
    case PROTOCOL_CLAUDE: return protocol_claude_prompt(p, prompt, phase);
    case PROTOCOL_PI: return protocol_pi_prompt(p, prompt, phase);
    case PROTOCOL_CODEX: return protocol_codex_prompt(p, prompt);
    case PROTOCOL_AGY:
    case PROTOCOL_COPILOT: return protocol_acp_prompt(p, prompt, phase);
    case PROTOCOL_BACKEND_NONE: return false;
    }
    return false;
}

bool agent_protocol_prompt(Agent_Protocol *p, const char *prompt)
{
    return p->phase == PROTOCOL_IDLE && prompt && send_prompt(p, prompt, PROTOCOL_TURN);
}

bool agent_protocol_can_compact(const Agent_Protocol *p)
{
    return p->backend == PROTOCOL_PI || p->backend == PROTOCOL_CLAUDE || p->backend == PROTOCOL_CODEX ||
           ((p->backend == PROTOCOL_AGY || p->backend == PROTOCOL_COPILOT) && p->state.acp.compact_available);
}

const char *agent_protocol_compact(Agent_Protocol *p, const char *instructions, uint64_t used, uint64_t capacity)
{
    if (p->phase != PROTOCOL_IDLE) return "The provider is not ready to compact.";
    if (!agent_protocol_can_compact(p)) return p->backend == PROTOCOL_AGY ? "AGY did not advertise live compaction." :
                                                            "Copilot did not advertise live compaction.";
    if (p->backend == PROTOCOL_AGY && protocol_present(instructions)) return "AGY /compact does not accept instructions.";
    if (p->backend == PROTOCOL_COPILOT && protocol_present(instructions)) return "Copilot /compact does not accept instructions.";
    if (p->backend == PROTOCOL_CODEX && protocol_present(instructions)) return "Codex /compact does not accept instructions.";
    p->compact_confirmed = false;
    p->compact_used = used;
    p->compact_capacity = capacity;
    bool sent;
    if (p->backend == PROTOCOL_CODEX) {
        sent = protocol_codex_compact(p);
    } else if (p->backend == PROTOCOL_PI) {
        return protocol_pi_compact(p, instructions);
    } else if (p->backend == PROTOCOL_CLAUDE && protocol_present(instructions)) {
        Aids_String_Builder command;
        aids_string_builder_init(&command);
        bool built = aids_string_builder_append(&command, AGENT_COMPACT_COMMAND " %s", instructions) == AIDS_OK &&
                     aids_string_builder_appendc(&command, '\0') == AIDS_OK;
        if (!built) {
            aids_string_builder_free(&command);
            return "Could not allocate the compaction request.";
        }
        sent = send_prompt(p, (const char *)command.items.items, PROTOCOL_COMPACT);
        aids_string_builder_free(&command);
    } else {
        sent = send_prompt(p, AGENT_COMPACT_COMMAND, PROTOCOL_COMPACT);
    }
    return sent ? NULL : "Could not send /compact to the provider.";
}

bool agent_protocol_can_steer(const Agent_Protocol *p)
{
    return p->backend == PROTOCOL_PI && p->phase == PROTOCOL_TURN && !p->cancel_requested;
}

bool agent_protocol_cancel(Agent_Protocol *p)
{
    if (p->phase != PROTOCOL_TURN || p->cancel_requested) return false;
    p->cancel_requested = true;
    if (p->backend == PROTOCOL_CODEX) return protocol_codex_interrupt(p);
    if (p->backend == PROTOCOL_PI) return protocol_pi_cancel(p);
    if (p->backend == PROTOCOL_AGY || p->backend == PROTOCOL_COPILOT) return protocol_acp_cancel(p);
    return protocol_claude_cancel(p);
}

void agent_protocol_line(Agent_Protocol *p, const char *line, size_t length)
{
    if (p->backend == PROTOCOL_BACKEND_NONE || p->phase == PROTOCOL_FAILED) return;
    struct json_tokener *parser = json_tokener_new();
    Json *frame = NULL;
    if (parser && line && length < (size_t)INT_MAX) {
        json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
        frame = json_tokener_parse_ex(parser, line, (int)length);
        if (json_tokener_get_error(parser) != json_tokener_success ||
            json_tokener_get_parse_end(parser) != length) {
            json_object_put(frame);
            frame = NULL;
        }
    }
    if (parser) json_tokener_free(parser);
    if (!json_object_is_type(frame, json_type_object)) protocol_fail(p, "Backend returned invalid JSON object");
    else if (p->backend == PROTOCOL_CLAUDE) protocol_claude_line(p, frame);
    else if (p->backend == PROTOCOL_PI) protocol_pi_line(p, frame);
    else if (p->backend == PROTOCOL_CODEX) protocol_codex_line(p, frame);
    else protocol_acp_line(p, frame);
    json_object_put(frame);
}

void agent_protocol_free(Agent_Protocol *p)
{
    json_object_put(p->session_id);
    json_object_put(p->session_file);
    switch (p->backend) {
    case PROTOCOL_CLAUDE: protocol_claude_clear_usage(p); break;
    case PROTOCOL_PI: json_object_put(p->state.pi.error); break;
    case PROTOCOL_CODEX: protocol_codex_clear_turn(p); break;
    case PROTOCOL_AGY:
    case PROTOCOL_COPILOT:
    case PROTOCOL_BACKEND_NONE: break;
    }
    *p = (Agent_Protocol){0};
}
