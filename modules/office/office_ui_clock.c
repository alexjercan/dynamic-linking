#include "office_ui_clock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COLUMNS 58
#define GAP 8
#define SWATCH_COUNT 7
#define TITLE "Office Settings"
#define THEME_LABEL "Color theme"
#define CASE_LABEL "OFFICE CLOCK"
#define CLOSE_LABEL "X"
#define HELP "Click a theme, or use Up and Down. Escape closes."
#define SAVE_ERROR "Could not save the theme."
#define READ_ERROR "Could not read the saved theme."

static struct {
    bool open;
    bool accept;  // False in the frame of the click that opened the window.
    const char *notice;
} settings;

static Office_Clock_Info info;
static char missing[OFFICE_THEME_ID_CAP + 64];

void office_clock_open(const char *notice) {
    settings.open = true;
    settings.accept = false;
    settings.notice = notice;
}

void office_clock_close(void) {
    settings.open = false;
    info = (Office_Clock_Info){0};
}

bool office_clock_is_open(void) {
    return settings.open;
}

const Office_Clock_Info *office_clock_info(void) {
    return &info;
}

/* Frees text. */
static const char *select_saved(bool loaded, char *text, size_t size) {
    office_theme_select(OFFICE_THEME_DEFAULT);  // The office before this one can have another theme.
    if (!loaded) return READ_ERROR;
    if (text == NULL) return NULL;  // A new office has the default theme.
    char id[OFFICE_THEME_ID_CAP];
    int length = snprintf(id, sizeof id, "%.*s", (int)(size < sizeof id ? size : sizeof id), text);
    free(text);
    if (length >= 0 && (size_t)length < sizeof id && office_theme_select(id)) return NULL;
    snprintf(missing, sizeof missing, "The theme %s does not exist. Select another one.", id);
    TraceLog(LOG_ERROR, "OFFICE: %s", missing);
    return missing;
}

const char *office_clock_restore_theme(const Agent_Namespaces *spaces) {
    char *text;
    size_t size;
    bool loaded = agent_office_theme_load(spaces, &text, &size);
    return select_saved(loaded, text, size);
}

const char *office_clock_preview_theme(const char *folder) {
    char *text;
    size_t size;
    bool loaded = agent_office_theme_peek(folder, &text, &size);
    return select_saved(loaded, text, size);
}

static void choose(Agent_Namespaces *spaces, size_t index) {
    const char *id = office_theme_at(index)->id;
    office_theme_select(id);
    settings.notice = agent_office_theme_save(spaces, id, strlen(id)) ? NULL : SAVE_ERROR;
    TraceLog(LOG_INFO, "OFFICE: Selected theme %s", id);
}

static void draw_swatches(const Office_UI *ui, const Office_Theme *theme, Rectangle row, float right) {
    const Color colors[SWATCH_COUNT] = {theme->casing, theme->screen, theme->accent, theme->text,
                                        theme->heading, theme->accent_border, theme->danger_solid};
    float size = ui->editing.line_height;
    for (int i = 0; i < SWATCH_COUNT; ++i) {
        Rectangle box = {right - (SWATCH_COUNT - i) * size, row.y + (row.height - size) / 2, size, size};
        DrawRectangleRec(box, colors[i]);
        DrawRectangleLinesEx(box, 1, office_theme()->border);
    }
}

void office_clock_update(const Office_UI *ui, Agent_Namespaces *spaces) {
    if (!settings.open) return;
    int line = ui->editing.line_height, cell = ui->editing.cell_width, button = office_ui_button_height(ui);
    int row_height = line + 2 * GAP, count = (int)office_theme_count();
    int height = button + GAP + line + GAP / 2 + count * (row_height + GAP / 2) + 2 * line + GAP;
    Office_UI_Case box = office_ui_case(ui, CASE_LABEL, COLUMNS * cell, height + 2 * GAP);
    Rectangle content = {box.screen.x + GAP, box.screen.y + GAP, box.screen.width - 2 * GAP, box.screen.height - 2 * GAP};
    int x = (int)content.x, y = (int)content.y, columns = (int)content.width / cell;
    info.area = box.outer;

    int close_width = office_ui_button_width(ui, CLOSE_LABEL);
    info.close = (Rectangle){x + content.width - close_width, y, close_width, button};
    bool close = office_ui_button(ui, CLOSE_LABEL, info.close, settings.accept);
    office_ui_text(ui, TITLE, x, y + ui->border, columns, office_theme()->heading);
    y += button + GAP;
    office_ui_text(ui, THEME_LABEL, x, y, columns, office_theme()->muted);
    y += line + GAP / 2;

    int chosen = -1;
    for (int i = 0; i < count; ++i, y += row_height + GAP / 2) {
        const Office_Theme *theme = office_theme_at((size_t)i);
        bool active = theme == office_theme();
        Rectangle row = {x, y, content.width, row_height};
        bool hover = settings.accept && CheckCollisionPointRec(ui_mouse_position(), row);
        DrawRectangleRec(row, active ? office_theme()->accent : hover ? office_theme()->panel : office_theme()->input);
        DrawRectangleLinesEx(row, ui->border, active || hover ? office_theme()->accent_border : office_theme()->border);
        int swatches = SWATCH_COUNT * line + GAP;
        office_ui_text(ui, TextFormat("[%s] %s", active ? "x" : " ", theme->name), x + GAP, y + GAP,
                       ((int)content.width - swatches - 2 * GAP) / cell, active ? office_theme()->accent_text : office_theme()->text);
        draw_swatches(ui, theme, row, row.x + row.width - GAP);
        info.themes[i] = row;
        if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) chosen = i;
    }
    if (settings.accept) {
        int current = 0, step = editor_key_step(KEY_DOWN) - editor_key_step(KEY_UP);
        while (office_theme_at((size_t)current) != office_theme()) ++current;
        if (step && current + step >= 0 && current + step < count) chosen = current + step;
    }
    y += GAP / 2;
    if (settings.notice != NULL) office_ui_text(ui, settings.notice, x, y, columns, office_theme()->danger_text);
    office_ui_text(ui, HELP, x, y + line, columns, office_theme()->muted);
    office_ui_scanlines(ui, box.screen);

    if (chosen >= 0) choose(spaces, (size_t)chosen);
    bool outside = ui_mouse_pressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(ui_mouse_position(), box.outer);
    if (settings.accept && (close || outside || ui_key_pressed(KEY_ESCAPE))) office_clock_close();
    settings.accept = true;
}
