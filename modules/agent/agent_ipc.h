#ifndef CLANKER_AGENT_IPC_H
#define CLANKER_AGENT_IPC_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

/* Paths are relative to the loader's working directory. The chat module runs in
 * the loader process, so every module generation computes the same directory
 * from the loader PID. The service creates and removes that directory. */
#define AGENT_SERVICE_PATH "build/agent-service"
#define AGENT_DIR_FORMAT "build/agent.%ld"
#define AGENT_SOCKET_NAME "agent.sock"
#define AGENT_LOCK_NAME "agent.lock"
#define AGENT_DIR_MODE 0700
#define AGENT_LIMIT 32
#define AGENT_NAME_CAP 64
#define AGENT_PROVIDER_CAP 8
#define AGENT_MODEL_CAP 128
#define AGENT_THINKING_CAP 16
#define AGENT_PROMPT_CAP 4097
#define AGENT_HISTORY_CHUNK 32768
#define AGENT_STATUS_CAP 160

/* Status and transcript values shared by the service and chat UI. */
#define AGENT_STATUS_READY "Ready"
#define AGENT_STATUS_WORKING "Working"
#define AGENT_STATUS_CANCELLING "Cancelling..."
#define AGENT_STATUS_REDIRECTING "Redirecting..."
#define AGENT_STATUS_STARTING "Starting CLI"
#define AGENT_RECORD_SEPARATOR '\x1e'
#define AGENT_RECORD_PREFIX "\x1e"
#define AGENT_TRANSCRIPT_USER AGENT_RECORD_PREFIX "You: "
#define AGENT_TRANSCRIPT_ASSISTANT AGENT_RECORD_PREFIX "Agent: "
/* Tool record body: serial and heading, preview (may be empty), then details. */
#define AGENT_TRANSCRIPT_TOOL AGENT_RECORD_PREFIX "Tool: "
#define AGENT_TOOL_NAME_CAP 96
#define AGENT_TOOL_HEADING_CAP (AGENT_TOOL_NAME_CAP + 32)
#define AGENT_TOOL_PREVIEW_CAP 81
#define AGENT_TOOL_FAILED_LABEL " [Failed]"

/* A request with this id targets the selected agent. */
#define AGENT_SELECTED_ID 0u

#define AGENT_PROVIDER_CLAUDE "claude"
#define AGENT_PROVIDER_PI "pi"
#define AGENT_PROVIDER_AGY "agy"

#define AGENT_THINKING_OFF "off"
#define AGENT_THINKING_MINIMAL "minimal"
#define AGENT_THINKING_LOW "low"
#define AGENT_THINKING_MEDIUM "medium"
#define AGENT_THINKING_HIGH "high"
#define AGENT_THINKING_XHIGH "xhigh"
#define AGENT_THINKING_MAX "max"

/* Accepted thinking levels per provider. The service and the chat UI share these lists. */
#define AGENT_CLAUDE_THINKING_LEVELS \
    AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, AGENT_THINKING_HIGH, AGENT_THINKING_XHIGH, \
    AGENT_THINKING_MAX
#define AGENT_PI_THINKING_LEVELS \
    AGENT_THINKING_OFF, AGENT_THINKING_MINIMAL, AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, \
    AGENT_THINKING_HIGH, AGENT_THINKING_XHIGH, AGENT_THINKING_MAX
#define AGENT_AGY_THINKING_LEVELS \
    AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, AGENT_THINKING_HIGH, AGENT_THINKING_XHIGH
#define AGENT_THINKING_LEVEL_LIMIT 7

/* Pi model IDs have the form provider/model. */
#define AGENT_PI_MODEL_SEPARATOR '/'

/* True if path is a real directory that this user owns, with no group or other access. */
static inline bool agent_private_dir(const char *path)
{
    struct stat info;
    return lstat(path, &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == geteuid() &&
           (info.st_mode & (S_IRWXG | S_IRWXO)) == 0;
}

enum Agent_Command {
    AGENT_LIST = 1,
    AGENT_GET,
    AGENT_CREATE,
    AGENT_PROMPT,
    AGENT_EDIT,
    AGENT_CANCEL,
};

enum Agent_Turn_State {
    AGENT_IDLE,
    AGENT_ACTIVE,
    AGENT_CANCELLING,
    AGENT_REDIRECTING,
};

/* CREATE and EDIT both require name, provider, model, and thinking. */
typedef struct {
    uint32_t command, id;
    char provider[AGENT_PROVIDER_CAP];
    char model[AGENT_MODEL_CAP];
    char thinking[AGENT_THINKING_CAP];
    char prompt[AGENT_PROMPT_CAP];
    char name[AGENT_NAME_CAP];
    uint32_t history_id;
    uint64_t history_at;
} Agent_Request;

typedef struct {
    uint32_t running, busy; // busy holds an Agent_Turn_State value.
    uint64_t context_used, context_capacity; // Token counts. Zero capacity means unknown usage.
    char name[AGENT_NAME_CAP];
    char provider[AGENT_PROVIDER_CAP];
    char model[AGENT_MODEL_CAP];
    char thinking[AGENT_THINKING_CAP];
} Agent_Summary;

typedef struct {
    uint32_t id, count, selected, ok;
    Agent_Summary agents[AGENT_LIMIT]; // Agent ID n is at index n - 1.
    char status[AGENT_STATUS_CAP];
    // The header is followed by packets up to AGENT_HISTORY_CHUNK bytes.
    // Bytes [history_at, history_end) are committed; live bytes follow.
    uint64_t history_at, history_end, live_size;
} Agent_Reply;

#endif
