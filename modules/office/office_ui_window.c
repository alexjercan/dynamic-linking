#define _POSIX_C_SOURCE 200809L

#include "office_ui_window.h"
#include "office_cues.h"

#include "office_theme.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define HOVER_LIGHT 0.12f
#define EDGE_SHADE -0.35f
#define SCROLL_BAR_WIDTH 3
#define WHEEL_LINES 3
#define SHORT_TIME "%H:%M"
#define SHORT_DATE "%b %d"
#define FULL_TIME "%b %d, %H:%M"

static Office_Window_Info info;
static char notice[AGENT_STATUS_CAP];
static bool notice_good;

const Office_Window_Info *office_window_info(void) {
    return &info;
}

void office_window_begin(void) {
    info.control_count = 0;
}

void office_window_say(const char *text) {
    snprintf(notice, sizeof notice, "%s", text != NULL ? text : "");
    notice_good = false;
}

void office_window_confirm(const char *text) {
    office_window_say(text);
    notice_good = true;
}

const char *office_window_error(void) {
    return notice_good ? NULL : notice;
}

const char *office_window_notice(void) {
    return notice;
}

static int limit_int(int value, int low, int high) {
    return value > high ? (high < low ? low : high) : value < low ? low : value;
}

static void remember(const Office_Window *window, const char *name, const char *item, Rectangle area) {
    if (!window->accept || info.control_count == OFFICE_WINDOW_CONTROLS) return;
    info.controls[info.control_count].name = name;
    snprintf(info.controls[info.control_count].item, OFFICE_WINDOW_ITEM_CAP, "%s", item != NULL ? item : "");
    info.controls[info.control_count++].area = area;
}

bool office_window_hover(const Office_Window *window, Rectangle area) {
    return window->accept && CheckCollisionPointRec(ui_mouse_position(), area);
}

bool office_window_clicked(const Office_Window *window, const char *name, const char *item, Rectangle area) {
    remember(window, name, item, area);
    if (office_window_hover(window, area)) office_cues_point(area);
    return office_window_hover(window, area) && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

void office_window_text(const Office_Window *window, const char *text, Rectangle area, Color color) {
    const Office_UI *ui = window->ui;
    if (area.width < ui->editing.cell_width) return;
    office_ui_text(ui, text, (int)area.x, (int)(area.y + (area.height - ui->editing.line_height) / 2),
                   (int)area.width / ui->editing.cell_width, color);
}

static bool draw_button(const Office_Window *window, const char *label, const char *item, Rectangle area,
                        bool enabled, Office_Button_Kind kind) {
    const Office_Theme *theme = office_theme();
    const struct { Color fill, border, text; } looks[] = {
        [OFFICE_BUTTON_PLAIN] = {theme->button, theme->button_border, theme->text},
        [OFFICE_BUTTON_PRIMARY] = {theme->primary, theme->primary_border, theme->primary_text},
        [OFFICE_BUTTON_DANGER] = {theme->danger, theme->danger_border, theme->danger_text},
        [OFFICE_BUTTON_DANGER_SOLID] = {theme->danger_solid, theme->danger_border, theme->primary_text},
    }, *look = &looks[enabled ? kind : OFFICE_BUTTON_PLAIN];
    int b = window->ui->border, width = office_ui_columns(label) * window->ui->editing.cell_width;
    Color fill = look->fill, text = enabled ? look->text : theme->button_border;
    if (enabled && office_window_hover(window, area)) {
        office_cues_point(area);
        bool danger = kind == OFFICE_BUTTON_DANGER;
        fill = danger ? theme->danger_solid : ColorBrightness(fill, HOVER_LIGHT);
        if (danger) text = theme->primary_text;
    }
    office_ui_box(window->ui, area, look->border, fill);
    // A dark lower edge, as on a real key.
    DrawRectangle((int)area.x + b, (int)(area.y + area.height) - 2 * b, (int)area.width - 2 * b, b, ColorBrightness(fill, EDGE_SHADE));
    office_window_text(window, label, (Rectangle){area.x + (int)(area.width - width) / 2, area.y, width, area.height}, text);
    return enabled && office_window_clicked(window, label, item, area);
}

bool office_window_button(const Office_Window *window, const char *label, Rectangle area, bool enabled, Office_Button_Kind kind) {
    return draw_button(window, label, NULL, area, enabled, kind);
}

bool office_window_row_button(const Office_Window *window, const char *label, const char *item, Rectangle area, Office_Button_Kind kind) {
    return draw_button(window, label, item, area, true, kind);
}

Rectangle office_window_from_right(const Office_Window *window, float *right, float y, const char *label) {
    Rectangle area = {.y = y, .width = office_ui_button_width(window->ui, label), .height = office_ui_button_height(window->ui)};
    area.x = *right - area.width;
    *right = area.x - OFFICE_WINDOW_GAP;
    return area;
}

static void sunken_box(const Office_UI *ui, Rectangle area, bool active) {
    office_ui_box(ui, area, active ? office_theme()->border_active : office_theme()->border, office_theme()->input);
}

void office_window_time(char out[OFFICE_WINDOW_TIME_CAP], int64_t seconds, Office_Time_Format format) {
    time_t at = (time_t)seconds, now = time(NULL);
    struct tm when, today;
    out[0] = '\0';
    if (seconds <= 0 || !localtime_r(&at, &when) || !localtime_r(&now, &today)) return;
    bool same_day = when.tm_year == today.tm_year && when.tm_yday == today.tm_yday;
    strftime(out, OFFICE_WINDOW_TIME_CAP, same_day && format != OFFICE_TIME_FULL ? SHORT_TIME : format == OFFICE_TIME_SHORT ? SHORT_DATE : FULL_TIME, &when);
}

bool office_window_choice(const Office_Window *window, const char *name, const char *label, Rectangle area, bool chosen) {
    const Office_Theme *theme = office_theme();
    int pad = window->ui->border + OFFICE_WINDOW_FIELD_PAD;
    office_ui_box(window->ui, area, chosen ? theme->accent_border : office_window_hover(window, area) ? theme->border_active : theme->border,
                  chosen ? theme->accent : theme->panel);
    office_window_text(window, label, (Rectangle){area.x + pad, area.y, area.width - pad - window->ui->border, area.height},
                       chosen ? theme->accent_text : theme->text);
    return office_window_clicked(window, name, label, area);
}

void office_window_bar(const Office_Window *window, Rectangle track, int visible, int count, int *scroll) {
    Rectangle thumb = scroll_bar(track, visible, count, window->ui->editing.line_height, office_window_hover(window, track),
                                 scroll, count - visible);
    thumb.x += thumb.width - SCROLL_BAR_WIDTH;
    thumb.width = SCROLL_BAR_WIDTH;
    DrawRectangleRec(thumb, office_theme()->border_active);
}

Office_Window_List office_window_list(const Office_Window *window, Rectangle area, int count, bool buttons,
                                      int *scroll, int *selected, bool keys) {
    int b = window->ui->border;
    Office_Window_List list = {.rows = {area.x + b, area.y + b, area.width - 2 * b, area.height - 2 * b},
                               .row_height = buttons ? office_ui_button_height(window->ui) + 2 * b : window->ui->editing.line_height};
    int visible = limit_int((int)list.rows.height / list.row_height, 1, count > 1 ? count : 1);
    sunken_box(window->ui, area, false);
    if (office_window_hover(window, area)) *scroll -= (int)ui_mouse_wheel();
    int step = window->accept && keys && count > 0 ? editor_key_step(KEY_DOWN) - editor_key_step(KEY_UP) : 0;
    if (step != 0) {
        *selected = *selected < 0 ? 0 : limit_int(*selected + step, 0, count - 1);
        *scroll = limit_int(*scroll, *selected - visible + 1, *selected);
    }
    *scroll = limit_int(*scroll, 0, count - visible);
    list.first = *scroll;
    list.end = limit_int(*scroll + visible, 0, count);
    if (count > visible) {
        list.rows.width -= OFFICE_WINDOW_BAR_SPACE;
        Rectangle track = {list.rows.x + list.rows.width, list.rows.y, OFFICE_WINDOW_BAR_SPACE, list.rows.height};
        office_window_bar(window, track, visible, count, scroll);
        list.first = *scroll;
        list.end = *scroll + visible;
    }
    return list;
}

Rectangle office_window_row(const Office_Window_List *list, int index) {
    return (Rectangle){list->rows.x, list->rows.y + (index - list->first) * list->row_height, list->rows.width, list->row_height};
}

Rectangle office_window_cut_button(const Office_Window *window, Rectangle *row, const char *label) {
    int b = window->ui->border, width = office_ui_button_width(window->ui, label);
    Rectangle area = {row->x + row->width - width - b, row->y + b, width, row->height - 2 * b};
    row->width = area.x - OFFICE_WINDOW_GAP * window->ui->scale - row->x;
    return area;
}

void office_window_draw_row(const Office_Window *window, Rectangle row, bool selected) {
    if (selected) DrawRectangleRec(row, office_theme()->accent);
    else if (office_window_hover(window, row)) DrawRectangleRec(row, office_theme()->panel);
}

/* The text can become shorter while a part of it is selected. */
static void keep_caret(Editor *editor, const char *text) {
    size_t length = strlen(text);
    if (editor->caret > length || editor->anchor > length) editor->caret = editor->anchor = length;
}

static void draw_field(const Office_Window *window, const char *name, Editor *editor, Text_Buffer buffer,
                       Rectangle area, bool multiline, bool enter_inserts_newline, const char *placeholder) {
    Office_UI *ui = window->ui;
    int width = (int)area.width - 2 * ui->border, y = (int)(multiline ? area.y + area.height : area.y);
    Text_Layout layout = {.rect = {.x = area.x + ui->border, .height = area.height},
                          .fixed_multiline_height = multiline ? (int)area.height : 0};
    keep_caret(editor, editor_buffer_text(buffer));
    office_window_clicked(window, name, NULL, area);
    if (window->accept) {
        buffer.enter_inserts_newline = enter_inserts_newline;
        editor_update(&ui->editing, editor, buffer, &layout, y, width, true, multiline, NULL);
    } else {
        editor_layout(&ui->editing, &layout, editor_buffer_text(buffer), y, width, multiline, NULL);
    }
    sunken_box(ui, area, editor->focused);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, &layout, editor_buffer_text(buffer), placeholder, true);
    editor_free_layout(&layout);
}

void office_window_field(const Office_Window *window, const char *name, Editor *editor, char *text, size_t capacity,
                         Rectangle area, bool multiline, const char *placeholder) {
    draw_field(window, name, editor, (Text_Buffer){.fixed = text, .capacity = capacity}, area, multiline, multiline, placeholder);
}

void office_window_grow_field(const Office_Window *window, const char *name, Editor *editor, Aids_String_Builder *text,
                              Rectangle area, const char *placeholder) {
    draw_field(window, name, editor, (Text_Buffer){.grow = text}, area, true, true, placeholder);
}

bool office_window_composer(const Office_Window *window, const char *name, Editor *editor, Aids_String_Builder *text,
                            Rectangle area, const char *placeholder) {
    draw_field(window, name, editor, (Text_Buffer){.grow = text}, area, true, false, placeholder);
    return window->accept && editor->focused && !ui_shift_down() && ui_enter_pressed();
}

int office_window_scroll_width(const Office_Window *window, Rectangle area) {
    return (int)area.width - 2 * (window->ui->border + OFFICE_WINDOW_GAP) - 2 * SCROLL_BAR_WIDTH;
}

Rectangle office_window_scroll(const Office_Window *window, const char *name, Rectangle area, int content, bool follow,
                               Office_Window_Scroll *scroll) {
    int inset = window->ui->border + OFFICE_WINDOW_GAP, line = window->ui->editing.line_height;
    Rectangle view = {area.x + inset, area.y + inset, office_window_scroll_width(window, area), area.height - 2 * inset};
    Rectangle track = {area.x + area.width - window->ui->border - 3 * SCROLL_BAR_WIDTH, view.y, 2 * SCROLL_BAR_WIDTH, view.height};
    int limit = content > (int)view.height ? content - (int)view.height : 0;
    sunken_box(window->ui, area, false);
    office_window_clicked(window, name, NULL, area);
    if (follow && !scroll->above) scroll->offset = limit;
    if (office_window_hover(window, area)) scroll->offset -= (int)(ui_mouse_wheel() * WHEEL_LINES * line);
    scroll->offset = limit_int(scroll->offset, 0, limit);
    if (limit > 0) {
        Rectangle thumb = scroll_thumb(track, view.height, content, scroll->offset, limit, line);
        scroll_drag(&scroll->drag, track, thumb, office_window_hover(window, track), &scroll->offset, limit);
        DrawRectangleRec(scroll_thumb(track, view.height, content, scroll->offset, limit, line), office_theme()->border_active);
    } else scroll->drag.active = false;
    scroll->above = scroll->offset < limit;
    BeginScissorMode((int)view.x, (int)view.y, (int)view.width, (int)view.height);
    return view;
}

void office_window_end_scroll(void) {
    EndScissorMode();
}

float office_window_badge(const Office_Window *window, const char *label, float right, float y, Office_Badge_Kind kind) {
    const Office_Theme *theme = office_theme();
    const struct { Color fill, border, text; } looks[] = {
        [OFFICE_BADGE_OK] = {theme->ok, theme->ok_border, theme->ok_text},
        [OFFICE_BADGE_RUN] = {theme->run, theme->run_border, theme->run_text},
        [OFFICE_BADGE_ERROR] = {theme->err, theme->err_border, theme->err_text},
    }, *look = &looks[kind];
    int cell = window->ui->editing.cell_width, text = office_ui_columns(label) * cell;
    Rectangle area = {right - text - 2 * cell, y, text + 2 * cell, window->ui->editing.line_height + 2 * window->ui->border};
    office_ui_box(window->ui, area, look->border, look->fill);
    office_window_text(window, label, (Rectangle){area.x + cell, y, text, area.height}, look->text);
    return area.x;
}

void office_window_viewer(const Office_Window *window, const char *name, Editor *editor, const char *text, Rectangle area, bool *follow) {
    Office_UI *ui = window->ui;
    int width = (int)area.width - 2 * ui->border, bottom = (int)(area.y + area.height);
    Text_Layout layout = {.rect.x = area.x + ui->border, .fixed_multiline_height = (int)area.height};
    keep_caret(editor, text);
    office_window_clicked(window, name, NULL, area);
    if (window->accept) editor_update(&ui->editing, editor, (Text_Buffer){.read_only = text}, &layout, bottom, width, true, true, NULL);
    else editor_layout(&ui->editing, &layout, text, bottom, width, true, NULL);
    if (follow != NULL) {
        int last = layout.count - layout.visible;
        bool moved = editor->focused || (office_window_hover(window, area) && ui_mouse_wheel() != 0);
        if (*follow && !moved) editor->top = last;
        *follow = editor->top >= last;
    }
    sunken_box(ui, area, editor->focused);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, &layout, text, "", true);
    editor_free_layout(&layout);
}
