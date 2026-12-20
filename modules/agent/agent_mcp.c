#define _POSIX_C_SOURCE 200809L
#include "agent_mcp.h"

#include <limits.h>
#include <string.h>

#define RPC_VERSION "2.0"
#define RPC_JSONRPC "jsonrpc"
#define RPC_METHOD "method"
#define RPC_ID "id"
#define RPC_PARAMS "params"
#define RPC_RESULT "result"
#define RPC_ERROR "error"
#define RPC_CODE "code"
#define RPC_MESSAGE AGENT_MCP_MESSAGE_ARG
#define RPC_INITIALIZE "initialize"
#define RPC_INITIALIZED "notifications/initialized"
#define RPC_CANCELLED "notifications/cancelled"
#define RPC_PING "ping"
#define RPC_TOOLS_LIST "tools/list"
#define RPC_TOOLS_CALL "tools/call"
#define MCP_PROTOCOL "protocolVersion"
#define MCP_VERSION_2024_11_05 "2024-11-05"
#define MCP_VERSION_2025_03_26 "2025-03-26"
#define MCP_VERSION_2025_06_18 "2025-06-18"
#define MCP_VERSION_2025_11_25 "2025-11-25"
#define MCP_DEFAULT_VERSION MCP_VERSION_2025_11_25
#define MCP_CAPABILITIES "capabilities"
#define MCP_SERVER_INFO "serverInfo"
#define MCP_SERVER_VERSION_KEY "version"
#define MCP_SERVER_VERSION "1.0.0"
#define MCP_TOOLS "tools"
#define MCP_NAME "name"
#define MCP_ARGUMENTS "arguments"
#define MCP_CONTENT "content"
#define MCP_STRUCTURED "structuredContent"
#define MCP_IS_ERROR "isError"
#define MCP_TYPE "type"
#define MCP_TEXT "text"
#define MCP_LIST AGENT_MCP_LIST_TOOL
#define MCP_SEND AGENT_MCP_SEND_TOOL
#define MCP_CREATE AGENT_MCP_CREATE_TOOL
#define MCP_EDIT AGENT_MCP_EDIT_TOOL
#define MCP_ASK AGENT_MCP_ASK_TOOL
#define MCP_ATTACH AGENT_MCP_ATTACH_TOOL
#define MCP_PREVIEW AGENT_MCP_PREVIEW_TOOL
#define MCP_BG_START AGENT_MCP_BACKGROUND_START_TOOL
#define MCP_BG_LIST AGENT_MCP_BACKGROUND_LIST_TOOL
#define MCP_BG_STOP AGENT_MCP_BACKGROUND_STOP_TOOL
#define ARG_ARGV "argv"
#define ARG_TIMEOUT "timeout_seconds"
#define ARG_PATHS "paths"
#define ARG_PATH "path"
#define OUT_PRESENTED "presented"
#define ARG_QUESTIONS "questions"
#define ARG_QUESTION "question"
#define ARG_OPTIONS "options"
#define ARG_MULTIPLE "allowMultiple"
#define ARG_FREEFORM "allowFreeform"
#define MCP_DELETE AGENT_MCP_DELETE_TOOL
#define ARG_AGENT_ID AGENT_MCP_TARGET_ARG
#define ARG_HARNESS "harness"
#define ARG_PROVIDER "provider"
#define ARG_MODEL_ID "model_id"
#define ARG_THINKING "thinking"
#define ARG_REPLY_TO AGENT_MCP_REPLY_ARG
#define OUT_AGENTS "agents"
#define OUT_SELF "self_id"
#define OUT_PARENT "parent_id"
#define OUT_QUESTION "question_id"
#define OUT_WAITING "waiting_for_user"
#define OUT_INSTRUCTIONS "instructions"
#define MCP_QUESTION_GUIDANCE "If list_agents shows a parent_id for your agent, send questions to that parent " \
    "with send_message, then end the turn. Only user-created agents can use ask_user."
#define OUT_STATE "state"
#define OUT_MESSAGE_ID "message_id"
#define OUT_IDLE "idle"
#define OUT_ACTIVE "active"
#define OUT_STOPPED "stopped"
#define OUT_QUEUED "queued"
#define OUT_CREATED "created"
#define OUT_EDITED "edited"
#define OUT_DELETED "deleted"
#define SCHEMA_ID "{\"type\":\"integer\",\"minimum\":1,\"maximum\":4294967295}"
#define SCHEMA_TEXT "{\"type\":\"string\",\"minLength\":1}"
#define SCHEMA_TODO_STATUS "{\"enum\":[\"pending\",\"in_progress\",\"completed\",\"blocked\",\"cancelled\"]}"
#define SCHEMA_NULLABLE_ID "{\"anyOf\":[" SCHEMA_ID ",{\"type\":\"null\"}]}"
#define SCHEMA_TODO_FIELDS "\"" TODO_TITLE "\":" SCHEMA_TEXT ",\"" TODO_DESCRIPTION "\":{\"type\":\"string\"}," \
    "\"" TODO_ASSIGNED "\":" SCHEMA_NULLABLE_ID ",\"" TODO_STATUS "\":" SCHEMA_TODO_STATUS
#define SCHEMA_START "\"inputSchema\":{\"type\":\"object\",\"additionalProperties\":false,\"properties\":"
#define SCHEMA_AGENT_SETTINGS "\"" MCP_NAME "\":" SCHEMA_TEXT ",\"" ARG_HARNESS "\":{\"enum\":[\"" \
    AGENT_PROVIDER_CLAUDE "\",\"" AGENT_PROVIDER_PI "\",\"" AGENT_PROVIDER_AGY "\",\"" AGENT_PROVIDER_CODEX "\",\"" \
    AGENT_PROVIDER_COPILOT "\"]}," \
    "\"" ARG_PROVIDER "\":" SCHEMA_TEXT ",\"" ARG_MODEL_ID "\":" SCHEMA_TEXT ",\"" ARG_THINKING "\":" SCHEMA_TEXT
#define JSON_DEPTH 16
#define RPC_ID_MAX 128
#define SCHEMA_STR_(x) #x
#define SCHEMA_STR(x) SCHEMA_STR_(x)

typedef struct json_object Json;

static const char server_instructions[] =
    "Clanker provides shared project to-dos, parallel delegation, and per-agent background jobs.\n\n"
    "For multi-step work, call " TODO_LIST_TOOL " first and reuse a matching task or create one. "
    "Record blockers and mark work completed only after verification. Skip the tree for trivial requests.\n\n"
    "Parallelize independent work when it will save time. Use " MCP_LIST " to find available agents and " MCP_CREATE " if needed. "
    "Give each agent a separate subtask with a clear scope and send its to-do ID with " MCP_SEND ". Avoid overlapping edits. "
    "Keep working or end the turn without polling for replies; integrate and verify the results when they arrive.\n\n"
    "Use " MCP_BG_START " for long builds, test suites, and CI watches when you can continue working or end the turn. "
    "Clanker wakes the owning agent when the job finishes. Use " BACKGROUND_OUTPUT_TOOL " to check its outcome before reporting success.\n\n"
    MCP_QUESTION_GUIDANCE;

static const char tool_list[] = "{\"" MCP_TOOLS "\":["
    "{\"name\":\"" MCP_LIST "\",\"description\":\"List Clanker agents, including your own ID.\","
        SCHEMA_START "{}},\"annotations\":{\"readOnlyHint\":true}},"
    "{\"name\":\"" MCP_SEND "\",\"description\":\"Queue a message to another Clanker agent. "
        "When delegating, send the shared to-do ID and scope. Read assigned work with " TODO_GET_TOOL ". "
        "Use the received message ID as reply_to to link a reply. Does not wait for a reply.\","
        SCHEMA_START "{\"" ARG_AGENT_ID "\":" SCHEMA_ID ",\"" RPC_MESSAGE "\":" SCHEMA_TEXT ","
        "\"" ARG_REPLY_TO "\":" SCHEMA_ID "},\"required\":[\"" ARG_AGENT_ID "\",\"" RPC_MESSAGE "\"]}},"
    "{\"name\":\"" MCP_CREATE "\",\"description\":\"Launch a subagent for an independent part of the task. "
        "Split work into non-overlapping scopes, send each agent its to-do ID with " MCP_SEND ", and keep working without polling. "
        "For Pi, supply provider "
        "and its model_id, or use provider/model as the model_id.\","
        SCHEMA_START "{" SCHEMA_AGENT_SETTINGS "},\"required\":[\""
        MCP_NAME "\",\"" ARG_HARNESS "\",\"" ARG_MODEL_ID "\",\"" ARG_THINKING "\"]}},"
    "{\"name\":\"" MCP_EDIT "\",\"description\":\"Edit a Clanker agent. Omitted settings stay unchanged. "
        "Model and thinking changes reopen the existing conversation. Changing harness starts a fresh session. "
        "A restart requires an idle agent and discards queued messages.\","
        SCHEMA_START "{\"" ARG_AGENT_ID "\":" SCHEMA_ID "," SCHEMA_AGENT_SETTINGS "},"
        "\"required\":[\"" ARG_AGENT_ID "\"]}},"
    "{\"name\":\"" MCP_ATTACH "\",\"description\":\"Present one or more files as compact, expandable attachments. Prefer this for supporting files and deliverables.\","
        SCHEMA_START "{\"" ARG_PATHS "\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":" SCHEMA_STR(AGENT_ATTACHMENT_LIMIT) ","
        "\"items\":" SCHEMA_TEXT "}},\"required\":[\"" ARG_PATHS "\"]}},"
    "{\"name\":\"" MCP_PREVIEW "\",\"description\":\"Present a single file as a large inline preview. Prefer this when the visual content is an important part of the response.\","
        SCHEMA_START "{\"" ARG_PATH "\":" SCHEMA_TEXT "},\"required\":[\"" ARG_PATH "\"]}},"
    "{\"name\":\"" MCP_BG_START "\",\"description\":\"Start an executable in your workspace and return a job ID immediately. "
        "Use for long builds, test suites, and CI watches. Keep working or end the turn instead of polling. "
        "The job wakes only your agent after completion; check it with " BACKGROUND_OUTPUT_TOOL ". "
        "Pass the executable and arguments as argv; no shell is added. "
        "The default timeout is one hour.\","
        SCHEMA_START "{\"" ARG_ARGV "\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":" SCHEMA_STR(BACKGROUND_ARG_LIMIT) ","
        "\"items\":{\"type\":\"string\",\"maxLength\":" SCHEMA_STR(BACKGROUND_ARG_CAP) "}},"
        "\"" ARG_TIMEOUT "\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":" SCHEMA_STR(BACKGROUND_MAX_TIMEOUT) "}},"
        "\"required\":[\"" ARG_ARGV "\"]}},"
    "{\"name\":\"" MCP_BG_LIST "\",\"description\":\"List only your agent's background jobs and their status.\","
        SCHEMA_START "{}},\"annotations\":{\"readOnlyHint\":true}},"
    "{\"name\":\"" BACKGROUND_OUTPUT_TOOL "\",\"description\":\"Read the retained combined output and status of one of your jobs.\","
        SCHEMA_START "{\"" BACKGROUND_ID_KEY "\":" SCHEMA_ID "},\"required\":[\"" BACKGROUND_ID_KEY "\"]},"
        "\"annotations\":{\"readOnlyHint\":true}},"
    "{\"name\":\"" MCP_BG_STOP "\",\"description\":\"Cancel one of your background jobs.\","
        SCHEMA_START "{\"" BACKGROUND_ID_KEY "\":" SCHEMA_ID "},\"required\":[\"" BACKGROUND_ID_KEY "\"]},"
        "\"annotations\":{\"destructiveHint\":true}},"
    "{\"name\":\"" TODO_CREATE_TOOL "\",\"description\":\"Create a shared to-do for multi-step project work. "
        "Use " TODO_LIST_TOOL " first to avoid duplicates. Create independent subtasks for parallel work and send their IDs to the assigned agents.\","
        SCHEMA_START "{" SCHEMA_TODO_FIELDS ",\"" TODO_PARENT "\":" SCHEMA_ID "},\"required\":[\"" TODO_TITLE "\"]}},"
    "{\"name\":\"" TODO_LIST_TOOL "\",\"description\":\"Before starting multi-step work, check the shared project tree for an existing task. "
        "Filter by agent, status, direct parent or root. Null means unassigned or no parent.\","
        SCHEMA_START "{\"" TODO_ASSIGNED "\":" SCHEMA_NULLABLE_ID ",\"" TODO_STATUS "\":" SCHEMA_TODO_STATUS ","
        "\"" TODO_PARENT "\":" SCHEMA_NULLABLE_ID ",\"" TODO_ROOT "\":" SCHEMA_ID "}},\"annotations\":{\"readOnlyHint\":true}},"
    "{\"name\":\"" TODO_GET_TOOL "\",\"description\":\"Read a shared to-do by ID, including its description, ancestors, direct subtasks and leaf progress.\","
        SCHEMA_START "{\"" TODO_ID "\":" SCHEMA_ID "},\"required\":[\"" TODO_ID "\"]},\"annotations\":{\"readOnlyHint\":true}},"
    "{\"name\":\"" TODO_CLAIM_TOOL "\",\"description\":\"Atomically assign a pending, unassigned leaf to-do to yourself and set it in progress. "
        "Use this to pick up work. Proceed only if the claim succeeds.\","
        SCHEMA_START "{\"" TODO_ID "\":" SCHEMA_ID "},\"required\":[\"" TODO_ID "\"]}},"
    "{\"name\":\"" TODO_UPDATE_TOOL "\",\"description\":\"Update supplied fields on a shared project to-do. "
        "Record blockers and mark work completed only after verification. Set assigned_to to null to unassign it.\","
        SCHEMA_START "{\"" TODO_ID "\":" SCHEMA_ID "," SCHEMA_TODO_FIELDS "},\"required\":[\"" TODO_ID "\"]}},"
    "{\"name\":\"" TODO_DELETE_TOOL "\",\"description\":\"Delete a shared to-do. If it has subtasks, explicitly set recursive to true.\","
        SCHEMA_START "{\"" TODO_ID "\":" SCHEMA_ID ",\"" TODO_RECURSIVE "\":{\"type\":\"boolean\"}},\"required\":[\"" TODO_ID "\"]},"
        "\"annotations\":{\"destructiveHint\":true}},"
    "{\"name\":\"" MCP_ASK "\",\"description\":\"Ask the user in Clanker. Ends your turn until the user answers. " MCP_QUESTION_GUIDANCE "\","
        SCHEMA_START "{\"" ARG_QUESTIONS "\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":" SCHEMA_STR(AGENT_QUESTION_LIMIT) ","
        "\"items\":{\"type\":\"object\",\"additionalProperties\":false,\"properties\":{"
        "\"" ARG_QUESTION "\":" SCHEMA_TEXT ",\"" ARG_OPTIONS "\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":"
        SCHEMA_STR(AGENT_OPTION_LIMIT) ",\"items\":" SCHEMA_TEXT "},\"" ARG_MULTIPLE "\":{\"type\":\"boolean\"},"
        "\"" ARG_FREEFORM "\":{\"type\":\"boolean\"}},\"required\":[\"" ARG_QUESTION "\"]}}},"
        "\"required\":[\"" ARG_QUESTIONS "\"]}},"
    "{\"name\":\"" MCP_DELETE "\",\"description\":\"Stop and remove a Clanker agent and all its descendants, discarding their queued messages.\","
        SCHEMA_START "{\"" ARG_AGENT_ID "\":" SCHEMA_ID "},\"required\":[\"" ARG_AGENT_ID "\"]},"
        "\"annotations\":{\"destructiveHint\":true}}]}";

static Json *get(Json *obj, const char *key) {
    Json *value = NULL;
    json_object_object_get_ex(obj, key, &value);
    return value;
}

static const char *string(Json *value, size_t max) {
    if (!json_object_is_type(value, json_type_string)) return NULL;
    const char *text = json_object_get_string(value);
    size_t size = (size_t)json_object_get_string_len(value);
    return size && size <= max && !memchr(text, '\0', size) ? text : NULL;
}

static void put_string(Json *obj, const char *key, const char *text) {
    json_object_object_add(obj, key, json_object_new_string(text));
}

static void put_id(Json *obj, const char *key, uint32_t id) {
    json_object_object_add(obj, key, json_object_new_int64(id));
}

static bool copy_arg(Json *args, const char *key, char *dst, size_t cap) {
    const char *text = string(get(args, key), cap - 1);
    if (!text) return false;
    memcpy(dst, text, strlen(text) + 1);
    return true;
}

static bool qualify_model(Agent_Request *r, const char *provider, size_t n) {
    size_t model = strlen(r->model);
    if (n + 1 + model >= sizeof r->model) return false;
    memmove(r->model + n + 1, r->model, model + 1);
    memcpy(r->model, provider, n);
    r->model[n] = AGENT_PI_MODEL_SEPARATOR;
    return true;
}

static const char *native_model_provider(const char *harness) {
    if (strcmp(harness, AGENT_PROVIDER_CLAUDE) == 0) return AGENT_MODEL_PROVIDER_CLAUDE;
    if (strcmp(harness, AGENT_PROVIDER_AGY) == 0) return AGENT_MODEL_PROVIDER_AGY;
    if (strcmp(harness, AGENT_PROVIDER_CODEX) == 0) return AGENT_MODEL_PROVIDER_CODEX;
    if (strcmp(harness, AGENT_PROVIDER_COPILOT) == 0) return AGENT_MODEL_PROVIDER_COPILOT;
    return NULL;
}

static bool set_model_provider(Agent_Request *r, const char *provider) {
    const char *native = native_model_provider(r->provider);
    if (native) return strcmp(provider, native) == 0;
    if (strcmp(r->provider, AGENT_PROVIDER_PI) != 0) return false;
    size_t n = strlen(provider);
    if (strncmp(r->model, provider, n) == 0 && r->model[n] == AGENT_PI_MODEL_SEPARATOR) return true;
    return qualify_model(r, provider, n);
}

static bool read_creation(Json *args, size_t count, Agent_Request *r) {
    Json *value;
    bool has_provider = json_object_object_get_ex(args, ARG_PROVIDER, &value);
    if (count != (size_t)(4 + has_provider) || !copy_arg(args, MCP_NAME, r->name, sizeof r->name) ||
        !copy_arg(args, ARG_HARNESS, r->provider, sizeof r->provider) ||
        !copy_arg(args, ARG_MODEL_ID, r->model, sizeof r->model) ||
        !copy_arg(args, ARG_THINKING, r->thinking, sizeof r->thinking)) return false;
    if (!has_provider) return true;
    const char *provider = string(value, sizeof r->model - 1);
    return provider && !strchr(provider, AGENT_PI_MODEL_SEPARATOR) && set_model_provider(r, provider);
}

static bool read_edit(Json *args, size_t count, Agent_Request *r, const char **provider) {
    const struct { const char *key; char *dst; size_t cap; } fields[] = {
        {MCP_NAME, r->name, sizeof r->name}, {ARG_HARNESS, r->provider, sizeof r->provider},
        {ARG_MODEL_ID, r->model, sizeof r->model}, {ARG_THINKING, r->thinking, sizeof r->thinking},
    };
    size_t known = 1; // agent_id is already validated.
    Json *value;
    for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i) {
        if (!json_object_object_get_ex(args, fields[i].key, &value)) continue;
        if (!copy_arg(args, fields[i].key, fields[i].dst, fields[i].cap)) return false;
        ++known;
    }
    if (json_object_object_get_ex(args, ARG_PROVIDER, &value)) {
        *provider = string(value, sizeof r->model - 1);
        if (!*provider || strchr(*provider, AGENT_PI_MODEL_SEPARATOR)) return false;
        ++known;
    }
    return known == count;
}

static bool merge_edit(Agent_Request *r, const Agent_Summary *current, const char *provider) {
    r->compact_threshold = current->compact_threshold;
    r->auto_claim_todos = current->auto_claim_todos;
    const char *separator = strcmp(current->provider, AGENT_PROVIDER_PI) == 0 ?
        strchr(current->model, AGENT_PI_MODEL_SEPARATOR) : NULL;
    if (!r->name[0]) memcpy(r->name, current->name, sizeof r->name);
    if (!r->provider[0]) memcpy(r->provider, current->provider, sizeof r->provider);
    if (!r->thinking[0]) memcpy(r->thinking, current->thinking, sizeof r->thinking);
    bool pi = strcmp(r->provider, AGENT_PROVIDER_PI) == 0;
    if (!r->model[0]) {
        if (pi && separator && provider) {
            memcpy(r->model, separator + 1, strlen(separator + 1) + 1);
            return qualify_model(r, provider, strlen(provider));
        }
        memcpy(r->model, current->model, sizeof r->model);
    } else if (pi && separator && !provider && !strchr(r->model, AGENT_PI_MODEL_SEPARATOR)) {
        return qualify_model(r, current->model, (size_t)(separator - current->model));
    }
    return !provider || set_model_provider(r, provider);
}

static bool valid_message(const char *text) {
    if (!text || !text[strspn(text, " \t\r\n")]) return false;
    for (const unsigned char *c = (const unsigned char *)text; *c; ++c) {
        if ((*c < ' ' && *c != '\t' && *c != '\r' && *c != '\n') || *c == 127) return false;
    }
    return true;
}

static bool read_questions(Json *args, Agent_Question *q) {
    Json *questions = get(args, ARG_QUESTIONS);
    if (json_object_object_length(args) != 1 || !json_object_is_type(questions, json_type_array)) return false;
    size_t count = json_object_array_length(questions);
    if (!count || count > AGENT_QUESTION_LIMIT) return false;
    q->count = (uint32_t)count;
    for (size_t i = 0; i < count; ++i) {
        Json *entry = json_object_array_get_idx(questions, i), *value;
        Agent_Question_Item *item = &q->items[i];
        if (!json_object_is_type(entry, json_type_object) ||
            !copy_arg(entry, ARG_QUESTION, item->text, sizeof item->text) || !valid_message(item->text)) return false;
        size_t known = 1;
        if (json_object_object_get_ex(entry, ARG_OPTIONS, &value)) {
            if (!json_object_is_type(value, json_type_array)) return false;
            size_t options = json_object_array_length(value);
            if (!options || options > AGENT_OPTION_LIMIT) return false;
            item->count = (uint32_t)options;
            for (size_t j = 0; j < options; ++j) {
                const char *text = string(json_object_array_get_idx(value, j), sizeof item->options[j] - 1);
                if (!valid_message(text) || strpbrk(text, "\r\n\t")) return false;
                memcpy(item->options[j], text, strlen(text) + 1);
            }
            ++known;
        }
        item->freeform = !item->count;
        if (json_object_object_get_ex(entry, ARG_FREEFORM, &value)) {
            if (!json_object_is_type(value, json_type_boolean)) return false;
            item->freeform = json_object_get_boolean(value);
            ++known;
        }
        if (json_object_object_get_ex(entry, ARG_MULTIPLE, &value)) {
            if (!json_object_is_type(value, json_type_boolean)) return false;
            item->multiple = json_object_get_boolean(value);
            ++known;
        }
        if (known != (size_t)json_object_object_length(entry) || (!item->freeform && !item->count) ||
            (item->multiple && !item->count)) return false;
    }
    return true;
}

static uint32_t arg_id(Json *args, const char *key) {
    Json *v = get(args, key);
    if (!json_object_is_type(v, json_type_int)) return 0;
    int64_t n = json_object_get_int64(v);
    return n > 0 && n <= UINT32_MAX ? (uint32_t)n : 0;
}

static Json *envelope(Json *id, const char *key, Json *value) {
    Json *response = json_object_new_object();
    put_string(response, RPC_JSONRPC, RPC_VERSION);
    json_object_object_add(response, RPC_ID, json_object_get(id));
    json_object_object_add(response, key, value);
    return response;
}

static Json *rpc_error(Json *id, int code, const char *text) {
    Json *value = json_object_new_object();
    json_object_object_add(value, RPC_CODE, json_object_new_int(code));
    put_string(value, RPC_MESSAGE, text);
    return envelope(id, RPC_ERROR, value);
}

static Json *tool_result(Json *data, const char *error) {
    Json *result = json_object_new_object();
    Json *content = json_object_new_array();
    Json *item = json_object_new_object();
    put_string(item, MCP_TYPE, MCP_TEXT);
    put_string(item, MCP_TEXT, error ? error : json_object_to_json_string_ext(data, JSON_C_TO_STRING_PLAIN));
    json_object_array_add(content, item);
    json_object_object_add(result, MCP_CONTENT, content);
    if (error) {
        json_object_put(data);
        json_object_object_add(result, MCP_IS_ERROR, json_object_new_boolean(true));
    } else json_object_object_add(result, MCP_STRUCTURED, data);
    return result;
}

static const char *list_agents(Agent_Manager *manager, uint32_t caller, Json *data) {
    Agent_Reply reply;
    agent_mcp_list(manager, &reply);
    Json *list = json_object_new_array();
    for (size_t i = 0; i < reply.count; ++i) {
        const Agent_Summary *agent = &reply.agents[i];
        bool pi = strcmp(agent->provider, AGENT_PROVIDER_PI) == 0;
        const char *separator = pi ? strchr(agent->model, AGENT_PI_MODEL_SEPARATOR) : NULL;
        if (pi && (!separator || separator == agent->model || !separator[1])) {
            json_object_put(list);
            return "A Pi agent has an invalid model ID. Expected provider/model.";
        }
        Json *item = json_object_new_object();
        put_id(item, ARG_AGENT_ID, agent->id);
        if (agent->parent_id) put_id(item, OUT_PARENT, agent->parent_id);
        put_string(item, MCP_NAME, agent->name);
        put_string(item, ARG_HARNESS, agent->provider);
        if (separator) {
            json_object_object_add(item, ARG_PROVIDER, json_object_new_string_len(agent->model, (int)(separator - agent->model)));
        } else {
            const char *provider = native_model_provider(agent->provider);
            if (provider) put_string(item, ARG_PROVIDER, provider);
        }
        put_string(item, ARG_MODEL_ID, agent->model);
        put_string(item, ARG_THINKING, agent->thinking);
        put_string(item, OUT_STATE, agent->waiting ? OUT_WAITING :
                   !agent->running ? OUT_STOPPED : agent->busy ? OUT_ACTIVE : OUT_IDLE);
        json_object_array_add(list, item);
    }
    put_id(data, OUT_SELF, caller);
    json_object_object_add(data, OUT_AGENTS, list);
    return NULL;
}

static bool read_todo_fields(Json *args, Todo_Change *change, size_t *known) {
    Json *value;
    if (json_object_object_get_ex(args, TODO_TITLE, &value)) {
        if (!(change->title = string(value, TODO_TITLE_MAX))) return false;
        ++*known;
    }
    if (json_object_object_get_ex(args, TODO_DESCRIPTION, &value)) {
        if (!json_object_is_type(value, json_type_string)) return false;
        change->description = json_object_get_string(value);
        size_t bytes = (size_t)json_object_get_string_len(value);
        if (bytes > TODO_DESCRIPTION_MAX || strlen(change->description) != bytes) return false;
        ++*known;
    }
    if (json_object_object_get_ex(args, TODO_STATUS, &value)) {
        if (!todo_parse_status(string(value, 16), &change->status)) return false;
        change->set_status = true;
        ++*known;
    }
    if (json_object_object_get_ex(args, TODO_ASSIGNED, &value)) {
        change->assigned_to = arg_id(args, TODO_ASSIGNED);
        if (value && !change->assigned_to) return false;
        change->set_assignment = true;
        ++*known;
    }
    return true;
}

static bool read_todo_filter(Json *args, size_t count, Todo_Filter *filter) {
    Json *value;
    size_t known = 0;
    if (json_object_object_get_ex(args, TODO_ASSIGNED, &value)) {
        filter->assigned = true;
        filter->assigned_to = arg_id(args, TODO_ASSIGNED);
        if (value && !filter->assigned_to) return false;
        ++known;
    }
    if (json_object_object_get_ex(args, TODO_PARENT, &value)) {
        filter->parent = true;
        filter->parent_id = arg_id(args, TODO_PARENT);
        if (value && !filter->parent_id) return false;
        ++known;
    }
    if (json_object_object_get_ex(args, TODO_ROOT, &value)) {
        if (!(filter->root_id = arg_id(args, TODO_ROOT))) return false;
        ++known;
    }
    if (json_object_object_get_ex(args, TODO_STATUS, &value)) {
        if (!todo_parse_status(string(value, 16), &filter->status)) return false;
        filter->has_status = true;
        ++known;
    }
    return known == count;
}

/* Bad tool arguments return Invalid params, not a result from a partial action. */
static Json *call_tool(Agent_Manager *manager, uint32_t caller, Json *id, Json *params) {
    const char *name = string(get(params, MCP_NAME), 32);
    Json *args = get(params, MCP_ARGUMENTS), *value;
    if (!name || (json_object_object_get_ex(params, MCP_ARGUMENTS, &value) &&
                  !json_object_is_type(args, json_type_object))) goto invalid;
    size_t count = args ? json_object_object_length(args) : 0;
    const char *error = NULL;
    Json *data;
    Agent_Summary self;
    bool read_only = !strcmp(name, MCP_LIST) || !strcmp(name, MCP_BG_LIST) || !strcmp(name, BACKGROUND_OUTPUT_TOOL) ||
                     !strcmp(name, TODO_GET_TOOL) || !strcmp(name, TODO_LIST_TOOL);
    if (!read_only && agent_mcp_get(manager, caller, &self) && self.waiting) {
        return envelope(id, RPC_RESULT, tool_result(NULL, AGENT_STATUS_QUESTION));
    }
    if (strcmp(name, MCP_LIST) == 0) {
        if (count) goto invalid;
        data = json_object_new_object();
        error = list_agents(manager, caller, data);
    } else if (strcmp(name, MCP_SEND) == 0) {
        const char *message = string(get(args, RPC_MESSAGE), AGENT_MESSAGE_CAP - 1);
        uint32_t target = arg_id(args, ARG_AGENT_ID), reply = arg_id(args, ARG_REPLY_TO), serial = 0;
        bool has_reply = json_object_object_get_ex(args, ARG_REPLY_TO, &value);
        if (!valid_message(message) || !target || count != (size_t)(2 + has_reply) || (has_reply && !reply)) goto invalid;
        error = agent_mcp_send(manager, caller, target, message, reply, &serial);
        data = json_object_new_object();
        put_id(data, OUT_MESSAGE_ID, serial);
        put_string(data, OUT_STATE, OUT_QUEUED);
    } else if (strcmp(name, MCP_CREATE) == 0) {
        Agent_Request r = {.compact_threshold = AGENT_AUTO_COMPACT_DEFAULT};
        if (!read_creation(args, count, &r)) goto invalid;
        uint32_t created = 0;
        error = agent_mcp_create(manager, caller, &r, &created);
        data = json_object_new_object();
        put_id(data, ARG_AGENT_ID, created);
        put_string(data, OUT_STATE, OUT_CREATED);
    } else if (strcmp(name, MCP_EDIT) == 0) {
        Agent_Request r = {.id = arg_id(args, ARG_AGENT_ID)};
        const char *provider = NULL;
        if (!r.id || !read_edit(args, count, &r, &provider)) goto invalid;
        Agent_Summary current;
        if (!agent_mcp_get(manager, r.id, &current)) error = "Unknown agent";
        else if (!merge_edit(&r, &current, provider)) goto invalid;
        else error = agent_mcp_edit(manager, &r);
        data = json_object_new_object();
        put_id(data, ARG_AGENT_ID, r.id);
        put_string(data, OUT_STATE, OUT_EDITED);
    } else if (strcmp(name, MCP_ATTACH) == 0 || strcmp(name, MCP_PREVIEW) == 0) {
        bool preview = strcmp(name, MCP_PREVIEW) == 0;
        Json *files = get(args, preview ? ARG_PATH : ARG_PATHS);
        if (count != 1 || (!preview && !json_object_is_type(files, json_type_array))) goto invalid;
        size_t length = preview ? 1 : json_object_array_length(files);
        if (!length || length > AGENT_ATTACHMENT_LIMIT) goto invalid;
        const char *paths[AGENT_ATTACHMENT_LIMIT];
        for (size_t i = 0; i < length; ++i) {
            paths[i] = string(preview ? files : json_object_array_get_idx(files, i), PATH_MAX - 1);
            if (!paths[i] || !*paths[i]) goto invalid;
        }
        error = agent_mcp_present_files(manager, caller, preview, paths, length);
        data = json_object_new_object();
        put_string(data, OUT_STATE, OUT_PRESENTED);
    } else if (!strcmp(name, MCP_BG_START)) {
        Json *array = get(args, ARG_ARGV);
        bool has_timeout = json_object_object_get_ex(args, ARG_TIMEOUT, &value);
        uint32_t timeout = has_timeout ? arg_id(args, ARG_TIMEOUT) : BACKGROUND_DEFAULT_TIMEOUT;
        if (count != (size_t)(1 + has_timeout) || !timeout || timeout > BACKGROUND_MAX_TIMEOUT ||
            !json_object_is_type(array, json_type_array)) goto invalid;
        size_t length = json_object_array_length(array);
        if (!length || length > BACKGROUND_ARG_LIMIT) goto invalid;
        char *argv[BACKGROUND_ARG_LIMIT + 1] = {0};
        for (size_t i = 0; i < length; ++i) {
            Json *arg = json_object_array_get_idx(array, i);
            if (!json_object_is_type(arg, json_type_string)) goto invalid;
            const char *text = json_object_get_string(arg);
            size_t bytes = (size_t)json_object_get_string_len(arg);
            if (bytes > BACKGROUND_ARG_CAP || memchr(text, '\0', bytes) || (!i && !valid_message(text))) goto invalid;
            argv[i] = (char *)text;
        }
        const char *cwd;
        Background_Pool *pool = agent_mcp_background(manager, caller, &cwd);
        data = json_object_new_object();
        error = pool ? background_start(pool, cwd, argv, timeout, data) : "Unknown agent";
    } else if (!strcmp(name, MCP_BG_LIST) || !strcmp(name, BACKGROUND_OUTPUT_TOOL) || !strcmp(name, MCP_BG_STOP)) {
        bool list = !strcmp(name, MCP_BG_LIST);
        uint32_t job_id = arg_id(args, BACKGROUND_ID_KEY);
        if (list ? count != 0 : count != 1 || !job_id) goto invalid;
        const char *cwd;
        Background_Pool *pool = agent_mcp_background(manager, caller, &cwd);
        data = json_object_new_object();
        if (!pool) error = "Unknown agent";
        else if (list) background_list(pool, data);
        else error = background_get(pool, job_id, !strcmp(name, MCP_BG_STOP), data);
    } else if (!strcmp(name, TODO_LIST_TOOL)) {
        Todo_Filter filter = {0};
        if (!read_todo_filter(args, count, &filter)) goto invalid;
        const Todo_Tree *tree = agent_mcp_todos(manager);
        const Todo *root = todo_find(tree, filter.root_id);
        if ((filter.root_id && (!root || root->parent_id)) || (filter.parent_id && !todo_find(tree, filter.parent_id))) {
            data = NULL;
            error = "To-do not found in this project.";
        } else data = todo_list(tree, filter);
    } else if (!strcmp(name, TODO_GET_TOOL)) {
        uint32_t task_id = arg_id(args, TODO_ID);
        if (count != 1 || !task_id) goto invalid;
        const Todo_Tree *tree = agent_mcp_todos(manager);
        const Todo *task = todo_find(tree, task_id);
        data = task ? todo_json(tree, task, true) : NULL;
        if (!task) error = "To-do not found in this project.";
    } else if (!strcmp(name, TODO_CLAIM_TOOL)) {
        uint32_t task_id = arg_id(args, TODO_ID);
        if (count != 1 || !task_id) goto invalid;
        error = agent_mcp_todo_claim(manager, caller, task_id);
        const Todo_Tree *tree = agent_mcp_todos(manager);
        data = error ? NULL : todo_json(tree, todo_find(tree, task_id), true);
    } else if (!strcmp(name, TODO_CREATE_TOOL) || !strcmp(name, TODO_UPDATE_TOOL) || !strcmp(name, TODO_DELETE_TOOL)) {
        Todo_Change change = {.created_by = caller};
        size_t known;
        if (!strcmp(name, TODO_CREATE_TOOL)) {
            change.op = TODO_CREATE;
            known = 0;
            if (json_object_object_get_ex(args, TODO_PARENT, &value)) {
                if (!(change.parent_id = arg_id(args, TODO_PARENT))) goto invalid;
                ++known;
            }
            if (!read_todo_fields(args, &change, &known) || !change.title || count != known) goto invalid;
        } else {
            if (!(change.id = arg_id(args, TODO_ID))) goto invalid;
            known = 1;
            if (!strcmp(name, TODO_UPDATE_TOOL)) {
                change.op = TODO_UPDATE;
                if (!read_todo_fields(args, &change, &known) || count != known || count < 2) goto invalid;
            } else {
                change.op = TODO_DELETE;
                if (json_object_object_get_ex(args, TODO_RECURSIVE, &value)) {
                    if (!json_object_is_type(value, json_type_boolean)) goto invalid;
                    change.recursive = json_object_get_boolean(value);
                    ++known;
                }
                if (count != known) goto invalid;
            }
        }
        uint32_t task_id;
        error = agent_mcp_todo_change(manager, &change, &task_id);
        if (error) data = NULL;
        else if (change.op == TODO_DELETE) {
            data = json_object_new_object();
            put_id(data, TODO_ID, task_id);
            put_string(data, OUT_STATE, OUT_DELETED);
        } else {
            const Todo_Tree *tree = agent_mcp_todos(manager);
            const Todo *task = todo_find(tree, task_id);
            data = todo_json(tree, task, false);
            put_string(data, TODO_DESCRIPTION, task->description);
        }
    } else if (strcmp(name, MCP_ASK) == 0) {
        Agent_Question question = {0};
        if (!args || !read_questions(args, &question)) goto invalid;
        error = agent_mcp_ask(manager, caller, &question);
        data = json_object_new_object();
        put_id(data, OUT_QUESTION, question.id);
        put_string(data, OUT_STATE, OUT_WAITING);
    } else if (strcmp(name, MCP_DELETE) == 0) {
        uint32_t target = arg_id(args, ARG_AGENT_ID);
        if (!target || count != 1) goto invalid;
        error = agent_mcp_delete(manager, target);
        data = json_object_new_object();
        put_id(data, ARG_AGENT_ID, target);
        put_string(data, OUT_STATE, OUT_DELETED);
    } else goto invalid;
    return envelope(id, RPC_RESULT, tool_result(data, error));

invalid:
    return rpc_error(id, -32602, "Invalid tool name or arguments");
}

bool agent_mcp_supports_version(const char *text, size_t length) {
    static const char *const supported[] = {
        MCP_VERSION_2024_11_05, MCP_VERSION_2025_03_26, MCP_VERSION_2025_06_18, MCP_VERSION_2025_11_25,
    };
    for (size_t i = 0; i < sizeof supported / sizeof *supported; ++i) {
        if (strlen(supported[i]) == length && memcmp(text, supported[i], length) == 0) return true;
    }
    return false;
}

static Json *initialize(Json *params) {
    const char *requested = string(get(params, MCP_PROTOCOL), 32);
    if (!requested) return NULL;
    const char *version = agent_mcp_supports_version(requested, strlen(requested)) ? requested : MCP_DEFAULT_VERSION;
    Json *value = json_object_new_object(), *rules = json_object_new_object(), *info = json_object_new_object();
    put_string(value, MCP_PROTOCOL, version);
    put_string(value, OUT_INSTRUCTIONS, server_instructions);
    put_string(info, MCP_NAME, AGENT_MCP_NAME);
    put_string(info, MCP_SERVER_VERSION_KEY, MCP_SERVER_VERSION);
    json_object_object_add(rules, MCP_TOOLS, json_object_new_object());
    json_object_object_add(value, MCP_CAPABILITIES, rules);
    json_object_object_add(value, MCP_SERVER_INFO, info);
    return value;
}

int agent_mcp_dispatch(void *manager, const char *authorization, const char *body,
                       size_t length, Json **response) {
    uint32_t caller = agent_mcp_authenticate(manager, authorization);
    if (!caller) return 401;
    struct json_tokener *parser = json_tokener_new_ex(JSON_DEPTH);
    if (!parser) return 500;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    Json *frame = json_tokener_parse_ex(parser, body, (int)length);
    bool parsed = json_tokener_get_error(parser) == json_tokener_success &&
                  json_tokener_get_parse_end(parser) == length;
    json_tokener_free(parser);
    Json *id = NULL, *params = NULL;
    bool has_id = json_object_object_get_ex(frame, RPC_ID, &id);
    const char *method = string(get(frame, RPC_METHOD), 64);
    const char *rpc = string(get(frame, RPC_JSONRPC), 3);
    if (!parsed) *response = rpc_error(NULL, -32700, "Parse error");
    else if (!method || !rpc || strcmp(rpc, RPC_VERSION) ||
             (has_id && !json_object_is_type(id, json_type_int) && !string(id, RPC_ID_MAX))) {
        *response = rpc_error(NULL, -32600, "Invalid request");
    } else if (json_object_object_get_ex(frame, RPC_PARAMS, &params) &&
               !json_object_is_type(params, json_type_object)) {
        *response = rpc_error(id, -32602, "Invalid params");
    } else if (!has_id) {
        // Never execute tool calls sent as notifications.
        int status = strcmp(method, RPC_INITIALIZED) == 0 || strcmp(method, RPC_CANCELLED) == 0 ? 202 : 400;
        json_object_put(frame);
        return status;
    } else if (strcmp(method, RPC_TOOLS_CALL) == 0) {
        *response = call_tool(manager, caller, id, params);
    } else if (strcmp(method, RPC_INITIALIZE) == 0) {
        Json *result = initialize(params);
        *response = result ? envelope(id, RPC_RESULT, result) : rpc_error(id, -32602, "Invalid protocol version");
    } else if (strcmp(method, RPC_PING) == 0 || strcmp(method, RPC_TOOLS_LIST) == 0) {
        Json *result = strcmp(method, RPC_PING) == 0 ? json_object_new_object() : json_tokener_parse(tool_list);
        *response = envelope(id, RPC_RESULT, result);
    } else *response = rpc_error(id, -32601, "Method not found");
    json_object_put(frame);
    return 200;
}
