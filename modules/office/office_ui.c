#include "office_ui.h"

#define TEXT_SIZE 16
#define TEXT_SIZE_STEP 4 // More for each step of the room scale.
#define TEXT_SIZE_MAX 28
#define TEXT_LEADING 5
#define FADE_RATE 8.0f
#define ELLIPSIS_COLUMNS 3

static Office_UI ui;
static const char *editor_notice;
static bool failed;
static const char ellipsis[ELLIPSIS_COLUMNS + 1] = "...";

void office_ui_unload(void) {
    if (ui.font.texture.id != 0) UnloadFont(ui.font);
    ui = (Office_UI){0};
}

Office_UI *office_ui_begin(Office_View view, int height, float delta_seconds) {
    int size = TEXT_SIZE + (view.scale - 1) * TEXT_SIZE_STEP;
    if (size > TEXT_SIZE_MAX) size = TEXT_SIZE_MAX;
    if (!failed && ui.font.baseSize != size) {
        office_ui_unload();
        failed = !clanker_load_ui_font(&ui.font, size, CLANKER_FONT_PATH);
        if (failed) return NULL;
        ui.scale = (float)size / TEXT_SIZE;
        ui.editing.notice = &editor_notice;
        ui.editing.line_height = size + TEXT_LEADING;
        ui.editing.cell_width = (int)MeasureTextEx(ui.font, "M", size, 0).x;
    }
    if (failed) return NULL;
    ui.height = height;
    ui.border = OFFICE_UI_BORDER * view.scale;
    ui.editing.animation_step = delta_seconds * FADE_RATE;
    return &ui;
}

/* A box without its corner pixels, in the style of the room. */
void office_ui_panel(const Office_UI *context, Rectangle area, Color border) {
    int b = context->border;
    DrawRectangleRec((Rectangle){area.x + b, area.y, area.width - 2 * b, area.height}, border);
    DrawRectangleRec((Rectangle){area.x, area.y + b, area.width, area.height - 2 * b}, border);
    DrawRectangleRec((Rectangle){area.x + b, area.y + b, area.width - 2 * b, area.height - 2 * b}, clanker_gruber.panel);
}

int office_ui_columns(const char *text) {
    return editor_column_at(text, 0, TextLength(text));
}

static void draw_columns(const Office_UI *context, const char *text, const char *end, int x, int y, int columns, Color color) {
    y += (context->editing.line_height - context->font.baseSize) / 2;
    for (int i = 0; i < columns && text < end; ++i, x += context->editing.cell_width) {
        int bytes, codepoint = GetCodepointNext(text, &bytes);
        DrawTextCodepoint(context->font, codepoint < ' ' ? ' ' : codepoint, (Vector2){x, y}, context->font.baseSize, color);
        text += bytes;
    }
}

void office_ui_text(const Office_UI *context, const char *text, int x, int y, int columns, Color color) {
    const char *end = text + TextLength(text);
    bool cut = office_ui_columns(text) > columns;
    int kept = cut ? columns - ELLIPSIS_COLUMNS : columns;
    if (kept < 0) return;
    draw_columns(context, text, end, x, y, kept, color);
    if (cut) draw_columns(context, ellipsis, &ellipsis[ELLIPSIS_COLUMNS], x + kept * context->editing.cell_width, y,
                          ELLIPSIS_COLUMNS, color);
}

/* Break lines at spaces. Draws only with a color. Returns the number of rows. */
static int wrap(const Office_UI *context, const char *text, int x, int y, int width, const Color *color) {
    int columns = width / context->editing.cell_width, rows = 0;
    if (columns < 1) columns = 1;
    do {
        const char *end = text, *space = NULL;
        int column = 0;
        for (; *end != '\0' && *end != '\n' && column < columns; ++column) {
            if (*end == ' ') space = end;
            end += editor_next_char(end, 0);
        }
        bool full = *end != '\0' && *end != '\n' && *end != ' ';
        if (full && space != NULL && space > text) end = space;
        if (color != NULL) draw_columns(context, text, end, x, y + rows * context->editing.line_height, columns, *color);
        ++rows;
        text = *end == ' ' || *end == '\n' ? end + 1 : end;
    } while (*text != '\0');
    return rows;
}

int office_ui_wrapped_height(Office_UI *context, const char *text, int width) {
    return wrap(context, text, 0, 0, width, NULL) * context->editing.line_height;
}

void office_ui_draw_wrapped(Office_UI *context, const char *text, int x, int y, int width, Color color) {
    wrap(context, text, x, y, width, &color);
}

int office_ui_button_width(const Office_UI *context, const char *label) {
    return (office_ui_columns(label) + 2) * context->editing.cell_width;
}

int office_ui_button_height(const Office_UI *context) {
    return context->editing.line_height + 2 * context->border;
}

bool office_ui_button(const Office_UI *context, const char *label, Rectangle area, bool enabled) {
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), area);
    DrawRectangleRec(area, hover ? clanker_gruber.hover : clanker_gruber.surface);
    DrawRectangleLinesEx(area, 1, hover ? clanker_gruber.accent : clanker_gruber.border);
    office_ui_text(context, label, area.x + (area.width - office_ui_columns(label) * context->editing.cell_width) / 2,
                   area.y + (area.height - context->editing.line_height) / 2, office_ui_columns(label),
                   enabled ? clanker_gruber.text : clanker_gruber.border);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}
