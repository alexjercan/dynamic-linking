#include "office_ui_voice.h"

#include "../agent/agent_workspace.h"
#include "../agent/voice_capture.h"

#include <stdio.h>
#include <string.h>

#define NOTICE_CAP 512

static Voice_Capture capture;
static char notice[NOTICE_CAP];

bool office_voice_active(void) {
    return voice_active(&capture);
}

bool office_voice_recording(void) {
    return capture.recording;
}

bool office_voice_heard(void) {
    return capture.heard;
}

const char *office_voice_toggle(void) {
    if (capture.recording) {
        voice_stop(&capture);
        return NULL;
    }
    if (voice_active(&capture)) return NULL;
    const char *problem = voice_capture_unavailable();
    if (problem != NULL) return problem;
    Voice_Settings settings = {0};
    const char *warning;
    problem = voice_settings_load(AGENT_OFFICE_STATE_DIRECTORY, &settings, &warning)
        ? voice_service_unavailable(&settings) : "Could not read the speech-to-text settings.";
    if (warning) TraceLog(LOG_WARNING, "OFFICE: %s", warning);
    if (problem != NULL) {
        snprintf(notice, sizeof notice, "%s Open the clock settings and select Dictation.", problem);
        return notice;
    }
    int error = voice_start(&capture, &settings);
    if (!error) return NULL;
    snprintf(notice, sizeof notice, "Could not start %s recording: %s", VOICE_RECORDER_NAME, strerror(error));
    return notice;
}

const char *office_voice_poll(Office_UI *ui, Text_Buffer field, Editor *editor) {
    Voice_Reply reply = {0};
    const char *error = voice_poll(&capture, &reply);
    if (error == NULL && reply.ok && !editor_append_dictation(&ui->editing, field, editor, reply.text))
        error = "Could not insert dictation into the text field.";
    if (error == NULL) return NULL;
    snprintf(notice, sizeof notice, "%s", error);
    voice_cancel(&capture);
    return notice;
}

void office_voice_cancel(void) {
    voice_cancel(&capture);
}
