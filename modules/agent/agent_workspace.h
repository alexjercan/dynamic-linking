#ifndef CLANKER_AGENT_WORKSPACE_H
#define CLANKER_AGENT_WORKSPACE_H

#include <stdbool.h>
#include <json-c/json.h>
#include "platform.h"

/* The state of all Offices, below the state home. */
#define AGENT_STATE_DIRECTORY "clanker"
#define AGENT_OFFICE_STATE_DIRECTORY "clanker-office"

/* Read a Clanker settings file without creating or changing the file. */
bool agent_read_clanker_setting(const char *file, char **data, size_t *size, size_t limit);

/* Keep the directory and its exclusive lock across module reloads. */
typedef struct {
    Platform_State *state;
    bool catalog;
} Agent_Workspace;

/* Use the canonical absolute working directory as the workspace identity. */
bool agent_workspace_open(Agent_Workspace *workspace, const char *cwd);
/* The same for an Office. Its state root is separate, so Clanker can have the same folder open. */
bool agent_office_workspace_open(Agent_Workspace *workspace, const char *cwd);
/* Read files of an Office that is not open here. Takes no lock. */
bool agent_office_workspace_view(Agent_Workspace *workspace, const char *cwd);
/* Lock the overseer state and create its empty working directory. cwd receives the absolute path. */
bool agent_overseer_workspace_open(Agent_Workspace *workspace, char *cwd, size_t capacity);
/* Lock the shared sidebar catalog for a short read/update transaction. */
bool agent_namespace_catalog_open(Agent_Workspace *workspace);
bool agent_workspace_read(Agent_Workspace workspace, struct json_object **state);
/* Workspace state is queued for the background writer; the catalog is written at once. */
bool agent_workspace_write(Agent_Workspace workspace, struct json_object *state);
void agent_workspace_close(Agent_Workspace workspace);

#endif
