#include "../../modules/office/office.h"
#include "../../modules/office/office_map.h"
#include "../../modules/agent/platform.h"
#include "../../src/ui.h"

#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>

#define WINDOW_TITLE "Office"
#define WINDOW_MIN_WIDTH 640
#define WINDOW_MIN_HEIGHT 360
#define TARGET_FPS 60
/* The repository, seen from build/office. */
#define RESOURCE_DIR ".."
#define PATH_CAP 4096

int main(int argc, char **argv) {
    if (argc > 2) {
        fprintf(stderr, "Usage: %s [folder]\n", argv[0]);
        return EXIT_FAILURE;
    }
    const char *requested = argc == 2 ? argv[1] : ".";
    char folder[PATH_CAP], resources[PATH_CAP];
    if (!DirectoryExists(requested) || !platform_path_resolve(requested, folder, sizeof folder)) {
        fprintf(stderr, "Office: Could not open the folder %s\n", requested);
        return EXIT_FAILURE;
    }
    // The folder is absolute now. The art, the font, and the agent files have paths relative to the resources.
    int length = snprintf(resources, sizeof resources, "%s/%s", GetApplicationDirectory(), RESOURCE_DIR);
    if (length < 0 || (size_t)length >= sizeof resources || ChangeDirectory(resources) != 0 || !FileExists(CLANKER_FONT_PATH)) {
        fputs("Office: Could not find its resources. Run it from the build folder of the repository.\n", stderr);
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
    const struct ClankerModule *office = clanker_module();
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
