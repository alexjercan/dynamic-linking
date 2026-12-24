#ifndef CLANKER_AGENT_PROTOCOL_INTERNAL_H
#define CLANKER_AGENT_PROTOCOL_INTERNAL_H

#include "agent_protocol.h"
#include "agent_mcp.h"

#include <json-c/json.h>

typedef struct json_object Json;

#define MCP_KEY_SERVERS "mcpServers"
#define REQUEST_ID_TEXT_CAP 21
#define KEY_ID "id"
#define KEY_TYPE "type"
#define KEY_TEXT "text"
#define KEY_MESSAGE "message"
#define KEY_CONTENT "content"
#define KEY_ROLE "role"
#define KEY_ERROR "error"
#define KEY_MODEL "model"
#define KEY_CONTEXT_WINDOW "contextWindow"
#define KEY_NAME "name"
#define KEY_TOOL_CALL_ID "toolCallId"
#define KEY_ARGS "args"
#define KEY_COMMAND "command"
#define MCP_TOOL_NAME_FORMAT "mcp__%s__%s"
#define KEY_QUERY "query"
#define KEY_URL "url"
#define KEY_STATUS "status"
#define TYPE_TEXT "text"
#define ROLE_USER "user"
#define JSONRPC_KEY_METHOD "method"
#define JSONRPC_KEY_PARAMS "params"
#define JSONRPC_KEY_RESULT "result"
#define JSONRPC_KEY_CODE "code"
#define METHOD_INITIALIZE "initialize"
#define KEY_CWD "cwd"
#define ACP_KEY_VALUE "value"

bool protocol_eq(const char *a, const char *b);
bool protocol_present(const char *value);
const char *protocol_error_text(const char *first, const char *second, const char *description);
Agent_Protocol_Backend protocol_backend_id(const char *provider);
bool protocol_valid_config(Agent_Protocol_Backend backend, const char *model, const char *thinking);
bool protocol_valid_mcp(Agent_Mcp mcp);
bool protocol_mcp_add(Json *obj, const char *key, Json *value);
bool protocol_mcp_append(Json *array, Json *value);
Json *protocol_mcp_headers(Agent_Mcp mcp, bool acp);
Json *protocol_mcp_server(Agent_Mcp mcp, bool acp);
Json *protocol_get(Json *obj, const char *key);
const char *protocol_str(Json *obj);
const char *protocol_field(Json *obj, const char *key);
Json *protocol_first_field(Json *obj, const char *first, const char *second);
const char *protocol_tool_preview(Json *input);
void protocol_tool(Agent_Protocol *p, const char *id, const char *name, Agent_Tool_State state,
                 Json *input, Json *output, Json *extra, Json *duration);
bool protocol_read_count(Json *obj, const char *key, uint64_t *value);
void protocol_context_usage(Agent_Protocol *p, Json *obj, const char *used_key, const char *capacity_key);
void protocol_put_string(Json *obj, const char *key, const char *value);
const char *protocol_safe_error(const Agent_Protocol *p, const char *message);
bool protocol_fail(Agent_Protocol *p, const char *message);
bool protocol_send_frame(Agent_Protocol *p, Json *frame);
void protocol_ready(Agent_Protocol *p);
void protocol_done(Agent_Protocol *p, bool cancelled, bool completed);
void protocol_compact_done(Agent_Protocol *p, bool confirmed, const char *detail);
void protocol_control_error(Agent_Protocol *p, bool cancel_rejected, const char *message);
void protocol_text(Agent_Protocol *p, const char *value, bool append);
void protocol_delta(Agent_Protocol *p, const char *value);
void protocol_format_request_id(const Agent_Protocol *p, char id[REQUEST_ID_TEXT_CAP]);
const char *protocol_session_field(Json *obj, const char *key);
bool protocol_claude_start(Agent_Protocol *p);
bool protocol_claude_prompt(Agent_Protocol *p, const char *prompt, Agent_Protocol_Phase phase);
bool protocol_claude_cancel(Agent_Protocol *p);
void protocol_claude_clear_usage(Agent_Protocol *p);
void protocol_claude_line(Agent_Protocol *p, Json *frame);
bool protocol_pi_start(Agent_Protocol *p);
bool protocol_pi_prompt(Agent_Protocol *p, const char *prompt, Agent_Protocol_Phase phase);
bool protocol_pi_cancel(Agent_Protocol *p);
const char *protocol_pi_compact(Agent_Protocol *p, const char *instructions);
void protocol_pi_line(Agent_Protocol *p, Json *frame);
bool protocol_codex_initialize(Agent_Protocol *p);
bool protocol_codex_prompt(Agent_Protocol *p, const char *prompt);
bool protocol_codex_interrupt(Agent_Protocol *p);
bool protocol_codex_compact(Agent_Protocol *p);
void protocol_codex_clear_turn(Agent_Protocol *p);
void protocol_codex_line(Agent_Protocol *p, Json *frame);
bool protocol_acp_start(Agent_Protocol *p);
bool protocol_acp_prompt(Agent_Protocol *p, const char *prompt, Agent_Protocol_Phase phase);
bool protocol_acp_cancel(Agent_Protocol *p);
void protocol_acp_line(Agent_Protocol *p, Json *frame);

#endif
