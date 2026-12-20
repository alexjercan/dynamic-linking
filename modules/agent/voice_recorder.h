#ifndef CLANKER_VOICE_RECORDER_H
#define CLANKER_VOICE_RECORDER_H

#include "platform.h"
#include "voice_transcribe.h"

#ifdef _WIN32
#define VOICE_RECORDER_NAME "Windows audio"

typedef struct Voice_Recorder Voice_Recorder;
Voice_Recorder *voice_recorder_open(Platform_Stderr error);
ptrdiff_t voice_recorder_read(Voice_Recorder *recorder, void *data, size_t size);
void voice_recorder_stop(Voice_Recorder *recorder, bool force);
bool voice_recorder_reap(Voice_Recorder **recorder, bool wait);

static inline void voice_recorder_close_output(Voice_Recorder *recorder) { (void)recorder; }

static inline const char *voice_capture_unavailable(void) { return NULL; }
#else
#define VOICE_RECORDER_NAME "PipeWire"
#define VOICE_CAPTURE_COMMAND "pw-record"
#define VOICE_STRINGIFY_VALUE(x) #x
#define VOICE_STRINGIFY(x) VOICE_STRINGIFY_VALUE(x)

typedef Platform_Process Voice_Recorder;

static inline const char *voice_capture_unavailable(void) {
    return platform_executable_available(VOICE_CAPTURE_COMMAND) ? NULL :
           "Install PipeWire tools and put " VOICE_CAPTURE_COMMAND " on PATH.";
}

static inline Voice_Recorder *voice_recorder_open(Platform_Stderr error) {
    char *argv[] = {VOICE_CAPTURE_COMMAND, "--raw", "--format", "s16", "--rate", VOICE_STRINGIFY(VOICE_SAMPLE_RATE),
                    "--channels", VOICE_STRINGIFY(VOICE_CHANNELS), "-", NULL};
    return platform_process_start((Platform_Launch){.argv = argv, .input = PLATFORM_STDIN_NULL, .error = error});
}

static inline ptrdiff_t voice_recorder_read(Voice_Recorder *recorder, void *data, size_t size) {
    return platform_process_read(recorder, data, size);
}

static inline void voice_recorder_stop(Voice_Recorder *recorder, bool force) {
    platform_process_stop(recorder, force);
}

static inline void voice_recorder_close_output(Voice_Recorder *recorder) {
    platform_process_close_output(recorder);
}

static inline bool voice_recorder_reap(Voice_Recorder **recorder, bool wait) {
    return platform_process_reap(recorder, wait);
}
#endif

#endif
