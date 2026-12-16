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

#define SESSION_TEMPLATE "build/session.XXXXXX"
#define COMMAND_MAX_LENGTH 4095
#define COMMAND_CHUNK_SIZE 1024
#define WINDOW_WIDTH 600
#define WINDOW_HEIGHT 240
#define TARGET_FPS 60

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
    unsigned long generation;
    pid_t builder;
    boolean dirty;
    void *handle;
    const struct ClankerModule *module;
} Target;

typedef struct {
    char directory[sizeof SESSION_TEMPLATE];
    Aids_Array targets; // Target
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
                                               "/dev/null", O_RDONLY, 0);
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

static void start_build(Registry *registry, unsigned long index) {
    Target *target = &((Target *)registry->targets.items)[index];
    target->dirty = false;
    snprintf(target->artifact, sizeof target->artifact, "%s/%lu-%lu.so",
             registry->directory, index + 1, ++target->generation);

    Aids_Array argv;
    aids_array_init(&argv, sizeof(char *));
    array_append(&argv, &target->compiler);
    char **args = (char **)target->args.items;
    Watched_File *files = (Watched_File *)target->files.items;
    for (unsigned long i = 0; i < target->args.count; ++i) {
        char *arg = args[i];
        if (strcmp(arg, "{source}") == 0) {
            arg = files[0].path;
        } else if (strcmp(arg, "{output}") == 0) {
            arg = target->artifact;
        }
        array_append(&argv, &arg);
    }
    char *end = NULL;
    array_append(&argv, &end);
    target->builder = run_command((char **)argv.items);
    aids_array_free(&argv);
}

static void activate(Target *target) {
    void *handle = dlopen(target->artifact, RTLD_NOW | RTLD_LOCAL);
    if (handle == NULL) {
        aids_log(AIDS_ERROR, "%s: Could not load module: %s", target->source, dlerror());
        return;
    }
    ClankerEntry entry = (ClankerEntry)dlsym(handle, "clanker_module");
    const struct ClankerModule *candidate = entry != NULL ? entry() : NULL;
    if (candidate == NULL || candidate->abi != CLANKER_ABI || candidate->update == NULL) {
        aids_log(AIDS_ERROR, "%s: Missing or incompatible module interface", target->source);
        dlclose(handle);
        return;
    }

    if (target->handle != NULL) {
        dlclose(target->handle);
    }
    target->handle = handle;
    target->module = candidate;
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
    if (!target->dirty) {
        if (finished < 0 || !WIFEXITED(result) || WEXITSTATUS(result) != 0) {
            aids_log(AIDS_ERROR, "%s: Build failed for generation %lu",
                     target->source, target->generation);
        } else {
            activate(target);
        }
    }
    // The Linux loader keeps the active mapping after unlink.
    unlink(target->artifact);
}

static void poll_builds(Registry *registry) {
    Target *targets = (Target *)registry->targets.items;
    for (unsigned long i = 0; i < registry->targets.count; ++i) {
        Target *target = &targets[i];
        poll_files(target);
        if (target->builder > 0) {
            finish_build(target);
        }
        if (target->builder <= 0 && target->dirty) {
            start_build(registry, i);
        }
    }
}

// The transport supplies a spec; the registry owns a copy after this call.
static Aids_Result register_target(Registry *registry, const Target_Spec *spec) {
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
        sources += strcmp(spec->args[i], "{source}") == 0;
        outputs += strcmp(spec->args[i], "{output}") == 0;
    }
    if (sources != 1 || outputs != 1) {
        aids_log(AIDS_ERROR, "Compiler arguments need one {source} and one {output}");
        return AIDS_ERR;
    }

    const Target *targets = (const Target *)registry->targets.items;
    for (unsigned long i = 0; i < registry->targets.count; ++i) {
        if (strcmp(targets[i].source, source) == 0) {
            aids_log(AIDS_ERROR, "%s: Already registered", source);
            return AIDS_ERR;
        }
    }

    Target target = {.compiler = copy_string(spec->compiler), .dirty = true};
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
    array_append(&registry->targets, &target);
    aids_log(AIDS_INFO, "%s: Registered", source);
    return AIDS_OK;
}

static void dispatch_command(Registry *registry, char *line) {
    static const char *const default_args[] = {
        "-std=c17", "-Wall", "-Wextra", "-Werror", "-O2", "-fPIC", "-shared",
        "-Wl,-z,defs", "-x", "c", "{source}", "-o", "{output}", "-lraylib",
    };
    const char *separators = " \t\r";
    char *save;
    char *verb = strtok_r(line, separators, &save);
    if (verb == NULL) {
        return;
    }
    if (strcmp(verb, "register") != 0) {
        aids_log(AIDS_ERROR, "Expected: register source [watch ...] [-- compiler args ...]");
        return;
    }

    Aids_Array files, args;
    aids_array_init(&files, sizeof(const char *));
    aids_array_init(&args, sizeof(const char *));
    const char *token = strtok_r(NULL, separators, &save);
    while (token != NULL && strcmp(token, "--") != 0) {
        array_append(&files, &token);
        token = strtok_r(NULL, separators, &save);
    }
    Target_Spec spec = {
        .files = (const char *const *)files.items,
        .file_count = files.count,
        .compiler = "cc",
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
    register_target(registry, &spec);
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
        Watched_File *files = (Watched_File *)target->files.items;
        for (unsigned long j = 0; j < target->files.count; ++j) {
            free(files[j].path);
        }
        char **args = (char **)target->args.items;
        for (unsigned long j = 0; j < target->args.count; ++j) {
            free(args[j]);
        }
        aids_array_free(&target->files);
        aids_array_free(&target->args);
        free(target->compiler);
    }
    aids_array_free(&registry->targets);
    rmdir(registry->directory);
}

int main(void) {
    Registry registry = {.directory = SESSION_TEMPLATE};
    Command_Input input = {0};
    if (mkdtemp(registry.directory) == NULL) {
        aids_log(AIDS_ERROR, "Could not create session directory: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    aids_array_init(&registry.targets, sizeof(Target));
    aids_string_builder_init(&input.line);

    InitWindow(WINDOW_WIDTH, WINDOW_HEIGHT, "Clanker");
    SetTargetFPS(TARGET_FPS);
    aids_log(AIDS_INFO, "Ready: type register source [watch ...] [-- compiler args ...]");
    while (!WindowShouldClose()) {
        poll_commands(&registry, &input);
        poll_builds(&registry);
        BeginDrawing();
        ClearBackground(RAYWHITE);
        float delta_seconds = GetFrameTime();
        unsigned long active = 0;
        const Target *targets = (const Target *)registry.targets.items;
        for (unsigned long i = 0; i < registry.targets.count; ++i) {
            const struct ClankerModule *module = targets[i].module;
            if (module != NULL) {
                module->update(delta_seconds);
                ++active;
            }
        }
        DrawText(registry.targets.count == 0 ? "Register a module from the terminal" :
                 TextFormat("Modules active: %lu / %lu", active, registry.targets.count),
                 24, 200, 18, DARKGRAY);
        EndDrawing();
    }
    aids_string_builder_free(&input.line);
    close_registry(&registry);
    CloseWindow();
    return EXIT_SUCCESS;
}
