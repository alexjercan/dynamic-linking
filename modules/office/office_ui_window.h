#ifndef OFFICE_UI_WINDOW_H
#define OFFICE_UI_WINDOW_H

#include "office_sim.h"
#include "office_ui.h"

/* Controls for the windows of the whiteboard, the printer, and the server rack. */

#define OFFICE_WINDOW_GAP 6
#define OFFICE_WINDOW_FIELD_PAD 4
#define OFFICE_WINDOW_CONTROLS 128
#define OFFICE_WINDOW_ITEM_CAP 48

/* The frames of file_icons.png. */
typedef enum {
    OFFICE_FILE_OTHER, OFFICE_FILE_WEB, OFFICE_FILE_IMAGE, OFFICE_FILE_VIDEO, OFFICE_FILE_AUDIO, OFFICE_FILE_TEXT,
    OFFICE_FILE_PDF, OFFICE_FILE_DATA, OFFICE_FILE_CODE, OFFICE_FILE_ARCHIVE, OFFICE_FILE_KIND_COUNT,
} Office_File_Kind;
typedef void (*Office_File_Icon)(Office_File_Kind kind, Rectangle area);

typedef struct {
    Office_UI *ui;
    Agent_Namespaces *spaces;
    const Office_Sim *sim;
    uint32_t folder;
    bool accept;  // This frame takes input.
    Office_File_Icon file_icon;
} Office_Window;

typedef enum { OFFICE_BUTTON_PLAIN, OFFICE_BUTTON_PRIMARY, OFFICE_BUTTON_DANGER, OFFICE_BUTTON_DANGER_SOLID } Office_Button_Kind;

/* What the last frame showed, for tests. */
typedef struct {
    size_t control_count;
    struct {
        const char *name;
        char item[OFFICE_WINDOW_ITEM_CAP];  // Selects one of several controls with this name. Can be empty.
        Rectangle area;
    } controls[OFFICE_WINDOW_CONTROLS];  // Visible controls that accept a click.
} Office_Window_Info;
const Office_Window_Info *office_window_info(void);

/* Forget the controls of the last frame. */
void office_window_begin(void);
/* The message at the bottom of the window. NULL or empty text removes it. */
void office_window_say(const char *text);
/* Say that something worked. */
void office_window_confirm(const char *text);
/* What office_window_say said, or NULL after office_window_confirm. */
const char *office_window_error(void);
const char *office_window_notice(void);

bool office_window_hover(const Office_Window *window, Rectangle area);
/* An invisible button. item can be NULL. */
bool office_window_clicked(const Office_Window *window, const char *name, const char *item, Rectangle area);
bool office_window_button(const Office_Window *window, const char *label, Rectangle area, bool enabled, Office_Button_Kind kind);
/* A button for one row of a list. item is the name of the row. */
bool office_window_row_button(const Office_Window *window, const char *label, const char *item, Rectangle area, Office_Button_Kind kind);
/* The area of a button at the right end of a row. Moves the end to the left. */
Rectangle office_window_from_right(const Office_Window *window, float *right, float y, const char *label);
/* One line in the middle of the height, cut to the width. */
void office_window_text(const Office_Window *window, const char *text, Rectangle area, Color color);
typedef enum {
    OFFICE_TIME_SHORT,    // The time of today, or the date of another day.
    OFFICE_TIME_MESSAGE,  // The time of today, or the date and time of another day.
    OFFICE_TIME_FULL,     // The date and time.
} Office_Time_Format;
/* Local time of Unix seconds. Empty if seconds is zero. */
#define OFFICE_WINDOW_TIME_CAP 32
#define OFFICE_WINDOW_TIME_COLUMNS 6  // Of the short text.
void office_window_time(char out[OFFICE_WINDOW_TIME_CAP], int64_t seconds, Office_Time_Format format);
/* One of several choices. Returns true for a click. */
bool office_window_choice(const Office_Window *window, const char *name, const char *label, Rectangle area, bool chosen);

typedef struct {
    int offset;  // Pixels.
    Scroll_Drag drag;
    bool above;  // The user scrolled up from the end.
} Office_Window_Scroll;
/* A framed area for content that can be higher. Returns the visible part. The content starts at its top
 * minus the offset. Call office_window_end_scroll after the content. */
Rectangle office_window_scroll(const Office_Window *window, const char *name, Rectangle area, int content, bool follow,
                               Office_Window_Scroll *scroll);
void office_window_end_scroll(void);
/* The width inside such an area. */
int office_window_scroll_width(const Office_Window *window, Rectangle area);

/* A state in a small box, with its right end at right. Returns the left end. */
typedef enum { OFFICE_BADGE_OK, OFFICE_BADGE_RUN, OFFICE_BADGE_ERROR } Office_Badge_Kind;
float office_window_badge(const Office_Window *window, const char *label, float right, float y, Office_Badge_Kind kind);

/* The scrollbar of a list of rows. The bar is thin, but all of the track takes the pointer. count is more than visible. */
#define OFFICE_WINDOW_BAR_SPACE 10
void office_window_bar(const Office_Window *window, Rectangle track, int visible, int count, int *scroll);

/* A framed list of rows. */
typedef struct {
    Rectangle rows;
    int row_height;
    int first, end;  // Visible rows.
} Office_Window_List;
/* The rows are higher if buttons is true, for office_window_row_button. Scrolls with the wheel.
 * Up and Down move *selected if keys is true. -1 means that no row is selected. */
Office_Window_List office_window_list(const Office_Window *window, Rectangle area, int count, bool buttons,
                                      int *scroll, int *selected, bool keys);
Rectangle office_window_row(const Office_Window_List *list, int index);
/* Cut the area of a button with this label off the right end of a row. A click in the gap between them does nothing. */
Rectangle office_window_cut_button(const Office_Window *window, Rectangle *row, const char *label);
/* Draw the background of a row. */
void office_window_draw_row(const Office_Window *window, Rectangle row, bool selected);

/* One line, or several lines if multiline is true. */
void office_window_field(const Office_Window *window, const char *name, Editor *editor, char *text, size_t capacity,
                         Rectangle area, bool multiline, const char *placeholder);
/* Several lines without a limit for the length. */
void office_window_grow_field(const Office_Window *window, const char *name, Editor *editor, Aids_String_Builder *text,
                              Rectangle area, const char *placeholder);
/* A text field for a message. Shift+Enter starts a new line. Returns true for Enter. */
bool office_window_composer(const Office_Window *window, const char *name, Editor *editor, Aids_String_Builder *text,
                            Rectangle area, const char *placeholder);
/* Text to read, select, and copy. While *follow is true, it stays at the end. follow can be NULL. */
void office_window_viewer(const Office_Window *window, const char *name, Editor *editor, const char *text, Rectangle area, bool *follow);

#endif
