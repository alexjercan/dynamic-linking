#ifndef OFFICE_UI_FOLDER_H
#define OFFICE_UI_FOLDER_H

#include "office_ui.h"

/* The window that asks for the folder of a new office. */

/* Show the subfolders of an absolute path. Returns false if it cannot be read. */
bool office_folder_open(const char *path);
void office_folder_close(void);
bool office_folder_is_open(void);
/* Show an error until the next change of the folder. text must stay valid. */
void office_folder_notice(const char *text);
/* Handle the input and draw. Returns the chosen folder, or NULL. The path is valid until the window closes. */
const char *office_folder_update(const Office_UI *ui);

#endif
