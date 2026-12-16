#define _GNU_SOURCE
#include "agent_mcp_http.h"
#include "agent_mcp.h"

#include <errno.h>
#include <json-c/json.h>
#include <llhttp.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define LOOPBACK_HOST "127.0.0.1"
#define MCP_PATH "/mcp"
#define JSON_TYPE "application/json"
#define UTF8_PARAMETER "charset=utf-8"
#define QUOTED_UTF8_PARAMETER "charset=\"utf-8\""
// Keep the HTTP field name here; agent_mcp.h also imports the agent manager.
#define HOST_FORMAT LOOPBACK_HOST ":%u"
#define URL_FORMAT "http://%s" MCP_PATH
#define HTTP_RESPONSE "HTTP/1.1 %d \r\nConnection: close\r\nCache-Control: no-store\r\n"
#define LENGTH_HEADER "Content-Length: %zu\r\n"
#define TYPE_HEADER "Content-Type: " JSON_TYPE "\r\n"
#define ALLOW_HEADER "Allow: POST\r\n"
#define AUTH_CHALLENGE_HEADER "WWW-Authenticate: " AGENT_MCP_BEARER_SCHEME "\r\n"
#define END_HEADERS "\r\n"

#define SLICE_INIT(s) {(unsigned char *)(s), sizeof(s) - 1}
#define SLICE_LITERAL(s) ((Aids_String_Slice)SLICE_INIT(s))

enum {
    CLIENT_LIMIT = 8,
    HEADER_LIMIT = 8 * 1024,
    BODY_LIMIT = 128 * 1024,
    RESPONSE_LIMIT = 256 * 1024,
    RESPONSE_HEADER_LIMIT = 256,
    IO_LIMIT = 16 * 1024,
    REQUEST_MS = 5000,
    RESPONSE_MS = 5000,
};

typedef struct {
    int fd;
    int64_t started_ms;
    size_t used, header_len, body_len, auth_offset;
    size_t response_len, sent;
    bool get;
    // Reuse request storage once dispatch has finished.
    char buffer[RESPONSE_LIMIT + RESPONSE_HEADER_LIMIT];
} Client;

_Static_assert(HEADER_LIMIT + BODY_LIMIT + IO_LIMIT <= RESPONSE_LIMIT + RESPONSE_HEADER_LIMIT,
               "request must fit in the client buffer");

struct Agent_Mcp_Http {
    int listener;
    char host[sizeof(LOOPBACK_HOST ":65535")];
    char url[sizeof("http://" LOOPBACK_HOST ":65535" MCP_PATH)];
    Client clients[CLIENT_LIMIT];
};

Agent_Mcp_Http *agent_mcp_http_open(void)
{
    Agent_Mcp_Http *http = calloc(1, sizeof(*http));
    if (!http) return NULL;
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) http->clients[i].fd = -1;

    http->listener = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    struct sockaddr_in address = {.sin_family = AF_INET,
                                  .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t address_len = sizeof(address);
    if (http->listener < 0 ||
        bind(http->listener, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(http->listener, CLIENT_LIMIT) < 0 ||
        getsockname(http->listener, (struct sockaddr *)&address, &address_len) < 0) {
        int error = errno;
        agent_mcp_http_close(http);
        errno = error;
        return NULL;
    }
    snprintf(http->host, sizeof(http->host), HOST_FORMAT, (unsigned)ntohs(address.sin_port));
    snprintf(http->url, sizeof(http->url), URL_FORMAT, http->host);
    return http;
}

const char *agent_mcp_http_url(const Agent_Mcp_Http *http)
{
    return http ? http->url : NULL;
}

static void wipe_request_headers(Client *client)
{
    // Before parsing succeeds, reads are capped at HEADER_LIMIT. Wipe even
    // partial or rejected headers, where no reliable auth offset may exist.
    size_t length = client->header_len ? client->header_len : client->used;
    if (length) explicit_bzero(client->buffer, length);
    client->header_len = client->used = client->auth_offset = 0;
}

static void drop_client(Client *client)
{
    wipe_request_headers(client);
    close(client->fd);
    client->fd = -1;
}

void agent_mcp_http_close(Agent_Mcp_Http *http)
{
    if (!http) return;
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) {
        if (http->clients[i].fd >= 0) drop_client(&http->clients[i]);
    }
    if (http->listener >= 0) close(http->listener);
    free(http);
}

typedef enum {
    HOST, AUTHORIZATION, CONTENT_LENGTH, CONTENT_TYPE, CONNECTION,
    PROTOCOL_VERSION, SESSION_ID, HEADER_COUNT,
} Header;

typedef struct {
    Aids_String_Slice url, field, value;
    Aids_String_Slice headers[HEADER_COUNT];
    unsigned seen;
} Request;

static unsigned char ascii_lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

static bool equal_ascii(Aids_String_Slice a, Aids_String_Slice b)
{
    if (a.len != b.len) return false;
    for (size_t i = 0; i < a.len; ++i) {
        if (ascii_lower(a.str[i]) != ascii_lower(b.str[i])) return false;
    }
    return true;
}

static bool equal_exact(Aids_String_Slice a, Aids_String_Slice b)
{
    return a.len == b.len && (!a.len || memcmp(a.str, b.str, a.len) == 0);
}

static int span(Aids_String_Slice *slice, const char *at, size_t len)
{
    unsigned char *start = (unsigned char *)at;
    if (!len) return 0;
    if (slice->len && slice->str + slice->len != start) return HPE_USER;
    if (!slice->len) slice->str = start;
    slice->len += len;
    return 0;
}

static int on_url(llhttp_t *parser, const char *at, size_t len)
{
    return span(&((Request *)parser->data)->url, at, len);
}

static int on_field(llhttp_t *parser, const char *at, size_t len)
{
    if (memchr(at, ' ', len) || memchr(at, '\t', len)) return HPE_USER;
    return span(&((Request *)parser->data)->field, at, len);
}

static int on_value(llhttp_t *parser, const char *at, size_t len)
{
    return span(&((Request *)parser->data)->value, at, len);
}

static bool ows(unsigned char c)
{
    return c == ' ' || c == '\t';
}

static Aids_String_Slice trim_ows(Aids_String_Slice value)
{
    while (value.len && ows(*value.str)) { ++value.str; --value.len; }
    while (value.len && ows(value.str[value.len - 1])) --value.len;
    return value;
}

static bool is_json_type(Aids_String_Slice value)
{
    if (!value.len) return false;
    unsigned char *separator = memchr(value.str, ';', value.len);
    if (!separator) return equal_ascii(value, SLICE_LITERAL(JSON_TYPE));
    size_t prefix = (size_t)(separator - value.str);
    Aids_String_Slice media = trim_ows((Aids_String_Slice){value.str, prefix});
    Aids_String_Slice parameter = trim_ows((Aids_String_Slice){separator + 1, value.len - prefix - 1});
    return equal_ascii(media, SLICE_LITERAL(JSON_TYPE)) &&
           (equal_ascii(parameter, SLICE_LITERAL(UTF8_PARAMETER)) ||
            equal_ascii(parameter, SLICE_LITERAL(QUOTED_UTF8_PARAMETER)));
}

static int on_value_complete(llhttp_t *parser)
{
    static const Aids_String_Slice names[HEADER_COUNT] = {
        [HOST] = SLICE_INIT("Host"),
        [AUTHORIZATION] = SLICE_INIT(AGENT_MCP_AUTH_HEADER),
        [CONTENT_LENGTH] = SLICE_INIT("Content-Length"),
        [CONTENT_TYPE] = SLICE_INIT("Content-Type"),
        [CONNECTION] = SLICE_INIT("Connection"),
        [PROTOCOL_VERSION] = SLICE_INIT("MCP-Protocol-Version"),
        [SESSION_ID] = SLICE_INIT("Mcp-Session-Id"),
    };
    static const Aids_String_Slice forbidden[] = {
        SLICE_INIT("Origin"), SLICE_INIT("Transfer-Encoding"), SLICE_INIT("Trailer"),
        SLICE_INIT("Expect"), SLICE_INIT("Upgrade"),
    };
    Request *request = parser->data;
    Aids_String_Slice field = request->field, value = request->value;
    request->field = request->value = (Aids_String_Slice){0};
    for (size_t i = 0; i < sizeof(forbidden) / sizeof(*forbidden); ++i) {
        if (equal_ascii(field, forbidden[i])) return HPE_USER;
    }
    for (size_t i = 0; i < HEADER_COUNT; ++i) {
        if (!equal_ascii(field, names[i])) continue;
        if (request->seen & (1u << i)) return HPE_USER;
        request->seen |= 1u << i;
        value = trim_ows(value);
        if (!value.len) return HPE_USER;
        request->headers[i] = value;
        break;
    }
    return 0;
}

static int on_headers_complete(llhttp_t *parser)
{
    (void)parser;
    return HPE_PAUSED;
}

// Return 0 for incomplete headers, 200 for a complete accepted header block,
// or the rejection status. Only the bounded header block is ever reparsed.
static int parse_headers(const Agent_Mcp_Http *http, Client *client)
{
    llhttp_settings_t settings;
    llhttp_settings_init(&settings);
    settings.on_url = on_url;
    settings.on_header_field = on_field;
    settings.on_header_value = on_value;
    settings.on_header_value_complete = on_value_complete;
    settings.on_headers_complete = on_headers_complete;
    Request request = {0};
    llhttp_t parser;
    llhttp_init(&parser, HTTP_REQUEST, &settings);
    parser.data = &request;

    const char *input = client->buffer;
    size_t limit = client->used < HEADER_LIMIT ? client->used : HEADER_LIMIT;
    if (*input == '\r' || *input == '\n') return 400;
    llhttp_errno_t result = llhttp_execute(&parser, input, limit);
    if (result == HPE_OK) return limit == HEADER_LIMIT ? 431 : 0;
    if (result != HPE_PAUSED || llhttp_get_upgrade(&parser)) return 400;
    size_t end = (size_t)(llhttp_get_error_pos(&parser) - input);
    // Do not accept obsolete line folding, even if llhttp accepts it.
    for (size_t i = 1; i < end; ++i) {
        if (input[i - 1] == '\n' && ows((unsigned char)input[i])) return 400;
    }
    if (llhttp_get_http_major(&parser) != 1 || llhttp_get_http_minor(&parser) != 1) return 400;
    Aids_String_Slice host = {(unsigned char *)http->host, strlen(http->host)};
    if (!equal_exact(request.headers[HOST], host)) return 400;
    if (!equal_exact(request.url, SLICE_LITERAL(MCP_PATH))) return 404;
    Aids_String_Slice version = request.headers[PROTOCOL_VERSION];
    if (version.len && !agent_mcp_supports_version((const char *)version.str, version.len)) return 400;
    uint8_t method = llhttp_get_method(&parser);
    if (method != HTTP_POST && method != HTTP_GET) return 405;
    if (method == HTTP_POST && !(request.seen & (1u << CONTENT_LENGTH))) return 411;
    if (parser.content_length > BODY_LIMIT) return 413;
    if (method == HTTP_GET && parser.content_length) return 400;
    if (method == HTTP_POST && !is_json_type(request.headers[CONTENT_TYPE])) return 415;

    Aids_String_Slice auth = request.headers[AUTHORIZATION];
    if (auth.len) {
        for (size_t i = 0; i < auth.len; ++i) {
            if (auth.str[i] < ' ' || auth.str[i] >= 127) return 400;
        }
        client->auth_offset = (size_t)(auth.str - (const unsigned char *)input);
        client->buffer[client->auth_offset + auth.len] = '\0';
    }
    client->header_len = end;
    client->body_len = (size_t)parser.content_length;
    client->get = method == HTTP_GET;
    return 200;
}

static void queue_response(Client *client, int64_t now_ms, int status, struct json_object *json)
{
    wipe_request_headers(client);
    const char *body = NULL;
    size_t length = 0;
    if (status < 200 || status > 599) {
        status = 500;
    } else if (json && status != 204 && status != 205 && status != 304) {
        body = json_object_to_json_string_length(json, JSON_C_TO_STRING_PLAIN, &length);
        if (!body || length > RESPONSE_LIMIT) {
            status = 500;
            length = 0;
        }
    }
    char framing[RESPONSE_HEADER_LIMIT];
    if (status == 204 || status == 304) framing[0] = '\0';
    else snprintf(framing, sizeof(framing), LENGTH_HEADER, length);
    const char *status_header = status == 401 ? AUTH_CHALLENGE_HEADER : status == 405 ? ALLOW_HEADER : "";
    int head = snprintf(client->buffer, RESPONSE_HEADER_LIMIT, HTTP_RESPONSE "%s%s%s" END_HEADERS,
                        status, framing, length ? TYPE_HEADER : "", status_header);
    if (head < 0 || head >= RESPONSE_HEADER_LIMIT) {
        drop_client(client);
    } else {
        if (length) memcpy(client->buffer + head, body, length);
        client->response_len = (size_t)head + length;
        client->started_ms = now_ms;
    }
    if (json) json_object_put(json);
}

static bool would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK;
}

static void poll_request(Agent_Mcp_Http *http, Client *client, int64_t now_ms,
                         Agent_Mcp_Dispatch dispatch, void *context)
{
    size_t budget = client->header_len ? IO_LIMIT : HEADER_LIMIT - client->used;
    ssize_t n = recv(client->fd, client->buffer + client->used, budget, 0);
    if (n <= 0) {
        if (!n || (!would_block() && errno != EINTR)) drop_client(client);
        return;
    }
    client->used += (size_t)n;
    if (!client->header_len) {
        int status = parse_headers(http, client);
        if (!status) return;
        if (status != 200) {
            queue_response(client, now_ms, status, NULL);
            return;
        }
    }
    size_t end = client->header_len + client->body_len;
    if (client->used < end) return;
    // Also check queued bytes if the last read ended exactly at the boundary.
    // Future bytes cannot be ruled out; this connection will never dispatch again.
    char extra;
    n = recv(client->fd, &extra, 1, MSG_PEEK);
    if (client->used > end || n > 0) {
        queue_response(client, now_ms, 400, NULL);
        return;
    }
    if (n < 0 && !would_block()) {
        drop_client(client);
        return;
    }
    struct json_object *response = NULL;
    int status = client->get ? 405 : 500;
    if (!client->get && dispatch) {
        client->buffer[end] = '\0';
        const char *auth = client->auth_offset ? client->buffer + client->auth_offset : NULL;
        status = dispatch(context, auth, client->buffer + client->header_len,
                          client->body_len, &response);
    }
    queue_response(client, now_ms, status, response);
}

static void poll_response(Client *client)
{
    size_t left = client->response_len - client->sent;
    size_t budget = left < IO_LIMIT ? left : IO_LIMIT;
    ssize_t n = send(client->fd, client->buffer + client->sent, budget, MSG_NOSIGNAL);
    if (n > 0) {
        client->sent += (size_t)n;
        if (client->sent == client->response_len) drop_client(client);
    } else if (!n || (!would_block() && errno != EINTR)) {
        drop_client(client);
    }
}

void agent_mcp_http_tick(Agent_Mcp_Http *http, int64_t now_ms,
                         Agent_Mcp_Dispatch dispatch, void *context)
{
    if (!http) return;
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) {
        Client *client = &http->clients[i];
        if (client->fd < 0) continue;
        unsigned budget = client->response_len ? RESPONSE_MS : REQUEST_MS;
        if (now_ms < client->started_ms ||
            (uint64_t)now_ms - (uint64_t)client->started_ms >= budget) {
            drop_client(client);
        } else if (client->response_len) {
            poll_response(client);
        } else {
            poll_request(http, client, now_ms, dispatch, context);
        }
    }
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) {
        Client *client = &http->clients[i];
        if (client->fd >= 0) continue;
        int fd = accept4(http->listener, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) break;
        memset(client, 0, offsetof(Client, buffer));
        client->fd = fd;
        client->started_ms = now_ms;
    }
}
