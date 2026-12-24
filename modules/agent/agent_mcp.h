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
#define AGENT_MCP_DELETE_TOOL "delete_agent"
#define AGENT_MCP_BACKGROUND_START_TOOL "background_start"
#define AGENT_MCP_BACKGROUND_LIST_TOOL "background_list"
#define AGENT_MCP_BACKGROUND_STOP_TOOL "background_stop"
#define AGENT_MCP_BACKGROUND_DELETE_TOOL "background_delete"
#define AGENT_MCP_LIST_PROJECTS_TOOL "list_projects"
#define AGENT_MCP_OPEN_PROJECT_TOOL "open_project"
#define AGENT_MCP_CLOSE_PROJECT_TOOL "close_project"
#define AGENT_MCP_ANSWER_TOOL "answer_agent_question"
#define AGENT_MCP_MESSAGE_ARG "message"
#define AGENT_MCP_TARGET_ARG "agent_id"
#define AGENT_MCP_PROJECT_ARG "project_id"
#define AGENT_MCP_REPLY_ARG "reply_to"
#define AGENT_MCP_AUTH_HEADER "Authorization"
#define AGENT_MCP_BEARER_SCHEME "Bearer"
#define AGENT_MCP_BEARER AGENT_MCP_BEARER_SCHEME " "
#define AGENT_MCP_SECRET_BYTES 32
#define AGENT_MCP_AUTH_CAP (sizeof AGENT_MCP_BEARER + 2 * AGENT_MCP_SECRET_BYTES)
#define AGENT_MCP_QUEUE_LIMIT 16
#define AGENT_MCP_CHECK_TOOL "check_agent_status"
#define AGENT_MCP_CHECK_TIMEOUT_SECONDS 120
#define AGENT_MCP_CLIENT_TIMEOUT_SECONDS 150 // Longer than any tool call. agent-mcp.ts has the same value.

bool agent_mcp_supports_version(const char *text, size_t length);

/* HTTP dispatch. All manager operations run synchronously on the window thread. */
int agent_mcp_dispatch(void *manager, const char *authorization, const char *body,
                       size_t length, uint64_t ticket, struct json_object **response);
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
const char *agent_mcp_create(Agent_Manager *, uint32_t sender, const Agent_Request *,
                             uint32_t *id);
bool agent_mcp_get(Agent_Manager *, uint32_t id, Agent_Summary *);
const Agent_Skill_Set *agent_mcp_skills(Agent_Manager *, uint32_t caller, const char **resources);
const char *agent_mcp_edit(Agent_Manager *, const Agent_Request *);
const char *agent_mcp_ask(Agent_Manager *, uint32_t id, Agent_Question *);
const char *agent_mcp_delete(Agent_Manager *, uint32_t id);

/* Cross-project access of the Clanker overseer. */
#define AGENT_UPDATE_NAME "Project update"
typedef enum {
    AGENT_STATE_IDLE, AGENT_STATE_WORKING, AGENT_STATE_WAITING_BACKGROUND, AGENT_STATE_BLOCKED, AGENT_STATE_STOPPED,
} Agent_State;
typedef struct {
    Agent_Summary info;
    Agent_State state;
    const char *status; // Borrowed.
    const Agent_Question *question; // Borrowed. NULL unless blocked.
} Agent_Detail;

bool agent_mcp_is_overseer(const Agent_Manager *);
bool agent_mcp_is_office(const Agent_Manager *);
/* Record what an agent does, for an Office to show. Other managers ignore it. text is NULL or what the agent said. */
void agent_mcp_event(Agent_Manager *, Agent_Event_Kind, uint32_t agent, uint32_t target, const char *tool, const char *text);
const Agent_Namespaces *agent_mcp_projects(const Agent_Manager *overseer);
/* Manager of an open project, for the functions above. NULL sets error. */
Agent_Manager *agent_mcp_project(const Agent_Manager *overseer, uint32_t project, const char **error);
/* opened is false if the folder was open before. */
const char *agent_mcp_open_project(Agent_Manager *overseer, const char *path, uint32_t *project, bool *opened);
const char *agent_mcp_close_project(Agent_Manager *overseer, uint32_t project, bool stop_running);
/* An agent without a parent, as if the user created it. The project's selection stays. */
const char *agent_mcp_create_root(Agent_Manager *, const Agent_Request *, uint32_t *id);
/* Queue work from the overseer for an agent. Starts a stopped agent. */
const char *agent_mcp_dispatch_work(Agent_Manager *overseer, uint32_t sender, uint32_t project, uint32_t target,
                                    const char *text);
/* Ask a temporary copy of the agent's session. The agent does not change, in any state.
 * NULL means that the held request with this ticket gets the reply later. Retains rpc_id. */
const char *agent_mcp_check_status(Agent_Manager *overseer, uint32_t project, uint32_t target, const char *question,
                                   uint64_t ticket, struct json_object *rpc_id);
/* The JSON-RPC reply to a status check. text is the summary, or the error if failed. */
struct json_object *agent_mcp_status_reply(const Agent_Manager *overseer, uint32_t project, uint32_t target,
                                           const char *text, bool failed, struct json_object *rpc_id);
/* The automatic notice about a state change. */
struct json_object *agent_mcp_update(uint32_t project, const char *path, const Agent_Detail *, Agent_State old_state);
bool agent_mcp_detail(const Agent_Manager *, size_t index, Agent_Detail *);
const char *agent_mcp_answer(Agent_Manager *, const Agent_Request *);

#endif
