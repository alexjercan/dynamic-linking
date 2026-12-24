#define _GNU_SOURCE
/* Test-only host without a window: runs an Office or Clanker's projects until stdin closes. */
#include "../../modules/agent/agent_manager.h"
#include "../../modules/agent/platform.h"
#include "agent_mailbox.h"

#include <json-c/json.h>
#include <poll.h>
#include <string.h>

#define EVENT_LOG "build/office-events.jsonl"
#define EVENT_HOLD "build/office-events.hold"
#define EVENT_BATCH 3 // Small, so that one drain needs several calls.

static void log_events(Agent_Namespaces *spaces) {
    static const char *const kinds[] = {
        [AGENT_EVENT_TODO] = "todo", [AGENT_EVENT_PEER_MSG] = "peer", [AGENT_EVENT_BACKGROUND] = "background",
        [AGENT_EVENT_ATTACH_PREVIEW] = "attach", [AGENT_EVENT_ASK_USER] = "ask", [AGENT_EVENT_WORK_TOOL] = "work",
        [AGENT_EVENT_REPLY] = "reply",
    };
    if (access(EVENT_HOLD, F_OK) == 0) return;
    Agent_Event events[EVENT_BATCH];
    uint64_t lost;
    size_t count;
    while ((count = agent_namespaces_events(spaces, agent_namespaces_at(spaces, 0), events, EVENT_BATCH, &lost)) || lost) {
        FILE *log = fopen(EVENT_LOG, "a");
        if (!log) { perror(EVENT_LOG); exit(1); }
        if (lost) fprintf(log, "{\"lost\":%llu}\n", (unsigned long long)lost);
        for (size_t i = 0; i < count; ++i) {
            struct json_object *entry = json_object_new_object();
            json_object_object_add(entry, "kind", json_object_new_string(kinds[events[i].kind]));
            json_object_object_add(entry, "agent", json_object_new_int64(events[i].agent));
            json_object_object_add(entry, "target", json_object_new_int64(events[i].target));
            json_object_object_add(entry, "tool", json_object_new_string(events[i].tool));
            json_object_object_add(entry, "text", json_object_new_string(events[i].text));
            json_object_object_add(entry, "direct", json_object_new_boolean(events[i].direct));
            fprintf(log, "%s\n", json_object_to_json_string_ext(entry, JSON_C_TO_STRING_PLAIN));
            json_object_put(entry);
        }
        fclose(log);
    }
}

int main(int argc, char **argv) {
    if (argc != 2 && argc != 3) return 2;
    Agent_Namespaces *spaces = argc == 3 ? agent_office_open(argv[1], argv[2]) : agent_namespaces_open(argv[1]);
    if (!spaces) return 1;
    puts("Ready");
    fflush(stdout);
    struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
    while (poll(&input, 1, 5) == 0) {
        agent_namespaces_tick(spaces);
        pump_test_request(spaces);
        log_events(spaces);
    }
    agent_namespaces_destroy(spaces);
    return 0;
}
