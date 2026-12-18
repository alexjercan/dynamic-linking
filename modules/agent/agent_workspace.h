#ifndef CLANKER_AGENT_WORKSPACE_H
#define CLANKER_AGENT_WORKSPACE_H

#include <stdbool.h>
#include <json-c/json.h>

/* The directory descriptor owns the state path; the separate lock survives
 * atomic replacement of the state file. Keep both open across module reloads. */
typedef struct {
    int directory, lock;
    bool catalog;
} Agent_Workspace;

/* Use the canonical absolute working directory as the workspace identity. */
bool agent_workspace_open(Agent_Workspace *workspace, const char *cwd);
/* Lock the shared sidebar catalog for a short read/update transaction. */
bool agent_namespace_catalog_open(Agent_Workspace *workspace);
bool agent_workspace_read(Agent_Workspace workspace, struct json_object **state);
bool agent_workspace_write(Agent_Workspace workspace, struct json_object *state);
void agent_workspace_close(Agent_Workspace workspace);

#endif
