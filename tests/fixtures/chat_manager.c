/* Test-only mailbox. The loader still runs the real Agents UI and reload hooks. */
#include <raylib.h>
// Each paint starts with a full-window background fill. Record the selected agent there.
static void test_draw_rectangle(int x, int y, int width, int height, Color color);
#define DrawRectangle test_draw_rectangle
#define clanker_module agents_module
#include "../../modules/agent/chat.c"
#undef clanker_module
#undef DrawRectangle

#define FRAMES_PROBE "build/frames.probe"
#define FRAMES_REPLY "build/frames.json"
#define FRAMES_REPLY_TEMP FRAMES_REPLY ".tmp"
#define FRAME_LOG 65536
// Module update time of each frame since the last frames probe, without the injected stall.
static int64_t frame_us[FRAME_LOG];
static size_t frame_count;

#define PAINT_LOG 4
static uint32_t frame_paints[PAINT_LOG], click_paints[PAINT_LOG];
static size_t frame_paint_count, click_paint_count;

static void test_draw_rectangle(int x, int y, int width, int height, Color color) {
    if (!x && !y && width == GetScreenWidth() && height == GetScreenHeight() - host_bottom_inset &&
        frame_paint_count < PAINT_LOG)
        frame_paints[frame_paint_count++] = view.id;
    DrawRectangle(x, y, width, height, color);
}

#include <errno.h>
#include <pthread.h>
#include <unistd.h>

#define TEST_REQUEST "build/chat-test.request"
#define TEST_REPLY "build/chat-test.reply"
#define TEST_REPLY_TEMP TEST_REPLY ".tmp"
#define JOB_PROBE "build/job-panel.probe"
#define JOB_REPLY "build/job-panel.json"
#define JOB_REPLY_TEMP JOB_REPLY ".tmp"
#define JOB_FAIL_STOP "build/job-panel.fail-stop"
#define COMPOSER_PROBE "build/composer.probe"
#define COMPOSER_REPLY "build/composer.json"
#define COMPOSER_REPLY_TEMP COMPOSER_REPLY ".tmp"
#define FRAME_STALL "build/frame-stall-ms"

static int64_t left_clicks;
// Longest module update and test request since the last composer probe.
static int64_t max_update_us, sum_update_us, update_frames;

/* Simulate a slow frame: sleep for the milliseconds in FRAME_STALL. */
static void stall_frame(void) {
    FILE *input = fopen(FRAME_STALL, "r");
    if (!input) return;
    long ms = 0;
    if (fscanf(input, "%ld", &ms) == 1 && ms > 0) WaitTime(ms / 1000.0);
    fclose(input);
}

/* Count state file writes. Writes on the UI thread stall frames. */
static pthread_t ui_thread;
static bool ui_thread_known;
static int64_t ui_persist_calls, persist_calls;

static void count_persist(void) {
    __atomic_add_fetch(&persist_calls, 1, __ATOMIC_RELAXED);
    if (ui_thread_known && pthread_equal(pthread_self(), ui_thread)) ++ui_persist_calls;
}

bool __real_platform_state_replace(Platform_State *, const char *, const char *, const char *, size_t);
bool __wrap_platform_state_replace(Platform_State *state, const char *name, const char *temp, const char *data, size_t size) {
    count_persist();
    return __real_platform_state_replace(state, name, temp, data, size);
}

bool __real_platform_state_remove(Platform_State *, const char *);
bool __wrap_platform_state_remove(Platform_State *state, const char *name) {
    count_persist();
    return __real_platform_state_remove(state, name);
}

bool __real_platform_process_stop(Platform_Process *, bool);
bool __wrap_platform_process_stop(Platform_Process *process, bool force) {
    if (force && unlink(JOB_FAIL_STOP) == 0) {
        errno = EPERM;
        return false;
    }
    return __real_platform_process_stop(process, force);
}

static void probe_int(struct json_object *obj, const char *key, int64_t number) {
    json_object_object_add(obj, key, json_object_new_int64(number));
}

static void probe_job_panel(void) {
    if (unlink(JOB_PROBE) != 0) return;
    struct json_object *result = json_object_new_object(), *rows = json_object_new_array();
    json_object_object_add(result, "rows", rows);
    probe_int(result, "agent", view.id);
    probe_int(result, "namespace", view.namespace_id);
    probe_int(result, "confirm", job_confirm.job);
    int workspace_bottom = GetScreenHeight() - host_bottom_inset;
    if (job_confirm.job) {
        Rectangle stop = job_confirmation_button(job_confirmation_bounds(workspace_bottom), true);
        probe_int(result, "stop_x", (int)(stop.x + stop.width / 2));
        probe_int(result, "stop_y", (int)(stop.y + stop.height / 2));
    }
    int meta_bottom = (int)composer_layout.rect.y - COMPOSER_GAP;
    int status_y = prompt_metadata(meta_bottom, selected_agent(), false) - ui(STATUS_GAP) - (chat_status() ? editing.line_height : 0);
    int bottom = status_y - ui(BUBBLE_GAP);
    Job_Panel_Layout jobs = {0};
    double started = GetTime();
    measure_job_panel(&jobs, bottom, workspace_bottom);
    probe_int(result, "measure_us", (int64_t)((GetTime() - started) * 1e6));
    probe_int(result, "tip_x", (int)text_tooltip.x);
    probe_int(result, "tip_y", (int)text_tooltip.y);
    probe_int(result, "tip_width", (int)text_tooltip.width);
    probe_int(result, "tip_height", (int)text_tooltip.height);
    probe_int(result, "panel_x", chat_margin);
    probe_int(result, "panel_right", chat_margin + chat_width);
    probe_int(result, "command_x", chat_margin + TOOL_ROW_PAD + TOOL_ICON_SLOT * 3 / 2 +
                                   JOB_ID_CELLS * text_width("M", SMALL_TEXT_SIZE));
    if (jobs.count) {
        probe_int(result, "header_y", bottom - jobs.body_height - jobs.header_height / 2);
        probe_int(result, "body_height", jobs.body_height);
        probe_int(result, "panel_scroll", jobs.prefs->scroll);
        probe_int(result, "running", jobs.running);
        for (size_t i = 0; i < jobs.count; ++i) {
            Job_Panel_Row *r = &jobs.rows[i];
            struct json_object *row = json_object_new_object();
            json_object_array_add(rows, row);
            probe_int(row, "id", r->view.id);
            probe_int(row, "duration", r->view.duration_ms);
            probe_int(row, "expanded", r->details != NULL);
            probe_int(row, "height", r->height);
            probe_int(row, "full_height", r->full_height);
            int y = bottom - jobs.body_height + r->top - jobs.prefs->scroll;
            probe_int(row, "top", y);
            probe_int(row, "y", y + jobs.header_height / 2);
            probe_int(row, "detail_y", y + jobs.header_height);
            probe_int(row, "scroll", r->details ? r->details->scroll : 0);
            probe_int(row, "action_x", chat_margin + chat_width - TOOL_ROW_PAD - TOOL_ICON_SLOT / 2 -
                                       (jobs.content_height > jobs.body_height ? JOB_SCROLL_WIDTH : 0));
            json_object_object_add(row, "command", json_object_new_string(r->view.command));
            json_object_object_add(row, "status", json_object_new_string(job_label(r->view.state)));
            json_object_object_add(row, "details", json_object_new_string_len((const char *)r->text.str, (int)r->text.len));
        }
    }
    if (json_object_to_file(JOB_REPLY_TEMP, result) == 0) rename(JOB_REPLY_TEMP, JOB_REPLY);
    json_object_put(result);
}

static int compare_us(const void *a, const void *b) {
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

static void probe_frames(void) {
    if (unlink(FRAMES_PROBE) != 0) return;
    struct json_object *result = json_object_new_object();
    qsort(frame_us, frame_count, sizeof *frame_us, compare_us);
    probe_int(result, "frames", (int64_t)frame_count);
    probe_int(result, "p99_us", frame_count ? frame_us[(frame_count * 99) / 100] : 0);
    probe_int(result, "max_us", frame_count ? frame_us[frame_count - 1] : 0);
    size_t slow = 0;
    for (size_t i = 0; i < frame_count; ++i) slow += frame_us[i] > 50000;
    probe_int(result, "over_50ms", (int64_t)slow);
    frame_count = 0;
    if (json_object_to_file(FRAMES_REPLY_TEMP, result) == 0) rename(FRAMES_REPLY_TEMP, FRAMES_REPLY);
    json_object_put(result);
}

static void probe_composer(void) {
    if (unlink(COMPOSER_PROBE) != 0) return;
    struct json_object *result = json_object_new_object();
    const char *status = chat_status();
    int cy = (int)composer_layout.rect.y + FIELD_HEIGHT / 2;
    probe_int(result, "agent", view.id);
    probe_int(result, "ns", view.namespace_id);
    probe_int(result, "opening_queued", view.opening_queued);
    probe_int(result, "focused", draft_edit.focused);
    probe_int(result, "left_clicks", left_clicks);
    // Visible project and agent rows, the drag state, and the project order.
    struct json_object *slots = json_object_new_array();
    for (int i = 0; i < sidebar_slot_count; ++i) {
        struct json_object *slot = json_object_new_object();
        probe_int(slot, "folder", sidebar_slots[i].kind == SLOT_FOLDER);
        probe_int(slot, "y", sidebar_slots[i].y + SIDEBAR_ROW_HEIGHT / 2);
        probe_int(slot, "ns", sidebar_slots[i].ns);
        probe_int(slot, "agent", sidebar_slots[i].agent);
        json_object_array_add(slots, slot);
    }
    json_object_object_add(result, "sidebar", slots);
    struct json_object *editor = json_object_new_object();
    probe_int(editor, "open", agent_editor.open);
    probe_int(editor, "ns", agent_editor.namespace_id);
    probe_int(editor, "id", agent_editor.id);
    json_object_object_add(editor, "name", json_object_new_string(agent_editor.name));
    json_object_object_add(editor, "initial_prompt", json_object_new_string(agent_editor.initial_prompt));
    json_object_object_add(result, "editor", editor);
    struct json_object *drag = json_object_new_object();
    probe_int(drag, "phase", sidebar_drag.phase);
    probe_int(drag, "valid", sidebar_drag.valid);
    probe_int(drag, "noop", sidebar_drag.noop);
    probe_int(drag, "before", sidebar_drag.before);
    probe_int(drag, "line_y", sidebar_drag.line_y);
    json_object_object_add(result, "drag", drag);
    struct json_object *order = json_object_new_array();
    for (size_t i = 0; i < agent_namespaces_count(manager); ++i)
        json_object_array_add(order, json_object_new_int64(agent_namespaces_at(manager, i)));
    json_object_object_add(result, "order", order);
    // Selected agent at each paint of the frame that delivered the last click.
    struct json_object *paints = json_object_new_array();
    for (size_t i = 0; i < click_paint_count; ++i) json_object_array_add(paints, json_object_new_int64(click_paints[i]));
    json_object_object_add(result, "click_paints", paints);
    probe_int(result, "max_update_us", max_update_us);
    probe_int(result, "sum_update_us", sum_update_us);
    probe_int(result, "update_frames", update_frames);
    max_update_us = sum_update_us = update_frames = 0;
    probe_int(result, "ui_persist_calls", ui_persist_calls);
    probe_int(result, "persist_calls", __atomic_load_n(&persist_calls, __ATOMIC_RELAXED));
    Rectangle toggle = sidebar_toggle();
    probe_int(result, "sidebar_open", sidebar_open);
    probe_int(result, "toggle_x", (int)(toggle.x + toggle.width / 2));
    probe_int(result, "toggle_y", (int)(toggle.y + toggle.height / 2));
    probe_int(result, "send_x", chat_margin + chat_width - COMPOSER_ICON_WIDTH + COMPOSER_BUTTON_SIZE / 2);
    probe_int(result, "send_y", cy);
    probe_int(result, "field_x", chat_margin + chat_width / 2);
    // Center of the last visible transcript text row. Clicks there start a message selection.
    const Transcript_Row *rows = (const Transcript_Row *)transcript_rows.items;
    struct json_object *text_row = NULL;
    for (size_t i = transcript_rows.count; i-- > 0 && !text_row;) {
        if (rows[i].kind != TRANSCRIPT_TEXT || !rows[i].glyph_count) continue;
        Rectangle box = message_text_box(rows + i, chat_margin - transcript_scroll.offset + rows[i].y);
        if (box.y < chat_margin) continue;
        text_row = json_object_new_object();
        probe_int(text_row, "x", (int)(box.x + ui(20)));
        probe_int(text_row, "y", (int)(box.y + box.height / 2));
    }
    json_object_object_add(result, "transcript_text", text_row);
    json_object_object_add(result, "draft", json_object_new_string(builder_text(&draft)));
    json_object_object_add(result, "status", json_object_new_string(status ? status : ""));
    if (json_object_to_file(COMPOSER_REPLY_TEMP, result) == 0) rename(COMPOSER_REPLY_TEMP, COMPOSER_REPLY);
    json_object_put(result);
}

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
    char *text[AGENT_QUESTION_LIMIT + 2] = {0};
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
    request.initial_prompt = request.initial_prompt ? text[AGENT_QUESTION_LIMIT + 1] : NULL;
    request.skills = NULL; // The test protocol does not carry skill sets.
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
    if (!ui_thread_known) {
        ui_thread = pthread_self();
        ui_thread_known = true;
    }
    stall_frame();
    double started = GetTime();
    frame_paint_count = 0;
    agents_module()->update(delta_seconds);
    bool pressed = ui_mouse_pressed(MOUSE_BUTTON_LEFT);
    left_clicks += pressed;
    // Sidebar rows act on release, so the release frame also counts as a click frame.
    if (pressed || IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        memcpy(click_paints, frame_paints, sizeof click_paints);
        click_paint_count = frame_paint_count;
    }
    if (manager) {
        pump_test_request();
        int64_t spent = (int64_t)((GetTime() - started) * 1e6);
        if (spent > max_update_us) max_update_us = spent;
        sum_update_us += spent;
        ++update_frames;
        if (frame_count < FRAME_LOG) frame_us[frame_count++] = spent;
        probe_job_panel();
        probe_composer();
        probe_frames();
    }
}

const struct ClankerModule *clanker_module(void) {
    static struct ClankerModule module;
    module = *agents_module();
    module.update = test_update;
    return &module;
}
