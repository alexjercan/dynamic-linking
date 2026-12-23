#ifndef CLANKER_AGENT_FORK_H
#define CLANKER_AGENT_FORK_H

#include <stdbool.h>
#include <stdint.h>

/* One question to a temporary, read-only copy of a provider session. It has its own CLI
 * process, so the original agent can work, wait, or be stopped, and it does not change. */
typedef struct Agent_Fork Agent_Fork;

typedef struct {
    const char *provider, *model, *thinking, *resources, *cwd;
    const char *session_id; // Not used for a provider that cannot fork.
    const char *fork_id;    // A new UUID.
    const char *prompt;
    int64_t timeout_ms;
} Agent_Fork_Request;

typedef enum { AGENT_FORK_RUNNING, AGENT_FORK_DONE, AGENT_FORK_FAILED } Agent_Fork_State;

/* Copies the request. NULL sets error, which is valid until the next call. */
Agent_Fork *agent_fork_start(const Agent_Fork_Request *request, const char **error);
/* Never blocks. The CLI stops when the state is no longer running. */
Agent_Fork_State agent_fork_tick(Agent_Fork *fork, int64_t now);
/* The answer, or the error after a failure. Valid until finish. */
const char *agent_fork_text(const Agent_Fork *fork);
void agent_fork_stop(Agent_Fork *fork);
/* Free a stopped fork after its CLI exits, and delete its files. False means try again later.
 * wait kills the CLI and always succeeds; give it time to exit first. */
bool agent_fork_finish(Agent_Fork *fork, bool wait);

#endif
