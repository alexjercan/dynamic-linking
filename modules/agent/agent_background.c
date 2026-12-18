#define _POSIX_C_SOURCE 200809L
#include "agent_background.h"
#include "platform.h"

#include <errno.h>
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RUN_LIMIT 4
#define HISTORY_LIMIT 16
#define OUTPUT_CAP (16 * 1024)
#define READ_CHUNK 4096
#define READ_BUDGET 4
#define EXIT_DRAIN_PASSES 16
#define MS_PER_SECOND 1000
#define KEY_COMMAND "command"
#define KEY_EXIT_CODE "exit_code"
#define KEY_ERROR "error"
#define KEY_OUTPUT "output"
#define KEY_TRUNCATED "truncated"

// A final outcome is published only after the process is reaped and output is drained.
typedef enum { RUNNING, EXITED, TERMINATED, CANCELLED, TIMED_OUT, FAILED } Outcome;
static const char *const outcomes[] = {
    [RUNNING] = "running", [EXITED] = "exited", [TERMINATED] = "terminated",
    [CANCELLED] = "cancelled", [TIMED_OUT] = "timed_out", [FAILED] = "failed",
};

struct Background_Job {
    Background_Job *next;
    Platform_Process *process;
    char *command;
    uint32_t id;
    Outcome outcome;
    int code;
    int64_t deadline;
    bool closed, exited, notified, truncated;
    unsigned exit_drain_passes;
    size_t size;
    char error[128];
    char output[OUTPUT_CAP];
};

static void output_tail(Background_Job *job, const char *bytes, size_t count) {
    if (job->size + count > sizeof job->output) {
        size_t discard = job->size + count - sizeof job->output;
        job->size -= discard;
        memmove(job->output, job->output + discard, job->size);
        job->truncated = true;
    }
    memcpy(job->output + job->size, bytes, count);
    job->size += count;
}

static void free_job(Background_Job *job) {
    if (job->process) {
        platform_process_stop(job->process, true);
        platform_process_reap(&job->process, true);
    }
    free(job->command);
    free(job);
}

static void request_stop(Background_Job *job, Outcome outcome) {
    job->outcome = outcome;
    platform_process_stop(job->process, true);
}

static void poll_job(Background_Job *job, int64_t now) {
    if (!job->process) return;
    if (!job->exited) {
        int code;
        int exited = platform_process_exit(job->process, &code);
        if (exited > 0) {
            job->exited = true;
            if (job->outcome == RUNNING) {
                job->code = code;
                job->outcome = code < 0 ? TERMINATED : EXITED;
            }
            // Do not let descendants keep running or hold the output pipe open.
            platform_process_stop(job->process, true);
        } else if (exited < 0 && errno != EINTR) {
            int error = errno;
            snprintf(job->error, sizeof job->error, "Could not inspect process: %s", strerror(error));
            job->exited = true;
            if (error == ECHILD) job->outcome = FAILED;
            else request_stop(job, FAILED);
        } else if (job->outcome == RUNNING && now >= job->deadline) {
            request_stop(job, TIMED_OUT);
        }
    }
    for (unsigned i = 0; !job->closed && i < READ_BUDGET; ++i) {
        char bytes[READ_CHUNK];
        ptrdiff_t n = platform_process_read(job->process, bytes, sizeof bytes);
        if (n > 0) {
            output_tail(job, bytes, (size_t)n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN && !job->exited) break;
        if (n < 0 && errno != EAGAIN) {
            snprintf(job->error, sizeof job->error, "Could not read output: %s", strerror(errno));
            if (job->outcome == RUNNING || job->outcome == EXITED) request_stop(job, FAILED);
        }
        platform_process_close_output(job->process);
        job->closed = true;
    }
    if (job->exited && !job->closed && ++job->exit_drain_passes >= EXIT_DRAIN_PASSES) {
        // A process that escaped the group can still hold an inherited pipe.
        platform_process_close_output(job->process);
        job->closed = true;
        job->truncated = true;
    }
    if (job->exited && job->closed) platform_process_reap(&job->process, false);
}

static const char *job_state(const Background_Job *job) {
    if (!job->process) return outcomes[job->outcome];
    switch (job->outcome) {
    case RUNNING: return outcomes[RUNNING];
    case CANCELLED: return "cancelling";
    case TIMED_OUT: return "timing_out";
    default: return "finishing";
    }
}

static void describe(const Background_Job *job, struct json_object *result, bool output) {
    json_object_object_add(result, BACKGROUND_ID_KEY, json_object_new_int64(job->id));
    json_object_object_add(result, KEY_COMMAND, json_object_new_string(job->command));
    json_object_object_add(result, BACKGROUND_STATE_KEY, json_object_new_string(job_state(job)));
    if (!job->process && job->outcome == EXITED)
        json_object_object_add(result, KEY_EXIT_CODE, json_object_new_int(job->code));
    if (job->error[0]) json_object_object_add(result, KEY_ERROR, json_object_new_string(job->error));
    if (output) {
        char *valid = g_utf8_make_valid(job->output, (gssize)job->size);
        json_object_object_add(result, KEY_OUTPUT, json_object_new_string(valid));
        g_free(valid);
        json_object_object_add(result, KEY_TRUNCATED, json_object_new_boolean(job->truncated));
    }
}

const char *background_start(Background_Pool *pool, const char *cwd, char *const *argv,
                             unsigned timeout, struct json_object *result) {
    unsigned running = 0, count = 0;
    Background_Job **evict = NULL;
    for (Background_Job **link = &pool->first; *link; link = &(*link)->next) {
        Background_Job *job = *link;
        ++count;
        if (job->process) ++running;
        else if (job->notified && !evict) evict = link;
    }
    if (running >= RUN_LIMIT) return "This agent has four running background jobs.";
    if (count >= HISTORY_LIMIT && !evict) return "This agent's background job history is full of pending completions.";
    if (pool->last_id == UINT32_MAX) return "This agent has no background job IDs left.";
    Background_Job *job = calloc(1, sizeof *job);
    if (!job) return "Could not allocate a background job.";
    job->command = strdup(argv[0]);
    if (!job->command) { free_job(job); return "Could not allocate a background job."; }
    job->id = ++pool->last_id;
    job->deadline = platform_monotonic_ms() + (int64_t)timeout * MS_PER_SECOND;
    job->process = platform_process_start((Platform_Launch){.argv = argv, .directory = cwd,
                                          .input = PLATFORM_STDIN_NULL, .error = PLATFORM_STDERR_MERGE});
    if (!job->process) {
        snprintf(job->error, sizeof job->error, "Could not start process: %s", strerror(errno));
        job->outcome = FAILED;
        job->notified = true; // Start itself reports the error and the ID.
    }
    if (count >= HISTORY_LIMIT) {
        Background_Job *old = *evict;
        *evict = old->next;
        if (old == pool->last) {
            pool->last = NULL;
            for (Background_Job *it = pool->first; it; it = it->next) pool->last = it;
        }
        free_job(old);
    }
    if (pool->last) pool->last->next = job;
    else pool->first = job;
    pool->last = job;
    describe(job, result, false);
    return NULL;
}

void background_list(const Background_Pool *pool, struct json_object *result) {
    struct json_object *items = json_object_new_array();
    for (const Background_Job *job = pool->first; job; job = job->next) {
        struct json_object *item = json_object_new_object();
        describe(job, item, false);
        json_object_array_add(items, item);
    }
    json_object_object_add(result, BACKGROUND_JOBS_KEY, items);
}

const char *background_get(Background_Pool *pool, uint32_t id, bool stop, struct json_object *result) {
    for (Background_Job *job = pool->first; job; job = job->next) {
        if (job->id != id) continue;
        if (stop && job->outcome == RUNNING) request_stop(job, CANCELLED);
        describe(job, result, !stop);
        return NULL;
    }
    return "Background job not found for this agent.";
}

void background_tick(Background_Pool *pool, int64_t now) {
    for (Background_Job *job = pool->first; job; job = job->next) poll_job(job, now);
}

bool background_notice(Background_Pool *pool, Background_Notice *notice) {
    static const char *const labels[] = {
        [EXITED] = "Exited", [TERMINATED] = "Terminated", [CANCELLED] = "Cancelled",
        [TIMED_OUT] = "Timed out", [FAILED] = "Failed",
    };
    for (Background_Job *job = pool->first; job; job = job->next) {
        if (job->process || job->notified) continue;
        bool exited = job->outcome == EXITED;
        notice->success = exited && job->code == 0;
        notice->cancelled = job->outcome == CANCELLED;
        snprintf(notice->title, sizeof notice->title, BACKGROUND_TOOL_NAME " #%" PRIu32 ": %s",
                 job->id, platform_path_name(job->command));
        if (exited && !notice->success)
            snprintf(notice->detail, sizeof notice->detail, "Exit code %d", job->code);
        else if (job->error[0]) snprintf(notice->detail, sizeof notice->detail, "%s", job->error);
        else snprintf(notice->detail, sizeof notice->detail, "%s", notice->success ? "Completed" : labels[job->outcome]);
        char exit_code[48] = {0};
        if (exited) snprintf(exit_code, sizeof exit_code, " (exit code %d)", job->code);
        snprintf(notice->prompt, sizeof notice->prompt,
                 "Clanker background job #%" PRIu32 " %s%s. Use " BACKGROUND_OUTPUT_TOOL " to read its output.",
                 job->id, outcomes[job->outcome], exit_code);
        job->notified = true;
        return true;
    }
    return false;
}

void background_free(Background_Pool *pool) {
    while (pool->first) {
        Background_Job *job = pool->first;
        pool->first = job->next;
        free_job(job);
    }
    *pool = (Background_Pool){0};
}
