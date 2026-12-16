#define _POSIX_C_SOURCE 200809L

#include "module.h"
#include <dlfcn.h>
#include <raylib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

struct Module {
    void *handle;
    AppUpdate update;
    char attempted[256];
};

static void reload_module(struct Module *module)
{
    char path[sizeof module->attempted] = "build/";
    char *name = path + sizeof "build/" - 1;
    size_t capacity = sizeof path - (sizeof "build/" - 1) - 1;
    ssize_t length = readlink("build/current.so", name, capacity);
    if (length <= 0 || (size_t)length == capacity) {
        return;
    }
    name[length] = '\0';
    if (strcmp(path, module->attempted) == 0) {
        return;
    }
    strcpy(module->attempted, path);

    void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (handle == NULL) {
        fprintf(stderr, "Could not load %s: %s\n", path, dlerror());
        return;
    }

    AppUpdate update = (AppUpdate)dlsym(handle, "app_update");
    if (update == NULL) {
        fprintf(stderr, "Could not find app_update in %s\n", path);
        dlclose(handle);
        return;
    }

    /* Swap only after the new module is ready, with no callback running. */
    if (module->handle != NULL) {
        dlclose(module->handle);
    }
    module->handle = handle;
    module->update = update;
    fprintf(stderr, "Loaded %s\n", path);
}

int main(void)
{
    struct Module module = {0};
    InitWindow(520, 200, "raylib hot reload");
    SetTargetFPS(60);

    while (!WindowShouldClose()) {
        reload_module(&module);
        BeginDrawing();
        if (module.update != NULL) {
            module.update();
        } else {
            ClearBackground(RAYWHITE);
            DrawText("Waiting for a module: run make module", 24, 72, 20, DARKGRAY);
        }
        EndDrawing();
    }

    if (module.handle != NULL) {
        dlclose(module.handle);
    }
    CloseWindow();
    return 0;
}
