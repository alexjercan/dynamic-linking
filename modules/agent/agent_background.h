#ifndef CLANKER_AGENT_BACKGROUND_H
#define CLANKER_AGENT_BACKGROUND_H

#include <stdbool.h>
#include <stdint.h>
#include <json-c/json.h>

typedef struct Background_Job Background_Job;
typedef struct {
    Background_Job *first, *last;
    uint32_t last_id;
} Background_Pool;

#define BACKGROUND_ARG_LIMIT 64
#define BACKGROUND_ARG_CAP 4096
#define BACKGROUND_DEFAULT_TIMEOUT 3600
#define BACKGROUND_MAX_TIMEOUT 21600
#define BACKGROUND_ID_KEY "job_id"
#define BACKGROUND_STATE_KEY "state"
#define BACKGROUND_JOBS_KEY "jobs"
#define BACKGROUND_OUTPUT_TOOL "background_output"
#define BACKGROUND_NOTICE_CAP 256
#define BACKGROUND_TOOL_NAME "Background job"

typedef struct {
    char prompt[BACKGROUND_NOTICE_CAP];
    char title[BACKGROUND_NOTICE_CAP];
    char detail[BACKGROUND_NOTICE_CAP];
    bool success, cancelled;
} Background_Notice;

const char *background_start(Background_Pool *, const char *cwd, char *const *argv,
                             unsigned timeout, struct json_object *result);
void background_list(const Background_Pool *, struct json_object *result);
const char *background_get(Background_Pool *, uint32_t id, bool stop, struct json_object *result);
void background_tick(Background_Pool *, int64_t now);
// Consume one completion notice. Notices include metadata, never command output.
bool background_notice(Background_Pool *, Background_Notice *);
void background_free(Background_Pool *);

#endif
