#include "office_sfx.h"

#include <raylib.h>
#include <stddef.h>
#include <string.h>

#define SFX_FOLDER "assets/office/sfx/"
#define SFX_EXTENSION ".wav"
#define PITCH_UNIT 1000.0f
#define PITCH_JITTER 40  // Up and down, in parts of PITCH_UNIT.
#define MILLISECONDS 1000.0
#define VOLUME 0.49f  // The page with the proposals plays the sounds at this level.

static const struct {
    const char *path;
    int cooldown;
} cues[OFFICE_SFX_COUNT] = {
#define X(name, cooldown) {SFX_FOLDER #name SFX_EXTENSION, cooldown},
    OFFICE_SFX_CUES(X)
#undef X
};

static struct {
    bool enabled;
    bool device;  // This module opened the audio device.
    Sound sounds[OFFICE_SFX_COUNT];
    bool loaded[OFFICE_SFX_COUNT];
    double ready_at[OFFICE_SFX_COUNT];  // The end of the cooldown.
} sfx;

static void load(void) {
    InitAudioDevice();
    sfx.device = IsAudioDeviceReady();
    if (!sfx.device) {
        TraceLog(LOG_ERROR, "OFFICE: Could not open the audio device. There are no sounds.");
        return;
    }
    SetMasterVolume(VOLUME);
    int count = 0;
    for (size_t i = 0; i < OFFICE_SFX_COUNT; ++i) {
        sfx.sounds[i] = LoadSound(cues[i].path);
        sfx.loaded[i] = IsSoundValid(sfx.sounds[i]);
        if (sfx.loaded[i]) ++count;
        else TraceLog(LOG_ERROR, "OFFICE: Could not load the sound %s", cues[i].path);
    }
    TraceLog(LOG_INFO, "OFFICE: Loaded %d of %d sounds", count, OFFICE_SFX_COUNT);
}

void office_sfx_unload(void) {
    for (size_t i = 0; i < OFFICE_SFX_COUNT; ++i)
        if (sfx.loaded[i]) UnloadSound(sfx.sounds[i]);
    if (sfx.device) CloseAudioDevice();
    memset(&sfx, 0, sizeof sfx);
}

void office_sfx_set_enabled(bool enabled) {
    if (enabled == sfx.enabled) return;
    if (enabled) load();
    else office_sfx_unload();
    sfx.enabled = enabled;
}

bool office_sfx_enabled(void) {
    return sfx.enabled;
}

bool office_sfx_play(Office_Sfx cue) {
    double now = GetTime();
    if (!sfx.loaded[cue] || now < sfx.ready_at[cue]) return false;
    sfx.ready_at[cue] = now + cues[cue].cooldown / MILLISECONDS;
    SetSoundPitch(sfx.sounds[cue], 1 + GetRandomValue(-PITCH_JITTER, PITCH_JITTER) / PITCH_UNIT);
    PlaySound(sfx.sounds[cue]);
    return true;
}
