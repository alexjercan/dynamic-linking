#define _POSIX_C_SOURCE 200809L

#include "office_ui_folder.h"

#include "../agent/platform.h"
#include "office_theme.h"

#include <stdlib.h>
#include <string.h>

#define PANEL_COLUMNS 62
#define PANEL_ROWS 14 // Most subfolders in view.
#define GAP 6

#define TITLE "Choose the folder of the office"
#define UP_LABEL "Up"
#define OPEN_LABEL "Open office here"
#define EMPTY_LABEL "No subfolders"
#define READ_FAILED "Could not open this folder."

static struct {
    char *path;
    FilePathList files;
    unsigned int count;  // The first files are the visible subfolders.
    int selected, top;
    const char *notice;
} folder;

static int compare_paths(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

void office_folder_close(void) {
    if (folder.path == NULL) return;
    UnloadDirectoryFiles(folder.files);
    free(folder.path);
    memset(&folder, 0, sizeof folder);
}

bool office_folder_open(const char *path) {
    char *copy = DirectoryExists(path) ? strdup(path) : NULL;
    if (copy == NULL) {
        folder.notice = READ_FAILED;
        return false;
    }
    office_folder_close();
    folder.path = copy;
    folder.files = LoadDirectoryFiles(copy);
    char **paths = folder.files.paths;
    for (unsigned int i = 0; i < folder.files.count; ++i) {
        if (GetFileName(paths[i])[0] == '.' || !DirectoryExists(paths[i])) continue;
        char *subfolder = paths[i];
        paths[i] = paths[folder.count];
        paths[folder.count++] = subfolder;
    }
    if (folder.count > 1) qsort(paths, folder.count, sizeof *paths, compare_paths);
    return true;
}

bool office_folder_is_open(void) {
    return folder.path != NULL;
}

void office_folder_notice(const char *text) {
    folder.notice = text;
}

static int clamp(int value, int low, int high) {
    return value > high ? high : value < low ? low : value;
}

static bool open_parent(void) {
    size_t length = platform_path_parent_length(folder.path, strlen(folder.path));
    char *parent = length ? strndup(folder.path, length) : NULL;
    bool opened = parent != NULL && office_folder_open(parent);
    free(parent);
    return opened;
}

const char *office_folder_update(const Office_UI *ui) {
    int line = ui->editing.line_height, cell = ui->editing.cell_width, button = office_ui_button_height(ui);
    int pad = OFFICE_UI_PAD + ui->border, last = (int)folder.count - 1;
    int width = clamp(PANEL_COLUMNS * cell, 1, GetScreenWidth() - 2 * OFFICE_UI_MARGIN), inner = width - 2 * pad;
    // The title, the path, the notice, and the buttons have a fixed height.
    int fixed = 2 * pad + 2 * line + 2 * button + 4 * GAP;
    int rows = clamp((ui->height - 2 * OFFICE_UI_MARGIN - fixed) / line, 1, PANEL_ROWS);
    Rectangle area = {(GetScreenWidth() - width) / 2, (ui->height - fixed - rows * line) / 2, width, fixed + rows * line};
    office_ui_panel(ui, area, office_theme()->border);

    int x = (int)area.x + pad, y = (int)area.y + pad;
    office_ui_text(ui, TITLE, x, y, inner / cell, office_theme()->heading);
    y += line + GAP;
    int up_width = office_ui_button_width(ui, UP_LABEL);
    bool has_parent = platform_path_parent_length(folder.path, strlen(folder.path)) > 0;
    bool up = office_ui_button(ui, UP_LABEL, (Rectangle){x, y, up_width, button}, has_parent);
    office_ui_text(ui, folder.path, x + up_width + GAP, y + ui->border, (inner - up_width - GAP) / cell, office_theme()->text);
    y += button + GAP;

    if (folder.count) {
        int movement = editor_key_step(KEY_DOWN) - editor_key_step(KEY_UP);
        folder.selected = clamp(folder.selected + movement, 0, last);
        if (movement) folder.top = clamp(folder.top, folder.selected - rows + 1, folder.selected);
        if (CheckCollisionPointRec(ui_mouse_position(), (Rectangle){x, y, inner, rows * line})) folder.top -= (int)ui_mouse_wheel();
        folder.top = clamp(folder.top, 0, clamp(last + 1 - rows, 0, last));
    } else office_ui_text(ui, EMPTY_LABEL, x, y, inner / cell, office_theme()->muted);
    int enter = folder.count && ui_key_pressed(KEY_RIGHT) ? folder.selected : -1;
    for (int i = folder.top; i < folder.top + rows && i <= last; ++i) {
        Rectangle row = {x, y + (i - folder.top) * line, inner, line};
        bool hover = CheckCollisionPointRec(ui_mouse_position(), row);
        if (hover || i == folder.selected) DrawRectangleRec(row, hover ? office_theme()->panel : office_theme()->panel);
        office_ui_text(ui, GetFileName(folder.files.paths[i]), x + GAP, (int)row.y, (inner - 2 * GAP) / cell,
                       i == folder.selected ? office_theme()->heading : office_theme()->text);
        if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) enter = i;
    }
    y += rows * line + GAP;
    if (folder.notice != NULL) office_ui_text(ui, folder.notice, x, y, inner / cell, office_theme()->heading);
    y += line + GAP;
    int open_width = office_ui_button_width(ui, OPEN_LABEL);
    bool open = office_ui_button(ui, OPEN_LABEL, (Rectangle){x + inner - open_width, y, open_width, button}, true);

    if (up || (has_parent && ui_key_pressed(KEY_BACKSPACE))) open_parent();
    else if (enter >= 0) office_folder_open(folder.files.paths[enter]);
    else if (open || ui_enter_pressed()) return folder.path;
    return NULL;
}
