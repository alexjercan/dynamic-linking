#ifndef CLANKER_VOICE_CAPTURE_H
#define CLANKER_VOICE_CAPTURE_H

#include "voice_recorder.h"

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#define VOICE_BUFFER_CHUNKS 5
#define VOICE_MICROPHONE_TIMEOUT_MS 3000

typedef struct {
    Voice_Recorder *recorder;
    Voice_Transcription *request;
    Voice_Settings settings;
    bool recording, capture;
    unsigned char pcm[VOICE_CHUNK_BYTES * VOICE_BUFFER_CHUNKS];
    size_t used;
} Voice_Capture;

typedef struct {
    Voice_Recorder *recorder;
    const char *recorder_name, *recorder_error, *microphone_error;
    int64_t deadline;
    size_t bytes;
    bool checking, queued, ready;
} Voice_Microphone_Check;

static bool voice_active(const Voice_Capture *v) {
    return v->request || v->recorder || v->used > 0;
}

static void voice_cancel(Voice_Capture *v) {
    voice_transcription_cancel(&v->request);
    voice_recorder_stop(v->recorder, true);
    voice_recorder_reap(&v->recorder, true);
    v->capture = v->recording = false;
    v->used = 0;
}

static void voice_microphone_stop(Voice_Microphone_Check *check, bool wait) {
    check->queued = false;
    if (check->checking) {
        voice_recorder_stop(check->recorder, true);
        voice_recorder_close_output(check->recorder);
        check->checking = false;
    }
    voice_recorder_reap(&check->recorder, wait);
}

static void voice_microphone_start(Voice_Microphone_Check *check) {
    if (check->checking) return;
    check->queued = false;
    check->recorder_error = voice_capture_unavailable();
    check->recorder_name = check->recorder_error ? NULL : VOICE_RECORDER_NAME;
    check->ready = false;
    check->bytes = 0;
    check->microphone_error = "Microphone not detected. Check the default audio input.";
    if (check->recorder_error) {
        check->microphone_error = "Install the recorder to check the microphone.";
        return;
    }
    if (!voice_recorder_reap(&check->recorder, false)) {
        check->queued = true;
        return;
    }
    int64_t now = platform_monotonic_ms();
    if (now < 0 || !(check->recorder = voice_recorder_open(PLATFORM_STDERR_NULL))) {
#ifdef _WIN32
        check->microphone_error = "Could not open the default microphone. Check Windows microphone access and input settings.";
#else
        check->recorder_error = "Could not start the audio recorder.";
#endif
        return;
    }
    check->checking = true;
    check->deadline = now + VOICE_MICROPHONE_TIMEOUT_MS;
}

static void voice_microphone_poll(Voice_Microphone_Check *check) {
    if (!check->checking) {
        if (voice_recorder_reap(&check->recorder, false) && check->queued) {
            check->queued = false;
            voice_microphone_start(check);
        }
        return;
    }
    // Audio is discarded locally. Reading a complete sample confirms that the
    // same input used by dictation can deliver audio, including from a quiet mic.
    unsigned char sample[VOICE_SAMPLE_BYTES];
    ptrdiff_t bytes = voice_recorder_read(check->recorder, sample, sizeof sample - check->bytes);
    if (bytes > 0) {
        check->bytes += (size_t)bytes;
        if (check->bytes == sizeof sample) {
            check->ready = true;
            check->microphone_error = NULL;
            voice_microphone_stop(check, false);
        }
        return;
    }
    int64_t now = platform_monotonic_ms();
    if (bytes == 0 || (errno != EAGAIN && errno != EINTR) || now < 0 || now >= check->deadline)
        voice_microphone_stop(check, false);
}

static int voice_start(Voice_Capture *v, const Voice_Settings *settings) {
    v->recorder = voice_recorder_open(PLATFORM_STDERR_INHERIT);
    if (!v->recorder) return errno;
    v->settings = *settings;
    v->capture = v->recording = true;
    return 0;
}

static void voice_stop(Voice_Capture *v) {
    if (v->recording) voice_recorder_stop(v->recorder, false);
    v->recording = false;
}

static const char *voice_poll(Voice_Capture *v, Voice_Reply *reply) {
    const char *error = voice_transcription_poll(&v->request, reply);
    if (error) return error;
    if (v->capture && v->used < sizeof v->pcm) {
        ptrdiff_t size = voice_recorder_read(v->recorder, v->pcm + v->used, sizeof v->pcm - v->used);
        if (size > 0) v->used += (size_t)size;
        else if (size == 0) {
            v->capture = false;
            voice_recorder_close_output(v->recorder);
            if (v->recording) return "Microphone capture ended. Check " VOICE_RECORDER_NAME " and the default input.";
            if (v->used % VOICE_SAMPLE_BYTES) return "Microphone capture returned an incomplete sample.";
        } else if (errno != EAGAIN && errno != EINTR) return "Could not read microphone audio.";
    }
    if (!v->capture) voice_recorder_reap(&v->recorder, false);
    if (v->used && !v->request && (v->used >= VOICE_CHUNK_BYTES || !v->capture)) {
        size_t bytes = v->used >= VOICE_CHUNK_BYTES ? VOICE_CHUNK_BYTES : v->used;
        v->request = voice_transcription_start(&v->settings, v->pcm, bytes);
        if (!v->request) return "Could not set up transcription request.";
        v->used -= bytes;
        memmove(v->pcm, v->pcm + bytes, v->used);
    }
    if (v->used == sizeof v->pcm) return "Transcription cannot keep up with microphone capture.";
    return NULL;
}

#endif
