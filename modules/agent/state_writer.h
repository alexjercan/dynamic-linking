#ifndef CLANKER_STATE_WRITER_H
#define CLANKER_STATE_WRITER_H

#include <stdbool.h>
#include <stddef.h>
#include "platform.h"

/* One background thread writes state files, so the UI thread never waits for
 * fsync or for an atomic rename. A newer write to the same file replaces a
 * queued one. Use these functions on one thread only (the UI thread). */

/* Queue a copy of data. False means the copy or the thread could not start. */
bool state_writer_replace(Platform_State *state, const char *name, const char *temporary,
                          const char *data, size_t size);
/* Queue a delete. A missing file is success. */
bool state_writer_remove(Platform_State *state, const char *name);
/* Like platform_state_read, but a queued or running write wins. */
bool state_writer_read(Platform_State *state, const char *name, char **data, size_t *size, size_t limit);
/* Wait until every queued write to state is on disk. Call before platform_state_close. */
void state_writer_flush(Platform_State *state);
/* Write everything, then stop the thread. Call before the module unloads. */
void state_writer_stop(void);
/* Return the errno of a failed background write and its file name, once. Zero means none. */
int state_writer_take_error(char *name, size_t capacity);

#endif
