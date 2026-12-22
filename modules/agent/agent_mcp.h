#ifndef CLANKER_AGENT_MCP_H
#define CLANKER_AGENT_MCP_H

#include <stddef.h>
#include <json-c/json.h>
#include "agent_manager.h"
#include "agent_background.h"
#include "agent_todo.h"

#define AGENT_MCP_NAME "clanker"
#define AGENT_MCP_LIST_TOOL "list_agents"
#define AGENT_MCP_LIST_SKILLS_TOOL "list_skills"
#define AGENT_MCP_SEND_TOOL "send_message"
#define AGENT_MCP_CREATE_TOOL "create_agent"
#define AGENT_MCP_EDIT_TOOL "edit_agent"
#define AGENT_MCP_ASK_TOOL "ask_user"
#define AGENT_MCP_ATTACH_TOOL "attach_files"
#define AGENT_MCP_PREVIEW_TOOL "preview_file"
#define AGENT_MCP_OPEN_FILE_TOOL "open_file"
#define AGENT_MCP_DELETE_TOOL "delete_agent"
#define AGENT_MCP_BACKGROUND_START_TOOL "background_start"
#define AGENT_MCP_BACKGROUND_LIST_TOOL "background_list"
#define AGENT_MCP_BACKGROUND_STOP_TOOL "background_stop"
#define AGENT_MCP_BACKGROUND_DELETE_TOOL "background_delete"
#define AGENT_MCP_MESSAGE_ARG "message"
#define AGENT_MCP_TARGET_ARG "agent_id"
#define AGENT_MCP_REPLY_ARG "reply_to"
#define AGENT_MCP_AUTH_HEADER "Authorization"
#define AGENT_MCP_BEARER_SCHEME "Bearer"
#define AGENT_MCP_BEARER AGENT_MCP_BEARER_SCHEME " "
#define AGENT_MCP_SECRET_BYTES 32
#define AGENT_MCP_AUTH_CAP (sizeof AGENT_MCP_BEARER + 2 * AGENT_MCP_SECRET_BYTES)
#define AGENT_MCP_QUEUE_LIMIT 16

bool agent_mcp_supports_version(const char *text, size_t length);

/* HTTP dispatch. All manager operations run synchronously on the window thread. */
int agent_mcp_dispatch(void *manager, const char *authorization, const char *body,
                       size_t length, struct json_object **response);
uint32_t agent_mcp_authenticate(Agent_Manager *, const char *authorization);
Background_Pool *agent_mcp_background(Agent_Manager *, uint32_t caller, const char **cwd);
void agent_mcp_list(Agent_Manager *, Agent_Reply *);
const Todo_Tree *agent_mcp_todos(const Agent_Manager *);
const char *agent_mcp_todo_claim(Agent_Manager *, uint32_t caller, uint32_t id);
const char *agent_mcp_todo_change(Agent_Manager *, const Todo_Change *, uint32_t *id);
const char *agent_mcp_send(Agent_Manager *, uint32_t sender, uint32_t target,
                           const char *text, uint32_t reply_to, uint32_t *message_id);
const char *agent_mcp_present_files(Agent_Manager *, uint32_t caller, bool inline_preview,
                                    const char *const *paths, size_t count);
const char *agent_mcp_open_file(Agent_Manager *, uint32_t caller, const char *path, uint32_t *id, bool *opened);
const char *agent_mcp_create(Agent_Manager *, uint32_t sender, const Agent_Request *,
                             uint32_t *id);
bool agent_mcp_get(Agent_Manager *, uint32_t id, Agent_Summary *);
const Agent_Skill_Set *agent_mcp_skills(Agent_Manager *, uint32_t caller, const char **resources);
const char *agent_mcp_edit(Agent_Manager *, const Agent_Request *);
const char *agent_mcp_ask(Agent_Manager *, uint32_t id, Agent_Question *);
const char *agent_mcp_delete(Agent_Manager *, uint32_t id);

#endif
