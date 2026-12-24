#ifndef OFFICE_UI_FOLDER_H
#define OFFICE_UI_FOLDER_H

#include "office_ui.h"

/* The building directory: the recent offices, and the folders for a new one. It is behind the door,
 * and it is the first window of a program without a folder. */

/* path is the folder of the open office if can_close is true. If not, the window has no way out
 * and starts at the last office, or at path when there is none. */
void office_folder_open(const char *path, bool can_close);
void office_folder_close(void);
bool office_folder_is_open(void);
/* The newest recent office, or NULL. Valid until the list changes. */
const char *office_folder_last(void);
/* Show an error until the path changes. text must stay valid. */
void office_folder_notice(const char *text);
/* Handle the input and draw. Returns the chosen folder, or NULL. The path is valid until the window closes. */
const char *office_folder_update(Office_UI *ui);

/* What the last frame showed, for tests. The controls are in office_window_info. */
typedef struct {
    const char *path, *notice;  // notice can be NULL.
    size_t recent_count;
    bool confirms;              // The question before an eviction is open.
} Office_Folder_Info;
Office_Folder_Info office_folder_info(void);

#endif
