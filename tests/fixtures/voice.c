#include "../../modules/agent/chat.c"

// Drive the chat voice lifecycle without a window or a real microphone.
pid_t test_voice_start(void) {
    notice = NULL;
    draft[0] = '\0';
    view.id = 1;
    return voice_start(&voice) == 0 ? voice.recorder : 0;
}

void test_voice_stop(void) {
    voice_stop(&voice);
}

const char *test_voice_frame(void) {
    poll_voice();
    return notice;
}

const char *test_voice_draft(void) {
    return draft;
}

size_t test_voice_buffered(void) {
    return voice.used;
}

bool test_voice_active(void) {
    return voice_active(&voice);
}

void test_voice_change_agent(void) {
    accept_reply(&(Agent_Request){.command = AGENT_GET}, &(Agent_Reply){.id = 2, .ok = true}, 0);
}
