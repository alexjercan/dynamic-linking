#define _POSIX_C_SOURCE 200809L

#include "../../modules/agent/connections.h"

#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define CASE_DESTROY "destroy"
#define CASE_ORPHAN "orphan"
#define CASE_REOPEN "reopen"
#define CASE_EXPECT_CLAUDE "claude.pids"
#define CASE_EXPECT_CODEX "codex.pids"
#define FRAME_BUDGET_MS 200
#define TEST_MARGIN_MS 2000

static void frame(Connections *state)
{
    int64_t start = connection_now_ms();
    connections_pump(state);
    assert(connection_now_ms() - start < FRAME_BUDGET_MS);
    nanosleep(&(struct timespec){.tv_nsec = 5000000}, NULL);
}

static void report(ConnectionAccount account)
{
    printf("%d %u", account.status, account.quota_count);
    for (unsigned int i = 0; i < account.quota_count; i++) {
        ConnectionQuota quota = account.quotas[i];
        printf(" %g %" PRId64 " %" PRId64, quota.percent_used, quota.period_seconds, quota.reset_unix);
    }
    puts("");
}

static void complete(Connections *state)
{
    int64_t deadline = connection_now_ms() + CONNECTION_TIMEOUT_MS + TEST_MARGIN_MS;
    while (state->codex_probe.pid > 0 || state->claude_probe.pid > 0) {
        assert(connection_now_ms() < deadline);
        frame(state);
    }
    for (unsigned int i = 0; i < 10; i++) frame(state);
    report(state->codex);
    report(state->claude);
    report(state->agy);
}

int main(int argc, char **argv)
{
    Connections state = {0};
    int64_t start = connection_now_ms();
    connections_start(&state);
    connections_start(&state); // Coalesce a reopen before the helpers finish.
    assert(connection_now_ms() - start < FRAME_BUDGET_MS);
    if (argc > 1 && strcmp(argv[1], CASE_DESTROY) == 0) {
        while (access(CASE_EXPECT_CODEX, F_OK) < 0 || access(CASE_EXPECT_CLAUDE, F_OK) < 0) {
            assert(connection_now_ms() - start < CONNECTION_TIMEOUT_MS);
            frame(&state);
        }
        start = connection_now_ms();
        connections_destroy(&state);
        assert(connection_now_ms() - start < FRAME_BUDGET_MS);
        assert(state.codex_probe.pid == 0 && state.claude_probe.pid == 0);
        assert(waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD);
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], CASE_ORPHAN) == 0) {
        for (;;) pause();
    }
    complete(&state);
    if (argc > 1 && strcmp(argv[1], CASE_REOPEN) == 0) {
        connections_start(&state);
        complete(&state);
    }
    connections_destroy(&state);
    return 0;
}
