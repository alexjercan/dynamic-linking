#include "chat_input.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <string.h>

#define INPUT_KEY_LIMIT (GLFW_KEY_LAST + 1)
#define INPUT_BUTTON_LIMIT (GLFW_MOUSE_BUTTON_LAST + 1)
#define INPUT_QUEUE 512

_Static_assert(INPUT_SHIFT == GLFW_MOD_SHIFT && INPUT_CTRL == GLFW_MOD_CONTROL && INPUT_ALT == GLFW_MOD_ALT &&
               INPUT_SUPER == GLFW_MOD_SUPER, "the modifiers are the GLFW bits");

typedef enum { INPUT_KEY, INPUT_CHARACTER, INPUT_CLICK } Input_Kind;

typedef struct {
    Input_Kind kind;
    int code;  // Key, codepoint, or mouse button.
    int mods;  // Modifiers at the time of a key press or a click.
    Vector2 position;
} Input_Event;

static GLFWwindow *window;
static GLFWkeyfun previous_key;
static GLFWmousebuttonfun previous_button;
static GLFWcharfun previous_char;
/* Callbacks add events during the poll, in the order of the user. A slow frame can get many of them. */
static Input_Event events[INPUT_QUEUE];
static size_t event_head, event_count;
static bool overflow;
/* The part of the queue that this frame delivers. */
static bool frame_keys[INPUT_KEY_LIMIT];
static int frame_text[INPUT_QUEUE];
static size_t text_count, text_next;
static bool frame_click;
static Input_Event frame_mouse;
static unsigned left_presses;
static int frame_mods;  // 0 for text without a press.
static bool frame_input, suppressed;

/* A full queue drops all new events until it is empty again. So the user gets the start of the input,
 * and never text without the shortcut before it. */
static void add_event(Input_Event event) {
    overflow = event_count == INPUT_QUEUE || (overflow && event_count);
    if (!overflow) events[(event_head + event_count++) % INPUT_QUEUE] = event;
}

static bool modifier_key(int key) {
    return key >= GLFW_KEY_LEFT_SHIFT && key <= GLFW_KEY_RIGHT_SUPER;
}

/* Keys that type text can share a frame. Any other key, such as BackSpace or Ctrl+A, is a command. */
static bool types_text(const Input_Event *event) {
    bool keypad = event->code >= GLFW_KEY_KP_0 && event->code <= GLFW_KEY_KP_EQUAL && event->code != GLFW_KEY_KP_ENTER;
    // AltGr can arrive as Ctrl+Alt, and it types text.
    bool shortcut = !(event->mods & INPUT_CTRL) != !(event->mods & INPUT_ALT) || (event->mods & INPUT_SUPER);
    return !shortcut && (event->code < GLFW_KEY_ESCAPE || keypad);
}

/* Raylib key and mouse button codes are GLFW codes. */
static void key_callback(GLFWwindow *source, int key, int scancode, int action, int mods) {
    if (previous_key) previous_key(source, key, scancode, action, mods);
    if (action != GLFW_PRESS || key < 0 || key >= INPUT_KEY_LIMIT || modifier_key(key)) return;
    add_event((Input_Event){.kind = INPUT_KEY, .code = key, .mods = mods});
}

static void button_callback(GLFWwindow *source, int button, int action, int mods) {
    // Raylib updates the cursor position before this event, so it is the press position.
    if (previous_button) previous_button(source, button, action, mods);
    if (action != GLFW_PRESS || button < 0 || button >= INPUT_BUTTON_LIMIT) return;
    add_event((Input_Event){.kind = INPUT_CLICK, .code = button, .mods = mods, .position = GetMousePosition()});
}

static void char_callback(GLFWwindow *source, unsigned int codepoint) {
    if (previous_char) previous_char(source, codepoint);
    add_event((Input_Event){.kind = INPUT_CHARACTER, .code = (int)codepoint});
}

/* Add the event to this frame. False if it must wait for the next frame, so that the order stays correct. */
static bool deliver(const Input_Event *event) {
    if (event->kind == INPUT_CHARACTER) {
        frame_text[text_count++] = event->code;
        return true;
    }
    if (event->kind == INPUT_KEY && types_text(event) ? frame_keys[event->code] : frame_input) return false;
    frame_mods = event->mods;
    if (event->kind == INPUT_KEY) frame_keys[event->code] = true;
    else {
        frame_click = true;
        frame_mouse = *event;
        left_presses += event->code == GLFW_MOUSE_BUTTON_LEFT;
    }
    return true;
}

void chat_input_begin_frame(void) {
    // GetWindowHandle returns the native handle on Windows; the GL context names the GLFW window.
    if (!window && IsWindowReady() && (window = glfwGetCurrentContext())) {
        previous_key = glfwSetKeyCallback(window, key_callback);
        previous_button = glfwSetMouseButtonCallback(window, button_callback);
        previous_char = glfwSetCharCallback(window, char_callback);
    }
    memset(frame_keys, 0, sizeof frame_keys);
    text_count = text_next = 0;
    frame_mods = 0;
    frame_click = frame_input = false;
    for (bool alone = false; event_count && !alone; --event_count) {
        const Input_Event *event = &events[event_head];
        if (!deliver(event)) break;
        frame_input = true;
        alone = event->kind == INPUT_CLICK || (event->kind == INPUT_KEY && !types_text(event));
        event_head = (event_head + 1) % INPUT_QUEUE;
    }
}

void chat_input_release(void) {
    if (window && IsWindowReady()) {
        // Keep a callback that a later owner installed over this one.
        GLFWkeyfun key = glfwSetKeyCallback(window, previous_key);
        if (key != key_callback) glfwSetKeyCallback(window, key);
        GLFWmousebuttonfun button = glfwSetMouseButtonCallback(window, previous_button);
        if (button != button_callback) glfwSetMouseButtonCallback(window, button);
        GLFWcharfun character = glfwSetCharCallback(window, previous_char);
        if (character != char_callback) glfwSetCharCallback(window, character);
    }
    window = NULL;
    previous_key = NULL;
    previous_button = NULL;
    previous_char = NULL;
    event_head = event_count = text_count = text_next = 0;
    memset(frame_keys, 0, sizeof frame_keys);
    overflow = frame_click = frame_input = suppressed = false;
}

bool chat_input_waiting(void) {
    return event_count != 0;
}

bool chat_input_key_latched(int key) {
    return key >= 0 && key < INPUT_KEY_LIMIT && frame_keys[key];
}

bool chat_input_mouse_latched(int button) {
    return frame_click && frame_mouse.code == button;
}

unsigned chat_input_left_presses(void) {
    return left_presses;
}

bool chat_input_press_position(Vector2 *position) {
    if (frame_click) *position = frame_mouse.position;
    return frame_click;
}

bool chat_input_mods(int *mods) {
    if (frame_input) *mods = frame_mods;
    return frame_input;
}

int chat_input_character(void) {
    return text_next < text_count ? frame_text[text_next++] : 0;
}

bool chat_input_typed(void) {
    return text_next < text_count && !suppressed;
}

bool chat_input_had_input(void) {
    return frame_input;
}

void chat_input_suppress(bool suppress) {
    suppressed = suppress;
}

bool chat_input_suppressed(void) {
    return suppressed;
}
