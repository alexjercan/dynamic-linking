#include "model_catalog.h"
#include "agent_protocol.h"
#include "agent_workspace.h"
#include "platform.h"

#include <json-c/json.h>
#include <stdlib.h>
#include <string.h>

#define MODEL_STATE_LOCK "models.lock"
#define MODEL_STATE_TEMP "models.json.tmp"
#define MODEL_STATE_LIMIT (6 * sizeof(Model_Catalog) + 4096)
#define MODEL_KEY_ID "id"
#define MODEL_KEY_LABEL "label"

static const char *const harness_ids[MODEL_HARNESS_COUNT] = {
    [MODEL_HARNESS_PI] = AGENT_PROVIDER_PI,
    [MODEL_HARNESS_CLAUDE] = AGENT_PROVIDER_CLAUDE,
    [MODEL_HARNESS_AGY] = AGENT_PROVIDER_AGY,
    [MODEL_HARNESS_CODEX] = AGENT_PROVIDER_CODEX,
    [MODEL_HARNESS_COPILOT] = AGENT_PROVIDER_COPILOT,
};

static const Model_Catalog initial_catalog = {.lists = {
    [MODEL_HARNESS_PI] = {1, {{"gemma/gemma-4-12B-it-qat", "Gemma 4 12B (llama.cpp)"}}},
    [MODEL_HARNESS_CLAUDE] = {3, {{"opus", "Claude Opus"}, {"sonnet", "Claude Sonnet"}, {"haiku", "Claude Haiku"}}},
    [MODEL_HARNESS_AGY] = {1, {{"gemini-4-neon", "Gemini 4 Neon"}}},
    [MODEL_HARNESS_CODEX] = {2, {{"gpt-6.2-sol", "GPT 6.2 Sol"}, {"gpt-6-luna", "GPT 6 Luna"}}},
    [MODEL_HARNESS_COPILOT] = {1, {{"auto", "Copilot Auto"}}},
}};

static bool valid_label(const char *label) {
    for (const unsigned char *p = (const unsigned char *)label; *p; ++p) {
        if (*p < ' ' || *p == 127) return false;
    }
    return true;
}

static const char *add_model(Model_List *list, Model_Harness harness, const char *id, const char *label) {
    if (strlen(id) >= AGENT_MODEL_CAP || !agent_protocol_valid_config(harness_ids[harness], id, AGENT_THINKING_MEDIUM))
        return harness == MODEL_HARNESS_PI ? "Enter a Pi model ID in provider/model format." : "Enter a valid model ID.";
    if (strlen(label) >= AGENT_MODEL_CAP || !valid_label(label)) return "Enter a valid display name.";
    for (size_t i = 0; i < list->count; ++i) {
        if (strcmp(list->items[i].id, id) == 0) return "This model ID is already in the list.";
    }
    if (list->count == MODEL_LIST_CAP) return "This harness has reached the model limit.";
    Catalog_Model *model = &list->items[list->count++];
    strcpy(model->id, id);
    strcpy(model->label, label);
    return NULL;
}

static const char *model_string(json_object *entry, const char *key, bool optional) {
    json_object *field;
    if (!json_object_object_get_ex(entry, key, &field)) return optional ? "" : NULL;
    if (!json_object_is_type(field, json_type_string)) return NULL;
    const char *text = json_object_get_string(field);
    return memchr(text, '\0', (size_t)json_object_get_string_len(field)) ? NULL : text;
}

static bool parse_catalog(Model_Catalog *catalog, const char *text, size_t size) {
    json_tokener *parser = json_tokener_new();
    if (!parser) return false;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    json_object *root = json_tokener_parse_ex(parser, text, (int)size);
    bool ok = json_tokener_get_error(parser) == json_tokener_success &&
              json_tokener_get_parse_end(parser) == size && json_object_is_type(root, json_type_object);
    json_tokener_free(parser);
    if (ok) {
        json_object_object_foreach(root, key, array) {
            Model_Harness h = 0;
            while (h < MODEL_HARNESS_COUNT && strcmp(harness_ids[h], key) != 0) ++h;
            if (h == MODEL_HARNESS_COUNT || !json_object_is_type(array, json_type_array)) {
                ok = false;
                break;
            }
            for (size_t i = 0, count = json_object_array_length(array); ok && i < count; ++i) {
                json_object *entry = json_object_array_get_idx(array, i);
                if (!json_object_is_type(entry, json_type_object)) {
                    ok = false;
                    break;
                }
                const char *id = model_string(entry, MODEL_KEY_ID, false), *label = model_string(entry, MODEL_KEY_LABEL, true);
                ok = id && label && !add_model(&catalog->lists[h], h, id, label);
            }
            if (!ok) break;
        }
    }
    json_object_put(root);
    return ok;
}

static bool set_field(json_object *object, const char *key, json_object *value) {
    if (value && json_object_object_add(object, key, value) == 0) return true;
    json_object_put(value);
    return false;
}

static bool write_catalog(Platform_State *state, const Model_Catalog *catalog) {
    json_object *root = json_object_new_object();
    bool ok = root != NULL;
    for (Model_Harness h = 0; ok && h < MODEL_HARNESS_COUNT; ++h) {
        const Model_List *list = &catalog->lists[h];
        json_object *array = json_object_new_array();
        ok = set_field(root, harness_ids[h], array);
        for (size_t i = 0; ok && i < list->count; ++i) {
            const Catalog_Model *model = &list->items[i];
            json_object *entry = json_object_new_object();
            ok = entry && set_field(entry, MODEL_KEY_ID, json_object_new_string(model->id)) &&
                 (!model->label[0] || set_field(entry, MODEL_KEY_LABEL, json_object_new_string(model->label))) &&
                 json_object_array_add(array, entry) == 0;
            if (!ok) json_object_put(entry);
        }
    }
    const char *text = ok ? json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_NOSLASHESCAPE) : NULL;
    if (text) {
        Aids_String_Slice data = aids_string_slice_from_cstr(text);
        ok = platform_state_replace(state, MODEL_CATALOG_FILE, MODEL_STATE_TEMP, text, data.len);
    } else {
        ok = false;
    }
    json_object_put(root);
    return ok;
}

static const char *seed_catalog(Platform_State *state, Model_Catalog *catalog, bool office) {
    *catalog = initial_catalog;
    char *source = NULL;
    size_t size = 0;
    if (office && !agent_read_clanker_setting(MODEL_CATALOG_FILE, &source, &size, MODEL_STATE_LIMIT))
        return "Could not read the Clanker model catalog. Using default models.";
    if (!source) {
        if (write_catalog(state, catalog)) return NULL;
        if (!office) *catalog = (Model_Catalog){0};
        return "Could not create " MODEL_CATALOG_FILE ".";
    }

    Model_Catalog imported = {0};
    bool valid = parse_catalog(&imported, source, size);
    bool saved = valid && platform_state_replace(state, MODEL_CATALOG_FILE, MODEL_STATE_TEMP, source, size);
    free(source);
    if (!valid) return "The Clanker model catalog is invalid. Using default models.";
    if (!saved) return "Could not copy the Clanker model catalog. Using default models.";
    *catalog = imported;
    return NULL;
}

static const char *read_catalog(Platform_State *state, Model_Catalog *catalog, bool office) {
    char *text;
    size_t size;
    if (!platform_state_read(state, MODEL_CATALOG_FILE, &text, &size, MODEL_STATE_LIMIT))
        return "Could not read " MODEL_CATALOG_FILE ".";
    if (!text) return seed_catalog(state, catalog, office);
    bool ok = parse_catalog(catalog, text, size);
    free(text);
    if (!ok) {
        *catalog = (Model_Catalog){0};
        return "Fix the invalid model catalog in " MODEL_CATALOG_FILE ".";
    }
    return NULL;
}

const char *model_catalog_load(const char *app, Model_Catalog *catalog) {
    *catalog = (Model_Catalog){0};
    Platform_State *state = platform_state_open(app, NULL, MODEL_STATE_LOCK);
    if (!state) return "Could not open the model catalog.";
    const char *error = read_catalog(state, catalog, strcmp(app, AGENT_OFFICE_STATE_DIRECTORY) == 0);
    platform_state_close(state);
    return error;
}

const char *model_catalog_change(const char *app, Model_Catalog *catalog, Model_Harness harness,
                                 const char *id, const char *label) {
    Platform_State *state = platform_state_open(app, NULL, MODEL_STATE_LOCK);
    if (!state) return "Could not open the model catalog.";
    Model_Catalog current = {0};
    const char *error = read_catalog(state, &current, strcmp(app, AGENT_OFFICE_STATE_DIRECTORY) == 0);
    if (!error) {
        Model_List *list = &current.lists[harness];
        if (label) {
            error = add_model(list, harness, id, label);
        } else {
            for (size_t i = 0; i < list->count; ++i) {
                if (strcmp(list->items[i].id, id) != 0) continue;
                --list->count;
                memmove(&list->items[i], &list->items[i + 1], (list->count - i) * sizeof(list->items[i]));
                break;
            }
        }
        if (!error && !write_catalog(state, &current)) error = "Could not save " MODEL_CATALOG_FILE ".";
        if (!error) *catalog = current;
    }
    platform_state_close(state);
    return error;
}
