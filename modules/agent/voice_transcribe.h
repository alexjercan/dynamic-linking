#ifndef CLANKER_VOICE_TRANSCRIBE_H
#define CLANKER_VOICE_TRANSCRIBE_H

#include <stdbool.h>
#include <stddef.h>
#define VOICE_SAMPLE_RATE 16000
#define VOICE_CHANNELS 1
#define VOICE_SAMPLE_BYTES 2
#define VOICE_CHUNK_SECONDS 3
#define VOICE_CHUNK_BYTES (VOICE_SAMPLE_RATE * VOICE_CHANNELS * VOICE_SAMPLE_BYTES * VOICE_CHUNK_SECONDS)
#define VOICE_TEXT_CAP 4097
#define VOICE_HTTP_TIMEOUT 15L
#define VOICE_URL_CAP 2048
#define VOICE_MODEL_CAP 256
#define VOICE_KEY_ENV_CAP 128

typedef struct {
    char url[VOICE_URL_CAP];
    char model[VOICE_MODEL_CAP];
    char key_env[VOICE_KEY_ENV_CAP];
} Voice_Settings;

typedef struct Voice_Transcription Voice_Transcription;

typedef struct {
    bool ok;
    char text[VOICE_TEXT_CAP];
} Voice_Reply;

typedef struct {
    Voice_Transcription *request;
    bool ready;
    char error[256];
} Voice_Validation;

const char *voice_settings_error(const Voice_Settings *settings);
const char *voice_service_unavailable(const Voice_Settings *settings);
/* A warning can accompany usable Office defaults if the Clanker copy failed. */
bool voice_settings_load(const char *app, Voice_Settings *settings, const char **warning);
bool voice_settings_save(const char *app, const Voice_Settings *settings);
Voice_Transcription *voice_transcription_start(const Voice_Settings *settings, const unsigned char *pcm, size_t bytes);
// Pump once per frame. On completion, clear the request and set reply or return an error.
const char *voice_transcription_poll(Voice_Transcription **request, Voice_Reply *reply);
void voice_transcription_cancel(Voice_Transcription **request);
void voice_validation_start(Voice_Validation *validation, const Voice_Settings *settings);
void voice_validation_poll(Voice_Validation *validation);

#endif
