#include "chat_transcript.h"
#include "agent_background.h"

#include <stdlib.h>
#include <string.h>

#define COUNT_OF(array) (sizeof (array) / sizeof (array)[0])

/* Cut the time off the end of a record. */
static int64_t cut_time(const char *start, const char **end) {
    const char *digits = *end;
    while (digits > start && digits[-1] >= '0' && digits[-1] <= '9') --digits;
    if (digits == *end || digits == start || digits[-1] != AGENT_RECORD_TIME) return 0;
    *end = digits - 1;
    return strtoll(digits, NULL, 10);
}

Chat_Message chat_next_message(const char **cursor) {
    const char *start = *cursor;
    Chat_Message result = {0};
    bool is_tool = strncmp(start, AGENT_TRANSCRIPT_TOOL, sizeof AGENT_TRANSCRIPT_TOOL - 1) == 0;
    result.user = strncmp(start, AGENT_TRANSCRIPT_USER, sizeof AGENT_TRANSCRIPT_USER - 1) == 0;
    result.queued = strncmp(start, AGENT_TRANSCRIPT_QUEUED, sizeof AGENT_TRANSCRIPT_QUEUED - 1) == 0;
    result.inline_preview = strncmp(start, AGENT_TRANSCRIPT_PREVIEW, sizeof AGENT_TRANSCRIPT_PREVIEW - 1) == 0;
    result.files = result.inline_preview || strncmp(start, AGENT_TRANSCRIPT_ATTACH, sizeof AGENT_TRANSCRIPT_ATTACH - 1) == 0;
    result.peer_out = strncmp(start, AGENT_TRANSCRIPT_PEER_OUT, sizeof AGENT_TRANSCRIPT_PEER_OUT - 1) == 0;
    result.peer = result.peer_out || strncmp(start, AGENT_TRANSCRIPT_PEER_IN, sizeof AGENT_TRANSCRIPT_PEER_IN - 1) == 0;
    result.btw = strncmp(start, AGENT_TRANSCRIPT_BTW, sizeof AGENT_TRANSCRIPT_BTW - 1) == 0;
    if (is_tool) start += sizeof AGENT_TRANSCRIPT_TOOL - 1;
    else if (result.btw) start += sizeof AGENT_TRANSCRIPT_BTW - 1;
    else if (result.peer) start += result.peer_out ? sizeof AGENT_TRANSCRIPT_PEER_OUT - 1 : sizeof AGENT_TRANSCRIPT_PEER_IN - 1;
    else if (result.files) start += result.inline_preview ? sizeof AGENT_TRANSCRIPT_PREVIEW - 1 : sizeof AGENT_TRANSCRIPT_ATTACH - 1;
    else if (result.user) start += sizeof AGENT_TRANSCRIPT_USER - 1;
    else if (result.queued) start += sizeof AGENT_TRANSCRIPT_QUEUED - 1;
    else if (strncmp(start, AGENT_TRANSCRIPT_BACKGROUND, sizeof AGENT_TRANSCRIPT_BACKGROUND - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_BACKGROUND - 1;
    } else if (strncmp(start, AGENT_TRANSCRIPT_PEER, sizeof AGENT_TRANSCRIPT_PEER - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_PEER - 1;
    } else if (strncmp(start, AGENT_TRANSCRIPT_ASSISTANT, sizeof AGENT_TRANSCRIPT_ASSISTANT - 1) == 0) {
        start += sizeof AGENT_TRANSCRIPT_ASSISTANT - 1;
    } else if (*start == AGENT_RECORD_SEPARATOR) ++start;
    const char *end = strchr(start, AGENT_RECORD_SEPARATOR);
    if (!end) end = start + strlen(start);
    *cursor = end;
    if (!is_tool) result.at = cut_time(start, &end);
    if (result.peer || result.btw) {
        char *state;
        uint64_t serial = strtoull(start, &state, 10);
        if (!serial || end - state < 3 || state[0] != ' ' || state[2] != '\n' ||
            state[1] < '0' || state[1] > '0' + AGENT_TOOL_UNFINISHED) return result;
        result.tool_serial = serial;
        result.tool_state = (Agent_Tool_State)(state[1] - '0');
        start = state + 3;
    } else if (is_tool) {
        char *heading;
        uint64_t serial = strtoull(start, &heading, 10);
        const char *nl = memchr(heading, '\n', (size_t)(end - heading));
        if (!serial || *heading != ' ' || !nl) return result;
        ++heading;
        const char *preview = nl + 1;
        const char *details = memchr(preview, '\n', (size_t)(end - preview));
        if (!details) return result;
        static const char *const labels[] = {
            [AGENT_TOOL_RUNNING] = AGENT_TOOL_RUNNING_LABEL, [AGENT_TOOL_COMPLETE] = AGENT_TOOL_DONE_LABEL,
            [AGENT_TOOL_FAILED] = AGENT_TOOL_FAILED_LABEL, [AGENT_TOOL_UNFINISHED] = AGENT_TOOL_UNFINISHED_LABEL,
        };
        result.tool_serial = serial;
        result.tool_state = AGENT_TOOL_UNFINISHED;
        result.tool_name = aids_string_slice_from_parts((const unsigned char *)heading, (size_t)(nl - heading));
        for (size_t i = 0; i < COUNT_OF(labels); ++i) {
            size_t len = strlen(labels[i]);
            if (result.tool_name.len < len || memcmp(nl - len, labels[i], len) != 0) continue;
            result.tool_name.len -= len;
            result.tool_state = (Agent_Tool_State)i;
            break;
        }
        result.background = result.tool_name.len == sizeof BACKGROUND_TOOL_NAME - 1 &&
                            memcmp(result.tool_name.str, BACKGROUND_TOOL_NAME, result.tool_name.len) == 0;
        result.preview = aids_string_slice_from_parts((const unsigned char *)preview, (size_t)(details - preview));
        start = details + 1;
    }
    result.text = aids_string_slice_from_parts((const unsigned char *)start, (size_t)(end - start));
    return result;
}
