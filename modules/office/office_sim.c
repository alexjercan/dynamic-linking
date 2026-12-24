#include "office_sim.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define WALK_SPEED 128.0f    // Room pixels per second.
/* A longer turn without a work tool also needs the desk. */
#define DESK_THINK_SECONDS 6.0f
#define DESK_IDLE_SECONDS 60.0f
/* Type at least this long, so that work which ended during the walk is visible. */
#define TYPE_SECONDS 2.5f
#define ERRAND_SECONDS 2.5f
/* An errand ends after this time if its zone stays full or the other agent keeps walking. */
#define ERRAND_TIMEOUT 30.0f
/* An agent that waits for a job looks at the server rack again and again. Each desk has its own
 * pause, so that the employees do not walk together. */
#define CHECK_PAUSE_SECONDS 15.0f
#define CHECK_PAUSE_STEP 0.7f
#define CHECK_SECONDS 4.5f
/* At the coffee table. In a meeting, the time starts after the turn of the agent. */
#define BREAK_SECONDS 30.0f
#define MEETING_SECONDS 10.0f
/* A long turn in a meeting continues at the desk. */
#define GATHER_TIMEOUT 120.0f
#define PACK_SECONDS 1.5f
#define UNPACK_SECONDS 0.8f
/* A fired employee disappears after this time, also if it did not reach the door. */
#define LEAVE_TIMEOUT 60.0f
#define TOAST_SECONDS 7.0f
#define TOAST_FADE_SECONDS 0.8f
/* After a stall, continue from the same place instead of jumping across the room. */
#define STEP_LIMIT 0.1f
/* A seated employee moves up to reach the keyboard. */
#define SEATED_RISE 10

_Static_assert(OFFICE_DESK_COUNT == AGENT_OFFICE_DESKS, "Every agent needs a desk");

typedef bool Tile_Set[OFFICE_ROWS][OFFICE_COLUMNS];

static const Office_Tile steps[OFFICE_DIRECTION_COUNT] = {
    [OFFICE_DOWN] = {0, 1}, [OFFICE_LEFT] = {-1, 0}, [OFFICE_RIGHT] = {1, 0}, [OFFICE_UP] = {0, -1},
};

static const Office_Zone place_zones[OFFICE_PLACE_COUNT] = {
    [OFFICE_AT_DESK] = OFFICE_ZONE_DESKS,
    [OFFICE_AT_LOUNGE] = OFFICE_ZONE_LOUNGE,
    [OFFICE_AT_WHITEBOARD] = OFFICE_ZONE_WHITEBOARD,
    [OFFICE_AT_SERVER_RACK] = OFFICE_ZONE_SERVER_RACK,
    [OFFICE_AT_PRINTER] = OFFICE_ZONE_PRINTER,
    [OFFICE_AT_COFFEE_TABLE] = OFFICE_ZONE_COFFEE_TABLE,
};

static bool same_tile(Office_Tile a, Office_Tile b) {
    return a.x == b.x && a.y == b.y;
}

static Office_Tile step_from(Office_Tile tile, Office_Direction direction) {
    return (Office_Tile){tile.x + steps[direction].x, tile.y + steps[direction].y};
}

static bool is_seat(Office_Tile tile) {
    size_t count;
    const Office_Spot *seats = office_map_spots(OFFICE_ZONE_DESKS, &count);
    for (size_t i = 0; i < count; ++i)
        if (same_tile(seats[i].tile, tile)) return true;
    return false;
}

static Office_Worker *find_worker(Office_Sim *sim, uint32_t agent) {
    for (size_t i = 0; agent && i < OFFICE_DESK_COUNT; ++i)
        if (sim->workers[i].info.id == agent) return &sim->workers[i];
    return NULL;
}

const Office_Worker *office_sim_worker(const Office_Sim *sim, uint32_t agent) {
    return find_worker((Office_Sim *)sim, agent);
}

/* Has a turn that does not need the desk yet. An errand can still interrupt it. */
static bool only_thinks(const Office_Worker *worker) {
    return worker->info.busy && !worker->info.waiting && worker->desk_left <= 0;
}

bool office_worker_waits_for_job(const Office_Worker *worker) {
    return worker->info.background_active && !worker->info.busy && !worker->info.waiting && !worker->info.failed;
}

/* Quick replies need no desk. Work, long turns, and questions do. */
static void update_desk_need(Office_Worker *worker, float seconds) {
    worker->think_seconds = worker->info.busy ? worker->think_seconds + seconds : 0;
    bool belongs = worker->desk_left > 0 || worker->place == OFFICE_AT_DESK;
    if (worker->info.waiting || (worker->info.busy && (belongs || worker->think_seconds >= DESK_THINK_SECONDS)))
        worker->desk_left = DESK_IDLE_SECONDS;
}

/* Find the first step of a shortest path to a goal. The start is not a goal. */
static bool find_step(Office_Tile start, Office_Direction facing, Tile_Set goals, Office_Direction *first) {
    Tile_Set seen = {0};
    Office_Direction origin[OFFICE_ROWS][OFFICE_COLUMNS];
    Office_Tile queue[OFFICE_ROWS * OFFICE_COLUMNS];
    size_t head = 0, tail = 0;
    seen[start.y][start.x] = true;
    queue[tail++] = start;
    while (head < tail) {
        Office_Tile tile = queue[head++];
        bool at_start = same_tile(tile, start);
        for (int i = 0; i < OFFICE_DIRECTION_COUNT; ++i) {
            // Try the current direction first, so that equal paths have few turns.
            Office_Direction direction = (Office_Direction)((facing + i) % OFFICE_DIRECTION_COUNT);
            Office_Tile next = step_from(tile, direction);
            if (!office_map_walkable(next) || seen[next.y][next.x]) continue;
            bool goal = goals[next.y][next.x];
            if (!goal && is_seat(next)) continue;  // Do not walk through chairs.
            seen[next.y][next.x] = true;
            origin[next.y][next.x] = at_start ? direction : origin[tile.y][tile.x];
            if (goal) {
                *first = origin[next.y][next.x];
                return true;
            }
            queue[tail++] = next;
        }
    }
    return false;
}

/* Start to walk to the next tile. */
static bool step_toward(Office_Worker *worker, Tile_Set goals) {
    Office_Direction direction;
    if (!find_step(worker->tile, worker->facing, goals, &direction)) return false;
    worker->facing = direction;
    worker->tile = step_from(worker->tile, direction);
    worker->offset = OFFICE_TILE_SIZE;
    return true;
}

static void face(Office_Worker *worker, Office_Tile target) {
    int x = target.x - worker->tile.x, y = target.y - worker->tile.y;
    if (x || y) worker->facing = x < 0 ? OFFICE_LEFT : x > 0 ? OFFICE_RIGHT : y < 0 ? OFFICE_UP : OFFICE_DOWN;
}

/* Tiles beside the other worker where nobody else stands. */
static void talk_goals(const Office_Sim *sim, const Office_Worker *worker, const Office_Worker *target, Tile_Set goals) {
    for (Office_Direction direction = 0; direction < OFFICE_DIRECTION_COUNT; ++direction) {
        Office_Tile tile = step_from(target->tile, direction);
        bool free = office_map_walkable(tile) && !is_seat(tile);
        for (size_t i = 0; free && i < OFFICE_DESK_COUNT; ++i) {
            const Office_Worker *other = &sim->workers[i];
            free = !other->info.id || other->info.away || other == worker || !other->arrived || !same_tile(other->tile, tile);
        }
        if (free) goals[tile.y][tile.x] = true;
    }
}

static int claim_spot(const Office_Sim *sim, Office_Place place) {
    size_t count;
    office_map_spots(place_zones[place], &count);
    for (int spot = 0; spot < (int)count; ++spot) {
        bool taken = false;
        for (size_t i = 0; !taken && i < OFFICE_DESK_COUNT; ++i) {
            const Office_Worker *other = &sim->workers[i];
            taken = other->errand_count && other->errands[0].place == place && other->errands[0].spot == spot;
        }
        if (!taken) return spot;
    }
    return -1;
}

static void end_errand(Office_Worker *worker) {
    --worker->errand_count;
    memmove(&worker->errands[0], &worker->errands[1], worker->errand_count * sizeof worker->errands[0]);
    worker->arrived = false;
}

static void set_place(Office_Worker *worker, Office_Place place) {
    if (worker->place != place) worker->arrived = false;
    worker->place = place;
}

/* The worker has no more reason for this errand. */
static bool errand_over(const Office_Sim *sim, const Office_Worker *worker, const Office_Errand *errand) {
    bool table = errand->place == OFFICE_AT_COFFEE_TABLE;
    if (errand->left <= 0 || errand->age >= (table ? GATHER_TIMEOUT : ERRAND_TIMEOUT)) return true;
    if (errand->check) return !office_worker_waits_for_job(worker);
    if (table) return !errand->meeting && (worker->info.busy || worker->info.waiting);
    return errand->place == OFFICE_AT_AGENT && !find_worker((Office_Sim *)sim, errand->target);
}

static void choose_place(Office_Sim *sim, Office_Worker *worker, float seconds) {
    if (worker->carrying_box) return;  // Errands wait until the box is unpacked.
    while (worker->errand_count) {
        Office_Errand *errand = &worker->errands[0];
        errand->age += seconds;
        if (!errand_over(sim, worker, errand)) {
            if (errand->place != OFFICE_AT_AGENT && errand->spot < 0) errand->spot = claim_spot(sim, errand->place);
            if (errand->place != OFFICE_AT_AGENT && errand->spot < 0) break;  // The zone is full. Wait at the usual place.
            set_place(worker, errand->place);
            return;
        }
        // From an errand, a worker with a turn goes to its desk, and an idle one goes to the lounge.
        // A look at a job does not count, so that a quick reply needs no desk.
        if (worker->place == errand->place && !errand->check) worker->desk_left = worker->info.busy ? DESK_IDLE_SECONDS : 0;
        end_errand(worker);
        seconds = 0;
    }
    set_place(worker, worker->desk_left > 0 ? OFFICE_AT_DESK : OFFICE_AT_LOUNGE);
}

/* Go to the server rack from time to time while a job runs. */
static void plan_check(Office_Worker *worker, float seconds) {
    if (!office_worker_waits_for_job(worker)) {
        worker->check_pause = CHECK_PAUSE_SECONDS + (worker->info.desk - 1) * CHECK_PAUSE_STEP;
        return;
    }
    if (worker->errand_count || worker->place != OFFICE_AT_LOUNGE || !worker->arrived) return;
    worker->check_pause -= seconds;
    if (worker->check_pause > 0) return;
    worker->check_pause = CHECK_PAUSE_SECONDS + (worker->info.desk - 1) * CHECK_PAUSE_STEP;
    worker->errands[worker->errand_count++] =
        (Office_Errand){.place = OFFICE_AT_SERVER_RACK, .spot = -1, .left = CHECK_SECONDS, .check = true};
}

/* The worker that talks to this one now, or NULL. */
static const Office_Worker *speaker_of(const Office_Sim *sim, const Office_Worker *worker) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *other = &sim->workers[i];
        if (other->info.id && !other->info.away && other->arrived && other->place == OFFICE_AT_AGENT &&
            other->errands[0].target == worker->info.id) return other;
    }
    return NULL;
}

static Office_Spot entrance(size_t index) {
    size_t count;
    const Office_Spot *spots = office_map_spots(OFFICE_ZONE_ENTRANCE, &count);
    return spots[index % count];
}

/* Beside the chair, so that a fired employee does not block the next one. */
static Office_Tile packing_tile(uint32_t desk) {
    size_t count;
    return step_from(office_map_spots(OFFICE_ZONE_DESKS, &count)[desk - 1].tile, OFFICE_RIGHT);
}

/* A standing worker uses its place, waits, or starts to walk to the next tile. */
static void decide(Office_Sim *sim, Office_Worker *worker) {
    const Office_Worker *speaker = speaker_of(sim, worker);
    if (office_worker_thinking(worker)) {
        if (speaker) face(worker, speaker->tile);
        else worker->facing = OFFICE_DOWN;  // Look at the user.
        return;
    }
    if (worker->arrived) {
        size_t count;
        if (speaker && worker->place != OFFICE_AT_DESK) face(worker, speaker->tile);
        else if (worker->place == OFFICE_AT_LOUNGE)
            worker->facing = office_map_spots(OFFICE_ZONE_LOUNGE, &count)[worker->info.desk - 1].facing;
        return;
    }
    Tile_Set goals = {0};
    const Office_Worker *target = NULL;
    Office_Spot spot = {0};
    if (worker->carrying_box) {
        spot = (Office_Spot){.tile = packing_tile(worker->info.desk), .facing = OFFICE_UP};
        goals[spot.tile.y][spot.tile.x] = true;
    } else if (worker->place == OFFICE_AT_AGENT) {
        target = find_worker(sim, worker->errands[0].target);
        talk_goals(sim, worker, target, goals);
    } else {
        size_t count;
        const Office_Spot *spots = office_map_spots(place_zones[worker->place], &count);
        bool own = worker->place == OFFICE_AT_DESK || worker->place == OFFICE_AT_LOUNGE;
        spot = spots[own ? worker->info.desk - 1 : (uint32_t)worker->errands[0].spot];
        goals[spot.tile.y][spot.tile.x] = true;
    }
    if (goals[worker->tile.y][worker->tile.x]) {
        if (worker->carrying_box) worker->unpack_left = UNPACK_SECONDS;
        else worker->arrived = true;
        if (target) face(worker, target->tile);
        else worker->facing = spot.facing;
        return;
    }
    if (speaker) {
        face(worker, speaker->tile);  // Listen before walking on.
        return;
    }
    step_toward(worker, goals);
}

/* The agent is gone, but its employee is still in the room. */
static void dismiss(Office_Sim *sim, const Office_Worker *worker) {
    Office_Leaver *slot = &sim->leavers[0];
    // Without a free place, the one who left first disappears.
    for (size_t i = 0; i < OFFICE_DESK_COUNT && slot->stage != OFFICE_LEAVER_NONE; ++i) {
        Office_Leaver *other = &sim->leavers[i];
        if (other->stage == OFFICE_LEAVER_NONE || other->age > slot->age) slot = other;
    }
    *slot = (Office_Leaver){
        .worker = {.info = worker->info, .tile = worker->tile, .facing = worker->facing, .offset = worker->offset,
                   .place = OFFICE_AT_LOUNGE},
        .stage = worker->carrying_box ? OFFICE_LEAVER_TO_DOOR : OFFICE_LEAVER_TO_DESK,
    };
}

/* A standing leaver starts to walk to the next tile, or starts its next stage. Returns true if it walks. */
static bool decide_leaver(Office_Leaver *leaver) {
    Office_Worker *worker = &leaver->worker;
    if (leaver->stage == OFFICE_LEAVER_EXITS) {
        *leaver = (Office_Leaver){0};
        return false;
    }
    bool to_door = leaver->stage == OFFICE_LEAVER_TO_DOOR;
    Office_Tile goal = to_door ? entrance(worker->info.desk - 1).tile : packing_tile(worker->info.desk);
    if (!same_tile(worker->tile, goal)) {
        Tile_Set goals = {0};
        goals[goal.y][goal.x] = true;
        return step_toward(worker, goals);
    }
    worker->facing = OFFICE_UP;
    if (!to_door) {
        leaver->stage = OFFICE_LEAVER_PACKS;
        leaver->pack_left = PACK_SECONDS;
        return false;
    }
    // The door is in the wall, where nobody else can walk.
    leaver->stage = OFFICE_LEAVER_EXITS;
    worker->tile = step_from(worker->tile, OFFICE_UP);
    worker->offset = OFFICE_TILE_SIZE;
    return true;
}

static void update_leaver(Office_Leaver *leaver, float seconds) {
    leaver->age += seconds;
    if (leaver->age > LEAVE_TIMEOUT) {
        *leaver = (Office_Leaver){0};
        return;
    }
    if (leaver->stage == OFFICE_LEAVER_PACKS) {
        leaver->pack_left -= seconds;
        if (leaver->pack_left > 0) return;
        leaver->stage = OFFICE_LEAVER_TO_DOOR;
    }
    for (float distance = WALK_SPEED * seconds; distance > 0;) {
        if (leaver->worker.offset <= 0 && !decide_leaver(leaver)) break;
        float walked = fminf(distance, leaver->worker.offset);
        leaver->worker.offset -= walked;
        distance -= walked;
    }
}

void office_sim_update(Office_Sim *sim, float seconds) {
    if (seconds > STEP_LIMIT) seconds = STEP_LIMIT;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
        if (sim->leavers[i].stage != OFFICE_LEAVER_NONE) update_leaver(&sim->leavers[i], seconds);
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        Office_Worker *worker = &sim->workers[i];
        if (!worker->info.id) continue;
        if (!worker->toast.held) worker->toast.left = fmaxf(0, worker->toast.left - seconds);
        if (worker->info.away) continue;
        update_desk_need(worker, seconds);
        if (worker->unpack_left > 0) {
            worker->unpack_left = fmaxf(0, worker->unpack_left - seconds);
            if (worker->unpack_left > 0) continue;
            worker->carrying_box = false;
        }
        plan_check(worker, seconds);
        choose_place(sim, worker, seconds);
        for (float distance = WALK_SPEED * seconds; distance > 0;) {
            if (worker->offset <= 0) decide(sim, worker);
            if (worker->offset <= 0) break;
            float walked = fminf(distance, worker->offset);
            worker->offset -= walked;
            distance -= walked;
        }
        if (worker->offset <= 0) decide(sim, worker);
        if (!worker->arrived) continue;
        if (worker->errand_count && worker->place == worker->errands[0].place) {
            if (!(worker->errands[0].meeting && worker->info.busy)) worker->errands[0].left -= seconds;
        }
        else if (worker->place == OFFICE_AT_DESK && !worker->info.busy && !worker->info.waiting)
            worker->desk_left = fmaxf(0, worker->desk_left - seconds);
    }
}

void office_sim_sync(Office_Sim *sim, const Agent_Summary *agents, size_t count) {
    bool present[OFFICE_DESK_COUNT] = {0};
    for (size_t i = 0; i < count; ++i) {
        size_t index = agents[i].desk - 1;
        Office_Worker *worker = &sim->workers[index];
        present[index] = true;
        if (worker->info.id != agents[i].id) {
            if (worker->info.id && !worker->info.away) dismiss(sim, worker);
            size_t spots;
            Office_Spot start = entrance(index);
            if (sim->opened) {
                // The first step leads from the door in the wall to the entrance.
                *worker = (Office_Worker){.tile = start.tile, .facing = OFFICE_DOWN, .offset = OFFICE_TILE_SIZE,
                                          .place = OFFICE_AT_DESK, .carrying_box = true};
            } else {
                start = office_map_spots(OFFICE_ZONE_LOUNGE, &spots)[index];
                *worker = (Office_Worker){.tile = start.tile, .facing = start.facing, .place = OFFICE_AT_LOUNGE};
            }
        }
        if (agents[i].away && (!worker->info.away || !worker->info.id)) {
            size_t spots;
            Office_Spot seat = office_map_spots(OFFICE_ZONE_DESKS, &spots)[index];
            *worker = (Office_Worker){.tile = seat.tile, .facing = seat.facing, .place = OFFICE_AT_DESK};
        }
        worker->info = agents[i];
    }
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        if (present[i] || !sim->workers[i].info.id) continue;
        if (!sim->workers[i].info.away) dismiss(sim, &sim->workers[i]);
        sim->workers[i] = (Office_Worker){0};
    }
    sim->opened = true;
}

void office_sim_gather(Office_Sim *sim, bool meeting) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        Office_Worker *worker = &sim->workers[i];
        if (!worker->info.id || worker->info.away || (!meeting && (worker->info.busy || worker->info.waiting))) continue;
        Office_Errand *first = &worker->errands[0];
        if (worker->errand_count && first->check) end_errand(worker);
        int spot = -1;
        if (worker->errand_count && first->place == OFFICE_AT_COFFEE_TABLE) {
            spot = first->spot;  // Stay there for the next meeting.
        } else {
            // The interrupted errand continues later, or the newest one is lost if there are too many.
            first->spot = -1;
            if (worker->errand_count < OFFICE_ERRAND_LIMIT) ++worker->errand_count;
            memmove(&worker->errands[1], first, (worker->errand_count - 1) * sizeof *first);
        }
        *first = (Office_Errand){.place = OFFICE_AT_COFFEE_TABLE, .spot = spot, .meeting = meeting,
                                 .left = meeting ? MEETING_SECONDS : BREAK_SECONDS};
        if (!meeting) worker->desk_left = 0;
    }
}

static void say(Office_Worker *worker, const char *recipient, const char *text) {
    Office_Toast *toast = &worker->toast;
    int used = recipient ? snprintf(toast->text, sizeof toast->text, OFFICE_TOAST_RECIPIENT, recipient) : 0;
    snprintf(toast->text + used, sizeof toast->text - (size_t)used, "%s", text);
    toast->left = TOAST_SECONDS;
}

void office_sim_hold_toast(Office_Sim *sim, uint32_t agent) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
        sim->workers[i].toast.held = agent && sim->workers[i].info.id == agent;
}

void office_sim_drop_toast(Office_Sim *sim, uint32_t agent) {
    Office_Worker *worker = agent ? find_worker(sim, agent) : NULL;
    if (worker) worker->toast = (Office_Toast){0};
}

float office_worker_toast_alpha(const Office_Worker *worker) {
    return fminf(1, worker->toast.left / TOAST_FADE_SECONDS);
}

void office_sim_event(Office_Sim *sim, const Agent_Event *event) {
    Office_Worker *worker = find_worker(sim, event->agent);
    if (!worker) return;
    if (event->kind == AGENT_EVENT_AWAY || event->kind == AGENT_EVENT_LEAD || event->kind == AGENT_EVENT_RETURNED) {
        say(worker, NULL, event->text);
        return;
    }
    if (worker->info.away) return;
    Office_Errand errand = {.target = event->target, .spot = -1, .left = ERRAND_SECONDS};
    switch (event->kind) {
    case AGENT_EVENT_TODO: errand.place = OFFICE_AT_WHITEBOARD; break;
    case AGENT_EVENT_PEER_MSG: {
        const Office_Worker *recipient = find_worker(sim, event->target);
        if (recipient) say(worker, recipient->info.name, event->text);
        errand.place = OFFICE_AT_AGENT;
        break;
    }
    case AGENT_EVENT_BACKGROUND: errand.place = OFFICE_AT_SERVER_RACK; break;
    case AGENT_EVENT_ATTACH_PREVIEW: errand.place = OFFICE_AT_PRINTER; break;
    case AGENT_EVENT_WORK_TOOL:
        worker->desk_left = DESK_IDLE_SECONDS;
        return;
    case AGENT_EVENT_REPLY:
        // The work that the agents give each other would make too many popups.
        if (event->direct || !worker->info.reporting_to) say(worker, NULL, event->text);
        return;
    case AGENT_EVENT_AWAY:
    case AGENT_EVENT_LEAD:
    case AGENT_EVENT_RETURNED:
    case AGENT_EVENT_ASK_USER:
        return;  // The summary shows how long the question is open.
    }
    Office_Errand *last = worker->errand_count ? &worker->errands[worker->errand_count - 1] : NULL;
    if (last && !last->check && last->place == errand.place && last->target == errand.target) {
        last->left = ERRAND_SECONDS;  // Many calls in a row make one visit.
        return;
    }
    if (worker->errand_count == OFFICE_ERRAND_LIMIT) {
        // Keep the current visit and the newest ones.
        --worker->errand_count;
        memmove(&worker->errands[1], &worker->errands[2], (worker->errand_count - 1) * sizeof errand);
    }
    worker->errands[worker->errand_count++] = errand;
}

bool office_worker_walking(const Office_Worker *worker) {
    return worker->offset > 0;
}

bool office_worker_thinking(const Office_Worker *worker) {
    return only_thinks(worker) && worker->place == OFFICE_AT_LOUNGE && !office_worker_walking(worker);
}

bool office_worker_typing(const Office_Worker *worker) {
    return office_worker_seated(worker) && !worker->info.waiting &&
           (worker->info.busy || worker->desk_left > DESK_IDLE_SECONDS - TYPE_SECONDS);
}

float office_worker_alpha(const Office_Worker *worker) {
    bool enters = worker->carrying_box && same_tile(worker->tile, entrance(worker->info.desk - 1).tile);
    return enters ? 1 - worker->offset / OFFICE_TILE_SIZE : 1;
}

float office_leaver_alpha(const Office_Leaver *leaver) {
    return leaver->stage == OFFICE_LEAVER_EXITS ? leaver->worker.offset / OFFICE_TILE_SIZE : 1;
}

bool office_worker_seated(const Office_Worker *worker) {
    return !worker->info.away && worker->arrived && worker->place == OFFICE_AT_DESK;
}

Rectangle office_worker_area(const Office_Worker *worker) {
    // Whole pixels keep the art sharp.
    int offset = (int)ceilf(worker->offset);
    return (Rectangle){
        worker->tile.x * OFFICE_TILE_SIZE - steps[worker->facing].x * offset,
        worker->tile.y * OFFICE_TILE_SIZE - steps[worker->facing].y * offset -
            (office_worker_seated(worker) ? SEATED_RISE : 0),
        OFFICE_TILE_SIZE, OFFICE_TILE_SIZE,
    };
}

const Office_Worker *office_sim_at(const Office_Sim *sim, Vector2 room) {
    const Office_Worker *front = NULL;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &sim->workers[i];
        if (worker->info.id && !worker->info.away && CheckCollisionPointRec(room, office_worker_area(worker)) &&
            (!front || office_worker_area(worker).y >= office_worker_area(front).y)) front = worker;
    }
    return front;
}
