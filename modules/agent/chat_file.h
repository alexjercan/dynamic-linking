#ifndef CLANKER_CHAT_FILE_H
#define CLANKER_CHAT_FILE_H

#include "../../vendor/aids.h"
#include <limits.h>
#include <raylib.h>
#include <stdint.h>
#include "platform.h"

#define CHAT_FILE_CACHE_LIMIT 16
#define CHAT_FILE_TEXT_LIMIT (64u * 1024u)
#define CHAT_FILE_IMAGE_LIMIT (16u * 1024u * 1024u)
#define CHAT_FILE_PIXEL_LIMIT (12u * 1024u * 1024u)

typedef enum { FILE_OTHER, FILE_IMAGE, FILE_SOURCE, FILE_TEXT, FILE_MARKDOWN, FILE_VIDEO } Chat_File_Type;

typedef struct {
    char path[PATH_MAX];
    const char *status;
    uint64_t size;
    int width, height;
    bool truncated, available;
    Chat_File_Type type;
    char *text;
    Texture2D texture;
    uint64_t used;
    Platform_File_Info identity;
    double checked;
    Aids_Array glyphs;
    int columns, text_rows;
} Chat_File;

Chat_File_Type chat_file_type(const char *path);
const char *chat_file_name(const char *path);
Chat_File *chat_file_find(const char *path);
void chat_file_request(const char *path);
bool chat_file_poll(void);
void chat_file_invalidate(void);
void chat_file_clear(void);
bool chat_file_open_external(const char *path);
bool chat_folder_open_external(const char *path);

#endif
