#define _POSIX_C_SOURCE 200809L
#include <limits.h>

#define AIDS_IMPLEMENTATION
#include "aids.h"

#include <assert.h>

/* Empty text has no storage, so its pointer can be null. */
int main(void) {
    const Aids_String_Slice empty = aids_string_slice_from_parts(NULL, 0);
    Aids_String_Builder text;
    aids_string_builder_init(&text);
    char *copy = NULL;

    // The empty text is not null here, but the list is.
    assert(aids_string_builder_append_slice(&text, aids_string_slice_from_cstr("")) == AIDS_OK);
    assert(text.items.count == 0);
    assert(aids_string_builder_to_cstr(&text, &copy) == AIDS_OK);
    assert(strcmp(copy, "") == 0);
    free(copy);

    assert(aids_string_slice_to_cstr(&empty, &copy) == AIDS_OK);
    assert(strcmp(copy, "") == 0);
    free(copy);

    // An append of nothing keeps the text.
    assert(aids_string_builder_append_slice(&text, aids_string_slice_from_cstr("text")) == AIDS_OK);
    assert(aids_string_builder_append_slice(&text, empty) == AIDS_OK);
    assert(aids_string_builder_to_cstr(&text, &copy) == AIDS_OK);
    assert(strcmp(copy, "text") == 0);
    free(copy);
    aids_string_builder_free(&text);
}
