#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include "platform.h"
#include "../../vendor/aids.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define NULL_DEVICE L"NUL"
#define EXECUTABLE_EXTENSION L".exe"
#define SEARCH_PATH_ENV L"PATH"
#define INPUT_PIPE_NAME L"\\\\.\\pipe\\clanker-stdin-%08lx-%08lx%08lx%08lx%08lx"
#define PROCESS_STOP_CODE ((UINT)0xc000013au)
#define WRITE_CAP (16u * 1024u)

struct Platform_Process {
    HANDLE process, job, input, output;
    DWORD id;
    OVERLAPPED write;
    bool write_pending;
    unsigned char pending[WRITE_CAP];
};

static int windows_error(DWORD error) {
    switch (error) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: case ERROR_ENVVAR_NOT_FOUND: return ENOENT;
    case ERROR_ACCESS_DENIED: return EACCES;
    case ERROR_INVALID_HANDLE: return EBADF;
    case ERROR_NOT_ENOUGH_MEMORY: case ERROR_OUTOFMEMORY: return ENOMEM;
    case ERROR_BAD_EXE_FORMAT: return ENOEXEC;
    case ERROR_BROKEN_PIPE: case ERROR_NO_DATA: case ERROR_PIPE_NOT_CONNECTED: return EPIPE;
    case ERROR_FILENAME_EXCED_RANGE: return ENAMETOOLONG;
    case ERROR_INVALID_NAME: case ERROR_INVALID_PARAMETER: return EINVAL;
    case ERROR_NO_UNICODE_TRANSLATION: return EILSEQ;
    case ERROR_IO_PENDING: case ERROR_IO_INCOMPLETE: return EAGAIN;
    case ERROR_OPERATION_ABORTED: return ECANCELED;
    default: return EIO;
    }
}

static wchar_t *to_wide(const char *text) {
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!size) { errno = windows_error(GetLastError()); return NULL; }
    wchar_t *wide = malloc((size_t)size * sizeof *wide);
    if (!wide) return NULL;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, size)) {
        errno = windows_error(GetLastError());
        free(wide);
        return NULL;
    }
    return wide;
}

static char *to_utf8(const wchar_t *text) {
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, NULL, 0, NULL, NULL);
    if (!size) { errno = windows_error(GetLastError()); return NULL; }
    char *utf8 = malloc((size_t)size);
    if (!utf8) return NULL;
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, utf8, size, NULL, NULL)) {
        errno = windows_error(GetLastError());
        free(utf8);
        return NULL;
    }
    return utf8;
}

void platform_environment_free(char **environment) {
    if (!environment) return;
    for (size_t i = 0; environment[i]; ++i) free(environment[i]);
    free(environment);
}

char **platform_environment(void) {
    wchar_t *block = GetEnvironmentStringsW();
    if (!block) { errno = windows_error(GetLastError()); return NULL; }
    size_t count = 0;
    for (const wchar_t *p = block; *p; p += wcslen(p) + 1) ++count;
    char **environment = calloc(count + 1, sizeof *environment);
    if (environment) {
        size_t i = 0;
        for (const wchar_t *p = block; *p; p += wcslen(p) + 1) {
            environment[i] = to_utf8(p);
            if (!environment[i]) {
                platform_environment_free(environment);
                environment = NULL;
                break;
            }
            ++i;
        }
    }
    int error = errno;
    FreeEnvironmentStringsW(block);
    errno = error;
    return environment;
}

bool platform_environment_has(const char *entry, const char *prefix) {
    // Windows environment variable names are case-insensitive. The prefix is ASCII.
    for (; *prefix; ++prefix, ++entry) {
        unsigned char a = (unsigned char)*entry, b = (unsigned char)*prefix;
        if (a >= 'a' && a <= 'z') a -= 'a' - 'A';
        if (b >= 'a' && b <= 'z') b -= 'a' - 'A';
        if (a != b) return false;
    }
    return true;
}

static int name_size(const wchar_t *assignment) {
    // Environment blocks can contain hidden drive entries such as =C:=C:\\work.
    const wchar_t *end = wcschr(assignment + (*assignment == L'='), L'=');
    return (int)(end ? (size_t)(end - assignment) : wcslen(assignment));
}

static int compare_entry(const void *a, const void *b) {
    const wchar_t *first = *(wchar_t *const *)a, *second = *(wchar_t *const *)b;
    return CompareStringOrdinal(first, name_size(first), second, name_size(second), TRUE) - CSTR_EQUAL;
}

static wchar_t *environment_block(char *const environment[]) {
    Aids_Array entries;
    aids_array_init(&entries, sizeof(wchar_t *));
    size_t total = 1;
    wchar_t *block = NULL;
    for (size_t i = 0; environment[i]; ++i) {
        wchar_t *entry = to_wide(environment[i]);
        if (!entry) goto done;
        size_t chars = wcslen(entry) + 1;
        if (!name_size(entry) || !wcschr(entry + (*entry == L'='), L'=')) {
            free(entry);
            errno = EINVAL;
            goto done;
        }
        if (chars > SIZE_MAX / sizeof *entry - total || aids_array_append(&entries, &entry) != AIDS_OK) {
            free(entry);
            errno = ENOMEM;
            goto done;
        }
        total += chars;
    }
    wchar_t **items = (wchar_t **)entries.items;
    if (entries.count > 1) qsort(items, entries.count, sizeof *items, compare_entry);
    block = calloc(total > 1 ? total : 2, sizeof *block);
    if (!block) goto done;
    wchar_t *out = block;
    for (size_t i = 0; i < entries.count; ++i) {
        size_t chars = wcslen(items[i]) + 1;
        memcpy(out, items[i], chars * sizeof *out);
        out += chars;
    }
done:
    for (size_t i = 0; i < entries.count; ++i) free(((wchar_t **)entries.items)[i]);
    aids_array_free(&entries);
    return block;
}

static bool append_chars(Aids_String_Builder *line, char c, size_t count) {
    for (size_t i = 0; i < count; ++i) if (aids_string_builder_appendc(line, c) != AIDS_OK) return false;
    return true;
}

static bool append_argument(Aids_String_Builder *line, const char *arg) {
    if (!append_chars(line, '"', 1)) return false;
    // The Windows CRT treats backslashes before a quote specially.
    for (;;) {
        size_t slashes = 0;
        while (*arg == '\\') { ++slashes; ++arg; }
        if (!append_chars(line, '\\', slashes)) return false;
        if ((!*arg || *arg == '"') && !append_chars(line, '\\', slashes + (*arg == '"'))) return false;
        if (!*arg) break;
        if (!append_chars(line, *arg++, 1)) return false;
    }
    return append_chars(line, '"', 1);
}

static wchar_t *command_line(char *const argv[]) {
    Aids_String_Builder line;
    aids_string_builder_init(&line);
    wchar_t *wide = NULL;
    // argv[0] has separate CRT parsing rules. An executable path cannot contain a quote.
    if (!argv || !argv[0] || !argv[0][0] || strchr(argv[0], '"')) { errno = EINVAL; goto done; }
    if (aids_string_builder_append(&line, "\"%s\"", argv[0]) != AIDS_OK) goto allocation_failed;
    for (size_t i = 1; argv[i]; ++i) {
        if (!append_chars(&line, ' ', 1) || !append_argument(&line, argv[i])) goto allocation_failed;
    }
    if (!append_chars(&line, '\0', 1)) goto allocation_failed;
    wide = to_wide((const char *)line.items.items);
    goto done;
allocation_failed:
    errno = ENOMEM;
done:
    aids_string_builder_free(&line);
    return wide;
}

static wchar_t *executable_path(const char *program) {
    wchar_t *name = to_wide(program);
    if (!name) return NULL;
    const wchar_t *base = name;
    for (const wchar_t *p = name; *p; ++p) if (*p == L'\\' || *p == L'/' || *p == L':') base = p + 1;
    const wchar_t *extension = wcsrchr(base, L'.');
    // Never pass a batch file or shell shim to CreateProcessW.
    if ((extension && _wcsicmp(extension, EXECUTABLE_EXTENSION)) || (base != name && !extension)) {
        free(name);
        errno = ENOEXEC;
        return NULL;
    }
    if (base != name) return name;
    // Search only PATH. Do not implicitly run an executable from the workspace.
    SetLastError(ERROR_SUCCESS);
    DWORD capacity = GetEnvironmentVariableW(SEARCH_PATH_ENV, NULL, 0);
    if (!capacity) {
        DWORD error = GetLastError();
        errno = error == ERROR_SUCCESS ? ENOENT : windows_error(error);
        free(name);
        return NULL;
    }
    wchar_t *path = calloc(capacity, sizeof *path), *resolved = NULL;
    if (path) {
        DWORD length = GetEnvironmentVariableW(SEARCH_PATH_ENV, path, capacity);
        if (!length || length >= capacity) errno = length ? EAGAIN : windows_error(GetLastError());
        else {
            DWORD needed = SearchPathW(path, name, EXECUTABLE_EXTENSION, 0, NULL, NULL);
            if (!needed) errno = windows_error(GetLastError());
            else {
                resolved = calloc(needed, sizeof *resolved);
                if (resolved) {
                    DWORD found = SearchPathW(path, name, EXECUTABLE_EXTENSION, needed, resolved, NULL);
                    if (!found || found >= needed) {
                        free(resolved);
                        resolved = NULL;
                        errno = found ? EAGAIN : windows_error(GetLastError());
                    }
                }
            }
        }
    }
    free(path);
    free(name);
    return resolved;
}

bool platform_executable_available(const char *program) {
    wchar_t *path = executable_path(program);
    if (!path) return false;
    DWORD attributes = GetFileAttributesW(path);
    free(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static void close_handle(HANDLE *handle) {
    if (*handle && *handle != INVALID_HANDLE_VALUE) CloseHandle(*handle);
    *handle = NULL;
}

static HANDLE std_handle(DWORD selector, bool discard, SECURITY_ATTRIBUTES *inherit) {
    HANDLE original = discard ? NULL : GetStdHandle(selector);
    // A GUI process can start without a console. Give the CLI a valid handle.
    if (!original || original == INVALID_HANDLE_VALUE)
        return CreateFileW(NULL_DEVICE, selector == STD_INPUT_HANDLE ? GENERIC_READ : GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, inherit, OPEN_EXISTING, 0, NULL);
    HANDLE duplicate;
    if (!DuplicateHandle(GetCurrentProcess(), original, GetCurrentProcess(), &duplicate,
                         0, TRUE, DUPLICATE_SAME_ACCESS)) return INVALID_HANDLE_VALUE;
    return duplicate;
}

static bool input_pipe(Platform_Process *process, HANDLE *child, SECURITY_ATTRIBUTES *inherit) {
    // A private named pipe permits overlapped writes. Anonymous pipe writes can block the UI.
    DWORD cookie[4];
    if (BCryptGenRandom(NULL, (unsigned char *)cookie, sizeof cookie, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        SetLastError(ERROR_GEN_FAILURE);
        return false;
    }
    wchar_t name[80];
    if (swprintf(name, sizeof name / sizeof *name, INPUT_PIPE_NAME, GetCurrentProcessId(),
                 cookie[0], cookie[1], cookie[2], cookie[3]) < 0) {
        SetLastError(ERROR_INVALID_NAME);
        return false;
    }
    process->input = CreateNamedPipeW(name, PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                      PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                      1, WRITE_CAP, 0, 0, NULL);
    if (process->input == INVALID_HANDLE_VALUE) return false;
    process->write.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!process->write.hEvent) return false;
    *child = CreateFileW(name, GENERIC_READ, 0, inherit, OPEN_EXISTING, 0, NULL);
    if (*child == INVALID_HANDLE_VALUE) return false;
    if (ConnectNamedPipe(process->input, &process->write)) return true;
    DWORD error = GetLastError();
    if (error == ERROR_PIPE_CONNECTED) return true;
    DWORD ignored;
    return error == ERROR_IO_PENDING && GetOverlappedResult(process->input, &process->write, &ignored, TRUE);
}

static bool spawn_process(Platform_Process *process, Platform_Launch launch,
                          const wchar_t *executable, wchar_t *line, wchar_t *directory, wchar_t *environment) {
    PROCESS_INFORMATION child = {0};
    STARTUPINFOEXW startup = {.StartupInfo = {.cb = sizeof startup, .dwFlags = STARTF_USESTDHANDLES}};
    SECURITY_ATTRIBUTES inherit = {.nLength = sizeof inherit, .bInheritHandle = TRUE};
    HANDLE input = NULL, output = NULL, error = NULL;
    bool list_ready = false, started = false;
    size_t attribute_bytes = 0;
    DWORD failure;

    process->job = CreateJobObjectW(NULL, NULL);
    if (!process->job) goto done;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {
        .BasicLimitInformation = {.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE},
    };
    if (!SetInformationJobObject(process->job, JobObjectExtendedLimitInformation, &limit, sizeof limit)) goto done;
    if (!CreatePipe(&process->output, &output, &inherit, 0) ||
        !SetHandleInformation(process->output, HANDLE_FLAG_INHERIT, 0)) goto done;
    if (launch.input == PLATFORM_STDIN_PIPE) {
        if (!input_pipe(process, &input, &inherit)) goto done;
    } else {
        input = std_handle(STD_INPUT_HANDLE, launch.input == PLATFORM_STDIN_NULL, &inherit);
        if (input == INVALID_HANDLE_VALUE) goto done;
    }
    if (launch.error != PLATFORM_STDERR_MERGE) {
        error = std_handle(STD_ERROR_HANDLE, launch.error == PLATFORM_STDERR_NULL, &inherit);
        if (error == INVALID_HANDLE_VALUE) goto done;
    }
    startup.StartupInfo.hStdInput = input;
    startup.StartupInfo.hStdOutput = output;
    startup.StartupInfo.hStdError = error ? error : output;
    HANDLE handles[] = {input, output, error};
    InitializeProcThreadAttributeList(NULL, 1, 0, &attribute_bytes);
    if (!attribute_bytes) goto done;
    startup.lpAttributeList = malloc(attribute_bytes);
    if (!startup.lpAttributeList) { SetLastError(ERROR_OUTOFMEMORY); goto done; }
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attribute_bytes)) goto done;
    list_ready = true;
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   handles, (error ? 3 : 2) * sizeof *handles, NULL, NULL)) goto done;
    // Assign the job before the child can run or create any descendants.
    if (!CreateProcessW(executable, line, NULL, NULL, TRUE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                        environment, directory, &startup.StartupInfo, &child)) goto done;
    if (!AssignProcessToJobObject(process->job, child.hProcess) || ResumeThread(child.hThread) == (DWORD)-1) goto done;
    process->process = child.hProcess;
    process->id = child.dwProcessId;
    child.hProcess = NULL;
    started = true;
done:
    failure = GetLastError();
    if (child.hProcess) {
        TerminateProcess(child.hProcess, PROCESS_STOP_CODE);
        WaitForSingleObject(child.hProcess, INFINITE);
    }
    close_handle(&child.hProcess);
    close_handle(&child.hThread);
    if (list_ready) DeleteProcThreadAttributeList(startup.lpAttributeList);
    free(startup.lpAttributeList);
    close_handle(&input);
    close_handle(&output);
    close_handle(&error);
    if (!started) errno = windows_error(failure);
    return started;
}

static void close_input(Platform_Process *process) {
    if (process->write_pending) {
        DWORD ignored;
        CancelIoEx(process->input, &process->write);
        GetOverlappedResult(process->input, &process->write, &ignored, TRUE);
        process->write_pending = false;
    }
    close_handle(&process->input);
    close_handle(&process->write.hEvent);
}

Platform_Process *platform_process_start(Platform_Launch launch) {
    wchar_t *line = command_line(launch.argv), *executable = NULL, *directory = NULL, *environment = NULL;
    Platform_Process *result = NULL;
    if (!line) return NULL;
    executable = executable_path(launch.argv[0]);
    if (!executable) goto done;
    if (launch.directory && !(directory = to_wide(launch.directory))) goto done;
    if (launch.environment && !(environment = environment_block(launch.environment))) goto done;
    result = calloc(1, sizeof *result);
    if (result && !spawn_process(result, launch, executable, line, directory, environment)) {
        int error = errno;
        platform_process_close_streams(result);
        close_handle(&result->job);
        free(result);
        result = NULL;
        errno = error;
    }
done:
    free(line);
    free(executable);
    free(directory);
    free(environment);
    return result;
}

ptrdiff_t platform_process_read(Platform_Process *process, void *bytes, size_t count) {
    if (!count) return 0;
    // There is one reader. A read bounded by bytes already queued cannot block.
    DWORD available;
    if (PeekNamedPipe(process->output, NULL, 0, NULL, &available, NULL)) {
        if (!available) { errno = EAGAIN; return -1; }
        DWORD got;
        if (ReadFile(process->output, bytes, count < available ? (DWORD)count : available, &got, NULL)) return got;
    }
    errno = windows_error(GetLastError());
    return errno == EPIPE ? 0 : -1;
}

ptrdiff_t platform_process_write(Platform_Process *process, const void *bytes, size_t count) {
    if (!process->input) { errno = EBADF; return -1; }
    DWORD written;
    if (process->write_pending) {
        if (GetOverlappedResult(process->input, &process->write, &written, FALSE)) {
            process->write_pending = false;
            return written;
        }
        errno = windows_error(GetLastError());
        if (errno != EAGAIN) process->write_pending = false;
        return -1;
    }
    if (!count) return 0;
    if (count > sizeof process->pending) count = sizeof process->pending;
    memcpy(process->pending, bytes, count);
    HANDLE event = process->write.hEvent;
    ResetEvent(event);
    process->write = (OVERLAPPED){.hEvent = event};
    if (WriteFile(process->input, process->pending, (DWORD)count, &written, &process->write)) return written;
    DWORD error = GetLastError();
    process->write_pending = error == ERROR_IO_PENDING;
    errno = windows_error(error);
    return -1;
}

void platform_process_close_output(Platform_Process *process) { close_handle(&process->output); }

void platform_process_close_streams(Platform_Process *process) {
    close_input(process);
    platform_process_close_output(process);
}

bool platform_process_stop(Platform_Process *process, bool force) {
    if (!process) return true;
    if (!force) {
        close_input(process); // No shared console: request a graceful stop by sending EOF.
        return true;
    }
    if (TerminateJobObject(process->job, PROCESS_STOP_CODE)) return true;
    errno = windows_error(GetLastError());
    return false;
}

int platform_process_exit(Platform_Process *process, int *code) {
    DWORD wait = WaitForSingleObject(process->process, 0);
    if (wait == WAIT_TIMEOUT) return 0;
    DWORD result;
    if (wait != WAIT_OBJECT_0 || !GetExitCodeProcess(process->process, &result)) {
        errno = windows_error(GetLastError());
        return -1;
    }
    if (code) *code = result > INT_MAX ? -1 : (int)result;
    return 1;
}

bool platform_process_reap(Platform_Process **process, bool wait) {
    Platform_Process *child = *process;
    if (!child) return true;
    DWORD status = WaitForSingleObject(child->process, wait ? INFINITE : 0);
    if (status != WAIT_OBJECT_0) {
        errno = status == WAIT_TIMEOUT ? EAGAIN : windows_error(GetLastError());
        return false;
    }
    platform_process_close_streams(child);
    close_handle(&child->job);
    close_handle(&child->process);
    free(child);
    *process = NULL;
    return true;
}

uint64_t platform_process_id(const Platform_Process *process) { return process ? process->id : 0; }
int64_t platform_monotonic_ms(void) { return (int64_t)GetTickCount64(); }
void platform_sleep_ms(unsigned milliseconds) { Sleep(milliseconds); }
