#ifndef OFFICE_UI_MONITOR_H
#define OFFICE_UI_MONITOR_H

#include "office_sim.h"
#include "office_tool.h"
#include "office_ui.h"

/* The computer on a desk. On a free desk it hires an agent. On a taken desk it shows the
 * conversation with the agent and its tool calls, and changes its settings or fires it. */

#define OFFICE_MONITOR_CONTROLS 96

typedef struct {
    const char *resources;  // Folder with the assets.
    /* Draw the face of an avatar, from 1. */
    void (*portrait)(uint32_t avatar, Rectangle area);
    void (*icon)(Office_Icon icon, Rectangle area);
} Office_Monitor_Host;

/* Open the computer of a desk, from 1. */
void office_monitor_open(const Office_Monitor_Host *host, const Agent_Namespaces *spaces, uint32_t folder,
                         const Office_Sim *sim, uint32_t desk);
/* The number of the open desk, or zero. */
uint32_t office_monitor_desk(void);
/* Save the unsent text of the chat. */
void office_monitor_save(const Agent_Namespaces *spaces);
void office_monitor_close(void);
/* Handle the input and draw. Closes itself if the agent is gone. */
void office_monitor_update(Office_UI *ui, Agent_Namespaces *spaces, const Office_Sim *sim);

/* What the last frame showed, for tests. */
typedef struct {
    Rectangle area;
    uint32_t agent;      // Zero while hiring.
    const char *notice;  // Empty without a message.
    int prompt_row;      // The first visible row of the instructions.
    Rectangle form;      // Empty without the form.
    int form_scroll;     // Pixels.
    size_t control_count;
    struct {
        const char *name, *item;  // item selects one of several controls with this name. It can be NULL.
        Rectangle area;
    } controls[OFFICE_MONITOR_CONTROLS];  // Visible controls that accept a click.
} Office_Monitor_Info;
const Office_Monitor_Info *office_monitor_info(void);

#endif
