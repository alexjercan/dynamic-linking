// Chromium or Firefox starts this native messaging host for the Clanker Review extension.
// It connects to the running app (Clanker or the Office), sends the bridge token, and then
// relays length-prefixed frames between the extension and the app unchanged.
#define _GNU_SOURCE
#define AIDS_IMPLEMENTATION
#include "../../vendor/aids.h"
#include "agent_browser.h"
#include "platform.h"

#include <arpa/inet.h>
#include <errno.h>
#include <json-c/json.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define KEY_ERROR "error"
#define TYPE_ERROR "error"
#define ERROR_NOT_RUNNING "Clanker and the Office are not running. Start one of them and try again."
#define ERROR_ORIGIN "This host accepts only the Clanker Review extension."

enum { STATE_LIMIT = 4096, RELAY_CHUNK = 64 * 1024 };

static bool write_all(int fd, const void *data, size_t size) {
    for (size_t at = 0; at < size;) {
        ssize_t count = write(fd, (const char *)data + at, size - at);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        at += (size_t)count;
    }
    return true;
}

static bool write_frame(int fd, struct json_object *message) {
    const char *text = json_object_to_json_string_ext(message, JSON_C_TO_STRING_PLAIN);
    size_t length = strlen(text);
    unsigned char header[AGENT_BROWSER_FRAME_HEADER] = {
        (unsigned char)length, (unsigned char)(length >> 8), (unsigned char)(length >> 16), (unsigned char)(length >> 24),
    };
    bool ok = write_all(fd, header, sizeof header) && write_all(fd, text, length);
    json_object_put(message);
    return ok;
}

static int fail(const char *error) {
    struct json_object *message = json_object_new_object();
    json_object_object_add(message, AGENT_BROWSER_KEY_TYPE, json_object_new_string(TYPE_ERROR));
    json_object_object_add(message, KEY_ERROR, json_object_new_string(error));
    write_frame(STDOUT_FILENO, message);
    return EXIT_FAILURE;
}

// Read the address that the running app published. A missing file means that no app started yet.
static bool read_bridge(unsigned *port, char token[AGENT_BROWSER_TOKEN_LENGTH + 1]) {
    Platform_State *state = platform_state_open(AGENT_BROWSER_STATE_APP, NULL, NULL);
    char *text = NULL;
    size_t size = 0;
    bool ok = state && platform_state_read(state, AGENT_BROWSER_STATE, &text, &size, STATE_LIMIT) && text;
    platform_state_close(state);
    if (!ok) return false;
    struct json_tokener *parser = json_tokener_new();
    if (!parser) { free(text); return false; }
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    struct json_object *document = json_tokener_parse_ex(parser, text, (int)size), *value;
    bool valid = json_tokener_get_error(parser) == json_tokener_success &&
                 json_tokener_get_parse_end(parser) == size && json_object_is_type(document, json_type_object);
    json_tokener_free(parser);
    free(text);
    ok = false;
    if (valid && json_object_object_get_ex(document, AGENT_BROWSER_KEY_PORT, &value)) {
        int64_t number = json_object_get_int64(value);
        if (number > 0 && number <= UINT16_MAX) *port = (unsigned)number;
        if (json_object_object_get_ex(document, AGENT_BROWSER_KEY_TOKEN, &value) &&
            json_object_get_string_len(value) == AGENT_BROWSER_TOKEN_LENGTH && *port) {
            memcpy(token, json_object_get_string(value), AGENT_BROWSER_TOKEN_LENGTH + 1);
            ok = true;
        }
    }
    json_object_put(document);
    return ok;
}

static int connect_bridge(unsigned port) {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                                  .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (fd >= 0 && connect(fd, (struct sockaddr *)&address, sizeof address) == 0) return fd;
    if (fd >= 0) close(fd);
    return -1;
}

// Copy available bytes. False means the source closed or failed.
static bool relay(int from, int to) {
    char chunk[RELAY_CHUNK];
    ssize_t count;
    do count = read(from, chunk, sizeof chunk);
    while (count < 0 && errno == EINTR);
    return count > 0 && write_all(to, chunk, (size_t)count);
}

int main(int argc, char **argv) {
    // Chromium passes the caller's origin first. Firefox passes the host manifest path, then the extension ID.
    // The host manifest already limits callers to this extension.
    bool chromium = argc >= 2 && !strcmp(argv[1], AGENT_BROWSER_EXTENSION_ORIGIN);
    bool firefox = argc >= 3 && !strcmp(argv[2], AGENT_BROWSER_FIREFOX_ID);
    if (!chromium && !firefox) return fail(ERROR_ORIGIN);
    unsigned port = 0;
    char token[AGENT_BROWSER_TOKEN_LENGTH + 1];
    if (!read_bridge(&port, token)) return fail(ERROR_NOT_RUNNING);
    int bridge = connect_bridge(port);
    if (bridge < 0) return fail(ERROR_NOT_RUNNING);
    struct json_object *hello = json_object_new_object();
    json_object_object_add(hello, AGENT_BROWSER_KEY_TYPE, json_object_new_string(AGENT_BROWSER_HELLO));
    json_object_object_add(hello, AGENT_BROWSER_KEY_TOKEN, json_object_new_string(token));
    if (!write_frame(bridge, hello)) return fail(ERROR_NOT_RUNNING);
    struct pollfd watch[] = {{.fd = STDIN_FILENO, .events = POLLIN}, {.fd = bridge, .events = POLLIN}};
    for (;;) {
        if (poll(watch, 2, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (watch[0].revents && !relay(STDIN_FILENO, bridge)) break;
        if (watch[1].revents && !relay(bridge, STDOUT_FILENO)) break;
    }
    close(bridge);
    return EXIT_SUCCESS;
}
