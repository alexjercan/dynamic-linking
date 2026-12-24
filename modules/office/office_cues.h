#ifndef OFFICE_CUES_H
#define OFFICE_CUES_H

#include "office_sfx.h"
#include "office_sim.h"

#include <stdint.h>

/* Selects the sound for what happens in the Office. The windows report what they do during a frame, and
 * the room is compared with the frame before. */

/* The open windows. Zero means closed. */
typedef struct {
    uint32_t desk, bubble;  // The desk of the open computer, and the agent of the chat bubble.
    bool clock, prop, folder;
} Office_Cues_Windows;

/* Start a sound for something that is not a change of the room or of a window. */
void office_cues_play(Office_Sfx sfx);
/* A control that a click can use is under the mouse. */
void office_cues_point(Rectangle control);
/* A message went to an agent. */
void office_cues_send(void);
/* The error that a window shows now. Report it in each frame. NULL or empty text is no error. */
void office_cues_error(const char *text);
/* The end of the frame. At most one sound of the windows starts. The first call after a start or a reload
 * only records what is open. */
void office_cues_windows(Office_Cues_Windows open, Vector2 mouse, bool pressed);
/* Compare the room with the last call. The clock is the time in seconds. */
void office_cues_room(const Office_Sim *sim, float seconds, int64_t clock);
/* Another office opens. The next call for the room only records it. */
void office_cues_forget_room(void);
/* How many times each cue was due, also if sounds are off. */
const unsigned *office_cues_counts(void);

#endif
