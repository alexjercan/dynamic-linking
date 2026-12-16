#include "../../module.h"
#include "../../ui.h"

#include <string.h>

#define TEXT_SIZE 16
#define MARGIN 16
#define TEXT_INSET 10
#define ROW_HEIGHT 26
#define BUTTON_WIDTH 28
#define BUTTON_GAP 4
#define DOT_RADIUS 4
#define COMMAND_HINT "register, re-register, reload, unregister, status"
#define COMMAND_REJECTED "Command not queued"

static const Color bar_bg = {28, 37, 49, 255};
static const Color panel_bg = {38, 48, 61, 255};
static const Color hover_bg = {59, 87, 116, 255};
static const Color muted = {145, 159, 174, 255};
static const Color running = {93, 220, 147, 255};

static Font font;
static bool tried_font, font_ready;
static bool editing, rejected;
static char command[CLANKER_COMMAND_MAX_LENGTH + 1];
static size_t length, first;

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
    DrawRectangleRec(box, hover ? hover_bg : panel_bg);
    float width = MeasureTextEx(font, label, TEXT_SIZE, 0).x;
    text(label, (int)(box.x + (box.width - width) / 2),
         (int)(box.y + (box.height - TEXT_SIZE) / 2), enabled ? WHITE : muted);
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
    DrawRectangle(MARGIN, top, width, bar_y - top, panel_bg);
    text(TextFormat("%zu active / %zu registered", active, host->target_count),
         MARGIN + TEXT_INSET, top + 5, WHITE);
    if (rows == 0) return;
    BeginScissorMode(MARGIN + TEXT_INSET, top + ROW_HEIGHT, width - 2 * TEXT_INSET,
                     (int)rows * ROW_HEIGHT);
    for (size_t i = 0; i < rows; ++i) {
        const struct ClankerTargetStatus *target = &host->targets[first + i];
        int y = top + ((int)i + 1) * ROW_HEIGHT;
        DrawCircle(MARGIN + TEXT_INSET + DOT_RADIUS, y + ROW_HEIGHT / 2, DOT_RADIUS,
                   target->active ? running : muted);
        text(TextFormat("%s - %s", target->source, target->state),
             MARGIN + 2 * TEXT_INSET + DOT_RADIUS, y + 5, WHITE);
    }
    EndScissorMode();
    if (rows < host->target_count) {
        text(TextFormat("%zu-%zu of %zu  |  Scroll to see more", first + 1, first + rows,
                        host->target_count), MARGIN + TEXT_INSET, bar_y - ROW_HEIGHT + 5, muted);
    }
}

static void draw_command(const struct ClankerHost *host, int bar_y) {
    host->capture_input(host->context);
    for (int cp = GetCharPressed(); cp != 0; cp = GetCharPressed()) {
        if (cp < 32 || cp == 127) continue;
        int bytes;
        const char *utf8 = CodepointToUTF8(cp, &bytes);
        if ((size_t)bytes < sizeof command - length) {
            memcpy(command + length, utf8, (size_t)bytes);
            length += (size_t)bytes;
            command[length] = '\0';
            rejected = false;
        }
    }
    if (length > 0 && (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE))) {
        do {
            --length;
        } while (length > 0 && ((unsigned char)command[length] & 0xC0) == 0x80);
        command[length] = '\0';
        rejected = false;
    }
    if (length > 0 && IsKeyPressed(KEY_ENTER)) {
        if (host->submit_command(host->context, command)) {
            editing = false;
            rejected = false;
            length = 0;
            command[0] = '\0';
            return;
        }
        rejected = true;
    }
    int width = GetScreenWidth() - 2 * MARGIN;
    int top = bar_y - 3 * ROW_HEIGHT;
    DrawRectangle(MARGIN, top, width, 3 * ROW_HEIGHT, panel_bg);
    text("Loader command  |  Enter to run, Esc to close", MARGIN + TEXT_INSET, top + 5, WHITE);
    int field_y = top + ROW_HEIGHT, field_width = width - 2 * TEXT_INSET;
    DrawRectangle(MARGIN + TEXT_INSET, field_y, field_width, ROW_HEIGHT, bar_bg);
    BeginScissorMode(MARGIN + TEXT_INSET, field_y, field_width, ROW_HEIGHT);
    int excess = (int)MeasureTextEx(font, command, TEXT_SIZE, 0).x - field_width + 2 * TEXT_INSET;
    text(length > 0 ? command : COMMAND_HINT, MARGIN + 2 * TEXT_INSET - (excess > 0 ? excess : 0),
         field_y + 5, length > 0 ? WHITE : muted);
    EndScissorMode();
    if (rejected) text(COMMAND_REJECTED, MARGIN + TEXT_INSET, field_y + ROW_HEIGHT + 5, WHITE);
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
    DrawRectangle(0, bar_y, width, CLANKER_STATUS_HEIGHT, bar_bg);
    const char *label = TextFormat("Modules active: %zu", active);
    int label_width = (int)MeasureTextEx(font, label, TEXT_SIZE, 0).x;
    DrawCircle(MARGIN, bar_y + CLANKER_STATUS_HEIGHT / 2, DOT_RADIUS, active > 0 ? running : muted);
    text(label, MARGIN + 12, bar_y + 6, WHITE);
    Rectangle plus = {width - BUTTON_WIDTH - BUTTON_GAP, bar_y + 2,
                      BUTTON_WIDTH, CLANKER_STATUS_HEIGHT - 4};
    Rectangle prompt = plus;
    prompt.x -= BUTTON_WIDTH + BUTTON_GAP;
    if (button(plus, "+", !host->picker_open)) {
        editing = false;
        host->open_picker(host->context);
    }
    if (button(prompt, ">", !host->picker_open)) editing = !editing;
    if (!host->picker_open && IsKeyPressed(KEY_ESCAPE)) editing = false;
    Rectangle status = {0, bar_y, label_width + MARGIN * 2, CLANKER_STATUS_HEIGHT};
    if (host->picker_open) return;
    if (editing) draw_command(host, bar_y);
    else if (hovered(status)) draw_targets(host, active, bar_y);
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {.abi = CLANKER_ABI, .overlay = overlay};
    return &module;
}
