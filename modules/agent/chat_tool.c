#include "chat_tool.h"
#include "agent_manager.h"
#include "agent_mcp.h"

#include <inttypes.h>
#include <json-c/json.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define KEY_TYPE "type"
#define KEY_TEXT "text"
#define KEY_CONTENT "content"
#define KEY_DETAILS "details"
#define KEY_DURATION "durationMs"
#define KEY_EXIT_CODE "exitCode"
#define KEY_PI_EXIT_CODE "exit_code"
#define KEY_STRUCTURED_CONTENT "structuredContent"
#define KEY_WALL_TIME "wall_time_seconds"
#define KEY_OUTPUT "output"
#define KEY_STDOUT "stdout"
#define KEY_STDERR "stderr"
#define KEY_FILE "file"
#define KEY_PATH "path"
#define KEY_START_LINE "startLine"
#define KEY_END_LINE "endLine"
#define KEY_NUM_LINES "numLines"
#define KEY_OFFSET "offset"
#define KEY_LIMIT "limit"
#define KEY_TRUNCATION "truncation"
#define KEY_TRUNCATED "truncated"
#define KEY_OUTPUT_LINES "outputLines"
#define KEY_DIFF "diff"
#define KEY_PATCH "patch"
#define KEY_STRUCTURED_PATCH "structuredPatch"
#define KEY_OLD_TEXT "oldText"
#define KEY_NEW_TEXT "newText"
#define KEY_OLD_STRING "oldString"
#define KEY_NEW_STRING "newString"
#define KEY_OLD_START "oldStart"
#define KEY_NEW_START "newStart"
#define KEY_OLD_LINES "oldLines"
#define KEY_NEW_LINES "newLines"
#define KEY_LINES "lines"
#define KEY_MATCH_COUNT "matchCount"
#define KEY_NUM_MATCHES "numMatches"
#define KEY_NUM_FILES "numFiles"
#define KEY_MATCH_LIMIT "matchLimitReached"
#define PI_NO_MATCHES "No matches found"
#define TOOL_DIFF_CELL_LIMIT 1000000u
#define PI_EXIT_PREFIX "Command exited with code "

static bool starts(Aids_String_Slice value, const char *prefix) {
    return aids_string_slice_starts_with(&value, aids_string_slice_from_cstr(prefix));
}

static bool add(Aids_String_Builder *out, Aids_String_Slice text) {
    return !text.len || aids_string_builder_append_slice(out, text) == AIDS_OK;
}

static bool add_text(Aids_String_Builder *out, const char *text) {
    return !text || add(out, aids_string_slice_from_cstr(text));
}

static Aids_String_Slice line_at(Aids_String_Slice text, size_t *at) {
    const unsigned char *start = text.str + *at;
    const unsigned char *end = memchr(start, '\n', text.len - *at);
    size_t len = end ? (size_t)(end - start) : text.len - *at;
    *at += len + (end != NULL);
    return aids_string_slice_from_parts(start, len);
}

const char *chat_todo_tool(Aids_String_Slice name) {
    static const char *const prefixes[] = {"mcp__" AGENT_MCP_NAME "__", "mcp_" AGENT_MCP_NAME "_",
        AGENT_MCP_NAME "__", AGENT_MCP_NAME "_", AGENT_MCP_NAME "-", AGENT_MCP_NAME ".", AGENT_MCP_NAME "/"};
    static const char *const tools[] = {TODO_CREATE_TOOL, TODO_LIST_TOOL, TODO_GET_TOOL, TODO_CLAIM_TOOL,
                                       TODO_UPDATE_TOOL, TODO_DELETE_TOOL};
    for (size_t i = 0; i < sizeof prefixes / sizeof *prefixes; ++i) if (starts(name, prefixes[i])) {
        size_t length = strlen(prefixes[i]);
        name.str += length;
        name.len -= length;
        break;
    }
    for (size_t i = 0; i < sizeof tools / sizeof *tools; ++i)
        if (name.len == strlen(tools[i]) && starts(name, tools[i])) return tools[i];
    return NULL;
}

static const char *const clanker_tools[] = {
    AGENT_MCP_LIST_TOOL, AGENT_MCP_LIST_SKILLS_TOOL, AGENT_MCP_SEND_TOOL, AGENT_MCP_CREATE_TOOL, AGENT_MCP_EDIT_TOOL,
    AGENT_MCP_DELETE_TOOL, AGENT_MCP_ASK_TOOL, AGENT_MCP_ATTACH_TOOL, AGENT_MCP_PREVIEW_TOOL,
    AGENT_MCP_BACKGROUND_START_TOOL, AGENT_MCP_BACKGROUND_LIST_TOOL, BACKGROUND_OUTPUT_TOOL,
    AGENT_MCP_BACKGROUND_STOP_TOOL, AGENT_MCP_BACKGROUND_DELETE_TOOL, BACKGROUND_TOOL_NAME,
    AGENT_MCP_LIST_PROJECTS_TOOL, AGENT_MCP_OPEN_PROJECT_TOOL, AGENT_MCP_CLOSE_PROJECT_TOOL, AGENT_MCP_ANSWER_TOOL,
    AGENT_MCP_CHECK_TOOL, AGENT_UPDATE_NAME,
};

bool chat_clanker_tool(Aids_String_Slice name) {
    if (chat_todo_tool(name)) return true;
    for (size_t i = 0; i < sizeof clanker_tools / sizeof *clanker_tools; ++i) {
        size_t length = strlen(clanker_tools[i]);
        if (name.len < length || memcmp(name.str + name.len - length, clanker_tools[i], length)) continue;
        // The rest is empty or has the server name, such as mcp__clanker__.
        size_t prefix = name.len - length, server = sizeof AGENT_MCP_NAME - 1;
        if (!prefix) return true;
        for (size_t at = 0; at + server <= prefix; ++at)
            if (!memcmp(name.str + at, AGENT_MCP_NAME, server)) return true;
    }
    return false;
}

Tool_Icon chat_tool_icon(Aids_String_Slice name) {
    if (chat_todo_tool(name)) return TOOL_TODO;
    if (starts(name, "mcp_") || starts(name, "MCP ") || starts(name, AGENT_MCP_NAME "_") || starts(name, AGENT_MCP_NAME "-") ||
        starts(name, AGENT_MCP_NAME ".") || starts(name, AGENT_MCP_NAME "/")) return TOOL_MCP;
    for (size_t i = 0; i < sizeof clanker_tools / sizeof *clanker_tools; ++i)
        if (name.len == strlen(clanker_tools[i]) && starts(name, clanker_tools[i])) return TOOL_MCP;
    static const struct { const char *word; Tool_Icon icon; } words[] = {
        {"read", TOOL_READ}, {"view", TOOL_READ}, {"viewing", TOOL_READ}, {"open", TOOL_READ}, {"edit", TOOL_EDIT},
        {"apply", TOOL_EDIT}, {"patch", TOOL_EDIT}, {"multiedit", TOOL_EDIT}, {"replace", TOOL_EDIT},
        {"bash", TOOL_SHELL}, {"shell", TOOL_SHELL}, {"terminal", TOOL_SHELL}, {"execute", TOOL_SHELL},
        {"run", TOOL_SHELL}, {"search", TOOL_SEARCH}, {"grep", TOOL_SEARCH}, {"glob", TOOL_SEARCH},
        {"find", TOOL_SEARCH}, {"write", TOOL_WRITE}, {"create", TOOL_WRITE},
    };
    size_t start = 0;
    for (size_t i = 0; i < name.len; ++i) if (name.str[i] == '.') start = i + 1;
    size_t end = start;
    while (end < name.len && !strchr(" _-:", name.str[end])) ++end;
    for (size_t i = 0; i < sizeof words / sizeof *words; ++i) {
        if (end - start == strlen(words[i].word) &&
            strncasecmp((const char *)name.str + start, words[i].word, end - start) == 0) return words[i].icon;
    }
    return TOOL_GENERIC;
}

Tool_Diff_Line chat_tool_diff_line(Aids_String_Slice line) {
    if (!line.len) return DIFF_CONTEXT;
    if (starts(line, "@@") || starts(line, "diff --git ") || starts(line, "+++ ") || starts(line, "--- "))
        return DIFF_HEADER;
    if (line.str[0] == '+') return DIFF_ADDED;
    if (line.str[0] == '-') return DIFF_REMOVED;
    return DIFF_CONTEXT;
}

typedef struct json_object Json;

static Json *get(Json *obj, const char *key) {
    Json *value = NULL;
    json_object_object_get_ex(obj, key, &value);
    return value;
}

static const char *string(Json *obj) {
    if (!json_object_is_type(obj, json_type_string)) return NULL;
    const char *text = json_object_get_string(obj);
    return strlen(text) == (size_t)json_object_get_string_len(obj) ? text : NULL;
}

static const char *field(Json *obj, const char *key) { return string(get(obj, key)); }

static bool number(Json *obj, const char *key, uint64_t *value) {
    Json *item = get(obj, key);
    if (!json_object_is_type(item, json_type_int) || json_object_get_int64(item) < 0) return false;
    *value = json_object_get_uint64(item);
    return true;
}

static const char *text_value(Json *obj) {
    const char *text = string(obj);
    if (text) return text;
    const char *type = field(obj, KEY_TYPE);
    if (!type || strcmp(type, KEY_TEXT) == 0) return field(obj, KEY_TEXT);
    if (strcmp(type, KEY_CONTENT) == 0) return text_value(get(obj, KEY_CONTENT));
    return NULL;
}

static bool append_output(Aids_String_Builder *out, Json *value, bool *found) {
    Json *content = get(value, KEY_CONTENT);
    if (!content) content = value;
    size_t count = json_object_is_type(content, json_type_array) ? json_object_array_length(content) : 0;
    for (size_t i = 0; i < (count ? count : 1); ++i) {
        const char *text = text_value(count ? json_object_array_get_idx(content, i) : content);
        if (!text) continue;
        if (*found && *text && out->items.count && out->items.items[out->items.count - 1] != '\n' && !add_text(out, "\n"))
            return false;
        if (!add_text(out, text)) return false;
        *found = true;
    }
    return true;
}

static bool raw_value(Aids_String_Builder *out, Json *value) {
    if (!value) return true;
    const char *text = string(value);
    return add_text(out, text ? text : json_object_to_json_string_ext(value, JSON_C_TO_STRING_PRETTY));
}

static bool patch_line(Aids_String_Builder *out, char sign, Aids_String_Slice line) {
    return aids_string_builder_appendc(out, sign) == AIDS_OK && add(out, line) && add_text(out, "\n");
}

static size_t line_count(Aids_String_Slice text) {
    size_t lines = 0;
    for (size_t i = 0; i < text.len; ++i) if (text.str[i] == '\n') ++lines;
    return lines + (text.len && text.str[text.len - 1] != '\n');
}

static bool equal_line(Aids_String_Slice a, Aids_String_Slice b, bool newline_a, bool newline_b) {
    return newline_a == newline_b && a.len == b.len && (!a.len || memcmp(a.str, b.str, a.len) == 0);
}

static Aids_String_Slice previous_line(Aids_String_Slice text, size_t *end) {
    size_t limit = *end - (text.str[*end - 1] == '\n');
    size_t start = limit;
    while (start && text.str[start - 1] != '\n') --start;
    *end = start;
    return aids_string_slice_from_parts(text.str + start, limit - start);
}

typedef struct { Aids_String_Slice text; bool newline; } Patch_Line;

static bool patch_lines(Aids_Array *out, Aids_String_Slice text, size_t at) {
    while (at < text.len) {
        Aids_String_Slice line = line_at(text, &at);
        Patch_Line entry = {.text = line, .newline = text.str[at - 1] == '\n'};
        if (aids_array_append(out, &entry) != AIDS_OK) return false;
    }
    return true;
}

static bool append_patch_line(Aids_String_Builder *out, char sign, Patch_Line line) {
    return patch_line(out, sign, line.text) &&
           (line.newline || add_text(out, "\\ No newline at end of file\n"));
}

static bool lines_equal(Patch_Line a, Patch_Line b) {
    return equal_line(a.text, b.text, a.newline, b.newline);
}

static bool compare_lines(Aids_String_Builder *out, Aids_String_Slice old, size_t a, size_t na,
                          Aids_String_Slice new, size_t b, size_t nb, Tool_Display *display) {
    Aids_Array old_rows = {.item_size = sizeof(Patch_Line)}, new_rows = {.item_size = sizeof(Patch_Line)};
    bool ok = patch_lines(&old_rows, old, a) && patch_lines(&new_rows, new, b);
    size_t stride = nb + 1;
    uint32_t *lcs = ok ? calloc((na + 1) * stride, sizeof(*lcs)) : NULL;
    if (!lcs) ok = false;
    const Patch_Line *x = (const Patch_Line *)old_rows.items, *y = (const Patch_Line *)new_rows.items;
    if (ok) {
        for (size_t i = na; i-- > 0;) {
            for (size_t j = nb; j-- > 0;) {
                uint32_t down = lcs[(i + 1) * stride + j], right = lcs[i * stride + j + 1];
                lcs[i * stride + j] = lines_equal(x[i], y[j]) ? lcs[(i + 1) * stride + j + 1] + 1 :
                                      down >= right ? down : right;
            }
        }
        for (size_t i = 0, j = 0; ok && (i < na || j < nb);) {
            if (i < na && j < nb && lines_equal(x[i], y[j])) { ok = append_patch_line(out, ' ', x[i++]); ++j; }
            else if (i < na && (j == nb || lcs[(i + 1) * stride + j] >= lcs[i * stride + j + 1])) {
                ok = append_patch_line(out, '-', x[i++]);
                ++display->removed;
            } else {
                ok = append_patch_line(out, '+', y[j++]);
                ++display->added;
            }
        }
    }
    free(lcs);
    aids_array_free(&old_rows);
    aids_array_free(&new_rows);
    return ok;
}

static bool before_after(Aids_String_Builder *out, const char *old_text, const char *new_text, Tool_Display *display) {
    Aids_String_Slice old = aids_string_slice_from_cstr(old_text), new = aids_string_slice_from_cstr(new_text);
    size_t prefix = 0, a = 0, b = 0;
    while (a < old.len && b < new.len) {
        size_t next_a = a, next_b = b;
        Aids_String_Slice x = line_at(old, &next_a), y = line_at(new, &next_b);
        if (!equal_line(x, y, old.str[next_a - 1] == '\n', new.str[next_b - 1] == '\n')) break;
        a = next_a;
        b = next_b;
        ++prefix;
    }
    size_t end_a = old.len, end_b = new.len;
    while (end_a > a && end_b > b) {
        size_t next_a = end_a, next_b = end_b;
        Aids_String_Slice x = previous_line(old, &next_a), y = previous_line(new, &next_b);
        if (!equal_line(x, y, old.str[end_a - 1] == '\n', new.str[end_b - 1] == '\n')) break;
        end_a = next_a;
        end_b = next_b;
    }
    if (a == end_a && b == end_b) return true;
    old.len = end_a;
    new.len = end_b;
    size_t removed = line_count(aids_string_slice_from_parts(old.str + a, end_a - a));
    size_t added = line_count(aids_string_slice_from_parts(new.str + b, end_b - b));
    if (removed && added && removed + 1 > TOOL_DIFF_CELL_LIMIT / (added + 1)) {
        display->counts_incomplete = true;
        return add_text(out, "Before:\n") && add_text(out, old_text) &&
               add_text(out, "\n\nAfter:\n") && add_text(out, new_text);
    }
    if (aids_string_builder_append(out, "@@ -%zu,%zu +%zu,%zu @@\n", prefix + (removed != 0), removed,
                                   prefix + (added != 0), added) != AIDS_OK) return false;
    display->diff = true;
    if (removed && added) return compare_lines(out, old, a, removed, new, b, added, display);
    while (a < end_a) {
        Aids_String_Slice line = line_at(old, &a);
        if (!patch_line(out, '-', line) || (old.str[a - 1] != '\n' && !add_text(out, "\\ No newline at end of file\n"))) return false;
    }
    while (b < end_b) {
        Aids_String_Slice line = line_at(new, &b);
        if (!patch_line(out, '+', line) || (new.str[b - 1] != '\n' && !add_text(out, "\\ No newline at end of file\n"))) return false;
    }
    display->added += added;
    display->removed += removed;
    return true;
}

static bool append_diff(Aids_String_Builder *out, const char *patch, Tool_Display *display) {
    Aids_String_Slice text = aids_string_slice_from_cstr(patch);
    if (!text.len) return true;
    if (display->diff && out->items.count && out->items.items[out->items.count - 1] != '\n' && !add_text(out, "\n")) return false;
    for (size_t at = 0; at < text.len;) {
        switch (chat_tool_diff_line(line_at(text, &at))) {
        case DIFF_ADDED: ++display->added; break;
        case DIFF_REMOVED: ++display->removed; break;
        default: break;
        }
    }
    display->diff = true;
    return add(out, text);
}

static bool structured_patch(Aids_String_Builder *out, Json *hunks, Tool_Display *display) {
    size_t n = json_object_array_length(hunks);
    for (size_t i = 0; i < n; ++i) {
        Json *h = json_object_array_get_idx(hunks, i), *lines = get(h, KEY_LINES);
        uint64_t old_start, old_lines, new_start, new_lines;
        if (!json_object_is_type(lines, json_type_array) || !number(h, KEY_OLD_START, &old_start) ||
            !number(h, KEY_OLD_LINES, &old_lines) || !number(h, KEY_NEW_START, &new_start) ||
            !number(h, KEY_NEW_LINES, &new_lines)) continue;
        if (aids_string_builder_append(out, "@@ -%" PRIu64 ",%" PRIu64 " +%" PRIu64 ",%" PRIu64 " @@\n",
                                       old_start, old_lines, new_start, new_lines) != AIDS_OK) return false;
        display->diff = true;
        for (size_t j = 0; j < json_object_array_length(lines); ++j) {
            const char *line = string(json_object_array_get_idx(lines, j));
            if (!line) continue;
            if (!add_text(out, line) || !add_text(out, "\n")) return false;
            if (*line == '+') ++display->added;
            if (*line == '-') ++display->removed;
        }
    }
    return true;
}

static bool try_diff(Aids_String_Builder *out, Json *obj, Tool_Display *display) {
    if (json_object_is_type(obj, json_type_array)) {
        for (size_t i = 0; i < json_object_array_length(obj); ++i) {
            if (!try_diff(out, json_object_array_get_idx(obj, i), display)) return false;
        }
        return true;
    }
    const char *patch = field(obj, KEY_PATCH);
    if (!patch) patch = text_value(obj);
    if (patch && (strncmp(patch, "diff --git ", sizeof "diff --git " - 1) == 0 ||
                  strncmp(patch, "@@ -", sizeof "@@ -" - 1) == 0 ||
                  (strncmp(patch, "--- ", sizeof "--- " - 1) == 0 && strstr(patch, "\n@@ -"))))
        return append_diff(out, patch, display);
    const char *diff = field(obj, KEY_DIFF);
    if (diff && *diff) return append_diff(out, diff, display);
    Json *hunks = get(obj, KEY_STRUCTURED_PATCH);
    if (json_object_is_type(hunks, json_type_array) && json_object_array_length(hunks))
        return structured_patch(out, hunks, display);
    const char *old = field(obj, KEY_OLD_TEXT), *new = field(obj, KEY_NEW_TEXT);
    // An ACP diff of a new file has no old text.
    const char *type = field(obj, KEY_TYPE);
    if (!old && new && type && strcmp(type, KEY_DIFF) == 0) old = "";
    if (!old || !new) { old = field(obj, KEY_OLD_STRING); new = field(obj, KEY_NEW_STRING); }
    if (old && new) {
        const char *path = field(obj, KEY_PATH);
        if (display->diff && !add_text(out, "\n")) return false;
        if (path && strcmp(old, new) && aids_string_builder_append(out, "--- %s\n+++ %s\n", path, path) != AIDS_OK) return false;
        return before_after(out, old, new, display);
    }
    return true;
}

static bool shell_output(Aids_String_Builder *out, Json *obj, bool *found) {
    const char *stdout_text = field(obj, KEY_STDOUT), *stderr_text = field(obj, KEY_STDERR);
    if (!stdout_text) stdout_text = field(obj, KEY_OUTPUT);
    if (!stdout_text && !stderr_text) return true;
    *found = true;
    if (!add_text(out, stdout_text)) return false;
    if (stderr_text && *stderr_text) {
        if (stdout_text && *stdout_text && (!add_text(out, "\n\nStderr:\n"))) return false;
        if (!add_text(out, stderr_text)) return false;
    }
    return true;
}

static bool report_number(Json *output, Json *extra, Json *detail, const char *key, uint64_t *value) {
    return number(extra, key, value) || number(detail, key, value) || number(output, key, value);
}

static bool pi_exit_code(Aids_String_Slice output, uint64_t *exit_code) {
    // Pi appends this line to failed Bash results. Do not scan command stdout for guesses.
    size_t end = output.len;
    while (end && (output.str[end - 1] == '\n' || output.str[end - 1] == '\r')) --end;
    if (!end) return false;
    Aids_String_Slice last = previous_line(output, &end);
    size_t prefix = sizeof PI_EXIT_PREFIX - 1;
    if (!starts(last, PI_EXIT_PREFIX) || last.len == prefix) return false;
    uint64_t code = 0;
    for (size_t i = prefix; i < last.len; ++i) {
        unsigned digit = (unsigned)last.str[i] - '0';
        if (digit > 9 || code > (UINT32_MAX - digit) / 10) return false;
        code = code * 10 + digit;
    }
    *exit_code = code;
    return true;
}

static void tool_timing(Tool_Display *display, Json *record, Json *output, Json *extra, Json *detail, bool pi) {
    uint64_t duration;
    Json *wall = get(get(output, KEY_STRUCTURED_CONTENT), KEY_WALL_TIME);
    double seconds = json_object_get_double(wall);
    if (number(record, TOOL_REPORT_DURATION, &duration) || report_number(output, extra, detail, KEY_DURATION, &duration))
        display->seconds = (double)duration / 1000;
    else if (pi && (json_object_is_type(wall, json_type_double) || json_object_is_type(wall, json_type_int)) &&
             isfinite(seconds) && seconds >= 0) display->seconds = seconds;
    else if (number(record, TOOL_REPORT_ELAPSED, &duration)) {
        display->seconds = (double)duration / 1000;
        display->observed = true;
    } else return;
    display->timed = true;
}

static void shell_meta(Tool_Display *display, Json *output, Json *extra, Json *detail, bool pi, bool failed, Aids_String_Slice text) {
    uint64_t code;
    Json *structured = get(output, KEY_STRUCTURED_CONTENT);
    if (failed && (report_number(output, extra, detail, KEY_EXIT_CODE, &code) ||
                   (pi && (number(structured, KEY_PI_EXIT_CODE, &code) || pi_exit_code(text, &code)))) && code != 0)
        snprintf(display->meta, sizeof display->meta, "exit %" PRIu64, code);
    if (!display->timed) return;
    size_t at = strlen(display->meta);
    snprintf(display->meta + at, sizeof display->meta - at, "%s%s%.2fs",
             at ? "  " : "", display->observed ? "~" : "", display->seconds);
}

static void read_meta(Tool_Display *display, Json *input, Json *file, Json *output, Json *extra,
                      Json *detail, bool pi, Aids_String_Slice text) {
    uint64_t start, end, lines;
    bool has_start = number(file, KEY_START_LINE, &start) || report_number(output, extra, detail, KEY_START_LINE, &start);
    bool has_lines = number(file, KEY_NUM_LINES, &lines) || report_number(output, extra, detail, KEY_NUM_LINES, &lines);
    bool has_end = report_number(output, extra, detail, KEY_END_LINE, &end) || number(file, KEY_END_LINE, &end);
    if (pi && text.len) {
        if (!has_start) { if (!number(input, KEY_OFFSET, &start)) start = 1; has_start = true; }
        if (!has_lines) {
            Json *truncation = get(detail, KEY_TRUNCATION);
            if (json_object_get_boolean(get(truncation, KEY_TRUNCATED))) has_lines = number(truncation, KEY_OUTPUT_LINES, &lines);
            else {
                uint64_t limit;
                lines = line_count(text);
                if (number(input, KEY_LIMIT, &limit) && limit && limit < lines) lines = limit;
                has_lines = true;
            }
        }
    }
    if (has_start && start && !has_end && has_lines && lines && lines - 1 <= UINT64_MAX - start) {
        end = start + lines - 1;
        has_end = true;
    }
    if (has_start && start && has_end && end >= start)
        snprintf(display->meta, sizeof display->meta, "L%" PRIu64 "-%" PRIu64, start, end);
    else if (has_lines) snprintf(display->meta, sizeof display->meta, "%" PRIu64 " lines", lines);
}

static void search_meta(Tool_Display *display, Json *output, Json *extra, Json *detail, bool pi,
                        Aids_String_Slice text) {
    uint64_t count;
    if (report_number(output, extra, detail, KEY_MATCH_COUNT, &count) || report_number(output, extra, detail, KEY_NUM_MATCHES, &count))
        snprintf(display->meta, sizeof display->meta, "%" PRIu64 " matches", count);
    else if (report_number(output, extra, detail, KEY_NUM_FILES, &count))
        snprintf(display->meta, sizeof display->meta, "%" PRIu64 " files", count);
    else if (pi && text.len) {
        size_t matches = 0;
        for (size_t at = 0; at < text.len;) {
            Aids_String_Slice line = line_at(text, &at);
            // Pi grep emits path:line: for a match and path-line- for context.
            for (size_t i = 1; i + 3 < line.len; ++i) {
                unsigned char sep = line.str[i];
                if (sep != ':' && sep != '-') continue;
                size_t digits = i + 1, end = digits;
                while (end < line.len && line.str[end] >= '0' && line.str[end] <= '9') ++end;
                if (end > digits && end + 1 < line.len && line.str[end] == sep && line.str[end + 1] == ' ') {
                    if (sep == ':') ++matches;
                    break;
                }
            }
        }
        if (matches || (text.len == sizeof PI_NO_MATCHES - 1 && starts(text, PI_NO_MATCHES))) {
            bool partial = get(detail, KEY_MATCH_LIMIT) || json_object_get_boolean(get(get(detail, KEY_TRUNCATION), KEY_TRUNCATED));
            snprintf(display->meta, sizeof display->meta, partial ? "%zu shown" : "%zu matches", matches);
        }
    }
}

bool chat_tool_display(Aids_String_Slice body, Tool_Icon icon, bool failed,
                       Tool_Display *display, Aids_String_Builder *out) {
    *display = (Tool_Display){0};
    if (!starts(body, TOOL_REPORT_PREFIX)) return !out || add(out, body);
    body.str += sizeof TOOL_REPORT_PREFIX - 1;
    body.len -= sizeof TOOL_REPORT_PREFIX - 1;
    if (body.len > INT_MAX) return false;
    struct json_tokener *parser = json_tokener_new();
    if (!parser) return false;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    Json *record = json_tokener_parse_ex(parser, (const char *)body.str, (int)body.len);
    bool ok = json_tokener_get_error(parser) == json_tokener_success && json_object_is_type(record, json_type_object);
    json_tokener_free(parser);
    if (!ok) { json_object_put(record); return false; }

    Json *input = get(record, TOOL_REPORT_INPUT), *output = get(record, TOOL_REPORT_OUTPUT);
    Json *extra = get(record, TOOL_REPORT_EXTRA), *detail = get(output, KEY_DETAILS), *file = get(extra, KEY_FILE);
    const char *provider = field(record, TOOL_REPORT_PROVIDER);
    bool pi = provider && strcmp(provider, AGENT_PROVIDER_PI) == 0;
    tool_timing(display, record, output, extra, detail, pi);
    if (!out) { json_object_put(record); return true; }
    if (!file) file = get(output, KEY_FILE);
    size_t start = out->items.count;
    bool found = false;
    if (!failed && (icon == TOOL_EDIT || icon == TOOL_WRITE)) {
        ok = try_diff(out, detail, display);
        if (ok && !display->diff && !display->counts_incomplete) ok = try_diff(out, extra, display);
        if (ok && !display->diff && !display->counts_incomplete) ok = try_diff(out, output, display);
        found = display->diff || display->counts_incomplete;
    } else if (icon == TOOL_SHELL) {
        ok = shell_output(out, extra, &found);
        if (ok && !found) ok = shell_output(out, output, &found);
    } else if (!failed && icon == TOOL_READ) {
        const char *text = field(file, KEY_CONTENT);
        if (text) { ok = add_text(out, text); found = true; }
    }
    if (ok && !found) ok = append_output(out, output, &found);
    if (ok && !found) ok = append_output(out, extra, &found);
    if (ok && !found && pi && icon == TOOL_SHELL) ok = shell_output(out, get(output, KEY_STRUCTURED_CONTENT), &found);
    Aids_String_Slice text = out->items.count > start ?
        aids_string_slice_from_parts(out->items.items + start, out->items.count - start) : (Aids_String_Slice){0};
    if (icon == TOOL_SHELL) shell_meta(display, output, extra, detail, pi, failed, text);
    else if (!failed && icon == TOOL_READ) read_meta(display, input, file, output, extra, detail, pi, text);
    else if (!failed && icon == TOOL_SEARCH) search_meta(display, output, extra, detail, pi, text);
    if (ok && !found) {
        Json *raw = output ? output : extra ? extra : input;
        if (raw) ok = raw_value(out, raw);
    }
    json_object_put(record);
    if (!ok) out->items.count = start;
    return ok;
}
