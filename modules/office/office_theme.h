#ifndef OFFICE_THEME_H
#define OFFICE_THEME_H

#include <raylib.h>
#include <stdbool.h>
#include <stddef.h>

/* The colors of all Office windows. Each JSON file in assets/office/themes/ is one theme, and its
 * file name without the extension is the ID. */

#define OFFICE_THEME_DEFAULT "warm-amber"
#define OFFICE_THEME_LIMIT 16
#define OFFICE_THEME_ID_CAP 64
#define OFFICE_THEME_NAME_CAP 64

/* X(name): a field of Office_Theme and a key in the "colors" object of the file. */
#define OFFICE_THEME_COLORS(X) \
    /* The plastic case of a computer, its edges, and the frame of the tube. */ \
    X(casing) X(casing_light) X(casing_dark) X(casing_shadow) X(bezel) X(bezel_inner) \
    /* The screen, boxes on it, and text fields. */ \
    X(screen) X(panel) X(input) X(border) X(border_active) \
    X(text) X(muted) X(heading) \
    /* Selected and hovered items. */ \
    X(accent) X(accent_border) X(accent_text) \
    /* primary_text is also the text on danger_solid. */ \
    X(button) X(button_border) X(primary) X(primary_border) X(primary_text) \
    X(danger) X(danger_border) X(danger_text) X(danger_solid) \
    X(led) X(scanline) \
    /* The terminal of an open tool call. */ \
    X(term) X(term_text) X(term_strong) X(term_bar) \
    X(diff_added) X(diff_added_text) X(diff_removed) X(diff_removed_text) X(diff_hunk) \
    /* The card and the state of a tool call. */ \
    X(tool) X(tool_hover) X(tool_border) X(tool_accent) \
    X(ok) X(ok_border) X(ok_text) X(run) X(run_border) X(run_text) X(err) X(err_border) X(err_text) \
    /* A message from another agent, and one to another agent. */ \
    X(memo_in) X(memo_in_border) X(memo_in_head) X(memo_in_text) \
    X(memo_out) X(memo_out_border) X(memo_out_head) X(memo_out_text)

typedef struct {
    char id[OFFICE_THEME_ID_CAP], name[OFFICE_THEME_NAME_CAP];
#define OFFICE_THEME_FIELD(NAME) Color NAME;
    OFFICE_THEME_COLORS(OFFICE_THEME_FIELD)
#undef OFFICE_THEME_FIELD
} Office_Theme;

/* Read all themes and select the default one. Returns NULL, or an error that names the file.
 * After an error there are no themes. */
const char *office_themes_load(void);
size_t office_theme_count(void);
/* Sorted by ID. */
const Office_Theme *office_theme_at(size_t index);
/* Returns false if there is no theme with this ID. */
bool office_theme_select(const char *id);
/* The selected theme. Valid only after office_themes_load succeeded. */
const Office_Theme *office_theme(void);

#endif
