#include "office_ui_coffee.h"

#include "../agent/chat_transcript.h"
#include "office_theme.h"
#include "office_tooltip.h"

#include <stdio.h>
#include <string.h>

#define ACTIONS_PERCENT 36
#define REFRESH_SECONDS 0.25
#define WHEEL_LINES 3
#define FACE_LINES 2
#define SCROLL_BAR_WIDTH 3
#define FEED_NAME "Replies"
#define MESSAGE_NAME "Message"

#define RETRO "Team Retro"
#define BREAK "Coffee Break"
#define ALL_HANDS "All-Hands"
#define RETRO_ABOUT "Everybody comes to the table and says what went well, what blocked them, what fixed it, and what belongs in AGENTS.md or the docs."
#define BREAK_ABOUT "Idle employees come to the table now. This sends no messages."
#define ALL_HANDS_ABOUT "Send one message to everybody:"
#define INTERRUPT_NOTE "A retro or an all-hands interrupts agents that work."

#define RETRO_QUESTION \
    "Quick friendly team retro at the coffee table: what went well, what blocker or friction did you hit, what fixed it, " \
    "and what concrete note should we add to AGENTS.md or our docs so we don't hit it again? Keep it short."
/* One agent edits the files, so that the team does not write the same lines at the same time. */
#define RETRO_MEMBER RETRO_QUESTION \
    " Do not edit AGENTS.md or the docs for this retro. If you have a concrete note, also send it to your boss with send_message."
#define RETRO_BOSS RETRO_QUESTION \
    " You lead this retro. Agents that report to you can send you their notes as messages. Do not wait or poll for them: " \
    "answer for yourself, end your turn, and handle the notes when they arrive. Add only crisp notes that are true and useful " \
    "to AGENTS.md or the docs, and skip the rest. If no note is worth it, change nothing and say so."

typedef struct {
    uint32_t agent, avatar;
    char name[AGENT_NAME_CAP], state[AGENT_STATUS_CAP];
    const char *prompt;       // What this agent got.
    uint64_t start, revision; // Where the conversation ended before the prompt.
    bool done, failed;        // The feed does not change after done.
    Aids_String_Builder reply;
    int height, width;        // Of the wrapped reply. A zero width means unknown.
} Guest;

static struct {
    void (*portrait)(uint32_t avatar, Rectangle area);
    Office_Coffee_Call call;
    const char *meeting;  // The name of the last meeting, or NULL.
    Guest guests[OFFICE_DESK_COUNT];
    size_t count;
    double next_refresh;
    int scroll;           // Pixels.
    Editor editor;
    char draft[AGENT_MESSAGE_CAP], message[AGENT_MESSAGE_CAP];  // message is what the last all-hands sent.
    Aids_String_Builder history, feed;
} table;

static void forget_meeting(void) {
    for (size_t i = 0; i < table.count; ++i) aids_string_builder_free(&table.guests[i].reply);
    memset(table.guests, 0, sizeof table.guests);
    table.count = 0;
    table.scroll = 0;
    table.meeting = NULL;
}

void office_coffee_open(void (*portrait)(uint32_t avatar, Rectangle area)) {
    table.portrait = portrait;
    if (table.history.items.item_size) return;
    aids_string_builder_init(&table.history);
    aids_string_builder_init(&table.feed);
}

void office_coffee_unload(void) {
    forget_meeting();
    aids_string_builder_free(&table.history);
    aids_string_builder_free(&table.feed);
    memset(&table, 0, sizeof table);
}

Office_Coffee_Call office_coffee_take_call(void) {
    Office_Coffee_Call call = table.call;
    table.call = OFFICE_COFFEE_NO_CALL;
    return call;
}

/* Agents that can still answer. */
static size_t open_replies(void) {
    size_t count = 0;
    for (size_t i = 0; i < table.count; ++i) count += !table.guests[i].done;
    return count;
}

static size_t failed_guests(void) {
    size_t count = 0;
    for (size_t i = 0; i < table.count; ++i) count += table.guests[i].failed;
    return count;
}

const char *office_coffee_status(void) {
    if (table.meeting == NULL) return NULL;
    size_t failed = failed_guests();
    const char *problem = failed ? TextFormat(", %zu failed", failed) : "";
    return TextFormat("%s: %zu of %zu answered%s", table.meeting, table.count - open_replies() - failed, table.count, problem);
}

const char *office_coffee_feed(void) {
    aids_string_builder_clear(&table.feed);
    for (size_t i = 0; i < table.count; ++i) {
        const Guest *guest = &table.guests[i];
        const char *line = TextFormat("%s: %s\n", guest->name, guest->state);
        aids_string_builder_append_slice(&table.feed, aids_string_slice_from_cstr(line));
        aids_string_builder_append_slice(&table.feed, aids_string_slice_from_cstr(builder_text(&guest->reply)));
        aids_string_builder_append_slice(&table.feed, aids_string_slice_from_cstr("\n"));
    }
    aids_string_builder_appendc(&table.feed, '\0');
    return builder_text(&table.feed);
}

static void set_state(Guest *guest, const char *text) {
    snprintf(guest->state, sizeof guest->state, "%s", text);
}

static void fail(Guest *guest, const char *reason) {
    guest->done = guest->failed = true;
    set_state(guest, reason);
}

/* Read the conversation of a guest from the start of the meeting, or send its prompt. */
static bool request(Agent_Namespaces *spaces, uint32_t folder, Guest *guest, uint32_t command, Agent_Reply *reply) {
    Agent_Request request = {
        .command = command, .id = guest->agent, .namespace_id = folder, .prompt = guest->prompt,
        .history_id = guest->agent, .history_namespace = folder, .history_at = guest->start, .history_revision = guest->revision,
    };
    return agent_namespaces_request(spaces, &request, reply, &table.history) && reply->id == guest->agent;
}

static const Agent_Summary *find_agent(const Agent_Namespaces *spaces, uint32_t folder, uint32_t id) {
    const Agent_Summary *agent;
    for (size_t i = 0; (agent = agent_namespaces_agent(spaces, folder, i)) != NULL; ++i)
        if (agent->id == id) return agent;
    return NULL;
}

static bool same_text(Aids_String_Slice text, const char *expected) {
    Aids_String_Slice other = aids_string_slice_from_cstr(expected);
    aids_string_slice_trim(&text);
    aids_string_slice_trim(&other);
    return text.len == other.len && memcmp(text.str, other.str, text.len) == 0;
}

/* Take what the agent says after the prompt. Returns false if the agent does not have the prompt yet. */
static bool read_reply(Guest *guest, const char *history) {
    bool asked = false;
    Aids_String_Builder reply;
    aids_string_builder_init(&reply);
    for (const char *cursor = history; *cursor != '\0';) {
        bool assistant = strncmp(cursor, AGENT_TRANSCRIPT_ASSISTANT, sizeof AGENT_TRANSCRIPT_ASSISTANT - 1) == 0;
        Chat_Message message = chat_next_message(&cursor);
        if (message.user && same_text(message.text, guest->prompt)) {
            asked = true;
            aids_string_builder_clear(&reply);
        } else if (asked && assistant) {
            aids_string_slice_trim(&message.text);
            if (message.text.len == 0) continue;
            if (reply.items.count) aids_string_builder_append_slice(&reply, aids_string_slice_from_cstr("\n\n"));
            aids_string_builder_append_slice(&reply, message.text);
        }
    }
    if (reply.items.count) aids_string_builder_appendc(&reply, '\0');
    if (strcmp(builder_text(&guest->reply), builder_text(&reply)) != 0) guest->width = 0;
    aids_string_builder_free(&guest->reply);
    guest->reply = reply;
    return asked;
}

static void refresh(Agent_Namespaces *spaces, uint32_t folder, Guest *guest) {
    const Agent_Summary *agent = find_agent(spaces, folder, guest->agent);
    if (agent == NULL) {
        fail(guest, "Does not work here anymore");
        return;
    }
    memcpy(guest->name, agent->name, sizeof guest->name);
    guest->avatar = agent->avatar;
    Agent_Reply reply;
    if (!request(spaces, folder, guest, AGENT_LIST, &reply)) {
        fail(guest, "Could not read the conversation");
        return;
    }
    if (reply.history_end < guest->start) {
        fail(guest, "The conversation was cleared");
        return;
    }
    guest->revision = reply.history_revision;
    // A changed older record brings more text than was requested.
    size_t skip = guest->start - reply.history_at;
    aids_string_builder_appendc(&table.history, '\0');
    bool asked = read_reply(guest, builder_text(&table.history) + skip);
    if (agent->failed) {
        const char *status = agent_namespaces_status(spaces, folder, guest->agent);
        fail(guest, TextFormat("%s: %s", office_agent_state(agent), status));
        return;
    }
    guest->done = asked && !agent->busy && !agent->waiting && !agent->starting;
    set_state(guest, guest->done ? "Answered" : office_agent_state(agent));
}

void office_coffee_tick(Agent_Namespaces *spaces, uint32_t folder) {
    if (GetTime() < table.next_refresh) return;
    table.next_refresh = GetTime() + REFRESH_SECONDS;
    for (size_t i = 0; i < table.count; ++i)
        if (!table.guests[i].done) refresh(spaces, folder, &table.guests[i]);
}

/* Send a prompt to everybody. text is for all of them, or NULL for the retro. */
static void start_meeting(const Office_Window *window, const char *name, const char *text) {
    forget_meeting();
    table.meeting = name;
    table.call = OFFICE_COFFEE_MEETING;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *agent = &window->sim->workers[i].info;
        if (!agent->id) continue;
        Guest *guest = &table.guests[table.count++];
        *guest = (Guest){.agent = agent->id, .avatar = agent->avatar};
        aids_string_builder_init(&guest->reply);
        memcpy(guest->name, agent->name, sizeof guest->name);
        guest->prompt = text != NULL ? text : agent->parent_id ? RETRO_MEMBER : RETRO_BOSS;
        Agent_Reply reply;
        if (!request(window->spaces, window->folder, guest, AGENT_LIST, &reply)) {
            fail(guest, "Could not read the conversation");
            continue;
        }
        guest->start = reply.history_end;
        guest->revision = reply.history_revision;
        bool sent = request(window->spaces, window->folder, guest, AGENT_PROMPT, &reply);
        if (!sent) fail(guest, "Could not send the message");
        else if (!reply.ok) fail(guest, agent->waiting ? "Did not get it. Answer its question first." : reply.status);
        else set_state(guest, "Gets the message");
    }
    size_t failed = failed_guests();
    office_window_say(failed ? TextFormat("%zu of %zu agents did not get the message.", failed, table.count) : NULL);
}

static bool blank(const char *text) {
    return text[strspn(text, " \t\r\n")] == '\0';
}

/* Draw muted text and move the top of the area below it. */
static void draw_about(const Office_Window *window, const char *text, Rectangle *area) {
    int height = office_ui_wrapped_height(window->ui, text, (int)area->width) + OFFICE_WINDOW_GAP;
    office_ui_draw_wrapped(window->ui, text, (int)area->x, (int)area->y, (int)area->width, office_theme()->muted);
    area->y += height;
    area->height -= height;
}

static void draw_actions(const Office_Window *window, Rectangle area) {
    const int gap = OFFICE_WINDOW_GAP, button = office_ui_button_height(window->ui);
    bool staffed = false;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) staffed = staffed || window->sim->workers[i].info.id;
    // A second click must not send the retro again while the team answers.
    bool retro_runs = table.meeting != NULL && strcmp(table.meeting, RETRO) == 0 && open_replies() > 0;

    Rectangle row = {area.x, area.y, area.width, button};
    if (office_window_button(window, RETRO, row, staffed && !retro_runs, OFFICE_BUTTON_PRIMARY)) start_meeting(window, RETRO, NULL);
    area.y += button + gap;
    area.height -= button + gap;
    draw_about(window, RETRO_ABOUT, &area);

    row.y = area.y;
    if (office_window_button(window, BREAK, row, staffed, OFFICE_BUTTON_PLAIN)) table.call = OFFICE_COFFEE_BREAK;
    area.y += button + gap;
    area.height -= button + gap;
    draw_about(window, BREAK_ABOUT, &area);

    draw_about(window, ALL_HANDS_ABOUT, &area);
    int note = office_ui_wrapped_height(window->ui, INTERRUPT_NOTE, (int)area.width);
    office_ui_draw_wrapped(window->ui, INTERRUPT_NOTE, (int)area.x, (int)(area.y + area.height) - note, (int)area.width, office_theme()->muted);
    area.height -= note + gap;
    row.y = area.y + area.height - button;
    office_window_field(window, MESSAGE_NAME, &table.editor, table.draft, sizeof table.draft,
                        (Rectangle){area.x, area.y, area.width, area.height - button - gap}, true, "What everybody must know or answer");
    if (!office_window_button(window, ALL_HANDS, row, staffed && !blank(table.draft), OFFICE_BUTTON_PRIMARY)) return;
    memcpy(table.message, table.draft, sizeof table.message);
    start_meeting(window, ALL_HANDS, table.message);
    if (failed_guests() == table.count) return;  // Nobody got it, so keep the text.
    table.draft[0] = '\0';
    table.editor = (Editor){0};
}

static void draw_feed(const Office_Window *window, Rectangle area) {
    Office_UI *ui = window->ui;
    const Office_Theme *theme = office_theme();
    const int gap = OFFICE_WINDOW_GAP, line = ui->editing.line_height, cell = ui->editing.cell_width, face = FACE_LINES * line;
    office_ui_box(ui, area, theme->border, theme->input);
    office_window_clicked(window, FEED_NAME, NULL, area);
    int inset = ui->border + gap;
    Rectangle inner = {area.x + inset, area.y + inset, area.width - 2 * inset - 2 * SCROLL_BAR_WIDTH, area.height - 2 * inset};
    if (table.count == 0) {
        office_window_text(window, "The replies of the team show here.", (Rectangle){inner.x, inner.y, inner.width, line}, theme->muted);
        return;
    }
    int indent = face + cell, width = (int)inner.width - indent, total = 0;
    for (size_t i = 0; i < table.count; ++i) {
        Guest *guest = &table.guests[i];
        if (guest->width != width) {
            const char *text = builder_text(&guest->reply);
            guest->height = text[0] != '\0' ? office_ui_wrapped_height(ui, text, width) : 0;
            guest->width = width;
        }
        total += line + (guest->height > line ? guest->height : line) + 2 * gap;
    }
    int limit = total > (int)inner.height ? total - (int)inner.height : 0;
    if (office_window_hover(window, area)) table.scroll -= (int)(ui_mouse_wheel() * WHEEL_LINES * line);
    table.scroll = table.scroll > limit ? limit : table.scroll < 0 ? 0 : table.scroll;

    BeginScissorMode((int)inner.x, (int)inner.y, (int)inner.width, (int)inner.height);
    int y = (int)inner.y - table.scroll;
    for (size_t i = 0; i < table.count; ++i) {
        const Guest *guest = &table.guests[i];
        int x = (int)inner.x + indent, name = office_ui_columns(guest->name) * cell;
        int height = line + (guest->height > line ? guest->height : line) + 2 * gap;
        if (y + height > inner.y && y < inner.y + inner.height) {
            table.portrait(guest->avatar, (Rectangle){inner.x, y, face, face});
            office_ui_text(ui, guest->name, x, y, width / cell, theme->heading);
            office_window_text(window, guest->state, (Rectangle){x + name + 2 * cell, y, width - name - 2 * cell, line},
                               guest->failed ? theme->danger_text : guest->done ? theme->led : theme->muted);
            office_ui_draw_wrapped(ui, builder_text(&guest->reply), x, y + line, width, theme->text);
        }
        y += height;
    }
    EndScissorMode();
    if (limit > 0) {
        float height = inner.height * inner.height / total;
        DrawRectangleRec((Rectangle){area.x + area.width - ui->border - 2 * SCROLL_BAR_WIDTH,
                                     inner.y + (inner.height - height) * table.scroll / limit, SCROLL_BAR_WIDTH, height}, theme->border_active);
    }
}

void office_coffee_update(const Office_Window *window, Rectangle header, Rectangle body) {
    const char *status = office_coffee_status();
    office_window_text(window, status != NULL ? status : "What should the team do?", header, office_theme()->heading);
    Rectangle left = {body.x, body.y, (int)(body.width * ACTIONS_PERCENT / 100), body.height};
    draw_actions(window, left);
    float x = left.x + left.width + 2 * OFFICE_WINDOW_GAP;
    draw_feed(window, (Rectangle){x, body.y, body.x + body.width - x, body.height});
}
