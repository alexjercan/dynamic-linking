#ifndef CLANKER_VOICE_CAPTURE_H
#define CLANKER_VOICE_CAPTURE_H

#include "voice_recorder.h"

#include <stdbool.h>
#include <stddef.h>

#define VOICE_BUFFER_CHUNKS 5

typedef struct {
    Voice_Recorder *recorder;
    Voice_Transcription *request;
    Voice_Settings settings;
    bool recording, capture;
    bool heard; // This recording gave some text.
    unsigned char pcm[VOICE_CHUNK_BYTES * VOICE_BUFFER_CHUNKS];
    size_t used;
} Voice_Capture;

bool voice_active(const Voice_Capture *v);
void voice_cancel(Voice_Capture *v);
int voice_start(Voice_Capture *v, const Voice_Settings *settings);
void voice_stop(Voice_Capture *v);
const char *voice_poll(Voice_Capture *v, Voice_Reply *reply);

#endif
