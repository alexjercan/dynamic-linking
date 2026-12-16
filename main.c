#define _POSIX_C_SOURCE 200809L

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <raylib.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define AIDS_IMPLEMENTATION
#include "vendor/aids.h"
#include "module.h"
#include "ui.h"

#define SESSION_TEMPLATE "build/session.XXXXXX"
#define COMMAND_MAX_LENGTH 4095
#define COMMAND_CHUNK_SIZE 1024
#define WINDOW_WIDTH 960
#define WINDOW_HEIGHT 640
#define WINDOW_MIN_WIDTH 640
#define WINDOW_MIN_HEIGHT 360
#define STATUS_TEXT_SIZE 16
#define UI_MARGIN 16
#define PICKER_TOP 104
#define UI_ROW_HEIGHT 28
#define EMPTY_BUTTON_WIDTH 188
#define EMPTY_BUTTON_HEIGHT 36
#define SOURCE_EXTENSION ".c"
#define MODULE_ABI_HEADER "module.h"
#define DIRECTORY_SUFFIX "/"
#define TARGET_FPS 60
#define NULL_DEVICE "/dev/null"
#define ARTIFACT_FORMAT "%s/%lu-%lu.so"

/* Command syntax. */
#define COMMAND_SEPARATORS " \t\r"
#define COMMAND_REGISTER "register"
#define COMMAND_REREGISTER "re-register"
#define COMMAND_UNREGISTER "unregister"
#define COMMAND_RELOAD "reload"
#define COMMAND_STATUS "status"
#define COMPILER_ARGS_SEPARATOR "--"
#define SOURCE_PLACEHOLDER "{source}"
#define OUTPUT_PLACEHOLDER "{output}"
#define DEFAULT_COMPILER "cc"

/* Target status values that the status command prints. */
#define STATUS_PENDING "pending"
#define STATUS_MISSING_FILE "missing file"
#define STATUS_BUILDING "building"
#define STATUS_COMPILER_FAILED "could not start compiler"
#define STATUS_BUILD_FAILED "build failed"
#define STATUS_LOAD_FAILED "load failed"
#define STATUS_ABI_REJECTED "ABI rejected"
#define PICKER_DUPLICATE "Module already registered."
#define STATUS_ACTIVE "active"

extern char **environ;

typedef struct {
    char *path;
    struct stat stamp;
} Watched_File;

typedef struct {
    const char *const *files;
    unsigned long file_count;
    const char *compiler;
    const char *const *args;
    unsigned long arg_count;
} Target_Spec;

typedef struct {
    const char *source;
    Aids_Array files; // Watched_File
    char *compiler;
    Aids_Array args; // char *
    char artifact[PATH_MAX];
    unsigned long id;
    unsigned long generation;
    pid_t builder;
    boolean dirty;
    boolean removed;
    const char *status;
    void *handle;
    const struct ClankerModule *module;
} Target;

typedef struct {
    char directory[sizeof SESSION_TEMPLATE];
    Aids_Array targets; // Target
    unsigned long next_id;
} Registry;

typedef struct {
    Aids_String_Builder line;
    boolean dropping;
    boolean closed;
} Command_Input;

static void array_append(Aids_Array *array, const void *item) {
    AIDS_ASSERT(aids_array_append(array, item) == AIDS_OK, "%s", aids_failure_reason());
}

static char *copy_string(const char *text) {
    char *copy = strdup(text);
    AIDS_ASSERT(copy != NULL, "Could not copy target specification");
    return copy;
}

static struct stat file_stamp(const char *path) {
    struct stat info;
    return stat(path, &info) == 0 ? info : (struct stat){0};
}

static boolean same_file(struct stat a, struct stat b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino &&
           a.st_size == b.st_size && a.st_mtim.tv_sec == b.st_mtim.tv_sec &&
           a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec &&
           a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

static void poll_files(Target *target) {
    Watched_File *files = (Watched_File *)target->files.items;
    for (unsigned long i = 0; i < target->files.count; ++i) {
        struct stat now = file_stamp(files[i].path);
        if (!same_file(files[i].stamp, now)) {
            files[i].stamp = now;
            target->dirty = true;
        }
    }
}

static pid_t run_command(char *const args[]) {
    posix_spawn_file_actions_t actions;
    pid_t child;
    int err = posix_spawn_file_actions_init(&actions);
    if (err == 0) {
        // The compiler must not consume commands from the host's stdin.
        err = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO,
                                               NULL_DEVICE, O_RDONLY, 0);
        if (err == 0) {
            err = posix_spawnp(&child, args[0], &actions, NULL, args, environ);
        }
        posix_spawn_file_actions_destroy(&actions);
    }
    if (err != 0) {
        aids_log(AIDS_ERROR, "Could not start %s: %s", args[0], strerror(err));
        return -1;
    }
    return child;
}

static void start_build(const Registry *registry, Target *target) {
    target->dirty = false;
    Watched_File *files = (Watched_File *)target->files.items;
    for (unsigned long i = 0; i < target->files.count; ++i) {
        if (files[i].stamp.st_mode == 0) {
            target->status = STATUS_MISSING_FILE;
            aids_log(AIDS_WARNING, "%s: Waiting for %s", target->source, files[i].path);
            return;
        }
    }
    snprintf(target->artifact, sizeof target->artifact, ARTIFACT_FORMAT,
             registry->directory, target->id, ++target->generation);

    Aids_Array argv;
    aids_array_init(&argv, sizeof(char *));
    array_append(&argv, &target->compiler);
    char **args = (char **)target->args.items;
    for (unsigned long i = 0; i < target->args.count; ++i) {
        char *arg = args[i];
        if (strcmp(arg, SOURCE_PLACEHOLDER) == 0) {
            arg = files[0].path;
        } else if (strcmp(arg, OUTPUT_PLACEHOLDER) == 0) {
            arg = target->artifact;
        }
        array_append(&argv, &arg);
    }
    char *end = NULL;
    array_append(&argv, &end);
    target->builder = run_command((char **)argv.items);
    target->status = target->builder > 0 ? STATUS_BUILDING : STATUS_COMPILER_FAILED;
    aids_array_free(&argv);
}

static void activate(Target *target) {
    void *handle = dlopen(target->artifact, RTLD_NOW | RTLD_LOCAL);
    if (handle == NULL) {
        target->status = STATUS_LOAD_FAILED;
        aids_log(AIDS_ERROR, "%s: Could not load module: %s", target->source, dlerror());
        return;
    }
    ClankerEntry entry = (ClankerEntry)dlsym(handle, CLANKER_ENTRY_SYMBOL);
    const struct ClankerModule *candidate = entry != NULL ? entry() : NULL;
    if (candidate == NULL || candidate->abi != CLANKER_ABI || candidate->update == NULL) {
        target->status = STATUS_ABI_REJECTED;
        aids_log(AIDS_ERROR, "%s: Missing or incompatible module interface", target->source);
        dlclose(handle);
        return;
    }

    if (target->handle != NULL) {
        dlclose(target->handle);
    }
    target->handle = handle;
    target->module = candidate;
    target->status = STATUS_ACTIVE;
    aids_log(AIDS_INFO, "%s: Activated generation %lu", target->source, target->generation);
}

static void finish_build(Target *target) {
    int result;
    pid_t finished = waitpid(target->builder, &result, WNOHANG);
    if (finished == 0 || (finished < 0 && errno == EINTR)) {
        return;
    }
    target->builder = 0;
    // If a file changed during this build, discard it and build again.
    if (!target->removed && !target->dirty) {
        if (finished < 0 || !WIFEXITED(result) || WEXITSTATUS(result) != 0) {
            target->status = STATUS_BUILD_FAILED;
            aids_log(AIDS_ERROR, "%s: Build failed for generation %lu",
                     target->source, target->generation);
        } else {
            activate(target);
        }
    }
    // The Linux loader keeps the active mapping after unlink.
    unlink(target->artifact);
}

static void free_recipe(Target *target) {
    Watched_File *files = (Watched_File *)target->files.items;
    for (unsigned long i = 0; i < target->files.count; ++i) {
        free(files[i].path);
    }
    char **args = (char **)target->args.items;
    for (unsigned long i = 0; i < target->args.count; ++i) {
        free(args[i]);
    }
    aids_array_free(&target->files);
    aids_array_free(&target->args);
    free(target->compiler);
}

static void poll_builds(Registry *registry) {
    Target *targets = (Target *)registry->targets.items;
    for (unsigned long i = 0; i < registry->targets.count;) {
        Target *target = &targets[i];
        if (!target->removed) {
            poll_files(target);
        }
        if (target->builder > 0) {
            finish_build(target);
        }
        if (target->builder <= 0 && target->removed) {
            free_recipe(target);
            --registry->targets.count;
            memmove(target, target + 1, (registry->targets.count - i) * sizeof *target);
            continue;
        }
        if (target->builder <= 0 && target->dirty) {
            start_build(registry, target);
        }
        ++i;
    }
}

static Target *find_target(Registry *registry, const char *source) {
    Target *targets = (Target *)registry->targets.items;
    for (unsigned long i = 0; i < registry->targets.count; ++i) {
        if (!targets[i].removed && strcmp(targets[i].source, source) == 0) {
            return &targets[i];
        }
    }
    return NULL;
}

// The transport supplies a spec; the registry owns a copy after this call.
static Aids_Result register_target(Registry *registry, const Target_Spec *spec,
                                   boolean replace) {
    if (spec->file_count == 0 || spec->compiler == NULL || spec->compiler[0] == '\0') {
        aids_log(AIDS_ERROR, "Invalid target specification");
        return AIDS_ERR;
    }
    const char *source = spec->files[0];
    if (source[0] == '\0' || source[0] == '-' || source[0] == '@') {
        aids_log(AIDS_ERROR, "Invalid source path: %s", source);
        return AIDS_ERR;
    }
    unsigned long sources = 0, outputs = 0;
    for (unsigned long i = 0; i < spec->arg_count; ++i) {
        sources += strcmp(spec->args[i], SOURCE_PLACEHOLDER) == 0;
        outputs += strcmp(spec->args[i], OUTPUT_PLACEHOLDER) == 0;
    }
    if (sources != 1 || outputs != 1) {
        aids_log(AIDS_ERROR, "Compiler arguments need one %s and one %s",
                 SOURCE_PLACEHOLDER, OUTPUT_PLACEHOLDER);
        return AIDS_ERR;
    }

    Target *current = find_target(registry, source);
    if (replace != (current != NULL)) {
        aids_log(AIDS_ERROR, "%s: %s", source,
                 replace ? "Not registered" : "Already registered");
        return AIDS_ERR;
    }

    Target target = {.compiler = copy_string(spec->compiler), .dirty = true,
                     .status = STATUS_PENDING};
    aids_array_init(&target.files, sizeof(Watched_File));
    aids_array_init(&target.args, sizeof(char *));
    for (unsigned long i = 0; i < spec->file_count; ++i) {
        Watched_File file = {.path = copy_string(spec->files[i])};
        array_append(&target.files, &file);
    }
    for (unsigned long i = 0; i < spec->arg_count; ++i) {
        char *arg = copy_string(spec->args[i]);
        array_append(&target.args, &arg);
    }
    target.source = ((Watched_File *)target.files.items)[0].path;
    if (replace) {
        // Keep the loaded module and any in-flight build until the frame loop reaps it.
        free_recipe(current);
        current->files = target.files;
        current->args = target.args;
        current->compiler = target.compiler;
        current->source = target.source;
        current->dirty = true;
        current->status = STATUS_PENDING;
    } else {
        target.id = ++registry->next_id;
        array_append(&registry->targets, &target);
    }
    aids_log(AIDS_INFO, "%s: %s", source, replace ? "Re-registered" : "Registered");
    return AIDS_OK;
}

static const char *const default_args[] = {
    "-std=c17", "-Wall", "-Wextra", "-Werror", "-O2", "-fPIC", "-shared",
    "-Wl,-z,defs", "-x", "c", SOURCE_PLACEHOLDER, "-o", OUTPUT_PLACEHOLDER, "-lraylib",
};

static void dispatch_command(Registry *registry, char *line) {
    const char *separators = COMMAND_SEPARATORS;
    char *save;
    char *verb = strtok_r(line, separators, &save);
    if (verb == NULL) {
        return;
    }
    if (strcmp(verb, COMMAND_STATUS) == 0) {
        if (strtok_r(NULL, separators, &save) != NULL) {
            aids_log(AIDS_ERROR, "Usage: %s", COMMAND_STATUS);
            return;
        }
        Target *targets = (Target *)registry->targets.items;
        unsigned long count = 0;
        for (unsigned long i = 0; i < registry->targets.count; ++i) {
            Target *target = &targets[i];
            if (!target->removed) {
                ++count;
                aids_log(AIDS_INFO, "%s: %s%s", target->source, target->status,
                         target->module != NULL ? " (module running)" : "");
            }
        }
        if (count == 0) {
            aids_log(AIDS_INFO, "No registered modules");
        }
        return;
    }
    if (strcmp(verb, COMMAND_RELOAD) == 0 || strcmp(verb, COMMAND_UNREGISTER) == 0) {
        const char *source = strtok_r(NULL, separators, &save);
        if (source == NULL || strtok_r(NULL, separators, &save) != NULL) {
            aids_log(AIDS_ERROR, "Usage: %s source", verb);
            return;
        }
        Target *target = find_target(registry, source);
        if (target == NULL) {
            aids_log(AIDS_ERROR, "%s: Not registered", source);
        } else if (strcmp(verb, COMMAND_RELOAD) == 0) {
            target->dirty = true;
            target->status = STATUS_PENDING;
            aids_log(AIDS_INFO, "%s: Reload queued", source);
        } else {
            if (target->handle != NULL) {
                dlclose(target->handle);
                target->handle = NULL;
                target->module = NULL;
            }
            target->removed = true;
            aids_log(AIDS_INFO, "%s: Unregistered", source);
        }
        return;
    }
    boolean replace = strcmp(verb, COMMAND_REREGISTER) == 0;
    if (!replace && strcmp(verb, COMMAND_REGISTER) != 0) {
        aids_log(AIDS_ERROR, "Expected %s, %s, %s, %s, or %s", COMMAND_REGISTER,
                 COMMAND_REREGISTER, COMMAND_UNREGISTER, COMMAND_RELOAD, COMMAND_STATUS);
        return;
    }

    Aids_Array files, args;
    aids_array_init(&files, sizeof(const char *));
    aids_array_init(&args, sizeof(const char *));
    const char *token = strtok_r(NULL, separators, &save);
    while (token != NULL && strcmp(token, COMPILER_ARGS_SEPARATOR) != 0) {
        array_append(&files, &token);
        token = strtok_r(NULL, separators, &save);
    }
    Target_Spec spec = {
        .files = (const char *const *)files.items,
        .file_count = files.count,
        .compiler = DEFAULT_COMPILER,
        .args = default_args,
        .arg_count = sizeof default_args / sizeof default_args[0],
    };
    if (token != NULL) {
        spec.compiler = strtok_r(NULL, separators, &save);
        while ((token = strtok_r(NULL, separators, &save)) != NULL) {
            array_append(&args, &token);
        }
        spec.args = (const char *const *)args.items;
        spec.arg_count = args.count;
    }
    register_target(registry, &spec, replace);
    aids_array_free(&args);
    aids_array_free(&files);
}

static void poll_commands(Registry *registry, Command_Input *input) {
    if (input->closed) {
        return;
    }
    struct pollfd stdin_poll = {.fd = STDIN_FILENO, .events = POLLIN};
    if (poll(&stdin_poll, 1, 0) <= 0) {
        return;
    }
    // Read at most one chunk per frame, even when a pipe is busy.
    char chunk[COMMAND_CHUNK_SIZE];
    ssize_t count = read(STDIN_FILENO, chunk, sizeof chunk);
    if (count <= 0) {
        input->closed = count == 0 || (errno != EINTR && errno != EAGAIN);
        return;
    }
    for (ssize_t i = 0; i < count; ++i) {
        char c = chunk[i];
        if (c == '\n') {
            if (!input->dropping && input->line.items.count != 0) {
                AIDS_ASSERT(aids_string_builder_appendc(&input->line, '\0') == AIDS_OK,
                            "%s", aids_failure_reason());
                dispatch_command(registry, (char *)input->line.items.items);
            }
            aids_string_builder_clear(&input->line);
            input->dropping = false;
        } else if (!input->dropping) {
            if (input->line.items.count >= COMMAND_MAX_LENGTH || c == '\0') {
                aids_log(AIDS_WARNING, "Ignoring invalid or overlong command");
                input->dropping = true;
            } else {
                AIDS_ASSERT(aids_string_builder_appendc(&input->line, c) == AIDS_OK,
                            "%s", aids_failure_reason());
            }
        }
    }
}

static void close_registry(Registry *registry) {
    Target *targets = (Target *)registry->targets.items;
    for (unsigned long i = 0; i < registry->targets.count; ++i) {
        Target *target = &targets[i];
        if (target->handle != NULL) {
            dlclose(target->handle);
        }
        if (target->builder > 0) {
            while (waitpid(target->builder, NULL, 0) < 0 && errno == EINTR) {
            }
            unlink(target->artifact);
        }
        free_recipe(target);
    }
    aids_array_free(&registry->targets);
    rmdir(registry->directory);
}

typedef struct {
    char *directory;
    const char *notice;
    FilePathList files;
    unsigned int count, selected, first;
} Module_Picker;

static void ui_text(Font font, const char *text, int x, int y, int size, Color color) {
    DrawTextEx(font, text, (Vector2){x, y}, size, 0, color);
}

static bool ui_hover(Rectangle rect) {
    return CheckCollisionPointRec(GetMousePosition(), rect);
}

static bool ui_button(Font font, Rectangle rect, const char *label) {
    bool hover = ui_hover(rect);
    DrawRectangleRec(rect, hover ? (Color){59, 87, 116, 255} : (Color){42, 63, 85, 255});
    int width = (int)MeasureTextEx(font, label, STATUS_TEXT_SIZE, 0).x;
    ui_text(font, label, (int)(rect.x + (rect.width - width) / 2),
            (int)(rect.y + (rect.height - STATUS_TEXT_SIZE) / 2), STATUS_TEXT_SIZE, WHITE);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void picker_close(Module_Picker *picker) {
    if (picker->directory == NULL) return;
    UnloadDirectoryFiles(picker->files);
    free(picker->directory);
    *picker = (Module_Picker){0};
    SetExitKey(KEY_ESCAPE);
}

static int compare_paths(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void picker_open(Module_Picker *picker, const char *directory) {
    char *path = copy_string(directory);
    picker_close(picker);
    picker->directory = path;
    picker->files = LoadDirectoryFiles(path);
    for (unsigned int i = 0; i < picker->files.count; ++i) {
        char **paths = picker->files.paths;
        if (DirectoryExists(paths[i]) || IsFileExtension(paths[i], SOURCE_EXTENSION)) {
            char *entry = paths[i];
            paths[i] = paths[picker->count];
            paths[picker->count++] = entry;
        }
    }
    if (picker->count > 1) {
        qsort(picker->files.paths, picker->count, sizeof *picker->files.paths, compare_paths);
    }
    SetExitKey(KEY_NULL);
}

static void picker_choose(Module_Picker *picker, Registry *registry, const char *path) {
    if (DirectoryExists(path)) {
        picker_open(picker, path);
        return;
    }
    const char *cwd = GetWorkingDirectory();
    size_t length = strlen(cwd);
    const char *source = strncmp(path, cwd, length) == 0 && path[length] == '/'
                         ? path + length + 1 : path;
    if (source[0] == '-' || source[0] == '@') source = path;
    if (find_target(registry, source) != NULL) {
        picker->notice = PICKER_DUPLICATE;
        return;
    }
    const char *files[] = {source, MODULE_ABI_HEADER};
    const Target_Spec spec = {
        .files = files,
        .file_count = sizeof files / sizeof files[0],
        .compiler = DEFAULT_COMPILER,
        .args = default_args,
        .arg_count = sizeof default_args / sizeof default_args[0],
    };
    if (register_target(registry, &spec, false) == AIDS_OK) picker_close(picker);
}

static void draw_picker(Font font, Module_Picker *picker, Registry *registry) {
    int width = GetScreenWidth() - 2 * UI_MARGIN;
    int rows = (GetScreenHeight() - CLANKER_STATUS_HEIGHT - PICKER_TOP) / UI_ROW_HEIGHT;
    ui_text(font, "Add a C module", UI_MARGIN, UI_MARGIN, 24, DARKGRAY);
    if (ui_button(font, (Rectangle){GetScreenWidth() - UI_MARGIN - 88, UI_MARGIN, 88, 30},
                  "Cancel") || IsKeyPressed(KEY_ESCAPE)) {
        picker_close(picker);
        return;
    }
    if (ui_button(font, (Rectangle){UI_MARGIN, 56, 76, 30}, "Up") ||
        IsKeyPressed(KEY_BACKSPACE)) {
        const char *parent = GetPrevDirectoryPath(picker->directory);
        if (DirectoryExists(parent)) picker_open(picker, parent);
        return;
    }
    BeginScissorMode(UI_MARGIN + 88, 56, width - 88, 30);
    ui_text(font, picker->notice != NULL ? picker->notice : picker->directory,
            UI_MARGIN + 88, 63, STATUS_TEXT_SIZE, picker->notice != NULL ? MAROON : DARKGRAY);
    EndScissorMode();
    if (picker->count == 0) {
        ui_text(font, "No C sources or folders here.", UI_MARGIN, PICKER_TOP,
                STATUS_TEXT_SIZE, DARKGRAY);
        return;
    }
    if (IsKeyPressed(KEY_ENTER)) {
        picker_choose(picker, registry, picker->files.paths[picker->selected]);
        return;
    }
    if (IsKeyPressed(KEY_UP) && picker->selected > 0) --picker->selected;
    if (IsKeyPressed(KEY_DOWN) && picker->selected + 1 < picker->count) ++picker->selected;
    if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_DOWN)) {
        if (picker->selected < picker->first) picker->first = picker->selected;
        if (picker->selected >= picker->first + (unsigned int)rows) {
            picker->first = picker->selected - (unsigned int)rows + 1;
        }
    }
    int first = (int)picker->first - (int)GetMouseWheelMove();
    int max_first = picker->count > (unsigned int)rows ? (int)picker->count - rows : 0;
    picker->first = first < 0 ? 0u : (unsigned int)(first > max_first ? max_first : first);
    for (int row = 0; row < rows && picker->first + (unsigned int)row < picker->count; ++row) {
        unsigned int i = picker->first + (unsigned int)row;
        const char *path = picker->files.paths[i];
        Rectangle box = {UI_MARGIN, PICKER_TOP + row * UI_ROW_HEIGHT, width, UI_ROW_HEIGHT};
        bool hover = ui_hover(box);
        if (hover || i == picker->selected) DrawRectangleRec(box, (Color){219, 231, 242, 255});
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            picker_choose(picker, registry, path);
            return;
        }
        BeginScissorMode((int)box.x, (int)box.y, width, UI_ROW_HEIGHT);
        ui_text(font, TextFormat("%s%s", GetFileName(path),
                                DirectoryExists(path) ? DIRECTORY_SUFFIX : ""),
                UI_MARGIN + 8, (int)box.y + 6, STATUS_TEXT_SIZE, DARKGRAY);
        EndScissorMode();
    }
}

static void draw_module_status(Font font, const Registry *registry, unsigned long active,
                               unsigned long total, Rectangle status) {
    if (!ui_hover(status)) return;
    int rows = (int)(status.y - UI_MARGIN) / UI_ROW_HEIGHT - 1;
    if (total < (unsigned long)rows) rows = (int)total;
    int top = (int)status.y - (rows + 1) * UI_ROW_HEIGHT;
    int width = GetScreenWidth() - 2 * UI_MARGIN;
    DrawRectangle(UI_MARGIN, top, width, (rows + 1) * UI_ROW_HEIGHT, (Color){38, 48, 61, 255});
    ui_text(font, total == 0 ? "No modules registered" :
            TextFormat("%lu active / %lu registered", active, total),
            UI_MARGIN + 10, top + 6, STATUS_TEXT_SIZE, WHITE);
    BeginScissorMode(UI_MARGIN + 10, top + UI_ROW_HEIGHT, width - 20, rows * UI_ROW_HEIGHT);
    const Target *targets = (const Target *)registry->targets.items;
    int row = 0;
    for (unsigned long i = 0; i < registry->targets.count && row < rows; ++i) {
        if (targets[i].removed) continue;
        ++row;
        bool last = row == rows && total > (unsigned long)rows;
        ui_text(font, last ? TextFormat("... %lu more (see terminal status)", total - row + 1) :
                TextFormat("%s - %s%s", targets[i].source, targets[i].status,
                           targets[i].module != NULL && strcmp(targets[i].status, STATUS_ACTIVE) != 0
                           ? " (still running)" : ""),
                UI_MARGIN + 10, top + row * UI_ROW_HEIGHT + 6, STATUS_TEXT_SIZE, WHITE);
    }
    EndScissorMode();
}

int main(void) {
    Registry registry = {.directory = SESSION_TEMPLATE};
    Command_Input input = {0};
    Module_Picker picker = {0};
    Font font;
    if (mkdtemp(registry.directory) == NULL) {
        aids_log(AIDS_ERROR, "Could not create session directory: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    aids_array_init(&registry.targets, sizeof(Target));
    aids_string_builder_init(&input.line);

    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(WINDOW_WIDTH, WINDOW_HEIGHT, "Clanker");
    SetWindowMinSize(WINDOW_MIN_WIDTH, WINDOW_MIN_HEIGHT);
    SetTargetFPS(TARGET_FPS);
    if (!clanker_load_ui_font(&font)) {
        aids_string_builder_free(&input.line);
        close_registry(&registry);
        CloseWindow();
        return EXIT_FAILURE;
    }
    aids_log(AIDS_INFO, "Ready: type register source [watch ...] [-- compiler args ...]");
    while (!WindowShouldClose()) {
        poll_commands(&registry, &input);
        poll_builds(&registry);
        BeginDrawing();
        ClearBackground(RAYWHITE);
        float delta_seconds = GetFrameTime();
        unsigned long active = 0, registered = 0;
        const Target *targets = (const Target *)registry.targets.items;
        int width = GetScreenWidth(), bar_y = GetScreenHeight() - CLANKER_STATUS_HEIGHT;
        Rectangle plus = {width - CLANKER_STATUS_HEIGHT - 4, bar_y + 2,
                          CLANKER_STATUS_HEIGHT, CLANKER_STATUS_HEIGHT - 4};
        bool plus_clicked = ui_hover(plus) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        if (plus_clicked) {
            if (picker.directory == NULL) picker_open(&picker, GetWorkingDirectory());
            else picker_close(&picker);
        }
        for (unsigned long i = 0; i < registry.targets.count; ++i) {
            registered += !targets[i].removed;
            const struct ClankerModule *module = targets[i].module;
            if (module != NULL) {
                if (picker.directory == NULL && !plus_clicked) module->update(delta_seconds);
                ++active;
            }
        }
        if (picker.directory != NULL) {
            if (!plus_clicked) draw_picker(font, &picker, &registry);
        } else if (registered == 0) {
            const char *label = "No modules loaded";
            int title_size = 30;
            int title_width = (int)MeasureTextEx(font, label, title_size, 0).x;
            int center = bar_y / 2;
            ui_text(font, label, (width - title_width) / 2, center - 48, title_size, DARKGRAY);
            Rectangle add = {(width - EMPTY_BUTTON_WIDTH) / 2, center,
                             EMPTY_BUTTON_WIDTH, EMPTY_BUTTON_HEIGHT};
            if (ui_button(font, add, "+ Add module")) picker_open(&picker, GetWorkingDirectory());
        }
        DrawRectangle(0, bar_y, width, CLANKER_STATUS_HEIGHT, (Color){28, 37, 49, 255});
        const char *label = TextFormat("Modules active: %lu", active);
        int label_width = (int)MeasureTextEx(font, label, STATUS_TEXT_SIZE, 0).x;
        DrawCircle(UI_MARGIN, bar_y + CLANKER_STATUS_HEIGHT / 2, 4,
                   active > 0 ? (Color){93, 220, 147, 255} : (Color){145, 159, 174, 255});
        ui_text(font, label, UI_MARGIN + 12, bar_y + 6, STATUS_TEXT_SIZE, WHITE);
        ui_button(font, plus, "+");
        if (picker.directory == NULL) {
            Rectangle status = {0, bar_y, label_width + UI_MARGIN * 2, CLANKER_STATUS_HEIGHT};
            draw_module_status(font, &registry, active, registered, status);
        }
        EndDrawing();
    }
    picker_close(&picker);
    aids_string_builder_free(&input.line);
    close_registry(&registry);
    UnloadFont(font);
    CloseWindow();
    return EXIT_SUCCESS;
}
