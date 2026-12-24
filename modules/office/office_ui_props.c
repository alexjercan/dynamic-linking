#include "office_ui_props.h"
#include "office_cues.h"

#include "office_theme.h"
#include "office_ui_coffee.h"
#include "office_ui_files.h"
#include "office_ui_jobs.h"
#include "office_ui_todos.h"

/* Largest size in text cells. */
#define SCREEN_COLUMNS 116
#define SCREEN_ROWS 27
#define CLOSE_LABEL "X"

typedef struct {
    const char *label;  // On the case.
    /* Write the title into the header and draw the rest. */
    void (*update)(const Office_Window *window, Rectangle header, Rectangle body);
} Page;

static const Page pages[OFFICE_PROP_KIND_COUNT] = {
    [OFFICE_WHITEBOARD] = {"WHITEBOARD", office_todos_update},
    [OFFICE_PRINTER] = {"PRINTER", office_files_update},
    [OFFICE_SERVER_RACK] = {"SERVER RACK", office_jobs_update},
    [OFFICE_COFFEE_TABLE] = {"OFFICE LOUNGE TERMINAL", office_coffee_update},
};

static struct {
    bool open;
    bool accept;  // False in the frame of the click that opened the window.
    Office_Prop_Kind kind;
    uint32_t folder;
} props;

bool office_props_has_window(Office_Prop_Kind kind) {
    return pages[kind].update != NULL;
}

void office_props_open(Office_Prop_Kind kind, uint32_t folder) {
    office_props_close();
    props.open = true;
    props.kind = kind;
    props.folder = folder;
    if (kind == OFFICE_PRINTER) office_files_open();
    if (kind == OFFICE_SERVER_RACK) office_jobs_open();
}

void office_props_close(void) {
    if (props.open && props.kind == OFFICE_PRINTER) office_files_close();
    if (props.open && props.kind == OFFICE_SERVER_RACK) office_jobs_close();
    if (props.open && props.kind == OFFICE_COFFEE_TABLE) office_coffee_close();
    props.open = props.accept = false;
    office_window_say(NULL);
    office_window_begin();
}

bool office_props_is_open(void) {
    return props.open;
}

void office_props_unload(void) {
    office_props_close();
    office_files_unload();
    office_todos_unload();
    office_coffee_unload();
}

Office_Props_Info office_props_info(void) {
    Office_Props_Info info = {.kind = props.kind};
    if (!props.open) return info;
    if (props.kind == OFFICE_COFFEE_TABLE) info.detail = office_coffee_text();
    if (props.kind == OFFICE_SERVER_RACK) {
        info.detail = office_jobs_output();
        info.facts = office_jobs_times();
    }
    if (props.kind == OFFICE_PRINTER) {
        info.detail = office_files_text();
        info.scroll = office_files_scroll();
        info.image_width = office_files_image_width();
        info.facts = office_files_facts();
    }
    return info;
}

void office_props_update(Office_UI *ui, Agent_Namespaces *spaces, const Office_Sim *sim, Office_File_Icon file_icon) {
    if (!props.open) return;
    const int gap = OFFICE_WINDOW_GAP, line = ui->editing.line_height;
    Office_Window window = {ui, spaces, sim, props.folder, props.accept, file_icon};
    office_window_begin();
    // Escape answers an open question of the whiteboard first.
    bool closed = window.accept && ui_key_pressed(KEY_ESCAPE) &&
                  !(props.kind == OFFICE_WHITEBOARD && office_todos_escape());

    Office_UI_Case box = office_ui_case(ui, pages[props.kind].label, SCREEN_COLUMNS * ui->editing.cell_width, SCREEN_ROWS * line);
    Rectangle content = {box.screen.x + gap, box.screen.y + gap, box.screen.width - 2 * gap, box.screen.height - 2 * gap};
    float right = content.x + content.width;
    closed = office_window_button(&window, CLOSE_LABEL, office_window_from_right(&window, &right, content.y, CLOSE_LABEL),
                                  true, OFFICE_BUTTON_PLAIN) || closed;
    Rectangle header = {content.x, content.y, right - content.x, office_ui_button_height(ui)};
    float top = header.y + header.height + gap, bottom = content.y + content.height - line;
    pages[props.kind].update(&window, header, (Rectangle){content.x, top, content.width, bottom - gap - top});
    if (*ui->editing.notice != NULL) {
        office_window_say(*ui->editing.notice);
        *ui->editing.notice = NULL;
    }
    office_cues_error(office_window_error());
    office_window_text(&window, office_window_notice(), (Rectangle){content.x, bottom, content.width, line}, office_theme()->heading);
    office_ui_scanlines(ui, box.screen);

    bool outside = window.accept && ui_mouse_pressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(ui_mouse_position(), box.outer);
    props.accept = true;
    if (closed || outside) office_props_close();
}
