#ifndef OFFICE_RECENT_H
#define OFFICE_RECENT_H

#include <stdbool.h>
#include <stddef.h>

/* The folders that an Office had open, newest first. All Offices of the user share the file. It has
 * only paths: a change here never touches a folder or its agents. */

#define OFFICE_RECENT_LIMIT 32

typedef struct {
    size_t count;
    char *paths[OFFICE_RECENT_LIMIT];
} Office_Recent;

/* Replace the list. A missing file is an empty list. Returns false if the file is not valid. */
bool office_recent_load(Office_Recent *recent);
void office_recent_free(Office_Recent *recent);
/* Put an absolute path first. The oldest folder of a full list goes away. */
bool office_recent_add(const char *path);
bool office_recent_remove(const char *path);

#endif
