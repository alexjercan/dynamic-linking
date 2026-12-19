#ifndef CLANKER_VOICE_CAPTURE_H
#define CLANKER_VOICE_CAPTURE_H

#include "platform.h"
#include "voice_transcribe.h"

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#define VOICE_BUFFER_CHUNKS 5
#define VOICE_CAPTURE_COMMAND "pw-record"
#define VOICE_RECORDER_NAME "PipeWire"
#define VOICE_MICROPHONE_TIMEOUT_MS 3000
#define VOICE_STRINGIFY_VALUE(x) #x
#define VOICE_STRINGIFY(x) VOICE_STRINGIFY_VALUE(x)

typedef struct {
    Platform_Process *recorder;
    Voice_Transcription *request;
    Voice_Settings settings;
    bool recording, capture;
    unsigned char pcm[VOICE_CHUNK_BYTES * VOICE_BUFFER_CHUNKS];
    size_t used;
} Voice_Capture;

typedef struct {
    Platform_Process *process;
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
    platform_process_stop(v->recorder, true);
    platform_process_reap(&v->recorder, true);
    v->capture = v->recording = false;
    v->used = 0;
}

static const char *voice_recorder_detect(void) {
    return platform_executable_available(VOICE_CAPTURE_COMMAND) ? VOICE_RECORDER_NAME : NULL;
}

static const char *voice_recorder_missing(void) {
#ifdef _WIN32
    return "Microphone recorder unavailable. " VOICE_CAPTURE_COMMAND ".exe was not found on PATH.";
#else
    return "Install PipeWire tools and put " VOICE_CAPTURE_COMMAND " on PATH.";
#endif
}

static const char *voice_capture_unavailable(void) {
    return voice_recorder_detect() ? NULL : voice_recorder_missing();
}

static Platform_Process *voice_launch_recorder(Platform_Stderr error) {
    char *argv[] = {VOICE_CAPTURE_COMMAND, "--raw", "--format", "s16", "--rate", VOICE_STRINGIFY(VOICE_SAMPLE_RATE),
                    "--channels", VOICE_STRINGIFY(VOICE_CHANNELS), "-", NULL};
    return platform_process_start((Platform_Launch){.argv = argv, .input = PLATFORM_STDIN_NULL, .error = error});
}

static void voice_microphone_stop(Voice_Microphone_Check *check, bool wait) {
    check->queued = false;
    if (check->checking) {
        platform_process_stop(check->process, true);
        platform_process_close_output(check->process);
        check->checking = false;
    }
    platform_process_reap(&check->process, wait);
}

static void voice_microphone_start(Voice_Microphone_Check *check) {
    if (check->checking) return;
    check->queued = false;
    check->recorder_name = voice_recorder_detect();
    check->recorder_error = check->recorder_name ? NULL : voice_recorder_missing();
    check->ready = false;
    check->bytes = 0;
    check->microphone_error = "Microphone not detected. Check the default audio input.";
    if (check->recorder_error) {
        check->microphone_error = "Install the recorder to check the microphone.";
        return;
    }
    if (!platform_process_reap(&check->process, false)) {
        check->queued = true;
        return;
    }
    int64_t now = platform_monotonic_ms();
    if (now < 0 || !(check->process = voice_launch_recorder(PLATFORM_STDERR_NULL))) {
        check->recorder_error = "Could not start the audio recorder.";
        return;
    }
    check->checking = true;
    check->deadline = now + VOICE_MICROPHONE_TIMEOUT_MS;
}

static void voice_microphone_poll(Voice_Microphone_Check *check) {
    if (!check->checking) {
        if (platform_process_reap(&check->process, false) && check->queued) {
            check->queued = false;
            voice_microphone_start(check);
        }
        return;
    }
    // Audio is discarded locally. Reading a complete sample confirms that the
    // same input used by dictation can deliver audio, including from a quiet mic.
    unsigned char sample[VOICE_SAMPLE_BYTES];
    ptrdiff_t bytes = platform_process_read(check->process, sample, sizeof sample - check->bytes);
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
    v->recorder = voice_launch_recorder(PLATFORM_STDERR_INHERIT);
    if (!v->recorder) return errno;
    v->settings = *settings;
    v->capture = v->recording = true;
    return 0;
}

static void voice_stop(Voice_Capture *v) {
    if (v->recording) platform_process_stop(v->recorder, false);
    v->recording = false;
}

static const char *voice_poll(Voice_Capture *v, Voice_Reply *reply) {
    const char *error = voice_transcription_poll(&v->request, reply);
    if (error) return error;
    if (v->capture && v->used < sizeof v->pcm) {
        ptrdiff_t size = platform_process_read(v->recorder, v->pcm + v->used, sizeof v->pcm - v->used);
        if (size > 0) v->used += (size_t)size;
        else if (size == 0) {
            v->capture = false;
            platform_process_close_output(v->recorder);
            if (v->recording) return "Microphone capture ended. Check PipeWire and the default input.";
            if (v->used % VOICE_SAMPLE_BYTES) return "Microphone capture returned an incomplete sample.";
        } else if (errno != EAGAIN && errno != EINTR) return "Could not read microphone audio.";
    }
    if (!v->capture) platform_process_reap(&v->recorder, false);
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
