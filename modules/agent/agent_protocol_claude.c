#define _POSIX_C_SOURCE 200809L

#include "agent_protocol_internal.h"

#include <string.h>

#define KEY_USAGE "usage"
#define CLAUDE_TYPE_USER "user"
#define CLAUDE_TOOL_USE "tool_use"
#define CLAUDE_TOOL_RESULT "tool_result"
#define CLAUDE_KEY_TOOL_USE_ID "tool_use_id"
#define CLAUDE_KEY_TOOL_USE_RESULT "tool_use_result"
#define CLAUDE_KEY_INPUT "input"
#define CLAUDE_TYPE_STREAM_EVENT "stream_event"
#define CLAUDE_TYPE_ASSISTANT "assistant"
#define CLAUDE_TYPE_RESULT "result"
#define CLAUDE_TYPE_SYSTEM "system"
#define CLAUDE_TYPE_CONTROL_REQUEST "control_request"
#define CLAUDE_TYPE_CONTROL_RESPONSE "control_response"
#define CLAUDE_KEY_REQUEST "request"
#define CLAUDE_KEY_REQUEST_ID "request_id"
#define CLAUDE_KEY_RESPONSE "response"
#define CLAUDE_KEY_TERMINAL_REASON "terminal_reason"
#define CLAUDE_SUBTYPE_INTERRUPT "interrupt"
#define CLAUDE_SUBTYPE_GET_CONTEXT_USAGE "get_context_usage"
#define CLAUDE_KEY_TOTAL_TOKENS "totalTokens"
#define CLAUDE_KEY_MAX_TOKENS "maxTokens"
#define CLAUDE_ABORTED_STREAMING "aborted_streaming"
#define CLAUDE_ABORTED_TOOLS "aborted_tools"
#define CLAUDE_EVENT_MESSAGE_START "message_start"
#define CLAUDE_EVENT_BLOCK_START "content_block_start"
#define CLAUDE_EVENT_BLOCK_DELTA "content_block_delta"
#define CLAUDE_KEY_CONTENT_BLOCK "content_block"
#define CLAUDE_DELTA_TEXT "text_delta"
#define CLAUDE_KEY_EVENT "event"
#define CLAUDE_KEY_DELTA "delta"
#define CLAUDE_KEY_PARENT_TOOL "parent_tool_use_id"
#define CLAUDE_KEY_RESULT "result"
#define CLAUDE_KEY_IS_ERROR "is_error"
#define CLAUDE_KEY_SUBTYPE "subtype"
#define CLAUDE_KEY_ERRORS "errors"
#define CLAUDE_RESULT_ERROR_PREFIX "Error:"
#define CLAUDE_SUBTYPE_SUCCESS "success"
#define CLAUDE_SUBTYPE_COMPACT_BOUNDARY "compact_boundary"
#define CLAUDE_KEY_INPUT_TOKENS "input_tokens"
#define CLAUDE_KEY_OUTPUT_TOKENS "output_tokens"
#define CLAUDE_KEY_CACHE_READ_TOKENS "cache_read_input_tokens"
#define CLAUDE_KEY_CACHE_WRITE_TOKENS "cache_creation_input_tokens"
#define CLAUDE_KEY_MODEL_USAGE "modelUsage"

static bool claude_control(Agent_Protocol *p, const char *subtype)
{
    char id[REQUEST_ID_TEXT_CAP];
    ++p->request_id;
    protocol_format_request_id(p, id);
    Json *frame = json_object_new_object();
    Json *request = json_object_new_object();
    protocol_put_string(frame, KEY_TYPE, CLAUDE_TYPE_CONTROL_REQUEST);
    protocol_put_string(frame, CLAUDE_KEY_REQUEST_ID, id);
    protocol_put_string(request, CLAUDE_KEY_SUBTYPE, subtype);
    json_object_object_add(frame, CLAUDE_KEY_REQUEST, request);
    return protocol_send_frame(p, frame);
}

void protocol_claude_clear_usage(Agent_Protocol *p)
{
    json_object_put(p->state.claude.model);
    p->state.claude.model = NULL;
    p->state.claude.used = 0;
}

/* Claude's result usage totals can span several model calls. The last main
 * assistant message reports the tokens for one context, including cached input. */
static void claude_record_usage(Agent_Protocol *p, Json *message)
{
    protocol_claude_clear_usage(p);
    Json *model = protocol_get(message, KEY_MODEL);
    Json *usage = protocol_get(message, KEY_USAGE);
    uint64_t input, output;
    if (!protocol_present(protocol_str(model)) || !protocol_read_count(usage, CLAUDE_KEY_INPUT_TOKENS, &input) ||
        !protocol_read_count(usage, CLAUDE_KEY_OUTPUT_TOKENS, &output) || UINT64_MAX - input < output) return;

    uint64_t used = input + output;
    const char *cache_keys[] = {CLAUDE_KEY_CACHE_READ_TOKENS, CLAUDE_KEY_CACHE_WRITE_TOKENS};
    for (size_t i = 0; i < sizeof cache_keys / sizeof *cache_keys; ++i) {
        if (protocol_get(usage, cache_keys[i])) {
            uint64_t count;
            if (!protocol_read_count(usage, cache_keys[i], &count) || UINT64_MAX - used < count) return;
            used += count;
        }
    }
    p->state.claude.model = json_object_get(model);
    p->state.claude.used = used;
}

static void claude_tool_start(Agent_Protocol *p, Json *block)
{
    protocol_tool(p, protocol_field(block, KEY_ID), protocol_field(block, KEY_NAME), AGENT_TOOL_RUNNING,
         protocol_get(block, CLAUDE_KEY_INPUT), NULL, NULL, NULL);
}

static void claude_content(Agent_Protocol *p, Json *content, bool assistant, Json *report)
{
    if (!json_object_is_type(content, json_type_array)) return;
    if (report) {
        size_t results = 0;
        for (size_t i = 0; i < json_object_array_length(content); ++i) {
            if (protocol_eq(protocol_field(json_object_array_get_idx(content, i), KEY_TYPE), CLAUDE_TOOL_RESULT)) ++results;
        }
        // Claude's top-level result is not keyed by tool call ID.
        if (results != 1) report = NULL;
    }
    for (size_t i = 0; i < json_object_array_length(content); ++i) {
        Json *block = json_object_array_get_idx(content, i);
        const char *type = protocol_field(block, KEY_TYPE);
        if (assistant && protocol_eq(type, CLAUDE_TOOL_USE)) claude_tool_start(p, block);
        else if (assistant && protocol_eq(type, TYPE_TEXT) && !p->streaming_text) protocol_text(p, protocol_field(block, KEY_TEXT), false);
        else if (!assistant && protocol_eq(type, CLAUDE_TOOL_RESULT)) {
            Agent_Tool_State state = json_object_get_boolean(protocol_get(block, CLAUDE_KEY_IS_ERROR)) ?
                                     AGENT_TOOL_FAILED : AGENT_TOOL_COMPLETE;
            protocol_tool(p, protocol_field(block, CLAUDE_KEY_TOOL_USE_ID), NULL, state, NULL, protocol_get(block, KEY_CONTENT), report, NULL);
        }
    }
}

static const char *claude_result_error(Json *frame)
{
    Json *errors = protocol_get(frame, CLAUDE_KEY_ERRORS);
    const char *first = json_object_is_type(errors, json_type_array)
                        ? protocol_str(json_object_array_get_idx(errors, 0)) : protocol_str(errors);
    return protocol_error_text(protocol_field(frame, CLAUDE_KEY_RESULT), first, "Claude request failed");
}

static void claude_context(Agent_Protocol *p, Json *frame, const char *type)
{
    if (protocol_eq(type, CLAUDE_TYPE_RESULT) && json_object_get_boolean(protocol_get(frame, CLAUDE_KEY_IS_ERROR))) {
        protocol_fail(p, claude_result_error(frame));
    } else if (protocol_eq(type, CLAUDE_TYPE_CONTROL_RESPONSE)) {
        Json *response = protocol_get(frame, CLAUDE_KEY_RESPONSE);
        char id[REQUEST_ID_TEXT_CAP];
        protocol_format_request_id(p, id);
        if (!protocol_eq(protocol_field(response, CLAUDE_KEY_REQUEST_ID), id)) return;
        bool success = protocol_eq(protocol_field(response, CLAUDE_KEY_SUBTYPE), CLAUDE_SUBTYPE_SUCCESS);
        Json *usage = success ? protocol_get(response, CLAUDE_KEY_RESPONSE) : NULL;
        uint64_t used, capacity;
        bool available = protocol_read_count(usage, CLAUDE_KEY_TOTAL_TOKENS, &used) &&
                         protocol_read_count(usage, CLAUDE_KEY_MAX_TOKENS, &capacity) && capacity;
        if (available) p->io.usage(p->io.context, used, capacity);
        if (p->phase == PROTOCOL_COMPACT_CONTEXT) {
            protocol_compact_done(p, true, available ? NULL : "Claude did not report the compacted context size.");
        } else if (available) protocol_ready(p);
        else protocol_fail(p, protocol_error_text(protocol_field(response, KEY_ERROR), NULL, "Claude did not report context usage."));
    }
}

void protocol_claude_line(Agent_Protocol *p, Json *frame)
{
    const char *type = protocol_field(frame, KEY_TYPE);
    if (p->phase == PROTOCOL_START_CONTEXT || p->phase == PROTOCOL_COMPACT_CONTEXT) {
        claude_context(p, frame, type);
        return;
    }
    if (p->phase != PROTOCOL_TURN && p->phase != PROTOCOL_COMPACT) return;
    const char *subtype = protocol_field(frame, CLAUDE_KEY_SUBTYPE);
    if (protocol_eq(type, CLAUDE_TYPE_SYSTEM) && protocol_eq(subtype, CLAUDE_SUBTYPE_COMPACT_BOUNDARY)) {
        protocol_claude_clear_usage(p);
        p->io.usage(p->io.context, 0, 0);
        if (p->phase == PROTOCOL_COMPACT) p->compact_confirmed = true;
        return;
    }
    if (p->phase == PROTOCOL_COMPACT) {
        if (protocol_eq(type, CLAUDE_TYPE_RESULT)) {
            const char *result = protocol_field(frame, CLAUDE_KEY_RESULT);
            bool success = protocol_eq(subtype, CLAUDE_SUBTYPE_SUCCESS) &&
                           !json_object_get_boolean(protocol_get(frame, CLAUDE_KEY_IS_ERROR));
            if (success && p->compact_confirmed) {
                p->phase = PROTOCOL_COMPACT_CONTEXT;
                claude_control(p, CLAUDE_SUBTYPE_GET_CONTEXT_USAGE);
            } else if (!success) protocol_compact_done(p, false, claude_result_error(frame));
            else if (result && strncmp(result, CLAUDE_RESULT_ERROR_PREFIX, sizeof CLAUDE_RESULT_ERROR_PREFIX - 1) == 0)
                protocol_compact_done(p, false, result);
            else protocol_compact_done(p, false, "Claude did not confirm compaction.");
        }
        return;
    }
    if (protocol_eq(type, CLAUDE_TYPE_CONTROL_RESPONSE) && p->cancel_requested) {
        Json *response = protocol_get(frame, CLAUDE_KEY_RESPONSE);
        char id[REQUEST_ID_TEXT_CAP];
        protocol_format_request_id(p, id);
        if (protocol_eq(protocol_field(response, CLAUDE_KEY_REQUEST_ID), id) &&
            !protocol_eq(protocol_field(response, CLAUDE_KEY_SUBTYPE), CLAUDE_SUBTYPE_SUCCESS)) {
            protocol_control_error(p, true, protocol_error_text(protocol_field(response, KEY_ERROR), NULL, "Claude rejected the interrupt"));
        }
    } else if (protocol_eq(type, CLAUDE_TYPE_STREAM_EVENT)) {
        Json *event = protocol_get(frame, CLAUDE_KEY_EVENT);
        const char *event_type = protocol_field(event, KEY_TYPE);
        if (protocol_eq(event_type, CLAUDE_EVENT_MESSAGE_START)) p->streaming_text = false;
        if (protocol_eq(event_type, CLAUDE_EVENT_BLOCK_START)) {
            Json *block = protocol_get(event, CLAUDE_KEY_CONTENT_BLOCK);
            if (protocol_eq(protocol_field(block, KEY_TYPE), CLAUDE_TOOL_USE)) claude_tool_start(p, block);
        } else if (protocol_eq(event_type, CLAUDE_EVENT_BLOCK_DELTA)) {
            Json *update = protocol_get(event, CLAUDE_KEY_DELTA);
            if (protocol_eq(protocol_field(update, KEY_TYPE), CLAUDE_DELTA_TEXT)) protocol_delta(p, protocol_field(update, KEY_TEXT));
        }
    } else if (protocol_eq(type, CLAUDE_TYPE_ASSISTANT)) {
        Json *message = protocol_get(frame, KEY_MESSAGE);
        if (!protocol_get(frame, CLAUDE_KEY_PARENT_TOOL)) claude_record_usage(p, message);
        claude_content(p, protocol_get(message, KEY_CONTENT), true, NULL);
    } else if (protocol_eq(type, CLAUDE_TYPE_USER)) {
        claude_content(p, protocol_get(protocol_get(frame, KEY_MESSAGE), KEY_CONTENT), false, protocol_get(frame, CLAUDE_KEY_TOOL_USE_RESULT));
    } else if (protocol_eq(type, CLAUDE_TYPE_RESULT)) {
        const char *result = protocol_field(frame, CLAUDE_KEY_RESULT);
        const char *reason = protocol_field(frame, CLAUDE_KEY_TERMINAL_REASON);
        if (p->cancel_requested && (protocol_eq(reason, CLAUDE_ABORTED_STREAMING) || protocol_eq(reason, CLAUDE_ABORTED_TOOLS))) {
            protocol_done(p, true, false);
        } else if (json_object_get_boolean(protocol_get(frame, CLAUDE_KEY_IS_ERROR)) ||
            !protocol_eq(protocol_field(frame, CLAUDE_KEY_SUBTYPE), CLAUDE_SUBTYPE_SUCCESS)) {
            protocol_fail(p, claude_result_error(frame));
        } else {
            uint64_t capacity = 0;
            if (p->state.claude.model) {
                Json *model_usage = protocol_get(protocol_get(frame, CLAUDE_KEY_MODEL_USAGE), protocol_str(p->state.claude.model));
                protocol_read_count(model_usage, KEY_CONTEXT_WINDOW, &capacity);
            }
            p->io.usage(p->io.context, p->state.claude.used, capacity);
            if (!p->turn_has_text) protocol_text(p, result, false);
            protocol_done(p, false, true);
        }
    }
}

bool protocol_claude_start(Agent_Protocol *p)
{
    p->phase = PROTOCOL_START_CONTEXT;
    return claude_control(p, CLAUDE_SUBTYPE_GET_CONTEXT_USAGE);
}

bool protocol_claude_prompt(Agent_Protocol *p, const char *prompt, Agent_Protocol_Phase phase)
{
    protocol_claude_clear_usage(p);
    Json *frame = json_object_new_object();
    Json *message = json_object_new_object();
    protocol_put_string(frame, KEY_TYPE, CLAUDE_TYPE_USER);
    protocol_put_string(message, KEY_ROLE, ROLE_USER);
    protocol_put_string(message, KEY_CONTENT, prompt);
    json_object_object_add(frame, KEY_MESSAGE, message);
    json_object_object_add(frame, CLAUDE_KEY_PARENT_TOOL, NULL);
    p->phase = phase;
    return protocol_send_frame(p, frame);
}

bool protocol_claude_cancel(Agent_Protocol *p)
{
    return claude_control(p, CLAUDE_SUBTYPE_INTERRUPT);
}
