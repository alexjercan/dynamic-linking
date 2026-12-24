#include "office_ui_bubble.h"

#include "../agent/chat_markdown.h"
#include "office_theme.h"
#include "office_tooltip.h"

#include <stdlib.h>
#include <string.h>

#define REFRESH_SECONDS 0.1
#define PANEL_COLUMNS 62
#define PANEL_HEIGHT_PART 0.6f // Of the window. A long question can need more.
#define TAIL_STEPS 4
#define GAP 6
#define MESSAGE_PAD 5
#define MESSAGE_WIDTH_PART 0.9f
#define HISTORY_ROWS_MIN 3
#define WHEEL_ROWS 3
#define SCROLL_BAR_WIDTH 3
#define SCROLL_THUMB_MIN 12

#define CLOSE_LABEL "x"
#define STOP_LABEL "Stop"
#define DISMISS_LABEL "Dismiss"
#define BACK_LABEL "Back"
#define NEXT_LABEL "Next"
#define SUBMIT_LABEL "Submit"
#define QUEUED_LABEL "Queued"
#define EMPTY_LABEL "No messages yet"
#define PROMPT_PLACEHOLDER "Type a prompt..."
#define ANSWER_PLACEHOLDER "Type an answer..."

#define HISTORY_FAILED "Could not read the conversation."
#define LAYOUT_FAILED "Could not lay out the conversation."
#define DRAFT_LOAD_FAILED "Could not read the saved text."
#define UNSENT_FAILED "Could not restore the unsent prompt."
#define BTW_REFUSED AGENT_BTW_COMMAND " is not available in the Office."

typedef struct {
    size_t start, end;  // The record in the transcript.
    size_t prefix;
    bool user, queued;
    Aids_Array glyphs;  // Markdown_Glyph
    int rows, columns;
} Message;

typedef struct {
    uint32_t choices;
    Aids_String_Builder text;
} Answer;

static struct {
    uint32_t agent, folder;
    double next_refresh;
    bool opening;  // The click that opened the bubble must not use its controls.

    Aids_String_Builder transcript, delta;
    uint64_t history_end, history_revision;
    Aids_Array messages;
    int columns;   // The layout width of the messages.
    int scroll, scroll_limit, content;

    Aids_String_Builder draft;
    Editor editor;
    Text_Layout layout;

    Agent_Question question;
    Answer answers[AGENT_QUESTION_LIMIT];
    uint32_t page, cursor;
    Editor answer_editor;
    Text_Layout answer_layout;

    char status[AGENT_STATUS_CAP];
    const char *notice;
    Rectangle area, anchor;
} bubble;

static int max_int(int a, int b) { return a > b ? a : b; }
static int min_int(int a, int b) { return a < b ? a : b; }
static int clamp_int(int value, int low, int high) { return max_int(low, min_int(value, high)); }

static Message *messages(void) {
    return (Message *)bubble.messages.items;
}

static void drop_messages(size_t end) {
    while (bubble.messages.count && messages()[bubble.messages.count - 1].end > end)
        aids_array_free(&messages()[--bubble.messages.count].glyphs);
}

void office_bubble_unload(void) {
    drop_messages(0);
    aids_array_free(&bubble.messages);
    aids_string_builder_free(&bubble.transcript);
    aids_string_builder_free(&bubble.delta);
    aids_string_builder_free(&bubble.draft);
    for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i) aids_string_builder_free(&bubble.answers[i].text);
    editor_free_layout(&bubble.layout);
    editor_free_layout(&bubble.answer_layout);
    memset(&bubble, 0, sizeof bubble);
}

void office_bubble_save(const Agent_Namespaces *spaces) {
    if (bubble.agent == 0) return;
    Aids_String_Slice text = builder_slice(&bubble.draft);
    if (!agent_namespaces_draft_save(spaces, bubble.folder, bubble.agent, builder_text(&bubble.draft), text.len))
        TraceLog(LOG_ERROR, "OFFICE: Could not save the unsent text of agent %u", bubble.agent);
}

static bool set_text(Aids_String_Builder *target, const char *text, size_t size) {
    aids_string_builder_clear(target);
    return aids_string_builder_append_slice(target, aids_string_slice_from_parts((const unsigned char *)text, size)) == AIDS_OK &&
           aids_string_builder_appendc(target, '\0') == AIDS_OK;
}

void office_bubble_open(const Agent_Namespaces *spaces, uint32_t folder, uint32_t agent) {
    office_bubble_save(spaces);
    office_bubble_unload();
    if (agent == 0) return;
    bubble.agent = agent;
    bubble.folder = folder;
    bubble.opening = true;
    bubble.messages.item_size = sizeof(Message);
    aids_string_builder_init(&bubble.transcript);
    aids_string_builder_init(&bubble.delta);
    aids_string_builder_init(&bubble.draft);
    for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i) aids_string_builder_init(&bubble.answers[i].text);
    char *text = NULL;
    size_t size = 0;
    if (!agent_namespaces_draft_load(spaces, folder, agent, &text, &size) ||
        (text != NULL && !set_text(&bubble.draft, text, size))) bubble.notice = DRAFT_LOAD_FAILED;
    free(text);
    size = builder_slice(&bubble.draft).len;
    bubble.editor = (Editor){.focused = true, .caret = size, .anchor = size, .blink_start = GetTime()};
}

uint32_t office_bubble_agent(void) {
    return bubble.agent;
}

bool office_bubble_contains(Vector2 point) {
    return bubble.agent != 0 && CheckCollisionPointRec(point, bubble.area);
}

Office_Bubble_Info office_bubble_info(void) {
    return (Office_Bubble_Info){
        .area = bubble.area, .anchor = bubble.anchor, .messages = bubble.messages.count, .scroll = bubble.scroll,
        .scroll_limit = bubble.scroll_limit, .question = bubble.question.id, .notice = bubble.notice,
    };
}

/* Keep the records that the user and the agent said. The records of tools, files, jobs, and
 * other agents belong to the monitor on the desk. */
static bool said(const char *record, Message *message) {
    static const struct { const char *prefix; bool user, queued; } kinds[] = {
        {AGENT_TRANSCRIPT_USER, true, false},
        {AGENT_TRANSCRIPT_ASSISTANT, false, false},
        {AGENT_TRANSCRIPT_QUEUED, true, true},
    };
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; ++i) {
        size_t length = strlen(kinds[i].prefix);
        if (strncmp(record, kinds[i].prefix, length) != 0) continue;
        message->user = kinds[i].user;
        message->queued = kinds[i].queued;
        message->prefix = length;
        return true;
    }
    return false;
}

static Aids_String_Slice message_text(const Message *message) {
    const unsigned char *text = (const unsigned char *)builder_text(&bubble.transcript);
    size_t start = message->start + message->prefix;
    Aids_String_Slice slice = aids_string_slice_from_parts(text + start, message->end - start);
    aids_string_slice_trim(&slice);
    return slice;
}

static bool parse_messages(size_t changed_at) {
    drop_messages(changed_at);
    const char *text = builder_text(&bubble.transcript);
    size_t at = bubble.messages.count ? messages()[bubble.messages.count - 1].end : 0;
    while (text[at] != '\0') {
        const char *next = strchr(text + at + 1, AGENT_RECORD_SEPARATOR);
        size_t end = next != NULL ? (size_t)(next - text) : at + strlen(text + at);
        Message message = {.start = at, .end = end, .glyphs.item_size = sizeof(Markdown_Glyph)};
        if (said(text + at, &message) && message_text(&message).len &&
            aids_array_append(&bubble.messages, &message) != AIDS_OK) return false;
        at = end;
    }
    return true;
}

static bool update_transcript(const Agent_Reply *reply) {
    size_t at = reply->history_at, count = bubble.delta.items.count;
    Aids_Array *text = &bubble.transcript.items;
    size_t old = text->count ? text->count - 1 : 0;
    if (at > old) return false;
    if (at + count == old && (count == 0 || memcmp((char *)text->items + at, bubble.delta.items.items, count) == 0)) return true;
    text->count = at;
    bool ok = (count == 0 || aids_string_builder_append_slice(&bubble.transcript, aids_string_slice_from_parts(
                  bubble.delta.items.items, count)) == AIDS_OK) &&
              aids_string_builder_appendc(&bubble.transcript, '\0') == AIDS_OK;
    return ok && parse_messages(at);
}

static void question_page(uint32_t page) {
    const Agent_Question_Item *item = &bubble.question.items[page];
    size_t end = builder_slice(&bubble.answers[page].text).len;
    bubble.page = page;
    bubble.cursor = 0;
    bubble.answer_editor = (Editor){.focused = item->freeform && !item->count, .caret = end, .anchor = end,
                                    .blink_start = GetTime()};
}

static void update_question(Office_UI *ui, const Agent_Question *question) {
    bool changed = question->id != bubble.question.id;
    bubble.question = *question;
    if (!changed || !question->id) return;
    for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i) {
        bubble.answers[i].choices = 0;
        editor_clear_text(&ui->editing, &bubble.answers[i].text);
    }
    question_page(0);
}

/* The CLI could not take a prompt when it started. Put the prompt back before the new text. */
static void restore_unsent(Office_UI *ui, Aids_String_Slice unsent) {
    static const unsigned char newline = '\n';
    Editor start = {0};
    Text_Buffer field = {.grow = &bubble.draft};
    bool separate = builder_slice(&bubble.draft).len > 0;
    if (!editor_replace_selection(&ui->editing, &start, field, unsent) ||
        (separate && !editor_replace_selection(&ui->editing, &start, field, (Aids_String_Slice){(unsigned char *)&newline, 1}))) {
        bubble.notice = UNSENT_FAILED;
        return;
    }
    size_t end = builder_slice(&bubble.draft).len;
    bubble.editor.caret = bubble.editor.anchor = end;
}

/* Send a request and take the new part of the conversation. Returns true if the command worked. */
static bool send_request(Office_UI *ui, Agent_Namespaces *spaces, Agent_Request request) {
    request.id = bubble.agent;
    request.namespace_id = request.history_namespace = bubble.folder;
    request.history_id = bubble.agent;
    request.history_at = bubble.history_end;
    request.history_revision = bubble.history_revision;
    request.take_unsent = 1;
    bubble.next_refresh = GetTime() + REFRESH_SECONDS;
    bool action = request.command != AGENT_GET;
    if (action) bubble.notice = NULL;
    Agent_Reply reply;
    bool read = agent_namespaces_request(spaces, &request, &reply, &bubble.delta);
    if (read && reply.id == bubble.agent) {
        bubble.delta.items.count -= reply.unsent_size;
        Aids_String_Slice unsent = aids_string_slice_from_parts(
            (unsigned char *)bubble.delta.items.items + bubble.delta.items.count, reply.unsent_size);
        if (update_transcript(&reply)) {
            bubble.history_end = reply.history_end;
            bubble.history_revision = reply.history_revision;
        } else {
            // Read all of it again next time.
            drop_messages(0);
            aids_string_builder_clear(&bubble.transcript);
            bubble.history_end = bubble.history_revision = 0;
            read = false;
        }
        update_question(ui, &reply.question);
        if (unsent.len) restore_unsent(ui, unsent);
    }
    if (!read) bubble.notice = HISTORY_FAILED;
    if (action && !reply.ok) {
        memcpy(bubble.status, reply.status, sizeof bubble.status);
        bubble.notice = bubble.status;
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
    const char *text = builder_text(&bubble.draft);
    Aids_String_Slice prompt = builder_slice(&bubble.draft);
    aids_string_slice_trim(&prompt);
    if (!prompt.len) return;
    Agent_Request request = {.command = AGENT_PROMPT, .prompt = text};
    const char *clear = command_text(text, AGENT_CLEAR_COMMAND), *fresh = command_text(text, AGENT_NEW_COMMAND);
    const char *compact = command_text(text, AGENT_COMPACT_COMMAND);
    if (command_text(text, AGENT_BTW_COMMAND) != NULL) {
        bubble.notice = BTW_REFUSED;
        return;
    }
    // With text after it, "/clear" is an ordinary prompt.
    if ((clear != NULL && !clear[0]) || (fresh != NULL && !fresh[0])) request = (Agent_Request){.command = AGENT_RESET};
    else if (compact != NULL) request = (Agent_Request){.command = AGENT_COMPACT, .prompt = compact};
    if (!send_request(ui, spaces, request)) return;
    editor_clear_text(&ui->editing, &bubble.draft);
    bubble.editor = (Editor){.focused = true, .blink_start = GetTime()};
    bubble.scroll = 0;
}

static int message_height(const Office_UI *ui, const Message *message) {
    return (message->rows + message->queued) * ui->editing.line_height + 2 * MESSAGE_PAD;
}

/* Lay out new messages, and all of them after a change of the width. */
static void layout_messages(const Office_UI *ui, int width) {
    int columns = max_int((int)(width * MESSAGE_WIDTH_PART - 2 * MESSAGE_PAD) / ui->editing.cell_width, 1);
    int content = 0;
    for (size_t i = 0; i < bubble.messages.count; ++i) {
        Message *message = &messages()[i];
        if (!message->columns || columns != bubble.columns) {
            message->glyphs.count = 0;
            message->rows = chat_markdown_layout(message_text(message), columns, &message->glyphs);
            if (message->rows < 0) {
                message->rows = 1;
                message->glyphs.count = 0;
                bubble.notice = LAYOUT_FAILED;
            }
            message->columns = message->queued ? (int)sizeof QUEUED_LABEL - 1 : 1;
            const Markdown_Glyph *glyphs = (const Markdown_Glyph *)message->glyphs.items;
            for (size_t j = 0; j < message->glyphs.count; ++j)
                message->columns = max_int(message->columns, glyphs[j].style & (MARKDOWN_CODE_ROW | MARKDOWN_RULE)
                                                                 ? columns : glyphs[j].column + 1);
        }
        content += message_height(ui, message) + (i ? GAP : 0);
    }
    // Keep the same text in view while the agent writes below it.
    if (bubble.scroll) bubble.scroll = max_int(bubble.scroll + content - bubble.content, 0);
    bubble.content = content;
    bubble.columns = columns;
}

static void draw_glyph(const Office_UI *ui, Markdown_Glyph glyph, int x, int y, int right) {
    int cell = ui->editing.cell_width, line = ui->editing.line_height, size = ui->font.baseSize;
    if (glyph.style & MARKDOWN_CODE_ROW) {
        DrawRectangle(x, y, right - x, line, office_theme()->input);
        return;
    }
    if (glyph.style & MARKDOWN_RULE) {
        DrawRectangle(x, y + line / 2, right - x, 1, office_theme()->border);
        return;
    }
    Color color = glyph.style & (MARKDOWN_HEADING | MARKDOWN_EM) ? office_theme()->heading :
                  glyph.style & (MARKDOWN_CODE | MARKDOWN_LINK) ? office_theme()->accent_border :
                  glyph.style & MARKDOWN_DIM ? office_theme()->muted : office_theme()->text;
    if (glyph.style & MARKDOWN_CODE) DrawRectangle(x, y, cell, line, office_theme()->input);
    y += (line - size) / 2;
    DrawTextCodepoint(ui->font, glyph.codepoint, (Vector2){x, y}, size, color);
    if (glyph.style & MARKDOWN_STRONG) DrawTextCodepoint(ui->font, glyph.codepoint, (Vector2){x + 1, y}, size, color);
    if (glyph.style & MARKDOWN_LINK) DrawRectangle(x, y + size, cell, 1, color);
    if (glyph.style & MARKDOWN_STRIKE) DrawRectangle(x, y + size / 2, cell, 1, color);
}

static void draw_message(const Office_UI *ui, const Message *message, Rectangle area, int y) {
    int line = ui->editing.line_height, bottom = (int)(area.y + area.height);
    int width = message->columns * ui->editing.cell_width + 2 * MESSAGE_PAD;
    int x = message->user ? (int)(area.x + area.width) - width : (int)area.x;
    DrawRectangle(x, y, width, message_height(ui, message), message->user ? office_theme()->accent : office_theme()->panel);
    DrawRectangle(message->user ? x + width - 2 : x, y, 2, message_height(ui, message),
                  message->user ? office_theme()->accent_border : office_theme()->heading);
    y += MESSAGE_PAD;
    if (message->queued) {
        office_ui_text(ui, QUEUED_LABEL, x + MESSAGE_PAD, y, message->columns, office_theme()->muted);
        y += line;
    }
    const Markdown_Glyph *glyphs = (const Markdown_Glyph *)message->glyphs.items;
    for (size_t i = 0; i < message->glyphs.count; ++i) {
        int row = y + glyphs[i].row * line;
        if (row >= bottom) break;
        if (row + line > area.y)
            draw_glyph(ui, glyphs[i], x + MESSAGE_PAD + glyphs[i].column * ui->editing.cell_width, row, x + width - MESSAGE_PAD);
    }
}

static void draw_history(const Office_UI *ui, Rectangle area) {
    int line = ui->editing.line_height;
    bubble.scroll_limit = max_int(bubble.content - (int)area.height, 0);
    if (CheckCollisionPointRec(ui_mouse_position(), area)) bubble.scroll += (int)(ui_mouse_wheel() * WHEEL_ROWS * line);
    if (editor_key_step(KEY_PAGE_UP)) bubble.scroll += (int)area.height - line;
    if (editor_key_step(KEY_PAGE_DOWN)) bubble.scroll -= (int)area.height - line;
    bubble.scroll = clamp_int(bubble.scroll, 0, bubble.scroll_limit);
    if (bubble.messages.count == 0) {
        office_ui_text(ui, EMPTY_LABEL, area.x, area.y, (int)area.width / ui->editing.cell_width, office_theme()->muted);
        return;
    }
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
    Rectangle text = area;
    if (bubble.scroll_limit) text.width -= 2 * SCROLL_BAR_WIDTH;
    int y = (int)area.y - bubble.scroll_limit + bubble.scroll;
    for (size_t i = 0; i < bubble.messages.count && y < area.y + area.height; ++i) {
        int height = message_height(ui, &messages()[i]);
        if (y + height > area.y) draw_message(ui, &messages()[i], text, y);
        y += height + GAP;
    }
    EndScissorMode();
    if (bubble.scroll_limit) {
        float thumb = area.height * area.height / bubble.content;
        if (thumb < SCROLL_THUMB_MIN) thumb = SCROLL_THUMB_MIN;
        float offset = (area.height - thumb) * (bubble.scroll_limit - bubble.scroll) / bubble.scroll_limit;
        DrawRectangleRec((Rectangle){area.x + area.width - SCROLL_BAR_WIDTH, area.y + offset, SCROLL_BAR_WIDTH, thumb},
                         office_theme()->border);
    }
}

static const char *option_text(const Agent_Question_Item *item, uint32_t option) {
    bool chosen = bubble.answers[bubble.page].choices & (1u << option);
    return TextFormat("[%s] %s", chosen ? "x" : " ", item->options[option]);
}

static const char *question_text(void) {
    const char *text = bubble.question.items[bubble.page].text;
    return bubble.question.count > 1 ? TextFormat("(%u/%u) %s", bubble.page + 1, bubble.question.count, text) : text;
}

static int question_height(Office_UI *ui, int width) {
    const Agent_Question_Item *item = &bubble.question.items[bubble.page];
    int height = office_ui_wrapped_height(ui, question_text(), width) + GAP;
    for (uint32_t i = 0; i < item->count; ++i) height += office_ui_wrapped_height(ui, option_text(item, i), width - 2 * GAP);
    if (item->freeform) {
        editor_layout(&ui->editing, &bubble.answer_layout, builder_text(&bubble.answers[bubble.page].text), 0, width, true,
                      &bubble.answers[bubble.page].text);
        height += (int)bubble.answer_layout.rect.height + GAP;
    }
    return height + GAP + office_ui_button_height(ui);
}

static bool question_complete(void) {
    for (uint32_t i = 0; i < bubble.question.count; ++i) {
        Aids_String_Slice typed = builder_slice(&bubble.answers[i].text);
        aids_string_slice_trim(&typed);
        if (!bubble.answers[i].choices && !typed.len) return false;
    }
    return true;
}

static void toggle_choice(uint32_t option) {
    uint32_t bit = 1u << option, *choices = &bubble.answers[bubble.page].choices;
    *choices = bubble.question.items[bubble.page].multiple ? *choices ^ bit : *choices & bit ? 0 : bit;
}

/* Up and Down move between the options and the text field. Space selects an option. */
static void question_keys(const Agent_Question_Item *item) {
    Editor *editor = &bubble.answer_editor;
    if (!item->count) return;
    if (editor_key_step(KEY_UP)) {
        if (editor->focused) {
            if (editor_shift_down() || editor->caret != 0) return;
            editor->focused = false;
            bubble.cursor = item->count - 1;
        } else if (bubble.cursor) --bubble.cursor;
    } else if (!editor->focused && editor_key_step(KEY_DOWN)) {
        if (bubble.cursor + 1 < item->count) ++bubble.cursor;
        else if (item->freeform) {
            editor->focused = true;
            editor->blink_start = GetTime();
        }
    }
    if (!editor->focused && ui_key_pressed(KEY_SPACE)) toggle_choice(bubble.cursor);
}

static void draw_question(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent, Rectangle area) {
    const Agent_Question_Item *item = &bubble.question.items[bubble.page];
    bool enabled = !bubble.opening;
    if (enabled) question_keys(item);
    int x = (int)area.x, y = (int)area.y, width = (int)area.width;
    office_ui_draw_wrapped(ui, question_text(), x, y, width, office_theme()->heading);
    y += office_ui_wrapped_height(ui, question_text(), width) + GAP;
    for (uint32_t i = 0; i < item->count; ++i) {
        Rectangle row = {x, y, width, office_ui_wrapped_height(ui, option_text(item, i), width - 2 * GAP)};
        bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), row);
        if (hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT)) {
            bubble.cursor = i;
            bubble.answer_editor.focused = false;
            toggle_choice(i);
        }
        bool chosen = bubble.answers[bubble.page].choices & (1u << i);
        if (chosen || hover) DrawRectangleRec(row, chosen ? office_theme()->accent : office_theme()->panel);
        if (!bubble.answer_editor.focused && bubble.cursor == i) DrawRectangleLinesEx(row, 1, office_theme()->border_active);
        office_ui_draw_wrapped(ui, option_text(item, i), x + GAP, y, width - 2 * GAP, office_theme()->text);
        y += (int)row.height;
    }
    if (item->freeform) {
        Text_Layout *layout = &bubble.answer_layout;
        Aids_String_Builder *text = &bubble.answers[bubble.page].text;
        Editor *editor = &bubble.answer_editor;
        bool focused = editor->focused;
        y += GAP + (int)layout->rect.height;
        layout->rect.x = x;
        editor_update(&ui->editing, editor, (Text_Buffer){.grow = text}, layout, y, width, enabled, true, NULL);
        if (!enabled || !item->count) editor->focused = focused || !item->count;
        DrawRectangleLinesEx(layout->rect, 1, editor->focused ? office_theme()->border_active : office_theme()->border);
        editor_draw(&ui->editing, ui->font, ui->scale, editor, layout, builder_text(text), ANSWER_PLACEHOLDER, true);
    }
    // The manager takes an answer only after the turn of the question ended.
    bool ready = enabled && !agent->busy, last = bubble.page + 1 == bubble.question.count;
    bool enter = enabled && !editor_shift_down() && ui_enter_pressed(), tab = enabled && ui_key_pressed(KEY_TAB);
    int button = office_ui_button_width(ui, DISMISS_LABEL), height = office_ui_button_height(ui);
    y = (int)(area.y + area.height) - height;
    bool dismiss = office_ui_button(ui, DISMISS_LABEL, (Rectangle){x, y, button, height}, ready);
    bool back = bubble.page > 0 &&
                office_ui_button(ui, BACK_LABEL, (Rectangle){x + button + GAP, y, button, height}, enabled);
    Rectangle right = {x + width - button, y, button, height};
    bool forward = office_ui_button(ui, last ? SUBMIT_LABEL : NEXT_LABEL, right, last ? ready && question_complete() : enabled);
    if (dismiss || (last && ready && question_complete() && (forward || enter))) {
        Agent_Request request = {.command = dismiss ? AGENT_DISMISS_QUESTION : AGENT_ANSWER, .question_id = bubble.question.id};
        for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i)
            request.answers[i] = (Agent_Question_Answer){bubble.answers[i].choices, builder_text(&bubble.answers[i].text)};
        if (send_request(ui, spaces, request)) bubble.scroll = 0;
    } else if (bubble.page > 0 && (back || (tab && editor_shift_down()))) {
        question_page(bubble.page - 1);
    } else if (!last && (forward || enter || (tab && !editor_shift_down()))) {
        question_page(bubble.page + 1);
    }
}

static void draw_composer(Office_UI *ui, Agent_Namespaces *spaces, Rectangle area) {
    bubble.layout.rect.x = area.x;
    editor_update(&ui->editing, &bubble.editor, (Text_Buffer){.grow = &bubble.draft}, &bubble.layout,
                  (int)(area.y + area.height), (int)area.width, !bubble.opening, true, NULL);
    bubble.editor.focused = true;  // The only text field.
    DrawRectangleRec(bubble.layout.rect, office_theme()->input);
    DrawRectangleLinesEx(bubble.layout.rect, 1, office_theme()->border_active);
    editor_draw(&ui->editing, ui->font, ui->scale, &bubble.editor, &bubble.layout, builder_text(&bubble.draft),
                PROMPT_PLACEHOLDER, true);
    if (!bubble.opening && !editor_shift_down() && ui_enter_pressed()) send_draft(ui, spaces);
}

/* Steps that get smaller toward the employee. */
static void draw_tail(const Office_UI *ui, bool above) {
    int step = ui->border, center = (int)(bubble.anchor.x + bubble.anchor.width / 2);
    int low = (int)bubble.area.x + (TAIL_STEPS + 1) * step, high = (int)(bubble.area.x + bubble.area.width) - (TAIL_STEPS + 1) * step;
    center = clamp_int(center, low, high);
    for (int i = 0; i < TAIL_STEPS; ++i) {
        int half = (TAIL_STEPS - i) * step;
        int y = above ? (int)(bubble.area.y + bubble.area.height) + i * step : (int)bubble.area.y - (i + 1) * step;
        DrawRectangle(center - half, y, 2 * half, step, office_theme()->border);
        if (half > step) DrawRectangle(center - half + step, y, 2 * (half - step), step, office_theme()->screen);
    }
    // Open the border of the panel.
    int half = (TAIL_STEPS - 1) * step;
    DrawRectangle(center - half, (int)(above ? bubble.area.y + bubble.area.height - step : bubble.area.y), 2 * half, step,
                  office_theme()->screen);
}

/* Put the bubble above the employee, or below it if there is more space. Returns true for above. */
static bool place(const Office_UI *ui, int width, int height) {
    int tail = TAIL_STEPS * ui->border, bottom = ui->height - OFFICE_UI_MARGIN;
    int above = (int)bubble.anchor.y - tail - OFFICE_UI_MARGIN;
    int below = bottom - (int)(bubble.anchor.y + bubble.anchor.height) - tail;
    bool up = above >= height || above >= below;
    int y = up ? (int)bubble.anchor.y - tail - height : (int)(bubble.anchor.y + bubble.anchor.height) + tail;
    int x = (int)(bubble.anchor.x + bubble.anchor.width / 2) - width / 2;
    bubble.area = (Rectangle){clamp_int(x, OFFICE_UI_MARGIN, GetScreenWidth() - OFFICE_UI_MARGIN - width),
                              clamp_int(y, OFFICE_UI_MARGIN, bottom - height), width, height};
    return up;
}

void office_bubble_update(Office_UI *ui, Office_View view, Agent_Namespaces *spaces, const Office_Sim *sim) {
    if (bubble.agent == 0) return;
    const Office_Worker *worker = office_sim_worker(sim, bubble.agent);
    if (worker == NULL || (!bubble.opening && ui_key_pressed(KEY_ESCAPE))) {
        office_bubble_open(spaces, bubble.folder, 0);
        return;
    }
    if (GetTime() >= bubble.next_refresh) send_request(ui, spaces, (Agent_Request){.command = AGENT_GET});

    int pad = OFFICE_UI_PAD + ui->border, line = ui->editing.line_height;
    int width = min_int(PANEL_COLUMNS * ui->editing.cell_width, GetScreenWidth() - 2 * OFFICE_UI_MARGIN), inner = width - 2 * pad;
    int header = office_ui_button_height(ui) + GAP;
    bool asked = bubble.question.id != 0;
    int footer;
    if (asked) footer = question_height(ui, inner);
    else {
        editor_layout(&ui->editing, &bubble.layout, builder_text(&bubble.draft), 0, inner, true, &bubble.draft);
        footer = (int)bubble.layout.rect.height;
    }
    int notice = bubble.notice != NULL ? office_ui_wrapped_height(ui, bubble.notice, inner) + GAP : 0;
    layout_messages(ui, inner);

    // The history takes the space that is left at the employee. A long question can cover the employee.
    bubble.anchor = office_view_rectangle(view, office_worker_area(worker));
    int fixed = 2 * pad + header + GAP + notice + footer, tail = TAIL_STEPS * ui->border;
    int above = (int)bubble.anchor.y - tail - OFFICE_UI_MARGIN;
    int below = ui->height - OFFICE_UI_MARGIN - (int)(bubble.anchor.y + bubble.anchor.height) - tail;
    int space = min_int(max_int(above, below), (int)(ui->height * PANEL_HEIGHT_PART)) - fixed;
    int minimum = min_int(HISTORY_ROWS_MIN * line, max_int(ui->height - 2 * OFFICE_UI_MARGIN - fixed, 0));
    int history = max_int(min_int(max_int(bubble.content, line), space), minimum);
    bool up = place(ui, width, fixed + history);
    office_ui_panel(ui, bubble.area, office_theme()->border);
    if (!CheckCollisionRecs(bubble.area, bubble.anchor)) draw_tail(ui, up);

    int x = (int)bubble.area.x + pad, y = (int)bubble.area.y + pad, right = x + inner;
    const Agent_Summary *agent = &worker->info;
    int button = office_ui_button_width(ui, CLOSE_LABEL), height = office_ui_button_height(ui);
    right -= button;
    bool close = office_ui_button(ui, CLOSE_LABEL, (Rectangle){right, y, button, height}, !bubble.opening);
    if (agent->busy == AGENT_ACTIVE || agent->busy == AGENT_REDIRECTING) {
        button = office_ui_button_width(ui, STOP_LABEL);
        right -= button + GAP;
        if (office_ui_button(ui, STOP_LABEL, (Rectangle){right, y, button, height}, !bubble.opening))
            send_request(ui, spaces, (Agent_Request){.command = AGENT_CANCEL});
    }
    office_ui_text(ui, TextFormat("%s - %s", agent->name, office_agent_state(agent)), x, y + ui->border,
                   (right - GAP - x) / ui->editing.cell_width, office_theme()->heading);
    y += header;
    // Actions above can add messages without a layout. Draw them in the next frame.
    layout_messages(ui, inner);
    if (history > 0) draw_history(ui, (Rectangle){x, y, inner, history});
    y += history + GAP;
    if (notice) {
        if (bubble.notice != NULL) office_ui_draw_wrapped(ui, bubble.notice, x, y, inner, office_theme()->heading);
        y += notice;
    }
    Rectangle bottom = {x, y, inner, footer};
    if (asked && bubble.question.id) draw_question(ui, spaces, agent, bottom);
    else if (!asked && !bubble.question.id) draw_composer(ui, spaces, bottom);
    bubble.opening = false;
    if (close) office_bubble_open(spaces, bubble.folder, 0);
}
