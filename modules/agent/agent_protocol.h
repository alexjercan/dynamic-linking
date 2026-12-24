#ifndef CLANKER_AGENT_PROTOCOL_H
#define CLANKER_AGENT_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct json_object;

#define AGENT_ARGV_CAP 24
#define AGENT_UUID_CAP 37
#define AGENT_SESSION_CAP 256

/* Both agent sessions and account probes start the Codex app server. */
#define CODEX_BIN "codex"
#define CODEX_ENTRY_ENV "CLANKER_CODEX_ENTRY"
#define CODEX_COMMAND_APP_SERVER "app-server"
#define CODEX_ARG_STDIO "--stdio"
#define CODEX_ARG_CONFIG "--config"
#define CODEX_SANDBOX_FULL_ACCESS "danger-full-access"
#define CODEX_STARTUP_SANDBOX "sandbox_mode=\"" CODEX_SANDBOX_FULL_ACCESS "\""
#define PI_BIN "pi"
#define PI_ENTRY_ENV "CLANKER_PI_ENTRY"
#define PI_NODE_BIN "node"
#define COPILOT_BIN "copilot"
#define COPILOT_ARG_ACP "--acp"
#define COPILOT_ARG_STDIO "--stdio"

typedef struct {
    const char *url;
    const char *authorization;
} Agent_Mcp;

typedef struct {
    char *argv[AGENT_ARGV_CAP];
    char *const *envp;
    /* Private storage. */
    char *config_or_extension;
    char *pi_provider;
    char **child_env;
    char *url_env;
    char *authorization_env;
} Agent_Launch;

typedef enum {
    AGENT_TOOL_RUNNING,
    AGENT_TOOL_COMPLETE,
    AGENT_TOOL_FAILED,
    AGENT_TOOL_UNFINISHED,
} Agent_Tool_State;

typedef struct {
    void *context;
    bool (*send)(void *, const char *json_line_without_newline);
    void (*text)(void *, const char *text, bool append);
    void (*ready)(void *);
    void (*steer_delivered)(void *);
    // The CLI handled this text without a turn, or does not have it any more. Zero is all queued steering.
    void (*steer_removed)(void *, int64_t request_id, bool handled);
    bool (*session)(void *, const char *id);
    void (*done)(void *, bool cancelled, bool completed);
    void (*compacted)(void *, bool confirmed, const char *detail);
    void (*control_error)(void *, bool cancel_rejected, const char *message);
    void (*error)(void *, const char *message);
    void (*usage)(void *, uint64_t used, uint64_t capacity);
    void (*tool)(void *, const char *id, const char *name, Agent_Tool_State state,
                 const char *preview, struct json_object *input, struct json_object *output,
                 struct json_object *extra, int64_t duration_ms); // Negative if not reported.
} Agent_Protocol_IO;

typedef enum {
    PROTOCOL_BACKEND_NONE,
    PROTOCOL_CLAUDE,
    PROTOCOL_PI,
    PROTOCOL_AGY,
    PROTOCOL_COPILOT,
    PROTOCOL_CODEX,
} Agent_Protocol_Backend;

typedef enum {
    PROTOCOL_INACTIVE,
    PROTOCOL_INITIALIZE,
    PROTOCOL_OPEN_SESSION,
    PROTOCOL_SET_MODEL,
    PROTOCOL_SET_THINKING,
    PROTOCOL_VERIFY_SESSION,
    PROTOCOL_START_CONTEXT,
    PROTOCOL_IDLE,
    PROTOCOL_TURN,
    PROTOCOL_TURN_CONTEXT,
    PROTOCOL_CLOSE_SESSION,
    PROTOCOL_COMPACT,
    PROTOCOL_COMPACT_CONTEXT,
    PROTOCOL_FAILED,
} Agent_Protocol_Phase;

typedef struct {
    struct json_object *model;
    uint64_t used;
} Agent_Claude_State;

typedef struct {
    struct json_object *error;
    bool initial_user;
    bool stats_cancelled;
    uint32_t steers, steer_replies; // Texts that Pi can have in its queue, and requests without a response.
    uint32_t clears;                // Clear requests without a response.
} Agent_Pi_State;

typedef struct {
    struct json_object *turn_id;
    struct json_object *text_id;
    int64_t interrupt_id;
    bool compact_usage;
} Agent_Codex_State;

typedef struct {
    bool denied_permission, unusual_stop, empty_turn, signed_out;
    bool compact_available;
} Agent_Acp_State;

/* Zero-initialize before start. Treat fields as private. */
typedef struct Agent_Protocol {
    Agent_Protocol_IO io;
    const char *model;
    const char *thinking;
    const char *cwd;
    const char *resume_id;
    Agent_Mcp mcp;
    struct json_object *session_id;
    struct json_object *session_file; // Pi fork only: the file to delete after the CLI exits.
    uint64_t compact_used, compact_capacity;
    int64_t request_id;
    Agent_Protocol_Backend backend;
    Agent_Protocol_Phase phase;
    bool fork;
    bool streaming_text;
    bool turn_has_text;
    bool cancel_requested;
    bool compact_confirmed;
    union {
        Agent_Claude_State claude;
        Agent_Pi_State pi;
        Agent_Codex_State codex;
        Agent_Acp_State acp;
    } state;
} Agent_Protocol;

/* Model, thinking, and all callback functions are required.
 * Transport must be ready before start. ACP, Codex, and resumed Pi negotiate before
 * signaling ready. Keep resume_id (NULL for fresh) alive until free.
 * Only one prompt may run at a time.
 * Callbacks are synchronous; copy strings to retain them. Defer transport
 * teardown and free until the protocol call returns. Keep MCP strings alive
 * until agent_protocol_free. */
bool agent_protocol_start(Agent_Protocol *p, const char *provider,
                          const char *model, const char *thinking,
                          const char *cwd, const char *resume_id, Agent_Mcp mcp, Agent_Protocol_IO io);
/* Open a temporary copy of the source session for one prompt. The source does not change.
 * The copy has no MCP server, and it cannot get permissions. Copilot cannot copy a session,
 * so it opens an empty one: put the conversation in the prompt. fork_id is a new UUID. */
bool agent_protocol_start_fork(Agent_Protocol *p, const char *provider, const char *model, const char *thinking,
                               const char *cwd, const char *source_id, const char *fork_id, Agent_Protocol_IO io);
bool agent_protocol_can_fork(const char *provider);
/* The file of a Pi fork, or NULL. Valid until free. */
const char *agent_protocol_fork_file(const Agent_Protocol *p);
bool agent_protocol_prompt(Agent_Protocol *p, const char *prompt);
bool agent_protocol_can_compact(const Agent_Protocol *p);
/* Returns an error if the request could not start. Completion is asynchronous. */
const char *agent_protocol_compact(Agent_Protocol *p, const char *instructions, uint64_t used, uint64_t capacity);
bool agent_protocol_cancel(Agent_Protocol *p);
bool agent_protocol_can_steer(const Agent_Protocol *p);
bool agent_protocol_steer(Agent_Protocol *p, const char *message, int64_t *request_id);
void agent_protocol_line(Agent_Protocol *p, const char *line, size_t length);
void agent_protocol_free(Agent_Protocol *p);
bool agent_protocol_valid_config(const char *provider, const char *model, const char *thinking);
bool agent_protocol_needs_client_id(const char *provider);
/* NULL when the harness and its local dependencies are available. */
const char *agent_protocol_unavailable(const char *provider, const char *resources);
bool agent_protocol_valid_session(const char *provider, const char *id);
/* Use a zero-initialized launch and an absolute repository cwd. Arguments and
 * environment are valid until free_launch; keep model, thinking, and envp alive
 * until then. Never log argv or envp. Failure leaves launch zero-initialized. */
bool agent_protocol_prepare_launch(Agent_Launch *launch, const char *provider,
                                   const char *model, const char *thinking,
                                   const char *resources, const char *id, bool resume, Agent_Mcp mcp, char *const envp[]);
/* The launch for agent_protocol_start_fork, with the same rules. */
bool agent_protocol_prepare_fork(Agent_Launch *launch, const char *provider, const char *model, const char *thinking,
                                 const char *resources, const char *source_id, const char *fork_id, char *const envp[]);
void agent_protocol_free_launch(Agent_Launch *launch);

#endif
