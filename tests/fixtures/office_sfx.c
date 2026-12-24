/* Check the sound player with a fake audio device and clock: loading, cooldown, pitch, and the switch. */
#include "../../modules/office/office_sfx.c"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            exit(EXIT_FAILURE); \
        } \
    } while (0)
#define PLAYS 200

static bool has_device = true, device_open;
static double now;
static int loaded, played, errors;
static float pitch, volume;

void InitAudioDevice(void) { device_open = has_device; }
void SetMasterVolume(float value) { CHECK(device_open); volume = value; }
void CloseAudioDevice(void) { CHECK(device_open && loaded == 0); device_open = false; }
bool IsAudioDeviceReady(void) { return device_open; }
double GetTime(void) { return now; }
int GetRandomValue(int min, int max) { return min + rand() % (max - min + 1); }
void SetSoundPitch(Sound sound, float value) { (void)sound; pitch = value; }
void PlaySound(Sound sound) { CHECK(sound.frameCount); ++played; }
void UnloadSound(Sound sound) { CHECK(sound.frameCount); --loaded; }
bool IsSoundValid(Sound sound) { return sound.frameCount > 0; }

void TraceLog(int level, const char *text, ...) {
    (void)text;
    if (level >= LOG_ERROR) ++errors;
}

/* One file is bad. */
Sound LoadSound(const char *path) {
    CHECK(device_open);
    if (!strcmp(path, "assets/office/sfx/ui_error.wav")) return (Sound){0};
    ++loaded;
    return (Sound){.frameCount = 1};
}

int main(void) {
    for (size_t i = 0; i < OFFICE_SFX_COUNT; ++i) CHECK(cues[i].cooldown >= 80 && cues[i].cooldown <= 150);

    // Off at first: no device and no sound.
    CHECK(!office_sfx_enabled() && !office_sfx_play(OFFICE_SFX_ui_click) && !device_open);
    office_sfx_set_enabled(true);
    CHECK(office_sfx_enabled() && device_open && loaded == OFFICE_SFX_COUNT - 1 && errors == 1);
    CHECK(volume > 0.48f && volume < 0.5f);

    // The cooldown is for each sound.
    CHECK(office_sfx_play(OFFICE_SFX_ui_click) && !office_sfx_play(OFFICE_SFX_ui_click));
    CHECK(office_sfx_play(OFFICE_SFX_ui_hover) && played == 2);
    now += 0.079;
    CHECK(!office_sfx_play(OFFICE_SFX_ui_click));
    now += 0.002;
    CHECK(office_sfx_play(OFFICE_SFX_ui_click) && played == 3);
    // A bad file does not play.
    CHECK(!office_sfx_play(OFFICE_SFX_ui_error) && played == 3);

    float low = 1, high = 1;
    for (int i = 0; i < PLAYS; ++i) {
        now += 1;
        CHECK(office_sfx_play(OFFICE_SFX_ui_click) && pitch >= 0.9599f && pitch <= 1.0401f);
        if (pitch < low) low = pitch;
        if (pitch > high) high = pitch;
    }
    CHECK(low < 0.98f && high > 1.02f);

    office_sfx_set_enabled(false);
    now += 1;
    CHECK(!device_open && loaded == 0 && !office_sfx_enabled() && !office_sfx_play(OFFICE_SFX_ui_click));
    office_sfx_set_enabled(true);
    CHECK(office_sfx_play(OFFICE_SFX_ui_click));
    office_sfx_unload();
    CHECK(!device_open && loaded == 0);
    office_sfx_unload();

    // Without a device, the setting is on, and nothing loads or plays.
    has_device = false;
    errors = 0;
    office_sfx_set_enabled(true);
    CHECK(office_sfx_enabled() && errors == 1 && loaded == 0 && !office_sfx_play(OFFICE_SFX_ui_click));
    office_sfx_unload();
    return 0;
}
