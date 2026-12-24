#include "office_ui_clock.h"
#include "office_cues.h"
#include "office_sfx.h"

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
#define AUDIO_LABEL "Audio Settings"
#define SOUNDS_LABEL "Sounds"
#define ON_LABEL "On"
#define OFF_LABEL "Off"
/* The text in the state of the office. */
#define SOUNDS_ON "on"
#define SOUNDS_OFF "off"
#define THEME_SAVE_ERROR "Could not save the theme."
#define THEME_READ_ERROR "Could not read the saved theme."
#define SOUNDS_SAVE_ERROR "Could not save the sound setting."
#define SOUNDS_READ_ERROR "Could not read the saved sound setting."
#define SOUNDS_TEXT_ERROR "The saved sound setting is not on or off."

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
static const char *use_theme(bool loaded, char *text, size_t size) {
    office_theme_select(OFFICE_THEME_DEFAULT);  // The office before this one can have another theme.
    if (!loaded) return THEME_READ_ERROR;
    if (text == NULL) return NULL;  // A new office has the default theme.
    char id[OFFICE_THEME_ID_CAP];
    int length = snprintf(id, sizeof id, "%.*s", (int)(size < sizeof id ? size : sizeof id), text);
    free(text);
    if (length >= 0 && (size_t)length < sizeof id && office_theme_select(id)) return NULL;
    snprintf(missing, sizeof missing, "The theme %s does not exist. Select another one.", id);
    TraceLog(LOG_ERROR, "OFFICE: %s", missing);
    return missing;
}

static bool same_text(const char *text, size_t size, const char *expected) {
    Aids_String_Slice slice = {(unsigned char *)text, size}, other = aids_string_slice_from_cstr(expected);
    return aids_string_slice_compare(&slice, &other) == 0;
}

/* Frees text. */
static const char *use_sounds(bool loaded, char *text, size_t size) {
    bool off = text != NULL && same_text(text, size, SOUNDS_OFF);
    bool on = text == NULL || same_text(text, size, SOUNDS_ON);
    free(text);
    office_sfx_set_enabled(!off);  // A new office has sounds.
    const char *error = !loaded ? SOUNDS_READ_ERROR : !on && !off ? SOUNDS_TEXT_ERROR : NULL;
    if (error != NULL) TraceLog(LOG_ERROR, "OFFICE: %s", error);
    return error;
}

const char *office_clock_restore(const Agent_Namespaces *spaces) {
    char *text;
    size_t size;
    bool loaded = agent_office_setting_load(spaces, AGENT_OFFICE_THEME, &text, &size);
    const char *theme_error = use_theme(loaded, text, size);
    loaded = agent_office_setting_load(spaces, AGENT_OFFICE_SOUNDS, &text, &size);
    const char *sounds_error = use_sounds(loaded, text, size);
    return theme_error != NULL ? theme_error : sounds_error;
}

const char *office_clock_preview(const char *folder) {
    char *text;
    size_t size;
    bool loaded = agent_office_setting_peek(folder, AGENT_OFFICE_THEME, &text, &size);
    const char *theme_error = use_theme(loaded, text, size);
    loaded = agent_office_setting_peek(folder, AGENT_OFFICE_SOUNDS, &text, &size);
    const char *sounds_error = use_sounds(loaded, text, size);
    return theme_error != NULL ? theme_error : sounds_error;
}

static void choose_theme(Agent_Namespaces *spaces, size_t index) {
    const char *id = office_theme_at(index)->id;
    office_theme_select(id);
    settings.notice = agent_office_setting_save(spaces, AGENT_OFFICE_THEME, id, strlen(id)) ? NULL : THEME_SAVE_ERROR;
    TraceLog(LOG_INFO, "OFFICE: Selected theme %s", id);
}

static void toggle_sounds(Agent_Namespaces *spaces) {
    office_sfx_set_enabled(!office_sfx_enabled());
    const char *text = office_sfx_enabled() ? SOUNDS_ON : SOUNDS_OFF;
    settings.notice = agent_office_setting_save(spaces, AGENT_OFFICE_SOUNDS, text, strlen(text)) ? NULL : SOUNDS_SAVE_ERROR;
    TraceLog(LOG_INFO, "OFFICE: Turned sounds %s", text);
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

/* A row that can be on or off. Returns true for a click. */
static bool draw_row(const Office_UI *ui, Rectangle row, const char *label, bool active, int columns) {
    const Office_Theme *theme = office_theme();
    bool hover = settings.accept && CheckCollisionPointRec(ui_mouse_position(), row);
    if (hover) office_cues_point(row);
    DrawRectangleRec(row, active ? theme->accent : hover ? theme->panel : theme->input);
    DrawRectangleLinesEx(row, ui->border, active || hover ? theme->accent_border : theme->border);
    office_ui_text(ui, TextFormat("[%s] %s", active ? "x" : " ", label), (int)row.x + GAP, (int)row.y + GAP, columns,
                   active ? theme->accent_text : theme->text);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

void office_clock_update(const Office_UI *ui, Agent_Namespaces *spaces) {
    if (!settings.open) return;
    int line = ui->editing.line_height, cell = ui->editing.cell_width, button = office_ui_button_height(ui);
    int row_height = line + 2 * GAP, count = (int)office_theme_count();
    int label_height = line + GAP / 2, notice_height = settings.notice != NULL ? GAP + line : 0;
    int height = button + GAP + label_height + count * (row_height + GAP / 2) + GAP + label_height + row_height + notice_height;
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
    y += label_height;

    int chosen = -1;
    for (int i = 0; i < count; ++i, y += row_height + GAP / 2) {
        const Office_Theme *theme = office_theme_at((size_t)i);
        Rectangle row = {x, y, content.width, row_height};
        int swatches = SWATCH_COUNT * line + GAP;
        if (draw_row(ui, row, theme->name, theme == office_theme(), ((int)content.width - swatches - 2 * GAP) / cell)) chosen = i;
        draw_swatches(ui, theme, row, row.x + row.width - GAP);
        info.themes[i] = row;
    }
    if (settings.accept) {
        int current = 0, step = editor_key_step(KEY_DOWN) - editor_key_step(KEY_UP);
        while (office_theme_at((size_t)current) != office_theme()) ++current;
        if (step && current + step >= 0 && current + step < count) chosen = current + step;
    }
    y += GAP;
    office_ui_text(ui, AUDIO_LABEL, x, y, columns, office_theme()->muted);
    y += label_height;
    bool sounds = office_sfx_enabled();
    const char *value = sounds ? ON_LABEL : OFF_LABEL;
    int value_columns = office_ui_columns(value);
    info.sounds = (Rectangle){x, y, content.width, row_height};
    bool toggled = draw_row(ui, info.sounds, SOUNDS_LABEL, sounds, ((int)content.width - 2 * GAP) / cell - value_columns - 1);
    office_ui_text(ui, value, (int)(x + content.width) - GAP - value_columns * cell, y + GAP, value_columns,
                   sounds ? office_theme()->accent_text : office_theme()->text);
    y += row_height + GAP;
    if (settings.notice != NULL) office_ui_text(ui, settings.notice, x, y, columns, office_theme()->danger_text);
    office_ui_scanlines(ui, box.screen);
    office_cues_error(settings.notice);

    if (chosen >= 0) choose_theme(spaces, (size_t)chosen);
    if (toggled) toggle_sounds(spaces);
    bool outside = ui_mouse_pressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(ui_mouse_position(), box.outer);
    if (settings.accept && (close || outside || ui_key_pressed(KEY_ESCAPE))) office_clock_close();
    settings.accept = true;
}
