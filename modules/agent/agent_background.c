#define _POSIX_C_SOURCE 200809L
#include "agent_background.h"
#include "platform.h"

#include <errno.h>
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RUN_LIMIT 4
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
    Aids_String_Builder full_command;
    uint32_t id;
    Outcome outcome;
    int code;
    int64_t started, ended, deadline;
    int64_t started_at; // Unix time in seconds.
    int64_t ended_at;   // Unix time in seconds.
    int64_t settled; // Finished, and the agent knows it. Zero before that.
    bool closed, exited, notified, truncated, hidden;
    char stop_error[128];
    unsigned exit_drain_passes;
    size_t size;
    uint64_t output_revision; // Total bytes received; changes whenever output does.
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
    job->output_revision += count;
}

static void free_job(Background_Job *job) {
    if (job->process) {
        platform_process_stop(job->process, true);
        platform_process_reap(&job->process, true);
    }
    free(job->command);
    aids_string_builder_free(&job->full_command);
    free(job);
}

static bool request_stop(Background_Job *job, Outcome outcome) {
    if (!platform_process_stop(job->process, true)) {
        snprintf(job->stop_error, sizeof job->stop_error, "Could not stop background job: %s", strerror(errno));
        return false;
    }
    job->stop_error[0] = 0;
    job->outcome = outcome;
    return true;
}

static void poll_job(Background_Job *job, int64_t now) {
    if (!job->process) return;
    if (!job->exited) {
        int code;
        int exited = platform_process_exit(job->process, &code);
        if (exited > 0) {
            job->exited = true;
            job->ended = now;
            job->ended_at = time(NULL);
            if (job->outcome == RUNNING) {
                job->code = code;
                job->outcome = code < 0 ? TERMINATED : EXITED;
            }
            // Do not let descendants keep running or hold the output pipe open.
            platform_process_stop(job->process, true);
        } else if (exited < 0 && errno != EINTR) {
            int error = errno;
            snprintf(job->error, sizeof job->error, "Could not inspect process: %s", strerror(error));
            if (error == ECHILD) {
                job->exited = true;
                job->ended = now;
                job->ended_at = time(NULL);
                job->outcome = FAILED;
            } else if (!job->stop_error[0]) request_stop(job, FAILED);
        } else if (job->outcome == RUNNING && now >= job->deadline) {
            if (!request_stop(job, TIMED_OUT)) job->deadline = now + MS_PER_SECOND;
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
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if (n < 0) {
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

static char *valid_output(const Background_Job *job) {
    return g_utf8_make_valid(job->output, (gssize)job->size);
}

static void describe(const Background_Job *job, struct json_object *result, bool output) {
    json_object_object_add(result, BACKGROUND_ID_KEY, json_object_new_int64(job->id));
    json_object_object_add(result, KEY_COMMAND, json_object_new_string(job->command));
    json_object_object_add(result, BACKGROUND_STATE_KEY, json_object_new_string(job_state(job)));
    if (!job->process && job->outcome == EXITED)
        json_object_object_add(result, KEY_EXIT_CODE, json_object_new_int(job->code));
    const char *error = job->stop_error[0] ? job->stop_error : job->error;
    if (*error) json_object_object_add(result, KEY_ERROR, json_object_new_string(error));
    if (output) {
        char *valid = valid_output(job);
        json_object_object_add(result, KEY_OUTPUT, json_object_new_string(valid));
        g_free(valid);
        json_object_object_add(result, KEY_TRUNCATED, json_object_new_boolean(job->truncated));
    }
}

static bool format_command(Aids_String_Builder *dst, char *const *argv) {
    for (size_t i = 0; argv[i]; ++i) {
        const char *arg = argv[i];
        if (i && aids_string_builder_appendc(dst, ' ') != AIDS_OK) return false;
        bool quote = !*arg || strpbrk(arg, " \"'\\");
        for (const unsigned char *p = (const unsigned char *)arg; *p && !quote; ++p)
            quote = *p < ' ' || *p == 127;
        struct json_object *value = quote ? json_object_new_string(arg) : NULL;
        if (quote && !value) return false;
        const char *part = value ? json_object_to_json_string_ext(value, JSON_C_TO_STRING_NOSLASHESCAPE) : arg;
        bool ok = part && aids_string_builder_append(dst, "%s", part) == AIDS_OK;
        json_object_put(value);
        if (!ok) return false;
    }
    return aids_string_builder_appendc(dst, 0) == AIDS_OK;
}

const char *background_start(Background_Pool *pool, const char *cwd, char *const *argv,
                             unsigned timeout, struct json_object *result) {
    unsigned running = 0, count = 0;
    for (const Background_Job *job = pool->first; job; job = job->next) {
        ++count;
        if (job->process) ++running;
    }
    if (running >= RUN_LIMIT) return "This agent has four running background jobs.";
    if (count >= BACKGROUND_HISTORY_LIMIT) return "Background job history is full. Remove a finished job or wait for pending notifications.";
    if (pool->last_id == UINT32_MAX) return "This agent has no background job IDs left.";
    Background_Job *job = calloc(1, sizeof *job);
    if (!job) return "Could not allocate a background job.";
    job->command = strdup(argv[0]);
    aids_string_builder_init(&job->full_command);
    if (!job->command || !format_command(&job->full_command, argv)) {
        free_job(job);
        return "Could not allocate a background job.";
    }
    job->id = ++pool->last_id;
    job->started = platform_monotonic_ms();
    job->started_at = time(NULL);
    job->deadline = job->started + (int64_t)timeout * MS_PER_SECOND;
    job->process = platform_process_start((Platform_Launch){.argv = argv, .directory = cwd,
                                          .input = PLATFORM_STDIN_NULL, .error = PLATFORM_STDERR_MERGE});
    if (!job->process) {
        snprintf(job->error, sizeof job->error, "Could not start process: %s", strerror(errno));
        job->started = -1;
        job->started_at = 0;
        job->outcome = FAILED;
        job->notified = true; // Start itself reports the error and the ID.
    }
    if (pool->last) pool->last->next = job;
    else pool->first = job;
    pool->last = job;
    describe(job, result, false);
    return NULL;
}

void background_list(const Background_Pool *pool, struct json_object *result) {
    struct json_object *items = json_object_new_array();
    for (const Background_Job *job = background_first(pool); job; job = background_next(job)) {
        struct json_object *item = json_object_new_object();
        describe(job, item, false);
        json_object_array_add(items, item);
    }
    json_object_object_add(result, BACKGROUND_JOBS_KEY, items);
}

/* IDs are not used again, so an ID up to the last one belongs to a removed job. */
static const char *missing_job(const Background_Pool *pool, uint32_t id) {
    return id && id <= pool->last_id ? "This background job was removed. A finished job is removed after one hour." :
                                       "Background job not found for this agent.";
}

const char *background_get(Background_Pool *pool, uint32_t id, bool stop, struct json_object *result) {
    for (Background_Job *job = pool->first; job; job = job->next) {
        if (job->id != id || job->hidden) continue;
        if (stop) {
            const char *error = background_stop(pool, id);
            if (error) return error;
        }
        describe(job, result, !stop);
        return NULL;
    }
    return missing_job(pool, id);
}

const char *background_stop(Background_Pool *pool, uint32_t id) {
    for (Background_Job *job = pool->first; job; job = job->next) {
        if (job->id != id || job->hidden) continue;
        poll_job(job, platform_monotonic_ms());
        if (job->process && job->outcome == RUNNING && !request_stop(job, CANCELLED)) return job->stop_error;
        return NULL;
    }
    return missing_job(pool, id);
}

static void unlink_job(Background_Pool *pool, Background_Job *job) {
    Background_Job **link = &pool->first, *previous = NULL;
    while (*link != job) {
        previous = *link;
        link = &previous->next;
    }
    *link = job->next;
    if (pool->last == job) pool->last = previous;
    free_job(job);
}

const char *background_remove(Background_Pool *pool, uint32_t id) {
    for (Background_Job *job = pool->first; job; job = job->next) {
        if (job->id != id || job->hidden) continue;
        poll_job(job, platform_monotonic_ms());
        if (job->process) return "The background job is still running. Stop it and wait for it to finish before removing it.";
        // Removing the panel entry must not discard an undelivered chat completion.
        if (job->notified) unlink_job(pool, job);
        else job->hidden = true;
        return NULL;
    }
    return missing_job(pool, id);
}

static const Background_Job *visible_job(const Background_Job *job) {
    while (job && job->hidden) job = job->next;
    return job;
}

const Background_Job *background_first(const Background_Pool *pool) {
    return visible_job(pool ? pool->first : NULL);
}

const Background_Job *background_next(const Background_Job *job) {
    return visible_job(job->next);
}

void background_duration(char *text, size_t cap, int64_t ms) {
    if (ms < 0) { *text = 0; return; }
    int64_t seconds = ms / MS_PER_SECOND;
    if (seconds >= 3600) snprintf(text, cap, "%" PRId64 "h %02" PRId64 "m", seconds / 3600, seconds / 60 % 60);
    else if (seconds >= 60) snprintf(text, cap, "%" PRId64 "m %02" PRId64 "s", seconds / 60, seconds % 60);
    else snprintf(text, cap, "%" PRId64 ".%" PRId64 "s", seconds, ms / 100 % 10);
}

Background_Job_View background_job_view(const Background_Job *job, int64_t now) {
    Background_State state;
    if (job->process) {
        state = job->outcome == RUNNING ? BACKGROUND_RUNNING : job->outcome == CANCELLED ? BACKGROUND_STOPPING :
                job->outcome == TIMED_OUT ? BACKGROUND_TIMING_OUT : BACKGROUND_FINISHING;
    } else {
        state = job->outcome == EXITED && job->code == 0 ? BACKGROUND_DONE : job->outcome == CANCELLED ? BACKGROUND_STOPPED :
                job->outcome == TIMED_OUT ? BACKGROUND_TIMED_OUT : job->outcome == TERMINATED ? BACKGROUND_TERMINATED : BACKGROUND_FAILED;
    }
    int64_t elapsed = job->started < 0 ? -1 : (job->exited ? job->ended : now) - job->started;
    return (Background_Job_View){.id = job->id, .state = state, .command = (const char *)job->full_command.items.items,
        .error = job->stop_error[0] ? job->stop_error : job->error, .started_at = job->started_at, .ended_at = job->ended_at, .duration_ms = elapsed,
        .exit_code = job->code, .has_exit_code = !job->process && job->outcome == EXITED, .truncated = job->truncated,
        .output_revision = job->output_revision};
}

bool background_append_output(const Background_Job *job, Aids_String_Builder *dst) {
    char *valid = valid_output(job);
    bool ok = aids_string_builder_append(dst, "%s", valid) == AIDS_OK;
    g_free(valid);
    return ok;
}

void background_tick(Background_Pool *pool, int64_t now) {
    for (Background_Job *job = pool->first, *next; job; job = next) {
        next = job->next;
        poll_job(job, now);
        if (job->process || !job->notified) continue;
        if (!job->settled) job->settled = now;
        else if (now - job->settled >= BACKGROUND_RETENTION_MS) unlink_job(pool, job);
    }
}

bool background_notice(Background_Pool *pool, Background_Notice *notice) {
    static const char *const labels[] = {
        [EXITED] = "Exited", [TERMINATED] = "Terminated", [CANCELLED] = "Cancelled",
        [TIMED_OUT] = "Timed out", [FAILED] = "Failed",
    };
    for (Background_Job *job = pool->first; job; job = job->next) {
        if (job->process || job->notified) continue;
        // Only a registered job with a terminal outcome can wake the agent.
        if (!job->id || job->outcome == RUNNING) {
            job->notified = true;
            continue;
        }
        bool exited = job->outcome == EXITED;
        notice->success = exited && job->code == 0;
        notice->cancelled = job->outcome == CANCELLED;
        snprintf(notice->title, sizeof notice->title, BACKGROUND_TOOL_NAME " #%" PRIu32 ": %s",
                 job->id, platform_path_name(job->command));
        if (exited && !notice->success)
            snprintf(notice->detail, sizeof notice->detail, BACKGROUND_EXIT_DETAIL "%d", job->code);
        else if (job->error[0]) snprintf(notice->detail, sizeof notice->detail, "%s", job->error);
        else snprintf(notice->detail, sizeof notice->detail, "%s", notice->success ? "Completed" : labels[job->outcome]);
        char exit_code[48] = {0};
        if (exited) snprintf(exit_code, sizeof exit_code, " (exit code %d)", job->code);
        snprintf(notice->prompt, sizeof notice->prompt,
                 "Clanker background job #%" PRIu32 " %s%s. Use " BACKGROUND_OUTPUT_TOOL " to read its output.",
                 job->id, outcomes[job->outcome], exit_code);
        job->notified = true;
        if (job->hidden) unlink_job(pool, job);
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
