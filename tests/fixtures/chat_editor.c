#define _POSIX_C_SOURCE 200809L
#define GetClipboardText test_get_clipboard
#define SetClipboardText test_set_clipboard
#define GetCharPressed test_get_char
#define IsKeyDown test_key_down
#define IsKeyPressed test_key_pressed
#define IsKeyPressedRepeat test_key_repeat
#define GetMousePosition test_get_mouse
#define IsMouseButtonDown test_mouse_down
#define IsMouseButtonPressed test_mouse_pressed
#define GetMouseWheelMove test_get_wheel
#define GetTime test_get_time
#include "../../modules/agent/chat.c"

#include <assert.h>

static char clipboard[32 * 1024];
static int key, typed;
static bool ctrl, shift, mouse_down, mouse_pressed;
static Vector2 mouse;
static float wheel;

const char *test_get_clipboard(void) { return clipboard; }
void test_set_clipboard(const char *text) { strcpy(clipboard, text); }
int test_get_char(void) { int cp = typed; typed = 0; return cp; }
bool test_key_down(int code) { return (code == KEY_LEFT_CONTROL && ctrl) || (code == KEY_LEFT_SHIFT && shift); }
bool test_key_pressed(int code) { return code == key; }
bool test_key_repeat(int code) { (void)code; return false; }
Vector2 test_get_mouse(void) { return mouse; }
bool test_mouse_down(int button) { return button == MOUSE_BUTTON_LEFT && mouse_down; }
bool test_mouse_pressed(int button) { return button == MOUSE_BUTTON_LEFT && mouse_pressed; }
float test_get_wheel(void) { return wheel; }
double test_get_time(void) { return 0; }

static char text[AGENT_MESSAGE_CAP];
static Editor editor = {.focused = true};
static Text_Layout layout;
static const int bottom = 300;

static void frame(int pressed, bool control, bool extend, bool multiline) {
    key = pressed;
    ctrl = control;
    shift = extend;
    update_field(&editor, (Text_Buffer){text, sizeof text, NULL}, &layout, bottom, 63, true, multiline);
}

static void set_editor_text(Aids_String_Builder *builder, const char *value) {
    clear_editor_text(builder);
    Editor insert = {0};
    assert(replace_selection(&insert, (Text_Buffer){.grow = builder}, aids_string_slice_from_cstr(value)));
}

static void test_composer_actions(void) {
    manager = agent_manager_create();
    assert(manager);
    view.id = 1;
    set_editor_text(&draft, "Keep this draft");
    key = KEY_ESCAPE;
    composer_action(true, true, false, false, false);
    assert(queued.command == AGENT_CANCEL && queued.id == 1 && strcmp(builder_text(&draft), "Keep this draft") == 0);
    queued.command = 0;
    key = 0;
    composer_action(true, true, true, false, true);
    assert(queued.command == AGENT_CANCEL);
    queued.command = 0;
    key = KEY_ESCAPE;
    composer_action(false, false, true, false, false);
    assert(queued.command == 0);
    key = KEY_ENTER;
    shift = true;
    composer_action(true, true, true, false, false);
    assert(queued.command == 0);
    shift = false;
    composer_action(true, true, true, false, false);
    assert(queued.command == AGENT_PROMPT && strcmp(queued.prompt, builder_text(&draft)) == 0);
    queued.command = 0;
    set_editor_text(&draft, "  /compact  Keep decisions");
    composer_action(true, false, true, false, false);
    assert(queued.command == AGENT_COMPACT && !strcmp(queued.prompt, "Keep decisions"));
    queued.command = 0;
    set_editor_text(&draft, "/compact");
    composer_action(true, false, true, false, false);
    assert(queued.command == AGENT_COMPACT && !*queued.prompt);
    queued.command = 0;
    set_editor_text(&draft, "/compactness");
    composer_action(true, false, true, false, false);
    assert(queued.command == AGENT_PROMPT && !strcmp(queued.prompt, "/compactness"));
}

static void test_question_keys(void) {
    queued.command = 0;
    notice = NULL;
    view = (Agent_Reply){.id = 1, .count = 1, .agents = {{.id = 1, .waiting = 1}},
        .question = {.id = 7, .count = 2, .items = {{.count = 2, .multiple = 1, .freeform = 1}, {.freeform = 1}}}};
    sync_question_draft();
    strcpy(view.status, AGENT_STATUS_QUESTION);
    assert(!chat_status() && !strcmp(agent_activity(selected_agent()).label, "Waiting"));
    voice.recording = true;
    assert(!strcmp(chat_status(), "Recording voice... Ctrl+R to stop"));
    voice.recording = false;
    const Agent_Question_Item *options = &view.question.items[0];
    assert(!question_edit.focused && question_cursor == 0);
    key = KEY_SPACE;
    question_choice_keys(options, &question_answers[0]);
    assert(question_answers[0].choices == 1);
    key = KEY_DOWN;
    question_choice_keys(options, &question_answers[0]);
    assert(question_cursor == 1);
    key = KEY_SPACE;
    question_choice_keys(options, &question_answers[0]);
    assert(question_answers[0].choices == 3);
    key = KEY_DOWN;
    question_choice_keys(options, &question_answers[0]);
    assert(question_edit.focused);
    key = KEY_SPACE;
    question_choice_keys(options, &question_answers[0]);
    assert(question_answers[0].choices == 3);
    key = KEY_UP;
    question_choice_keys(options, &question_answers[0]);
    assert(!question_edit.focused && question_cursor == 1);

    key = KEY_TAB;
    question_action(true, false, false, false, false);
    assert(question_page == 1 && question_edit.focused && !queued.command);
    shift = true;
    question_action(true, false, false, false, false);
    assert(question_page == 0 && !question_edit.focused);
    shift = false;
    key = 0;
    set_editor_text(&question_answers[1].text, "earlier draft");
    question_action(true, false, false, false, true);
    assert(question_page == 0 && !queued.command);
    clear_editor_text(&question_answers[1].text);
    key = KEY_ENTER;
    question_action(true, false, false, false, false);
    assert(question_page == 1 && !queued.command);
    question_action(true, false, false, false, false);
    assert(!queued.command);
    shift = true;
    Text_Layout input = {0};
    Text_Buffer question_buffer = {.grow = &question_answers[1].text};
    update_field(&question_edit, question_buffer, &input, bottom, 200, true, true);
    assert(input.count == 2 && !strcmp(buffer_text(question_buffer), "\n"));
    set_editor_text(&question_answers[1].text, "typed answer");
    question_action(true, false, false, false, false);
    assert(!queued.command);
    shift = false;
    question_action(false, false, false, false, false);
    assert(!queued.command);
    question_action(true, false, false, false, false);
    assert(queued.command == AGENT_ANSWER && queued.question_id == 7);
    assert(queued.answers[0].choices == 3 && !strcmp(queued.answers[1].text, "typed answer"));
    queued.command = 0;
    clear_editor_text(&question_answers[1].text);
    question_edit = (Editor){.focused = true};
    for (size_t i = 0; i < sizeof clipboard - 1; ++i) clipboard[i] = i % 2 ? '\n' : 'x';
    clipboard[sizeof clipboard - 1] = '\0';
    ctrl = true;
    key = KEY_V;
    update_field(&question_edit, question_buffer, &input, bottom, 200, true, true);
    assert(strlen(buffer_text(question_buffer)) == sizeof clipboard - 1);
    assert(input.count > 4096 && input.visible == PROMPT_MAX_ROWS && question_edit.top > 0);
    free_field_layout(&input);
    ctrl = false;
    key = KEY_ESCAPE;
    question_action(true, false, false, false, false);
    assert(queued.command == AGENT_DISMISS_QUESTION && queued.question_id == 7);
    queued.command = 0;
}

static void test_delete_reply(void) {
    view = (Agent_Reply){.id = 1, .count = 2, .agents = {{.id = 1}, {.id = 19}}};
    set_editor_text(&draft, "Keep the selected agent's draft");
    open_editor(19);
    agent_editor.confirm_delete = true;
    Agent_Request request = {.command = AGENT_DELETE, .id = 19};
    Agent_Reply reply = view;
    strcpy(reply.status, "Wait for the agent to stop before deleting it.");
    accept_reply(&request, &reply, 0);
    assert(agent_editor.open && agent_editor.confirm_delete && strcmp(notice, reply.status) == 0);

    reply.ok = true;
    reply.count = 1;
    accept_reply(&request, &reply, 0);
    assert(!agent_editor.open && view.id == 1 && !agent_summary(19));
    assert(strcmp(builder_text(&draft), "Keep the selected agent's draft") == 0);
    open_editor(1);
    assert(agent_editor.open && !agent_editor.confirm_delete);
    close_editor();
}

static void test_transcript_scroll(void) {
    Rectangle area = {10, 20, 200, 100};
    Rectangle gutter = {210, 20, 12, 100};
    Rectangle track = {214, 20, 4, 100};
    follow_transcript();
    update_transcript_scroll(area, gutter, track, 500, true);
    Rectangle thumb = transcript_thumb(track, 500, 400);
    assert(thumb.height == TRANSCRIPT_THUMB_MIN && thumb.y + thumb.height == 120);

    mouse = (Vector2){100, 50};
    wheel = 1;
    update_transcript_scroll(area, gutter, track, 500, true);
    assert(transcript_scroll.detached && transcript_scroll.offset == 400 - TRANSCRIPT_SCROLL_STEP);
    wheel = 0;
    update_transcript_scroll(area, gutter, track, 700, true);
    assert(transcript_scroll.offset == 400 - TRANSCRIPT_SCROLL_STEP);

    thumb = transcript_thumb(track, 700, 600);
    mouse = (Vector2){215, thumb.y + 4};
    mouse_pressed = mouse_down = true;
    assert(update_transcript_scroll(area, gutter, track, 700, true));
    assert(transcript_scroll.dragging && transcript_scroll.offset == 400 - TRANSCRIPT_SCROLL_STEP);
    mouse_pressed = false;
    mouse = (Vector2){100, 0}; // Keep dragging outside the gutter.
    update_transcript_scroll(area, gutter, track, 700, true);
    assert(transcript_scroll.offset == 0 && transcript_thumb(track, 700, 600).y == track.y);
    mouse.y = 140;
    update_transcript_scroll(area, gutter, track, 700, true);
    assert(transcript_scroll.offset == 600 && !transcript_scroll.detached);
    mouse_down = false;
    update_transcript_scroll(area, gutter, track, 800, true);
    assert(!transcript_scroll.dragging && transcript_scroll.offset == 700);

    mouse = (Vector2){215, 20};
    mouse_pressed = mouse_down = true;
    update_transcript_scroll(area, gutter, track, 800, true);
    assert(transcript_scroll.offset == 0);
    mouse_pressed = mouse_down = false;
    key = KEY_PAGE_DOWN;
    update_transcript_scroll(area, gutter, track, 800, true);
    assert(transcript_scroll.offset == 100);
    key = KEY_PAGE_UP;
    update_transcript_scroll(area, gutter, track, 800, false);
    assert(transcript_scroll.offset == 100);
    update_transcript_scroll(area, gutter, track, 800, true);
    assert(transcript_scroll.offset == 0);
}

int main(int argc, char **argv) {
    if (argc != 2 || argv[1][0] != '/' || setenv("XDG_STATE_HOME", argv[1], 1) != 0) {
        fputs("Use make test-chat-editor to run with temporary state.\n", stderr);
        return EXIT_FAILURE;
    }
    assert(!view.id && prompt_metadata(bottom, selected_agent(), false) == bottom);
    ui_scale = 1;
    cell_width = 8;
    line_height = BASE_LINE_HEIGHT;
    animation_step = 0.1f;
    strcpy(text, "one caf\xc3\xa9 cat");
    frame(KEY_END, true, false, true);
    frame(KEY_LEFT, true, false, true);
    assert(strcmp(text + editor.caret, "cat") == 0);
    frame(KEY_LEFT, true, true, true);
    frame(KEY_C, true, false, true);
    assert(strcmp(clipboard, "caf\xc3\xa9 ") == 0);
    frame(KEY_END, true, false, true);
    frame(KEY_BACKSPACE, true, false, true);
    assert(strcmp(text, "one caf\xc3\xa9 ") == 0);
    frame(KEY_BACKSPACE, false, false, true);
    frame(KEY_BACKSPACE, false, false, true);
    assert(strcmp(text, "one caf") == 0);
    frame(KEY_A, true, false, true);
    frame(KEY_V, true, false, true);
    assert(strcmp(text, "caf\xc3\xa9 ") == 0);
    frame(KEY_ENTER, false, true, true);
    assert(layout.count == 2 && layout.rect.height == FIELD_HEIGHT + line_height);

    strcpy(clipboard, "1234567890\r\nb\nc\nd\ne\nf");
    frame(KEY_A, true, false, true);
    frame(KEY_V, true, false, true);
    assert(strcmp(text, "1234567890\nb\nc\nd\ne\nf") == 0);
    assert(layout.count == 7 && layout.visible == PROMPT_MAX_ROWS);
    assert(layout.rect.y + layout.rect.height == bottom && editor.top == 2);
    mouse = (Vector2){20, bottom - 10};
    wheel = 1;
    frame(0, false, false, true);
    assert(editor.top == 1);
    wheel = 0;
    frame(KEY_HOME, true, false, true);
    assert(editor.caret == 0 && editor.top == 0);

    mouse = (Vector2){FIELD_PADDING + 8, layout.rect.y + 10};
    mouse_down = mouse_pressed = true;
    frame(0, false, false, true);
    assert(editor.caret == 1 && editor.anchor == 1);
    mouse_pressed = false;
    mouse.x += 16;
    frame(0, false, false, true);
    assert(editor.caret == 3 && editor.anchor == 1);
    mouse_down = false;
    typed = '!';
    frame(0, false, false, true);
    assert(strncmp(text, "1!456", 5) == 0);
    frame(KEY_A, true, false, true);
    frame(KEY_DELETE, false, false, true);
    assert(!*text && layout.rect.height == FIELD_HEIGHT);

    strcpy(clipboard, "model\r\nname");
    frame(KEY_V, true, false, false);
    assert(strcmp(text, "model name") == 0 && layout.count == 1 && editor.left > 0);
    frame(KEY_HOME, false, false, false);
    assert(editor.left == 0 && editor.caret == 0);
    const char *cursor = AGENT_TRANSCRIPT_ASSISTANT "earlier reply" AGENT_TRANSCRIPT_USER "one\ncaf\xc3\xa9"
                         AGENT_TRANSCRIPT_TOOL "1 Read [Failed]\nnotes.txt\nOutput:\nuseful text"
                         AGENT_TRANSCRIPT_ASSISTANT "streaming";
    // A selected ID need not be a valid array index after a deletion.
    view.id = 19;
    view.count = 1;
    view.agents[0].id = 19;
    view.agents[0].busy = AGENT_ACTIVE;
    assert(selected_agent() == &view.agents[0]);
    Chat_Message message = next_message(&cursor);
    assert(!message.user && message.text.len == strlen("earlier reply"));
    message = next_message(&cursor);
    assert(message.user && message.text.len == strlen("one\ncaf\xc3\xa9"));
    Rectangle bubble = {16, 20, 100, 50};
    mouse = (Vector2){20, 25};
    mouse_pressed = true;
    assert(!handle_message_hover(message.text, bubble, 30, 65));
    assert(strcmp(clipboard, "model\r\nname") == 0);
    mouse.y = 35;
    mouse_pressed = false;
    assert(handle_message_hover(message.text, bubble, 30, 65));
    assert(strcmp(clipboard, "model\r\nname") == 0);
    mouse_pressed = true;
    assert(handle_message_hover(message.text, bubble, 30, 65));
    assert(strcmp(clipboard, "one\ncaf\xc3\xa9") == 0);
    assert(copy_notice_until == COPY_NOTICE_SECONDS);
    chat_width = 100;
    assert(layout_bubble(message, 0, 0, 200, false) == 2 * line_height + 2 * BUBBLE_PADDING + BUBBLE_GAP);
    Chat_Message wide = {.text = {(unsigned char *)"123456789", 9}, .user = true};
    int one_row = line_height + 2 * BUBBLE_PADDING + BUBBLE_GAP;
    assert(layout_bubble(wide, 0, 0, 200, false) == one_row);
    chat_width = 84;
    assert(layout_bubble(wide, 0, 0, 200, false) == one_row + line_height);
    message = next_message(&cursor);
    assert(message.tool_serial == 1 && message.tool_failed && message.heading.len == strlen("Read [Failed]"));
    assert(message.preview.len == strlen("notes.txt") && memcmp(message.preview.str, "notes.txt", message.preview.len) == 0);
    assert(message.text.len == strlen("Output:\nuseful text"));
    int collapsed = layout_transcript_row(message, 0, 0, 200, false);
    tool_override = 1;
    assert(layout_transcript_row(message, 0, 0, 200, false) > collapsed);
    all_tools_open = true;
    assert(layout_transcript_row(message, 0, 0, 200, false) == collapsed);
    tool_override = 0;
    assert(layout_transcript_row(message, 0, 0, 200, false) > collapsed);
    all_tools_open = false;
    message = next_message(&cursor);
    assert(!message.user && !message.tool_serial && message.text.len == strlen("streaming") && !*cursor);
    assert(handle_message_hover(message.text, bubble, 30, 65));
    assert(strcmp(clipboard, "streaming") == 0);
    mouse_pressed = false;

    cursor = AGENT_TRANSCRIPT_USER "prompt" AGENT_TRANSCRIPT_ASSISTANT;
    assert(next_message(&cursor).user);
    assert(next_message(&cursor).text.len == 0 && !*cursor);
    strcpy(view.status, AGENT_STATUS_WORKING);
    assert(strcmp(chat_status(), "Thinking.") == 0);
    strcpy(view.status, "CLI exited");
    assert(strcmp(chat_status(), view.status) == 0);
    view.agents[0].busy = AGENT_IDLE;
    strcpy(view.status, AGENT_STATUS_READY);
    assert(!chat_status());
    set_editor_text(&draft, "typed");
    draft_edit.caret = draft_edit.anchor = strlen(builder_text(&draft));
    assert(append_dictation("  caf\xc3\xa9\nhello  "));
    assert(strcmp(builder_text(&draft), "typed caf\xc3\xa9 hello") == 0);
    assert(draft_edit.caret == strlen(builder_text(&draft)));
    draft_edit.caret = draft_edit.anchor = 0;
    assert(append_dictation(" again"));
    assert(draft_edit.caret == 0 && strcmp(builder_text(&draft), "typed caf\xc3\xa9 hello again") == 0);
    memset(clipboard, 'x', sizeof clipboard - 1);
    clipboard[sizeof clipboard - 1] = '\0';
    set_editor_text(&draft, clipboard);
    assert(append_dictation(" more"));
    assert(strlen(builder_text(&draft)) == sizeof clipboard + 4);
    free_field_layout(&layout);
    test_transcript_scroll();
    test_composer_actions();
    test_question_keys();
    test_delete_reply();
    puts("PASS: chat editor, question shortcuts, dictation, message layout and copy, scrolling, status, and actions");
}
