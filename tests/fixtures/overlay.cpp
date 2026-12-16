#include "module.h"
#include "size.h"

#include <cstdio>
#include <raylib.h>

extern "C" int fixture_width(int size);

static void update(float delta_seconds)
{
    static unsigned frames;
    if (delta_seconds <= 0.0f) {
        return;
    }
    int width = fixture_width(TEST_SIZE + TEST_OFFSET);
    DrawRectangle(24, 150, width, 25, GREEN);
    if (frames++ % 10 == 0) {
        std::fprintf(stderr, "Overlay width: %d\n", width);
    }
}

const ClankerModule *clanker_module(void)
{
    static const ClankerModule module = {CLANKER_ABI, update, nullptr};
    return &module;
}
