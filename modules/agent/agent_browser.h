#ifndef CLANKER_AGENT_BROWSER_H
#define CLANKER_AGENT_BROWSER_H

#include <stdint.h>

/* Native messaging host name and the fixed IDs of the Clanker Review extension.
 * Keep them in sync with modules/agent/review_extension/manifest.*.json. */
#define AGENT_BROWSER_HOST_NAME "com.clanker.review"
#define AGENT_BROWSER_EXTENSION_ORIGIN "chrome-extension://jmonmdfmfkbjgekejhagfofcmlocpjdg/"
#define AGENT_BROWSER_FIREFOX_ID "clanker-review@clanker"
/* The host reads the bridge address from this file in the Clanker state directory. */
#define AGENT_BROWSER_STATE_APP "clanker"
#define AGENT_BROWSER_STATE "browser.json"
#define AGENT_BROWSER_KEY_PORT "port"
#define AGENT_BROWSER_KEY_TOKEN "token"
#define AGENT_BROWSER_KEY_TYPE "type"
#define AGENT_BROWSER_HELLO "hello"
/* Messages carry a little-endian 32-bit length and UTF-8 JSON, as in Chromium native messaging. */
#define AGENT_BROWSER_FRAME_HEADER 4u
#define AGENT_BROWSER_TOKEN_LENGTH 48u

/* Delivery state of one review comment, as the extension shows it. */
typedef enum {
    REVIEW_WAITING, REVIEW_QUESTION, REVIEW_SENDING, REVIEW_SENT, REVIEW_FAILED,
} Review_Delivery;

typedef struct Agent_Browser Agent_Browser;
typedef struct Agent_Namespaces Agent_Namespaces;

/* Register the native host, listen on loopback, and publish the address. Only one app has the connection.
 * The others try again in agent_browser_tick. resources must stay valid until agent_browser_close. */
Agent_Browser *agent_browser_open(const char *resources);
void agent_browser_tick(Agent_Browser *, Agent_Namespaces *, int64_t now_ms);
void agent_browser_close(Agent_Browser *);
/* Text for the window while this app has no connection, or NULL. */
const char *agent_browser_issue(const Agent_Browser *);

#endif
