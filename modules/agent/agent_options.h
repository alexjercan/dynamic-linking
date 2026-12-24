#ifndef CLANKER_AGENT_OPTIONS_H
#define CLANKER_AGENT_OPTIONS_H

#include "model_catalog.h"

/* What the user can choose for an agent, and the text for it. Clanker and the Office share this. */

#define AGENT_THRESHOLD_TEXT_CAP 16

typedef struct {
    const char *id, *label, *model_provider;
    const char *levels[AGENT_THINKING_LEVEL_LIMIT];
    size_t level_count;
} Agent_Harness;

extern const Agent_Harness agent_harnesses[MODEL_HARNESS_COUNT];

/* MODEL_HARNESS_COUNT for an unknown provider. */
size_t agent_harness_index(const char *provider);
/* AGENT_THINKING_LEVEL_LIMIT for a level that the harness does not have. */
size_t agent_thinking_index(size_t harness, const char *level);
const char *agent_thinking_label(const char *level);
/* Accept a token count such as 250000, 250K, or 1M. Blank text is zero, which means off. */
bool agent_threshold_read(const char *text, uint32_t *threshold);
void agent_threshold_text(char *out, size_t size, uint32_t threshold);
/* Write how much context is used. Returns the percentage, which can be above 100. */
double agent_context_text(char *out, size_t size, const Agent_Summary *agent);

#endif
