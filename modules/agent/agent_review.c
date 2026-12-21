#define _POSIX_C_SOURCE 200809L
#include "agent_review.h"
#include "agent_mcp_http.h"
#include "agent_review_page.h"
#include "platform.h"
#include "../../vendor/aids.h"

#include <errno.h>
#include <gio/gio.h>
#include <json-c/json.h>
#include <limits.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REVIEW_ROUTE "/review/"
#define REVIEW_STATE_ROUTE "state"
#define REVIEW_EVENTS_ROUTE "events?"
#define REVIEW_COMMENT_ROUTE "comment"
#define REVIEW_SCRIPT_ROUTE "review.js"
#define REVIEW_CONTENT_ROUTE "/content/"
#define REVIEW_BRIDGE_ROUTE "bridge.js"
#define REVIEW_JSON "application/json; charset=utf-8"
#define REVIEW_HTML "text/html; charset=utf-8"
#define REVIEW_JAVASCRIPT "text/javascript; charset=utf-8"
#define REVIEW_SHELL_POLICY "default-src 'none'; script-src 'self'; style-src 'unsafe-inline'; frame-src %s; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'"
// Page scripts get no network access beyond the workspace files served to this origin.
#define REVIEW_CONTENT_POLICY "default-src 'none'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; " \
    "img-src 'self' data: blob:; font-src 'self' data:; media-src 'self' data: blob:; frame-ancestors %s; " \
    "base-uri 'none'; form-action 'none'; sandbox " REVIEW_SANDBOX

#define KEY_PATH "path"
#define KEY_WORKER "worker"
#define KEY_REVISION "revision"
#define KEY_ID "id"
#define KEY_ENTRY "entry"
#define KEY_NONCE "nonce"
#define KEY_TARGET "target"
#define KEY_TEXT "text"
#define KEY_STATUS "status"
#define KEY_ERROR "error"
#define KEY_WARNING "warning"

enum {
    REVIEW_LIMIT = 32, RESOURCE_LIMIT = 256, COMMENT_LIMIT = 256,
    TOKEN_BYTES = 24, TOKEN_LENGTH = 2 * TOKEN_BYTES, NONCE_LENGTH = 36,
    TARGET_LIMIT = 1024, COMMENT_TEXT_LIMIT = 4096, FILE_LIMIT = 8 * 1024 * 1024,
    SCAN_INTERVAL_MS = 200, SAVE_SETTLE_MS = 300, POLICY_LIMIT = 512,
};

typedef struct {
    char *path;
    Platform_File_Info info;
    uint32_t since; /* First revision that can show the current bytes. */
    bool exists;
} Resource;

typedef struct {
    char nonce[NONCE_LENGTH + 1];
    char *prompt;
    Review_Delivery state;
} Comment;

typedef struct {
    uint32_t id, worker, revision, loaded_revision;
    int64_t changed_at;
    /* The reviewed page can read its own URL, so content must not reveal the shell token. */
    char token[TOKEN_LENGTH + 1], content[TOKEN_LENGTH + 1];
    char *path, *name;
    Aids_Array assets, comments;
} Review;

typedef struct {
    uint32_t review, revision;
    Resource asset;
} Review_Scan;

struct Agent_Reviews {
    Agent_Mcp_Http *shell, *content;
    char shell_policy[POLICY_LIMIT], content_policy[POLICY_LIMIT];
    Aids_Array entries;
    char root[PATH_MAX];
    GThread *scanner;
    atomic_bool scan_done;
    Aids_Array scan;
    int64_t next_scan;
    bool scan_failed;
};

static bool valid_path(const char *path)
{
    if (!*path || *path == '/' || strlen(path) >= PATH_MAX) return false;
    for (const char *p = path; *p;) {
        const char *start = p;
        while (*p && *p != '/') {
            if ((unsigned char)*p < 32 || *p == '\\' || *p == ':') return false;
            ++p;
        }
        size_t length = (size_t)(p - start);
        if (!length || (length == 1 && start[0] == '.') ||
            (length == 2 && start[0] == '.' && start[1] == '.')) return false;
        if (*p && !*++p) return false;
    }
    return true;
}

static Platform_File *open_asset(const Agent_Reviews *reviews, const char *path, Platform_File_Info *info)
{
    char full[PATH_MAX];
    if (!valid_path(path)) return NULL;
    int len = snprintf(full, sizeof full, "%s/%s", reviews->root, path);
    if (len <= 0 || (size_t)len >= sizeof full) return NULL;
    Platform_File *file = platform_file_open(full, info);
    if (file && !platform_file_inside(file, reviews->root)) {
        platform_file_close(file);
        return NULL;
    }
    return file;
}

static bool new_token(char token[TOKEN_LENGTH + 1])
{
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[TOKEN_BYTES];
    if (RAND_bytes(bytes, sizeof bytes) != 1) return false;
    for (size_t i = 0; i < sizeof bytes; ++i) {
        token[i * 2] = hex[bytes[i] >> 4];
        token[i * 2 + 1] = hex[bytes[i] & 15];
    }
    token[TOKEN_LENGTH] = '\0';
    OPENSSL_cleanse(bytes, sizeof bytes);
    return true;
}

static void clear_assets(Review *review)
{
    Resource *items = (Resource *)review->assets.items;
    for (size_t i = 0; i < review->assets.count; ++i) free(items[i].path);
    review->assets.count = 0;
}

static void clear_review(Review *review)
{
    clear_assets(review);
    aids_array_free(&review->assets);
    Comment *items = (Comment *)review->comments.items;
    for (size_t i = 0; i < review->comments.count; ++i) free(items[i].prompt);
    aids_array_free(&review->comments);
    free(review->name);
    free(review->path);
    OPENSSL_cleanse(review->token, sizeof review->token);
    OPENSSL_cleanse(review->content, sizeof review->content);
}

static void clear_scan(Agent_Reviews *reviews)
{
    Review_Scan *items = (Review_Scan *)reviews->scan.items;
    for (size_t i = 0; i < reviews->scan.count; ++i) free(items[i].asset.path);
    reviews->scan.count = 0;
}

void agent_reviews_suspend(Agent_Reviews *reviews)
{
    if (!reviews || !reviews->scanner) return;
    g_thread_join(reviews->scanner);
    reviews->scanner = NULL;
    clear_scan(reviews);
}

void agent_reviews_close(Agent_Reviews *reviews)
{
    if (!reviews) return;
    agent_reviews_suspend(reviews);
    aids_array_free(&reviews->scan);
    agent_mcp_http_close(reviews->shell);
    agent_mcp_http_close(reviews->content);
    Review *items = (Review *)reviews->entries.items;
    for (size_t i = 0; i < reviews->entries.count; ++i) clear_review(items + i);
    aids_array_free(&reviews->entries);
    free(reviews);
}

static Agent_Reviews *new_service(const char *workspace)
{
    Agent_Reviews *reviews = calloc(1, sizeof *reviews);
    if (!reviews) return NULL;
    if (strlen(workspace) >= sizeof reviews->root || !(reviews->shell = review_http_open()) ||
        !(reviews->content = review_http_open())) {
        agent_mcp_http_close(reviews->shell);
        free(reviews);
        return NULL;
    }
    strcpy(reviews->root, workspace);
    snprintf(reviews->shell_policy, sizeof reviews->shell_policy, REVIEW_SHELL_POLICY, agent_mcp_http_url(reviews->content));
    snprintf(reviews->content_policy, sizeof reviews->content_policy, REVIEW_CONTENT_POLICY, agent_mcp_http_url(reviews->shell));
    aids_array_init(&reviews->entries, sizeof(Review));
    aids_array_init(&reviews->scan, sizeof(Review_Scan));
    atomic_init(&reviews->scan_done, false);
    return reviews;
}

static char *review_url(const Agent_Reviews *reviews, const Review *review)
{
    return g_strdup_printf("%s" REVIEW_ROUTE "%s/", agent_mcp_http_url(reviews->shell), review->token);
}

static const char *asset_type(const char *path)
{
    static const struct { const char *ext, *type; } types[] = {
        {".html", REVIEW_HTML}, {".htm", REVIEW_HTML}, {".css", "text/css; charset=utf-8"},
        {".png", "image/png"}, {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"},
        {".gif", "image/gif"}, {".webp", "image/webp"}, {".avif", "image/avif"},
        {".svg", "image/svg+xml"}, {".ico", "image/x-icon"},
        {".js", REVIEW_JAVASCRIPT}, {".mjs", REVIEW_JAVASCRIPT}, {".mp4", "video/mp4"}, {".webm", "video/webm"},
        {".woff", "font/woff"}, {".woff2", "font/woff2"}, {".ttf", "font/ttf"}, {".otf", "font/otf"},
    };
    const char *ext = strrchr(path, '.');
    for (size_t i = 0; ext && i < sizeof types / sizeof *types; ++i)
        if (!g_ascii_strcasecmp(ext, types[i].ext)) return types[i].type;
    return NULL;
}

const char *agent_review_open(Agent_Reviews **slot, const char *workspace, uint32_t worker,
                              const char *name, const char *path, uint32_t *id, bool *opened)
{
    const char *type = asset_type(path);
    if (!type || strcmp(type, REVIEW_HTML) || !valid_path(path)) return "Use a workspace-relative HTML file.";
    Agent_Reviews *reviews = *slot;
    if (!reviews && !(reviews = *slot = new_service(workspace))) return "Could not start the browser review listener.";
    Platform_File_Info info;
    Platform_File *file = open_asset(reviews, path, &info);
    if (!file) return "The HTML file is not readable inside this workspace.";
    platform_file_close(file);
    if (info.size > FILE_LIMIT) return "The HTML file exceeds the review size limit.";
    Review *items = (Review *)reviews->entries.items;
    for (size_t i = 0; i < reviews->entries.count; ++i) {
        Review *entry = items + i;
        if (entry->worker != worker || strcmp(entry->path, path)) continue;
        char *url = review_url(reviews, entry);
        *opened = platform_desktop_open_uri(url);
        g_free(url);
        *id = entry->id;
        return NULL;
    }
    if (reviews->entries.count >= REVIEW_LIMIT) return "This workspace has reached the open review limit.";
    Review review = {.id = (uint32_t)reviews->entries.count + 1, .worker = worker, .revision = 1,
                     .path = strdup(path), .name = strdup(name)};
    aids_array_init(&review.assets, sizeof(Resource));
    aids_array_init(&review.comments, sizeof(Comment));
    Resource source = {.path = strdup(path), .info = info, .exists = true};
    if (!review.path || !review.name || !source.path || !new_token(review.token) || !new_token(review.content) ||
        aids_array_append(&review.assets, &source) != AIDS_OK) {
        free(source.path);
        clear_review(&review);
        return "Could not allocate the review.";
    }
    if (aids_array_append(&reviews->entries, &review) != AIDS_OK) {
        clear_review(&review);
        return "Could not register the review.";
    }
    char *url = review_url(reviews, &review);
    *opened = platform_desktop_open_uri(url);
    g_free(url);
    *id = review.id;
    return NULL;
}

static const Resource *track_asset(Review *review, const char *path, bool exists, Platform_File_Info info)
{
    Resource *items = (Resource *)review->assets.items;
    for (size_t i = 0; i < review->assets.count; ++i)
        if (!strcmp(items[i].path, path)) return items + i;
    if (review->assets.count >= RESOURCE_LIMIT) return NULL;
    Resource asset = {.path = strdup(path), .exists = exists, .info = info};
    if (asset.path && aids_array_append(&review->assets, &asset) == AIDS_OK)
        return (const Resource *)review->assets.items + review->assets.count - 1;
    free(asset.path);
    return NULL;
}

static gpointer scan_files(gpointer data)
{
    Agent_Reviews *reviews = data;
    Review_Scan *items = (Review_Scan *)reviews->scan.items;
    for (size_t i = 0; i < reviews->scan.count; ++i) {
        Resource *asset = &items[i].asset;
        Platform_File *file = open_asset(reviews, asset->path, &asset->info);
        asset->exists = file != NULL;
        platform_file_close(file);
    }
    atomic_store_explicit(&reviews->scan_done, true, memory_order_release);
    return NULL;
}

static void apply_scan(Agent_Reviews *reviews, int64_t now)
{
    g_thread_join(reviews->scanner);
    reviews->scanner = NULL;
    Review_Scan *items = (Review_Scan *)reviews->scan.items;
    Review *entries = (Review *)reviews->entries.items;
    for (size_t i = 0; i < reviews->scan.count; ++i) {
        Review *review = &entries[items[i].review - 1];
        if (review->revision != items[i].revision) continue;
        Resource *assets = (Resource *)review->assets.items;
        Resource *fresh = &items[i].asset;
        for (size_t j = 0; j < review->assets.count; ++j) {
            Resource *old = assets + j;
            if (strcmp(old->path, fresh->path)) continue;
            if (old->exists != fresh->exists || (fresh->exists && !platform_file_same(old->info, fresh->info))) {
                review->changed_at = now;
                old->since = review->revision + 1;
            }
            old->info = fresh->info;
            old->exists = fresh->exists;
            break;
        }
    }
    clear_scan(reviews);
}

static void poll_files(Agent_Reviews *reviews, int64_t now)
{
    if (reviews->scanner && atomic_load_explicit(&reviews->scan_done, memory_order_acquire)) apply_scan(reviews, now);
    if (reviews->scanner) return;
    Review *entries = (Review *)reviews->entries.items;
    for (size_t i = 0; i < reviews->entries.count; ++i) {
        if (!entries[i].changed_at || now - entries[i].changed_at < SAVE_SETTLE_MS) continue;
        entries[i].changed_at = 0;
        if (entries[i].revision != UINT32_MAX) ++entries[i].revision;
    }
    if (now < reviews->next_scan) return;
    reviews->next_scan = now + SCAN_INTERVAL_MS;
    for (size_t i = 0; i < reviews->entries.count; ++i) {
        const Resource *assets = (const Resource *)entries[i].assets.items;
        for (size_t j = 0; j < entries[i].assets.count; ++j) {
            Review_Scan scan = {.review = entries[i].id, .revision = entries[i].revision,
                                .asset.path = strdup(assets[j].path)};
            if (!scan.asset.path || aids_array_append(&reviews->scan, &scan) != AIDS_OK) {
                free(scan.asset.path);
                clear_scan(reviews);
                reviews->scan_failed = true;
                return;
            }
        }
    }
    if (!reviews->scan.count) return;
    atomic_store_explicit(&reviews->scan_done, false, memory_order_relaxed);
    reviews->scanner = g_thread_try_new("review files", scan_files, reviews, NULL);
    reviews->scan_failed = !reviews->scanner;
    if (reviews->scan_failed) clear_scan(reviews);
}

// Offset of the first byte after the doctype, or after a byte order mark without one.
static size_t bridge_offset(const char *html, size_t size)
{
    static const char bom[] = "\xef\xbb\xbf", doctype[] = "<!doctype", open[] = "<!--", close[] = "-->";
    size_t start = size >= sizeof bom - 1 && !memcmp(html, bom, sizeof bom - 1) ? sizeof bom - 1 : 0;
    for (const char *at = html + start;;) {
        while (g_ascii_isspace(*at)) ++at;
        const char *end;
        if (!strncmp(at, open, sizeof open - 1) && (end = strstr(at + sizeof open - 1, close))) {
            at = end + sizeof close - 1;
            continue;
        }
        if (g_ascii_strncasecmp(at, doctype, sizeof doctype - 1) || !(end = strchr(at, '>'))) return start;
        return (size_t)(end + 1 - html);
    }
}

// Keep the author's bytes. Only add the bridge, ahead of every page script.
static bool serve_html(const Review *review, const char *raw, size_t size, Review_Http_Response *response)
{
    char *tag = g_strdup_printf("<script src=\"" REVIEW_CONTENT_ROUTE "%s/" REVIEW_BRIDGE_ROUTE "\"></script>", review->content);
    size_t length = strlen(tag), at = bridge_offset(raw, size);
    char *data = malloc(size + length);
    if (data) {
        memcpy(data, raw, at);
        memcpy(data + at, tag, length);
        memcpy(data + at + length, raw + at, size - at);
        response->data = data;
        response->size = size + length;
    }
    g_free(tag);
    return data != NULL;
}

static int serve_entry(const Agent_Reviews *reviews, const Review *review, Platform_File *file, size_t size,
                       Review_Http_Response *response)
{
    size_t at = 0;
    char *data = malloc(size + 1);
    while (data && at < size) {
        ptrdiff_t got = platform_file_read(file, data + at, size - at);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        at += (size_t)got;
    }
    platform_file_close(file);
    if (!data || at != size) { free(data); return 409; }
    data[size] = '\0';
    bool ok = serve_html(review, data, size, response);
    free(data);
    response->type = REVIEW_HTML;
    response->policy = reviews->content_policy;
    return ok ? 200 : 500;
}

static int serve_asset(Agent_Reviews *reviews, Review *review, const char *route, Review_Http_Response *response)
{
    char *end;
    unsigned long rev = strtoul(route, &end, 10);
    if (*end != '/' || end == route || !rev || rev > review->revision) return 409;
    const char *start = end + 1;
    const char *query = strchr(start, '?');
    char *path = g_uri_unescape_segment(start, query, NULL);
    if (!path || !valid_path(path)) { g_free(path); return 404; }
    const char *type = asset_type(path);
    bool entry = !strcmp(path, review->path);
    if (!type || (!entry && !strcmp(type, REVIEW_HTML))) { g_free(path); return 404; }
    if (entry && rev != review->revision) { g_free(path); return 409; }
    Platform_File_Info info = {0};
    Platform_File *file = open_asset(reviews, path, &info);
    if (entry && file && review->loaded_revision != review->revision) {
        clear_assets(review);
        review->loaded_revision = review->revision;
    }
    const Resource *asset = track_asset(review, path, file != NULL, info);
    g_free(path);
    // An open draft keeps its revision on screen. That page can still load media the save did not touch.
    int status = !file ? 404 : !asset || (entry && info.size > FILE_LIMIT) ? 413 : rev < asset->since ? 409 : 200;
    if (status != 200) {
        platform_file_close(file);
        return status;
    }
    if (entry) return serve_entry(reviews, review, file, (size_t)info.size, response);
    response->file = file;
    response->size = info.size;
    response->type = type;
    response->policy = reviews->content_policy;
    return 200;
}

static int json_response(Review_Http_Response *response, struct json_object *value, int status)
{
    const char *text = value ? json_object_to_json_string_ext(value, JSON_C_TO_STRING_PLAIN) : NULL;
    response->data = text ? strdup(text) : NULL;
    json_object_put(value);
    if (!response->data) return 500;
    response->size = strlen(response->data);
    response->type = REVIEW_JSON;
    return status;
}

static const char *delivery_label(Review_Delivery delivery)
{
    switch (delivery) {
    case REVIEW_WAITING: return "Queued until the worker can accept feedback.";
    case REVIEW_QUESTION: return "Queued until the worker's question is answered.";
    case REVIEW_SENDING: return "Sending feedback to the worker.";
    case REVIEW_SENT: return "Feedback sent.";
    case REVIEW_FAILED: return "Feedback could not be delivered. Check the worker session in Clanker.";
    }
    return "Feedback status is unknown.";
}

static struct json_object *comment_json(const Comment *comment, size_t index)
{
    struct json_object *data = json_object_new_object();
    if (data) {
        json_object_object_add(data, KEY_ID, json_object_new_uint64(index + 1));
        json_object_object_add(data, KEY_STATUS, json_object_new_string(delivery_label(comment->state)));
    }
    return data;
}

static struct json_object *review_snapshot(const Agent_Reviews *reviews, Review *review)
{
    struct json_object *data = json_object_new_object();
    if (!data) return NULL;
    char *escaped = g_uri_escape_string(review->path, "/", false);
    char *entry = g_strdup_printf("%s" REVIEW_CONTENT_ROUTE "%s/%" G_GUINT32_FORMAT "/%s",
                                  agent_mcp_http_url(reviews->content), review->content, review->revision, escaped);
    json_object_object_add(data, KEY_ENTRY, json_object_new_string(entry));
    json_object_object_add(data, KEY_REVISION, json_object_new_uint64(review->revision));
    json_object_object_add(data, KEY_PATH, json_object_new_string(review->path));
    json_object_object_add(data, KEY_WORKER, json_object_new_string(review->name));
    const Resource *source = review->assets.count ? (const Resource *)review->assets.items : NULL;
    if (source && !source->exists)
        json_object_object_add(data, KEY_ERROR, json_object_new_string("The workspace HTML is missing or unreadable."));
    if (reviews->scan_failed) {
        json_object_object_add(data, KEY_WARNING, json_object_new_string("Could not check the preview for file changes."));
    } else for (size_t i = 1; i < review->assets.count; ++i) {
        if (source[i].exists) continue;
        char *warning = g_strdup_printf("Could not read review asset: %s", source[i].path);
        json_object_object_add(data, KEY_WARNING, json_object_new_string(warning));
        g_free(warning);
        break;
    }
    g_free(entry);
    g_free(escaped);
    return data;
}

static int review_state(const Agent_Reviews *reviews, Review *review, const char *route, Review_Http_Response *response)
{
    if (!*route) return json_response(response, review_snapshot(reviews, review), 200);
    if (*route != '?') return 404;
    char *end;
    unsigned long at = strtoul(route + 1, &end, 10);
    if (*end || !at || at > review->comments.count) return 404;
    return json_response(response, comment_json((Comment *)review->comments.items + at - 1, at - 1), 200);
}

static int review_events(const Agent_Reviews *reviews, Review *review, const char *route,
                         bool deadline, Review_Http_Response *response)
{
    char *end;
    unsigned long rev = strtoul(route, &end, 10);
    if (end == route || *end) return 400;
    if (rev == review->revision && !deadline) return 0;
    struct json_object *snapshot = review_snapshot(reviews, review);
    const char *json = snapshot ? json_object_to_json_string_ext(snapshot, JSON_C_TO_STRING_PLAIN) : NULL;
    Aids_String_Builder event = {.items.item_size = 1};
    bool ok = json && aids_string_builder_append(&event, "data: %s\n\n", json) == AIDS_OK;
    json_object_put(snapshot);
    if (!ok) { aids_string_builder_free(&event); return 500; }
    response->data = (char *)event.items.items;
    response->size = event.items.count;
    response->type = "text/event-stream; charset=utf-8";
    return 200;
}

static struct json_object *field(struct json_object *object, const char *key)
{
    struct json_object *value = NULL;
    return json_object_object_get_ex(object, key, &value) ? value : NULL;
}

static const char *comment_string(struct json_object *data, const char *key, size_t limit)
{
    struct json_object *value = field(data, key);
    if (!json_object_is_type(value, json_type_string)) return NULL;
    const char *text = json_object_get_string(value);
    size_t size = (size_t)json_object_get_string_len(value);
    return size && size <= limit && strlen(text) == size && !memchr(text, '\x1e', size) ? text : NULL;
}

static int register_comment(Review *review, const char *body, size_t len, Review_Http_Response *response)
{
    if (len > 6 * (COMMENT_TEXT_LIMIT + TARGET_LIMIT) + 256) return 413;
    struct json_tokener *parser = json_tokener_new();
    if (!parser) return 500;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    struct json_object *data = json_tokener_parse_ex(parser, body, (int)len);
    bool valid = json_tokener_get_error(parser) == json_tokener_success && json_tokener_get_parse_end(parser) == len &&
                 json_object_is_type(data, json_type_object);
    json_tokener_free(parser);
    int status = 400;
    if (!valid) goto done;
    const char *nonce = comment_string(data, KEY_NONCE, NONCE_LENGTH);
    const char *text = comment_string(data, KEY_TEXT, COMMENT_TEXT_LIMIT);
    const char *target = comment_string(data, KEY_TARGET, TARGET_LIMIT);
    struct json_object *version = field(data, KEY_REVISION);
    int64_t revision = json_object_get_int64(version);
    if (!text || !target || !nonce || strlen(nonce) != NONCE_LENGTH ||
        !json_object_is_type(version, json_type_int) || revision <= 0 || revision > review->revision) goto done;
    Comment *items = (Comment *)review->comments.items;
    for (size_t i = 0; i < review->comments.count; ++i) {
        if (!strcmp(items[i].nonce, nonce)) {
            status = json_response(response, comment_json(items + i, i), 200);
            goto done;
        }
    }
    if (review->comments.count >= COMMENT_LIMIT) { status = 429; goto done; }
    Aids_String_Builder prompt = {.items.item_size = 1};
    bool formatted = aids_string_builder_append(&prompt,
        "User feedback on review #%" G_GUINT32_FORMAT "\nPath: %s\nRevision: %" G_GINT64_FORMAT "\nTarget: %s\n\n%s",
        review->id, review->path, revision, target, text) == AIDS_OK &&
        aids_string_builder_appendc(&prompt, '\0') == AIDS_OK;
    Comment comment = {.prompt = (char *)prompt.items.items};
    memcpy(comment.nonce, nonce, sizeof comment.nonce);
    if (!formatted || aids_array_append(&review->comments, &comment) != AIDS_OK) {
        aids_string_builder_free(&prompt);
        status = 500;
        goto done;
    }
    status = json_response(response, comment_json(&comment, review->comments.count - 1), 200);
done:
    json_object_put(data);
    return status;
}

static int serve_text(const char *text, const char *type, const char *policy, Review_Http_Response *response)
{
    response->data = strdup(text);
    if (!response->data) return 500;
    response->size = strlen(text);
    response->type = type;
    response->policy = policy;
    return 200;
}

// Match a token below prefix and return the remaining route.
static Review *find_review(const Agent_Reviews *reviews, const char *path, const char *prefix, size_t token, const char **route)
{
    size_t length = strlen(prefix);
    if (strncmp(path, prefix, length) || strlen(path) <= length + TOKEN_LENGTH || path[length + TOKEN_LENGTH] != '/') return NULL;
    Review *items = (Review *)reviews->entries.items;
    for (size_t i = 0; i < reviews->entries.count; ++i) {
        if (CRYPTO_memcmp(path + length, (const char *)(items + i) + token, TOKEN_LENGTH)) continue;
        *route = path + length + TOKEN_LENGTH + 1;
        return items + i;
    }
    return NULL;
}

// The shell origin owns review state and comments. It never serves workspace content.
static int dispatch_shell(void *context, const char *path, const char *body, size_t len, bool deadline,
                          Review_Http_Response *response)
{
    Agent_Reviews *reviews = context;
    const char *route;
    Review *review = find_review(reviews, path, REVIEW_ROUTE, offsetof(Review, token), &route);
    if (!review) return 404;
    if (body) return !strcmp(route, REVIEW_COMMENT_ROUTE) ? register_comment(review, body, len, response) : 405;
    if (!*route) return serve_text(review_page, REVIEW_HTML, reviews->shell_policy, response);
    if (!strcmp(route, REVIEW_SCRIPT_ROUTE)) return serve_text(review_script, REVIEW_JAVASCRIPT, NULL, response);
    if (!strncmp(route, REVIEW_EVENTS_ROUTE, sizeof REVIEW_EVENTS_ROUTE - 1))
        return review_events(reviews, review, route + sizeof REVIEW_EVENTS_ROUTE - 1, deadline, response);
    if (!strncmp(route, REVIEW_STATE_ROUTE, sizeof REVIEW_STATE_ROUTE - 1))
        return review_state(reviews, review, route + sizeof REVIEW_STATE_ROUTE - 1, response);
    return 404;
}

// Page scripts run on this origin. It only reads workspace files and the bridge.
static int dispatch_content(void *context, const char *path, const char *body, size_t len, bool deadline,
                            Review_Http_Response *response)
{
    (void)len;
    (void)deadline;
    Agent_Reviews *reviews = context;
    const char *route;
    Review *review = find_review(reviews, path, REVIEW_CONTENT_ROUTE, offsetof(Review, content), &route);
    if (!review) return 404;
    if (body) return 405;
    if (!strcmp(route, REVIEW_BRIDGE_ROUTE))
        return serve_text(review_bridge, REVIEW_JAVASCRIPT, reviews->content_policy, response);
    return serve_asset(reviews, review, route, response);
}

void agent_reviews_tick(Agent_Reviews *reviews, int64_t now_ms, Review_Deliver deliver, void *context)
{
    if (!reviews) return;
    poll_files(reviews, now_ms);
    review_http_tick(reviews->shell, now_ms, dispatch_shell, reviews);
    review_http_tick(reviews->content, now_ms, dispatch_content, reviews);
    Review *items = (Review *)reviews->entries.items;
    for (size_t i = 0; i < reviews->entries.count; ++i) {
        Comment *comments = (Comment *)items[i].comments.items;
        for (size_t j = 0; j < items[i].comments.count; ++j) {
            if (comments[j].state == REVIEW_FAILED || comments[j].state == REVIEW_SENT) continue;
            comments[j].state = deliver(context, items[i].worker, comments[j].prompt, comments[j].state == REVIEW_SENDING);
            // Preserve send order within a review until the current delivery settles.
            if (comments[j].state != REVIEW_SENT && comments[j].state != REVIEW_FAILED) break;
        }
    }
}
