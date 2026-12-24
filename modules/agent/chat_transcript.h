#ifndef CLANKER_CHAT_TRANSCRIPT_H
#define CLANKER_CHAT_TRANSCRIPT_H

#include "agent_manager.h"
#include "agent_protocol.h"

/* One record of an agent transcript. The slices point into the transcript. */
typedef struct {
    Aids_String_Slice text, tool_name, preview;
    uint64_t tool_serial;
    Agent_Tool_State tool_state;
    bool user, queued, files, inline_preview, peer, peer_out, btw, background;
} Chat_Message;

/* Read the record at the cursor and move the cursor to the next one. */
Chat_Message chat_next_message(const char **cursor);

#endif
