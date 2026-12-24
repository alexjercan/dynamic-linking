#include "office_ui_jobs.h"

#include "../agent/agent_background.h"
#include "../agent/platform.h"
#include "office_theme.h"
#include "office_tooltip.h"

#include <inttypes.h>
#include <string.h>

#define LIST_PERCENT 52
#define OWNER_COLUMNS 10
#define DOT_SIZE 6
#define CUT_START "(The start of the output is not available.)\n"
#define JOB_LIMIT (OFFICE_DESK_COUNT * BACKGROUND_HISTORY_LIMIT)

typedef struct {
    const Agent_Summary *agent;
    Background_Job_View view;
    const Background_Job *job;
} Row;

static struct {
    uint32_t agent, job;  // The selected job. A zero job means the first one of the list.
    int scroll;
    Editor viewer;
    bool follow;
    // The output that the viewer shows, and what it was made from.
    Aids_String_Builder output;
    uint32_t output_agent, output_job;
    uint64_t revision;
} rack;

void office_jobs_open(void) {
    aids_string_builder_init(&rack.output);
    rack.follow = true;
}

void office_jobs_close(void) {
    aids_string_builder_free(&rack.output);
    memset(&rack, 0, sizeof rack);
}

const char *office_jobs_output(void) {
    return rack.output_job ? builder_text(&rack.output) : NULL;
}

/* Active jobs first. The jobs of one agent are newest first. */
static int collect(const Office_Window *window, Row rows[JOB_LIMIT]) {
    int count = 0;
    int64_t now = platform_monotonic_ms();
    for (int finished = 0; finished < 2; ++finished) {
        for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
            const Agent_Summary *agent = &window->sim->workers[i].info;
            const Background_Pool *pool = agent->id ? agent_namespaces_background(window->spaces, window->folder, agent->id) : NULL;
            int first = count;
            for (const Background_Job *job = pool != NULL ? background_first(pool) : NULL; job != NULL && count < JOB_LIMIT; job = background_next(job)) {
                Row row = {agent, background_job_view(job, now), job};
                if (office_job_active(row.view.state) != finished) rows[count++] = row;
            }
            for (int low = first, high = count - 1; low < high; ++low, --high) {
                Row swap = rows[low];
                rows[low] = rows[high];
                rows[high] = swap;
            }
        }
    }
    return count;
}

static Color job_color(const Background_Job_View *view) {
    if (office_job_active(view->state)) return office_theme()->heading;
    bool ok = view->state == BACKGROUND_DONE && !(view->has_exit_code && view->exit_code != 0);
    return ok ? office_theme()->led : office_theme()->danger_border;
}

static const char *describe(const Row *row) {
    int64_t seconds = row->view.duration_ms > 0 ? row->view.duration_ms / 1000 : 0;
    return row->view.has_exit_code
        ? TextFormat("#%u %s %" PRId64 "s, exit code %d", row->view.id, office_job_state(row->view.state), seconds, row->view.exit_code)
        : TextFormat("#%u %s %" PRId64 "s", row->view.id, office_job_state(row->view.state), seconds);
}

static bool read_output(const Row *row) {
    if (rack.output_agent == row->agent->id && rack.output_job == row->view.id && rack.revision == row->view.output_revision) return true;
    if (rack.output_agent != row->agent->id || rack.output_job != row->view.id) {
        rack.viewer = (Editor){0};
        rack.follow = true;
    }
    rack.output_agent = row->agent->id;
    rack.output_job = row->view.id;
    rack.revision = row->view.output_revision;
    aids_string_builder_clear(&rack.output);
    return (!row->view.truncated || aids_string_builder_append(&rack.output, "%s", CUT_START) == AIDS_OK) &&
           background_append_output(row->job, &rack.output) && aids_string_builder_appendc(&rack.output, '\0') == AIDS_OK;
}

static void draw_details(const Office_Window *window, const Row *row, Rectangle area) {
    Office_UI *ui = window->ui;
    int line = ui->editing.line_height, width = (int)area.width;
    office_window_text(window, TextFormat("%s, job %s", row->agent->name, describe(row)), (Rectangle){area.x, area.y, area.width, line}, office_theme()->heading);
    float y = area.y + line, bottom = area.y + area.height;
    // A long command cannot hide the output.
    int height = office_ui_wrapped_height(ui, row->view.command, width), limit = (int)(area.height / 3);
    if (height > limit) height = limit / line * line;
    BeginScissorMode((int)area.x, (int)y, width, height);
    office_ui_draw_wrapped(ui, row->view.command, (int)area.x, (int)y, width, office_theme()->text);
    EndScissorMode();
    y += height;
    if (row->view.error != NULL) {
        office_window_text(window, row->view.error, (Rectangle){area.x, y, area.width, line}, office_theme()->danger_text);
        y += line;
    }
    y += OFFICE_WINDOW_GAP;
    if (!read_output(row)) office_window_say("Could not read this output.");
    office_window_viewer(window, "Output", &rack.viewer, builder_text(&rack.output), (Rectangle){area.x, y, area.width, bottom - y}, &rack.follow);
}

void office_jobs_update(const Office_Window *window, Rectangle header, Rectangle body) {
    static Row rows[JOB_LIMIT];
    int count = collect(window, rows), active = 0, selected = -1;
    for (int i = 0; i < count; ++i) {
        active += office_job_active(rows[i].view.state);
        if (rows[i].agent->id == rack.agent && rows[i].view.id == rack.job) selected = i;
    }
    if (selected < 0 && count > 0) selected = 0;
    office_window_text(window, TextFormat("Background jobs: %d active, %d finished", active, count - active), header, office_theme()->heading);

    int cell = window->ui->editing.cell_width, line = window->ui->editing.line_height;
    Rectangle left = {body.x, body.y, (int)(body.width * LIST_PERCENT / 100), body.height};
    Office_Window_List list = office_window_list(window, left, count, &rack.scroll, &selected, !rack.viewer.focused);
    if (count == 0) {
        Rectangle row = office_window_row(window, &list, 0);
        row.x += cell;
        office_window_text(window, "No agent has a background job.", row, office_theme()->muted);
        rack.output_job = 0;
        return;
    }
    const Row *act_on = NULL;
    for (int i = list.first; i < list.end; ++i) {
        const Row *job = &rows[i];
        Rectangle row = office_window_row(window, &list, i);
        bool running = office_job_active(job->view.state);
        const char *action = running ? "Stop" : "Delete";
        office_window_draw_row(window, row, i == selected);
        DrawRectangle((int)row.x + cell / 2, (int)row.y + (line - DOT_SIZE) / 2, DOT_SIZE, DOT_SIZE, job_color(&job->view));
        Rectangle button = {row.x + row.width - 7 * cell, row.y, 7 * cell, row.height};
        Rectangle owner = {row.x + 2 * cell, row.y, OWNER_COLUMNS * cell, row.height};
        Rectangle text = {owner.x + owner.width + cell, row.y, button.x - owner.x - owner.width - 2 * cell, row.height};
        Color color = i == selected ? office_theme()->accent_text : office_theme()->text;
        office_window_text(window, job->agent->name, owner, i == selected ? color : office_theme()->muted);
        int64_t seconds = job->view.duration_ms > 0 ? job->view.duration_ms / 1000 : 0;
        office_window_text(window, TextFormat("%s %" PRId64 "s  %s", office_job_state(job->view.state), seconds, job->view.command), text, color);
        // A job that already stops has no button.
        if (!running || job->view.state == BACKGROUND_RUNNING) {
            office_window_text(window, action, button, office_window_hover(window, button) ? office_theme()->heading : color);
            if (office_window_clicked(window, action, job->view.command, button)) act_on = job;
        }
        if (office_window_clicked(window, "Job", job->view.command, (Rectangle){row.x, row.y, button.x - row.x - 1, row.height})) selected = i;
    }
    rack.agent = rows[selected].agent->id;
    rack.job = rows[selected].view.id;
    float x = left.x + left.width + 2 * OFFICE_WINDOW_GAP;
    draw_details(window, &rows[selected], (Rectangle){x, body.y, body.x + body.width - x, body.height});
    // The rows point into the jobs, so change them last.
    if (act_on != NULL)
        office_window_say(agent_namespaces_background_action(window->spaces, window->folder, act_on->agent->id, act_on->view.id,
                                                             office_job_active(act_on->view.state)));
}
