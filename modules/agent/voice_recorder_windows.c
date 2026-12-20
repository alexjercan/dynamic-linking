#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmeapi.h>

#include "voice_recorder.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum {
    INPUT_BUFFERS = 8,
    INPUT_BUFFER_MS = 100,
    BYTES_PER_SECOND = VOICE_SAMPLE_RATE * VOICE_CHANNELS * VOICE_SAMPLE_BYTES,
    INPUT_BUFFER_BYTES = BYTES_PER_SECOND * INPUT_BUFFER_MS / 1000,
};

struct Voice_Recorder {
    HWAVEIN device;
    WAVEHDR buffers[INPUT_BUFFERS];
    char samples[INPUT_BUFFERS][INPUT_BUFFER_BYTES];
    size_t next, offset, drained;
    bool stopped;
    int error;
};

static int input_error(MMRESULT result) {
    switch (result) {
    case MMSYSERR_BADDEVICEID:
    case MMSYSERR_NODRIVER: return ENODEV;
    case MMSYSERR_ALLOCATED: return EBUSY;
    case MMSYSERR_NOMEM: return ENOMEM;
    case WAVERR_BADFORMAT: return ENOTSUP;
    default: return EIO;
    }
}

Voice_Recorder *voice_recorder_open(Platform_Stderr error) {
    (void)error;
    Voice_Recorder *recorder = calloc(1, sizeof *recorder);
    if (!recorder) return NULL;
    const WAVEFORMATEX format = {
        .wFormatTag = WAVE_FORMAT_PCM,
        .nChannels = VOICE_CHANNELS,
        .nSamplesPerSec = VOICE_SAMPLE_RATE,
        .nAvgBytesPerSec = BYTES_PER_SECOND,
        .nBlockAlign = VOICE_CHANNELS * VOICE_SAMPLE_BYTES,
        .wBitsPerSample = VOICE_SAMPLE_BYTES * CHAR_BIT,
    };
    MMRESULT result = waveInOpen(&recorder->device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL);
    if (result != MMSYSERR_NOERROR) {
        free(recorder);
        errno = input_error(result);
        return NULL;
    }
    for (size_t i = 0; i < INPUT_BUFFERS && result == MMSYSERR_NOERROR; ++i) {
        WAVEHDR *buffer = &recorder->buffers[i];
        buffer->lpData = recorder->samples[i];
        buffer->dwBufferLength = sizeof recorder->samples[i];
        result = waveInPrepareHeader(recorder->device, buffer, sizeof *buffer);
        if (result == MMSYSERR_NOERROR) result = waveInAddBuffer(recorder->device, buffer, sizeof *buffer);
    }
    if (result == MMSYSERR_NOERROR) result = waveInStart(recorder->device);
    if (result == MMSYSERR_NOERROR) return recorder;
    voice_recorder_reap(&recorder, true);
    errno = input_error(result);
    return NULL;
}

ptrdiff_t voice_recorder_read(Voice_Recorder *recorder, void *data, size_t size) {
    if (recorder->error) { errno = recorder->error; return -1; }
    while (recorder->drained < INPUT_BUFFERS) {
        WAVEHDR *buffer = &recorder->buffers[recorder->next];
        // The driver sets WHDR_DONE after writing the captured bytes.
        if (!(*(volatile DWORD *)&buffer->dwFlags & WHDR_DONE)) break;
        MemoryBarrier();
        size_t bytes = buffer->dwBytesRecorded - recorder->offset;
        if (bytes > size) bytes = size;
        memcpy(data, buffer->lpData + recorder->offset, bytes);
        recorder->offset += bytes;
        if (recorder->offset == buffer->dwBytesRecorded) {
            recorder->offset = 0;
            recorder->next = (recorder->next + 1) % INPUT_BUFFERS;
            if (recorder->stopped) ++recorder->drained;
            else {
                buffer->dwBytesRecorded = 0;
                MMRESULT result = waveInAddBuffer(recorder->device, buffer, sizeof *buffer);
                if (result != MMSYSERR_NOERROR) { errno = input_error(result); return -1; }
            }
        }
        if (bytes) return (ptrdiff_t)bytes;
        if (!recorder->stopped) break;
    }
    if (recorder->stopped) return 0;
    errno = EAGAIN;
    return -1;
}

void voice_recorder_stop(Voice_Recorder *recorder, bool force) {
    if (!recorder || recorder->stopped) return;
    if (!force) waveInStop(recorder->device);
    MMRESULT result = waveInReset(recorder->device);
    recorder->stopped = true;
    if (result != MMSYSERR_NOERROR) recorder->error = input_error(result);
}

bool voice_recorder_reap(Voice_Recorder **recorder, bool wait) {
    (void)wait;
    Voice_Recorder *input = *recorder;
    if (!input) return true;
    voice_recorder_stop(input, true);
    if (input->error) waveInReset(input->device);
    for (size_t i = 0; i < INPUT_BUFFERS; ++i) {
        WAVEHDR *buffer = &input->buffers[i];
        if (buffer->dwFlags & WHDR_PREPARED) waveInUnprepareHeader(input->device, buffer, sizeof *buffer);
    }
    // Keep the buffers alive if the driver has not released them.
    if (waveInClose(input->device) != MMSYSERR_NOERROR) return false;
    free(input);
    *recorder = NULL;
    return true;
}
