#define _POSIX_C_SOURCE 200809L
#define GetClipboardText test_get_clipboard
#define SetClipboardText test_set_clipboard
#define chat_input_character test_get_char
#define chat_input_mods test_mods
#define IsKeyDown test_key_down
#define chat_input_key_latched test_key_pressed
#define IsKeyPressedRepeat test_key_repeat
#define GetMousePosition test_get_mouse
#define IsMouseButtonDown test_mouse_down
#define chat_input_mouse_latched test_mouse_pressed
#define chat_input_left_presses test_left_presses
#define GetMouseWheelMove test_get_wheel
#define GetTime test_get_time
#define DrawRectangleRec test_draw_rectangle  // There is no window.
#include "../../modules/agent/chat.c"
// Compile the editor here so it uses the same input and clock as the fixture.
#include "../../modules/agent/chat_editor.c"

#include <assert.h>
#include <unistd.h>

static char clipboard[32 * 1024];
static int key, typed;
static bool ctrl, shift, mouse_down, mouse_pressed;
static Vector2 mouse;
static float wheel;
static double clock_time;
static unsigned left_presses;

const char *test_get_clipboard(void) { return clipboard; }
void test_set_clipboard(const char *text) { strcpy(clipboard, text); }
int test_get_char(void) { int cp = typed; typed = 0; return cp; }
bool test_key_down(int code) { return (code == KEY_LEFT_CONTROL && ctrl) || (code == KEY_LEFT_SHIFT && shift); }
bool test_mods(int *mods) {
    *mods = (ctrl ? INPUT_CTRL : 0) | (shift ? INPUT_SHIFT : 0);
    return key || mouse_pressed;
}
bool test_key_pressed(int code) { return code == key; }
bool test_key_repeat(int code) { (void)code; return false; }
Vector2 test_get_mouse(void) { return mouse; }
void test_draw_rectangle(Rectangle area, Color color) { (void)area; (void)color; }
unsigned test_left_presses(void) { return left_presses; }
bool test_mouse_down(int button) { return button == MOUSE_BUTTON_LEFT && mouse_down; }
bool test_mouse_pressed(int button) { return button == MOUSE_BUTTON_LEFT && mouse_pressed; }
float test_get_wheel(void) { return wheel; }
double test_get_time(void) { return clock_time; }

static char text[4097];
static Editor editor = {.focused = true};
static Text_Layout layout;
static const int bottom = 300;

static void frame(int pressed, bool control, bool extend, bool multiline) {
    key = pressed;
    ctrl = control;
    shift = extend;
    editor_update(&editing, &editor, (Text_Buffer){.fixed = text, .capacity = sizeof text}, &layout, bottom, 63, true, multiline, NULL);
}

static void set_editor_text(Aids_String_Builder *builder, const char *value) {
    editor_clear_text(&editing, builder);
    Editor insert = {0};
    assert(editor_replace_selection(&editing, &insert, (Text_Buffer){.grow = builder}, aids_string_slice_from_cstr(value)));
}

static void test_read_only_editor(void) {
    static const char path[] = "/home/alex/projects/project with a long folder name";
    Text_Buffer field = {.read_only = path};
    Text_Layout input = {0};
    Editor edit = {.focused = true};
    int actions[] = {KEY_A, KEY_V, KEY_X, KEY_DELETE, KEY_BACKSPACE, KEY_C};
    strcpy(clipboard, "replacement");
    for (size_t i = 0; i < COUNT_OF(actions); ++i) {
        key = actions[i];
        ctrl = i < 3 || key == KEY_C;
        typed = 'x';
        editor_update(&editing, &edit, field, &input, bottom, 90, true, false, NULL);
        assert(edit.caret == strlen(path) && edit.anchor == 0 && edit.left > 0);
    }
    assert(strcmp(clipboard, path) == 0);
    ctrl = false;
    key = KEY_HOME;
    editor_update(&editing, &edit, field, &input, bottom, 90, true, false, NULL);
    assert(!edit.caret && !edit.left);
    editor_free_layout(&input);
}

static void test_dropped_file_paths(void) {
    Aids_String_Builder buf = {.items.item_size = 1};
    Text_Buffer field = {.grow = &buf};
    Text_Layout input = {0};
    Editor edit = {.caret = 4, .anchor = 4};
    char first[] = "/tmp/a file.txt", second[] = "/tmp/caf\xc3\xa9.md";
    char *files[] = {first, second};
    FilePathList dropped = {.count = 1, .paths = files};
    set_editor_text(&buf, "Readthis");
    key = 0;
    mouse_pressed = false;
    mouse = (Vector2){10, 0};
    editor_update(&editing, &edit, field, &input, bottom, 260, true, true, &dropped);
    assert(strcmp(editor_buffer_text(field), "Readthis") == 0);
    mouse.y = input.rect.y + 2;
    editor_update(&editing, &edit, field, &input, bottom, 260, false, true, &dropped);
    assert(strcmp(editor_buffer_text(field), "Readthis") == 0);
    editor_update(&editing, &edit, field, &input, bottom, 260, true, true, &dropped);
    assert(strcmp(editor_buffer_text(field), "Read /tmp/a file.txt this") == 0 && edit.focused);
    assert(edit.caret == strlen("Read /tmp/a file.txt "));
    edit.anchor = 0;
    edit.caret = strlen(editor_buffer_text(field));
    dropped.count = 2;
    editor_update(&editing, &edit, field, &input, bottom, 260, true, true, &dropped);
    assert(strcmp(editor_buffer_text(field), "/tmp/a file.txt\n/tmp/caf\xc3\xa9.md") == 0);
    assert(input.count == 2 && edit.caret == strlen(editor_buffer_text(field)) && !queued.command);
    editor_free_layout(&input);
    aids_string_builder_free(&buf);
}

static void test_composer_actions(void) {
    manager = agent_namespaces_open(".");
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
    const char *const resets[] = {AGENT_NEW_COMMAND, AGENT_CLEAR_COMMAND, "  /new \n"};
    for (size_t i = 0; i < COUNT_OF(resets); ++i) {
        queued.command = 0;
        set_editor_text(&draft, resets[i]);
        composer_action(true, false, true, false, false);
        assert(queued.command == AGENT_RESET && queued.id == 1 && !queued.prompt);
    }
    const char *const prompts[] = {"/newer", "/clear the table", "Run /new"};
    for (size_t i = 0; i < COUNT_OF(prompts); ++i) {
        queued.command = 0;
        set_editor_text(&draft, prompts[i]);
        composer_action(true, false, true, false, false);
        assert(queued.command == AGENT_PROMPT && !strcmp(queued.prompt, prompts[i]));
    }
    const char *const side[][2] = {{" /btw  What is left?", "What is left?"}, {"/btw", ""}, {"/btw\nLine", "\nLine"}};
    for (size_t i = 0; i < COUNT_OF(side); ++i) {
        queued.command = 0;
        set_editor_text(&draft, side[i][0]);
        composer_action(true, true, true, false, false);
        assert(queued.command == AGENT_BTW && !strcmp(queued.prompt, side[i][1]) && !queued.question_id);
    }
    queued.command = 0;
    set_editor_text(&draft, "/btwice");
    composer_action(true, false, true, false, false);
    assert(queued.command == AGENT_PROMPT);
    Agent_Summary stopping = {.running = 1, .busy = AGENT_CANCELLING};
    assert(composer_can_send(&stopping, aids_string_slice_from_cstr("/btw Why?")));
    assert(!composer_can_send(&stopping, aids_string_slice_from_cstr("Why?")));
    // The button stops only a running turn, and only without a prompt.
    const Aids_String_Slice empty = {0}, text = aids_string_slice_from_cstr("Why?");
    const struct { uint32_t running, busy; bool stops; } turns[] = {
        {1, AGENT_IDLE, false}, {1, AGENT_ACTIVE, true}, {1, AGENT_REDIRECTING, true}, {1, AGENT_CANCELLING, false}, {0, AGENT_IDLE, false},
    };
    for (size_t i = 0; i < COUNT_OF(turns); ++i) {
        Agent_Summary agent = {.running = turns[i].running, .busy = turns[i].busy};
        assert(composer_stops(&agent, empty) == turns[i].stops && !composer_stops(&agent, text));
    }
    queued.command = 0;
}

static void test_conversation_reset(void) {
    Agent_Reply saved = view;
    view = (Agent_Reply){.id = 1, .count = 1, .history_end = 40, .agents = {{.id = 1, .provider = AGENT_PROVIDER_PI}}};
    Agent_Request request = {.command = AGENT_RESET, .id = 1};
    set_editor_text(&draft, AGENT_NEW_COMMAND);
    transcript_scroll.detached = true;
    // A rejected command keeps the draft and the scroll position.
    Agent_Reply reply = view;
    strcpy(reply.status, "Busy");
    accept_reply(&request, &reply, (Aids_String_Slice){0}, 0);
    assert(!strcmp(builder_text(&draft), AGENT_NEW_COMMAND) && transcript_scroll.detached && !strcmp(notice, "Busy"));
    reply = view;
    reply.ok = 1;
    reply.history_end = 0;
    accept_reply(&request, &reply, (Aids_String_Slice){0}, 0);
    assert(!*builder_text(&draft) && !transcript_scroll.detached);

    // Only a different harness on an existing agent warns, even over an older notice.
    open_editor(0, agent_summary(1));
    assert(!harness_change_warning());
    notice = "Enter a name.";
    select_harness(MODEL_HARNESS_CLAUDE);
    assert(!notice && !strcmp(harness_change_warning(), HARNESS_CHANGE_WARNING));
    select_harness(MODEL_HARNESS_PI);
    assert(!harness_change_warning());
    close_editor();
    open_editor(0, NULL);
    select_harness(MODEL_HARNESS_CLAUDE);
    assert(!harness_change_warning());
    close_editor();
    view = saved;
}

static void test_opening_prompt(void) {
    Agent_Reply saved = view;
    view = (Agent_Reply){.id = 3, .count = 1, .agents = {{.id = 3, .running = 1, .provider = AGENT_PROVIDER_COPILOT}}};
    strcpy(view.status, AGENT_STATUS_STARTING);
    Aids_String_Slice text = aids_string_slice_from_cstr("First message");
    // Send and Enter both work while the CLI starts, until one prompt is queued.
    assert(composer_can_send(selected_agent(), text) && !status_message());
    set_editor_text(&draft, "First message");
    key = KEY_ENTER;
    composer_action(composer_can_send(selected_agent(), text), false, true, false, false);
    assert(queued.command == AGENT_PROMPT && !strcmp(queued.prompt, "First message"));
    queued.command = 0;
    key = 0;
    composer_action(composer_can_send(selected_agent(), text), false, false, true, false);
    assert(queued.command == AGENT_PROMPT);
    queued.command = 0;
    Agent_Reply waiting = view;
    waiting.ok = waiting.opening_queued = 1;
    accept_reply(&(Agent_Request){.command = AGENT_PROMPT, .id = 3}, &waiting, (Aids_String_Slice){0}, 0);
    assert(!*builder_text(&draft) && !composer_can_send(selected_agent(), text));
    assert(!strcmp(status_message(), "Waiting for GitHub Copilot"));
    key = KEY_ENTER;
    composer_action(composer_can_send(selected_agent(), text), false, true, true, false);
    assert(queued.command == 0);
    key = 0;

    // Startup failure returns the prompt to an empty composer and keeps the error visible.
    Agent_Reply failed = {.id = 3, .count = 1, .agents = {{.id = 3, .provider = AGENT_PROVIDER_COPILOT}}};
    strcpy(failed.status, "CLI exited; check the terminal");
    Agent_Request get = {.command = AGENT_GET, .id = AGENT_SELECTED_ID};
    accept_reply(&get, &failed, text, 0);
    assert(!strcmp(builder_text(&draft), "First message") && !strcmp(status_message(), failed.status));
    assert(composer_can_send(selected_agent(), text));
    // Newer draft text stays after the restored prompt.
    set_editor_text(&draft, "Newer draft");
    accept_reply(&get, &failed, text, 0);
    assert(!strcmp(builder_text(&draft), "First message" UNSENT_SEPARATOR "Newer draft"));
    editor_clear_text(&editing, &draft);
    view = saved;
}

static void test_question_keys(void) {
    queued.command = 0;
    notice = NULL;
    view = (Agent_Reply){.id = 1, .count = 1, .agents = {{.id = 1, .waiting = 1}}};
    asked = (Agent_Question){.id = 7, .count = 2, .items = {{.count = 2, .multiple = 1, .freeform = 1}, {.freeform = 1}}};
    sync_question_draft();
    strcpy(view.status, AGENT_STATUS_QUESTION);
    assert(!chat_status() && !strcmp(agent_activity(selected_agent()).label, "Waiting"));
    voice.recording = true;
    assert(!strcmp(chat_status(), "Recording voice... Enter to send, Ctrl+R to stop"));
    voice_question_id = 1;  // Enter does not send an answer.
    assert(!strcmp(chat_status(), "Recording voice... Ctrl+R to stop"));
    voice_question_id = 0;
    voice.recording = false;
    const Agent_Question_Item *options = &asked.items[0];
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
    // A side question from the answer field leaves the question and the composer draft.
    question_page = 1;
    set_editor_text(&question_answers[1].text, "/btw Why?");
    set_editor_text(&draft, "Draft");
    view.agents[0].busy = AGENT_ACTIVE;
    question_action(true, false, false, false, true);
    assert(queued.command == AGENT_BTW && queued.question_id == 7 && !strcmp(queued.prompt, "Why?"));
    clear_answer(&queued);
    assert(!clears_draft(&queued) && !*builder_text(&question_answers[1].text) && !strcmp(builder_text(&draft), "Draft"));
    view.agents[0].busy = AGENT_IDLE;
    queued.command = 0;
    question_page = 0;
    question_edit.focused = false;
    editor_clear_text(&editing, &draft);
    editor_clear_text(&editing, &question_answers[1].text);
    key = KEY_ENTER;
    question_action(true, false, false, false, false);
    assert(question_page == 1 && !queued.command);
    question_action(true, false, false, false, false);
    assert(!queued.command);
    shift = true;
    Text_Layout input = {0};
    Text_Buffer question_buffer = {.grow = &question_answers[1].text};
    editor_update(&editing, &question_edit, question_buffer, &input, bottom, 200, true, true, NULL);
    assert(input.count == 2 && !strcmp(editor_buffer_text(question_buffer), "\n"));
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
    editor_clear_text(&editing, &question_answers[1].text);
    question_edit = (Editor){.focused = true};
    for (size_t i = 0; i < sizeof clipboard - 1; ++i) clipboard[i] = i % 2 ? '\n' : 'x';
    clipboard[sizeof clipboard - 1] = '\0';
    ctrl = true;
    key = KEY_V;
    editor_update(&editing, &question_edit, question_buffer, &input, bottom, 200, true, true, NULL);
    assert(strlen(editor_buffer_text(question_buffer)) == sizeof clipboard - 1);
    assert(input.count > 4096 && input.visible == PROMPT_MAX_ROWS && question_edit.top > 0);
    editor_free_layout(&input);
    ctrl = false;
    key = KEY_ESCAPE;
    question_action(true, false, false, false, false);
    assert(queued.command == AGENT_DISMISS_QUESTION && queued.question_id == 7);
    queued.command = 0;
    agent_question_free(&asked);
}

static void test_delete_reply(void) {
    view = (Agent_Reply){.id = 1, .count = 2, .agents = {{.id = 1}, {.id = 19}}};
    set_editor_text(&draft, "Keep the selected agent's draft");
    open_editor(0, agent_summary(19));
    agent_editor.confirm_delete = true;
    Agent_Request request = {.command = AGENT_DELETE, .id = 19};
    Agent_Reply reply = view;
    strcpy(reply.status, "Wait for the agent to stop before deleting it.");
    accept_reply(&request, &reply, (Aids_String_Slice){0}, 0);
    assert(agent_editor.open && agent_editor.confirm_delete && strcmp(notice, reply.status) == 0);

    reply.ok = true;
    reply.count = 1;
    accept_reply(&request, &reply, (Aids_String_Slice){0}, 0);
    assert(!agent_editor.open && view.id == 1 && !agent_summary(19));
    assert(strcmp(builder_text(&draft), "Keep the selected agent's draft") == 0);
    open_editor(0, agent_summary(1));
    assert(agent_editor.open && !agent_editor.confirm_delete);
    close_editor();
}

/* The chat keeps its own copy, because the manager frees the question after the answer. */
static void test_question_copy(void) {
    char body[3000] = {0};
    memset(body, 'q', sizeof body - 1);
    Agent_Question pending = {.id = 9, .count = 1, .items = {{.count = 1}}};
    assert(builder_set_text(&pending.items[0].text, body) && builder_set_text(&pending.items[0].options[0], body));
    view = (Agent_Reply){.id = 1, .namespace_id = 1};
    Agent_Reply reply = view;
    reply.question = &pending;
    Agent_Request get = {.command = AGENT_GET, .id = 1};
    accept_reply(&get, &reply, (Aids_String_Slice){0}, 0);
    agent_question_free(&pending);
    assert(!view.question && asked.id == 9 && asked.items[0].count == 1);
    assert(!strcmp(builder_text(&asked.items[0].text), body) && !strcmp(builder_text(&asked.items[0].options[0]), body));
    reply.question = NULL;
    accept_reply(&get, &reply, (Aids_String_Slice){0}, 0);
    assert(!asked.id && !asked.items[0].text.items.items);
    view = (Agent_Reply){0};
}

static void test_namespace_switch(void) {
    view = (Agent_Reply){.id = 1, .namespace_id = 1};
    asked = (Agent_Question){.id = 1, .count = 1};
    sync_question_draft();
    question_answers[0].choices = 1;
    set_editor_text(&draft, "Old folder draft");
    set_editor_text(&question_answers[0].text, "Old folder answer");
    Agent_Reply reply = view;
    reply.namespace_id = 2;
    reply.question = &(Agent_Question){.id = 1, .count = 1}; // IDs repeat in other folders.
    Agent_Request request = {.command = AGENT_GET, .id = 1, .namespace_id = 2};
    accept_reply(&request, &reply, (Aids_String_Slice){0}, 0);
    sync_question_draft();
    assert(!*builder_text(&draft) && !*builder_text(&question_answers[0].text));
    assert(!question_answers[0].choices && view.namespace_id == 2);
    agent_question_free(&asked);
    view = (Agent_Reply){0};
}

static void test_transcript_scroll(void) {
    Rectangle area = {10, 20, 200, 100};
    Rectangle gutter = {210, 20, 12, 100};
    Rectangle track = {214, 20, 4, 100};
    follow_transcript();
    update_transcript_scroll(area, gutter, track, 500, true);
    Rectangle thumb = chat_thumb(track, 500, transcript_scroll.offset, 400);
    assert(thumb.height == TRANSCRIPT_THUMB_MIN && thumb.y + thumb.height == 120);

    mouse = (Vector2){100, 50};
    wheel = 1;
    update_transcript_scroll(area, gutter, track, 500, true);
    assert(transcript_scroll.detached && transcript_scroll.offset == 400 - TRANSCRIPT_SCROLL_STEP);
    wheel = 0;
    update_transcript_scroll(area, gutter, track, 700, true);
    assert(transcript_scroll.offset == 400 - TRANSCRIPT_SCROLL_STEP);

    thumb = chat_thumb(track, 700, transcript_scroll.offset, 600);
    mouse = (Vector2){215, thumb.y + 4};
    mouse_pressed = mouse_down = true;
    assert(update_transcript_scroll(area, gutter, track, 700, true));
    assert(transcript_scroll.drag.active && transcript_scroll.offset == 400 - TRANSCRIPT_SCROLL_STEP);
    mouse_pressed = false;
    mouse = (Vector2){100, 0}; // Keep dragging outside the gutter.
    update_transcript_scroll(area, gutter, track, 700, true);
    assert(transcript_scroll.offset == 0 && chat_thumb(track, 700, transcript_scroll.offset, 600).y == track.y);
    mouse.y = 140;
    update_transcript_scroll(area, gutter, track, 700, true);
    assert(transcript_scroll.offset == 600 && !transcript_scroll.detached);
    mouse_down = false;
    update_transcript_scroll(area, gutter, track, 800, true);
    assert(!transcript_scroll.drag.active && transcript_scroll.offset == 700);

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

    key = 0;
    Rectangle resume = transcript_resume_button(area);
    assert(resume.width > 0 && resume.x > area.x && resume.y + resume.height < area.y + area.height);
    mouse = (Vector2){resume.x + resume.width / 2, resume.y + resume.height / 2};
    mouse_pressed = true;
    assert(!resume_transcript_on_click(resume, 700, false) && transcript_scroll.detached);
    assert(resume_transcript_on_click(resume, 700, true));
    assert(transcript_scroll.offset == 700 && !transcript_scroll.detached && !transcript_resume_button(area).width);
    mouse_pressed = false;
    update_transcript_scroll(area, gutter, track, 900, true);
    assert(transcript_scroll.offset == 800);

    set_transcript_offset(120, 800);
    Agent_Reply sent = view;
    sent.ok = true;
    accept_reply(&(Agent_Request){.command = AGENT_PROMPT}, &sent, (Aids_String_Slice){0}, 0);
    update_transcript_scroll(area, gutter, track, 1000, true);
    assert(transcript_scroll.offset == 120 && transcript_scroll.detached);
    update_transcript_scroll(area, gutter, track, 100, true);
    assert(!transcript_scroll.detached && !transcript_resume_button(area).width);
}

static bool same_color(Color a, Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static void test_agent_activity(void) {
    Agent_Summary agent = {.running = 1};
    Activity activity = agent_activity(&agent);
    assert(!strcmp(activity.label, AGENT_STATUS_IDLE) && same_color(activity.color, green_color));
    agent.background_active = 2;
    activity = agent_activity(&agent);
    assert(!strcmp(activity.label, AGENT_STATUS_WAITING) && same_color(activity.color, clanker_gruber.accent));
    agent.busy = AGENT_ACTIVE;
    assert(!strcmp(agent_activity(&agent).label, AGENT_STATUS_WORKING));
    agent.busy = AGENT_COMPACTING;
    assert(!strcmp(agent_activity(&agent).label, AGENT_STATUS_COMPACTING));
    agent.busy = AGENT_IDLE;
    agent.waiting = 1;
    assert(!strcmp(agent_activity(&agent).label, AGENT_STATUS_QUESTION));
    agent.waiting = 0;
    agent.running = 0;
    assert(!strcmp(agent_activity(&agent).label, AGENT_STATUS_STOPPED));
}

static void test_auto_compact_threshold(void) {
    open_editor(0, NULL);
    assert(strcmp(agent_editor.compact_threshold, "250K") == 0);
    close_editor();
    uint32_t value;
    assert(agent_threshold_read("", &value) && value == 0);
    assert(agent_threshold_read("0", &value) && value == 0);
    assert(agent_threshold_read(" 250K ", &value) && value == 250000);
    assert(agent_threshold_read("250000", &value) && value == 250000);
    assert(agent_threshold_read("1m", &value) && value == 1000000);
    assert(agent_threshold_read("1000M", &value) && value == AGENT_AUTO_COMPACT_MAX);
    assert(!agent_threshold_read("1001M", &value));
    assert(!agent_threshold_read("-500", &value));
    assert(!agent_threshold_read("K", &value));
    assert(!agent_threshold_read("25000000000", &value));
    assert(!agent_threshold_read("250K tokens", &value));

    char label[80];
    Agent_Summary agent = {.provider = AGENT_PROVIDER_CLAUDE, .context_used = 300000,
                           .context_capacity = 1000000, .compact_threshold = 250000};
    assert(agent_context_text(label, sizeof label, &agent) == 120);
    assert(strcmp(label, "300K / 250K (120%)") == 0);
    agent.context_capacity = 0;
    assert(agent_context_text(label, sizeof label, &agent) == 0);
    assert(strcmp(label, "n/a / 250K") == 0);
    agent.context_capacity = 1000000;
    agent.compact_threshold = 0;
    assert(agent_context_text(label, sizeof label, &agent) == 30);
    assert(strcmp(label, "300K / 1M (30%)") == 0);
    memcpy(agent.provider, AGENT_PROVIDER_PI, sizeof AGENT_PROVIDER_PI);
    agent.context_used = 1234567;
    agent.context_capacity = 1500000;
    assert(agent_context_text(label, sizeof label, &agent) == 82);
    assert(strcmp(label, "~1.23M / 1.5M (82%)") == 0);
}

static void test_agy_health(const char *state_home) {
    char executable[PATH_MAX];
    int len = snprintf(executable, sizeof executable, "%s/agy", state_home);
    assert(len > 0 && (size_t)len < sizeof executable);
    assert(symlink("/proc/self/exe", executable) == 0);
    const char *path = getenv("PATH");
    char *saved_path = path ? strdup(path) : NULL;
    assert(!path || saved_path);
    assert(setenv("PATH", state_home, 1) == 0);
    check_harnesses();
    assert(!harness_unavailable[MODEL_HARNESS_AGY]);
    assert(agent_protocol_unavailable(AGENT_PROVIDER_AGY, state_home));
    assert((saved_path ? setenv("PATH", saved_path, 1) : unsetenv("PATH")) == 0);
    free(saved_path);
}

static void test_settings_health(void) {
    ConnectionAccount account = {.status = CONNECTION_CONNECTED, .quota_count = 1,
                                 .quotas = {{.percent_used = 100, .period_seconds = 604800, .reset_unix = 1835481600}}};
    Settings_Health health = chat_settings_provider_health(&settings, AGENT_PROVIDER_CODEX, NULL, &account);
    assert(!health.issue && !health.checking);
    Rectangle box = {0, 0, 600, 0};
    int with_quota = layout_health_card("Codex", health, &account, box, 0, box, false, false, false, NULL);
    char reset[96];
    assert(chat_settings_quota_reset(reset, sizeof reset, account.quotas[0].reset_unix, (time_t)account.quotas[0].reset_unix));
    assert(!strncmp(reset, "Resets at ", sizeof "Resets at " - 1));
    ConnectionQuota window = {.period_seconds = 1000, .reset_unix = 5000};
    double elapsed = -1;
    assert(chat_settings_quota_elapsed(&window, 3999, &elapsed) && elapsed == 0);
    assert(chat_settings_quota_elapsed(&window, 4250, &elapsed) && elapsed == 0.25);
    assert(chat_settings_quota_elapsed(&window, 5000, &elapsed) && elapsed == 1);
    assert(chat_settings_quota_elapsed(&window, 9000, &elapsed) && elapsed == 1);
    assert(!chat_settings_quota_elapsed(&window, (time_t)-1, &elapsed));
    window.reset_unix = 0;
    assert(!chat_settings_quota_elapsed(&window, 4250, &elapsed));
    window = (ConnectionQuota){.reset_unix = 5000};
    assert(!chat_settings_quota_elapsed(&window, 4250, &elapsed));
    account.quota_count = 0;
    assert(with_quota - layout_health_card("Codex", health, &account, box, 0, box, false, false, false, NULL)
           == SETTINGS_GAP + SETTINGS_QUOTA_HEIGHT);
    account.status = CONNECTION_CHECKING;
    assert(chat_settings_provider_health(&settings, AGENT_PROVIDER_CODEX, NULL, &account).checking);
    account.status = CONNECTION_SIGNED_OUT;
    health = chat_settings_provider_health(&settings, AGENT_PROVIDER_CODEX, NULL, &account);
    assert(strstr(health.issue, "Sign in"));
    account.status = CONNECTION_CONNECTED;
    health = chat_settings_provider_health(&settings, AGENT_PROVIDER_CODEX, "Install Codex.", &account);
    assert(!strcmp(health.issue, "Install Codex."));

    account.quota_count = 1;
    account.quotas[0] = (ConnectionQuota){.percent_used = 100, .label = "Monthly allowance"};
    health = chat_settings_provider_health(&settings, AGENT_PROVIDER_COPILOT, NULL, &account);
    assert(!health.issue && !health.checking);
    assert(layout_health_card("GitHub Copilot", health, &account, box, 0, box, false, false, false, NULL) == with_quota);

    settings_view.open = true;
    settings_view.page = SETTINGS_HEALTH;
    settings_view.scroll = 40;
    open_dictation_settings();
    assert(settings_view.open && settings_view.page == SETTINGS_DICTATION && !settings_view.scroll);
    leave_settings_page();
    assert(settings_view.open && settings_view.page == SETTINGS_HEALTH && settings_view.scroll == 40);
    open_dictation_settings();
    close_settings();
    assert(!settings_view.open);
    settings_view.open = true;
    settings_view.page = SETTINGS_HEALTH;
    close_settings();
    assert(!settings_view.open);
    settings_view.open = true;
    leave_settings_page();
    assert(!settings_view.open);
}

static void write_model_file_bytes(const char *json, size_t length) {
    Platform_State *state = platform_state_open("clanker", NULL, "models.lock");
    assert(state);
    assert(platform_state_replace(state, MODEL_CATALOG_FILE, "models.test.tmp", json, length));
    platform_state_close(state);
}

static void write_model_file(const char *json) {
    write_model_file_bytes(json, strlen(json));
}

static void test_voice_settings_json(void) {
    Voice_Settings saved = {.url = "http://localhost/inference"};
    Voice_Settings loaded = {0};
    assert(voice_settings_save(settings.app, &saved));
    assert(voice_settings_load(settings.app, &loaded, NULL) && !strcmp(loaded.url, saved.url));

    Platform_State *state = platform_state_open("clanker", NULL, "voice.lock");
    assert(state);
    const char malformed[] = "{\"url\":\"http://localhost/changed\",\"model\":\"\",\"keyEnv\":\"\"}\0trailing";
    assert(platform_state_replace(state, "voice.json", "voice.test.tmp", malformed, sizeof malformed - 1));
    platform_state_close(state);
    assert(!voice_settings_load(settings.app, &loaded, NULL) && !strcmp(loaded.url, saved.url));
}

static void test_model_settings(void) {
    settings.models_error = model_catalog_load(settings.app, &settings.models);
    assert(!chat_settings_models_health(&settings).issue);
    assert(settings.models.lists[MODEL_HARNESS_CODEX].count == 2);
    assert(settings.models.lists[MODEL_HARNESS_PI].count == 1);
    assert(!strcmp(settings.models.lists[MODEL_HARNESS_COPILOT].items[0].id, "auto"));
    settings_view.open = true;
    settings_view.page = SETTINGS_HEALTH;
    settings_view.scroll = 20;
    open_model_settings();
    assert(settings_view.page == SETTINGS_MODELS && !settings_view.scroll);
    strcpy(settings_view.models.draft.id, "custom-codex");
    strcpy(settings_view.models.draft.label, "Custom Codex");
    save_model_change(settings_view.models.draft.id, settings_view.models.draft.label);
    assert(!settings_view.models.error && !settings_view.models.draft.id[0]);
    leave_settings_page();
    assert(settings_view.open && settings_view.page == SETTINGS_HEALTH && settings_view.scroll == 20);
    close_settings();

    open_editor(0, NULL);
    agent_editor.harness = MODEL_HARNESS_CODEX;
    assert(model_count() == 3 && !strcmp(model_option(2).id, "custom-codex"));
    assert(!strcmp(model_option(2).label, "Custom Codex"));
    select_harness(MODEL_HARNESS_COPILOT);
    assert(!strcmp(model_option(0).id, "auto"));
    assert(!strcmp(agent_harnesses[MODEL_HARNESS_COPILOT].levels[agent_editor.thinking], AGENT_THINKING_DEFAULT));
    assert(!model_catalog_change(settings.app, &settings.models, MODEL_HARNESS_AGY, "custom-agy", ""));
    assert(model_catalog_change(settings.app, &settings.models, MODEL_HARNESS_AGY, "custom-agy", "Duplicate"));
    assert(model_catalog_change(settings.app, &settings.models, MODEL_HARNESS_PI, "missing-provider", ""));
    agent_editor.harness = MODEL_HARNESS_AGY;
    assert(model_count() == 2 && !strcmp(model_option(1).label, "custom-agy"));
    close_editor();

    open_model_settings();
    save_model_change("custom-codex", NULL);
    assert(!settings_view.models.error);
    close_settings();
    Agent_Summary saved = {.id = 33, .model = "custom-codex", .provider = AGENT_PROVIDER_CODEX,
                           .thinking = AGENT_THINKING_MEDIUM};
    open_editor(0, &saved);
    assert(model_count() == 3 && !strcmp(model_option(agent_editor.model).id, saved.model));
    close_editor();

    write_model_file("{\"claude\":[{\"id\":\"custom-claude\"}]}");
    open_editor(0, NULL);
    agent_editor.harness = MODEL_HARNESS_CLAUDE;
    assert(!settings.models_error && model_count() == 1 && !strcmp(model_option(0).id, "custom-claude"));
    agent_editor.harness = MODEL_HARNESS_CODEX;
    assert(!model_count());
    close_editor();

    write_model_file("{\"codex\":[{\"id\":\"bad id\"}]}");
    settings.models_error = model_catalog_load(settings.app, &settings.models);
    assert(chat_settings_models_health(&settings).issue && strstr(chat_settings_models_health(&settings).issue, MODEL_CATALOG_FILE));
    assert(!chat_settings_models_health(&settings).checking);
    assert(!settings.models.lists[MODEL_HARNESS_CODEX].count);
    assert(model_catalog_change(settings.app, &settings.models, MODEL_HARNESS_CODEX, "valid-model", ""));
    assert(model_catalog_load(settings.app, &settings.models));
    const char malformed[] = "{}\0trailing";
    write_model_file_bytes(malformed, sizeof malformed - 1);
    assert(model_catalog_load(settings.app, &settings.models));
    write_model_file("{} \r\n\t");
    settings.models_error = model_catalog_load(settings.app, &settings.models);
    assert(!chat_settings_models_health(&settings).issue);
    connections_destroy(&settings.accounts);
}

static void write_clanker_setting(const char *file, const char *json) {
    Platform_State *state = platform_state_open(AGENT_STATE_DIRECTORY, NULL, NULL);
    assert(state);
    assert(platform_state_replace(state, file, "settings.test.tmp", json, strlen(json)));
    platform_state_close(state);
}

static void assert_office_setting_absent(const char *file) {
    Platform_State *state = platform_state_open(AGENT_OFFICE_STATE_DIRECTORY, NULL, NULL);
    assert(state);
    char *text;
    size_t size;
    assert(platform_state_read(state, file, &text, &size, 1024) && !text);
    platform_state_close(state);
}

static void test_office_settings_seed(const char *base) {
    const char *office = AGENT_OFFICE_STATE_DIRECTORY, *voice_file = "voice.json";
    const char *default_url = "http://127.0.0.1:10301/inference";
    const char *imported_model = "{\"codex\":[{\"id\":\"copy-model\",\"label\":\"Copied\"}]}";
    const char *changed_model = "{\"codex\":[{\"id\":\"new-source-model\"}]}";
    const char *imported_voice = "{\"url\":\"http://localhost/source\",\"model\":\"first\",\"keyEnv\":\"TEST_KEY\"}";
    const char *changed_voice = "{\"url\":\"http://localhost/new-source\",\"model\":\"second\",\"keyEnv\":\"\"}";
    char clean[PATH_MAX], copy[PATH_MAX];
    assert(snprintf(clean, sizeof clean, "%s/office-defaults-XXXXXX", base) < (int)sizeof clean);
    assert(snprintf(copy, sizeof copy, "%s/office-import-XXXXXX", base) < (int)sizeof copy);
    assert(mkdtemp(clean) && mkdtemp(copy));

    Voice_Settings voice = {0};
    const char *warning;
    Model_Catalog models = {0};
    assert(setenv("XDG_STATE_HOME", clean, 1) == 0);
    assert(!model_catalog_load(office, &models) && models.lists[MODEL_HARNESS_CODEX].count == 2);
    assert(voice_settings_load(office, &voice, &warning) && !warning && !strcmp(voice.url, default_url));
    write_clanker_setting(voice_file, imported_voice);
    write_clanker_setting(MODEL_CATALOG_FILE, imported_model);
    assert(!model_catalog_load(office, &models) && models.lists[MODEL_HARNESS_CODEX].count == 2);
    assert(voice_settings_load(office, &voice, &warning) && !warning && !strcmp(voice.url, default_url));

    assert(setenv("XDG_STATE_HOME", copy, 1) == 0);
    write_clanker_setting(voice_file, "{");
    write_clanker_setting(MODEL_CATALOG_FILE, "{");
    assert(model_catalog_load(office, &models) && models.lists[MODEL_HARNESS_CODEX].count == 2);
    assert(voice_settings_load(office, &voice, &warning) && warning && !strcmp(voice.url, default_url));
    assert_office_setting_absent(voice_file);
    assert_office_setting_absent(MODEL_CATALOG_FILE);

    // Repair just the model catalog. Dictation must still be able to import later.
    write_clanker_setting(MODEL_CATALOG_FILE, imported_model);
    assert(!model_catalog_load(office, &models));
    assert(models.lists[MODEL_HARNESS_CODEX].count == 1);
    assert(!strcmp(models.lists[MODEL_HARNESS_CODEX].items[0].id, "copy-model"));
    assert(!strcmp(models.lists[MODEL_HARNESS_CODEX].items[0].label, "Copied"));
    assert_office_setting_absent(voice_file);
    write_clanker_setting(voice_file, imported_voice);
    assert(voice_settings_load(office, &voice, &warning) && !warning);
    assert(!strcmp(voice.url, "http://localhost/source") && !strcmp(voice.model, "first") &&
           !strcmp(voice.key_env, "TEST_KEY"));

    write_clanker_setting(voice_file, changed_voice);
    write_clanker_setting(MODEL_CATALOG_FILE, changed_model);
    assert(voice_settings_load(office, &voice, &warning) && !warning && !strcmp(voice.url, "http://localhost/source"));
    assert(!model_catalog_load(office, &models));
    assert(!strcmp(models.lists[MODEL_HARNESS_CODEX].items[0].id, "copy-model"));
    assert(!model_catalog_change(office, &models, MODEL_HARNESS_CODEX, "copy-model", NULL));
    voice.url[0] = 0;
    assert(voice_settings_save(office, &voice));
    assert(voice_settings_load(office, &voice, &warning) && !warning && !voice.url[0]);
    assert(!model_catalog_load(office, &models) && !models.lists[MODEL_HARNESS_CODEX].count);
    assert(voice_settings_load(AGENT_STATE_DIRECTORY, &voice, &warning) && !warning &&
           !strcmp(voice.url, "http://localhost/new-source"));
    assert(!model_catalog_load(AGENT_STATE_DIRECTORY, &models));
    assert(!strcmp(models.lists[MODEL_HARNESS_CODEX].items[0].id, "new-source-model"));
    assert(setenv("XDG_STATE_HOME", base, 1) == 0);
}

static void test_provider_errors(void) {
    const char truncated[] = "429: {\"message\":\"Provider returned error\",\"metadata\":{\"raw\":\"private detail";
    Provider_Error rate = describe_provider_error(truncated);
    assert(rate.code == 429 && !strcmp(rate.summary, "Rate limited."));
    assert(!strcmp(rate.hint, "Try again shortly.") && strstr(rate.cause, "temporarily"));
    assert(describe_provider_error("Could not resume pi session: 429: {\"metadata\":").code == 429);
    assert(describe_provider_error("{\"code\":503,\"message\":\"private detail\"}").code == 503);
    char status[] = "{\"code\":503}";
    assert(cached_provider_error(status).code == 503);
    assert(cached_provider_error(status).code == 503);
    status[8] = '4';
    assert(cached_provider_error(status).code == 403);
    Provider_Error unknown = describe_provider_error("{\"message\":\"private detail\"}");
    assert(!unknown.code && !strcmp(unknown.summary, "Provider request failed."));
    assert(!strcmp(describe_provider_error("HTTP 403 Forbidden").summary, "Access denied."));
    assert(!describe_provider_error(AGENT_STATUS_READY).summary);
    assert(!describe_provider_error("Install Pi and put pi on PATH.").summary);

    Agent_Reply previous = view;
    Agent_Reply reply = {.id = 32, .namespace_id = 1};
    view.id = reply.id;
    view.namespace_id = reply.namespace_id;
    strcpy(view.status, truncated);
    strcpy(reply.status, "HTTP 503");
    provider_error_expanded = true;
    Agent_Request get = {.command = AGENT_GET, .id = AGENT_SELECTED_ID};
    accept_reply(&get, &reply, (Aids_String_Slice){0}, 0);
    assert(!provider_error_expanded);
    provider_error_expanded = true;
    accept_reply(&get, &reply, (Aids_String_Slice){0}, 0);
    assert(provider_error_expanded);
    ++reply.id;
    accept_reply(&get, &reply, (Aids_String_Slice){0}, 0);
    assert(!provider_error_expanded);
    view = previous;
}

static void test_folder_paths(void) {
    assert(!strcmp(folder_name("/"), "/"));
    assert(!strcmp(folder_name("/home/work/project"), "project"));
    assert(!strcmp(folder_name("/home/work/project\\name"), "project\\name"));
    assert(platform_path_parent_length("/", sizeof "/" - 1) == 0);
    assert(platform_path_parent_length("/project", sizeof "/project" - 1) == 1);
    assert(platform_path_parent_length("/work/project/", sizeof "/work/project/" - 1) == sizeof "/work" - 1);
}

static bool has_glyph(const Aids_Array *cells, int cp, unsigned style) {
    const Markdown_Glyph *glyphs = (const Markdown_Glyph *)cells->items;
    for (size_t i = 0; i < cells->count; ++i) {
        if (glyphs[i].codepoint == cp && (glyphs[i].style & style) == style) return true;
    }
    return false;
}

static void test_markdown(void) {
    Aids_Array cells = {.item_size = sizeof(Markdown_Glyph)};
    const char sample[] = "# Heading\n\n**bold** and *em* with ~~strike~~, `x`, [link](https://site.test), &amp;.\n\n"
                          "> Quote\n\n3. first\n4. second\n\n- [x] done\n- [ ] open\n\n"
                          "```sh\n  *raw*\n\n  echo\n```\n\n| Fruit | Count |\n| --- | ---: |\n| Pear | 9 |";
    Aids_String_Slice text = aids_string_slice_from_cstr(sample);
    int wide = chat_markdown_layout(text, 64, &cells);
    assert(wide > 10);
    assert(has_glyph(&cells, 'H', MARKDOWN_HEADING | MARKDOWN_STRONG));
    assert(has_glyph(&cells, 'b', MARKDOWN_STRONG));
    assert(has_glyph(&cells, 'e', MARKDOWN_EM));
    assert(has_glyph(&cells, 's', MARKDOWN_STRIKE));
    assert(has_glyph(&cells, 'x', MARKDOWN_CODE));
    assert(has_glyph(&cells, 'l', MARKDOWN_LINK));
    assert(has_glyph(&cells, '&', 0));
    assert(!has_glyph(&cells, '#', 0) && !has_glyph(&cells, '`', 0) && !has_glyph(&cells, '/', 0));
    assert(has_glyph(&cells, '[', MARKDOWN_DIM) && has_glyph(&cells, 'x', MARKDOWN_DIM));
    assert(has_glyph(&cells, '3', MARKDOWN_DIM) && has_glyph(&cells, '4', MARKDOWN_DIM));
    assert(has_glyph(&cells, '*', MARKDOWN_CODE));
    assert(has_glyph(&cells, 'F', MARKDOWN_STRONG) && has_glyph(&cells, 'C', MARKDOWN_STRONG));
    const Markdown_Glyph *glyphs = (const Markdown_Glyph *)cells.items;
    int last_row = -1, code_rows = 0, fruit_row = -1, count_row = -2;
    for (size_t i = 0; i < cells.count; ++i) {
        Markdown_Glyph g = glyphs[i];
        assert(g.row >= last_row && g.row < wide && g.column >= 0 && g.column < 64);
        last_row = g.row;
        if (g.style & MARKDOWN_CODE_ROW) ++code_rows;
        if (g.codepoint == 'F') fruit_row = g.row;
        if (g.codepoint == 'C') count_row = g.row;
    }
    assert(code_rows == 3 && fruit_row == count_row);
    cells.count = 0;
    int narrow = chat_markdown_layout(text, 8, &cells);
    assert(narrow > wide);
    glyphs = (const Markdown_Glyph *)cells.items;
    for (size_t i = 0; i < cells.count; ++i) assert(glyphs[i].column >= 0 && glyphs[i].column < 8);
    cells.count = 0;
    assert(chat_markdown_layout(aids_string_slice_from_cstr("![alt](https://site.test) <span>"), 80, &cells) == 1);
    assert(has_glyph(&cells, 'a', MARKDOWN_DIM) && has_glyph(&cells, '<', 0));
    assert(!has_glyph(&cells, '/', 0));
    cells.count = 0;
    assert(chat_markdown_layout(aids_string_slice_from_cstr("one two three"), 7, &cells) == 2);
    aids_array_free(&cells);
}

static void expect_tool_report(const char *json, Tool_Icon icon, bool failed, const char *meta,
                               size_t added, size_t removed, const char *expected) {
    Aids_String_Builder rendered = {.items.item_size = 1};
    Tool_Display display;
    assert(chat_tool_display(aids_string_slice_from_cstr(json), icon, failed, &display, &rendered));
    assert(strcmp(display.meta, meta) == 0);
    assert(display.added == added && display.removed == removed && display.diff == (added || removed));
    assert(rendered.items.count == strlen(expected));
    assert(!rendered.items.count || memcmp(rendered.items.items, expected, rendered.items.count) == 0);
    aids_string_builder_free(&rendered);
}

static void test_tool_reports(void) {
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"pi\",\"output\":{\"details\":{\"diff\":\"-2 old\\n+2 new\\n+3 next\"}}}",
                       TOOL_EDIT, false, "", 2, 1, "-2 old\n+2 new\n+3 next");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"claude\",\"extra\":{\"structuredPatch\":[{"
                       "\"oldStart\":5,\"oldLines\":1,\"newStart\":5,\"newLines\":2,\"lines\":[\"-a\",\"+b\",\"+c\"]}]}}",
                       TOOL_EDIT, false, "", 2, 1, "@@ -5,1 +5,2 @@\n-a\n+b\n+c\n");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"agy\",\"extra\":[{\"type\":\"diff\",\"path\":\"a.c\","
                       "\"oldText\":\"common\\nold\\ntail\\n\",\"newText\":\"common\\nnew\\ntail\\n\"}]}",
                       TOOL_EDIT, false, "", 1, 1, "--- a.c\n+++ a.c\n@@ -2,1 +2,1 @@\n-old\n+new\n");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"agy\",\"output\":{},\"extra\":[{\"type\":\"diff\",\"path\":\"new.py\","
                       "\"newText\":\"one\\ntwo\\n\"}]}",
                       TOOL_WRITE, false, "", 2, 0, "--- new.py\n+++ new.py\n@@ -0,0 +1,2 @@\n+one\n+two\n");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"extra\":{\"oldText\":\"old1\\nkeep\\nold2\\n\",\"newText\":\"new1\\nkeep\\nnew2\\n\"}}",
                       TOOL_EDIT, false, "", 2, 2, "@@ -1,3 +1,3 @@\n-old1\n+new1\n keep\n-old2\n+new2\n");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"pi\",\"output\":{\"structuredContent\":{\"exit_code\":0,"
                       "\"wall_time_seconds\":1.2,\"output\":\"done\"}}}", TOOL_SHELL, false, "1.20s", 0, 0, "done");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"pi\",\"durationMs\":1200,\"output\":{\"content\":[{\"type\":\"text\","
                       "\"text\":\"oops\\nCommand exited with code 2\"}]}}",
                       TOOL_SHELL, true, "exit 2  1.20s", 0, 0, "oops\nCommand exited with code 2");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"claude\",\"elapsedMs\":410,\"extra\":{\"stdout\":\"hi\",\"stderr\":\"oops\",\"exitCode\":1}}",
                       TOOL_SHELL, true, "exit 1  ~0.41s", 0, 0, "hi\n\nStderr:\noops");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"agy\",\"extra\":[{\"type\":\"content\",\"content\":{\"type\":\"text\",\"text\":\"hello\"}}]}",
                       TOOL_SHELL, false, "", 0, 0, "hello");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"claude\",\"extra\":{\"file\":{\"startLine\":20,\"numLines\":2,\"content\":\"a\\nb\"}}}",
                       TOOL_READ, false, "L20-21", 0, 0, "a\nb");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"pi\",\"input\":{\"offset\":12},\"output\":{\"content\":[{\"type\":\"text\",\"text\":\"a\\nb\\n\"}]}}",
                       TOOL_READ, false, "L12-13", 0, 0, "a\nb\n");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"agy\",\"output\":{\"matchCount\":3,\"content\":\"matches\"}}",
                       TOOL_SEARCH, false, "3 matches", 0, 0, "matches");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"provider\":\"pi\",\"output\":{\"content\":[{\"type\":\"text\","
                       "\"text\":\"a.c-3- context\\na.c:4: match\\na.c:7: match\"}]}}",
                       TOOL_SEARCH, false, "2 matches", 0, 0, "a.c-3- context\na.c:4: match\na.c:7: match");
    expect_tool_report(TOOL_REPORT_PREFIX "{\"input\":{\"oldText\":\"a\",\"newText\":\"b\"},\"output\":\"Changed\"}",
                       TOOL_EDIT, false, "", 0, 0, "Changed");
}

#define GROUP_INTRO AGENT_TRANSCRIPT_ASSISTANT "Before tools"
#define GROUP_FIRST AGENT_TRANSCRIPT_TOOL "1 Read" AGENT_TOOL_DONE_LABEL "\np.c\n" \
    TOOL_REPORT_PREFIX "{\"durationMs\":1250,\"output\":\"Contents\"}"
#define GROUP_SECOND AGENT_TRANSCRIPT_TOOL "2 Write" AGENT_TOOL_DONE_LABEL "\nnew.c\n" \
    TOOL_REPORT_PREFIX "{\"elapsedMs\":250,\"output\":\"Done\"}"
#define GROUP_FAILURE AGENT_TRANSCRIPT_TOOL "3 bash" AGENT_TOOL_FAILED_LABEL "\nmake\n"

static void test_compact_tool_group(void) {
    const char first[] = GROUP_INTRO GROUP_FIRST;
    const char queued_calls[] = GROUP_INTRO GROUP_FIRST GROUP_SECOND AGENT_TRANSCRIPT_QUEUED "Pending";
    const char finished[] = GROUP_INTRO GROUP_FIRST GROUP_SECOND AGENT_TRANSCRIPT_ASSISTANT "Between tools"
        GROUP_FAILURE AGENT_TRANSCRIPT_TOOL "4 bash" AGENT_TOOL_UNFINISHED_LABEL "\nmake again\n"
        AGENT_TRANSCRIPT_ASSISTANT "Interrupted after errors"
        AGENT_TRANSCRIPT_TOOL "5 bash" AGENT_TOOL_UNFINISHED_LABEL "\nsleep 1\n";
    view.history_end = sizeof GROUP_INTRO - 1;
    view.live_size = sizeof first - 1 - view.history_end;
    chat_width = 300;
    transcript_dirty_at = 0;
    assert(measure_transcript(first, 0, 200));
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    assert(transcript_rows.count == 2 && rows[0].kind == TRANSCRIPT_TEXT && rows[1].kind == TRANSCRIPT_GROUP);
    assert(rows[1].group.count == 1 && rows[1].group.state == AGENT_TOOL_RUNNING && !rows[1].group.expanded);
    int height = rows[1].height;
    assert(height == ui(TOOL_ROW_HEIGHT) && !transcript_tool_text.items.count);

    view.live_size = sizeof queued_calls - 1 - view.history_end;
    transcript_dirty_at = sizeof first - 1;
    assert(measure_transcript(queued_calls, 0, 200));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(transcript_rows.count == 3 && rows[2].kind == TRANSCRIPT_TEXT);
    assert(rows[1].group.count == 2 && rows[1].group.state == AGENT_TOOL_RUNNING && rows[1].height == height);
    const char *latest = queued_calls + rows[1].group.latest;
    Chat_Message call = chat_next_message(&latest);
    assert(call.tool_serial == 2 && call.tool_state == AGENT_TOOL_COMPLETE);

    toggle_group(rows[1].group.serial, rows[1].byte);
    assert(measure_transcript(queued_calls, 0, 200));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(transcript_rows.count == 5 && rows[1].group.expanded);
    assert(rows[2].kind == TRANSCRIPT_TOOL && rows[3].kind == TRANSCRIPT_TOOL && rows[3].call.header == 1);
    assert(rows[2].tool_len == strlen("Contents") && rows[3].tool_len == strlen("Done"));
    assert(rows[4].y == rows[3].y + rows[3].height + ui(BUBBLE_GAP));

    view.live_size = sizeof finished - 1 - view.history_end;
    // Invalidate only the second child. The whole group header must be rebuilt.
    transcript_dirty_at = rows[3].end;
    assert(measure_transcript(finished, 0, 200));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(transcript_rows.count == 8 && rows[1].group.expanded);
    assert(rows[1].group.state == AGENT_TOOL_COMPLETE && rows[1].group.timed == 2 && rows[1].group.observed);
    assert(rows[1].group.seconds == 1.5);
    assert(rows[5].kind == TRANSCRIPT_GROUP && rows[5].group.state == AGENT_TOOL_FAILED && rows[5].group.count == 2);
    assert(rows[7].kind == TRANSCRIPT_GROUP && rows[7].group.state == AGENT_TOOL_RUNNING);

    transcript_dirty_at = view.history_end;
    view.history_end = sizeof finished - 1;
    view.live_size = 0;
    assert(measure_transcript(finished, 0, 200));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[7].group.state == AGENT_TOOL_UNFINISHED && !rows[7].group.timed);
    assert(rows[1].group.expanded);
    toggle_group(rows[1].group.serial, rows[1].byte);
    assert(measure_transcript(finished, 0, 200));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(transcript_rows.count == 6 && !rows[1].group.expanded);
    view.history_end = 0;
    aids_array_free(&transcript_glyphs);
    trim_transcript_rows(0);
    aids_array_free(&transcript_rows);
}

#undef GROUP_FAILURE
#undef GROUP_SECOND
#undef GROUP_FIRST
#undef GROUP_INTRO

static void test_markdown_transcript(void) {
    const char first[] = AGENT_TRANSCRIPT_USER "**Copy this**" AGENT_TRANSCRIPT_ASSISTANT "streaming";
    const char next[] = AGENT_TRANSCRIPT_USER "**Copy this**" AGENT_TRANSCRIPT_ASSISTANT "streaming `code`";
    chat_width = 300;
    transcript_dirty_at = 0;
    assert(measure_transcript(first, 0, 200));
    assert(transcript_rows.count == 2 && !has_glyph(&transcript_glyphs, 'c', MARKDOWN_CODE));
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    int assistant_y = rows[1].y;
    transcript_dirty_at = sizeof first - 1;
    assert(measure_transcript(next, 0, 200));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(transcript_rows.count == 2 && rows[1].y == assistant_y);
    assert(has_glyph(&transcript_glyphs, 'c', MARKDOWN_CODE));
    const char *p = next;
    Chat_Message message = chat_next_message(&p);
    Rectangle button = message_copy_button(20);
    assert(button.x > bubble_text_right());
    mouse = (Vector2){button.x + 2, button.y + 2};
    mouse_pressed = true;
    assert(message_copy_input(message.text, 0, button, 0, 200));
    assert(strcmp(clipboard, "**Copy this**") == 0);
    assert(message_copy_confirmed(0) && !message_copy_confirmed(rows[1].byte));
    clock_time = MESSAGE_COPY_FEEDBACK_SECONDS;
    assert(!message_copy_confirmed(0));
    clock_time = 0;
    copied_message.until = 0;
    mouse_pressed = false;
    aids_array_free(&transcript_glyphs);
    trim_transcript_rows(0);
    aids_array_free(&transcript_rows);
}

static void test_message_selection(void) {
    const char message[] = AGENT_TRANSCRIPT_ASSISTANT "Try **caf\xc3\xa9** &amp; tea.";
    chat_margin = 18;
    chat_width = 300;
    transcript_scroll.offset = 0;
    transcript_dirty_at = 0;
    assert(measure_transcript(message, 0, 200));
    const Transcript_Row *row = (const Transcript_Row *)transcript_rows.items;
    Rectangle area = {chat_margin, 0, chat_width, 200};
    Rectangle box = message_text_box(row, row->y);

    mouse = (Vector2){box.x + 10 * editing.cell_width, box.y + 5};
    mouse_down = mouse_pressed = true;
    update_message_selection(area, true, false);
    assert(message_selection.dragging && message_selection.anchor == 10);
    mouse = (Vector2){box.x + 4 * editing.cell_width, box.y + 5};
    mouse_down = mouse_pressed = false;
    update_message_selection(area, true, false);
    assert(!message_selection.dragging && message_selection.caret == 4);
    ctrl = true;
    key = KEY_C;
    update_message_selection(area, true, false);
    assert(strcmp(clipboard, "caf\xc3\xa9 &") == 0);

    frame(KEY_V, true, false, true);
    assert(strstr(text, "caf\xc3\xa9 &"));
    mouse_pressed = true;
    mouse = (Vector2){0, 0};
    update_message_selection(area, true, false);
    assert(!selected_message());
    mouse_pressed = ctrl = false;
    key = 0;
    aids_array_free(&transcript_glyphs);
    trim_transcript_rows(0);
    aids_array_free(&transcript_rows);

    Aids_Array glyphs = {.item_size = sizeof(Markdown_Glyph)};
    Aids_String_Builder selected = {.items.item_size = 1};
    assert(chat_markdown_layout(aids_string_slice_from_cstr("hello world  \nagain"), 6, &glyphs) == 3);
    assert(chat_markdown_selection((const Markdown_Glyph *)glyphs.items, glyphs.count, &selected));
    assert(aids_string_builder_appendc(&selected, 0) == AIDS_OK);
    assert(strcmp(builder_text(&selected), "hello world\nagain") == 0);
    aids_array_free(&glyphs);
    aids_string_builder_free(&selected);
}

static void test_peer_transcript(void) {
    const char text[] =
        AGENT_TRANSCRIPT_PEER "Clanker message #4\nLegacy envelope"
        AGENT_TRANSCRIPT_PEER_IN "5 1\n{\"sender\":\"Worker\",\"recipient\":\"Clanker\",\"text\":\"**Ready**\\nDetails\"}"
        AGENT_TRANSCRIPT_TOOL "6 bash [Done]\nmake test\n"
        AGENT_TRANSCRIPT_PEER_OUT "7 0\n{\"sender\":\"Clanker\",\"recipient\":\"Worker\",\"text\":\"Please check\"}";
    transcript_dirty_at = 0;
    chat_width = 300;
    view.live_size = 0;
    tool_override = 0;
    all_tools_open = false;
    const char *cursor = text;
    Chat_Message legacy = chat_next_message(&cursor);
    assert(!legacy.peer && !legacy.tool_serial && strstr((const char *)legacy.text.str, "Legacy envelope"));
    size_t incoming_byte = (size_t)(cursor - text);
    Chat_Message incoming = chat_next_message(&cursor);
    assert(incoming.peer && !incoming.peer_out && incoming.tool_state == AGENT_TOOL_COMPLETE);
    struct json_object *payload = parse_transcript_payload(incoming.text);
    Peer_Display peer = peer_display(payload);
    assert(!strcmp(peer.from, "Worker") && !strcmp(peer.to, "Clanker"));
    assert(peer.body.len == strlen("**Ready**\nDetails"));
    Rectangle button = message_copy_button(20);
    mouse = (Vector2){button.x + 2, button.y + 2};
    mouse_pressed = true;
    assert(message_copy_input(peer.body, incoming_byte, button, 0, 200));
    assert(!strcmp(clipboard, "**Ready**\nDetails"));
    mouse_pressed = false;
    copied_message.until = 0;
    json_object_put(payload);
    assert(chat_next_message(&cursor).tool_serial == 6);
    size_t outgoing_byte = (size_t)(cursor - text);
    Chat_Message outgoing = chat_next_message(&cursor);
    assert(outgoing.peer_out && outgoing.tool_serial == 7 && outgoing.tool_state == AGENT_TOOL_RUNNING);
    assert(chat_tool_icon(aids_string_slice_from_cstr("mcp__clanker__list_agents")) == TOOL_MCP);
    assert(chat_tool_icon(aids_string_slice_from_cstr("attach_files")) == TOOL_MCP);

    // Each message is an open card of its own. The tool call between them stays a group.
    assert(measure_transcript(text, 0, 300) && transcript_rows.count == 4);
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[1].kind == TRANSCRIPT_PEER && rows[2].kind == TRANSCRIPT_GROUP && rows[3].kind == TRANSCRIPT_PEER);
    assert(rows[2].group.count == 1 && rows[2].group.state == AGENT_TOOL_COMPLETE && rows[3].byte == outgoing_byte);
    assert(!strcmp(peer_display(rows[1].payload).from, "Worker") && !strcmp(peer_display(rows[3].payload).to, "Worker"));
    int chrome = ui(TOOL_ROW_HEIGHT) + 2 * ui(BUBBLE_PADDING) + ui(BUBBLE_GAP), height = rows[1].height;
    assert(rows[1].markdown_rows > 0 && height == chrome + rows[1].markdown_rows * editing.line_height);
    assert(rows[2].y == rows[1].y + height && rows[3].y == rows[2].y + rows[2].height + ui(BUBBLE_GAP));
    assert(has_glyph(&transcript_glyphs, 'R', MARKDOWN_STRONG));
    // A new layout of only the last card gives the same place.
    int last = rows[3].y;
    transcript_dirty_at = outgoing_byte + 1;
    assert(measure_transcript(text, 0, 300) && transcript_rows.count == 4);
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[3].y == last);
    // The text can be selected, as in other messages.
    Rectangle area = {chat_margin, 0, chat_width, 600}, box = message_text_box(&rows[1], rows[1].y);
    assert(box.y == rows[1].y + ui(TOOL_ROW_HEIGHT) + ui(BUBBLE_PADDING));
    transcript_scroll.offset = 0;
    mouse = (Vector2){box.x, box.y + 1};
    mouse_down = mouse_pressed = true;
    update_message_selection(area, true, false);
    mouse = (Vector2){box.x + 5 * editing.cell_width, box.y + 1};
    mouse_pressed = false;
    update_message_selection(area, true, false);
    assert(message_selection.byte == incoming_byte);
    copy_message_selection(selected_message());
    assert(!strcmp(clipboard, "Ready"));
    mouse_down = false;
    message_selection = (Message_Selection){0};
    // Ctrl+O and an open tool group do not change the cards.
    all_tools_open = true;
    transcript_dirty_at = 0;
    assert(measure_transcript(text, 0, 300) && transcript_rows.count == 5);
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[1].height == height && rows[3].kind == TRANSCRIPT_TOOL && rows[4].kind == TRANSCRIPT_PEER);
    all_tools_open = false;
    group_overrides.count = 0;
    aids_array_free(&transcript_glyphs);
    trim_transcript_rows(0);
    aids_array_free(&transcript_rows);
}

static void test_btw_transcript(void) {
    const char text[] =
        AGENT_TRANSCRIPT_TOOL "1 bash [Done]\nmake\n"
        AGENT_TRANSCRIPT_BTW "2 1\n{\"question\":\"What is left?\",\"answer\":\"**Tests**\"}"
        AGENT_TRANSCRIPT_TOOL "3 bash [Done]\nmake\n"
        AGENT_TRANSCRIPT_BTW "4 0\n{\"question\":\"Why?\"}";
    transcript_dirty_at = 0;
    chat_width = 300;
    view.live_size = 0;
    tool_override = 0;
    all_tools_open = false;
    // A side question is its own row, not a tool call.
    assert(measure_transcript(text, 0, 300) && transcript_rows.count == 4);
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[0].kind == TRANSCRIPT_GROUP && rows[0].group.count == 1 && rows[2].group.count == 1);
    assert(rows[1].kind == TRANSCRIPT_BTW && rows[1].height == ui(TOOL_ROW_HEIGHT) && !rows[1].markdown_rows);
    const char *cursor = text + rows[3].byte;
    Chat_Message running = chat_next_message(&cursor);
    assert(running.btw && !running.peer && running.tool_serial == 4 && running.tool_state == AGENT_TOOL_RUNNING);
    toggle_tool_details(2);
    assert(measure_transcript(text, 0, 300) && transcript_rows.count == 4);
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[1].markdown_rows > 1 && rows[1].height > ui(TOOL_ROW_HEIGHT) && !rows[3].markdown_rows);
    assert(rows[2].y == rows[1].y + rows[1].height && has_glyph(&transcript_glyphs, 'T', MARKDOWN_STRONG));
    tool_override = 0;
    aids_array_free(&transcript_glyphs);
    trim_transcript_rows(0);
    aids_array_free(&transcript_rows);
}

static void test_file_transcript(void) {
    const char text[] =
        AGENT_TRANSCRIPT_ASSISTANT "Two files"
        AGENT_TRANSCRIPT_TOOL "1 Read [Done]\nsource.c\n"
        AGENT_TRANSCRIPT_ATTACH "[\"/tmp/source.c\",\"/tmp/notes.md\"]"
        AGENT_TRANSCRIPT_TOOL "2 Write [Done]\nnotes.md\n"
        AGENT_TRANSCRIPT_PREVIEW "[\"/tmp/notes.md\",\"relative.txt\"]"
        AGENT_TRANSCRIPT_ASSISTANT "Ready";
    transcript_dirty_at = 0;
    chat_width = 180;
    assert(measure_transcript(text, 0, 300));
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    assert(transcript_rows.count == 6);
    assert(rows[1].kind == TRANSCRIPT_GROUP && rows[1].group.count == 1);
    assert(rows[2].kind == TRANSCRIPT_FILES);
    assert(rows[3].kind == TRANSCRIPT_GROUP && rows[3].group.count == 1);
    assert(rows[4].kind == TRANSCRIPT_FILES && rows[4].height > ui(FILE_CHIP_HEIGHT));
    struct json_object *cached = json_object_get(rows[2].payload);
    assert(!strcmp(file_reference(cached, 0), "/tmp/source.c"));
    assert(!file_reference(rows[4].payload, 1));
    transcript_dirty_at = rows[4].byte;
    assert(measure_transcript(text, 0, 300));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[2].payload == cached);
    size_t attach = rows[2].byte;
    int collapsed = rows[2].height;
    assert(!file_row_state(attach, false));
    assert(toggle_file_chip(attach, 0)->selected == 0);
    assert(measure_transcript(text, 0, 300));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[2].payload != cached);
    json_object_put(cached);
    int expanded = rows[2].height;
    assert(expanded > collapsed);
    assert(toggle_file_chip(attach, 1)->selected == 1);
    assert(measure_transcript(text, 0, 300));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[2].height == expanded);
    assert(toggle_file_chip(attach, 1)->selected == -1);
    assert(measure_transcript(text, 0, 300));
    rows = (const Transcript_Row *)transcript_rows.items;
    assert(rows[2].height == collapsed);
    file_states.count = 0;
    aids_array_free(&transcript_glyphs);
    trim_transcript_rows(0);
    aids_array_free(&transcript_rows);
}

static Chat_File *await_file(const char *path) {
    assert(!chat_file_find(path));
    chat_file_request(path);
    for (int i = 0; i < 500; ++i) {
        if (chat_file_poll()) break;
        nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL);
    }
    Chat_File *file = chat_file_find(path);
    assert(file);
    return file;
}

static void test_file_loading(const char *directory) {
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/large.log", directory);
    FILE *text = fopen(path, "wb");
    assert(text);
    for (unsigned i = 0; i < CHAT_FILE_TEXT_LIMIT + 10; ++i) assert(fputc('a', text) != EOF);
    assert(!fclose(text));
    Chat_File *file = await_file(path);
    assert(file->available && file->type == FILE_TEXT && file->truncated && strlen(file->text) == CHAT_FILE_TEXT_LIMIT);
    assert(!unlink(path));
    chat_file_invalidate();
    file = await_file(path);
    assert(!file->available && file->status && !file->text);

    snprintf(path, sizeof path, "%s/large.webp", directory);
    FILE *image = fopen(path, "wb");
    assert(image && !ftruncate(fileno(image), CHAT_FILE_IMAGE_LIMIT + 1) && !fclose(image));
    file = await_file(path);
    assert(file->available && file->type == FILE_IMAGE && file->status && !file->texture.id);
    assert(!unlink(path));

    assert(chat_file_type("clip.WEBM") == FILE_VIDEO && chat_file_type("clip.MP4") == FILE_VIDEO);
    snprintf(path, sizeof path, "%s/large.mp4", directory);
    FILE *video = fopen(path, "wb");
    assert(video && !ftruncate(fileno(video), CHAT_FILE_IMAGE_LIMIT + 1) && !fclose(video));
    file = await_file(path);
    assert(file->available && file->type == FILE_VIDEO && !file->status && !file->texture.id && !file->text);
    assert(!unlink(path));
    chat_video_open(path);
    assert(chat_video_update()->error);
    chat_video_close();

    snprintf(path, sizeof path, "%s/unsupported.bin", directory);
    FILE *binary = fopen(path, "wb");
    assert(binary && fputc(0, binary) == 0 && !fclose(binary));
    file = await_file(path);
    assert(file->available && file->type == FILE_OTHER && file->status && !file->text);
    assert(!unlink(path));

    Chat_File source = {.type = FILE_SOURCE, .text = "x = \"value\"; // note", .glyphs.item_size = sizeof(Markdown_Glyph)};
    assert(plain_file_layout(&source, 80) == 1);
    assert(has_glyph(&source.glyphs, 'v', MARKDOWN_CODE) && has_glyph(&source.glyphs, 'n', MARKDOWN_DIM));
    aids_array_free(&source.glyphs);
    chat_file_invalidate();
}

static void test_markdown_file_preview(void) {
    // Front matter, a heading and wrapped prose with inline code, like a skill file.
    Chat_File skill = {.type = FILE_MARKDOWN,
        .text = "---\nname: preview\ndescription: Markdown preview sample.\n---\n\n"
                "# Preview sample\n\n"
                "Read the shared tree with `todo_list` before you start work. Claim one leaf with "
                "`todo_claim: id` and record blockers. Mark the task completed only after you verify it "
                "and attach the proof that shows the result.\n"};
    int compact = file_text_layout(&skill, 260);
    const Markdown_Glyph *glyphs = (const Markdown_Glyph *)skill.glyphs.items;
    assert(compact > 0 && skill.glyphs.count > 0);
    assert(glyphs[0].row == 0 && (glyphs[0].style & MARKDOWN_HEADING));
    assert(has_glyph(&skill.glyphs, ':', MARKDOWN_CODE));
    int expanded = file_text_layout(&skill, 920);
    assert(expanded > 0 && expanded < compact);
    aids_array_free(&skill.glyphs);

    Chat_File sample = {.type = FILE_MARKDOWN,
        .text = "\xef\xbb\xbf---\r\nname: theme\r\ndescription: **literal**\r\n---\r\n"
                "# Text\r\n\r\n3. first\r\n4. second\r\n\r\n- `inline`\r\n\r\n"
                "```sh\r\n  *raw*\r\n```\r\n"};
    assert(file_text_layout(&sample, 260) > 0);
    glyphs = (const Markdown_Glyph *)sample.glyphs.items;
    assert(glyphs[0].codepoint == 'T' && (glyphs[0].style & MARKDOWN_HEADING));
    assert(has_glyph(&sample.glyphs, '3', MARKDOWN_DIM) && has_glyph(&sample.glyphs, '4', MARKDOWN_DIM));
    assert(has_glyph(&sample.glyphs, '-', MARKDOWN_DIM) && has_glyph(&sample.glyphs, 'i', MARKDOWN_CODE));
    assert(has_glyph(&sample.glyphs, '*', MARKDOWN_CODE));
    assert(has_glyph(&sample.glyphs, 0, MARKDOWN_CODE_ROW));
    int metadata = -1;
    bool literal = false;
    for (size_t i = 0; i < sample.glyphs.count; ++i) {
        Markdown_Glyph g = glyphs[i];
        if (g.column == 0 && g.codepoint == 'n' && g.style & MARKDOWN_CODE) metadata = g.row;
        if (metadata >= 0 && g.row == metadata + 1 && g.column == 13)
            literal = g.codepoint == '*' && (g.style & MARKDOWN_CODE);
    }
    assert(metadata >= 0 && literal);
    aids_array_free(&sample.glyphs);

    g_autofree char *prompt_text = NULL;
    assert(g_file_get_contents("assets/prompts/planner.md", &prompt_text, NULL, NULL));
    Chat_File prompt = {.type = FILE_MARKDOWN, .text = prompt_text};
    Aids_Array chat = {.item_size = sizeof(Markdown_Glyph)};
    int rows = file_text_layout(&prompt, 260);
    assert(chat_markdown_layout(aids_string_slice_from_cstr(prompt_text), prompt.columns, &chat) == rows);
    assert(chat.count == prompt.glyphs.count &&
           !memcmp(chat.items, prompt.glyphs.items, chat.count * sizeof(Markdown_Glyph)));
    assert(file_text_layout(&prompt, 920) <= rows);
    aids_array_free(&chat);
    aids_array_free(&prompt.glyphs);

    Chat_File ordinary = {.type = FILE_MARKDOWN, .text = "---\nPlain heading\n---\n\nText."};
    assert(file_text_layout(&ordinary, 260) > 0);
    assert(has_glyph(&ordinary.glyphs, 0, MARKDOWN_RULE));
    assert(has_glyph(&ordinary.glyphs, 'P', MARKDOWN_HEADING));
    aids_array_free(&ordinary.glyphs);
}

static void test_chat_cell_spacing(void) {
    GlyphInfo glyph = {.value = 'M', .advanceX = 8};
    Rectangle rect = {.width = 7, .height = 12};
    Font font = {.baseSize = CHAT_TEXT_SIZE, .glyphCount = 1, .texture.id = 1, .recs = &rect, .glyphs = &glyph};
    assert(chat_cell_advance(font) == glyph.advanceX);
    assert(3 * chat_cell_advance(font) == (int)MeasureTextEx(font, "MMM", CHAT_TEXT_SIZE, 0).x);
}

static void test_fixed_editor_layout(void) {
    Text_Layout field = {.rect.height = 30};
    assert(editor_layout(&editing, &field, "caf\xc3\xa9", 7, 100, false, NULL));
    assert(field.count == 1 && field.rows == &field.single_row && field.rows[0].end == 5);
    assert(field.rect.y == 7 && field.rect.height == 30 && !field.storage.items);
    assert(editor_layout(&editing, &field, "two\nlines", 7, 100, false, NULL));
    assert(field.count == 2 && field.visible == 1);
    editor_free_layout(&field);

    field.fixed_multiline_height = FIELD_HEIGHT + 2 * editing.line_height;
    assert(editor_layout(&editing, &field, "", 200, 100, true, NULL));
    int top = (int)field.rect.y;
    assert(top == 200 - field.fixed_multiline_height && editor_first_height(&editing, &field) == FIELD_HEIGHT);
    assert(editor_layout(&editing, &field, "one\ntwo\nthree\nfour", 200, 100, true, NULL));
    assert(field.count == 4 && field.visible == 3 && field.rect.y == top);
    assert(editor_first_height(&editing, &field) == FIELD_HEIGHT);
    editor_free_layout(&field);
}

/* The scrollbar of a text view, for example a file preview in the Office. */
static void test_shared_scroll_bar(void) {
    // Two bars at the same place. Each has its own offset.
    Rectangle track = {10, 100, 4, 200};
    int offset = 0, other = 0;
#define BAR_FRAME(hover) (scroll_bar(track, 50, 100, 10, hover, &offset, 50), scroll_bar(track, 50, 100, 10, false, &other, 50))
    mouse = (Vector2){11, 110};
    mouse_pressed = mouse_down = true;
    BAR_FRAME(false);
    mouse_pressed = false;
    mouse.y = 160;
    BAR_FRAME(true);
    assert(!offset && !other);  // The press was not on a bar.
    mouse.y = 110;
    mouse_pressed = true;
    BAR_FRAME(true);
    assert(!offset);
    mouse_pressed = false;
    mouse = (Vector2){500, 160};
    BAR_FRAME(false);
    assert(offset == 25 && !other);
    assert(scroll_bar(track, 50, 100, 10, false, &offset, 50).y == 150);
    mouse.y = 1000;
    BAR_FRAME(false);
    assert(offset == 50 && !other);
    mouse_down = false;
    mouse.y = 100;
    BAR_FRAME(false);
    mouse_down = true;
    BAR_FRAME(true);
    assert(offset == 50 && !other);
    mouse_down = false;
    BAR_FRAME(false);

    // The bar goes away during a drag. A later press at another place does not continue the drag.
    offset = 0;
    mouse.y = 110;
    mouse_pressed = mouse_down = true;
    ++left_presses;
    BAR_FRAME(true);
    mouse_pressed = false;
    ++left_presses;
    mouse.y = 250;
    BAR_FRAME(false);
    assert(!offset && !other);
    mouse_down = false;
#undef BAR_FRAME

    // The bar that Clanker draws also takes a press beside it.
    offset = 0;
    mouse = (Vector2){track.x - 5, 299};
    mouse_pressed = mouse_down = true;
    assert(!draw_scroll_bar(track, 6, 400, false, &offset, WHITE) && !offset);
    assert(draw_scroll_bar(track, 6, 400, true, &offset, WHITE) && offset == 200);
    mouse_pressed = mouse_down = false;
    draw_scroll_bar(track, 6, 400, true, &offset, WHITE);
}

static void test_editor_scrollbar(void) {
    char lines[200 * 4 + 1] = "";
    for (int i = 0; i < 200; ++i) strcat(lines, "row\n");
    Text_Buffer field = {.read_only = lines};
    Text_Layout view = {.rect.x = 10, .fixed_multiline_height = 200};
    Editor edit = {0};
#define VIEW_FRAME() editor_update(&editing, &edit, field, &view, 220, 150, true, true, NULL)
    mouse = (Vector2){0};
    VIEW_FRAME();
    int last = view.count - view.visible;
    float bar = view.rect.x + view.rect.width - 2;
    // A press on the thumb does not move it. The drag follows the pointer, also outside the view.
    Rectangle thumb = editor_thumb(&editing, &edit, &view);
    mouse = (Vector2){bar, thumb.y + 3};
    mouse_pressed = mouse_down = true;
    VIEW_FRAME();
    assert(edit.focused && edit.scroll.active && !edit.dragging && !edit.top);
    mouse_pressed = false;
    mouse.y += (editor_track(&view).height - thumb.height) / 2;
    VIEW_FRAME();
    assert(edit.top >= last / 2 - 1 && edit.top <= last / 2 + 1);
    mouse = (Vector2){0, 1000};
    VIEW_FRAME();
    assert(edit.top == last);
    mouse.y = -50;
    VIEW_FRAME();
    assert(!edit.top && !edit.caret && !edit.anchor);
    mouse_down = false;
    mouse.y = 1000;
    VIEW_FRAME();
    assert(!edit.scroll.active && !edit.top);
    // A press on the track moves the thumb there.
    mouse = (Vector2){bar, view.rect.y + view.rect.height - 3};
    mouse_pressed = mouse_down = true;
    VIEW_FRAME();
    assert(edit.top == last);
    // A press on the text still selects text.
    mouse.x = view.rect.x + FIELD_PADDING;
    VIEW_FRAME();
    assert(edit.dragging && !edit.scroll.active && edit.top == last && edit.caret);
    mouse_pressed = mouse_down = false;
    // Text that fits has no scrollbar.
    field.read_only = "short";
    edit = (Editor){0};
    mouse = (Vector2){bar, view.rect.y + 5};
    mouse_pressed = mouse_down = true;
    VIEW_FRAME();
    assert(edit.dragging && !edit.scroll.active);
#undef VIEW_FRAME
    mouse_pressed = mouse_down = false;
    mouse = (Vector2){0};
    editor_free_layout(&view);
}

static void test_fitted_labels(void) {
    GlyphInfo glyphs[] = {{.value = 'a', .advanceX = 1}, {.value = 0xe9, .advanceX = 2},
                          {.value = 0x2026, .advanceX = 3}};
    Rectangle rects[COUNT_OF(glyphs)] = {0};
    Font font = {.baseSize = CHAT_TEXT_SIZE, .glyphCount = COUNT_OF(glyphs), .texture.id = 1,
                 .recs = rects, .glyphs = glyphs};
    char wide[512];
    memset(wide, 'a', sizeof wide - 1);
    wide[sizeof wide - 1] = '\0';
    assert(fit_label(wide, font, 511, CHAT_TEXT_SIZE) == wide);
    const char *fitted = fit_label(wide, font, 400, CHAT_TEXT_SIZE);
    assert(strlen(fitted) == 400 && !strcmp(fitted + 397, "\xe2\x80\xa6"));
    assert(!strcmp(fit_label("a\xc3\xa9\xc3\xa9\xc3\xa9", font, 5, CHAT_TEXT_SIZE), "a\xe2\x80\xa6"));
    assert(!strcmp(fit_label("aaaa\n\xc3\xa9\xc3\xa9\xc3\xa9", font, 5, CHAT_TEXT_SIZE), "aaaa\n\xc3\xa9\xe2\x80\xa6"));
    assert(!fit_label("aaaa", font, 2, CHAT_TEXT_SIZE));
}

int main(int argc, char **argv) {
    if (argc != 2 || argv[1][0] != '/' || setenv("XDG_STATE_HOME", argv[1], 1) != 0) {
        fputs("Use make test-chat-editor to run with temporary state.\n", stderr);
        return EXIT_FAILURE;
    }
    assert(!view.id && prompt_metadata(bottom, selected_agent(), false) == bottom);
    ui_scale = 1;
    editing.cell_width = 8;
    editing.line_height = BASE_LINE_HEIGHT;
    editing.animation_step = 0.1f;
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
    assert(layout.count == 2 && layout.rect.height == FIELD_HEIGHT + editing.line_height);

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
    Chat_Message message = chat_next_message(&cursor);
    assert(!message.user && message.text.len == strlen("earlier reply"));
    message = chat_next_message(&cursor);
    assert(message.user && message.text.len == strlen("one\ncaf\xc3\xa9"));
    {
        // The time is not a part of the text. Digits without the time byte and the output of a tool are.
        const char *timed = AGENT_TRANSCRIPT_USER "Call 42\x1f" "1766583120" AGENT_TRANSCRIPT_ASSISTANT "Room 7"
                            AGENT_TRANSCRIPT_TOOL "1 Read [Done]\nnotes.txt\n5\x1f" "6" AGENT_TRANSCRIPT_PEER_IN "5 1\n{}\x1f" "7";
        Chat_Message part = chat_next_message(&timed);
        assert(part.user && part.at == 1766583120 && part.text.len == strlen("Call 42"));
        part = chat_next_message(&timed);
        assert(!part.at && part.text.len == strlen("Room 7"));
        part = chat_next_message(&timed);
        assert(part.tool_serial == 1 && !part.at && part.text.len == 3);
        part = chat_next_message(&timed);
        assert(part.peer && part.at == 7 && part.text.len == 2 && !*timed);
    }
    chat_width = 200;
    Rectangle button = message_copy_button(20);
    mouse = (Vector2){chat_margin + 20, 35};
    mouse_pressed = true;
    assert(!message_copy_input(message.text, 1, button, 30, 65)); // The message body is inert.
    assert(strcmp(clipboard, "model\r\nname") == 0);
    mouse = (Vector2){button.x + 2, 28};
    assert(!message_copy_input(message.text, 1, button, 30, 65)); // Clipped part of the button.
    mouse.y = 35;
    mouse_pressed = false;
    assert(message_copy_input(message.text, 1, button, 30, 65));
    assert(strcmp(clipboard, "model\r\nname") == 0);
    mouse_pressed = true;
    assert(message_copy_input(message.text, 1, button, 30, 65));
    assert(strcmp(clipboard, "one\ncaf\xc3\xa9") == 0 && message_copy_confirmed(1));
    Aids_String_Slice detail = aids_string_slice_from_cstr("123456789");
    int one_row = layout_tool_details(detail, false, 0, 0, 200, false);
    chat_width = 100;
    assert(layout_tool_details(detail, false, 0, 0, 200, false) > one_row);
    message = chat_next_message(&cursor);
    assert(message.tool_serial == 1 && message.tool_state == AGENT_TOOL_FAILED);
    assert(message.tool_name.len == strlen("Read") && chat_tool_icon(message.tool_name) == TOOL_READ);
    assert(chat_tool_icon(aids_string_slice_from_cstr("functions.bash")) == TOOL_SHELL);
    assert(chat_tool_icon(aids_string_slice_from_cstr("Apply patch")) == TOOL_EDIT);
    assert(chat_tool_icon(aids_string_slice_from_cstr("Search files")) == TOOL_SEARCH);
    assert(chat_tool_icon(aids_string_slice_from_cstr("unknown")) == TOOL_GENERIC);
    assert(message.preview.len == strlen("notes.txt") && memcmp(message.preview.str, "notes.txt", message.preview.len) == 0);
    assert(message.text.len == strlen("Output:\nuseful text"));
    Tool_Display info = {0};
    int collapsed = layout_tool_row(message, message.text, &info, 0, 0, 200, false, true, true);
    assert(collapsed == ui(TOOL_ROW_HEIGHT));
    tool_override = 1;
    assert(layout_tool_row(message, message.text, &info, 0, 0, 200, false, true, true) > collapsed);
    all_tools_open = true;
    assert(layout_tool_row(message, message.text, &info, 0, 0, 200, false, true, true) == collapsed);
    tool_override = 0;
    assert(layout_tool_row(message, message.text, &info, 0, 0, 200, false, true, true) > collapsed);
    all_tools_open = false;
    message = chat_next_message(&cursor);
    assert(!message.user && !message.tool_serial && message.text.len == strlen("streaming") && !*cursor);
    button = message_copy_button(20);
    mouse.x = button.x + 2;
    transcript_scroll.over_resume = true;
    assert(!message_copy_input(message.text, 2, button, 30, 65) && !message_copy_confirmed(2));
    transcript_scroll.over_resume = false;
    assert(message_copy_input(message.text, 2, button, 30, 65));
    assert(strcmp(clipboard, "streaming") == 0 && message_copy_confirmed(2));
    mouse_pressed = false;

    cursor = AGENT_TRANSCRIPT_QUEUED "waiting" AGENT_TRANSCRIPT_USER "prompt" AGENT_TRANSCRIPT_ASSISTANT;
    Chat_Message pending = chat_next_message(&cursor);
    assert(pending.queued && !pending.user && pending.text.len == strlen("waiting"));
    assert(chat_next_message(&cursor).user);
    assert(chat_next_message(&cursor).text.len == 0 && !*cursor);
    strcpy(view.status, AGENT_STATUS_WORKING);
    assert(!chat_status());
    strcpy(view.status, AGENT_STATUS_REDIRECTING);
    assert(!chat_status());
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
    editor_free_layout(&layout);
    test_transcript_scroll();
    test_read_only_editor();
    test_dropped_file_paths();
    test_composer_actions();
    test_conversation_reset();
    test_opening_prompt();
    test_question_keys();
    test_delete_reply();
    test_question_copy();
    test_namespace_switch();
    test_markdown();
    test_markdown_transcript();
    test_message_selection();
    test_chat_cell_spacing();
    test_fixed_editor_layout();
    test_editor_scrollbar();
    test_shared_scroll_bar();
    test_fitted_labels();
    test_peer_transcript();
    test_btw_transcript();
    test_file_transcript();
    test_file_loading(argv[1]);
    test_markdown_file_preview();
    test_compact_tool_group();
    test_tool_reports();
    test_auto_compact_threshold();
    test_agent_activity();
    test_settings_health();
    test_agy_health(argv[1]);
    test_model_settings();
    test_voice_settings_json();
    test_office_settings_seed(argv[1]);
    test_provider_errors();
    test_folder_paths();
    puts("PASS: chat editor, question shortcuts, dictation, Markdown layout and copy, scrolling, status, and actions");
}
