#ifndef CLANKER_CHAT_MARKDOWN_H
#define CLANKER_CHAT_MARKDOWN_H

#include "../../vendor/aids.h"

enum {
    MARKDOWN_STRONG = 1 << 0,
    MARKDOWN_EM = 1 << 1,
    MARKDOWN_LINK = 1 << 2,
    MARKDOWN_STRIKE = 1 << 3,
    MARKDOWN_CODE = 1 << 4,
    MARKDOWN_HEADING = 1 << 5,
    MARKDOWN_DIM = 1 << 6,
    MARKDOWN_RULE = 1 << 7,
    MARKDOWN_CODE_ROW = 1 << 8,
};

typedef struct {
    int codepoint, row, column;
    unsigned style;
} Markdown_Glyph;

// Append a monospaced layout. Return the row count, or -1 on failure.
int chat_markdown_layout(Aids_String_Slice text, int columns, Aids_Array *glyphs);

#endif
