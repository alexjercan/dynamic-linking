#ifndef CLANKER_CONNECTIONS_H
#define CLANKER_CONNECTIONS_H

// Include from a POSIX.1-2008 translation unit. No JSON or raylib linkage needed.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CONNECTION_HELPER_PATH "build/agent-connections"
#define CONNECTION_CODEX "codex"
#define CONNECTION_CLAUDE "claude"
#define CONNECTION_DEV_NULL "/dev/null"
#define CONNECTION_QUOTA_CAP 2
#ifndef CONNECTION_TIMEOUT_MS
// Claude starts twice and scans local sessions before it reports usage.
#define CONNECTION_TIMEOUT_MS 10000
#endif

extern char **environ;

typedef enum {
    CONNECTION_UNAVAILABLE,
    CONNECTION_CHECKING,
    CONNECTION_SIGNED_OUT,
    CONNECTION_CONNECTED,
} ConnectionStatus;

typedef struct {
    double percent_used;
    int64_t period_seconds, reset_unix;
} ConnectionQuota;

typedef struct {
    ConnectionStatus status;
    unsigned int quota_count; // Zero means no complete usage windows were available.
    ConnectionQuota quotas[CONNECTION_QUOTA_CAP];
} ConnectionAccount;

typedef struct {
    pid_t pid; // Also the process group ID, owned until this child is reaped.
    int fd;
    int64_t deadline_ms;
} ConnectionProbe;

typedef struct {
    ConnectionAccount codex, claude, agy;
    ConnectionProbe codex_probe, claude_probe;
} Connections;

static inline int64_t connection_now_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) return -1;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

// Keep both endpoints away from stdin/stdout/stderr, even if the caller closed them.
static inline bool connection_socket_pair(int type, int pair[2])
{
    if (socketpair(AF_UNIX, type | SOCK_CLOEXEC, 0, pair) < 0) return false;
    for (unsigned int i = 0; i < 2; i++) {
        if (pair[i] > STDERR_FILENO) continue;
        int fd = fcntl(pair[i], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        if (fd < 0) {
            close(pair[0]);
            close(pair[1]);
            return false;
        }
        close(pair[i]);
        pair[i] = fd;
    }
    return true;
}

static inline void connection_probe_start(ConnectionProbe *probe, ConnectionAccount *account,
                                          const char *provider)
{
    if (probe->pid > 0) return;
    *account = (ConnectionAccount){0};
    int64_t now = connection_now_ms();
    int pair[2];
    if (now < 0 || !connection_socket_pair(SOCK_SEQPACKET, pair)) return;

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attrs;
    pid_t child = 0;
    int result = posix_spawn_file_actions_init(&actions);
    if (result == 0) {
        result = posix_spawnattr_init(&attrs);
        if (result == 0) {
            result = posix_spawnattr_setflags(&attrs, POSIX_SPAWN_SETPGROUP);
            if (result == 0) result = posix_spawnattr_setpgroup(&attrs, 0);
            if (result == 0) result = posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
            if (result == 0) result = posix_spawn_file_actions_adddup2(&actions, pair[1], STDOUT_FILENO);
            if (result == 0) result = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO,
                                                                       CONNECTION_DEV_NULL, O_WRONLY, 0);
            char *argv[] = {CONNECTION_HELPER_PATH, (char *)provider, NULL};
            if (result == 0) result = posix_spawn(&child, CONNECTION_HELPER_PATH, &actions,
                                                  &attrs, argv, environ);
            posix_spawnattr_destroy(&attrs);
        }
        posix_spawn_file_actions_destroy(&actions);
    }
    close(pair[1]);
    if (result != 0) {
        close(pair[0]);
        return;
    }
    *probe = (ConnectionProbe){child, pair[0], now + CONNECTION_TIMEOUT_MS};
    account->status = CONNECTION_CHECKING;
}

static inline void connection_probe_stop(ConnectionProbe *probe)
{
    if (probe->pid <= 0 || probe->fd < 0) return;
    // Signal the group before releasing its leader PID and before closing the socket.
    kill(-probe->pid, SIGKILL);
    close(probe->fd);
    probe->fd = -1;
}

// After CONNECTED, usage windows can still arrive while this is true.
static inline bool connection_probe_running(const ConnectionProbe *probe)
{
    return probe->pid > 0 && probe->fd >= 0;
}

static inline void connection_probe_pump(ConnectionProbe *probe, ConnectionAccount *account)
{
    if (probe->pid <= 0) return;
    if (probe->fd >= 0) {
        // A helper can send account status, then a second snapshot with usage windows.
        for (unsigned int i = 0; i < 2; i++) {
            ConnectionAccount reply;
            ssize_t n = recv(probe->fd, &reply, sizeof(reply), MSG_DONTWAIT | MSG_TRUNC);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
            if (n != (ssize_t)sizeof(reply) || reply.quota_count > CONNECTION_QUOTA_CAP ||
                (reply.status != CONNECTION_SIGNED_OUT && reply.status != CONNECTION_CONNECTED)) {
                connection_probe_stop(probe);
                break;
            }
            *account = reply;
        }
        int64_t now = connection_now_ms();
        if (now < 0 || now >= probe->deadline_ms) connection_probe_stop(probe);
    }
    if (probe->fd < 0) {
        if (account->status == CONNECTION_CHECKING) account->status = CONNECTION_UNAVAILABLE;
        pid_t finished = waitpid(probe->pid, NULL, WNOHANG);
        if (finished > 0 || (finished < 0 && errno == ECHILD)) *probe = (ConnectionProbe){0};
    }
}

// Start once per settings open. A reopen coalesces probes that are still running.
// Zero-initialize Connections. Call start, pump and destroy from the same thread.
static inline void connections_start(Connections *state)
{
    connection_probe_start(&state->codex_probe, &state->codex, CONNECTION_CODEX);
    connection_probe_start(&state->claude_probe, &state->claude, CONNECTION_CLAUDE);
    // AGY exposes no account status or usage command for non-interactive clients.
    state->agy = (ConnectionAccount){0};
}

// Nonblocking. Call once per frame, even after settings closes.
static inline void connections_pump(Connections *state)
{
    connection_probe_pump(&state->codex_probe, &state->codex);
    connection_probe_pump(&state->claude_probe, &state->claude);
}

static inline void connections_destroy(Connections *state)
{
    connection_probe_stop(&state->codex_probe);
    connection_probe_stop(&state->claude_probe);
    // Only on unload. Both groups are already killed; never wait for probe results.
    if (state->codex_probe.pid > 0) {
        while (waitpid(state->codex_probe.pid, NULL, 0) < 0 && errno == EINTR) {}
    }
    if (state->claude_probe.pid > 0) {
        while (waitpid(state->claude_probe.pid, NULL, 0) < 0 && errno == EINTR) {}
    }
    *state = (Connections){0};
}

#endif
