#ifndef OFFICE_UI_CLOCK_H
#define OFFICE_UI_CLOCK_H

#include "../agent/agent_manager.h"
#include "office_theme.h"
#include "office_ui.h"

/* The settings of the Office, behind the clock on the wall. */

/* notice is an error to show, or NULL. It must stay valid. */
void office_clock_open(const char *notice);
void office_clock_close(void);
bool office_clock_is_open(void);
/* Handle the input and draw. A new theme is active at once and saved in the state of the office. */
void office_clock_update(const Office_UI *ui, Agent_Namespaces *spaces);
/* Select the saved theme. Returns NULL, or an error that must be shown. */
const char *office_clock_restore_theme(const Agent_Namespaces *spaces);
/* The same for the office of a folder that is not open. */
const char *office_clock_preview_theme(const char *folder);

/* What the last frame showed, for tests. */
typedef struct {
    Rectangle area, close, themes[OFFICE_THEME_LIMIT];
} Office_Clock_Info;
const Office_Clock_Info *office_clock_info(void);

#endif
