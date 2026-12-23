#define _POSIX_C_SOURCE 200809L

#include "agent_protocol_internal.h"
#include "platform.h"

#include <stdlib.h>
#include <string.h>

/* CLI commands. */
#define CLAUDE_BIN "claude"
#define CODEX_LOG_ENV "RUST_LOG="
#define CODEX_LOG_FILTER "error,codex_app_server::legacy_cli=warn,codex_core::tools::router=off"
#define AGY_BIN "agy"

/* CLI arguments. */
#define CLAUDE_ARG_PRINT "--print"
#define CLAUDE_ARG_VERBOSE "--verbose"
#define CLI_ARG_SKIP_PERMISSIONS "--dangerously-skip-permissions"
#define CLAUDE_ARG_INPUT_FORMAT "--input-format"
#define CLAUDE_ARG_OUTPUT_FORMAT "--output-format"
#define CLAUDE_STREAM_FORMAT "stream-json"
#define CLAUDE_ARG_PARTIAL_MESSAGES "--include-partial-messages"
#define CLAUDE_ARG_MODEL "--model"
#define CLAUDE_ARG_EFFORT "--effort"
#define CLAUDE_ARG_MCP_CONFIG "--mcp-config"
#define CLAUDE_ARG_STRICT_MCP_CONFIG "--strict-mcp-config"
#define CLAUDE_ARG_DISALLOWED_TOOLS "--disallowed-tools"
#define CLAUDE_DISALLOWED_TOOLS "AskUserQuestion,Agent,TeamCreate,SendMessage,Workflow,Skill,Monitor"
#define CLAUDE_ENV_DISABLE_BACKGROUND_TASKS "CLAUDE_CODE_DISABLE_BACKGROUND_TASKS="
#define CLAUDE_ENV_DISABLE_AGENT_VIEW "CLAUDE_CODE_DISABLE_AGENT_VIEW="
#define CLI_ARG_SESSION_ID "--session-id"
#define CLAUDE_ARG_RESUME "--resume"
#define CLAUDE_ARG_FORK "--fork-session"
#define CLAUDE_ARG_NO_PERSISTENCE "--no-session-persistence"
#define CLAUDE_ARG_TOOLS "--tools"
#define CLAUDE_NO_TOOLS ""
#define PI_ARG_SESSION "--session"
#define PI_ARG_FORK "--fork"
#define PI_ARG_NO_TOOLS "--no-tools"
#define PI_ARG_MODE "--mode"
#define PI_MODE_RPC "rpc"
#define PI_ARG_NO_EXTENSIONS "--no-extensions"
#define PI_ARG_EXTENSION "-e"
#define PI_BUILTIN_MCP "builtin:mcp"
#define PI_MCP_EXTENSION_PATH "/modules/agent/agent-mcp.ts"
#define PI_ENV_MCP_URL "CLANKER_MCP_URL="
#define PI_ENV_MCP_AUTH "CLANKER_MCP_AUTHORIZATION="
#define PI_ARG_PROVIDER "--provider"
#define PI_ARG_MODEL "--model"
#define PI_ARG_THINKING "--thinking"
#define AGY_COMMAND_ACP "acp"
#define AGY_ARG_STDIO "--stdio"
#define AGY_ARG_NO_SANDBOX "--sandbox=false"
#define AGY_ARG_ADD_DIR "--add-dir"
#ifdef _WIN32
#define AGY_POLICY_DIR "/modules/agent/agy-policy/windows"
#define AGY_POLICY_DECISION AGY_POLICY_DIR "/.agents/deny.json"
#else
#define AGY_POLICY_DIR "/modules/agent/agy-policy/linux"
#endif
#define AGY_POLICY_FILE AGY_POLICY_DIR "/.agents/hooks.json"
#define COPILOT_ARG_MODEL "--model"
#define COPILOT_ARG_EFFORT "--effort"
#define COPILOT_ARG_ALLOW_TOOLS "--allow-all-tools"
#define COPILOT_ARG_ALLOW_PATHS "--allow-all-paths"

/* Copy a fixed argument list and its terminator into argv. */
#define SET_ARGV(argv, ...)                                                         \
    do {                                                                            \
        char *items[] = {__VA_ARGS__, NULL};                                        \
        _Static_assert(sizeof items / sizeof *items < AGENT_ARGV_CAP, "argv cap");  \
        memcpy((argv), items, sizeof items);                                        \
    } while (0)

static char *claude_mcp_config(Agent_Mcp mcp)
{
    Json *servers = json_object_new_object();
    if (!protocol_mcp_add(servers, AGENT_MCP_NAME, protocol_mcp_server(mcp, false))) {
        json_object_put(servers);
        return NULL;
    }
    Json *config = json_object_new_object();
    char *arg = NULL;
    if (protocol_mcp_add(config, MCP_KEY_SERVERS, servers)) {
        const char *json = json_object_to_json_string_ext(config, JSON_C_TO_STRING_PLAIN);
        if (json) arg = strdup(json);
    }
    json_object_put(config);
    return arg;
}

static char *join_strings(const char *first, const char *second)
{
    Aids_String_Builder builder;
    aids_string_builder_init(&builder);
    char *joined = NULL;
    if (aids_string_builder_append_slice(&builder, aids_string_slice_from_cstr(first)) == AIDS_OK &&
        aids_string_builder_append_slice(&builder, aids_string_slice_from_cstr(second)) == AIDS_OK)
        aids_string_builder_to_cstr(&builder, &joined);
    aids_string_builder_free(&builder);
    return joined;
}

static bool agent_resource_readable(const char *resources, const char *relative)
{
    if (!resources || !*resources) return false;
    char *path = join_strings(resources, relative);
    Platform_File *file = path ? platform_file_open(path, NULL) : NULL;
    free(path);
    if (!file) return false;
    platform_file_close(file);
    return true;
}

static bool agy_policy_available(const char *resources)
{
#ifdef _WIN32
    if (!agent_resource_readable(resources, AGY_POLICY_DECISION)) return false;
#endif
    return agent_resource_readable(resources, AGY_POLICY_FILE);
}

const char *agent_protocol_unavailable(const char *provider, const char *resources)
{
    switch (protocol_backend_id(provider)) {
    case PROTOCOL_BACKEND_NONE: break;
    case PROTOCOL_CLAUDE:
        return platform_executable_available(CLAUDE_BIN) ? NULL : "Install Claude Code and put claude on PATH.";
    case PROTOCOL_AGY:
        if (!platform_executable_available(AGY_BIN)) return "Install Antigravity CLI and put agy on PATH.";
        return agy_policy_available(resources) ? NULL : "The Clanker AGY delegation hook is missing or unreadable.";
    case PROTOCOL_COPILOT:
        return platform_executable_available(COPILOT_BIN) ? NULL : "Install GitHub Copilot CLI and put copilot on PATH.";
    case PROTOCOL_CODEX: {
        const char *entry = getenv(CODEX_ENTRY_ENV);
        if (entry && (!platform_path_is_absolute(entry) || !platform_executable_available(entry)))
            return CODEX_ENTRY_ENV " must point to an executable Codex CLI.";
        return entry || platform_executable_available(CODEX_BIN) ? NULL : "Install Codex and put codex on PATH.";
    }
    case PROTOCOL_PI: {
        const char *entry = getenv(PI_ENTRY_ENV);
        if (entry) {
            Platform_File *script = platform_path_is_absolute(entry) ? platform_file_open(entry, NULL) : NULL;
            if (!script) return PI_ENTRY_ENV " must point to the Pi CLI script.";
            platform_file_close(script);
            if (!platform_executable_available(PI_NODE_BIN)) return "Put Node.js on PATH to use " PI_ENTRY_ENV ".";
        } else if (!platform_executable_available(PI_BIN)) {
#ifdef _WIN32
            return "Install Pi and set " PI_ENTRY_ENV " to its CLI script.";
#else
            return "Install Pi and put pi on PATH.";
#endif
        }
        char *path = join_strings(resources, PI_MCP_EXTENSION_PATH);
        Platform_File *extension = path ? platform_file_open(path, NULL) : NULL;
        free(path);
        if (!extension) return "The Clanker Pi MCP extension is missing or unreadable.";
        platform_file_close(extension);
        return NULL;
    }
    }
    return "Unknown harness.";
}

static bool agent_launch_env(Agent_Launch *launch, char *const envp[],
                             const char *first_prefix, char *first, const char *second_prefix, char *second)
{
    size_t count = 0;
    while (envp[count]) ++count;
    launch->child_env = calloc(count + 3, sizeof *launch->child_env);
    if (!launch->child_env) return false;
    size_t out = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!platform_environment_has(envp[i], first_prefix) &&
            (!second_prefix || !platform_environment_has(envp[i], second_prefix)))
            launch->child_env[out++] = envp[i];
    }
    launch->child_env[out++] = first;
    launch->child_env[out] = second;
    launch->envp = launch->child_env;
    return true;
}

static bool pi_mcp_env(Agent_Launch *launch, Agent_Mcp mcp, char *const envp[])
{
    launch->url_env = join_strings(PI_ENV_MCP_URL, mcp.url);
    launch->authorization_env = join_strings(PI_ENV_MCP_AUTH, mcp.authorization);
    return launch->url_env && launch->authorization_env &&
           agent_launch_env(launch, envp, PI_ENV_MCP_URL, launch->url_env, PI_ENV_MCP_AUTH, launch->authorization_env);
}

void agent_protocol_free_launch(Agent_Launch *launch)
{
    free(launch->config_or_extension);
    free(launch->pi_provider);
    free(launch->child_env);
    free(launch->url_env);
    free(launch->authorization_env);
    *launch = (Agent_Launch){0};
}

/* Write the command for the Pi CLI and split provider/model. Returns the next argument, or NULL. */
static char **pi_command(Agent_Launch *launch, char *model, char *const envp[], char **model_id)
{
    char *separator = strchr(model, AGENT_PI_MODEL_SEPARATOR);
    size_t length = (size_t)(separator - model);
    launch->pi_provider = malloc(length + 1);
    if (!launch->pi_provider) return NULL;
    memcpy(launch->pi_provider, model, length);
    launch->pi_provider[length] = '\0';
    *model_id = separator + 1;
    char *entry = NULL;
    for (size_t i = 0; envp[i]; ++i)
        if (platform_environment_has(envp[i], PI_ENTRY_ENV "=")) { entry = envp[i] + sizeof PI_ENTRY_ENV; break; }
    char **argv = launch->argv;
    if (entry) {
        if (!platform_path_is_absolute(entry)) return NULL;
        Platform_File *script = platform_file_open(entry, NULL);
        if (!script) return NULL;
        platform_file_close(script);
        *argv++ = PI_NODE_BIN;
    }
    *argv++ = entry ? entry : PI_BIN;
    return argv;
}

static bool codex_launch(Agent_Launch *launch, char *const envp[])
{
    char *entry = NULL;
    bool custom_logging = false;
    for (size_t i = 0; envp[i]; ++i) {
        if (platform_environment_has(envp[i], CODEX_ENTRY_ENV "="))
            entry = envp[i] + sizeof CODEX_ENTRY_ENV;
        if (platform_environment_has(envp[i], CODEX_LOG_ENV))
            custom_logging = envp[i][sizeof CODEX_LOG_ENV - 1] != '\0';
    }
    if (entry && !platform_path_is_absolute(entry)) return false;
    // Hide internal tool errors from stderr. Tool calls still use the app-server stream.
    if (!custom_logging &&
        !agent_launch_env(launch, envp, CODEX_LOG_ENV, CODEX_LOG_ENV CODEX_LOG_FILTER, NULL, NULL)) return false;
    // The app server checks sandbox prerequisites before any thread opens.
    SET_ARGV(launch->argv, entry ? entry : CODEX_BIN, CODEX_COMMAND_APP_SERVER, CODEX_ARG_STDIO,
             CODEX_ARG_CONFIG, CODEX_STARTUP_SANDBOX);
    return true;
}

static bool claude_env(Agent_Launch *launch, char *const envp[])
{
    return agent_launch_env(launch, envp,
                            CLAUDE_ENV_DISABLE_BACKGROUND_TASKS, CLAUDE_ENV_DISABLE_BACKGROUND_TASKS "1",
                            CLAUDE_ENV_DISABLE_AGENT_VIEW, CLAUDE_ENV_DISABLE_AGENT_VIEW "1");
}

static bool agy_policy(Agent_Launch *launch, const char *resources)
{
    // AGY starts in the agent workspace, so pass an absolute policy path.
    if (!resources || !platform_path_is_absolute(resources) || !agy_policy_available(resources)) return false;
    launch->config_or_extension = join_strings(resources, AGY_POLICY_DIR);
    return launch->config_or_extension != NULL;
}

bool agent_protocol_prepare_fork(Agent_Launch *launch, const char *provider, const char *model, const char *thinking,
                                 const char *resources, const char *source_id, const char *fork_id, char *const envp[])
{
    Agent_Protocol_Backend backend = protocol_backend_id(provider);
    if (!protocol_valid_config(backend, model, thinking) || !envp ||
        (agent_protocol_can_fork(provider) && !agent_protocol_valid_session(provider, source_id))) return false;
    launch->envp = envp;
    char *m = (char *)model, *t = (char *)thinking;
    switch (backend) {
    case PROTOCOL_BACKEND_NONE: break;
    case PROTOCOL_CLAUDE:
        if (!claude_env(launch, envp)) break;
        SET_ARGV(launch->argv, CLAUDE_BIN, CLAUDE_ARG_PRINT, CLAUDE_ARG_VERBOSE,
                 CLAUDE_ARG_RESUME, (char *)source_id, CLAUDE_ARG_FORK, CLAUDE_ARG_NO_PERSISTENCE,
                 CLAUDE_ARG_TOOLS, CLAUDE_NO_TOOLS,
                 CLAUDE_ARG_INPUT_FORMAT, CLAUDE_STREAM_FORMAT,
                 CLAUDE_ARG_OUTPUT_FORMAT, CLAUDE_STREAM_FORMAT,
                 CLAUDE_ARG_PARTIAL_MESSAGES, CLAUDE_ARG_MODEL, m, CLAUDE_ARG_EFFORT, t,
                 CLAUDE_ARG_STRICT_MCP_CONFIG);
        return true;
    case PROTOCOL_PI: {
        char *pi_model, **argv = pi_command(launch, m, envp, &pi_model);
        if (!argv) break;
        // Pi cannot fork without a session file. The known ID identifies the file to delete.
        SET_ARGV(argv, PI_ARG_MODE, PI_MODE_RPC, PI_ARG_NO_EXTENSIONS, PI_ARG_NO_TOOLS,
                 PI_ARG_FORK, (char *)source_id, CLI_ARG_SESSION_ID, (char *)fork_id,
                 PI_ARG_PROVIDER, launch->pi_provider, PI_ARG_MODEL, pi_model, PI_ARG_THINKING, t);
        return true;
    }
    case PROTOCOL_CODEX:
        if (!codex_launch(launch, envp)) break;
        return true;
    case PROTOCOL_AGY:
        if (!agy_policy(launch, resources)) break;
        SET_ARGV(launch->argv, AGY_BIN, AGY_COMMAND_ACP, AGY_ARG_STDIO,
                 AGY_ARG_NO_SANDBOX, AGY_ARG_ADD_DIR, launch->config_or_extension);
        return true;
    case PROTOCOL_COPILOT:
        if (protocol_eq(thinking, AGENT_THINKING_DEFAULT))
            SET_ARGV(launch->argv, COPILOT_BIN, COPILOT_ARG_ACP, COPILOT_ARG_STDIO, COPILOT_ARG_MODEL, m);
        else
            SET_ARGV(launch->argv, COPILOT_BIN, COPILOT_ARG_ACP, COPILOT_ARG_STDIO, COPILOT_ARG_MODEL, m, COPILOT_ARG_EFFORT, t);
        return true;
    }
    agent_protocol_free_launch(launch);
    return false;
}

bool agent_protocol_prepare_launch(Agent_Launch *launch, const char *provider,
                                   const char *model, const char *thinking,
                                   const char *resources, const char *id, bool resume, Agent_Mcp mcp, char *const envp[])
{
    Agent_Protocol_Backend backend = protocol_backend_id(provider);
    if (!protocol_valid_config(backend, model, thinking) || !protocol_valid_mcp(mcp) || !envp ||
        ((resume || agent_protocol_needs_client_id(provider)) && !agent_protocol_valid_session(provider, id))) return false;
    launch->envp = envp;
    char *m = (char *)model, *t = (char *)thinking;
    switch (backend) {
    case PROTOCOL_BACKEND_NONE: break;
    case PROTOCOL_CLAUDE:
        launch->config_or_extension = claude_mcp_config(mcp);
        if (!launch->config_or_extension ||
            !claude_env(launch, envp)) break;
        SET_ARGV(launch->argv, CLAUDE_BIN, CLAUDE_ARG_PRINT, CLAUDE_ARG_VERBOSE,
                 CLI_ARG_SKIP_PERMISSIONS, resume ? CLAUDE_ARG_RESUME : CLI_ARG_SESSION_ID, (char *)id,
                 CLAUDE_ARG_INPUT_FORMAT, CLAUDE_STREAM_FORMAT,
                 CLAUDE_ARG_OUTPUT_FORMAT, CLAUDE_STREAM_FORMAT,
                 CLAUDE_ARG_PARTIAL_MESSAGES, CLAUDE_ARG_MODEL, m, CLAUDE_ARG_EFFORT, t,
                 CLAUDE_ARG_DISALLOWED_TOOLS, CLAUDE_DISALLOWED_TOOLS,
                 CLAUDE_ARG_STRICT_MCP_CONFIG, CLAUDE_ARG_MCP_CONFIG, launch->config_or_extension);
        return true;
    case PROTOCOL_PI: {
        if (!resources || !platform_path_is_absolute(resources)) break;
        launch->config_or_extension = join_strings(resources, PI_MCP_EXTENSION_PATH);
        if (!launch->config_or_extension) break;
        Platform_File *extension = platform_file_open(launch->config_or_extension, NULL);
        if (!extension) break;
        platform_file_close(extension);
        if (!pi_mcp_env(launch, mcp, envp)) break;
        char *pi_model, **argv = pi_command(launch, m, envp, &pi_model);
        if (!argv) break;
        SET_ARGV(argv, PI_ARG_MODE, PI_MODE_RPC, PI_ARG_NO_EXTENSIONS,
                 resume ? PI_ARG_SESSION : CLI_ARG_SESSION_ID, (char *)id,
                 PI_ARG_EXTENSION, PI_BUILTIN_MCP, PI_ARG_EXTENSION, launch->config_or_extension,
                 PI_ARG_PROVIDER, launch->pi_provider, PI_ARG_MODEL, pi_model, PI_ARG_THINKING, t);
        return true;
    }
    case PROTOCOL_CODEX:
        if (!codex_launch(launch, envp)) break;
        return true;
    case PROTOCOL_AGY:
        if (!agy_policy(launch, resources)) break;
        // AGY receives model, thinking, and MCP configuration through ACP.
        SET_ARGV(launch->argv, AGY_BIN, AGY_COMMAND_ACP, AGY_ARG_STDIO,
                 AGY_ARG_NO_SANDBOX, CLI_ARG_SKIP_PERMISSIONS, AGY_ARG_ADD_DIR, launch->config_or_extension);
        return true;
    case PROTOCOL_COPILOT:
        if (protocol_eq(thinking, AGENT_THINKING_DEFAULT))
            SET_ARGV(launch->argv, COPILOT_BIN, COPILOT_ARG_ACP, COPILOT_ARG_STDIO, COPILOT_ARG_ALLOW_TOOLS,
                     COPILOT_ARG_ALLOW_PATHS, COPILOT_ARG_MODEL, m);
        else
            SET_ARGV(launch->argv, COPILOT_BIN, COPILOT_ARG_ACP, COPILOT_ARG_STDIO, COPILOT_ARG_ALLOW_TOOLS,
                     COPILOT_ARG_ALLOW_PATHS, COPILOT_ARG_MODEL, m, COPILOT_ARG_EFFORT, t);
        return true;
    }
    agent_protocol_free_launch(launch);
    return false;
}
