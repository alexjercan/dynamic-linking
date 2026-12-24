#include "office_ui_window.h"

#include "office_theme.h"

#include <stdio.h>
#include <string.h>

#define HOVER_LIGHT 0.12f
#define EDGE_SHADE -0.35f
#define SCROLL_BAR_WIDTH 3

static Office_Window_Info info;
static char notice[AGENT_STATUS_CAP];

const Office_Window_Info *office_window_info(void) {
    return &info;
}

void office_window_begin(void) {
    info.control_count = 0;
}

void office_window_say(const char *text) {
    snprintf(notice, sizeof notice, "%s", text != NULL ? text : "");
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

bool office_window_row_button(const Office_Window *window, const char *label, const char *item, Rectangle area) {
    return draw_button(window, label, item, area, true, OFFICE_BUTTON_DANGER);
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

bool office_window_choice(const Office_Window *window, const char *name, const char *label, Rectangle area, bool chosen) {
    const Office_Theme *theme = office_theme();
    int pad = window->ui->border + OFFICE_WINDOW_FIELD_PAD;
    office_ui_box(window->ui, area, chosen ? theme->accent_border : office_window_hover(window, area) ? theme->border_active : theme->border,
                  chosen ? theme->accent : theme->panel);
    office_window_text(window, label, (Rectangle){area.x + pad, area.y, area.width - pad - window->ui->border, area.height},
                       chosen ? theme->accent_text : theme->text);
    return office_window_clicked(window, name, label, area);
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
        float height = list.rows.height * visible / count;
        list.rows.width -= 2 * SCROLL_BAR_WIDTH;
        DrawRectangleRec((Rectangle){list.rows.x + list.rows.width + SCROLL_BAR_WIDTH,
                                     list.rows.y + (list.rows.height - height) * *scroll / (count - visible), SCROLL_BAR_WIDTH, height},
                         office_theme()->border_active);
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

void office_window_field(const Office_Window *window, const char *name, Editor *editor, char *text, size_t capacity,
                         Rectangle area, bool multiline, const char *placeholder) {
    Office_UI *ui = window->ui;
    int width = (int)area.width - 2 * ui->border, y = (int)(multiline ? area.y + area.height : area.y);
    Text_Layout layout = {.rect = {.x = area.x + ui->border, .height = area.height},
                          .fixed_multiline_height = multiline ? (int)area.height : 0};
    keep_caret(editor, text);
    office_window_clicked(window, name, NULL, area);
    if (window->accept) {
        Text_Buffer buffer = {.fixed = text, .capacity = capacity, .enter_inserts_newline = multiline};
        editor_update(&ui->editing, editor, buffer, &layout, y, width, true, multiline, NULL);
    } else {
        editor_layout(&ui->editing, &layout, text, y, width, multiline, NULL);
    }
    sunken_box(ui, area, editor->focused);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, &layout, text, placeholder, true);
    editor_free_layout(&layout);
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
