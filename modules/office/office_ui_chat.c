#define _POSIX_C_SOURCE 200809L

#include "office_ui_chat.h"
#include "office_cues.h"

#include "../agent/chat_file.h"
#include "../agent/chat_markdown.h"
#include "office_theme.h"
#include "office_ui_voice.h"
#include "office_ui_window.h"

#include <json-c/json.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define REFRESH_SECONDS 0.1
#define GAP 6
#define TEXT_PAD 4    // Inside the border of a message or a question.
#define MESSAGE_WIDTH_PART 0.9f
#define WHEEL_ROWS 3
#define QUESTION_ROWS 8  // Visible rows of a question.
#define OPTION_ROWS 3    // A longer option ends with "...".
#define GROUP_MIN 4   // A longer run of calls is one row until the user opens it.
#define GROUP_SERIAL (UINT64_C(1) << 63) // Marks the serial of a group.
#define FILES_SERIAL (UINT64_C(1) << 62)
#define DETAIL_LIMIT 32768 // Bytes of output of one call.
#define DETAIL_CUT "\n(The rest of the output is not shown.)"
#define CARET_COLUMNS 2
#define CARD_GAP 3    // Between two cards, and inside the edges of a card.
#define STATE_COLUMNS 5
#define PORTRAIT_SIZE 32
#define PILL_COLUMNS 10
#define ROSTER_COLUMNS 40 // Text columns of the smallest card of an agent. Two cards fit next to each other in a wide window.
#define COPIED_SECONDS 1.2

/* Styles of a glyph next to those of chat_markdown.h. */
#define GLYPH_ADDED (1u << 24)
#define GLYPH_REMOVED (1u << 25)
#define GLYPH_HUNK (1u << 26)
#define GLYPH_PROMPT (1u << 27)
/* The status of a to-do. */
#define GLYPH_OK (1u << 28)
#define GLYPH_RUN (1u << 29)
#define GLYPH_ERR (1u << 30)

#define DISMISS_LABEL "Dismiss"
#define BACK_LABEL "Back"
#define NEXT_LABEL "Next"
#define SUBMIT_LABEL "Submit"
// Of the same length, so that the button does not move.
#define SEND_LABEL "Send"
#define STOP_LABEL "Stop"
// Of the same length, so that the button does not move.
#define MIC_LABEL "Mic"
#define RECORDING_LABEL "Rec"
#define FINISHING_LABEL "..."
#define QUEUED_LABEL "Queued"
#define EMPTY_LABEL "No messages yet"
#define ANSWER_PLACEHOLDER "Type an answer..."
#define UNKNOWN_AGENT_NAME "Unknown agent"

#define HISTORY_FAILED "Could not read the conversation."
#define LAYOUT_FAILED "Could not lay out the conversation."
#define QUESTION_FAILED "Could not allocate the question."
#define DRAFT_LOAD_FAILED "Could not read the saved text."
#define UNSENT_FAILED "Could not restore the unsent prompt."
#define FIELD_CHANGED "Dictation stopped because the text field changed."
#define COPY_LABEL "Copy"
#define COPIED_LABEL "Copied!"
#define OPEN_LABEL "Open"
#define USER_NAME "You"
#define COPIED "Copied."
#define OPEN_FAILED "Could not open the file in its default application."
#define COPY_FAILED "Could not copy the text."
#define BTW_REFUSED AGENT_BTW_COMMAND " is available only on the computer of the agent."

typedef enum {
    ENTRY_MESSAGE,  // From the user or the agent.
    ENTRY_NOTE,     // Plain text without a box.
    ENTRY_MEMO,     // Between two agents.
    ENTRY_CALL,     // The rest are cards that open with a click.
    ENTRY_BTW,
    ENTRY_FILES,
} Entry_Kind;

/* One record of the transcript. */
typedef struct {
    size_t start, end;
    Entry_Kind kind;
    bool user, queued;
    int64_t at;         // Unix time of a message or a memo, or zero.
    uint64_t serial;
    Agent_Tool_State state;
    Office_Tool tool;   // What a card shows. For a memo, target is the sender and note is the recipient.
    Office_Tool_Body body;  // Has the facts of an open card.
    bool outgoing;      // For a memo.
    bool laid_out;
    Aids_Array glyphs;  // Markdown_Glyph
    Aids_Array items;   // Office_Tool_Item, above the glyphs.
    int roster;         // Cards of agents next to each other.
    int rows, columns;
    size_t group;       // Calls in the group that starts here, or zero.
    bool in_group, hidden;
} Entry;

typedef struct {
    uint32_t choices;
    Aids_String_Builder text;
} Answer;

static struct {
    uint32_t agent, folder;
    Office_Chat_Style style;
    double next_refresh, send_clicked_at;

    Aids_String_Builder transcript, delta;
    uint64_t history_end, history_revision;
    Aids_Array entries;
    Aids_Array opened;  // Serials of the open rows.
    size_t copied;      // The entry of the last Copy button, as its start + 1.
    double copied_until;
    bool toggled;       // Keep the row of the last click in place.
    int columns;        // The layout width of the messages.
    int day;            // The day of the layout. The times of an earlier day have a date.
    int scroll, scroll_limit, content;

    Aids_String_Builder draft;
    Editor editor;
    Text_Layout layout;

    Agent_Question question;
    Answer answers[AGENT_QUESTION_LIMIT];
    uint32_t page, cursor;
    int question_scroll;       // Pixels.
    Aids_String_Builder label; // The last text with a prefix.
    Editor answer_editor;
    Text_Layout answer_layout;

    bool voice_sends;    // Send the prompt after the last text of the dictation.
    uint32_t voice_question, voice_page;  // The field of the dictation. Without a question, it is the prompt.
    Office_Chat_Info info;

    char status[AGENT_STATUS_CAP];
    const char *notice;
} chat;

static int max_int(int a, int b) { return a > b ? a : b; }
static int min_int(int a, int b) { return a < b ? a : b; }
static int clamp_int(int value, int low, int high) { return max_int(low, min_int(value, high)); }

static Entry *entries(void) {
    return (Entry *)chat.entries.items;
}

static void free_entry(Entry *entry) {
    aids_array_free(&entry->glyphs);
    aids_array_free(&entry->items);
}

static void drop_entries(size_t end) {
    while (chat.entries.count && entries()[chat.entries.count - 1].end > end) free_entry(&entries()[--chat.entries.count]);
}

void office_chat_close(void) {
    office_voice_cancel();
    drop_entries(0);
    aids_array_free(&chat.entries);
    aids_array_free(&chat.opened);
    aids_string_builder_free(&chat.transcript);
    aids_string_builder_free(&chat.delta);
    aids_string_builder_free(&chat.draft);
    aids_string_builder_free(&chat.label);
    agent_question_free(&chat.question);
    for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i) aids_string_builder_free(&chat.answers[i].text);
    editor_free_layout(&chat.layout);
    editor_free_layout(&chat.answer_layout);
    memset(&chat, 0, sizeof chat);
}

void office_chat_save(const Agent_Namespaces *spaces) {
    if (chat.agent == 0) return;
    Aids_String_Slice text = builder_slice(&chat.draft);
    if (!agent_namespaces_draft_save(spaces, chat.folder, chat.agent, builder_text(&chat.draft), text.len))
        TraceLog(LOG_ERROR, "OFFICE: Could not save the unsent text of agent %u", chat.agent);
}

static bool set_text(Aids_String_Builder *target, const char *text, size_t size) {
    aids_string_builder_clear(target);
    return aids_string_builder_append_slice(target, aids_string_slice_from_parts((const unsigned char *)text, size)) == AIDS_OK &&
           aids_string_builder_appendc(target, '\0') == AIDS_OK;
}

void office_chat_open(const Agent_Namespaces *spaces, uint32_t folder, uint32_t agent) {
    office_chat_close();
    chat.agent = agent;
    chat.folder = folder;
    aids_array_init(&chat.entries, sizeof(Entry));
    aids_array_init(&chat.opened, sizeof(uint64_t));
    aids_string_builder_init(&chat.transcript);
    aids_string_builder_init(&chat.delta);
    aids_string_builder_init(&chat.draft);
    for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i) aids_string_builder_init(&chat.answers[i].text);
    char *text = NULL;
    size_t size = 0;
    if (!agent_namespaces_draft_load(spaces, folder, agent, &text, &size) ||
        (text != NULL && !set_text(&chat.draft, text, size))) chat.notice = DRAFT_LOAD_FAILED;
    free(text);
    size = builder_slice(&chat.draft).len;
    chat.editor = (Editor){.focused = true, .caret = size, .anchor = size, .blink_start = GetTime()};
}

uint32_t office_chat_agent(void) {
    return chat.agent;
}

const char *office_chat_notice(void) {
    return chat.notice;
}

Office_Chat_Info office_chat_info(void) {
    Office_Chat_Info info = chat.info;
    info.messages = info.tools = info.memos = 0;
    for (size_t i = 0; i < chat.entries.count; ++i) {
        info.messages += entries()[i].kind == ENTRY_MESSAGE;
        info.tools += entries()[i].kind == ENTRY_CALL;
        info.memos += entries()[i].kind == ENTRY_MEMO;
    }
    info.scroll = chat.scroll;
    info.scroll_limit = chat.scroll_limit;
    info.question_scroll = chat.question_scroll;
    info.draft_row = chat.editor.top;
    info.field = chat.layout.rect;
    info.question = chat.question.id;
    info.page = chat.page;
    info.notice = chat.notice;
    info.draft = builder_text(&chat.draft);
    info.answer = builder_text(&chat.answers[chat.page].text);
    info.recording = office_voice_recording();
    info.dictating = office_voice_active();
    return info;
}

/* Records */

static size_t opened_index(uint64_t serial) {
    const uint64_t *serials = (const uint64_t *)chat.opened.items;
    size_t i = 0;
    while (i < chat.opened.count && serials[i] != serial) ++i;
    return i;
}

static bool is_open(uint64_t serial) {
    return opened_index(serial) < chat.opened.count;
}

/* A printed file shows its Open button until the user closes the card. */
static bool entry_open(const Entry *entry) {
    return is_open(entry->serial) != (entry->kind == ENTRY_FILES);
}

static void toggle_open(uint64_t serial) {
    size_t i = opened_index(serial);
    uint64_t *serials = (uint64_t *)chat.opened.items;
    if (i < chat.opened.count) serials[i] = serials[--chat.opened.count];
    else if (aids_array_append(&chat.opened, &serial) != AIDS_OK) chat.notice = LAYOUT_FAILED;
    chat.toggled = true;
}

/* Copy text, and cut it between two characters. */
static void copy_text(char *target, size_t capacity, const char *text, size_t size) {
    if (size >= capacity) {
        size = capacity - 1;
        while (size && ((unsigned char)text[size] & 0xc0) == 0x80) --size;
    }
    memcpy(target, text, size);
    target[size] = '\0';
}

static struct json_object *payload(Aids_String_Slice text) {
    struct json_tokener *parser = text.len && text.len <= INT_MAX ? json_tokener_new() : NULL;
    if (parser == NULL) return NULL;
    struct json_object *json = json_tokener_parse_ex(parser, (const char *)text.str, (int)text.len);
    json_tokener_free(parser);
    return json;
}

static const char *payload_text(struct json_object *json, const char *key) {
    struct json_object *field;
    if (!json_object_object_get_ex(json, key, &field) || !json_object_is_type(field, json_type_string)) return NULL;
    return json_object_get_string(field);
}

static const char *file_path(struct json_object *files, size_t i) {
    const char *path = json_object_get_string(json_object_array_get_idx(files, i));
    return path != NULL ? path : "";
}

static void describe_files(Entry *entry, struct json_object *files) {
    Office_Tool *tool = &entry->tool;
    size_t count = json_object_is_type(files, json_type_array) ? json_object_array_length(files) : 0;
    *tool = (Office_Tool){.icon = OFFICE_ICON_PRINTER, .label = "PRINTER"};
    snprintf(tool->name, sizeof tool->name, "%s", TextFormat("%zu file%s", count, count == 1 ? "" : "s"));
    office_tool_file_names(files, tool->target);
    snprintf(entry->body.title, sizeof entry->body.title, count == 1 ? "PRINTED FILE" : "PRINTED FILES");
    snprintf(entry->body.fact, sizeof entry->body.fact, "%s", tool->name);
    entry->state = AGENT_TOOL_COMPLETE;
}

/* Fill the text of a row. Returns false for a record that has nothing to show. */
static bool read_entry(Entry *entry, const char *text) {
    const char *cursor = text + entry->start;
    Chat_Message message = chat_next_message(&cursor);
    Aids_String_Slice body = message.text;
    aids_string_slice_trim(&body);
    entry->serial = message.tool_serial;
    entry->at = message.at;
    entry->state = message.tool_state;
    if (message.tool_name.len) {
        entry->kind = ENTRY_CALL;
        office_tool_describe(&message, &entry->tool);
        if (office_tool_is_noise(&message, &entry->tool)) return false;
        return chat_tool_display(message.text, entry->tool.reader, message.tool_state == AGENT_TOOL_FAILED, &entry->body.display, NULL);
    }
    if (message.peer || message.btw || message.files) {
        struct json_object *json = payload(message.text);
        if (message.files) {
            entry->kind = ENTRY_FILES;
            entry->serial = FILES_SERIAL | (entry->start + 1);  // A file record has no serial, but it never moves.
            describe_files(entry, json);
        } else if (message.peer) {
            const char *from = payload_text(json, AGENT_PEER_SENDER), *to = payload_text(json, AGENT_PEER_RECIPIENT);
            entry->kind = ENTRY_MEMO;
            entry->outgoing = message.peer_out;
            snprintf(entry->tool.target, sizeof entry->tool.target, "%s", from ? from : UNKNOWN_AGENT_NAME);
            snprintf(entry->tool.note, sizeof entry->tool.note, "%s", to ? to : UNKNOWN_AGENT_NAME);
        } else {
            const char *question = payload_text(json, AGENT_BTW_QUESTION);
            entry->kind = ENTRY_BTW;
            entry->tool = (Office_Tool){.icon = OFFICE_ICON_ASIDE, .label = "ASIDE", .name = AGENT_BTW_COMMAND};
            snprintf(entry->body.title, sizeof entry->body.title, "SIDE QUESTION");
            if (question) copy_text(entry->tool.target, sizeof entry->tool.target, question, strlen(question));
        }
        json_object_put(json);
        return true;
    }
    static const char assistant[] = AGENT_TRANSCRIPT_ASSISTANT;
    entry->user = message.user || message.queued;
    entry->queued = message.queued;
    entry->kind = entry->user || !strncmp(text + entry->start, assistant, sizeof assistant - 1) ? ENTRY_MESSAGE : ENTRY_NOTE;
    return body.len > 0;
}

/* Find the call that printed these files. A harness can report the call before or after the files, but in the same turn. */
static Entry *printer_call(size_t files) {
    Entry *items = entries();
    for (int step = -1; step <= 1; step += 2)
        for (size_t i = files + (size_t)step; i < chat.entries.count && !(items[i].kind == ENTRY_MESSAGE && items[i].user); i += (size_t)step)
            if (items[i].kind == ENTRY_CALL && !items[i].hidden && items[i].tool.icon == OFFICE_ICON_PRINTER &&
                items[i].state != AGENT_TOOL_FAILED && !strcmp(items[i].tool.target, items[files].tool.target)) return &items[i];
    return NULL;
}

/* The card of the files says more than the card of the call, so remove the call. */
static void remove_printer_calls(void) {
    Entry *items = entries();
    size_t kept = 0;
    for (size_t i = 0; i < chat.entries.count; ++i) items[i].hidden = false;
    for (size_t i = 0; i < chat.entries.count; ++i) {
        Entry *call = items[i].kind == ENTRY_FILES ? printer_call(i) : NULL;
        if (call != NULL) call->hidden = true;
    }
    for (size_t i = 0; i < chat.entries.count; ++i) {
        if (items[i].hidden) free_entry(&items[i]);
        else items[kept++] = items[i];
    }
    chat.entries.count = kept;
}

static bool parse_entries(size_t changed_at) {
    drop_entries(changed_at);
    const char *text = builder_text(&chat.transcript);
    size_t at = chat.entries.count ? entries()[chat.entries.count - 1].end : 0;
    while (text[at] != '\0') {
        const char *next = strchr(text + at + 1, AGENT_RECORD_SEPARATOR);
        size_t end = next != NULL ? (size_t)(next - text) : at + strlen(text + at);
        Entry entry = {.start = at, .end = end, .glyphs.item_size = sizeof(Markdown_Glyph), .items.item_size = sizeof(Office_Tool_Item)};
        if (read_entry(&entry, text) && (chat.style.work || entry.kind == ENTRY_MESSAGE || entry.kind == ENTRY_MEMO) &&
            aids_array_append(&chat.entries, &entry) != AIDS_OK) return false;
        at = end;
    }
    remove_printer_calls();
    return true;
}

static bool update_transcript(const Agent_Reply *reply) {
    size_t at = reply->history_at, count = chat.delta.items.count;
    Aids_Array *text = &chat.transcript.items;
    size_t old = text->count ? text->count - 1 : 0;
    if (at > old) return false;
    if (at + count == old && (count == 0 || memcmp((char *)text->items + at, chat.delta.items.items, count) == 0)) return true;
    text->count = at;
    bool ok = (count == 0 || aids_string_builder_append_slice(&chat.transcript, aids_string_slice_from_parts(
                  chat.delta.items.items, count)) == AIDS_OK) &&
              aids_string_builder_appendc(&chat.transcript, '\0') == AIDS_OK;
    return ok && parse_entries(at);
}

/* Requests */

static void question_page(uint32_t page) {
    const Agent_Question_Item *item = &chat.question.items[page];
    size_t end = builder_slice(&chat.answers[page].text).len;
    chat.page = page;
    chat.cursor = 0;
    chat.question_scroll = 0;
    chat.answer_editor = (Editor){.focused = item->freeform && !item->count, .caret = end, .anchor = end,
                                    .blink_start = GetTime()};
}

static void update_question(Office_UI *ui, const Agent_Question *question) {
    if ((question ? question->id : 0) == chat.question.id) return;
    if (office_voice_active()) {
        office_voice_cancel();
        chat.voice_sends = false;
        chat.notice = FIELD_CHANGED;
    }
    if (question && !agent_question_copy(&chat.question, question)) {
        chat.notice = QUESTION_FAILED;
        question = NULL;  // The next refresh tries again.
    }
    if (!question) {
        agent_question_free(&chat.question);
        return;
    }
    for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i) {
        chat.answers[i].choices = 0;
        editor_clear_text(&ui->editing, &chat.answers[i].text);
    }
    question_page(0);
}

/* The CLI could not take a prompt when it started. Put the prompt back before the new text. */
static void restore_unsent(Office_UI *ui, Aids_String_Slice unsent) {
    static const unsigned char newline = '\n';
    Editor start = {0};
    Text_Buffer field = {.grow = &chat.draft};
    bool separate = builder_slice(&chat.draft).len > 0;
    if (!editor_replace_selection(&ui->editing, &start, field, unsent) ||
        (separate && !editor_replace_selection(&ui->editing, &start, field, (Aids_String_Slice){(unsigned char *)&newline, 1}))) {
        chat.notice = UNSENT_FAILED;
        return;
    }
    size_t end = builder_slice(&chat.draft).len;
    chat.editor.caret = chat.editor.anchor = end;
}

/* Send a request and take the new part of the conversation. Returns true if the command worked. */
static bool send_request(Office_UI *ui, Agent_Namespaces *spaces, Agent_Request request) {
    request.id = chat.agent;
    request.namespace_id = request.history_namespace = chat.folder;
    request.history_id = chat.agent;
    request.history_at = chat.history_end;
    request.history_revision = chat.history_revision;
    request.take_unsent = 1;
    chat.next_refresh = GetTime() + REFRESH_SECONDS;
    bool action = request.command != AGENT_LIST;
    if (action) chat.notice = NULL;
    Agent_Reply reply;
    bool read = agent_namespaces_request(spaces, &request, &reply, &chat.delta);
    if (read && reply.id == chat.agent) {
        chat.delta.items.count -= reply.unsent_size;
        Aids_String_Slice unsent = aids_string_slice_from_parts(
            (unsigned char *)chat.delta.items.items + chat.delta.items.count, reply.unsent_size);
        if (update_transcript(&reply)) {
            chat.history_end = reply.history_end;
            chat.history_revision = reply.history_revision;
        } else {
            // Read all of it again next time.
            drop_entries(0);
            aids_string_builder_clear(&chat.transcript);
            chat.history_end = chat.history_revision = 0;
            read = false;
        }
        update_question(ui, reply.question);
        if (unsent.len) restore_unsent(ui, unsent);
    }
    if (!read) chat.notice = HISTORY_FAILED;
    if (action && !reply.ok) {
        memcpy(chat.status, reply.status, sizeof chat.status);
        chat.notice = chat.status;
    }
    return reply.ok;
}

/* Return the text after a command, or NULL if text is not this command. */
static const char *command_text(const char *text, const char *command) {
    static const char blank[] = " \t\r\n";
    text += strspn(text, blank);
    size_t length = strlen(command);
    if (strncmp(text, command, length) != 0) return NULL;
    text += length;
    size_t space = strspn(text, blank);
    return space || !text[0] ? text + space : NULL;
}

static void send_draft(Office_UI *ui, Agent_Namespaces *spaces) {
    const char *text = builder_text(&chat.draft);
    Aids_String_Slice prompt = builder_slice(&chat.draft);
    aids_string_slice_trim(&prompt);
    if (!prompt.len || office_voice_active()) return;
    Agent_Request request = {.command = AGENT_PROMPT, .prompt = text};
    const char *clear = command_text(text, AGENT_CLEAR_COMMAND), *fresh = command_text(text, AGENT_NEW_COMMAND);
    const char *compact = command_text(text, AGENT_COMPACT_COMMAND);
    const char *question = command_text(text, AGENT_BTW_COMMAND);
    if (question != NULL && !chat.style.work) {
        chat.notice = BTW_REFUSED;
        return;
    }
    // With text after it, "/clear" is an ordinary prompt.
    if ((clear != NULL && !clear[0]) || (fresh != NULL && !fresh[0])) request = (Agent_Request){.command = AGENT_RESET};
    else if (question != NULL) request = (Agent_Request){.command = AGENT_BTW, .prompt = question};
    else if (compact != NULL) request = (Agent_Request){.command = AGENT_COMPACT, .prompt = compact};
    if (!send_request(ui, spaces, request)) return;
    office_cues_send();
    editor_clear_text(&ui->editing, &chat.draft);
    chat.editor = (Editor){.focused = true, .blink_start = GetTime()};
    chat.scroll = 0;
}

static void toggle_dictation(void) {
    bool start = !office_voice_active();
    chat.notice = office_voice_toggle();
    if (!start) return;
    chat.voice_question = chat.question.id;
    chat.voice_page = chat.page;
}

static void poll_dictation(Office_UI *ui, Agent_Namespaces *spaces) {
    if (!office_voice_active()) return;
    bool answer = chat.voice_question != 0;
    Text_Buffer field = {.grow = answer ? &chat.answers[chat.voice_page].text : &chat.draft};
    Editor *editor = !answer ? &chat.editor : chat.voice_page == chat.page ? &chat.answer_editor : NULL;
    const char *problem = office_voice_poll(ui, field, editor);
    if (problem != NULL) {
        chat.notice = problem;
        chat.voice_sends = false;
    }
    if (!chat.voice_sends || office_voice_active()) return;
    chat.voice_sends = false;
    if (office_voice_heard()) send_draft(ui, spaces);
}

/* Ctrl+R does the same as a click. */
static void draw_microphone(const Office_UI *ui, Rectangle area, bool enabled) {
    bool recording = office_voice_recording(), waiting = office_voice_active() && !recording;
    bool shortcut = enabled && ui_ctrl_down() && ui_key_pressed(KEY_R);
    chat.info.microphone = area;
    if (chat.style.button(ui, recording ? RECORDING_LABEL : waiting ? FINISHING_LABEL : MIC_LABEL, area, enabled && !waiting,
                          recording ? OFFICE_CHAT_BUTTON_DANGER : OFFICE_CHAT_BUTTON) || shortcut) toggle_dictation();
}

/* The height of a text field with one row. The buttons beside a field have this height. */
static int field_row(const Office_UI *ui, const Text_Layout *layout) {
    return (int)layout->rect.height - (layout->visible - 1) * ui->editing.line_height;
}

static void draw_field(const Office_UI *ui, const Editor *editor, const Text_Layout *layout, const char *text, const char *hint) {
    int b = ui->border;
    Rectangle r = layout->rect;
    office_ui_box(ui, (Rectangle){r.x - b, r.y, r.width + 2 * b, r.height}, editor->focused ? chat.style.field_active : chat.style.field_border, chat.style.field);
    editor_draw(&ui->editing, ui->font, ui->scale, editor, layout, text, hint, true);
}

static int text_pad(const Office_UI *ui) {
    return TEXT_PAD + ui->border;
}

/* Layout */

/* The line above a message. On the computer it has the name and the Copy button. */
static int message_head(const Office_UI *ui, const Entry *entry) {
    return chat.style.work ? ui->editing.line_height + CARD_GAP : entry->queued ? ui->editing.line_height : 0;
}

static const char *message_name(const Entry *entry) {
    if (entry->queued) return chat.style.work ? USER_NAME " \u00b7 " QUEUED_LABEL : QUEUED_LABEL;
    const char *name = entry->user ? USER_NAME : chat.style.agent_name(chat.agent);
    return name != NULL ? name : UNKNOWN_AGENT_NAME;
}

/* The time of a message on the computer. */
static const char *message_time(const Entry *entry) {
    static char text[OFFICE_WINDOW_TIME_CAP];
    office_window_time(text, chat.style.work ? entry->at : 0, OFFICE_TIME_MESSAGE);
    return text;
}

/* A small button keeps the width of its longest label. */
static int action_columns(const char *label) {
    return (int)strlen(strcmp(label, COPY_LABEL) == 0 ? COPIED_LABEL : label) + 2;
}

static int message_height(const Office_UI *ui, const Entry *entry) {
    return entry->rows * ui->editing.line_height + message_head(ui, entry) + 2 * text_pad(ui);
}

static bool is_row(const Entry *entry) {
    return entry->kind >= ENTRY_CALL;
}

static int row_height(const Office_UI *ui) {
    return max_int(ui->editing.line_height, office_ui_icon_size(ui)) + 2 * ui->border + 2 * CARD_GAP;
}

static int bar_height(const Office_UI *ui) {
    return ui->editing.line_height + CARD_GAP;
}

static int portrait_size(const Office_UI *ui) {
    return PORTRAIT_SIZE * max_int(ui->border / OFFICE_UI_BORDER, 1);
}

/* On the computer a memo has the face of the sender. */
static int memo_head(const Office_UI *ui) {
    int line = ui->editing.line_height;
    return (chat.style.work ? max_int(portrait_size(ui), line) : line) + 2 * ui->border;
}

static int item_height(const Office_UI *ui, const Office_Tool_Item *item) {
    int line = ui->editing.line_height, edges = 2 * (ui->border + CARD_GAP);
    return item->kind == OFFICE_ITEM_AGENT ? max_int(portrait_size(ui), 3 * line) + edges : (item->kind == OFFICE_ITEM_FILE ? 2 : 1) * line + edges;
}

static int items_height(const Office_UI *ui, const Entry *entry) {
    const Office_Tool_Item *items = (const Office_Tool_Item *)entry->items.items;
    if (!entry->items.count) return 0;
    int lines = ((int)entry->items.count + entry->roster - 1) / entry->roster;
    return lines * (item_height(ui, items) + CARD_GAP) - CARD_GAP;
}

/* The terminal below an open card: the bar, the items, and the text. */
static int details_height(const Office_UI *ui, const Entry *entry) {
    return bar_height(ui) + items_height(ui, entry) + (entry->items.count && entry->rows ? GAP : 0) +
           entry->rows * ui->editing.line_height + 2 * TEXT_PAD + ui->border;
}

static int entry_height(const Office_UI *ui, const Entry *entry) {
    if (entry->kind == ENTRY_MESSAGE) return message_height(ui, entry);
    if (entry->kind == ENTRY_NOTE) return entry->rows * ui->editing.line_height;
    if (entry->kind == ENTRY_MEMO) return memo_head(ui) + entry->rows * ui->editing.line_height + 2 * text_pad(ui);
    int height = entry->hidden ? 0 : row_height(ui);
    return entry->rows || entry->items.count ? height + details_height(ui, entry) : height;
}

/* Append literal text, broken at the last column. Returns the rows, or -1. */
static int layout_plain(Aids_String_Slice text, int columns, bool diff, size_t command, Aids_Array *glyphs) {
    int row = 0, column = 0;
    unsigned style = command ? GLYPH_PROMPT : 0;
    const char *bytes = (const char *)text.str;
    while (text.len && (bytes[text.len - 1] == '\n' || bytes[text.len - 1] == '\r')) --text.len;
    for (size_t at = 0; at < text.len;) {
        if (diff && (!at || bytes[at - 1] == '\n')) {
            const char *newline = memchr(bytes + at, '\n', text.len - at);
            Tool_Diff_Line line = chat_tool_diff_line(aids_string_slice_from_parts(
                text.str + at, newline ? (size_t)(newline - bytes) - at : text.len - at));
            style = line == DIFF_ADDED ? GLYPH_ADDED : line == DIFF_REMOVED ? GLYPH_REMOVED : line == DIFF_HEADER ? GLYPH_HUNK : 0;
        }
        if (bytes[at] == '\n') {
            ++row;
            column = 0;
            ++at;
            continue;
        }
        if (command) style = at < command ? GLYPH_PROMPT : 0;
        if (bytes[at] == '\r') {
            ++at;
            continue;
        }
        if (column == columns) {
            ++row;
            column = 0;
        }
        int size;
        Markdown_Glyph glyph = {.codepoint = GetCodepointNext(bytes + at, &size), .row = row, .column = column++, .style = style};
        if (glyph.codepoint < ' ') glyph.codepoint = ' ';
        if (aids_array_append(glyphs, &glyph) != AIDS_OK) return -1;
        at += (size_t)size;
    }
    return text.len ? row + 1 : 0;
}

static Chat_Message record(const Entry *entry) {
    const char *cursor = builder_text(&chat.transcript) + entry->start;
    return chat_next_message(&cursor);
}

static bool append_file_items(struct json_object *files, Aids_Array *items) {
    size_t count = json_object_is_type(files, json_type_array) ? json_object_array_length(files) : 0;
    for (size_t i = 0; i < count; ++i) {
        const char *path = file_path(files, i), *name = GetFileName(path);
        Office_Tool_Item item = {.kind = OFFICE_ITEM_FILE};
        copy_text(item.title, sizeof item.title, name, strlen(name));
        copy_text(item.detail, sizeof item.detail, path, strlen(path));
        if (aids_array_append(items, &item) != AIDS_OK) return false;
    }
    return true;
}

/* What an open card or a memo shows. Only a card uses body and items. */
static bool append_details(const Entry *entry, Office_Tool_Body *body, Aids_Array *items, Aids_String_Builder *text) {
    if (entry->kind == ENTRY_CALL) {
        Chat_Message message = record(entry);
        size_t start = text->items.count;
        if (!office_tool_body(&message, &entry->tool, chat.style.agent_name, body, items, text)) return false;
        if (text->items.count - start <= DETAIL_LIMIT) return true;
        const unsigned char *bytes = text->items.items;
        size_t cut = start + DETAIL_LIMIT;
        while (cut > start && (bytes[cut] & 0xc0) == 0x80) --cut;
        text->items.count = cut;
        return aids_string_builder_append(text, "%s", DETAIL_CUT) == AIDS_OK;
    }
    struct json_object *json = payload(record(entry).text);
    bool ok = true;
    if (entry->kind == ENTRY_FILES) {
        ok = append_file_items(json, items);
    } else {
        bool btw = entry->kind == ENTRY_BTW;
        const char *first = payload_text(json, btw ? AGENT_BTW_QUESTION : AGENT_PEER_TEXT);
        const char *answer = btw ? payload_text(json, AGENT_BTW_ANSWER) : NULL;
        ok = (!first || aids_string_builder_append(text, "%s", first) == AIDS_OK) &&
             (!answer || aids_string_builder_append(text, "\n\n---\n\n%s", answer) == AIDS_OK);
    }
    json_object_put(json);
    return ok;
}

/* Give the status of a to-do its color. In the text it is a run of code. */
static void color_statuses(Aids_Array *glyphs) {
    Markdown_Glyph *items = (Markdown_Glyph *)glyphs->items;
    for (size_t first = 0; first < glyphs->count;) {
        char run[32];
        size_t end = first, size = 0;
        while (end < glyphs->count && (items[end].style & MARKDOWN_CODE) && items[end].row == items[first].row) {
            if (size + 1 < sizeof run) run[size++] = items[end].codepoint < 128 ? (char)items[end].codepoint : '?';
            ++end;
        }
        run[size] = '\0';
        Todo_Status status;
        if (size && office_tool_status(run, &status)) {
            unsigned style = status == TODO_COMPLETED ? GLYPH_OK : status == TODO_IN_PROGRESS ? GLYPH_RUN :
                             status == TODO_BLOCKED ? GLYPH_ERR : MARKDOWN_CODE;
            for (size_t i = first; i < end; ++i) items[i].style = style;
        }
        first = end > first ? end : first + 1;
    }
}

static bool layout_details(const Office_UI *ui, Entry *entry, int columns) {
    Aids_String_Builder text;
    aids_string_builder_init(&text);
    bool ok = append_details(entry, &entry->body, &entry->items, &text);
    Aids_String_Slice slice = aids_string_slice_from_parts(text.items.items, text.items.count);
    const Office_Tool_Item *items = (const Office_Tool_Item *)entry->items.items;
    int portrait = portrait_size(ui) / ui->editing.cell_width;
    entry->roster = entry->items.count && items->kind == OFFICE_ITEM_AGENT && columns >= 2 * (ROSTER_COLUMNS + portrait) ? 2 : 1;
    bool plain = entry->kind == ENTRY_CALL && !entry->body.markdown;
    if (ok && slice.len) entry->rows = plain ? layout_plain(slice, columns, entry->body.display.diff, entry->body.command, &entry->glyphs)
                                             : chat_markdown_layout(slice, columns, &entry->glyphs);
    if (entry->kind == ENTRY_CALL && entry->body.markdown) color_statuses(&entry->glyphs);
    aids_string_builder_free(&text);
    return ok;
}

/* Join long runs of calls into groups, and hide the calls of a closed group. */
static void arrange_groups(void) {
    Entry *items = entries();
    for (size_t first = 0; first < chat.entries.count;) {
        size_t end = first;
        while (end < chat.entries.count && items[end].kind == ENTRY_CALL) ++end;
        bool group = end - first >= GROUP_MIN, open = group && is_open(items[first].serial | GROUP_SERIAL);
        for (size_t i = first; i < end; ++i) {
            items[i].group = group && i == first ? end - first : 0;
            items[i].in_group = group;
            items[i].hidden = group && !open;
        }
        first = end > first ? end : end + 1;
    }
}

/* The space above an entry. Cards of calls stay close to each other. */
static int gap_above(size_t i) {
    const Entry *entry = &entries()[i];
    if (!i || (entry->hidden && !entry->group)) return 0;
    return is_row(entry) && is_row(entry - 1) ? CARD_GAP : GAP;
}

static int block_height(const Office_UI *ui, const Entry *entry) {
    return entry_height(ui, entry) + (entry->group ? row_height(ui) + (entry->hidden ? 0 : CARD_GAP) : 0);
}

int office_chat_history_height(const Office_UI *ui, int width) {
    int cell = ui->editing.cell_width, content = 0;
    int message = max_int((int)(width * MESSAGE_WIDTH_PART - 2 * text_pad(ui)) / cell, 1);
    int details = max_int((width - 2 * text_pad(ui)) / cell - CARET_COLUMNS - 1, 1);
    arrange_groups();
    time_t now = time(NULL);
    struct tm today;
    if (localtime_r(&now, &today) && today.tm_yday != chat.day) {
        chat.day = today.tm_yday;
        chat.columns = 0;
    }
    for (size_t i = 0; i < chat.entries.count; ++i) {
        Entry *entry = &entries()[i];
        bool shown = !is_row(entry) || (!entry->hidden && entry_open(entry));
        if (entry->laid_out != shown || width != chat.columns) {
            entry->glyphs.count = entry->items.count = 0;
            entry->rows = 0;
            entry->laid_out = shown;
            if (shown && (is_row(entry) || entry->kind == ENTRY_MEMO)) {
                if (!layout_details(ui, entry, details)) entry->rows = -1;
            } else if (shown) {
                Aids_String_Slice text = record(entry).text;
                aids_string_slice_trim(&text);
                entry->rows = chat_markdown_layout(text, entry->kind == ENTRY_NOTE ? details : message, &entry->glyphs);
            }
            if (entry->rows < 0) {
                entry->rows = 1;
                entry->glyphs.count = entry->items.count = 0;
                chat.notice = LAYOUT_FAILED;
            }
            entry->columns = entry->queued ? (int)sizeof QUEUED_LABEL - 1 : 1;
            if (chat.style.work && entry->kind == ENTRY_MESSAGE) {
                int at = office_ui_columns(message_time(entry));
                entry->columns = min_int(office_ui_columns(message_name(entry)) + 1 + (at ? at + 1 : 0) + action_columns(COPY_LABEL), message);
            }
            const Markdown_Glyph *glyphs = (const Markdown_Glyph *)entry->glyphs.items;
            for (size_t j = 0; j < entry->glyphs.count; ++j)
                entry->columns = max_int(entry->columns, glyphs[j].style & (MARKDOWN_CODE_ROW | MARKDOWN_RULE)
                                                             ? message : glyphs[j].column + 1);
        }
        content += block_height(ui, entry) + gap_above(i);
    }
    // Keep the same text in view while the agent writes below it, and the row that the user opened.
    if (chat.scroll || chat.toggled) chat.scroll = max_int(chat.scroll + content - chat.content, 0);
    chat.toggled = false;
    chat.content = content;
    chat.columns = width;
    return content;
}

/* Drawing */

/* The colors of a text. */
typedef struct {
    Color text, muted, strong, link, code, rule;
} Ink;

static void draw_glyph(const Office_UI *ui, Markdown_Glyph glyph, const Ink *ink, int x, int y, int right) {
    const Office_Theme *theme = office_theme();
    int cell = ui->editing.cell_width, line = ui->editing.line_height, size = ui->font.baseSize;
    if (glyph.style & MARKDOWN_CODE_ROW) {
        DrawRectangle(x, y, right - x, line, ink->code);
        return;
    }
    if (glyph.style & MARKDOWN_RULE) {
        DrawRectangle(x, y + line / 2, right - x, 1, ink->rule);
        return;
    }
    // A changed line has a color up to the edge.
    if (glyph.column == 0 && (glyph.style & (GLYPH_ADDED | GLYPH_REMOVED)))
        DrawRectangle(x, y, right - x, line, glyph.style & GLYPH_ADDED ? theme->diff_added : theme->diff_removed);
    Color color = glyph.style & GLYPH_ADDED ? theme->diff_added_text : glyph.style & GLYPH_REMOVED ? theme->diff_removed_text :
                  glyph.style & GLYPH_HUNK ? theme->diff_hunk : glyph.style & GLYPH_PROMPT ? theme->term_strong :
                  glyph.style & GLYPH_OK ? theme->ok_text : glyph.style & GLYPH_RUN ? theme->run_text : glyph.style & GLYPH_ERR ? theme->err_text :
                  glyph.style & MARKDOWN_LINK ? ink->link : glyph.style & MARKDOWN_DIM ? ink->muted :
                  glyph.style & (MARKDOWN_HEADING | MARKDOWN_EM) ? ink->strong : ink->text;
    if (glyph.style & (MARKDOWN_CODE | GLYPH_OK | GLYPH_RUN | GLYPH_ERR))
        DrawRectangle(x, y, cell, line, glyph.style & GLYPH_OK ? theme->ok : glyph.style & GLYPH_RUN ? theme->run :
                                        glyph.style & GLYPH_ERR ? theme->err : ink->code);
    y += (line - size) / 2;
    DrawTextCodepoint(ui->font, glyph.codepoint, (Vector2){x, y}, size, color);
    if (glyph.style & (MARKDOWN_STRONG | GLYPH_PROMPT)) DrawTextCodepoint(ui->font, glyph.codepoint, (Vector2){x + 1, y}, size, color);
    if (glyph.style & MARKDOWN_LINK) DrawRectangle(x, y + size, cell, 1, color);
    if (glyph.style & MARKDOWN_STRIKE) DrawRectangle(x, y + size / 2, cell, 1, color);
}

static void draw_glyphs(const Office_UI *ui, const Entry *entry, const Ink *ink, Rectangle area, int x, int y, int right) {
    int line = ui->editing.line_height, bottom = (int)(area.y + area.height);
    const Markdown_Glyph *glyphs = (const Markdown_Glyph *)entry->glyphs.items;
    // The rows are sorted, so skip those above the visible area.
    size_t low = 0, high = entry->glyphs.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (y + (glyphs[middle].row + 1) * line <= area.y) low = middle + 1;
        else high = middle;
    }
    for (size_t i = low; i < entry->glyphs.count && y + glyphs[i].row * line < bottom; ++i)
        draw_glyph(ui, glyphs[i], ink, x + glyphs[i].column * ui->editing.cell_width, y + glyphs[i].row * line, right);
}

static Ink message_ink(bool user) {
    const Office_Chat_Style *style = &chat.style;
    if (user) return (Ink){style->user_text, style->muted, style->user_text, style->link, style->user_code, style->rule};
    return (Ink){style->text, style->muted, style->strong, style->link, style->code, style->rule};
}

/* A small button that ends at right. Returns true for a click. over is set when the pointer is on the button. */
static bool draw_action(const Office_UI *ui, const char *label, const char *shown, int right, int y, Rectangle view, bool enabled, bool *over) {
    const Office_Theme *theme = office_theme();
    int cell = ui->editing.cell_width, line = ui->editing.line_height, columns = action_columns(label), used = (int)strlen(shown);
    Rectangle area = {right - columns * cell, y, columns * cell, line}, visible = GetCollisionRec(area, view);
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), visible);
    if (hover) office_cues_point(visible);
    if (visible.height > line / 2.0f && chat.info.action_count < OFFICE_CHAT_ACTIONS) {
        size_t i = chat.info.action_count++;
        chat.info.actions[i].label = shown;
        chat.info.actions[i].area = visible;
    }
    int edge = max_int(ui->border / 2, 1);
    DrawRectangleRec(area, hover ? theme->tool_accent : theme->button_border);
    DrawRectangleRec((Rectangle){area.x + edge, area.y + edge, area.width - 2 * edge, area.height - 2 * edge}, theme->button);
    office_ui_text(ui, shown, (int)area.x + (columns - used) * cell / 2, y, used, theme->text);
    if (hover) *over = true;
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

/* Copy the text of a message, a memo, or an open card. */
static bool copy_entry(const Entry *entry) {
    Aids_String_Builder text;
    Aids_Array items;
    Office_Tool_Body body;
    aids_string_builder_init(&text);
    aids_array_init(&items, sizeof(Office_Tool_Item));
    bool ok = true;
    if (entry->kind == ENTRY_MESSAGE) {
        Aids_String_Slice message = record(entry).text;
        aids_string_slice_trim(&message);
        ok = aids_string_builder_append_slice(&text, message) == AIDS_OK;
    } else {
        Aids_String_Builder details;
        aids_string_builder_init(&details);
        ok = append_details(entry, &body, &items, &details);
        const Office_Tool_Item *item = (const Office_Tool_Item *)items.items;
        for (size_t i = 0; i < items.count && ok; ++i) {
            if (item[i].kind == OFFICE_ITEM_FILE) ok = aids_string_builder_append(&text, "%s\n", item[i].detail) == AIDS_OK;
            else ok = aids_string_builder_append(&text, "#%u %s%s%s [%s]\n", item[i].id, item[i].title, item[i].detail[0] ? ", " : "",
                                                 item[i].detail, item[i].pill) == AIDS_OK;
        }
        ok = ok && aids_string_builder_append_slice(&text, aids_string_slice_from_parts(details.items.items, details.items.count)) == AIDS_OK;
        aids_string_builder_free(&details);
    }
    ok = ok && aids_string_builder_appendc(&text, '\0') == AIDS_OK;
    if (ok) SetClipboardText((const char *)text.items.items);
    else chat.notice = COPY_FAILED;
    aids_array_free(&items);
    aids_string_builder_free(&text);
    return ok;
}

static void draw_copy(const Office_UI *ui, const Entry *entry, int right, int y, Rectangle view, bool enabled) {
    bool copied = chat.copied == entry->start + 1 && GetTime() < chat.copied_until, over = false;
    if (!draw_action(ui, COPY_LABEL, copied ? COPIED_LABEL : COPY_LABEL, right, y, view, enabled, &over) || !copy_entry(entry)) return;
    chat.copied = entry->start + 1;
    chat.copied_until = GetTime() + COPIED_SECONDS;
}

static void note_time(const Entry *entry, int y, Rectangle view) {
    if (!chat.style.work || y < view.y || y >= view.y + view.height || chat.info.time_count == OFFICE_CHAT_TIMES) return;
    chat.info.times[chat.info.time_count++] = entry->at;
    snprintf(chat.info.newest_time, sizeof chat.info.newest_time, "%s", message_time(entry));
}

static void draw_message(const Office_UI *ui, const Entry *entry, Rectangle area, int y, bool enabled) {
    const Office_Chat_Style *style = &chat.style;
    int pad = text_pad(ui), width = entry->columns * ui->editing.cell_width + 2 * pad;
    int x = entry->user ? (int)(area.x + area.width) - width : (int)area.x;
    office_ui_box(ui, (Rectangle){x, y, width, message_height(ui, entry)}, entry->user ? style->user_border : style->agent_border,
                  entry->user ? style->user_fill : style->agent_fill);
    y += pad;
    int head = message_head(ui, entry), right = x + width - pad;
    if (head) {
        const char *at = message_time(entry);
        int cell = ui->editing.cell_width, used = office_ui_columns(at), space = entry->columns - (style->work ? action_columns(COPY_LABEL) + 1 : 0);
        int name = min_int(office_ui_columns(message_name(entry)), space - (used ? used + 1 : 0));
        if (name > 0) office_ui_text(ui, message_name(entry), x + pad, y, name, entry->user ? style->user_text : style->muted);
        if (used && name > 0) office_ui_text(ui, at, x + pad + (name + 1) * cell, y, used, entry->user ? style->user_text : style->muted);
        note_time(entry, y, area);
    }
    if (style->work) draw_copy(ui, entry, right, y, area, enabled);
    y += head;
    const Ink ink = message_ink(entry->user);
    draw_glyphs(ui, entry, &ink, area, x + pad, y, right);
}

typedef struct {
    const char *label;
    Color fill, border, text;
} Badge;

static Badge state_badge(Agent_Tool_State state) {
    const Office_Theme *theme = office_theme();
    switch (state) {
    case AGENT_TOOL_RUNNING: return (Badge){"RUN", theme->run, theme->run_border, theme->run_text};
    case AGENT_TOOL_COMPLETE: return (Badge){"OK", theme->ok, theme->ok_border, theme->ok_text};
    case AGENT_TOOL_FAILED: return (Badge){"ERR", theme->err, theme->err_border, theme->err_text};
    case AGENT_TOOL_UNFINISHED: break;
    }
    return (Badge){"OFF", theme->tool, theme->tool_border, theme->muted};
}

/* Text in the center of a small box. y is the center. */
static void draw_badge(const Office_UI *ui, const Badge *badge, int x, int cy, int columns) {
    int cell = ui->editing.cell_width, line = ui->editing.line_height, used = office_ui_columns(badge->label), edge = max_int(ui->border / 2, 1);
    Rectangle area = {x, cy - line / 2, columns * cell, line};
    DrawRectangleRec(area, badge->border);
    DrawRectangleRec((Rectangle){area.x + edge, area.y + edge, area.width - 2 * edge, area.height - 2 * edge}, badge->fill);
    office_ui_text(ui, badge->label, x + (columns - used) * cell / 2, (int)area.y, used, badge->text);
}

/* A small triangle of pixels. It points right, or down when the row is open. */
static void draw_caret(const Office_UI *ui, int x, int cy, bool open) {
    int pixel = max_int(ui->border / 2, 1);
    for (int i = 0; i < 4; ++i) {
        int length = 2 * (4 - i) - 1;
        if (open) DrawRectangle(x + i * pixel, cy + (i - 2) * pixel, length * pixel, pixel, office_theme()->tool_accent);
        else DrawRectangle(x + (i + 1) * pixel, cy - (3 - i) * pixel, pixel, length * pixel, office_theme()->tool_accent);
    }
}

typedef struct {
    const char *name;  // For tests.
    Office_Icon icon;
    const char *label, *target, *note, *fact;
    Agent_Tool_State state;
    bool open;
    int indent;
} Row;

/* A card with one line: caret, icon, label, target, facts, and state. Returns true for a click. */
static bool draw_row(const Office_UI *ui, const Row *row, Rectangle view, int y, bool enabled) {
    const Office_Theme *theme = office_theme();
    int cell = ui->editing.cell_width, line = ui->editing.line_height, height = row_height(ui), icon = office_ui_icon_size(ui), cy = y + height / 2;
    Rectangle area = {view.x + row->indent * cell, y, view.width - row->indent * cell, height};
    Rectangle visible = GetCollisionRec(area, view);
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), visible);
    if (hover) office_cues_point(visible);
    if (visible.height > height / 2.0f && chat.info.row_count < OFFICE_CHAT_ROWS) {
        size_t i = chat.info.row_count++;
        chat.info.rows[i].title = row->name;
        chat.info.rows[i].label = row->label;
        chat.info.rows[i].target = row->target;
        chat.info.rows[i].area = visible;
        chat.info.rows[i].open = row->open;
    }
    Badge badge = state_badge(row->state);
    office_ui_box(ui, area, hover || row->open ? theme->tool_accent : theme->tool_border, hover || row->open ? theme->tool_hover : theme->tool);
    DrawRectangle((int)area.x + ui->border, y + ui->border, ui->border, height - 2 * ui->border, badge.border);
    int x = (int)area.x + 2 * ui->border + cell / 2, right = (int)(area.x + area.width) - ui->border - CARD_GAP;
    draw_caret(ui, x, cy, row->open);
    x += CARET_COLUMNS * cell;
    chat.style.icon(row->icon, (Rectangle){x, cy - icon / 2, icon, icon});
    x += icon + cell;
    right -= STATE_COLUMNS * cell;
    draw_badge(ui, &badge, right, cy, STATE_COLUMNS);
    right -= cell;
    y = cy - line / 2;
    int columns = office_ui_columns(row->fact);
    if (columns && right - x > 3 * columns * cell) {
        right -= (columns + 1) * cell;
        office_ui_text(ui, row->fact, right, y, columns, theme->muted);
    }
    bool pressed = hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
    int space = (right - x) / cell - 1, label = min_int(office_ui_columns(row->label), space);
    if (label <= 0) return pressed;
    office_ui_text(ui, row->label, x, y, label, theme->tool_accent);
    x += (label + 1) * cell;
    space -= label + 1;
    int target = min_int(office_ui_columns(row->target), space);
    if (target <= 0) return pressed;
    office_ui_text(ui, row->target, x, y, target, theme->text);
    x += (target + 1) * cell;
    space -= target + 1;
    if (space > 0) office_ui_text(ui, row->note, x, y, space, theme->muted);
    return pressed;
}

static const char *call_fact(const Tool_Display *display) {
    if (display->diff && !display->counts_incomplete) return TextFormat("+%zu -%zu", display->added, display->removed);
    if (display->meta[0]) return display->meta;
    return display->timed ? TextFormat("%.1fs", display->seconds) : "";
}

/* A closed group shows its running call, or how many calls it has. */
static bool draw_group(const Office_UI *ui, const Entry *first, Rectangle view, int y, bool enabled) {
    size_t failed = 0;
    const Entry *running = NULL;
    for (size_t i = 0; i < first->group; ++i) {
        failed += first[i].state == AGENT_TOOL_FAILED;
        if (first[i].state == AGENT_TOOL_RUNNING) running = &first[i];
    }
    static char label[OFFICE_TOOL_TITLE_CAP];  // The tests read it after the frame.
    char fact[OFFICE_TOOL_TITLE_CAP];
    Row row = {.name = "Group", .icon = running ? running->tool.icon : OFFICE_ICON_GEAR, .label = label, .fact = fact, .note = "",
               .open = is_open(first->serial | GROUP_SERIAL), .target = running ? running->tool.target : "",
               .state = running ? AGENT_TOOL_RUNNING : first[first->group - 1].state};
    snprintf(label, sizeof label, "%zu TOOL CALLS", first->group);
    snprintf(fact, sizeof fact, "%s", failed ? TextFormat("%zu failed", failed) : "");
    return draw_row(ui, &row, view, y, enabled);
}

/* The transcript has the full path. The path of an item can be cut. */
static void open_file(const Entry *entry, size_t i) {
    struct json_object *files = payload(record(entry).text);
    if (!chat_file_open_external(file_path(files, i))) chat.notice = OPEN_FAILED;
    json_object_put(files);
}

/* The face, the name, the state, the place in the team, and the model of an agent. */
static void draw_agent(const Office_UI *ui, const Office_Tool_Item *item, Rectangle area) {
    const Office_Theme *theme = office_theme();
    int cell = ui->editing.cell_width, line = ui->editing.line_height, pad = ui->border + CARD_GAP, size = portrait_size(ui), icon = office_ui_icon_size(ui);
    office_ui_box(ui, area, item->self ? theme->border_active : theme->tool_border, theme->tool);
    int x = (int)area.x + pad, y = (int)area.y + pad, middle = (int)(area.y + area.height / 2);
    if (!chat.style.portrait(item->title, (Rectangle){x, middle - size / 2, size, size}))
        chat.style.icon(OFFICE_ICON_DIRECTORY, (Rectangle){x + (size - icon) / 2, middle - icon / 2, icon, icon});
    x += size + cell;
    int columns = ((int)(area.x + area.width) - pad - x) / cell, state = (int)strlen(item->pill) + 2;
    const Badge self = {"YOU", theme->accent, theme->accent_border, theme->accent_text};
    int self_columns = item->self ? (int)strlen(self.label) + 2 : 0, name = min_int(office_ui_columns(item->title), columns - state - self_columns - 2);
    if (name > 0) office_ui_text(ui, item->title, x, y, name, theme->heading);
    int at = x + (max_int(name, 0) + 1) * cell;
    if (item->self) {
        draw_badge(ui, &self, at, y + line / 2, self_columns);
        at += (self_columns + 1) * cell;
    }
    Badge badge = state_badge(item->state);
    badge.label = item->pill;
    draw_badge(ui, &badge, at, y + line / 2, state);
    uint32_t desk = chat.style.agent_desk(item->id);
    const char *manager = item->parent ? chat.style.agent_name(item->parent) : NULL;
    char place[OFFICE_TOOL_TEXT_CAP];
    snprintf(place, sizeof place, "%s \u00b7 %s%s", desk ? TextFormat("Desk %u", desk) : "Left the office",
             item->parent ? "Reports to " : "Boss", !item->parent ? "" : manager != NULL ? manager : UNKNOWN_AGENT_NAME);
    office_ui_text(ui, place, x, y + line, columns, theme->text);
    office_ui_text(ui, item->detail, x, y + 2 * line, columns, theme->muted);
}

/* The state, the number, the command, and the owner of a job. */
static void draw_job(const Office_UI *ui, const Office_Tool_Item *item, Rectangle area) {
    const Office_Theme *theme = office_theme();
    int cell = ui->editing.cell_width, line = ui->editing.line_height, pad = ui->border + CARD_GAP;
    office_ui_box(ui, area, theme->tool_border, theme->tool);
    int x = (int)area.x + pad, y = (int)area.y + pad, right = (int)(area.x + area.width) - pad;
    Badge badge = state_badge(item->state);
    badge.label = item->pill;
    draw_badge(ui, &badge, x, y + line / 2, PILL_COLUMNS);
    x += (PILL_COLUMNS + 1) * cell;
    // An agent sees only its own jobs.
    const char *owner = chat.style.agent_name(chat.agent);
    int columns = owner != NULL ? office_ui_columns(owner) : 0;
    if (columns && right - x > 3 * columns * cell) {
        right -= columns * cell;
        office_ui_text(ui, owner, right, y, columns, theme->muted);
        right -= cell;
    }
    char number[16];
    int used = snprintf(number, sizeof number, "#%u", item->id);
    office_ui_text(ui, number, x, y, used, theme->tool_accent);
    x += (used + 1) * cell;
    if (right > x) office_ui_text(ui, item->title, x, y, (right - x) / cell, theme->text);
}

/* The name and the path of a file. Returns true for a click on Open. */
static bool draw_file(const Office_UI *ui, const Office_Tool_Item *item, Rectangle area, Rectangle view, bool enabled, bool *over) {
    const Office_Theme *theme = office_theme();
    int cell = ui->editing.cell_width, line = ui->editing.line_height, pad = ui->border + CARD_GAP;
    office_ui_box(ui, area, theme->tool_border, theme->tool);
    int x = (int)area.x + pad, y = (int)area.y + pad, right = (int)(area.x + area.width) - pad;
    bool open = draw_action(ui, OPEN_LABEL, OPEN_LABEL, right, y + line / 2, view, enabled, over);
    int columns = (right - x) / cell - action_columns(OPEN_LABEL) - 1;
    if (columns > 0) {
        office_ui_text(ui, item->title, x, y, columns, theme->heading);
        office_ui_text(ui, item->detail, x, y + line, columns, theme->muted);
    }
    return open;
}

static void draw_items(const Office_UI *ui, const Entry *entry, Rectangle area, Rectangle view, bool enabled, bool *over) {
    const Office_Tool_Item *items = (const Office_Tool_Item *)entry->items.items;
    int width = ((int)area.width - (entry->roster - 1) * CARD_GAP) / entry->roster;
    for (size_t i = 0; i < entry->items.count; ++i) {
        int height = item_height(ui, &items[i]), column = (int)i % entry->roster, row = (int)i / entry->roster;
        Rectangle card = {area.x + column * (width + CARD_GAP), area.y + row * (height + CARD_GAP), width, height};
        if (!CheckCollisionRecs(card, view)) continue;
        if (chat.info.item_count < OFFICE_CHAT_ITEMS) {
            chat.info.items[chat.info.item_count].title = items[i].title;
            chat.info.items[chat.info.item_count++].pill = items[i].pill;
        }
        if (items[i].kind == OFFICE_ITEM_AGENT) draw_agent(ui, &items[i], card);
        else if (items[i].kind == OFFICE_ITEM_JOB) draw_job(ui, &items[i], card);
        else if (draw_file(ui, &items[i], card, view, enabled, over)) open_file(entry, i);
    }
}

/* The terminal below an open card, with a bar that names its content. A click copies the text. */
static void draw_details(const Office_UI *ui, const Entry *entry, Rectangle view, int y, bool enabled) {
    const Office_Theme *theme = office_theme();
    const Ink ink = {theme->term_text, Fade(theme->term_text, 0.6f), theme->term_strong, theme->diff_hunk, theme->term_bar, theme->tool_border};
    int cell = ui->editing.cell_width, indent = (entry->in_group ? CARET_COLUMNS : 0) * cell, bar = bar_height(ui), b = ui->border;
    Rectangle area = {view.x + indent, y, view.width - indent, details_height(ui, entry)};
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), GetCollisionRec(area, view));
    DrawRectangleRec(area, hover ? theme->tool_accent : theme->tool_border);
    DrawRectangleRec((Rectangle){area.x + b, area.y, area.width - 2 * b, area.height - b}, theme->term);
    DrawRectangleRec((Rectangle){area.x + b, area.y, area.width - 2 * b, bar}, theme->term_bar);
    int x = (int)area.x + text_pad(ui), right = (int)(area.x + area.width) - text_pad(ui), top = y + (bar - ui->editing.line_height) / 2;
    int fact = office_ui_columns(entry->body.fact), space = (right - x) / cell - fact - 1;
    office_ui_text(ui, entry->body.fact, right - fact * cell, top, fact, theme->term_strong);
    if (space > 0) office_ui_text(ui, entry->body.title, x, top, space, theme->term_text);
    int items = items_height(ui, entry);
    bool over = false;
    draw_items(ui, entry, (Rectangle){x, y + bar + TEXT_PAD, right - x, items}, view, enabled, &over);
    draw_glyphs(ui, entry, &ink, view, x, y + bar + TEXT_PAD + (items ? items + GAP : 0), right);
    if (hover && !over) office_cues_point(area);
    if (hover && !over && ui_mouse_pressed(MOUSE_BUTTON_LEFT) && copy_entry(entry)) chat.notice = COPIED;
}

/* A message between two agents. It is always open. */
static void draw_memo(const Office_UI *ui, const Entry *entry, Rectangle view, int y, bool enabled) {
    const Office_Chat_Style *style = &chat.style;
    const Office_Memo_Colors *colors = entry->outgoing ? &style->memo_out : &style->memo_in;
    int cell = ui->editing.cell_width, line = ui->editing.line_height, height = memo_head(ui), b = ui->border, pad = text_pad(ui);
    Rectangle area = {view.x, y, view.width, entry_height(ui, entry)};
    office_ui_box(ui, area, colors->border, colors->fill);
    DrawRectangle((int)area.x + b, y + b, (int)area.width - 2 * b, height - 2 * b, colors->head);
    DrawRectangle((int)area.x + b, y + height - b, (int)area.width - 2 * b, max_int(b / 2, 1), colors->border);
    int x = (int)area.x + pad, right = (int)(area.x + area.width) - pad, cy = y + height / 2;
    if (style->work) {
        int size = portrait_size(ui), icon = office_ui_icon_size(ui);
        if (!style->portrait(entry->tool.target, (Rectangle){x, y + b, size, size}))
            style->icon(OFFICE_ICON_MEMO, (Rectangle){x + (size - icon) / 2, cy - icon / 2, icon, icon});
        x += size + cell;
    }
    const Badge tag = {entry->outgoing ? "SENT" : "MEMO", colors->fill, colors->border, colors->text};
    int columns = office_ui_columns(tag.label) + 2;
    draw_badge(ui, &tag, x, cy, columns);
    x += (columns + 1) * cell;
    if (style->work) {
        draw_copy(ui, entry, right, cy - line / 2, view, enabled);
        right -= (action_columns(COPY_LABEL) + 1) * cell;
    }
    // A delivered message needs no more words.
    if (entry->state != AGENT_TOOL_COMPLETE) {
        const Badge state = state_badge(entry->state);
        right -= STATE_COLUMNS * cell;
        draw_badge(ui, &state, right, cy, STATE_COLUMNS);
        right -= cell;
    }
    const char *at = message_time(entry);
    int used = office_ui_columns(at);
    if (used && right - x > 3 * used * cell) {
        right -= used * cell;
        office_ui_text(ui, at, right, cy - line / 2, used, colors->text);
        right -= cell;
    }
    note_time(entry, cy, view);
    if (right > x) office_ui_text(ui, TextFormat("%s -> %s", entry->tool.target, entry->tool.note), x, cy - line / 2, (right - x) / cell, colors->text);
    const Ink ink = {style->text, style->muted, colors->text, colors->text, colors->head, colors->border};
    draw_glyphs(ui, entry, &ink, view, (int)area.x + pad, y + height + TEXT_PAD, (int)(area.x + area.width) - pad);
}

/* Returns the serial of the card that the user clicked, or zero. */
static uint64_t draw_entry(const Office_UI *ui, const Entry *entry, Rectangle view, int y, bool enabled) {
    uint64_t clicked = 0;
    if (entry->kind == ENTRY_MESSAGE) {
        draw_message(ui, entry, view, y, enabled);
        return 0;
    }
    if (entry->kind == ENTRY_NOTE) {
        const Ink ink = message_ink(false);
        draw_glyphs(ui, entry, &ink, view, (int)view.x, y, (int)(view.x + view.width));
        return 0;
    }
    if (entry->kind == ENTRY_MEMO) {
        draw_memo(ui, entry, view, y, enabled);
        return 0;
    }
    if (entry->group) {
        if (draw_group(ui, entry, view, y, enabled)) clicked = entry->serial | GROUP_SERIAL;
        y += row_height(ui) + CARD_GAP;
    }
    if (entry->hidden) return clicked;
    char fact[TOOL_METADATA_CAP];
    snprintf(fact, sizeof fact, "%s", call_fact(&entry->body.display));
    const Office_Tool *tool = &entry->tool;
    Row row = {.name = tool->name, .icon = tool->icon, .label = tool->label, .target = tool->target, .note = tool->note, .fact = fact,
               .state = entry->state, .open = entry_open(entry), .indent = entry->in_group ? CARET_COLUMNS : 0};
    if (draw_row(ui, &row, view, y, enabled)) clicked = entry->serial;
    if (entry->rows || entry->items.count) draw_details(ui, entry, view, y + row_height(ui), enabled);
    return clicked;
}

/* Pixels scroll. All of the track takes the pointer, but the bar has the given width at its right end. */
static void draw_bar(const Office_UI *ui, Rectangle track, int width, int content, bool enabled, int *offset) {
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), track);
    Rectangle thumb = scroll_bar(track, track.height, content, ui->editing.line_height, hover, offset, content - (int)track.height);
    DrawRectangleRec((Rectangle){thumb.x + thumb.width - width, thumb.y, width, thumb.height}, chat.style.thumb);
}

static void draw_history(const Office_UI *ui, Rectangle area, bool enabled) {
    int line = ui->editing.line_height, bar = 2 * ui->border;
    chat.scroll_limit = max_int(chat.content - (int)area.height, 0);
    if (enabled) {
        if (CheckCollisionPointRec(ui_mouse_position(), area)) chat.scroll += (int)(ui_mouse_wheel() * WHEEL_ROWS * line);
        if (editor_key_step(KEY_PAGE_UP)) chat.scroll += (int)area.height - line;
        if (editor_key_step(KEY_PAGE_DOWN)) chat.scroll -= (int)area.height - line;
    }
    chat.scroll = clamp_int(chat.scroll, 0, chat.scroll_limit);
    if (chat.scroll_limit) {
        // The scroll counts from the end, but the bar counts from the start.
        chat.scroll = chat.scroll_limit - chat.scroll;
        chat.info.bar = (Rectangle){area.x + area.width - 2 * bar, area.y, 2 * bar, area.height};
        draw_bar(ui, chat.info.bar, bar, chat.content, enabled, &chat.scroll);
        chat.scroll = chat.scroll_limit - chat.scroll;
    }
    if (chat.entries.count == 0) {
        office_ui_text(ui, EMPTY_LABEL, area.x, area.y, (int)area.width / ui->editing.cell_width, chat.style.muted);
        return;
    }
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
    Rectangle view = area;
    view.width -= 2 * bar;
    int y = (int)area.y - chat.scroll_limit + chat.scroll;
    uint64_t clicked = 0;
    for (size_t i = 0; i < chat.entries.count && y < area.y + area.height; ++i) {
        const Entry *entry = &entries()[i];
        int height = block_height(ui, entry);
        y += gap_above(i);
        if (height && y + height > area.y) clicked |= draw_entry(ui, entry, view, y, enabled);
        y += height;
    }
    EndScissorMode();
    if (clicked) toggle_open(clicked);
}

/* Input */

/* Valid until the next call. Only the prefix if there is no memory for the text. */
static const char *prefixed(const char *prefix, const Aids_String_Builder *text) {
    const char *body = builder_text(text);
    chat.label.items.item_size = 1;
    aids_string_builder_clear(&chat.label);
    bool ok = aids_string_builder_append_slice(&chat.label, aids_string_slice_from_cstr(prefix)) == AIDS_OK &&
              aids_string_builder_append_slice(&chat.label, aids_string_slice_from_parts(
                  (const unsigned char *)body, strlen(body) + 1)) == AIDS_OK;
    if (ok) return builder_text(&chat.label);
    aids_string_builder_free(&chat.label); // A failed append keeps the old capacity without a buffer.
    return prefix;
}

static const char *option_text(const Agent_Question_Item *item, uint32_t option) {
    bool chosen = chat.answers[chat.page].choices & (1u << option);
    return prefixed(chosen ? "[x] " : "[ ] ", &item->options[option]);
}

static const char *question_text(void) {
    const Aids_String_Builder *text = &chat.question.items[chat.page].text;
    return chat.question.count > 1 ? prefixed(TextFormat("(%u/%u) ", chat.page + 1, chat.question.count), text) : builder_text(text);
}

/* A longer question scrolls. */
static int question_text_height(Office_UI *ui, int content) {
    return min_int(content, QUESTION_ROWS * ui->editing.line_height);
}

static int draw_question_text(Office_UI *ui, int x, int y, int width, bool enabled) {
    int content = office_ui_wrapped_height(ui, question_text(), width), height = question_text_height(ui, content);
    if (content == height) {
        office_ui_draw_wrapped(ui, question_text(), x, y, width, chat.style.card_text);
        return height;
    }
    Rectangle area = {x, y, width, height};
    if (enabled && CheckCollisionPointRec(ui_mouse_position(), area))
        chat.question_scroll -= (int)(ui_mouse_wheel() * WHEEL_ROWS) * ui->editing.line_height;
    chat.question_scroll = clamp_int(chat.question_scroll, 0, content - height);
    // The bar is in the space beside the text.
    chat.info.question_bar = (Rectangle){x + width - TEXT_PAD, y, 2 * TEXT_PAD, height};
    draw_bar(ui, chat.info.question_bar, TEXT_PAD, content, enabled, &chat.question_scroll);
    BeginScissorMode(x, y, width, height);
    office_ui_draw_wrapped(ui, question_text(), x, y - chat.question_scroll, width, chat.style.card_text);
    EndScissorMode();
    return height;
}

/* The microphone is beside the text field of the answer. */
static int answer_width(const Office_UI *ui, int width) {
    return width - 2 * ui->border - GAP - office_ui_button_width(ui, MIC_LABEL);
}

static int question_height(Office_UI *ui, int width) {
    const Agent_Question_Item *item = &chat.question.items[chat.page];
    int pad = text_pad(ui);
    width -= 2 * pad;
    int height = 2 * pad + question_text_height(ui, office_ui_wrapped_height(ui, question_text(), width));
    if (item->count) height += GAP;
    for (uint32_t i = 0; i < item->count; ++i) height += office_ui_cut_height(ui, option_text(item, i), width - 2 * GAP, OPTION_ROWS);
    if (item->freeform) {
        editor_layout(&ui->editing, &chat.answer_layout, builder_text(&chat.answers[chat.page].text), 0,
                      answer_width(ui, width), true, &chat.answers[chat.page].text);
        height += (int)chat.answer_layout.rect.height + GAP;
    }
    return height + GAP + office_ui_button_height(ui);
}

static bool question_complete(void) {
    for (uint32_t i = 0; i < chat.question.count; ++i) {
        Aids_String_Slice typed = builder_slice(&chat.answers[i].text);
        aids_string_slice_trim(&typed);
        if (!chat.answers[i].choices && !typed.len) return false;
    }
    return true;
}

static void toggle_choice(uint32_t option) {
    uint32_t bit = 1u << option, *choices = &chat.answers[chat.page].choices;
    *choices = chat.question.items[chat.page].multiple ? *choices ^ bit : *choices & bit ? 0 : bit;
}

/* Up and Down move between the options and the text field. Space selects an option. */
static void question_keys(const Agent_Question_Item *item) {
    Editor *editor = &chat.answer_editor;
    if (!item->count) return;
    if (editor_key_step(KEY_UP)) {
        if (editor->focused) {
            if (ui_shift_down() || editor->caret != 0) return;
            editor->focused = false;
            chat.cursor = item->count - 1;
        } else if (chat.cursor) --chat.cursor;
    } else if (!editor->focused && editor_key_step(KEY_DOWN)) {
        if (chat.cursor + 1 < item->count) ++chat.cursor;
        else if (item->freeform) {
            editor->focused = true;
            editor->blink_start = GetTime();
        }
    }
    if (!editor->focused && ui_key_pressed(KEY_SPACE)) toggle_choice(chat.cursor);
}

static bool turn_running(const Agent_Summary *agent) {
    return agent->busy == AGENT_ACTIVE || agent->busy == AGENT_REDIRECTING;
}

static void draw_question(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle area, bool enabled) {
    const Agent_Question_Item *item = &chat.question.items[chat.page];
    if (enabled) question_keys(item);
    int button_height = office_ui_button_height(ui), pad = text_pad(ui);
    office_ui_box(ui, (Rectangle){area.x, area.y, area.width, area.height - button_height - GAP}, chat.style.card_border, chat.style.card);
    int x = (int)area.x + pad, y = (int)area.y + pad, width = (int)area.width - 2 * pad;
    y += draw_question_text(ui, x, y, width, enabled) + (item->count ? GAP : 0);
    for (uint32_t i = 0; i < item->count; ++i) {
        Rectangle row = {x, y, width, office_ui_cut_height(ui, option_text(item, i), width - 2 * GAP, OPTION_ROWS)};
        bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), row);
        if (hover) office_cues_point(row);
        if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) {
            chat.cursor = i;
            chat.answer_editor.focused = false;
            toggle_choice(i);
        }
        bool chosen = chat.answers[chat.page].choices & (1u << i);
        if (chosen || hover) DrawRectangleRec(row, chosen ? chat.style.card_chosen : chat.style.card_hover);
        if (!chat.answer_editor.focused && chat.cursor == i) DrawRectangleLinesEx(row, ui->border, chat.style.card_text);
        office_ui_draw_cut(ui, option_text(item, i), x + GAP, y, width - 2 * GAP, OPTION_ROWS, chat.style.card_text);
        y += (int)row.height;
    }
    if (item->freeform) {
        Text_Layout *layout = &chat.answer_layout;
        Aids_String_Builder *text = &chat.answers[chat.page].text;
        Editor *editor = &chat.answer_editor;
        bool focused = editor->focused;
        y += GAP + (int)layout->rect.height;
        layout->rect.x = x + ui->border;
        editor_update(&ui->editing, editor, (Text_Buffer){.grow = text}, layout, y, answer_width(ui, width), enabled, true, NULL);
        if (!enabled || !item->count) editor->focused = focused || !item->count;
        int row = field_row(ui, layout), microphone = office_ui_button_width(ui, MIC_LABEL);
        bool dictated = office_voice_active();
        draw_microphone(ui, (Rectangle){x + width - microphone, y - row, microphone, row}, enabled);
        if (office_voice_active() && !dictated) editor->focused = true;
        draw_field(ui, editor, layout, builder_text(text), ANSWER_PLACEHOLDER);
    } else if (office_voice_active()) {
        // The dictation goes on for the answer on another page.
        int microphone = office_ui_button_width(ui, MIC_LABEL);
        draw_microphone(ui, (Rectangle){area.x + (area.width - microphone) / 2, area.y + area.height - button_height,
                                        microphone, button_height}, enabled);
    }
    // The manager takes an answer only after the turn of the question ended.
    bool ready = enabled && !agent->busy, last = chat.page + 1 == chat.question.count;
    bool complete = question_complete() && !office_voice_active();
    bool enter = enabled && !ui_shift_down() && ui_enter_pressed(), tab = enabled && ui_key_pressed(KEY_TAB);
    int size = office_ui_button_width(ui, DISMISS_LABEL);
    x = (int)area.x;
    y = (int)(area.y + area.height) - button_height;
    Rectangle left = {x, y, size, button_height};
    bool running = turn_running(agent);
    bool stop = running && chat.style.button(ui, STOP_LABEL, left, enabled, OFFICE_CHAT_BUTTON_DANGER);
    bool dismiss = !running && chat.style.button(ui, DISMISS_LABEL, left, ready, OFFICE_CHAT_BUTTON);
    bool back = chat.page > 0 &&
                chat.style.button(ui, BACK_LABEL, (Rectangle){x + size + GAP, y, size, button_height}, enabled, OFFICE_CHAT_BUTTON);
    Rectangle right = {x + area.width - size, y, size, button_height};
    bool forward = chat.style.button(ui, last ? SUBMIT_LABEL : NEXT_LABEL, right, last ? ready && complete : enabled,
                                     OFFICE_CHAT_BUTTON_PRIMARY);
    if (stop) {
        send_request(ui, spaces, (Agent_Request){.command = AGENT_CANCEL});
        return;
    }
    if (dismiss) office_voice_cancel();
    if (dismiss || (last && ready && complete && (forward || enter))) {
        Agent_Request request = {.command = dismiss ? AGENT_DISMISS_QUESTION : AGENT_ANSWER, .question_id = chat.question.id};
        for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i)
            request.answers[i] = (Agent_Question_Answer){chat.answers[i].choices, builder_text(&chat.answers[i].text)};
        if (send_request(ui, spaces, request)) {
            chat.scroll = 0;
            if (!dismiss) office_cues_send();
        }
    } else if (chat.page > 0 && (back || (tab && ui_shift_down()))) {
        question_page(chat.page - 1);
    } else if (!last && (forward || enter || (tab && !ui_shift_down()))) {
        question_page(chat.page + 1);
    }
}

static int composer_buttons(const Office_UI *ui) {
    return 2 * GAP + office_ui_button_width(ui, MIC_LABEL) + office_ui_button_width(ui, SEND_LABEL);
}

static void draw_composer(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle area, bool enabled) {
    int bottom = (int)(area.y + area.height), right = (int)(area.x + area.width);
    chat.layout.rect.x = area.x + ui->border;
    editor_update(&ui->editing, &chat.editor, (Text_Buffer){.grow = &chat.draft}, &chat.layout, bottom,
                  (int)area.width - composer_buttons(ui) - 2 * ui->border, enabled, true, NULL);
    chat.editor.focused = true;  // The only text field.
    draw_field(ui, &chat.editor, &chat.layout, builder_text(&chat.draft),
               TextFormat("Say something to %s...", agent->name));
    int row = field_row(ui, &chat.layout), send = office_ui_button_width(ui, SEND_LABEL);
    int microphone = office_ui_button_width(ui, MIC_LABEL);
    chat.info.send = (Rectangle){right - send, bottom - row, send, row};
    draw_microphone(ui, (Rectangle){right - send - GAP - microphone, bottom - row, microphone, row}, enabled);
    Aids_String_Slice prompt = builder_slice(&chat.draft);
    aids_string_slice_trim(&prompt);
    bool enter = enabled && !ui_shift_down() && ui_enter_pressed();
    if (enter && office_voice_recording()) {
        toggle_dictation();
        chat.voice_sends = true;
        return;
    }
    // The button stops the turn until there is a prompt to send.
    chat.info.stops = turn_running(agent) && !prompt.len;
    if (chat.info.stops) {
        if (chat.style.button(ui, STOP_LABEL, chat.info.send, enabled, OFFICE_CHAT_BUTTON_DANGER) &&
            GetTime() - chat.send_clicked_at >= STOP_AFTER_SEND_SECONDS)
            send_request(ui, spaces, (Agent_Request){.command = AGENT_CANCEL});
        return;
    }
    bool pressed = chat.style.button(ui, SEND_LABEL, chat.info.send, enabled && prompt.len && !office_voice_active(), OFFICE_CHAT_BUTTON_PRIMARY);
    if (pressed) chat.send_clicked_at = GetTime();
    if (pressed || enter) send_draft(ui, spaces);
}

/* Frame */

void office_chat_begin(Office_UI *ui, Agent_Namespaces *spaces, const Office_Chat_Style *style) {
    chat.style = *style;
    chat.info = (Office_Chat_Info){0};
    if (GetTime() >= chat.next_refresh)
        send_request(ui, spaces, (Agent_Request){.command = AGENT_LIST});
    poll_dictation(ui, spaces);
}

int office_chat_input_height(Office_UI *ui, int width) {
    if (chat.question.id != 0) return question_height(ui, width);
    editor_layout(&ui->editing, &chat.layout, builder_text(&chat.draft), 0, width - composer_buttons(ui) - 2 * ui->border, true, &chat.draft);
    return (int)chat.layout.rect.height;
}

void office_chat_update(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent,
                        Rectangle history, Rectangle input, bool enabled) {
    if (history.height > 0) draw_history(ui, history, enabled);
    if (chat.question.id != 0) draw_question(ui, spaces, agent, input, enabled);
    else draw_composer(ui, spaces, agent, input, enabled);
    if (chat.notice != NULL && strcmp(chat.notice, COPIED) != 0) office_cues_error(chat.notice);
}
