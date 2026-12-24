#define _POSIX_C_SOURCE 200809L
#include <limits.h>

#define AIDS_IMPLEMENTATION
#include "../../modules/agent/agent_background.h"
#include "../../modules/agent/platform.h"

#undef NDEBUG
#include <assert.h>
#include <string.h>

static uint32_t start(Background_Pool *pool, char *const *argv) {
    struct json_object *result = json_object_new_object();
    assert(!background_start(pool, NULL, argv, BACKGROUND_MAX_TIMEOUT, result));
    uint32_t id = (uint32_t)json_object_get_int64(json_object_object_get(result, BACKGROUND_ID_KEY));
    json_object_put(result);
    return id;
}

static const Background_Job *find(const Background_Pool *pool, uint32_t id) {
    const Background_Job *job = background_first(pool);
    while (job && background_job_view(job, 0).id != id) job = background_next(job);
    return job;
}

static void finish(Background_Pool *pool, uint32_t id, int64_t now) {
    while (background_job_view(find(pool, id), now).state <= BACKGROUND_FINISHING) {
        background_tick(pool, now);
        platform_sleep_ms(1);
    }
}

static const char *read_job(Background_Pool *pool, uint32_t id) {
    struct json_object *result = json_object_new_object();
    const char *error = background_get(pool, id, false, result);
    json_object_put(result);
    return error;
}

int main(void) {
    char *done[] = {"true", NULL}, *sleeper[] = {"sleep", "60", NULL}, *missing[] = {"./no-such-program", NULL};
    Background_Pool pool = {0};
    Background_Notice notice;
    int64_t now = platform_monotonic_ms();
    uint32_t running = start(&pool, sleeper), finished = start(&pool, done);
    finish(&pool, finished, now);

    // The agent does not know the result yet, so the time does not run.
    now += 2 * BACKGROUND_RETENTION_MS;
    background_tick(&pool, now);
    assert(find(&pool, finished));
    assert(background_notice(&pool, &notice) && notice.success);
    background_tick(&pool, now);
    background_tick(&pool, now + BACKGROUND_RETENTION_MS - 1);
    assert(find(&pool, finished) && !read_job(&pool, finished));
    now += BACKGROUND_RETENTION_MS;
    background_tick(&pool, now);
    assert(!find(&pool, finished) && find(&pool, running));
    assert(strstr(read_job(&pool, finished), "removed after one hour"));
    assert(strstr(read_job(&pool, finished + 1), "not found"));

    // A full history has space again. A job that did not start has no notice, and also leaves.
    uint32_t failed = start(&pool, missing);
    for (int i = 2; i < BACKGROUND_HISTORY_LIMIT; ++i) {
        finish(&pool, start(&pool, done), now);
        assert(background_notice(&pool, &notice));
    }
    struct json_object *result = json_object_new_object();
    assert(strstr(background_start(&pool, NULL, done, BACKGROUND_MAX_TIMEOUT, result), "history is full"));
    json_object_put(result);
    background_tick(&pool, now);
    background_tick(&pool, now + BACKGROUND_RETENTION_MS);
    assert(!find(&pool, failed) && background_first(&pool) == find(&pool, running));
    assert(!background_next(background_first(&pool)));
    assert(start(&pool, done) == failed + BACKGROUND_HISTORY_LIMIT - 1);
    background_free(&pool);
    return 0;
}
