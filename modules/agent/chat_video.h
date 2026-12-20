#ifndef CLANKER_CHAT_VIDEO_H
#define CLANKER_CHAT_VIDEO_H

#include <raylib.h>

typedef struct {
    Texture2D texture;
    const char *error;
    double position, duration;
    bool ready, paused, muted, ended;
} Chat_Video;

// One player for the enlarged file preview. Call from the window thread.
void chat_video_open(const char *path);
void chat_video_close(void);
const Chat_Video *chat_video_update(void);
void chat_video_toggle_play(void);
void chat_video_toggle_mute(void);
void chat_video_seek(double fraction);

#endif
