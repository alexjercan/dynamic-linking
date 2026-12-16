#include "module.h"

#include <raylib.h>

static void update(float delta_seconds)
{
    DrawText("Hello from Clanker's module!", 24, 48, 28, DARKBLUE);
    DrawText(TextFormat("Frame time: %.1f ms", delta_seconds * 1000.0),
             24, 104, 24, BLACK);
}

const struct ClankerModule *clanker_module(void)
{
    static const struct ClankerModule module = {CLANKER_ABI, update};
    return &module;
}
