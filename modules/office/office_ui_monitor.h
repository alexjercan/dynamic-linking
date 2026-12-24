#ifndef OFFICE_UI_MONITOR_H
#define OFFICE_UI_MONITOR_H

#include "office_sim.h"
#include "office_ui.h"

/* The computer on a desk. On a free desk it hires an agent. On a taken desk it shows the tool
 * calls and background jobs of the agent, and changes its settings or fires it. */

#define OFFICE_MONITOR_CONTROLS 96

typedef struct {
    const char *resources;  // Folder with the assets.
    /* Draw the face of an avatar, from 1. */
    void (*portrait)(uint32_t avatar, Rectangle area);
} Office_Monitor_Host;

/* Open the computer of a desk, from 1. */
void office_monitor_open(const Office_Monitor_Host *host, const Agent_Namespaces *spaces, uint32_t folder,
                         const Office_Sim *sim, uint32_t desk);
/* The number of the open desk, or zero. */
uint32_t office_monitor_desk(void);
void office_monitor_close(void);
/* Handle the input and draw. Closes itself if the agent is gone. */
void office_monitor_update(Office_UI *ui, Agent_Namespaces *spaces, const Office_Sim *sim);
/* The button that opens the first free desk. Returns that desk after a click, or zero.
 * area receives the place of the button, so that a click there does not reach the room. */
uint32_t office_monitor_hire_button(const Office_UI *ui, const Office_Sim *sim, bool enabled, Rectangle *area);

/* What the last frame showed, for tests. */
typedef struct {
    Rectangle area;
    uint32_t agent;      // Zero while hiring.
    const char *notice;  // Empty without a message.
    const char *detail;  // Text of the selected tool call or job.
    size_t tools, jobs;
    size_t control_count;
    struct {
        const char *name, *item;  // item selects one of several controls with this name. It can be NULL.
        Rectangle area;
    } controls[OFFICE_MONITOR_CONTROLS];  // Visible controls that accept a click.
} Office_Monitor_Info;
const Office_Monitor_Info *office_monitor_info(void);

#endif
