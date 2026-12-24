#ifndef OFFICE_UI_TOAST_H
#define OFFICE_UI_TOAST_H

#include "office_sim.h"
#include "office_ui.h"

/* The popups above the employees that speak. The simulation has their text and their time. */

/* The agent of the front popup of the last frame at a screen point, or zero. */
uint32_t office_toast_at(Vector2 point);
void office_toast_draw(Office_UI *ui, Office_View view, const Office_Sim *sim);

/* What the last frame showed at desk index + 1, for tests. The width is zero without a popup. */
Rectangle office_toast_area(size_t index);

#endif
