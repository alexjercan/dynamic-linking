#ifndef OFFICE_UI_COFFEE_H
#define OFFICE_UI_COFFEE_H

#include "office_ui_window.h"

/* The coffee table: see the team and call a break, run a team retro, or talk to everybody. */

/* portrait draws the face of an avatar, from 1. */
void office_coffee_open(void (*portrait)(uint32_t avatar, Rectangle area));
/* Stop the dictation. The drafts and the conversations stay. */
void office_coffee_close(void);
void office_coffee_update(const Office_Window *window, Rectangle header, Rectangle body);
/* Read the replies and continue the retro. Call each frame, also while the window is closed. */
void office_coffee_availability(Agent_Namespaces *spaces, uint32_t folder, const Agent_Event *event);
void office_coffee_tick(Agent_Namespaces *spaces, uint32_t folder);

/* What the user started since the last call. The employees must walk to the table. */
typedef enum { OFFICE_COFFEE_NO_CALL, OFFICE_COFFEE_BREAK, OFFICE_COFFEE_MEETING } Office_Coffee_Call;
Office_Coffee_Call office_coffee_take_call(void);

/* One line about the last meeting, or NULL. */
const char *office_coffee_status(void);
/* The open tab as plain text, for tests. */
const char *office_coffee_text(void);
/* Forget the meetings and the unsent text. */
void office_coffee_unload(void);

#endif
