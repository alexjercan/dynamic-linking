#ifndef CLANKER_MODULE_H
#define CLANKER_MODULE_H

#include <stdint.h>

#define CLANKER_ABI 1u
#define CLANKER_ENTRY_SYMBOL "clanker_module"

struct ClankerModule {
    uint32_t abi;
    /* Called on the window thread between BeginDrawing and EndDrawing. */
    void (*update)(float delta_seconds);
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
