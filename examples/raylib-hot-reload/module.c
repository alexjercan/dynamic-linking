#include "module.h"
#include <raylib.h>

void app_update(void)
{
    ClearBackground(RAYWHITE);
    DrawText("Hello from the reloadable module!", 24, 72, 24, DARKBLUE);
    DrawText("Edit module.c and run make module", 24, 112, 18, DARKGRAY);
}
