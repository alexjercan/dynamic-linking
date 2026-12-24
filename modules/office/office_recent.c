#define _POSIX_C_SOURCE 200809L

#include "office_recent.h"

#include "../agent/agent_workspace.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define RECENT_LOCK "recent.lock"
#define RECENT_FILE "recent.json"
#define RECENT_TEMP "recent.tmp"
#define RECENT_FILE_LIMIT (OFFICE_RECENT_LIMIT * PATH_MAX * 6) // JSON can need six bytes for one.
#define KEY_FOLDERS "folders"

void office_recent_free(Office_Recent *recent) {
    for (size_t i = 0; i < recent->count; ++i) free(recent->paths[i]);
    *recent = (Office_Recent){0};
}

static bool decode(json_object *root, Office_Recent *recent) {
    json_object *folders;
    if (!json_object_is_type(root, json_type_object) || !json_object_object_get_ex(root, KEY_FOLDERS, &folders) ||
        !json_object_is_type(folders, json_type_array) || json_object_array_length(folders) > OFFICE_RECENT_LIMIT) return false;
    for (size_t i = 0; i < json_object_array_length(folders); ++i) {
        json_object *entry = json_object_array_get_idx(folders, i);
        if (!json_object_is_type(entry, json_type_string)) return false;
        const char *path = json_object_get_string(entry);
        if (!platform_path_is_absolute(path) || strlen(path) >= PATH_MAX) return false;
        if ((recent->paths[recent->count] = strdup(path)) == NULL) return false;
        ++recent->count;
    }
    return true;
}

static bool read_list(Platform_State *state, Office_Recent *recent) {
    char *text;
    size_t size;
    *recent = (Office_Recent){0};
    if (!platform_state_read(state, RECENT_FILE, &text, &size, RECENT_FILE_LIMIT)) return false;
    if (text == NULL) return true;
    json_tokener *parser = json_tokener_new();
    if (parser == NULL) { free(text); errno = ENOMEM; return false; }
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    json_object *root = json_tokener_parse_ex(parser, text, (int)size);
    bool ok = json_tokener_get_error(parser) == json_tokener_success &&
              json_tokener_get_parse_end(parser) == size && decode(root, recent);
    json_tokener_free(parser);
    free(text);
    json_object_put(root);
    if (!ok) {
        office_recent_free(recent);
        errno = EINVAL;
    }
    return ok;
}

bool office_recent_load(Office_Recent *recent) {
    office_recent_free(recent);
    Platform_State *state = platform_state_open(AGENT_OFFICE_STATE_DIRECTORY, NULL, NULL);
    bool ok = state != NULL && read_list(state, recent);
    platform_state_close(state);
    return ok;
}

static bool append(json_object *folders, const char *path) {
    json_object *entry = json_object_new_string(path);
    if (entry != NULL && json_object_array_add(folders, entry) == 0) return true;
    json_object_put(entry);
    return false;
}

static bool write_list(Platform_State *state, const Office_Recent *recent, const char *path, bool first) {
    json_object *root = json_object_new_object(), *folders = json_object_new_array();
    bool ok = root != NULL && folders != NULL && json_object_object_add(root, KEY_FOLDERS, folders) == 0;
    if (!ok) json_object_put(folders);
    if (ok && first) ok = append(folders, path);
    for (size_t i = 0; ok && i < recent->count && json_object_array_length(folders) < OFFICE_RECENT_LIMIT; ++i)
        if (strcmp(recent->paths[i], path) != 0) ok = append(folders, recent->paths[i]);
    size_t size = 0;
    const char *text = ok ? json_object_to_json_string_length(root, JSON_C_TO_STRING_PLAIN, &size) : NULL;
    ok = text != NULL && platform_state_replace(state, RECENT_FILE, RECENT_TEMP, text, size);
    json_object_put(root);
    return ok;
}

/* Take the path out, and put it back at the start if first is true. A file that is not valid stays as it is. */
static bool change(const char *path, bool first) {
    Platform_State *state = platform_state_open(AGENT_OFFICE_STATE_DIRECTORY, NULL, RECENT_LOCK);
    if (state == NULL) return false;
    Office_Recent recent;
    bool ok = read_list(state, &recent) && write_list(state, &recent, path, first);
    int error = errno;
    office_recent_free(&recent);
    platform_state_close(state);
    errno = error;
    return ok;
}

bool office_recent_add(const char *path) {
    return change(path, true);
}

bool office_recent_remove(const char *path) {
    return change(path, false);
}
