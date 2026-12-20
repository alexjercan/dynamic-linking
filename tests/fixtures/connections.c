#define _POSIX_C_SOURCE 200809L

#include "../../modules/agent/connections.h"

#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define AIDS_IMPLEMENTATION
#include "../../vendor/aids.h"
#undef AIDS_IMPLEMENTATION

#define CASE_DESTROY "destroy"
#define CASE_EXIT "exit"
#define CASE_REOPEN "reopen"
#define CASE_EXPECT_CLAUDE "claude.pids"
#define CASE_EXPECT_CODEX "codex.pids"
#define CASE_EXPECT_AGY "agy.pids"
#define FRAME_BUDGET_MS 200
#define TEST_MARGIN_MS 2000

static Connections state;

__attribute__((destructor)) static void unload(void)
{
    connections_destroy(&state);
}

static int64_t now_ms(void)
{
    struct timespec now;
    assert(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void frame(Connections *state)
{
    int64_t start = now_ms();
    connections_pump(state);
    assert(now_ms() - start < FRAME_BUDGET_MS);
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
    int64_t deadline = now_ms() + CONNECTION_TIMEOUT_MS + TEST_MARGIN_MS;
    while (state->codex_probe || state->claude_probe || state->agy_probe || state->pi_probe || state->copilot_probe) {
        assert(now_ms() < deadline);
        frame(state);
    }
    for (unsigned int i = 0; i < 10; i++) frame(state);
    report(state->codex);
    report(state->claude);
    report(state->agy);
    report(state->pi);
    report(state->copilot);
}

int main(int argc, char **argv)
{
    const Model_List pi_models = argc > 1 && strcmp(argv[1], "pi-models") == 0 ?
        (Model_List){2, {{"example/missing", ""}, {"example/ready", ""}}} :
        (Model_List){1, {{"gemma/gemma-4-12B-it-qat", ""}}};
    int64_t start = now_ms();
    connections_start(&state, &pi_models);
    connections_start(&state, &pi_models); // Coalesce a reopen before the probes finish.
    assert(now_ms() - start < FRAME_BUDGET_MS);
    bool destroy = argc > 1 && strcmp(argv[1], CASE_DESTROY) == 0;
    if (destroy || (argc > 1 && strcmp(argv[1], CASE_EXIT) == 0)) {
        while (access(CASE_EXPECT_CODEX, F_OK) < 0 || access(CASE_EXPECT_CLAUDE, F_OK) < 0 ||
               access(CASE_EXPECT_AGY, F_OK) < 0) {
            assert(now_ms() - start < CONNECTION_TIMEOUT_MS);
            frame(&state);
        }
        assert(connection_probe_running(state.codex_probe));
        assert(connection_probe_running(state.claude_probe));
        assert(connection_probe_running(state.agy_probe));
        if (destroy) {
            start = now_ms();
            connections_destroy(&state);
            assert(now_ms() - start < FRAME_BUDGET_MS);
            assert(!state.codex_probe && !state.claude_probe && !state.agy_probe);
            assert(waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD);
        }
        return 0;
    }
    complete(&state);
    if (argc > 1 && strcmp(argv[1], CASE_REOPEN) == 0) {
        connections_start(&state, &pi_models);
        complete(&state);
    }
    connections_destroy(&state);
    return 0;
}
