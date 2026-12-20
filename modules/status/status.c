#define _POSIX_C_SOURCE 200809L

#include "../../src/module.h"
#include "../../src/ui.h"

#include <stdlib.h>
#include <string.h>

#define TEXT_SIZE 19
#define PICKER_TITLE_SIZE 29
#define MARGIN 16
#define TEXT_INSET 10
#define ROW_HEIGHT 26
#define BUTTON_WIDTH 28
#define BUTTON_GAP 4
#define DOT_RADIUS 4
#define PICKER_TOP 104
#define PICKER_ROW_HEIGHT 28
#define SOURCE_EXTENSION ".c"
#define MODULE_ABI_HEADER "src/module.h"
#define DIRECTORY_SUFFIX "/"
#define PICKER_DUPLICATE "Module already registered."
#define PICKER_REJECTED "Could not queue registration."
#define PICKER_OPEN_FAILED "Could not open folder."

static Font font;
static bool tried_font, font_ready;
static size_t first;

static struct {
    char *directory;
    FilePathList files;
    unsigned int count, selected, first;
    const char *notice;
} picker;

static void picker_close(void) {
    if (picker.directory != NULL) {
        UnloadDirectoryFiles(picker.files);
        free(picker.directory);
    }
    memset(&picker, 0, sizeof picker);
}

__attribute__((destructor)) static void unload(void) {
    picker_close();
    if (font_ready) UnloadFont(font);
}

static void text(const char *label, int x, int y, Color color) {
    DrawTextEx(font, label, (Vector2){x, y}, TEXT_SIZE, 0, color);
}

static bool hovered(Rectangle box) {
    return CheckCollisionPointRec(GetMousePosition(), box);
}

static bool button(Rectangle box, const char *label, bool enabled) {
    bool hover = enabled && hovered(box);
    Color fill = !enabled ? clanker_gruber.panel : hover ? clanker_gruber.hover : clanker_gruber.surface;
    DrawRectangleRec(box, fill);
    float width = MeasureTextEx(font, label, TEXT_SIZE, 0).x;
    text(label, (int)(box.x + (box.width - width) / 2),
         (int)(box.y + (box.height - TEXT_SIZE) / 2),
         enabled ? clanker_gruber.text : clanker_gruber.disabled);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static int compare_paths(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void picker_open(const char *directory) {
    char *path = strdup(directory);
    if (path == NULL) {
        picker.notice = PICKER_OPEN_FAILED;
        return;
    }
    picker_close();
    picker.directory = path;
    picker.files = LoadDirectoryFiles(path);
    char **paths = picker.files.paths;
    for (unsigned int i = 0; i < picker.files.count; ++i) {
        if (DirectoryExists(paths[i]) || IsFileExtension(paths[i], SOURCE_EXTENSION)) {
            char *entry = paths[i];
            paths[i] = paths[picker.count];
            paths[picker.count++] = entry;
        }
    }
    if (picker.count > 1) qsort(paths, picker.count, sizeof *paths, compare_paths);
}

static void picker_choose(const struct ClankerHost *host, const char *path) {
    if (DirectoryExists(path)) {
        picker_open(path);
        return;
    }
    const char *cwd = GetWorkingDirectory();
    size_t length = strlen(cwd);
    const char *source = strncmp(path, cwd, length) == 0 && path[length] == '/'
                         ? path + length + 1 : path;
    if (source[0] == '-' || source[0] == '@') source = path;
    for (size_t i = 0; i < host->target_count; ++i) {
        if (strcmp(source, host->targets[i].source) == 0) {
            picker.notice = PICKER_DUPLICATE;
            return;
        }
    }
    const char *files[] = {source, MODULE_ABI_HEADER};
    const struct ClankerCommand command = {
        .kind = CLANKER_REGISTER,
        .registration = {.files = files, .file_count = sizeof files / sizeof files[0]},
    };
    if (host->execute(host->context, &command)) picker_close();
    else picker.notice = PICKER_REJECTED;
}

static void draw_picker(const struct ClankerHost *host, int bar_y) {
    int width = GetScreenWidth() - 2 * MARGIN;
    int rows = (bar_y - PICKER_TOP - MARGIN) / PICKER_ROW_HEIGHT;
    if (rows < 1) return;
    DrawRectangle(0, 0, GetScreenWidth(), bar_y, clanker_gruber.bg);
    DrawTextEx(font, "Add a C module", (Vector2){MARGIN, MARGIN}, PICKER_TITLE_SIZE, 0,
               clanker_gruber.text);
    if (button((Rectangle){MARGIN + width - 88, MARGIN, 88, 30}, "Cancel", true) ||
        IsKeyPressed(KEY_ESCAPE)) {
        picker_close();
        return;
    }
    if (button((Rectangle){MARGIN, 56, 76, 30}, "Up", true) || IsKeyPressed(KEY_BACKSPACE)) {
        const char *parent = GetPrevDirectoryPath(picker.directory);
        if (DirectoryExists(parent)) picker_open(parent);
        return;
    }
    BeginScissorMode(MARGIN + 88, 56, width - 88, 30);
    text(picker.notice != NULL ? picker.notice : picker.directory, MARGIN + 88, 63,
         picker.notice != NULL ? clanker_gruber.accent : clanker_gruber.muted);
    EndScissorMode();
    if (picker.count == 0) {
        text("No C sources or folders here.", MARGIN, PICKER_TOP, clanker_gruber.muted);
        return;
    }
    if (IsKeyPressed(KEY_ENTER)) {
        picker_choose(host, picker.files.paths[picker.selected]);
        return;
    }
    if (IsKeyPressed(KEY_UP) && picker.selected > 0) --picker.selected;
    if (IsKeyPressed(KEY_DOWN) && picker.selected + 1 < picker.count) ++picker.selected;
    if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_DOWN)) {
        if (picker.selected < picker.first) picker.first = picker.selected;
        if (picker.selected >= picker.first + (unsigned int)rows) {
            picker.first = picker.selected - (unsigned int)rows + 1;
        }
    }
    int start = (int)picker.first - (int)GetMouseWheelMove();
    int max_first = picker.count > (unsigned int)rows ? (int)picker.count - rows : 0;
    picker.first = start < 0 ? 0u : (unsigned int)(start > max_first ? max_first : start);
    for (int row = 0; row < rows && picker.first + (unsigned int)row < picker.count; ++row) {
        unsigned int i = picker.first + (unsigned int)row;
        const char *path = picker.files.paths[i];
        Rectangle box = {MARGIN, PICKER_TOP + row * PICKER_ROW_HEIGHT, width, PICKER_ROW_HEIGHT};
        bool hover = hovered(box);
        bool selected = i == picker.selected;
        DrawRectangleRec(box, hover ? clanker_gruber.hover :
                               selected ? clanker_gruber.selected : clanker_gruber.surface);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            picker_choose(host, path);
            return;
        }
        BeginScissorMode((int)box.x, (int)box.y, width, PICKER_ROW_HEIGHT);
        text(TextFormat("%s%s", GetFileName(path), DirectoryExists(path) ? DIRECTORY_SUFFIX : ""),
             MARGIN + TEXT_INSET, (int)box.y + 6,
             selected ? clanker_gruber.accent : clanker_gruber.text);
        EndScissorMode();
    }
}

static void draw_targets(const struct ClankerHost *host, size_t active, int bar_y) {
    int available = (bar_y - MARGIN) / ROW_HEIGHT - 2;
    if (available < 1) return;
    size_t rows = host->target_count < (size_t)available ? host->target_count : (size_t)available;
    size_t last_first = host->target_count - rows;
    if (first > last_first) first = last_first;
    float wheel = GetMouseWheelMove();
    if (wheel > 0 && first > 0) --first;
    if (wheel < 0 && first < last_first) ++first;
    int width = GetScreenWidth() - 2 * MARGIN;
    int top = bar_y - ((int)rows + 2) * ROW_HEIGHT;
    DrawRectangle(MARGIN, top, width, bar_y - top, clanker_gruber.panel);
    text(TextFormat("%zu active / %zu registered", active, host->target_count),
         MARGIN + TEXT_INSET, top + 5, clanker_gruber.text);
    if (rows == 0) return;
    BeginScissorMode(MARGIN + TEXT_INSET, top + ROW_HEIGHT, width - 2 * TEXT_INSET,
                     (int)rows * ROW_HEIGHT);
    for (size_t i = 0; i < rows; ++i) {
        const struct ClankerTargetStatus *target = &host->targets[first + i];
        int y = top + ((int)i + 1) * ROW_HEIGHT;
        DrawCircle(MARGIN + TEXT_INSET + DOT_RADIUS, y + ROW_HEIGHT / 2, DOT_RADIUS,
                   target->active ? clanker_gruber.accent : clanker_gruber.muted);
        text(TextFormat("%s - %s", target->source, target->state),
             MARGIN + 2 * TEXT_INSET + DOT_RADIUS, y + 5, clanker_gruber.text);
    }
    EndScissorMode();
    if (rows < host->target_count) {
        text(TextFormat("%zu-%zu of %zu  |  Scroll to see more", first + 1, first + rows,
                        host->target_count), MARGIN + TEXT_INSET, bar_y - ROW_HEIGHT + 5,
             clanker_gruber.muted);
    }
}

static bool overlay(const struct ClankerHost *host) {
    if (!tried_font) {
        tried_font = true;
        font_ready = clanker_load_ui_font(&font, CLANKER_FONT_ATLAS_SIZE, CLANKER_FONT_PATH);
    }
    if (!font_ready) return false;
    size_t active = 0;
    for (size_t i = 0; i < host->target_count; ++i) active += host->targets[i].active;
    int width = GetScreenWidth(), bar_y = GetScreenHeight() - CLANKER_STATUS_HEIGHT;
    DrawRectangle(0, bar_y, width, CLANKER_STATUS_HEIGHT, clanker_gruber.panel);
    const char *label = TextFormat("Modules active: %zu", active);
    int label_width = (int)MeasureTextEx(font, label, TEXT_SIZE, 0).x;
    DrawCircle(MARGIN, bar_y + CLANKER_STATUS_HEIGHT / 2, DOT_RADIUS,
               active > 0 ? clanker_gruber.accent : clanker_gruber.muted);
    int label_y = bar_y + (CLANKER_STATUS_HEIGHT - TEXT_SIZE) / 2;
    text(label, MARGIN + 12, label_y, clanker_gruber.text);
    Rectangle plus = {width - BUTTON_WIDTH - BUTTON_GAP, bar_y + 2,
                      BUTTON_WIDTH, CLANKER_STATUS_HEIGHT - 4};
    Rectangle status = {0, bar_y, label_width + MARGIN * 2, CLANKER_STATUS_HEIGHT};
    if (button(plus, "+", picker.directory == NULL)) picker_open(GetWorkingDirectory());
    if (picker.directory != NULL) {
        draw_picker(host, bar_y);
    } else if (hovered(status)) {
        draw_targets(host, active, bar_y);
    } else if (picker.notice != NULL) {
        // An initial open can fail before the picker has a directory.
        text(picker.notice, MARGIN + label_width + 36, label_y, clanker_gruber.accent);
    }
    return picker.directory != NULL;
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {.abi = CLANKER_ABI, .overlay = overlay};
    return &module;
}
