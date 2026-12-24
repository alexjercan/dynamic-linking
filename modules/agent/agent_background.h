#ifndef CLANKER_AGENT_BACKGROUND_H
#define CLANKER_AGENT_BACKGROUND_H

#include <stdbool.h>
#include <stdint.h>
#include <json-c/json.h>
#include "../../vendor/aids.h"

typedef struct Background_Job Background_Job;
typedef struct Background_Pool {
    Background_Job *first, *last;
    uint32_t last_id;
} Background_Pool;

#define BACKGROUND_HISTORY_LIMIT 16
#define BACKGROUND_RETENTION_MS (60 * 60 * 1000) // Finished jobs leave the list after this time.
#define BACKGROUND_ARG_LIMIT 64
#define BACKGROUND_ARG_CAP 4096
#define BACKGROUND_DEFAULT_TIMEOUT 3600
#define BACKGROUND_MAX_TIMEOUT 21600
#define BACKGROUND_ID_KEY "job_id"
#define BACKGROUND_STATE_KEY "state"
#define BACKGROUND_JOBS_KEY "jobs"
#define BACKGROUND_DELETED_KEY "deleted"
#define BACKGROUND_OUTPUT_TOOL "background_output"
#define BACKGROUND_NOTICE_CAP 256
#define BACKGROUND_DURATION_CAP 32
#define BACKGROUND_TOOL_NAME "Background job"
#define BACKGROUND_EXIT_DETAIL "Exit code " // The detail of a notice, before the number.

typedef struct {
    char prompt[BACKGROUND_NOTICE_CAP];
    char title[BACKGROUND_NOTICE_CAP];
    char detail[BACKGROUND_NOTICE_CAP];
    bool success, cancelled;
} Background_Notice;

typedef enum {
    BACKGROUND_RUNNING, BACKGROUND_STOPPING, BACKGROUND_TIMING_OUT, BACKGROUND_FINISHING,
    BACKGROUND_DONE, BACKGROUND_STOPPED, BACKGROUND_TIMED_OUT, BACKGROUND_TERMINATED, BACKGROUND_FAILED,
} Background_State;

typedef struct {
    uint32_t id;
    Background_State state;
    const char *command, *error;
    int64_t started_at;  // Unix time in seconds, or zero when the process did not start.
    int64_t ended_at;    // Unix time in seconds, or zero before the process ends.
    int64_t duration_ms; // -1 when the process did not start.
    int exit_code;
    bool has_exit_code, truncated;
    uint64_t output_revision; // Changes whenever the output changes.
} Background_Job_View;

// Borrowed views are valid until the pool next changes.
const Background_Job *background_first(const Background_Pool *);
const Background_Job *background_next(const Background_Job *);
Background_Job_View background_job_view(const Background_Job *, int64_t now);
// Writes a duration as "12.3s", "5m 00s", or "1h 05m". The text is empty when the process did not start.
void background_duration(char *text, size_t cap, int64_t ms);
bool background_append_output(const Background_Job *, Aids_String_Builder *);
const char *background_remove(Background_Pool *, uint32_t id);
const char *background_stop(Background_Pool *, uint32_t id);

const char *background_start(Background_Pool *, const char *cwd, char *const *argv,
                             unsigned timeout, struct json_object *result);
void background_list(const Background_Pool *, struct json_object *result);
const char *background_get(Background_Pool *, uint32_t id, bool stop, struct json_object *result);
/* Poll the jobs. Remove each finished job BACKGROUND_RETENTION_MS after its agent received the notice. */
void background_tick(Background_Pool *, int64_t now);
// Consume one completion notice. Notices include metadata, never command output.
bool background_notice(Background_Pool *, Background_Notice *);
void background_free(Background_Pool *);

#endif
