#define IsKeyPressed test_voice_key_pressed
#define IsKeyDown test_voice_key_down
#include "../../modules/agent/chat.c"

static bool shortcut;
bool test_voice_key_pressed(int key) { return shortcut && key == KEY_R; }
bool test_voice_key_down(int key) { return shortcut && key == KEY_LEFT_CONTROL; }

bool test_voice_configure(const char *url, const char *model, const char *key_env) {
    Voice_Settings config = {0};
    snprintf(config.url, sizeof config.url, "%s", url);
    snprintf(config.model, sizeof config.model, "%s", model);
    snprintf(config.key_env, sizeof config.key_env, "%s", key_env);
    return !voice_settings_error(&config) && voice_settings_save(&config) &&
           voice_settings_load(&voice_settings);
}

const char *test_voice_capture_error(void) {
    return voice_capture_unavailable();
}

void test_voice_health_refresh(void) {
    voice_settings_read = voice_settings_load(&voice_settings);
    voice_microphone_start(&microphone_check);
    voice_validation_start(&speech_check, &voice_settings);
}

void test_voice_health_save(const char *url) {
    voice_editor.draft = voice_settings;
    snprintf(voice_editor.draft.url, sizeof voice_editor.draft.url, "%s", url);
    save_dictation_settings();
}

bool test_voice_health_pending(void) {
    voice_microphone_poll(&microphone_check);
    voice_validation_poll(&speech_check);
    return microphone_check.checking || microphone_check.queued || speech_check.request;
}

const char *test_voice_health_issue(void) {
    return dictation_health().issue;
}

const char *test_voice_microphone_issue(void) {
    return microphone_health().issue;
}

const char *test_voice_service_issue(void) {
    return speech_health().issue;
}

// Drive the chat voice lifecycle without a window or a real microphone.
pid_t test_voice_start(void) {
    notice = NULL;
    clear_editor_text(&draft);
    view.id = 1;
    view.question = (Agent_Question){0};
    voice_question_id = 0;
    return voice_start(&voice, &voice_settings) == 0 ? (int)platform_process_id(voice.recorder) : 0;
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
