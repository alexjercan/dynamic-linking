#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>

#define AIDS_IMPLEMENTATION
#include "../../vendor/aids.h"
#include "../../modules/agent/platform.h"
#include "../../modules/agent/state_writer.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define NAME_CAP 1024
#define TEST_MS 8000
#define TEXT_ENV L"CLANKER_TEST_TEXT"
#define TEXT_VALUE L"p\u00ed\u00f1ata"
#define DIR_NAME L"clanker test \u65e5\u672c"
#define MERGED_TEXT "merged stderr"
#define STILL_ACTIVE_EXIT_CODE 259
#define BLOCK_SIZE (560u * 1024u)
#define LOOPBACK_TEXT "clanker test frame"
#define FILE_CONTENT "clanker file fixture"
#define STATE_APP "clanker-windows-file-test"
#define STATE_KEY "workspace"
#define STATE_FOLDER "cwd"
#define STATE_NAME "agents.json"
#define STATE_TEMP "agents.tmp"
#define LOCK_NAME "agents.lock"

static char *utf8(const wchar_t *text) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, NULL, 0, NULL, NULL);
    assert(n > 0);
    char *result = malloc((size_t)n);
    assert(result && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, result, n, NULL, NULL));
    return result;
}

static void write_all(HANDLE pipe, const void *data, DWORD size) {
    const unsigned char *p = data;
    for (DWORD at = 0; at < size;) {
        DWORD written;
        assert(WriteFile(pipe, p + at, size - at, &written, NULL) && written > 0);
        at += written;
    }
}

static int child_echo(int argc, wchar_t **argv) {
    assert(argc == 7);
    assert(!wcscmp(argv[2], L""));
    assert(!wcscmp(argv[3], L"a space"));
    assert(!wcscmp(argv[4], L"escaped\\\"quote"));
    assert(!wcscmp(argv[5], L"trailing\\\\"));
    wchar_t current[NAME_CAP], value[100];
    DWORD size = GetCurrentDirectoryW(NAME_CAP, current);
    assert(size > 0 && size < NAME_CAP && !wcscmp(current, argv[6]));
    assert(GetEnvironmentVariableW(TEXT_ENV, value, 100) && !wcscmp(value, TEXT_VALUE));
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE), output = GetStdHandle(STD_OUTPUT_HANDLE);
    unsigned char bytes[8192];
    for (;;) {
        DWORD got;
        if (!ReadFile(input, bytes, sizeof bytes, &got, NULL)) {
            assert(GetLastError() == ERROR_BROKEN_PIPE);
            break;
        }
        if (!got) break;
        write_all(output, bytes, got);
    }
    return STILL_ACTIVE_EXIT_CODE; // The numeric value is not proof the process is still running.
}

static int child_tree(void) {
    wchar_t path[NAME_CAP], line[NAME_CAP + 16];
    DWORD length = GetModuleFileNameW(NULL, path, NAME_CAP);
    assert(length > 0 && length < NAME_CAP);
    assert(swprintf(line, NAME_CAP + 16, L"\"%ls\" --hold", path) > 0);
    PROCESS_INFORMATION process;
    STARTUPINFOW startup = {.cb = sizeof startup};
    assert(CreateProcessW(NULL, line, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup, &process));
    write_all(GetStdHandle(STD_OUTPUT_HANDLE), &process.dwProcessId, sizeof process.dwProcessId);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Sleep(INFINITE);
    return 0;
}

static void retry(int64_t deadline) {
    assert(platform_monotonic_ms() < deadline);
    platform_sleep_ms(1);
}

static int await_exit(Platform_Process *process) {
    int code, status;
    int64_t deadline = platform_monotonic_ms() + TEST_MS;
    while ((status = platform_process_exit(process, &code)) == 0) retry(deadline);
    assert(status == 1);
    return code;
}

static Platform_Process *start(Platform_Launch launch) {
    Platform_Process *process = platform_process_start(launch);
    if (!process) perror("platform_process_start");
    assert(process);
    return process;
}

static void test_echo(char *self) {
    wchar_t directory[NAME_CAP];
    DWORD n = GetCurrentDirectoryW(NAME_CAP, directory);
    assert(n > 0 && n < NAME_CAP - sizeof DIR_NAME);
    assert(wcscat(directory, L"\\" DIR_NAME) && CreateDirectoryW(directory, NULL));
    char *cwd = utf8(directory);
    char **environment = platform_environment();
    assert(environment);
    assert(platform_environment_has("Clanker_Test_Text=x", "CLANKER_TEST_TEXT="));
    assert(!platform_environment_has("CLANKER_TEST_TEXT_EXTRA=x", "CLANKER_TEST_TEXT="));
    char *argv[] = {self, "--echo", "", "a space", "escaped\\\"quote", "trailing\\\\", cwd, NULL};
    Platform_Process *process = start((Platform_Launch){.argv = argv, .environment = environment,
        .directory = cwd, .input = PLATFORM_STDIN_PIPE, .error = PLATFORM_STDERR_INHERIT});
    platform_environment_free(environment);
    free(cwd);
    assert(platform_process_id(process) != 0 && platform_process_exit(process, NULL) == 0);
    assert(!platform_process_reap(&process, false) && errno == EAGAIN);
    unsigned char *sent = malloc(BLOCK_SIZE), *received = malloc(BLOCK_SIZE + 1);
    assert(sent && received);
    for (size_t i = 0; i < BLOCK_SIZE; ++i) sent[i] = (unsigned char)(i ^ (i >> 8));
    assert(platform_process_read(process, received, 1) == -1 && errno == EAGAIN);
    size_t written = 0, got = 0;
    bool closed = false;
    int64_t deadline = platform_monotonic_ms() + TEST_MS;
    for (;;) {
        if (written < BLOCK_SIZE) {
            ptrdiff_t bytes = platform_process_write(process, sent + written, BLOCK_SIZE - written);
            assert(bytes >= 0 || errno == EAGAIN);
            if (bytes > 0) written += (size_t)bytes;
        } else if (!closed) {
            platform_process_stop(process, false);
            closed = true;
        }
        ptrdiff_t bytes = platform_process_read(process, received + got, BLOCK_SIZE + 1 - got);
        assert(bytes >= 0 || errno == EAGAIN);
        if (!bytes) break;
        if (bytes > 0) got += (size_t)bytes;
        assert(got <= BLOCK_SIZE);
        retry(deadline);
    }
    assert(got == BLOCK_SIZE && memcmp(sent, received, got) == 0);
    assert(await_exit(process) == STILL_ACTIVE_EXIT_CODE);
    assert(platform_process_reap(&process, true) && !process);
    free(sent);
    free(received);
    assert(RemoveDirectoryW(directory));
}

static void test_tree(char *self) {
    char *argv[] = {self, "--tree", NULL};
    Platform_Process *process = start((Platform_Launch){.argv = argv, .input = PLATFORM_STDIN_PIPE});
    DWORD descendant = 0;
    int64_t deadline = platform_monotonic_ms() + TEST_MS;
    size_t at = 0;
    while (at < sizeof descendant) {
        ptrdiff_t got = platform_process_read(process, (unsigned char *)&descendant + at, sizeof descendant - at);
        assert(got > 0 || (got == -1 && errno == EAGAIN));
        if (got > 0) at += (size_t)got;
        retry(deadline);
    }
    HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, descendant);
    assert(child && WaitForSingleObject(child, 0) == WAIT_TIMEOUT);
    unsigned char bytes[BLOCK_SIZE] = {0};
    at = 0;
    while (at < sizeof bytes) {
        ptrdiff_t n = platform_process_write(process, bytes + at, sizeof bytes - at);
        if (n < 0) { assert(errno == EAGAIN); break; }
        assert(n > 0);
        at += (size_t)n;
    }
    assert(at < sizeof bytes); // The child does not read. A write must return without blocking.
    platform_process_close_streams(process); // Cancel the pending write without waiting for the child.
    platform_process_stop(process, true);
    assert(await_exit(process) < 0);
    assert(WaitForSingleObject(child, TEST_MS) == WAIT_OBJECT_0);
    assert(platform_process_reap(&process, true) && !process);
    CloseHandle(child);
}

static void test_exit(const wchar_t *path) {
    wchar_t current[NAME_CAP];
    DWORD size = GetCurrentDirectoryW(NAME_CAP, current);
    assert(size > 0 && size < NAME_CAP && SetEnvironmentVariableW(L"PATH", current));
    const wchar_t *name = wcsrchr(path, L'\\');
    assert(name && name[1]);
    char *program = utf8(name + 1);
    char *extension = strrchr(program, '.');
    assert(extension && !strcmp(extension, ".exe"));
    *extension = '\0'; // A bare command must resolve via PATH and add the .exe extension.
    char *missing[] = {"clanker-test-nonexistent-executable.exe", NULL};
    assert(platform_executable_available(program) && !platform_executable_available(missing[0]));
    assert(!platform_process_start((Platform_Launch){.argv = missing}) && errno == ENOENT);
    char *batch[] = {"clanker-test.cmd", NULL};
    assert(!platform_executable_available(batch[0]));
    assert(!platform_process_start((Platform_Launch){.argv = batch}) && errno == ENOEXEC);
    char *merge[] = {program, "--stderr", NULL};
    Platform_Process *process = start((Platform_Launch){.argv = merge,
        .input = PLATFORM_STDIN_PIPE, .error = PLATFORM_STDERR_MERGE});
    assert(await_exit(process) == 42);
    const char message[] = MERGED_TEXT;
    char actual[sizeof message] = {0};
    assert(platform_process_read(process, actual, sizeof actual) == sizeof message - 1);
    assert(!strcmp(message, actual));
    assert(platform_process_read(process, actual, sizeof actual) == 0);
    assert(platform_process_write(process, actual, sizeof actual) == -1 && errno == EPIPE);
    assert(platform_process_reap(&process, true));
    free(program);
}

static void test_socket(void) {
    unsigned port = 0;
    Platform_Socket *listener = platform_listen_loopback(4, &port);
    assert(listener && port > 0 && port <= UINT16_MAX);
    assert(!platform_socket_accept(listener) && errno == EAGAIN);

    WSADATA data;
    assert(WSAStartup(MAKEWORD(2, 2), &data) == 0);
    SOCKET peer = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    assert(peer != INVALID_SOCKET);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons((u_short)port)};
    address.sin_addr.s_addr = inet_addr(PLATFORM_LOOPBACK_HOST);
    assert(connect(peer, (struct sockaddr *)&address, sizeof address) == 0);
    Platform_Socket *client = NULL;
    int64_t deadline = platform_monotonic_ms() + TEST_MS;
    while (!(client = platform_socket_accept(listener))) { assert(errno == EAGAIN); retry(deadline); }
    platform_socket_close(listener);

    char bytes[sizeof LOOPBACK_TEXT];
    assert(platform_socket_receive(client, bytes, sizeof bytes, false) == -1 && errno == EAGAIN);
    assert(send(peer, LOOPBACK_TEXT, sizeof LOOPBACK_TEXT, 0) == sizeof LOOPBACK_TEXT);
    ptrdiff_t peek;
    while ((peek = platform_socket_receive(client, bytes, 1, true)) == -1) { assert(errno == EAGAIN); retry(deadline); }
    assert(peek == 1 && bytes[0] == LOOPBACK_TEXT[0]);
    for (size_t at = 0; at < sizeof bytes;) {
        ptrdiff_t n = platform_socket_receive(client, bytes + at, sizeof bytes - at, false);
        assert(n > 0 || (n == -1 && errno == EAGAIN));
        if (n > 0) at += (size_t)n;
        retry(deadline);
    }
    assert(!memcmp(bytes, LOOPBACK_TEXT, sizeof bytes));
    assert(platform_socket_send(client, bytes, sizeof bytes) == sizeof bytes);
    assert(recv(peer, bytes, sizeof bytes, MSG_WAITALL) == sizeof bytes && !memcmp(bytes, LOOPBACK_TEXT, sizeof bytes));
    assert(shutdown(peer, SD_SEND) == 0);
    ptrdiff_t eof;
    while ((eof = platform_socket_receive(client, bytes, sizeof bytes, false)) == -1) { assert(errno == EAGAIN); retry(deadline); }
    assert(eof == 0);
    platform_socket_close(client);
    closesocket(peer);
    WSACleanup();
}


static void test_files(void) {
    assert(!strcmp(platform_path_name("C:\\work/project\\file.c"), "file.c"));
    assert(platform_path_is_separator('/') && platform_path_is_separator('\\'));
    const struct { const char *path, *parent; } paths[] = {
        {"C:\\", ""},
        {"d:/", ""},
        {"C:relative", ""},
        {"C:\\project\\", "C:\\"},
        {"d:/work\\project", "d:/work"},
        {"\\\\server\\share", ""},
        {"\\\\server\\share\\", ""},
        {"\\\\server\\share\\project", "\\\\server\\share"},
        {"\\\\server\\share\\project\\src", "\\\\server\\share\\project"},
    };
    for (size_t i = 0; i < sizeof paths / sizeof *paths; ++i) {
        size_t length = platform_path_parent_length(paths[i].path, strlen(paths[i].path));
        assert(length == strlen(paths[i].parent) && !memcmp(paths[i].path, paths[i].parent, length));
    }

    wchar_t current[NAME_CAP], path[NAME_CAP + 32];
    DWORD size = GetCurrentDirectoryW(NAME_CAP, current);
    assert(size > 0 && size < NAME_CAP);
    assert(swprintf(path, NAME_CAP + 32, L"%ls\\fixture-\u00f1.txt", current) > 0);
    HANDLE fd = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(fd != INVALID_HANDLE_VALUE);
    write_all(fd, FILE_CONTENT, sizeof FILE_CONTENT);
    CloseHandle(fd);
    char *text_path = utf8(path);
    char resolved[4 * NAME_CAP];
    assert(platform_path_is_absolute(text_path));
    assert(platform_path_resolve(text_path, resolved, sizeof resolved));
    assert(!platform_path_is_missing(resolved));
    char *project = utf8(current), project_path[4 * NAME_CAP], temporary[4 * NAME_CAP];
    assert(platform_path_resolve(project, project_path, sizeof project_path));
    assert(platform_path_is_inside(resolved, project_path) && !platform_path_is_inside(project_path, resolved));
    free(project);
    wchar_t temp[MAX_PATH + 1];
    assert(GetTempPathW(MAX_PATH + 1, temp) > 0);
    char *temp_text = utf8(temp);
    assert(platform_path_resolve(temp_text, temporary, sizeof temporary - 16));
    free(temp_text);
    strcat(temporary, "\\report.md");
    assert(platform_path_is_temporary(temporary) && platform_path_is_missing(temporary));
    Platform_File_Info info;
    Platform_File *file = platform_file_open(resolved, &info);
    if (!file) perror("platform_file_open");
    assert(file && info.size == sizeof FILE_CONTENT);
    char bytes[sizeof FILE_CONTENT];
    assert(platform_file_read(file, bytes, sizeof bytes) == sizeof bytes && !memcmp(bytes, FILE_CONTENT, sizeof bytes));
    assert(platform_file_seek(file, 1));
    assert(platform_file_read(file, bytes, sizeof bytes) == sizeof bytes - 1 && !memcmp(bytes, FILE_CONTENT + 1, sizeof bytes - 1));
    platform_file_close(file);
    // The removed file has a non-ASCII path. A missing file is success.
    assert(platform_file_remove(text_path) && platform_file_remove(text_path));
    assert(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && platform_path_is_missing(resolved));
    free(text_path);

    Platform_State *state = platform_state_open(STATE_APP, STATE_KEY, LOCK_NAME);
    if (!state) perror("platform_state_open");
    assert(state);
    assert(!platform_state_open(STATE_APP, STATE_KEY, LOCK_NAME) && errno == EBUSY);
    char folder[4 * NAME_CAP];
    for (int i = 0; i < 2; ++i) // An existing directory is success.
        assert(platform_state_directory(state, STATE_FOLDER, folder, sizeof folder) &&
               platform_path_is_absolute(folder) && platform_path_is_directory(folder));
    char *data;
    size_t length;
    assert(platform_state_read(state, STATE_NAME, &data, &length, 1024) && !data && !length);
    assert(platform_state_replace(state, STATE_NAME, STATE_TEMP, "{}", 2));
    assert(platform_state_replace(state, STATE_NAME, STATE_TEMP, "{\"x\":1}", 7));
    platform_state_close(state);
    state = platform_state_open(STATE_APP, STATE_KEY, LOCK_NAME);
    assert(state && platform_state_read(state, STATE_NAME, &data, &length, 1024));
    assert(length == 7 && !memcmp(data, "{\"x\":1}", 7));
    free(data);
    assert(platform_state_remove(state, STATE_NAME) && platform_state_remove(state, STATE_NAME));
    assert(platform_state_read(state, STATE_NAME, &data, &length, 1024) && !data);
    assert(state_writer_replace(state, STATE_NAME, STATE_TEMP, "{\"y\":1}", 7));
    assert(state_writer_replace(state, STATE_NAME, STATE_TEMP, "{\"y\":2}", 7));
    assert(state_writer_read(state, STATE_NAME, &data, &length, 1024));
    assert(length == 7 && !memcmp(data, "{\"y\":2}", 7));
    free(data);
    state_writer_flush(state);
    assert(platform_state_read(state, STATE_NAME, &data, &length, 1024));
    assert(length == 7 && !memcmp(data, "{\"y\":2}", 7));
    free(data);
    assert(state_writer_remove(state, STATE_NAME));
    state_writer_stop();
    assert(platform_state_read(state, STATE_NAME, &data, &length, 1024) && !data);
    char failed[64];
    assert(!state_writer_take_error(failed, sizeof failed));
    platform_state_close(state);
}

int wmain(int argc, wchar_t **argv) {
    if (argc > 1) {
        if (!wcscmp(argv[1], L"--echo")) return child_echo(argc, argv);
        if (!wcscmp(argv[1], L"--tree")) return child_tree();
        if (!wcscmp(argv[1], L"--hold")) { Sleep(INFINITE); return 0; }
        if (!wcscmp(argv[1], L"--stderr")) {
            write_all(GetStdHandle(STD_ERROR_HANDLE), MERGED_TEXT, sizeof MERGED_TEXT - 1);
            return 42;
        }
        return 2;
    }
    wchar_t path[NAME_CAP];
    DWORD size = GetModuleFileNameW(NULL, path, NAME_CAP);
    assert(size > 0 && size < NAME_CAP && SetEnvironmentVariableW(TEXT_ENV, TEXT_VALUE));
    char *self = utf8(path);
    test_echo(self);
    test_tree(self);
    test_exit(path);
    free(self);
    puts("PASS: Win32 process arguments, Unicode environment and workspace, nonblocking I/O, EOF, and job cleanup");
    test_socket();
    puts("PASS: Winsock loopback listener, nonblocking accept, peek, transfer, and EOF");
    test_files();
    puts("PASS: Windows Unicode files, private workspace locking, replacement, and reopen");
    return 0;
}
