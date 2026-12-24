#ifndef CLANKER_AGENT_TEXT_H
#define CLANKER_AGENT_TEXT_H

#include "../../vendor/aids.h"

#include <stdbool.h>
#include <string.h>

/* User text without a fixed limit. The builder is empty or ends with a NUL that count includes. */

static inline const char *builder_text(const Aids_String_Builder *text) {
    return text->items.count ? (const char *)text->items.items : "";
}

static inline Aids_String_Slice builder_slice(const Aids_String_Builder *text) {
    return aids_string_slice_from_parts((const unsigned char *)builder_text(text),
                                        text->items.count ? text->items.count - 1 : 0);
}

/* Replace the text with a copy. The old text stays if the copy fails. */
static inline bool builder_set_text(Aids_String_Builder *out, const char *text) {
    Aids_String_Builder next;
    aids_string_builder_init(&next);
    if (*text && aids_string_builder_append_slice(&next, aids_string_slice_from_parts(
                     (const unsigned char *)text, strlen(text) + 1)) != AIDS_OK) {
        aids_string_builder_free(&next);
        return false;
    }
    aids_string_builder_free(out);
    *out = next;
    return true;
}

#endif
