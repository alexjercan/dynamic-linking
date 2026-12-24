#ifndef OFFICE_H
#define OFFICE_H

#include "../../src/module.h"

/* A program that links the Office directly calls these on the window thread. There is no
 * status bar then. The working directory must have the resources of the Office. */

/* Open the office of a folder. Returns false and writes to the terminal on failure. */
CLANKER_MODULE_API bool clanker_office_start(const char *folder);
/* Show the building directory. It starts at the last office, or at folder, an absolute path, if there is none. */
CLANKER_MODULE_API void clanker_office_choose(const char *folder);
/* Save everything and stop the agents before the window closes. */
CLANKER_MODULE_API void clanker_office_shutdown(void);

#endif
