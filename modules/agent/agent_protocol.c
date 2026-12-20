#define _POSIX_C_SOURCE 200809L

#include "agent_protocol.h"
#include "agent_mcp.h"
#include "platform.h"

#include <json-c/json.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* CLI commands. */
#define CLAUDE_BIN "claude"
#define CODEX_MCP_SETTING "mcp_servers." AGENT_MCP_NAME
#define CODEX_LOG_ENV "RUST_LOG="
#define CODEX_LOG_FILTER "error,codex_app_server::legacy_cli=warn,codex_core::tools::router=off"
#define AGY_BIN "agy"

/* CLI arguments. */
#define CLAUDE_ARG_PRINT "--print"
#define CLAUDE_ARG_VERBOSE "--verbose"
#define CLI_ARG_SKIP_PERMISSIONS "--dangerously-skip-permissions"
#define CLAUDE_ARG_INPUT_FORMAT "--input-format"
#define CLAUDE_ARG_OUTPUT_FORMAT "--output-format"
#define CLAUDE_STREAM_FORMAT "stream-json"
#define CLAUDE_ARG_PARTIAL_MESSAGES "--include-partial-messages"
#define CLAUDE_ARG_MODEL "--model"
#define CLAUDE_ARG_EFFORT "--effort"
#define CLAUDE_ARG_MCP_CONFIG "--mcp-config"
#define CLAUDE_ARG_STRICT_MCP_CONFIG "--strict-mcp-config"
#define CLAUDE_ARG_DISALLOWED_TOOLS "--disallowed-tools"
#define CLAUDE_DISALLOWED_TOOLS "AskUserQuestion,Agent,TeamCreate,SendMessage,Workflow,Skill,Monitor"
#define CLAUDE_ENV_DISABLE_BACKGROUND_TASKS "CLAUDE_CODE_DISABLE_BACKGROUND_TASKS="
#define CLAUDE_ENV_DISABLE_AGENT_VIEW "CLAUDE_CODE_DISABLE_AGENT_VIEW="
#define CLI_ARG_SESSION_ID "--session-id"
#define CLAUDE_ARG_RESUME "--resume"
#define PI_ARG_SESSION "--session"
#define PI_ARG_MODE "--mode"
#define PI_MODE_RPC "rpc"
#define PI_ARG_NO_EXTENSIONS "--no-extensions"
#define PI_ARG_EXTENSION "-e"
#define PI_BUILTIN_MCP "builtin:mcp"
#define PI_MCP_EXTENSION_PATH "/modules/agent/agent-mcp.ts"
#define PI_ENV_MCP_URL "CLANKER_MCP_URL="
#define PI_ENV_MCP_AUTH "CLANKER_MCP_AUTHORIZATION="
#define PI_ARG_PROVIDER "--provider"
#define PI_ARG_MODEL "--model"
#define PI_ARG_THINKING "--thinking"
#define AGY_COMMAND_ACP "acp"
#define AGY_ARG_STDIO "--stdio"
#define AGY_ARG_NO_SANDBOX "--sandbox=false"
#define COPILOT_ARG_MODEL "--model"
#define COPILOT_ARG_EFFORT "--effort"
#define COPILOT_ARG_ALLOW_TOOLS "--allow-all-tools"
#define COPILOT_ARG_ALLOW_PATHS "--allow-all-paths"

/* MCP registration values. */
#define MCP_TYPE_HTTP "http"
#define MCP_KEY_HEADERS "headers"
#define MCP_KEY_SERVERS "mcpServers"

/* Shared JSON keys. */
#define REQUEST_ID_TEXT_CAP 21
#define KEY_ID "id"
#define KEY_TYPE "type"
#define KEY_TEXT "text"
#define KEY_MESSAGE "message"
#define KEY_CONTENT "content"
#define KEY_ROLE "role"
#define KEY_ERROR "error"
#define KEY_MODEL "model"
#define KEY_USAGE "usage"
#define KEY_CONTEXT_WINDOW "contextWindow"
#define KEY_NAME "name"
#define KEY_TOOL_CALL_ID "toolCallId"
#define KEY_ARGS "args"
#define KEY_DESCRIPTION "description"
#define KEY_COMMAND "command"
#define KEY_PATH "path"
#define KEY_FILE_PATH "file_path"
#define KEY_FILE_PATH_CAMEL "filePath"
#define KEY_QUERY "query"
#define KEY_PATTERN "pattern"
#define KEY_URL "url"
#define KEY_STATUS "status"
#define TOOL_STATUS_COMPLETED "completed"
#define TOOL_STATUS_FAILED "failed"
#define TYPE_TEXT "text"
#define ROLE_USER "user"
#define ROLE_ASSISTANT "assistant"

/* Claude Code stream-json. */
#define CLAUDE_TYPE_USER "user"
#define CLAUDE_TOOL_USE "tool_use"
#define CLAUDE_TOOL_RESULT "tool_result"
#define CLAUDE_KEY_TOOL_USE_ID "tool_use_id"
#define CLAUDE_KEY_TOOL_USE_RESULT "tool_use_result"
#define CLAUDE_KEY_INPUT "input"
#define CLAUDE_TYPE_STREAM_EVENT "stream_event"
#define CLAUDE_TYPE_ASSISTANT "assistant"
#define CLAUDE_TYPE_RESULT "result"
#define CLAUDE_TYPE_SYSTEM "system"
#define CLAUDE_TYPE_CONTROL_REQUEST "control_request"
#define CLAUDE_TYPE_CONTROL_RESPONSE "control_response"
#define CLAUDE_KEY_REQUEST "request"
#define CLAUDE_KEY_REQUEST_ID "request_id"
#define CLAUDE_KEY_RESPONSE "response"
#define CLAUDE_KEY_TERMINAL_REASON "terminal_reason"
#define CLAUDE_SUBTYPE_INTERRUPT "interrupt"
#define CLAUDE_SUBTYPE_GET_CONTEXT_USAGE "get_context_usage"
#define CLAUDE_KEY_TOTAL_TOKENS "totalTokens"
#define CLAUDE_KEY_MAX_TOKENS "maxTokens"
#define CLAUDE_ABORTED_STREAMING "aborted_streaming"
#define CLAUDE_ABORTED_TOOLS "aborted_tools"
#define CLAUDE_EVENT_MESSAGE_START "message_start"
#define CLAUDE_EVENT_BLOCK_START "content_block_start"
#define CLAUDE_EVENT_BLOCK_DELTA "content_block_delta"
#define CLAUDE_KEY_CONTENT_BLOCK "content_block"
#define CLAUDE_DELTA_TEXT "text_delta"
#define CLAUDE_KEY_EVENT "event"
#define CLAUDE_KEY_DELTA "delta"
#define CLAUDE_KEY_PARENT_TOOL "parent_tool_use_id"
#define CLAUDE_KEY_RESULT "result"
#define CLAUDE_KEY_IS_ERROR "is_error"
#define CLAUDE_KEY_SUBTYPE "subtype"
#define CLAUDE_KEY_ERRORS "errors"
#define CLAUDE_RESULT_ERROR_PREFIX "Error:"
#define CLAUDE_SUBTYPE_SUCCESS "success"
#define CLAUDE_SUBTYPE_COMPACT_BOUNDARY "compact_boundary"
#define CLAUDE_KEY_INPUT_TOKENS "input_tokens"
#define CLAUDE_KEY_OUTPUT_TOKENS "output_tokens"
#define CLAUDE_KEY_CACHE_READ_TOKENS "cache_read_input_tokens"
#define CLAUDE_KEY_CACHE_WRITE_TOKENS "cache_creation_input_tokens"
#define CLAUDE_KEY_MODEL_USAGE "modelUsage"

/* Pi RPC. */
#define PI_TYPE_PROMPT "prompt"
#define PI_TYPE_RESPONSE "response"
#define PI_TYPE_MESSAGE_START "message_start"
#define PI_TYPE_MESSAGE_UPDATE "message_update"
#define PI_TYPE_MESSAGE_END "message_end"
#define PI_TYPE_AGENT_SETTLED "agent_settled"
#define PI_TOOL_START "tool_execution_start"
#define PI_TOOL_UPDATE "tool_execution_update"
#define PI_KEY_PARTIAL_RESULT "partialResult"
#define PI_TOOL_END "tool_execution_end"
#define PI_KEY_TOOL_NAME "toolName"
#define PI_KEY_TOOL_RESULT "result"
#define PI_KEY_TOOL_DURATION "durationMs"
#define PI_KEY_IS_ERROR "isError"
#define PI_COMMAND_PROMPT "prompt"
#define PI_COMMAND_STEER "steer"
#define PI_COMMAND_ABORT "abort"
#define PI_COMMAND_CLEAR_QUEUE "clear_queue"
#define PI_KEY_ABORTED "aborted"
#define PI_COMMAND_SESSION_STATS "get_session_stats"
#define PI_COMMAND_STATE "get_state"
#define PI_COMMAND_COMPACT "compact"
#define PI_KEY_COMPACT_INSTRUCTIONS "customInstructions"
#define PI_KEY_ESTIMATED_TOKENS_AFTER "estimatedTokensAfter"
#define PI_KEY_SESSION_ID "sessionId"
#define PI_KEY_SESSION_FILE "sessionFile"
#define PI_KEY_CONTEXT_USAGE "contextUsage"
#define PI_KEY_TOKENS "tokens"
#define PI_DELTA_TEXT "text_delta"
#define PI_KEY_SUCCESS "success"
#define PI_KEY_DATA "data"
#define PI_KEY_DISPOSITION "disposition"
#define PI_KEY_EVENT "assistantMessageEvent"
#define PI_KEY_DELTA "delta"
#define PI_KEY_STOP_REASON "stopReason"
#define PI_KEY_ERROR_MESSAGE "errorMessage"
#define PI_DISPOSITION_HANDLED "handled"
#define PI_STOP_ERROR "error"

/* ACP over JSON-RPC 2.0. */
#define JSONRPC_KEY "jsonrpc"
#define JSONRPC_VERSION "2.0"
#define JSONRPC_KEY_METHOD "method"
#define JSONRPC_KEY_PARAMS "params"
#define JSONRPC_KEY_RESULT "result"
#define JSONRPC_KEY_CODE "code"
#define JSONRPC_METHOD_NOT_FOUND (-32601)
#define ACP_VERSION 1
#define ACP_METHOD_INITIALIZE "initialize"
#define ACP_METHOD_NEW_SESSION "session/new"
#define ACP_METHOD_RESUME_SESSION "session/resume"
#define ACP_METHOD_LOAD_SESSION "session/load"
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
#define ACP_KEY_CWD "cwd"
#define ACP_KEY_CONFIG_ID "configId"
#define ACP_KEY_VALUE "value"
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
#define ACP_KEY_RAW_OUTPUT "rawOutput"
#define ACP_OUTCOME_CANCELLED "cancelled"
#define ACP_STOP_END_TURN "end_turn"
#define COPILOT_AUTH_REQUIRED "Authentication required"
#define COPILOT_EFFORT_UNSUPPORTED "does not support reasoning effort configuration"

enum { CLAUDE = 1, PI, AGY, CODEX, COPILOT };
#define CODEX_THREAD_START "thread/start"
#define CODEX_THREAD_RESUME "thread/resume"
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
#define CODEX_MCP_TOOL_NAME_FORMAT "mcp__%s__%s"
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
enum { INITIALIZE = 1, OPEN_SESSION, SET_MODEL, SET_THINKING, VERIFY_SESSION, START_CONTEXT,
       IDLE, TURN, TURN_CONTEXT, COMPACT, COMPACT_CONTEXT, FAILED };

typedef struct json_object Json;

static bool eq(const char *a, const char *b)
{
    return a && b && strcmp(a, b) == 0;
}

static bool present(const char *value)
{
    return value && *value;
}

/* Use the first present error text from the backend, then the named description. */
static const char *error_text(const char *first, const char *second, const char *description)
{
    return present(first) ? first : present(second) ? second : description;
}

static const struct {
    const char *provider;
    const char *levels[AGENT_THINKING_LEVEL_LIMIT];
} backends[] = {
    [CLAUDE] = {AGENT_PROVIDER_CLAUDE, {AGENT_CLAUDE_THINKING_LEVELS}},
    [PI] = {AGENT_PROVIDER_PI, {AGENT_PI_THINKING_LEVELS}},
    [AGY] = {AGENT_PROVIDER_AGY, {AGENT_AGY_THINKING_LEVELS}},
    [COPILOT] = {AGENT_PROVIDER_COPILOT, {AGENT_COPILOT_THINKING_LEVELS}},
    [CODEX] = {AGENT_PROVIDER_CODEX, {AGENT_CODEX_THINKING_LEVELS}},
};

static unsigned backend_id(const char *provider)
{
    for (unsigned id = CLAUDE; id < sizeof backends / sizeof *backends; ++id) {
        if (eq(provider, backends[id].provider)) return id;
    }
    return 0;
}

static bool valid_config(unsigned backend, const char *model, const char *thinking)
{
    if (!backend || !present(model) || model[0] == '-' || !present(thinking)) return false;
    for (const unsigned char *c = (const unsigned char *)model; *c; ++c) {
        if (*c <= ' ' || *c == 127) return false;
    }
    if (backend == PI) {
        const char *separator = strchr(model, AGENT_PI_MODEL_SEPARATOR);
        if (!separator || separator == model || !separator[1] || separator[1] == '-') return false;
    }
    for (size_t i = 0; i < AGENT_THINKING_LEVEL_LIMIT; ++i) {
        if (eq(thinking, backends[backend].levels[i])) return true;
    }
    return false;
}

bool agent_protocol_valid_config(const char *provider, const char *model, const char *thinking)
{
    return valid_config(backend_id(provider), model, thinking);
}

bool agent_protocol_needs_client_id(const char *provider)
{
    unsigned backend = backend_id(provider);
    return backend == CLAUDE || backend == PI;
}

bool agent_protocol_valid_session(const char *provider, const char *id)
{
    unsigned backend = backend_id(provider);
    if (!backend || !present(id)) return false;
    size_t length = strnlen(id, AGENT_SESSION_CAP);
    if (backend == AGY) {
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

/* Copy a fixed argument list and its terminator into argv. */
#define SET_ARGV(argv, ...)                                                         \
    do {                                                                            \
        char *items[] = {__VA_ARGS__, NULL};                                        \
        _Static_assert(sizeof items / sizeof *items < AGENT_ARGV_CAP, "argv cap");  \
        memcpy((argv), items, sizeof items);                                        \
    } while (0)

static bool valid_mcp(Agent_Mcp mcp)
{
    return present(mcp.url) && present(mcp.authorization);
}

/* Transfer ownership on success; release the value on failure. */
static bool mcp_add(Json *obj, const char *key, Json *value)
{
    if (value && obj && json_object_object_add(obj, key, value) == 0) return true;
    json_object_put(value);
    return false;
}

static bool mcp_append(Json *array, Json *value)
{
    if (value && array && json_object_array_add(array, value) == 0) return true;
    json_object_put(value);
    return false;
}

static Json *mcp_headers(Agent_Mcp mcp, bool acp)
{
    if (!acp) {
        Json *headers = json_object_new_object();
        if (mcp_add(headers, AGENT_MCP_AUTH_HEADER, json_object_new_string(mcp.authorization))) return headers;
        json_object_put(headers);
        return NULL;
    }
    Json *header = json_object_new_object();
    if (!mcp_add(header, KEY_NAME, json_object_new_string(AGENT_MCP_AUTH_HEADER)) ||
        !mcp_add(header, ACP_KEY_VALUE, json_object_new_string(mcp.authorization))) {
        json_object_put(header);
        return NULL;
    }
    Json *headers = json_object_new_array();
    if (mcp_append(headers, header)) return headers;
    json_object_put(headers);
    return NULL;
}

static Json *mcp_server(Agent_Mcp mcp, bool acp)
{
    Json *server = json_object_new_object();
    if (mcp_add(server, KEY_TYPE, json_object_new_string(MCP_TYPE_HTTP)) &&
        mcp_add(server, KEY_URL, json_object_new_string(mcp.url)) &&
        (!acp || mcp_add(server, KEY_NAME, json_object_new_string(AGENT_MCP_NAME))) &&
        mcp_add(server, MCP_KEY_HEADERS, mcp_headers(mcp, acp))) return server;
    json_object_put(server);
    return NULL;
}

static char *claude_mcp_config(Agent_Mcp mcp)
{
    Json *servers = json_object_new_object();
    if (!mcp_add(servers, AGENT_MCP_NAME, mcp_server(mcp, false))) {
        json_object_put(servers);
        return NULL;
    }
    Json *config = json_object_new_object();
    char *arg = NULL;
    if (mcp_add(config, MCP_KEY_SERVERS, servers)) {
        const char *json = json_object_to_json_string_ext(config, JSON_C_TO_STRING_PLAIN);
        if (json) arg = strdup(json);
    }
    json_object_put(config);
    return arg;
}

static char *join_strings(const char *first, const char *second)
{
    Aids_String_Builder builder;
    aids_string_builder_init(&builder);
    char *joined = NULL;
    if (aids_string_builder_append_slice(&builder, aids_string_slice_from_cstr(first)) == AIDS_OK &&
        aids_string_builder_append_slice(&builder, aids_string_slice_from_cstr(second)) == AIDS_OK)
        aids_string_builder_to_cstr(&builder, &joined);
    aids_string_builder_free(&builder);
    return joined;
}

const char *agent_protocol_unavailable(const char *provider, const char *resources)
{
    switch (backend_id(provider)) {
    case CLAUDE:
        return platform_executable_available(CLAUDE_BIN) ? NULL : "Install Claude Code and put claude on PATH.";
    case AGY:
        return platform_executable_available(AGY_BIN) ? NULL : "Install Antigravity CLI and put agy on PATH.";
    case COPILOT:
        return platform_executable_available(COPILOT_BIN) ? NULL : "Install GitHub Copilot CLI and put copilot on PATH.";
    case CODEX: {
        const char *entry = getenv(CODEX_ENTRY_ENV);
        if (entry && (!platform_path_is_absolute(entry) || !platform_executable_available(entry)))
            return CODEX_ENTRY_ENV " must point to an executable Codex CLI.";
        return entry || platform_executable_available(CODEX_BIN) ? NULL : "Install Codex and put codex on PATH.";
    }
    case PI: {
        const char *entry = getenv(PI_ENTRY_ENV);
        if (entry) {
            Platform_File *script = platform_path_is_absolute(entry) ? platform_file_open(entry, NULL) : NULL;
            if (!script) return PI_ENTRY_ENV " must point to the Pi CLI script.";
            platform_file_close(script);
            if (!platform_executable_available(PI_NODE_BIN)) return "Put Node.js on PATH to use " PI_ENTRY_ENV ".";
        } else if (!platform_executable_available(PI_BIN)) {
#ifdef _WIN32
            return "Install Pi and set " PI_ENTRY_ENV " to its CLI script.";
#else
            return "Install Pi and put pi on PATH.";
#endif
        }
        char *path = join_strings(resources, PI_MCP_EXTENSION_PATH);
        Platform_File *extension = path ? platform_file_open(path, NULL) : NULL;
        free(path);
        if (!extension) return "The Clanker Pi MCP extension is missing or unreadable.";
        platform_file_close(extension);
        return NULL;
    }
    }
    return "Unknown harness.";
}

static bool agent_launch_env(Agent_Launch *launch, char *const envp[],
                             const char *first_prefix, char *first, const char *second_prefix, char *second)
{
    size_t count = 0;
    while (envp[count]) ++count;
    launch->child_env = calloc(count + 3, sizeof *launch->child_env);
    if (!launch->child_env) return false;
    size_t out = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!platform_environment_has(envp[i], first_prefix) &&
            (!second_prefix || !platform_environment_has(envp[i], second_prefix)))
            launch->child_env[out++] = envp[i];
    }
    launch->child_env[out++] = first;
    launch->child_env[out] = second;
    launch->envp = launch->child_env;
    return true;
}

static bool pi_mcp_env(Agent_Launch *launch, Agent_Mcp mcp, char *const envp[])
{
    launch->url_env = join_strings(PI_ENV_MCP_URL, mcp.url);
    launch->authorization_env = join_strings(PI_ENV_MCP_AUTH, mcp.authorization);
    return launch->url_env && launch->authorization_env &&
           agent_launch_env(launch, envp, PI_ENV_MCP_URL, launch->url_env, PI_ENV_MCP_AUTH, launch->authorization_env);
}

void agent_protocol_free_launch(Agent_Launch *launch)
{
    free(launch->config_or_extension);
    free(launch->pi_provider);
    free(launch->child_env);
    free(launch->url_env);
    free(launch->authorization_env);
    *launch = (Agent_Launch){0};
}

bool agent_protocol_prepare_launch(Agent_Launch *launch, const char *provider,
                                   const char *model, const char *thinking,
                                   const char *resources, const char *id, bool resume, Agent_Mcp mcp, char *const envp[])
{
    unsigned backend = backend_id(provider);
    if (!valid_config(backend, model, thinking) || !valid_mcp(mcp) || !envp ||
        ((resume || agent_protocol_needs_client_id(provider)) && !agent_protocol_valid_session(provider, id))) return false;
    launch->envp = envp;
    char *m = (char *)model, *t = (char *)thinking;
    switch (backend) {
    case CLAUDE:
        launch->config_or_extension = claude_mcp_config(mcp);
        if (!launch->config_or_extension ||
            !agent_launch_env(launch, envp,
                              CLAUDE_ENV_DISABLE_BACKGROUND_TASKS, CLAUDE_ENV_DISABLE_BACKGROUND_TASKS "1",
                              CLAUDE_ENV_DISABLE_AGENT_VIEW, CLAUDE_ENV_DISABLE_AGENT_VIEW "1")) break;
        SET_ARGV(launch->argv, CLAUDE_BIN, CLAUDE_ARG_PRINT, CLAUDE_ARG_VERBOSE,
                 CLI_ARG_SKIP_PERMISSIONS, resume ? CLAUDE_ARG_RESUME : CLI_ARG_SESSION_ID, (char *)id,
                 CLAUDE_ARG_INPUT_FORMAT, CLAUDE_STREAM_FORMAT,
                 CLAUDE_ARG_OUTPUT_FORMAT, CLAUDE_STREAM_FORMAT,
                 CLAUDE_ARG_PARTIAL_MESSAGES, CLAUDE_ARG_MODEL, m, CLAUDE_ARG_EFFORT, t,
                 CLAUDE_ARG_DISALLOWED_TOOLS, CLAUDE_DISALLOWED_TOOLS,
                 CLAUDE_ARG_STRICT_MCP_CONFIG, CLAUDE_ARG_MCP_CONFIG, launch->config_or_extension);
        return true;
    case PI: {
        if (!resources || !platform_path_is_absolute(resources)) break;
        char *separator = strchr(m, AGENT_PI_MODEL_SEPARATOR);
        size_t length = (size_t)(separator - m);
        launch->pi_provider = malloc(length + 1);
        if (launch->pi_provider) {
            memcpy(launch->pi_provider, m, length);
            launch->pi_provider[length] = '\0';
        }
        launch->config_or_extension = join_strings(resources, PI_MCP_EXTENSION_PATH);
        if (!launch->pi_provider || !launch->config_or_extension) break;
        Platform_File *extension = platform_file_open(launch->config_or_extension, NULL);
        if (!extension) break;
        platform_file_close(extension);
        if (!pi_mcp_env(launch, mcp, envp)) break;
        char *entry = NULL;
        for (size_t i = 0; envp[i]; ++i)
            if (platform_environment_has(envp[i], PI_ENTRY_ENV "=")) { entry = envp[i] + sizeof PI_ENTRY_ENV; break; }
        char **argv = launch->argv;
        if (entry) {
            if (!platform_path_is_absolute(entry)) break;
            Platform_File *script = platform_file_open(entry, NULL);
            if (!script) break;
            platform_file_close(script);
            *argv++ = PI_NODE_BIN;
        }
        SET_ARGV(argv, entry ? entry : PI_BIN, PI_ARG_MODE, PI_MODE_RPC, PI_ARG_NO_EXTENSIONS,
                 resume ? PI_ARG_SESSION : CLI_ARG_SESSION_ID, (char *)id,
                 PI_ARG_EXTENSION, PI_BUILTIN_MCP, PI_ARG_EXTENSION, launch->config_or_extension,
                 PI_ARG_PROVIDER, launch->pi_provider, PI_ARG_MODEL, separator + 1, PI_ARG_THINKING, t);
        return true;
    }
    case CODEX: {
        char *entry = NULL;
        bool custom_logging = false;
        for (size_t i = 0; envp[i]; ++i) {
            if (platform_environment_has(envp[i], CODEX_ENTRY_ENV "="))
                entry = envp[i] + sizeof CODEX_ENTRY_ENV;
            if (platform_environment_has(envp[i], CODEX_LOG_ENV))
                custom_logging = envp[i][sizeof CODEX_LOG_ENV - 1] != '\0';
        }
        if (entry && !platform_path_is_absolute(entry)) break;
        // Hide internal tool errors from stderr. Tool calls still use the app-server stream.
        if (!custom_logging &&
            !agent_launch_env(launch, envp, CODEX_LOG_ENV, CODEX_LOG_ENV CODEX_LOG_FILTER, NULL, NULL)) break;
        // The app server checks sandbox prerequisites before any thread opens.
        SET_ARGV(launch->argv, entry ? entry : CODEX_BIN, CODEX_COMMAND_APP_SERVER, CODEX_ARG_STDIO,
                 CODEX_ARG_CONFIG, CODEX_STARTUP_SANDBOX);
        return true;
    }
    case AGY:
        // AGY receives model, thinking, and MCP configuration through ACP.
        SET_ARGV(launch->argv, AGY_BIN, AGY_COMMAND_ACP, AGY_ARG_STDIO,
                 AGY_ARG_NO_SANDBOX, CLI_ARG_SKIP_PERMISSIONS);
        return true;
    case COPILOT:
        if (eq(thinking, AGENT_THINKING_DEFAULT))
            SET_ARGV(launch->argv, COPILOT_BIN, COPILOT_ARG_ACP, COPILOT_ARG_STDIO, COPILOT_ARG_ALLOW_TOOLS,
                     COPILOT_ARG_ALLOW_PATHS, COPILOT_ARG_MODEL, m);
        else
            SET_ARGV(launch->argv, COPILOT_BIN, COPILOT_ARG_ACP, COPILOT_ARG_STDIO, COPILOT_ARG_ALLOW_TOOLS,
                     COPILOT_ARG_ALLOW_PATHS, COPILOT_ARG_MODEL, m, COPILOT_ARG_EFFORT, t);
        return true;
    }
    agent_protocol_free_launch(launch);
    return false;
}

static Json *get(Json *obj, const char *key)
{
    Json *value = NULL;
    json_object_object_get_ex(obj, key, &value);
    return value;
}

static const char *str(Json *obj)
{
    return json_object_is_type(obj, json_type_string) ? json_object_get_string(obj) : NULL;
}

static const char *field(Json *obj, const char *key)
{
    return str(get(obj, key));
}

static Json *first_field(Json *obj, const char *first, const char *second)
{
    Json *value = get(obj, first);
    return value ? value : get(obj, second);
}

static const char *tool_preview(Json *input)
{
    static const char *const keys[] = {
        KEY_COMMAND, KEY_FILE_PATH, KEY_FILE_PATH_CAMEL, KEY_PATH, KEY_QUERY, KEY_PATTERN, KEY_URL, KEY_DESCRIPTION,
    };
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        const char *value = field(input, keys[i]);
        if (!value) continue;
        value += strspn(value, " \t\r\n");
        if (*value) return value;
    }
    return NULL;
}

static void tool(Agent_Protocol *p, const char *id, const char *name, Agent_Tool_State state,
                 Json *input, Json *output, Json *extra, Json *duration)
{
    int64_t duration_ms = json_object_is_type(duration, json_type_int) ? json_object_get_int64(duration) : -1;
    if (present(id)) p->io.tool(p->io.context, id, name, state, tool_preview(input), input, output, extra, duration_ms);
}

static bool read_count(Json *obj, const char *key, uint64_t *value)
{
    Json *number = get(obj, key);
    if (!json_object_is_type(number, json_type_int) || json_object_get_int64(number) < 0) return false;
    *value = json_object_get_uint64(number);
    return true;
}

static void context_usage(Agent_Protocol *p, Json *obj, const char *used_key, const char *capacity_key)
{
    uint64_t used, capacity;
    if (read_count(obj, capacity_key, &capacity) && capacity) {
        if (!read_count(obj, used_key, &used)) used = AGENT_CONTEXT_UNKNOWN;
        p->io.usage(p->io.context, used, capacity);
    } else p->io.usage(p->io.context, 0, 0);
}

static void put_string(Json *obj, const char *key, const char *value)
{
    json_object_object_add(obj, key, json_object_new_string(value));
}

static const char *safe_error(const Agent_Protocol *p, const char *message)
{
    const char *authorization = p->mcp.authorization;
    if (!present(authorization)) return message;
    const char *token = authorization;
    if (strncmp(token, AGENT_MCP_BEARER, sizeof AGENT_MCP_BEARER - 1) == 0)
        token += sizeof AGENT_MCP_BEARER - 1;
    if (strstr(message, authorization) || (present(token) && strstr(message, token)))
        return "Backend error contains a private MCP credential";
    return message;
}

static bool fail(Agent_Protocol *p, const char *message)
{
    p->phase = FAILED;
    p->io.error(p->io.context, safe_error(p, message));
    return false;
}

/* Takes ownership of the frame. */
static bool send_frame(Agent_Protocol *p, Json *frame)
{
    const char *line = frame ? json_object_to_json_string_ext(frame, JSON_C_TO_STRING_PLAIN) : NULL;
    bool sent = line && p->io.send(p->io.context, line);
    json_object_put(frame);
    return sent || fail(p, "Could not send backend request");
}

static void ready(Agent_Protocol *p)
{
    p->phase = IDLE;
    p->io.ready(p->io.context);
}

static void done(Agent_Protocol *p, bool cancelled)
{
    p->phase = IDLE;
    p->cancel_requested = false;
    p->io.done(p->io.context, cancelled);
}

static void compact_done(Agent_Protocol *p, bool confirmed, const char *detail)
{
    p->phase = IDLE;
    p->io.compacted(p->io.context, confirmed, detail ? safe_error(p, detail) : NULL);
}

static void control_error(Agent_Protocol *p, bool cancel_rejected, const char *message)
{
    if (cancel_rejected) p->cancel_requested = false;
    p->io.control_error(p->io.context, cancel_rejected, safe_error(p, message));
}

static void text(Agent_Protocol *p, const char *value, bool append)
{
    if (present(value)) {
        p->turn_has_text = true;
        p->io.text(p->io.context, value, append);
    }
}

/* Emit a complete assistant message, with only text blocks visible. */
static void snapshot(Agent_Protocol *p, Json *content)
{
    if (!json_object_is_type(content, json_type_array)) {
        fail(p, "Expected assistant message content blocks");
        return;
    }
    bool append = false;
    for (size_t i = 0; i < json_object_array_length(content); ++i) {
        Json *block = json_object_array_get_idx(content, i);
        const char *value = field(block, KEY_TEXT);
        if (!eq(field(block, KEY_TYPE), TYPE_TEXT) || !present(value)) continue;
        if (append) text(p, "\n", true);
        text(p, value, append);
        append = true;
    }
}

static void delta(Agent_Protocol *p, const char *value)
{
    if (!present(value)) return;
    text(p, value, p->streaming_text);
    p->streaming_text = true;
}

static Json *acp_frame(void)
{
    Json *frame = json_object_new_object();
    put_string(frame, JSONRPC_KEY, JSONRPC_VERSION);
    return frame;
}

static bool acp_request(Agent_Protocol *p, unsigned phase, const char *method, Json *params)
{
    Json *frame = acp_frame();
    p->phase = phase;
    json_object_object_add(frame, KEY_ID, json_object_new_int64(++p->request_id));
    put_string(frame, JSONRPC_KEY_METHOD, method);
    json_object_object_add(frame, JSONRPC_KEY_PARAMS, params);
    return send_frame(p, frame);
}

static Json *session_params(Agent_Protocol *p)
{
    Json *params = json_object_new_object();
    json_object_object_add(params, ACP_KEY_SESSION_ID, json_object_get(p->session_id));
    return params;
}

static void acp_config(Agent_Protocol *p, unsigned phase, const char *id, const char *value)
{
    Json *params = session_params(p);
    put_string(params, ACP_KEY_CONFIG_ID, id);
    put_string(params, ACP_KEY_VALUE, value);
    acp_request(p, phase, ACP_METHOD_SET_CONFIG, params);
}

static void format_request_id(const Agent_Protocol *p, char id[REQUEST_ID_TEXT_CAP])
{
    snprintf(id, REQUEST_ID_TEXT_CAP, "%" PRId64, p->request_id);
}

static bool pi_query(Agent_Protocol *p, const char *command)
{
    char id[REQUEST_ID_TEXT_CAP];
    ++p->request_id;
    format_request_id(p, id);
    Json *frame = json_object_new_object();
    put_string(frame, KEY_TYPE, command);
    put_string(frame, KEY_ID, id);
    return send_frame(p, frame);
}

static bool claude_control(Agent_Protocol *p, const char *subtype)
{
    char id[REQUEST_ID_TEXT_CAP];
    ++p->request_id;
    format_request_id(p, id);
    Json *frame = json_object_new_object();
    Json *request = json_object_new_object();
    put_string(frame, KEY_TYPE, CLAUDE_TYPE_CONTROL_REQUEST);
    put_string(frame, CLAUDE_KEY_REQUEST_ID, id);
    put_string(request, CLAUDE_KEY_SUBTYPE, subtype);
    json_object_object_add(frame, CLAUDE_KEY_REQUEST, request);
    return send_frame(p, frame);
}

static void claude_clear_usage(Agent_Protocol *p)
{
    json_object_put(p->claude_model);
    p->claude_model = NULL;
    p->claude_used = 0;
}

static bool codex_send(Agent_Protocol *p, const char *method, Json *params, bool request)
{
    // Codex uses JSON-RPC framing without a jsonrpc field.
    Json *frame = json_object_new_object();
    put_string(frame, JSONRPC_KEY_METHOD, method);
    if (request) json_object_object_add(frame, KEY_ID, json_object_new_int64(++p->request_id));
    if (params) json_object_object_add(frame, JSONRPC_KEY_PARAMS, params);
    return send_frame(p, frame);
}

static bool codex_initialize(Agent_Protocol *p)
{
    Json *params = json_object_new_object(), *client = json_object_new_object();
    put_string(client, KEY_NAME, AGENT_MCP_NAME);
    put_string(client, CODEX_CLIENT_VERSION_KEY, CODEX_CLIENT_VERSION);
    json_object_object_add(params, CODEX_CLIENT_INFO, client);
    p->phase = INITIALIZE;
    return codex_send(p, ACP_METHOD_INITIALIZE, params, true);
}

static void codex_open(Agent_Protocol *p)
{
    Json *params = json_object_new_object(), *config = json_object_new_object(), *server = json_object_new_object();
    bool configured = mcp_add(params, ACP_KEY_CWD, json_object_new_string(p->cwd)) &&
        mcp_add(params, KEY_MODEL, json_object_new_string(p->model)) &&
        mcp_add(params, CODEX_MODEL_PROVIDER, json_object_new_string(AGENT_MODEL_PROVIDER_CODEX)) &&
        mcp_add(params, CODEX_APPROVAL_POLICY, json_object_new_string(CODEX_APPROVAL_NEVER)) &&
        mcp_add(params, CODEX_SANDBOX, json_object_new_string(CODEX_SANDBOX_FULL_ACCESS)) &&
        mcp_add(config, CODEX_REASONING_EFFORT, json_object_new_string(p->thinking)) &&
        mcp_add(server, KEY_URL, json_object_new_string(p->mcp.url)) &&
        mcp_add(server, CODEX_TOOL_APPROVAL_KEY, json_object_new_string(CODEX_TOOL_APPROVE)) &&
        mcp_add(server, CODEX_HTTP_HEADERS, mcp_headers(p->mcp, false)) &&
        mcp_add(config, CODEX_MCP_SETTING, json_object_get(server)) &&
        mcp_add(params, CODEX_CONFIG, json_object_get(config)) &&
        (!p->resume_id || (mcp_add(params, CODEX_THREAD_ID, json_object_new_string(p->resume_id)) &&
                           mcp_add(params, CODEX_EXCLUDE_TURNS, json_object_new_boolean(true))));
    json_object_put(server);
    json_object_put(config);
    if (!configured) {
        json_object_put(params);
        fail(p, "Could not build the Codex session and MCP configuration");
        return;
    }
    if (!codex_send(p, CODEX_INITIALIZED, NULL, false)) {
        json_object_put(params);
        return;
    }
    p->phase = OPEN_SESSION;
    codex_send(p, p->resume_id ? CODEX_THREAD_RESUME : CODEX_THREAD_START, params, true);
}

static Json *codex_thread_params(Agent_Protocol *p)
{
    Json *params = json_object_new_object();
    json_object_object_add(params, CODEX_THREAD_ID, json_object_get(p->session_id));
    return params;
}

static void codex_clear_turn(Agent_Protocol *p)
{
    json_object_put(p->codex_turn_id);
    json_object_put(p->codex_text_id);
    p->codex_turn_id = p->codex_text_id = NULL;
    p->codex_interrupt_id = 0;
}

static bool codex_prompt(Agent_Protocol *p, const char *prompt)
{
    Json *params = codex_thread_params(p), *input = json_object_new_array(), *message = json_object_new_object();
    put_string(message, KEY_TYPE, TYPE_TEXT);
    put_string(message, KEY_TEXT, prompt);
    json_object_array_add(input, message);
    json_object_object_add(params, CODEX_INPUT, input);
    p->phase = TURN;
    return codex_send(p, CODEX_TURN_START, params, true);
}

static bool codex_interrupt(Agent_Protocol *p)
{
    if (!p->codex_turn_id) return true; // Send once turn/started supplies the ID.
    Json *params = codex_thread_params(p);
    json_object_object_add(params, CODEX_TURN_ID, json_object_get(p->codex_turn_id));
    p->codex_interrupt_id = p->request_id + 1;
    return codex_send(p, CODEX_TURN_INTERRUPT, params, true);
}

static void codex_tool(Agent_Protocol *p, Json *item, const char *kind, bool complete)
{
    const char *name = NULL, *preview = NULL;
    Json *input = NULL, *output = NULL, *extra = NULL;
    Aids_String_Builder mcp_name;
    aids_string_builder_init(&mcp_name);
    if (eq(kind, CODEX_COMMAND_ITEM)) {
        name = CODEX_SHELL_TOOL_NAME;
        preview = field(item, KEY_COMMAND);
        output = get(item, CODEX_COMMAND_OUTPUT);
        extra = item;
    } else if (eq(kind, CODEX_FILE_ITEM)) {
        name = CODEX_PATCH_TOOL_NAME;
        output = get(item, CODEX_CHANGES);
    } else if (eq(kind, CODEX_MCP_ITEM)) {
        const char *server = field(item, CODEX_SERVER), *name_only = field(item, CODEX_TOOL);
        if (present(server) && present(name_only) &&
            aids_string_builder_append(&mcp_name, CODEX_MCP_TOOL_NAME_FORMAT, server, name_only) == AIDS_OK &&
            aids_string_builder_appendc(&mcp_name, '\0') == AIDS_OK)
            name = (const char *)mcp_name.items.items;
        input = get(item, CODEX_ARGUMENTS);
        output = get(item, JSONRPC_KEY_RESULT);
        if (!output) output = get(item, KEY_ERROR);
    } else if (eq(kind, CODEX_SEARCH_ITEM)) {
        name = CODEX_SEARCH_TOOL_NAME;
        preview = field(item, KEY_QUERY);
        output = get(item, CODEX_RESULTS);
    }
    const char *id = field(item, KEY_ID), *status = field(item, KEY_STATUS);
    bool failed = eq(status, CODEX_FAILED) || eq(status, CODEX_DECLINED) ||
                  json_object_get_boolean(get(output, CODEX_IS_ERROR));
    Agent_Tool_State state = !complete ? AGENT_TOOL_RUNNING : failed ? AGENT_TOOL_FAILED : AGENT_TOOL_COMPLETE;
    int64_t duration = -1;
    Json *duration_ms = get(item, CODEX_DURATION);
    if (json_object_is_type(duration_ms, json_type_int)) duration = json_object_get_int64(duration_ms);
    if (name && present(id)) p->io.tool(p->io.context, id, name, state, preview ? preview : tool_preview(input),
                                        input, output, extra, duration);
    aids_string_builder_free(&mcp_name);
}

static void codex_notification(Agent_Protocol *p, const char *method, Json *params)
{
    if ((p->phase != TURN && p->phase != COMPACT) || !eq(field(params, CODEX_THREAD_ID), str(p->session_id))) return;
    Json *turn = get(params, CODEX_TURN);
    const char *id = turn ? field(turn, KEY_ID) : field(params, CODEX_TURN_ID);
    if (!p->codex_turn_id && present(id) && eq(method, CODEX_TURN_STARTED)) {
        p->codex_turn_id = json_object_new_string(id);
        if (p->cancel_requested) codex_interrupt(p);
        return;
    }
    if (!eq(id, str(p->codex_turn_id))) return;
    if (eq(method, CODEX_TURN_COMPLETED)) {
        const char *status = field(turn, KEY_STATUS);
        const char *error = field(get(turn, KEY_ERROR), KEY_MESSAGE);
        codex_clear_turn(p);
        if (p->phase == COMPACT) {
            bool confirmed = p->compact_confirmed && eq(status, CODEX_COMPLETED);
            if (confirmed && !p->codex_compact_usage) p->io.usage(p->io.context, AGENT_CONTEXT_UNKNOWN, p->compact_capacity);
            compact_done(p, confirmed, confirmed ? (p->codex_compact_usage ? NULL : "Codex did not report the compacted context size.") :
                         error_text(error, NULL, "Codex did not confirm compaction."));
        } else {
            done(p, eq(status, CODEX_INTERRUPTED));
            if (!eq(status, CODEX_COMPLETED) && !eq(status, CODEX_INTERRUPTED))
                control_error(p, false, error_text(error, NULL, "Codex turn failed."));
        }
    } else if (eq(method, CODEX_USAGE_UPDATED)) {
        Json *usage = get(params, CODEX_TOKEN_USAGE), *last = get(usage, CODEX_LAST_USAGE);
        uint64_t used, capacity;
        if (read_count(last, CODEX_TOTAL_TOKENS, &used) && read_count(usage, CODEX_CONTEXT_WINDOW, &capacity)) {
            p->io.usage(p->io.context, used, capacity);
            if (p->phase == COMPACT) p->codex_compact_usage = true;
        }
    } else if (eq(method, CODEX_MESSAGE_DELTA) && p->phase == TURN) {
        const char *item_id = field(params, CODEX_ITEM_ID);
        if (!present(item_id)) return;
        if (!eq(item_id, str(p->codex_text_id))) {
            json_object_put(p->codex_text_id);
            p->codex_text_id = json_object_new_string(item_id);
            p->streaming_text = false;
        }
        delta(p, field(params, CODEX_DELTA));
    } else if (eq(method, CODEX_ITEM_STARTED) || eq(method, CODEX_ITEM_COMPLETED)) {
        bool complete = eq(method, CODEX_ITEM_COMPLETED);
        Json *item = get(params, CODEX_ITEM);
        const char *kind = field(item, KEY_TYPE);
        if (eq(kind, CODEX_COMPACTION_ITEM) && complete) p->compact_confirmed = true;
        if (p->phase != TURN) return;
        if (eq(kind, CODEX_MESSAGE_ITEM) && complete) {
            if (!eq(field(item, KEY_ID), str(p->codex_text_id))) text(p, field(item, KEY_TEXT), false);
        } else codex_tool(p, item, kind, complete);
    }
}

static void codex_line(Agent_Protocol *p, Json *frame)
{
    Json *id = get(frame, KEY_ID), *result = get(frame, JSONRPC_KEY_RESULT);
    const char *method = field(frame, JSONRPC_KEY_METHOD);
    if (present(method)) {
        if (!id) codex_notification(p, method, get(frame, JSONRPC_KEY_PARAMS));
        else {
            // No implicit approval or credential forwarding for server requests.
            Json *reply = json_object_new_object(), *error = json_object_new_object();
            json_object_object_add(reply, KEY_ID, json_object_get(id));
            json_object_object_add(error, JSONRPC_KEY_CODE, json_object_new_int(CODEX_UNSUPPORTED_REQUEST));
            put_string(error, KEY_MESSAGE, "Clanker does not handle this Codex request");
            json_object_object_add(reply, KEY_ERROR, error);
            send_frame(p, reply);
        }
        return;
    }
    if (!json_object_is_type(id, json_type_int)) return;
    int64_t request = json_object_get_int64(id);
    const char *error = field(get(frame, KEY_ERROR), KEY_MESSAGE);
    if (p->codex_interrupt_id && request == p->codex_interrupt_id) {
        p->codex_interrupt_id = 0;
        if (!result) control_error(p, true, error_text(error, NULL, "Codex rejected the interrupt."));
        return;
    }
    if (request != p->request_id) return;
    if (p->phase == INITIALIZE && result) codex_open(p);
    else if (p->phase == OPEN_SESSION && result) {
        Json *thread_id = get(get(result, CODEX_THREAD), KEY_ID);
        const char *value = str(thread_id);
        if (!agent_protocol_valid_session(AGENT_PROVIDER_CODEX, value) ||
            (p->resume_id && !eq(value, p->resume_id)) || !p->io.session(p->io.context, value)) {
            fail(p, "Codex returned an invalid session ID");
            return;
        }
        p->session_id = json_object_get(thread_id);
        ready(p);
    } else if (p->phase == TURN && result && !p->codex_turn_id) {
        Json *turn_id = get(get(result, CODEX_TURN), KEY_ID);
        if (!present(str(turn_id))) fail(p, "Codex did not report a turn ID");
        else {
            p->codex_turn_id = json_object_get(turn_id);
            if (p->cancel_requested) codex_interrupt(p);
        }
    } else if (p->phase == COMPACT && !result) {
        codex_clear_turn(p);
        compact_done(p, false, error_text(error, NULL, "Codex rejected compaction."));
    } else if (p->phase != IDLE && !result) {
        fail(p, error_text(error, NULL, "Codex rejected the request."));
    }
}

bool agent_protocol_start(Agent_Protocol *p, const char *provider,
                          const char *model, const char *thinking,
                          const char *cwd, const char *resume_id, Agent_Mcp mcp, Agent_Protocol_IO io)
{
    if (p->backend || !io.send || !io.text || !io.ready || !io.done || !io.error || !io.usage ||
        !io.tool || !io.control_error || !io.session || !io.compacted || !io.steer_delivered ||
        !io.steer_removed) return false;
    unsigned backend = backend_id(provider);
    if (!valid_config(backend, model, thinking) || !valid_mcp(mcp) ||
        ((backend == AGY || backend == COPILOT || backend == CODEX) && !present(cwd)) ||
        (resume_id && !agent_protocol_valid_session(provider, resume_id))) return false;
    p->backend = backend;
    p->io = io;
    p->mcp = mcp;
    p->resume_id = resume_id;
    if (backend == CLAUDE || backend == PI) {
        if (backend == PI && resume_id) {
            p->phase = VERIFY_SESSION;
            return pi_query(p, PI_COMMAND_STATE);
        }
        p->phase = START_CONTEXT;
        return backend == PI ? pi_query(p, PI_COMMAND_SESSION_STATS) :
                               claude_control(p, CLAUDE_SUBTYPE_GET_CONTEXT_USAGE);
    }
    p->model = model;
    p->thinking = thinking;
    p->cwd = cwd;
    if (backend == CODEX) return codex_initialize(p);
    Json *params = json_object_new_object();
    json_object_object_add(params, ACP_KEY_PROTOCOL_VERSION, json_object_new_int(ACP_VERSION));
    json_object_object_add(params, ACP_KEY_CLIENT_CAPABILITIES, json_object_new_object());
    return acp_request(p, INITIALIZE, ACP_METHOD_INITIALIZE, params);
}

static bool send_prompt(Agent_Protocol *p, const char *prompt, unsigned phase)
{
    p->streaming_text = false;
    p->turn_has_text = false;
    p->denied_permission = false;
    if (p->backend == CODEX) return codex_prompt(p, prompt);
    if (p->backend == AGY || p->backend == COPILOT) {
        Json *params = session_params(p);
        Json *blocks = json_object_new_array();
        Json *block = json_object_new_object();
        put_string(block, KEY_TYPE, TYPE_TEXT);
        put_string(block, KEY_TEXT, prompt);
        json_object_array_add(blocks, block);
        json_object_object_add(params, ACP_KEY_PROMPT, blocks);
        return acp_request(p, phase, ACP_METHOD_PROMPT, params);
    }
    Json *frame = json_object_new_object();
    if (p->backend == CLAUDE) {
        claude_clear_usage(p);
        Json *message = json_object_new_object();
        put_string(frame, KEY_TYPE, CLAUDE_TYPE_USER);
        put_string(message, KEY_ROLE, ROLE_USER);
        put_string(message, KEY_CONTENT, prompt);
        json_object_object_add(frame, KEY_MESSAGE, message);
        json_object_object_add(frame, CLAUDE_KEY_PARENT_TOOL, NULL);
    } else {
        p->pi_initial_user = true;
        put_string(frame, KEY_TYPE, PI_TYPE_PROMPT);
        put_string(frame, KEY_MESSAGE, prompt);
    }
    p->phase = phase;
    return send_frame(p, frame);
}

bool agent_protocol_prompt(Agent_Protocol *p, const char *prompt)
{
    return p->phase == IDLE && prompt && send_prompt(p, prompt, TURN);
}

bool agent_protocol_can_compact(const Agent_Protocol *p)
{
    return p->backend == PI || p->backend == CLAUDE || p->backend == CODEX ||
           ((p->backend == AGY || p->backend == COPILOT) && p->acp_compact_available);
}

const char *agent_protocol_compact(Agent_Protocol *p, const char *instructions, uint64_t used, uint64_t capacity)
{
    if (p->phase != IDLE) return "The provider is not ready to compact.";
    if (!agent_protocol_can_compact(p)) return p->backend == AGY ? "AGY did not advertise live compaction." :
                                                            "Copilot did not advertise live compaction.";
    if (p->backend == AGY && present(instructions)) return "AGY /compact does not accept instructions.";
    if (p->backend == COPILOT && present(instructions)) return "Copilot /compact does not accept instructions.";
    if (p->backend == CODEX && present(instructions)) return "Codex /compact does not accept instructions.";
    p->compact_confirmed = false;
    p->compact_used = used;
    p->compact_capacity = capacity;
    bool sent;
    if (p->backend == CODEX) {
        p->codex_compact_usage = false;
        p->phase = COMPACT;
        sent = codex_send(p, CODEX_COMPACT, codex_thread_params(p), true);
    } else if (p->backend == PI) {
        char id[REQUEST_ID_TEXT_CAP];
        ++p->request_id;
        format_request_id(p, id);
        Json *frame = json_object_new_object();
        if (!frame) return "Could not allocate the compaction request.";
        put_string(frame, KEY_TYPE, PI_COMMAND_COMPACT);
        put_string(frame, KEY_ID, id);
        if (present(instructions)) put_string(frame, PI_KEY_COMPACT_INSTRUCTIONS, instructions);
        p->phase = COMPACT;
        sent = send_frame(p, frame);
    } else if (p->backend == CLAUDE && present(instructions)) {
        Aids_String_Builder command;
        aids_string_builder_init(&command);
        bool built = aids_string_builder_append(&command, AGENT_COMPACT_COMMAND " %s", instructions) == AIDS_OK &&
                     aids_string_builder_appendc(&command, '\0') == AIDS_OK;
        if (!built) {
            aids_string_builder_free(&command);
            return "Could not allocate the compaction request.";
        }
        sent = send_prompt(p, (const char *)command.items.items, COMPACT);
        aids_string_builder_free(&command);
    } else {
        sent = send_prompt(p, AGENT_COMPACT_COMMAND, COMPACT);
    }
    return sent ? NULL : "Could not send /compact to the provider.";
}

static bool pi_control(Agent_Protocol *p, const char *command)
{
    Json *frame = json_object_new_object();
    put_string(frame, KEY_TYPE, command);
    return send_frame(p, frame);
}

bool agent_protocol_can_steer(const Agent_Protocol *p)
{
    return p->backend == PI;
}

bool agent_protocol_steer(Agent_Protocol *p, const char *message, int64_t *request_id)
{
    if (p->phase != TURN || p->cancel_requested || !agent_protocol_can_steer(p) || !present(message)) return false;
    Json *frame = json_object_new_object();
    char id[REQUEST_ID_TEXT_CAP];
    *request_id = ++p->request_id;
    format_request_id(p, id);
    put_string(frame, KEY_TYPE, PI_COMMAND_STEER);
    put_string(frame, KEY_ID, id);
    put_string(frame, KEY_MESSAGE, message);
    return send_frame(p, frame);
}

bool agent_protocol_cancel(Agent_Protocol *p)
{
    if (p->phase != TURN || p->cancel_requested) return false;
    p->cancel_requested = true;
    if (p->backend == CODEX) return codex_interrupt(p);
    if (p->backend == PI) {
        // Pi may continue queued steering after abort unless the queue is cleared first.
        return pi_control(p, PI_COMMAND_CLEAR_QUEUE) && pi_control(p, PI_COMMAND_ABORT);
    }
    if (p->backend == AGY || p->backend == COPILOT) {
        Json *frame = acp_frame();
        put_string(frame, JSONRPC_KEY_METHOD, ACP_METHOD_CANCEL);
        json_object_object_add(frame, JSONRPC_KEY_PARAMS, session_params(p));
        return send_frame(p, frame);
    }
    return claude_control(p, CLAUDE_SUBTYPE_INTERRUPT);
}

/* Claude's result usage totals can span several model calls. The last main
 * assistant message reports the tokens for one context, including cached input. */
static void claude_record_usage(Agent_Protocol *p, Json *message)
{
    claude_clear_usage(p);
    Json *model = get(message, KEY_MODEL);
    Json *usage = get(message, KEY_USAGE);
    uint64_t input, output;
    if (!present(str(model)) || !read_count(usage, CLAUDE_KEY_INPUT_TOKENS, &input) ||
        !read_count(usage, CLAUDE_KEY_OUTPUT_TOKENS, &output) || UINT64_MAX - input < output) return;

    uint64_t used = input + output;
    const char *cache_keys[] = {CLAUDE_KEY_CACHE_READ_TOKENS, CLAUDE_KEY_CACHE_WRITE_TOKENS};
    for (size_t i = 0; i < sizeof cache_keys / sizeof *cache_keys; ++i) {
        if (get(usage, cache_keys[i])) {
            uint64_t count;
            if (!read_count(usage, cache_keys[i], &count) || UINT64_MAX - used < count) return;
            used += count;
        }
    }
    p->claude_model = json_object_get(model);
    p->claude_used = used;
}

static void claude_tool_start(Agent_Protocol *p, Json *block)
{
    tool(p, field(block, KEY_ID), field(block, KEY_NAME), AGENT_TOOL_RUNNING,
         get(block, CLAUDE_KEY_INPUT), NULL, NULL, NULL);
}

static void claude_content(Agent_Protocol *p, Json *content, bool assistant, Json *report)
{
    if (!json_object_is_type(content, json_type_array)) return;
    if (report) {
        size_t results = 0;
        for (size_t i = 0; i < json_object_array_length(content); ++i) {
            if (eq(field(json_object_array_get_idx(content, i), KEY_TYPE), CLAUDE_TOOL_RESULT)) ++results;
        }
        // Claude's top-level result is not keyed by tool call ID.
        if (results != 1) report = NULL;
    }
    for (size_t i = 0; i < json_object_array_length(content); ++i) {
        Json *block = json_object_array_get_idx(content, i);
        const char *type = field(block, KEY_TYPE);
        if (assistant && eq(type, CLAUDE_TOOL_USE)) claude_tool_start(p, block);
        else if (assistant && eq(type, TYPE_TEXT) && !p->streaming_text) text(p, field(block, KEY_TEXT), false);
        else if (!assistant && eq(type, CLAUDE_TOOL_RESULT)) {
            Agent_Tool_State state = json_object_get_boolean(get(block, CLAUDE_KEY_IS_ERROR)) ?
                                     AGENT_TOOL_FAILED : AGENT_TOOL_COMPLETE;
            tool(p, field(block, CLAUDE_KEY_TOOL_USE_ID), NULL, state, NULL, get(block, KEY_CONTENT), report, NULL);
        }
    }
}

static const char *claude_result_error(Json *frame)
{
    Json *errors = get(frame, CLAUDE_KEY_ERRORS);
    const char *first = json_object_is_type(errors, json_type_array)
                        ? str(json_object_array_get_idx(errors, 0)) : str(errors);
    return error_text(field(frame, CLAUDE_KEY_RESULT), first, "Claude request failed");
}

static void claude_context(Agent_Protocol *p, Json *frame, const char *type)
{
    if (eq(type, CLAUDE_TYPE_RESULT) && json_object_get_boolean(get(frame, CLAUDE_KEY_IS_ERROR))) {
        fail(p, claude_result_error(frame));
    } else if (eq(type, CLAUDE_TYPE_CONTROL_RESPONSE)) {
        Json *response = get(frame, CLAUDE_KEY_RESPONSE);
        char id[REQUEST_ID_TEXT_CAP];
        format_request_id(p, id);
        if (!eq(field(response, CLAUDE_KEY_REQUEST_ID), id)) return;
        bool success = eq(field(response, CLAUDE_KEY_SUBTYPE), CLAUDE_SUBTYPE_SUCCESS);
        Json *usage = success ? get(response, CLAUDE_KEY_RESPONSE) : NULL;
        uint64_t used, capacity;
        bool available = read_count(usage, CLAUDE_KEY_TOTAL_TOKENS, &used) &&
                         read_count(usage, CLAUDE_KEY_MAX_TOKENS, &capacity) && capacity;
        if (available) p->io.usage(p->io.context, used, capacity);
        if (p->phase == COMPACT_CONTEXT) {
            compact_done(p, true, available ? NULL : "Claude did not report the compacted context size.");
        } else if (available) ready(p);
        else fail(p, error_text(field(response, KEY_ERROR), NULL, "Claude did not report context usage."));
    }
}

static void claude_line(Agent_Protocol *p, Json *frame)
{
    const char *type = field(frame, KEY_TYPE);
    if (p->phase == START_CONTEXT || p->phase == COMPACT_CONTEXT) {
        claude_context(p, frame, type);
        return;
    }
    if (p->phase != TURN && p->phase != COMPACT) return;
    const char *subtype = field(frame, CLAUDE_KEY_SUBTYPE);
    if (eq(type, CLAUDE_TYPE_SYSTEM) && eq(subtype, CLAUDE_SUBTYPE_COMPACT_BOUNDARY)) {
        claude_clear_usage(p);
        p->io.usage(p->io.context, 0, 0);
        if (p->phase == COMPACT) p->compact_confirmed = true;
        return;
    }
    if (p->phase == COMPACT) {
        if (eq(type, CLAUDE_TYPE_RESULT)) {
            const char *result = field(frame, CLAUDE_KEY_RESULT);
            bool success = eq(subtype, CLAUDE_SUBTYPE_SUCCESS) &&
                           !json_object_get_boolean(get(frame, CLAUDE_KEY_IS_ERROR));
            if (success && p->compact_confirmed) {
                p->phase = COMPACT_CONTEXT;
                claude_control(p, CLAUDE_SUBTYPE_GET_CONTEXT_USAGE);
            } else if (!success) compact_done(p, false, claude_result_error(frame));
            else if (result && strncmp(result, CLAUDE_RESULT_ERROR_PREFIX, sizeof CLAUDE_RESULT_ERROR_PREFIX - 1) == 0)
                compact_done(p, false, result);
            else compact_done(p, false, "Claude did not confirm compaction.");
        }
        return;
    }
    if (eq(type, CLAUDE_TYPE_CONTROL_RESPONSE) && p->cancel_requested) {
        Json *response = get(frame, CLAUDE_KEY_RESPONSE);
        char id[REQUEST_ID_TEXT_CAP];
        format_request_id(p, id);
        if (eq(field(response, CLAUDE_KEY_REQUEST_ID), id) &&
            !eq(field(response, CLAUDE_KEY_SUBTYPE), CLAUDE_SUBTYPE_SUCCESS)) {
            control_error(p, true, error_text(field(response, KEY_ERROR), NULL, "Claude rejected the interrupt"));
        }
    } else if (eq(type, CLAUDE_TYPE_STREAM_EVENT)) {
        Json *event = get(frame, CLAUDE_KEY_EVENT);
        const char *event_type = field(event, KEY_TYPE);
        if (eq(event_type, CLAUDE_EVENT_MESSAGE_START)) p->streaming_text = false;
        if (eq(event_type, CLAUDE_EVENT_BLOCK_START)) {
            Json *block = get(event, CLAUDE_KEY_CONTENT_BLOCK);
            if (eq(field(block, KEY_TYPE), CLAUDE_TOOL_USE)) claude_tool_start(p, block);
        } else if (eq(event_type, CLAUDE_EVENT_BLOCK_DELTA)) {
            Json *update = get(event, CLAUDE_KEY_DELTA);
            if (eq(field(update, KEY_TYPE), CLAUDE_DELTA_TEXT)) delta(p, field(update, KEY_TEXT));
        }
    } else if (eq(type, CLAUDE_TYPE_ASSISTANT)) {
        Json *message = get(frame, KEY_MESSAGE);
        if (!get(frame, CLAUDE_KEY_PARENT_TOOL)) claude_record_usage(p, message);
        claude_content(p, get(message, KEY_CONTENT), true, NULL);
    } else if (eq(type, CLAUDE_TYPE_USER)) {
        claude_content(p, get(get(frame, KEY_MESSAGE), KEY_CONTENT), false, get(frame, CLAUDE_KEY_TOOL_USE_RESULT));
    } else if (eq(type, CLAUDE_TYPE_RESULT)) {
        const char *result = field(frame, CLAUDE_KEY_RESULT);
        const char *reason = field(frame, CLAUDE_KEY_TERMINAL_REASON);
        if (p->cancel_requested && (eq(reason, CLAUDE_ABORTED_STREAMING) || eq(reason, CLAUDE_ABORTED_TOOLS))) {
            done(p, true);
        } else if (json_object_get_boolean(get(frame, CLAUDE_KEY_IS_ERROR)) ||
            !eq(field(frame, CLAUDE_KEY_SUBTYPE), CLAUDE_SUBTYPE_SUCCESS)) {
            fail(p, claude_result_error(frame));
        } else {
            uint64_t capacity = 0;
            if (p->claude_model) {
                Json *model_usage = get(get(frame, CLAUDE_KEY_MODEL_USAGE), str(p->claude_model));
                read_count(model_usage, KEY_CONTEXT_WINDOW, &capacity);
            }
            p->io.usage(p->io.context, p->claude_used, capacity);
            if (!p->turn_has_text) text(p, result, false);
            done(p, false);
        }
    }
}

static const char *session_field(Json *obj, const char *key)
{
    Json *value = get(obj, key);
    const char *id = str(value);
    return id && strlen(id) == (size_t)json_object_get_string_len(value) ? id : NULL;
}

static void pi_finish_turn(Agent_Protocol *p, bool cancelled)
{
    // Publish the current context before the manager can schedule more work.
    p->phase = TURN_CONTEXT;
    p->stats_cancelled = cancelled;
    pi_query(p, PI_COMMAND_SESSION_STATS);
}

static void pi_line(Agent_Protocol *p, Json *frame)
{
    const char *type = field(frame, KEY_TYPE);
    if (p->phase == VERIFY_SESSION && eq(type, PI_TYPE_RESPONSE)) {
        char id[REQUEST_ID_TEXT_CAP];
        format_request_id(p, id);
        Json *data = get(frame, PI_KEY_DATA), *success = get(frame, PI_KEY_SUCCESS);
        if (!eq(field(frame, KEY_ID), id) || !eq(field(frame, KEY_COMMAND), PI_COMMAND_STATE) ||
            !json_object_is_type(success, json_type_boolean) || !json_object_get_boolean(success) ||
            !eq(session_field(data, PI_KEY_SESSION_ID), p->resume_id) ||
            !present(session_field(data, PI_KEY_SESSION_FILE))) {
            fail(p, "Pi did not open the saved session");
        } else {
            p->phase = START_CONTEXT;
            pi_query(p, PI_COMMAND_SESSION_STATS);
        }
        return;
    }
    if (eq(type, PI_TYPE_RESPONSE) && eq(field(frame, KEY_COMMAND), PI_COMMAND_SESSION_STATS)) {
        char id[REQUEST_ID_TEXT_CAP];
        format_request_id(p, id);
        if (eq(field(frame, KEY_ID), id)) {
            Json *usage = json_object_get_boolean(get(frame, PI_KEY_SUCCESS)) ?
                          get(get(frame, PI_KEY_DATA), PI_KEY_CONTEXT_USAGE) : NULL;
            if (p->phase == COMPACT_CONTEXT) {
                uint64_t used, capacity;
                if (!read_count(usage, PI_KEY_TOKENS, &used)) used = p->compact_used;
                if (read_count(usage, KEY_CONTEXT_WINDOW, &capacity) && capacity) {
                    p->io.usage(p->io.context, used, capacity);
                    compact_done(p, true, used == AGENT_CONTEXT_UNKNOWN ?
                                 "Pi did not report the compacted context size." : NULL);
                } else {
                    p->io.usage(p->io.context, 0, 0);
                    compact_done(p, true, "Pi did not report the compacted context size.");
                }
            } else {
                context_usage(p, usage, PI_KEY_TOKENS, KEY_CONTEXT_WINDOW);
                if (p->phase == START_CONTEXT) ready(p);
                else if (p->phase == TURN_CONTEXT) done(p, p->stats_cancelled);
            }
        }
        return;
    }
    const char *command = field(frame, KEY_COMMAND);
    if (p->phase == COMPACT && eq(type, PI_TYPE_RESPONSE) && eq(command, PI_COMMAND_COMPACT)) {
        char id[REQUEST_ID_TEXT_CAP];
        format_request_id(p, id);
        if (!eq(field(frame, KEY_ID), id)) return;
        if (!json_object_get_boolean(get(frame, PI_KEY_SUCCESS))) {
            compact_done(p, false, error_text(field(frame, KEY_ERROR), NULL, "Pi compaction failed."));
        } else {
            if (!read_count(get(frame, PI_KEY_DATA), PI_KEY_ESTIMATED_TOKENS_AFTER, &p->compact_used))
                p->compact_used = AGENT_CONTEXT_UNKNOWN;
            p->phase = COMPACT_CONTEXT;
            pi_query(p, PI_COMMAND_SESSION_STATS);
        }
        return;
    }
    if (eq(type, PI_TYPE_RESPONSE) && eq(command, PI_COMMAND_STEER)) {
        bool success = json_object_get_boolean(get(frame, PI_KEY_SUCCESS));
        if (!success || eq(field(get(frame, PI_KEY_DATA), PI_KEY_DISPOSITION), PI_DISPOSITION_HANDLED)) {
            const char *id = field(frame, KEY_ID);
            char *end;
            intmax_t request = id ? strtoimax(id, &end, 10) : 0;
            if (request > 0 && request <= INT64_MAX && !*end) p->io.steer_removed(p->io.context, (int64_t)request);
        }
        if (!success) control_error(p, false, error_text(field(frame, KEY_ERROR), NULL, "Pi rejected steering"));
        return;
    }
    if (eq(type, PI_TYPE_RESPONSE) && eq(command, PI_COMMAND_CLEAR_QUEUE)) {
        if (json_object_get_boolean(get(frame, PI_KEY_SUCCESS))) p->io.steer_removed(p->io.context, 0);
        else control_error(p, false, error_text(field(frame, KEY_ERROR), NULL, "Pi could not clear queued messages"));
        return;
    }
    if (eq(type, PI_TYPE_RESPONSE) && eq(command, PI_COMMAND_ABORT) && p->cancel_requested &&
        !json_object_get_boolean(get(frame, PI_KEY_SUCCESS))) {
        control_error(p, true, error_text(field(frame, KEY_ERROR), NULL, "Pi rejected the abort"));
    }
    if (p->phase != TURN) return;
    Json *message = get(frame, KEY_MESSAGE);
    if (eq(type, PI_TYPE_RESPONSE) && eq(command, PI_COMMAND_PROMPT)) {
        if (!json_object_get_boolean(get(frame, PI_KEY_SUCCESS)))
            fail(p, error_text(field(frame, KEY_ERROR), NULL, "Pi rejected the prompt"));
        else if (eq(field(get(frame, PI_KEY_DATA), PI_KEY_DISPOSITION), PI_DISPOSITION_HANDLED))
            pi_finish_turn(p, false);
    } else if (eq(type, PI_TYPE_MESSAGE_START)) {
        const char *role = field(message, KEY_ROLE);
        if (eq(role, ROLE_ASSISTANT)) p->streaming_text = false;
        else if (eq(role, ROLE_USER)) {
            if (p->pi_initial_user) p->pi_initial_user = false;
            else p->io.steer_delivered(p->io.context);
        }
    } else if (eq(type, PI_TYPE_MESSAGE_UPDATE)) {
        Json *update = get(frame, PI_KEY_EVENT);
        if (eq(field(update, KEY_TYPE), PI_DELTA_TEXT)) delta(p, field(update, PI_KEY_DELTA));
    } else if (eq(type, PI_TYPE_MESSAGE_END) && eq(field(message, KEY_ROLE), ROLE_ASSISTANT)) {
        json_object_put(p->pi_error);
        p->pi_error = NULL;
        if (eq(field(message, PI_KEY_STOP_REASON), PI_STOP_ERROR)) p->pi_error = json_object_get(message);
        else if (!p->streaming_text) snapshot(p, get(message, KEY_CONTENT));
        p->streaming_text = false;
    } else if (eq(type, PI_TOOL_START) || eq(type, PI_TOOL_UPDATE)) {
        tool(p, field(frame, KEY_TOOL_CALL_ID), field(frame, PI_KEY_TOOL_NAME), AGENT_TOOL_RUNNING,
             get(frame, KEY_ARGS), get(frame, PI_KEY_PARTIAL_RESULT), NULL, NULL);
    } else if (eq(type, PI_TOOL_END)) {
        Agent_Tool_State state = json_object_get_boolean(get(frame, PI_KEY_IS_ERROR)) ?
                                 AGENT_TOOL_FAILED : AGENT_TOOL_COMPLETE;
        tool(p, field(frame, KEY_TOOL_CALL_ID), field(frame, PI_KEY_TOOL_NAME), state,
             NULL, get(frame, PI_KEY_TOOL_RESULT), NULL, get(frame, PI_KEY_TOOL_DURATION));
    } else if (eq(type, PI_TYPE_AGENT_SETTLED)) {
        bool aborted = json_object_get_boolean(get(frame, PI_KEY_ABORTED));
        if (!aborted && p->pi_error)
            fail(p, error_text(field(p->pi_error, PI_KEY_ERROR_MESSAGE), NULL, "Pi turn failed"));
        else {
            json_object_put(p->pi_error);
            p->pi_error = NULL;
            pi_finish_turn(p, aborted);
        }
    }
}

static const char *config_current_value(Json *result, const char *id)
{
    Json *options = get(result, ACP_KEY_CONFIG_OPTIONS);
    if (!json_object_is_type(options, json_type_array)) return NULL;
    for (size_t i = 0; i < json_object_array_length(options); ++i) {
        Json *option = json_object_array_get_idx(options, i);
        if (eq(field(option, ACP_KEY_OPTION_ID), id)) return field(option, ACP_KEY_CURRENT_VALUE);
    }
    return NULL;
}

static void acp_server_request(Agent_Protocol *p, const char *method, Json *id)
{
    Json *reply = acp_frame();
    Json *body = json_object_new_object();
    json_object_object_add(reply, KEY_ID, json_object_get(id));
    if (eq(method, ACP_METHOD_PERMISSION)) {
        if (p->phase == TURN) p->denied_permission = true;
        Json *outcome = json_object_new_object();
        put_string(outcome, ACP_KEY_OUTCOME, ACP_OUTCOME_CANCELLED);
        json_object_object_add(body, ACP_KEY_OUTCOME, outcome);
        json_object_object_add(reply, JSONRPC_KEY_RESULT, body);
    } else {
        json_object_object_add(body, JSONRPC_KEY_CODE, json_object_new_int(JSONRPC_METHOD_NOT_FOUND));
        put_string(body, KEY_MESSAGE, "Method not supported");
        json_object_object_add(reply, KEY_ERROR, body);
    }
    send_frame(p, reply);
}

static void acp_commands(Agent_Protocol *p, Json *commands)
{
    if (!json_object_is_type(commands, json_type_array)) return;
    p->acp_compact_available = false;
    for (size_t i = 0; i < json_object_array_length(commands); ++i) {
        if (eq(field(json_object_array_get_idx(commands, i), KEY_NAME), ACP_COMMAND_COMPACT)) {
            p->acp_compact_available = true;
            break;
        }
    }
}

static void acp_line(Agent_Protocol *p, Json *frame)
{
    bool copilot = p->backend == COPILOT;
    if (!eq(field(frame, JSONRPC_KEY), JSONRPC_VERSION)) {
        fail(p, copilot ? "Invalid Copilot ACP frame" : "Invalid AGY ACP frame");
        return;
    }
    Json *id = NULL;
    bool has_id = json_object_object_get_ex(frame, KEY_ID, &id);
    const char *method = field(frame, JSONRPC_KEY_METHOD);
    if (method) {
        if (has_id) {
            acp_server_request(p, method, id);
        } else if (eq(method, ACP_METHOD_UPDATE)) {
            Json *params = get(frame, JSONRPC_KEY_PARAMS);
            if (!eq(field(params, ACP_KEY_SESSION_ID), str(p->session_id))) return;
            Json *update = get(params, ACP_KEY_UPDATE);
            const char *kind = field(update, ACP_KEY_SESSION_UPDATE);
            if (eq(kind, ACP_UPDATE_USAGE)) {
                if (p->phase == COMPACT) {
                    uint64_t used, size;
                    p->compact_confirmed = read_count(update, ACP_KEY_USED, &used) &&
                                           read_count(update, ACP_KEY_SIZE, &size) &&
                                           size == p->compact_capacity && used &&
                                           p->compact_used != AGENT_CONTEXT_UNKNOWN && used < p->compact_used;
                }
                context_usage(p, update, ACP_KEY_USED, ACP_KEY_SIZE);
            } else if (eq(kind, ACP_UPDATE_COMMANDS)) {
                acp_commands(p, get(update, ACP_KEY_AVAILABLE_COMMANDS));
            } else if (p->phase == TURN && (eq(kind, ACP_TOOL_CALL) || eq(kind, ACP_TOOL_UPDATE))) {
                const char *status = field(update, KEY_STATUS);
                Agent_Tool_State state = eq(status, TOOL_STATUS_COMPLETED) ? AGENT_TOOL_COMPLETE :
                                         eq(status, TOOL_STATUS_FAILED) ? AGENT_TOOL_FAILED : AGENT_TOOL_RUNNING;
                Json *name = first_field(update, KEY_NAME, ACP_KEY_TITLE);
                tool(p, field(update, KEY_TOOL_CALL_ID), str(name), state,
                     first_field(update, ACP_KEY_RAW_INPUT, KEY_ARGS),
                     get(update, ACP_KEY_RAW_OUTPUT), get(update, KEY_CONTENT), NULL);
            } else if (p->phase == TURN && eq(kind, ACP_UPDATE_MESSAGE_CHUNK)) {
                Json *content = get(update, KEY_CONTENT);
                if (eq(field(content, KEY_TYPE), TYPE_TEXT)) text(p, field(content, KEY_TEXT), true);
            }
        }
        return;
    }
    // One request is in flight at a time, so any other response is a protocol error.
    if (p->phase == IDLE || !json_object_is_type(id, json_type_int) ||
        json_object_get_int64(id) != p->request_id) {
        fail(p, copilot ? "Copilot sent a response with an unexpected id" : "AGY sent a response with an unexpected id");
        return;
    }
    Json *result = get(frame, JSONRPC_KEY_RESULT);
    Json *error = get(frame, KEY_ERROR);
    if (p->phase == COMPACT) {
        if (error) compact_done(p, false, error_text(field(error, KEY_MESSAGE), NULL, "Provider compaction failed."));
        else if (eq(field(result, ACP_KEY_STOP_REASON), ACP_STOP_END_TURN) && p->compact_confirmed)
            compact_done(p, true, NULL);
        else compact_done(p, false, "The provider did not confirm a reduction in context usage.");
        return;
    }
    if (error || !json_object_is_type(result, json_type_object)) {
        // Session setup errors can echo the original request, including its headers.
        const char *message = field(error, KEY_MESSAGE);
        const char *description = copilot ?
            (p->resume_id ? "Copilot session/load failed" : "Copilot session/new failed") :
            (p->resume_id ? "AGY session/resume failed" : "AGY session/new failed");
        if (copilot && eq(message, COPILOT_AUTH_REQUIRED)) fail(p, "Sign in with copilot login.");
        else if (copilot && p->phase == OPEN_SESSION && message && strstr(message, COPILOT_EFFORT_UNSUPPORTED))
            fail(p, "Select Default thinking for this Copilot model.");
        else fail(p, p->phase == OPEN_SESSION ? description :
                  error_text(message, NULL, "Invalid or failed ACP response"));
        return;
    }
    switch (p->phase) {
    case INITIALIZE: {
        Json *version = get(result, ACP_KEY_PROTOCOL_VERSION);
        if (!json_object_is_type(version, json_type_int) || json_object_get_int64(version) != ACP_VERSION) {
            fail(p, "The provider did not negotiate ACP version 1");
            break;
        }
        const char *method = ACP_METHOD_NEW_SESSION;
        if (p->resume_id) {
            method = copilot ? ACP_METHOD_LOAD_SESSION : ACP_METHOD_RESUME_SESSION;
            if (copilot && !json_object_get_boolean(get(get(result, ACP_KEY_AGENT_CAPABILITIES), ACP_KEY_LOAD_SESSION))) {
                fail(p, "Copilot did not advertise support for loading sessions");
                break;
            }
        }
        Json *servers = json_object_new_array();
        if (!mcp_append(servers, mcp_server(p->mcp, true))) {
            json_object_put(servers);
            fail(p, "Could not prepare ACP MCP registration");
            break;
        }
        Json *params = json_object_new_object();
        if (!mcp_add(params, MCP_KEY_SERVERS, servers) ||
            !mcp_add(params, ACP_KEY_CWD, json_object_new_string(p->cwd))) {
            json_object_put(params);
            fail(p, "Could not prepare ACP session parameters");
            break;
        }
        if (p->resume_id && !mcp_add(params, ACP_KEY_SESSION_ID, json_object_new_string(p->resume_id))) {
            json_object_put(params);
            fail(p, "Could not prepare ACP session resume");
            break;
        }
        acp_request(p, OPEN_SESSION, method, params);
        break;
    }
    case OPEN_SESSION: {
        Json *returned_id = get(result, ACP_KEY_SESSION_ID);
        // ACP session/load identifies the session in the request only.
        const char *id = copilot && p->resume_id && !returned_id ? p->resume_id : session_field(result, ACP_KEY_SESSION_ID);
        if (!agent_protocol_valid_session(backends[p->backend].provider, id) ||
            (p->resume_id && !eq(id, p->resume_id)) || !p->io.session(p->io.context, id)) {
            fail(p, copilot ? "Copilot returned a missing, invalid, or mismatched session ID" :
                              "AGY returned a missing, invalid, or mismatched session ID");
            break;
        }
        p->session_id = returned_id ? json_object_get(returned_id) : json_object_new_string(id);
        if (!p->session_id) fail(p, "Could not retain the ACP session ID");
        else if (copilot && p->resume_id && eq(p->thinking, AGENT_THINKING_DEFAULT) &&
                 config_current_value(result, COPILOT_CONFIG_REASONING_EFFORT)) {
            // Copilot restores the old effort when --effort is omitted. Reset it explicitly.
            acp_config(p, SET_THINKING, COPILOT_CONFIG_REASONING_EFFORT, AGENT_THINKING_DEFAULT);
        } else if (copilot) ready(p);
        else acp_config(p, SET_MODEL, ACP_CONFIG_MODEL, p->model);
        break;
    }
    case SET_MODEL:
        if (!eq(config_current_value(result, ACP_CONFIG_MODEL), p->model)) fail(p, "AGY did not apply the model");
        else acp_config(p, SET_THINKING, ACP_CONFIG_THINKING, p->thinking);
        break;
    case SET_THINKING:
        if (copilot && !present(config_current_value(result, COPILOT_CONFIG_REASONING_EFFORT)))
            fail(p, "Copilot did not reset the thinking level to Default.");
        else if (!copilot && !eq(config_current_value(result, ACP_CONFIG_THINKING), p->thinking))
            fail(p, "AGY did not apply the thinking level");
        else ready(p);
        break;
    case TURN: {
        const char *reason = field(result, ACP_KEY_STOP_REASON);
        if (!present(reason)) {
            fail(p, "The provider did not return a stop reason");
            break;
        }
        if (p->denied_permission) text(p, copilot ? "\n[Copilot requested permission; chat did not grant it.]" :
                                                   "\n[AGY requested permission; chat did not grant it.]", true);
        bool cancelled = eq(reason, ACP_OUTCOME_CANCELLED);
        if (!cancelled && !eq(reason, ACP_STOP_END_TURN)) {
            text(p, copilot ? "\n[Copilot stopped: " : "\n[AGY stopped: ", true);
            text(p, safe_error(p, reason), true);
            text(p, "]", true);
        }
        done(p, cancelled);
        break;
    }
    }
}

void agent_protocol_line(Agent_Protocol *p, const char *line, size_t length)
{
    if (!p->backend || p->phase == FAILED) return;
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
    if (!json_object_is_type(frame, json_type_object)) fail(p, "Backend returned invalid JSON object");
    else if (p->backend == CLAUDE) claude_line(p, frame);
    else if (p->backend == PI) pi_line(p, frame);
    else if (p->backend == CODEX) codex_line(p, frame);
    else acp_line(p, frame);
    json_object_put(frame);
}

void agent_protocol_free(Agent_Protocol *p)
{
    json_object_put(p->session_id);
    json_object_put(p->pi_error);
    claude_clear_usage(p);
    codex_clear_turn(p);
    *p = (Agent_Protocol){0};
}
