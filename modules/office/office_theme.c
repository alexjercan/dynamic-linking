#include "office_theme.h"
#include "../../vendor/aids.h"

#include <json-c/json.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define THEME_DIRECTORY "assets/office/themes"
#define THEME_EXTENSION ".json"
#define KEY_NAME "name"
#define KEY_COLORS "colors"
#define COLOR_FORMAT "#rrggbb or #rrggbbaa"
#define OPAQUE_LENGTH 7
#define ALPHA_LENGTH 9

static const struct {
    const char *key;
    size_t offset;
} fields[] = {
#define OFFICE_THEME_KEY(NAME) {#NAME, offsetof(Office_Theme, NAME)},
    OFFICE_THEME_COLORS(OFFICE_THEME_KEY)
#undef OFFICE_THEME_KEY
};
#define FIELD_COUNT (sizeof fields / sizeof fields[0])

static Office_Theme themes[OFFICE_THEME_LIMIT];
static size_t theme_count, selected;
static char error[512];

AIDS_PRINTF_FORMAT(1, 2)
static bool fail(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(error, sizeof error, format, args);
    va_end(args);
    return false;
}

static bool read_color(json_object *value, Color *color) {
    if (!json_object_is_type(value, json_type_string)) return false;
    const char *text = json_object_get_string(value);
    size_t length = (size_t)json_object_get_string_len(value);
    if ((length != OPAQUE_LENGTH && length != ALPHA_LENGTH) || text[0] != '#' ||
        strspn(text + 1, "0123456789abcdefABCDEF") != length - 1) return false;
    uint32_t number = (uint32_t)strtoul(text + 1, NULL, 16);
    *color = GetColor(length == ALPHA_LENGTH ? number : number << 8 | 0xff);
    return true;
}

static bool read_theme(json_object *root, const char *path, Office_Theme *theme) {
    json_object *name, *colors, *value;
    if (!json_object_is_type(root, json_type_object)) return fail("%s must contain an object", path);
    if (!json_object_object_get_ex(root, KEY_NAME, &name) || !json_object_is_type(name, json_type_string) ||
        !json_object_get_string_len(name) || (size_t)json_object_get_string_len(name) >= sizeof theme->name)
        return fail("%s needs a \"" KEY_NAME "\" of 1 to %zu bytes", path, sizeof theme->name - 1);
    snprintf(theme->name, sizeof theme->name, "%s", json_object_get_string(name));
    if (!json_object_object_get_ex(root, KEY_COLORS, &colors) || !json_object_is_type(colors, json_type_object))
        return fail("%s needs a \"" KEY_COLORS "\" object", path);
    for (size_t i = 0; i < FIELD_COUNT; ++i) {
        if (!json_object_object_get_ex(colors, fields[i].key, &value))
            return fail("%s has no color \"%s\"", path, fields[i].key);
        if (!read_color(value, (Color *)((char *)theme + fields[i].offset)))
            return fail("%s: the color \"%s\" must be " COLOR_FORMAT, path, fields[i].key);
    }
    // All known colors are present, so more keys mean a wrong name.
    if ((size_t)json_object_object_length(colors) != FIELD_COUNT) return fail("%s has an unknown color", path);
    return true;
}

static bool load_theme(const char *path, Office_Theme *theme) {
    const char *id = GetFileNameWithoutExt(path);
    if (strlen(id) >= sizeof theme->id) return fail("%s has a name that is too long", path);
    snprintf(theme->id, sizeof theme->id, "%s", id);
    int size;
    unsigned char *text = LoadFileData(path, &size);
    if (text == NULL) return fail("Could not read %s", path);
    while (size > 0 && (text[size - 1] == '\n' || text[size - 1] == '\r' || text[size - 1] == ' ')) --size;
    json_tokener *parser = json_tokener_new();
    json_object *root = NULL;
    bool ok = false;
    if (parser != NULL) {
        json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
        root = json_tokener_parse_ex(parser, (const char *)text, size);
        ok = json_tokener_get_error(parser) == json_tokener_success && json_tokener_get_parse_end(parser) == (size_t)size;
        json_tokener_free(parser);
    }
    UnloadFileData(text);
    ok = ok ? read_theme(root, path, theme) : fail("%s is not valid JSON", path);
    json_object_put(root);
    return ok;
}

static int compare_themes(const void *a, const void *b) {
    return strcmp(((const Office_Theme *)a)->id, ((const Office_Theme *)b)->id);
}

const char *office_themes_load(void) {
    theme_count = selected = 0;
    FilePathList files = LoadDirectoryFilesEx(THEME_DIRECTORY, THEME_EXTENSION, false);
    bool ok = files.count <= OFFICE_THEME_LIMIT ||
              fail(THEME_DIRECTORY " has more than %d themes", OFFICE_THEME_LIMIT);
    for (unsigned int i = 0; ok && i < files.count; ++i) ok = load_theme(files.paths[i], &themes[i]);
    if (ok) {
        theme_count = files.count;
        qsort(themes, theme_count, sizeof themes[0], compare_themes);
        ok = office_theme_select(OFFICE_THEME_DEFAULT) ||
             fail("Could not find " THEME_DIRECTORY "/" OFFICE_THEME_DEFAULT THEME_EXTENSION);
    }
    UnloadDirectoryFiles(files);
    if (ok) return NULL;
    theme_count = 0;
    TraceLog(LOG_ERROR, "OFFICE: %s", error);
    return error;
}

size_t office_theme_count(void) {
    return theme_count;
}

const Office_Theme *office_theme_at(size_t index) {
    return &themes[index];
}

bool office_theme_select(const char *id) {
    for (size_t i = 0; i < theme_count; ++i) {
        if (strcmp(themes[i].id, id) != 0) continue;
        selected = i;
        return true;
    }
    return false;
}

const Office_Theme *office_theme(void) {
    return &themes[selected];
}
