#ifndef OFFICE_TOOL_H
#define OFFICE_TOOL_H

#include "../agent/agent_todo.h"
#include "../agent/chat_tool.h"
#include "../agent/chat_transcript.h"

/* The words and the text that the Office shows for the tool calls of an agent. */

/* Frames of tool_icons.png, in the order of gen_assets.py. */
typedef enum {
    OFFICE_ICON_READ,
    OFFICE_ICON_WRITE,
    OFFICE_ICON_TERMINAL,
    OFFICE_ICON_SEARCH,
    OFFICE_ICON_WHITEBOARD,
    OFFICE_ICON_SERVER_RACK,
    OFFICE_ICON_PRINTER,
    OFFICE_ICON_NETWORK,
    OFFICE_ICON_GEAR,
    OFFICE_ICON_MEMO,
    OFFICE_ICON_ASIDE,
    OFFICE_ICON_COUNT,
} Office_Icon;

#define OFFICE_ICON_SIZE 16
#define OFFICE_TOOL_TITLE_CAP 96
#define OFFICE_TOOL_TEXT_CAP 256

typedef struct {
    Office_Icon icon;
    Tool_Icon reader;                       // How chat_tool_display reads the record.
    const char *label;                      // The kind of work, such as "READ".
    char name[OFFICE_TOOL_TITLE_CAP];       // Without the prefix of the harness.
    char target[OFFICE_TOOL_TEXT_CAP];      // The file, the command, or the tool.
    char note[OFFICE_TOOL_TEXT_CAP];        // More about the target, or empty.
} Office_Tool;

/* Read the first line of a tool record. */
void office_tool_describe(const Chat_Message *message, Office_Tool *tool);

typedef struct {
    Tool_Display display;
    bool markdown;                          // The text is Markdown. If not, it is literal.
    size_t command;                         // Bytes of the command at the start of the text.
    char title[OFFICE_TOOL_TEXT_CAP], fact[OFFICE_TOOL_TITLE_CAP];  // Of the bar above the text.
} Office_Tool_Body;

/* Append the text of an open tool call. agent_name returns NULL for an agent that is gone. */
bool office_tool_body(const Chat_Message *message, const Office_Tool *tool, const char *(*agent_name)(uint32_t id),
                      Office_Tool_Body *body, Aids_String_Builder *text);

/* The status of a to-do in the text of a body, as it is between backquotes. Returns false for other text. */
bool office_tool_status(const char *text, Todo_Status *status);

#endif
