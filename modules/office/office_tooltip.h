#ifndef OFFICE_TOOLTIP_H
#define OFFICE_TOOLTIP_H

#include "../agent/agent_background.h"
#include "office_sim.h"
#include "office_ui.h"

#define OFFICE_TOOLTIP_LINES 12
#define OFFICE_TOOLTIP_COLUMNS 56
#define OFFICE_TOOLTIP_LINE_CAP 256

typedef struct {
    struct {
        char text[OFFICE_TOOLTIP_LINE_CAP];
        Color color;
    } lines[OFFICE_TOOLTIP_LINES];
    size_t count;    // Zero means that there is nothing to show.
    Rectangle area;  // On the screen, after office_tooltip_draw.
} Office_Tooltip;

/* What an agent does now, in a few words. */
const char *office_agent_return(const Agent_Summary *agent);
const char *office_agent_state(const Agent_Summary *agent);
/* True until the job has ended. */
bool office_job_active(Background_State state);
const char *office_job_state(Background_State state);

void office_tooltip_agent(Office_Tooltip *tooltip, const Agent_Namespaces *spaces, uint32_t folder,
                          const Office_Sim *sim, const Office_Worker *worker);
/* seconds is the time of day, for the clock. */
void office_tooltip_prop(Office_Tooltip *tooltip, const Agent_Namespaces *spaces, uint32_t folder,
                         const Office_Sim *sim, const Office_Prop *prop, int seconds);
/* Draw next to a screen point and stay inside the window. */
void office_tooltip_draw(const Office_UI *ui, Office_Tooltip *tooltip, Vector2 at);

#endif
