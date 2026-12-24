#include "office_tooltip.h"

#include "../agent/agent_todo.h"
#include "../agent/platform.h"
#include "../../vendor/aids.h"
#include "office_theme.h"
#include "office_ui_coffee.h"
#include "office_ui_window.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define POINTER_GAP 16
#define LIST_LIMIT (OFFICE_TOOLTIP_LINES - 2) // Leaves room for the title and for the last line.

const char *office_agent_return(const Agent_Summary *agent) {
    char date[OFFICE_WINDOW_TIME_CAP];
    office_window_time(date, agent->away_until, OFFICE_TIME_MESSAGE);
    return date[0] ? TextFormat("Back at %s", date) : "Manual Return";
}

const char *office_agent_state(const Agent_Summary *agent) {
    if (agent->away) return "Away";
    if (agent->failed) return "CLI failed";
    if (agent->waiting) return "Has a question for you";
    if (agent->starting) return AGENT_STATUS_STARTING;
    switch ((enum Agent_Turn_State)agent->busy) {
    case AGENT_ACTIVE: return AGENT_STATUS_WORKING;
    case AGENT_CANCELLING: return AGENT_STATUS_CANCELLING;
    case AGENT_REDIRECTING: return AGENT_STATUS_REDIRECTING;
    case AGENT_COMPACTING: return AGENT_STATUS_COMPACTING;
    case AGENT_IDLE: break;
    }
    return agent->background_active ? "Waits for a background job" : AGENT_STATUS_IDLE;
}

static Color state_color(const Agent_Summary *agent) {
    return agent->away || agent->failed || agent->waiting ? office_theme()->heading :
           agent->starting || agent->busy || agent->background_active ? office_theme()->accent_border : office_theme()->muted;
}

AIDS_PRINTF_FORMAT(3, 4)
static void line(Office_Tooltip *tooltip, Color color, const char *format, ...) {
    if (tooltip->count == OFFICE_TOOLTIP_LINES) return;
    va_list args;
    va_start(args, format);
    vsnprintf(tooltip->lines[tooltip->count].text, OFFICE_TOOLTIP_LINE_CAP, format, args);
    va_end(args);
    tooltip->lines[tooltip->count++].color = color;
}

static void hidden_items(Office_Tooltip *tooltip, size_t count) {
    if (count) line(tooltip, office_theme()->muted, "+%zu more", count);
}

static void context_line(Office_Tooltip *tooltip, const Agent_Summary *agent) {
    if (agent->context_capacity == 0 || agent->context_used == AGENT_CONTEXT_UNKNOWN) return;
    line(tooltip, office_theme()->muted, "Context: %" PRIu64 "%% of %" PRIu64 "k tokens",
         agent->context_used * 100 / agent->context_capacity, agent->context_capacity / 1000);
}

/* The state of an agent. If its CLI failed, also the reason, on as many lines as it needs. */
static void state_lines(Office_Tooltip *tooltip, const Agent_Namespaces *spaces, uint32_t folder, const Agent_Summary *agent) {
    line(tooltip, state_color(agent), "%s", office_agent_state(agent));
    if (agent->away) line(tooltip, office_theme()->text, "%s", office_agent_return(agent));
    else if (!agent->failed) return;
    const char *reason = agent->away ? agent_away_reason(agent) : agent_namespaces_status(spaces, folder, agent->id);
    if (agent->away == AGENT_AWAY_START && agent->failed) {
        const char *status = agent_namespaces_status(spaces, folder, agent->id);
        if (status[0]) {
            line(tooltip, office_theme()->text, "%s", reason);
            reason = status;
        }
    }
    for (const char *rest = reason; *rest;) {
        size_t size = strlen(rest);
        if (size > OFFICE_TOOLTIP_COLUMNS) {
            size = OFFICE_TOOLTIP_COLUMNS;
            while (size && rest[size] != ' ') --size;
            if (!size) size = OFFICE_TOOLTIP_COLUMNS;
        }
        line(tooltip, office_theme()->text, "%.*s", (int)size, rest);
        rest += size;
        while (*rest == ' ') ++rest;
    }
}

void office_tooltip_agent(Office_Tooltip *tooltip, const Agent_Namespaces *spaces, uint32_t folder,
                          const Office_Sim *sim, const Office_Worker *worker) {
    const Agent_Summary *agent = &worker->info;
    const Office_Worker *boss = agent->reporting_to ? office_sim_worker(sim, agent->reporting_to) : NULL;
    line(tooltip, office_theme()->heading, "%s", agent->name);
    state_lines(tooltip, spaces, folder, agent);
    if (agent->acting_lead) line(tooltip, office_theme()->text, "Temporary lead");
    if (boss != NULL) line(tooltip, office_theme()->text, "Reports to %s", boss->info.name);
    else line(tooltip, office_theme()->text, "Reports to you");
    line(tooltip, office_theme()->muted, "%s, %s, %s", agent->provider, agent->model, agent->thinking);
}

static void desk(Office_Tooltip *tooltip, const Agent_Namespaces *spaces, uint32_t folder, const Todo_Tree *todos, const Office_Worker *worker, int number) {
    const Agent_Summary *agent = &worker->info;
    if (!agent->id) {
        line(tooltip, office_theme()->heading, "Desk %d", number);
        line(tooltip, office_theme()->muted, "Free");
        return;
    }
    line(tooltip, office_theme()->heading, "Desk %d: %s", number, agent->name);
    state_lines(tooltip, spaces, folder, agent);
    size_t pending = 0;
    const Todo *current = NULL;
    for (const Todo *todo = NULL; todos != NULL && (todo = todo_next(todos, todo, false)) != NULL;) {
        if (todo->assigned_to != agent->id) continue;
        if (todo->status == TODO_IN_PROGRESS) current = todo;  // The last one is the deepest subtask.
        if (todo->status == TODO_PENDING) ++pending;
    }
    if (current != NULL) line(tooltip, office_theme()->text, "Works on #%u %s", current->id, current->title);
    if (pending) line(tooltip, office_theme()->text, "%zu more to-do%s", pending, pending == 1 ? "" : "s");
    if (current == NULL && !pending) line(tooltip, office_theme()->muted, "No to-dos");
    if (agent->background_active)
        line(tooltip, office_theme()->text, "%u background job%s", agent->background_active, agent->background_active == 1 ? "" : "s");
    context_line(tooltip, agent);
}

static void whiteboard(Office_Tooltip *tooltip, const Todo_Tree *todos, const Office_Sim *sim) {
    if (todos == NULL || todos->tasks.count == 0) {
        line(tooltip, office_theme()->heading, "To-dos");
        line(tooltip, office_theme()->muted, "The board is empty");
        return;
    }
    line(tooltip, office_theme()->heading, "To-dos: %u of %u done", todos->completed, todos->leaves);
    size_t shown = 0, hidden = 0;
    for (const Todo *todo = NULL; (todo = todo_next(todos, todo, false)) != NULL;) {
        if (todo->status == TODO_COMPLETED || todo->status == TODO_CANCELLED) continue;
        if (shown == LIST_LIMIT) {
            ++hidden;
            continue;
        }
        ++shown;
        const Office_Worker *worker = todo->assigned_to ? office_sim_worker(sim, todo->assigned_to) : NULL;
        Color color = todo->status == TODO_IN_PROGRESS ? office_theme()->text :
                      todo->status == TODO_BLOCKED ? office_theme()->heading : office_theme()->muted;
        line(tooltip, color, "%*s#%u %s: %s%s%s", (int)(2 * todo->depth), "", todo->id, todo_status_label(todo->status),
             worker != NULL ? worker->info.name : "", worker != NULL ? ", " : "", todo->title);
    }
    hidden_items(tooltip, hidden);
    if (!shown) line(tooltip, office_theme()->muted, "All work is done");
}

bool office_job_active(Background_State state) {
    return state < BACKGROUND_DONE;
}

const char *office_job_state(Background_State state) {
    static const char *const labels[] = {
        [BACKGROUND_RUNNING] = "running", [BACKGROUND_STOPPING] = "stopping", [BACKGROUND_TIMING_OUT] = "timing out",
        [BACKGROUND_FINISHING] = "finishing", [BACKGROUND_DONE] = "done", [BACKGROUND_STOPPED] = "stopped",
        [BACKGROUND_TIMED_OUT] = "timed out", [BACKGROUND_TERMINATED] = "terminated", [BACKGROUND_FAILED] = "failed",
    };
    return labels[state];
}

static void server_rack(Office_Tooltip *tooltip, const Agent_Namespaces *spaces, uint32_t folder, const Office_Sim *sim) {
    line(tooltip, office_theme()->heading, "Background jobs");
    int64_t now = platform_monotonic_ms();
    size_t shown = 0, hidden = 0;
    // Active jobs first.
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
            const Agent_Summary *agent = &sim->workers[i].info;
            const Background_Pool *pool = agent->id ? agent_namespaces_background(spaces, folder, agent->id) : NULL;
            if (pool == NULL) continue;
            for (const Background_Job *job = background_first(pool); job != NULL; job = background_next(job)) {
                Background_Job_View view = background_job_view(job, now);
                if (office_job_active(view.state) != (pass == 0)) continue;
                if (shown == LIST_LIMIT) {
                    ++hidden;
                    continue;
                }
                ++shown;
                char duration[BACKGROUND_DURATION_CAP];
                background_duration(duration, sizeof duration, view.duration_ms);
                line(tooltip, pass == 0 ? office_theme()->text : office_theme()->muted, "%s, %s%s%s: %s",
                     agent->name, office_job_state(view.state), *duration ? ", " : "", duration, view.command);
            }
        }
    }
    hidden_items(tooltip, hidden);
    if (!shown) line(tooltip, office_theme()->muted, "No jobs");
}

void office_tooltip_prop(Office_Tooltip *tooltip, const Agent_Namespaces *spaces, uint32_t folder,
                         const Office_Sim *sim, const Office_Prop *prop, int seconds) {
    const Todo_Tree *todos = agent_namespaces_todos(spaces, folder);
    switch (prop->kind) {
    case OFFICE_DESK: desk(tooltip, spaces, folder, todos, &sim->workers[prop->number - 1], prop->number); break;
    case OFFICE_WHITEBOARD: whiteboard(tooltip, todos, sim); break;
    case OFFICE_SERVER_RACK: server_rack(tooltip, spaces, folder, sim); break;
    case OFFICE_CLOCK:
        line(tooltip, office_theme()->heading, "%s", office_prop_name(prop->kind));
        line(tooltip, office_theme()->text, "%02d:%02d", seconds / 3600, seconds / 60 % 60);
        line(tooltip, office_theme()->muted, "Click for the settings");
        break;
    case OFFICE_COFFEE_TABLE:
        line(tooltip, office_theme()->heading, "%s", office_prop_name(prop->kind));
        if (office_coffee_status()) line(tooltip, office_theme()->text, "%s", office_coffee_status());
        line(tooltip, office_theme()->muted, "Click for the team, a retro, or an all-hands");
        break;
    case OFFICE_DOOR:
        line(tooltip, office_theme()->heading, "%s", office_prop_name(prop->kind));
        line(tooltip, office_theme()->muted, "Click to switch to another office");
        break;
    case OFFICE_PRINTER:
        line(tooltip, office_theme()->heading, "%s", office_prop_name(prop->kind));
        line(tooltip, office_theme()->muted, "Click for the files of all agents");
        break;
    default: line(tooltip, office_theme()->heading, "%s", office_prop_name(prop->kind));
    }
}

static float keep_inside(float value, float size, int limit) {
    if (value + size > limit - OFFICE_UI_MARGIN) value = limit - OFFICE_UI_MARGIN - size;
    return value < OFFICE_UI_MARGIN ? OFFICE_UI_MARGIN : value;
}

void office_tooltip_draw(const Office_UI *ui, Office_Tooltip *tooltip, Vector2 at) {
    if (tooltip->count == 0) return;
    int limit = (GetScreenWidth() - 2 * (OFFICE_UI_MARGIN + OFFICE_UI_PAD)) / ui->editing.cell_width, columns = 0;
    if (limit > OFFICE_TOOLTIP_COLUMNS) limit = OFFICE_TOOLTIP_COLUMNS;
    for (size_t i = 0; i < tooltip->count; ++i) {
        int length = office_ui_columns(tooltip->lines[i].text);
        if (length > columns) columns = length < limit ? length : limit;
    }
    Rectangle area = {.width = columns * ui->editing.cell_width + 2 * OFFICE_UI_PAD,
                      .height = (int)tooltip->count * ui->editing.line_height + 2 * OFFICE_UI_PAD};
    area.x = keep_inside(at.x + POINTER_GAP, area.width, GetScreenWidth());
    // Below the pointer, or above it when there is no space.
    bool below = at.y + POINTER_GAP + area.height <= ui->height - OFFICE_UI_MARGIN;
    area.y = keep_inside(below ? at.y + POINTER_GAP : at.y - POINTER_GAP - area.height, area.height, ui->height);
    tooltip->area = area;
    office_ui_panel(ui, area, office_theme()->border);
    for (size_t i = 0; i < tooltip->count; ++i)
        office_ui_text(ui, tooltip->lines[i].text, area.x + OFFICE_UI_PAD,
                       area.y + OFFICE_UI_PAD + (int)i * ui->editing.line_height, columns, tooltip->lines[i].color);
}
