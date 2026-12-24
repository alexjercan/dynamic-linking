#ifndef OFFICE_UI_TODOS_H
#define OFFICE_UI_TODOS_H

#include "office_ui_window.h"

/* The whiteboard: read, add, change, and delete the to-dos of the folder. */

void office_todos_update(const Office_Window *window, Rectangle header, Rectangle body);
/* Returns true if Escape closed the question about a deletion. */
bool office_todos_escape(void);
/* Forget the selection and the unsaved text. */
void office_todos_unload(void);

#endif
