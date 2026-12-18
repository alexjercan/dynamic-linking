#define _GNU_SOURCE
#include "agent_workspace.h"
#include "../../vendor/aids.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define STATE_HOME_ENV "XDG_STATE_HOME"
#define HOME_ENV "HOME"
#define DEFAULT_STATE_HOME ".local/state"
#define APP_STATE_DIRECTORY "clanker"
#define WORKSPACE_KEY_SIZE (2 * SHA256_DIGEST_LENGTH + 1)
#define WORKSPACE_LOCK "agents.lock"
#define WORKSPACE_STATE "agents.json"
#define WORKSPACE_TEMP "agents.tmp"
#define CATALOG_LOCK "namespaces.lock"
#define CATALOG_STATE "namespaces.json"
#define CATALOG_TEMP "namespaces.tmp"
#define OPEN_FD_PATH "/proc/self/fd/%d"

int agent_open_regular_file(const char *path, struct stat *info) {
    int handle = open(path, O_PATH | O_CLOEXEC);
    if (handle < 0) return -1;
    int fd = -1;
    if (fstat(handle, info) == 0 && S_ISREG(info->st_mode)) {
        char descriptor[sizeof OPEN_FD_PATH + 16];
        snprintf(descriptor, sizeof descriptor, OPEN_FD_PATH, handle);
        fd = open(descriptor, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    }
    close(handle);
    return fd;
}

static bool private_type(const struct stat *info, mode_t type) {
    return (info->st_mode & S_IFMT) == type && info->st_uid == geteuid() &&
           !(info->st_mode & (S_IRWXG | S_IRWXO));
}

static bool private_fd(int fd, mode_t type, struct stat *info) {
    if (fstat(fd, info) != 0) return false;
    if (private_type(info, type) && (type != S_IFREG || info->st_nlink == 1)) return true;
    errno = EACCES;
    return false;
}

/* Take ownership of parent. Check Clanker directories without following links.
 * Existing XDG path components remain under the user's control. */
static int descend(int parent, const char *name, bool require_private) {
    if (parent < 0) return -1;
    int flags = O_DIRECTORY | O_CLOEXEC | (require_private ? O_RDONLY | O_NOFOLLOW : O_PATH);
    int directory = openat(parent, name, flags);
    if (directory < 0 && errno == ENOENT && (mkdirat(parent, name, 0700) == 0 || errno == EEXIST)) {
        directory = openat(parent, name, flags);
    }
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
    bool use_home = !path || path[0] != '/';
    if (use_home) path = getenv(HOME_ENV);
    if (!path || path[0] != '/') {
        errno = EINVAL;
        return -1;
    }
    int fd = open_tree(open("/", O_PATH | O_DIRECTORY | O_CLOEXEC), path);
    return use_home ? open_tree(fd, DEFAULT_STATE_HOME) : fd;
}

static bool workspace_key(const char *cwd, char key[WORKSPACE_KEY_SIZE]) {
    static const char hex[] = "0123456789abcdef";
    unsigned char digest[SHA256_DIGEST_LENGTH];
    if (cwd[0] != '/') {
        errno = EINVAL;
        return false;
    }
    if (!SHA256((const unsigned char *)cwd, strlen(cwd), digest)) {
        errno = EIO;
        return false;
    }
    for (size_t i = 0; i < sizeof digest; ++i) {
        key[2 * i] = hex[digest[i] >> 4];
        key[2 * i + 1] = hex[digest[i] & 15];
    }
    key[2 * sizeof digest] = '\0';
    return true;
}

static bool lock_state(Agent_Workspace *workspace, const char *name) {
    if (workspace->directory < 0) return false;
    struct stat info;
    workspace->lock = openat(workspace->directory, name,
                             O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
    return workspace->lock >= 0 && private_fd(workspace->lock, S_IFREG, &info) &&
           flock(workspace->lock, LOCK_EX | LOCK_NB) == 0;
}

bool agent_workspace_open(Agent_Workspace *workspace, const char *cwd) {
    *workspace = (Agent_Workspace){.directory = -1, .lock = -1};
    char key[WORKSPACE_KEY_SIZE];
    if (!workspace_key(cwd, key)) return false;
    int root = descend(open_state_home(), APP_STATE_DIRECTORY, true);
    workspace->directory = descend(root, key, true);
    return lock_state(workspace, WORKSPACE_LOCK);
}

bool agent_namespace_catalog_open(Agent_Workspace *workspace) {
    *workspace = (Agent_Workspace){.directory = descend(open_state_home(), APP_STATE_DIRECTORY, true),
                                  .lock = -1, .catalog = true};
    return lock_state(workspace, CATALOG_LOCK);
}

bool agent_workspace_read(Agent_Workspace workspace, struct json_object **state) {
    *state = NULL;
    const char *name = workspace.catalog ? CATALOG_STATE : WORKSPACE_STATE;
    int fd = openat(workspace.directory, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT;
    struct stat info;
    bool ok = false;
    int error;
    if (!private_fd(fd, S_IFREG, &info)) goto end;
    if (info.st_size <= 0 || info.st_size >= INT_MAX) {
        errno = EINVAL;
        goto end;
    }
    char *text = malloc((size_t)info.st_size);
    if (!text) goto end;
    size_t size = (size_t)info.st_size;
    for (size_t at = 0; at < size;) {
        ssize_t count = read(fd, text + at, size - at);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            if (count == 0) errno = EINVAL;
            goto free_text;
        }
        at += (size_t)count;
    }
    struct json_tokener *parser = json_tokener_new();
    if (!parser) goto free_text;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    *state = json_tokener_parse_ex(parser, text, (int)size);
    ok = json_tokener_get_error(parser) == json_tokener_success &&
         json_tokener_get_parse_end(parser) == size && json_object_is_type(*state, json_type_object);
    json_tokener_free(parser);
    if (!ok) {
        json_object_put(*state);
        *state = NULL;
        errno = EINVAL;
    }
free_text:
    free(text);
end:
    error = errno;
    close(fd);
    errno = error;
    return ok;
}

bool agent_workspace_write(Agent_Workspace workspace, struct json_object *state) {
    size_t size;
    const char *text = json_object_to_json_string_length(state, JSON_C_TO_STRING_PLAIN, &size);
    if (!text) {
        errno = ENOMEM;
        return false;
    }
    if (size >= INT_MAX) {
        errno = EFBIG;
        return false;
    }
    const char *name = workspace.catalog ? CATALOG_STATE : WORKSPACE_STATE;
    const char *temp = workspace.catalog ? CATALOG_TEMP : WORKSPACE_TEMP;
    // Only the lock holder uses this name. A leftover temporary file is not state.
    if (unlinkat(workspace.directory, temp, 0) != 0 && errno != ENOENT) return false;
    int fd = openat(workspace.directory, temp,
                    O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    int error = 0;
    for (size_t at = 0; at < size;) {
        ssize_t count = write(fd, text + at, size - at);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            error = count == 0 ? EIO : errno;
            break;
        }
        at += (size_t)count;
    }
    if (!error && fsync(fd) != 0) error = errno;
    if (close(fd) != 0 && !error) error = errno;
    if (!error && renameat(workspace.directory, temp, workspace.directory, name) != 0)
        error = errno;
    if (!error && fsync(workspace.directory) != 0) error = errno;
    if (!error) return true;
    unlinkat(workspace.directory, temp, 0);
    errno = error;
    return false;
}

void agent_workspace_close(Agent_Workspace workspace) {
    if (workspace.lock >= 0) close(workspace.lock);
    if (workspace.directory >= 0) close(workspace.directory);
}
