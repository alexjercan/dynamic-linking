#include "../../modules/office/office.h"
#include "../../modules/office/office_map.h"
#include "../../src/ui.h"

#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>

#define WINDOW_TITLE "Office"
#define WINDOW_MIN_WIDTH 640
#define WINDOW_MIN_HEIGHT 360
#define TARGET_FPS 60
#define RESOURCE_DIR "../share/office"
#define PATH_CAP 4096

int main(int argc, char **argv) {
    if (argc > 2) {
        fprintf(stderr, "Usage: %s [folder]\n", argv[0]);
        return EXIT_FAILURE;
    }
    const char *requested = argc == 2 ? argv[1] : ".";
    char folder[PATH_CAP], resources[PATH_CAP];
    // The current folder has no path if it was deleted.
    const char *current = DirectoryExists(requested) && ChangeDirectory(requested) == 0 ? GetWorkingDirectory() : NULL;
    if (!current || (size_t)snprintf(folder, sizeof folder, "%s", current) >= sizeof folder) {
        fprintf(stderr, "Office: Could not open the folder %s\n", requested);
        return EXIT_FAILURE;
    }
    // The folder is absolute now. The art, the font, and the agent files have paths relative to the resources.
    const char *app = GetApplicationDirectory();
    int length = app && *app ? snprintf(resources, sizeof resources, "%s/%s", app, RESOURCE_DIR) : -1;
    if (length < 0 || (size_t)length >= sizeof resources || !DirectoryExists(resources) || ChangeDirectory(resources) != 0) {
        fputs("Office: Could not locate the installed resources.\n", stderr);
        return EXIT_FAILURE;
    }
    const struct ClankerModule *office = clanker_module();
    if (!office || office->abi != CLANKER_ABI || !office->update) {
        fputs("Office: Incompatible office library.\n", stderr);
        return EXIT_FAILURE;
    }
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(OFFICE_WIDTH, OFFICE_HEIGHT, WINDOW_TITLE);
    if (!IsWindowReady()) return EXIT_FAILURE;
    SetWindowMinSize(WINDOW_MIN_WIDTH, WINDOW_MIN_HEIGHT);
    SetExitKey(KEY_NULL);
    SetTargetFPS(TARGET_FPS);
    bool started = true;
    if (argc == 2) started = clanker_office_start(folder);
    else clanker_office_choose(folder);
    while (started && !WindowShouldClose()) {
        BeginDrawing();
        ClearBackground(clanker_gruber.bg);
        office->update(GetFrameTime());
        EndDrawing();
    }
    clanker_office_shutdown();
    CloseWindow();
    return started ? EXIT_SUCCESS : EXIT_FAILURE;
}
