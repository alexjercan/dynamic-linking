#ifndef AGENT_MCP_HTTP_H
#define AGENT_MCP_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct json_object;
typedef struct Agent_Mcp_Http Agent_Mcp_Http;

Agent_Mcp_Http *agent_mcp_http_open(void);
const char *agent_mcp_http_url(const Agent_Mcp_Http *);
void agent_mcp_http_close(Agent_Mcp_Http *);

// Request pointers are valid only during dispatch. The transport takes
// ownership of a non-NULL *response, including when dispatch returns an error.
// A return value of zero holds the request open for agent_mcp_http_respond.
typedef int (*Agent_Mcp_Dispatch)(void *context, const char *authorization,
                                  const char *body, size_t body_len,
                                  uint64_t ticket, struct json_object **response);

// Use a monotonic clock that stays continuous across module handoff.
void agent_mcp_http_tick(Agent_Mcp_Http *, int64_t now_ms,
                         Agent_Mcp_Dispatch, void *context);
/* False after the client of a held request disconnects. */
bool agent_mcp_http_waiting(const Agent_Mcp_Http *, uint64_t ticket);
/* Takes ownership of json. Does nothing else if the client is gone. */
void agent_mcp_http_respond(Agent_Mcp_Http *, uint64_t ticket, int64_t now_ms, int status, struct json_object *json);

struct Platform_File;
// Set data or file. The transport owns both and streams a file from disk,
// honoring a single byte range.
typedef struct {
    char *data;
    struct Platform_File *file;
    uint64_t size;
    const char *type, *policy;
} Review_Http_Response;

/* A return value of zero holds a GET open until a later tick or the stream deadline. */
typedef int (*Review_Http_Dispatch)(void *, const char *path, const char *body, size_t body_len, bool deadline,
                                    Review_Http_Response *);
Agent_Mcp_Http *review_http_open(void);
void review_http_tick(Agent_Mcp_Http *, int64_t now_ms, Review_Http_Dispatch, void *);

#endif
