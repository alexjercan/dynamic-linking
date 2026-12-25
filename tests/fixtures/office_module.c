/* Test-only mailbox and state log. The loader still runs the real Office module and its reload hooks. */
#define clanker_module office_module
#define office_light_now test_light_now
#include "../../modules/office/office.c"
#include "../../modules/agent/agent_options.h"
#undef clanker_module

#include "agent_mailbox.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <json-c/json.h>
#include <rlgl.h>

#define SIM_REPLY "build/office-sim.json"
#define SIM_REPLY_TEMP SIM_REPLY ".tmp"
#define TIME_FILE "build/office-time"  // HH:MM, then points "x,y" to read. Without it, the time is NOON.
#define NOON (12 * 3600)
#define TEST_SPEED 4 // The rules have their own test at normal speed.
#define FILL_ROWS 5

/* The tests set the time of day, so that their screenshots do not change with the hour. */
int test_light_now(void) {
    FILE *input = fopen(TIME_FILE, "r");
    if (!input) return NOON;
    int hour = 0, minute = 0;
    if (fscanf(input, "%d:%d", &hour, &minute) != 2) test_error("Bad time in " TIME_FILE);
    fclose(input);
    return hour * 3600 + minute * 60;
}

static void write_area(FILE *output, const char *name, Rectangle area) {
    fprintf(output, "\"%s\":[%d,%d,%d,%d],", name, (int)area.x, (int)area.y, (int)area.width, (int)area.height);
}

/* What the tooltip and the chat bubble show. */
static void write_windows(FILE *output) {
    Office_Bubble_Info bubble = office_bubble_info();
    struct json_object *lines = json_object_new_array();
    for (size_t i = 0; i < tooltip.count; ++i)
        json_object_array_add(lines, json_object_new_string(tooltip.lines[i].text));
    fprintf(output, "\"tooltip\":%s,", json_object_to_json_string(lines));
    json_object_put(lines);
    write_area(output, "tooltip_area", tooltip.area);
    write_area(output, "bubble_area", bubble.area);
    write_area(output, "bubble_anchor", bubble.anchor);
    fprintf(output, "\"bubble\":%u,\"messages\":%zu,\"scroll\":%d,\"scroll_limit\":%d,\"question\":%u,\"notice\":%s%s%s,",
            office_bubble_agent(), bubble.chat.messages, bubble.chat.scroll, bubble.chat.scroll_limit, bubble.chat.question,
            bubble.chat.notice ? "\"" : "", bubble.chat.notice ? bubble.chat.notice : "null", bubble.chat.notice ? "\"" : "");
    fprintf(output, "\"tools\":%zu,\"memos\":%zu,", bubble.chat.tools, bubble.chat.memos);
    write_area(output, "microphone", bubble.chat.microphone);
    write_area(output, "send", bubble.chat.send);
    fprintf(output, "\"stops\":%s,", bubble.chat.stops ? "true" : "false");
    fprintf(output, "\"page\":%u,", bubble.chat.page);
    fprintf(output, "\"recording\":%s,\"dictating\":%s,", bubble.chat.recording ? "true" : "false", bubble.chat.dictating ? "true" : "false");
    struct json_object *draft = json_object_new_string(bubble.chat.draft ? bubble.chat.draft : ""), *answer = json_object_new_string(bubble.chat.answer ? bubble.chat.answer : "");
    fprintf(output, "\"draft\":%s,", json_object_to_json_string(draft));
    fprintf(output, "\"answer\":%s,", json_object_to_json_string(answer));
    json_object_put(draft);
    json_object_put(answer);
}

static struct json_object *json_area(Rectangle area) {
    struct json_object *json = json_object_new_array();
    const float values[] = {area.x, area.y, area.width, area.height};
    for (size_t i = 0; i < 4; ++i) json_object_array_add(json, json_object_new_int((int)values[i]));
    return json;
}

/* The conversation on the computer. */
static struct json_object *json_chat(void) {
    Office_Chat_Info chat = office_chat_info();
    struct json_object *json = json_object_new_object(), *rows = json_object_new_array();
    json_object_object_add(json, "messages", json_object_new_int64((int64_t)chat.messages));
    json_object_object_add(json, "tools", json_object_new_int64((int64_t)chat.tools));
    json_object_object_add(json, "memos", json_object_new_int64((int64_t)chat.memos));
    json_object_object_add(json, "scroll", json_object_new_int(chat.scroll));
    json_object_object_add(json, "scroll_limit", json_object_new_int(chat.scroll_limit));
    json_object_object_add(json, "bar", json_area(chat.bar));
    json_object_object_add(json, "question_scroll", json_object_new_int(chat.question_scroll));
    json_object_object_add(json, "question_bar", json_area(chat.question_bar));
    json_object_object_add(json, "draft_row", json_object_new_int(chat.draft_row));
    json_object_object_add(json, "field", json_area(chat.field));
    json_object_object_add(json, "question", json_object_new_int64(chat.question));
    json_object_object_add(json, "notice", json_object_new_string(chat.notice ? chat.notice : ""));
    json_object_object_add(json, "draft", json_object_new_string(chat.draft ? chat.draft : ""));
    json_object_object_add(json, "recording", json_object_new_boolean(chat.recording));
    json_object_object_add(json, "dictating", json_object_new_boolean(chat.dictating));
    for (size_t i = 0; i < chat.row_count; ++i) {
        Rectangle area = chat.rows[i].area;
        struct json_object *row = json_object_new_object();
        json_object_object_add(row, "title", json_object_new_string(chat.rows[i].title));
        json_object_object_add(row, "label", json_object_new_string(chat.rows[i].label));
        json_object_object_add(row, "target", json_object_new_string(chat.rows[i].target));
        json_object_object_add(row, "open", json_object_new_boolean(chat.rows[i].open));
        json_object_object_add(row, "x", json_object_new_int((int)(area.x + area.width / 2)));
        json_object_object_add(row, "y", json_object_new_int((int)(area.y + area.height / 2)));
        json_object_array_add(rows, row);
    }
    json_object_object_add(json, "rows", rows);
    struct json_object *times = json_object_new_array();
    for (size_t i = 0; i < chat.time_count; ++i) json_object_array_add(times, json_object_new_int64(chat.times[i]));
    json_object_object_add(json, "times", times);
    json_object_object_add(json, "newest_time", json_object_new_string(chat.newest_time));
    struct json_object *items = json_object_new_array();
    for (size_t i = 0; i < chat.item_count; ++i) {
        struct json_object *item = json_object_new_object();
        json_object_object_add(item, "title", json_object_new_string(chat.items[i].title));
        json_object_object_add(item, "pill", json_object_new_string(chat.items[i].pill));
        json_object_array_add(items, item);
    }
    json_object_object_add(json, "items", items);
    struct json_object *actions = json_object_new_array();
    for (size_t i = 0; i < chat.action_count; ++i) {
        Rectangle area = chat.actions[i].area;
        struct json_object *action = json_object_new_object();
        json_object_object_add(action, "label", json_object_new_string(chat.actions[i].label));
        json_object_object_add(action, "x", json_object_new_int((int)(area.x + area.width / 2)));
        json_object_object_add(action, "y", json_object_new_int((int)(area.y + area.height / 2)));
        json_object_array_add(actions, action);
    }
    json_object_object_add(json, "actions", actions);
    return json;
}

/* The computer, with the controls that a click can reach. */
static void write_monitor(FILE *output) {
    const Office_Monitor_Info *monitor = office_monitor_info();
    struct json_object *json = json_object_new_object(), *controls = json_object_new_array();
    json_object_object_add(json, "desk", json_object_new_int64(office_monitor_desk()));
    json_object_object_add(json, "agent", json_object_new_int64(monitor->agent));
    json_object_object_add(json, "notice", json_object_new_string(monitor->notice ? monitor->notice : ""));
    json_object_object_add(json, "chat", json_chat());
    json_object_object_add(json, "prompt_row", json_object_new_int(monitor->prompt_row));
    json_object_object_add(json, "form", json_area(monitor->form));
    json_object_object_add(json, "form_scroll", json_object_new_int(monitor->form_scroll));
    for (size_t i = 0; i < monitor->control_count; ++i) {
        Rectangle area = monitor->controls[i].area;
        struct json_object *control = json_object_new_object();
        json_object_object_add(control, "name", json_object_new_string(monitor->controls[i].name));
        if (monitor->controls[i].item) json_object_object_add(control, "item", json_object_new_string(monitor->controls[i].item));
        json_object_object_add(control, "left", json_object_new_int((int)area.x));
        json_object_object_add(control, "right", json_object_new_int((int)(area.x + area.width)));
        json_object_object_add(control, "height", json_object_new_int((int)area.height));
        json_object_object_add(control, "x", json_object_new_int((int)(area.x + area.width / 2)));
        json_object_object_add(control, "y", json_object_new_int((int)(area.y + area.height / 2)));
        json_object_array_add(controls, control);
    }
    json_object_object_add(json, "controls", controls);
    fprintf(output, "\"monitor\":%s,", json_object_to_json_string(json));
    json_object_put(json);
}

/* The color on the screen at a point, as #rrggbb. */
static const char *screen_color(int x, int y) {
    rlDrawRenderBatchActive();
    int width = GetRenderWidth(), height = GetRenderHeight();
    unsigned char *pixels = rlReadScreenPixels(width, height), *at = &pixels[4 * (y * width + x)];
    const char *color = TextFormat("#%02x%02x%02x", at[0], at[1], at[2]);
    MemFree(pixels);
    return color;
}

static void write_settings_page(json_object *json, const Office_Clock_Info *clock) {
    const Office_Settings_Info *settings = &clock->settings;
    const char *names[] = {"Office", "Accounts", "Dictation", "Models"};
    json_object *tabs = json_object_new_object(), *controls = json_object_new_array();
    json_object *providers = json_object_new_object();
    for (Office_Settings_Page i = 0; i < OFFICE_SETTINGS_PAGE_COUNT; ++i)
        json_object_object_add(tabs, names[i], json_area(settings->tabs[i]));
    for (size_t i = 0; i < settings->control_count; ++i) {
        json_object *entry = json_object_new_object();
        json_object_object_add(entry, "name", json_object_new_string(settings->controls[i].name));
        json_object_object_add(entry, "area", json_area(settings->controls[i].area));
        json_object_array_add(controls, entry);
    }
    for (Model_Harness i = 0; i < MODEL_HARNESS_COUNT; ++i) {
        const ConnectionAccount *account = settings->providers[i].account;
        if (!account) continue;
        json_object *entry = json_object_new_object(), *quotas = json_object_new_array();
        json_object_object_add(entry, "status", json_object_new_string(settings->providers[i].status));
        json_object_object_add(entry, "badge", json_area(settings->providers[i].badge));
        for (unsigned int q = 0; q < account->quota_count; ++q) {
            const ConnectionQuota *quota = &account->quotas[q];
            json_object *window = json_object_new_object();
            json_object_object_add(window, "percent", json_object_new_double(quota->percent_used));
            json_object_object_add(window, "period", json_object_new_int64(quota->period_seconds));
            json_object_object_add(window, "reset", json_object_new_int64(quota->reset_unix));
            json_object_object_add(window, "area", json_area(settings->providers[i].quotas[q]));
            json_object_object_add(window, "mark", json_area(settings->providers[i].marks[q]));
            json_object_array_add(quotas, window);
        }
        json_object_object_add(entry, "quotas", quotas);
        json_object_object_add(providers, agent_harnesses[i].id, entry);
    }
    json_object_object_add(json, "page", json_object_new_string(names[clock->page]));
    json_object_object_add(json, "browser", json_object_new_string(clock->browser ? clock->browser : ""));
    json_object_object_add(json, "tabs", tabs);
    json_object_object_add(json, "controls", controls);
    json_object_object_add(json, "accounts", providers);
    json_object_object_add(json, "notice", json_object_new_string(settings->notice ? settings->notice : ""));
    json_object_object_add(json, "microphone", json_object_new_string(settings->microphone ? settings->microphone : ""));
    json_object_object_add(json, "endpoint", json_object_new_string(settings->endpoint ? settings->endpoint : ""));
}

/* The settings behind the clock, the selected theme, and the names on the desks. */
static void write_settings(FILE *output) {
    const Office_Clock_Info *clock = office_clock_info();
    struct json_object *json = json_object_new_object(), *themes = json_object_new_object(), *plates = json_object_new_array();
    for (size_t i = 0; i < office_theme_count(); ++i)
        json_object_object_add(themes, office_theme_at(i)->id, json_area(clock->themes[i]));
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) json_object_array_add(plates, json_area(nameplates[i]));
    json_object_object_add(json, "open", json_object_new_boolean(office_clock_is_open()));
    json_object_object_add(json, "theme", json_object_new_string(office_theme()->id));
    json_object_object_add(json, "area", json_area(clock->area));
    // The light edge at the top of the case.
    if (clock->area.width > 0)
        json_object_object_add(json, "edge", json_object_new_string(
            screen_color((int)(clock->area.x + clock->area.width / 2), (int)clock->area.y + OFFICE_UI_BORDER)));
    json_object_object_add(json, "close", json_area(clock->close));
    json_object_object_add(json, "themes", themes);
    json_object_object_add(json, "sounds", json_object_new_boolean(office_sfx_enabled()));
    json_object_object_add(json, "sounds_row", json_area(clock->sounds));
    json_object_object_add(json, "nameplates", plates);
    write_settings_page(json, clock);
    fprintf(output, "\"settings\":%s,", json_object_to_json_string(json));
    json_object_put(json);
}

/* The color at the left edge of a button. The scan lines make some rows darker, so this takes the brightest one. */
static const char *fill_color(const unsigned char *pixels, Rectangle area) {
    int x = (int)area.x + 2 * OFFICE_UI_BORDER, middle = (int)(area.y + area.height / 2), best = -1;
    const unsigned char *color = pixels;
    for (int y = middle - FILL_ROWS / 2; y <= middle + FILL_ROWS / 2; ++y) {
        const unsigned char *at = &pixels[4 * (y * GetRenderWidth() + x)];
        int sum = at[0] + at[1] + at[2];
        if (sum > best) { best = sum; color = at; }
    }
    return TextFormat("#%02x%02x%02x", color[0], color[1], color[2]);
}

/* The light of the room, and the colors on the screen at the points that the test names, when a test sets the time. */
static void write_light(FILE *output) {
    FILE *input = fopen(TIME_FILE, "r");
    if (!input) return;
    int skip, x, y;
    struct json_object *json = json_object_new_object(), *colors = json_object_new_array();
    if (fscanf(input, "%d:%d", &skip, &skip) != 2) test_error("Bad time in " TIME_FILE);
    while (fscanf(input, "%d,%d", &x, &y) == 2) json_object_array_add(colors, json_object_new_string(screen_color(x, y)));
    fclose(input);
    json_object_object_add(json, "time", json_object_new_int(clock_time / 60));
    json_object_object_add(json, "tint", json_object_new_string(TextFormat("#%02x%02x%02x", light.tint.r, light.tint.g, light.tint.b)));
    json_object_object_add(json, "lamps", json_object_new_int(light.lamps));
    json_object_object_add(json, "colors", colors);
    fprintf(output, "\"light\":%s,", json_object_to_json_string(json));
    json_object_put(json);
}

/* The windows behind the whiteboard, the printer, and the server rack. */
static void write_props(FILE *output) {
    const Office_Window_Info *window = office_window_info();
    Office_Props_Info props = office_props_info();
    struct json_object *json = json_object_new_object(), *controls = json_object_new_array();
    json_object_object_add(json, "open", json_object_new_string(office_props_is_open() ? office_prop_name(props.kind) : ""));
    json_object_object_add(json, "notice", json_object_new_string(office_window_notice()));
    json_object_object_add(json, "detail", json_object_new_string(props.detail ? props.detail : ""));
    json_object_object_add(json, "facts", json_object_new_string(props.facts ? props.facts : ""));
    json_object_object_add(json, "scroll", json_object_new_int(props.scroll));
    json_object_object_add(json, "image", json_object_new_int(props.image_width));
    unsigned char *pixels = NULL;
    if (window->control_count > 0) {
        rlDrawRenderBatchActive();
        pixels = rlReadScreenPixels(GetRenderWidth(), GetRenderHeight());
    }
    for (size_t i = 0; i < window->control_count; ++i) {
        Rectangle area = window->controls[i].area;
        struct json_object *control = json_object_new_object();
        json_object_object_add(control, "name", json_object_new_string(window->controls[i].name));
        json_object_object_add(control, "item", json_object_new_string(window->controls[i].item));
        json_object_object_add(control, "fill", json_object_new_string(fill_color(pixels, area)));
        json_object_object_add(control, "left", json_object_new_int((int)area.x));
        json_object_object_add(control, "width", json_object_new_int((int)area.width));
        json_object_object_add(control, "height", json_object_new_int((int)area.height));
        json_object_object_add(control, "x", json_object_new_int((int)(area.x + area.width / 2)));
        json_object_object_add(control, "y", json_object_new_int((int)(area.y + area.height / 2)));
        json_object_array_add(controls, control);
    }
    if (pixels != NULL) MemFree(pixels);
    json_object_object_add(json, "controls", controls);
    fprintf(output, "\"props\":%s,", json_object_to_json_string(json));
    json_object_put(json);
}

/* The building directory behind the door. Its controls are in "props". */
static void write_directory(FILE *output) {
    Office_Folder_Info directory = office_folder_info();
    struct json_object *json = json_object_new_object();
    json_object_object_add(json, "open", json_object_new_boolean(office_folder_is_open()));
    json_object_object_add(json, "path", json_object_new_string(directory.path));
    json_object_object_add(json, "notice", json_object_new_string(directory.notice ? directory.notice : ""));
    json_object_object_add(json, "recent", json_object_new_int64((int64_t)directory.recent_count));
    json_object_object_add(json, "confirms", json_object_new_boolean(directory.confirms));
    json_object_object_add(json, "current", json_object_new_string(open_path()));
    fprintf(output, "\"directory\":%s,", json_object_to_json_string(json));
    json_object_put(json);
}

/* How many times each sound was due. */
static void write_cues(FILE *output) {
    static const char *const names[OFFICE_SFX_COUNT] = {
#define X(name, cooldown) #name,
        OFFICE_SFX_CUES(X)
#undef X
    };
    fputs("\"cues\":{", output);
    for (size_t i = 0; i < OFFICE_SFX_COUNT; ++i)
        fprintf(output, "%s\"%s\":%u", i ? "," : "", names[i], office_cues_counts()[i]);
    fputs("},", output);
}

static void write_sim(void) {
    static const char *const places[OFFICE_PLACE_COUNT] = {
        [OFFICE_AT_DESK] = "desk", [OFFICE_AT_LOUNGE] = "lounge", [OFFICE_AT_WHITEBOARD] = "whiteboard",
        [OFFICE_AT_SERVER_RACK] = "server", [OFFICE_AT_PRINTER] = "printer", [OFFICE_AT_AGENT] = "agent",
        [OFFICE_AT_COFFEE_TABLE] = "coffee table",
    };
    FILE *output = fopen(SIM_REPLY_TEMP, "w");
    if (!output) { test_error("Could not open the simulation log"); return; }
    fprintf(output, "{\"elapsed\":%f,", state->elapsed);
    write_windows(output);
    write_monitor(output);
    write_settings(output);
    write_light(output);
    write_props(output);
    write_directory(output);
    write_cues(output);
    fputs("\"workers\":[", output);
    const char *separator = "";
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &state->sim.workers[i];
        if (!worker->info.id) continue;
        Rectangle area = office_worker_area(worker);
        fprintf(output, "%s{\"id\":%u,\"desk\":%zu,\"x\":%d,\"y\":%d,\"place\":\"%s\",\"arrived\":%s,\"walking\":%s,"
                "\"thinking\":%s,\"desk_left\":%.2f,\"facing\":%d,\"waiting\":%u,\"failed\":%u,\"running\":%u,\"target\":%u,"
                "\"box\":%s,\"unpacks\":%s,\"away\":%u,",
                separator, worker->info.id, i + 1, (int)area.x, (int)area.y, places[worker->place],
                worker->arrived ? "true" : "false", office_worker_walking(worker) ? "true" : "false",
                office_worker_thinking(worker) ? "true" : "false", worker->desk_left, worker->facing,
                worker->info.waiting, worker->info.failed, worker->info.running,
                worker->errand_count ? worker->errands[0].target : 0,
                worker->carrying_box ? "true" : "false", worker->unpack_left > 0 ? "true" : "false", worker->info.away);
        static const char *const badges[BADGE_COUNT + 1] = {
            [BADGE_QUESTION] = "question", [BADGE_ERROR] = "error", [BADGE_SPEECH] = "speech",
            [BADGE_HOURGLASS] = "hourglass", [BADGE_NONE] = "",
        };
        fprintf(output, "\"badge\":\"%s\",", badges[state_badge(worker)]);
        struct json_object *toast = json_object_new_string(worker->toast.left > 0 ? worker->toast.text : "");
        write_area(output, "toast_area", office_toast_area(i));
        fprintf(output, "\"toast_left\":%.2f,\"toast\":%s}", worker->toast.left, json_object_to_json_string(toast));
        json_object_put(toast);
        separator = ",";
    }
    static const char *const stages[] = {
        [OFFICE_LEAVER_TO_DESK] = "to desk", [OFFICE_LEAVER_PACKS] = "packs",
        [OFFICE_LEAVER_TO_DOOR] = "to door", [OFFICE_LEAVER_EXITS] = "exits",
    };
    fputs("],\"leavers\":[", output);
    separator = "";
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Leaver *leaver = &state->sim.leavers[i];
        if (leaver->stage == OFFICE_LEAVER_NONE) continue;
        Rectangle area = office_worker_area(&leaver->worker);
        fprintf(output, "%s{\"id\":%u,\"stage\":\"%s\",\"x\":%d,\"y\":%d}", separator, leaver->worker.info.id,
                stages[leaver->stage], (int)area.x, (int)area.y);
        separator = ",";
    }
    fputs("]}\n", output);
    if (fclose(output) != 0 || rename(SIM_REPLY_TEMP, SIM_REPLY) != 0) test_error("Could not publish the simulation log");
}

static void test_update(float delta_seconds) {
    office_module()->update(delta_seconds * TEST_SPEED);
    if (IsKeyPressed(KEY_F12)) glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
    if (!state) return;
    pump_test_request(state->spaces);
    write_sim();
}

const struct ClankerModule *clanker_module(void) {
    static struct ClankerModule module;
    module = *office_module();
    module.update = test_update;
    return &module;
}
