#include "office_ui_coffee.h"
#include "office_cues.h"

#include "../agent/chat_transcript.h"
#include "office_theme.h"
#include "office_tooltip.h"
#include "office_ui_voice.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define REFRESH_SECONDS 0.25
#define CHECK_IN_DELAY 1.0
#define CHECK_IN_MAX_SECONDS (15 * 60)
#define CHECK_IN_QUESTION \
    "A temporary lead is covering for an away employee. Give a brief status update for the Office check-in. " \
    "Include current work, blockers, and the next step. Reply here."
#define HANDOVER_QUESTION \
    "You were the temporary lead for %s. They have returned. Give them one short handover with current work, blockers, and next steps. Reply here."
#define FACE_LINES 2
#define COMPOSER_LINES 3
#define ROLE_CAP (AGENT_NAME_CAP + 48)
#define DOCS_CAP 256

#define TITLE "COFFEE TABLE"
#define TAB_NAME "Tab"
#define TEAM_NAME "Employees"
#define FEED_NAME "Messages"
#define MESSAGE_NAME "Message"
#define BREAK_LABEL "Call Break"
#define RETRO_LABEL "Start Retro"
#define SEND_LABEL "Send"
#define MIC_LABEL "Mic"
#define RECORDING_LABEL "Rec"
#define FINISHING_LABEL "..."
#define DOT " \u00b7 "

#define BREAK_ABOUT "Call idle employees away from their desks to the coffee table."
#define RETRO_ABOUT "Share blockers and fixes, then combine the takeaways for AGENTS.md and the docs."

#define RETRO_QUESTION \
    "Quick friendly team retro at the coffee table: what went well, what blocker or friction did you hit, what fixed it, " \
    "and what concrete note should we add to AGENTS.md or our conventions and docs so we don't hit it again? Keep it short. " \
    "Only answer here. Do not edit files or message other agents for this: one of you gets all answers and combines them."
/* The notes of the team follow. Only this agent edits the files, so two agents do not write the same lines. */
#define RETRO_COMBINE \
    "You combine the notes of the team retro. Merge duplicates, keep only what is true and useful, and skip what the files " \
    "say already. Answer with one short numbered list of takeaways, and name the file for each one: AGENTS.md, or the " \
    "conventions or another doc of this project. Do not edit files yet. The user reads your list and replies to you. " \
    "Then make the changes that the user wants.\n\nNotes of the team:"

typedef enum {
    MANUAL_MESSAGE, CHECK_IN_QUESTION_MESSAGE, CHECK_IN_SUMMARY_MESSAGE, HANDOVER_MESSAGE,
} Meeting_Delivery;

typedef struct {
    uint32_t agent, avatar;   // A zero agent means the user.
    uint32_t handover_for;    // The returned employee that needs this reply.
    char name[AGENT_NAME_CAP], role[ROLE_CAP], state[AGENT_STATUS_CAP];
    char docs[DOCS_CAP];      // The files that the takeaways name.
    Aids_String_Builder prompt, text;
    uint64_t start, revision; // Where the conversation ended before the prompt.
    bool sent;                // An agent with an open question gets the takeaways prompt later.
    bool combines;            // The takeaways of a retro.
    bool done, failed;        // The message does not change after done. state has the reason of a failure.
    Meeting_Delivery delivery;
    double check_in_until;
    int height, width;        // Of the wrapped text. A zero width means unknown.
} Message;

typedef struct {
    Aids_Array messages;
    Office_Window_Scroll scroll;
    Editor editor;
    Aids_String_Builder draft;
} Meeting;

typedef enum { TAB_TEAM, TAB_RETRO, TAB_ALL_HANDS, TAB_COUNT } Tab;
static const char *const tab_names[TAB_COUNT] = {"Team", "Team Retro", "All-Hands"};

typedef struct {
    uint32_t returning;
    size_t reply;  // One past the index of the former temporary lead's reply.
} Handover;

static struct {
    void (*portrait)(uint32_t avatar, Rectangle area);
    Office_Coffee_Call call;
    Tab tab, last;             // last is the tab of the last meeting.
    Meeting meetings[TAB_COUNT];
    bool voice_sends;          // Send the draft after the last text of the dictation.
    bool collects;             // The takeaways come after the answers of the retro.
    Office_Window_Scroll team_scroll;
    double next_refresh, check_in_at;
    size_t check_in_first, check_in_end;
    uint32_t pending_away[OFFICE_DESK_COUNT], check_in_leads[OFFICE_DESK_COUNT];
    Handover handovers[OFFICE_DESK_COUNT];
    Aids_String_Builder history, plain;
} table;

static size_t message_count(const Meeting *meeting) {
    return meeting->messages.count;
}

static Message *message_at(const Meeting *meeting, size_t index) {
    return (Message *)meeting->messages.items + index;
}

static void append_text(Aids_String_Builder *builder, const char *text) {
    aids_string_builder_append_slice(builder, aids_string_slice_from_cstr(text));
}

/* builder_text needs the zero at the end. */
static void set_text(Aids_String_Builder *builder, const char *text) {
    aids_string_builder_clear(builder);
    append_text(builder, text);
    aids_string_builder_appendc(builder, '\0');
}

static void forget_messages(Meeting *meeting) {
    for (size_t i = 0; i < message_count(meeting); ++i) {
        aids_string_builder_free(&message_at(meeting, i)->prompt);
        aids_string_builder_free(&message_at(meeting, i)->text);
    }
    aids_array_free(&meeting->messages);
    aids_array_init(&meeting->messages, sizeof(Message));
    meeting->scroll = (Office_Window_Scroll){0};
}

void office_coffee_open(void (*portrait)(uint32_t avatar, Rectangle area)) {
    table.portrait = portrait;
    if (table.history.items.item_size) return;
    aids_string_builder_init(&table.history);
    aids_string_builder_init(&table.plain);
    for (size_t i = 0; i < TAB_COUNT; ++i) aids_array_init(&table.meetings[i].messages, sizeof(Message));
}

void office_coffee_close(void) {
    office_voice_cancel();
    table.voice_sends = false;
}

void office_coffee_unload(void) {
    if (!table.history.items.item_size) return;
    for (size_t i = 0; i < TAB_COUNT; ++i) {
        forget_messages(&table.meetings[i]);
        aids_array_free(&table.meetings[i].messages);
        aids_string_builder_free(&table.meetings[i].draft);
    }
    aids_string_builder_free(&table.history);
    aids_string_builder_free(&table.plain);
    memset(&table, 0, sizeof table);
}

Office_Coffee_Call office_coffee_take_call(void) {
    Office_Coffee_Call call = table.call;
    table.call = OFFICE_COFFEE_NO_CALL;
    return call;
}

static bool open_message(const Meeting *meeting) {
    for (size_t i = 0; i < message_count(meeting); ++i)
        if (!message_at(meeting, i)->done) return true;
    return false;
}

const char *office_coffee_status(void) {
    const Meeting *meeting = &table.meetings[table.last];
    size_t asked = 0, answered = 0, failed = 0;
    for (size_t i = 0; i < message_count(meeting); ++i) {
        const Message *message = message_at(meeting, i);
        if (!message->agent) asked = answered = failed = 0;  // Count from the last message of the user.
        if (!message->agent || message->combines) continue;
        ++asked;
        failed += message->failed;
        answered += message->done && !message->failed;
    }
    if (!asked) return NULL;
    const char *problem = failed ? TextFormat(", %zu failed", failed) : "";
    return TextFormat("%s: %zu of %zu answered%s", tab_names[table.last], answered, asked, problem);
}

const char *office_coffee_text(void) {
    const Meeting *meeting = &table.meetings[table.tab];
    aids_string_builder_clear(&table.plain);
    for (size_t i = 0; i < message_count(meeting); ++i) {
        const Message *message = message_at(meeting, i);
        append_text(&table.plain, TextFormat("%s%s: %s\n", message->name, message->combines ? " combines" : "", message->state));
        append_text(&table.plain, builder_text(&message->text));
        append_text(&table.plain, "\n");
        if (message->docs[0] != '\0') append_text(&table.plain, TextFormat("Files: %s\n", message->docs));
    }
    aids_string_builder_appendc(&table.plain, '\0');
    return builder_text(&table.plain);
}

static void set_state(Message *message, const char *text) {
    snprintf(message->state, sizeof message->state, "%s", text);
}

static void fail(Message *message, const char *reason) {
    message->done = message->failed = true;
    message->width = 0;
    set_state(message, reason);
}

/* Read the conversation of an agent from the start of the message, or send the prompt. */
static bool request(Agent_Namespaces *spaces, uint32_t folder, Message *message, uint32_t command, Agent_Reply *reply) {
    Agent_Request request = {
        .command = command, .id = message->agent, .namespace_id = folder, .prompt = builder_text(&message->prompt),
        .history_id = message->agent, .history_namespace = folder, .history_at = message->start, .history_revision = message->revision,
    };
    return agent_namespaces_request(spaces, &request, reply, &table.history) && reply->id == message->agent;
}

static const Agent_Summary *find_agent(const Agent_Namespaces *spaces, uint32_t folder, uint32_t id) {
    if (!id) return NULL;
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
static bool read_reply(Message *message, const char *history) {
    bool asked = false;
    Aids_String_Builder reply;
    aids_string_builder_init(&reply);
    for (const char *cursor = history; *cursor != '\0';) {
        bool assistant = strncmp(cursor, AGENT_TRANSCRIPT_ASSISTANT, sizeof AGENT_TRANSCRIPT_ASSISTANT - 1) == 0;
        Chat_Message record = chat_next_message(&cursor);
        if (record.user && same_text(record.text, builder_text(&message->prompt))) {
            asked = true;
            aids_string_builder_clear(&reply);
        } else if (asked && assistant) {
            aids_string_slice_trim(&record.text);
            if (record.text.len == 0) continue;
            if (reply.items.count) append_text(&reply, "\n\n");
            aids_string_builder_append_slice(&reply, record.text);
        }
    }
    if (reply.items.count) aids_string_builder_appendc(&reply, '\0');
    if (strcmp(builder_text(&message->text), builder_text(&reply)) != 0) message->width = 0;
    aids_string_builder_free(&message->text);
    message->text = reply;
    return asked;
}

static bool path_character(char c) {
    return isalnum((unsigned char)c) || strchr("_-./", c) != NULL;
}

/* List each Markdown file that the takeaways name. */
static void find_docs(Message *message) {
    static const char extension[] = ".md";
    size_t used = 0;
    for (const char *text = builder_text(&message->text); *text != '\0';) {
        size_t length = 0;
        while (text[length] != '\0' && path_character(text[length])) ++length;
        size_t name = length;
        while (name && text[name - 1] == '.') --name;  // The end of a sentence.
        if (name >= sizeof extension && strncmp(text + name - (sizeof extension - 1), extension, sizeof extension - 1) == 0) {
            const char *path = TextFormat("%.*s", (int)name, text), *separator = used ? " + " : "";
            if (strstr(message->docs, path) == NULL && used + strlen(separator) + name < sizeof message->docs)
                used += (size_t)snprintf(message->docs + used, sizeof message->docs - used, "%s%s", separator, path);
        }
        text += length ? length : 1;
    }
}

static void send(Agent_Namespaces *spaces, uint32_t folder, Message *message) {
    Agent_Reply reply;
    if (!request(spaces, folder, message, AGENT_LIST, &reply)) {
        fail(message, "Could not read the conversation");
        return;
    }
    message->start = reply.history_end;
    message->revision = reply.history_revision;
    message->sent = true;
    if (!request(spaces, folder, message, AGENT_PROMPT, &reply)) {
        fail(message, "Could not send the message");
        return;
    }
    const Agent_Summary *agent = find_agent(spaces, folder, message->agent);
    if (!reply.ok) fail(message, agent != NULL && agent->waiting ? "Did not get it. Answer its question first." : reply.status);
    else set_state(message, "Gets the message");
}

static void refresh(Agent_Namespaces *spaces, uint32_t folder, Message *message) {
    const Agent_Summary *agent = find_agent(spaces, folder, message->agent);
    if (agent == NULL) {
        fail(message, "Does not work here anymore");
        return;
    }
    if (agent->away) {
        fail(message, TextFormat("Away: %s", agent_away_reason(agent)));
        return;
    }
    if (message->handover_for) {
        const Agent_Summary *returning = find_agent(spaces, folder, message->handover_for);
        if (!returning || returning->away) {
            fail(message, "Returning employee unavailable");
            return;
        }
    }
    if (message->check_in_until && GetTime() >= message->check_in_until) {
        fail(message, "Check-in expired");
        return;
    }
    if (!message->sent) {
        if (message->delivery == CHECK_IN_SUMMARY_MESSAGE && !agent->acting_lead) {
            fail(message, "No longer a temporary lead");
            return;
        }
        set_state(message, office_agent_state(agent));
        if (!agent->waiting && (message->delivery == MANUAL_MESSAGE || (!agent->busy && !agent->starting)))
            send(spaces, folder, message);
        return;
    }
    Agent_Reply reply;
    if (!request(spaces, folder, message, AGENT_LIST, &reply)) {
        fail(message, "Could not read the conversation");
        return;
    }
    if (reply.history_end < message->start) {
        fail(message, "The conversation was cleared");
        return;
    }
    message->revision = reply.history_revision;
    // A changed older record brings more text than was requested.
    size_t skip = message->start - reply.history_at;
    aids_string_builder_appendc(&table.history, '\0');
    bool asked = read_reply(message, builder_text(&table.history) + skip);
    if (agent->failed) {
        const char *status = agent_namespaces_status(spaces, folder, message->agent);
        fail(message, TextFormat("%s: %s", office_agent_state(agent), status));
        return;
    }
    message->done = asked && !agent->busy && !agent->waiting && !agent->starting;
    bool speaks = agent->busy && !agent->waiting && message->text.items.count;
    set_state(message, message->done ? "Done" : speaks ? "Speaking..." : office_agent_state(agent));
    if (message->done && message->combines) find_docs(message);
}

/* An agent answers only its newest message. The older one keeps the text that it has. */
static void close_messages(Agent_Namespaces *spaces, uint32_t folder, uint32_t agent) {
    for (size_t i = 0; i < TAB_COUNT; ++i) {
        const Meeting *meeting = &table.meetings[i];
        for (size_t j = 0; j < message_count(meeting); ++j) {
            Message *message = message_at(meeting, j);
            if (message->agent != agent || message->done || (!message->sent && (message->delivery == CHECK_IN_SUMMARY_MESSAGE || message->delivery == HANDOVER_MESSAGE)))
                continue;
            if (message->sent) refresh(spaces, folder, message);
            if (message->done) continue;
            message->done = true;
            set_state(message, "Got a newer message");
        }
    }
}

/* The pointer is valid until the next message. Returns NULL without memory. */
static Message *add_message(Meeting *meeting) {
    Message message = {0};
    aids_string_builder_init(&message.prompt);
    aids_string_builder_init(&message.text);
    if (aids_array_append(&meeting->messages, &message) == AIDS_OK) return message_at(meeting, message_count(meeting) - 1);
    office_window_say("There is not enough memory for the message.");
    return NULL;
}

static void describe(const Agent_Summary *agent, bool combines, char *role) {
    const char *leader = agent->acting_lead ? "Temporary lead" DOT : agent->reporting_to ? "" : "Boss" DOT;
    if (combines) snprintf(role, ROLE_CAP, "%sCombined takeaways", leader);
    else snprintf(role, ROLE_CAP, "%sDesk %u", leader, agent->desk);
}

/* Give a prompt to one agent. */
static Message *prepare_message(Meeting *meeting, const Agent_Summary *agent, const char *prompt, bool combines) {
    if (agent->away) return NULL;
    Message *message = add_message(meeting);
    if (message == NULL) return NULL;
    message->agent = agent->id;
    message->avatar = agent->avatar;
    message->combines = combines;
    memcpy(message->name, agent->name, sizeof message->name);
    describe(agent, combines, message->role);
    set_text(&message->prompt, prompt);
    return message;
}

static void ask(Agent_Namespaces *spaces, uint32_t folder, Meeting *meeting, const Agent_Summary *agent, const char *prompt, bool combines) {
    if (agent->away) return;
    close_messages(spaces, folder, agent->id);
    Message *message = prepare_message(meeting, agent, prompt, combines);
    if (!message) return;
    if (combines) refresh(spaces, folder, message);
    else send(spaces, folder, message);
}

static const Message *takeaways(void) {
    const Meeting *retro = &table.meetings[TAB_RETRO];
    for (size_t i = 0; i < message_count(retro); ++i)
        if (message_at(retro, i)->combines) return message_at(retro, i);
    return NULL;
}

/* A boss of others is the best choice, and then an agent without a boss. */
static const Agent_Summary *choose_lead(const Agent_Namespaces *spaces, uint32_t folder) {
    const Meeting *retro = &table.meetings[TAB_RETRO];
    const Agent_Summary *best = NULL;
    int best_score = -1;
    for (size_t i = 0; i < message_count(retro); ++i) {
        const Agent_Summary *agent = find_agent(spaces, folder, message_at(retro, i)->agent), *other;
        if (agent == NULL || agent->away || agent->failed) continue;
        bool leads = false;
        for (size_t j = 0; (other = agent_namespaces_agent(spaces, folder, j)) != NULL; ++j) leads = leads || (!other->away && other->reporting_to == agent->id);
        int score = 2 * !agent->reporting_to + leads;
        if (score > best_score) best = agent, best_score = score;
    }
    return best;
}

/* The second half of the retro: one agent gets all answers. */
static void combine(Agent_Namespaces *spaces, uint32_t folder) {
    Meeting *retro = &table.meetings[TAB_RETRO];
    table.collects = false;
    Aids_String_Builder prompt;
    aids_string_builder_init(&prompt);
    append_text(&prompt, RETRO_COMBINE);
    size_t notes = 0;
    for (size_t i = 0; i < message_count(retro); ++i) {
        const Message *message = message_at(retro, i);
        const Agent_Summary *agent = find_agent(spaces, folder, message->agent);
        if (!agent || agent->away || !message->text.items.count) continue;
        ++notes;
        append_text(&prompt, "\n\n");
        append_text(&prompt, message->name);
        append_text(&prompt, ": ");
        append_text(&prompt, builder_text(&message->text));
    }
    aids_string_builder_appendc(&prompt, '\0');
    const Agent_Summary *lead = notes ? choose_lead(spaces, folder) : NULL;
    if (lead != NULL) ask(spaces, folder, retro, lead, builder_text(&prompt), true);
    aids_string_builder_free(&prompt);
}

static Message *automatic_message(const Agent_Summary *agent, const char *prompt, Meeting_Delivery delivery) {
    Meeting *meeting = &table.meetings[TAB_ALL_HANDS];
    Message *message = prepare_message(meeting, agent, prompt, false);
    if (!message) return NULL;
    message->delivery = delivery;
    if (delivery == CHECK_IN_QUESTION_MESSAGE) message->check_in_until = GetTime() + CHECK_IN_MAX_SECONDS;
    return message;
}

static void notice(Meeting *meeting, const char *title, const char *text) {
    Message *entry = add_message(meeting);
    if (!entry) return;
    entry->done = true;
    snprintf(entry->name, sizeof entry->name, "%s", title);
    set_text(&entry->text, text);
}

void office_coffee_availability(Agent_Namespaces *spaces, uint32_t folder, const Agent_Event *event) {
    if (event->kind == AGENT_EVENT_AWAY || event->kind == AGENT_EVENT_LEAD) {
        const Agent_Summary *agent = find_agent(spaces, folder, event->agent);
        if (!agent) return;
        for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
            uint32_t id = table.pending_away[i];
            if (id && id != agent->id && find_agent(spaces, folder, id)) continue;
            table.pending_away[i] = agent->id;
            table.check_in_at = GetTime() + CHECK_IN_DELAY;
            break;
        }
        return;
    }
    const Agent_Summary *former = find_agent(spaces, folder, event->target);
    const Agent_Summary *returning = find_agent(spaces, folder, event->agent);
    if (!former || former->away || !returning || returning->away) return;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        Handover *handover = &table.handovers[i];
        if (handover->reply && handover->returning != returning->id) continue;
        Meeting *meeting = &table.meetings[TAB_ALL_HANDS];
        size_t first = message_count(meeting);
        notice(meeting, "Return handover", TextFormat("%s has returned.", returning->name));
        size_t prompt = message_count(meeting);
        Message *message = automatic_message(former, TextFormat(HANDOVER_QUESTION, returning->name), HANDOVER_MESSAGE);
        if (message) {
            message->handover_for = returning->id;
            *handover = (Handover){returning->id, prompt + 1};
        }
        else if (prompt > first) set_state(message_at(meeting, first), "Could not request the handover");
        return;
    }
}

/* One round gives all newly chosen temporary leads the same short update. */
static void begin_check_in(Agent_Namespaces *spaces, uint32_t folder) {
    Meeting *meeting = &table.meetings[TAB_ALL_HANDS];
    bool needed = false;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *away = find_agent(spaces, folder, table.pending_away[i]);
        const Agent_Summary *lead = away && away->away ? find_agent(spaces, folder, away->substitute) : NULL;
        table.check_in_leads[i] = lead && lead->acting_lead ? lead->id : 0;
        needed = needed || table.check_in_leads[i] != 0;
        table.pending_away[i] = 0;
    }
    table.check_in_at = 0;
    if (!needed) return;
    notice(meeting, "Temporary lead check-in", "A short status update for the temporary leads.");
    table.check_in_first = message_count(meeting);
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *agent = agent_namespaces_agent(spaces, folder, i);
        if (!agent) break;
        if (!agent->away) automatic_message(agent, CHECK_IN_QUESTION, CHECK_IN_QUESTION_MESSAGE);
    }
    table.check_in_end = message_count(meeting);
    if (table.check_in_first == table.check_in_end) table.check_in_end = 0;
    table.last = TAB_ALL_HANDS;
    table.call = OFFICE_COFFEE_MEETING;
}

static void finish_check_in(Agent_Namespaces *spaces, uint32_t folder) {
    Meeting *meeting = &table.meetings[TAB_ALL_HANDS];
    for (size_t i = table.check_in_first; i < table.check_in_end; ++i)
        if (!message_at(meeting, i)->done) return;
    Aids_String_Builder prompt = {.items.item_size = 1};
    append_text(&prompt, "Office check-in replies for the temporary lead. Use these updates to continue the team's work.");
    for (size_t i = table.check_in_first; i < table.check_in_end; ++i) {
        const Message *message = message_at(meeting, i);
        const Agent_Summary *agent = find_agent(spaces, folder, message->agent);
        if (!agent || agent->away || message->failed || !message->text.items.count) continue;
        append_text(&prompt, "\n\n");
        append_text(&prompt, message->name);
        append_text(&prompt, ": ");
        append_text(&prompt, builder_text(&message->text));
    }
    aids_string_builder_appendc(&prompt, '\0');
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *lead = find_agent(spaces, folder, table.check_in_leads[i]);
        if (!lead || !lead->acting_lead || lead->away) continue;
        size_t prior = 0;
        while (prior < i && table.check_in_leads[prior] != lead->id) ++prior;
        if (prior == i) automatic_message(lead, builder_text(&prompt), CHECK_IN_SUMMARY_MESSAGE);
    }
    aids_string_builder_free(&prompt);
    table.check_in_first = table.check_in_end = 0;
}

static void finish_handovers(Agent_Namespaces *spaces, uint32_t folder) {
    Meeting *meeting = &table.meetings[TAB_ALL_HANDS];
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        Handover *handover = &table.handovers[i];
        if (!handover->reply) continue;
        const Message *reply = message_at(meeting, handover->reply - 1);
        const Agent_Summary *returning = find_agent(spaces, folder, handover->returning);
        if (!returning || returning->away) {
            handover->reply = 0;
        } else if (reply->done) {
            handover->reply = 0;
            if (reply->failed || !reply->text.items.count) continue;
            Aids_String_Builder prompt = {.items.item_size = 1};
            append_text(&prompt, "Office handover from ");
            append_text(&prompt, reply->name);
            append_text(&prompt, ":\n\n");
            append_text(&prompt, builder_text(&reply->text));
            aids_string_builder_appendc(&prompt, '\0');
            automatic_message(returning, builder_text(&prompt), HANDOVER_MESSAGE);
            aids_string_builder_free(&prompt);
        }
    }
}

void office_coffee_tick(Agent_Namespaces *spaces, uint32_t folder) {
    if (GetTime() < table.next_refresh) return;
    table.next_refresh = GetTime() + REFRESH_SECONDS;
    for (size_t i = 0; i < TAB_COUNT; ++i)
        for (size_t j = 0; j < message_count(&table.meetings[i]); ++j)
            if (!message_at(&table.meetings[i], j)->done) refresh(spaces, folder, message_at(&table.meetings[i], j));
    if (table.collects && !open_message(&table.meetings[TAB_RETRO])) combine(spaces, folder);
    if (table.check_in_end > table.check_in_first) finish_check_in(spaces, folder);
    if (!table.check_in_end && table.check_in_at && GetTime() >= table.check_in_at &&
        !agent_namespaces_checking_availability(spaces, folder)) begin_check_in(spaces, folder);
    finish_handovers(spaces, folder);
}

/* Send a prompt to everybody. Returns false if nobody got it. */
static bool ask_everybody(const Office_Window *window, Tab tab, const char *prompt) {
    Meeting *meeting = &table.meetings[tab];
    size_t first = message_count(meeting), failed = 0;
    table.last = tab;
    table.call = OFFICE_COFFEE_MEETING;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *agent = &window->sim->workers[i].info;
        if (agent->id && !agent->away) ask(window->spaces, window->folder, meeting, agent, prompt, false);
    }
    size_t asked = message_count(meeting) - first;
    for (size_t i = first; i < message_count(meeting); ++i) failed += message_at(meeting, i)->failed;
    office_window_say(failed ? TextFormat("%zu of %zu agents did not get the message.", failed, asked) : NULL);
    if (failed < asked) office_cues_send();
    return failed < asked;
}

static void start_retro(const Office_Window *window) {
    forget_messages(&table.meetings[TAB_RETRO]);
    table.collects = ask_everybody(window, TAB_RETRO, RETRO_QUESTION);
}

static bool blank(const char *text) {
    return text[strspn(text, " \t\r\n")] == '\0';
}

/* A message for everybody, or a reply to the agent that combined the retro. */
static void send_draft(const Office_Window *window) {
    Meeting *meeting = &table.meetings[table.tab];
    Message *message = add_message(meeting);
    if (message == NULL) return;
    size_t index = message_count(meeting) - 1;
    message->done = true;
    snprintf(message->name, sizeof message->name, "You");
    snprintf(message->role, sizeof message->role, "%s", table.tab == TAB_ALL_HANDS ? "To everybody" : TextFormat("To %s", takeaways()->name));
    set_text(&message->text, builder_text(&meeting->draft));
    meeting->scroll.above = false;
    bool sent;
    if (table.tab == TAB_ALL_HANDS) {
        sent = ask_everybody(window, TAB_ALL_HANDS, builder_text(&meeting->draft));
    } else {
        const Agent_Summary *lead = find_agent(window->spaces, window->folder, takeaways()->agent);
        if (lead != NULL && !lead->away) ask(window->spaces, window->folder, meeting, lead, builder_text(&meeting->draft), false);
        sent = lead != NULL && !lead->away && !message_at(meeting, message_count(meeting) - 1)->failed;
        office_window_say(lead == NULL ? TextFormat("%s does not work here anymore.", takeaways()->name) :
                          sent ? NULL : TextFormat("%s did not get the message.", lead->name));
    }
    if (!sent) {  // Keep the text in the field. The answers below say why.
        message_at(meeting, index)->failed = true;
        set_state(message_at(meeting, index), "Not sent");
        return;
    }
    editor_clear_text(&window->ui->editing, &meeting->draft);
    meeting->editor = (Editor){.focused = true, .blink_start = GetTime()};
}

/* A line about the tab and its button. Returns true for a click. */
static bool draw_toolbar(const Office_Window *window, Rectangle *area, const char *about, const char *label, bool enabled, Office_Button_Kind kind) {
    const Office_Theme *theme = office_theme();
    const int inset = window->ui->border + OFFICE_WINDOW_GAP, button = office_ui_button_height(window->ui);
    Rectangle bar = {area->x, area->y, area->width, button + 2 * inset};
    office_ui_box(window->ui, bar, theme->border, theme->panel);
    float right = bar.x + bar.width - inset;
    bool clicked = office_window_button(window, label, office_window_from_right(window, &right, bar.y + inset, label), enabled, kind);
    office_window_text(window, about, (Rectangle){bar.x + inset, bar.y, right - bar.x - inset, bar.height}, theme->muted);
    area->y += bar.height + OFFICE_WINDOW_GAP;
    area->height -= bar.height + OFFICE_WINDOW_GAP;
    return clicked;
}

static bool staffed(const Office_Sim *sim) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
        if (sim->workers[i].info.id && !sim->workers[i].info.away) return true;
    return false;
}

static void return_employee(const Office_Window *window, uint32_t id) {
    Agent_Request request = {.command = AGENT_RETURN, .namespace_id = window->folder, .id = id};
    Agent_Reply reply;
    Aids_String_Builder history = {.items.item_size = 1};
    if (!agent_namespaces_request(window->spaces, &request, &reply, &history))
        office_window_say("Could not read the return result.");
    else if (!reply.ok) office_window_say(reply.status);
    else office_window_confirm("Employee returned.");
    aids_string_builder_free(&history);
}

static void draw_team(const Office_Window *window, Rectangle area) {
    const Office_UI *ui = window->ui;
    const Office_Theme *theme = office_theme();
    const int gap = OFFICE_WINDOW_GAP, line = ui->editing.line_height, cell = ui->editing.cell_width;
    const int inset = ui->border + gap, face = FACE_LINES * line, card = face + 2 * inset;
    if (draw_toolbar(window, &area, BREAK_ABOUT, BREAK_LABEL, staffed(window->sim), OFFICE_BUTTON_PLAIN)) table.call = OFFICE_COFFEE_BREAK;
    int height = 0;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Agent_Summary *agent = &window->sim->workers[i].info;
        if (agent->id) height += card + gap + (agent->away ? 2 * line : 0);
    }
    Rectangle view = office_window_scroll(window, TEAM_NAME, area, height ? height - gap : 0, false, &table.team_scroll);
    if (!height) office_window_text(window, "Nobody works here yet. Click a free desk to hire somebody.", (Rectangle){view.x, view.y, view.width, line}, theme->muted);
    float y = view.y - table.team_scroll.offset;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &window->sim->workers[i];
        const Agent_Summary *agent = &worker->info;
        if (!agent->id) continue;
        const Office_Worker *boss = agent->reporting_to ? office_sim_worker(window->sim, agent->reporting_to) : NULL;
        int row_height = card + (agent->away ? 2 * line : 0);
        bool rests = !agent->away && !agent->failed && !agent->waiting && !agent->starting && !agent->busy && !agent->background_active;
        const char *state = office_agent_state(agent);
        if (rests && worker->arrived && worker->place == OFFICE_AT_LOUNGE) state = "Lounge";
        if (rests && worker->place == OFFICE_AT_COFFEE_TABLE) state = "Coffee table";
        office_ui_box(ui, (Rectangle){view.x, y, view.width, row_height}, theme->border, theme->panel);
        table.portrait(agent->avatar, (Rectangle){view.x + inset, y + inset, face, face});
        float x = view.x + inset + face + cell;
        float edge = view.x + view.width - inset;
        float right = office_window_badge(window, state, edge, y + (card - line - 2 * ui->border) / 2,
                                          agent->away || agent->failed ? OFFICE_BADGE_ERROR : rests ? OFFICE_BADGE_OK : OFFICE_BADGE_RUN) - cell;
        office_window_text(window, agent->name, (Rectangle){x, y + inset, right - x, line}, theme->heading);
        const char *role = boss ? TextFormat("%sReports to %s" DOT "Desk %zu",
            agent->acting_lead ? "Temporary lead" DOT : "", boss->info.name, i + 1) :
                           agent->acting_lead ? TextFormat("Temporary lead" DOT "Desk %zu", i + 1) :
                           TextFormat("Boss" DOT "Reports to you" DOT "Desk %zu", i + 1);
        office_window_text(window, role, (Rectangle){x, y + inset + line, right - x, line}, theme->muted);
        if (agent->away) {
            Rectangle button = office_window_from_right(window, &edge, y + row_height - inset - office_ui_button_height(ui), "Return");
            if (office_window_row_button(window, "Return", agent->name, button, OFFICE_BUTTON_PRIMARY)) return_employee(window, agent->id);
            float width = button.x - cell - x;
            office_window_text(window, agent_away_reason(agent), (Rectangle){x, y + inset + 2 * line, width, line}, theme->text);
            office_window_text(window, office_agent_return(agent), (Rectangle){x, y + inset + 3 * line, width, line}, theme->muted);
        }
        y += row_height + gap;
    }
    office_window_end_scroll();
}

static int message_height(const Office_Window *window, Message *message, int width) {
    Office_UI *ui = window->ui;
    const int line = ui->editing.line_height, inset = ui->border + OFFICE_WINDOW_GAP;
    if (message->width != width) {
        const char *text = builder_text(&message->text);
        message->height = text[0] != '\0' ? office_ui_wrapped_height(ui, text, width) : 0;
        message->width = width;
    }
    int head = message->agent ? FACE_LINES * line : line + 2 * ui->border;
    int reason = message->agent && message->failed ? office_ui_wrapped_height(ui, message->state, width) : 0;
    int docs = message->docs[0] != '\0' ? line + 2 * ui->border + OFFICE_WINDOW_GAP : 0;
    return 2 * inset + head + (message->height || reason ? OFFICE_WINDOW_GAP : 0) + reason + message->height + docs;
}

static void draw_message(const Office_Window *window, const Message *message, Rectangle area) {
    Office_UI *ui = window->ui;
    const Office_Theme *theme = office_theme();
    const int line = ui->editing.line_height, cell = ui->editing.cell_width, inset = ui->border + OFFICE_WINDOW_GAP;
    const int width = (int)area.width - 2 * inset, badge = line + 2 * ui->border;
    bool user = !message->agent;
    office_ui_box(ui, area, user ? theme->accent_border : message->combines ? theme->ok_border : theme->border, user ? theme->accent : theme->panel);
    int head = user ? badge : FACE_LINES * line, y = (int)area.y + inset;
    float x = area.x + inset, right = area.x + area.width - inset;
    if (!user) {
        table.portrait(message->avatar, (Rectangle){x, y, head, head});
        x += head + cell;
    }
    if (message->state[0] != '\0') {
        const char *label = message->failed && !user ? "Failed" : message->state;
        Office_Badge_Kind kind = message->failed ? OFFICE_BADGE_ERROR : message->done ? OFFICE_BADGE_OK : OFFICE_BADGE_RUN;
        right = office_window_badge(window, label, right, y + (head - badge) / 2, kind) - cell;
    }
    int name = (office_ui_columns(message->name) + 2) * cell;
    office_window_text(window, message->name, (Rectangle){x, y, right - x, head}, user ? theme->accent_text : theme->heading);
    office_window_text(window, message->role, (Rectangle){x + name, y, right - x - name, head}, user ? theme->accent_text : theme->muted);
    x = area.x + inset;
    y += head + OFFICE_WINDOW_GAP;
    if (!user && message->failed) {
        office_ui_draw_wrapped(ui, message->state, (int)x, y, width, theme->err_text);
        y += office_ui_wrapped_height(ui, message->state, width);
    }
    office_ui_draw_wrapped(ui, builder_text(&message->text), (int)x, y, width, user ? theme->accent_text : theme->text);
    if (message->docs[0] == '\0') return;
    y += message->height + OFFICE_WINDOW_GAP;
    int columns = office_ui_columns(message->docs) + 2, limit = width / cell;
    office_window_badge(window, message->docs, x + (columns < limit ? columns : limit) * cell, y, OFFICE_BADGE_OK);
}

static void draw_feed(const Office_Window *window, Rectangle area, const char *hint) {
    Meeting *meeting = &table.meetings[table.tab];
    const int gap = OFFICE_WINDOW_GAP, line = window->ui->editing.line_height;
    int width = office_window_scroll_width(window, area) - 2 * (window->ui->border + gap), total = -gap;
    for (size_t i = 0; i < message_count(meeting); ++i) total += message_height(window, message_at(meeting, i), width) + gap;
    Rectangle view = office_window_scroll(window, FEED_NAME, area, total, true, &meeting->scroll);
    if (!message_count(meeting)) office_window_text(window, hint, (Rectangle){view.x, view.y, view.width, line}, office_theme()->muted);
    float y = view.y - meeting->scroll.offset;
    for (size_t i = 0; i < message_count(meeting); ++i) {
        Message *message = message_at(meeting, i);
        int height = message_height(window, message, width);
        if (y + height > view.y && y < view.y + view.height) draw_message(window, message, (Rectangle){view.x, y, view.width, height});
        y += height + gap;
    }
    office_window_end_scroll();
}

/* Ctrl+R does the same as a click. */
static void draw_microphone(const Office_Window *window, Rectangle area) {
    bool recording = office_voice_recording(), waiting = office_voice_active() && !recording;
    bool shortcut = window->accept && !waiting && ui_ctrl_down() && ui_key_pressed(KEY_R);
    const char *label = recording ? RECORDING_LABEL : waiting ? FINISHING_LABEL : MIC_LABEL;
    if (office_window_button(window, label, area, !waiting, recording ? OFFICE_BUTTON_DANGER : OFFICE_BUTTON_PLAIN) || shortcut)
        office_window_say(office_voice_toggle());
}

static void draw_composer(const Office_Window *window, Rectangle *area, bool enabled, const char *hint) {
    Office_UI *ui = window->ui;
    Meeting *meeting = &table.meetings[table.tab];
    const int gap = OFFICE_WINDOW_GAP, button = office_ui_button_height(ui);
    int height = COMPOSER_LINES * ui->editing.line_height + 2 * (ui->border + OFFICE_WINDOW_FIELD_PAD);
    Rectangle bar = {area->x, area->y + area->height - height, area->width, height};
    area->height -= height + gap;
    if (office_voice_active()) {
        const char *problem = office_voice_poll(ui, (Text_Buffer){.grow = &meeting->draft}, &meeting->editor);
        if (problem != NULL) {
            office_window_say(problem);
            table.voice_sends = false;
        }
    }
    bool spoken = table.voice_sends && !office_voice_active() && office_voice_heard();
    if (!office_voice_active()) table.voice_sends = false;
    float right = bar.x + bar.width, y = bar.y + bar.height - button;
    Rectangle send = office_window_from_right(window, &right, y, SEND_LABEL), microphone = office_window_from_right(window, &right, y, MIC_LABEL);
    meeting->editor.focused = true;  // The only text field.
    bool enter = office_window_composer(window, MESSAGE_NAME, &meeting->editor, &meeting->draft,
                                        (Rectangle){bar.x, bar.y, right - bar.x, bar.height}, hint);
    draw_microphone(window, microphone);
    if (enter && office_voice_recording()) {
        office_window_say(office_voice_toggle());
        table.voice_sends = true;
    }
    bool ready = enabled && !blank(builder_text(&meeting->draft)) && !office_voice_active();
    if (office_window_button(window, SEND_LABEL, send, ready, OFFICE_BUTTON_PRIMARY) || ((enter || spoken) && ready)) send_draft(window);
}

static void draw_retro(const Office_Window *window, Rectangle area) {
    // A second click must not send the retro again while the team answers.
    bool runs = table.collects || open_message(&table.meetings[TAB_RETRO]);
    if (draw_toolbar(window, &area, RETRO_ABOUT, RETRO_LABEL, staffed(window->sim) && !runs, OFFICE_BUTTON_PRIMARY)) start_retro(window);
    const Message *combined = takeaways();
    draw_composer(window, &area, combined != NULL && combined->done, combined != NULL ? TextFormat("Reply to %s...", combined->name) :
                  "Reply to the takeaways of the retro...");
    draw_feed(window, area, "Everybody answers here, and the boss combines the takeaways.");
}

static void draw_all_hands(const Office_Window *window, Rectangle area) {
    draw_composer(window, &area, staffed(window->sim), "Send a message to everybody in the office...");
    draw_feed(window, area, "Your message and the answers of everybody show here.");
}

void office_coffee_update(const Office_Window *window, Rectangle header, Rectangle body) {
    static void (*const draw[TAB_COUNT])(const Office_Window *window, Rectangle area) = {draw_team, draw_retro, draw_all_hands};
    const int cell = window->ui->editing.cell_width;
    float x = header.x + (office_ui_columns(TITLE) + 2) * cell;
    office_window_text(window, TITLE, header, office_theme()->heading);
    Tab next = table.tab;
    for (Tab tab = 0; tab < TAB_COUNT; ++tab) {
        Rectangle area = {x, header.y, office_ui_button_width(window->ui, tab_names[tab]), header.height};
        if (office_window_choice(window, TAB_NAME, tab_names[tab], area, tab == table.tab)) next = tab;
        x += area.width + OFFICE_WINDOW_GAP;
    }
    if (next != table.tab) office_coffee_close();  // It writes only into a visible field.
    table.tab = next;
    draw[table.tab](window, body);
}
