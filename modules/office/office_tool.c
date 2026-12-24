#include "office_tool.h"

#include "../agent/agent_background.h"
#include "../agent/agent_mcp.h"
#include "../agent/platform.h"
#include "office_map.h"

#include <ctype.h>
#include <inttypes.h>
#include <json-c/json.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY_COMMAND "command"
#define KEY_ARGV "argv"
#define KEY_PATHS "paths"
#define KEY_ACTIONS "commandActions"
#define KEY_CONTENT "content"
#define KEY_TEXT "text"
#define KEY_STRUCTURED "structuredContent"
#define KEY_TASKS "tasks"
#define KEY_PROGRESS "progress"
#define KEY_COMPLETED "completed"
#define KEY_TOTAL "total"
#define KEY_STATE "state"
#define KEY_EXIT_CODE "exit_code"
#define KEY_ERROR "error"
#define KEY_OUTPUT "output"
#define KEY_AGENTS "agents"
#define KEY_AGENT_ID "agent_id"
#define KEY_SELF "self_id"
#define KEY_PARENT "parent_id"
#define KEY_NAME "name"
#define KEY_HARNESS "harness"
#define KEY_MODEL "model_id"
#define AGY_KEY_COMMAND "CommandLine"
#define MCP_SEPARATOR "__"
#define MCP_PREFIX "mcp" MCP_SEPARATOR
#define EXIT_PREFIX "exit "
#define LIST_LIMIT 40        // To-dos of one list.
#define STATUS_CAP 16
#define VALUE_DEPTH_LIMIT 8

typedef struct json_object Json;

static Json *get(Json *object, const char *key) {
    Json *value = NULL;
    json_object_object_get_ex(object, key, &value);
    return value;
}

static const char *field(Json *object, const char *key) {
    Json *value = get(object, key);
    return json_object_is_type(value, json_type_string) ? json_object_get_string(value) : NULL;
}

static const char *first_field(Json *object, const char *const *keys, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const char *value = field(object, keys[i]);
        if (value != NULL && value[0]) return value;
    }
    return NULL;
}

static Json *parse(const char *text, size_t size) {
    if (!size || size > INT_MAX) return NULL;
    struct json_tokener *parser = json_tokener_new();
    if (parser == NULL) return NULL;
    Json *json = json_tokener_parse_ex(parser, text, (int)size);
    json_tokener_free(parser);
    return json;
}

static Json *read_record(Aids_String_Slice text) {
    size_t prefix = sizeof TOOL_REPORT_PREFIX - 1;
    if (text.len <= prefix || memcmp(text.str, TOOL_REPORT_PREFIX, prefix) != 0) return NULL;
    return parse((const char *)text.str + prefix, text.len - prefix);
}

/* Copy the first line, and cut it between two characters. */
static void copy_line(char *target, size_t capacity, const char *text, size_t size) {
    size_t used = 0;
    while (used < size && text[used] != '\n' && text[used] != '\r' && text[used] != '\0') ++used;
    if (used >= capacity) {
        used = capacity - 1;
        while (used && ((unsigned char)text[used] & 0xc0) == 0x80) --used;
    }
    memcpy(target, text, used);
    target[used] = '\0';
}

#define COPY(TARGET, TEXT) copy_line(TARGET, sizeof (TARGET), TEXT, strlen(TEXT))

static bool same(const char *a, const char *b) {
    return strcmp(a, b) == 0;
}

/* Describe */

/* Every harness adds its own prefix to an MCP tool. Another server stays visible as "server/tool". */
static void tool_name(Aids_String_Slice name, char out[OFFICE_TOOL_TITLE_CAP]) {
    copy_line(out, OFFICE_TOOL_TITLE_CAP, (const char *)name.str, name.len);
    size_t prefix = sizeof MCP_PREFIX - 1, server = sizeof AGENT_MCP_NAME - 1;
    if (strncmp(out, MCP_PREFIX, prefix) == 0) memmove(out, out + prefix, strlen(out + prefix) + 1);
    if (chat_clanker_tool(name)) {
        const char *at = strstr(out, AGENT_MCP_NAME);
        if (at == NULL) return;
        at += server;
        at += strspn(at, "_-./");
        memmove(out, at, strlen(at) + 1);
        return;
    }
    char *separator = strstr(out, MCP_SEPARATOR);
    if (separator == NULL) return;
    *separator = '/';
    memmove(separator + 1, separator + sizeof MCP_SEPARATOR - 1, strlen(separator + sizeof MCP_SEPARATOR - 1) + 1);
}

/* The file of a call. A patch can change more files. */
static const char *file_path(Json *record, size_t *count) {
    static const char *const keys[] = {"file_path", "filePath", "path", "Path"};
    static const char *const parts[] = {TOOL_REPORT_INPUT, TOOL_REPORT_OUTPUT, TOOL_REPORT_EXTRA};
    *count = 1;
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) {
        Json *part = get(record, parts[i]);
        if (json_object_is_type(part, json_type_array)) {
            *count = json_object_array_length(part);
            part = json_object_array_get_idx(part, 0);
        }
        const char *path = first_field(part, keys, sizeof keys / sizeof *keys);
        if (path != NULL) return path;
    }
    return NULL;
}

static const char *base_name(const char *path) {
    const char *name = platform_path_name(path);
    return name[0] ? name : path;
}

static void describe_file(Office_Tool *tool, Json *record) {
    size_t count;
    const char *path = file_path(record, &count);
    if (path == NULL) return;
    const char *name = base_name(path);
    COPY(tool->target, name);
    if (count > 1) snprintf(tool->note, sizeof tool->note, "and %zu more", count - 1);
    else copy_line(tool->note, sizeof tool->note, path, (size_t)(name - path));
}

static const char *shell_command(Json *record) {
    static const char *const keys[] = {KEY_COMMAND, AGY_KEY_COMMAND};
    const char *command = first_field(get(record, TOOL_REPORT_INPUT), keys, sizeof keys / sizeof *keys);
    if (command != NULL) return command;
    Json *extra = get(record, TOOL_REPORT_EXTRA), *actions = get(extra, KEY_ACTIONS);
    if (json_object_is_type(actions, json_type_array) && json_object_array_length(actions) == 1)
        command = field(json_object_array_get_idx(actions, 0), KEY_COMMAND);
    return command != NULL ? command : field(extra, KEY_COMMAND);
}

static Json *record_result(Json *record);

/* Returns NULL if the value is not an array. */
static Json *list(Json *object, const char *key) {
    Json *value = get(object, key);
    return json_object_is_type(value, json_type_array) ? value : NULL;
}

/* Join the strings of an array in one line. */
static void join(char *out, size_t capacity, Json *array, bool files) {
    size_t used = 0, count = json_object_is_type(array, json_type_array) ? json_object_array_length(array) : 0;
    char line[OFFICE_TOOL_TEXT_CAP * 2] = "";
    for (size_t i = 0; i < count && used < sizeof line; ++i) {
        const char *text = json_object_get_string(json_object_array_get_idx(array, i));
        if (text == NULL) continue;
        used += (size_t)snprintf(line + used, sizeof line - used, "%s%s", !i ? "" : files ? ", " : " ", files ? base_name(text) : text);
    }
    copy_line(out, capacity, line, strlen(line));
}

void office_tool_file_names(Json *paths, char out[OFFICE_TOOL_TEXT_CAP]) {
    join(out, OFFICE_TOOL_TEXT_CAP, paths, true);
}

bool office_tool_is_noise(const Chat_Message *message, const Office_Tool *tool) {
    if (message->tool_state == AGENT_TOOL_FAILED) return false;
    return same(tool->name, AGENT_INITIAL_PROMPT_APPLIED) ||
           (same(tool->name, AGENT_MCP_LIST_SKILLS_TOOL) && tool->reader == TOOL_MCP);
}

static void describe_directory(Office_Tool *tool, Json *record) {
    tool->icon = OFFICE_ICON_DIRECTORY;
    tool->label = "DIRECTORY";
    COPY(tool->target, "Look up the employees");
    Json *result = record_result(record), *agents = list(result, KEY_AGENTS);
    if (agents != NULL) {
        size_t count = json_object_array_length(agents), used = 0;
        snprintf(tool->target, sizeof tool->target, "%zu employee%s", count, count == 1 ? "" : "s");
        char names[OFFICE_TOOL_TEXT_CAP] = "";
        for (size_t i = 0; i < count && used < sizeof names; ++i) {
            const char *name = field(json_object_array_get_idx(agents, i), KEY_NAME);
            used += (size_t)snprintf(names + used, sizeof names - used, "%s%s", i ? ", " : "", name != NULL ? name : "");
        }
        copy_line(tool->note, sizeof tool->note, names, strlen(names));
    }
    json_object_put(result);
}

static void describe_job(Office_Tool *tool, const Chat_Message *message, Json *input) {
    static const struct { const char *name, *verb; } verbs[] = {
        {BACKGROUND_OUTPUT_TOOL, "Read"}, {AGENT_MCP_BACKGROUND_STOP_TOOL, "Stop"}, {AGENT_MCP_BACKGROUND_DELETE_TOOL, "Delete"},
    };
    if (message->background) {
        // The preview is "Background job #1: name".
        const char *text = (const char *)message->preview.str;
        size_t size = message->preview.len, prefix = sizeof BACKGROUND_TOOL_NAME;
        if (size > prefix && memcmp(text, BACKGROUND_TOOL_NAME " ", prefix) == 0) {
            text += prefix;
            size -= prefix;
        }
        char job[OFFICE_TOOL_TEXT_CAP - 8];
        copy_line(job, sizeof job, text, size);
        snprintf(tool->target, sizeof tool->target, "Job %s", job);
        return;
    }
    if (same(tool->name, AGENT_MCP_BACKGROUND_START_TOOL)) {
        COPY(tool->target, "Start a job");
        join(tool->note, sizeof tool->note, get(input, KEY_ARGV), false);
        return;
    }
    COPY(tool->target, "List the jobs");
    for (size_t i = 0; i < sizeof verbs / sizeof *verbs; ++i)
        if (same(tool->name, verbs[i].name))
            snprintf(tool->target, sizeof tool->target, "%s job #%" PRId64, verbs[i].verb, json_object_get_int64(get(input, BACKGROUND_ID_KEY)));
}

/* The first simple argument of a call tells most about it. */
static void describe_argument(Office_Tool *tool, Json *input) {
    if (!json_object_is_type(input, json_type_object)) return;
    json_object_object_foreach(input, key, value) {
        if (json_object_is_type(value, json_type_object) || json_object_is_type(value, json_type_array) || value == NULL) continue;
        char line[OFFICE_TOOL_TEXT_CAP];
        COPY(line, json_object_get_string(value));
        char named[sizeof line * 2];
        snprintf(named, sizeof named, "%.*s: %s", OFFICE_TOOL_TITLE_CAP, key, line);
        COPY(tool->note, named);
        return;
    }
}

void office_tool_describe(const Chat_Message *message, Office_Tool *tool) {
    static const struct { Office_Icon icon; const char *label; } kinds[] = {
        [TOOL_GENERIC] = {OFFICE_ICON_GEAR, "TOOL"},       [TOOL_READ] = {OFFICE_ICON_READ, "READ"},
        [TOOL_EDIT] = {OFFICE_ICON_WRITE, "EDIT"},         [TOOL_SHELL] = {OFFICE_ICON_TERMINAL, "EXEC"},
        [TOOL_SEARCH] = {OFFICE_ICON_SEARCH, "SEARCH"},    [TOOL_WRITE] = {OFFICE_ICON_WRITE, "WRITE"},
        [TOOL_MCP] = {OFFICE_ICON_NETWORK, "MCP"},         [TOOL_TODO] = {OFFICE_ICON_WHITEBOARD, "WHITEBOARD"},
    };
    static const char job_prefix[] = "background_";
    *tool = (Office_Tool){.reader = chat_tool_icon(message->tool_name)};
    tool_name(message->tool_name, tool->name);
    Json *record = read_record(message->text), *input = get(record, TOOL_REPORT_INPUT);
    // Copilot uses a description of the command as the name.
    if (tool->reader == TOOL_GENERIC && shell_command(record) != NULL) tool->reader = TOOL_SHELL;
    tool->icon = kinds[tool->reader].icon;
    tool->label = kinds[tool->reader].label;
    copy_line(tool->target, sizeof tool->target, (const char *)message->preview.str, message->preview.len);
    switch (tool->reader) {
    case TOOL_READ:
    case TOOL_EDIT:
    case TOOL_WRITE:
        describe_file(tool, record);
        break;
    case TOOL_SHELL: {
        const char *command = shell_command(record);
        // The preview has no path of a shell before the command, but it can be shorter.
        if (command != NULL && (!tool->target[0] || field(input, KEY_COMMAND) || field(input, AGY_KEY_COMMAND)))
            COPY(tool->target, command + strspn(command, " \t\r\n"));
        break;
    }
    case TOOL_MCP:
        if (message->background || (chat_clanker_tool(message->tool_name) && !strncmp(tool->name, job_prefix, sizeof job_prefix - 1))) {
            tool->icon = OFFICE_ICON_SERVER_RACK;
            tool->label = "SERVER RACK";
            describe_job(tool, message, input);
        } else if (same(tool->name, AGENT_MCP_ATTACH_TOOL) || same(tool->name, AGENT_MCP_PREVIEW_TOOL)) {
            tool->icon = OFFICE_ICON_PRINTER;
            tool->label = "PRINTER";
            const char *path = field(input, "path");
            if (path != NULL) COPY(tool->target, base_name(path));
            else office_tool_file_names(get(input, KEY_PATHS), tool->target);
        } else if (same(tool->name, AGENT_MCP_LIST_TOOL)) {
            describe_directory(tool, record);
        } else {
            COPY(tool->target, tool->name);
            describe_argument(tool, input);
        }
        break;
    case TOOL_GENERIC:
        COPY(tool->note, tool->target);
        COPY(tool->target, tool->name);
        break;
    default: break;
    }
    if (!tool->target[0]) COPY(tool->target, tool->name);
    json_object_put(record);
}

/* Body */

static bool add(Aids_String_Builder *out, const char *text) {
    return aids_string_builder_append(out, "%s", text) == AIDS_OK;
}

static Json *parse_object(const char *text) {
    Json *json = text != NULL ? parse(text, strlen(text)) : NULL;
    if (json_object_is_type(json, json_type_object)) return json;
    json_object_put(json);
    return NULL;
}

/* Find the result of an MCP tool. The harnesses wrap the same object in different ways. Free it with json_object_put. */
static Json *tool_result(Json *value, int depth) {
    if (value == NULL || depth > VALUE_DEPTH_LIMIT) return NULL;
    if (json_object_is_type(value, json_type_string)) return parse_object(json_object_get_string(value));
    if (json_object_is_type(value, json_type_array)) return tool_result(json_object_array_get_idx(value, 0), depth + 1);
    Json *structured = get(value, KEY_STRUCTURED);
    if (json_object_is_type(structured, json_type_object)) return json_object_get(structured);
    Json *inner = get(value, KEY_CONTENT);
    return tool_result(inner != NULL ? inner : get(value, KEY_TEXT), depth + 1);
}

static Json *record_result(Json *record) {
    Json *result = tool_result(get(record, TOOL_REPORT_OUTPUT), 0);
    return result != NULL ? result : tool_result(get(record, TOOL_REPORT_EXTRA), 0);
}

/* Write a value as lines of "name: value", not as JSON. */
static bool add_value(Aids_String_Builder *out, const char *key, Json *value, int depth) {
    if (depth > VALUE_DEPTH_LIMIT) return add(out, "...\n");
    int indent = 2 * depth;
    if (json_object_is_type(value, json_type_object)) {
        if (key != NULL && aids_string_builder_append(out, "%*s%s:\n", indent, "", key) != AIDS_OK) return false;
        json_object_object_foreach(value, name, item)
            if (!add_value(out, name, item, depth + (key != NULL))) return false;
        return true;
    }
    if (json_object_is_type(value, json_type_array)) {
        size_t count = json_object_array_length(value);
        if (key != NULL && aids_string_builder_append(out, "%*s%s:%s\n", indent, "", key, count ? "" : " none") != AIDS_OK) return false;
        for (size_t i = 0; i < count; ++i) {
            Json *item = json_object_array_get_idx(value, i);
            bool nested = json_object_is_type(item, json_type_object) || json_object_is_type(item, json_type_array);
            if (nested ? (i && !add(out, "\n")) || !add_value(out, NULL, item, depth + 1)
                       : !add_value(out, "-", item, depth + 1)) return false;
        }
        return true;
    }
    const char *text = value != NULL ? json_object_get_string(value) : "none";
    const char *separator = key == NULL ? "" : same(key, "-") ? " " : strchr(text, '\n') != NULL ? ":\n" : ": ";
    return aids_string_builder_append(out, "%*s%s%s%s\n", indent, "", key != NULL ? key : "", separator, text) == AIDS_OK;
}

static void status_text(Todo_Status status, char out[STATUS_CAP]) {
    const char *label = todo_status_label(status);
    size_t i = 0;
    for (; label[i] && i + 1 < STATUS_CAP; ++i) out[i] = (char)toupper((unsigned char)label[i]);
    out[i] = '\0';
}

bool office_tool_status(const char *text, Todo_Status *status) {
    for (int i = 0; i < TODO_STATUS_COUNT; ++i) {
        char label[STATUS_CAP];
        status_text((Todo_Status)i, label);
        if (!same(text, label)) continue;
        *status = (Todo_Status)i;
        return true;
    }
    return false;
}

static bool add_status(Aids_String_Builder *out, Json *todo) {
    Todo_Status status;
    if (!todo_parse_status(field(todo, TODO_STATUS), &status)) return true;
    char label[STATUS_CAP];
    status_text(status, label);
    return aids_string_builder_append(out, "`%s` ", label) == AIDS_OK;
}

static const char *assignee(Json *todo, const char *(*agent_name)(uint32_t id), char fallback[32]) {
    int64_t id = json_object_get_int64(get(todo, TODO_ASSIGNED));
    if (id <= 0 || id > UINT32_MAX) return "Unassigned";
    const char *name = agent_name((uint32_t)id);
    if (name != NULL) return name;
    snprintf(fallback, 32, "Agent #%" PRId64, id);
    return fallback;
}

/* A to-do is a ticket: the status, the number and the title, the assignee, the action, and the description. */
static bool add_ticket(Aids_String_Builder *out, const Chat_Message *message, Json *todo, const char *(*agent_name)(uint32_t id)) {
    char name[32];
    int64_t id = json_object_get_int64(get(todo, TODO_ID)), parent = json_object_get_int64(get(todo, TODO_PARENT));
    const char *title = field(todo, TODO_TITLE), *description = field(todo, TODO_DESCRIPTION);
    if (!add_status(out, todo)) return false;
    if (id && aids_string_builder_append(out, "**#%" PRId64 "** ", id) != AIDS_OK) return false;
    if (title != NULL && aids_string_builder_append(out, "**%s**", title) != AIDS_OK) return false;
    if (!add(out, "\n\n")) return false;
    // A deleted to-do has only a number.
    if (title != NULL && aids_string_builder_append(out, "- Assignee: %s\n", assignee(todo, agent_name, name)) != AIDS_OK) return false;
    if (parent && aids_string_builder_append(out, "- Subtask of: #%" PRId64 "\n", parent) != AIDS_OK) return false;
    if (message->preview.len && aids_string_builder_append(out, "- Action: %.*s\n", (int)message->preview.len, (const char *)message->preview.str) != AIDS_OK) return false;
    return description == NULL || !description[0] || aids_string_builder_append(out, "\n%s\n", description) == AIDS_OK;
}

static bool add_tickets(Aids_String_Builder *out, Json *tasks, const char *(*agent_name)(uint32_t id)) {
    size_t count = json_object_array_length(tasks);
    if (!count) return add(out, "The whiteboard has no to-dos here.\n");
    for (size_t i = 0; i < count && i < LIST_LIMIT; ++i) {
        Json *todo = json_object_array_get_idx(tasks, i);
        const char *title = field(todo, TODO_TITLE);
        char name[32];
        if (!add(out, "- ") || !add_status(out, todo) ||
            aids_string_builder_append(out, "**#%" PRId64 "** %s (%s)\n", json_object_get_int64(get(todo, TODO_ID)), title != NULL ? title : "",
                                       assignee(todo, agent_name, name)) != AIDS_OK) return false;
    }
    return count <= LIST_LIMIT || aids_string_builder_append(out, "\nand %zu more\n", count - LIST_LIMIT) == AIDS_OK;
}

static bool todo_body(const Chat_Message *message, const Office_Tool *tool, const char *(*agent_name)(uint32_t id),
                      Json *record, Json *result, Office_Tool_Body *body, Aids_String_Builder *text) {
    static const struct { const char *name, *title; } titles[] = {
        {TODO_CREATE_TOOL, "NEW TO-DO"}, {TODO_LIST_TOOL, "TO-DOS"}, {TODO_GET_TOOL, "TO-DO"},
        {TODO_CLAIM_TOOL, "CLAIMED TO-DO"}, {TODO_UPDATE_TOOL, "UPDATED TO-DO"}, {TODO_DELETE_TOOL, "DELETED TO-DO"},
    };
    for (size_t i = 0; i < sizeof titles / sizeof *titles; ++i)
        if (same(tool->name, titles[i].name)) snprintf(body->title, sizeof body->title, "WHITEBOARD \u00b7 %s", titles[i].title);
    body->markdown = true;
    Json *tasks = get(result, KEY_TASKS), *progress = get(result, KEY_PROGRESS);
    if (json_object_is_type(tasks, json_type_array)) {
        snprintf(body->fact, sizeof body->fact, "%" PRId64 "/%" PRId64 " done", json_object_get_int64(get(progress, KEY_COMPLETED)),
                 json_object_get_int64(get(progress, KEY_TOTAL)));
        return add_tickets(text, tasks, agent_name);
    }
    // Without a result, the call is active or it failed. Then the input has the facts.
    Json *todo = result != NULL ? result : get(record, TOOL_REPORT_INPUT);
    int64_t id = json_object_get_int64(get(todo, TODO_ID));
    if (id) snprintf(body->fact, sizeof body->fact, "#%" PRId64, id);
    return add_ticket(text, message, todo, agent_name);
}

static bool add_command(Aids_String_Builder *out, const char *command, Office_Tool_Body *body) {
    static const char prompt[] = "$ ";
    body->command = sizeof prompt - 1 + strlen(command);
    return add(out, prompt) && add(out, command) && add(out, "\n");
}

static void upper(char *text) {
    for (; *text; ++text) *text = *text == '_' ? ' ' : (char)toupper((unsigned char)*text);
}

static bool add_agents(Json *result, Json *agents, Office_Tool_Body *body, Aids_Array *items) {
    size_t count = json_object_array_length(agents);
    int64_t self = json_object_get_int64(get(result, KEY_SELF));
    COPY(body->title, "OFFICE DIRECTORY \u00b7 " AGENT_MCP_LIST_TOOL);
    snprintf(body->fact, sizeof body->fact, "%zu / %d DESKS", count, OFFICE_DESK_COUNT);
    for (size_t i = 0; i < count; ++i) {
        Json *agent = json_object_array_get_idx(agents, i);
        const char *name = field(agent, KEY_NAME), *state = field(agent, KEY_STATE);
        const char *harness = field(agent, KEY_HARNESS), *model = field(agent, KEY_MODEL);
        Office_Tool_Item item = {.kind = OFFICE_ITEM_AGENT, .id = (uint32_t)json_object_get_int64(get(agent, KEY_AGENT_ID)),
                                 .parent = (uint32_t)json_object_get_int64(get(agent, KEY_PARENT)), .state = AGENT_TOOL_UNFINISHED};
        item.self = item.id == self;
        if (state != NULL) {
            // "waiting_for_user" is too long for a pill.
            copy_line(item.pill, sizeof item.pill, state, strcspn(state, "_"));
            if (same(state, "active")) item.state = AGENT_TOOL_RUNNING;
            upper(item.pill);
        }
        COPY(item.title, name != NULL ? name : "");
        snprintf(item.detail, sizeof item.detail, "%s / %s", harness != NULL ? harness : "", model != NULL ? model : "");
        if (aids_array_append(items, &item) != AIDS_OK) return false;
    }
    return true;
}

static void exit_pill(Office_Tool_Item *item, int code) {
    snprintf(item->pill, sizeof item->pill, "EXIT %d", code);
    item->state = code ? AGENT_TOOL_FAILED : AGENT_TOOL_COMPLETE;
}

/* The result has only the name of the program. command is the full command, or NULL. */
static bool add_job(Json *job, const char *command, Aids_Array *items) {
    static const struct { const char *state; Agent_Tool_State color; } ends[] = {
        {"cancelled", AGENT_TOOL_UNFINISHED}, {"timed_out", AGENT_TOOL_FAILED}, {"terminated", AGENT_TOOL_FAILED}, {"failed", AGENT_TOOL_FAILED},
    };
    const char *state = field(job, BACKGROUND_STATE_KEY);
    if (command == NULL) command = field(job, KEY_COMMAND);
    Json *code = get(job, KEY_EXIT_CODE);
    Office_Tool_Item item = {.kind = OFFICE_ITEM_JOB, .id = (uint32_t)json_object_get_int64(get(job, BACKGROUND_ID_KEY)), .state = AGENT_TOOL_RUNNING};
    COPY(item.title, command != NULL ? command : "");
    if (code != NULL) exit_pill(&item, json_object_get_int(code));
    else if (state != NULL) {
        COPY(item.pill, same(state, "running") ? "run" : state);
        upper(item.pill);
        for (size_t i = 0; i < sizeof ends / sizeof *ends; ++i) if (same(state, ends[i].state)) item.state = ends[i].color;
    }
    return aids_array_append(items, &item) == AIDS_OK;
}

/* Returns false if there is no result with jobs. */
static bool rack_body(const Office_Tool *tool, Json *result, Office_Tool_Body *body, Aids_Array *items, Aids_String_Builder *text, bool *ok) {
    Json *jobs = list(result, BACKGROUND_JOBS_KEY);
    int64_t id = json_object_get_int64(get(result, BACKGROUND_ID_KEY));
    if (jobs != NULL) {
        size_t count = json_object_array_length(jobs);
        COPY(body->title, "BACKGROUND JOBS");
        snprintf(body->fact, sizeof body->fact, "%zu job%s", count, count == 1 ? "" : "s");
        *ok = count || add(text, "The server rack has no jobs of this agent.\n");
        for (size_t i = 0; i < count && *ok; ++i) *ok = add_job(json_object_array_get_idx(jobs, i), NULL, items);
        return true;
    }
    if (!id || get(result, BACKGROUND_STATE_KEY) == NULL) return false;
    snprintf(body->title, sizeof body->title, "SERVER RACK \u00b7 JOB #%" PRId64, id);
    *ok = add_job(result, same(tool->name, AGENT_MCP_BACKGROUND_START_TOOL) ? tool->note : NULL, items);
    const char *error = field(result, KEY_ERROR), *output = field(result, KEY_OUTPUT);
    if (error != NULL) *ok = *ok && add(text, error) && add(text, "\n");
    if (same(tool->name, BACKGROUND_OUTPUT_TOOL)) *ok = *ok && add(text, output != NULL && output[0] ? output : "No output.\n");
    return true;
}

/* A finished job. The preview is "Background job #1: command" and the output has the exit code. */
static bool notice_body(const Chat_Message *message, Json *record, Aids_Array *items, bool *ok) {
    static const char number[] = BACKGROUND_TOOL_NAME " #", code[] = BACKGROUND_EXIT_DETAIL;
    char preview[OFFICE_TOOL_TEXT_CAP];
    copy_line(preview, sizeof preview, (const char *)message->preview.str, message->preview.len);
    const char *detail = field(record, TOOL_REPORT_OUTPUT);
    if (detail == NULL || strncmp(preview, number, sizeof number - 1) != 0) return false;
    char *end;
    Office_Tool_Item item = {.kind = OFFICE_ITEM_JOB, .id = (uint32_t)strtoul(preview + sizeof number - 1, &end, 10), .state = message->tool_state};
    if (strncmp(end, ": ", 2) != 0) return false;
    COPY(item.title, end + 2);
    if (!strncmp(detail, code, sizeof code - 1)) exit_pill(&item, atoi(detail + sizeof code - 1));
    else COPY(item.pill, message->tool_state == AGENT_TOOL_UNFINISHED ? "CANCELLED" : message->tool_state == AGENT_TOOL_FAILED ? "FAILED" : "DONE");
    *ok = aids_array_append(items, &item) == AIDS_OK;
    return true;
}

static bool mcp_body(const Office_Tool *tool, Json *record, Json *result, Office_Tool_Body *body, Aids_Array *items, Aids_String_Builder *text) {
    Json *agents = tool->icon == OFFICE_ICON_DIRECTORY ? list(result, KEY_AGENTS) : NULL;
    if (agents != NULL) return add_agents(result, agents, body, items);
    bool ok = true;
    if (tool->icon == OFFICE_ICON_SERVER_RACK && rack_body(tool, result, body, items, text, &ok)) return ok;
    Json *input = get(record, TOOL_REPORT_INPUT);
    const char *state = field(result, KEY_STATE);
    snprintf(body->title, sizeof body->title, "%s \u00b7 %s", tool->label, tool->name);
    if (state != NULL) COPY(body->fact, state);
    if (same(tool->name, AGENT_MCP_BACKGROUND_START_TOOL)) {
        if (!add_command(text, tool->note, body)) return false;
    } else if (json_object_is_type(input, json_type_object) && json_object_object_length(input) &&
        (!add_value(text, NULL, input, 0) || !add(text, "\n"))) return false;
    return result == NULL || add_value(text, NULL, result, 0);
}

bool office_tool_body(const Chat_Message *message, const Office_Tool *tool, const char *(*agent_name)(uint32_t id),
                      Office_Tool_Body *body, Aids_Array *items, Aids_String_Builder *text) {
    *body = (Office_Tool_Body){0};
    bool failed = message->tool_state == AGENT_TOOL_FAILED, ok = true, structured = false;
    Json *record = read_record(message->text), *result = NULL;
    if (tool->reader == TOOL_TODO || (tool->reader == TOOL_MCP && !message->background)) {
        result = record_result(record);
        ok = tool->reader == TOOL_TODO ? todo_body(message, tool, agent_name, record, result, body, text)
                                       : mcp_body(tool, record, result, body, items, text);
    } else if (message->background) {
        structured = notice_body(message, record, items, &ok);
    } else if (tool->reader == TOOL_SHELL) {
        const char *command = shell_command(record);
        ok = add_command(text, command != NULL ? command : tool->target, body);
    }
    // The text of a result that is not an object is an error or plain output.
    if (ok && result == NULL && !structured && (get(record, TOOL_REPORT_OUTPUT) != NULL || get(record, TOOL_REPORT_EXTRA) != NULL || record == NULL)) {
        if (body->markdown) ok = add(text, "\n---\n\n");
        ok = ok && chat_tool_display(message->text, tool->reader, failed, &body->display, text);
    } else if (ok) ok = chat_tool_display(message->text, tool->reader, failed, &body->display, NULL);
    json_object_put(result);

    const Tool_Display *display = &body->display;
    switch (tool->reader) {
    case TOOL_SHELL:
        COPY(body->title, "SHELL OUTPUT");
        if (message->tool_state == AGENT_TOOL_COMPLETE) COPY(body->fact, EXIT_PREFIX "0");
        else if (!strncmp(display->meta, EXIT_PREFIX, sizeof EXIT_PREFIX - 1))
            copy_line(body->fact, sizeof body->fact, display->meta, sizeof EXIT_PREFIX - 1 + strcspn(display->meta + sizeof EXIT_PREFIX - 1, " "));
        break;
    case TOOL_READ:
        COPY(body->title, "FILE INSPECTOR");
        COPY(body->fact, display->meta);
        break;
    case TOOL_EDIT:
    case TOOL_WRITE:
        snprintf(body->title, sizeof body->title, "%s \u00b7 %.*s", display->diff ? "DIFF" : "FILE",
                 OFFICE_TOOL_TEXT_CAP / 2, tool->target);
        break;
    case TOOL_SEARCH:
        COPY(body->title, "SEARCH RESULTS");
        COPY(body->fact, display->meta);
        break;
    case TOOL_GENERIC:
        COPY(body->title, tool->name);
        break;
    default:
        if (message->background) COPY(body->title, "SERVER RACK \u00b7 FINISHED JOB");
        break;
    }
    if (display->diff && !display->counts_incomplete)
        snprintf(body->fact, sizeof body->fact, "+%zu -%zu", display->added, display->removed);
    json_object_put(record);
    return ok;
}
