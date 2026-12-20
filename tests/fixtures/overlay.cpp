#include "module.h"
#include "size.h"

#include <cassert>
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

static bool overlay(const ClankerHost *host)
{
    static bool checked;
    if (checked) return false;
    checked = true;

    const char *files[] = {"unused.c", nullptr};
    const char *args[] = {"{source}", nullptr, "{output}"};
    ClankerCommand command = {};
    command.kind = CLANKER_REGISTER;
    command.registration = {files, 2, nullptr, nullptr, 0};
    assert(!host->execute(host->context, &command));

    command.kind = CLANKER_REREGISTER;
    command.registration = {files, 1, "cc", args, 3};
    assert(!host->execute(host->context, &command));

    command.kind = CLANKER_STATUS;
    assert(host->execute(host->context, &command));
    std::fprintf(stderr, "Rejected malformed overlay registrations\n");
    return false;
}

const ClankerModule *clanker_module(void)
{
    static const ClankerModule module = {CLANKER_ABI, update, overlay};
    return &module;
}
