#define _POSIX_C_SOURCE 200809L
#include "chat_file.h"
#include "agent_workspace.h"

#include <errno.h>
#include <gio/gio.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <webp/decode.h>

#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define FILE_RECHECK_SECONDS 3.0
#define FILE_TEXTURE_BUDGET (96u * 1024u * 1024u)
#define DESKTOP_TMPDIR_ENV "TMPDIR"
#define DESKTOP_SHORT_TMPDIR "/tmp"
#define DESKTOP_SOCKET_SUFFIX "/org.chromium.Chromium.XXXXXX/SingletonSocket"

static Chat_File cache[CHAT_FILE_CACHE_LIMIT];
static uint64_t clock_used;
static struct {
    Chat_File file;
    unsigned char *pixels;
    pthread_t thread;
    bool active, webp, unchanged, had_identity;
    struct stat identity;
    atomic_bool done;
} load;

static size_t read_file_bytes(int fd, unsigned char *bytes, size_t limit, bool *ok) {
    size_t read_count = 0;
    while (read_count < limit) {
        ssize_t got = read(fd, bytes + read_count, limit - read_count);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) *ok = false;
        if (got <= 0) break;
        read_count += (size_t)got;
    }
    return read_count;
}

static const char *extension(const char *path) {
    const char *ext = strrchr(chat_file_name(path), '.');
    return ext ? ext : "";
}

const char *chat_file_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

Chat_File_Type chat_file_type(const char *path) {
    static const struct { Chat_File_Type type; const char *ext[35]; } formats[] = {
        {FILE_IMAGE, {".png", ".jpg", ".jpeg", ".webp", ".gif", ".bmp", ".tga", ".psd", ".pnm", ".ppm", ".pgm"}},
        {FILE_SOURCE, {".c", ".h", ".cc", ".cpp", ".hpp", ".rs", ".go", ".py", ".js", ".jsx", ".ts", ".tsx", ".sh", ".fish", ".java", ".cs", ".rb", ".lua", ".zig", ".nix", ".json", ".toml", ".yaml", ".yml", ".xml", ".css", ".sql", ".diff", ".patch", ".ini"}},
        {FILE_TEXT, {".txt", ".log", ".csv", ".tsv", ".out", ".rst"}},
        {FILE_MARKDOWN, {".md", ".mdown", ".markdown"}},
    };
    const char *name = chat_file_name(path), *ext = extension(path);
    static const char *const text_names[] = {"README", "LICENSE", "COPYING", "CHANGELOG", "AUTHORS"};
    static const char *const source_names[] = {"Makefile", "Dockerfile", "Containerfile", ".gitignore", ".editorconfig"};
    for (size_t i = 0; i < sizeof text_names / sizeof *text_names; ++i)
        if (!strcasecmp(name, text_names[i])) return FILE_TEXT;
    for (size_t i = 0; i < sizeof source_names / sizeof *source_names; ++i)
        if (!strcasecmp(name, source_names[i])) return FILE_SOURCE;
    for (size_t i = 0; i < sizeof formats / sizeof *formats; ++i)
        for (size_t j = 0; formats[i].ext[j]; ++j)
            if (!strcasecmp(ext, formats[i].ext[j])) return formats[i].type;
    return FILE_OTHER;
}

static void decode_image(Chat_File *file, unsigned char *bytes, size_t n) {
    int w = 0, h = 0;
    load.webp = n >= 12 && !memcmp(bytes, "RIFF", 4) && !memcmp(bytes + 8, "WEBP", 4);
    bool info = load.webp ? WebPGetInfo(bytes, n, &w, &h) : stbi_info_from_memory(bytes, (int)n, &w, &h, NULL);
    if (!info || w <= 0 || h <= 0) { file->status = "Could not decode image."; return; }
    file->width = w;
    file->height = h;
    if (w > STBI_MAX_DIMENSIONS || h > STBI_MAX_DIMENSIONS || (uint64_t)w * h > CHAT_FILE_PIXEL_LIMIT) {
        file->status = "Image exceeds preview dimensions.";
        return;
    }
    load.pixels = load.webp ? WebPDecodeRGBA(bytes, n, &w, &h) : stbi_load_from_memory(bytes, (int)n, &w, &h, NULL, 4);
    if (!load.pixels) file->status = "Could not decode image.";
}

static void load_file(Chat_File *file) {
    struct stat info;
    int fd = agent_open_regular_file(file->path, &info);
    if (fd < 0) {
        file->status = "File missing or inaccessible.";
        return;
    }
    struct stat *old = &load.identity;
    if (load.had_identity && old->st_dev == info.st_dev && old->st_ino == info.st_ino && old->st_size == info.st_size &&
        old->st_mtim.tv_sec == info.st_mtim.tv_sec && old->st_mtim.tv_nsec == info.st_mtim.tv_nsec &&
        old->st_ctim.tv_sec == info.st_ctim.tv_sec && old->st_ctim.tv_nsec == info.st_ctim.tv_nsec) {
        load.unchanged = true;
        close(fd);
        return;
    }
    file->available = true;
    file->identity = info;
    file->size = info.st_size;
    file->type = chat_file_type(file->path);
    if (file->type == FILE_OTHER) {
        close(fd);
        file->status = "No preview available for this file type.";
        return;
    }
    bool image = file->type == FILE_IMAGE;
    size_t limit = image ? CHAT_FILE_IMAGE_LIMIT : CHAT_FILE_TEXT_LIMIT;
    if (image && (uint64_t)info.st_size > limit) {
        close(fd);
        file->status = "Image exceeds the preview size limit.";
        return;
    }
    unsigned char *bytes = malloc(limit + 1);
    bool ok = bytes != NULL;
    size_t n = ok ? read_file_bytes(fd, bytes, limit + 1, &ok) : 0;
    close(fd);
    if (!ok) file->status = "Could not read file.";
    else if (image) {
        if (n > limit) file->status = "Image exceeds the preview size limit.";
        else decode_image(file, bytes, n);
    } else {
        file->truncated = n > limit;
        if (n > limit) n = limit;
        const char *valid_end = NULL;
        bool utf8 = g_utf8_validate((const char *)bytes, (gssize)n, &valid_end);
        if (!utf8 && file->truncated && (const char *)bytes + n - valid_end < 4 &&
            g_utf8_get_char_validated(valid_end, (const char *)bytes + n - valid_end) == (gunichar)-2) {
            n = (size_t)(valid_end - (const char *)bytes);
            utf8 = true;
        }
        for (size_t i = 0; utf8 && i < n; ++i)
            if (bytes[i] < ' ' && bytes[i] != '\n' && bytes[i] != '\r' && bytes[i] != '\t' && bytes[i] != '\f') utf8 = false;
        if (utf8) { bytes[n] = 0; file->text = (char *)bytes; return; }
        file->status = "No preview available for binary or non-UTF-8 data.";
    }
    free(bytes);
}

static void *load_worker(void *unused) {
    (void)unused;
    load_file(&load.file);
    atomic_store_explicit(&load.done, true, memory_order_release);
    return NULL;
}

static void discard(Chat_File *file) {
    if (file->texture.id) UnloadTexture(file->texture);
    free(file->text);
    aids_array_free(&file->glyphs);
    *file = (Chat_File){0};
}

Chat_File *chat_file_find(const char *path) {
    for (size_t i = 0; i < CHAT_FILE_CACHE_LIMIT; ++i)
        if (cache[i].path[0] && !strcmp(cache[i].path, path)) return &cache[i];
    return NULL;
}

static Chat_File *cache_slot(void) {
    Chat_File *slot = &cache[0];
    for (size_t i = 0; i < CHAT_FILE_CACHE_LIMIT; ++i)
        if (cache[i].used < slot->used) slot = &cache[i];
    discard(slot);
    return slot;
}

void chat_file_request(const char *path) {
    Chat_File *file = chat_file_find(path);
    double now = GetTime();
    if (file) {
        file->used = ++clock_used;
        if (now - file->checked < FILE_RECHECK_SECONDS) return;
    }
    if (load.active || !path[0] || strlen(path) >= sizeof load.file.path) return;
    load.had_identity = file && file->available && file->size > 0;
    if (load.had_identity) load.identity = file->identity;
    load.unchanged = false;
    strcpy(load.file.path, path);
    atomic_store_explicit(&load.done, false, memory_order_relaxed);
    load.active = pthread_create(&load.thread, NULL, load_worker, NULL) == 0;
    if (!load.active) {
        Chat_File *slot = file ? file : cache_slot();
        if (!file) *slot = load.file;
        slot->status = "Could not start file preview.";
        slot->checked = now;
        slot->used = ++clock_used;
        load.file = (Chat_File){0};
    }
}

static void free_pixels(void) {
    if (load.webp) WebPFree(load.pixels);
    else stbi_image_free(load.pixels);
    load.pixels = NULL;
}

static size_t texture_bytes(const Chat_File *file) {
    return file->texture.id ? (size_t)file->width * file->height * 4 : 0;
}

static void reserve_texture_budget(size_t bytes) {
    for (;;) {
        size_t used = bytes;
        Chat_File *oldest = NULL;
        for (size_t i = 0; i < CHAT_FILE_CACHE_LIMIT; ++i) {
            size_t n = texture_bytes(&cache[i]);
            used += n;
            if (n && (!oldest || cache[i].used < oldest->used)) oldest = &cache[i];
        }
        if (used <= FILE_TEXTURE_BUDGET || !oldest) return;
        discard(oldest);
    }
}

bool chat_file_poll(void) {
    if (!load.active || !atomic_load_explicit(&load.done, memory_order_acquire)) return false;
    pthread_join(load.thread, NULL);
    Chat_File *slot = chat_file_find(load.file.path);
    if (load.unchanged) {
        if (slot) slot->checked = GetTime();
        load.file = (Chat_File){0};
        load.active = false;
        return false;
    }
    if (slot) discard(slot);
    if (load.pixels) {
        reserve_texture_budget((size_t)load.file.width * load.file.height * 4);
        Image image = {load.pixels, load.file.width, load.file.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        load.file.texture = LoadTextureFromImage(image);
        if (load.file.texture.id) SetTextureFilter(load.file.texture, TEXTURE_FILTER_BILINEAR);
        else load.file.status = "Could not display image.";
    }
    free_pixels();
    if (!slot) slot = cache_slot();
    *slot = load.file;
    slot->checked = GetTime();
    slot->used = ++clock_used;
    load.file = (Chat_File){0};
    load.active = false;
    return true;
}

void chat_file_invalidate(void) {
    for (size_t i = 0; i < CHAT_FILE_CACHE_LIMIT; ++i) discard(&cache[i]);
}

void chat_file_clear(void) {
    if (load.active) pthread_join(load.thread, NULL);
    load.active = false;
    discard(&load.file);
    free_pixels();
    chat_file_invalidate();
}

static bool open_external_path(const char *path) {
    GFile *file = g_file_new_for_path(path);
    char *uri = g_file_get_uri(file);
    GAppLaunchContext *launch = g_app_launch_context_new();
    const char *tmp = g_getenv(DESKTOP_TMPDIR_ENV);
    // Leave room for the default app's Unix socket without changing Clanker's environment.
    if (tmp && strlen(tmp) > sizeof(((struct sockaddr_un *)0)->sun_path) - sizeof DESKTOP_SOCKET_SUFFIX)
        g_app_launch_context_setenv(launch, DESKTOP_TMPDIR_ENV, DESKTOP_SHORT_TMPDIR);
    bool ok = g_app_info_launch_default_for_uri(uri, launch, NULL);
    g_object_unref(launch);
    g_free(uri);
    g_object_unref(file);
    return ok;
}

bool chat_file_open_external(const char *path) {
    if (path[0] != '/') return false;
    struct stat info;
    int fd = agent_open_regular_file(path, &info);
    if (fd < 0) return false;
    close(fd);
    return open_external_path(path);
}

bool chat_folder_open_external(const char *path) {
    struct stat info;
    return path[0] == '/' && stat(path, &info) == 0 && S_ISDIR(info.st_mode) && open_external_path(path);
}
