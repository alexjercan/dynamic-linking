#define _POSIX_C_SOURCE 200809L
#include "agent_mcp.h"

#include <limits.h>
#include <stdarg.h>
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
#define RPC_ROOTS_CHANGED "notifications/roots/list_changed"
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
#define MCP_BG_DELETE AGENT_MCP_BACKGROUND_DELETE_TOOL
#define MCP_LIST_PROJECTS AGENT_MCP_LIST_PROJECTS_TOOL
#define MCP_OPEN_PROJECT AGENT_MCP_OPEN_PROJECT_TOOL
#define MCP_CLOSE_PROJECT AGENT_MCP_CLOSE_PROJECT_TOOL
#define MCP_ANSWER AGENT_MCP_ANSWER_TOOL
#define MCP_CHECK AGENT_MCP_CHECK_TOOL
#define ARG_PROMPT "prompt"
#define OUT_SUMMARY "summary"
#define OUT_OLD_STATE "old_state"
#define OUT_NEW_STATE "new_state"
#define ARG_PROJECT_ID AGENT_MCP_PROJECT_ARG
#define ARG_STOP_RUNNING "stop_running"
#define ARG_AUTO_CLAIM "auto_claim_todos"
#define ARG_QUESTION_ID "question_id"
#define ARG_ANSWERS "answers"
#define ARG_SELECTED "selected"
#define ARG_TEXT "text"
#define OUT_PROJECTS "projects"
#define OUT_AVAILABLE "available"
#define OUT_STATUS "status"
#define OUT_SHORTENED "shortened"
#define OUT_WORKING "working"
#define OUT_WAITING_BACKGROUND "waiting_background"
#define OUT_BLOCKED "blocked"
#define OUT_OPENED "opened"
#define OUT_ALREADY_OPEN "already_open"
#define OUT_CLOSED "closed"
#define OUT_ANSWERED "answered"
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
#define ARG_INITIAL_PROMPT "initial_prompt"
#define ARG_REPLY_TO AGENT_MCP_REPLY_ARG
#define OUT_AGENTS "agents"
#define OUT_SKILLS "skills"
#define OUT_PLAYBOOK "playbook"
#define OUT_DESCRIPTION "description"
#define OUT_SELF "self_id"
#define OUT_PARENT "parent_id"
#define OUT_QUESTION ARG_QUESTION_ID
#define OUT_AWAY "away"
#define OUT_AWAY_REASON "away_reason"
#define OUT_AWAY_UNTIL "away_until"
#define OUT_WAITING "waiting_for_user"
#define OUT_INSTRUCTIONS "instructions"
#define ARGUMENT_ERROR_CAP 192
#define LISTED_QUESTION_CAP 256 // Bytes of a question in the project list.
#define LISTED_OPTION_CAP 96
#define QUESTION_ALLOCATION_FAILED "Could not allocate the question."
#define QUESTION_HINT "Keep each option short: the chat shows at most three rows of it. "
#define MCP_QUESTION_GUIDANCE "If list_agents shows a parent_id for your agent, send questions to that parent " \
    "with send_message, then end the turn. Only agents without a parent_id can use ask_user."
#define OUT_STATE "state"
#define OUT_MESSAGE_ID "message_id"
#define OUT_IDLE "idle"
#define OUT_ACTIVE "active"
#define OUT_STOPPED "stopped"
#define OUT_QUEUED "queued"
#define OUT_CREATED "created"
#define OUT_EDITED "edited"
#define OUT_DELETED "deleted"
#define SCHEMA_INPUT "inputSchema"
#define SCHEMA_DESCRIPTION "description"
#define SCHEMA_PROPERTIES "properties"
#define SCHEMA_ADDITIONAL "additionalProperties"
#define SCHEMA_REQUIRED "required"
#define SCHEMA_ITEMS "items"
#define SCHEMA_MIN_ITEMS "minItems"
#define SCHEMA_MAX_ITEMS "maxItems"
#define SCHEMA_MIN_LENGTH "minLength"
#define SCHEMA_MAX_LENGTH "maxLength"
#define SCHEMA_MINIMUM "minimum"
#define SCHEMA_MAXIMUM "maximum"
#define SCHEMA_ENUM "enum"
#define SCHEMA_ANY_OF "anyOf"
#define SCHEMA_ANNOTATIONS "annotations"
#define SCHEMA_READ_ONLY "readOnlyHint"
#define SCHEMA_DESTRUCTIVE "destructiveHint"
#define SCHEMA_OBJECT "object"
#define SCHEMA_ARRAY "array"
#define SCHEMA_INTEGER "integer"
#define SCHEMA_STRING "string"
#define SCHEMA_BOOLEAN "boolean"
#define SCHEMA_NULL "null"
#define JSON_DEPTH 16
#define INVALID_PI_MODEL "A Pi agent has an invalid model ID. Expected provider/model."
#define RPC_ID_MAX 128

typedef struct json_object Json;

#define SERVER_INSTRUCTIONS(find_agents) \
    "Clanker provides shared project to-dos, parallel delegation, and per-agent background jobs.\n\n" \
    "Call " AGENT_MCP_LIST_SKILLS_TOOL " to read playbooks attached to your agent.\n\n" \
    "For multi-step work, call " TODO_LIST_TOOL " first and reuse a matching task or create one. " \
    "Record blockers and mark work completed only after verification. Skip the tree for trivial requests.\n\n" \
    "Parallelize independent work when it will save time. " find_agents " " \
    "Give each agent a separate subtask with a clear scope and send its to-do ID with " MCP_SEND ". Avoid overlapping edits. " \
    "Keep working or end the turn without polling for replies; integrate and verify the results when they arrive.\n\n" \
    "Use " MCP_BG_START " for long builds, test suites, and CI watches when you can continue working or end the turn. " \
    "Clanker wakes the owning agent when the job finishes. Use " BACKGROUND_OUTPUT_TOOL " to check its outcome before reporting success.\n\n" \
    MCP_QUESTION_GUIDANCE

static const char server_instructions[] = SERVER_INSTRUCTIONS(
    "Use " MCP_LIST " to find available agents and " MCP_CREATE " if needed.");
static const char office_instructions[] = SERVER_INSTRUCTIONS(
    "Use " MCP_LIST " to find available agents.") "\n\n"
    "You work in an office. The user sees each agent as an employee in one room, and only the user hires and fires. "
    "Do not start subagents, also not with the tools of your own harness. Give work to the employees that exist.\n\n"
    "You can use " MCP_SEND " only with your parent, your children, and agents that have the same parent_id as you. "
    "Pass other requests through your parent.";

static const char overseer_instructions[] =
    "Clanker lets you manage all of the user's projects and the agents in them. You have no project of your own.\n\n"
    "Call " AGENT_MCP_LIST_SKILLS_TOOL " to read playbooks attached to your agent.\n\n"
    "Call " MCP_LIST_PROJECTS " to see the open projects, their agents, and what each agent does. "
    "Agent IDs are unique only within a project, so the other tools need both IDs.\n\n"
    "Give work to an agent with " MCP_SEND ". The agent cannot message you, and it cannot see your chat. "
    "You get a project update when it ends its work, asks a question, or fails.\n\n"
    "Project updates come from all projects, also for work that you did not start. "
    "Act only if an update is related to what you do for the user. Otherwise, end your turn without a tool call.\n\n"
    "To learn what an agent did or why it is stuck, call " MCP_CHECK ". It asks a temporary copy of the agent, "
    "so it never interrupts the agent.\n\n"
    "An agent in state " OUT_BLOCKED " waits for an answer to its question. Ask the user with " MCP_ASK
    " unless they already decided, then send the answer with " MCP_ANSWER ".\n\n"
    "Agents in a project do the work there. Do not poll for progress; end your turn and wait for an update.";

typedef enum {
    FIELD_ID, FIELD_NULLABLE_ID, FIELD_TEXT, FIELD_STRING, FIELD_BOOL, FIELD_HARNESS,
    FIELD_TODO_TITLE, FIELD_TODO_STATUS, FIELD_PATHS, FIELD_ARGV, FIELD_ARGUMENT, FIELD_TIMEOUT,
    FIELD_QUESTIONS, FIELD_QUESTION, FIELD_OPTIONS, FIELD_ANSWERS, FIELD_ANSWER,
} Field_Type;

typedef struct {
    const char *name;
    Field_Type type;
    bool required;
} Tool_Field;

typedef struct {
    const char *name, *description;
    const Tool_Field *fields;
    const char *hint;
} Tool_Spec;

#define FIELDS(...) (const Tool_Field[]){__VA_ARGS__, {0}}
#define REQUIRED(name, type) {name, type, true}
#define OPTIONAL(name, type) {name, type, false}
#define AGENT_FIELDS(field) field(MCP_NAME, FIELD_TEXT), field(ARG_HARNESS, FIELD_HARNESS), \
    OPTIONAL(ARG_PROVIDER, FIELD_TEXT), field(ARG_MODEL_ID, FIELD_TEXT), field(ARG_THINKING, FIELD_TEXT), \
    OPTIONAL(ARG_INITIAL_PROMPT, FIELD_STRING)
#define STRING_VALUE(value) #value
#define STRING(value) STRING_VALUE(value)
#define TODO_TITLE_HINT "The title is one line of at most " STRING(TODO_TITLE_MAX) " UTF-8 bytes. Put details in the description. "
#define TODO_FIELDS(title) title(TODO_TITLE, FIELD_TODO_TITLE), OPTIONAL(TODO_DESCRIPTION, FIELD_STRING), \
    OPTIONAL(TODO_ASSIGNED, FIELD_NULLABLE_ID), OPTIONAL(TODO_STATUS, FIELD_TODO_STATUS)

static const Tool_Field question_fields[] = {
    REQUIRED(ARG_QUESTION, FIELD_TEXT), OPTIONAL(ARG_OPTIONS, FIELD_OPTIONS),
    OPTIONAL(ARG_MULTIPLE, FIELD_BOOL), OPTIONAL(ARG_FREEFORM, FIELD_BOOL), {0},
};

static const Tool_Field answer_fields[] = {
    OPTIONAL(ARG_SELECTED, FIELD_OPTIONS), OPTIONAL(ARG_TEXT, FIELD_TEXT), {0},
};

// Tools that work the same for project agents and the overseer.
#define SKILLS_SPEC { AGENT_MCP_LIST_SKILLS_TOOL, "List your agent's attached skills and read their playbooks.", NULL, SCHEMA_READ_ONLY }
#define ATTACH_SPEC { MCP_ATTACH, "Present one or more files as compact, expandable attachments. Prefer this for supporting files and deliverables.", \
      FIELDS(REQUIRED(ARG_PATHS, FIELD_PATHS)), NULL }
#define PREVIEW_SPEC { MCP_PREVIEW, "Present a single file as a large inline preview. Prefer this when the visual content is an important part of the response.", \
      FIELDS(REQUIRED(ARG_PATH, FIELD_TEXT)), NULL }

static const Tool_Spec tools[] = {
    { MCP_LIST, "List Clanker agents, including your own ID.", NULL, SCHEMA_READ_ONLY },
    SKILLS_SPEC,
    { MCP_SEND, "Queue a message to another Clanker agent. "
      "When delegating, send the shared to-do ID and scope. Read assigned work with " TODO_GET_TOOL ". "
      "Use the received message ID as reply_to to link a reply. Does not wait for a reply.",
      FIELDS(REQUIRED(ARG_AGENT_ID, FIELD_ID), REQUIRED(RPC_MESSAGE, FIELD_TEXT), OPTIONAL(ARG_REPLY_TO, FIELD_ID)), NULL },
    { MCP_CREATE, "Launch a subagent for an independent part of the task. "
      "Split work into non-overlapping scopes, send each agent its to-do ID with " MCP_SEND ", and keep working without polling. "
      "Optional initial_prompt instructions are sent with the first request. "
      "For Pi, supply provider and its model_id, or use provider/model as the model_id.",
      FIELDS(AGENT_FIELDS(REQUIRED)), NULL },
    { MCP_EDIT, "Edit a Clanker agent. Omitted settings stay unchanged. "
      "An empty initial_prompt clears the saved instructions. "
      "Model and thinking changes reopen the existing conversation. Changing harness clears the conversation and starts a fresh session. "
      "A restart requires an idle agent and discards queued messages.",
      FIELDS(REQUIRED(ARG_AGENT_ID, FIELD_ID), AGENT_FIELDS(OPTIONAL)), NULL },
    ATTACH_SPEC,
    PREVIEW_SPEC,
    { MCP_BG_START, "Start an executable in your workspace and return a job ID immediately. "
      "Use for long builds, test suites, and CI watches. Keep working or end the turn instead of polling. "
      "The job wakes only your agent after completion; check it with " BACKGROUND_OUTPUT_TOOL ". "
      "A finished job and its output are removed after one hour. "
      "Pass the executable and arguments as argv; no shell is added. "
      "The default timeout is one hour.",
      FIELDS(REQUIRED(ARG_ARGV, FIELD_ARGV), OPTIONAL(ARG_TIMEOUT, FIELD_TIMEOUT)), NULL },
    { MCP_BG_LIST, "List only your agent's background jobs and their status. "
      "A finished job is removed after one hour.", NULL, SCHEMA_READ_ONLY },
    { BACKGROUND_OUTPUT_TOOL, "Read the retained combined output and status of one of your jobs. "
      "A finished job and its output are removed after one hour.",
      FIELDS(REQUIRED(BACKGROUND_ID_KEY, FIELD_ID)), SCHEMA_READ_ONLY },
    { MCP_BG_STOP, "Cancel one of your background jobs.",
      FIELDS(REQUIRED(BACKGROUND_ID_KEY, FIELD_ID)), SCHEMA_DESTRUCTIVE },
    { MCP_BG_DELETE, "Remove one of your finished background jobs from your job list after you read its output. "
      "A running job must be stopped and finished first.",
      FIELDS(REQUIRED(BACKGROUND_ID_KEY, FIELD_ID)), SCHEMA_DESTRUCTIVE },
    { TODO_CREATE_TOOL, "Create a shared to-do for multi-step project work. " TODO_TITLE_HINT
      "Use " TODO_LIST_TOOL " first to avoid duplicates. Create independent subtasks for parallel work and send their IDs to the assigned agents. "
      "A subtask cannot go under a completed or cancelled to-do.",
      FIELDS(TODO_FIELDS(REQUIRED), OPTIONAL(TODO_PARENT, FIELD_ID)), NULL },
    { TODO_LIST_TOOL, "Before starting multi-step work, check the shared project tree for an existing task. "
      "Filter by agent, status, direct parent or root. Null means unassigned or no parent.",
      FIELDS(OPTIONAL(TODO_ASSIGNED, FIELD_NULLABLE_ID), OPTIONAL(TODO_STATUS, FIELD_TODO_STATUS),
             OPTIONAL(TODO_PARENT, FIELD_NULLABLE_ID), OPTIONAL(TODO_ROOT, FIELD_ID)), SCHEMA_READ_ONLY },
    { TODO_GET_TOOL, "Read a shared to-do by ID, including its description, ancestors, direct subtasks and leaf progress.",
      FIELDS(REQUIRED(TODO_ID, FIELD_ID)), SCHEMA_READ_ONLY },
    { TODO_CLAIM_TOOL, "Atomically assign a pending leaf to-do to yourself and set it in progress. It must be unassigned or already assigned to you. "
      "Use this to pick up work. Proceed only if the claim succeeds.",
      FIELDS(REQUIRED(TODO_ID, FIELD_ID)), NULL },
    { TODO_UPDATE_TOOL, "Update supplied fields on a shared project to-do. " TODO_TITLE_HINT
      "Record blockers and mark work completed only after verification. Set assigned_to to null to unassign it.",
      FIELDS(REQUIRED(TODO_ID, FIELD_ID), TODO_FIELDS(OPTIONAL)), NULL },
    { TODO_DELETE_TOOL, "Delete a shared to-do. If it has subtasks, explicitly set recursive to true.",
      FIELDS(REQUIRED(TODO_ID, FIELD_ID), OPTIONAL(TODO_RECURSIVE, FIELD_BOOL)), SCHEMA_DESTRUCTIVE },
    { MCP_ASK, "Ask the user in Clanker. Ends your turn until the user answers. " QUESTION_HINT MCP_QUESTION_GUIDANCE,
      FIELDS(REQUIRED(ARG_QUESTIONS, FIELD_QUESTIONS)), NULL },
    { MCP_DELETE, "Stop and remove a Clanker agent and all its descendants, discarding their queued messages.",
      FIELDS(REQUIRED(ARG_AGENT_ID, FIELD_ID)), SCHEMA_DESTRUCTIVE },
};

#define TARGET_FIELDS REQUIRED(ARG_PROJECT_ID, FIELD_ID), REQUIRED(ARG_AGENT_ID, FIELD_ID)

// The overseer has no to-dos and no background jobs.
static const Tool_Spec overseer_tools[] = {
    { MCP_LIST_PROJECTS, "List the open projects and their agents. An agent's state is "
      OUT_IDLE ", " OUT_WORKING ", " OUT_WAITING_BACKGROUND " (its turn ended and its background jobs still run), "
      OUT_BLOCKED " (it waits for an answer to the included question), or " OUT_STOPPED ". "
      "If a question has " OUT_SHORTENED ", call " MCP_CHECK " for the full text before you answer it.", NULL, SCHEMA_READ_ONLY },
    { MCP_OPEN_PROJECT, "Open a folder as a project in the sidebar. Use an absolute path. "
      "A folder that is already open returns its project ID.",
      FIELDS(REQUIRED(ARG_PATH, FIELD_TEXT)), NULL },
    { MCP_CLOSE_PROJECT, "Close a project. Its files, agents, and conversations are kept and return when it is opened again. "
      "Fails if agents run, including idle ones, unless stop_running is true.",
      FIELDS(REQUIRED(ARG_PROJECT_ID, FIELD_ID), OPTIONAL(ARG_STOP_RUNNING, FIELD_BOOL)), SCHEMA_DESTRUCTIVE },
    { MCP_CREATE, "Create an agent in a project. Prefer an existing idle agent if one fits. "
      "Optional initial_prompt instructions are sent with the first request. "
      "With auto_claim_todos, the agent takes pending project to-dos when it is idle. "
      "For Pi, supply provider and its model_id, or use provider/model as the model_id.",
      FIELDS(REQUIRED(ARG_PROJECT_ID, FIELD_ID), AGENT_FIELDS(REQUIRED), OPTIONAL(ARG_AUTO_CLAIM, FIELD_BOOL)), NULL },
    { MCP_EDIT, "Edit an agent in a project. Omitted settings stay unchanged. "
      "An empty initial_prompt clears the saved instructions. "
      "Model and thinking changes reopen the existing conversation. Changing harness clears the conversation and starts a fresh session. "
      "A restart requires an idle agent and discards queued messages.",
      FIELDS(TARGET_FIELDS, AGENT_FIELDS(OPTIONAL), OPTIONAL(ARG_AUTO_CLAIM, FIELD_BOOL)), NULL },
    { MCP_DELETE, "Stop and remove an agent in a project and all its descendants, with their conversations and active work.",
      FIELDS(TARGET_FIELDS), SCHEMA_DESTRUCTIVE },
    { MCP_SEND, "Send work to an agent in a project. Starts a stopped agent. A busy agent gets the message without losing its turn. "
      "Include the goal, constraints, and how to verify the result. "
      "Fails if the agent is " OUT_BLOCKED " or its queue is full. Does not wait for a result.",
      FIELDS(TARGET_FIELDS, REQUIRED(RPC_MESSAGE, FIELD_TEXT)), NULL },
    { MCP_CHECK, "Ask an agent what it did and what blocks it, in any state. A temporary read-only copy of its conversation answers, "
      "so the agent is not interrupted and does not see the question. "
      "Optional prompt replaces the default request for a short summary. The answer can take up to two minutes.",
      FIELDS(TARGET_FIELDS, OPTIONAL(ARG_PROMPT, FIELD_TEXT)), SCHEMA_READ_ONLY },
    { MCP_ANSWER, "Answer the pending question of a " OUT_BLOCKED " agent. Relay the user's decision; do not decide for them. "
      "Give one answer for each question, in order. Use the exact option text in selected, "
      "and text only if the question has allowFreeform.",
      FIELDS(TARGET_FIELDS, REQUIRED(ARG_QUESTION_ID, FIELD_ID), REQUIRED(ARG_ANSWERS, FIELD_ANSWERS)), NULL },
    { MCP_ASK, "Ask the user in Clanker. Ends your turn until the user answers. " QUESTION_HINT,
      FIELDS(REQUIRED(ARG_QUESTIONS, FIELD_QUESTIONS)), NULL },
    SKILLS_SPEC,
    ATTACH_SPEC,
    PREVIEW_SPEC,
};

#undef TARGET_FIELDS
#undef SKILLS_SPEC
#undef ATTACH_SPEC
#undef PREVIEW_SPEC
#undef FIELDS
#undef REQUIRED
#undef OPTIONAL
#undef AGENT_FIELDS
#undef TODO_FIELDS

// Both helpers consume the supplied value, including on failure.
static bool schema_add(Json *object, const char *key, Json *value) {
    if (object && value && json_object_object_add(object, key, value) == 0) return true;
    json_object_put(value);
    return false;
}

static bool schema_append(Json *array, Json *value) {
    if (array && value && json_object_array_add(array, value) == 0) return true;
    json_object_put(value);
    return false;
}

static Json *schema_type(const char *type) {
    Json *schema = json_object_new_object();
    if (schema_add(schema, MCP_TYPE, json_object_new_string(type))) return schema;
    json_object_put(schema);
    return NULL;
}

static Json *schema_number(Json *schema, const char *key, int64_t value) {
    if (schema_add(schema, key, json_object_new_int64(value))) return schema;
    json_object_put(schema);
    return NULL;
}

static Json *schema_wrap_array(const char *key, Json *array, bool valid) {
    Json *schema = valid ? json_object_new_object() : NULL;
    if (schema_add(schema, key, array)) return schema;
    json_object_put(schema);
    return NULL;
}

static Json *field_schema(Field_Type type);

static Json *object_schema(const Tool_Field *fields) {
    Json *schema = schema_type(SCHEMA_OBJECT);
    Json *properties = json_object_new_object();
    Json *required = json_object_new_array();
    if (!schema || !properties || !required) goto fail;
    for (const Tool_Field *field = fields; field && field->name; ++field) {
        if (!schema_add(properties, field->name, field_schema(field->type))) goto fail;
        if (field->required && !schema_append(required, json_object_new_string(field->name))) goto fail;
    }
    if (!schema_add(schema, SCHEMA_ADDITIONAL, json_object_new_boolean(false)) ||
        !schema_add(schema, SCHEMA_PROPERTIES, json_object_get(properties))) goto fail;
    if (json_object_array_length(required) &&
        !schema_add(schema, SCHEMA_REQUIRED, json_object_get(required))) goto fail;
    json_object_put(properties);
    json_object_put(required);
    return schema;

fail:
    json_object_put(properties);
    json_object_put(required);
    json_object_put(schema);
    return NULL;
}

static Json *array_schema(Field_Type item, int64_t limit) {
    Json *schema = schema_number(schema_type(SCHEMA_ARRAY), SCHEMA_MIN_ITEMS, 1);
    schema = schema_number(schema, SCHEMA_MAX_ITEMS, limit);
    if (schema && schema_add(schema, SCHEMA_ITEMS, field_schema(item))) return schema;
    json_object_put(schema);
    return NULL;
}

static Json *field_schema(Field_Type type) {
    static const char *const harnesses[] = {
        AGENT_PROVIDER_CLAUDE, AGENT_PROVIDER_PI, AGENT_PROVIDER_AGY, AGENT_PROVIDER_CODEX, AGENT_PROVIDER_COPILOT,
    };
    switch (type) {
    case FIELD_ID:
    case FIELD_TIMEOUT: {
        Json *schema = schema_number(schema_type(SCHEMA_INTEGER), SCHEMA_MINIMUM, 1);
        return schema_number(schema, SCHEMA_MAXIMUM, type == FIELD_ID ? UINT32_MAX : BACKGROUND_MAX_TIMEOUT);
    }
    case FIELD_NULLABLE_ID: {
        Json *choices = json_object_new_array();
        bool valid = schema_append(choices, field_schema(FIELD_ID)) &&
                     schema_append(choices, schema_type(SCHEMA_NULL));
        return schema_wrap_array(SCHEMA_ANY_OF, choices, valid);
    }
    case FIELD_HARNESS:
    case FIELD_TODO_STATUS: {
        Json *choices = json_object_new_array();
        size_t count = type == FIELD_HARNESS ? sizeof harnesses / sizeof *harnesses : TODO_STATUS_COUNT;
        for (size_t i = 0; i < count; ++i) {
            const char *name = type == FIELD_HARNESS ? harnesses[i] : todo_status_id((Todo_Status)i);
            if (!schema_append(choices, json_object_new_string(name))) {
                json_object_put(choices);
                return NULL;
            }
        }
        return schema_wrap_array(SCHEMA_ENUM, choices, true);
    }
    case FIELD_TEXT: return schema_number(schema_type(SCHEMA_STRING), SCHEMA_MIN_LENGTH, 1);
    case FIELD_TODO_TITLE: return schema_number(field_schema(FIELD_TEXT), SCHEMA_MAX_LENGTH, TODO_TITLE_MAX);
    case FIELD_STRING: return schema_type(SCHEMA_STRING);
    case FIELD_BOOL: return schema_type(SCHEMA_BOOLEAN);
    case FIELD_PATHS: return array_schema(FIELD_TEXT, AGENT_ATTACHMENT_LIMIT);
    case FIELD_ARGV: return array_schema(FIELD_ARGUMENT, BACKGROUND_ARG_LIMIT);
    case FIELD_ARGUMENT: return schema_number(schema_type(SCHEMA_STRING), SCHEMA_MAX_LENGTH, BACKGROUND_ARG_CAP);
    case FIELD_QUESTIONS: return array_schema(FIELD_QUESTION, AGENT_QUESTION_LIMIT);
    case FIELD_QUESTION: return object_schema(question_fields);
    case FIELD_OPTIONS: return array_schema(FIELD_TEXT, AGENT_OPTION_LIMIT);
    case FIELD_ANSWERS: return array_schema(FIELD_ANSWER, AGENT_QUESTION_LIMIT);
    case FIELD_ANSWER: return object_schema(answer_fields);
    }
    return NULL;
}

static Json *tool_schema(const Tool_Spec *tool) {
    Json *schema = json_object_new_object();
    if (!schema_add(schema, MCP_NAME, json_object_new_string(tool->name)) ||
        !schema_add(schema, SCHEMA_DESCRIPTION, json_object_new_string(tool->description)) ||
        !schema_add(schema, SCHEMA_INPUT, object_schema(tool->fields))) goto fail;
    if (tool->hint) {
        Json *annotations = json_object_new_object();
        if (!schema_add(annotations, tool->hint, json_object_new_boolean(true))) {
            json_object_put(annotations);
            goto fail;
        }
        if (!schema_add(schema, SCHEMA_ANNOTATIONS, annotations)) goto fail;
    }
    return schema;

fail:
    json_object_put(schema);
    return NULL;
}

static const Tool_Spec *tool_specs(const Agent_Manager *manager, size_t *count) {
    bool overseer = agent_mcp_is_overseer(manager);
    *count = overseer ? sizeof overseer_tools / sizeof *overseer_tools : sizeof tools / sizeof *tools;
    return overseer ? overseer_tools : tools;
}

/* In an office, only the user hires and fires. */
static bool tool_available(const Agent_Manager *manager, const Tool_Spec *tool) {
    return !agent_mcp_is_office(manager) || (strcmp(tool->name, MCP_CREATE) && strcmp(tool->name, MCP_DELETE));
}

static const Tool_Spec *find_tool(const Agent_Manager *manager, const char *name) {
    size_t count;
    const Tool_Spec *specs = tool_specs(manager, &count);
    for (size_t i = 0; i < count; ++i)
        if (!strcmp(specs[i].name, name)) return tool_available(manager, &specs[i]) ? &specs[i] : NULL;
    return NULL;
}

static Json *build_tool_list(const Agent_Manager *manager) {
    size_t count;
    const Tool_Spec *specs = tool_specs(manager, &count);
    Json *list = json_object_new_array();
    for (size_t i = 0; i < count; ++i) {
        if (!tool_available(manager, &specs[i])) continue;
        if (!schema_append(list, tool_schema(&specs[i]))) {
            json_object_put(list);
            return NULL;
        }
    }
    return schema_wrap_array(MCP_TOOLS, list, true);
}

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

static void read_initial_prompt(Json *args, Agent_Request *r, size_t *known) {
    Json *value;
    if (!json_object_object_get_ex(args, ARG_INITIAL_PROMPT, &value)) return;
    r->initial_prompt = json_object_get_string(value); // text_argument_error checked it.
    ++*known;
}

static bool read_creation(Json *args, size_t count, Agent_Request *r) {
    Json *value;
    bool has_provider = json_object_object_get_ex(args, ARG_PROVIDER, &value);
    size_t known = 4 + has_provider;
    read_initial_prompt(args, r, &known);
    if (count != known || !copy_arg(args, MCP_NAME, r->name, sizeof r->name) ||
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
    read_initial_prompt(args, r, &known);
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

/* An error with a position. The reply copies the text, and calls run one after the other. */
AIDS_PRINTF_FORMAT(1, 2) static const char *argument_error(const char *format, ...) {
    static char text[ARGUMENT_ERROR_CAP];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    return text;
}

/* What is wrong with a text argument, or NULL. */
static const char *text_problem(Json *value) {
    if (!json_object_is_type(value, json_type_string)) return "use a string";
    const char *text = json_object_get_string(value);
    if (strlen(text) != (size_t)json_object_get_string_len(value)) return "the text has a NUL character";
    if (!text[strspn(text, " \t\r\n")]) return "the text is empty";
    return valid_message(text) ? NULL : "the text has control characters";
}

/* Check the free text of a tool before the other arguments. */
static const char *text_argument_error(const char *tool, Json *args) {
    Json *value;
    if (!strcmp(tool, MCP_CREATE) || !strcmp(tool, MCP_EDIT)) {
        if (!json_object_object_get_ex(args, ARG_INITIAL_PROMPT, &value)) return NULL;
        // The manager checks the text. An empty one clears the instructions.
        bool whole = json_object_is_type(value, json_type_string) &&
                     strlen(json_object_get_string(value)) == (size_t)json_object_get_string_len(value);
        return whole ? NULL : "Invalid " ARG_INITIAL_PROMPT ": use a string without NUL characters.";
    }
    const char *key = !strcmp(tool, MCP_SEND) ? RPC_MESSAGE : !strcmp(tool, MCP_CHECK) ? ARG_PROMPT : NULL;
    if (!key || !json_object_object_get_ex(args, key, &value)) return NULL;
    const char *problem = text_problem(value);
    return problem ? argument_error("Invalid %s: %s.", key, problem) : NULL;
}

static const char *read_options(Json *list, size_t question, Agent_Question_Item *item) {
    size_t count = json_object_is_type(list, json_type_array) ? json_object_array_length(list) : 0;
    if (!count || count > AGENT_OPTION_LIMIT)
        return argument_error("Question %zu: " ARG_OPTIONS " must be an array of 1 to %d strings.", question, AGENT_OPTION_LIMIT);
    for (size_t i = 0; i < count; ++i) {
        Json *value = json_object_array_get_idx(list, i);
        const char *problem = text_problem(value);
        if (!problem && strpbrk(json_object_get_string(value), "\r\n\t")) problem = "use one line without tabs";
        if (problem) return argument_error("Question %zu, option %zu: %s.", question, i + 1, problem);
        if (!builder_set_text(&item->options[i], json_object_get_string(value))) return QUESTION_ALLOCATION_FAILED;
    }
    item->count = (uint32_t)count;
    return NULL;
}

static const char *read_question(Json *entry, size_t question, Agent_Question_Item *item) {
    Json *value;
    if (!json_object_is_type(entry, json_type_object)) return argument_error("Question %zu: use an object.", question);
    if (!json_object_object_get_ex(entry, ARG_QUESTION, &value))
        return argument_error("Question %zu: " ARG_QUESTION " is missing.", question);
    const char *problem = text_problem(value);
    if (problem) return argument_error("Question %zu: invalid " ARG_QUESTION ": %s.", question, problem);
    if (!builder_set_text(&item->text, json_object_get_string(value))) return QUESTION_ALLOCATION_FAILED;
    int known = 1;
    if (json_object_object_get_ex(entry, ARG_OPTIONS, &value)) {
        const char *error = read_options(value, question, item);
        if (error) return error;
        ++known;
    }
    item->freeform = !item->count;
    const struct { const char *key; uint32_t *out; } flags[] = {{ARG_FREEFORM, &item->freeform}, {ARG_MULTIPLE, &item->multiple}};
    for (size_t i = 0; i < sizeof flags / sizeof *flags; ++i) {
        if (!json_object_object_get_ex(entry, flags[i].key, &value)) continue;
        if (!json_object_is_type(value, json_type_boolean))
            return argument_error("Question %zu: %s must be true or false.", question, flags[i].key);
        *flags[i].out = json_object_get_boolean(value);
        ++known;
    }
    if (known != json_object_object_length(entry))
        return argument_error("Question %zu: unknown field. Use " ARG_QUESTION ", " ARG_OPTIONS ", " ARG_MULTIPLE ", and " ARG_FREEFORM ".", question);
    if (!item->count && !item->freeform)
        return argument_error("Question %zu: give " ARG_OPTIONS " or allow a typed answer with " ARG_FREEFORM ".", question);
    if (!item->count && item->multiple) return argument_error("Question %zu: " ARG_MULTIPLE " needs " ARG_OPTIONS ".", question);
    return NULL;
}

/* Returns what is wrong, or NULL. The caller frees q in both cases. */
static const char *read_questions(Json *args, Agent_Question *q) {
    Json *questions = get(args, ARG_QUESTIONS);
    size_t count = json_object_is_type(questions, json_type_array) ? json_object_array_length(questions) : 0;
    if (!count || count > AGENT_QUESTION_LIMIT)
        return "Invalid " ARG_QUESTIONS ": use an array of 1 to " STRING(AGENT_QUESTION_LIMIT) " questions.";
    if (json_object_object_length(args) != 1) return "Unknown argument. Use only " ARG_QUESTIONS ".";
    q->count = (uint32_t)count;
    for (size_t i = 0; i < count; ++i) {
        const char *error = read_question(json_object_array_get_idx(questions, i), i + 1, &q->items[i]);
        if (error) return error;
    }
    return NULL;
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

/* The fields common to both agent lists. NULL means that a Pi agent has an invalid model ID. */
static Json *agent_json(const Agent_Summary *agent, uint32_t parent) {
    bool pi = strcmp(agent->provider, AGENT_PROVIDER_PI) == 0;
    const char *separator = pi ? strchr(agent->model, AGENT_PI_MODEL_SEPARATOR) : NULL;
    if (pi && (!separator || separator == agent->model || !separator[1])) return NULL;
    Json *item = json_object_new_object();
    put_id(item, ARG_AGENT_ID, agent->id);
    if (parent) put_id(item, OUT_PARENT, parent);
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
    return item;
}

static const char *list_agents(Agent_Manager *manager, uint32_t caller, Json *data) {
    Agent_Reply reply;
    agent_mcp_list(manager, &reply);
    Json *list = json_object_new_array();
    for (size_t i = 0; i < reply.count; ++i) {
        const Agent_Summary *agent = &reply.agents[i];
        Json *item = agent_json(agent, agent->reporting_to);
        if (!item) {
            json_object_put(list);
            return INVALID_PI_MODEL;
        }
        put_string(item, OUT_STATE, agent->away ? OUT_AWAY : agent->waiting ? OUT_WAITING :
                   !agent->running ? OUT_STOPPED : agent->busy ? OUT_ACTIVE : OUT_IDLE);
        if (agent->away) {
            put_string(item, OUT_AWAY_REASON, agent_away_reason(agent));
            if (agent->away_until) json_object_object_add(item, OUT_AWAY_UNTIL, json_object_new_int64(agent->away_until));
        }
        json_object_array_add(list, item);
    }
    put_id(data, OUT_SELF, caller);
    json_object_object_add(data, OUT_AGENTS, list);
    return NULL;
}

/* The text, cut to `cap` bytes with "..." at the end. A cap of 0 keeps all of it. */
static Json *listed_text(const Aids_String_Builder *builder, size_t cap, bool *shortened) {
    const char *text = builder_text(builder);
    size_t length = strlen(text);
    if (!cap || length <= cap) return json_object_new_string(text);
    char cut[LISTED_QUESTION_CAP + sizeof "..."];
    length = cap;
    while (length && ((unsigned char)text[length] & 0xC0) == 0x80) --length; // Keep UTF-8 characters whole.
    snprintf(cut, sizeof cut, "%.*s...", (int)length, text);
    *shortened = true;
    return json_object_new_string(cut);
}

/* A shortened question keeps the list of all agents below the response limit of the server. */
static Json *question_json(const Agent_Question *question, bool shorten) {
    bool shortened = false;
    Json *data = json_object_new_object(), *list = json_object_new_array();
    put_id(data, ARG_QUESTION_ID, question->id);
    json_object_object_add(data, ARG_QUESTIONS, list);
    for (uint32_t i = 0; i < question->count; ++i) {
        const Agent_Question_Item *item = &question->items[i];
        Json *entry = json_object_new_object();
        json_object_object_add(entry, ARG_QUESTION, listed_text(&item->text, shorten ? LISTED_QUESTION_CAP : 0, &shortened));
        if (item->count) {
            Json *options = json_object_new_array();
            for (uint32_t j = 0; j < item->count; ++j)
                json_object_array_add(options, listed_text(&item->options[j], shorten ? LISTED_OPTION_CAP : 0, &shortened));
            json_object_object_add(entry, ARG_OPTIONS, options);
        }
        json_object_object_add(entry, ARG_MULTIPLE, json_object_new_boolean(item->multiple != 0));
        json_object_object_add(entry, ARG_FREEFORM, json_object_new_boolean(item->freeform != 0));
        json_object_array_add(list, entry);
    }
    if (shortened) json_object_object_add(data, OUT_SHORTENED, json_object_new_boolean(true));
    return data;
}

static const char *state_name(Agent_State state) {
    static const char *const states[] = {
        [AGENT_STATE_IDLE] = OUT_IDLE, [AGENT_STATE_WORKING] = OUT_WORKING,
        [AGENT_STATE_WAITING_BACKGROUND] = OUT_WAITING_BACKGROUND, [AGENT_STATE_BLOCKED] = OUT_BLOCKED,
        [AGENT_STATE_STOPPED] = OUT_STOPPED,
    };
    return states[state];
}

static void put_state(Json *item, const char *key, const Agent_Detail *detail, bool shorten) {
    put_string(item, key, state_name(detail->state));
    put_string(item, OUT_STATUS, detail->status);
    if (detail->question) json_object_object_add(item, ARG_QUESTION, question_json(detail->question, shorten));
}

Json *agent_mcp_update(uint32_t project, const char *path, const Agent_Detail *detail, Agent_State old_state) {
    Json *update = json_object_new_object();
    put_id(update, ARG_PROJECT_ID, project);
    put_string(update, ARG_PATH, path);
    put_id(update, ARG_AGENT_ID, detail->info.id);
    put_string(update, MCP_NAME, detail->info.name);
    put_string(update, OUT_OLD_STATE, state_name(old_state));
    put_state(update, OUT_NEW_STATE, detail, false);
    return update;
}

static const char *list_projects(const Agent_Manager *overseer, Json *data) {
    const Agent_Namespaces *spaces = agent_mcp_projects(overseer);
    Json *projects = json_object_new_array();
    json_object_object_add(data, OUT_PROJECTS, projects);
    for (size_t i = 0; i < agent_namespaces_count(spaces); ++i) {
        uint32_t id = agent_namespaces_at(spaces, i);
        Agent_Namespace_View folder = agent_namespaces_view(spaces, id);
        if (folder.closed) continue;
        Json *project = json_object_new_object(), *agents = json_object_new_array();
        json_object_array_add(projects, project);
        put_id(project, ARG_PROJECT_ID, id);
        put_string(project, ARG_PATH, folder.path);
        json_object_object_add(project, OUT_AVAILABLE, json_object_new_boolean(folder.available));
        json_object_object_add(project, OUT_AGENTS, agents);
        const char *unavailable;
        const Agent_Manager *manager = agent_mcp_project(overseer, id, &unavailable);
        Agent_Detail detail;
        for (size_t j = 0; manager && agent_mcp_detail(manager, j, &detail); ++j) {
            Json *item = agent_json(&detail.info, detail.info.parent_id);
            if (!item) return INVALID_PI_MODEL;
            put_state(item, OUT_STATE, &detail, true);
            json_object_object_add(item, ARG_AUTO_CLAIM, json_object_new_boolean(detail.info.auto_claim_todos != 0));
            json_object_array_add(agents, item);
        }
    }
    return NULL;
}

/* A string of any length, or NULL. A NUL byte would cut the text. */
static const char *whole_string(Json *value) {
    if (!json_object_is_type(value, json_type_string)) return NULL;
    const char *text = json_object_get_string(value);
    return strlen(text) == (size_t)json_object_get_string_len(value) ? text : NULL;
}

/* Returns what is wrong with a field, or NULL. todo_apply checks the text of the title and the description. */
static const char *read_todo_fields(Json *args, Todo_Change *change, size_t *known) {
    Json *value;
    if (json_object_object_get_ex(args, TODO_TITLE, &value)) {
        if (!(change->title = whole_string(value))) return "Invalid " TODO_TITLE ": use a string without NUL characters.";
        ++*known;
    }
    if (json_object_object_get_ex(args, TODO_DESCRIPTION, &value)) {
        if (!(change->description = whole_string(value)))
            return "Invalid " TODO_DESCRIPTION ": use a string without NUL characters.";
        ++*known;
    }
    if (json_object_object_get_ex(args, TODO_STATUS, &value)) {
        if (!todo_parse_status(whole_string(value), &change->status))
            return "Invalid " TODO_STATUS ": use pending, in_progress, completed, blocked, or cancelled.";
        change->set_status = true;
        ++*known;
    }
    if (json_object_object_get_ex(args, TODO_ASSIGNED, &value)) {
        change->assigned_to = arg_id(args, TODO_ASSIGNED);
        if (value && !change->assigned_to) return "Invalid " TODO_ASSIGNED ": use the ID of an agent, or null.";
        change->set_assignment = true;
        ++*known;
    }
    return NULL;
}

/* Read the arguments of todo_create or todo_update. Returns what is wrong, or NULL. */
static const char *read_todo_change(Json *args, size_t count, Todo_Change *change) {
    bool create = change->op == TODO_CREATE;
    const char *key = create ? TODO_PARENT : TODO_ID;
    uint32_t *id = create ? &change->parent_id : &change->id;
    size_t known = 0;
    if (json_object_object_get_ex(args, key, NULL)) {
        if (!(*id = arg_id(args, key)))
            return create ? "Invalid " TODO_PARENT ": use the ID of a to-do." : "Invalid " TODO_ID ": use the ID of a to-do.";
        ++known;
    } else if (!create) return "Missing " TODO_ID ".";
    const char *error = read_todo_fields(args, change, &known);
    if (error) return error;
    if (count != known)
        return create ? "Unknown argument. Use " TODO_TITLE ", " TODO_DESCRIPTION ", " TODO_PARENT ", " TODO_ASSIGNED ", and " TODO_STATUS "."
                      : "Unknown argument. Use " TODO_ID ", " TODO_TITLE ", " TODO_DESCRIPTION ", " TODO_ASSIGNED ", and " TODO_STATUS ".";
    return !create && count < 2 ? "Supply at least one field to update." : NULL;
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

static const char *list_skills(Json *result, const Agent_Skill_Set *attached, const Agent_Content_Source *source,
                               const char *resources) {
    static char missing[AGENT_SKILL_ID_CAP * 2 + 64];
    Json *skills = json_object_new_array();
    if (!skills) return "Could not allocate the attached skill list.";
    if (json_object_object_add(result, OUT_SKILLS, skills) != 0) {
        json_object_put(skills);
        return "Could not allocate the attached skill list.";
    }
    for (uint32_t i = 0; attached && i < attached->count; ++i) {
        const char *skill = attached->ids[i];
        Agent_Content content = {0};
        if (!agent_content_read(source, resources, skill, true, &content)) {
            snprintf(missing, sizeof missing, "Attached skill %s is missing or invalid: skills/%s/SKILL.md.", skill, skill);
            return missing;
        }
        Json *item = json_object_new_object();
        if (!item || json_object_array_add(skills, item) != 0) {
            json_object_put(item);
            agent_content_clear(&content);
            return "Could not allocate the attached skill list.";
        }
        put_string(item, RPC_ID, skill);
        put_string(item, MCP_NAME, skill);
        put_string(item, OUT_DESCRIPTION, content.description);
        put_string(item, OUT_PLAYBOOK, content.text);
        agent_content_clear(&content);
    }
    return NULL;
}

/* An absent optional boolean leaves value unchanged and does not count as known. */
static bool read_bool(Json *args, const char *key, bool *value, size_t *known) {
    Json *field;
    if (!json_object_object_get_ex(args, key, &field)) return true;
    if (!json_object_is_type(field, json_type_boolean)) return false;
    *value = json_object_get_boolean(field);
    ++*known;
    return true;
}

/* Answers borrow text from args. Option texts become choice bits of the pending question.
 * Returns what is wrong, or NULL. */
static const char *read_answers(Json *args, const Agent_Question *question, Agent_Request *r) {
    Json *answers = get(args, ARG_ANSWERS), *value;
    if (!json_object_is_type(answers, json_type_array)) return "Invalid " ARG_ANSWERS ": use an array.";
    if (json_object_array_length(answers) != question->count) return "Give one answer for each question.";
    for (uint32_t i = 0; i < question->count; ++i) {
        Json *entry = json_object_array_get_idx(answers, i);
        if (!json_object_is_type(entry, json_type_object)) return argument_error("Answer %u: use an object.", i + 1);
        const Agent_Question_Item *item = &question->items[i];
        int known = 0;
        if (json_object_object_get_ex(entry, ARG_TEXT, &value)) {
            const char *problem = text_problem(value);
            if (problem) return argument_error("Answer %u: invalid " ARG_TEXT ": %s.", i + 1, problem);
            r->answers[i].text = json_object_get_string(value);
            ++known;
        }
        if (json_object_object_get_ex(entry, ARG_SELECTED, &value)) {
            size_t selected = json_object_is_type(value, json_type_array) ? json_object_array_length(value) : 0;
            if (!selected || selected > AGENT_OPTION_LIMIT)
                return argument_error("Answer %u: " ARG_SELECTED " must be an array of 1 to %d strings.", i + 1, AGENT_OPTION_LIMIT);
            for (size_t j = 0; j < selected; ++j) {
                const char *text = string(json_object_array_get_idx(value, j), INT_MAX);
                uint32_t option = 0;
                while (text && option < item->count && strcmp(builder_text(&item->options[option]), text)) ++option;
                if (!text || option == item->count)
                    return argument_error("Answer %u: a selected option is not in the question. Use the exact option text.", i + 1);
                r->answers[i].choices |= 1u << option;
            }
            ++known;
        }
        if (!known || known != json_object_object_length(entry))
            return argument_error("Answer %u: give " ARG_SELECTED ", " ARG_TEXT ", or both, and no other field.", i + 1);
    }
    return NULL;
}

static bool find_detail(const Agent_Manager *manager, uint32_t agent, Agent_Detail *detail) {
    for (size_t i = 0; agent_mcp_detail(manager, i, detail); ++i)
        if (detail->info.id == agent) return true;
    return false;
}

static const Agent_Question *pending_question(const Agent_Manager *manager, uint32_t agent, uint32_t question) {
    Agent_Detail detail;
    return find_detail(manager, agent, &detail) && detail.question && detail.question->id == question ? detail.question : NULL;
}

Json *agent_mcp_status_reply(const Agent_Manager *overseer, uint32_t project, uint32_t target,
                             const char *text, bool failed, Json *rpc_id) {
    const char *error = NULL;
    Agent_Detail detail;
    const Agent_Manager *manager = failed ? NULL : agent_mcp_project(overseer, project, &error);
    if (failed) error = text;
    else if (manager && !find_detail(manager, target, &detail)) error = "The agent was deleted during the status check.";
    if (error) return envelope(rpc_id, RPC_RESULT, tool_result(NULL, error));
    Json *data = json_object_new_object();
    put_id(data, ARG_PROJECT_ID, project);
    put_id(data, ARG_AGENT_ID, target);
    put_state(data, OUT_STATE, &detail, false);
    put_string(data, OUT_SUMMARY, text);
    return envelope(rpc_id, RPC_RESULT, tool_result(data, NULL));
}

/* False means invalid arguments. Without an error, the reply comes later. */
static bool check_agent(Agent_Manager *overseer, Json *args, size_t count, uint64_t ticket, Json *rpc_id, const char **error) {
    uint32_t project = arg_id(args, ARG_PROJECT_ID), target = arg_id(args, ARG_AGENT_ID);
    Json *value;
    bool has_prompt = json_object_object_get_ex(args, ARG_PROMPT, &value);
    const char *prompt = has_prompt ? string(value, INT_MAX) : NULL;
    if (!project || !target || count != (size_t)(2 + has_prompt) || (has_prompt && !valid_message(prompt))) return false;
    *error = agent_mcp_check_status(overseer, project, target, prompt, ticket, rpc_id);
    return true;
}

/* The tools only the overseer has, and its versions of create, edit, and delete. False means invalid arguments. */
static bool call_overseer_tool(Agent_Manager *overseer, uint32_t caller, const char *name, Json *args, size_t count,
                               Json **data, const char **error) {
    if (!strcmp(name, MCP_LIST_PROJECTS)) {
        if (count) return false;
        *data = json_object_new_object();
        *error = list_projects(overseer, *data);
        return true;
    }
    if (!strcmp(name, MCP_OPEN_PROJECT)) {
        const char *path = string(get(args, ARG_PATH), PATH_MAX - 1);
        if (count != 1 || !path) return false;
        uint32_t project = 0;
        bool opened = false;
        *error = agent_mcp_open_project(overseer, path, &project, &opened);
        *data = json_object_new_object();
        put_id(*data, ARG_PROJECT_ID, project);
        put_string(*data, OUT_STATE, opened ? OUT_OPENED : OUT_ALREADY_OPEN);
        return true;
    }
    uint32_t project = arg_id(args, ARG_PROJECT_ID);
    if (!project) return false;
    size_t known = 1;
    if (!strcmp(name, MCP_CLOSE_PROJECT)) {
        bool stop = false;
        if (!read_bool(args, ARG_STOP_RUNNING, &stop, &known) || known != count) return false;
        *error = agent_mcp_close_project(overseer, project, stop);
        *data = json_object_new_object();
        put_id(*data, ARG_PROJECT_ID, project);
        put_string(*data, OUT_STATE, OUT_CLOSED);
        return true;
    }
    const char *state = NULL;
    Agent_Manager *manager = agent_mcp_project(overseer, project, error);
    Agent_Request r = {.id = arg_id(args, ARG_AGENT_ID)};
    bool create = !strcmp(name, MCP_CREATE);
    if (!create && !r.id) return false;
    bool auto_claim = false;
    if (create) {
        r.compact_threshold = AGENT_AUTO_COMPACT_DEFAULT;
        // read_creation and read_edit count the arguments that a project agent has.
        if (!read_bool(args, ARG_AUTO_CLAIM, &auto_claim, &known) || !read_creation(args, count - known, &r)) return false;
        r.auto_claim_todos = auto_claim;
        if (manager) *error = agent_mcp_create_root(manager, &r, &r.id);
        state = OUT_CREATED;
    } else if (!strcmp(name, MCP_EDIT)) {
        const char *provider = NULL;
        if (!read_bool(args, ARG_AUTO_CLAIM, &auto_claim, &known) || !read_edit(args, count - known, &r, &provider)) return false;
        Agent_Summary current;
        if (manager && !agent_mcp_get(manager, r.id, &current)) *error = "Unknown agent";
        else if (manager) {
            if (!merge_edit(&r, &current, provider)) return false;
            if (known > 1) r.auto_claim_todos = auto_claim;
            *error = agent_mcp_edit(manager, &r);
        }
        state = OUT_EDITED;
    } else if (!strcmp(name, MCP_DELETE)) {
        if (count != 2) return false;
        if (manager) *error = agent_mcp_delete(manager, r.id);
        state = OUT_DELETED;
    } else if (!strcmp(name, MCP_SEND)) {
        const char *message = string(get(args, RPC_MESSAGE), INT_MAX);
        if (count != 3 || !valid_message(message)) return false;
        *error = agent_mcp_dispatch_work(overseer, caller, project, r.id, message);
        state = OUT_QUEUED;
    } else {
        r.command = AGENT_ANSWER;
        r.question_id = arg_id(args, ARG_QUESTION_ID);
        if (count != 4 || !r.question_id) return false;
        const Agent_Question *question = manager ? pending_question(manager, r.id, r.question_id) : NULL;
        if (manager && !question) *error = "That question is no longer pending. Call " MCP_LIST_PROJECTS " again.";
        else if (question) {
            *error = read_answers(args, question, &r);
            if (!*error) *error = agent_mcp_answer(manager, &r);
        }
        state = OUT_ANSWERED;
    }
    *data = json_object_new_object();
    put_id(*data, ARG_PROJECT_ID, project);
    put_id(*data, ARG_AGENT_ID, r.id);
    put_string(*data, OUT_STATE, state);
    return true;
}

/* Tools that are not here cause no event. */
static void record_event(Agent_Manager *manager, uint32_t caller, const char *name, uint32_t target, const char *message) {
    static const struct { const char *tool; Agent_Event_Kind kind; } events[] = {
        {TODO_CREATE_TOOL, AGENT_EVENT_TODO}, {TODO_LIST_TOOL, AGENT_EVENT_TODO}, {TODO_GET_TOOL, AGENT_EVENT_TODO},
        {TODO_CLAIM_TOOL, AGENT_EVENT_TODO}, {TODO_UPDATE_TOOL, AGENT_EVENT_TODO}, {TODO_DELETE_TOOL, AGENT_EVENT_TODO},
        {MCP_SEND, AGENT_EVENT_PEER_MSG}, {MCP_ASK, AGENT_EVENT_ASK_USER},
        {MCP_ATTACH, AGENT_EVENT_ATTACH_PREVIEW}, {MCP_PREVIEW, AGENT_EVENT_ATTACH_PREVIEW},
        {MCP_BG_START, AGENT_EVENT_BACKGROUND}, {MCP_BG_LIST, AGENT_EVENT_BACKGROUND},
        {BACKGROUND_OUTPUT_TOOL, AGENT_EVENT_BACKGROUND}, {MCP_BG_STOP, AGENT_EVENT_BACKGROUND},
        {MCP_BG_DELETE, AGENT_EVENT_BACKGROUND},
    };
    for (size_t i = 0; i < sizeof events / sizeof *events; ++i)
        if (!strcmp(name, events[i].tool)) agent_mcp_event(manager, events[i].kind, caller, target, name, message);
}

/* Bad tool arguments return Invalid params, not a result from a partial action.
 * NULL means that the reply comes later, with this ticket. */
static Json *call_tool(Agent_Manager *manager, uint32_t caller, uint64_t ticket, Json *id, Json *params) {
    const char *name = string(get(params, MCP_NAME), 32);
    Json *args = get(params, MCP_ARGUMENTS), *value;
    if (!name || (json_object_object_get_ex(params, MCP_ARGUMENTS, &value) &&
                  !json_object_is_type(args, json_type_object))) goto invalid;
    const Tool_Spec *spec = find_tool(manager, name);
    if (!spec) goto invalid;
    size_t count = args ? json_object_object_length(args) : 0;
    const char *error = NULL;
    Json *data = NULL;
    Agent_Summary self;
    bool read_only = spec->hint && !strcmp(spec->hint, SCHEMA_READ_ONLY);
    if (!read_only && agent_mcp_get(manager, caller, &self) && self.waiting) {
        return envelope(id, RPC_RESULT, tool_result(NULL, AGENT_STATUS_QUESTION));
    }
    bool shared = !strcmp(name, AGENT_MCP_LIST_SKILLS_TOOL) || !strcmp(name, MCP_ATTACH) ||
                  !strcmp(name, MCP_PREVIEW) || !strcmp(name, MCP_ASK);
    error = text_argument_error(name, args);
    if (error) return envelope(id, RPC_RESULT, tool_result(NULL, error));
    if (!strcmp(name, MCP_CHECK)) {
        if (!check_agent(manager, args, count, ticket, id, &error)) goto invalid;
        if (!error) return NULL;
    } else if (agent_mcp_is_overseer(manager) && !shared) {
        if (!call_overseer_tool(manager, caller, name, args, count, &data, &error)) goto invalid;
    } else if (strcmp(name, MCP_LIST) == 0) {
        if (count) goto invalid;
        data = json_object_new_object();
        error = list_agents(manager, caller, data);
    } else if (strcmp(name, AGENT_MCP_LIST_SKILLS_TOOL) == 0) {
        if (count) goto invalid;
        const char *resources;
        const Agent_Skill_Set *attached = agent_mcp_skills(manager, caller, &resources);
        const Agent_Content_Source *source = agent_mcp_is_office(manager) ? &agent_content_office : &agent_content_clanker;
        data = json_object_new_object();
        error = data ? list_skills(data, attached, source, resources) : "Could not allocate the attached skill list.";
    } else if (strcmp(name, MCP_SEND) == 0) {
        const char *message = string(get(args, RPC_MESSAGE), INT_MAX);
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
    } else if (!strcmp(name, MCP_BG_DELETE)) {
        uint32_t job_id = arg_id(args, BACKGROUND_ID_KEY);
        if (count != 1 || !job_id) goto invalid;
        const char *cwd;
        Background_Pool *pool = agent_mcp_background(manager, caller, &cwd);
        error = pool ? background_remove(pool, job_id) : "Unknown agent";
        data = json_object_new_object();
        if (!error) {
            json_object_object_add(data, BACKGROUND_ID_KEY, json_object_new_int64(job_id));
            json_object_object_add(data, BACKGROUND_DELETED_KEY, json_object_new_boolean(true));
        }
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
        if (!strcmp(name, TODO_DELETE_TOOL)) {
            change.op = TODO_DELETE;
            if (!(change.id = arg_id(args, TODO_ID))) goto invalid;
            size_t known = 1;
            if (json_object_object_get_ex(args, TODO_RECURSIVE, &value)) {
                if (!json_object_is_type(value, json_type_boolean)) goto invalid;
                change.recursive = json_object_get_boolean(value);
                ++known;
            }
            if (count != known) goto invalid;
        } else {
            change.op = !strcmp(name, TODO_CREATE_TOOL) ? TODO_CREATE : TODO_UPDATE;
            error = read_todo_change(args, count, &change);
        }
        uint32_t task_id;
        if (!error) error = agent_mcp_todo_change(manager, &change, &task_id);
        if (error) data = NULL;
        else if (change.op == TODO_DELETE) {
            data = json_object_new_object();
            put_id(data, TODO_ID, task_id);
            put_string(data, OUT_STATE, OUT_DELETED);
        } else {
            const Todo_Tree *tree = agent_mcp_todos(manager);
            const Todo *task = todo_find(tree, task_id);
            data = todo_json(tree, task, false);
            put_string(data, TODO_DESCRIPTION, todo_description(task));
        }
    } else if (strcmp(name, MCP_ASK) == 0) {
        Agent_Question question = {0};
        error = read_questions(args, &question);
        if (!error) error = agent_mcp_ask(manager, caller, &question);
        data = json_object_new_object();
        put_id(data, OUT_QUESTION, question.id);
        put_string(data, OUT_STATE, OUT_WAITING);
        agent_question_free(&question);
    } else if (strcmp(name, MCP_DELETE) == 0) {
        uint32_t target = arg_id(args, ARG_AGENT_ID);
        if (!target || count != 1) goto invalid;
        error = agent_mcp_delete(manager, target);
        data = json_object_new_object();
        put_id(data, ARG_AGENT_ID, target);
        put_string(data, OUT_STATE, OUT_DELETED);
    } else goto invalid;
    if (!error) {
        bool sent = !strcmp(name, MCP_SEND);
        record_event(manager, caller, name, sent ? arg_id(args, ARG_AGENT_ID) : 0,
                     sent ? string(get(args, RPC_MESSAGE), INT_MAX) : NULL);
    }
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

static Json *initialize(const Agent_Manager *manager, Json *params) {
    const char *requested = string(get(params, MCP_PROTOCOL), 32);
    if (!requested) return NULL;
    const char *version = agent_mcp_supports_version(requested, strlen(requested)) ? requested : MCP_DEFAULT_VERSION;
    Json *value = json_object_new_object(), *rules = json_object_new_object(), *info = json_object_new_object();
    put_string(value, MCP_PROTOCOL, version);
    put_string(value, OUT_INSTRUCTIONS, agent_mcp_is_overseer(manager) ? overseer_instructions :
               agent_mcp_is_office(manager) ? office_instructions : server_instructions);
    put_string(info, MCP_NAME, AGENT_MCP_NAME);
    put_string(info, MCP_SERVER_VERSION_KEY, MCP_SERVER_VERSION);
    json_object_object_add(rules, MCP_TOOLS, json_object_new_object());
    json_object_object_add(value, MCP_CAPABILITIES, rules);
    json_object_object_add(value, MCP_SERVER_INFO, info);
    return value;
}

int agent_mcp_dispatch(void *manager, const char *authorization, const char *body,
                       size_t length, uint64_t ticket, Json **response) {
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
        int status = strcmp(method, RPC_INITIALIZED) == 0 || strcmp(method, RPC_CANCELLED) == 0 ||
                     strcmp(method, RPC_ROOTS_CHANGED) == 0 ? 202 : 400;
        json_object_put(frame);
        return status;
    } else if (strcmp(method, RPC_TOOLS_CALL) == 0) {
        *response = call_tool(manager, caller, ticket, id, params);
    } else if (strcmp(method, RPC_INITIALIZE) == 0) {
        Json *result = initialize(manager, params);
        *response = result ? envelope(id, RPC_RESULT, result) : rpc_error(id, -32602, "Invalid protocol version");
    } else if (strcmp(method, RPC_PING) == 0) {
        *response = envelope(id, RPC_RESULT, json_object_new_object());
    } else if (strcmp(method, RPC_TOOLS_LIST) == 0) {
        Json *result = build_tool_list(manager);
        *response = result ? envelope(id, RPC_RESULT, result) : rpc_error(id, -32603, "Could not build tool list");
    } else *response = rpc_error(id, -32601, "Method not found");
    json_object_put(frame);
    return *response ? 200 : 0;
}
