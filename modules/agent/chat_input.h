#ifndef CLANKER_CHAT_INPUT_H
#define CLANKER_CHAT_INPUT_H

#include <raylib.h>
#include <stdbool.h>

/* Raylib polls input once per frame. A press and release between two polls
 * leaves IsKeyPressed and IsMouseButtonPressed false. These GLFW callbacks
 * queue each press, click and character, so a later frame still sees it.
 *
 * All events share one queue, in the order of the user. A frame gets a run of text, or one command
 * key, or one click. So a burst during a slow frame is spread over the next frames, and Ctrl+A, x
 * or a click on Send after some text have the same result as in fast frames. */

/* A click on Send turns the button into Stop. The second click of a double click must not stop
 * the new turn, so Stop ignores clicks for this time after a click on Send. */
#define STOP_AFTER_SEND_SECONDS 0.5

/* Modifier bits of a press. */
enum { INPUT_SHIFT = 1, INPUT_CTRL = 2, INPUT_ALT = 4, INPUT_SUPER = 8 };

/* Install the callbacks on the raylib window if needed, then deliver queued
 * events to this frame. Call once at the start of each frame. */
void chat_input_begin_frame(void);
/* Remove the callbacks before the module unloads, and drop the events that wait. Safe without a window. */
void chat_input_release(void);
/* True when events wait for a later frame. */
bool chat_input_waiting(void);
bool chat_input_key_latched(int key);
bool chat_input_mouse_latched(int button);
/* The number of left mouse presses until this frame. A drag ends when it changes. */
unsigned chat_input_left_presses(void);
/* Position at the latched press of this frame. Returns false without one. */
bool chat_input_press_position(Vector2 *position);
/* Modifiers at the time of the input of this frame. Text without a press, such as from a held key, has
 * none. Returns false without input. */
bool chat_input_mods(int *mods);
/* The next character of this frame, or 0. */
int chat_input_character(void);
/* True when this frame has characters that no field took. */
bool chat_input_typed(void);
/* True when this frame delivered a key press, a mouse press or text. */
bool chat_input_had_input(void);
/* While suppressed, the ui_ helpers report no presses, repeats, wheel or text, so a
 * second paint of the same frame does not apply input twice. */
void chat_input_suppress(bool suppress);
bool chat_input_suppressed(void);

/* Inline so test fixtures that redefine the input functions still apply. */
static inline bool ui_key_pressed(int key) {
    return !chat_input_suppressed() && chat_input_key_latched(key);
}

/* A repeat must not overtake the events that wait. */
static inline bool ui_key_repeated(int key) {
    return !chat_input_suppressed() && !chat_input_waiting() && IsKeyPressedRepeat(key);
}

static inline int ui_character(void) {
    return chat_input_suppressed() ? 0 : chat_input_character();
}

/* The modifiers belong to the input of this frame. Their keys can have changed when a slow frame reads it. */
static inline bool ui_modifier_down(int modifier, int left, int right) {
    int mods;
    return chat_input_mods(&mods) ? (mods & modifier) != 0 : IsKeyDown(left) || IsKeyDown(right);
}

static inline bool ui_shift_down(void) { return ui_modifier_down(INPUT_SHIFT, KEY_LEFT_SHIFT, KEY_RIGHT_SHIFT); }
static inline bool ui_alt_down(void) { return ui_modifier_down(INPUT_ALT, KEY_LEFT_ALT, KEY_RIGHT_ALT); }
/* Ctrl for a shortcut. Ctrl+Alt can be AltGr, which types text. */
static inline bool ui_ctrl_down(void) {
    return ui_modifier_down(INPUT_CTRL, KEY_LEFT_CONTROL, KEY_RIGHT_CONTROL) && !ui_alt_down();
}
static inline bool ui_super_down(void) { return ui_modifier_down(INPUT_SUPER, KEY_LEFT_SUPER, KEY_RIGHT_SUPER); }

static inline float ui_mouse_wheel(void) {
    return chat_input_suppressed() ? 0.0f : GetMouseWheelMove();
}

/* Return and Keypad Enter do the same thing everywhere. */
static inline bool ui_enter_pressed(void) {
    return ui_key_pressed(KEY_ENTER) || ui_key_pressed(KEY_KP_ENTER);
}

static inline bool ui_mouse_pressed(int button) {
    return !chat_input_suppressed() && chat_input_mouse_latched(button);
}

static inline Vector2 ui_mouse_position(void) {
    Vector2 position;
    return chat_input_press_position(&position) ? position : GetMousePosition();
}

#endif
