#ifndef OFFICE_UI_FILES_H
#define OFFICE_UI_FILES_H

#include "office_ui_window.h"

/* The printer: the files that the agents presented in their conversations. */

void office_files_open(void);
/* Free the list and the previews. */
void office_files_close(void);
/* Also wait for a preview that still loads. */
void office_files_unload(void);
void office_files_update(const Office_Window *window, Rectangle header, Rectangle body);
/* The visible preview, for tests. */
const char *office_files_text(void);
/* The first visible row of the text. */
int office_files_scroll(void);
int office_files_image_width(void);
const char *office_files_facts(void);

#endif
