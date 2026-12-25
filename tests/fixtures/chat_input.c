/* Send events to the real GLFW callbacks of chat_input.c, and read the frames. */
#define IsWindowReady test_window_ready
#define GetMousePosition test_mouse
#define IsKeyDown test_key_down
#define glfwGetCurrentContext test_context
#define glfwSetKeyCallback test_set_key
#define glfwSetMouseButtonCallback test_set_button
#define glfwSetCharCallback test_set_char
#include "../../modules/agent/chat_input.c"

#include <assert.h>
#include <stdio.h>

static GLFWkeyfun on_key;
static GLFWcharfun on_char;
static GLFWmousebuttonfun on_button;

bool test_window_ready(void) { return true; }
Vector2 test_mouse(void) { return (Vector2){3, 4}; }
static int held_key;
bool test_key_down(int key) { return held_key && key == held_key; }
GLFWwindow *test_context(void) { return (GLFWwindow *)&on_key; }
GLFWkeyfun test_set_key(GLFWwindow *source, GLFWkeyfun value) { (void)source; GLFWkeyfun old = on_key; on_key = value; return old; }
GLFWcharfun test_set_char(GLFWwindow *source, GLFWcharfun value) { (void)source; GLFWcharfun old = on_char; on_char = value; return old; }
GLFWmousebuttonfun test_set_button(GLFWwindow *source, GLFWmousebuttonfun value) {
    (void)source;
    GLFWmousebuttonfun old = on_button;
    on_button = value;
    return old;
}

static void press(int key, int mods) { on_key(window, key, 0, GLFW_PRESS, mods); }

static void type(int key, int mods, unsigned int codepoint) {
    press(key, mods);
    on_char(window, codepoint);
}

static void test_order(void) {
    type(KEY_X, 0, 'x');
    press(KEY_A, INPUT_CTRL);
    type(KEY_Y, INPUT_SHIFT, 'Y');
    type(KEY_Z, 0, 'z');
    on_button(window, MOUSE_BUTTON_LEFT, GLFW_PRESS, INPUT_SHIFT);
    press(KEY_ENTER, INPUT_SHIFT);

    chat_input_begin_frame();
    assert(ui_character() == 'x' && !ui_character() && !ui_key_pressed(KEY_A) && !ui_ctrl_down());
    chat_input_begin_frame();
    assert(ui_key_pressed(KEY_A) && ui_ctrl_down() && !ui_shift_down() && !chat_input_typed());
    // A second paint of the frame does not see or take the input.
    chat_input_suppress(true);
    assert(!ui_key_pressed(KEY_A));
    chat_input_suppress(false);
    chat_input_begin_frame();
    chat_input_suppress(true);
    assert(!ui_character() && !chat_input_typed());
    chat_input_suppress(false);
    assert(chat_input_typed() && ui_character() == 'Y' && ui_character() == 'z' && !ui_ctrl_down());
    chat_input_begin_frame();
    assert(ui_mouse_pressed(MOUSE_BUTTON_LEFT) && ui_shift_down() && !ui_enter_pressed() && ui_mouse_position().x == 3);
    chat_input_begin_frame();
    assert(ui_enter_pressed() && ui_shift_down() && !ui_mouse_pressed(MOUSE_BUTTON_LEFT));
    chat_input_begin_frame();
    assert(!chat_input_had_input() && !ui_shift_down());
}

/* Each left press counts one time, in the frame that gets it. */
static void test_press_count(void) {
    unsigned count = chat_input_left_presses();
    on_button(window, MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    on_button(window, MOUSE_BUTTON_RIGHT, GLFW_PRESS, 0);
    on_button(window, MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    chat_input_begin_frame();
    assert(chat_input_left_presses() == count + 1);
    chat_input_begin_frame();
    assert(chat_input_left_presses() == count + 1);
    chat_input_begin_frame();
    assert(chat_input_left_presses() == count + 2);
    chat_input_begin_frame();
}

/* Some systems report AltGr as Ctrl+Alt. It types text and is not a shortcut. Dead keys have no text of their own. */
static void test_layouts(void) {
    type(KEY_A, INPUT_CTRL | INPUT_ALT, 0x105);
    press(KEY_APOSTROPHE, 0);
    type(KEY_E, 0, 0xe9);
    chat_input_begin_frame();
    assert(ui_key_pressed(KEY_A) && !ui_ctrl_down());
    assert(ui_character() == 0x105 && ui_character() == 0xe9 && !ui_character());
}

/* Text of a held key comes without a press. A Ctrl that is down for the next key must not take it. */
static void test_text_without_press(void) {
    on_char(window, 'x');
    press(KEY_C, INPUT_CTRL);
    held_key = KEY_LEFT_CONTROL;
    chat_input_begin_frame();
    assert(!ui_ctrl_down() && ui_character() == 'x' && !ui_key_pressed(KEY_C));
    chat_input_begin_frame();
    assert(ui_ctrl_down() && ui_key_pressed(KEY_C));
    chat_input_begin_frame();
    assert(ui_ctrl_down());  // Without input, the live state counts.
    held_key = 0;
}

/* The end of too much input is lost as a whole, also the text after a lost shortcut. */
static void test_overflow(void) {
    for (size_t i = 0; i < INPUT_QUEUE; ++i) on_char(window, 'a');
    press(KEY_A, INPUT_CTRL);
    chat_input_begin_frame();
    size_t count = 0;
    while (ui_character() == 'a') ++count;
    assert(count == INPUT_QUEUE);
    type(KEY_X, 0, 'x');
    chat_input_begin_frame();
    assert(ui_character() == 'x');

    for (size_t i = 0; i < INPUT_QUEUE; ++i) press(KEY_BACKSPACE, 0);
    press(KEY_A, INPUT_CTRL);
    chat_input_begin_frame();
    type(KEY_X, 0, 'x');  // There is space again, but Ctrl+A before it is lost.
    for (size_t i = 1; i < INPUT_QUEUE; ++i) {
        chat_input_begin_frame();
        assert(ui_key_pressed(KEY_BACKSPACE));
    }
    chat_input_begin_frame();
    assert(!chat_input_had_input());
}

static void test_release(void) {
    type(KEY_X, 0, 'x');
    press(KEY_A, INPUT_CTRL);
    chat_input_begin_frame();
    chat_input_release();
    assert(!on_key && !on_char && !on_button);
    assert(!chat_input_waiting() && !ui_character() && !ui_key_pressed(KEY_X));
    chat_input_begin_frame();
    assert(on_key && !chat_input_had_input());
}

int main(void) {
    chat_input_begin_frame();
    test_order();
    test_press_count();
    test_layouts();
    test_text_without_press();
    test_overflow();
    test_release();
    puts("PASS: input queue");
}
