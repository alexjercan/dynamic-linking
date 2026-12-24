#ifndef OFFICE_LIGHT_H
#define OFFICE_LIGHT_H

#include <raylib.h>

/* The light of the room and the hands of the clock at a time of day. Times are seconds after midnight. */

/* Frames of the window sheet, in the order of the day. */
typedef enum {
    OFFICE_MORNING,
    OFFICE_DAY,
    OFFICE_EVENING,
    OFFICE_NIGHT,
    OFFICE_LOOK_COUNT,
} Office_Look;

typedef struct {
    Office_Look from, to;
    float fade;           // From 0 to 1, how much of the new look shows.
    Color tint;           // The room is multiplied by this. White by day.
    unsigned char lamps;  // 0 is off, 255 is on.
} Office_Light;

/* The local time now. It follows a change of the system time or time zone. */
int office_light_now(void);
Office_Light office_light_at(int seconds);
/* Degrees clockwise from 12. The hands move once each minute. */
float office_light_hour_angle(int seconds);
float office_light_minute_angle(int seconds);

#endif
