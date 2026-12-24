#ifndef OFFICE_UI_SETTINGS_H
#define OFFICE_UI_SETTINGS_H

#include "office_ui.h"
#include "../agent/chat_settings.h"

typedef enum {
    OFFICE_SETTINGS_ROOM, OFFICE_SETTINGS_ACCOUNTS, OFFICE_SETTINGS_DICTATION, OFFICE_SETTINGS_MODELS,
    OFFICE_SETTINGS_PAGE_COUNT,
} Office_Settings_Page;

#define OFFICE_SETTINGS_CONTROL_CAP (MODEL_LIST_CAP + MODEL_HARNESS_COUNT + 8)

typedef struct {
    const char *name;
    Rectangle area;
} Office_Settings_Control;

/* What the last frame showed, for tests. */
typedef struct {
    Rectangle tabs[OFFICE_SETTINGS_PAGE_COUNT];
    Office_Settings_Control controls[OFFICE_SETTINGS_CONTROL_CAP];
    size_t control_count;
    const char *notice;
    const char *microphone, *endpoint;
    struct {
        const char *status;
        const ConnectionAccount *account;
        Rectangle badge, quotas[CONNECTION_QUOTA_CAP], marks[CONNECTION_QUOTA_CAP];
    } providers[MODEL_HARNESS_COUNT];
} Office_Settings_Info;

/* Seed the app-wide settings when the first room opens. */
void office_settings_load(void);
void office_settings_open(const char *resources);
void office_settings_poll(void);
void office_settings_close(void);
void office_settings_select(Office_Settings_Page page);
int office_settings_button_height(const Office_UI *ui);
/* Measure with info == NULL. Otherwise, draw and record controls inside clip. */
int office_settings_body(Office_UI *ui, Office_Settings_Page page, Rectangle body, Rectangle clip,
                         bool accept, Office_Settings_Info *info);

#endif
