#ifndef CLANKER_MODULE_H
#define CLANKER_MODULE_H

#include "command.h"

#include <stdbool.h>
#include <stdint.h>

#define CLANKER_ABI 1u
#define CLANKER_ENTRY_SYMBOL "clanker_module"

struct ClankerTargetStatus {
    const char *source;
    const char *state;
    bool active;
};

/* The snapshot and callbacks are valid only during the overlay callback. */
struct ClankerHost {
    void *context;
    const struct ClankerTargetStatus *targets;
    size_t target_count;
    /* Queues a copy to run after the frame. */
    bool (*execute)(void *context, const struct ClankerCommand *command);
};

struct ClankerModule {
    uint32_t abi;
    /* Called on the window thread between BeginDrawing and EndDrawing. */
    void (*update)(float delta_seconds);
    /* Return true while the overlay is modal. */
    bool (*overlay)(const struct ClankerHost *host);
    /* Optional trio. Failed adoption leaves the old state owned and unchanged. */
    void *(*reload_state)(uint32_t *version);
    bool (*adopt_state)(void *state, uint32_t version);
    void (*release_state)(void);
};

#ifdef __cplusplus
extern "C" {
#endif

typedef const struct ClankerModule *(*ClankerEntry)(void);
const struct ClankerModule *clanker_module(void);

#ifdef __cplusplus
}
#endif

#endif
