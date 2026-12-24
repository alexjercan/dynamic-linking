#define _POSIX_C_SOURCE 200809L
#include "office_light.h"

#include <time.h>

#define MINUTE 60
#define HOUR (60 * MINUTE)
#define FADE_SECONDS (90 * MINUTE)

static const struct {
    int start;
    Color tint;
    unsigned char lamps;
} looks[OFFICE_LOOK_COUNT] = {
    [OFFICE_MORNING] = {6 * HOUR, {255, 240, 226, 255}, 0},
    [OFFICE_DAY] = {9 * HOUR, {255, 255, 255, 255}, 0},
    [OFFICE_EVENING] = {17 * HOUR, {238, 200, 186, 255}, 255},
    [OFFICE_NIGHT] = {21 * HOUR, {118, 118, 162, 255}, 255},
};

int office_light_now(void) {
    static time_t last;
    static int seconds;
    time_t now = time(NULL);
    if (now != last) {
        struct tm local = {0};
        tzset();  // localtime_r alone can keep an old time zone.
        localtime_r(&now, &local);
        last = now;
        seconds = local.tm_hour * HOUR + local.tm_min * MINUTE + local.tm_sec;
    }
    return seconds;
}

static unsigned char mix(unsigned char from, unsigned char to, float fade) {
    return (unsigned char)(from + (to - from) * fade + 0.5f);
}

Office_Light office_light_at(int seconds) {
    Office_Look to = OFFICE_NIGHT;  // Also after midnight.
    for (Office_Look i = 0; i < OFFICE_LOOK_COUNT; ++i)
        if (seconds >= looks[i].start) to = i;
    Office_Look from = (to + OFFICE_LOOK_COUNT - 1) % OFFICE_LOOK_COUNT;
    int since = (seconds - looks[to].start + 24 * HOUR) % (24 * HOUR);
    float fade = since < FADE_SECONDS ? (float)since / FADE_SECONDS : 1;
    Color a = looks[from].tint, b = looks[to].tint;
    return (Office_Light){
        .from = from, .to = to, .fade = fade,
        .tint = {mix(a.r, b.r, fade), mix(a.g, b.g, fade), mix(a.b, b.b, fade), 255},
        .lamps = mix(looks[from].lamps, looks[to].lamps, fade),
    };
}

float office_light_hour_angle(int seconds) {
    return seconds / MINUTE % (12 * 60) * 0.5f;
}

float office_light_minute_angle(int seconds) {
    return seconds / MINUTE % 60 * 6.0f;
}
