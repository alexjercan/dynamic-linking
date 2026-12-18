/* Test-only mailbox. The loader still runs the real Agents UI and reload hooks. */
#define clanker_module agents_module
#include "../../modules/agent/chat.c"
#undef clanker_module

#include <errno.h>
#include <unistd.h>

#define TEST_REQUEST "build/chat-test.request"
#define TEST_REPLY "build/chat-test.reply"
#define TEST_REPLY_TEMP TEST_REPLY ".tmp"

static void test_error(const char *message) {
    fprintf(stderr, "Chat test adapter: %s\n", message);
}

static void pump_test_request(void) {
    FILE *input = fopen(TEST_REQUEST, "rb");
    if (!input) {
        if (errno != ENOENT) test_error("Could not open request file");
        return;
    }
    Agent_Request request;
    char *text[AGENT_QUESTION_LIMIT + 1] = {0};
    bool ok = fread(&request, sizeof request, 1, input) == 1;
    for (size_t i = 0; ok && i < sizeof text / sizeof *text; ++i) {
        size_t cap = 0;
        ssize_t n = getdelim(&text[i], &cap, '\0', input);
        ok = n > 0 && text[i][n - 1] == '\0';
    }
    ok = ok && fgetc(input) == EOF && !ferror(input);
    fclose(input);
    if (unlink(TEST_REQUEST) != 0 || !ok) {
        test_error("Could not consume request file");
        for (size_t i = 0; i < sizeof text / sizeof *text; ++i) free(text[i]);
        return;
    }
    request.prompt = text[0];
    for (size_t i = 0; i < AGENT_QUESTION_LIMIT; ++i) request.answers[i].text = text[i + 1];
    Agent_Reply reply;
    Aids_String_Builder history;
    aids_string_builder_init(&history);
    if (!agent_namespaces_request(manager, &request, &reply, &history)) {
        test_error("Could not get a reply from the manager");
    } else {
        FILE *output = fopen(TEST_REPLY_TEMP, "wb");
        if (!output) {
            test_error("Could not open reply file");
        } else {
            bool written = fwrite(&reply, sizeof reply, 1, output) == 1 &&
                           (!history.items.count || fwrite(history.items.items, history.items.count, 1, output) == 1);
            int closed = fclose(output);
            if (!written || closed != 0 || rename(TEST_REPLY_TEMP, TEST_REPLY) != 0) {
                test_error("Could not publish reply file");
            }
        }
    }
    aids_string_builder_free(&history);
    for (size_t i = 0; i < sizeof text / sizeof *text; ++i) free(text[i]);
}

static void test_update(float delta_seconds) {
    agents_module()->update(delta_seconds);
    if (manager) pump_test_request();
}

const struct ClankerModule *clanker_module(void) {
    static struct ClankerModule module;
    module = *agents_module();
    module.update = test_update;
    return &module;
}
