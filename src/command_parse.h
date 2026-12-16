#ifndef CLANKER_COMMAND_PARSE_H
#define CLANKER_COMMAND_PARSE_H

#include "command.h"
#include "../vendor/aids.h"

#include <string.h>

#define COMMAND_SEPARATORS " \t\r"
#define COMMAND_REGISTER "register"
#define COMMAND_REREGISTER "re-register"
#define COMMAND_UNREGISTER "unregister"
#define COMMAND_RELOAD "reload"
#define COMMAND_STATUS "status"
#define COMPILER_ARGS_SEPARATOR "--"

static inline void parse_command(char *line, void (*run)(void *, const struct ClankerCommand *),
                                 void *context) {
    char *save;
    const char *verb = strtok_r(line, COMMAND_SEPARATORS, &save);
    if (verb == NULL) return;

    struct ClankerCommand command = {0};
    if (strcmp(verb, COMMAND_STATUS) == 0) {
        if (strtok_r(NULL, COMMAND_SEPARATORS, &save) != NULL) {
            aids_log(AIDS_ERROR, "Usage: %s", verb);
            return;
        }
        command.kind = CLANKER_STATUS;
    } else if (strcmp(verb, COMMAND_RELOAD) == 0 || strcmp(verb, COMMAND_UNREGISTER) == 0) {
        command.kind = strcmp(verb, COMMAND_RELOAD) == 0 ? CLANKER_RELOAD : CLANKER_UNREGISTER;
        command.source = strtok_r(NULL, COMMAND_SEPARATORS, &save);
        if (command.source == NULL || strtok_r(NULL, COMMAND_SEPARATORS, &save) != NULL) {
            aids_log(AIDS_ERROR, "Usage: %s source", verb);
            return;
        }
    } else if (strcmp(verb, COMMAND_REGISTER) == 0 || strcmp(verb, COMMAND_REREGISTER) == 0) {
        command.kind = strcmp(verb, COMMAND_REGISTER) == 0 ? CLANKER_REGISTER : CLANKER_REREGISTER;
        Aids_Array tokens;
        aids_array_init(&tokens, sizeof(const char *));
        const char *token = strtok_r(NULL, COMMAND_SEPARATORS, &save);
        while (token != NULL && strcmp(token, COMPILER_ARGS_SEPARATOR) != 0) {
            AIDS_ASSERT(aids_array_append(&tokens, &token) == AIDS_OK, "%s", aids_failure_reason());
            token = strtok_r(NULL, COMMAND_SEPARATORS, &save);
        }
        command.registration.file_count = tokens.count;
        if (token != NULL) {
            command.registration.compiler = strtok_r(NULL, COMMAND_SEPARATORS, &save);
            if (command.registration.compiler == NULL) {
                aids_log(AIDS_ERROR, "Missing compiler after %s", COMPILER_ARGS_SEPARATOR);
                aids_array_free(&tokens);
                return;
            }
            while ((token = strtok_r(NULL, COMMAND_SEPARATORS, &save)) != NULL) {
                AIDS_ASSERT(aids_array_append(&tokens, &token) == AIDS_OK, "%s", aids_failure_reason());
            }
        }
        command.registration.files = (const char *const *)tokens.items;
        command.registration.arg_count = tokens.count - command.registration.file_count;
        if (command.registration.arg_count > 0) {
            command.registration.args = command.registration.files + command.registration.file_count;
        }
        run(context, &command);
        aids_array_free(&tokens);
        return;
    } else {
        aids_log(AIDS_ERROR, "Expected %s, %s, %s, %s, or %s", COMMAND_REGISTER,
                 COMMAND_REREGISTER, COMMAND_UNREGISTER, COMMAND_RELOAD, COMMAND_STATUS);
        return;
    }
    run(context, &command);
}

#endif
