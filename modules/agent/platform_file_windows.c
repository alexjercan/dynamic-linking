#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>

#include "platform.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define DEVICE_PREFIX L"\\\\.\\"
#define EXTENDED_PREFIX L"\\\\?\\"
#define UNC_PREFIX L"\\\\"
#define EXTENDED_UNC L"\\\\?\\UNC\\"
#define PRIVATE_DACL L"O:%lsD:P(A;;FA;;;%ls)"
#define PATH_CHARS 32768

struct Platform_File { HANDLE handle; };
struct Platform_State {
    HANDLE root, directory, lock;
    wchar_t *path;
    TOKEN_USER *owner;
    PSECURITY_DESCRIPTOR security;
};

static int file_error(DWORD error) {
    switch (error) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return ENOENT;
    case ERROR_ACCESS_DENIED: return EACCES;
    case ERROR_LOCK_VIOLATION: case ERROR_SHARING_VIOLATION: return EBUSY;
    case ERROR_ALREADY_EXISTS: case ERROR_FILE_EXISTS: return EEXIST;
    case ERROR_INVALID_NAME: case ERROR_INVALID_PARAMETER: return EINVAL;
    case ERROR_DIRECTORY: return ENOTDIR;
    case ERROR_NOT_ENOUGH_MEMORY: case ERROR_OUTOFMEMORY: return ENOMEM;
    case ERROR_FILENAME_EXCED_RANGE: case ERROR_INSUFFICIENT_BUFFER: return ENAMETOOLONG;
    case ERROR_DISK_FULL: return ENOSPC;
    case ERROR_NO_UNICODE_TRANSLATION: return EILSEQ;
    default: return EIO;
    }
}

static void file_close(HANDLE handle) {
    if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
}

static wchar_t *wide_path(const char *text) {
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!count) { errno = file_error(GetLastError()); return NULL; }
    wchar_t *wide = malloc((size_t)count * sizeof *wide);
    if (!wide) return NULL;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, count)) {
        errno = file_error(GetLastError());
        free(wide);
        return NULL;
    }
    for (wchar_t *p = wide; *p; ++p) if (*p == L'/') *p = L'\\';
    return wide;
}

static wchar_t *join(const wchar_t *a, const wchar_t *b, bool separator) {
    size_t first = wcslen(a), last = wcslen(b), extra = separator && first && a[first - 1] != L'\\';
    if (first + last + extra >= PATH_CHARS) { errno = ENAMETOOLONG; return NULL; }
    wchar_t *result = malloc((first + last + extra + 1) * sizeof *result);
    if (!result) return NULL;
    memcpy(result, a, first * sizeof *result);
    if (extra) result[first] = L'\\';
    memcpy(result + first + extra, b, (last + 1) * sizeof *result);
    return result;
}

static bool starts(const wchar_t *path, const wchar_t *prefix) {
    return wcsncmp(path, prefix, wcslen(prefix)) == 0;
}

static bool device_path(const wchar_t *path) {
    return starts(path, DEVICE_PREFIX) || starts(path, EXTENDED_PREFIX);
}

static bool drive(const wchar_t *path) {
    wchar_t c = path[0];
    return ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z')) && path[1] == L':' && path[2] == L'\\';
}

static wchar_t *disk_path(const wchar_t *path) {
    if (device_path(path)) { errno = EINVAL; return NULL; }
    DWORD count = GetFullPathNameW(path, 0, NULL, NULL);
    if (!count) { errno = file_error(GetLastError()); return NULL; }
    wchar_t *absolute = malloc((size_t)count * sizeof *absolute), *result = NULL;
    if (!absolute) return NULL;
    DWORD used = GetFullPathNameW(path, count, absolute, NULL);
    if (!used || used >= count) errno = used ? ENAMETOOLONG : file_error(GetLastError());
    else if (device_path(absolute)) errno = EINVAL;
    else if (drive(absolute)) result = join(EXTENDED_PREFIX, absolute, false);
    else if (starts(absolute, UNC_PREFIX)) result = join(EXTENDED_UNC, absolute + 2, false);
    else errno = EINVAL;
    free(absolute);
    return result;
}

static wchar_t *disk_path_utf8(const char *path) {
    wchar_t *wide = wide_path(path);
    wchar_t *result = wide ? disk_path(wide) : NULL;
    free(wide);
    return result;
}

static bool utf8_path(const wchar_t *path, char *out, size_t capacity) {
    if (capacity > INT_MAX) { errno = ENAMETOOLONG; return false; }
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, -1, out, (int)capacity, NULL, NULL)) return true;
    errno = file_error(GetLastError());
    return false;
}

bool platform_path_is_absolute(const char *path) {
    wchar_t *wide = wide_path(path);
    if (!wide) return false;
    bool absolute = drive(wide) || (starts(wide, UNC_PREFIX) && !device_path(wide));
    free(wide);
    return absolute;
}

bool platform_path_resolve(const char *path, char *out, size_t capacity) {
    wchar_t *disk = disk_path_utf8(path);
    if (!disk) return false;
    HANDLE handle = CreateFileW(disk, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(disk);
    if (handle == INVALID_HANDLE_VALUE) { errno = file_error(GetLastError()); return false; }
    DWORD count = GetFinalPathNameByHandleW(handle, NULL, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    DWORD error = GetLastError();
    wchar_t *name = count ? malloc((size_t)count * sizeof *name) : NULL;
    bool ok = false;
    if (!count) errno = file_error(error);
    if (name) {
        DWORD used = GetFinalPathNameByHandleW(handle, name, count, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!used || used >= count) errno = used ? ENAMETOOLONG : file_error(GetLastError());
        else if (starts(name, EXTENDED_UNC)) {
            name[6] = name[7] = L'\\';
            ok = utf8_path(name + 6, out, capacity);
        } else if (starts(name, EXTENDED_PREFIX) && drive(name + 4)) ok = utf8_path(name + 4, out, capacity);
        else errno = EINVAL;
    }
    free(name);
    file_close(handle);
    return ok;
}

bool platform_current_directory(char *out, size_t capacity) {
    DWORD count = GetCurrentDirectoryW(0, NULL);
    if (!count) { errno = file_error(GetLastError()); return false; }
    wchar_t *path = malloc((size_t)count * sizeof *path);
    if (!path) return false;
    DWORD used = GetCurrentDirectoryW(count, path);
    bool ok = false;
    if (!used || used >= count) errno = used ? ENAMETOOLONG : file_error(GetLastError());
    else ok = utf8_path(path, out, capacity);
    free(path);
    return ok;
}

bool platform_path_is_directory(const char *path) {
    wchar_t *disk = disk_path_utf8(path);
    if (!disk) return false;
    DWORD attributes = GetFileAttributesW(disk), error = GetLastError();
    free(disk);
    if (attributes == INVALID_FILE_ATTRIBUTES) { errno = file_error(error); return false; }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) { errno = ENOTDIR; return false; }
    return true;
}

const char *platform_path_name(const char *path) {
    const char *name = path;
    for (const char *p = path; *p; ++p) if (platform_path_is_separator(*p)) name = p + 1;
    return name;
}

bool platform_path_is_missing(const char *path) {
    wchar_t *disk = disk_path_utf8(path);
    if (!disk) return false;
    DWORD attributes = GetFileAttributesW(disk), error = GetLastError();
    free(disk);
    return attributes == INVALID_FILE_ATTRIBUTES && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND);
}

bool platform_path_is_inside(const char *path, const char *folder) {
    size_t length = strlen(folder);
    return length > platform_path_root_length(folder, length) && _strnicmp(path, folder, length) == 0 &&
           platform_path_is_separator(path[length]);
}

bool platform_path_is_temporary(const char *path) {
    wchar_t folder[MAX_PATH + 1];
    char name[PATH_CHARS], resolved[PATH_CHARS];
    DWORD count = GetTempPathW(MAX_PATH + 1, folder);
    return count && count <= MAX_PATH && utf8_path(folder, name, sizeof name) &&
           platform_path_resolve(name, resolved, sizeof resolved) && platform_path_is_inside(path, resolved);
}

size_t platform_path_root_length(const char *path, size_t length) {
    if (length < 3) return 0;
    char first = path[0];
    if (((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z')) &&
        path[1] == ':' && platform_path_is_separator(path[2])) return 3;
    if (!platform_path_is_separator(first) || !platform_path_is_separator(path[1])) return 0;

    // A UNC path starts with a server and share. The share is the root.
    size_t end = 2;
    while (end < length && !platform_path_is_separator(path[end])) ++end;
    if (end == 2 || end == length || (end == 3 && (path[2] == '.' || path[2] == '?'))) return 0;
    size_t share = ++end;
    while (end < length && !platform_path_is_separator(path[end])) ++end;
    return end > share ? end : 0;
}

bool platform_desktop_open_uri(const char *uri) {
    wchar_t *wide = wide_path(uri);
    if (!wide) return false;
    bool ok = (INT_PTR)ShellExecuteW(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL) > 32;
    free(wide);
    return ok;
}

bool platform_desktop_open(const char *absolute_path) {
    return platform_path_is_absolute(absolute_path) && platform_desktop_open_uri(absolute_path);
}

static uint64_t words(DWORD hi, DWORD lo) { return ((uint64_t)hi << 32) | lo; }

static bool regular(HANDLE handle, BY_HANDLE_FILE_INFORMATION *info) {
    if (GetFileType(handle) != FILE_TYPE_DISK) { errno = EINVAL; return false; }
    if (!GetFileInformationByHandle(handle, info)) { errno = file_error(GetLastError()); return false; }
    if (info->dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) { errno = EINVAL; return false; }
    return true;
}

Platform_File *platform_file_open(const char *path, Platform_File_Info *info) {
    wchar_t *disk = disk_path_utf8(path);
    if (!disk) return NULL;
    DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE inspect = CreateFileW(disk, FILE_READ_ATTRIBUTES, share, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD error = GetLastError();
    free(disk);
    if (inspect == INVALID_HANDLE_VALUE) { errno = file_error(error); return NULL; }
    BY_HANDLE_FILE_INFORMATION attributes;
    HANDLE opened = regular(inspect, &attributes) ? ReOpenFile(inspect, GENERIC_READ, share, 0) : NULL;
    error = GetLastError();
    file_close(inspect);
    if (opened == INVALID_HANDLE_VALUE) { errno = file_error(error); return NULL; }
    if (!opened) return NULL;
    Platform_File *file = malloc(sizeof *file);
    if (!file) { file_close(opened); return NULL; }
    file->handle = opened;
    if (info) {
        FILE_BASIC_INFO basic;
        if (!GetFileInformationByHandleEx(opened, FileBasicInfo, &basic, sizeof basic)) {
            errno = file_error(GetLastError());
            platform_file_close(file);
            return NULL;
        }
        *info = (Platform_File_Info){.volume = attributes.dwVolumeSerialNumber,
            .index = words(attributes.nFileIndexHigh, attributes.nFileIndexLow),
            .size = words(attributes.nFileSizeHigh, attributes.nFileSizeLow),
            .modified = basic.LastWriteTime.QuadPart, .changed = basic.ChangeTime.QuadPart};
    }
    return file;
}

ptrdiff_t platform_file_read(Platform_File *file, void *out, size_t count) {
    DWORD got;
    if (ReadFile(file->handle, out, count > INT_MAX ? INT_MAX : (DWORD)count, &got, NULL)) return got;
    DWORD error = GetLastError();
    if (error == ERROR_HANDLE_EOF) return 0;
    errno = file_error(error);
    return -1;
}

bool platform_file_seek(Platform_File *file, uint64_t offset) {
    if (SetFilePointerEx(file->handle, (LARGE_INTEGER){.QuadPart = (LONGLONG)offset}, NULL, FILE_BEGIN)) return true;
    errno = file_error(GetLastError());
    return false;
}

void platform_file_close(Platform_File *file) {
    if (file) { file_close(file->handle); free(file); }
}

bool platform_file_same(Platform_File_Info a, Platform_File_Info b) {
    return a.volume == b.volume && a.index == b.index && a.size == b.size &&
           a.modified == b.modified && a.changed == b.changed;
}

static wchar_t *state_name(const wchar_t *directory, const char *component) {
    if (!component[0] || strpbrk(component, "/\\:") || !strcmp(component, ".") || !strcmp(component, "..")) {
        errno = EINVAL;
        return NULL;
    }
    wchar_t *wide = wide_path(component);
    wchar_t *result = wide ? join(directory, wide, true) : NULL;
    free(wide);
    return result;
}

static TOKEN_USER *current_owner(void) {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) { errno = file_error(GetLastError()); return NULL; }
    DWORD count = 0;
    GetTokenInformation(token, TokenUser, NULL, 0, &count);
    TOKEN_USER *owner = count ? malloc(count) : NULL;
    if (!count) errno = file_error(GetLastError());
    if (owner && !GetTokenInformation(token, TokenUser, owner, count, &count)) {
        errno = file_error(GetLastError());
        free(owner);
        owner = NULL;
    }
    file_close(token);
    return owner;
}

static PSECURITY_DESCRIPTOR owner_security(PSID sid) {
    wchar_t *name;
    if (!ConvertSidToStringSidW(sid, &name)) { errno = file_error(GetLastError()); return NULL; }
    // The descriptor uses the SID for both the owner and the allowed entry.
    size_t capacity = ARRAYSIZE(PRIVATE_DACL) + 2 * wcslen(name);
    wchar_t *descriptor = malloc(capacity * sizeof *descriptor);
    if (!descriptor) { LocalFree(name); errno = ENOMEM; return NULL; }
    int count = swprintf(descriptor, capacity, PRIVATE_DACL, name, name);
    LocalFree(name);
    if (count < 0 || (size_t)count >= capacity) { free(descriptor); errno = EINVAL; return NULL; }
    PSECURITY_DESCRIPTOR security;
    BOOL ok = ConvertStringSecurityDescriptorToSecurityDescriptorW(descriptor, SDDL_REVISION_1, &security, NULL);
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    free(descriptor);
    if (!ok) { errno = file_error(error); return NULL; }
    return security;
}

static bool private_handle(Platform_State *state, HANDLE handle) {
    PSECURITY_DESCRIPTOR security;
    PSID owner;
    PACL acl;
    DWORD error = GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                  &owner, NULL, &acl, NULL, &security);
    if (error != ERROR_SUCCESS) { errno = file_error(error); return false; }
    bool ok = owner && EqualSid(owner, state->owner->User.Sid) && acl && acl->AceCount;
    for (unsigned i = 0; ok && i < acl->AceCount; ++i) {
        void *entry;
        ok = GetAce(acl, i, &entry) && ((ACE_HEADER *)entry)->AceType == ACCESS_ALLOWED_ACE_TYPE;
        if (ok) {
            PSID sid = &((ACCESS_ALLOWED_ACE *)entry)->SidStart;
            ok = EqualSid(sid, owner) || IsWellKnownSid(sid, WinLocalSystemSid);
        }
    }
    LocalFree(security);
    if (!ok) errno = EACCES;
    return ok;
}

static HANDLE private_directory(Platform_State *state, const wchar_t *path, SECURITY_ATTRIBUTES *access) {
    if (!CreateDirectoryW(path, access) && GetLastError() != ERROR_ALREADY_EXISTS) {
        errno = file_error(GetLastError());
        return INVALID_HANDLE_VALUE;
    }
    HANDLE handle = CreateFileW(path, FILE_READ_ATTRIBUTES | READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (handle == INVALID_HANDLE_VALUE) { errno = file_error(GetLastError()); return handle; }
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(handle, &info)) errno = file_error(GetLastError());
    else if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        errno = EACCES;
    else if (private_handle(state, handle)) return handle;
    file_close(handle);
    return INVALID_HANDLE_VALUE;
}

static HANDLE state_open_file(Platform_State *state, const wchar_t *name, DWORD access, DWORD share, DWORD mode,
                              SECURITY_ATTRIBUTES *security, BY_HANDLE_FILE_INFORMATION *attrs) {
    HANDLE file = CreateFileW(name, access | READ_CONTROL, share, security, mode, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) { errno = file_error(GetLastError()); return file; }
    if (regular(file, attrs) && private_handle(state, file)) {
        if (attrs->nNumberOfLinks == 1) return file;
        errno = EACCES;
    }
    file_close(file);
    return INVALID_HANDLE_VALUE;
}

Platform_State *platform_state_open(const char *app, const char *key, const char *lock) {
    Platform_State *state = calloc(1, sizeof *state);
    if (!state) return NULL;
    PWSTR local = NULL;
    wchar_t *base = NULL, *lock_path = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_CREATE, NULL, &local))) { errno = EIO; goto failed; }
    base = disk_path(local);
    if (!base) goto failed;
    state->path = state_name(base, app);
    state->owner = current_owner();
    if (!state->path || !state->owner || !(state->security = owner_security(state->owner->User.Sid))) goto failed;
    SECURITY_ATTRIBUTES security = {.nLength = sizeof security, .lpSecurityDescriptor = state->security};
    state->root = private_directory(state, state->path, &security);
    if (state->root == INVALID_HANDLE_VALUE) goto failed;
    if (key) {
        wchar_t *folder = state_name(state->path, key);
        if (!folder) goto failed;
        free(state->path);
        state->path = folder;
        state->directory = private_directory(state, folder, &security);
        if (state->directory == INVALID_HANDLE_VALUE) goto failed;
    }
    if (!lock) {
        free(base);
        CoTaskMemFree(local);
        return state;
    }
    lock_path = state_name(state->path, lock);
    if (!lock_path) goto failed;
    BY_HANDLE_FILE_INFORMATION attrs;
    state->lock = state_open_file(state, lock_path, GENERIC_READ | GENERIC_WRITE, 0, OPEN_ALWAYS, &security, &attrs);
    if (state->lock == INVALID_HANDLE_VALUE) goto failed;
    free(base);
    free(lock_path);
    CoTaskMemFree(local);
    return state;
failed:
    free(base);
    free(lock_path);
    CoTaskMemFree(local);
    platform_state_close(state);
    return NULL;
}

bool platform_state_path(Platform_State *state, const char *name, char *out, size_t capacity) {
    wchar_t *path = state_name(state->path, name);
    if (!path) return false;
    bool ok = starts(path, EXTENDED_PREFIX) && drive(path + 4) ? utf8_path(path + 4, out, capacity) : utf8_path(path, out, capacity);
    free(path);
    return ok;
}

bool platform_state_directory(Platform_State *state, const char *name, char *out, size_t capacity) {
    wchar_t *path = state_name(state->path, name);
    if (!path) return false;
    SECURITY_ATTRIBUTES security = {.nLength = sizeof security, .lpSecurityDescriptor = state->security};
    HANDLE directory = private_directory(state, path, &security);
    free(path);
    if (directory == INVALID_HANDLE_VALUE) return false;
    file_close(directory);
    return platform_state_path(state, name, out, capacity);
}

// Chromium reads native host registrations from the registry. Clanker does not install them on Windows yet.
int platform_browser_host_install(Platform_Browser family, const char *name, const char *manifest, size_t size) {
    (void)family;
    (void)name;
    (void)manifest;
    (void)size;
    errno = ENOSYS;
    return -1;
}

bool platform_data_install(const char *source, const char *destination, size_t limit, char *out, size_t capacity) {
    (void)source;
    (void)destination;
    (void)limit;
    (void)out;
    (void)capacity;
    errno = ENOSYS;
    return false;
}

bool platform_state_read(Platform_State *state, const char *name, char **data, size_t *size, size_t limit) {
    *data = NULL;
    *size = 0;
    wchar_t *path = state_name(state->path, name);
    if (!path) return false;
    BY_HANDLE_FILE_INFORMATION attrs;
    HANDLE file = state_open_file(state, path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, NULL, &attrs);
    free(path);
    if (file == INVALID_HANDLE_VALUE) return errno == ENOENT;
    uint64_t length = words(attrs.nFileSizeHigh, attrs.nFileSizeLow);
    if (!length || length > limit || length >= SIZE_MAX) { errno = EINVAL; file_close(file); return false; }
    char *text = malloc((size_t)length + 1);
    if (!text) { file_close(file); return false; }
    for (size_t at = 0; at < length;) {
        Platform_File opened = {.handle = file};
        ptrdiff_t got = platform_file_read(&opened, text + at, (size_t)length - at);
        if (got <= 0) {
            if (!got) errno = EINVAL;
            file_close(file);
            free(text);
            return false;
        }
        at += (size_t)got;
    }
    file_close(file);
    text[length] = '\0';
    *data = text;
    *size = (size_t)length;
    return true;
}

bool platform_state_replace(Platform_State *state, const char *name, const char *temporary, const char *data, size_t size) {
    wchar_t *target = state_name(state->path, name), *temp = state_name(state->path, temporary);
    bool ok = false;
    if (target && temp) {
        if (!DeleteFileW(temp) && GetLastError() != ERROR_FILE_NOT_FOUND) { errno = file_error(GetLastError()); goto done; }
        SECURITY_ATTRIBUTES security = {.nLength = sizeof security, .lpSecurityDescriptor = state->security};
        BY_HANDLE_FILE_INFORMATION attrs;
        HANDLE file = state_open_file(state, temp, GENERIC_WRITE, 0, CREATE_NEW, &security, &attrs);
        if (file == INVALID_HANDLE_VALUE) goto done;
        int error = 0;
        for (size_t at = 0; at < size;) {
            DWORD written;
            if (!WriteFile(file, data + at, size - at > INT_MAX ? INT_MAX : (DWORD)(size - at), &written, NULL)) {
                error = file_error(GetLastError());
                break;
            }
            if (!written) { error = EIO; break; }
            at += written;
        }
        if (!error && !FlushFileBuffers(file)) error = file_error(GetLastError());
        file_close(file);
        if (!error && !MoveFileExW(temp, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) error = file_error(GetLastError());
        if (error) { DeleteFileW(temp); errno = error; }
        else ok = true;
    }
done:
    free(target);
    free(temp);
    return ok;
}

bool platform_file_remove(const char *path) {
    wchar_t *wide = wide_path(path);
    bool ok = wide && (DeleteFileW(wide) || GetLastError() == ERROR_FILE_NOT_FOUND);
    if (wide && !ok) errno = file_error(GetLastError());
    free(wide);
    return ok;
}

bool platform_state_remove(Platform_State *state, const char *name) {
    wchar_t *path = state_name(state->path, name);
    bool ok = path && (DeleteFileW(path) || GetLastError() == ERROR_FILE_NOT_FOUND);
    if (path && !ok) errno = file_error(GetLastError());
    free(path);
    return ok;
}

void platform_state_close(Platform_State *state) {
    if (!state) return;
    file_close(state->lock);
    file_close(state->directory);
    file_close(state->root);
    LocalFree(state->security);
    free(state->owner);
    free(state->path);
    free(state);
}
