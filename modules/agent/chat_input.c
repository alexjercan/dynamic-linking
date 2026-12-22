#include "chat_input.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <string.h>

#define INPUT_KEY_LIMIT (GLFW_KEY_LAST + 1)
#define INPUT_BUTTON_LIMIT (GLFW_MOUSE_BUTTON_LAST + 1)
#define INPUT_CLICK_QUEUE 64
#define INPUT_KEY_QUEUE_MAX 255

typedef struct {
    int button;
    Vector2 position;
} Input_Click;

static GLFWwindow *window;
static GLFWkeyfun previous_key;
static GLFWmousebuttonfun previous_button;
static GLFWcharfun previous_char;
/* Callbacks add presses during the poll. Each frame delivers at most one press
 * per key and one mouse press, so a burst during a slow frame is spread over
 * the next frames instead of collapsing into one. */
static unsigned char key_queue[INPUT_KEY_LIMIT];
static Input_Click clicks[INPUT_CLICK_QUEUE];
static size_t click_head, click_count;
static bool frame_keys[INPUT_KEY_LIMIT];
static bool frame_click;
/* Raylib queues the same characters in the same poll, so they are its queue for this frame. */
static bool typed, frame_typed;
static bool frame_input, suppressed;
static Input_Click frame_press;

/* Raylib key and mouse button codes are GLFW codes. */
static void key_callback(GLFWwindow *source, int key, int scancode, int action, int mods) {
    if (previous_key) previous_key(source, key, scancode, action, mods);
    if (action == GLFW_PRESS && key >= 0 && key < INPUT_KEY_LIMIT && key_queue[key] < INPUT_KEY_QUEUE_MAX) ++key_queue[key];
}

static void button_callback(GLFWwindow *source, int button, int action, int mods) {
    // Raylib updates the cursor position before this event, so it is the press position.
    if (previous_button) previous_button(source, button, action, mods);
    if (action != GLFW_PRESS || button < 0 || button >= INPUT_BUTTON_LIMIT || click_count == INPUT_CLICK_QUEUE) return;
    clicks[(click_head + click_count++) % INPUT_CLICK_QUEUE] = (Input_Click){button, GetMousePosition()};
}

static void char_callback(GLFWwindow *source, unsigned int codepoint) {
    if (previous_char) previous_char(source, codepoint);
    typed = true;
}

void chat_input_begin_frame(void) {
    // GetWindowHandle returns the native handle on Windows; the GL context names the GLFW window.
    if (!window && IsWindowReady() && (window = glfwGetCurrentContext())) {
        previous_key = glfwSetKeyCallback(window, key_callback);
        previous_button = glfwSetMouseButtonCallback(window, button_callback);
        previous_char = glfwSetCharCallback(window, char_callback);
    }
    frame_typed = typed;
    typed = false;
    for (size_t key = 0; key < INPUT_KEY_LIMIT; ++key) {
        frame_keys[key] = key_queue[key] != 0;
        if (key_queue[key]) --key_queue[key];
    }
    frame_click = click_count != 0;
    if (frame_click) {
        frame_press = clicks[click_head];
        click_head = (click_head + 1) % INPUT_CLICK_QUEUE;
        --click_count;
    }
    frame_input = frame_click || frame_typed;
    for (size_t key = 0; key < INPUT_KEY_LIMIT && !frame_input; ++key) frame_input = frame_keys[key];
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
    typed = frame_typed = false;
    frame_input = suppressed = false;
    memset(key_queue, 0, sizeof key_queue);
    memset(frame_keys, 0, sizeof frame_keys);
    click_head = click_count = 0;
    frame_click = false;
}

bool chat_input_key_latched(int key) {
    return key >= 0 && key < INPUT_KEY_LIMIT && frame_keys[key];
}

bool chat_input_mouse_latched(int button) {
    return frame_click && frame_press.button == button;
}

bool chat_input_press_position(Vector2 *position) {
    if (frame_click) *position = frame_press.position;
    return frame_click;
}

bool chat_input_typed(void) {
    return frame_typed && !suppressed;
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
