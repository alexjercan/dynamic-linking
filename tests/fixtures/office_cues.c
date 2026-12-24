/* Check which sound each event of the windows and the room makes. */
#include "../../modules/office/office_cues.c"

#include <stdlib.h>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            exit(EXIT_FAILURE); \
        } \
    } while (0)
#define FRAME 0.05f

static unsigned played[OFFICE_SFX_COUNT], total;
static Office_Sim sim;
static int64_t now = 1000 * CLOCK_TICK_SECONDS;
static Vector2 mouse;

bool office_sfx_play(Office_Sfx sfx) {
    ++played[sfx];
    ++total;
    return true;
}

/* The sounds since the last check are exactly this one, or none with OFFICE_SFX_COUNT. */
static bool only(Office_Sfx sfx) {
    bool ok = sfx == OFFICE_SFX_COUNT ? total == 0 : total == 1 && played[sfx] == 1;
    if (!ok)
        for (size_t i = 0; i < OFFICE_SFX_COUNT; ++i)
            if (played[i]) fprintf(stderr, "cue %zu: %u\n", i, played[i]);
    memset(played, 0, sizeof played);
    total = 0;
    return ok;
}

static bool room(Office_Sfx sfx) {
    office_cues_room(&sim, FRAME, now);
    bool ok = only(sfx);
    office_cues_room(&sim, FRAME, now);  // The same state again is no event.
    return ok && only(OFFICE_SFX_COUNT);
}

static bool windows(Office_Cues_Windows open, bool pressed, Office_Sfx sfx) {
    office_cues_windows(open, mouse, pressed);
    return only(sfx);
}

static void test_windows(void) {
    const Office_Cues_Windows none = {0}, desk = {.desk = 2};
    const Rectangle first = {0, 0, 10, 10}, second = {20, 0, 10, 10};
    CHECK(windows(desk, false, OFFICE_SFX_COUNT));  // Open before the start.
    CHECK(windows(none, false, OFFICE_SFX_ui_close));
    CHECK(windows(none, true, OFFICE_SFX_COUNT));  // A click on nothing.

    // Hover: once for each control, and only if the mouse moved.
    office_cues_point(first);
    CHECK(windows(none, false, OFFICE_SFX_COUNT));
    CHECK(windows(none, false, OFFICE_SFX_COUNT));
    ++mouse.x;
    office_cues_point(first);
    CHECK(windows(none, false, OFFICE_SFX_ui_hover));
    ++mouse.x;
    office_cues_point(first);
    CHECK(windows(none, false, OFFICE_SFX_COUNT));
    ++mouse.x;
    office_cues_point(second);
    CHECK(windows(none, false, OFFICE_SFX_ui_hover));
    office_cues_point(second);
    CHECK(windows(none, true, OFFICE_SFX_ui_click));

    // One sound in a frame, the most important one.
    office_cues_point(second);
    CHECK(windows(desk, true, OFFICE_SFX_ui_open));
    CHECK(windows((Office_Cues_Windows){.desk = 3}, false, OFFICE_SFX_ui_open));
    CHECK(windows((Office_Cues_Windows){.bubble = 7}, true, OFFICE_SFX_ui_open));
    CHECK(windows((Office_Cues_Windows){.clock = true}, true, OFFICE_SFX_clock_tick));
    CHECK(windows((Office_Cues_Windows){.folder = true}, true, OFFICE_SFX_door_open));
    CHECK(windows((Office_Cues_Windows){.prop = true}, true, OFFICE_SFX_ui_open));
    CHECK(windows(none, true, OFFICE_SFX_ui_close));
    office_cues_point(second);
    office_cues_send();
    CHECK(windows(none, true, OFFICE_SFX_ui_send));
    CHECK(windows(none, false, OFFICE_SFX_COUNT));

    // An error sounds when it appears, not while it stays.
    office_cues_send();
    office_cues_error("Bad");
    office_cues_error(NULL);
    CHECK(windows(none, true, OFFICE_SFX_ui_error));
    office_cues_error("Bad");
    CHECK(windows(none, false, OFFICE_SFX_COUNT));
    office_cues_error("Worse");
    CHECK(windows(none, false, OFFICE_SFX_ui_error));
    office_cues_error("");
    CHECK(windows(none, false, OFFICE_SFX_COUNT));
    office_cues_error("Worse");
    CHECK(windows(none, false, OFFICE_SFX_ui_error));
}

static void test_room(void) {
    Office_Worker *worker = &sim.workers[1];
    *worker = (Office_Worker){.info = {.id = 5, .desk = 2, .waiting = 1, .failed = 1, .background_active = 1},
                              .place = OFFICE_AT_WHITEBOARD, .arrived = true, .toast.left = 3};
    CHECK(room(OFFICE_SFX_COUNT));  // It was there before the start.
    *worker = (Office_Worker){.info = {.id = 5, .desk = 2}, .place = OFFICE_AT_LOUNGE, .arrived = true};
    CHECK(room(OFFICE_SFX_alert_job_done));

    worker->info.waiting = 1;
    CHECK(room(OFFICE_SFX_alert_question));
    worker->info.waiting = 0;
    CHECK(room(OFFICE_SFX_COUNT));
    worker->info.failed = 1;
    CHECK(room(OFFICE_SFX_alert_error));
    worker->info.failed = 0;
    worker->info.background_active = 2;
    CHECK(room(OFFICE_SFX_alert_hourglass));
    worker->info.background_active = 1;
    CHECK(room(OFFICE_SFX_alert_job_done));
    worker->info.background_active = 0;
    CHECK(room(OFFICE_SFX_alert_job_done));

    worker->toast.left = 7;
    CHECK(room(OFFICE_SFX_speech_pop));
    worker->toast.left = 4;
    CHECK(room(OFFICE_SFX_COUNT));
    worker->toast.left = 7;  // The next text.
    CHECK(room(OFFICE_SFX_speech_pop));
    worker->toast.left = 0;

    static const struct { Office_Place place; Office_Sfx sfx; } visits[] = {
        {OFFICE_AT_WHITEBOARD, OFFICE_SFX_whiteboard_write},
        {OFFICE_AT_PRINTER, OFFICE_SFX_printer_print},
        {OFFICE_AT_SERVER_RACK, OFFICE_SFX_server_beep},
        {OFFICE_AT_COFFEE_TABLE, OFFICE_SFX_COUNT},
        {OFFICE_AT_AGENT, OFFICE_SFX_COUNT},
    };
    for (size_t i = 0; i < sizeof visits / sizeof *visits; ++i) {
        worker->place = visits[i].place;
        worker->arrived = false;
        CHECK(room(OFFICE_SFX_COUNT));  // On the way.
        worker->arrived = true;
        CHECK(room(visits[i].sfx));
    }
    worker->arrived = false;
    CHECK(room(OFFICE_SFX_COUNT));
    worker->errands[0] = (Office_Errand){.place = OFFICE_AT_SERVER_RACK, .check = true};
    worker->errand_count = 1;
    worker->place = OFFICE_AT_SERVER_RACK;
    worker->arrived = true;
    CHECK(room(OFFICE_SFX_COUNT));  // Only a look at a running job.
    worker->errand_count = 0;
    worker->place = OFFICE_AT_LOUNGE;
    CHECK(room(OFFICE_SFX_COUNT));

    // Typing is rare, also if somebody starts again.
    worker->place = OFFICE_AT_DESK;
    worker->info.busy = 1;
    CHECK(room(OFFICE_SFX_desk_type));
    unsigned typed = 0;
    for (float seconds = 0; seconds < 3.5f * TYPE_PAUSE_SECONDS; seconds += FRAME) {
        worker->arrived = !worker->arrived;
        office_cues_room(&sim, FRAME, now);
        typed = played[OFFICE_SFX_desk_type];
    }
    CHECK(typed == 3 && total == 3);
    memset(played, 0, sizeof played);
    total = 0;
    worker->info.busy = 0;
    worker->place = OFFICE_AT_LOUNGE;

    now += CLOCK_TICK_SECONDS - 1;
    CHECK(room(OFFICE_SFX_COUNT));
    ++now;
    CHECK(room(OFFICE_SFX_clock_tick));
}

static void test_team(void) {
    Office_Worker *worker = &sim.workers[3];
    *worker = (Office_Worker){.info = {.id = 8, .desk = 4}, .place = OFFICE_AT_DESK, .carrying_box = true};
    CHECK(room(OFFICE_SFX_agent_hire));
    worker->unpack_left = 0.8f;
    CHECK(room(OFFICE_SFX_agent_unpack));
    worker->unpack_left = 0;
    worker->carrying_box = false;
    CHECK(room(OFFICE_SFX_COUNT));
    worker->info.background_active = 1;
    CHECK(room(OFFICE_SFX_alert_hourglass));

    sim.leavers[0] = (Office_Leaver){.worker = *worker, .stage = OFFICE_LEAVER_TO_DESK};
    *worker = (Office_Worker){0};
    CHECK(room(OFFICE_SFX_agent_fire));  // Its job ends too, but that is not a result.
    sim.leavers[0].stage = OFFICE_LEAVER_TO_DOOR;
    CHECK(room(OFFICE_SFX_COUNT));
    sim.leavers[0].stage = OFFICE_LEAVER_EXITS;
    CHECK(room(OFFICE_SFX_door_open));
    sim.leavers[0] = (Office_Leaver){0};
    CHECK(room(OFFICE_SFX_COUNT));

    // Another office has other employees, and they are there already.
    office_cues_forget_room();
    sim = (Office_Sim){0};
    sim.workers[0] = (Office_Worker){.info = {.id = 1, .desk = 1, .failed = 1}, .place = OFFICE_AT_LOUNGE, .arrived = true};
    CHECK(room(OFFICE_SFX_COUNT));
}

int main(void) {
    test_windows();
    test_room();
    test_team();
    office_cues_play(OFFICE_SFX_water_glug);
    CHECK(only(OFFICE_SFX_water_glug) && office_cues_counts()[OFFICE_SFX_water_glug] == 1);
    return 0;
}
