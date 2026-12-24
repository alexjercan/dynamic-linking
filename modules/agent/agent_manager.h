#ifndef CLANKER_AGENT_MANAGER_H
#define CLANKER_AGENT_MANAGER_H

#include <stdbool.h>
#include <stdint.h>

#include "agent_content.h"
#include "agent_text.h"
#include "agent_browser.h"

/* Bump when changing the persisted manager, agent, or protocol state, including
 * the meaning of its fields and enum values. */
#define AGENT_MANAGER_STATE_VERSION 54u
#define AGENT_CONTEXT_UNKNOWN UINT64_MAX
#define AGENT_AUTO_COMPACT_DEFAULT 250000u
#define AGENT_AUTO_COMPACT_MAX 1000000000u
#define AGENT_LIMIT 32
#define AGENT_OFFICE_DESKS 8 // One agent for each desk.
#define AGENT_OFFICE_AVATARS 8
#define AGENT_NAME_CAP 64
#define AGENT_PROVIDER_CAP 8
#define AGENT_MODEL_CAP 128
#define AGENT_THINKING_CAP 16
#define AGENT_PRESET_LIMIT 16
#define AGENT_STATUS_CAP 160

/* Status and transcript values shared by the manager and chat UI. */
#define AGENT_STATUS_QUESTION "Waiting"
#define AGENT_STATUS_STOPPED "Stopped"
#define AGENT_STATUS_READY "Ready"
#define AGENT_STATUS_WORKING "Working"
#define AGENT_STATUS_COMPACTING "Compacting"
#define AGENT_STATUS_WAITING "Waiting"
#define AGENT_STATUS_IDLE "Idle"
#define AGENT_COMPACT_COMMAND "/compact"
#define AGENT_NEW_COMMAND "/new"
#define AGENT_CLEAR_COMMAND "/clear"
#define AGENT_BTW_COMMAND "/btw"
#define AGENT_STATUS_CANCELLING "Cancelling..."
#define AGENT_STATUS_REDIRECTING "Redirecting..."
#define AGENT_STATUS_STARTING "Starting CLI"
#define AGENT_RECORD_SEPARATOR '\x1e'
#define AGENT_RECORD_PREFIX "\x1e"
/* The last part of a record of the user, the agent, or another agent: this byte and the Unix time in seconds.
 * Records of an older version have no time. Never give it to a provider. */
#define AGENT_RECORD_TIME '\x1f'
#define AGENT_TRANSCRIPT_USER AGENT_RECORD_PREFIX "You: "
#define AGENT_TRANSCRIPT_ASSISTANT AGENT_RECORD_PREFIX "Agent: "
#define AGENT_TRANSCRIPT_PEER AGENT_RECORD_PREFIX "Peer: "
/* Communication record: serial, one state digit, newline, JSON payload. */
#define AGENT_TRANSCRIPT_PEER_OUT AGENT_RECORD_PREFIX "Peer out: "
#define AGENT_TRANSCRIPT_PEER_IN AGENT_RECORD_PREFIX "Peer in: "
#define AGENT_PEER_SENDER "sender"
#define AGENT_PEER_RECIPIENT "recipient"
#define AGENT_PEER_TEXT "text"
/* Side question to a copy of the session: the same format as a communication record.
 * Only the user sees it. Never give it to a provider. */
#define AGENT_TRANSCRIPT_BTW AGENT_RECORD_PREFIX "Btw: "
#define AGENT_BTW_QUESTION "question"
#define AGENT_BTW_ANSWER "answer" // Missing while it runs. The error after a failure.
#define AGENT_TRANSCRIPT_QUEUED AGENT_RECORD_PREFIX "Queued: "
/* Tool record body: serial and heading, preview (may be empty), then details. */
#define AGENT_TRANSCRIPT_TOOL AGENT_RECORD_PREFIX "Tool: "
#define AGENT_TRANSCRIPT_BACKGROUND AGENT_RECORD_PREFIX "Background: "
#define AGENT_TRANSCRIPT_ATTACH AGENT_RECORD_PREFIX "Attach: "
#define AGENT_TRANSCRIPT_PREVIEW AGENT_RECORD_PREFIX "Preview: "
#define AGENT_INITIAL_PROMPT_APPLIED "Initial instructions applied" // The name of a tool record.
#define AGENT_ATTACHMENT_LIMIT 16
#define AGENT_TOOL_NAME_CAP 96
#define AGENT_TOOL_HEADING_CAP (AGENT_TOOL_NAME_CAP + 32)
#define AGENT_TOOL_PREVIEW_CAP 81
#define AGENT_EVENT_TEXT_CAP 161
#define AGENT_TOOL_RUNNING_LABEL " [Running]"
#define AGENT_TOOL_DONE_LABEL " [Done]"
#define AGENT_TOOL_FAILED_LABEL " [Failed]"
#define AGENT_TOOL_UNFINISHED_LABEL " [Unfinished]"

/* A request with this id targets the selected agent. */
#define AGENT_SELECTED_ID 0u

/* Namespace of the single Clanker overseer agent. It is not a folder: it has no sidebar
 * position or to-dos, and folder commands reject it. CREATE configures it once; DELETE fails. */
#define AGENT_OVERSEER_NAMESPACE UINT32_MAX
#define AGENT_OVERSEER_NAME "Clanker" // CREATE and EDIT reject other names.

#define AGENT_PROVIDER_CLAUDE "claude"
#define AGENT_PROVIDER_PI "pi"
#define AGENT_PROVIDER_AGY "agy"
#define AGENT_PROVIDER_CODEX "codex"
#define AGENT_PROVIDER_COPILOT "copilot"
#define AGENT_MODEL_PROVIDER_CODEX "openai"
#define AGENT_MODEL_PROVIDER_GEMMA "gemma"
#define AGENT_MODEL_PROVIDER_CLAUDE "anthropic"
#define AGENT_MODEL_PROVIDER_AGY "google"
#define AGENT_MODEL_PROVIDER_COPILOT "github"

#define AGENT_THINKING_OFF "off"
#define AGENT_THINKING_MINIMAL "minimal"
#define AGENT_THINKING_LOW "low"
#define AGENT_THINKING_MEDIUM "medium"
#define AGENT_THINKING_HIGH "high"
#define AGENT_THINKING_XHIGH "xhigh"
#define AGENT_THINKING_MAX "max"
#define AGENT_THINKING_DEFAULT "default"

/* Accepted thinking levels per provider. */
#define AGENT_CLAUDE_THINKING_LEVELS \
    AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, AGENT_THINKING_HIGH, AGENT_THINKING_XHIGH, \
    AGENT_THINKING_MAX
#define AGENT_PI_THINKING_LEVELS \
    AGENT_THINKING_OFF, AGENT_THINKING_MINIMAL, AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, \
    AGENT_THINKING_HIGH, AGENT_THINKING_XHIGH, AGENT_THINKING_MAX
#define AGENT_AGY_THINKING_LEVELS \
    AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, AGENT_THINKING_HIGH, AGENT_THINKING_XHIGH
#define AGENT_CODEX_THINKING_LEVELS \
    AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, AGENT_THINKING_HIGH, AGENT_THINKING_XHIGH, AGENT_THINKING_MAX
#define AGENT_COPILOT_THINKING_LEVELS \
    AGENT_THINKING_DEFAULT, AGENT_THINKING_LOW, AGENT_THINKING_MEDIUM, AGENT_THINKING_HIGH, \
    AGENT_THINKING_XHIGH, AGENT_THINKING_MAX
#define AGENT_THINKING_LEVEL_LIMIT 7

/* Pi model IDs have the form provider/model. */
#define AGENT_PI_MODEL_SEPARATOR '/'

enum Agent_Command {
    AGENT_LIST = 1,
    AGENT_GET,
    AGENT_CREATE,
    AGENT_PROMPT,
    AGENT_EDIT,
    AGENT_CANCEL,
    AGENT_DELETE,
    AGENT_ANSWER,
    AGENT_DISMISS_QUESTION,
    AGENT_COMPACT,
    AGENT_ADD_FOLDER,
    AGENT_TOGGLE_FOLDER,
    AGENT_TOGGLE_TREE,
    AGENT_CLOSE_FOLDER,
    AGENT_STOP_CLOSE_FOLDER,
    AGENT_MOVE_FOLDER, // Move namespace_id before the folder `before`.
    AGENT_MOVE_AGENT, // Move id before its sibling `before` in namespace_id.
    AGENT_RESET, // Clear the conversation and start a fresh provider session.
    AGENT_BTW, // Ask a temporary copy of the session. Allowed in every turn state.
    AGENT_STOP, // End the CLI process of id. The next prompt or message resumes its session.
    AGENT_STOP_FOLDER, // AGENT_STOP for each agent of namespace_id. The folder stays open.
    AGENT_RETURN, // Office: make an away agent available again.
};

enum Agent_Turn_State {
    AGENT_IDLE,
    AGENT_ACTIVE,
    AGENT_CANCELLING,
    AGENT_REDIRECTING,
    AGENT_COMPACTING,
};

#define AGENT_QUESTION_LIMIT 3
#define AGENT_OPTION_LIMIT 4

typedef struct {
    uint32_t count, multiple, freeform;
    Aids_String_Builder text;
    Aids_String_Builder options[AGENT_OPTION_LIMIT];
} Agent_Question_Item;

typedef struct {
    uint32_t id, count;
    Agent_Question_Item items[AGENT_QUESTION_LIMIT];
} Agent_Question;

/* Replace out with a deep copy. out does not change if the copy fails. */
bool agent_question_copy(Agent_Question *out, const Agent_Question *question);
void agent_question_free(Agent_Question *question);

typedef struct {
    uint32_t choices; // Bit i selects option i.
    const char *text; // Borrowed for the request; NULL is empty.
} Agent_Question_Answer;

/* CREATE and EDIT both require name, provider, model, and thinking. */
typedef struct {
    uint32_t command, id;
    char provider[AGENT_PROVIDER_CAP];
    char model[AGENT_MODEL_CAP];
    char thinking[AGENT_THINKING_CAP];
    const char *prompt; // Borrowed, NUL-terminated UTF-8; instructions for AGENT_COMPACT.
    char name[AGENT_NAME_CAP];
    uint32_t history_id;
    uint64_t history_at;
    uint32_t question_id;
    Agent_Question_Answer answers[AGENT_QUESTION_LIMIT];
    uint32_t compact_threshold; // CREATE/EDIT: token count; zero disables Clanker's threshold.
    uint32_t namespace_id, history_namespace; // Zero targets the active folder.
    uint64_t history_revision; // Rewind the snapshot if a committed event changed.
    uint32_t auto_claim_todos; // CREATE/EDIT: whether to pick up project work when idle.
    const char *initial_prompt; // NULL preserves instructions on edit. Empty clears them.
    const Agent_Skill_Set *skills; // Borrowed. CREATE/EDIT: NULL keeps no skills on create and preserves them on edit.
    uint32_t take_unsent; // Move a prompt that startup could not submit into the reply.
    uint32_t before; // MOVE_FOLDER/MOVE_AGENT: target ID to insert before. Zero moves to the end.
    uint32_t set_parent, parent_id; // Office CREATE/EDIT: the agent to report to. Zero parent_id means nobody.
    uint32_t desk; // Office CREATE: desk number from 1. Zero takes the first free desk.
    uint32_t avatar; // Office CREATE/EDIT: look from 1. Zero uses the desk number on create and keeps the look on edit.
} Agent_Request;

typedef struct {
    char name[AGENT_NAME_CAP];
    Aids_String_Builder text;
} Agent_Prompt_Preset;

const char *agent_user_prompts_load(const Agent_Content_Source *source, Aids_Array *prompts);
void agent_user_prompts_clear(Aids_Array *prompts);
const char *agent_user_prompt_save(const char *name, const char *text, char *saved_name);

typedef enum {
    AGENT_AVAILABLE,
    AGENT_AWAY_HARNESS,
    AGENT_AWAY_START,
    AGENT_AWAY_EXIT,
    AGENT_AWAY_SIGNED_OUT,
    AGENT_AWAY_LIMIT,
    AGENT_AWAY_TURNS,
    AGENT_AWAY_RETRY,
} Agent_Away_Reason;

typedef struct {
    uint32_t id, running, busy; // busy holds an Agent_Turn_State value.
    uint64_t context_used, context_capacity; // Token counts. Zero capacity means unknown usage.
    char name[AGENT_NAME_CAP];
    char provider[AGENT_PROVIDER_CAP];
    char model[AGENT_MODEL_CAP];
    char thinking[AGENT_THINKING_CAP];
    uint32_t waiting, parent_id; // The normal parent, preserved throughout an Office handover.
    uint32_t reporting_to; // The effective parent. Zero means the agent can ask the user.
    uint32_t substitute; // If away, the temporary lead, or zero when none is available.
    uint32_t acting_lead; // Nonzero if the agent substitutes for any away lead.
    uint32_t compact_threshold, collapsed, auto_claim_todos;
    uint32_t background_active; // Running or finishing background jobs.
    Agent_Away_Reason away;
    int64_t away_until; // UNIX seconds. Zero means no reset time was reported.
    char away_detail[AGENT_STATUS_CAP]; // The latest error for Pi when no quota is available.
    uint32_t starting; // The CLI runs, but it does not take prompts yet.
    uint32_t failed; // The CLI could not start, or it stopped because of an error.
    uint32_t desk; // Office: desk number from 1, kept until the agent is deleted. Otherwise zero.
    uint32_t avatar; // Office: look from 1. Otherwise zero.
} Agent_Summary;

const char *agent_away_reason(const Agent_Summary *agent);

typedef struct {
    uint32_t id, count, selected, ok;
    Agent_Summary agents[AGENT_LIMIT]; // Dense list. IDs are independent of position.
    char status[AGENT_STATUS_CAP];
    // Bytes [history_at, history_end) are committed; live bytes follow.
    uint64_t history_at, history_end, live_size;
    const Agent_Question *question; // Borrowed until the next call to the manager. NULL if none is pending.
    uint32_t namespace_id;
    uint64_t history_revision;
    uint32_t opening_queued; // A first prompt waits for the provider session to open.
    // With take_unsent: bytes after the live bytes hold a prompt that startup could not submit.
    uint64_t unsent_size;
} Agent_Reply;

typedef struct Agent_Manager Agent_Manager;

typedef struct Agent_Namespaces Agent_Namespaces;
typedef struct {
    const char *path; // Borrowed from the registry.
    size_t count, running;
    bool expanded, available, closed;
} Agent_Namespace_View;

/* Use on the window thread only. No callbacks are retained across reloads. */
Agent_Namespaces *agent_namespaces_open(const char *resources);
/* An Office: one folder with its own state, and no overseer, folder catalog, or browser review.
 * Agents can message only their parent, their children, and agents with the same parent.
 * Starts the CLIs of all agents. */
Agent_Namespaces *agent_office_open(const char *resources, const char *folder);
void agent_namespaces_destroy(Agent_Namespaces *spaces);
void agent_namespaces_tick(Agent_Namespaces *spaces);
/* What the agents of an Office do, oldest first. A refused Clanker tool call makes no event. */
typedef enum {
    AGENT_EVENT_TODO, AGENT_EVENT_PEER_MSG, AGENT_EVENT_BACKGROUND, AGENT_EVENT_ATTACH_PREVIEW, AGENT_EVENT_ASK_USER,
    AGENT_EVENT_WORK_TOOL, // A tool of the harness, when the call starts.
    AGENT_EVENT_REPLY,     // The last text of a completed turn.
    AGENT_EVENT_AWAY,      // An employee went away. target is the temporary lead, if any.
    AGENT_EVENT_LEAD,      // An away employee's temporary lead changed. target is the new lead.
    AGENT_EVENT_RETURNED,  // An employee returned. target is its previous temporary lead.
} Agent_Event_Kind;
typedef struct {
    Agent_Event_Kind kind;
    uint32_t agent, target; // target is the recipient of PEER_MSG or a temporary lead.
    bool direct; // REPLY: the user sent a prompt or an answer to this turn.
    char text[AGENT_EVENT_TEXT_CAP]; // One line of message or availability text.
    char tool[AGENT_TOOL_NAME_CAP]; // Clanker tools have no harness prefix.
} Agent_Event;
/* Move up to capacity events to out. lost receives the number of events that were dropped since
 * the last call because nobody read them in time. Projects of Clanker never have events. */
bool agent_namespaces_checking_availability(const Agent_Namespaces *spaces, uint32_t id);
size_t agent_namespaces_events(Agent_Namespaces *spaces, uint32_t ns, Agent_Event *out, size_t capacity, uint64_t *lost);
size_t agent_namespaces_count(const Agent_Namespaces *spaces);
bool agent_namespaces_is_office(const Agent_Namespaces *spaces);
/* Why this app has no browser review, or NULL while it has the connection. */
const char *agent_namespaces_browser_issue(const Agent_Namespaces *spaces);
// Folder ID at sidebar position index, or zero.
uint32_t agent_namespaces_at(const Agent_Namespaces *spaces, size_t index);
typedef struct Todo_Tree Todo_Tree;
typedef struct Todo_Change Todo_Change;
const Todo_Tree *agent_namespaces_todos(const Agent_Namespaces *, uint32_t ns);
const char *agent_namespaces_todo_change(Agent_Namespaces *, uint32_t ns, const Todo_Change *);
#define AGENT_FILE_RETENTION_SECONDS (24 * 60 * 60) // Since the agent last presented the file.
typedef struct Background_Pool Background_Pool;
const Background_Pool *agent_namespaces_background(const Agent_Namespaces *, uint32_t ns, uint32_t agent);
const char *agent_namespaces_background_action(Agent_Namespaces *, uint32_t ns, uint32_t agent,
                                               uint32_t job, bool stop);
/* Call add with the absolute path of each file that the agent presented in its conversation, oldest
 * first, without detached files. Files leave this list also after AGENT_FILE_RETENTION_SECONDS, and
 * temporary files outside the project when they are gone from the disk. Returns false if add does, or if a record is not readable. */
bool agent_namespaces_files(const Agent_Namespaces *, uint32_t ns, uint32_t agent,
                            bool (*add)(void *context, const char *path), void *context);
/* Unix time in seconds at which the agent last presented this file, or zero. */
int64_t agent_namespaces_file_time(const Agent_Namespaces *, uint32_t ns, uint32_t agent, const char *path);
/* Remove a path from agent_namespaces_files until the agent presents it again. The file on the disk
 * and the conversation do not change. Returns NULL or an error. */
const char *agent_namespaces_detach_file(Agent_Namespaces *, uint32_t ns, uint32_t agent, const char *path);
Agent_Namespace_View agent_namespaces_view(const Agent_Namespaces *spaces, uint32_t id);
/* Deliver a user review prompt with the same rules as browser review comments.
 * Poll with started set after REVIEW_SENDING. Keep prompt at the same address until it settles. */
Review_Delivery agent_namespaces_deliver(Agent_Namespaces *, uint32_t ns, uint32_t agent, const char *prompt, bool started);
/* Save a review attachment in the workspace state directory and return its absolute path. */
bool agent_namespaces_capture(Agent_Namespaces *, uint32_t ns, const char *name, const char *temp,
                              const void *data, size_t size, char *path, size_t capacity);
const Agent_Summary *agent_namespaces_agent(const Agent_Namespaces *spaces, uint32_t id, size_t index);
/* What the agent does, or why its CLI failed. */
const char *agent_namespaces_status(const Agent_Namespaces *, uint32_t ns, uint32_t agent);
const char *agent_namespaces_initial_prompt(const Agent_Namespaces *, uint32_t ns, uint32_t agent);
const Agent_Skill_Set *agent_namespaces_skills(const Agent_Namespaces *, uint32_t ns, uint32_t agent);
const Agent_Prompt_Preset *agent_namespaces_presets(const Agent_Namespaces *, uint32_t ns, size_t *count);
/* Replace history with the committed delta and live text. False means a
 * snapshot allocation failed; the command may already have run. */
/* Composer draft of one agent, kept in its workspace state folder. Missing drafts load as NULL. */
bool agent_namespaces_draft_load(const Agent_Namespaces *spaces, uint32_t ns, uint32_t id, char **text, size_t *size);
/* Empty text removes the draft. Unknown agents and closed folders succeed without writing. */
bool agent_namespaces_draft_save(const Agent_Namespaces *spaces, uint32_t ns, uint32_t id, const char *text, size_t size);
/* A setting of an Office, in its own file. A missing one loads as NULL. */
typedef enum { AGENT_OFFICE_THEME, AGENT_OFFICE_SOUNDS, AGENT_OFFICE_SETTING_COUNT } Agent_Office_Setting;
bool agent_office_setting_load(const Agent_Namespaces *spaces, Agent_Office_Setting setting, char **text, size_t *size);
/* The same for the office of a folder that is not open here. */
bool agent_office_setting_peek(const char *folder, Agent_Office_Setting setting, char **text, size_t *size);
bool agent_office_setting_save(const Agent_Namespaces *spaces, Agent_Office_Setting setting, const char *text, size_t size);
bool agent_namespaces_request(Agent_Namespaces *spaces, const Agent_Request *request,
                              Agent_Reply *reply, Aids_String_Builder *history);

#endif
