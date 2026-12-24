/* Test-only mailbox and state log. The loader still runs the real Office module and its reload hooks. */
#define clanker_module office_module
#include "../../modules/office/office.c"
#undef clanker_module

#include "agent_mailbox.h"

#define SIM_REPLY "build/office-sim.json"
#define SIM_REPLY_TEMP SIM_REPLY ".tmp"
#define TEST_SPEED 4 // The rules have their own test at normal speed.

static void write_sim(void) {
    static const char *const places[OFFICE_PLACE_COUNT] = {
        [OFFICE_AT_DESK] = "desk", [OFFICE_AT_LOUNGE] = "lounge", [OFFICE_AT_WHITEBOARD] = "whiteboard",
        [OFFICE_AT_SERVER_RACK] = "server", [OFFICE_AT_PRINTER] = "printer", [OFFICE_AT_AGENT] = "agent",
    };
    FILE *output = fopen(SIM_REPLY_TEMP, "w");
    if (!output) { test_error("Could not open the simulation log"); return; }
    fprintf(output, "{\"elapsed\":%f,\"workers\":[", state->elapsed);
    const char *separator = "";
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &state->sim.workers[i];
        if (!worker->info.id) continue;
        Rectangle area = office_worker_area(worker);
        fprintf(output, "%s{\"id\":%u,\"desk\":%zu,\"x\":%d,\"y\":%d,\"place\":\"%s\",\"arrived\":%s,\"walking\":%s,"
                "\"waiting\":%u,\"failed\":%u,\"running\":%u,\"target\":%u}",
                separator, worker->info.id, i + 1, (int)area.x, (int)area.y, places[worker->place],
                worker->arrived ? "true" : "false", office_worker_walking(worker) ? "true" : "false",
                worker->info.waiting, worker->info.failed, worker->info.running,
                worker->errand_count ? worker->errands[0].target : 0);
        separator = ",";
    }
    fputs("]}\n", output);
    if (fclose(output) != 0 || rename(SIM_REPLY_TEMP, SIM_REPLY) != 0) test_error("Could not publish the simulation log");
}

static void test_update(float delta_seconds) {
    office_module()->update(delta_seconds * TEST_SPEED);
    if (!state) return;
    pump_test_request(state->spaces);
    write_sim();
}

const struct ClankerModule *clanker_module(void) {
    static struct ClankerModule module;
    module = *office_module();
    module.update = test_update;
    return &module;
}
