#include "office_cues.h"

#include <stdio.h>
#include <string.h>

/* Typing and the clock can go on all day, so they are rare. */
#define TYPE_PAUSE_SECONDS 20.0f
#define CLOCK_TICK_SECONDS 300

/* What the sounds need from an employee. */
typedef struct {
    uint32_t agent, jobs;
    bool asks, failed, waits_for_job, unpacks;
    Office_Place visit;  // The place that it uses now, or OFFICE_PLACE_COUNT.
    float toast_left;
} Desk;

static struct {
    unsigned counts[OFFICE_SFX_COUNT];
    // The windows in this frame.
    bool sent, points;
    Rectangle control;
    char error[AGENT_STATUS_CAP];
    // The windows in the last frame.
    bool knows_windows, pointed;
    Office_Cues_Windows open;
    Rectangle last_control;
    char last_error[AGENT_STATUS_CAP];
    Vector2 mouse;
    // The room in the last frame.
    bool knows_room;
    Desk desks[OFFICE_DESK_COUNT];
    Office_Leaver_Stage leavers[OFFICE_DESK_COUNT];
    int64_t clock;
    float type_pause;
} cues;

void office_cues_play(Office_Sfx sfx) {
    ++cues.counts[sfx];
    office_sfx_play(sfx);
}

const unsigned *office_cues_counts(void) {
    return cues.counts;
}

void office_cues_point(Rectangle control) {
    cues.points = true;
    cues.control = control;
}

void office_cues_send(void) {
    cues.sent = true;
}

void office_cues_error(const char *text) {
    if (text != NULL && text[0] != '\0') snprintf(cues.error, sizeof cues.error, "%s", text);
}

static bool same_area(Rectangle a, Rectangle b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

/* The most important sound of the windows in this frame, or OFFICE_SFX_COUNT. */
static Office_Sfx window_cue(Office_Cues_Windows open, Vector2 mouse, bool pressed) {
    const Office_Cues_Windows *last = &cues.open;
    if (cues.error[0] != '\0' && strcmp(cues.error, cues.last_error) != 0) return OFFICE_SFX_ui_error;
    if (cues.sent) return OFFICE_SFX_ui_send;
    // The door and the clock have their own sounds.
    if (open.folder && !last->folder) return OFFICE_SFX_door_open;
    if (open.clock && !last->clock) return OFFICE_SFX_clock_tick;
    if ((open.desk && open.desk != last->desk) || (open.bubble && open.bubble != last->bubble) || (open.prop && !last->prop))
        return OFFICE_SFX_ui_open;
    if (open.desk != last->desk || open.bubble != last->bubble || open.prop != last->prop || open.clock != last->clock ||
        open.folder != last->folder) return OFFICE_SFX_ui_close;
    if (!cues.points) return OFFICE_SFX_COUNT;
    if (pressed) return OFFICE_SFX_ui_click;
    // A control that moves below a mouse that rests makes no sound.
    bool moved = mouse.x != cues.mouse.x || mouse.y != cues.mouse.y;
    bool entered = !cues.pointed || !same_area(cues.control, cues.last_control);
    return moved && entered ? OFFICE_SFX_ui_hover : OFFICE_SFX_COUNT;
}

void office_cues_windows(Office_Cues_Windows open, Vector2 mouse, bool pressed) {
    Office_Sfx sfx = cues.knows_windows ? window_cue(open, mouse, pressed) : OFFICE_SFX_COUNT;
    if (sfx != OFFICE_SFX_COUNT) office_cues_play(sfx);
    cues.knows_windows = true;
    cues.open = open;
    cues.mouse = mouse;
    cues.pointed = cues.points;
    cues.last_control = cues.control;
    memcpy(cues.last_error, cues.error, sizeof cues.error);
    cues.points = cues.sent = false;
    cues.error[0] = '\0';
}

static Desk look(const Office_Worker *worker) {
    // An employee that waits for a job looks at the server rack again and again. That is no event.
    bool check = worker->errand_count > 0 && worker->errands[0].check;
    return (Desk){
        .agent = worker->info.id,
        .jobs = worker->info.background_active,
        .asks = worker->info.waiting != 0,
        .failed = worker->info.failed != 0,
        .waits_for_job = office_worker_waits_for_job(worker),
        .unpacks = worker->unpack_left > 0,
        .visit = worker->arrived && !check ? worker->place : OFFICE_PLACE_COUNT,
        .toast_left = worker->toast.left,
    };
}

static void compare(const Desk *last, const Desk *now) {
    if (now->asks && !last->asks) office_cues_play(OFFICE_SFX_alert_question);
    if (now->failed && !last->failed) office_cues_play(OFFICE_SFX_alert_error);
    if (now->waits_for_job && !last->waits_for_job) office_cues_play(OFFICE_SFX_alert_hourglass);
    if (now->jobs < last->jobs) office_cues_play(OFFICE_SFX_alert_job_done);
    if (now->toast_left > last->toast_left) office_cues_play(OFFICE_SFX_speech_pop);
    if (now->unpacks && !last->unpacks) office_cues_play(OFFICE_SFX_agent_unpack);
    if (now->visit == last->visit) return;
    if (now->visit == OFFICE_AT_WHITEBOARD) office_cues_play(OFFICE_SFX_whiteboard_write);
    if (now->visit == OFFICE_AT_PRINTER) office_cues_play(OFFICE_SFX_printer_print);
    if (now->visit == OFFICE_AT_SERVER_RACK) office_cues_play(OFFICE_SFX_server_beep);
}

void office_cues_room(const Office_Sim *sim, float seconds, int64_t clock) {
    bool types = false;
    clock /= CLOCK_TICK_SECONDS;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &sim->workers[i];
        Desk now = look(worker), last = cues.desks[i];
        Office_Leaver_Stage stage = sim->leavers[i].stage;
        types = types || (now.agent && office_worker_typing(worker));
        if (cues.knows_room) {
            if (now.agent != last.agent) {
                if (last.agent) office_cues_play(OFFICE_SFX_agent_fire);
                if (now.agent) office_cues_play(OFFICE_SFX_agent_hire);
                last = (Desk){.visit = OFFICE_PLACE_COUNT};
            }
            if (now.agent) compare(&last, &now);
            if (stage == OFFICE_LEAVER_EXITS && cues.leavers[i] != stage) office_cues_play(OFFICE_SFX_door_open);
        }
        cues.desks[i] = now;
        cues.leavers[i] = stage;
    }
    cues.type_pause -= seconds;
    if (types && cues.type_pause <= 0) {
        cues.type_pause = TYPE_PAUSE_SECONDS;
        if (cues.knows_room) office_cues_play(OFFICE_SFX_desk_type);
    }
    if (cues.knows_room && clock != cues.clock) office_cues_play(OFFICE_SFX_clock_tick);
    cues.clock = clock;
    cues.knows_room = true;
}

void office_cues_forget_room(void) {
    cues.knows_room = false;
}
