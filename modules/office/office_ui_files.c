#include "office_ui_files.h"

#include "../agent/chat_file.h"
#include "office_theme.h"
#include "office_tool.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#define LIST_PERCENT 52
#define OWNER_COLUMNS 8
#define FACTS_CAP 128
#define DETACH "\u00d7 Detach"
#define REFRESH_SECONDS 0.5
#define OPEN_ERROR "Could not open the file in its default application."
#define ALLOCATION_ERROR "Could not allocate the file list."

typedef struct {
    uint32_t agent;
    int64_t presented;  // Unix time in seconds, or zero.
    size_t order;       // By desk, and newest first for each agent.
    char path[PATH_MAX];
} Row;

static struct {
    Aids_Array rows;       // Row. Newest first.
    double refreshed;
    uint32_t agent;        // The selected file. An empty path means the first one of the list.
    char path[PATH_MAX];
    int scroll;
    Editor viewer;
    const Chat_File *shown;
    char facts[FACTS_CAP];
} printer;

void office_files_open(void) {
    aids_array_init(&printer.rows, sizeof(Row));
    printer.refreshed = -REFRESH_SECONDS;
}

void office_files_close(void) {
    aids_array_free(&printer.rows);
    memset(&printer, 0, sizeof printer);
    chat_file_invalidate();
}

void office_files_unload(void) {
    chat_file_clear();
}

const char *office_files_text(void) {
    return printer.shown != NULL ? printer.shown->text : NULL;
}

int office_files_scroll(void) {
    return printer.viewer.top;
}

int office_files_image_width(void) {
    return printer.shown != NULL && printer.shown->texture.id ? printer.shown->width : 0;
}

const char *office_files_facts(void) {
    return printer.shown != NULL ? printer.facts : NULL;
}

static const char *const kind_names[OFFICE_FILE_KIND_COUNT] = {
    [OFFICE_FILE_OTHER] = "File", [OFFICE_FILE_WEB] = "Web page", [OFFICE_FILE_IMAGE] = "Image", [OFFICE_FILE_VIDEO] = "Video",
    [OFFICE_FILE_AUDIO] = "Sound", [OFFICE_FILE_TEXT] = "Text", [OFFICE_FILE_PDF] = "PDF", [OFFICE_FILE_DATA] = "Data",
    [OFFICE_FILE_CODE] = "Code", [OFFICE_FILE_ARCHIVE] = "Archive",
};

static Office_File_Kind file_kind(const char *path) {
    static const struct { Office_File_Kind kind; const char *extensions; } known[] = {
        {OFFICE_FILE_WEB, ".html;.htm;.xhtml"},
        {OFFICE_FILE_IMAGE, ".svg;.ico;.avif"},
        {OFFICE_FILE_AUDIO, ".wav;.mp3;.ogg;.flac;.m4a;.opus"},
        {OFFICE_FILE_PDF, ".pdf"},
        {OFFICE_FILE_DATA, ".json;.jsonl;.csv;.tsv;.toml;.yaml;.yml;.xml;.ini;.db;.sqlite;.xlsx;.ods"},
        {OFFICE_FILE_ARCHIVE, ".zip;.tar;.gz;.tgz;.xz;.bz2;.zst;.7z;.rar;.xpi"},
    };
    const char *name = chat_file_name(path);
    for (size_t i = 0; i < sizeof known / sizeof *known; ++i)
        if (IsFileExtension(name, known[i].extensions)) return known[i].kind;
    switch (chat_file_type(path)) {
    case FILE_IMAGE: return OFFICE_FILE_IMAGE;
    case FILE_VIDEO: return OFFICE_FILE_VIDEO;
    case FILE_SOURCE: return OFFICE_FILE_CODE;
    case FILE_TEXT:
    case FILE_MARKDOWN: return OFFICE_FILE_TEXT;
    case FILE_OTHER: break;
    }
    return OFFICE_FILE_OTHER;
}

typedef struct {
    Aids_Array *rows;
    uint32_t agent;
} Target;

static bool add_path(void *context, const char *path) {
    const Target *target = context;
    Row row = {.agent = target->agent};
    if (strlen(path) >= sizeof row.path) return false;
    strcpy(row.path, path);
    return aids_array_append(target->rows, &row) == AIDS_OK;
}

/* Turn the files of one agent around, and keep only the newest entry of each path. */
static bool add_newest(const Aids_Array *files) {
    const Row *items = (const Row *)files->items;
    size_t start = printer.rows.count;
    for (size_t i = files->count; i-- > 0;) {
        const Row *rows = (const Row *)printer.rows.items;
        bool known = false;
        for (size_t j = start; j < printer.rows.count && !known; ++j) known = strcmp(rows[j].path, items[i].path) == 0;
        if (!known && aids_array_append(&printer.rows, &items[i]) != AIDS_OK) return false;
    }
    return true;
}

/* Newest first. Files of the same second keep their order, and files without a time are last. */
static int compare_rows(const void *a, const void *b) {
    const Row *left = a, *right = b;
    if (left->presented != right->presented) return left->presented < right->presented ? 1 : -1;
    return (left->order > right->order) - (left->order < right->order);
}

static void refresh(const Office_Window *window) {
    double now = GetTime();
    if (now - printer.refreshed < REFRESH_SECONDS) return;
    printer.refreshed = now;
    printer.rows.count = 0;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *agent = &window->sim->workers[i].info;
        if (!agent->id) continue;
        Aids_Array files;
        aids_array_init(&files, sizeof(Row));
        if (!agent_namespaces_files(window->spaces, window->folder, agent->id, add_path, &(Target){&files, agent->id}))
            office_window_say(TextFormat("Could not read the files of %s.", agent->name));
        for (size_t f = 0; f < files.count; ++f) {
            Row *row = (Row *)files.items + f;
            row->presented = agent_namespaces_file_time(window->spaces, window->folder, agent->id, row->path);
        }
        if (!add_newest(&files)) office_window_say(ALLOCATION_ERROR);
        aids_array_free(&files);
    }
    Row *rows = (Row *)printer.rows.items;
    for (size_t i = 0; i < printer.rows.count; ++i) rows[i].order = i;
    if (printer.rows.count > 1) qsort(rows, printer.rows.count, sizeof *rows, compare_rows);
}

static const char *owner_name(const Office_Window *window, uint32_t agent) {
    const Office_Worker *worker = office_sim_worker(window->sim, agent);
    return worker != NULL ? worker->info.name : "";
}

static void draw_preview(const Office_Window *window, const Chat_File *file, Rectangle area) {
    const char *problem = NULL;
    if (file == NULL) problem = "Loading...";
    else if (file->texture.id) {
        float scale = window->ui->scale;
        if (scale > area.width / file->width) scale = area.width / file->width;
        if (scale > area.height / file->height) scale = area.height / file->height;
        Rectangle target = {.width = file->width * scale, .height = file->height * scale};
        target.x = area.x + (int)(area.width - target.width) / 2;
        target.y = area.y + (int)(area.height - target.height) / 2;
        DrawTexturePro(file->texture, (Rectangle){0, 0, file->width, file->height}, target, (Vector2){0}, 0, WHITE);
        return;
    } else if (file->text != NULL) {
        office_window_viewer(window, "Preview", &printer.viewer, file->text, area, NULL);
        return;
    } else problem = file->type == FILE_VIDEO && file->available ? "Click Open to play this video." : file->status;
    office_window_text(window, problem != NULL ? problem : "", (Rectangle){area.x, area.y, area.width, window->ui->editing.line_height}, office_theme()->muted);
}

static void draw_file(const Office_Window *window, const char *path, int64_t presented, Rectangle area) {
    Office_UI *ui = window->ui;
    chat_file_request(path);
    const Chat_File *file = chat_file_find(path);
    printer.shown = file;
    int button = office_ui_button_height(ui), line = ui->editing.line_height;
    float right = area.x + area.width;
    Rectangle copy = office_window_from_right(window, &right, area.y, "Copy path");
    Rectangle open = office_window_from_right(window, &right, area.y, "Open");
    if (office_window_button(window, "Open", open, file != NULL && file->available, OFFICE_BUTTON_PRIMARY))
        office_window_say(chat_file_open_external(path) ? NULL : OPEN_ERROR);
    if (office_window_button(window, "Copy path", copy, true, OFFICE_BUTTON_PLAIN)) {
        SetClipboardText(path);
        office_window_confirm("Copied the path.");
    }
    if (file != NULL && file->available) {
        const char *size = file->width ? TextFormat("%d x %d, %" PRIu64 " bytes", file->width, file->height, file->size)
                                       : TextFormat("%" PRIu64 " bytes%s", file->size, file->truncated ? ", only the start is visible" : "");
        office_window_text(window, size, (Rectangle){area.x, area.y, right - area.x, button}, office_theme()->muted);
    }
    float y = area.y + button + OFFICE_WINDOW_GAP;
    char at[OFFICE_WINDOW_TIME_CAP];
    office_window_time(at, presented, OFFICE_TIME_FULL);
    snprintf(printer.facts, sizeof printer.facts, "%s%s%s", kind_names[file_kind(path)], *at ? ", presented " : "", at);
    office_window_text(window, printer.facts, (Rectangle){area.x, y, area.width, line}, office_theme()->muted);
    y += line + OFFICE_WINDOW_GAP;
    int height = office_ui_wrapped_height(ui, path, (int)area.width);
    if (height > 2 * line) height = 2 * line;
    BeginScissorMode((int)area.x, (int)y, (int)area.width, height);
    office_ui_draw_wrapped(ui, path, (int)area.x, (int)y, (int)area.width, office_theme()->text);
    EndScissorMode();
    y += height + OFFICE_WINDOW_GAP;
    draw_preview(window, file, (Rectangle){area.x, y, area.width, area.y + area.height - y});
}

void office_files_update(const Office_Window *window, Rectangle header, Rectangle body) {
    chat_file_poll();
    refresh(window);
    printer.shown = NULL;
    const Row *rows = (const Row *)printer.rows.items;
    int count = (int)printer.rows.count, selected = -1, cell = window->ui->editing.cell_width;
    for (int i = 0; i < count && selected < 0; ++i)
        if (rows[i].agent == printer.agent && strcmp(rows[i].path, printer.path) == 0) selected = i;
    int before = selected;
    if (selected < 0 && count > 0) selected = 0;
    office_window_text(window, TextFormat("Files from the agents: %d", count), header, office_theme()->heading);

    Rectangle left = {body.x, body.y, (int)(body.width * LIST_PERCENT / 100), body.height};
    Office_Window_List list = office_window_list(window, left, count, true, &printer.scroll, &selected, !printer.viewer.focused);
    if (count == 0) {
        Rectangle row = office_window_row(&list, 0);
        row.x += cell;
        office_window_text(window, "No agent has presented a file.", row, office_theme()->muted);
        return;
    }
    int detach = -1;
    for (int i = list.first; i < list.end; ++i) {
        Rectangle row = office_window_row(&list, i), button = office_window_cut_button(window, &row, DETACH);
        office_window_draw_row(window, row, i == selected);
        const char *name = chat_file_name(rows[i].path);
        int icon = office_ui_icon_size(window->ui);
        window->file_icon(file_kind(rows[i].path), (Rectangle){row.x + cell, row.y + (int)(row.height - icon) / 2, icon, icon});
        float left_edge = row.x + 2 * cell + icon;
        Rectangle at = {row.x + row.width - (OFFICE_WINDOW_TIME_COLUMNS + 1) * cell, row.y, OFFICE_WINDOW_TIME_COLUMNS * cell, row.height};
        Rectangle owner = {at.x - (OWNER_COLUMNS + 1) * cell, row.y, OWNER_COLUMNS * cell, row.height};
        Color color = i == selected ? office_theme()->accent_text : office_theme()->text;
        office_window_text(window, name, (Rectangle){left_edge, row.y, owner.x - left_edge - cell, row.height}, color);
        office_window_text(window, owner_name(window, rows[i].agent), owner, i == selected ? color : office_theme()->muted);
        char presented[OFFICE_WINDOW_TIME_CAP];
        office_window_time(presented, rows[i].presented, OFFICE_TIME_SHORT);
        office_window_text(window, presented, at, i == selected ? color : office_theme()->muted);
        if (office_window_row_button(window, DETACH, name, button, OFFICE_BUTTON_DANGER)) detach = i;
        if (office_window_clicked(window, "File", name, row)) selected = i;
    }
    if (detach >= 0) {
        const char *problem = agent_namespaces_detach_file(window->spaces, window->folder, rows[detach].agent, rows[detach].path);
        office_window_say(problem);
        printer.refreshed = -REFRESH_SECONDS;  // The next frame has the new list.
        if (detach == selected && count > 1) selected += selected + 1 < count ? 1 : -1;
    }
    if (selected != before) {
        printer.agent = rows[selected].agent;
        strcpy(printer.path, rows[selected].path);
        printer.viewer = (Editor){0};
    }
    float x = left.x + left.width + 2 * OFFICE_WINDOW_GAP;
    draw_file(window, printer.path, rows[selected].presented, (Rectangle){x, body.y, body.x + body.width - x, body.height});
}
