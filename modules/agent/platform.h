#ifndef CLANKER_PLATFORM_H
#define CLANKER_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Failed operations set errno. Stream I/O is nonblocking: -1 with EAGAIN
 * means retry on a later frame; a zero-byte read means end of stream. */
typedef struct Platform_Process Platform_Process;
typedef enum { PLATFORM_STDIN_INHERIT, PLATFORM_STDIN_NULL, PLATFORM_STDIN_PIPE } Platform_Stdin;
typedef enum { PLATFORM_STDERR_INHERIT, PLATFORM_STDERR_NULL, PLATFORM_STDERR_MERGE } Platform_Stderr;
typedef struct {
    char *const *argv;
    char *const *environment; /* NULL inherits the current environment. */
    const char *directory;   /* NULL keeps the current directory. */
    Platform_Stdin input;
    Platform_Stderr error;
} Platform_Launch;

/* Copy the current environment as UTF-8 assignments. */
char **platform_environment(void);
void platform_environment_free(char **environment);
/* prefix is an ASCII variable name followed by '='. */
bool platform_environment_has(const char *entry, const char *prefix);
/* Check for a native executable without starting it. */
bool platform_executable_available(const char *program);
Platform_Process *platform_process_start(Platform_Launch launch);
ptrdiff_t platform_process_read(Platform_Process *process, void *bytes, size_t count);
/* After EAGAIN, retry from the same unconsumed bytes. The buffer may move. */
ptrdiff_t platform_process_write(Platform_Process *process, const void *bytes, size_t count);
void platform_process_close_output(Platform_Process *process);
void platform_process_close_streams(Platform_Process *process);
bool platform_process_stop(Platform_Process *process, bool force);
/* Inspect the leader without releasing the process tree. Returns -1 on error,
 * 0 while running, or 1 after exit. A signal exit has code -1. */
int platform_process_exit(Platform_Process *process, int *code);
/* Free after exit. Wait only when requested. A NULL process is already reaped. */
bool platform_process_reap(Platform_Process **process, bool wait);
uint64_t platform_process_id(const Platform_Process *process);
int64_t platform_monotonic_ms(void);
void platform_sleep_ms(unsigned milliseconds);

/* Paths at the interface are UTF-8. Platform-specific paths and handles stay here. */
bool platform_path_is_absolute(const char *path);
bool platform_path_resolve(const char *path, char *out, size_t capacity);
bool platform_current_directory(char *out, size_t capacity);
bool platform_path_is_directory(const char *path);
const char *platform_path_name(const char *path);
/* True only if nothing exists at the path. Other errors are not a missing path. */
bool platform_path_is_missing(const char *path);
/* True for a resolved path below a temporary directory of the system or of the environment. */
bool platform_path_is_temporary(const char *path);
/* True if a resolved path is below a resolved folder. */
bool platform_path_is_inside(const char *path, const char *folder);
static inline bool platform_path_is_separator(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}
size_t platform_path_root_length(const char *path, size_t length);

/* Number of bytes in the parent prefix, or zero at a root or without an absolute path. */
static inline size_t platform_path_parent_length(const char *path, size_t length) {
    size_t root = platform_path_root_length(path, length);
    if (!root) return 0;
    while (length > root && platform_path_is_separator(path[length - 1])) --length;
    if (length == root) return 0;
    while (length > root && !platform_path_is_separator(path[length - 1])) --length;
    while (length > root && platform_path_is_separator(path[length - 1])) --length;
    return length;
}

bool platform_desktop_open(const char *absolute_path);
bool platform_desktop_open_uri(const char *uri);
typedef enum { PLATFORM_BROWSER_CHROMIUM, PLATFORM_BROWSER_FIREFOX } Platform_Browser;
/* Register a native messaging host manifest for the current user with each installed
 * browser of this family. Returns the number of browsers that received it. */
int platform_browser_host_install(Platform_Browser, const char *name, const char *manifest, size_t size);
/* Copy the regular files in source into destination under the per-user data directory.
 * Files over limit bytes fail. out receives the absolute destination path. */
bool platform_data_install(const char *source, const char *destination, size_t limit, char *out, size_t capacity);

typedef struct Platform_File Platform_File;
typedef struct {
    uint64_t volume, index, size;
    int64_t modified, changed;
    uint32_t modified_fraction, changed_fraction;
} Platform_File_Info;
/* Reject special files without activating them. */
Platform_File *platform_file_open(const char *path, Platform_File_Info *info);
ptrdiff_t platform_file_read(Platform_File *file, void *data, size_t size);
/* Set the absolute offset of the next read. */
bool platform_file_seek(Platform_File *file, uint64_t offset);
void platform_file_close(Platform_File *file);
/* A missing file is success. */
bool platform_file_remove(const char *path);
bool platform_file_same(Platform_File_Info a, Platform_File_Info b);

typedef struct Platform_State Platform_State;
/* Own a private state directory and its exclusive lock. key may be NULL.
 * A NULL lock opens the directory to read files another process owns. */
Platform_State *platform_state_open(const char *app, const char *key, const char *lock);
/* Write the absolute UTF-8 path of a file in the state directory. */
bool platform_state_path(Platform_State *state, const char *name, char *out, size_t capacity);
/* Create a private subdirectory if it is absent and write its absolute UTF-8 path. */
bool platform_state_directory(Platform_State *state, const char *name, char *out, size_t capacity);
/* Missing files return success with NULL data. Otherwise the caller frees data.
 * A zero byte follows the data; size does not count it. */
bool platform_state_read(Platform_State *state, const char *name, char **data, size_t *size, size_t limit);
bool platform_state_replace(Platform_State *state, const char *name, const char *temporary,
                            const char *data, size_t size);
/* Delete a file in the state directory. A missing file is success. */
bool platform_state_remove(Platform_State *state, const char *name);
void platform_state_close(Platform_State *state);

#define PLATFORM_LOOPBACK_HOST "127.0.0.1"
typedef struct Platform_Socket Platform_Socket;
Platform_Socket *platform_listen_loopback(int backlog, unsigned *port);
Platform_Socket *platform_socket_accept(Platform_Socket *listener);
ptrdiff_t platform_socket_receive(Platform_Socket *socket, void *data, size_t size, bool peek);
ptrdiff_t platform_socket_send(Platform_Socket *socket, const void *data, size_t size);
void platform_socket_close(Platform_Socket *socket);

#endif
