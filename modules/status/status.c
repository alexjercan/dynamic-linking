#include "../../module.h"
#include "../../ui.h"

#define TEXT_SIZE 16
#define MARGIN 16
#define TEXT_INSET 10
#define ROW_HEIGHT 26
#define BUTTON_WIDTH 28
#define BUTTON_GAP 4
#define DOT_RADIUS 4

static Font font;
static bool tried_font, font_ready;
static size_t first;

__attribute__((destructor)) static void unload(void) {
    if (font_ready) UnloadFont(font);
}

static void text(const char *label, int x, int y, Color color) {
    DrawTextEx(font, label, (Vector2){x, y}, TEXT_SIZE, 0, color);
}

static bool hovered(Rectangle box) {
    return CheckCollisionPointRec(GetMousePosition(), box);
}

static bool button(Rectangle box, const char *label, bool enabled) {
    bool hover = enabled && hovered(box);
    Color fill = !enabled ? clanker_gruber.panel : hover ? clanker_gruber.hover : clanker_gruber.surface;
    DrawRectangleRec(box, fill);
    float width = MeasureTextEx(font, label, TEXT_SIZE, 0).x;
    text(label, (int)(box.x + (box.width - width) / 2),
         (int)(box.y + (box.height - TEXT_SIZE) / 2),
         enabled ? clanker_gruber.text : clanker_gruber.disabled);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void draw_targets(const struct ClankerHost *host, size_t active, int bar_y) {
    int available = (bar_y - MARGIN) / ROW_HEIGHT - 2;
    if (available < 1) return;
    size_t rows = host->target_count < (size_t)available ? host->target_count : (size_t)available;
    size_t last_first = host->target_count - rows;
    if (first > last_first) first = last_first;
    float wheel = GetMouseWheelMove();
    if (wheel > 0 && first > 0) --first;
    if (wheel < 0 && first < last_first) ++first;
    int width = GetScreenWidth() - 2 * MARGIN;
    int top = bar_y - ((int)rows + 2) * ROW_HEIGHT;
    DrawRectangle(MARGIN, top, width, bar_y - top, clanker_gruber.panel);
    text(TextFormat("%zu active / %zu registered", active, host->target_count),
         MARGIN + TEXT_INSET, top + 5, clanker_gruber.text);
    if (rows == 0) return;
    BeginScissorMode(MARGIN + TEXT_INSET, top + ROW_HEIGHT, width - 2 * TEXT_INSET,
                     (int)rows * ROW_HEIGHT);
    for (size_t i = 0; i < rows; ++i) {
        const struct ClankerTargetStatus *target = &host->targets[first + i];
        int y = top + ((int)i + 1) * ROW_HEIGHT;
        DrawCircle(MARGIN + TEXT_INSET + DOT_RADIUS, y + ROW_HEIGHT / 2, DOT_RADIUS,
                   target->active ? clanker_gruber.accent : clanker_gruber.muted);
        text(TextFormat("%s - %s", target->source, target->state),
             MARGIN + 2 * TEXT_INSET + DOT_RADIUS, y + 5, clanker_gruber.text);
    }
    EndScissorMode();
    if (rows < host->target_count) {
        text(TextFormat("%zu-%zu of %zu  |  Scroll to see more", first + 1, first + rows,
                        host->target_count), MARGIN + TEXT_INSET, bar_y - ROW_HEIGHT + 5,
             clanker_gruber.muted);
    }
}

static void overlay(const struct ClankerHost *host) {
    if (!tried_font) {
        tried_font = true;
        font_ready = clanker_load_ui_font(&font);
    }
    if (!font_ready) return;
    size_t active = 0;
    for (size_t i = 0; i < host->target_count; ++i) active += host->targets[i].active;
    int width = GetScreenWidth(), bar_y = GetScreenHeight() - CLANKER_STATUS_HEIGHT;
    DrawRectangle(0, bar_y, width, CLANKER_STATUS_HEIGHT, clanker_gruber.panel);
    const char *label = TextFormat("Modules active: %zu", active);
    int label_width = (int)MeasureTextEx(font, label, TEXT_SIZE, 0).x;
    DrawCircle(MARGIN, bar_y + CLANKER_STATUS_HEIGHT / 2, DOT_RADIUS,
               active > 0 ? clanker_gruber.accent : clanker_gruber.muted);
    text(label, MARGIN + 12, bar_y + 6, clanker_gruber.text);
    Rectangle plus = {width - BUTTON_WIDTH - BUTTON_GAP, bar_y + 2,
                      BUTTON_WIDTH, CLANKER_STATUS_HEIGHT - 4};
    if (button(plus, "+", !host->picker_open)) host->open_picker(host->context);
    Rectangle status = {0, bar_y, label_width + MARGIN * 2, CLANKER_STATUS_HEIGHT};
    if (!host->picker_open && hovered(status)) draw_targets(host, active, bar_y);
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {.abi = CLANKER_ABI, .overlay = overlay};
    return &module;
}
