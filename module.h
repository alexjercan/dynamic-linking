#ifndef CLANKER_MODULE_H
#define CLANKER_MODULE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CLANKER_ABI 2u
#define CLANKER_COMMAND_MAX_LENGTH 4095u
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
    bool picker_open;
    /* Commands run after the frame. True means queued, not executed. */
    bool (*submit_command)(void *context, const char *line);
    void (*open_picker)(void *context);
    /* Pause regular module updates next frame. Renew while editing. */
    void (*capture_input)(void *context);
};

struct ClankerModule {
    uint32_t abi;
    /* Called on the window thread between BeginDrawing and EndDrawing. */
    void (*update)(float delta_seconds);
    /* Optional final draw pass, above normal modules. */
    void (*overlay)(const struct ClankerHost *host);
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
