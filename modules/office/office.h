#ifndef OFFICE_H
#define OFFICE_H

#include "../../src/module.h"

/* A program that links the Office directly calls these on the window thread. There is no
 * status bar then. The working directory must have the resources of the Office. */

/* Open the office of a folder. Returns false and writes to the terminal on failure. */
bool clanker_office_start(const char *folder);
/* Let the user choose the folder in the window. folder is an absolute path where the list starts. */
void clanker_office_choose(const char *folder);
/* Save everything and stop the agents before the window closes. */
void clanker_office_shutdown(void);

#endif
