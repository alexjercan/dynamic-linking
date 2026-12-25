#include "chat_editor.h"
#include "../../src/ui.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CARET_PERIOD 1.0

static const char text_limit_notice[] = "Text field is full.";
static const char text_memory_notice[] = "Could not allocate text field memory.";

const char *editor_buffer_text(Text_Buffer field) {
    if (field.read_only) return field.read_only;
    return field.grow ? builder_text(field.grow) : field.fixed;
}

void editor_clear_text(Editor_Context *context, Aids_String_Builder *text) {
    if (text->items.count) {
        text->items.items[0] = '\0';
        text->items.count = 1;
        ++context->revision;
    }
}

/* Unlike append, a failed reserve must leave the old text intact. */
static bool reserve_editor_array(Aids_Array *array, size_t count, size_t item_size) {
    if (count <= array->capacity) return true;
    const size_t max = SIZE_MAX / item_size;
    if (count > max) return false;
    size_t cap = array->capacity ? array->capacity : 16;
    while (cap < count) cap = cap > max / 2 ? count : cap * 2;
    void *bytes = realloc(array->items, cap * item_size);
    if (!bytes) return false;
    array->items = bytes;
    array->item_size = item_size;
    array->capacity = cap;
    return true;
}

static float approach(float value, float target, float step) {
    float distance = target - value;
    if (distance > step) return value + step;
    if (distance < -step) return value - step;
    return target;
}

static int editor_clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

size_t editor_next_char(const char *text, size_t pos) {
    if (!text[pos]) return pos;
    int bytes;
    GetCodepointNext(text + pos, &bytes);
    return pos + (size_t)bytes;
}

static size_t editor_prev_char(const char *text, size_t pos) {
    if (pos > 0) {
        do { --pos; } while (pos > 0 && ((unsigned char)text[pos] & 0xc0) == 0x80);
    }
    return pos;
}

enum Word_Class { SPACE, WORD, PUNCTUATION };

static enum Word_Class word_class(const char *text, size_t pos) {
    int bytes;
    int cp = GetCodepointNext(text + pos, &bytes);
    if (cp == ' ' || cp == '\n' || cp == '\t' || cp == 0xa0 ||
        (cp >= 0x2000 && cp <= 0x200a)) return SPACE;
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
        (cp >= '0' && cp <= '9') || cp == '_' || cp >= 0x80) return WORD;
    return PUNCTUATION;
}

static size_t word_left(const char *text, size_t pos) {
    while (pos && word_class(text, editor_prev_char(text, pos)) == SPACE) pos = editor_prev_char(text, pos);
    if (pos) {
        enum Word_Class kind = word_class(text, editor_prev_char(text, pos));
        do { pos = editor_prev_char(text, pos); }
        while (pos && word_class(text, editor_prev_char(text, pos)) == kind);
    }
    return pos;
}

static size_t word_right(const char *text, size_t pos) {
    if (text[pos]) {
        enum Word_Class kind = word_class(text, pos);
        while (text[pos] && word_class(text, pos) == kind) pos = editor_next_char(text, pos);
        while (text[pos] && word_class(text, pos) == SPACE) pos = editor_next_char(text, pos);
    }
    return pos;
}

static size_t editor_selection_start(const Editor *e) { return e->caret < e->anchor ? e->caret : e->anchor; }
static size_t editor_selection_end(const Editor *e) { return e->caret > e->anchor ? e->caret : e->anchor; }

bool editor_replace_selection(Editor_Context *context, Editor *e, Text_Buffer field, Aids_String_Slice insert) {
    if (field.read_only) return false;
    size_t start = editor_selection_start(e), end = editor_selection_end(e);
    size_t length = field.grow ? builder_slice(field.grow).len : strlen(field.fixed);
    size_t remaining = length - (end - start);
    char *text = field.fixed;
    if (field.grow) {
        Aids_Array *bytes = &field.grow->items;
        if (insert.len >= SIZE_MAX - remaining ||
            !reserve_editor_array(bytes, remaining + insert.len + 1, sizeof(char))) {
            *context->notice = text_memory_notice;
            return false;
        }
        text = (char *)bytes->items;
        if (!bytes->count) text[0] = '\0';
        bytes->count = remaining + insert.len + 1;
        ++context->revision;
    } else if (insert.len >= field.capacity - remaining) {
        *context->notice = text_limit_notice;
        return false;
    }
    if (*context->notice == text_limit_notice || *context->notice == text_memory_notice) *context->notice = NULL;
    memmove(text + start + insert.len, text + end, length - end + 1);
    if (insert.len) memcpy(text + start, insert.str, insert.len);
    e->caret = e->anchor = start + insert.len;
    e->row_end = false;
    return true;
}

static bool insert_file_paths(Editor_Context *context, Editor *editor, Text_Buffer field, const FilePathList *files) {
    if (!files || !files->count) return false;
    Aids_String_Builder paths = {.items.item_size = 1};
    const char *text = editor_buffer_text(field);
    size_t start = editor_selection_start(editor), end = editor_selection_end(editor);
    char separator = files->count == 1 ? ' ' : '\n';
    bool ok = true;
    if (start && !strchr(" \t\r\n", text[start - 1]))
        ok = aids_string_builder_appendc(&paths, separator) == AIDS_OK;
    for (unsigned int i = 0; ok && i < files->count; ++i) {
        if (i) ok = aids_string_builder_appendc(&paths, separator) == AIDS_OK;
        if (ok) ok = aids_string_builder_append_slice(&paths, aids_string_slice_from_cstr(files->paths[i])) == AIDS_OK;
    }
    if (ok && text[end] && !strchr(" \t\r\n", text[end]))
        ok = aids_string_builder_appendc(&paths, separator) == AIDS_OK;
    bool inserted = false;
    if (ok) inserted = editor_replace_selection(context, editor, field, aids_string_slice_from_parts(paths.items.items, paths.items.count));
    else *context->notice = text_memory_notice;
    aids_string_builder_free(&paths);
    return inserted;
}

static void paste(Editor_Context *context, Editor *e, Text_Buffer field, bool multiline) {
    const char *clipboard = GetClipboardText();
    if (!clipboard || !*clipboard) return;
    // Normalization never increases the byte count.
    unsigned char *buffer = malloc(strlen(clipboard));
    if (!buffer) {
        *context->notice = text_memory_notice;
        return;
    }
    size_t length = 0;
    for (const char *p = clipboard; *p;) {
        int bytes;
        int cp = GetCodepointNext(p, &bytes);
        if (cp == '\r' || cp == '\n' || cp == '\t') {
            buffer[length++] = multiline && cp != '\t' ? '\n' : ' ';
            if (cp == '\r' && p[1] == '\n') ++p;
        } else if (cp >= 32 && cp != 127 && (cp != '?' || *p == '?')) {
            memcpy(buffer + length, p, (size_t)bytes);
            length += (size_t)bytes;
        }
        p += bytes;
    }
    if (length) editor_replace_selection(context, e, field, (Aids_String_Slice){buffer, length});
    free(buffer);
}

static bool reflow_field(Editor_Context *context, Text_Layout *l, const char *text, bool multiline) {
    if (!multiline && !strchr(text, '\n')) {
        l->single_row = (Text_Row){0, strlen(text)};
        l->rows = &l->single_row;
        l->count = 1;
        return true;
    }
    size_t start = 0, end = 0;
    l->count = 0;
    for (size_t col = 0;;) {
        if (!text[end] || text[end] == '\n' || (multiline && col == (size_t)l->columns)) {
            if (l->count == INT_MAX || !reserve_editor_array(&l->storage, (size_t)l->count + 1, sizeof(Text_Row))) {
                static Text_Row empty;
                l->rows = &empty;
                l->count = 1;
                *context->notice = text_memory_notice;
                return false;
            }
            l->rows = (Text_Row *)l->storage.items;
            l->rows[l->count++] = (Text_Row){start, end};
            if (!text[end]) break;
            if (text[end] == '\n') ++end;
            start = end;
            col = 0;
        } else {
            end = editor_next_char(text, end);
            ++col;
        }
    }
    return true;
}

bool editor_append_dictation(Editor_Context *context, Text_Buffer field, Editor *editor, const char *text) {
    const char *end = text + strlen(text);
    while (text < end && (*text == ' ' || *text == '\n' || *text == '\r' || *text == '\t')) ++text;
    while (end > text && (end[-1] == ' ' || end[-1] == '\n' || end[-1] == '\r' || end[-1] == '\t')) --end;
    if (text == end) return true;
    const char *before = editor_buffer_text(field);
    size_t tail = strlen(before), len = (size_t)(end - text);
    bool separator = tail && before[tail - 1] != ' ' && before[tail - 1] != '\n' && before[tail - 1] != '\t';
    unsigned char *normalized = malloc(len + separator);
    if (!normalized) return false;
    if (separator) normalized[0] = ' ';
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)text[i];
        normalized[i + separator] = c < 32 || c == 127 ? ' ' : c;
    }
    Editor append = {.caret = tail, .anchor = tail};
    bool inserted = editor_replace_selection(context, &append, field, (Aids_String_Slice){normalized, len + separator});
    free(normalized);
    if (inserted && editor && editor->caret == tail && editor->anchor == tail) {
        editor->caret = editor->anchor = append.caret;
        editor->row_end = false;
        editor->columns = 0; // Reveal the new end on the next layout.
    }
    return inserted;
}

bool editor_layout(Editor_Context *context, Text_Layout *l, const char *text, int y, int width, bool multiline,
                   const Aids_String_Builder *source) {
    int columns = editor_clamp((width - 2 * FIELD_PADDING - 2) / context->cell_width, 1, INT_MAX);
    bool cached = multiline && source && l->source == source && l->revision == context->revision &&
                  columns == l->columns;
    l->columns = columns;
    bool ok = cached || reflow_field(context, l, text, multiline);
    l->source = ok && multiline ? source : NULL;
    l->revision = context->revision;
    int max_rows = l->max_visible ? l->max_visible : PROMPT_MAX_ROWS;
    bool fixed = multiline && l->fixed_multiline_height > 0;
    if (fixed) max_rows = 1 + (l->fixed_multiline_height > FIELD_HEIGHT ?
                              (l->fixed_multiline_height - FIELD_HEIGHT) / context->line_height : 0);
    l->visible = editor_clamp(l->count, 1, multiline ? max_rows : 1);
    int height = fixed ? l->fixed_multiline_height :
        (l->rect.height > 0 && !multiline ? (int)l->rect.height : FIELD_HEIGHT) +
        (l->visible - 1) * context->line_height;
    l->rect.y = multiline ? y - height : y;
    l->rect.width = width;
    l->rect.height = height;
    return ok;
}

static int editor_first_height(const Editor_Context *context, const Text_Layout *l) {
    if (l->fixed_multiline_height > 0) return editor_clamp(l->fixed_multiline_height, 1, FIELD_HEIGHT);
    return (int)l->rect.height - (l->visible - 1) * context->line_height;
}

void editor_free_layout(Text_Layout *layout) {
    aids_array_free(&layout->storage);
    *layout = (Text_Layout){0};
}

static int editor_caret_row(const Text_Layout *l, const Editor *e) {
    // A soft wrap shares one byte offset between the end of one row and the next start.
    int lo = 0, hi = l->count - 1;
    while (lo < hi) {
        int mid = lo + (hi - lo + 1) / 2;
        if (l->rows[mid].start <= e->caret) lo = mid;
        else hi = mid - 1;
    }
    if (e->row_end && lo > 0 && l->rows[lo - 1].end == e->caret) --lo;
    return lo;
}

int editor_column_at(const char *text, size_t start, size_t end) {
    int col = 0;
    for (; start < end; start = editor_next_char(text, start)) ++col;
    return col;
}

static void point_caret(Editor *e, const char *text, Text_Row row, int col) {
    e->caret = row.start;
    for (int i = 0; i < col && e->caret < row.end; ++i) e->caret = editor_next_char(text, e->caret);
    e->row_end = e->caret == row.end;
}

bool editor_key_step(int key) { return ui_key_pressed(key) || ui_key_repeated(key); }

static bool edit_keys(Editor_Context *context, Editor *e, Text_Buffer field, const Text_Layout *l, bool multiline) {
    const char *text = editor_buffer_text(field);
    bool ctrl = ui_ctrl_down();
    bool shift = ui_shift_down(), changed = true;
    size_t start = editor_selection_start(e), end = editor_selection_end(e);
    int row = editor_caret_row(l, e);
    if (ctrl && ui_key_pressed(KEY_A)) {
        e->anchor = 0;
        e->caret = strlen(text);
        e->row_end = false;
    } else if (ctrl && (ui_key_pressed(KEY_C) || (!field.read_only && ui_key_pressed(KEY_X)))) {
        if (start != end) {
            Aids_String_Slice slice = aids_string_slice_from_parts((const unsigned char *)text + start, end - start);
            char *selection;
            if (aids_string_slice_to_cstr(&slice, &selection) == AIDS_OK) {
                SetClipboardText(selection);
                free(selection);
                if (ui_key_pressed(KEY_X)) editor_replace_selection(context, e, field, (Aids_String_Slice){0});
                else changed = false;
            } else *context->notice = text_memory_notice;
        }
    } else if (!field.read_only && ctrl && ui_key_pressed(KEY_V)) {
        paste(context, e, field, multiline);
    } else if (editor_key_step(KEY_LEFT) || editor_key_step(KEY_RIGHT)) {
        bool left = editor_key_step(KEY_LEFT);
        if (!shift && start != end) e->caret = left ? start : end;
        else if (left) e->caret = ctrl ? word_left(text, e->caret) : editor_prev_char(text, e->caret);
        else e->caret = ctrl ? word_right(text, e->caret) : editor_next_char(text, e->caret);
        e->row_end = false;
        if (!shift) e->anchor = e->caret;
    } else if (editor_key_step(KEY_HOME) || editor_key_step(KEY_END) ||
               (multiline && (editor_key_step(KEY_UP) || editor_key_step(KEY_DOWN)))) {
        if (editor_key_step(KEY_HOME)) {
            e->caret = ctrl ? 0 : l->rows[row].start;
            e->row_end = false;
        } else if (editor_key_step(KEY_END)) {
            e->caret = ctrl ? strlen(text) : l->rows[row].end;
            e->row_end = true;
        } else {
            int col = editor_column_at(text, l->rows[row].start, e->caret);
            int target = editor_clamp(row + (editor_key_step(KEY_UP) ? -1 : 1), 0, l->count - 1);
            if (target != row) point_caret(e, text, l->rows[target], col);
        }
        if (!shift) e->anchor = e->caret;
    } else if (!field.read_only && (editor_key_step(KEY_BACKSPACE) || editor_key_step(KEY_DELETE))) {
        if (start == end) {
            if (editor_key_step(KEY_BACKSPACE)) e->anchor = ctrl ? word_left(text, start) : editor_prev_char(text, start);
            else e->anchor = ctrl ? word_right(text, end) : editor_next_char(text, end);
        }
        editor_replace_selection(context, e, field, (Aids_String_Slice){0});
    } else if (!field.read_only && multiline && (shift || field.enter_inserts_newline) &&
               (editor_key_step(KEY_ENTER) || editor_key_step(KEY_KP_ENTER))) {
        unsigned char newline = '\n';
        editor_replace_selection(context, e, field, (Aids_String_Slice){&newline, 1});
    } else {
        changed = false;
    }
    for (int cp = ui_character(); cp; cp = ui_character()) {
        if (field.read_only || ctrl || cp < 32 || cp == 127) continue;
        int bytes;
        const char *utf8 = CodepointToUTF8(cp, &bytes);
        changed |= editor_replace_selection(context, e, field, (Aids_String_Slice){
            (unsigned char *)utf8, (size_t)bytes});
    }
    return changed;
}

Rectangle scroll_thumb(Rectangle track, float visible, float content, int offset, int max_offset, float minimum) {
    Rectangle thumb = track;
    // Leave room to drag, even when the view is very short.
    if (minimum > track.height / 2) minimum = track.height / 2;
    thumb.height = fmaxf(track.height * visible / content, minimum);
    thumb.y += (track.height - thumb.height) * offset / max_offset;
    return thumb;
}

bool scroll_drag(Scroll_Drag *drag, Rectangle track, Rectangle thumb, bool hover, int *offset, int max_offset) {
    float y = ui_mouse_position().y;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) drag->active = false;
    if (ui_mouse_pressed(MOUSE_BUTTON_LEFT)) {
        drag->active = hover;
        drag->grab = y >= thumb.y && y < thumb.y + thumb.height ? y - thumb.y : thumb.height / 2;
    }
    if (!drag->active) return false;
    float fraction = (y - track.y - drag->grab) / (track.height - thumb.height);
    *offset = fraction <= 0 ? 0 : fraction >= 1 ? max_offset : (int)(fraction * max_offset + 0.5f);
    return true;
}

Rectangle scroll_bar(Rectangle track, float visible, float content, float minimum, bool hover, int *offset, int max_offset) {
    // There is one pointer, so one bar at a time has the drag.
    static Scroll_Drag drag;
    static const int *dragged;
    static unsigned press;
    if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) {
        dragged = offset;
        press = chat_input_left_presses();
    }
    // The bar can be away when the button goes up. A later press must not continue the drag.
    if (dragged == offset && (press != chat_input_left_presses() ||
        !scroll_drag(&drag, track, scroll_thumb(track, visible, content, *offset, max_offset, minimum), hover, offset, max_offset)))
        dragged = NULL;
    return scroll_thumb(track, visible, content, *offset, max_offset, minimum);
}

static Rectangle editor_track(const Text_Layout *l) {
    return (Rectangle){l->rect.x, l->rect.y + 2, l->rect.width, l->rect.height - 4};
}

static Rectangle editor_thumb(const Editor_Context *context, const Editor *e, const Text_Layout *l) {
    return scroll_thumb(editor_track(l), l->visible, l->count, e->top, l->count - l->visible, context->cell_width);
}

void editor_update(Editor_Context *context, Editor *e, Text_Buffer field, Text_Layout *l,
                   int y, int width, bool enabled, bool multiline, const FilePathList *dropped) {
    const char *text = editor_buffer_text(field);
    if (!editor_layout(context, l, text, y, width, multiline, field.grow)) {
        e->top = e->left = 0;
        return;
    }
    Vector2 mouse = ui_mouse_position();
    bool hover = enabled && CheckCollisionPointRec(mouse, l->rect) &&
                 (!context->clip || CheckCollisionPointRec(mouse, *context->clip));
    bool pressed = ui_mouse_pressed(MOUSE_BUTTON_LEFT);
    bool scrolls = enabled && multiline && l->count > l->visible;
    // The bar is thin, so the last cell of each row takes the press.
    bool over_bar = scrolls && hover && mouse.x >= l->rect.x + l->rect.width - context->cell_width;
    if (pressed) e->focused = hover;
    if (pressed) e->dragging = hover && !over_bar;
    // The button of a fast click can be up already. The press still sets the caret.
    if (!enabled || (!pressed && !IsMouseButtonDown(MOUSE_BUTTON_LEFT))) e->dragging = false;
    int old_caret_row = editor_caret_row(l, e);
    int max_top = l->count - l->visible;
    float wheel = hover && multiline && !context->suppress_wheel ? ui_mouse_wheel() : 0;
    if (wheel) e->top += wheel > 0 ? -1 : 1;
    e->top = editor_clamp(e->top, 0, max_top);
    if (scrolls) scroll_drag(&e->scroll, editor_track(l), editor_thumb(context, e, l), over_bar, &e->top, max_top);
    else e->scroll.active = false;
    if (e->dragging && !pressed) {
        if (mouse.y < l->rect.y) --e->top;
        if (mouse.y >= l->rect.y + l->rect.height) ++e->top;
    }
    e->top = editor_clamp(e->top, 0, max_top);
    bool reveal = e->columns != l->columns;
    e->columns = l->columns;
    if (e->dragging) {
        e->blink_start = GetTime();
        float x = mouse.x - l->rect.x - FIELD_PADDING;
        float y_in = mouse.y - l->rect.y - (editor_first_height(context, l) - context->line_height) / 2;
        int row = e->top + editor_clamp((int)(y_in / context->line_height), 0, l->visible - 1);
        if (!multiline && !pressed) {
            if (x < 0 && e->left > 0) --e->left;
            if (x >= l->columns * context->cell_width) ++e->left;
        }
        int col = e->left + editor_clamp((int)(x / context->cell_width + 0.5f), 0, l->columns);
        size_t before = e->caret;
        point_caret(e, text, l->rows[row], col);
        if (pressed && !ui_shift_down()) e->anchor = e->caret;
        reveal |= pressed || before != e->caret;
    }
    bool changed = enabled && e->focused && edit_keys(context, e, field, l, multiline);
    if (hover && !field.read_only && insert_file_paths(context, e, field, dropped)) {
        changed = true;
        e->focused = true;
        e->dragging = false;
    }
    if (changed) {
        text = editor_buffer_text(field);
        if (!editor_layout(context, l, text, y, width, multiline, field.grow)) {
            e->top = e->left = 0;
            return;
        }
        reveal = true;
    }
    int row = editor_caret_row(l, e), col = editor_column_at(text, l->rows[row].start, e->caret);
    if (reveal || row != old_caret_row) {
        if (row < e->top) e->top = row;
        if (row >= e->top + l->visible) e->top = row - l->visible + 1;
        e->blink_start = GetTime();
    }
    e->top = editor_clamp(e->top, 0, l->count - l->visible);
    int end = multiline ? 0 : editor_column_at(text, l->rows[row].start, l->rows[row].end);
    int max_left = end > l->columns ? end - l->columns : 0;  // Text that fits does not scroll.
    e->left = multiline ? 0 : editor_clamp(e->left, editor_clamp(col - l->columns, 0, col), col < max_left ? col : max_left);
    e->highlight = approach(e->highlight, enabled && e->focused ? 1.0f : hover ? 0.45f : 0.0f, context->animation_step);
    context->over_field = hover;
}

static int editor_pixels(float scale, int pixels) {
    return (int)(pixels * scale + 0.5f);
}

void editor_draw(const Editor_Context *context, Font font, float scale,
                 const Editor *e, const Text_Layout *l, const char *text,
                 const char *placeholder, bool enabled) {
    Rectangle r = l->rect;
    int first_height = editor_first_height(context, l);
    int x = (int)r.x + FIELD_PADDING, y = (int)r.y + (first_height - font.baseSize) / 2;
    Rectangle clip = {x, r.y, r.width - 2 * FIELD_PADDING, r.height};
    if (context->clip) clip = GetCollisionRec(clip, *context->clip);
    if (clip.width <= 0 || clip.height <= 0) return;
    BeginScissorMode((int)clip.x, (int)clip.y, (int)clip.width, (int)clip.height);
    if (!*text) DrawTextEx(font, placeholder, (Vector2){x, y}, font.baseSize, 0,
                           enabled ? context->colors.muted : context->colors.disabled);
    size_t start = editor_selection_start(e), end = editor_selection_end(e);
    Color selection = ColorLerp(context->colors.selection, context->colors.selection_strong, e->highlight);
    int cursor_row = editor_caret_row(l, e);
    double elapsed = GetTime() - e->blink_start;
    bool show_caret = enabled && e->focused &&
        elapsed - (long)(elapsed / CARET_PERIOD) * CARET_PERIOD < CARET_PERIOD / 2;
    for (int row = e->top; row < e->top + l->visible; ++row, y += context->line_height) {
        Text_Row line = l->rows[row];
        int px = x - e->left * context->cell_width;
        for (size_t pos = line.start; pos < line.end; px += context->cell_width) {
            int bytes;
            int cp = GetCodepointNext(text + pos, &bytes);
            if (pos >= start && pos < end) DrawRectangle(px, y - 1, context->cell_width, context->line_height, selection);
            DrawTextCodepoint(font, cp, (Vector2){px, y}, font.baseSize,
                              enabled ? context->colors.text : context->colors.muted);
            pos += (size_t)bytes;
        }
        if (text[line.end] == '\n' && line.end >= start && line.end < end) {
            DrawRectangle(px, y - 1, context->cell_width, context->line_height, selection);
        }
        if (show_caret && row == cursor_row) {
            int col = editor_column_at(text, line.start, e->caret) - e->left;
            DrawRectangle(x + col * context->cell_width, y - 1, editor_pixels(scale, 2), font.baseSize + 2, context->colors.caret);
        }
    }
    EndScissorMode();
    if (context->clip) BeginScissorMode((int)context->clip->x, (int)context->clip->y,
                                        (int)context->clip->width, (int)context->clip->height);
    if (l->count > l->visible) {
        Rectangle thumb = editor_thumb(context, e, l);
        DrawRectangleRec((Rectangle){r.x + r.width - editor_pixels(scale, 4), thumb.y, editor_pixels(scale, 2), thumb.height},
                         context->colors.caret);
    }
}
