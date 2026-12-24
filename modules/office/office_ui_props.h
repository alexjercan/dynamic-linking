#ifndef OFFICE_UI_PROPS_H
#define OFFICE_UI_PROPS_H

#include "office_ui_window.h"

/* The windows behind the whiteboard (to-dos), the printer (files), the server rack (jobs),
 * and the coffee table (meetings). */

/* True if a click on this prop opens a window of this file. */
bool office_props_has_window(Office_Prop_Kind kind);
void office_props_open(Office_Prop_Kind kind, uint32_t folder);
/* Unsaved text of the whiteboard stays until office_props_unload. */
void office_props_close(void);
bool office_props_is_open(void);
/* Free everything. Call before the graphics window closes. */
void office_props_unload(void);
/* Handle the input and draw. */
void office_props_update(Office_UI *ui, Agent_Namespaces *spaces, const Office_Sim *sim, Office_File_Icon file_icon);

/* What the last frame showed, for tests. */
typedef struct {
    Office_Prop_Kind kind;  // Valid while a window is open.
    const char *detail;     // The output of the selected job, the text of the selected file, or the replies of a meeting. Can be NULL.
    int scroll;             // The first visible row of the text of the file.
    int image_width;        // Of the visible image, or zero.
    const char *facts;      // The kind and time of the selected file, or the times of the selected job. Can be NULL.
} Office_Props_Info;
Office_Props_Info office_props_info(void);

#endif
