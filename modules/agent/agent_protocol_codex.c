#define _POSIX_C_SOURCE 200809L

#include "agent_protocol_internal.h"

#define CODEX_THREAD_START "thread/start"
#define CODEX_THREAD_RESUME "thread/resume"
#define CODEX_THREAD_FORK "thread/fork"
#define CODEX_EPHEMERAL "ephemeral"
#define CODEX_SANDBOX_READ_ONLY "read-only"
#define CODEX_TOOL_TIMEOUT "tool_timeout_sec"
#define CODEX_TURN_START "turn/start"
#define CODEX_TURN_INTERRUPT "turn/interrupt"
#define CODEX_COMPACT "thread/compact/start"
#define CODEX_THREAD_ID "threadId"
#define CODEX_TURN_ID "turnId"
#define CODEX_TURN_STARTED "turn/started"
#define CODEX_TURN_COMPLETED "turn/completed"
#define CODEX_ITEM_STARTED "item/started"
#define CODEX_ITEM_COMPLETED "item/completed"
#define CODEX_MESSAGE_DELTA "item/agentMessage/delta"
#define CODEX_USAGE_UPDATED "thread/tokenUsage/updated"
#define CODEX_CLIENT_INFO "clientInfo"
#define CODEX_MODEL_PROVIDER "modelProvider"
#define CODEX_REASONING_EFFORT "model_reasoning_effort"
#define CODEX_CONTEXT_WINDOW "modelContextWindow"
#define CODEX_COMPACTION_ITEM "contextCompaction"
#define CODEX_CLIENT_VERSION_KEY "version"
#define CODEX_CLIENT_VERSION "1.0.0"
#define CODEX_INITIALIZED "initialized"
#define CODEX_TOOL_APPROVAL_KEY "default_tools_approval_mode"
#define CODEX_TOOL_APPROVE "approve"
#define CODEX_APPROVAL_POLICY "approvalPolicy"
#define CODEX_APPROVAL_NEVER "never"
#define CODEX_SANDBOX "sandbox"
#define CODEX_HTTP_HEADERS "http_headers"
#define CODEX_CONFIG "config"
#define CODEX_EXCLUDE_TURNS "excludeTurns"
#define CODEX_INPUT "input"
#define CODEX_COMMAND_ITEM "commandExecution"
#define CODEX_COMMAND_OUTPUT "aggregatedOutput"
#define CODEX_FILE_ITEM "fileChange"
#define CODEX_CHANGES "changes"
#define CODEX_MCP_ITEM "mcpToolCall"
#define CODEX_SERVER "server"
#define CODEX_TOOL "tool"
#define CODEX_ARGUMENTS "arguments"
#define CODEX_SEARCH_ITEM "webSearch"
#define CODEX_RESULTS "results"
#define CODEX_SHELL_TOOL_NAME "bash"
#define CODEX_PATCH_TOOL_NAME "apply_patch"
#define CODEX_SEARCH_TOOL_NAME "web_search"
#define CODEX_COMMAND_ACTIONS "commandActions"
#define CODEX_FAILED "failed"
#define CODEX_DECLINED "declined"
#define CODEX_IS_ERROR "isError"
#define CODEX_DURATION "durationMs"
#define CODEX_TURN "turn"
#define CODEX_COMPLETED "completed"
#define CODEX_INTERRUPTED "interrupted"
#define CODEX_TOKEN_USAGE "tokenUsage"
#define CODEX_LAST_USAGE "last"
#define CODEX_TOTAL_TOKENS "totalTokens"
#define CODEX_ITEM_ID "itemId"
#define CODEX_DELTA "delta"
#define CODEX_ITEM "item"
#define CODEX_MESSAGE_ITEM "agentMessage"
#define CODEX_THREAD "thread"
#define CODEX_UNSUPPORTED_REQUEST (-32601)
#define CODEX_MCP_SETTING "mcp_servers." AGENT_MCP_NAME

static bool codex_send(Agent_Protocol *p, const char *method, Json *params, bool request)
{
    // Codex uses JSON-RPC framing without a jsonrpc field.
    Json *frame = json_object_new_object();
    protocol_put_string(frame, JSONRPC_KEY_METHOD, method);
    if (request) json_object_object_add(frame, KEY_ID, json_object_new_int64(++p->request_id));
    if (params) json_object_object_add(frame, JSONRPC_KEY_PARAMS, params);
    return protocol_send_frame(p, frame);
}

bool protocol_codex_initialize(Agent_Protocol *p)
{
    Json *params = json_object_new_object(), *client = json_object_new_object();
    protocol_put_string(client, KEY_NAME, AGENT_MCP_NAME);
    protocol_put_string(client, CODEX_CLIENT_VERSION_KEY, CODEX_CLIENT_VERSION);
    json_object_object_add(params, CODEX_CLIENT_INFO, client);
    p->phase = PROTOCOL_INITIALIZE;
    return codex_send(p, METHOD_INITIALIZE, params, true);
}

static void codex_open(Agent_Protocol *p)
{
    Json *params = json_object_new_object(), *config = json_object_new_object(), *server = json_object_new_object();
    bool configured = protocol_mcp_add(params, KEY_CWD, json_object_new_string(p->cwd)) &&
        protocol_mcp_add(params, KEY_MODEL, json_object_new_string(p->model)) &&
        protocol_mcp_add(params, CODEX_MODEL_PROVIDER, json_object_new_string(AGENT_MODEL_PROVIDER_CODEX)) &&
        protocol_mcp_add(params, CODEX_APPROVAL_POLICY, json_object_new_string(CODEX_APPROVAL_NEVER)) &&
        protocol_mcp_add(params, CODEX_SANDBOX, json_object_new_string(p->fork ? CODEX_SANDBOX_READ_ONLY : CODEX_SANDBOX_FULL_ACCESS)) &&
        protocol_mcp_add(config, CODEX_REASONING_EFFORT, json_object_new_string(p->thinking)) &&
        (p->fork ? protocol_mcp_add(params, CODEX_EPHEMERAL, json_object_new_boolean(true)) :
        protocol_mcp_add(server, KEY_URL, json_object_new_string(p->mcp.url)) &&
        protocol_mcp_add(server, CODEX_TOOL_APPROVAL_KEY, json_object_new_string(CODEX_TOOL_APPROVE)) &&
        protocol_mcp_add(server, CODEX_HTTP_HEADERS, protocol_mcp_headers(p->mcp, false)) &&
        protocol_mcp_add(server, CODEX_TOOL_TIMEOUT, json_object_new_int(AGENT_MCP_CLIENT_TIMEOUT_SECONDS)) &&
        protocol_mcp_add(config, CODEX_MCP_SETTING, json_object_get(server))) &&
        protocol_mcp_add(params, CODEX_CONFIG, json_object_get(config)) &&
        (!p->resume_id || (protocol_mcp_add(params, CODEX_THREAD_ID, json_object_new_string(p->resume_id)) &&
                           protocol_mcp_add(params, CODEX_EXCLUDE_TURNS, json_object_new_boolean(true))));
    json_object_put(server);
    json_object_put(config);
    if (!configured) {
        json_object_put(params);
        protocol_fail(p, "Could not build the Codex session and MCP configuration");
        return;
    }
    if (!codex_send(p, CODEX_INITIALIZED, NULL, false)) {
        json_object_put(params);
        return;
    }
    p->phase = PROTOCOL_OPEN_SESSION;
    codex_send(p, p->fork ? CODEX_THREAD_FORK : p->resume_id ? CODEX_THREAD_RESUME : CODEX_THREAD_START, params, true);
}

static Json *codex_thread_params(Agent_Protocol *p)
{
    Json *params = json_object_new_object();
    json_object_object_add(params, CODEX_THREAD_ID, json_object_get(p->session_id));
    return params;
}

void protocol_codex_clear_turn(Agent_Protocol *p)
{
    json_object_put(p->state.codex.turn_id);
    json_object_put(p->state.codex.text_id);
    p->state.codex.turn_id = p->state.codex.text_id = NULL;
    p->state.codex.interrupt_id = 0;
}

bool protocol_codex_prompt(Agent_Protocol *p, const char *prompt)
{
    Json *params = codex_thread_params(p), *input = json_object_new_array(), *message = json_object_new_object();
    protocol_put_string(message, KEY_TYPE, TYPE_TEXT);
    protocol_put_string(message, KEY_TEXT, prompt);
    json_object_array_add(input, message);
    json_object_object_add(params, CODEX_INPUT, input);
    p->phase = PROTOCOL_TURN;
    return codex_send(p, CODEX_TURN_START, params, true);
}

bool protocol_codex_interrupt(Agent_Protocol *p)
{
    if (!p->state.codex.turn_id) return true; // Send once turn/started supplies the ID.
    Json *params = codex_thread_params(p);
    json_object_object_add(params, CODEX_TURN_ID, json_object_get(p->state.codex.turn_id));
    p->state.codex.interrupt_id = p->request_id + 1;
    return codex_send(p, CODEX_TURN_INTERRUPT, params, true);
}

static void codex_tool(Agent_Protocol *p, Json *item, const char *kind, bool complete)
{
    const char *name = NULL, *preview = NULL;
    Json *input = NULL, *output = NULL, *extra = NULL;
    Aids_String_Builder mcp_name;
    aids_string_builder_init(&mcp_name);
    if (protocol_eq(kind, CODEX_COMMAND_ITEM)) {
        name = CODEX_SHELL_TOOL_NAME;
        // The command has the path of the shell before it. One action has only the text that the agent wrote.
        Json *actions = protocol_get(item, CODEX_COMMAND_ACTIONS);
        if (json_object_is_type(actions, json_type_array) && json_object_array_length(actions) == 1)
            preview = protocol_field(json_object_array_get_idx(actions, 0), KEY_COMMAND);
        if (!protocol_present(preview)) preview = protocol_field(item, KEY_COMMAND);
        output = protocol_get(item, CODEX_COMMAND_OUTPUT);
        extra = item;
    } else if (protocol_eq(kind, CODEX_FILE_ITEM)) {
        name = CODEX_PATCH_TOOL_NAME;
        output = protocol_get(item, CODEX_CHANGES);
    } else if (protocol_eq(kind, CODEX_MCP_ITEM)) {
        const char *server = protocol_field(item, CODEX_SERVER), *name_only = protocol_field(item, CODEX_TOOL);
        if (protocol_present(server) && protocol_present(name_only) &&
            aids_string_builder_append(&mcp_name, MCP_TOOL_NAME_FORMAT, server, name_only) == AIDS_OK &&
            aids_string_builder_appendc(&mcp_name, '\0') == AIDS_OK)
            name = (const char *)mcp_name.items.items;
        input = protocol_get(item, CODEX_ARGUMENTS);
        output = protocol_get(item, JSONRPC_KEY_RESULT);
        if (!output) output = protocol_get(item, KEY_ERROR);
    } else if (protocol_eq(kind, CODEX_SEARCH_ITEM)) {
        name = CODEX_SEARCH_TOOL_NAME;
        preview = protocol_field(item, KEY_QUERY);
        output = protocol_get(item, CODEX_RESULTS);
    }
    const char *id = protocol_field(item, KEY_ID), *status = protocol_field(item, KEY_STATUS);
    bool failed = protocol_eq(status, CODEX_FAILED) || protocol_eq(status, CODEX_DECLINED) ||
                  json_object_get_boolean(protocol_get(output, CODEX_IS_ERROR));
    Agent_Tool_State state = !complete ? AGENT_TOOL_RUNNING : failed ? AGENT_TOOL_FAILED : AGENT_TOOL_COMPLETE;
    int64_t duration = -1;
    Json *duration_ms = protocol_get(item, CODEX_DURATION);
    if (json_object_is_type(duration_ms, json_type_int)) duration = json_object_get_int64(duration_ms);
    if (name && protocol_present(id)) p->io.tool(p->io.context, id, name, state, preview ? preview : protocol_tool_preview(input),
                                        input, output, extra, duration);
    aids_string_builder_free(&mcp_name);
}

static void codex_notification(Agent_Protocol *p, const char *method, Json *params)
{
    if ((p->phase != PROTOCOL_TURN && p->phase != PROTOCOL_COMPACT) || !protocol_eq(protocol_field(params, CODEX_THREAD_ID), protocol_str(p->session_id))) return;
    Json *turn = protocol_get(params, CODEX_TURN);
    const char *id = turn ? protocol_field(turn, KEY_ID) : protocol_field(params, CODEX_TURN_ID);
    if (!p->state.codex.turn_id && protocol_present(id) && protocol_eq(method, CODEX_TURN_STARTED)) {
        p->state.codex.turn_id = json_object_new_string(id);
        if (p->cancel_requested) protocol_codex_interrupt(p);
        return;
    }
    if (!protocol_eq(id, protocol_str(p->state.codex.turn_id))) return;
    if (protocol_eq(method, CODEX_TURN_COMPLETED)) {
        const char *status = protocol_field(turn, KEY_STATUS);
        const char *error = protocol_field(protocol_get(turn, KEY_ERROR), KEY_MESSAGE);
        protocol_codex_clear_turn(p);
        if (p->phase == PROTOCOL_COMPACT) {
            bool confirmed = p->compact_confirmed && protocol_eq(status, CODEX_COMPLETED);
            if (confirmed && !p->state.codex.compact_usage) p->io.usage(p->io.context, AGENT_CONTEXT_UNKNOWN, p->compact_capacity);
            protocol_compact_done(p, confirmed, confirmed ? (p->state.codex.compact_usage ? NULL : "Codex did not report the compacted context size.") :
                         protocol_error_text(error, NULL, "Codex did not confirm compaction."));
        } else {
            protocol_done(p, protocol_eq(status, CODEX_INTERRUPTED), protocol_eq(status, CODEX_COMPLETED));
            if (!protocol_eq(status, CODEX_COMPLETED) && !protocol_eq(status, CODEX_INTERRUPTED))
                protocol_control_error(p, false, protocol_error_text(error, NULL, "Codex turn failed."));
        }
    } else if (protocol_eq(method, CODEX_USAGE_UPDATED)) {
        Json *usage = protocol_get(params, CODEX_TOKEN_USAGE), *last = protocol_get(usage, CODEX_LAST_USAGE);
        uint64_t used, capacity;
        if (protocol_read_count(last, CODEX_TOTAL_TOKENS, &used) && protocol_read_count(usage, CODEX_CONTEXT_WINDOW, &capacity)) {
            p->io.usage(p->io.context, used, capacity);
            if (p->phase == PROTOCOL_COMPACT) p->state.codex.compact_usage = true;
        }
    } else if (protocol_eq(method, CODEX_MESSAGE_DELTA) && p->phase == PROTOCOL_TURN) {
        const char *item_id = protocol_field(params, CODEX_ITEM_ID);
        if (!protocol_present(item_id)) return;
        if (!protocol_eq(item_id, protocol_str(p->state.codex.text_id))) {
            json_object_put(p->state.codex.text_id);
            p->state.codex.text_id = json_object_new_string(item_id);
            p->streaming_text = false;
        }
        protocol_delta(p, protocol_field(params, CODEX_DELTA));
    } else if (protocol_eq(method, CODEX_ITEM_STARTED) || protocol_eq(method, CODEX_ITEM_COMPLETED)) {
        bool complete = protocol_eq(method, CODEX_ITEM_COMPLETED);
        Json *item = protocol_get(params, CODEX_ITEM);
        const char *kind = protocol_field(item, KEY_TYPE);
        if (protocol_eq(kind, CODEX_COMPACTION_ITEM) && complete) p->compact_confirmed = true;
        if (p->phase != PROTOCOL_TURN) return;
        if (protocol_eq(kind, CODEX_MESSAGE_ITEM) && complete) {
            if (!protocol_eq(protocol_field(item, KEY_ID), protocol_str(p->state.codex.text_id))) protocol_text(p, protocol_field(item, KEY_TEXT), false);
        } else codex_tool(p, item, kind, complete);
    }
}

void protocol_codex_line(Agent_Protocol *p, Json *frame)
{
    Json *id = protocol_get(frame, KEY_ID), *result = protocol_get(frame, JSONRPC_KEY_RESULT);
    const char *method = protocol_field(frame, JSONRPC_KEY_METHOD);
    if (protocol_present(method)) {
        if (!id) codex_notification(p, method, protocol_get(frame, JSONRPC_KEY_PARAMS));
        else {
            // No implicit approval or credential forwarding for server requests.
            Json *reply = json_object_new_object(), *error = json_object_new_object();
            json_object_object_add(reply, KEY_ID, json_object_get(id));
            json_object_object_add(error, JSONRPC_KEY_CODE, json_object_new_int(CODEX_UNSUPPORTED_REQUEST));
            protocol_put_string(error, KEY_MESSAGE, "Clanker does not handle this Codex request");
            json_object_object_add(reply, KEY_ERROR, error);
            protocol_send_frame(p, reply);
        }
        return;
    }
    if (!json_object_is_type(id, json_type_int)) return;
    int64_t request = json_object_get_int64(id);
    const char *error = protocol_field(protocol_get(frame, KEY_ERROR), KEY_MESSAGE);
    if (p->state.codex.interrupt_id && request == p->state.codex.interrupt_id) {
        p->state.codex.interrupt_id = 0;
        if (!result) protocol_control_error(p, true, protocol_error_text(error, NULL, "Codex rejected the interrupt."));
        return;
    }
    if (request != p->request_id) return;
    if (p->phase == PROTOCOL_INITIALIZE && result) codex_open(p);
    else if (p->phase == PROTOCOL_OPEN_SESSION && result) {
        Json *thread_id = protocol_get(protocol_get(result, CODEX_THREAD), KEY_ID);
        const char *value = protocol_str(thread_id);
        if (!agent_protocol_valid_session(AGENT_PROVIDER_CODEX, value) ||
            (p->resume_id && protocol_eq(value, p->resume_id) == p->fork) || !p->io.session(p->io.context, value)) {
            protocol_fail(p, "Codex returned an invalid session ID");
            return;
        }
        p->session_id = json_object_get(thread_id);
        protocol_ready(p);
    } else if (p->phase == PROTOCOL_TURN && result && !p->state.codex.turn_id) {
        Json *turn_id = protocol_get(protocol_get(result, CODEX_TURN), KEY_ID);
        if (!protocol_present(protocol_str(turn_id))) protocol_fail(p, "Codex did not report a turn ID");
        else {
            p->state.codex.turn_id = json_object_get(turn_id);
            if (p->cancel_requested) protocol_codex_interrupt(p);
        }
    } else if (p->phase == PROTOCOL_COMPACT && !result) {
        protocol_codex_clear_turn(p);
        protocol_compact_done(p, false, protocol_error_text(error, NULL, "Codex rejected compaction."));
    } else if (p->phase != PROTOCOL_IDLE && !result) {
        protocol_fail(p, protocol_error_text(error, NULL, "Codex rejected the request."));
    }
}

bool protocol_codex_compact(Agent_Protocol *p)
{
    p->state.codex.compact_usage = false;
    p->phase = PROTOCOL_COMPACT;
    return codex_send(p, CODEX_COMPACT, codex_thread_params(p), true);
}
