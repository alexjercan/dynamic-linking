#ifndef OFFICE_SFX_H
#define OFFICE_SFX_H

#include <stdbool.h>

/* The sound effects of the Office. X(name, cooldown): the file is assets/office/sfx/<name>.wav, and the
 * same sound starts again only after the cooldown, in milliseconds. */
#define OFFICE_SFX_CUES(X) \
    X(ui_hover, 80) \
    X(ui_click, 80) \
    X(ui_open, 120) \
    X(ui_close, 120) \
    X(ui_send, 120) \
    X(ui_error, 150) \
    X(alert_question, 150) \
    X(alert_error, 150) \
    X(alert_hourglass, 150) \
    X(alert_job_done, 150) \
    X(speech_pop, 100) \
    X(door_open, 150) \
    X(desk_type, 80) \
    X(whiteboard_write, 150) \
    X(printer_print, 150) \
    X(server_beep, 150) \
    X(water_glug, 150) \
    X(coffee_gather, 150) \
    X(clock_tick, 150) \
    X(agent_hire, 150) \
    X(agent_unpack, 150) \
    X(agent_fire, 150)

typedef enum {
#define X(name, cooldown) OFFICE_SFX_##name,
    OFFICE_SFX_CUES(X)
#undef X
    OFFICE_SFX_COUNT,
} Office_Sfx;

/* On opens the audio device and loads the files. Off closes both. They start off. Without an audio device,
 * the setting stays on and nothing plays. */
void office_sfx_set_enabled(bool enabled);
bool office_sfx_enabled(void);
/* Returns true if the sound started. It does not start if sounds are off, the file did not load, or the
 * cooldown did not end. The pitch is a little different each time. */
bool office_sfx_play(Office_Sfx sfx);
/* Stop all sounds before the module unloads. */
void office_sfx_unload(void);

#endif
