#define _POSIX_C_SOURCE 200809L

#include "agent_protocol_internal.h"

#include <string.h>

#define TOOL_STATUS_COMPLETED "completed"
#define TOOL_STATUS_FAILED "failed"
#define JSONRPC_KEY "jsonrpc"
#define JSONRPC_VERSION "2.0"
#define JSONRPC_METHOD_NOT_FOUND (-32601)
#define ACP_VERSION 1
#define ACP_METHOD_NEW_SESSION "session/new"
#define ACP_METHOD_RESUME_SESSION "session/resume"
#define ACP_METHOD_LOAD_SESSION "session/load"
#define ACP_METHOD_FORK_SESSION "session/fork"
#define ACP_METHOD_CLOSE_SESSION "session/close"
#define ACP_KEY_SESSION_CAPABILITIES "sessionCapabilities"
#define ACP_KEY_FORK "fork"
#define ACP_KEY_OPTIONS "options"
#define ACP_KEY_PERMISSION_OPTION_ID "optionId"
#define ACP_KEY_KIND "kind"
#define ACP_OPTION_REJECT_ONCE "reject_once"
#define ACP_OUTCOME_SELECTED "selected"
#define ACP_KEY_AGENT_CAPABILITIES "agentCapabilities"
#define ACP_KEY_LOAD_SESSION "loadSession"
#define ACP_METHOD_SET_CONFIG "session/set_config_option"
#define ACP_METHOD_PROMPT "session/prompt"
#define ACP_METHOD_CANCEL "session/cancel"
#define ACP_METHOD_UPDATE "session/update"
#define ACP_METHOD_PERMISSION "session/request_permission"
#define ACP_KEY_PROTOCOL_VERSION "protocolVersion"
#define ACP_KEY_CLIENT_CAPABILITIES "clientCapabilities"
#define ACP_KEY_SESSION_ID "sessionId"
#define ACP_KEY_CONFIG_ID "configId"
#define ACP_KEY_CONFIG_OPTIONS "configOptions"
#define ACP_KEY_OPTION_ID "id"
#define ACP_KEY_CURRENT_VALUE "currentValue"
#define ACP_KEY_PROMPT "prompt"
#define ACP_KEY_UPDATE "update"
#define ACP_KEY_SESSION_UPDATE "sessionUpdate"
#define ACP_KEY_OUTCOME "outcome"
#define ACP_KEY_STOP_REASON "stopReason"
#define ACP_KEY_USED "used"
#define ACP_KEY_SIZE "size"
#define ACP_CONFIG_MODEL "model"
#define ACP_CONFIG_THINKING "thought_level"
#define COPILOT_CONFIG_REASONING_EFFORT "reasoning_effort"
#define ACP_UPDATE_MESSAGE_CHUNK "agent_message_chunk"
#define ACP_UPDATE_USAGE "usage_update"
#define ACP_UPDATE_COMMANDS "available_commands_update"
#define ACP_KEY_AVAILABLE_COMMANDS "availableCommands"
#define ACP_COMMAND_COMPACT "compact"
#define ACP_TOOL_CALL "tool_call"
#define ACP_TOOL_UPDATE "tool_call_update"
#define ACP_KEY_TITLE "title"
#define ACP_KEY_RAW_INPUT "rawInput"
#define AGY_MCP_TOOL "call_mcp_tool"
#define AGY_KEY_SERVER "ServerName"
#define AGY_KEY_TOOL "ToolName"
#define AGY_KEY_ARGUMENTS "Arguments"
#define ACP_KEY_RAW_OUTPUT "rawOutput"
#define ACP_OUTCOME_CANCELLED "cancelled"
#define ACP_STOP_END_TURN "end_turn"
#define ACP_STOP_REFUSAL "refusal"
#define ACP_STOP_MAX_TOKENS "max_tokens"
#define ACP_STOP_MAX_REQUESTS "max_turn_requests"
#define COPILOT_AUTH_REQUIRED "Authentication required"
#define COPILOT_EFFORT_UNSUPPORTED "does not support reasoning effort configuration"

static Json *acp_frame(void)
{
    Json *frame = json_object_new_object();
    protocol_put_string(frame, JSONRPC_KEY, JSONRPC_VERSION);
    return frame;
}

static bool acp_request(Agent_Protocol *p, Agent_Protocol_Phase phase, const char *method, Json *params)
{
    Json *frame = acp_frame();
    p->phase = phase;
    json_object_object_add(frame, KEY_ID, json_object_new_int64(++p->request_id));
    protocol_put_string(frame, JSONRPC_KEY_METHOD, method);
    json_object_object_add(frame, JSONRPC_KEY_PARAMS, params);
    return protocol_send_frame(p, frame);
}

static Json *session_params(Agent_Protocol *p)
{
    Json *params = json_object_new_object();
    json_object_object_add(params, ACP_KEY_SESSION_ID, json_object_get(p->session_id));
    return params;
}

static void acp_config(Agent_Protocol *p, Agent_Protocol_Phase phase, const char *id, const char *value)
{
    Json *params = session_params(p);
    protocol_put_string(params, ACP_KEY_CONFIG_ID, id);
    protocol_put_string(params, ACP_KEY_VALUE, value);
    acp_request(p, phase, ACP_METHOD_SET_CONFIG, params);
}

static const char *config_current_value(Json *result, const char *id)
{
    Json *options = protocol_get(result, ACP_KEY_CONFIG_OPTIONS);
    if (!json_object_is_type(options, json_type_array)) return NULL;
    for (size_t i = 0; i < json_object_array_length(options); ++i) {
        Json *option = json_object_array_get_idx(options, i);
        if (protocol_eq(protocol_field(option, ACP_KEY_OPTION_ID), id)) return protocol_field(option, ACP_KEY_CURRENT_VALUE);
    }
    return NULL;
}

/* A cancelled permission request can end the turn. Rejecting it lets a fork still answer. */
static const char *reject_option(Json *params)
{
    Json *options = protocol_get(params, ACP_KEY_OPTIONS);
    if (!json_object_is_type(options, json_type_array)) return NULL;
    for (size_t i = 0; i < json_object_array_length(options); ++i) {
        Json *option = json_object_array_get_idx(options, i);
        if (protocol_eq(protocol_field(option, ACP_KEY_KIND), ACP_OPTION_REJECT_ONCE))
            return protocol_field(option, ACP_KEY_PERMISSION_OPTION_ID);
    }
    return NULL;
}

static void acp_server_request(Agent_Protocol *p, const char *method, Json *id, Json *params)
{
    Json *reply = acp_frame();
    Json *body = json_object_new_object();
    json_object_object_add(reply, KEY_ID, json_object_get(id));
    if (protocol_eq(method, ACP_METHOD_PERMISSION)) {
        if (p->phase == PROTOCOL_TURN) p->state.acp.denied_permission = true;
        Json *outcome = json_object_new_object();
        const char *reject = p->fork ? reject_option(params) : NULL;
        protocol_put_string(outcome, ACP_KEY_OUTCOME, reject ? ACP_OUTCOME_SELECTED : ACP_OUTCOME_CANCELLED);
        if (reject) protocol_put_string(outcome, ACP_KEY_PERMISSION_OPTION_ID, reject);
        json_object_object_add(body, ACP_KEY_OUTCOME, outcome);
        json_object_object_add(reply, JSONRPC_KEY_RESULT, body);
    } else {
        json_object_object_add(body, JSONRPC_KEY_CODE, json_object_new_int(JSONRPC_METHOD_NOT_FOUND));
        protocol_put_string(body, KEY_MESSAGE, "Method not supported");
        json_object_object_add(reply, KEY_ERROR, body);
    }
    protocol_send_frame(p, reply);
}

static void acp_commands(Agent_Protocol *p, Json *commands)
{
    if (!json_object_is_type(commands, json_type_array)) return;
    p->state.acp.compact_available = false;
    for (size_t i = 0; i < json_object_array_length(commands); ++i) {
        if (protocol_eq(protocol_field(json_object_array_get_idx(commands, i), KEY_NAME), ACP_COMMAND_COMPACT)) {
            p->state.acp.compact_available = true;
            break;
        }
    }
}

void protocol_acp_line(Agent_Protocol *p, Json *frame)
{
    bool copilot = p->backend == PROTOCOL_COPILOT;
    if (!protocol_eq(protocol_field(frame, JSONRPC_KEY), JSONRPC_VERSION)) {
        protocol_fail(p, copilot ? "Invalid Copilot ACP frame" : "Invalid AGY ACP frame");
        return;
    }
    Json *id = NULL;
    bool has_id = json_object_object_get_ex(frame, KEY_ID, &id);
    const char *method = protocol_field(frame, JSONRPC_KEY_METHOD);
    if (method) {
        if (has_id) {
            acp_server_request(p, method, id, protocol_get(frame, JSONRPC_KEY_PARAMS));
        } else if (protocol_eq(method, ACP_METHOD_UPDATE)) {
            Json *params = protocol_get(frame, JSONRPC_KEY_PARAMS);
            if (!protocol_eq(protocol_field(params, ACP_KEY_SESSION_ID), protocol_str(p->session_id))) return;
            Json *update = protocol_get(params, ACP_KEY_UPDATE);
            const char *kind = protocol_field(update, ACP_KEY_SESSION_UPDATE);
            if (protocol_eq(kind, ACP_UPDATE_USAGE)) {
                if (p->phase == PROTOCOL_COMPACT) {
                    uint64_t used, size;
                    p->compact_confirmed = protocol_read_count(update, ACP_KEY_USED, &used) &&
                                           protocol_read_count(update, ACP_KEY_SIZE, &size) &&
                                           size == p->compact_capacity && used &&
                                           p->compact_used != AGENT_CONTEXT_UNKNOWN && used < p->compact_used;
                }
                protocol_context_usage(p, update, ACP_KEY_USED, ACP_KEY_SIZE);
            } else if (protocol_eq(kind, ACP_UPDATE_COMMANDS)) {
                acp_commands(p, protocol_get(update, ACP_KEY_AVAILABLE_COMMANDS));
            } else if (p->phase == PROTOCOL_TURN && (protocol_eq(kind, ACP_TOOL_CALL) || protocol_eq(kind, ACP_TOOL_UPDATE))) {
                const char *status = protocol_field(update, KEY_STATUS);
                Agent_Tool_State state = protocol_eq(status, TOOL_STATUS_COMPLETED) ? AGENT_TOOL_COMPLETE :
                                         protocol_eq(status, TOOL_STATUS_FAILED) ? AGENT_TOOL_FAILED : AGENT_TOOL_RUNNING;
                const char *name = protocol_str(protocol_first_field(update, KEY_NAME, ACP_KEY_TITLE));
                Json *input = protocol_first_field(update, ACP_KEY_RAW_INPUT, KEY_ARGS);
                char mcp_name[AGENT_TOOL_NAME_CAP];
                if (protocol_eq(name, AGY_MCP_TOOL)) {
                    // AGY calls every MCP tool through this one. Record the real tool.
                    const char *server = protocol_field(input, AGY_KEY_SERVER), *tool = protocol_field(input, AGY_KEY_TOOL);
                    if (protocol_present(server) && protocol_present(tool)) {
                        snprintf(mcp_name, sizeof mcp_name, MCP_TOOL_NAME_FORMAT, server, tool);
                        name = mcp_name;
                        input = protocol_get(input, AGY_KEY_ARGUMENTS);
                    } else if (protocol_eq(kind, ACP_TOOL_UPDATE)) name = NULL;  // Keep the name from the start of the call.
                }
                protocol_tool(p, protocol_field(update, KEY_TOOL_CALL_ID), name, state, input,
                     protocol_get(update, ACP_KEY_RAW_OUTPUT), protocol_get(update, KEY_CONTENT), NULL);
            } else if (p->phase == PROTOCOL_TURN && protocol_eq(kind, ACP_UPDATE_MESSAGE_CHUNK)) {
                Json *content = protocol_get(update, KEY_CONTENT);
                if (protocol_eq(protocol_field(content, KEY_TYPE), TYPE_TEXT)) protocol_text(p, protocol_field(content, KEY_TEXT), true);
            }
        }
        return;
    }
    // One request is in flight at a time, so any other response is a protocol error.
    if (p->phase == PROTOCOL_IDLE || !json_object_is_type(id, json_type_int) ||
        json_object_get_int64(id) != p->request_id) {
        protocol_fail(p, copilot ? "Copilot sent a response with an unexpected id" : "AGY sent a response with an unexpected id");
        return;
    }
    Json *result = protocol_get(frame, JSONRPC_KEY_RESULT);
    Json *error = protocol_get(frame, KEY_ERROR);
    if (p->phase == PROTOCOL_COMPACT) {
        if (error) protocol_compact_done(p, false, protocol_error_text(protocol_field(error, KEY_MESSAGE), NULL, "Provider compaction failed."));
        else if (protocol_eq(protocol_field(result, ACP_KEY_STOP_REASON), ACP_STOP_END_TURN) && p->compact_confirmed)
            protocol_compact_done(p, true, NULL);
        else protocol_compact_done(p, false, "The provider did not confirm a reduction in context usage.");
        return;
    }
    if (p->phase == PROTOCOL_CLOSE_SESSION) {
        // The answer is complete. The CLI also stops after this.
        if (error) protocol_control_error(p, false, protocol_error_text(protocol_field(error, KEY_MESSAGE), NULL, "Could not close the forked session"));
        protocol_done(p, false, true);
        return;
    }
    if (error || !json_object_is_type(result, json_type_object)) {
        // Session setup errors can echo the original request, including its headers.
        const char *message = protocol_field(error, KEY_MESSAGE);
        const char *description = p->fork && !copilot ? "AGY session/fork failed" : copilot ?
            (p->resume_id ? "Copilot session/load failed" : "Copilot session/new failed") :
            (p->resume_id ? "AGY session/resume failed" : "AGY session/new failed");
        if (copilot && protocol_eq(message, COPILOT_AUTH_REQUIRED)) {
            p->state.acp.signed_out = true;
            protocol_fail(p, "Sign in with copilot login.");
        }
        else if (copilot && p->phase == PROTOCOL_OPEN_SESSION && message && strstr(message, COPILOT_EFFORT_UNSUPPORTED))
            protocol_fail(p, "Select Default thinking for this Copilot model.");
        else protocol_fail(p, p->phase == PROTOCOL_OPEN_SESSION ? description :
                  protocol_error_text(message, NULL, "Invalid or failed ACP response"));
        return;
    }
    switch (p->phase) {
    case PROTOCOL_INITIALIZE: {
        Json *version = protocol_get(result, ACP_KEY_PROTOCOL_VERSION);
        if (!json_object_is_type(version, json_type_int) || json_object_get_int64(version) != ACP_VERSION) {
            protocol_fail(p, "The provider did not negotiate ACP version 1");
            break;
        }
        const char *method = ACP_METHOD_NEW_SESSION;
        if (p->fork && !copilot) {
            method = ACP_METHOD_FORK_SESSION;
            if (!protocol_get(protocol_get(protocol_get(result, ACP_KEY_AGENT_CAPABILITIES), ACP_KEY_SESSION_CAPABILITIES), ACP_KEY_FORK)) {
                protocol_fail(p, "AGY did not advertise support for forking sessions");
                break;
            }
        } else if (p->resume_id) {
            method = copilot ? ACP_METHOD_LOAD_SESSION : ACP_METHOD_RESUME_SESSION;
            if (copilot && !json_object_get_boolean(protocol_get(protocol_get(result, ACP_KEY_AGENT_CAPABILITIES), ACP_KEY_LOAD_SESSION))) {
                protocol_fail(p, "Copilot did not advertise support for loading sessions");
                break;
            }
        }
        Json *servers = json_object_new_array();
        if (!p->fork && !protocol_mcp_append(servers, protocol_mcp_server(p->mcp, true))) {
            json_object_put(servers);
            protocol_fail(p, "Could not prepare ACP MCP registration");
            break;
        }
        Json *params = json_object_new_object();
        if (!protocol_mcp_add(params, MCP_KEY_SERVERS, servers) ||
            !protocol_mcp_add(params, KEY_CWD, json_object_new_string(p->cwd))) {
            json_object_put(params);
            protocol_fail(p, "Could not prepare ACP session parameters");
            break;
        }
        if (p->resume_id && !protocol_mcp_add(params, ACP_KEY_SESSION_ID, json_object_new_string(p->resume_id))) {
            json_object_put(params);
            protocol_fail(p, "Could not prepare ACP session resume");
            break;
        }
        acp_request(p, PROTOCOL_OPEN_SESSION, method, params);
        break;
    }
    case PROTOCOL_OPEN_SESSION: {
        Json *returned_id = protocol_get(result, ACP_KEY_SESSION_ID);
        // ACP session/load identifies the session in the request only.
        const char *id = copilot && p->resume_id && !returned_id ? p->resume_id : protocol_session_field(result, ACP_KEY_SESSION_ID);
        if (!agent_protocol_valid_session(copilot ? AGENT_PROVIDER_COPILOT : AGENT_PROVIDER_AGY, id) ||
            (p->resume_id && protocol_eq(id, p->resume_id) == p->fork) || !p->io.session(p->io.context, id)) {
            protocol_fail(p, copilot ? "Copilot returned a missing, invalid, or mismatched session ID" :
                              "AGY returned a missing, invalid, or mismatched session ID");
            break;
        }
        p->session_id = returned_id ? json_object_get(returned_id) : json_object_new_string(id);
        if (!p->session_id) protocol_fail(p, "Could not retain the ACP session ID");
        else if (copilot && p->resume_id && protocol_eq(p->thinking, AGENT_THINKING_DEFAULT) &&
                 config_current_value(result, COPILOT_CONFIG_REASONING_EFFORT)) {
            // Copilot restores the old effort when --effort is omitted. Reset it explicitly.
            acp_config(p, PROTOCOL_SET_THINKING, COPILOT_CONFIG_REASONING_EFFORT, AGENT_THINKING_DEFAULT);
        } else if (copilot) protocol_ready(p);
        else acp_config(p, PROTOCOL_SET_MODEL, ACP_CONFIG_MODEL, p->model);
        break;
    }
    case PROTOCOL_SET_MODEL:
        if (!protocol_eq(config_current_value(result, ACP_CONFIG_MODEL), p->model)) protocol_fail(p, "AGY did not apply the model");
        else acp_config(p, PROTOCOL_SET_THINKING, ACP_CONFIG_THINKING, p->thinking);
        break;
    case PROTOCOL_SET_THINKING:
        if (copilot && !protocol_present(config_current_value(result, COPILOT_CONFIG_REASONING_EFFORT)))
            protocol_fail(p, "Copilot did not reset the thinking level to Default.");
        else if (!copilot && !protocol_eq(config_current_value(result, ACP_CONFIG_THINKING), p->thinking))
            protocol_fail(p, "AGY did not apply the thinking level");
        else protocol_ready(p);
        break;
    case PROTOCOL_TURN: {
        const char *reason = protocol_field(result, ACP_KEY_STOP_REASON);
        if (!protocol_present(reason)) {
            protocol_fail(p, "The provider did not return a stop reason");
            break;
        }
        bool unexpected = !protocol_eq(reason, ACP_STOP_END_TURN) && !protocol_eq(reason, ACP_STOP_REFUSAL) &&
                          !protocol_eq(reason, ACP_STOP_MAX_TOKENS) && !protocol_eq(reason, ACP_STOP_MAX_REQUESTS);
        p->state.acp.unusual_stop = unexpected;
        p->state.acp.empty_turn = !p->turn_has_text && !p->state.acp.denied_permission &&
                                 !protocol_eq(reason, ACP_STOP_REFUSAL);
        if (p->state.acp.denied_permission && !p->fork) protocol_text(p, copilot ? "\n[Copilot requested permission; chat did not grant it.]" :
                                                   "\n[AGY requested permission; chat did not grant it.]", true);
        bool cancelled = protocol_eq(reason, ACP_OUTCOME_CANCELLED);
        if (!cancelled && !protocol_eq(reason, ACP_STOP_END_TURN)) {
            protocol_text(p, copilot ? "\n[Copilot stopped: " : "\n[AGY stopped: ", true);
            protocol_text(p, protocol_safe_error(p, reason), true);
            protocol_text(p, "]", true);
        }
        if (p->fork && !cancelled) acp_request(p, PROTOCOL_CLOSE_SESSION, ACP_METHOD_CLOSE_SESSION, session_params(p));
        else protocol_done(p, cancelled, !cancelled);
        break;
    }
    default:
        break;
    }
}

bool protocol_acp_start(Agent_Protocol *p)
{
    Json *params = json_object_new_object();
    json_object_object_add(params, ACP_KEY_PROTOCOL_VERSION, json_object_new_int(ACP_VERSION));
    json_object_object_add(params, ACP_KEY_CLIENT_CAPABILITIES, json_object_new_object());
    return acp_request(p, PROTOCOL_INITIALIZE, METHOD_INITIALIZE, params);
}

bool protocol_acp_prompt(Agent_Protocol *p, const char *prompt, Agent_Protocol_Phase phase)
{
    p->state.acp.denied_permission = false;
    Json *params = session_params(p);
    Json *blocks = json_object_new_array();
    Json *block = json_object_new_object();
    protocol_put_string(block, KEY_TYPE, TYPE_TEXT);
    protocol_put_string(block, KEY_TEXT, prompt);
    json_object_array_add(blocks, block);
    json_object_object_add(params, ACP_KEY_PROMPT, blocks);
    return acp_request(p, phase, ACP_METHOD_PROMPT, params);
}

bool protocol_acp_cancel(Agent_Protocol *p)
{
    Json *frame = acp_frame();
    protocol_put_string(frame, JSONRPC_KEY_METHOD, ACP_METHOD_CANCEL);
    json_object_object_add(frame, JSONRPC_KEY_PARAMS, session_params(p));
    return protocol_send_frame(p, frame);
}
