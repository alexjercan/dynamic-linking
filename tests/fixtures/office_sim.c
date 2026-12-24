/* Check the Office simulation without a window: walking, places, errands, and conversations. */
#include "office_sim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            exit(EXIT_FAILURE); \
        } \
    } while (0)
#define FRAME (1.0f / 60)
#define SECONDS(count) ((int)((count) * 60))

static Agent_Summary agents[OFFICE_DESK_COUNT];
static size_t agent_count;
static Office_Sim sim;

static const Office_Worker *worker(uint32_t id) {
    const Office_Worker *found = office_sim_worker(&sim, id);
    CHECK(found);
    return found;
}

static bool seat(Office_Tile tile, size_t except) {
    size_t count;
    const Office_Spot *seats = office_map_spots(OFFICE_ZONE_DESKS, &count);
    for (size_t i = 0; i < count; ++i)
        if (i != except && seats[i].tile.x == tile.x && seats[i].tile.y == tile.y) return true;
    return false;
}

static const Office_Leaver *leaver(uint32_t id) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
        if (sim.leavers[i].stage != OFFICE_LEAVER_NONE && sim.leavers[i].worker.info.id == id) return &sim.leavers[i];
    return NULL;
}

/* Remove an agent. */
static void fire(uint32_t id) {
    size_t i = 0;
    while (i < agent_count && agents[i].id != id) ++i;
    CHECK(i < agent_count);
    for (--agent_count; i < agent_count; ++i) agents[i] = agents[i + 1];
    office_sim_sync(&sim, agents, agent_count);
}

/* Advance one frame. Nobody may jump, stand on a prop, or cross the chair of another desk. */
static void frame(void) {
    Rectangle before[OFFICE_DESK_COUNT];
    bool seated[OFFICE_DESK_COUNT];
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        before[i] = office_worker_area(&sim.workers[i]);
        seated[i] = office_worker_seated(&sim.workers[i]);
    }
    office_sim_sync(&sim, agents, agent_count);
    office_sim_update(&sim, FRAME);
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *now = &sim.workers[i];
        if (!now->info.id) continue;
        CHECK(office_map_walkable(now->tile));
        CHECK(!seat(now->tile, i));
        Rectangle area = office_worker_area(now);
        if (seated[i] || office_worker_seated(now)) continue;  // Sitting down moves the image.
        CHECK(abs((int)(area.x - before[i].x)) + abs((int)(area.y - before[i].y)) <= 5);
    }
}

/* A fired employee goes to its desk, packs, and leaves through the door, without a jump. */
static void expect_exit(uint32_t id, uint32_t desk) {
    size_t count;
    Office_Tile seat = office_map_spots(OFFICE_ZONE_DESKS, &count)[desk - 1].tile;
    CHECK(leaver(id) && leaver(id)->stage == OFFICE_LEAVER_TO_DESK);
    Office_Leaver_Stage stage = OFFICE_LEAVER_TO_DESK;
    int packed = 0;
    for (int i = 0; i < SECONDS(30) && leaver(id); ++i) {
        Rectangle before = office_worker_area(&leaver(id)->worker);
        frame();
        const Office_Leaver *now = leaver(id);
        if (!now) break;
        CHECK(now->stage == stage || now->stage == stage + 1);
        stage = now->stage;
        Rectangle area = office_worker_area(&now->worker);
        CHECK(abs((int)(area.x - before.x)) + abs((int)(area.y - before.y)) <= 5);
        if (stage == OFFICE_LEAVER_PACKS) {
            ++packed;
            CHECK(now->worker.facing == OFFICE_UP && now->worker.tile.y == seat.y && now->worker.tile.x == seat.x + 1);
        }
        if (stage == OFFICE_LEAVER_EXITS) CHECK(now->worker.tile.y < OFFICE_WALL_ROWS);
        else CHECK(office_map_walkable(now->worker.tile));
    }
    CHECK(!leaver(id) && stage == OFFICE_LEAVER_EXITS && packed >= SECONDS(1));
}

/* A new employee enters through the door, brings its box to its desk, and unpacks it, without a jump. */
static void expect_entry(uint32_t id, uint32_t desk) {
    size_t count;
    Office_Tile seat = office_map_spots(OFFICE_ZONE_DESKS, &count)[desk - 1].tile;
    CHECK(worker(id)->carrying_box && worker(id)->tile.y == OFFICE_WALL_ROWS);
    CHECK(office_worker_area(worker(id)).y < OFFICE_WALL_ROWS * OFFICE_TILE_SIZE && office_worker_alpha(worker(id)) == 0);
    int unpacked = 0;
    for (int i = 0; i < SECONDS(20) && worker(id)->carrying_box; ++i) {
        frame();
        const Office_Worker *now = worker(id);
        CHECK(!office_worker_seated(now) && !office_worker_thinking(now));
        if (now->unpack_left <= 0) continue;
        ++unpacked;
        CHECK(now->facing == OFFICE_UP && now->tile.y == seat.y && now->tile.x == seat.x + 1 && now->offset <= 0);
        CHECK(office_worker_alpha(now) == 1);
    }
    CHECK(!worker(id)->carrying_box && unpacked >= SECONDS(0.7) && unpacked <= SECONDS(1));
}

static void run(int frames) {
    while (frames-- > 0) frame();
}

static bool at(uint32_t id, Office_Place place) {
    return worker(id)->arrived && worker(id)->place == place;
}

static void expect(uint32_t id, Office_Place place, int seconds) {
    for (int i = 0; i < SECONDS(seconds) && !at(id, place); ++i) frame();
    CHECK(at(id, place));
}

static void event(Agent_Event_Kind kind, uint32_t agent, uint32_t target) {
    office_sim_event(&sim, &(Agent_Event){.kind = kind, .agent = agent, .target = target});
}

static void speak(Agent_Event_Kind kind, uint32_t agent, uint32_t target, bool direct) {
    office_sim_event(&sim, &(Agent_Event){.kind = kind, .agent = agent, .target = target, .direct = direct, .text = "Text"});
}

static bool beside(const Office_Worker *a, const Office_Worker *b) {
    return abs(a->tile.x - b->tile.x) + abs(a->tile.y - b->tile.y) == 1;
}

static void hire(uint32_t id, uint32_t desk) {
    CHECK(agent_count < OFFICE_DESK_COUNT);
    agents[agent_count++] = (Agent_Summary){.id = id, .desk = desk, .running = 1};
    office_sim_sync(&sim, agents, agent_count);
}

int main(void) {
    office_sim_sync(&sim, agents, 0);
    hire(11, 1);
    expect_entry(11, 1);
    expect(11, OFFICE_AT_LOUNGE, 15);

    // A quick reply needs no desk. The worker thinks where it stands and looks at the user.
    Office_Tile spot = worker(11)->tile;
    Office_Direction rest = worker(11)->facing;
    for (int turn = 0; turn < 3; ++turn) {
        agents[0].busy = 1;
        for (int i = 0; i < SECONDS(5); ++i) {
            frame();
            CHECK(office_worker_thinking(worker(11)) && !office_worker_walking(worker(11)));
            CHECK(worker(11)->facing == OFFICE_DOWN);
        }
        agents[0].busy = 0;
        run(SECONDS(2));
        CHECK(at(11, OFFICE_AT_LOUNGE) && !office_worker_thinking(worker(11)) && worker(11)->facing == rest);
        CHECK(worker(11)->tile.x == spot.x && worker(11)->tile.y == spot.y);
    }

    // A longer turn needs the desk. After the turn, the worker stays there for a minute.
    agents[0].busy = 1;
    run(SECONDS(5.5));
    CHECK(office_worker_thinking(worker(11)));
    run(SECONDS(1));
    CHECK(!office_worker_thinking(worker(11)) && worker(11)->place == OFFICE_AT_DESK);
    expect(11, OFFICE_AT_DESK, 15);
    CHECK(office_worker_seated(worker(11)) && worker(11)->facing == OFFICE_UP && office_worker_typing(worker(11)));
    run(SECONDS(90));
    CHECK(at(11, OFFICE_AT_DESK));
    agents[0].busy = 0;
    run(SECONDS(50));
    CHECK(at(11, OFFICE_AT_DESK) && !office_worker_typing(worker(11)));
    // A quick reply at the desk starts the minute again.
    agents[0].busy = 1;
    frame();
    CHECK(office_worker_typing(worker(11)));
    agents[0].busy = 0;
    run(SECONDS(59));
    CHECK(at(11, OFFICE_AT_DESK));
    run(SECONDS(2));
    CHECK(worker(11)->place == OFFICE_AT_LOUNGE && office_worker_walking(worker(11)));

    // A message on the way stops the worker, and it walks on after the reply.
    agents[0].busy = 1;
    run(SECONDS(1));
    CHECK(office_worker_thinking(worker(11)) && !worker(11)->arrived);
    agents[0].busy = 0;
    expect(11, OFFICE_AT_LOUNGE, 20);

    // A message in the last moment at the desk does not make the worker stand on its chair.
    event(AGENT_EVENT_WORK_TOOL, 11, 0);
    expect(11, OFFICE_AT_DESK, 15);
    while (worker(11)->desk_left > 0) frame();
    CHECK(at(11, OFFICE_AT_DESK));
    agents[0].busy = 1;
    run(SECONDS(1));
    CHECK(at(11, OFFICE_AT_DESK));
    agents[0].busy = 0;
    expect(11, OFFICE_AT_LOUNGE, 80);

    // A work tool sends the worker to its desk at once, also if the turn ends on the way.
    agents[0].busy = 1;
    frame();
    event(AGENT_EVENT_WORK_TOOL, 11, 0);
    frame();
    CHECK(worker(11)->place == OFFICE_AT_DESK);
    agents[0].busy = 0;
    expect(11, OFFICE_AT_DESK, 15);
    CHECK(office_worker_typing(worker(11)));
    agents[0].busy = 1;

    // Errands interrupt the desk, run in order, and repeated calls make one visit.
    for (int i = 0; i < 20; ++i) event(AGENT_EVENT_TODO, 11, 0);
    event(AGENT_EVENT_BACKGROUND, 11, 0);
    event(AGENT_EVENT_ATTACH_PREVIEW, 11, 0);
    CHECK(worker(11)->errand_count == 3);
    expect(11, OFFICE_AT_WHITEBOARD, 15);
    expect(11, OFFICE_AT_SERVER_RACK, 15);
    expect(11, OFFICE_AT_PRINTER, 15);
    expect(11, OFFICE_AT_DESK, 15);
    CHECK(worker(11)->errand_count == 0);

    // Too many errands: the current one and the newest ones stay.
    for (int i = 0; i < 3; ++i) {
        event(AGENT_EVENT_TODO, 11, 0);
        event(AGENT_EVENT_BACKGROUND, 11, 0);
    }
    event(AGENT_EVENT_ATTACH_PREVIEW, 11, 0);
    CHECK(worker(11)->errand_count == OFFICE_ERRAND_LIMIT && worker(11)->errands[0].place == OFFICE_AT_WHITEBOARD);
    CHECK(worker(11)->errands[OFFICE_ERRAND_LIMIT - 1].place == OFFICE_AT_PRINTER);
    expect(11, OFFICE_AT_PRINTER, 60);
    expect(11, OFFICE_AT_DESK, 15);

    // A question also belongs to the desk.
    agents[0].busy = 0;
    agents[0].waiting = 1;
    run(SECONDS(10));
    CHECK(at(11, OFFICE_AT_DESK));
    agents[0].waiting = 0;
    expect(11, OFFICE_AT_LOUNGE, 80);

    // A background job does not keep the worker at its desk. From the server rack, it goes to the lounge if it is
    // idle, and to its desk if it still has a turn.
    agents[0].background_active = 1;
    agents[0].busy = 1;
    event(AGENT_EVENT_BACKGROUND, 11, 0);
    expect(11, OFFICE_AT_SERVER_RACK, 15);
    agents[0].busy = 0;
    expect(11, OFFICE_AT_LOUNGE, 15);
    run(SECONDS(10));
    CHECK(at(11, OFFICE_AT_LOUNGE));
    agents[0].busy = 1;
    event(AGENT_EVENT_BACKGROUND, 11, 0);
    expect(11, OFFICE_AT_SERVER_RACK, 15);
    expect(11, OFFICE_AT_DESK, 15);
    agents[0].busy = 0;
    event(AGENT_EVENT_BACKGROUND, 11, 0);
    expect(11, OFFICE_AT_SERVER_RACK, 15);
    expect(11, OFFICE_AT_LOUNGE, 15);
    agents[0].background_active = 0;

    // An idle worker with a running job looks at the server rack again and again.
    agents[0].background_active = 1;
    for (int round = 0; round < 3; ++round) {
        run(SECONDS(14));
        CHECK(at(11, OFFICE_AT_LOUNGE) && office_worker_waits_for_job(worker(11)));
        expect(11, OFFICE_AT_SERVER_RACK, 10);
        CHECK(worker(11)->facing == OFFICE_UP);
        run(SECONDS(4));
        CHECK(at(11, OFFICE_AT_SERVER_RACK));
        expect(11, OFFICE_AT_LOUNGE, 10);
    }
    // The end of the job ends the walk at once.
    for (int i = 0; i < SECONDS(20) && !worker(11)->errand_count; ++i) frame();
    CHECK(worker(11)->errand_count == 1);
    agents[0].background_active = 0;
    frame();
    CHECK(!worker(11)->errand_count && worker(11)->place == OFFICE_AT_LOUNGE);
    run(SECONDS(40));
    CHECK(at(11, OFFICE_AT_LOUNGE) && !worker(11)->errand_count);
    // A prompt at the rack ends the look. A quick reply needs no desk, and the looks continue after it.
    agents[0].background_active = 1;
    expect(11, OFFICE_AT_SERVER_RACK, 25);
    agents[0].busy = 1;
    run(SECONDS(1));
    CHECK(office_worker_thinking(worker(11)) && !worker(11)->errand_count && !office_worker_waits_for_job(worker(11)));
    agents[0].busy = 0;
    expect(11, OFFICE_AT_LOUNGE, 10);
    expect(11, OFFICE_AT_SERVER_RACK, 25);
    // The agent uses a job tool at the rack: this is a new visit, and then it works at its desk.
    agents[0].busy = 1;
    event(AGENT_EVENT_BACKGROUND, 11, 0);
    run(SECONDS(1));
    CHECK(at(11, OFFICE_AT_SERVER_RACK) && worker(11)->errand_count == 1 && !worker(11)->errands[0].check);
    expect(11, OFFICE_AT_DESK, 15);
    // An idle worker stays at its desk for the rest of the minute, and then looks again. A question keeps it at the desk.
    agents[0].busy = 0;
    run(SECONDS(50));
    CHECK(at(11, OFFICE_AT_DESK) && office_worker_waits_for_job(worker(11)));
    expect(11, OFFICE_AT_SERVER_RACK, 50);
    agents[0].waiting = 1;
    expect(11, OFFICE_AT_DESK, 15);
    run(SECONDS(40));
    CHECK(at(11, OFFICE_AT_DESK));
    agents[0].waiting = 0;
    // A meeting and a break end the look, and it does not continue after them.
    for (int meeting = 0; meeting < 2; ++meeting) {
        expect(11, OFFICE_AT_SERVER_RACK, 100);
        office_sim_gather(&sim, meeting);
        CHECK(worker(11)->errand_count == 1 && worker(11)->errands[0].place == OFFICE_AT_COFFEE_TABLE);
        expect(11, OFFICE_AT_COFFEE_TABLE, 15);
        expect(11, OFFICE_AT_LOUNGE, 45);
    }
    agents[0].background_active = 0;
    frame();

    // Talk to someone who sits, and to someone who stands. The listener faces the speaker.
    hire(12, 8);
    agents[1].busy = 1;
    expect(12, OFFICE_AT_DESK, 20);
    expect(11, OFFICE_AT_LOUNGE, 20);
    event(AGENT_EVENT_PEER_MSG, 11, 12);
    expect(11, OFFICE_AT_AGENT, 20);
    CHECK(beside(worker(11), worker(12)) && at(12, OFFICE_AT_DESK) && worker(12)->facing == OFFICE_UP);
    expect(11, OFFICE_AT_LOUNGE, 20);
    event(AGENT_EVENT_PEER_MSG, 12, 11);
    expect(12, OFFICE_AT_AGENT, 20);
    frame();
    CHECK(beside(worker(11), worker(12)));
    CHECK(worker(11)->facing != worker(12)->facing);
    expect(12, OFFICE_AT_DESK, 20);

    // A message to another agent, and a reply, make a popup for seven seconds. A new one replaces it.
    snprintf(agents[1].name, sizeof agents[1].name, "Emma");
    run(SECONDS(8));
    speak(AGENT_EVENT_PEER_MSG, 11, 12, false);
    CHECK(!strcmp(worker(11)->toast.text, "-> Emma: Text") && office_worker_toast_alpha(worker(11)) == 1);
    CHECK(office_worker_toast_alpha(worker(12)) == 0);
    run(SECONDS(5));
    speak(AGENT_EVENT_REPLY, 11, 0, false);
    CHECK(!strcmp(worker(11)->toast.text, "Text"));
    run(SECONDS(6));
    CHECK(office_worker_toast_alpha(worker(11)) == 1);
    run(SECONDS(0.6));
    float alpha = office_worker_toast_alpha(worker(11));
    CHECK(alpha > 0 && alpha < 1);
    office_sim_hold_toast(&sim, 11);
    run(SECONDS(5));
    CHECK(office_worker_toast_alpha(worker(11)) == alpha);
    office_sim_hold_toast(&sim, 0);
    run(SECONDS(1));
    CHECK(office_worker_toast_alpha(worker(11)) == 0);
    // An agent with a boss is quiet, except when the user talks to it.
    agents[1].parent_id = agents[1].reporting_to = 11;
    frame();
    speak(AGENT_EVENT_REPLY, 12, 0, false);
    CHECK(office_worker_toast_alpha(worker(12)) == 0);
    speak(AGENT_EVENT_REPLY, 12, 0, true);
    CHECK(office_worker_toast_alpha(worker(12)) == 1);
    office_sim_drop_toast(&sim, 12);
    CHECK(office_worker_toast_alpha(worker(12)) == 0);
    // A temporary lead can speak as a boss while its normal boss is away.
    agents[1].reporting_to = 0;
    frame();
    speak(AGENT_EVENT_REPLY, 12, 0, false);
    CHECK(office_worker_toast_alpha(worker(12)) == 1);
    office_sim_drop_toast(&sim, 12);
    agents[1].parent_id = 0;
    expect(12, OFFICE_AT_DESK, 20);

    // Two workers that look for each other meet.
    event(AGENT_EVENT_PEER_MSG, 11, 12);
    event(AGENT_EVENT_PEER_MSG, 12, 11);
    for (int i = 0; i < SECONDS(20) && !(at(11, OFFICE_AT_AGENT) && at(12, OFFICE_AT_AGENT)); ++i) frame();
    CHECK(at(11, OFFICE_AT_AGENT) && at(12, OFFICE_AT_AGENT) && beside(worker(11), worker(12)));

    // A message to a fired agent ends. Its desk is free again, and the other one keeps its desk.
    agent_count = 1;
    run(1);
    CHECK(!office_sim_worker(&sim, 12) && !sim.workers[7].info.id && !worker(11)->errand_count);

    // Full house: a full zone lets everybody in turn by turn, and all idle workers have their own spot.
    for (uint32_t desk = 2; desk <= OFFICE_DESK_COUNT; ++desk) hire(20 + desk, desk);
    frame();
    bool printed[OFFICE_DESK_COUNT] = {0};
    for (size_t i = 0; i < agent_count; ++i) event(AGENT_EVENT_ATTACH_PREVIEW, agents[i].id, 0);
    for (int i = 0; i < SECONDS(60); ++i) {
        frame();
        size_t users = 0;
        for (size_t j = 0; j < agent_count; ++j) {
            if (!at(agents[j].id, OFFICE_AT_PRINTER)) continue;
            printed[j] = true;
            ++users;
        }
        CHECK(users <= 2);
    }
    for (size_t i = 0; i < agent_count; ++i) {
        CHECK(printed[i] && at(agents[i].id, OFFICE_AT_LOUNGE));
        for (size_t j = 0; j < i; ++j) CHECK(!(worker(agents[i].id)->tile.x == worker(agents[j].id)->tile.x &&
                                               worker(agents[i].id)->tile.y == worker(agents[j].id)->tile.y));
    }

    // Everybody waits for a job. All of them look at the rack, but never all at the same time.
    size_t looks[OFFICE_DESK_COUNT] = {0}, most = 0;
    for (size_t i = 0; i < agent_count; ++i) agents[i].background_active = 1;
    for (int i = 0; i < SECONDS(120); ++i) {
        size_t before[OFFICE_DESK_COUNT], out = 0;
        for (size_t j = 0; j < agent_count; ++j) before[j] = worker(agents[j].id)->errand_count;
        frame();
        for (size_t j = 0; j < agent_count; ++j) {
            looks[j] += !before[j] && worker(agents[j].id)->errand_count;
            out += worker(agents[j].id)->place == OFFICE_AT_SERVER_RACK;
        }
        most = out > most ? out : most;
    }
    for (size_t i = 0; i < agent_count; ++i) {
        CHECK(looks[i] >= 3);
        agents[i].background_active = 0;
    }
    CHECK(most <= 2);
    run(SECONDS(15));

    // Everybody talks to the same worker, more than there are tiles beside it at a time.
    for (size_t i = 1; i < agent_count; ++i) event(AGENT_EVENT_PEER_MSG, agents[i].id, agents[0].id);
    run(SECONDS(60));
    for (size_t i = 0; i < agent_count; ++i) CHECK(at(agents[i].id, OFFICE_AT_LOUNGE) && !worker(agents[i].id)->errand_count);

    // A coffee break is for idle workers, also for one that still sits at its desk.
    agents[0].busy = 1;
    expect(agents[0].id, OFFICE_AT_DESK, 20);
    event(AGENT_EVENT_WORK_TOOL, agents[1].id, 0);
    expect(agents[1].id, OFFICE_AT_DESK, 15);
    office_sim_gather(&sim, false);
    run(SECONDS(12));
    for (size_t i = 0; i < agent_count; ++i) {
        CHECK(at(agents[i].id, i ? OFFICE_AT_COFFEE_TABLE : OFFICE_AT_DESK));
        for (size_t j = 1; j < i; ++j) CHECK(worker(agents[i].id)->errands[0].spot != worker(agents[j].id)->errands[0].spot);
    }
    // Work ends the break of one worker. The others go back to the lounge after it.
    agents[2].busy = 1;
    expect(agents[2].id, OFFICE_AT_DESK, 15);
    run(SECONDS(40));
    for (size_t i = 3; i < agent_count; ++i) CHECK(at(agents[i].id, OFFICE_AT_LOUNGE));

    // A meeting is for everybody. An interrupted errand continues after it.
    event(AGENT_EVENT_TODO, agents[3].id, 0);
    run(1);
    office_sim_gather(&sim, true);
    bool came[OFFICE_DESK_COUNT] = {0};
    for (int i = 0; i < SECONDS(12); ++i) {
        frame();
        for (size_t j = 0; j < agent_count; ++j) came[j] = came[j] || at(agents[j].id, OFFICE_AT_COFFEE_TABLE);
    }
    for (size_t i = 0; i < agent_count; ++i) CHECK(came[i]);
    expect(agents[3].id, OFFICE_AT_WHITEBOARD, 25);
    // The ones with a turn stay until it ends, but not forever.
    CHECK(at(agents[0].id, OFFICE_AT_COFFEE_TABLE) && at(agents[2].id, OFFICE_AT_COFFEE_TABLE));
    agents[0].busy = 0;
    expect(agents[0].id, OFFICE_AT_LOUNGE, 25);
    CHECK(at(agents[2].id, OFFICE_AT_COFFEE_TABLE));
    expect(agents[2].id, OFFICE_AT_DESK, 120);
    agents[2].busy = 0;
    run(SECONDS(80));

    // A fired employee leaves the lounge. Its desk is free at once, and a new agent does not stop it.
    fire(25);
    CHECK(!office_sim_worker(&sim, 25));
    hire(35, 5);
    agents[agent_count - 1].busy = 1;
    expect_exit(25, 5);
    expect(35, OFFICE_AT_DESK, 20);
    // Work on the way in waits until the box is unpacked.
    fire(24);
    hire(34, 4);
    agents[agent_count - 1].busy = 1;
    event(AGENT_EVENT_TODO, 34, 0);
    expect_entry(34, 4);
    expect(34, OFFICE_AT_WHITEBOARD, 15);
    expect(34, OFFICE_AT_DESK, 15);
    // An employee that is fired on the way in turns around with its box.
    fire(34);
    hire(44, 4);
    run(SECONDS(1));
    fire(44);
    CHECK(leaver(44) && leaver(44)->stage == OFFICE_LEAVER_TO_DOOR);
    run(SECONDS(10));
    CHECK(!leaver(44));
    hire(54, 4);
    // It also leaves from its chair, and a new agent can have its desk in the same moment.
    fire(35);
    hire(45, 5);
    expect_exit(35, 5);
    CHECK(worker(45)->info.desk == 5);
    // More employees than places: everybody who still has a place leaves.
    for (uint32_t round = 0; round < 3; ++round) {
        for (uint32_t desk = 2; desk <= OFFICE_DESK_COUNT; ++desk) {
            for (size_t i = 0; i < agent_count; ++i) {
                if (agents[i].desk != desk) continue;
                fire(agents[i].id);
                break;
            }
            hire(100 + 10 * round + desk, desk);
        }
        run(SECONDS(1));
    }
    run(SECONDS(30));
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) CHECK(sim.leavers[i].stage == OFFICE_LEAVER_NONE);
    CHECK(agent_count == OFFICE_DESK_COUNT);

    // The point test finds the image of a worker, also above its tile when it sits.
    agents[0].busy = 1;
    expect(11, OFFICE_AT_DESK, 20);
    Rectangle area = office_worker_area(worker(11));
    CHECK(office_sim_at(&sim, (Vector2){area.x + 1, area.y + 1}) == worker(11));
    CHECK(area.y < worker(11)->tile.y * OFFICE_TILE_SIZE);
    CHECK(!office_sim_at(&sim, (Vector2){1, 1}));

    // The first agents of a session are already in the room.
    sim = (Office_Sim){0};
    office_sim_sync(&sim, agents, agent_count);
    frame();
    CHECK(at(122, OFFICE_AT_LOUNGE));
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) CHECK(!sim.workers[i].carrying_box);
    return EXIT_SUCCESS;
}
