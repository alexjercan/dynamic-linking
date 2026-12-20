#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmeapi.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../../modules/agent/voice_recorder.h"

static bool available, opened, running;
static WAVEHDR *queued[32];
static size_t queued_count;
static HWAVEIN device(void) { return (HWAVEIN)&opened; }

static MMRESULT capture_open(LPHWAVEIN out, UINT id, LPCWAVEFORMATEX format,
                              DWORD_PTR callback, DWORD_PTR instance, DWORD flags) {
    assert(!opened && id == WAVE_MAPPER && !callback && !instance && flags == CALLBACK_NULL);
    assert(format->wFormatTag == WAVE_FORMAT_PCM && format->nChannels == 1 &&
           format->nSamplesPerSec == 16000 && format->wBitsPerSample == 16);
    if (!available) return MMSYSERR_NODRIVER;
    opened = true;
    *out = device();
    return MMSYSERR_NOERROR;
}

static MMRESULT capture_prepare(HWAVEIN input, LPWAVEHDR buffer, UINT size) {
    assert(input == device() && size == sizeof *buffer && buffer->dwBufferLength >= 4);
    buffer->dwFlags = WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

static MMRESULT capture_enqueue(HWAVEIN input, LPWAVEHDR buffer, UINT size) {
    assert(input == device() && size == sizeof *buffer && queued_count < sizeof queued / sizeof *queued);
    assert((buffer->dwFlags & WHDR_PREPARED) && !buffer->dwBytesRecorded);
    buffer->dwFlags = WHDR_PREPARED | WHDR_INQUEUE;
    queued[queued_count++] = buffer;
    return MMSYSERR_NOERROR;
}

static MMRESULT capture_start(HWAVEIN input) {
    assert(input == device() && queued_count > 1);
    running = true;
    return MMSYSERR_NOERROR;
}

static void capture_complete(const char *samples, size_t count) {
    assert(queued_count > 0);
    WAVEHDR *buffer = queued[0];
    --queued_count;
    memmove(queued, queued + 1, queued_count * sizeof *queued);
    assert(count <= buffer->dwBufferLength);
    memcpy(buffer->lpData, samples, count);
    buffer->dwBytesRecorded = (DWORD)count;
    buffer->dwFlags = WHDR_PREPARED | WHDR_DONE;
}

static MMRESULT capture_stop(HWAVEIN input) {
    assert(input == device() && running);
    capture_complete("ef", 2);
    return MMSYSERR_NOERROR;
}

static MMRESULT capture_reset(HWAVEIN input) {
    assert(input == device() && opened);
    while (queued_count) capture_complete("", 0);
    running = false;
    return MMSYSERR_NOERROR;
}

static MMRESULT capture_unprepare(HWAVEIN input, LPWAVEHDR buffer, UINT size) {
    assert(input == device() && size == sizeof *buffer && !running && !(buffer->dwFlags & WHDR_INQUEUE));
    buffer->dwFlags &= ~WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

static MMRESULT capture_close(HWAVEIN input) {
    assert(input == device() && opened && !running && !queued_count);
    opened = false;
    return MMSYSERR_NOERROR;
}

#define waveInOpen capture_open
#define waveInPrepareHeader capture_prepare
#define waveInAddBuffer capture_enqueue
#define waveInStart capture_start
#define waveInStop capture_stop
#define waveInReset capture_reset
#define waveInUnprepareHeader capture_unprepare
#define waveInClose capture_close
#include "../../modules/agent/voice_recorder_windows.c"

int main(void) {
    assert(!voice_capture_unavailable());
    assert(!voice_recorder_open(PLATFORM_STDERR_NULL) && errno == ENODEV && !opened);

    available = true;
    Voice_Recorder *input = voice_recorder_open(PLATFORM_STDERR_NULL);
    assert(input && running);
    char bytes[8];
    assert(voice_recorder_read(input, bytes, sizeof bytes) == -1 && errno == EAGAIN);
    capture_complete("abcd", 4);
    assert(voice_recorder_read(input, bytes, 2) == 2);
    assert(voice_recorder_read(input, bytes + 2, sizeof bytes - 2) == 2);
    assert(!memcmp(bytes, "abcd", 4));
    voice_recorder_stop(input, false);
    assert(voice_recorder_read(input, bytes, sizeof bytes) == 2 && !memcmp(bytes, "ef", 2));
    assert(voice_recorder_read(input, bytes, sizeof bytes) == 0);
    assert(voice_recorder_reap(&input, false) && !input && !opened);

    input = voice_recorder_open(PLATFORM_STDERR_NULL);
    assert(input && running);
    voice_recorder_stop(input, true);
    assert(voice_recorder_reap(&input, true) && !input && !opened);
    puts("PASS: Windows PCM format, missing device, nonblocking reads, final audio, and cancellation");
}
