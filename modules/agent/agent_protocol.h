#ifndef CLANKER_AGENT_PROTOCOL_H
#define CLANKER_AGENT_PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>

struct json_object;

#define AGENT_ARGV_CAP 24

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
    void (*done)(void *, bool cancelled);
    void (*control_error)(void *, bool cancel_rejected, const char *message);
    void (*error)(void *, const char *message);
    void (*usage)(void *, uint64_t used, uint64_t capacity);
    void (*tool)(void *, const char *id, const char *name, Agent_Tool_State state,
                 const char *preview, const char *input, const char *output);
} Agent_Protocol_IO;

/* Zero-initialize before start. Treat fields as private. */
typedef struct Agent_Protocol {
    Agent_Protocol_IO io;
    const char *model;
    const char *thinking;
    const char *cwd;
    struct json_object *session_id;
    struct json_object *pi_error;
    struct json_object *claude_model;
    uint64_t claude_used;
    int64_t request_id;
    unsigned backend;
    unsigned phase;
    bool streaming_text;
    bool denied_permission;
    bool cancel_requested;
} Agent_Protocol;

/* Model and thinking are required. No defaults are applied.
 * Transport must be ready before start. Claude and Pi signal ready immediately;
 * AGY signals ready after negotiation. Only one prompt may run at a time.
 * Callbacks are synchronous; copy strings to retain them. Defer transport
 * teardown and free until the protocol call returns. */
bool agent_protocol_start(Agent_Protocol *p, const char *provider,
                          const char *model, const char *thinking,
                          const char *cwd, Agent_Protocol_IO io);
bool agent_protocol_prompt(Agent_Protocol *p, const char *prompt);
bool agent_protocol_cancel(Agent_Protocol *p);
bool agent_protocol_can_steer(const Agent_Protocol *p);
bool agent_protocol_steer(Agent_Protocol *p, const char *message);
void agent_protocol_line(Agent_Protocol *p, const char *line);
void agent_protocol_free(Agent_Protocol *p);
bool agent_protocol_valid_config(const char *provider, const char *model, const char *thinking);
bool agent_protocol_argv(const char *provider, const char *model,
                         const char *thinking, char *argv[AGENT_ARGV_CAP]);

#endif
