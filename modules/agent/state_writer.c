#define _POSIX_C_SOURCE 200809L
#include "state_writer.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Write_Job {
    struct Write_Job *next;
    Platform_State *state;
    char *name, *temporary, *data; // temporary is NULL for a delete.
    size_t size;
    bool running;
} Write_Job;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER, done = PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static bool started, stopping;
static Write_Job *head;
static int failure;
static char failure_name[128];

static void free_job(Write_Job *job) {
    free(job->name);
    free(job->temporary);
    free(job->data);
    free(job);
}

static void *write_loop(void *unused) {
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!head && !stopping) pthread_cond_wait(&wake, &lock);
        if (!head) break;
        Write_Job *job = head;
        job->running = true;
        pthread_mutex_unlock(&lock);
        bool ok = job->temporary ? platform_state_replace(job->state, job->name, job->temporary, job->data, job->size)
                                 : platform_state_remove(job->state, job->name);
        int error = errno;
        pthread_mutex_lock(&lock);
        if (!ok && !failure) {
            failure = error ? error : EIO;
            snprintf(failure_name, sizeof failure_name, "%s", job->name);
        }
        head = job->next;
        free_job(job);
        pthread_cond_broadcast(&done);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

static bool start_locked(void) {
    if (started) return true;
    stopping = false;
    int error = pthread_create(&thread, NULL, write_loop, NULL);
    if (error) {
        errno = error;
        return false;
    }
    started = true;
    return true;
}

/* Newest job for this file, or NULL. */
static Write_Job *find_locked(Platform_State *state, const char *name, bool queued_only) {
    Write_Job *found = NULL;
    for (Write_Job *job = head; job; job = job->next)
        if (job->state == state && !strcmp(job->name, name) && !(queued_only && job->running)) found = job;
    return found;
}

static bool enqueue(Platform_State *state, const char *name, const char *temporary, const char *data, size_t size) {
    char *copy = temporary ? malloc(size ? size : 1) : NULL;
    char *temp_copy = temporary ? strdup(temporary) : NULL;
    Write_Job *job = NULL;
    int error = temporary && !(copy && temp_copy) ? ENOMEM : 0;
    if (copy && size) memcpy(copy, data, size);
    pthread_mutex_lock(&lock);
    if (!error && !start_locked()) error = errno;
    bool ok = !error;
    // The newest queued job for this file is after every other job for it, so replacing it keeps the order.
    Write_Job *queued = ok ? find_locked(state, name, true) : NULL;
    if (queued) {
        free(queued->data);
        free(queued->temporary);
        queued->data = copy;
        queued->temporary = temp_copy;
        queued->size = size;
        copy = temp_copy = NULL;
    } else if (ok && (job = calloc(1, sizeof *job)) && (job->name = strdup(name))) {
        *job = (Write_Job){.state = state, .name = job->name, .temporary = temp_copy, .data = copy, .size = size};
        copy = temp_copy = NULL;
        Write_Job **link = &head;
        while (*link) link = &(*link)->next;
        *link = job;
        job = NULL;
        pthread_cond_signal(&wake);
    } else if (ok) {
        ok = false;
        error = ENOMEM;
    }
    pthread_mutex_unlock(&lock);
    if (job) free_job(job);
    free(copy);
    free(temp_copy);
    if (!ok) errno = error;
    return ok;
}

bool state_writer_replace(Platform_State *state, const char *name, const char *temporary,
                          const char *data, size_t size) {
    return enqueue(state, name, temporary, data, size);
}

bool state_writer_remove(Platform_State *state, const char *name) {
    return enqueue(state, name, NULL, NULL, 0);
}

bool state_writer_read(Platform_State *state, const char *name, char **data, size_t *size, size_t limit) {
    pthread_mutex_lock(&lock);
    Write_Job *job = find_locked(state, name, false);
    if (!job) {
        pthread_mutex_unlock(&lock);
        // A job that finishes now has already renamed its file into place.
        return platform_state_read(state, name, data, size, limit);
    }
    bool ok = true;
    *data = NULL;
    *size = 0;
    if (job->temporary) {
        if (job->size > limit) {
            errno = EFBIG;
            ok = false;
        } else if ((*data = malloc(job->size + 1))) {
            memcpy(*data, job->data, job->size);
            (*data)[job->size] = '\0';
            *size = job->size;
        } else {
            errno = ENOMEM;
            ok = false;
        }
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

void state_writer_flush(Platform_State *state) {
    pthread_mutex_lock(&lock);
    for (;;) {
        bool pending = false;
        for (Write_Job *job = head; job && !pending; job = job->next) pending = job->state == state;
        if (!pending) break;
        pthread_cond_wait(&done, &lock);
    }
    pthread_mutex_unlock(&lock);
}

void state_writer_stop(void) {
    pthread_mutex_lock(&lock);
    bool join = started;
    stopping = true;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    if (join) pthread_join(thread, NULL);
    pthread_mutex_lock(&lock);
    started = false;
    pthread_mutex_unlock(&lock);
}

int state_writer_take_error(char *name, size_t capacity) {
    pthread_mutex_lock(&lock);
    int error = failure;
    if (error && capacity) snprintf(name, capacity, "%s", failure_name);
    failure = 0;
    pthread_mutex_unlock(&lock);
    return error;
}
