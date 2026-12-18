#define _XOPEN_SOURCE 700

#include "../../src/module.h"
#include "../../src/ui.h"
#include "../../modules/agent/chat.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#define WINDOW_WIDTH 960
#define WINDOW_HEIGHT 640
#define WINDOW_MIN_WIDTH 640
#define WINDOW_MIN_HEIGHT 360
#define TARGET_FPS 60
#define RESOURCE_DIR "../share/clanker"

int main(void) {
    char path[PATH_MAX], resources[PATH_MAX];
    const char *app = GetApplicationDirectory();
    int len = app && *app ? snprintf(path, sizeof path, "%s/%s", app, RESOURCE_DIR) : -1;
    if (len < 0 || (size_t)len >= sizeof path || !realpath(path, resources)) {
        fputs("Clanker: Could not locate the installed resources.\n", stderr);
        return EXIT_FAILURE;
    }
    const struct ClankerModule *chat = clanker_module();
    if (!chat || chat->abi != CLANKER_ABI || !chat->update) {
        fputs("Clanker: Incompatible agents library.\n", stderr);
        return EXIT_FAILURE;
    }
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(WINDOW_WIDTH, WINDOW_HEIGHT, "Clanker");
    if (!IsWindowReady()) return EXIT_FAILURE;
    SetWindowMinSize(WINDOW_MIN_WIDTH, WINDOW_MIN_HEIGHT);
    SetExitKey(KEY_NULL);
    SetTargetFPS(TARGET_FPS);
    bool started = clanker_chat_start_standalone(resources);
    if (started) {
        while (!WindowShouldClose()) {
            BeginDrawing();
            ClearBackground(clanker_gruber.bg);
            chat->update(GetFrameTime());
            EndDrawing();
        }
    }
    clanker_chat_shutdown();
    CloseWindow();
    return started ? EXIT_SUCCESS : EXIT_FAILURE;
}
