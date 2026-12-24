#include "office_ui_clock.h"
#include "office_cues.h"
#include "office_sfx.h"
#include "office_ui_window.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLOCK_CASE_WIDTH 512
#define CLOCK_RIM 24
#define GAP OFFICE_UI_PAD
#define ACCOUNT_ROWS 28
#define TAB_RULE 1
#define SCROLL_WIDTH 5
#define WHEEL_LINES 3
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

static const char *const tabs[OFFICE_SETTINGS_PAGE_COUNT] = {"Office", "Accounts", "Dictation", "Models"};

static struct {
    Office_Settings_Page page;
    int offset;
    Scroll_Drag drag;
    bool open;
    bool accept;  // False in the frame of the click that opened the window.
    const char *notice;
} settings;

static Office_Clock_Info info;
static char missing[OFFICE_THEME_ID_CAP + 64];

void office_clock_open(const char *notice, const char *resources) {
    if (!settings.open) office_settings_open(resources);
    settings.page = OFFICE_SETTINGS_ROOM;
    settings.offset = 0;
    settings.drag = (Scroll_Drag){0};
    settings.open = true;
    settings.accept = false;
    settings.notice = notice;
}

void office_clock_close(void) {
    if (settings.open) {
        office_settings_close();
        office_window_begin();
    }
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
static bool draw_row(const Office_UI *ui, Rectangle row, const char *label, bool active, int columns, bool accept) {
    const Office_Theme *theme = office_theme();
    bool hover = accept && CheckCollisionPointRec(ui_mouse_position(), row);
    if (hover) office_cues_point(row);
    DrawRectangleRec(row, active ? theme->accent : hover ? theme->panel : theme->input);
    DrawRectangleLinesEx(row, ui->border, active || hover ? theme->accent_border : theme->border);
    office_ui_text(ui, TextFormat("[%s] %s", active ? "x" : " ", label), (int)row.x + GAP, (int)row.y + GAP, columns,
                   active ? theme->accent_text : theme->text);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static int room_height(const Office_UI *ui, const char *browser) {
    int line = ui->editing.line_height, row = line + 2 * GAP, label = line + GAP / 2;
    return 2 * label + (int)office_theme_count() * (row + GAP / 2) + GAP + row +
           (settings.notice ? GAP + line : 0) + (browser ? GAP + line : 0);
}

static void draw_room_settings(const Office_UI *ui, Agent_Namespaces *spaces, Rectangle content, Rectangle clip) {
    int line = ui->editing.line_height, cell = ui->editing.cell_width;
    int count = (int)office_theme_count(), row_height = line + 2 * GAP, label_height = line + GAP / 2;
    int x = (int)content.x, y = (int)content.y, columns = (int)content.width / cell;
    bool accept = settings.accept && CheckCollisionPointRec(ui_mouse_position(), clip);
    office_ui_text(ui, THEME_LABEL, x, y, columns, office_theme()->muted);
    y += label_height;

    int chosen = -1;
    for (int i = 0; i < count; ++i, y += row_height + GAP / 2) {
        const Office_Theme *theme = office_theme_at((size_t)i);
        Rectangle row = {x, y, content.width, row_height};
        int swatches = SWATCH_COUNT * line + GAP;
        if (draw_row(ui, row, theme->name, theme == office_theme(), ((int)content.width - swatches - 2 * GAP) / cell, accept)) chosen = i;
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
    bool toggled = draw_row(ui, info.sounds, SOUNDS_LABEL, sounds, ((int)content.width - 2 * GAP) / cell - value_columns - 1, accept);
    office_ui_text(ui, value, (int)(x + content.width) - GAP - value_columns * cell, y + GAP, value_columns,
                   sounds ? office_theme()->accent_text : office_theme()->text);
    y += row_height + GAP;
    info.browser = agent_namespaces_browser_issue(spaces);
    if (info.browser != NULL) {
        office_ui_text(ui, info.browser, x, y, columns, office_theme()->muted);
        y += line + GAP;
    }
    if (settings.notice != NULL) office_ui_text(ui, settings.notice, x, y, columns, office_theme()->danger_text);
    office_cues_error(settings.notice);

    if (chosen >= 0) choose_theme(spaces, (size_t)chosen);
    if (toggled) toggle_sounds(spaces);
}

static Office_Settings_Page show_tabs(const Office_UI *ui, Rectangle area) {
    const Office_Theme *theme = office_theme();
    Office_Settings_Page next = settings.page;
    float width = (area.width - (OFFICE_SETTINGS_PAGE_COUNT - 1) * (GAP / 2)) / OFFICE_SETTINGS_PAGE_COUNT;
    for (Office_Settings_Page i = 0; i < OFFICE_SETTINGS_PAGE_COUNT; ++i) {
        Rectangle tab = {area.x + i * (width + GAP / 2), area.y, width, area.height};
        bool selected = i == settings.page;
        bool hover = settings.accept && CheckCollisionPointRec(ui_mouse_position(), tab);
        if (hover) office_cues_point(tab);
        DrawRectangleRec(tab, selected ? theme->accent : theme->button);
        DrawRectangleLinesEx(tab, selected ? 2 : 1,
                             selected || hover ? theme->accent_border : theme->button_border);
        int cell = ui->editing.cell_width, columns = (int)width / cell - 1;
        int label = office_ui_columns(tabs[i]);
        int x = (int)(tab.x + (width - (label < columns ? label : columns) * cell) / 2);
        office_ui_text(ui, tabs[i], x, tab.y + ((int)tab.height - ui->editing.line_height) / 2,
                       columns, selected ? theme->accent_text : theme->text);
        info.settings.tabs[i] = tab;
        if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) next = i;
    }
    return next;
}

static Rectangle scroll_body(Office_UI *ui, Rectangle clip, int height) {
    int limit = height > (int)clip.height ? height - (int)clip.height : 0;
    bool hover = settings.accept && CheckCollisionPointRec(ui_mouse_position(), clip);
    if (hover) settings.offset -= (int)(ui_mouse_wheel() * WHEEL_LINES * ui->editing.line_height);
    if (settings.offset < 0) settings.offset = 0;
    if (settings.offset > limit) settings.offset = limit;
    if (limit > 0) {
        Rectangle track = {clip.x + clip.width - SCROLL_WIDTH, clip.y, SCROLL_WIDTH, clip.height};
        Rectangle thumb = scroll_thumb(track, clip.height, height, settings.offset, limit, ui->editing.line_height);
        scroll_drag(&settings.drag, track, thumb, hover && CheckCollisionPointRec(ui_mouse_position(), track),
                    &settings.offset, limit);
        DrawRectangleRec(scroll_thumb(track, clip.height, height, settings.offset, limit, ui->editing.line_height),
                         office_theme()->border_active);
        clip.width -= SCROLL_WIDTH + GAP / 2;
    } else {
        settings.drag.active = false;
    }
    return clip;
}

void office_clock_update(Office_UI *ui, Agent_Namespaces *spaces) {
    if (!settings.open) return;
    office_window_begin();
    info = (Office_Clock_Info){0};
    int button = office_settings_button_height(ui), cell = ui->editing.cell_width;
    const char *browser = agent_namespaces_browser_issue(spaces);
    int room = room_height(ui, browser), width = CLOCK_CASE_WIDTH - CLOCK_RIM;
    int fit = GetScreenWidth() - 2 * OFFICE_UI_MARGIN - CLOCK_RIM;
    Rectangle measure = {0, 0, (fit < width ? fit : width) - 2 * GAP, 0};
    int body_height = room;
    if (settings.page == OFFICE_SETTINGS_ACCOUNTS) body_height = ACCOUNT_ROWS * ui->editing.line_height;
    else if (settings.page != OFFICE_SETTINGS_ROOM)
        body_height = office_settings_body(ui, settings.page, measure, measure, false, NULL);
    int header = 2 * (button + GAP) + TAB_RULE;
    Office_UI_Case box = office_ui_case(ui, CASE_LABEL, width, body_height + header + 2 * GAP);
    Rectangle content = {box.screen.x + GAP, box.screen.y + GAP, box.screen.width - 2 * GAP, box.screen.height - 2 * GAP};
    info.area = box.outer;

    Office_Window window = {.ui = ui, .accept = settings.accept};
    float right = content.x + content.width;
    int close_y = content.y + (button - office_ui_button_height(ui)) / 2;
    info.close = office_window_from_right(&window, &right, close_y, CLOSE_LABEL);
    bool close = office_window_button(&window, CLOSE_LABEL, info.close, true, OFFICE_BUTTON_PLAIN);
    office_ui_text(ui, TITLE, content.x, content.y + (button - ui->editing.line_height) / 2,
                   ((int)content.width - (int)info.close.width) / cell, office_theme()->heading);
    Rectangle tabs_area = {content.x, content.y + button + GAP, content.width, button};
    Office_Settings_Page next = show_tabs(ui, tabs_area);
    info.page = settings.page;

    int split = content.y + header - GAP / 2;
    DrawLine((int)content.x, split, (int)(content.x + content.width), split, office_theme()->border);
    Rectangle clip = {content.x, content.y + header, content.width, content.height - header};
    if (clip.height > 0 && clip.width > SCROLL_WIDTH + GAP) {
        bool is_room = settings.page == OFFICE_SETTINGS_ROOM;
        int height = is_room ? room : office_settings_body(ui, settings.page, clip, clip, false, NULL);
        if (!is_room && height > (int)clip.height) {
            Rectangle narrow = clip;
            narrow.width -= SCROLL_WIDTH + GAP / 2;
            height = office_settings_body(ui, settings.page, narrow, narrow, false, NULL);
        }
        clip = scroll_body(ui, clip, height);
        Rectangle body = clip;
        body.y -= settings.offset;
        bool accept = settings.accept && !settings.drag.active;
        BeginScissorMode((int)clip.x, (int)clip.y, (int)clip.width, (int)clip.height);
        ui->editing.clip = &clip;
        if (is_room) draw_room_settings(ui, spaces, body, clip);
        else office_settings_body(ui, settings.page, body, clip, accept, &info.settings);
        ui->editing.clip = NULL;
        EndScissorMode();
    }
    office_ui_scanlines(ui, box.screen);
    bool outside = ui_mouse_pressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(ui_mouse_position(), box.outer);
    if (settings.accept && (close || outside || ui_key_pressed(KEY_ESCAPE))) office_clock_close();
    if (settings.open && next != settings.page) {
        settings.page = next;
        settings.offset = 0;
        settings.drag.active = false;
        office_settings_select(next);
    }
    settings.accept = true;
}
