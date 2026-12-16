#include "module.h"

#include <raylib.h>
#include <stdbool.h>

#define TEST_WIDTH 720
#define TEST_HEIGHT 400

static void update(float delta_seconds) {
    (void)delta_seconds;
    static bool requested, reported;
    if (!requested) {
        requested = true;
        SetWindowSize(TEST_WIDTH, TEST_HEIGHT);
    }
    if (!reported && GetScreenWidth() == TEST_WIDTH && GetScreenHeight() == TEST_HEIGHT) {
        reported = true;
        TraceLog(LOG_INFO, "Test window resized");
    }
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {.abi = CLANKER_ABI, .update = update};
    return &module;
}
