#include "agent_options.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define TOKENS_PER_K 1000u
#define TOKENS_PER_M 1000000u

#define COUNT_OF(array) (sizeof (array) / sizeof (array)[0])
#define HARNESS(id, label, provider, levels) \
    {id, label, provider, {levels}, COUNT_OF(((const char *[]){levels}))}

const Agent_Harness agent_harnesses[MODEL_HARNESS_COUNT] = {
    [MODEL_HARNESS_PI] = HARNESS(AGENT_PROVIDER_PI, "Pi", NULL, AGENT_PI_THINKING_LEVELS),
    [MODEL_HARNESS_CLAUDE] = HARNESS(AGENT_PROVIDER_CLAUDE, "Claude Code", AGENT_MODEL_PROVIDER_CLAUDE,
                                    AGENT_CLAUDE_THINKING_LEVELS),
    [MODEL_HARNESS_AGY] = HARNESS(AGENT_PROVIDER_AGY, "AGY", AGENT_MODEL_PROVIDER_AGY, AGENT_AGY_THINKING_LEVELS),
    [MODEL_HARNESS_CODEX] = HARNESS(AGENT_PROVIDER_CODEX, "Codex", AGENT_MODEL_PROVIDER_CODEX, AGENT_CODEX_THINKING_LEVELS),
    [MODEL_HARNESS_COPILOT] = HARNESS(AGENT_PROVIDER_COPILOT, "GitHub Copilot", AGENT_MODEL_PROVIDER_COPILOT,
                                     AGENT_COPILOT_THINKING_LEVELS),
};

size_t agent_harness_index(const char *id) {
    for (size_t i = 0; i < MODEL_HARNESS_COUNT; ++i) {
        if (strcmp(agent_harnesses[i].id, id) == 0) return i;
    }
    return MODEL_HARNESS_COUNT;
}

size_t agent_thinking_index(size_t h, const char *level) {
    if (h >= MODEL_HARNESS_COUNT) return AGENT_THINKING_LEVEL_LIMIT;
    for (size_t i = 0; i < agent_harnesses[h].level_count; ++i) {
        if (strcmp(agent_harnesses[h].levels[i], level) == 0) return i;
    }
    return AGENT_THINKING_LEVEL_LIMIT;
}

const char *agent_thinking_label(const char *level) {
    static const struct { const char *id, *label; } levels[] = {
        {AGENT_THINKING_DEFAULT, "Default"},
        {AGENT_THINKING_OFF, "Off"}, {AGENT_THINKING_MINIMAL, "Minimal"},
        {AGENT_THINKING_LOW, "Low"}, {AGENT_THINKING_MEDIUM, "Medium"},
        {AGENT_THINKING_HIGH, "High"}, {AGENT_THINKING_XHIGH, "XHigh"},
        {AGENT_THINKING_MAX, "Max"},
    };
    for (size_t i = 0; i < COUNT_OF(levels); ++i) {
        if (strcmp(level, levels[i].id) == 0) return levels[i].label;
    }
    return level;
}

bool agent_threshold_read(const char *text, uint32_t *threshold) {
    Aids_String_Slice value = aids_string_slice_from_cstr(text);
    aids_string_slice_trim(&value);
    *threshold = 0;
    if (!value.len) return true;
    uint32_t unit = 1;
    unsigned char suffix = value.str[value.len - 1];
    if (suffix == 'K' || suffix == 'k') unit = TOKENS_PER_K;
    if (suffix == 'M' || suffix == 'm') unit = TOKENS_PER_M;
    if (unit != 1 && !--value.len) return false;
    uint32_t tokens = 0, max = AGENT_AUTO_COMPACT_MAX / unit;
    for (size_t i = 0; i < value.len; ++i) {
        unsigned digit = value.str[i] - (unsigned)'0';
        if (digit > 9 || tokens > (max - digit) / 10) return false;
        tokens = tokens * 10 + digit;
    }
    *threshold = tokens * unit;
    return true;
}

void agent_threshold_text(char *out, size_t size, uint32_t threshold) {
    uint32_t unit = threshold % TOKENS_PER_M == 0 ? TOKENS_PER_M :
                    threshold % TOKENS_PER_K == 0 ? TOKENS_PER_K : 1;
    const char *suffix = unit == TOKENS_PER_M ? "M" : unit == TOKENS_PER_K ? "K" : "";
    snprintf(out, size, "%" PRIu32 "%s", threshold / unit, suffix);
}

static void format_tokens(char *out, size_t cap, uint64_t tokens) {
    if (tokens < 1000) {
        snprintf(out, cap, "%" PRIu64, tokens);
        return;
    }
    bool millions = tokens >= 1000000;
    snprintf(out, cap, "%.*f", millions ? 2 : 1, (double)tokens / (millions ? 1000000 : 1000));
    size_t end = strlen(out);
    while (end && out[end - 1] == '0') --end;
    if (end && out[end - 1] == '.') --end;
    if (end + 1 < cap) {
        out[end++] = millions ? 'M' : 'K';
        out[end] = '\0';
    }
}

double agent_context_text(char *out, size_t size, const Agent_Summary *agent) {
    uint64_t limit = agent->compact_threshold ? agent->compact_threshold : agent->context_capacity;
    if (!limit) {
        snprintf(out, size, "n/a");
        return 0;
    }
    char total[24];
    format_tokens(total, sizeof total, limit);
    if (!agent->context_capacity || agent->context_used == AGENT_CONTEXT_UNKNOWN) {
        snprintf(out, size, "n/a / %s", total);
        return 0;
    }
    double percent = 100.0 * agent->context_used / limit;
    if (percent < 100) percent = (int)(percent + 0.5);
    char used[24];
    format_tokens(used, sizeof used, agent->context_used);
    const char *estimate = strcmp(agent->provider, AGENT_PROVIDER_PI) == 0 ? "~" : "";
    snprintf(out, size, "%s%s / %s (%.0f%%)", estimate, used, total, percent);
    return percent;
}
