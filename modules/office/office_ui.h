#ifndef OFFICE_UI_H
#define OFFICE_UI_H

#include "../../src/ui.h"
#include "../agent/chat_editor.h"
#include "office_map.h"

/* Text and controls that all windows of the Office share. */

#define OFFICE_UI_PAD 8
#define OFFICE_UI_MARGIN 8 // Smallest distance to the edge of the window.
#define OFFICE_UI_BORDER 2 // Border width at 1x.

typedef struct {
    Editor_Context editing;  // Has the size of a text cell. The text fields use it.
    Font font;
    float scale;             // Text size compared with 1x.
    int border;
    int height;              // Of the window without the status bar.
} Office_UI;

/* Call once at the start of each frame. Returns NULL if the font could not load. */
Office_UI *office_ui_begin(Office_View view, int height, float delta_seconds);
void office_ui_unload(void);

typedef struct {
    Rectangle outer, screen;
} Office_UI_Case;

void office_ui_box(const Office_UI *ui, Rectangle area, Color border, Color fill);
/* A box with the screen color of the theme. */
void office_ui_panel(const Office_UI *ui, Rectangle area, Color border);
/* Dim the room and draw a CRT computer in the center. The screen has the given size, or less in a
 * small window. label is on the case below the screen. */
Office_UI_Case office_ui_case(const Office_UI *ui, const char *label, int width, int height);
/* Draw last, over the content of a screen. */
void office_ui_scanlines(const Office_UI *ui, Rectangle screen);
/* Draw one line and cut it with "..." after a number of columns. */
void office_ui_text(const Office_UI *ui, const char *text, int x, int y, int columns, Color color);
int office_ui_columns(const char *text);
/* The height of text in rows of a width in pixels. */
int office_ui_wrapped_height(Office_UI *ui, const char *text, int width);
void office_ui_draw_wrapped(Office_UI *ui, const char *text, int x, int y, int width, Color color);
/* The same with a limit of rows. "..." replaces the end of a longer text. */
int office_ui_cut_height(Office_UI *ui, const char *text, int width, int rows);
void office_ui_draw_cut(Office_UI *ui, const char *text, int x, int y, int width, int rows, Color color);
int office_ui_button_width(const Office_UI *ui, const char *label);
int office_ui_button_height(const Office_UI *ui);
/* Returns true when the button is clicked. */
bool office_ui_button(const Office_UI *ui, const char *label, Rectangle area, bool enabled);

#endif
