#ifndef CLANKER_CHAT_TOOL_H
#define CLANKER_CHAT_TOOL_H

#include <stdbool.h>
#include "../../vendor/aids.h"

#define TOOL_REPORT_PREFIX "@tool\n"
#define TOOL_REPORT_PROVIDER "provider"
#define TOOL_REPORT_INPUT "input"
#define TOOL_REPORT_OUTPUT "output"
#define TOOL_REPORT_EXTRA "extra"
#define TOOL_REPORT_DURATION "durationMs"
#define TOOL_REPORT_ELAPSED "elapsedMs"

#define TOOL_METADATA_CAP 96

typedef enum { TOOL_GENERIC, TOOL_READ, TOOL_EDIT, TOOL_SHELL, TOOL_SEARCH, TOOL_WRITE, TOOL_MAIL, TOOL_MCP, TOOL_TODO } Tool_Icon;
typedef enum { DIFF_CONTEXT, DIFF_HEADER, DIFF_ADDED, DIFF_REMOVED } Tool_Diff_Line;

typedef struct {
    char meta[TOOL_METADATA_CAP];
    size_t added, removed;
    double seconds;
    bool diff, counts_incomplete, timed, observed;
} Tool_Display;

const char *chat_todo_tool(Aids_String_Slice name);
/* A tool of Clanker's own MCP server, with any prefix that a harness adds. */
bool chat_clanker_tool(Aids_String_Slice name);
Tool_Icon chat_tool_icon(Aids_String_Slice name);
// Read a transcript tool record. If out is NULL, only read its timing.
bool chat_tool_display(Aids_String_Slice body, Tool_Icon icon, bool failed,
                       Tool_Display *display, Aids_String_Builder *out);
Tool_Diff_Line chat_tool_diff_line(Aids_String_Slice line);

#endif
