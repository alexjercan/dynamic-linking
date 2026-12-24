#define _POSIX_C_SOURCE 200809L

#include "agent_protocol_internal.h"

#include <inttypes.h>
#include <stdlib.h>

#define ROLE_ASSISTANT "assistant"
#define PI_TYPE_PROMPT "prompt"
#define PI_TYPE_RESPONSE "response"
#define PI_TYPE_MESSAGE_START "message_start"
#define PI_TYPE_MESSAGE_UPDATE "message_update"
#define PI_TYPE_MESSAGE_END "message_end"
#define PI_TYPE_AGENT_SETTLED "agent_settled"
#define PI_TOOL_START "tool_execution_start"
#define PI_TOOL_UPDATE "tool_execution_update"
#define PI_KEY_PARTIAL_RESULT "partialResult"
#define PI_TOOL_END "tool_execution_end"
#define PI_KEY_TOOL_NAME "toolName"
#define PI_KEY_TOOL_RESULT "result"
#define PI_KEY_TOOL_DURATION "durationMs"
#define PI_KEY_IS_ERROR "isError"
#define PI_COMMAND_PROMPT "prompt"
#define PI_COMMAND_STEER "steer"
#define PI_COMMAND_ABORT "abort"
#define PI_COMMAND_CLEAR_QUEUE "clear_queue"
#define PI_KEY_ABORTED "aborted"
#define PI_COMMAND_SESSION_STATS "get_session_stats"
#define PI_COMMAND_STATE "get_state"
#define PI_COMMAND_COMPACT "compact"
#define PI_KEY_COMPACT_INSTRUCTIONS "customInstructions"
#define PI_KEY_ESTIMATED_TOKENS_AFTER "estimatedTokensAfter"
#define PI_KEY_SESSION_ID "sessionId"
#define PI_KEY_SESSION_FILE "sessionFile"
#define PI_KEY_CONTEXT_USAGE "contextUsage"
#define PI_KEY_TOKENS "tokens"
#define PI_DELTA_TEXT "text_delta"
#define PI_KEY_SUCCESS "success"
#define PI_KEY_DATA "data"
#define PI_KEY_DISPOSITION "disposition"
#define PI_KEY_EVENT "assistantMessageEvent"
#define PI_KEY_DELTA "delta"
#define PI_KEY_STOP_REASON "stopReason"
#define PI_KEY_ERROR_MESSAGE "errorMessage"
#define PI_DISPOSITION_HANDLED "handled"
#define PI_STOP_ERROR "error"

static bool pi_query(Agent_Protocol *p, const char *command)
{
    char id[REQUEST_ID_TEXT_CAP];
    ++p->request_id;
    protocol_format_request_id(p, id);
    Json *frame = json_object_new_object();
    protocol_put_string(frame, KEY_TYPE, command);
    protocol_put_string(frame, KEY_ID, id);
    return protocol_send_frame(p, frame);
}

static bool pi_control(Agent_Protocol *p, const char *command)
{
    Json *frame = json_object_new_object();
    protocol_put_string(frame, KEY_TYPE, command);
    return protocol_send_frame(p, frame);
}

/* Emit a complete assistant message, with only text blocks visible. */
static void snapshot(Agent_Protocol *p, Json *content)
{
    if (!json_object_is_type(content, json_type_array)) {
        protocol_fail(p, "Expected assistant message content blocks");
        return;
    }
    bool append = false;
    for (size_t i = 0; i < json_object_array_length(content); ++i) {
        Json *block = json_object_array_get_idx(content, i);
        const char *value = protocol_field(block, KEY_TEXT);
        if (!protocol_eq(protocol_field(block, KEY_TYPE), TYPE_TEXT) || !protocol_present(value)) continue;
        if (append) protocol_text(p, "\n", true);
        protocol_text(p, value, append);
        append = true;
    }
}

static bool pi_clear_queue(Agent_Protocol *p)
{
    ++p->state.pi.clears;
    return pi_control(p, PI_COMMAND_CLEAR_QUEUE);
}

/* Pi keeps a steer that comes after the turn, and adds it to the next prompt. Take it back,
 * so that the manager can send it. An open steer request can still add its text to the queue. */
static void pi_end_turn(Agent_Protocol *p)
{
    if (p->phase != PROTOCOL_TURN_CONTEXT || p->state.pi.steer_replies || p->state.pi.clears) return;
    if (p->state.pi.steers) pi_clear_queue(p);
    // Publish the current context before the manager can schedule more work.
    else pi_query(p, PI_COMMAND_SESSION_STATS);
}

static void pi_finish_turn(Agent_Protocol *p, bool cancelled)
{
    p->phase = PROTOCOL_TURN_CONTEXT;
    p->state.pi.stats_cancelled = cancelled;
    pi_end_turn(p);
}

void protocol_pi_line(Agent_Protocol *p, Json *frame)
{
    const char *type = protocol_field(frame, KEY_TYPE);
    if (p->phase == PROTOCOL_VERIFY_SESSION && protocol_eq(type, PI_TYPE_RESPONSE)) {
        char id[REQUEST_ID_TEXT_CAP];
        protocol_format_request_id(p, id);
        Json *data = protocol_get(frame, PI_KEY_DATA), *success = protocol_get(frame, PI_KEY_SUCCESS);
        if (!protocol_eq(protocol_field(frame, KEY_ID), id) || !protocol_eq(protocol_field(frame, KEY_COMMAND), PI_COMMAND_STATE) ||
            !json_object_is_type(success, json_type_boolean) || !json_object_get_boolean(success) ||
            !protocol_eq(protocol_session_field(data, PI_KEY_SESSION_ID), p->resume_id) ||
            !protocol_present(protocol_session_field(data, PI_KEY_SESSION_FILE))) {
            protocol_fail(p, "Pi did not open the saved session");
        } else {
            if (p->fork) p->session_file = json_object_get(protocol_get(data, PI_KEY_SESSION_FILE));
            p->phase = PROTOCOL_START_CONTEXT;
            pi_query(p, PI_COMMAND_SESSION_STATS);
        }
        return;
    }
    if (protocol_eq(type, PI_TYPE_RESPONSE) && protocol_eq(protocol_field(frame, KEY_COMMAND), PI_COMMAND_SESSION_STATS)) {
        char id[REQUEST_ID_TEXT_CAP];
        protocol_format_request_id(p, id);
        if (protocol_eq(protocol_field(frame, KEY_ID), id)) {
            Json *usage = json_object_get_boolean(protocol_get(frame, PI_KEY_SUCCESS)) ?
                          protocol_get(protocol_get(frame, PI_KEY_DATA), PI_KEY_CONTEXT_USAGE) : NULL;
            if (p->phase == PROTOCOL_COMPACT_CONTEXT) {
                uint64_t used, capacity;
                if (!protocol_read_count(usage, PI_KEY_TOKENS, &used)) used = p->compact_used;
                if (protocol_read_count(usage, KEY_CONTEXT_WINDOW, &capacity) && capacity) {
                    p->io.usage(p->io.context, used, capacity);
                    protocol_compact_done(p, true, used == AGENT_CONTEXT_UNKNOWN ?
                                 "Pi did not report the compacted context size." : NULL);
                } else {
                    p->io.usage(p->io.context, 0, 0);
                    protocol_compact_done(p, true, "Pi did not report the compacted context size.");
                }
            } else {
                protocol_context_usage(p, usage, PI_KEY_TOKENS, KEY_CONTEXT_WINDOW);
                if (p->phase == PROTOCOL_START_CONTEXT) protocol_ready(p);
                else if (p->phase == PROTOCOL_TURN_CONTEXT) protocol_done(p, p->state.pi.stats_cancelled, !p->state.pi.stats_cancelled);
            }
        }
        return;
    }
    const char *command = protocol_field(frame, KEY_COMMAND);
    if (p->phase == PROTOCOL_COMPACT && protocol_eq(type, PI_TYPE_RESPONSE) && protocol_eq(command, PI_COMMAND_COMPACT)) {
        char id[REQUEST_ID_TEXT_CAP];
        protocol_format_request_id(p, id);
        if (!protocol_eq(protocol_field(frame, KEY_ID), id)) return;
        if (!json_object_get_boolean(protocol_get(frame, PI_KEY_SUCCESS))) {
            protocol_compact_done(p, false, protocol_error_text(protocol_field(frame, KEY_ERROR), NULL, "Pi compaction failed."));
        } else {
            if (!protocol_read_count(protocol_get(frame, PI_KEY_DATA), PI_KEY_ESTIMATED_TOKENS_AFTER, &p->compact_used))
                p->compact_used = AGENT_CONTEXT_UNKNOWN;
            p->phase = PROTOCOL_COMPACT_CONTEXT;
            pi_query(p, PI_COMMAND_SESSION_STATS);
        }
        return;
    }
    if (protocol_eq(type, PI_TYPE_RESPONSE) && protocol_eq(command, PI_COMMAND_STEER)) {
        bool success = json_object_get_boolean(protocol_get(frame, PI_KEY_SUCCESS));
        if (p->state.pi.steer_replies) --p->state.pi.steer_replies;
        if (!success || protocol_eq(protocol_field(protocol_get(frame, PI_KEY_DATA), PI_KEY_DISPOSITION), PI_DISPOSITION_HANDLED)) {
            if (p->state.pi.steers) --p->state.pi.steers;
            const char *id = protocol_field(frame, KEY_ID);
            char *end;
            intmax_t request = id ? strtoimax(id, &end, 10) : 0;
            if (request > 0 && request <= INT64_MAX && !*end) p->io.steer_removed(p->io.context, (int64_t)request, success);
        }
        if (!success) protocol_control_error(p, false, protocol_error_text(protocol_field(frame, KEY_ERROR), NULL, "Pi rejected steering"));
        pi_end_turn(p);
        return;
    }
    if (protocol_eq(type, PI_TYPE_RESPONSE) && protocol_eq(command, PI_COMMAND_CLEAR_QUEUE)) {
        if (p->state.pi.clears) --p->state.pi.clears;
        if (json_object_get_boolean(protocol_get(frame, PI_KEY_SUCCESS))) {
            p->state.pi.steers = p->state.pi.steer_replies;
            p->io.steer_removed(p->io.context, 0, false);
        } else {
            const char *error = protocol_error_text(protocol_field(frame, KEY_ERROR), NULL, "Pi could not clear queued messages");
            if (p->phase == PROTOCOL_TURN_CONTEXT) {
                protocol_fail(p, error); // Pi would add the text to a later prompt.
                return;
            }
            protocol_control_error(p, false, error);
        }
        pi_end_turn(p);
        return;
    }
    if (protocol_eq(type, PI_TYPE_RESPONSE) && protocol_eq(command, PI_COMMAND_ABORT) && p->cancel_requested &&
        !json_object_get_boolean(protocol_get(frame, PI_KEY_SUCCESS))) {
        protocol_control_error(p, true, protocol_error_text(protocol_field(frame, KEY_ERROR), NULL, "Pi rejected the abort"));
    }
    if (p->phase != PROTOCOL_TURN) return;
    Json *message = protocol_get(frame, KEY_MESSAGE);
    if (protocol_eq(type, PI_TYPE_RESPONSE) && protocol_eq(command, PI_COMMAND_PROMPT)) {
        if (!json_object_get_boolean(protocol_get(frame, PI_KEY_SUCCESS)))
            protocol_fail(p, protocol_error_text(protocol_field(frame, KEY_ERROR), NULL, "Pi rejected the prompt"));
        else if (protocol_eq(protocol_field(protocol_get(frame, PI_KEY_DATA), PI_KEY_DISPOSITION), PI_DISPOSITION_HANDLED))
            pi_finish_turn(p, false);
    } else if (protocol_eq(type, PI_TYPE_MESSAGE_START)) {
        const char *role = protocol_field(message, KEY_ROLE);
        if (protocol_eq(role, ROLE_ASSISTANT)) p->streaming_text = false;
        else if (protocol_eq(role, ROLE_USER)) {
            if (p->state.pi.initial_user) p->state.pi.initial_user = false;
            else {
                // Pi gives no request ID here. A user message of a Pi extension also counts as the oldest steer.
                if (p->state.pi.steers) --p->state.pi.steers;
                p->io.steer_delivered(p->io.context);
            }
        }
    } else if (protocol_eq(type, PI_TYPE_MESSAGE_UPDATE)) {
        Json *update = protocol_get(frame, PI_KEY_EVENT);
        if (protocol_eq(protocol_field(update, KEY_TYPE), PI_DELTA_TEXT)) protocol_delta(p, protocol_field(update, PI_KEY_DELTA));
    } else if (protocol_eq(type, PI_TYPE_MESSAGE_END) && protocol_eq(protocol_field(message, KEY_ROLE), ROLE_ASSISTANT)) {
        json_object_put(p->state.pi.error);
        p->state.pi.error = NULL;
        if (protocol_eq(protocol_field(message, PI_KEY_STOP_REASON), PI_STOP_ERROR)) p->state.pi.error = json_object_get(message);
        else if (!p->streaming_text) snapshot(p, protocol_get(message, KEY_CONTENT));
        p->streaming_text = false;
    } else if (protocol_eq(type, PI_TOOL_START) || protocol_eq(type, PI_TOOL_UPDATE)) {
        protocol_tool(p, protocol_field(frame, KEY_TOOL_CALL_ID), protocol_field(frame, PI_KEY_TOOL_NAME), AGENT_TOOL_RUNNING,
             protocol_get(frame, KEY_ARGS), protocol_get(frame, PI_KEY_PARTIAL_RESULT), NULL, NULL);
    } else if (protocol_eq(type, PI_TOOL_END)) {
        Agent_Tool_State state = json_object_get_boolean(protocol_get(frame, PI_KEY_IS_ERROR)) ?
                                 AGENT_TOOL_FAILED : AGENT_TOOL_COMPLETE;
        protocol_tool(p, protocol_field(frame, KEY_TOOL_CALL_ID), protocol_field(frame, PI_KEY_TOOL_NAME), state,
             NULL, protocol_get(frame, PI_KEY_TOOL_RESULT), NULL, protocol_get(frame, PI_KEY_TOOL_DURATION));
    } else if (protocol_eq(type, PI_TYPE_AGENT_SETTLED)) {
        bool aborted = json_object_get_boolean(protocol_get(frame, PI_KEY_ABORTED));
        if (!aborted && p->state.pi.error)
            protocol_fail(p, protocol_error_text(protocol_field(p->state.pi.error, PI_KEY_ERROR_MESSAGE), NULL, "Pi turn failed"));
        else {
            json_object_put(p->state.pi.error);
            p->state.pi.error = NULL;
            pi_finish_turn(p, aborted);
        }
    }
}

bool protocol_pi_start(Agent_Protocol *p)
{
    if (p->resume_id) {
        p->phase = PROTOCOL_VERIFY_SESSION;
        return pi_query(p, PI_COMMAND_STATE);
    }
    p->phase = PROTOCOL_START_CONTEXT;
    return pi_query(p, PI_COMMAND_SESSION_STATS);
}

bool protocol_pi_prompt(Agent_Protocol *p, const char *prompt, Agent_Protocol_Phase phase)
{
    Json *frame = json_object_new_object();
    p->state.pi.initial_user = true;
    protocol_put_string(frame, KEY_TYPE, PI_TYPE_PROMPT);
    protocol_put_string(frame, KEY_MESSAGE, prompt);
    p->phase = phase;
    return protocol_send_frame(p, frame);
}

const char *protocol_pi_compact(Agent_Protocol *p, const char *instructions)
{
    char id[REQUEST_ID_TEXT_CAP];
    ++p->request_id;
    protocol_format_request_id(p, id);
    Json *frame = json_object_new_object();
    if (!frame) return "Could not allocate the compaction request.";
    protocol_put_string(frame, KEY_TYPE, PI_COMMAND_COMPACT);
    protocol_put_string(frame, KEY_ID, id);
    if (protocol_present(instructions)) protocol_put_string(frame, PI_KEY_COMPACT_INSTRUCTIONS, instructions);
    p->phase = PROTOCOL_COMPACT;
    return protocol_send_frame(p, frame) ? NULL : "Could not send /compact to the provider.";
}

bool protocol_pi_cancel(Agent_Protocol *p)
{
    // Pi may continue queued steering after abort unless the queue is cleared first.
    return pi_clear_queue(p) && pi_control(p, PI_COMMAND_ABORT);
}

bool agent_protocol_steer(Agent_Protocol *p, const char *message, int64_t *request_id)
{
    if (!agent_protocol_can_steer(p) || !protocol_present(message)) return false;
    Json *frame = json_object_new_object();
    char id[REQUEST_ID_TEXT_CAP];
    *request_id = ++p->request_id;
    protocol_format_request_id(p, id);
    ++p->state.pi.steers;
    ++p->state.pi.steer_replies;
    protocol_put_string(frame, KEY_TYPE, PI_COMMAND_STEER);
    protocol_put_string(frame, KEY_ID, id);
    protocol_put_string(frame, KEY_MESSAGE, message);
    return protocol_send_frame(p, frame);
}
