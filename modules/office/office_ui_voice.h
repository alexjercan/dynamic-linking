#ifndef OFFICE_UI_VOICE_H
#define OFFICE_UI_VOICE_H

#include "office_ui.h"

/* Dictation into the text fields of the Office. There is one recording at a time. It uses the
 * speech-to-text settings of Clanker. */

/* Records, or waits for the last text. */
bool office_voice_active(void);
bool office_voice_recording(void);
/* The last recording gave some text. */
bool office_voice_heard(void);
/* Start to record, or stop and wait for the last text. Returns an error or NULL. */
const char *office_voice_toggle(void);
/* Call each frame. Adds new text at the end of the field. editor is NULL if the field is not
 * visible. Returns an error or NULL. An error stops the dictation. */
const char *office_voice_poll(Office_UI *ui, Text_Buffer field, Editor *editor);
/* Stop at once and drop the text that is not ready. */
void office_voice_cancel(void);

#endif
