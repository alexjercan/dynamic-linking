#ifndef CLANKER_VOICE_CAPTURE_H
#define CLANKER_VOICE_CAPTURE_H

#include "voice_transcribe.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define VOICE_BUFFER_CHUNKS 5
#define VOICE_STRINGIFY_VALUE(x) #x
#define VOICE_STRINGIFY(x) VOICE_STRINGIFY_VALUE(x)

extern char **environ;

typedef struct {
    int capture;
    pid_t recorder;
    Voice_Transcription *request;
    bool recording;
    unsigned char pcm[VOICE_CHUNK_BYTES * VOICE_BUFFER_CHUNKS];
    size_t used;
} Voice_Capture;

static bool voice_active(const Voice_Capture *v) {
    return v->capture >= 0 || v->request || v->recorder > 0 || v->used > 0;
}

static void voice_close(int *fd) {
    if (*fd >= 0) close(*fd);
    *fd = -1;
}

static void voice_reap(pid_t *pid, bool terminate) {
    if (*pid <= 0) return;
    if (terminate) kill(*pid, SIGKILL);
    pid_t result;
    do { result = waitpid(*pid, NULL, terminate ? 0 : WNOHANG); }
    while (result < 0 && errno == EINTR);
    if (result > 0 || (result < 0 && errno == ECHILD)) *pid = 0;
}

static void voice_cancel(Voice_Capture *v) {
    voice_close(&v->capture);
    voice_transcription_cancel(&v->request);
    voice_reap(&v->recorder, true);
    v->recording = false;
    v->used = 0;
}

static int voice_start(Voice_Capture *v) {
    char *argv[] = {VOICE_CAPTURE_COMMAND, "--raw", "--format", "s16", "--rate", VOICE_STRINGIFY(VOICE_SAMPLE_RATE),
                    "--channels", VOICE_STRINGIFY(VOICE_CHANNELS), "-", NULL};
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) < 0) return errno;
    int result = 0;
    if (fcntl(sockets[0], F_SETFL, O_NONBLOCK) < 0) result = errno;
    posix_spawn_file_actions_t actions;
    if (!result) result = posix_spawn_file_actions_init(&actions);
    if (!result) {
        result = posix_spawn_file_actions_adddup2(&actions, sockets[1], STDOUT_FILENO);
        if (!result) result = posix_spawnp(&v->recorder, argv[0], &actions, NULL, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(sockets[1]);
    if (result) close(sockets[0]);
    else {
        v->capture = sockets[0];
        v->recording = true;
    }
    return result;
}

static void voice_stop(Voice_Capture *v) {
    if (v->recording && v->recorder > 0) kill(v->recorder, SIGTERM);
    v->recording = false;
}

static const char *voice_poll(Voice_Capture *v, Voice_Reply *reply) {
    const char *error = voice_transcription_poll(&v->request, reply);
    if (error) return error;
    if (v->capture >= 0 && v->used < sizeof v->pcm) {
        ssize_t size = recv(v->capture, v->pcm + v->used, sizeof v->pcm - v->used, 0);
        if (size > 0) v->used += (size_t)size;
        else if (size == 0) {
            voice_close(&v->capture);
            if (v->recording) return "Microphone capture ended. Check PipeWire and the default input.";
            if (v->used % VOICE_SAMPLE_BYTES) return "Microphone capture returned an incomplete sample.";
        } else if (errno != EAGAIN && errno != EINTR) return "Could not read microphone audio.";
    }
    voice_reap(&v->recorder, false);
    if (v->used && !v->request && (v->used >= VOICE_CHUNK_BYTES || v->capture < 0)) {
        size_t bytes = v->used >= VOICE_CHUNK_BYTES ? VOICE_CHUNK_BYTES : v->used;
        v->request = voice_transcription_start(v->pcm, bytes);
        if (!v->request) return "Could not set up transcription request.";
        v->used -= bytes;
        memmove(v->pcm, v->pcm + bytes, v->used);
    }
    if (v->used == sizeof v->pcm) return "Transcription cannot keep up with microphone capture.";
    return NULL;
}

#endif
