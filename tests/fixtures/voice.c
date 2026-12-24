#define chat_input_key_latched test_voice_key_pressed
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
    return !voice_settings_error(&config) && voice_settings_save(settings.app, &config) &&
           voice_settings_load(settings.app, &settings.speech, NULL);
}

const char *test_voice_capture_error(void) {
    return voice_capture_unavailable();
}

void test_voice_health_refresh(void) {
    settings.speech_read = voice_settings_load(settings.app, &settings.speech, NULL);
    chat_settings_refresh_voice(&settings);
}

void test_voice_health_save(const char *url) {
    settings_view.voice.draft = settings.speech;
    snprintf(settings_view.voice.draft.url, sizeof settings_view.voice.draft.url, "%s", url);
    save_dictation_settings();
}

bool test_voice_health_pending(void) {
    chat_settings_poll(&settings);
    return settings.microphone.checking || settings.microphone.queued || settings.validation.request;
}

const char *test_voice_health_issue(void) {
    return chat_settings_dictation_health(&settings).issue;
}

const char *test_voice_microphone_issue(void) {
    return chat_settings_microphone_health(&settings).issue;
}

const char *test_voice_service_issue(void) {
    return chat_settings_speech_health(&settings).issue;
}

// Drive the chat voice lifecycle without a window or a real microphone.
pid_t test_voice_start(void) {
    notice = NULL;
    editor_clear_text(&editing, &draft);
    view.id = 1;
    asked = (Agent_Question){0};
    voice_question_id = 0;
    toggle_dictation();
    return voice.recording ? (int)platform_process_id(voice.recorder) : 0;
}

pid_t test_voice_question_start(void) {
    notice = NULL;
    editor_clear_text(&editing, &draft);
    Editor insert = {0};
    if (!editor_replace_selection(&editing, &insert, (Text_Buffer){.grow = &draft},
                           aids_string_slice_from_cstr("Keep the composer draft"))) return 0;
    view.id = 1;
    asked = (Agent_Question){.id = 4, .count = 2, .items = {{.freeform = 1}, {.freeform = 1}}};
    shortcut = true;
    poll_voice();
    shortcut = false;
    // Change pages while recording. The answer must go to the original page.
    focus_question_page(1);
    return voice.recording ? (int)platform_process_id(voice.recorder) : 0;
}

void test_voice_question_stop(void) {
    toggle_dictation();
}

const char *test_voice_answer(void) {
    return builder_text(&question_answers[0].text);
}

const char *test_voice_other_answer(void) {
    return builder_text(&question_answers[1].text);
}

void test_voice_stop(void) {
    shortcut = true;
    poll_voice();
    shortcut = false;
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
    accept_reply(&(Agent_Request){.command = AGENT_GET}, &(Agent_Reply){.id = 2, .ok = true}, (Aids_String_Slice){0}, 0);
}
