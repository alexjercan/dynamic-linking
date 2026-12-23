#define _GNU_SOURCE
#include "agent_mcp_http.h"
#include "agent_mcp.h"
#include "platform.h"

#include <errno.h>
#include <inttypes.h>
#include <json-c/json.h>
#include <llhttp.h>
#include <openssl/crypto.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOOPBACK_HOST PLATFORM_LOOPBACK_HOST
#define MCP_PATH "/mcp"
#define JSON_TYPE "application/json"
#define UTF8_PARAMETER "charset=utf-8"
#define QUOTED_UTF8_PARAMETER "charset=\"utf-8\""
// Keep the HTTP field name here; agent_mcp.h also imports the agent manager.
#define HOST_FORMAT LOOPBACK_HOST ":%u"
#define URL_FORMAT "http://%s" MCP_PATH
#define REVIEW_URL_FORMAT "http://%s"
#define HTTP_RESPONSE "HTTP/1.1 %d \r\nConnection: close\r\nCache-Control: no-store\r\n"
#define LENGTH_HEADER "Content-Length: %zu\r\n"
#define REVIEW_LENGTH_HEADER "Content-Length: %" PRIu64 "\r\n"
#define RANGES_HEADER "Accept-Ranges: bytes\r\n"
#define PART_HEADER RANGES_HEADER "Content-Range: bytes %" PRIu64 "-%" PRIu64 "/%" PRIu64 "\r\n"
#define UNSATISFIED_HEADER RANGES_HEADER "Content-Range: bytes */%" PRIu64 "\r\n"
#define RANGE_UNIT "bytes="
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
    RESPONSE_HEADER_LIMIT = 1024,
    IO_LIMIT = 16 * 1024,
    ASSET_CHUNK = 64 * 1024,
    ASSET_TICK_LIMIT = 256 * 1024,
    REQUEST_MS = 5000,
    RESPONSE_MS = 5000,
    EVENT_WAIT_MS = 3500,
};

typedef struct {
    Platform_Socket *socket;
    int64_t started_ms;
    size_t used, header_len, body_len, auth_offset;
    size_t response_len, sent;
    size_t path_offset, path_len, range_offset, range_len;
    uint64_t asset_size, asset_sent;
    char *asset;
    Platform_File *file;
    size_t chunk_len, chunk_sent;
    bool get, waiting_event, held;
    uint64_t ticket;
    // Reuse request storage once dispatch has finished, then for file chunks.
    char buffer[RESPONSE_LIMIT + RESPONSE_HEADER_LIMIT];
} Client;

_Static_assert(HEADER_LIMIT + BODY_LIMIT + IO_LIMIT <= RESPONSE_LIMIT + RESPONSE_HEADER_LIMIT,
               "request must fit in the client buffer");
_Static_assert(ASSET_CHUNK <= RESPONSE_LIMIT, "file chunk must fit in the client buffer");

struct Agent_Mcp_Http {
    Platform_Socket *listener;
    bool review;
    uint64_t last_ticket;
    char host[sizeof(LOOPBACK_HOST ":65535")];
    char url[sizeof("http://" LOOPBACK_HOST ":65535" MCP_PATH)];
    Client clients[CLIENT_LIMIT];
};

static Agent_Mcp_Http *http_open(bool review)
{
    Agent_Mcp_Http *http = calloc(1, sizeof(*http));
    if (!http) return NULL;
    unsigned port;
    http->listener = platform_listen_loopback(CLIENT_LIMIT, &port);
    if (!http->listener) { free(http); return NULL; }
    snprintf(http->host, sizeof(http->host), HOST_FORMAT, port);
    http->review = review;
    snprintf(http->url, sizeof(http->url), review ? REVIEW_URL_FORMAT : URL_FORMAT, http->host);
    return http;
}

Agent_Mcp_Http *agent_mcp_http_open(void) { return http_open(false); }
Agent_Mcp_Http *review_http_open(void) { return http_open(true); }

const char *agent_mcp_http_url(const Agent_Mcp_Http *http)
{
    return http ? http->url : NULL;
}

static void wipe_request_headers(Client *client)
{
    // Before parsing succeeds, reads are capped at HEADER_LIMIT. Wipe even
    // partial or rejected headers, where no reliable auth offset may exist.
    size_t length = client->header_len ? client->header_len : client->used;
    if (length) OPENSSL_cleanse(client->buffer, length);
    client->header_len = client->used = client->auth_offset = 0;
}

static void drop_client(Client *client)
{
    wipe_request_headers(client);
    platform_socket_close(client->socket);
    client->socket = NULL;
    free(client->asset);
    client->asset = NULL;
    platform_file_close(client->file);
    client->file = NULL;
}

void agent_mcp_http_close(Agent_Mcp_Http *http)
{
    if (!http) return;
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) {
        if (http->clients[i].socket) drop_client(&http->clients[i]);
    }
    platform_socket_close(http->listener);
    free(http);
}

typedef enum {
    HOST, AUTHORIZATION, CONTENT_LENGTH, CONTENT_TYPE, CONNECTION,
    PROTOCOL_VERSION, SESSION_ID, ORIGIN, RANGE, HEADER_COUNT,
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
        [ORIGIN] = SLICE_INIT("Origin"),
        [RANGE] = SLICE_INIT("Range"),
    };
    static const Aids_String_Slice forbidden[] = {
        SLICE_INIT("Transfer-Encoding"), SLICE_INIT("Trailer"),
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
    if (!http->review && request.headers[ORIGIN].len) return 400;
    if (!http->review && !equal_exact(request.url, SLICE_LITERAL(MCP_PATH))) return 404;
    Aids_String_Slice version = request.headers[PROTOCOL_VERSION];
    if (version.len && !agent_mcp_supports_version((const char *)version.str, version.len)) return 400;
    uint8_t method = llhttp_get_method(&parser);
    if (method != HTTP_POST && method != HTTP_GET) return 405;
    if (method == HTTP_POST && !(request.seen & (1u << CONTENT_LENGTH))) return 411;
    if (parser.content_length > BODY_LIMIT) return 413;
    if (method == HTTP_GET && parser.content_length) return 400;
    if (method == HTTP_POST && !is_json_type(request.headers[CONTENT_TYPE])) return 415;
    if (http->review) {
        Aids_String_Slice origin = {(unsigned char *)http->url, strlen(http->url)};
        if (method == HTTP_POST && !equal_exact(request.headers[ORIGIN], origin)) return 403;
        if (!request.url.len || request.url.str[0] != '/') return 400;
        client->path_offset = (size_t)(request.url.str - (const unsigned char *)input);
        client->path_len = request.url.len;
        Aids_String_Slice range = request.headers[RANGE];
        if (range.len) client->range_offset = (size_t)(range.str - (const unsigned char *)input);
        client->range_len = range.len;
    }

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

static bool range_number(Aids_String_Slice *text, uint64_t *value)
{
    size_t start = text->len;
    for (*value = 0; text->len && *text->str >= '0' && *text->str <= '9'; ++text->str, --text->len) {
        unsigned digit = *text->str - '0';
        *value = *value > (UINT64_MAX - digit) / 10 ? UINT64_MAX : *value * 10 + digit;
    }
    return text->len != start;
}

// Return 206 for a satisfiable range and 416 for one outside the file. HTTP lets
// a server send the whole file (200) for units, lists, or syntax it does not support.
static int select_range(Aids_String_Slice range, uint64_t size, uint64_t *first, uint64_t *count)
{
    const Aids_String_Slice unit = SLICE_INIT(RANGE_UNIT);
    if (range.len < unit.len || !equal_ascii((Aids_String_Slice){range.str, unit.len}, unit)) return 200;
    range.str += unit.len;
    range.len -= unit.len;
    uint64_t start, end = UINT64_MAX;
    bool from = range_number(&range, &start);
    if (!range.len || *range.str != '-') return 200;
    ++range.str;
    --range.len;
    bool to = range_number(&range, &end);
    if (range.len || (!from && !to) || (from && to && end < start)) return 200;
    if (!from) {
        if (!end || !size) return 416;
        start = end < size ? size - end : 0;
        end = size - 1;
    } else if (start >= size) return 416;
    if (!to || end >= size) end = size - 1;
    *first = start;
    *count = end - start + 1;
    return 206;
}

static void queue_review_response(Client *client, int64_t now_ms, int status, Review_Http_Response response)
{
    char range[RESPONSE_HEADER_LIMIT / 4] = "";
    if (response.file) {
        uint64_t first = 0, count = response.size;
        status = select_range((Aids_String_Slice){(unsigned char *)client->buffer + client->range_offset, client->range_len},
                              response.size, &first, &count);
        if (status == 206) snprintf(range, sizeof range, PART_HEADER, first, first + count - 1, response.size);
        else if (status == 416) snprintf(range, sizeof range, UNSATISFIED_HEADER, response.size);
        else snprintf(range, sizeof range, RANGES_HEADER);
        response.size = status == 416 ? 0 : count;
        if (first && !platform_file_seek(response.file, first)) {
            status = 500;
            response.size = 0;
            range[0] = '\0';
        }
    }
    wipe_request_headers(client);
    int head = snprintf(client->buffer, RESPONSE_HEADER_LIMIT,
        HTTP_RESPONSE REVIEW_LENGTH_HEADER "%sContent-Type: %s\r\nContent-Security-Policy: %s\r\n"
        "Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n" END_HEADERS,
        status, response.size, range, response.type ? response.type : "text/plain; charset=utf-8",
        response.policy ? response.policy : "default-src 'none'; frame-ancestors 'none'");
    if (head < 0 || head >= RESPONSE_HEADER_LIMIT) {
        free(response.data);
        platform_file_close(response.file);
        drop_client(client);
    } else {
        client->response_len = (size_t)head;
        client->asset = response.data;
        client->file = response.file;
        client->asset_size = response.size;
        client->started_ms = now_ms;
    }
}

static void dispatch_review(Client *client, int64_t now_ms, Review_Http_Dispatch dispatch, void *context)
{
    char *path = client->buffer + client->path_offset;
    path[client->path_len] = '\0';
    client->buffer[client->header_len + client->body_len] = '\0';
    Review_Http_Response response = {0};
    bool deadline = now_ms - client->started_ms >= EVENT_WAIT_MS;
    int status = dispatch(context, path, client->get ? NULL : client->buffer + client->header_len,
                          client->body_len, deadline, &response);
    if (!status && client->get && !deadline) client->waiting_event = true;
    else queue_review_response(client, now_ms, status ? status : 500, response);
}

static void poll_request(Agent_Mcp_Http *http, Client *client, int64_t now_ms,
                         Agent_Mcp_Dispatch dispatch, Review_Http_Dispatch review_dispatch, void *context)
{
    size_t budget = client->header_len ? IO_LIMIT : HEADER_LIMIT - client->used;
    ptrdiff_t n = platform_socket_receive(client->socket, client->buffer + client->used, budget, false);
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
    do { n = platform_socket_receive(client->socket, &extra, 1, true); }
    while (n < 0 && errno == EINTR);
    if (client->used > end || n > 0) {
        queue_response(client, now_ms, 400, NULL);
        return;
    }
    if (n < 0 && !would_block()) {
        drop_client(client);
        return;
    }
    if (review_dispatch) {
        dispatch_review(client, now_ms, review_dispatch, context);
        return;
    }
    struct json_object *response = NULL;
    int status = client->get ? 405 : 500;
    if (!client->get && dispatch) {
        client->buffer[end] = '\0';
        const char *auth = client->auth_offset ? client->buffer + client->auth_offset : NULL;
        status = dispatch(context, auth, client->buffer + client->header_len,
                          client->body_len, client->ticket = ++http->last_ticket, &response);
        if (!status) {
            wipe_request_headers(client);
            client->held = true;
            return;
        }
    }
    queue_response(client, now_ms, status, response);
}

/* The holder limits the time. Only a disconnect ends a held request here. */
static void poll_held(Client *client)
{
    char extra;
    ptrdiff_t n = platform_socket_receive(client->socket, &extra, 1, true);
    if (n >= 0 || (!would_block() && errno != EINTR)) drop_client(client);
}

static Client *held_client(const Agent_Mcp_Http *http, uint64_t ticket)
{
    for (size_t i = 0; http && i < CLIENT_LIMIT; ++i) {
        const Client *client = &http->clients[i];
        if (client->socket && client->held && client->ticket == ticket) return (Client *)client;
    }
    return NULL;
}

bool agent_mcp_http_waiting(const Agent_Mcp_Http *http, uint64_t ticket)
{
    return held_client(http, ticket) != NULL;
}

void agent_mcp_http_respond(Agent_Mcp_Http *http, uint64_t ticket, int64_t now_ms, int status, struct json_object *json)
{
    Client *client = held_client(http, ticket);
    if (!client) {
        json_object_put(json);
        return;
    }
    client->held = false;
    queue_response(client, now_ms, status, json);
}

static void poll_response(Client *client)
{
    size_t left = client->response_len - client->sent;
    size_t budget = left < IO_LIMIT ? left : IO_LIMIT;
    ptrdiff_t n = platform_socket_send(client->socket, client->buffer + client->sent, budget);
    if (n > 0) {
        client->sent += (size_t)n;
        if (client->sent == client->response_len && !client->asset_size) drop_client(client);
    } else if (!n || (!would_block() && errno != EINTR)) {
        drop_client(client);
    }
}

static void poll_asset(Client *client, int64_t now_ms)
{
    // Bound the work per frame, but do not hold media to one small write per frame.
    for (size_t budget = ASSET_TICK_LIMIT; budget;) {
        uint64_t left = client->asset_size - client->asset_sent;
        const char *bytes = client->file ? client->buffer : client->asset + client->asset_sent;
        if (client->file) {
            if (client->chunk_sent == client->chunk_len) {
                ptrdiff_t got = platform_file_read(client->file, client->buffer, left < ASSET_CHUNK ? (size_t)left : ASSET_CHUNK);
                if (got < 0 && errno == EINTR) return;
                // The file shrank or failed after its length was sent. Closing early reports that.
                if (got <= 0) { drop_client(client); return; }
                client->chunk_len = (size_t)got;
                client->chunk_sent = 0;
            }
            bytes = client->buffer + client->chunk_sent;
            left = client->chunk_len - client->chunk_sent;
        }
        ptrdiff_t n = platform_socket_send(client->socket, bytes, left < budget ? (size_t)left : budget);
        if (n <= 0) {
            if (!n || (!would_block() && errno != EINTR)) drop_client(client);
            return;
        }
        client->started_ms = now_ms;
        client->asset_sent += (size_t)n;
        client->chunk_sent += (size_t)n;
        budget -= (size_t)n;
        if (client->asset_sent == client->asset_size) { drop_client(client); return; }
    }
}

static void http_tick(Agent_Mcp_Http *http, int64_t now_ms,
                      Agent_Mcp_Dispatch dispatch, Review_Http_Dispatch review_dispatch, void *context)
{
    if (!http) return;
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) {
        Client *client = &http->clients[i];
        if (!client->socket) continue;
        if (client->held) {
            poll_held(client);
            continue;
        }
        unsigned budget = client->response_len ? RESPONSE_MS : REQUEST_MS;
        if (now_ms < client->started_ms ||
            (uint64_t)now_ms - (uint64_t)client->started_ms >= budget) {
            drop_client(client);
        } else if (client->response_len) {
            if (client->sent < client->response_len) poll_response(client);
            else poll_asset(client, now_ms);
        } else if (client->waiting_event) {
            dispatch_review(client, now_ms, review_dispatch, context);
        } else {
            poll_request(http, client, now_ms, dispatch, review_dispatch, context);
        }
    }
    for (size_t i = 0; i < CLIENT_LIMIT; ++i) {
        Client *client = &http->clients[i];
        if (client->socket) continue;
        Platform_Socket *socket = platform_socket_accept(http->listener);
        if (!socket) break;
        memset(client, 0, offsetof(Client, buffer));
        client->socket = socket;
        client->started_ms = now_ms;
    }
}

void agent_mcp_http_tick(Agent_Mcp_Http *http, int64_t now_ms, Agent_Mcp_Dispatch dispatch, void *context)
{
    http_tick(http, now_ms, dispatch, NULL, context);
}

void review_http_tick(Agent_Mcp_Http *http, int64_t now_ms, Review_Http_Dispatch dispatch, void *context)
{
    http_tick(http, now_ms, NULL, dispatch, context);
}
