#include "office_ui_chat.h"

#include "../agent/chat_markdown.h"
#include "../agent/chat_tool.h"
#include "../agent/chat_transcript.h"
#include "office_ui_voice.h"

#include <json-c/json.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REFRESH_SECONDS 0.1
#define GAP 6
#define TEXT_PAD 4    // Inside the border of a message or a question.
#define MESSAGE_WIDTH_PART 0.9f
#define WHEEL_ROWS 3
#define SCROLL_THUMB_MIN 12
#define GROUP_MIN 4   // A longer run of calls is one row until the user opens it.
#define GROUP_SERIAL (UINT64_C(1) << 63) // Marks the serial of a group.
#define FILES_SERIAL (UINT64_C(1) << 62)
#define TITLE_CAP 96
#define PREVIEW_CAP 256
#define DETAIL_LIMIT 32768 // Bytes of output of one call.
#define DETAIL_CUT "\n(The rest of the output is not shown.)"
#define CARET_COLUMNS 2

/* Styles of a glyph next to those of chat_markdown.h. */
#define GLYPH_ADDED (1u << 24)
#define GLYPH_REMOVED (1u << 25)

#define DISMISS_LABEL "Dismiss"
#define BACK_LABEL "Back"
#define NEXT_LABEL "Next"
#define SUBMIT_LABEL "Submit"
#define SEND_LABEL "Send"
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
#define DRAFT_LOAD_FAILED "Could not read the saved text."
#define UNSENT_FAILED "Could not restore the unsent prompt."
#define FIELD_CHANGED "Dictation stopped because the text field changed."
#define COPIED "Copied."
#define COPY_FAILED "Could not copy the text."
#define BTW_REFUSED AGENT_BTW_COMMAND " is available only on the computer of the agent."

typedef enum {
    ENTRY_MESSAGE,  // From the user or the agent.
    ENTRY_NOTE,     // Plain text without a box.
    ENTRY_CALL,     // The rest are rows that open with a click.
    ENTRY_PEER,
    ENTRY_BTW,
    ENTRY_FILES,
} Entry_Kind;

/* One record of the transcript. */
typedef struct {
    size_t start, end;
    Entry_Kind kind;
    bool user, queued;
    uint64_t serial;
    Agent_Tool_State state;
    char title[TITLE_CAP], preview[PREVIEW_CAP];
    Tool_Display display;
    bool laid_out;
    Aids_Array glyphs;  // Markdown_Glyph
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
    double next_refresh;

    Aids_String_Builder transcript, delta;
    uint64_t history_end, history_revision;
    Aids_Array entries;
    Aids_Array opened;  // Serials of the open rows.
    bool toggled;       // Keep the row of the last click in place.
    int columns;        // The layout width of the messages.
    int scroll, scroll_limit, content;

    Aids_String_Builder draft;
    Editor editor;
    Text_Layout layout;

    Agent_Question question;
    Answer answers[AGENT_QUESTION_LIMIT];
    uint32_t page, cursor;
    Editor answer_editor;
    Text_Layout answer_layout;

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

static void drop_entries(size_t end) {
    while (chat.entries.count && entries()[chat.entries.count - 1].end > end)
        aids_array_free(&entries()[--chat.entries.count].glyphs);
}

void office_chat_close(void) {
    office_voice_cancel();
    drop_entries(0);
    aids_array_free(&chat.entries);
    aids_array_free(&chat.opened);
    aids_string_builder_free(&chat.transcript);
    aids_string_builder_free(&chat.delta);
    aids_string_builder_free(&chat.draft);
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
    info.messages = info.tools = 0;
    for (size_t i = 0; i < chat.entries.count; ++i) {
        info.messages += entries()[i].kind == ENTRY_MESSAGE;
        info.tools += entries()[i].kind == ENTRY_CALL;
    }
    info.scroll = chat.scroll;
    info.scroll_limit = chat.scroll_limit;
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
    size_t count = json_object_is_type(files, json_type_array) ? json_object_array_length(files) : 0, used = 0;
    snprintf(entry->title, sizeof entry->title, "%s", count == 1 ? "File" : TextFormat("%zu files", count));
    for (size_t i = 0; i < count && used < sizeof entry->preview; ++i)
        used += (size_t)snprintf(entry->preview + used, sizeof entry->preview - used, "%s%s", i ? ", " : "", GetFileName(file_path(files, i)));
    entry->state = AGENT_TOOL_COMPLETE;
}

/* Every harness adds its own prefix to the tools of Clanker. */
static Aids_String_Slice tool_title(Aids_String_Slice name) {
    if (!chat_clanker_tool(name)) return name;
    for (size_t i = name.len; i-- > 1;)
        if (name.str[i] == '_' && name.str[i - 1] == '_') return aids_string_slice_from_parts(name.str + i + 1, name.len - i - 1);
    return name;
}

/* Fill the text of a row. Returns false for a record that has nothing to show. */
static bool read_entry(Entry *entry, const char *text) {
    const char *cursor = text + entry->start;
    Chat_Message message = chat_next_message(&cursor);
    Aids_String_Slice body = message.text;
    aids_string_slice_trim(&body);
    entry->serial = message.tool_serial;
    entry->state = message.tool_state;
    if (message.tool_name.len) {
        entry->kind = ENTRY_CALL;
        Aids_String_Slice title = tool_title(message.tool_name);
        copy_text(entry->title, sizeof entry->title, (const char *)title.str, title.len);
        copy_text(entry->preview, sizeof entry->preview, (const char *)message.preview.str, message.preview.len);
        return chat_tool_display(message.text, chat_tool_icon(message.tool_name), message.tool_state == AGENT_TOOL_FAILED,
                                 &entry->display, NULL);
    }
    if (message.peer || message.btw || message.files) {
        struct json_object *json = payload(message.text);
        if (message.files) {
            entry->kind = ENTRY_FILES;
            entry->serial = FILES_SERIAL | (entry->start + 1);  // A file record has no serial, but it never moves.
            describe_files(entry, json);
        } else if (message.peer) {
            const char *from = payload_text(json, AGENT_PEER_SENDER), *to = payload_text(json, AGENT_PEER_RECIPIENT);
            const char *said = payload_text(json, AGENT_PEER_TEXT);
            entry->kind = ENTRY_PEER;
            snprintf(entry->title, sizeof entry->title, "%s > %s", from ? from : UNKNOWN_AGENT_NAME, to ? to : UNKNOWN_AGENT_NAME);
            if (said) copy_text(entry->preview, sizeof entry->preview, said, strlen(said));
        } else {
            const char *question = payload_text(json, AGENT_BTW_QUESTION);
            entry->kind = ENTRY_BTW;
            snprintf(entry->title, sizeof entry->title, "%s", AGENT_BTW_COMMAND);
            if (question) copy_text(entry->preview, sizeof entry->preview, question, strlen(question));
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

static bool parse_entries(size_t changed_at) {
    drop_entries(changed_at);
    const char *text = builder_text(&chat.transcript);
    size_t at = chat.entries.count ? entries()[chat.entries.count - 1].end : 0;
    while (text[at] != '\0') {
        const char *next = strchr(text + at + 1, AGENT_RECORD_SEPARATOR);
        size_t end = next != NULL ? (size_t)(next - text) : at + strlen(text + at);
        Entry entry = {.start = at, .end = end, .glyphs.item_size = sizeof(Markdown_Glyph)};
        if (read_entry(&entry, text) && (chat.style.work || entry.kind == ENTRY_MESSAGE) &&
            aids_array_append(&chat.entries, &entry) != AIDS_OK) return false;
        at = end;
    }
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
    chat.answer_editor = (Editor){.focused = item->freeform && !item->count, .caret = end, .anchor = end,
                                    .blink_start = GetTime()};
}

static void update_question(Office_UI *ui, const Agent_Question *question) {
    bool changed = question->id != chat.question.id;
    if (changed && office_voice_active()) {
        office_voice_cancel();
        chat.notice = FIELD_CHANGED;
    }
    chat.question = *question;
    if (!changed || !question->id) return;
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
    bool action = request.command != AGENT_GET && request.command != AGENT_LIST;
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
        update_question(ui, &reply.question);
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

static void poll_dictation(Office_UI *ui) {
    if (!office_voice_active()) return;
    bool answer = chat.voice_question != 0;
    Text_Buffer field = {.grow = answer ? &chat.answers[chat.voice_page].text : &chat.draft};
    Editor *editor = !answer ? &chat.editor : chat.voice_page == chat.page ? &chat.answer_editor : NULL;
    const char *problem = office_voice_poll(ui, field, editor);
    if (problem != NULL) chat.notice = problem;
}

/* Ctrl+R does the same as a click. */
static void draw_microphone(const Office_UI *ui, Rectangle area, bool enabled) {
    bool recording = office_voice_recording(), waiting = office_voice_active() && !recording;
    bool shortcut = enabled && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && ui_key_pressed(KEY_R);
    chat.info.microphone = area;
    if (chat.style.button(ui, recording ? RECORDING_LABEL : waiting ? FINISHING_LABEL : MIC_LABEL, area, enabled && !waiting,
                          recording ? OFFICE_CHAT_BUTTON_RECORDING : OFFICE_CHAT_BUTTON) || shortcut) toggle_dictation();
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

static int message_height(const Office_UI *ui, const Entry *entry) {
    return (entry->rows + entry->queued) * ui->editing.line_height + 2 * text_pad(ui);
}

static bool is_row(const Entry *entry) {
    return entry->kind >= ENTRY_CALL;
}

static int row_height(const Office_UI *ui) {
    return ui->editing.line_height + ui->border;
}

static int entry_height(const Office_UI *ui, const Entry *entry) {
    if (entry->kind == ENTRY_MESSAGE) return message_height(ui, entry);
    if (entry->kind == ENTRY_NOTE) return entry->rows * ui->editing.line_height;
    int height = entry->hidden ? 0 : row_height(ui);
    return entry->rows ? height + entry->rows * ui->editing.line_height + 2 * TEXT_PAD : height;
}

/* Append literal text, broken at the last column. Returns the rows, or -1. */
static int layout_plain(Aids_String_Slice text, int columns, bool diff, Aids_Array *glyphs) {
    int row = 0, column = 0;
    unsigned style = 0;
    const char *bytes = (const char *)text.str;
    while (text.len && (bytes[text.len - 1] == '\n' || bytes[text.len - 1] == '\r')) --text.len;
    for (size_t at = 0; at < text.len;) {
        if (diff && (!at || bytes[at - 1] == '\n')) {
            const char *newline = memchr(bytes + at, '\n', text.len - at);
            Tool_Diff_Line line = chat_tool_diff_line(aids_string_slice_from_parts(
                text.str + at, newline ? (size_t)(newline - bytes) - at : text.len - at));
            style = line == DIFF_ADDED ? GLYPH_ADDED : line == DIFF_REMOVED ? GLYPH_REMOVED : line == DIFF_HEADER ? MARKDOWN_DIM : 0;
        }
        if (bytes[at] == '\n') {
            ++row;
            column = 0;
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

/* What an open row shows below it. */
static bool append_details(const Entry *entry, Aids_String_Builder *text) {
    if (entry->kind == ENTRY_CALL) {
        Tool_Display display;
        Chat_Message message = record(entry);
        size_t start = text->items.count;
        // The row cuts a long command.
        if (message.preview.len >= PREVIEW_CAP && (aids_string_builder_append_slice(text, message.preview) != AIDS_OK ||
                                                   aids_string_builder_append(text, "\n") != AIDS_OK)) return false;
        if (!chat_tool_display(message.text, chat_tool_icon(message.tool_name), message.tool_state == AGENT_TOOL_FAILED, &display, text))
            return false;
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
        size_t count = json_object_is_type(json, json_type_array) ? json_object_array_length(json) : 0;
        for (size_t i = 0; i < count; ++i) ok = ok && aids_string_builder_append(text, "%s\n", file_path(json, i)) == AIDS_OK;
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

static bool layout_details(Entry *entry, int columns) {
    Aids_String_Builder text;
    aids_string_builder_init(&text);
    bool ok = append_details(entry, &text);
    Aids_String_Slice slice = aids_string_slice_from_parts(text.items.items, text.items.count);
    bool plain = entry->kind == ENTRY_CALL || entry->kind == ENTRY_FILES;
    if (ok && slice.len) entry->rows = plain ? layout_plain(slice, columns, entry->display.diff, &entry->glyphs)
                                             : chat_markdown_layout(slice, columns, &entry->glyphs);
    aids_string_builder_free(&text);
    return ok;
}

/* Join long runs of calls into groups, and hide the calls of a closed group. */
static void arrange_groups(void) {
    Entry *items = entries();
    for (size_t first = 0; first < chat.entries.count;) {
        size_t end = first;
        while (end < chat.entries.count && (items[end].kind == ENTRY_CALL || items[end].kind == ENTRY_PEER)) ++end;
        bool group = end - first >= GROUP_MIN, open = group && is_open(items[first].serial | GROUP_SERIAL);
        for (size_t i = first; i < end; ++i) {
            items[i].group = group && i == first ? end - first : 0;
            items[i].in_group = group;
            items[i].hidden = group && !open;
        }
        first = end > first ? end : end + 1;
    }
}

/* The space above an entry. Rows of calls stay close to each other. */
static int gap_above(size_t i) {
    if (!i || (is_row(&entries()[i]) && is_row(&entries()[i - 1]))) return 0;
    return GAP;
}

static int block_height(const Office_UI *ui, const Entry *entry) {
    return entry_height(ui, entry) + (entry->group ? row_height(ui) : 0);
}

int office_chat_history_height(const Office_UI *ui, int width) {
    int cell = ui->editing.cell_width, content = 0;
    int message = max_int((int)(width * MESSAGE_WIDTH_PART - 2 * text_pad(ui)) / cell, 1);
    int details = max_int((width - 2 * TEXT_PAD) / cell - 2 * CARET_COLUMNS - 1, 1);
    arrange_groups();
    for (size_t i = 0; i < chat.entries.count; ++i) {
        Entry *entry = &entries()[i];
        bool shown = !is_row(entry) || (!entry->hidden && is_open(entry->serial));
        if (entry->laid_out != shown || width != chat.columns) {
            entry->glyphs.count = 0;
            entry->rows = 0;
            entry->laid_out = shown;
            if (shown && is_row(entry)) {
                if (!layout_details(entry, details)) entry->rows = -1;
            } else if (shown) {
                Aids_String_Slice text = record(entry).text;
                aids_string_slice_trim(&text);
                entry->rows = chat_markdown_layout(text, entry->kind == ENTRY_NOTE ? details : message, &entry->glyphs);
            }
            if (entry->rows < 0) {
                entry->rows = 1;
                entry->glyphs.count = 0;
                chat.notice = LAYOUT_FAILED;
            }
            entry->columns = entry->queued ? (int)sizeof QUEUED_LABEL - 1 : 1;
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

static void draw_glyph(const Office_UI *ui, Markdown_Glyph glyph, bool user, int x, int y, int right) {
    const Office_Chat_Style *style = &chat.style;
    int cell = ui->editing.cell_width, line = ui->editing.line_height, size = ui->font.baseSize;
    Color shade = user ? style->user_code : style->code;
    if (glyph.style & MARKDOWN_CODE_ROW) {
        DrawRectangle(x, y, right - x, line, shade);
        return;
    }
    if (glyph.style & MARKDOWN_RULE) {
        DrawRectangle(x, y + line / 2, right - x, 1, style->rule);
        return;
    }
    Color color = glyph.style & GLYPH_ADDED ? style->added : glyph.style & GLYPH_REMOVED ? style->removed :
                  glyph.style & MARKDOWN_LINK ? style->link : glyph.style & MARKDOWN_DIM ? style->muted :
                  user ? style->user_text : glyph.style & (MARKDOWN_HEADING | MARKDOWN_EM) ? style->strong : style->text;
    if (glyph.style & MARKDOWN_CODE) DrawRectangle(x, y, cell, line, shade);
    y += (line - size) / 2;
    DrawTextCodepoint(ui->font, glyph.codepoint, (Vector2){x, y}, size, color);
    if (glyph.style & MARKDOWN_STRONG) DrawTextCodepoint(ui->font, glyph.codepoint, (Vector2){x + 1, y}, size, color);
    if (glyph.style & MARKDOWN_LINK) DrawRectangle(x, y + size, cell, 1, color);
    if (glyph.style & MARKDOWN_STRIKE) DrawRectangle(x, y + size / 2, cell, 1, color);
}

static void draw_glyphs(const Office_UI *ui, const Entry *entry, Rectangle area, int x, int y, int right) {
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
        draw_glyph(ui, glyphs[i], entry->user, x + glyphs[i].column * ui->editing.cell_width, y + glyphs[i].row * line, right);
}

static void draw_message(const Office_UI *ui, const Entry *entry, Rectangle area, int y) {
    const Office_Chat_Style *style = &chat.style;
    int pad = text_pad(ui), width = entry->columns * ui->editing.cell_width + 2 * pad;
    int x = entry->user ? (int)(area.x + area.width) - width : (int)area.x;
    office_ui_box(ui, (Rectangle){x, y, width, message_height(ui, entry)}, entry->user ? style->user_border : style->agent_border,
                  entry->user ? style->user_fill : style->agent_fill);
    y += pad;
    if (entry->queued) {
        office_ui_text(ui, QUEUED_LABEL, x + pad, y, entry->columns, style->muted);
        y += ui->editing.line_height;
    }
    draw_glyphs(ui, entry, area, x + pad, y, x + width - pad);
}

static const char *state_label(Agent_Tool_State state, Color *color) {
    switch (state) {
    case AGENT_TOOL_RUNNING:
        *color = chat.style.active;
        return "[Running]";
    case AGENT_TOOL_COMPLETE:
        *color = chat.style.good;
        return "[Done]";
    case AGENT_TOOL_FAILED:
        *color = chat.style.failure;
        return "[Failed]";
    case AGENT_TOOL_UNFINISHED: break;
    }
    *color = chat.style.muted;
    return "[Stopped]";
}

/* A small triangle of pixels. It points right, or down when the row is open. */
static void draw_caret(const Office_UI *ui, int x, int cy, bool open) {
    int pixel = max_int(ui->border / 2, 1);
    for (int i = 0; i < 4; ++i) {
        int length = 2 * (4 - i) - 1;
        if (open) DrawRectangle(x + i * pixel, cy + (i - 2) * pixel, length * pixel, pixel, chat.style.strong);
        else DrawRectangle(x + (i + 1) * pixel, cy - (3 - i) * pixel, pixel, length * pixel, chat.style.strong);
    }
}

typedef struct {
    const char *name;  // For tests.
    const char *title, *preview, *meta, *state;
    Color state_color;
    bool open;
    int indent;
} Row;

/* One line: caret, title, preview, facts, and state. Returns true for a click. */
static bool draw_row(const Office_UI *ui, const Row *row, Rectangle view, int y, bool enabled) {
    const Office_Chat_Style *style = &chat.style;
    int cell = ui->editing.cell_width, line = ui->editing.line_height, height = row_height(ui);
    Rectangle area = {view.x + row->indent * cell, y, view.width - row->indent * cell, height};
    Rectangle visible = GetCollisionRec(area, view);
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), visible);
    if (visible.height > height / 2.0f && chat.info.row_count < OFFICE_CHAT_ROWS) {
        size_t i = chat.info.row_count++;
        chat.info.rows[i].title = row->name;
        chat.info.rows[i].area = visible;
        chat.info.rows[i].open = row->open;
    }
    if (hover || row->open) DrawRectangleRec(area, style->row_hover);
    DrawRectangle((int)area.x, y, ui->border, height, row->state_color);
    int x = (int)area.x + ui->border + cell / 2, right = (int)(area.x + area.width) - cell / 2;
    draw_caret(ui, x, y + height / 2, row->open);
    x += CARET_COLUMNS * cell;
    y += (height - line) / 2;
    int columns = office_ui_columns(row->state);
    right -= columns * cell;
    office_ui_text(ui, row->state, right, y, columns, row->state_color);
    columns = office_ui_columns(row->meta);
    if (columns && right - x > 3 * columns * cell) {
        right -= (columns + 1) * cell;
        office_ui_text(ui, row->meta, right, y, columns, style->muted);
    }
    int space = (right - x) / cell - 1, title = min_int(office_ui_columns(row->title), space);
    if (title <= 0) return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
    office_ui_text(ui, row->title, x, y, title, style->text);
    if (space > title + 1) office_ui_text(ui, row->preview, x + (title + 1) * cell, y, space - title - 1, style->muted);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static const char *call_meta(const Tool_Display *display) {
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
    char title[TITLE_CAP], meta[TITLE_CAP];
    Row row = {.name = "Group", .open = is_open(first->serial | GROUP_SERIAL), .title = title, .meta = meta, .preview = running ? running->preview : ""};
    snprintf(title, sizeof title, "%zu tool calls", first->group);
    snprintf(meta, sizeof meta, "%s", failed ? TextFormat("%zu failed", failed) : "");
    row.state = state_label(running ? AGENT_TOOL_RUNNING : first[first->group - 1].state, &row.state_color);
    return draw_row(ui, &row, view, y, enabled);
}

static void draw_details(const Office_UI *ui, const Entry *entry, Rectangle view, int y, bool enabled) {
    int indent = (entry->in_group ? 2 : 1) * CARET_COLUMNS * ui->editing.cell_width;
    Rectangle area = {view.x + indent, y, view.width - indent, entry->rows * ui->editing.line_height + 2 * TEXT_PAD};
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), GetCollisionRec(area, view));
    DrawRectangleRec(area, hover ? chat.style.row_hover : chat.style.code);
    DrawRectangle((int)area.x, y, ui->border, (int)area.height, chat.style.rule);
    draw_glyphs(ui, entry, view, (int)area.x + ui->border + TEXT_PAD, y + TEXT_PAD, (int)(area.x + area.width) - TEXT_PAD);
    if (!hover || !ui_mouse_pressed(MOUSE_BUTTON_LEFT)) return;
    Aids_String_Builder text;
    aids_string_builder_init(&text);
    if (append_details(entry, &text) && aids_string_builder_appendc(&text, '\0') == AIDS_OK) {
        SetClipboardText((const char *)text.items.items);
        chat.notice = COPIED;
    } else chat.notice = COPY_FAILED;
    aids_string_builder_free(&text);
}

/* Returns the serial of the row that the user clicked, or zero. */
static uint64_t draw_entry(const Office_UI *ui, const Entry *entry, Rectangle view, int y, bool enabled) {
    uint64_t clicked = 0;
    if (entry->kind == ENTRY_MESSAGE) {
        draw_message(ui, entry, view, y);
        return 0;
    }
    if (entry->kind == ENTRY_NOTE) {
        draw_glyphs(ui, entry, view, (int)view.x, y, (int)(view.x + view.width));
        return 0;
    }
    if (entry->group) {
        if (draw_group(ui, entry, view, y, enabled)) clicked = entry->serial | GROUP_SERIAL;
        y += row_height(ui);
    }
    if (entry->hidden) return clicked;
    char meta[TOOL_METADATA_CAP];
    snprintf(meta, sizeof meta, "%s", call_meta(&entry->display));
    Row row = {.name = entry->title, .title = entry->title, .preview = entry->preview, .meta = meta, .open = is_open(entry->serial),
               .indent = entry->in_group ? CARET_COLUMNS : 0};
    row.state = state_label(entry->state, &row.state_color);
    if (draw_row(ui, &row, view, y, enabled)) clicked = entry->serial;
    if (entry->rows) draw_details(ui, entry, view, y + row_height(ui), enabled);
    return clicked;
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
    if (chat.scroll_limit) {
        float thumb = area.height * area.height / chat.content;
        if (thumb < SCROLL_THUMB_MIN) thumb = SCROLL_THUMB_MIN;
        float offset = (area.height - thumb) * (chat.scroll_limit - chat.scroll) / chat.scroll_limit;
        DrawRectangleRec((Rectangle){area.x + area.width - bar, area.y + offset, bar, thumb}, chat.style.thumb);
    }
}

/* Input */

static const char *option_text(const Agent_Question_Item *item, uint32_t option) {
    bool chosen = chat.answers[chat.page].choices & (1u << option);
    return TextFormat("[%s] %s", chosen ? "x" : " ", item->options[option]);
}

static const char *question_text(void) {
    const char *text = chat.question.items[chat.page].text;
    return chat.question.count > 1 ? TextFormat("(%u/%u) %s", chat.page + 1, chat.question.count, text) : text;
}

/* The microphone is beside the text field of the answer. */
static int answer_width(const Office_UI *ui, int width) {
    return width - 2 * ui->border - GAP - office_ui_button_width(ui, MIC_LABEL);
}

static int question_height(Office_UI *ui, int width) {
    const Agent_Question_Item *item = &chat.question.items[chat.page];
    int pad = text_pad(ui);
    width -= 2 * pad;
    int height = 2 * pad + office_ui_wrapped_height(ui, question_text(), width);
    if (item->count) height += GAP;
    for (uint32_t i = 0; i < item->count; ++i) height += office_ui_wrapped_height(ui, option_text(item, i), width - 2 * GAP);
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
            if (editor_shift_down() || editor->caret != 0) return;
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

static void draw_question(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle area, bool enabled) {
    const Agent_Question_Item *item = &chat.question.items[chat.page];
    if (enabled) question_keys(item);
    int button_height = office_ui_button_height(ui), pad = text_pad(ui);
    office_ui_box(ui, (Rectangle){area.x, area.y, area.width, area.height - button_height - GAP}, chat.style.card_border, chat.style.card);
    int x = (int)area.x + pad, y = (int)area.y + pad, width = (int)area.width - 2 * pad;
    office_ui_draw_wrapped(ui, question_text(), x, y, width, chat.style.card_text);
    y += office_ui_wrapped_height(ui, question_text(), width) + (item->count ? GAP : 0);
    for (uint32_t i = 0; i < item->count; ++i) {
        Rectangle row = {x, y, width, office_ui_wrapped_height(ui, option_text(item, i), width - 2 * GAP)};
        bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), row);
        if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) {
            chat.cursor = i;
            chat.answer_editor.focused = false;
            toggle_choice(i);
        }
        bool chosen = chat.answers[chat.page].choices & (1u << i);
        if (chosen || hover) DrawRectangleRec(row, chosen ? chat.style.card_chosen : chat.style.card_hover);
        if (!chat.answer_editor.focused && chat.cursor == i) DrawRectangleLinesEx(row, ui->border, chat.style.card_text);
        office_ui_draw_wrapped(ui, option_text(item, i), x + GAP, y, width - 2 * GAP, chat.style.card_text);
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
    bool enter = enabled && !editor_shift_down() && ui_enter_pressed(), tab = enabled && ui_key_pressed(KEY_TAB);
    int size = office_ui_button_width(ui, DISMISS_LABEL);
    x = (int)area.x;
    y = (int)(area.y + area.height) - button_height;
    bool dismiss = chat.style.button(ui, DISMISS_LABEL, (Rectangle){x, y, size, button_height}, ready, OFFICE_CHAT_BUTTON);
    bool back = chat.page > 0 &&
                chat.style.button(ui, BACK_LABEL, (Rectangle){x + size + GAP, y, size, button_height}, enabled, OFFICE_CHAT_BUTTON);
    Rectangle right = {x + area.width - size, y, size, button_height};
    bool forward = chat.style.button(ui, last ? SUBMIT_LABEL : NEXT_LABEL, right, last ? ready && complete : enabled,
                                     OFFICE_CHAT_BUTTON_PRIMARY);
    if (dismiss) office_voice_cancel();
    if (dismiss || (last && ready && complete && (forward || enter))) {
        Agent_Request request = {.command = dismiss ? AGENT_DISMISS_QUESTION : AGENT_ANSWER, .question_id = chat.question.id};
        for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i)
            request.answers[i] = (Agent_Question_Answer){chat.answers[i].choices, builder_text(&chat.answers[i].text)};
        if (send_request(ui, spaces, request)) chat.scroll = 0;
    } else if (chat.page > 0 && (back || (tab && editor_shift_down()))) {
        question_page(chat.page - 1);
    } else if (!last && (forward || enter || (tab && !editor_shift_down()))) {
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
    bool pressed = chat.style.button(ui, SEND_LABEL, chat.info.send, enabled && prompt.len && !office_voice_active(), OFFICE_CHAT_BUTTON_PRIMARY);
    if (pressed || (enabled && !editor_shift_down() && ui_enter_pressed())) send_draft(ui, spaces);
}

/* Frame */

void office_chat_begin(Office_UI *ui, Agent_Namespaces *spaces, const Office_Chat_Style *style) {
    chat.style = *style;
    chat.info = (Office_Chat_Info){0};
    if (GetTime() >= chat.next_refresh)
        send_request(ui, spaces, (Agent_Request){.command = style->start_agent ? AGENT_GET : AGENT_LIST});
    poll_dictation(ui);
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
}

void office_chat_cancel_turn(Office_UI *ui, Agent_Namespaces *spaces) {
    send_request(ui, spaces, (Agent_Request){.command = AGENT_CANCEL});
}
