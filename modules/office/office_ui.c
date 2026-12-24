#include "office_ui.h"
#include "office_cues.h"

#include "office_theme.h"

#define TEXT_SIZE 16
#define TEXT_SIZE_STEP 4 // More for each step of the room scale.
#define TEXT_SIZE_MAX 28
#define TEXT_LEADING 5
#define FADE_RATE 8.0f
#define ELLIPSIS_COLUMNS 3
#define CASE_RIM 6 // Around the screen, in borders.
#define CASE_DIM 0.6f
#define VENT_COUNT 3
#define LED_GLOW 0.35f
#define SCANLINE_STEP 3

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
    const Office_Theme *theme = office_theme();
    ui.editing.colors = (Editor_Colors){
        .text = theme->text, .muted = theme->muted, .disabled = theme->border,
        .caret = theme->border_active, .selection = theme->accent, .selection_strong = theme->primary,
    };
    ui.height = height;
    ui.border = OFFICE_UI_BORDER * view.scale;
    ui.editing.animation_step = delta_seconds * FADE_RATE;
    return &ui;
}

/* A box without its corner pixels, in the style of the room. */
void office_ui_box(const Office_UI *context, Rectangle area, Color border, Color fill) {
    int b = context->border;
    DrawRectangleRec((Rectangle){area.x + b, area.y, area.width - 2 * b, area.height}, border);
    DrawRectangleRec((Rectangle){area.x, area.y + b, area.width, area.height - 2 * b}, border);
    DrawRectangleRec((Rectangle){area.x + b, area.y + b, area.width - 2 * b, area.height - 2 * b}, fill);
}

void office_ui_panel(const Office_UI *context, Rectangle area, Color border) {
    office_ui_box(context, area, border, office_theme()->screen);
}

static Rectangle shrink(Rectangle area, float by) {
    return (Rectangle){area.x + by, area.y + by, area.width - 2 * by, area.height - 2 * by};
}

/* A box with a light edge at the top left and a dark edge at the bottom right. */
static void draw_bevel(Rectangle area, int b, Color fill, Color light, Color dark) {
    DrawRectangleRec(area, dark);
    DrawRectangleRec((Rectangle){area.x, area.y, area.width - b, area.height - b}, light);
    DrawRectangleRec(shrink(area, b), fill);
}

Office_UI_Case office_ui_case(const Office_UI *context, const char *label, int width, int height) {
    const Office_Theme *theme = office_theme();
    int b = context->border, rim = CASE_RIM * b, line = context->editing.line_height, chin = line + 2 * b;
    int limit = GetScreenWidth() - 2 * OFFICE_UI_MARGIN - 2 * rim;
    if (width > limit) width = limit;
    limit = context->height - 2 * OFFICE_UI_MARGIN - 2 * rim - chin;
    if (height > limit) height = limit;
    Rectangle outer = {(GetScreenWidth() - width) / 2 - rim, (context->height - height - chin) / 2 - rim,
                       width + 2 * rim, height + 2 * rim + chin};
    Rectangle screen = {outer.x + rim, outer.y + rim, width, height};
    DrawRectangle(0, 0, GetScreenWidth(), context->height, Fade(BLACK, CASE_DIM));
    office_ui_panel(context, outer, theme->casing_shadow);
    draw_bevel(shrink(outer, b), b, theme->casing, theme->casing_light, theme->casing_dark);
    office_ui_panel(context, shrink(screen, -3 * b), theme->bezel_inner);
    DrawRectangleRec(shrink(screen, -2 * b), theme->bezel);
    DrawRectangleRec(shrink(screen, -b), theme->border);
    DrawRectangleRec(screen, theme->screen);

    // The chin has the label, the vents, and the lamp.
    int middle = (int)(screen.y + height) + 3 * b + (chin + 2 * b) / 2, right = (int)screen.x + width;
    office_ui_text(context, label, (int)screen.x, middle - line / 2, width / context->editing.cell_width / 2, theme->casing_shadow);
    Rectangle led = {right - 5 * b, middle - b, 5 * b, 3 * b};
    DrawRectangleRec(shrink(led, -b), Fade(theme->led, LED_GLOW));
    DrawRectangleRec(led, theme->bezel_inner);
    DrawRectangleRec(shrink(led, b / 2.0f), theme->led);
    for (int i = 0; i < VENT_COUNT; ++i) {
        int x = (int)led.x - 4 * b - (i + 1) * 9 * b;
        DrawRectangle(x, middle - b, 7 * b, 2 * b, theme->casing_dark);
        DrawRectangle(x, middle + b, 7 * b, b / 2, theme->casing_light);
    }
    return (Office_UI_Case){outer, screen};
}

void office_ui_scanlines(const Office_UI *context, Rectangle screen) {
    int thickness = context->border / OFFICE_UI_BORDER;
    for (int y = (int)screen.y; y < screen.y + screen.height; y += SCANLINE_STEP * thickness)
        DrawRectangle((int)screen.x, y, (int)screen.width, thickness, office_theme()->scanline);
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

/* Break lines at spaces. Draws only with a color. The last row of a limit has the rest of the text,
 * cut to the width. Zero is no limit. Returns the number of rows. */
static int wrap(const Office_UI *context, const char *text, int x, int y, int width, int limit, const Color *color) {
    int columns = width / context->editing.cell_width, rows = 0;
    if (columns < 1) columns = 1;
    do {
        if (rows + 1 == limit) {
            if (color != NULL) office_ui_text(context, text, x, y + rows * context->editing.line_height, columns, *color);
            return limit;
        }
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
    return wrap(context, text, 0, 0, width, 0, NULL) * context->editing.line_height;
}

void office_ui_draw_wrapped(Office_UI *context, const char *text, int x, int y, int width, Color color) {
    wrap(context, text, x, y, width, 0, &color);
}

int office_ui_cut_height(Office_UI *context, const char *text, int width, int rows) {
    return wrap(context, text, 0, 0, width, rows, NULL) * context->editing.line_height;
}

void office_ui_draw_cut(Office_UI *context, const char *text, int x, int y, int width, int rows, Color color) {
    wrap(context, text, x, y, width, rows, &color);
}

int office_ui_button_width(const Office_UI *context, const char *label) {
    return (office_ui_columns(label) + 2) * context->editing.cell_width;
}

int office_ui_button_height(const Office_UI *context) {
    return context->editing.line_height + 2 * context->border;
}

bool office_ui_button(const Office_UI *context, const char *label, Rectangle area, bool enabled) {
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), area);
    if (hover) office_cues_point(area);
    DrawRectangleRec(area, hover ? office_theme()->accent : office_theme()->button);
    DrawRectangleLinesEx(area, 1, hover ? office_theme()->accent_border : office_theme()->button_border);
    office_ui_text(context, label, area.x + (area.width - office_ui_columns(label) * context->editing.cell_width) / 2,
                   area.y + (area.height - context->editing.line_height) / 2, office_ui_columns(label),
                   !enabled ? office_theme()->button_border : hover ? office_theme()->accent_text : office_theme()->text);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}
