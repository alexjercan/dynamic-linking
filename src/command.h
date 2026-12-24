#ifndef CLANKER_COMMAND_H
#define CLANKER_COMMAND_H

#include <stddef.h>

#define CLANKER_COMMAND_MAX_LENGTH 16383u

enum ClankerCommandKind {
    CLANKER_REGISTER,
    CLANKER_REREGISTER,
    CLANKER_RELOAD,
    CLANKER_UNREGISTER,
    CLANKER_STATUS,
};

struct ClankerRegistration {
    const char *const *files;
    size_t file_count;
    const char *compiler;
    const char *const *args;
    size_t arg_count;
};

struct ClankerCommand {
    enum ClankerCommandKind kind;
    union {
        struct ClankerRegistration registration;
        const char *source;
    };
};

#endif
