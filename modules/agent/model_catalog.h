#ifndef CLANKER_MODEL_CATALOG_H
#define CLANKER_MODEL_CATALOG_H

#include "agent_manager.h"

#define MODEL_CATALOG_FILE "models.json"
#define MODEL_LIST_CAP 32

typedef enum {
    MODEL_HARNESS_PI,
    MODEL_HARNESS_CLAUDE,
    MODEL_HARNESS_AGY,
    MODEL_HARNESS_CODEX,
    MODEL_HARNESS_COPILOT,
    MODEL_HARNESS_COUNT,
} Model_Harness;

typedef struct {
    char id[AGENT_MODEL_CAP], label[AGENT_MODEL_CAP];
} Catalog_Model;

typedef struct {
    size_t count;
    Catalog_Model items[MODEL_LIST_CAP];
} Model_List;

typedef struct {
    Model_List lists[MODEL_HARNESS_COUNT];
} Model_Catalog;

// Load seeds an absent file under its state lock. An Office import warning can accompany built-in models.
const char *model_catalog_load(const char *app, Model_Catalog *catalog);
// Apply a single change to the latest file under the state lock.
// A null label removes the ID. An empty label adds it with its ID as the display name.
const char *model_catalog_change(const char *app, Model_Catalog *catalog, Model_Harness harness,
                                 const char *id, const char *label);

#endif
