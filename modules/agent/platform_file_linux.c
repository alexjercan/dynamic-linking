#define _GNU_SOURCE
#include "platform.h"
#include "../../vendor/aids.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define STATE_HOME_ENV "XDG_STATE_HOME"
#define HOME_ENV "HOME"
#define DEFAULT_STATE_HOME ".local/state"
#define CONFIG_HOME_ENV "XDG_CONFIG_HOME"
#define DEFAULT_CONFIG_HOME ".config"
#define CHROMIUM_CONFIG "chromium"
#define CHROME_CONFIG "google-chrome"
#define NATIVE_HOSTS_DIRECTORY "NativeMessagingHosts"
#define HOST_MANIFEST_SUFFIX ".json"
#define HOST_MANIFEST_TEMP ".json.tmp"
#define OPEN_FD_PATH "/proc/self/fd/%d"
#define DESKTOP_TMPDIR_ENV "TMPDIR"
#define DESKTOP_SHORT_TMPDIR "/tmp"
#define DESKTOP_SOCKET_SUFFIX "/org.chromium.Chromium.XXXXXX/SingletonSocket"

struct Platform_File { int fd; };
struct Platform_State { int directory, lock; };

bool platform_path_is_absolute(const char *path) { return path[0] == '/'; }

bool platform_path_resolve(const char *path, char *out, size_t capacity) {
    char *resolved = realpath(path, NULL);
    if (!resolved) return false;
    size_t size = strlen(resolved);
    if (size < capacity) memcpy(out, resolved, size + 1);
    free(resolved);
    if (size >= capacity) { errno = ENAMETOOLONG; return false; }
    return true;
}

bool platform_current_directory(char *out, size_t capacity) { return getcwd(out, capacity) != NULL; }

bool platform_path_is_directory(const char *path) {
    struct stat info;
    if (stat(path, &info) != 0) return false;
    if (S_ISDIR(info.st_mode)) return true;
    errno = ENOTDIR;
    return false;
}

const char *platform_path_name(const char *path) {
    const char *separator = strrchr(path, '/');
    return separator ? separator + 1 : path;
}

size_t platform_path_root_length(const char *path, size_t length) {
    return length && platform_path_is_separator(path[0]) ? 1 : 0;
}

bool platform_desktop_open_uri(const char *uri) {
    GAppLaunchContext *launch = g_app_launch_context_new();
    const char *tmp = g_getenv(DESKTOP_TMPDIR_ENV);
    // Leave room for the default app's Unix socket without changing Clanker's environment.
    if (tmp && strlen(tmp) > sizeof(((struct sockaddr_un *)0)->sun_path) - sizeof DESKTOP_SOCKET_SUFFIX)
        g_app_launch_context_setenv(launch, DESKTOP_TMPDIR_ENV, DESKTOP_SHORT_TMPDIR);
    bool ok = g_app_info_launch_default_for_uri(uri, launch, NULL);
    g_object_unref(launch);
    return ok;
}

bool platform_desktop_open(const char *path) {
    GFile *file = g_file_new_for_path(path);
    char *uri = g_file_get_uri(file);
    bool ok = platform_desktop_open_uri(uri);
    g_free(uri);
    g_object_unref(file);
    return ok;
}

Platform_File *platform_file_open(const char *path, Platform_File_Info *info) {
    int handle = open(path, O_PATH | O_CLOEXEC);
    if (handle < 0) return NULL;
    struct stat st;
    int fd = -1;
    if (fstat(handle, &st) == 0) {
        if (S_ISREG(st.st_mode)) {
            char descriptor[sizeof OPEN_FD_PATH + 16];
            snprintf(descriptor, sizeof descriptor, OPEN_FD_PATH, handle);
            fd = open(descriptor, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        } else errno = EINVAL;
    }
    int error = errno;
    close(handle);
    if (fd < 0) { errno = error; return NULL; }
    Platform_File *file = malloc(sizeof *file);
    if (!file) {
        error = errno;
        close(fd);
        errno = error;
        return NULL;
    }
    file->fd = fd;
    if (info) *info = (Platform_File_Info){
        .volume = st.st_dev, .index = st.st_ino, .size = (uint64_t)st.st_size,
        .modified = st.st_mtim.tv_sec, .changed = st.st_ctim.tv_sec,
        .modified_fraction = (uint32_t)st.st_mtim.tv_nsec, .changed_fraction = (uint32_t)st.st_ctim.tv_nsec,
    };
    return file;
}

ptrdiff_t platform_file_read(Platform_File *file, void *data, size_t size) { return read(file->fd, data, size); }

bool platform_file_seek(Platform_File *file, uint64_t offset) { return lseek(file->fd, (off_t)offset, SEEK_SET) >= 0; }

bool platform_file_inside(Platform_File *file, const char *root) {
    char descriptor[sizeof OPEN_FD_PATH + 16], path[PATH_MAX];
    snprintf(descriptor, sizeof descriptor, OPEN_FD_PATH, file->fd);
    ssize_t size = readlink(descriptor, path, sizeof path);
    size_t length = strlen(root);
    return size > 0 && (size_t)size < sizeof path && (size_t)size > length &&
           !memcmp(path, root, length) && (root[length - 1] == '/' || path[length] == '/');
}

void platform_file_close(Platform_File *file) {
    if (!file) return;
    close(file->fd);
    free(file);
}

bool platform_file_same(Platform_File_Info a, Platform_File_Info b) {
    return a.volume == b.volume && a.index == b.index && a.size == b.size &&
           a.modified == b.modified && a.modified_fraction == b.modified_fraction &&
           a.changed == b.changed && a.changed_fraction == b.changed_fraction;
}

static bool private_fd(int fd, mode_t type, struct stat *info) {
    if (fstat(fd, info) != 0) return false;
    if ((info->st_mode & S_IFMT) == type && info->st_uid == geteuid() &&
        !(info->st_mode & (S_IRWXG | S_IRWXO)) && (type != S_IFREG || info->st_nlink == 1)) return true;
    errno = EACCES;
    return false;
}

/* Take ownership of parent. Check app directories without following links.
 * Existing XDG path components remain under the user's control. */
static int descend(int parent, const char *name, bool require_private) {
    if (parent < 0) return -1;
    int flags = O_DIRECTORY | O_CLOEXEC | (require_private ? O_RDONLY | O_NOFOLLOW : O_PATH);
    int directory = openat(parent, name, flags);
    if (directory < 0 && errno == ENOENT && (mkdirat(parent, name, 0700) == 0 || errno == EEXIST))
        directory = openat(parent, name, flags);
    struct stat info;
    if (directory >= 0 && require_private && !private_fd(directory, S_IFDIR, &info)) {
        int error = errno;
        close(directory);
        directory = -1;
        errno = error;
    }
    int error = errno;
    close(parent);
    errno = error;
    return directory;
}

static int open_tree(int fd, const char *path) {
    Aids_String_Slice rest = aids_string_slice_from_cstr(path), part;
    while (fd >= 0 && aids_string_slice_tokenize(&rest, '/', &part)) {
        if (!part.len) continue;
        char component[NAME_MAX + 1];
        if (part.len >= sizeof component) {
            close(fd);
            errno = ENAMETOOLONG;
            return -1;
        }
        memcpy(component, part.str, part.len);
        component[part.len] = '\0';
        fd = descend(fd, component, false);
    }
    return fd;
}

static int open_state_home(void) {
    const char *path = getenv(STATE_HOME_ENV);
    // XDG requires absolute paths. Treat a relative value as unset.
    bool use_home = !path || !platform_path_is_absolute(path);
    if (use_home) path = getenv(HOME_ENV);
    if (!path || !platform_path_is_absolute(path)) { errno = EINVAL; return -1; }
    int fd = open_tree(open("/", O_PATH | O_DIRECTORY | O_CLOEXEC), path);
    return use_home ? open_tree(fd, DEFAULT_STATE_HOME) : fd;
}

Platform_State *platform_state_open(const char *app, const char *key, const char *lock) {
    Platform_State *state = malloc(sizeof *state);
    if (!state) return NULL;
    int directory = descend(open_state_home(), app, true);
    state->directory = key ? descend(directory, key, true) : directory;
    state->lock = -1;
    if (state->directory >= 0) {
        struct stat info;
        if (!lock) return state;
        state->lock = openat(state->directory, lock, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
        if (state->lock >= 0 && private_fd(state->lock, S_IFREG, &info) && flock(state->lock, LOCK_EX | LOCK_NB) == 0)
            return state;
    }
    int error = errno;
    platform_state_close(state);
    errno = error;
    return NULL;
}

static int open_config_home(void) {
    const char *path = getenv(CONFIG_HOME_ENV);
    bool use_home = !path || !platform_path_is_absolute(path);
    if (use_home) path = getenv(HOME_ENV);
    if (!path || !platform_path_is_absolute(path)) { errno = EINVAL; return -1; }
    int fd = open_tree(open("/", O_PATH | O_DIRECTORY | O_CLOEXEC), path);
    return use_home ? open_tree(fd, DEFAULT_CONFIG_HOME) : fd;
}

static bool write_public(int directory, const char *name, const char *temp, const char *data, size_t size) {
    if (unlinkat(directory, temp, 0) != 0 && errno != ENOENT) return false;
    int fd = openat(directory, temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0) return false;
    int error = 0;
    for (size_t at = 0; at < size;) {
        ssize_t count = write(fd, data + at, size - at);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { error = count == 0 ? EIO : errno; break; }
        at += (size_t)count;
    }
    if (close(fd) != 0 && !error) error = errno;
    if (!error && renameat(directory, temp, directory, name) != 0) error = errno;
    if (!error) return true;
    unlinkat(directory, temp, 0);
    errno = error;
    return false;
}

// Register only with browsers that already have a profile directory.
int platform_browser_host_install(const char *name, const char *manifest, size_t size) {
    static const char *const browsers[] = {CHROMIUM_CONFIG, CHROME_CONFIG};
    char file[NAME_MAX + 1], temp[NAME_MAX + 1];
    int file_length = snprintf(file, sizeof file, "%s" HOST_MANIFEST_SUFFIX, name);
    int temp_length = snprintf(temp, sizeof temp, "%s" HOST_MANIFEST_TEMP, name);
    if (file_length < 0 || (size_t)file_length >= sizeof file || temp_length < 0 || (size_t)temp_length >= sizeof temp) {
        errno = ENAMETOOLONG;
        return -1;
    }
    int config = open_config_home();
    if (config < 0) return -1;
    int installed = 0, error = 0;
    for (size_t i = 0; i < sizeof browsers / sizeof *browsers; ++i) {
        int browser = openat(config, browsers[i], O_PATH | O_DIRECTORY | O_CLOEXEC);
        if (browser < 0) {
            if (errno != ENOENT) error = errno;
            continue;
        }
        int hosts = descend(browser, NATIVE_HOSTS_DIRECTORY, false);
        if (hosts >= 0 && write_public(hosts, file, temp, manifest, size)) ++installed;
        else error = errno;
        if (hosts >= 0) close(hosts);
    }
    close(config);
    if (error && !installed) { errno = error; return -1; }
    return installed;
}

bool platform_state_path(Platform_State *state, const char *name, char *out, size_t capacity) {
    char descriptor[sizeof OPEN_FD_PATH + 16], path[PATH_MAX];
    snprintf(descriptor, sizeof descriptor, OPEN_FD_PATH, state->directory);
    ssize_t size = readlink(descriptor, path, sizeof path - 1);
    if (size <= 0) return false;
    path[size] = '\0';
    int length = snprintf(out, capacity, "%s/%s", path, name);
    if (length < 0 || (size_t)length >= capacity) { errno = ENAMETOOLONG; return false; }
    return true;
}

bool platform_state_read(Platform_State *state, const char *name, char **data, size_t *size, size_t limit) {
    *data = NULL;
    *size = 0;
    int fd = openat(state->directory, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT;
    struct stat info;
    int error = 0;
    char *text = NULL;
    if (!private_fd(fd, S_IFREG, &info)) error = errno;
    else if (info.st_size <= 0 || (uint64_t)info.st_size > limit) error = EINVAL;
    else {
        size_t length = (size_t)info.st_size;
        text = malloc(length);
        if (!text) error = errno;
        else {
            for (size_t at = 0; at < length;) {
                ssize_t count = read(fd, text + at, length - at);
                if (count < 0 && errno == EINTR) continue;
                if (count <= 0) { error = count == 0 ? EINVAL : errno; break; }
                at += (size_t)count;
            }
            if (!error) { *data = text; *size = length; }
        }
    }
    close(fd);
    if (!error) return true;
    free(text);
    errno = error;
    return false;
}

bool platform_state_replace(Platform_State *state, const char *name, const char *temp, const char *text, size_t size) {
    // Only the lock holder uses this name. A leftover temporary file is not state.
    if (unlinkat(state->directory, temp, 0) != 0 && errno != ENOENT) return false;
    int fd = openat(state->directory, temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    int error = 0;
    for (size_t at = 0; at < size;) {
        ssize_t count = write(fd, text + at, size - at);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { error = count == 0 ? EIO : errno; break; }
        at += (size_t)count;
    }
    if (!error && fsync(fd) != 0) error = errno;
    if (close(fd) != 0 && !error) error = errno;
    if (!error && renameat(state->directory, temp, state->directory, name) != 0) error = errno;
    if (!error && fsync(state->directory) != 0) error = errno;
    if (!error) return true;
    unlinkat(state->directory, temp, 0);
    errno = error;
    return false;
}

void platform_state_close(Platform_State *state) {
    if (!state) return;
    if (state->lock >= 0) close(state->lock);
    if (state->directory >= 0) close(state->directory);
    free(state);
}
