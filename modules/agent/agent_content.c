#include "agent_content.h"
#include "agent_manager.h"

#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

#define SKILLS_DIRECTORY "skills"
#define PROMPTS_DIRECTORY "prompts"
#define CUSTOM_PROMPTS_DIRECTORY "custom"
#define SKILL_FILENAME "SKILL.md"
#define PROMPT_EXTENSION ".md"
#define FRONTMATTER_DELIMITER "---"
#define FRONTMATTER_NAME "name:"
#define FRONTMATTER_DESCRIPTION "description:"
#define MARKDOWN_MAX_BYTES (32u * 1024u)

const Agent_Content_Source agent_content_clanker = {"assets", "clanker"};
const Agent_Content_Source agent_content_office = {"assets/office", "clanker-office"};

const Agent_Content_Entry agent_prompt_templates[] = {
    {"planner", "Planner"}, {"worker", "Worker"}, {"reviewer", "Reviewer"}, {"clanker", "Orchestrator"},
};
const Agent_Content_Entry agent_office_templates[] = {
    {"team-lead", "Team Lead"}, {"engineer", "Engineer"}, {"reviewer", "Reviewer"},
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

static char *read_markdown(GFileInputStream *stream, size_t max) {
    g_autofree char *buffer = g_malloc(max + 1);
    gsize length = 0;
    if (!g_input_stream_read_all(G_INPUT_STREAM(stream), buffer, max + 1, &length, NULL, NULL) ||
        length > max || !g_utf8_validate(buffer, (gssize)length, NULL)) return NULL;
    buffer[length] = '\0';
    size_t out = 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)buffer[i];
        if (c == '\r' && i + 1 < length && buffer[i + 1] == '\n') continue;
        if ((c < ' ' && c != '\t' && c != '\n') || c == 127) return NULL;
        buffer[out++] = (char)c;
    }
    buffer[out] = '\0';
    return g_steal_pointer(&buffer);
}

bool agent_content_read(const Agent_Content_Source *source, const char *resources, const char *id, bool skill,
                        Agent_Content *content) {
    g_autofree char *relative = skill ? g_build_filename(SKILLS_DIRECTORY, id, SKILL_FILENAME, NULL) :
                                      g_strconcat(PROMPTS_DIRECTORY, G_DIR_SEPARATOR_S, id, PROMPT_EXTENSION, NULL);
    g_autofree char *override = g_build_filename(g_get_user_config_dir(), source->user, relative, NULL);
    g_autoptr(GError) error = NULL;
    g_autoptr(GFileInputStream) stream = open_content(override, &error);
    if (!stream && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
        g_autofree char *packaged = g_build_filename(resources, source->packaged, relative, NULL);
        stream = open_content(packaged, NULL);
    }
    if (!stream) return false;
    g_autofree char *buffer = read_markdown(stream, MARKDOWN_MAX_BYTES);
    if (!buffer) return false;
    if (skill) return read_skill(buffer, id, content);
    char *text = g_strstrip(buffer);
    if (!*text) return false;
    content->text = g_strdup(text);
    return true;
}

bool agent_skill_id_valid(const char *id) {
    size_t length = 0;
    while (length < AGENT_SKILL_ID_CAP && id[length]) ++length;
    if (!length || length == AGENT_SKILL_ID_CAP || id[0] == '-' || id[length - 1] == '-') return false;
    for (size_t i = 0; i < length; ++i) {
        char c = id[i];
        if (c == '-' && id[i + 1] == '-') return false;
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-') return false;
    }
    return true;
}

bool agent_skill_set_has(const Agent_Skill_Set *set, const char *id) {
    for (uint32_t i = 0; i < set->count && i < AGENT_SKILL_LIMIT; ++i)
        if (!strncmp(set->ids[i], id, AGENT_SKILL_ID_CAP)) return true;
    return false;
}

bool agent_skill_set_valid(const Agent_Skill_Set *set) {
    if (set->count > AGENT_SKILL_LIMIT) return false;
    for (uint32_t i = 0; i < set->count; ++i) {
        if (!agent_skill_id_valid(set->ids[i])) return false;
        for (uint32_t j = 0; j < i; ++j)
            if (!strcmp(set->ids[i], set->ids[j])) return false;
    }
    return true;
}

bool agent_skill_set_add(Agent_Skill_Set *set, const char *id) {
    if (set->count >= AGENT_SKILL_LIMIT || !agent_skill_id_valid(id) || agent_skill_set_has(set, id)) return false;
    g_strlcpy(set->ids[set->count++], id, AGENT_SKILL_ID_CAP);
    return true;
}

void agent_skill_set_remove(Agent_Skill_Set *set, uint32_t index) {
    if (index >= set->count) return;
    memmove(set->ids[index], set->ids[index + 1], (set->count - index - 1) * sizeof set->ids[0]);
    memset(set->ids[--set->count], 0, sizeof set->ids[0]);
}

static int compare_skills(const void *a, const void *b) {
    return strcmp(((const Agent_Skill *)a)->id, ((const Agent_Skill *)b)->id);
}

/* Add the skill folder names under root. A missing folder has no skills. */
static const char *find_skills(const char *root, Agent_Skill *skills, size_t *count) {
    g_autoptr(GError) error = NULL;
    GDir *dir = g_dir_open(root, 0, &error);
    if (!dir) return g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT) ? NULL : "Could not open a skills folder.";
    const char *problem = NULL;
    for (const char *name; (name = g_dir_read_name(dir));) {
        g_autofree char *file = g_build_filename(root, name, SKILL_FILENAME, NULL);
        if (!g_file_test(file, G_FILE_TEST_IS_REGULAR)) continue;
        if (!agent_skill_id_valid(name)) {
            if (!problem) problem = "A skill folder name is not a valid skill ID.";
            continue;
        }
        bool known = false;
        for (size_t i = 0; i < *count && !known; ++i) known = !strcmp(skills[i].id, name);
        if (known) continue;
        if (*count == AGENT_SKILL_LIMIT) {
            if (!problem) problem = "There are more skills than Clanker can list.";
            break;
        }
        g_strlcpy(skills[(*count)++].id, name, AGENT_SKILL_ID_CAP);
    }
    g_dir_close(dir);
    return problem;
}

const char *agent_skills_load(const Agent_Content_Source *source, const char *resources, Agent_Skill *skills,
                              size_t *count) {
    agent_skills_clear(skills, count);
    g_autofree char *user = g_build_filename(g_get_user_config_dir(), source->user, SKILLS_DIRECTORY, NULL);
    g_autofree char *packaged = g_build_filename(resources, source->packaged, SKILLS_DIRECTORY, NULL);
    const char *problem = find_skills(user, skills, count);
    const char *packaged_problem = find_skills(packaged, skills, count);
    if (!problem) problem = packaged_problem;
    if (*count > 1) qsort(skills, *count, sizeof *skills, compare_skills);
    static char unreadable[AGENT_SKILL_ID_CAP + 48];
    size_t kept = 0;
    for (size_t i = 0; i < *count; ++i) {
        Agent_Skill skill = skills[i];
        skill.content = (Agent_Content){0};
        if (!agent_content_read(source, resources, skill.id, true, &skill.content)) {
            if (!problem) {
                snprintf(unreadable, sizeof unreadable, "Could not load %s/" SKILL_FILENAME ".", skill.id);
                problem = unreadable;
            }
            continue;
        }
        skills[kept++] = skill;
    }
    for (size_t i = kept; i < *count; ++i) skills[i] = (Agent_Skill){0};
    *count = kept;
    return problem;
}

void agent_skills_clear(Agent_Skill *skills, size_t *count) {
    for (size_t i = 0; i < *count; ++i) {
        agent_content_clear(&skills[i].content);
        skills[i] = (Agent_Skill){0};
    }
    *count = 0;
}

static char *user_prompts_directory(const Agent_Content_Source *source) {
    return g_build_filename(g_get_user_config_dir(), source->user, PROMPTS_DIRECTORY, CUSTOM_PROMPTS_DIRECTORY, NULL);
}

static bool portable_prompt_name(const char *name) {
    if (!*name || *name == '.' || name[strlen(name) - 1] == '.' || !g_utf8_validate(name, -1, NULL)) return false;
    for (const unsigned char *c = (const unsigned char *)name; *c; ++c)
        if (*c < ' ' || *c == 127 || strchr("<>:\"/\\|?*", *c)) return false;
    // Windows reserves device names even when they have a file extension.
    g_autofree char *stem = g_ascii_strup(name, (gssize)strcspn(name, "."));
    g_strchomp(stem);
    if (!strcmp(stem, "CON") || !strcmp(stem, "PRN") || !strcmp(stem, "AUX") || !strcmp(stem, "NUL")) return false;
    return !(g_str_has_prefix(stem, "COM") || g_str_has_prefix(stem, "LPT")) ||
           (strlen(stem) != 4 || !g_ascii_isdigit(stem[3]));
}

static bool prompt_has_text(const char *text) {
    Aids_String_Slice value = aids_string_slice_from_cstr(text);
    aids_string_slice_trim(&value);
    return value.len != 0;
}

static int compare_prompt_names(const void *a, const void *b) {
    return strcmp(((const Agent_Prompt_Preset *)a)->name, ((const Agent_Prompt_Preset *)b)->name);
}

void agent_user_prompts_clear(Aids_Array *prompts) {
    Agent_Prompt_Preset *items = (Agent_Prompt_Preset *)prompts->items;
    for (size_t i = 0; items && i < prompts->count; ++i) aids_string_builder_free(&items[i].text);
    aids_array_free(prompts);
}

const char *agent_user_prompts_load(const Agent_Content_Source *source, Aids_Array *prompts) {
    agent_user_prompts_clear(prompts);
    g_autofree char *path = user_prompts_directory(source);
    g_autoptr(GError) error = NULL;
    GDir *dir = g_dir_open(path, 0, &error);
    if (!dir) return g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT) ?
                     NULL : "Could not open the custom prompts folder.";
    const char *problem = NULL;
    for (const char *file; (file = g_dir_read_name(dir));) {
        if (!g_str_has_suffix(file, PROMPT_EXTENSION)) continue;
        Agent_Prompt_Preset prompt = {0};
        size_t length = strlen(file) - (sizeof PROMPT_EXTENSION - 1);
        if (length >= sizeof prompt.name) {
            problem = "A custom prompt filename is too long.";
            continue;
        }
        memcpy(prompt.name, file, length);
        g_autofree char *filename = g_build_filename(path, file, NULL);
        g_autoptr(GFileInputStream) stream = g_file_test(filename, G_FILE_TEST_IS_REGULAR) ?
                                            open_content(filename, NULL) : NULL;
        g_autofree char *text = stream ? read_markdown(stream, MARKDOWN_MAX_BYTES) : NULL;
        if (!portable_prompt_name(prompt.name) || !text || !prompt_has_text(text)) {
            problem = "Could not read a custom prompt Markdown file.";
            continue;
        }
        if (!builder_set_text(&prompt.text, text) || aids_array_append(prompts, &prompt) != AIDS_OK) {
            aids_string_builder_free(&prompt.text);
            problem = "Could not load all custom prompts.";
            break;
        }
    }
    g_dir_close(dir);
    if (prompts->count > 1) qsort(prompts->items, prompts->count, sizeof(Agent_Prompt_Preset), compare_prompt_names);
    return problem;
}

const char *agent_user_prompt_save(const char *name, const char *text, char *saved_name) {
    char trimmed[AGENT_NAME_CAP];
    g_strlcpy(trimmed, name, sizeof trimmed);
    g_strstrip(trimmed);
    if (!portable_prompt_name(trimmed)) return "Enter a template name that can be used as a filename.";
    if (!prompt_has_text(text)) return "Enter initial instructions before saving a template.";
    size_t length = strlen(text);
    if (length > MARKDOWN_MAX_BYTES) return "A template can have at most 32 KiB of instructions.";
    if (!g_utf8_validate(text, (gssize)length, NULL) ||
        strpbrk(text, "\r"))
        return "The instructions must be valid Markdown text.";
    for (const unsigned char *c = (const unsigned char *)text; *c; ++c)
        if ((*c < ' ' && *c != '\t' && *c != '\n') || *c == 127)
            return "The instructions must be valid Markdown text.";
    g_autofree char *folder = user_prompts_directory(&agent_content_clanker); // Only the chat window saves templates.
    if (g_mkdir_with_parents(folder, 0700) != 0) return "Could not create the custom prompts folder.";
    g_autofree char *file = g_strconcat(trimmed, PROMPT_EXTENSION, NULL);
    g_autofree char *path = g_build_filename(folder, file, NULL);
    if (!g_file_set_contents_full(path, text, (gssize)length,
                                  G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600, NULL))
        return "Could not save the template Markdown file.";
    memcpy(saved_name, trimmed, strlen(trimmed) + 1);
    return NULL;
}

void agent_content_clear(Agent_Content *content) {
    g_free(content->description);
    g_free(content->text);
    *content = (Agent_Content){0};
}
