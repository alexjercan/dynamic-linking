#ifndef CLANKER_CHAT_EDITOR_H
#define CLANKER_CHAT_EDITOR_H

#include <raylib.h>
#include "../../vendor/aids.h"
#include "chat_input.h"
#include <stdbool.h>
#include <stdint.h>

#define FIELD_HEIGHT 43
#define FIELD_PADDING 4
#define PROMPT_MAX_ROWS 5

typedef struct {
    Color text, muted, disabled, caret;
    Color selection, selection_strong;  // The selection fades between these two.
} Editor_Colors;

typedef struct {
    Editor_Colors colors;
    const char **notice;
    uint64_t revision;
    int line_height, cell_width;
    float animation_step;
    bool over_field, suppress_wheel;
    const Rectangle *clip;
} Editor_Context;

typedef struct {
    char *fixed;
    size_t capacity;
    Aids_String_Builder *grow;
    const char *read_only;
    bool enter_inserts_newline;
} Text_Buffer;

typedef struct {
    bool active;
    float grab;  // From the top of the thumb to the pointer.
} Scroll_Drag;

typedef struct {
    size_t caret, anchor;
    int top, left, columns;
    bool focused, dragging, row_end;
    float highlight;
    double blink_start;
    Scroll_Drag scroll;
} Editor;

typedef struct { size_t start, end; } Text_Row;
typedef struct {
    Aids_Array storage;
    Text_Row *rows;
    Text_Row single_row;
    const Aids_String_Builder *source;
    uint64_t revision;
    int count, columns, visible, max_visible, fixed_multiline_height;
    Rectangle rect;
} Text_Layout;

static inline const char *builder_text(const Aids_String_Builder *text) {
    return text->items.count ? (const char *)text->items.items : "";
}

static inline Aids_String_Slice builder_slice(const Aids_String_Builder *text) {
    return aids_string_slice_from_parts((const unsigned char *)builder_text(text),
                                        text->items.count ? text->items.count - 1 : 0);
}

/* The thumb of a vertical scrollbar. content and visible have the same unit, and so do offset and max_offset. */
Rectangle scroll_thumb(Rectangle track, float visible, float content, int offset, int max_offset, float minimum);
/* Move offset with the left button. A press on the thumb keeps the pointer at the same place of the thumb.
 * A press on another part of the track moves the thumb there first. The drag lasts until the button is up.
 * hover is true if a press here is for the scrollbar. Returns true during a drag. */
bool scroll_drag(Scroll_Drag *drag, Rectangle track, Rectangle thumb, bool hover, int *offset, int max_offset);

const char *editor_buffer_text(Text_Buffer field);
void editor_clear_text(Editor_Context *context, Aids_String_Builder *text);
size_t editor_next_char(const char *text, size_t pos);
bool editor_replace_selection(Editor_Context *context, Editor *e, Text_Buffer field, Aids_String_Slice insert);
/* Add spoken text at the end of a field, after a space. A caret at the end moves with it.
 * editor is NULL if the field is not visible. */
bool editor_append_dictation(Editor_Context *context, Text_Buffer field, Editor *editor, const char *text);
bool editor_layout(Editor_Context *context, Text_Layout *l, const char *text, int y, int width, bool multiline,
                   const Aids_String_Builder *source);
void editor_free_layout(Text_Layout *layout);
int editor_column_at(const char *text, size_t start, size_t end);
bool editor_shift_down(void);
bool editor_key_step(int key);
void editor_update(Editor_Context *context, Editor *e, Text_Buffer field, Text_Layout *l,
                   int y, int width, bool enabled, bool multiline, const FilePathList *dropped);
void editor_draw(const Editor_Context *context, Font font, float scale,
                 const Editor *e, const Text_Layout *l, const char *text, const char *placeholder, bool enabled);

#endif
