#ifndef OFFICE_UI_CLOCK_H
#define OFFICE_UI_CLOCK_H

#include "../agent/agent_manager.h"
#include "office_theme.h"
#include "office_ui.h"
#include "office_ui_settings.h"

/* The settings of the Office, behind the clock on the wall. */

/* notice is an error to show, or NULL. It must stay valid. */
void office_clock_open(const char *notice, const char *resources);
void office_clock_close(void);
bool office_clock_is_open(void);
/* Handle the input and draw. A change is active at once and saved in the state of the office. */
void office_clock_update(Office_UI *ui, Agent_Namespaces *spaces);
/* Use the saved theme and sound setting. Returns NULL, or an error that must be shown. */
const char *office_clock_restore(const Agent_Namespaces *spaces);
/* The same for the office of a folder that is not open. */
const char *office_clock_preview(const char *folder);

/* What the last frame showed, for tests. */
typedef struct {
    Rectangle area, close, themes[OFFICE_THEME_LIMIT], sounds;
    Office_Settings_Page page;
    const char *browser;  // Why there is no browser review, or NULL.
    Office_Settings_Info settings;
} Office_Clock_Info;
const Office_Clock_Info *office_clock_info(void);

#endif
