#ifndef OFFICE_UI_BUBBLE_H
#define OFFICE_UI_BUBBLE_H

#include "office_sim.h"
#include "office_ui.h"

/* The conversation with one agent, in a speech bubble at its employee. It shows what the user and
 * the agent said. It does not show tool calls. It is part of the room, so it has its own colors. */

/* Open the bubble of an agent, or close it with a zero agent. The unsent text of the old one is saved. */
void office_bubble_open(const Agent_Namespaces *spaces, uint32_t folder, uint32_t agent);
/* The agent of the open bubble, or zero. */
uint32_t office_bubble_agent(void);
/* Save the unsent text. Answers to an open question are not saved. */
void office_bubble_save(const Agent_Namespaces *spaces);
void office_bubble_unload(void);
/* True if a screen point is on the bubble of the last frame. */
bool office_bubble_contains(Vector2 point);
/* Handle the input and draw. Closes itself if the agent is gone. */
void office_bubble_update(Office_UI *ui, Office_View view, Agent_Namespaces *spaces, const Office_Sim *sim);

/* What the last frame showed, for tests. */
typedef struct {
    Rectangle area, anchor;
    size_t messages;
    int scroll, scroll_limit;  // Pixels above the newest message.
    uint32_t question, page;   // page is the visible item of the question.
    const char *notice;        // An error, or NULL.
    const char *draft, *answer;
    bool recording, dictating;
    Rectangle microphone, send;
} Office_Bubble_Info;
Office_Bubble_Info office_bubble_info(void);

#endif
