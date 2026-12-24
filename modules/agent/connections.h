#ifndef CLANKER_CONNECTIONS_H
#define CLANKER_CONNECTIONS_H

#include <stdbool.h>
#include <stdint.h>
#include "model_catalog.h"

#define CONNECTION_QUOTA_CAP 2
#ifndef CONNECTION_TIMEOUT_MS
// Claude starts twice and scans local sessions before it reports usage.
#define CONNECTION_TIMEOUT_MS 10000
#endif

typedef enum {
    CONNECTION_UNAVAILABLE,
    CONNECTION_CHECKING,
    CONNECTION_SIGNED_OUT,
    CONNECTION_CONNECTED,
} ConnectionStatus;

typedef struct {
    double percent_used;
    int64_t period_seconds, reset_unix;
    const char *label;
} ConnectionQuota;

typedef struct {
    ConnectionStatus status;
    unsigned int quota_count; // Zero means no usage windows were reported.
    ConnectionQuota quotas[CONNECTION_QUOTA_CAP];
} ConnectionAccount;

typedef struct ConnectionProbe ConnectionProbe;

typedef struct {
    ConnectionAccount codex, claude, agy, pi, copilot;
    ConnectionProbe *codex_probe, *claude_probe, *agy_probe, *pi_probe, *copilot_probe;
    char pi_models[MODEL_LIST_CAP][AGENT_MODEL_CAP];
    size_t pi_count, pi_next;
    bool pi_signed_out;
} Connections;

// Zero-initialize Connections. Call all functions from the same thread.
// Start once per settings open. A reopen coalesces probes that are still running.
void connections_start(Connections *state, const Model_List *pi_models);
void connections_check_pi(Connections *state, const Model_List *models);
// Nonblocking. Call once per frame, even after settings closes.
void connections_pump(Connections *state);
// On unload: kill and reap provider groups without waiting for results.
void connections_destroy(Connections *state);
// Usage windows may still arrive after the account status becomes CONNECTED.
bool connection_probe_running(const ConnectionProbe *probe);

// Inspect only the failing agent's provider and, for Pi, its selected model.
ConnectionProbe *connection_account_start(ConnectionAccount *account, const char *provider, const char *model,
                                          const char *directory);
void connection_account_pump(ConnectionProbe **probe, ConnectionAccount *account);
void connection_account_stop(ConnectionProbe **probe);

#endif
