#ifndef OFFICE_UI_JOBS_H
#define OFFICE_UI_JOBS_H

#include "office_ui_window.h"

/* The server rack: the background jobs of all agents. */

void office_jobs_open(void);
void office_jobs_close(void);
void office_jobs_update(const Office_Window *window, Rectangle header, Rectangle body);
/* The visible output, for tests. NULL if no job is selected. */
const char *office_jobs_output(void);
/* The start and end of the selected job, for tests. */
const char *office_jobs_times(void);

#endif
