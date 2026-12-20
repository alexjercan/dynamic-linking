#define _GNU_SOURCE
#include "platform.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define NULL_DEVICE "/dev/null"

extern char **environ;

static bool executable_file(const char *path) {
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode) && access(path, X_OK) == 0;
}

bool platform_executable_available(const char *program) {
    if (strchr(program, '/')) return executable_file(program);
    const char *path = getenv("PATH");
    char *system_path = NULL;
    if (!path) {
        size_t size = confstr(_CS_PATH, NULL, 0);
        if (!size || !(system_path = malloc(size))) return false;
        if (!confstr(_CS_PATH, system_path, size)) {
            free(system_path);
            return false;
        }
        path = system_path;
    }
    size_t name_length = strlen(program) + 1;
    char *candidate = malloc(strlen(path) + name_length + 1);
    bool found = false;
    for (const char *entry = path; candidate && entry;) {
        const char *end = strchr(entry, ':');
        size_t length = end ? (size_t)(end - entry) : strlen(entry);
        memcpy(candidate, entry, length);
        if (length) candidate[length++] = '/';
        memcpy(candidate + length, program, name_length);
        if ((found = executable_file(candidate))) break;
        entry = end ? end + 1 : NULL;
    }
    free(candidate);
    free(system_path);
    return found;
}

struct Platform_Process {
    pid_t pid;
    int input, output;
};

void platform_environment_free(char **environment) {
    if (!environment) return;
    for (size_t i = 0; environment[i]; ++i) free(environment[i]);
    free(environment);
}

char **platform_environment(void) {
    size_t count = 0;
    while (environ[count]) ++count;
    char **copy = calloc(count + 1, sizeof *copy);
    if (!copy) return NULL;
    for (size_t i = 0; i < count; ++i) {
        copy[i] = strdup(environ[i]);
        if (!copy[i]) {
            platform_environment_free(copy);
            return NULL;
        }
    }
    return copy;
}

bool platform_environment_has(const char *entry, const char *prefix) {
    return strncmp(entry, prefix, strlen(prefix)) == 0;
}

static void close_pipe(int *fd) {
    if (*fd >= 0) close(*fd);
    *fd = -1;
}

static bool make_pipe(int fds[2], unsigned parent_end) {
    if (pipe2(fds, O_CLOEXEC) < 0) return false;
    // These are also used as sources of dup2 when the parent starts without stdio.
    for (unsigned i = 0; i < 2; ++i) {
        if (fds[i] > STDERR_FILENO) continue;
        int fd = fcntl(fds[i], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        if (fd < 0) return false;
        close(fds[i]);
        fds[i] = fd;
    }
    return fcntl(fds[parent_end], F_SETFL, O_NONBLOCK) == 0;
}

static int spawn_actions(posix_spawn_file_actions_t *actions, Platform_Launch launch,
                         int input, int output) {
    int error = 0;
    if (launch.input == PLATFORM_STDIN_PIPE)
        error = posix_spawn_file_actions_adddup2(actions, input, STDIN_FILENO);
    else if (launch.input == PLATFORM_STDIN_NULL)
        error = posix_spawn_file_actions_addopen(actions, STDIN_FILENO, NULL_DEVICE, O_RDONLY, 0);
    if (!error) error = posix_spawn_file_actions_adddup2(actions, output, STDOUT_FILENO);
    if (!error && launch.error == PLATFORM_STDERR_MERGE)
        error = posix_spawn_file_actions_adddup2(actions, output, STDERR_FILENO);
    else if (!error && launch.error == PLATFORM_STDERR_NULL)
        error = posix_spawn_file_actions_addopen(actions, STDERR_FILENO, NULL_DEVICE, O_WRONLY, 0);
    if (!error && launch.directory) error = posix_spawn_file_actions_addchdir_np(actions, launch.directory);
    return error;
}

static int spawn_child(Platform_Process *process, Platform_Launch launch, int input, int output) {
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error) return error;
    error = spawn_actions(&actions, launch, input, output);
    posix_spawnattr_t attrs;
    if (!error) error = posix_spawnattr_init(&attrs);
    if (!error) {
        sigset_t defaults;
        sigemptyset(&defaults);
        sigaddset(&defaults, SIGPIPE);
        sigaddset(&defaults, SIGINT);
        error = posix_spawnattr_setsigdefault(&attrs, &defaults);
        if (!error) error = posix_spawnattr_setpgroup(&attrs, 0);
        if (!error) error = posix_spawnattr_setflags(&attrs, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
        if (!error) error = posix_spawnp(&process->pid, launch.argv[0], &actions, &attrs,
                                         launch.argv, launch.environment ? launch.environment : environ);
        posix_spawnattr_destroy(&attrs);
    }
    posix_spawn_file_actions_destroy(&actions);
    return error;
}

Platform_Process *platform_process_start(Platform_Launch launch) {
    Platform_Process *process = malloc(sizeof *process);
    if (!process) return NULL;
    int input[2] = {-1, -1}, output[2] = {-1, -1};
    int error = 0;
    if (!make_pipe(output, 0) || (launch.input == PLATFORM_STDIN_PIPE && !make_pipe(input, 1))) error = errno;
    else error = spawn_child(process, launch, input[0], output[1]);
    close_pipe(&input[0]);
    close_pipe(&output[1]);
    if (error) {
        close_pipe(&input[1]);
        close_pipe(&output[0]);
        free(process);
        errno = error;
        return NULL;
    }
    process->input = input[1];
    process->output = output[0];
    return process;
}

ptrdiff_t platform_process_read(Platform_Process *process, void *bytes, size_t count) {
    return read(process->output, bytes, count);
}

ptrdiff_t platform_process_write(Platform_Process *process, const void *bytes, size_t count) {
    // A failed write must not raise SIGPIPE or change the host's signal policy.
    sigset_t signal, previous, pending;
    sigemptyset(&signal);
    sigaddset(&signal, SIGPIPE);
    int error = pthread_sigmask(SIG_BLOCK, &signal, &previous);
    if (error) { errno = error; return -1; }
    ssize_t n = -1;
    if (sigpending(&pending) == 0) {
        n = write(process->input, bytes, count);
        error = errno;
        if (n < 0 && error == EPIPE && !sigismember(&pending, SIGPIPE)) {
            struct timespec no_wait = {0};
            while (sigtimedwait(&signal, NULL, &no_wait) < 0 && errno == EINTR) {}
        }
    } else error = errno;
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    errno = error;
    return n;
}

void platform_process_close_output(Platform_Process *process) { close_pipe(&process->output); }

void platform_process_close_streams(Platform_Process *process) {
    close_pipe(&process->input);
    close_pipe(&process->output);
}

bool platform_process_stop(Platform_Process *process, bool force) {
    return !process || kill(-process->pid, force ? SIGKILL : SIGTERM) == 0;
}

int platform_process_exit(Platform_Process *process, int *code) {
    siginfo_t info = {0};
    int result;
    do { result = waitid(P_PID, (id_t)process->pid, &info, WEXITED | WNOWAIT | WNOHANG); }
    while (result < 0 && errno == EINTR);
    if (result < 0) return -1;
    if (!info.si_pid) return 0;
    if (code) *code = info.si_code == CLD_EXITED ? info.si_status : -1;
    return 1;
}

bool platform_process_reap(Platform_Process **process, bool wait) {
    Platform_Process *child = *process;
    if (!child) return true;
    pid_t result;
    do { result = waitpid(child->pid, NULL, wait ? 0 : WNOHANG); }
    while (result < 0 && errno == EINTR);
    if (result <= 0 && !(result < 0 && errno == ECHILD)) return false;
    platform_process_close_streams(child);
    free(child);
    *process = NULL;
    return true;
}

uint64_t platform_process_id(const Platform_Process *process) {
    return process ? (uint64_t)process->pid : 0;
}

int64_t platform_monotonic_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) return -1;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void platform_sleep_ms(unsigned milliseconds) {
    struct timespec wait = {.tv_sec = milliseconds / 1000, .tv_nsec = (milliseconds % 1000) * 1000000L};
    while (nanosleep(&wait, &wait) != 0 && errno == EINTR) {}
}
