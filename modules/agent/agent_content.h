#ifndef CLANKER_AGENT_CONTENT_H
#define CLANKER_AGENT_CONTENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AGENT_SKILL_LIMIT 32
#define AGENT_SKILL_ID_CAP 64

typedef struct {
    const char *id, *name;
} Agent_Content_Entry;

typedef struct {
    char *description, *text;
} Agent_Content;

/* The last template is for the Clanker overseer only. */
extern const Agent_Content_Entry agent_prompt_templates[4];
#define AGENT_PROMPT_TEMPLATE_COUNT (sizeof agent_prompt_templates / sizeof *agent_prompt_templates)

/* Skill IDs attached to an agent, in attachment order. Fixed size so it survives a module reload. */
typedef struct {
    uint32_t count;
    char ids[AGENT_SKILL_LIMIT][AGENT_SKILL_ID_CAP];
} Agent_Skill_Set;

/* One skill found in the packaged or user skills folder. */
typedef struct {
    char id[AGENT_SKILL_ID_CAP];
    Agent_Content content;
} Agent_Skill;

bool agent_content_read(const char *resources, const char *id, bool skill, Agent_Content *content);
void agent_content_clear(Agent_Content *content);

/* A skill ID is the folder name: lowercase ASCII letters, digits and single inner hyphens. */
bool agent_skill_id_valid(const char *id);
bool agent_skill_set_valid(const Agent_Skill_Set *set);
bool agent_skill_set_has(const Agent_Skill_Set *set, const char *id);
bool agent_skill_set_add(Agent_Skill_Set *set, const char *id);
void agent_skill_set_remove(Agent_Skill_Set *set, uint32_t index);

/* Read every <id>/SKILL.md in the user and packaged skills folders, sorted by ID.
 * A user copy replaces the packaged one. Returns the first problem, or NULL.
 * Skills that cannot be read are left out and reported. */
const char *agent_skills_load(const char *resources, Agent_Skill *skills, size_t *count);
void agent_skills_clear(Agent_Skill *skills, size_t *count);

#endif
