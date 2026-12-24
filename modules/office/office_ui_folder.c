#define _POSIX_C_SOURCE 200809L

#include "office_ui_folder.h"
#include "office_cues.h"

#include "../agent/platform.h"
#include "office_recent.h"
#include "office_theme.h"
#include "office_ui_window.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Largest size in text cells. */
#define SCREEN_COLUMNS 134
#define SCREEN_ROWS 22
#define GAP 8
#define CARD_PAD 5
#define TAG_COLUMNS 5
#define CONFIRM_COLUMNS 5 // Between the two answers.
#define MARK_WIDTH 3      // Of the bar on the chosen card, in borders.
#define SCROLL_BAR_WIDTH 3

#define CASE_LABEL "OFFICE BUILDING DIRECTORY"
#define TITLE_START "Building Directory"
#define TITLE_SWITCH "Building Directory - Switch Office"
#define CLOSE_LABEL "X"
#define RECENT_TITLE "RECENT OFFICES"
#define FOLDER_TITLE "OPEN ANOTHER FOLDER"
#define UP_LABEL "Up"
#define ENTER_LABEL "Enter Office \u2192"
#define EVICT_LABEL "Evict..."
#define KEEP_LABEL "Keep"
#define CONFIRM_LABEL "Yes, evict"
#define RECENT_CONTROL "Recent"
#define FOLDER_CONTROL "Folder"
#define PATH_CONTROL "Path"
#define PATH_HINT "/path/to/project"
#define NO_RECENT "No recent offices yet."
#define NO_FOLDERS "No subfolders"
#define READ_FAILED "Could not read the recent offices."
#define SAVE_FAILED "Could not save the recent offices."
#define NOT_ABSOLUTE "The path must start at the root folder."

static struct {
    bool open, can_close;
    bool accept;              // False in the frame of the click that opened the window.
    bool recent_keys;         // Up and Down move in the recent offices, not in the subfolders.
    bool confirms;
    char path[PATH_MAX];      // The text of the path field. It is also the choice.
    char listed[PATH_MAX];    // The path of the list below it.
    Editor editor;
    FilePathList files;
    int count;                // The first files are the visible subfolders.
    int selected, scroll;     // In the subfolders. -1 selects none.
    int recent_scroll;
    Office_Recent recent;
    const char *notice;
} folder;

static int clamp(int value, int low, int high) {
    return value > high ? (high < low ? low : high) : value < low ? low : value;
}

static int compare_paths(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void list_folder(void) {
    if (folder.files.paths != NULL) UnloadDirectoryFiles(folder.files);
    folder.files = (FilePathList){0};
    folder.count = folder.scroll = 0;
    folder.selected = -1;
    folder.confirms = false;
    folder.notice = NULL;
    strcpy(folder.listed, folder.path);
    if (!platform_path_is_absolute(folder.path) || !DirectoryExists(folder.path)) return;
    folder.files = LoadDirectoryFiles(folder.path);
    char **paths = folder.files.paths;
    for (unsigned int i = 0; i < folder.files.count; ++i) {
        if (GetFileName(paths[i])[0] == '.' || !DirectoryExists(paths[i])) continue;
        char *subfolder = paths[i];
        paths[i] = paths[folder.count];
        paths[folder.count++] = subfolder;
    }
    if (folder.count > 1) qsort(paths, (size_t)folder.count, sizeof *paths, compare_paths);
}

/* Choose the first length bytes of path. The folder can be gone from the disk: it is still the choice, so
 * that the user can evict it. */
static void go_to(const char *path, size_t length) {
    if (length >= sizeof folder.path) length = sizeof folder.path - 1;
    memmove(folder.path, path, length);  // path can be the choice itself.
    folder.path[length] = '\0';
    folder.editor = (Editor){.caret = length, .anchor = length};
    list_folder();
}

static size_t parent_length(void) {
    return platform_path_parent_length(folder.path, strlen(folder.path));
}

static bool load_recent(void) {
    if (office_recent_load(&folder.recent)) return true;
    TraceLog(LOG_ERROR, "OFFICE: %s", READ_FAILED);
    return false;
}

void office_folder_open(const char *path, bool can_close) {
    office_folder_close();
    folder.open = true;
    folder.can_close = can_close;
    bool loaded = load_recent();
    folder.recent_keys = folder.recent.count > 0;
    if (!can_close && folder.recent.count) path = folder.recent.paths[0];
    go_to(path, strlen(path));
    if (!loaded) folder.notice = READ_FAILED;
}

void office_folder_close(void) {
    if (!folder.open) return;
    if (folder.files.paths != NULL) UnloadDirectoryFiles(folder.files);
    office_recent_free(&folder.recent);
    memset(&folder, 0, sizeof folder);
    office_window_begin();
}

bool office_folder_is_open(void) {
    return folder.open;
}

const char *office_folder_last(void) {
    return folder.recent.count ? folder.recent.paths[0] : NULL;
}

void office_folder_notice(const char *text) {
    folder.notice = text;
}

Office_Folder_Info office_folder_info(void) {
    return (Office_Folder_Info){folder.path, folder.notice, folder.recent.count, folder.confirms};
}

/* The recent office in the path field, or -1. */
static int chosen_recent(void) {
    for (size_t i = 0; i < folder.recent.count; ++i)
        if (strcmp(folder.recent.paths[i], folder.path) == 0) return (int)i;
    return -1;
}

/* A root folder has no name. */
static const char *folder_name(const char *path) {
    const char *name = GetFileName(path);
    return *name ? name : path;
}

static void evict(void) {
    folder.confirms = false;
    if (!office_recent_remove(folder.path)) {
        folder.notice = SAVE_FAILED;
        return;
    }
    TraceLog(LOG_INFO, "OFFICE: Evicted %s", folder.path);
    bool loaded = load_recent();
    if (folder.recent.count) go_to(folder.recent.paths[0], strlen(folder.recent.paths[0]));
    else folder.recent_keys = false;
    if (!loaded) folder.notice = READ_FAILED;
}

static void draw_rule(const Office_UI *ui, Rectangle content, float y, Color color) {
    DrawRectangle((int)content.x, (int)y, (int)content.width, ui->border, color);
}

static void draw_door(const Office_UI *ui, Rectangle area) {
    const Office_Theme *theme = office_theme();
    int b = ui->border;
    office_ui_box(ui, area, theme->heading, theme->button);
    DrawRectangle((int)(area.x + area.width) - 3 * b, (int)(area.y + area.height / 2), b, b, theme->heading);
}

static void draw_card(const Office_Window *window, Rectangle card, int index, bool chosen) {
    const Office_Theme *theme = office_theme();
    const Office_UI *ui = window->ui;
    const char *path = folder.recent.paths[index];
    int b = ui->border, line = ui->editing.line_height, pad = CARD_PAD + b;
    bool hover = office_window_hover(window, card);
    office_ui_box(ui, card, chosen || hover ? theme->accent_border : theme->border, chosen ? theme->accent : theme->panel);
    if (chosen) DrawRectangleRec((Rectangle){card.x + b, card.y + b, MARK_WIDTH * b, card.height - 2 * b}, theme->accent_border);

    // The newest office is on the top floor.
    const char *floor = TextFormat("F%d", (int)folder.recent.count - index);
    int cell = ui->editing.cell_width, width = office_ui_columns(floor) * cell, height = line + 2 * CARD_PAD;
    Rectangle tag = {card.x + pad + MARK_WIDTH * b, card.y + (int)(card.height - height) / 2, TAG_COLUMNS * cell, height};
    office_ui_box(ui, tag, chosen ? theme->accent_border : theme->border, theme->input);
    office_window_text(window, floor, (Rectangle){tag.x + (int)(tag.width - width) / 2, tag.y, width, tag.height}, theme->heading);

    float x = tag.x + tag.width + GAP;
    Rectangle text = {x, card.y + pad, card.x + card.width - pad - x, line};
    office_window_text(window, folder_name(path), text, chosen ? theme->accent_text : theme->heading);
    text.y += line;
    office_window_text(window, path, text, chosen ? theme->accent_text : theme->muted);
}

/* Returns the office of a click or a key, or -1. */
static int update_recent(const Office_Window *window, Rectangle area, bool keys) {
    const Office_UI *ui = window->ui;
    int count = (int)folder.recent.count, chosen = chosen_recent(), result = -1;
    if (count == 0) {
        office_window_text(window, NO_RECENT, (Rectangle){area.x, area.y, area.width, ui->editing.line_height}, office_theme()->muted);
        return -1;
    }
    int height = 2 * (ui->editing.line_height + CARD_PAD + ui->border), step = height + GAP;
    int visible = clamp(((int)area.height + GAP) / step, 1, count);
    int movement = window->accept && keys ? editor_key_step(KEY_DOWN) - editor_key_step(KEY_UP) : 0;
    if (movement) {
        int next = chosen < 0 ? 0 : clamp(chosen + movement, 0, count - 1);
        folder.recent_scroll = clamp(folder.recent_scroll, next - visible + 1, next);
        if (next != chosen) result = next;
    }
    if (office_window_hover(window, area)) folder.recent_scroll -= (int)ui_mouse_wheel();
    folder.recent_scroll = clamp(folder.recent_scroll, 0, count - visible);
    if (count > visible) {
        float thumb = area.height * visible / count;
        DrawRectangleRec((Rectangle){area.x + area.width - SCROLL_BAR_WIDTH,
                                     area.y + (area.height - thumb) * folder.recent_scroll / (count - visible), SCROLL_BAR_WIDTH, thumb},
                         office_theme()->border_active);
        area.width -= 3 * SCROLL_BAR_WIDTH;
    }
    for (int i = 0; i < visible; ++i) {
        int index = folder.recent_scroll + i;
        Rectangle card = {area.x, area.y + i * step, area.width, height};
        draw_card(window, card, index, index == chosen);
        if (office_window_clicked(window, RECENT_CONTROL, folder_name(folder.recent.paths[index]), card)) result = index;
    }
    return result;
}

/* Returns the subfolder to go into, or -1. */
static int update_folders(const Office_Window *window, Rectangle area, bool keys) {
    Office_Window_List list = office_window_list(window, area, folder.count, false, &folder.scroll, &folder.selected, keys);
    int result = keys && window->accept && folder.selected >= 0 && ui_key_pressed(KEY_RIGHT) ? folder.selected : -1;
    if (folder.count == 0) {
        Rectangle row = office_window_row(&list, 0);
        row.x += GAP;
        office_window_text(window, NO_FOLDERS, row, office_theme()->muted);
    }
    for (int i = list.first; i < list.end; ++i) {
        Rectangle row = office_window_row(&list, i);
        const char *name = GetFileName(folder.files.paths[i]);
        bool selected = i == folder.selected;
        office_window_draw_row(window, row, selected);
        office_window_text(window, name, (Rectangle){row.x + GAP, row.y, row.width - 2 * GAP, row.height},
                           selected ? office_theme()->accent_text : office_theme()->text);
        if (office_window_clicked(window, FOLDER_CONTROL, name, row)) result = i;
    }
    return result;
}

/* The question takes the place of the other buttons, so one click cannot evict. */
static void draw_question(const Office_Window *window, Rectangle footer) {
    float right = footer.x + footer.width;
    Rectangle yes = office_window_from_right(window, &right, footer.y, CONFIRM_LABEL);
    right -= CONFIRM_COLUMNS * window->ui->editing.cell_width;
    Rectangle keep = office_window_from_right(window, &right, footer.y, KEEP_LABEL);
    office_window_text(window, TextFormat("Evict %s?", folder_name(folder.path)),
                       (Rectangle){footer.x, footer.y, right - footer.x, footer.height}, office_theme()->danger_text);
    if (office_window_button(window, KEEP_LABEL, keep, true, OFFICE_BUTTON_PLAIN)) folder.confirms = false;
    if (office_window_button(window, CONFIRM_LABEL, yes, true, OFFICE_BUTTON_DANGER_SOLID)) evict();
}

/* Returns true to enter the office. */
static bool draw_footer(const Office_Window *window, Rectangle footer) {
    float right = footer.x + footer.width;
    Rectangle enter = office_window_from_right(window, &right, footer.y, ENTER_LABEL);
    Rectangle ask = {footer.x, footer.y, office_ui_button_width(window->ui, EVICT_LABEL), footer.height};
    float x = ask.x + ask.width + GAP;
    office_cues_error(folder.notice);
    if (folder.notice != NULL)
        office_window_text(window, folder.notice, (Rectangle){x, footer.y, right - x, footer.height}, office_theme()->danger_text);
    if (office_window_button(window, EVICT_LABEL, ask, chosen_recent() >= 0, OFFICE_BUTTON_DANGER)) folder.confirms = true;
    return office_window_button(window, ENTER_LABEL, enter, *folder.path != '\0', OFFICE_BUTTON_PRIMARY);
}

const char *office_folder_update(Office_UI *ui) {
    const Office_Theme *theme = office_theme();
    int line = ui->editing.line_height, button = office_ui_button_height(ui);
    Office_Window window = {.ui = ui, .accept = folder.accept};
    folder.accept = true;
    office_window_begin();
    Office_UI_Case box = office_ui_case(ui, CASE_LABEL, SCREEN_COLUMNS * ui->editing.cell_width, SCREEN_ROWS * line);
    Rectangle content = {box.screen.x + GAP, box.screen.y + GAP, box.screen.width - 2 * GAP, box.screen.height - 2 * GAP};

    float right = content.x + content.width, y = content.y;
    bool close = false;
    if (folder.can_close)
        close = office_window_button(&window, CLOSE_LABEL, office_window_from_right(&window, &right, y, CLOSE_LABEL), true, OFFICE_BUTTON_PLAIN);
    Rectangle door = {content.x, y, button * 2 / 3, button};
    draw_door(ui, door);
    float x = door.x + door.width + GAP;
    office_window_text(&window, folder.can_close ? TITLE_SWITCH : TITLE_START, (Rectangle){x, y, right - x, button}, theme->heading);
    y += button + GAP;
    draw_rule(ui, content, y, theme->border);
    y += ui->border + GAP;

    // Tab changes the list that has the keys. The path field takes them while it has the focus.
    if (window.accept && ui_key_pressed(KEY_TAB)) {
        folder.recent_keys = !folder.recent_keys && folder.recent.count > 0;
        folder.editor.focused = false;
    }
    bool typing = folder.editor.focused, recent_keys = !typing && folder.recent_keys, folder_keys = !typing && !folder.recent_keys;
    Rectangle footer = {content.x, content.y + content.height - button, content.width, button};
    float bottom = footer.y - 2 * GAP - ui->border;
    int width = ((int)content.width - 2 * GAP) / 2;
    Rectangle left = {content.x, y, width, line}, pane = {content.x + content.width - width, y, width, line};
    office_window_text(&window, RECENT_TITLE, left, recent_keys ? theme->heading : theme->muted);
    office_window_text(&window, FOLDER_TITLE, pane, folder_keys ? theme->heading : theme->muted);
    y += line + GAP / 2;

    int recent = update_recent(&window, (Rectangle){left.x, y, width, bottom - y}, recent_keys);
    int up_width = office_ui_button_width(ui, UP_LABEL);
    bool has_parent = parent_length() > 0;
    bool up = office_window_button(&window, UP_LABEL, (Rectangle){pane.x, y, up_width, button}, has_parent, OFFICE_BUTTON_PLAIN);
    office_window_field(&window, PATH_CONTROL, &folder.editor, folder.path, sizeof folder.path,
                        (Rectangle){pane.x + up_width + GAP, y, width - up_width - GAP, button}, false, PATH_HINT);
    if (strcmp(folder.path, folder.listed) != 0) list_folder();  // The user typed.
    y += button + GAP;
    int enter = update_folders(&window, (Rectangle){pane.x, y, width, bottom - y}, folder_keys);
    draw_rule(ui, content, bottom + GAP, folder.confirms ? theme->danger_border : theme->border);

    // During the question, Enter does nothing and Escape keeps the office.
    bool asked = folder.confirms, chosen = false, escape = window.accept && ui_key_pressed(KEY_ESCAPE);
    if (asked) draw_question(&window, footer);
    else chosen = draw_footer(&window, footer) || (window.accept && ui_enter_pressed() && *folder.path != '\0');
    office_ui_scanlines(ui, box.screen);
    if (asked && escape) folder.confirms = false;

    bool outside = window.accept && ui_mouse_pressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(ui_mouse_position(), box.outer);
    if (folder.can_close && (close || outside || (escape && !asked))) {
        office_folder_close();
        return NULL;
    }
    if (up || (!typing && window.accept && has_parent && ui_key_pressed(KEY_BACKSPACE))) {
        folder.recent_keys = false;
        go_to(folder.path, parent_length());
    } else if (enter >= 0) {
        folder.recent_keys = false;
        char next[PATH_MAX];  // The list with the path goes away.
        snprintf(next, sizeof next, "%s", folder.files.paths[enter]);
        go_to(next, strlen(next));
    } else if (recent >= 0) {
        folder.recent_keys = true;
        go_to(folder.recent.paths[recent], strlen(folder.recent.paths[recent]));
    } else if (chosen) {
        if (platform_path_is_absolute(folder.path)) return folder.path;
        folder.notice = NOT_ABSOLUTE;
    }
    return NULL;
}
