#ifndef CLANKER_UI_H
#define CLANKER_UI_H

#include <raylib.h>
#include <stdbool.h>
#include <stddef.h>

#define CLANKER_STATUS_HEIGHT 28
#define CLANKER_FONT_PATH "assets/Iosevka-Term.ttf"
#define CLANKER_FONT_ATLAS_SIZE 36

static inline bool clanker_load_ui_font(Font *font) {
    // These are the Unicode ranges included in the vendored Iosevka Term face.
    static const int ranges[][2] = {{0x20, 0x24f}, {0x2000, 0x206f},
                                    {0x2190, 0x21ff}, {0x2500, 0x259f}};
    int codepoints[(0x24f - 0x20 + 1) + (0x206f - 0x2000 + 1) +
                   (0x21ff - 0x2190 + 1) + (0x259f - 0x2500 + 1)];
    int count = 0;
    for (size_t i = 0; i < sizeof ranges / sizeof ranges[0]; ++i) {
        for (int cp = ranges[i][0]; cp <= ranges[i][1]; ++cp) codepoints[count++] = cp;
    }
    *font = LoadFontEx(CLANKER_FONT_PATH, CLANKER_FONT_ATLAS_SIZE, codepoints, count);
    if (!IsFontValid(*font) || font->texture.id == GetFontDefault().texture.id) {
        TraceLog(LOG_ERROR, "Could not load the UI font: %s", CLANKER_FONT_PATH);
        return false;
    }
    SetTextureFilter(font->texture, TEXTURE_FILTER_BILINEAR);
    return true;
}

#endif
