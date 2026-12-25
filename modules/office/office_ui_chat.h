#ifndef OFFICE_UI_CHAT_H
#define OFFICE_UI_CHAT_H

#include "../agent/agent_manager.h"
#include "office_tool.h"
#include "office_ui.h"

/* The conversation with one agent: the messages, the open question, and the text field. A window
 * of the Office owns the frame around it and gives the colors of the messages. The tool calls have the
 * colors of the theme. Only one conversation is open at a time. */

typedef enum { OFFICE_CHAT_BUTTON, OFFICE_CHAT_BUTTON_PRIMARY, OFFICE_CHAT_BUTTON_DANGER } Office_Chat_Button;

/* A message between two agents. */
typedef struct {
    Color fill, border, head, text;  // text is for the names. The message has the color of all other text.
} Office_Memo_Colors;

typedef struct {
    Color text, muted, strong, link;
    Color code, rule, thumb;
    Color agent_fill, agent_border;
    Color user_fill, user_border, user_text, user_code;
    Color field, field_border, field_active;
    Color card, card_border, card_text, card_hover, card_chosen;  // A question.
    Office_Memo_Colors memo_in, memo_out;
    bool work;         // Show tool calls, files, and Copy buttons, and accept /btw.
    /* Draw a button. Returns true for a click. */
    bool (*button)(const Office_UI *ui, const char *label, Rectangle area, bool enabled, Office_Chat_Button kind);
    /* Only for work. */
    void (*icon)(Office_Icon icon, Rectangle area);
    /* Draw the face of the agent with this name. Returns false if there is none. */
    bool (*portrait)(const char *name, Rectangle area);
    /* Returns NULL if there is no such agent. */
    const char *(*agent_name)(uint32_t id);
    /* Returns zero if there is no such agent. */
    uint32_t (*agent_desk)(uint32_t id);
} Office_Chat_Style;

/* Load the unsent text of the agent. */
void office_chat_open(const Agent_Namespaces *spaces, uint32_t folder, uint32_t agent);
/* The agent of the open conversation, or zero. */
uint32_t office_chat_agent(void);
/* Save the unsent text. Answers to an open question are not saved. */
void office_chat_save(const Agent_Namespaces *spaces);
/* Free the conversation without saving. Stops the dictation. */
void office_chat_close(void);

/* Call once in each frame, before the other functions. Reads new messages and dictated text. */
void office_chat_begin(Office_UI *ui, Agent_Namespaces *spaces, const Office_Chat_Style *style);
/* The height of all messages in a width. */
int office_chat_history_height(const Office_UI *ui, int width);
/* The height of the open question or of the text field in a width. */
int office_chat_input_height(Office_UI *ui, int width);
/* Handle the input and draw. input has the height from office_chat_input_height. */
void office_chat_update(Office_UI *ui, Agent_Namespaces *spaces, const Agent_Summary *agent,
                        Rectangle history, Rectangle input, bool enabled);
/* An error or a hint, or NULL. */
const char *office_chat_notice(void);

#define OFFICE_CHAT_ROWS 32
#define OFFICE_CHAT_ACTIONS 32
#define OFFICE_CHAT_ITEMS 32
#define OFFICE_CHAT_TIMES 32

/* What the last frame showed, for tests. */
typedef struct {
    size_t messages, tools;    // tools counts all calls, also those that a closed group hides.
    size_t memos;              // Messages between agents.
    int scroll, scroll_limit;  // Pixels above the newest message.
    int question_scroll;       // Pixels.
    int draft_row;             // The first visible row of the draft.
    uint32_t question, page;   // page is the visible item of the question.
    const char *notice;        // An error, or NULL.
    const char *draft, *answer;
    bool recording, dictating;
    Rectangle microphone, send, field;
    Rectangle bar, question_bar;  // Empty if the text fits.
    bool stops;                // send ends the turn.
    size_t row_count;
    struct {
        const char *title;     // The name of the tool.
        const char *label, *target;
        Rectangle area;
        bool open;
    } rows[OFFICE_CHAT_ROWS];  // Visible rows that open and close with a click.
    size_t item_count;
    struct {
        const char *title, *pill;  // An agent, a job, or a file.
    } items[OFFICE_CHAT_ITEMS];    // Visible items of the open cards.
    size_t action_count;
    struct {
        const char *label;     // Of the button.
        Rectangle area;
    } actions[OFFICE_CHAT_ACTIONS];  // Visible small buttons in the conversation.
    size_t time_count;
    int64_t times[OFFICE_CHAT_TIMES];  // Of the visible messages and memos on the computer. Zero if unknown.
    char newest_time[32];              // The text of the last one.
} Office_Chat_Info;
Office_Chat_Info office_chat_info(void);

#endif
