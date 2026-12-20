#include "chat_video.h"
#include "platform.h"

#include <math.h>
#include <mpv/client.h>
#include <mpv/render.h>
#include <stdint.h>
#include <stdlib.h>

#define VIDEO_WIDTH 960
#define VIDEO_HEIGHT 540
#define VIDEO_BYTES_PER_PIXEL 4u
#define VIDEO_PIXELS ((size_t)VIDEO_WIDTH * VIDEO_HEIGHT)
#define VIDEO_LOAD "loadfile"
#define VIDEO_PAUSE "pause"
#define VIDEO_MUTE "mute"
#define VIDEO_EOF "eof-reached"
#define VIDEO_DURATION "duration"
#define VIDEO_POSITION "time-pos"
#define VIDEO_RGB_FORMAT "rgb0"

enum { PROP_PAUSED = 1, PROP_MUTED, PROP_ENDED, PROP_DURATION, PROP_POSITION };

static mpv_handle *player;
static mpv_render_context *render;
static unsigned char *pixels;
static Chat_Video video;

void chat_video_close(void) {
    if (render) mpv_render_context_free(render);
    if (player) mpv_terminate_destroy(player);
    if (video.texture.id) UnloadTexture(video.texture);
    free(pixels);
    player = NULL;
    render = NULL;
    pixels = NULL;
    video = (Chat_Video){0};
}

static void video_error(const char *message) {
    chat_video_close();
    video.error = message;
}

static bool start_player(void) {
    static const char *const options[][2] = {
        {"vo", "libmpv"},
        {"config", "no"},
        {"load-scripts", "no"},
        {"load-stats-overlay", "no"},
        {"osc", "no"},
        {"ytdl", "no"},
        {"autoload-files", "no"},
        {"access-references", "no"},
        {"keep-open", "yes"},
    };
    player = mpv_create();
    if (!player) return false;
    for (size_t i = 0; i < sizeof options / sizeof *options; ++i)
        if (mpv_set_option_string(player, options[i][0], options[i][1]) < 0) return false;
    if (mpv_initialize(player) < 0) return false;
    mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE, MPV_RENDER_API_TYPE_SW}, {0}};
    if (mpv_render_context_create(&render, player, params) < 0) return false;
    mpv_observe_property(player, PROP_PAUSED, VIDEO_PAUSE, MPV_FORMAT_FLAG);
    mpv_observe_property(player, PROP_MUTED, VIDEO_MUTE, MPV_FORMAT_FLAG);
    mpv_observe_property(player, PROP_ENDED, VIDEO_EOF, MPV_FORMAT_FLAG);
    mpv_observe_property(player, PROP_DURATION, VIDEO_DURATION, MPV_FORMAT_DOUBLE);
    mpv_observe_property(player, PROP_POSITION, VIDEO_POSITION, MPV_FORMAT_DOUBLE);
    return true;
}

void chat_video_open(const char *path) {
    chat_video_close();
    Platform_File *file = platform_path_is_absolute(path) ? platform_file_open(path, NULL) : NULL;
    if (!file) { video.error = "Video missing or inaccessible."; return; }
    platform_file_close(file);
    if (!start_player()) { video_error("Could not start video playback."); return; }
    const char *command[] = {VIDEO_LOAD, path, NULL};
    if (mpv_command_async(player, 0, command) < 0) video_error("Could not open video.");
}

static void update_property(const mpv_event *event) {
    const mpv_event_property *property = event->data;
    if (property->format == MPV_FORMAT_FLAG) {
        bool value = *(const int *)property->data != 0;
        if (event->reply_userdata == PROP_PAUSED) video.paused = value;
        if (event->reply_userdata == PROP_MUTED) video.muted = value;
        if (event->reply_userdata == PROP_ENDED) video.ended = value;
    } else if (property->format == MPV_FORMAT_DOUBLE) {
        double value = *(const double *)property->data;
        if (!isfinite(value) || value < 0) return;
        if (event->reply_userdata == PROP_DURATION) video.duration = value;
        if (event->reply_userdata == PROP_POSITION) video.position = value;
    }
}

static bool render_frame(void) {
    if (!pixels) pixels = malloc(VIDEO_PIXELS * VIDEO_BYTES_PER_PIXEL);
    if (!pixels) return false;
    int size[] = {VIDEO_WIDTH, VIDEO_HEIGHT};
    size_t stride = VIDEO_WIDTH * VIDEO_BYTES_PER_PIXEL;
    int block = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SW_SIZE, size},
        {MPV_RENDER_PARAM_SW_FORMAT, VIDEO_RGB_FORMAT},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride},
        {MPV_RENDER_PARAM_SW_POINTER, pixels},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
        {0},
    };
    if (mpv_render_context_render(render, params) < 0) return false;
    // mpv leaves the fourth byte undefined. Raylib needs opaque RGBA.
    for (size_t i = 3; i < VIDEO_PIXELS * VIDEO_BYTES_PER_PIXEL; i += VIDEO_BYTES_PER_PIXEL) pixels[i] = 255;
    if (video.texture.id) UpdateTexture(video.texture, pixels);
    else {
        Image frame = {pixels, VIDEO_WIDTH, VIDEO_HEIGHT, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        video.texture = LoadTextureFromImage(frame);
        if (video.texture.id) SetTextureFilter(video.texture, TEXTURE_FILTER_BILINEAR);
    }
    return video.texture.id != 0;
}

const Chat_Video *chat_video_update(void) {
    while (player) {
        mpv_event *event = mpv_wait_event(player, 0);
        if (event->event_id == MPV_EVENT_NONE) break;
        if (event->event_id == MPV_EVENT_PROPERTY_CHANGE) update_property(event);
        else if (event->event_id == MPV_EVENT_FILE_LOADED) video.ready = true;
        else if (event->event_id == MPV_EVENT_END_FILE) {
            const mpv_event_end_file *end = event->data;
            if (end->reason == MPV_END_FILE_REASON_ERROR) video_error("Could not play this video.");
        } else if (event->event_id == MPV_EVENT_SHUTDOWN ||
                   (event->event_id == MPV_EVENT_COMMAND_REPLY && event->error < 0)) {
            video_error("Could not open video.");
        }
    }
    if (render && (mpv_render_context_update(render) & MPV_RENDER_UPDATE_FRAME) && !render_frame())
        video_error("Could not display video.");
    return &video;
}

void chat_video_seek(double fraction) {
    if (!player || video.duration <= 0 || !isfinite(fraction)) return;
    double seconds = fmin(1.0, fmax(0.0, fraction)) * video.duration;
    mpv_set_property_async(player, 0, VIDEO_POSITION, MPV_FORMAT_DOUBLE, &seconds);
}

void chat_video_toggle_play(void) {
    if (!player || !video.ready) return;
    if (video.ended) chat_video_seek(0);
    int paused = !video.paused && !video.ended;
    mpv_set_property_async(player, 0, VIDEO_PAUSE, MPV_FORMAT_FLAG, &paused);
}

void chat_video_toggle_mute(void) {
    if (!player || !video.ready) return;
    int muted = !video.muted;
    mpv_set_property_async(player, 0, VIDEO_MUTE, MPV_FORMAT_FLAG, &muted);
}
