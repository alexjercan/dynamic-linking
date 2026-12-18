#define IsKeyPressed test_voice_key_pressed
#define IsKeyDown test_voice_key_down
#include "../../modules/agent/chat.c"

static bool shortcut;
bool test_voice_key_pressed(int key) { return shortcut && key == KEY_R; }
bool test_voice_key_down(int key) { return shortcut && key == KEY_LEFT_CONTROL; }

// Drive the chat voice lifecycle without a window or a real microphone.
pid_t test_voice_start(void) {
    notice = NULL;
    clear_editor_text(&draft);
    view.id = 1;
    view.question = (Agent_Question){0};
    voice_question_id = 0;
    return voice_start(&voice) == 0 ? (int)platform_process_id(voice.recorder) : 0;
}

pid_t test_voice_question_start(void) {
    notice = NULL;
    clear_editor_text(&draft);
    Editor insert = {0};
    if (!replace_selection(&insert, (Text_Buffer){.grow = &draft},
                           aids_string_slice_from_cstr("Keep the composer draft"))) return 0;
    view.id = 1;
    view.question = (Agent_Question){.id = 4, .count = 2, .items = {{.freeform = 1}, {.freeform = 1}}};
    shortcut = true;
    poll_voice();
    shortcut = false;
    // Change pages while recording. The answer must go to the original page.
    focus_question_page(1);
    return voice.recording ? (int)platform_process_id(voice.recorder) : 0;
}

void test_voice_question_stop(void) {
    shortcut = true;
    poll_voice();
    shortcut = false;
}

const char *test_voice_answer(void) {
    return builder_text(&question_answers[0].text);
}

const char *test_voice_other_answer(void) {
    return builder_text(&question_answers[1].text);
}

void test_voice_stop(void) {
    voice_stop(&voice);
}

const char *test_voice_frame(void) {
    poll_voice();
    return notice;
}

const char *test_voice_draft(void) {
    return builder_text(&draft);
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
