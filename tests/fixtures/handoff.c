#include "src/module.h"

#include <stdio.h>
#include <stdlib.h>

#include "state_version.h"

static unsigned *counter;

static void tick(float delta) {
    (void)delta;
    if (!counter) {
        counter = malloc(sizeof *counter);
        if (!counter) abort();
        *counter = 0;
        puts("Initialized handoff state");
    }
    ++*counter;
    if (*counter == 2 || (*counter % 30) == 0) {
        printf("State version %u advanced to %u\n", STATE_VERSION, *counter);
        fflush(stdout);
    }
}

static void *export_state(uint32_t *version) {
    *version = STATE_VERSION;
    return counter;
}

static bool adopt(void *state, uint32_t version) {
    if (version != STATE_VERSION) return false;
    counter = state;
    printf("Adopted counter %u\n", *counter);
    fflush(stdout);
    return true;
}

static void release(void) { counter = NULL; }

__attribute__((destructor)) static void unload(void) { free(counter); }

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {
        .abi = CLANKER_ABI, .update = tick, .reload_state = export_state,
        .adopt_state = adopt, .release_state = release,
    };
    return &module;
}
