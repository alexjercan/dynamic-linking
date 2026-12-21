#include "agent_content.h"
#include "agent_manager.h"

#include <gio/gio.h>
#include <string.h>

#define CONFIG_APPLICATION "clanker"
#define SKILLS_DIRECTORY "skills"
#define PROMPTS_DIRECTORY "prompts"
#define SKILL_FILENAME "SKILL.md"
#define PROMPT_EXTENSION ".md"
#define FRONTMATTER_DELIMITER "---"
#define FRONTMATTER_NAME "name:"
#define FRONTMATTER_DESCRIPTION "description:"
#define SKILL_MAX_BYTES (32u * 1024u)

const Agent_Content_Entry agent_prompt_templates[] = {
    {"planner", "Planner"}, {"worker", "Worker"}, {"reviewer", "Reviewer"},
};

const Agent_Content_Entry agent_skills[] = {
    {"project-todos", "Project to-dos"},
    {"browser-design-review", "Browser design review"},
    {"background-jobs", "Background jobs"},
    {"review-findings", "Review findings"},
    {"delegation", "Delegation"},
    {"proof-of-work", "Proof of work"},
    {"project-cleanup", "Project cleanup"},
};

static GFileInputStream *open_content(const char *path, GError **error) {
    g_autoptr(GFile) file = g_file_new_for_path(path);
    return g_file_read(file, NULL, error);
}

static bool read_skill(char *input, const char *id, Agent_Content *content) {
    char *line = strchr(input, '\n');
    if (!line) return false;
    *line++ = '\0';
    if (strcmp(g_strstrip(input), FRONTMATTER_DELIMITER)) return false;
    const char *name = NULL, *description = NULL;
    while (*line) {
        char *next = strchr(line, '\n');
        if (!next) return false;
        *next++ = '\0';
        g_strchomp(line);
        if (!strcmp(line, FRONTMATTER_DELIMITER)) {
            char *text = g_strstrip(next);
            if (!name || strcmp(name, id) || !description || !*description || !*text) return false;
            content->description = g_strdup(description);
            content->text = g_strdup(text);
            return true;
        }
        if (g_str_has_prefix(line, FRONTMATTER_NAME) && !name)
            name = g_strstrip(line + sizeof FRONTMATTER_NAME - 1);
        else if (g_str_has_prefix(line, FRONTMATTER_DESCRIPTION) && !description)
            description = g_strstrip(line + sizeof FRONTMATTER_DESCRIPTION - 1);
        line = next;
    }
    return false;
}

bool agent_content_read(const char *resources, const char *id, bool skill, Agent_Content *content) {
    g_autofree char *relative = skill ? g_build_filename(SKILLS_DIRECTORY, id, SKILL_FILENAME, NULL) :
                                      g_strconcat(PROMPTS_DIRECTORY, G_DIR_SEPARATOR_S, id, PROMPT_EXTENSION, NULL);
    g_autofree char *override = g_build_filename(g_get_user_config_dir(), CONFIG_APPLICATION, relative, NULL);
    g_autoptr(GError) error = NULL;
    g_autoptr(GFileInputStream) stream = open_content(override, &error);
    if (!stream && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
        g_autofree char *packaged = g_build_filename(resources, relative, NULL);
        stream = open_content(packaged, NULL);
    }
    if (!stream) return false;
    size_t max = skill ? SKILL_MAX_BYTES : AGENT_INITIAL_PROMPT_CAP - 1;
    g_autofree char *buffer = g_malloc(max + 1);
    gsize length = 0;
    if (!g_input_stream_read_all(G_INPUT_STREAM(stream), buffer, max + 1, &length, NULL, NULL) ||
        length > max || !g_utf8_validate(buffer, (gssize)length, NULL)) return false;
    buffer[length] = '\0';
    size_t out = 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)buffer[i];
        if (c == '\r' && i + 1 < length && buffer[i + 1] == '\n') continue;
        if ((c < ' ' && c != '\t' && c != '\n') || c == 127) return false;
        buffer[out++] = (char)c;
    }
    buffer[out] = '\0';
    if (skill) return read_skill(buffer, id, content);
    char *text = g_strstrip(buffer);
    if (!*text) return false;
    content->text = g_strdup(text);
    return true;
}

void agent_content_clear(Agent_Content *content) {
    g_free(content->description);
    g_free(content->text);
    *content = (Agent_Content){0};
}
