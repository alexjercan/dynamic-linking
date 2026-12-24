#ifndef CLANKER_CHAT_INPUT_H
#define CLANKER_CHAT_INPUT_H

#include <raylib.h>
#include <stdbool.h>

/* Raylib polls input once per frame. A press and release between two polls
 * leaves IsKeyPressed and IsMouseButtonPressed false. These GLFW callbacks
 * queue each press so a later frame still sees it. */

/* A click on Send turns the button into Stop. The second click of a double click must not stop
 * the new turn, so Stop ignores clicks for this time after a click on Send. */
#define STOP_AFTER_SEND_SECONDS 0.5

/* Install the callbacks on the raylib window if needed, then deliver queued
 * presses to this frame: one per key and one mouse press. Call once at the
 * start of each frame. */
void chat_input_begin_frame(void);
/* Remove the callbacks before the module unloads. Safe without a window. */
void chat_input_release(void);
bool chat_input_key_latched(int key);
bool chat_input_mouse_latched(int button);
/* Position at the latched press of this frame. Returns false without one. */
bool chat_input_press_position(Vector2 *position);
/* True when text characters arrived for this frame (GetCharPressed has some). */
bool chat_input_typed(void);
/* True when this frame delivered a key press, a mouse press or text. */
bool chat_input_had_input(void);
/* While suppressed, the ui_ helpers report no presses, repeats, wheel or text, so a
 * second paint of the same frame does not apply input twice. */
void chat_input_suppress(bool suppress);
bool chat_input_suppressed(void);

/* Inline so test fixtures that redefine raylib input functions still apply. */
static inline bool ui_key_pressed(int key) {
    return !chat_input_suppressed() && (IsKeyPressed(key) || chat_input_key_latched(key));
}

static inline bool ui_key_repeated(int key) {
    return !chat_input_suppressed() && IsKeyPressedRepeat(key);
}

static inline float ui_mouse_wheel(void) {
    return chat_input_suppressed() ? 0.0f : GetMouseWheelMove();
}

/* Return and Keypad Enter do the same thing everywhere. */
static inline bool ui_enter_pressed(void) {
    return ui_key_pressed(KEY_ENTER) || ui_key_pressed(KEY_KP_ENTER);
}

static inline bool ui_mouse_pressed(int button) {
    return !chat_input_suppressed() && (IsMouseButtonPressed(button) || chat_input_mouse_latched(button));
}

static inline Vector2 ui_mouse_position(void) {
    Vector2 position;
    return chat_input_press_position(&position) ? position : GetMousePosition();
}

#endif
