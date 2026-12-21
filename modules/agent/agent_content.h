#ifndef CLANKER_AGENT_CONTENT_H
#define CLANKER_AGENT_CONTENT_H

#include <stdbool.h>

typedef struct {
    const char *id, *name;
} Agent_Content_Entry;

typedef struct {
    char *description, *text;
} Agent_Content;

extern const Agent_Content_Entry agent_prompt_templates[3];
#define AGENT_PROMPT_TEMPLATE_COUNT (sizeof agent_prompt_templates / sizeof *agent_prompt_templates)

bool agent_content_read(const char *resources, const char *id, bool skill, Agent_Content *content);
void agent_content_clear(Agent_Content *content);

#endif
