#ifndef CLANKER_UI_H
#define CLANKER_UI_H

#include <raylib.h>
#include <stdbool.h>
#include <stddef.h>

#define CLANKER_STATUS_HEIGHT 28
#define CLANKER_FONT_PATH "assets/Iosevka-Term.ttf"
#define CLANKER_FONT_ATLAS_SIZE 36

/* Gruber Darker palette shared by UI modules. */
static const struct {
    Color bg, panel, surface, hover, border, text, muted, disabled, accent;
    Color user, user_accent, selected;
} clanker_gruber = {
    .bg          = {0x18, 0x18, 0x18, 255}, // bg
    .panel       = {0x10, 0x10, 0x10, 255}, // bg-1
    .surface     = {0x28, 0x28, 0x28, 255}, // bg+1
    .hover       = {0x45, 0x3d, 0x41, 255}, // bg+2
    .border      = {0x56, 0x5f, 0x73, 255}, // niagara-1
    .text        = {0xe4, 0xe4, 0xe4, 255}, // fg
    .muted       = {0x95, 0xa9, 0x9f, 255}, // quartz
    .disabled    = {0x96, 0xa6, 0xc8, 255}, // niagara
    .accent      = {0xff, 0xdd, 0x33, 255}, // yellow
    .user        = {0x30, 0x35, 0x40, 255}, // niagara-2
    .user_accent = {0x9e, 0x95, 0xc7, 255}, // wisteria
    .selected    = {0x52, 0x49, 0x4e, 255}, // bg+4
};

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
