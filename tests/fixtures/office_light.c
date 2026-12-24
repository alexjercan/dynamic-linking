/* The light of the room and the hands of the clock at fixed times. */
#include "office_light.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define AT(HOUR, MINUTE) ((HOUR) * 3600 + (MINUTE) * 60)
#define DAY AT(24, 0)

static bool near(float a, float b) { return fabsf(a - b) < 0.001f; }

static void check(int seconds, Office_Look from, Office_Look to, float fade, Color tint, int lamps) {
    Office_Light light = office_light_at(seconds);
    assert(light.from == from && light.to == to && near(light.fade, fade));
    assert(ColorIsEqual(light.tint, tint) && light.lamps == lamps);
}

/* The light never jumps, also not at the start of a look or at midnight. */
static void test_steps(void) {
    Office_Light last = office_light_at(DAY - 1);
    for (int second = 0; second < DAY; ++second) {
        Office_Light light = office_light_at(second);
        assert(abs(light.tint.r - last.tint.r) <= 1 && abs(light.tint.g - last.tint.g) <= 1 &&
               abs(light.tint.b - last.tint.b) <= 1 && abs(light.lamps - last.lamps) <= 1);
        assert(light.tint.a == 255 && light.fade >= 0 && light.fade <= 1);
        last = light;
    }
}

int main(void) {
    const Color morning = {255, 240, 226, 255}, evening = {238, 200, 186, 255}, night = {118, 118, 162, 255};
    // The start, the middle and the end of each fade.
    check(AT(6, 0), OFFICE_NIGHT, OFFICE_MORNING, 0, night, 255);
    check(AT(6, 45), OFFICE_NIGHT, OFFICE_MORNING, 0.5f, (Color){187, 179, 194, 255}, 128);
    check(AT(7, 30), OFFICE_NIGHT, OFFICE_MORNING, 1, morning, 0);
    check(AT(9, 0), OFFICE_MORNING, OFFICE_DAY, 0, morning, 0);
    check(AT(9, 45), OFFICE_MORNING, OFFICE_DAY, 0.5f, (Color){255, 248, 241, 255}, 0);
    check(AT(10, 30), OFFICE_MORNING, OFFICE_DAY, 1, WHITE, 0);
    check(AT(17, 0), OFFICE_DAY, OFFICE_EVENING, 0, WHITE, 0);
    check(AT(17, 45), OFFICE_DAY, OFFICE_EVENING, 0.5f, (Color){247, 228, 221, 255}, 128);
    check(AT(18, 30), OFFICE_DAY, OFFICE_EVENING, 1, evening, 255);
    check(AT(21, 0), OFFICE_EVENING, OFFICE_NIGHT, 0, evening, 255);
    check(AT(21, 45), OFFICE_EVENING, OFFICE_NIGHT, 0.5f, (Color){178, 159, 174, 255}, 255);
    check(AT(22, 30), OFFICE_EVENING, OFFICE_NIGHT, 1, night, 255);
    // Over midnight.
    check(DAY - 1, OFFICE_EVENING, OFFICE_NIGHT, 1, night, 255);
    check(0, OFFICE_EVENING, OFFICE_NIGHT, 1, night, 255);
    check(AT(6, 0) - 1, OFFICE_EVENING, OFFICE_NIGHT, 1, night, 255);
    test_steps();

    static const struct { int seconds; float hour, minute; } hands[] = {
        {AT(0, 0), 0, 0}, {AT(3, 0), 90, 0}, {AT(6, 30), 195, 180}, {AT(12, 0), 0, 0},
        {AT(15, 0), 90, 0}, {AT(23, 59), 359.5f, 354}, {AT(23, 59) + 59, 359.5f, 354},
    };
    for (size_t i = 0; i < sizeof hands / sizeof hands[0]; ++i)
        assert(near(office_light_hour_angle(hands[i].seconds), hands[i].hour) &&
               near(office_light_minute_angle(hands[i].seconds), hands[i].minute));

    // Each number on the input is a new time zone. Print the minute of the day in it.
    for (int hours; scanf("%d", &hours) == 1;) {
        char zone[32];
        snprintf(zone, sizeof zone, "TEST%d", -hours);
        setenv("TZ", zone, 1);
        sleep(2);  // The Office reads the zone once each second.
        printf("%d\n", office_light_now() / 60);
        fflush(stdout);
    }
    return 0;
}
