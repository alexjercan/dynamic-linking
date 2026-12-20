#ifndef CLANKER_COMMAND_PARSE_H
#define CLANKER_COMMAND_PARSE_H

#include "command.h"
#include "../vendor/aids.h"

#include <string.h>

#define COMMAND_SEPARATOR ' '
#define COMMAND_OTHER_SEPARATORS "\t\r"
#define COMMAND_REGISTER "register"
#define COMMAND_REREGISTER "re-register"
#define COMMAND_UNREGISTER "unregister"
#define COMMAND_RELOAD "reload"
#define COMMAND_STATUS "status"
#define COMPILER_ARGS_SEPARATOR "--"

static inline const char *next_command_token(Aids_String_Slice *rest) {
    Aids_String_Slice token;
    while (aids_string_slice_tokenize(rest, COMMAND_SEPARATOR, &token)) {
        if (!token.len) continue;
        token.str[token.len] = '\0';
        return (const char *)token.str;
    }
    return NULL;
}

static inline void parse_command_tokens(Aids_String_Slice rest,
                                        void (*run)(void *, const struct ClankerCommand *), void *context) {
    const char *verb = next_command_token(&rest);
    if (verb == NULL) return;

    struct ClankerCommand command = {0};
    if (strcmp(verb, COMMAND_STATUS) == 0) {
        if (next_command_token(&rest) != NULL) {
            aids_log(AIDS_ERROR, "Usage: %s", verb);
            return;
        }
        command.kind = CLANKER_STATUS;
    } else if (strcmp(verb, COMMAND_RELOAD) == 0 || strcmp(verb, COMMAND_UNREGISTER) == 0) {
        command.kind = strcmp(verb, COMMAND_RELOAD) == 0 ? CLANKER_RELOAD : CLANKER_UNREGISTER;
        command.source = next_command_token(&rest);
        if (command.source == NULL || next_command_token(&rest) != NULL) {
            aids_log(AIDS_ERROR, "Usage: %s source", verb);
            return;
        }
    } else if (strcmp(verb, COMMAND_REGISTER) == 0 || strcmp(verb, COMMAND_REREGISTER) == 0) {
        command.kind = strcmp(verb, COMMAND_REGISTER) == 0 ? CLANKER_REGISTER : CLANKER_REREGISTER;
        Aids_Array tokens;
        aids_array_init(&tokens, sizeof(const char *));
        const char *token = next_command_token(&rest);
        while (token != NULL && strcmp(token, COMPILER_ARGS_SEPARATOR) != 0) {
            AIDS_ASSERT(aids_array_append(&tokens, &token) == AIDS_OK, "%s", aids_failure_reason());
            token = next_command_token(&rest);
        }
        command.registration.file_count = tokens.count;
        if (token != NULL) {
            command.registration.compiler = next_command_token(&rest);
            if (command.registration.compiler == NULL) {
                aids_log(AIDS_ERROR, "Missing compiler after %s", COMPILER_ARGS_SEPARATOR);
                aids_array_free(&tokens);
                return;
            }
            while ((token = next_command_token(&rest)) != NULL) {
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

static inline void parse_command(const char *line, void (*run)(void *, const struct ClankerCommand *),
                                 void *context) {
    Aids_String_Slice input = aids_string_slice_from_cstr(line);
    if (!input.len) return;
    char *copy;
    if (aids_string_slice_to_cstr(&input, &copy) != AIDS_OK) {
        aids_log(AIDS_ERROR, "Could not copy command: %s", aids_failure_reason());
        return;
    }
    // Keep the command strings valid for the duration of the callback.
    for (char *separator = strpbrk(copy, COMMAND_OTHER_SEPARATORS); separator;
         separator = strpbrk(separator + 1, COMMAND_OTHER_SEPARATORS))
        *separator = COMMAND_SEPARATOR;
    parse_command_tokens(aids_string_slice_from_parts((unsigned char *)copy, input.len), run, context);
    AIDS_FREE(copy);
}

#endif
