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
#include "../vendor/aids.h"
#undef AIDS_IMPLEMENTATION
#include "module.h"
#include "command_parse.h"
#include "ui.h"

#define SESSION_TEMPLATE "build/session.XXXXXX"
#define COMMAND_CHUNK_SIZE 1024
#define WINDOW_WIDTH 960
#define WINDOW_HEIGHT 640
#define WINDOW_MIN_WIDTH 640
#define WINDOW_MIN_HEIGHT 360
#define EMPTY_TEXT_SIZE 19
#define EMPTY_TITLE_SIZE 36
#define EMPTY_TITLE_OFFSET 54
#define TARGET_FPS 60
#define NULL_DEVICE "/dev/null"
#define ARTIFACT_FORMAT "%s/%lu-%lu.so"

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
#define STATUS_ACTIVE "active"
#define STATUS_HANDOFF_REJECTED "state handoff rejected"

extern char **environ;

typedef struct {
    char *path;
    struct stat stamp;
} Watched_File;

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
    if (candidate == NULL || candidate->abi != CLANKER_ABI ||
        (candidate->update == NULL && candidate->overlay == NULL)) {
        target->status = STATUS_ABI_REJECTED;
        aids_log(AIDS_ERROR, "%s: Missing or incompatible module interface", target->source);
        dlclose(handle);
        return;
    }

    if ((candidate->reload_state || candidate->adopt_state || candidate->release_state) &&
        !(candidate->reload_state && candidate->adopt_state && candidate->release_state)) {
        target->status = STATUS_ABI_REJECTED;
        aids_log(AIDS_ERROR, "%s: Incomplete module reload hooks", target->source);
        dlclose(handle);
        return;
    }
    if (target->handle != NULL) {
        const struct ClankerModule *old = target->module;
        uint32_t version = 0;
        void *state = old->reload_state ? old->reload_state(&version) : NULL;
        if (state != NULL) {
            if (!candidate->adopt_state || !candidate->adopt_state(state, version)) {
                target->status = STATUS_HANDOFF_REJECTED;
                aids_log(AIDS_ERROR, "%s: New module rejected live state; kept active module",
                         target->source);
                dlclose(handle);
                return;
            }
            old->release_state();
        }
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
static Aids_Result register_target(Registry *registry, const struct ClankerRegistration *spec,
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
    "-Wl,-z,defs", "-Isrc", "-x", "c", SOURCE_PLACEHOLDER, "-o", OUTPUT_PLACEHOLDER, "-lraylib",
};

static void execute_command(void *context, const struct ClankerCommand *command) {
    Registry *registry = context;
    switch (command->kind) {
    case CLANKER_STATUS: {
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
    case CLANKER_RELOAD:
    case CLANKER_UNREGISTER: {
        const char *source = command->source;
        Target *target = find_target(registry, source);
        if (target == NULL) {
            aids_log(AIDS_ERROR, "%s: Not registered", source);
        } else if (command->kind == CLANKER_RELOAD) {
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
    case CLANKER_REGISTER:
    case CLANKER_REREGISTER: {
        struct ClankerRegistration spec = command->registration;
        if (spec.compiler == NULL) {
            spec.compiler = DEFAULT_COMPILER;
            spec.args = default_args;
            spec.arg_count = sizeof default_args / sizeof default_args[0];
        }
        register_target(registry, &spec, command->kind == CLANKER_REREGISTER);
        return;
    }
    }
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
                parse_command((char *)input->line.items.items, execute_command, registry);
            }
            aids_string_builder_clear(&input->line);
            input->dropping = false;
        } else if (!input->dropping) {
            if (input->line.items.count >= CLANKER_COMMAND_MAX_LENGTH || c == '\0') {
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

static void draw_empty_state(Font font) {
    int center_x = GetScreenWidth() / 2, center_y = GetScreenHeight() / 2;
    const char *title = "No modules loaded";
    const char *hint = "In the terminal, type: " COMMAND_REGISTER " source.c";
    float title_width = MeasureTextEx(font, title, EMPTY_TITLE_SIZE, 0).x;
    float hint_width = MeasureTextEx(font, hint, EMPTY_TEXT_SIZE, 0).x;
    DrawTextEx(font, title, (Vector2){center_x - title_width / 2, center_y - EMPTY_TITLE_OFFSET},
               EMPTY_TITLE_SIZE, 0, clanker_gruber.text);
    DrawTextEx(font, hint, (Vector2){center_x - hint_width / 2, center_y},
               EMPTY_TEXT_SIZE, 0, clanker_gruber.muted);
}

typedef struct {
    struct ClankerCommand command;
    bool pending;
} Command_Queue;

static bool valid_strings(const char *const *items, size_t count) {
    if (count != 0 && items == NULL) return false;
    for (size_t i = 0; i < count; ++i) {
        if (items[i] == NULL) return false;
    }
    return true;
}

static const char **copy_strings(const char *const *items, size_t count) {
    if (count == 0) return NULL;
    const char **copy = calloc(count, sizeof *copy);
    AIDS_ASSERT(copy != NULL, "Could not copy command arguments");
    for (size_t i = 0; i < count; ++i) copy[i] = copy_string(items[i]);
    return copy;
}

static void free_strings(const char *const *items, size_t count) {
    for (size_t i = 0; i < count; ++i) free((void *)items[i]);
    free((void *)items);
}

static bool queue_command(void *context, const struct ClankerCommand *command) {
    Command_Queue *queue = context;
    if (queue->pending || command == NULL) return false;
    struct ClankerCommand queued = *command;
    switch (command->kind) {
    case CLANKER_REGISTER:
    case CLANKER_REREGISTER: {
        const struct ClankerRegistration *spec = &command->registration;
        if (spec->file_count == 0 || (spec->arg_count != 0 && spec->compiler == NULL) ||
            !valid_strings(spec->files, spec->file_count) ||
            !valid_strings(spec->args, spec->arg_count)) return false;
        struct ClankerRegistration *copy = &queued.registration;
        copy->files = copy_strings(spec->files, spec->file_count);
        copy->args = copy_strings(spec->args, spec->arg_count);
        if (spec->compiler != NULL) copy->compiler = copy_string(spec->compiler);
        break;
    }
    case CLANKER_RELOAD:
    case CLANKER_UNREGISTER:
        if (command->source == NULL || command->source[0] == '\0') return false;
        queued.source = copy_string(command->source);
        break;
    case CLANKER_STATUS:
        break;
    default:
        return false;
    }
    queue->command = queued;
    queue->pending = true;
    return true;
}

static void run_queued_command(Registry *registry, const Command_Queue *queue) {
    if (!queue->pending) return;
    const struct ClankerCommand *command = &queue->command;
    execute_command(registry, command);
    switch (command->kind) {
    case CLANKER_REGISTER:
    case CLANKER_REREGISTER:
        free_strings(command->registration.files, command->registration.file_count);
        free_strings(command->registration.args, command->registration.arg_count);
        free((void *)command->registration.compiler);
        break;
    case CLANKER_RELOAD:
    case CLANKER_UNREGISTER:
        free((void *)command->source);
        break;
    case CLANKER_STATUS:
        break;
    }
}

static bool draw_overlays(const Registry *registry, Aids_Array *snapshot, Command_Queue *queue) {
    const Target *targets = (const Target *)registry->targets.items;
    snapshot->count = 0;
    bool has_overlay = false;
    for (unsigned long i = 0; i < registry->targets.count; ++i) {
        if (targets[i].removed) continue;
        const struct ClankerModule *module = targets[i].module;
        has_overlay |= module != NULL && module->overlay != NULL;
        const struct ClankerTargetStatus status = {targets[i].source, targets[i].status, module != NULL};
        array_append(snapshot, &status);
    }
    if (!has_overlay) return false;
    const struct ClankerHost host = {
        .context = queue,
        .targets = (const struct ClankerTargetStatus *)snapshot->items,
        .target_count = snapshot->count,
        .execute = queue_command,
    };
    bool modal = false;
    for (unsigned long i = 0; i < registry->targets.count; ++i) {
        const struct ClankerModule *module = targets[i].module;
        if (!targets[i].removed && module != NULL && module->overlay != NULL) {
            modal |= module->overlay(&host);
        }
    }
    return modal;
}

int main(void) {
    Registry registry = {.directory = SESSION_TEMPLATE};
    Command_Input input = {0};
    Font font;
    if (mkdtemp(registry.directory) == NULL) {
        aids_log(AIDS_ERROR, "Could not create session directory: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    aids_array_init(&registry.targets, sizeof(Target));
    aids_string_builder_init(&input.line);

    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(WINDOW_WIDTH, WINDOW_HEIGHT, "Clanker");
    SetExitKey(KEY_NULL);
    SetWindowMinSize(WINDOW_MIN_WIDTH, WINDOW_MIN_HEIGHT);
    SetTargetFPS(TARGET_FPS);
    if (!clanker_load_ui_font(&font, CLANKER_FONT_ATLAS_SIZE, CLANKER_FONT_PATH)) {
        aids_string_builder_free(&input.line);
        close_registry(&registry);
        CloseWindow();
        return EXIT_FAILURE;
    }
    aids_log(AIDS_INFO, "Ready: type register source [watch ...] [-- compiler args ...]");
    Aids_Array snapshot;
    aids_array_init(&snapshot, sizeof(struct ClankerTargetStatus));
    bool modal_overlay = false;
    while (!WindowShouldClose()) {
        poll_commands(&registry, &input);
        poll_builds(&registry);
        BeginDrawing();
        ClearBackground(clanker_gruber.bg);
        float delta_seconds = GetFrameTime();
        unsigned long registered = 0;
        const Target *targets = (const Target *)registry.targets.items;
        for (unsigned long i = 0; i < registry.targets.count; ++i) {
            if (targets[i].removed) continue;
            ++registered;
            const struct ClankerModule *module = targets[i].module;
            if (module != NULL && module->update != NULL && !modal_overlay) {
                module->update(delta_seconds);
            }
        }
        if (registered == 0) draw_empty_state(font);
        Command_Queue queue = {0};
        modal_overlay = draw_overlays(&registry, &snapshot, &queue);
        EndDrawing();
        run_queued_command(&registry, &queue);
    }
    aids_array_free(&snapshot);
    aids_string_builder_free(&input.line);
    close_registry(&registry);
    UnloadFont(font);
    CloseWindow();
    return EXIT_SUCCESS;
}
