#define _POSIX_C_SOURCE 200809L
#include <limits.h>

#define AIDS_IMPLEMENTATION
#include "../../modules/agent/agent_background.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    static const struct { int64_t ms; const char *text; } cases[] = {
        {-1, ""}, {0, "0.0s"}, {400, "0.4s"}, {45000, "45.0s"}, {59999, "59.9s"},
        {60000, "1m 00s"}, {300000, "5m 00s"}, {3599999, "59m 59s"},
        {3600000, "1h 00m"}, {3900000, "1h 05m"}, {360000000, "100h 00m"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        char text[BACKGROUND_DURATION_CAP] = "old";
        background_duration(text, sizeof text, cases[i].ms);
        if (strcmp(text, cases[i].text)) {
            fprintf(stderr, "%lld ms: expected \"%s\", got \"%s\"\n", (long long)cases[i].ms, cases[i].text, text);
            return 1;
        }
    }
    return 0;
}
