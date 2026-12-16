#include "module.h"

static void update(float delta_seconds) {
    (void)delta_seconds;
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {CLANKER_ABI, update};
    return &module;
}
