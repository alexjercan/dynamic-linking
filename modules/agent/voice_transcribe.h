#ifndef CLANKER_VOICE_TRANSCRIBE_H
#define CLANKER_VOICE_TRANSCRIBE_H

#include <stdbool.h>
#include <stddef.h>
#define VOICE_CAPTURE_COMMAND "pw-record"
#ifndef VOICE_ENDPOINT
#define VOICE_ENDPOINT "http://127.0.0.1:10301/inference"
#endif
#define VOICE_SAMPLE_RATE 16000
#define VOICE_CHANNELS 1
#define VOICE_SAMPLE_BYTES 2
#define VOICE_CHUNK_SECONDS 3
#define VOICE_CHUNK_BYTES (VOICE_SAMPLE_RATE * VOICE_CHANNELS * VOICE_SAMPLE_BYTES * VOICE_CHUNK_SECONDS)
#define VOICE_TEXT_CAP 4097
#define VOICE_HTTP_TIMEOUT 15L

typedef struct Voice_Transcription Voice_Transcription;

typedef struct {
    bool ok;
    char text[VOICE_TEXT_CAP];
} Voice_Reply;

Voice_Transcription *voice_transcription_start(const unsigned char *pcm, size_t bytes);
// Pump once per frame. On completion, clear the request and set reply or return an error.
const char *voice_transcription_poll(Voice_Transcription **request, Voice_Reply *reply);
void voice_transcription_cancel(Voice_Transcription **request);

#endif
