#include "agent_workspace.h"
#include "state_writer.h"

#include <errno.h>
#include <limits.h>
#include <openssl/sha.h>
#include <stdlib.h>
#include <string.h>

#define WORKSPACE_KEY_SIZE (2 * SHA256_DIGEST_LENGTH + 1)
#define WORKSPACE_LOCK "agents.lock"
#define WORKSPACE_STATE "agents.json"
#define WORKSPACE_TEMP "agents.tmp"
#define OVERSEER_KEY "overseer"
#define OVERSEER_CWD "cwd"
#define CATALOG_LOCK "namespaces.lock"
#define CATALOG_STATE "namespaces.json"
#define CATALOG_TEMP "namespaces.tmp"

bool agent_read_clanker_setting(const char *file, char **data, size_t *size, size_t limit) {
    Platform_State *state = platform_state_open(AGENT_STATE_DIRECTORY, NULL, NULL);
    if (!state) return false;
    bool ok = platform_state_read(state, file, data, size, limit);
    platform_state_close(state);
    return ok;
}

static bool workspace_key(const char *cwd, char key[WORKSPACE_KEY_SIZE]) {
    static const char hex[] = "0123456789abcdef";
    unsigned char digest[SHA256_DIGEST_LENGTH];
    if (!platform_path_is_absolute(cwd)) { errno = EINVAL; return false; }
    if (!SHA256((const unsigned char *)cwd, strlen(cwd), digest)) { errno = EIO; return false; }
    for (size_t i = 0; i < sizeof digest; ++i) {
        key[2 * i] = hex[digest[i] >> 4];
        key[2 * i + 1] = hex[digest[i] & 15];
    }
    key[2 * sizeof digest] = '\0';
    return true;
}

static bool open_folder(Agent_Workspace *workspace, const char *app, const char *cwd, const char *lock) {
    *workspace = (Agent_Workspace){0};
    char key[WORKSPACE_KEY_SIZE];
    if (!workspace_key(cwd, key)) return false;
    workspace->state = platform_state_open(app, key, lock);
    return workspace->state != NULL;
}

bool agent_workspace_open(Agent_Workspace *workspace, const char *cwd) {
    return open_folder(workspace, AGENT_STATE_DIRECTORY, cwd, WORKSPACE_LOCK);
}

bool agent_office_workspace_open(Agent_Workspace *workspace, const char *cwd) {
    return open_folder(workspace, AGENT_OFFICE_STATE_DIRECTORY, cwd, WORKSPACE_LOCK);
}

bool agent_office_workspace_view(Agent_Workspace *workspace, const char *cwd) {
    return open_folder(workspace, AGENT_OFFICE_STATE_DIRECTORY, cwd, NULL);
}

bool agent_overseer_workspace_open(Agent_Workspace *workspace, char *cwd, size_t capacity) {
    *workspace = (Agent_Workspace){.state = platform_state_open(AGENT_STATE_DIRECTORY, OVERSEER_KEY, WORKSPACE_LOCK)};
    return workspace->state && platform_state_directory(workspace->state, OVERSEER_CWD, cwd, capacity);
}

bool agent_namespace_catalog_open(Agent_Workspace *workspace) {
    *workspace = (Agent_Workspace){.state = platform_state_open(AGENT_STATE_DIRECTORY, NULL, CATALOG_LOCK), .catalog = true};
    return workspace->state != NULL;
}

bool agent_workspace_read(Agent_Workspace workspace, struct json_object **state) {
    *state = NULL;
    char *text;
    size_t size;
    if (!(workspace.catalog ? platform_state_read(workspace.state, CATALOG_STATE, &text, &size, INT_MAX - 1)
                            : state_writer_read(workspace.state, WORKSPACE_STATE, &text, &size, INT_MAX - 1))) return false;
    if (!text) return true;
    struct json_tokener *parser = json_tokener_new();
    if (!parser) { free(text); return false; }
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    *state = json_tokener_parse_ex(parser, text, (int)size);
    bool ok = json_tokener_get_error(parser) == json_tokener_success &&
              json_tokener_get_parse_end(parser) == size && json_object_is_type(*state, json_type_object);
    json_tokener_free(parser);
    free(text);
    if (!ok) {
        json_object_put(*state);
        *state = NULL;
        errno = EINVAL;
    }
    return ok;
}

bool agent_workspace_write(Agent_Workspace workspace, struct json_object *state) {
    size_t size;
    const char *text = json_object_to_json_string_length(state, JSON_C_TO_STRING_PLAIN, &size);
    if (!text) { errno = ENOMEM; return false; }
    if (size >= INT_MAX) { errno = EFBIG; return false; }
    // The catalog lock is held only for one short transaction, so its write stays synchronous.
    if (workspace.catalog) return platform_state_replace(workspace.state, CATALOG_STATE, CATALOG_TEMP, text, size);
    return state_writer_replace(workspace.state, WORKSPACE_STATE, WORKSPACE_TEMP, text, size);
}

void agent_workspace_close(Agent_Workspace workspace) {
    // Keep the lock until queued writes are on disk.
    if (workspace.state) state_writer_flush(workspace.state);
    platform_state_close(workspace.state);
}
