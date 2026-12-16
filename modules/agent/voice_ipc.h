#ifndef CLANKER_VOICE_IPC_H
#define CLANKER_VOICE_IPC_H

#include <stdint.h>

#define VOICE_HELPER_PATH "build/voice-transcribe"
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

typedef struct {
    uint32_t ok;
    char text[VOICE_TEXT_CAP];
} Voice_Reply;

#endif
