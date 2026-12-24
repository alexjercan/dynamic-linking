#include "office_ui_settings.h"
#include "office_cues.h"
#include "office_theme.h"

#include "../agent/agent_options.h"

#include <stdio.h>
#include <string.h>

#define GAP OFFICE_UI_PAD
#define REFRESH "Refresh"
#define ENDPOINT "Endpoint URL"
#define SPEECH_MODEL "Model"
#define KEY_VARIABLE "API key variable"
#define HARNESS "Harness"
#define DISPLAY_NAME "Display name"
#define MODEL_ID "Model ID"
#define SAVE "Save"
#define ADD_MODEL "Add model"
#define REMOVE "Remove"
#define STATUS_ROWS 2
#define HEALTH_ROWS 4
#define SIGNED_IN "Signed in"
#define ACCOUNT_STATUS_MARK 5
#define METER_HEIGHT 6
#define METER_MARK_WIDTH 2
#define METER_MARK_HEIGHT 14
#define CONTROL_PAD 6

static const Model_Harness provider_order[] = {
    MODEL_HARNESS_CODEX, MODEL_HARNESS_CLAUDE, MODEL_HARNESS_AGY, MODEL_HARNESS_PI, MODEL_HARNESS_COPILOT,
};

static Chat_Settings saved = {.app = AGENT_OFFICE_STATE_DIRECTORY};
static struct {
    const char *resources;
    const char *missing[MODEL_HARNESS_COUNT];
    Voice_Settings speech;
    Editor speech_edit[3];
    Catalog_Model model;
    Editor model_edit[2];
    Model_Harness harness;
    bool harness_open;
    bool accounts_checked, microphone_checked;
    const char *speech_message, *model_message;
    bool speech_error, model_error;
} view;

static void refresh(void) {
    chat_settings_check_harnesses(view.resources, view.missing);
    chat_settings_refresh_accounts(&saved, !view.missing[MODEL_HARNESS_PI]);
}

void office_settings_load(void) {
    saved.speech = (Voice_Settings){0};
    chat_settings_load(&saved);
}

void office_settings_open(const char *resources) {
    memset(&view, 0, sizeof view);
    view.resources = resources;
    view.harness = MODEL_HARNESS_CODEX;
    office_settings_load();
    view.speech = saved.speech;
    chat_settings_check_harnesses(view.resources, view.missing);
}

void office_settings_poll(void) {
    chat_settings_poll(&saved);
}

void office_settings_close(void) {
    chat_settings_shutdown(&saved);
}

void office_settings_select(Office_Settings_Page page) {
    memset(view.speech_edit, 0, sizeof view.speech_edit);
    memset(view.model_edit, 0, sizeof view.model_edit);
    view.harness_open = false;
    if (page == OFFICE_SETTINGS_ACCOUNTS && !view.accounts_checked) {
        view.accounts_checked = true;
        refresh();
    }
    if (page == OFFICE_SETTINGS_DICTATION && !view.microphone_checked) {
        view.microphone_checked = true;
        chat_settings_check_microphone(&saved);
    }
}

typedef struct {
    Office_UI *ui;
    Rectangle clip;
    int x, y, width, line;
    bool accept;
    Office_Settings_Info *info;
} Page;

static void remember(Page *p, const char *name, Rectangle area) {
    Rectangle shown = GetCollisionRec(area, p->clip);
    if (shown.height > 0 && shown.width > 0 && p->info->control_count < OFFICE_SETTINGS_CONTROL_CAP)
        p->info->controls[p->info->control_count++] = (Office_Settings_Control){name, shown};
}

int office_settings_button_height(const Office_UI *ui) {
    return ui->editing.line_height + 2 * CONTROL_PAD;
}

static bool button(Page *p, const char *name, Rectangle area, bool primary) {
    if (!p->info) return false;
    remember(p, name, area);
    const Office_Theme *theme = office_theme();
    Vector2 mouse = ui_mouse_position();
    bool hover = p->accept && CheckCollisionPointRec(mouse, p->clip) && CheckCollisionPointRec(mouse, area);
    if (hover) office_cues_point(area);
    DrawRectangleRec(area, primary ? theme->primary : theme->button);
    DrawRectangleLinesEx(area, 1, hover ? theme->accent_border : primary ? theme->primary_border : theme->button_border);
    int cell = p->ui->editing.cell_width;
    int columns = (int)area.width / cell;
    int length = office_ui_columns(name);
    office_ui_text(p->ui, name, area.x + (length < columns ? (area.width - length * cell) / 2 : 0),
                   area.y + (area.height - p->line) / 2, columns, primary ? theme->primary_text : theme->text);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static void text(Page *p, const char *label, int x, int y, int width, Color color) {
    if (p->info && width > 0) office_ui_text(p->ui, label, x, y, width / p->ui->editing.cell_width, color);
}

static void heading(Page *p, const char *title) {
    text(p, title, p->x, p->y, p->width, office_theme()->heading);
    p->y += office_settings_button_height(p->ui) + GAP;
}

static Rectangle right_button(Page *p, const char *label) {
    int width = office_ui_button_width(p->ui, label);
    return (Rectangle){p->x + p->width - width, p->y, width, office_settings_button_height(p->ui)};
}

static void message(Page *p, const char *value, bool error, int x, int width) {
    if (p->info && value)
        office_ui_draw_cut(p->ui, value, x, p->y, width, STATUS_ROWS,
                           error ? office_theme()->danger_text : office_theme()->muted);
}

static void field(Page *p, const char *name, const char *placeholder, Editor *editor,
                  char *value, size_t capacity, int x, int width) {
    text(p, name, x, p->y, width, office_theme()->text);
    int h = office_settings_button_height(p->ui);
    Rectangle area = {x, p->y + p->line, width, h};
    if (!p->info || width <= 2 * p->ui->border) return;
    remember(p, name, area);
    Text_Layout layout = {.rect = {.x = x + p->ui->border, .height = h}};
    int inner = width - 2 * p->ui->border;
    if (p->accept) {
        Text_Buffer buffer = {.fixed = value, .capacity = capacity};
        editor_update(&p->ui->editing, editor, buffer, &layout, (int)area.y, inner, true, false, NULL);
    } else {
        editor_layout(&p->ui->editing, &layout, value, (int)area.y, inner, false, NULL);
    }
    const Office_Theme *theme = office_theme();
    DrawRectangleRec(area, theme->input);
    DrawRectangleLinesEx(area, 1, editor->focused ? theme->accent_border : theme->border);
    editor_draw(&p->ui->editing, p->ui->font, p->ui->scale, editor, &layout, value, placeholder, true);
    editor_free_layout(&layout);
}

static const char *account_status(Model_Harness h, const ConnectionAccount *account) {
    if (view.missing[h]) return view.missing[h];
    if (h == MODEL_HARNESS_PI) {
        if (!saved.models.lists[h].count)
            return saved.models_error ? saved.models_error : "Add a Pi model in Models.";
    }
    switch (account->status) {
    case CONNECTION_CONNECTED: return h == MODEL_HARNESS_PI ? "Ready" : SIGNED_IN;
    case CONNECTION_CHECKING: return "Checking sign-in...";
    case CONNECTION_SIGNED_OUT: return "Signed out";
    case CONNECTION_UNAVAILABLE: return "Account check failed.";
    }
    return "Account check failed.";
}

/* Returns the mark of the elapsed time on the meter, or an empty area. */
static Rectangle quota_row(Page *p, const ConnectionQuota *quota, int x, int width, time_t now) {
    Rectangle mark = {0};
    const Office_Theme *theme = office_theme();
    char period[48], reset[96], used[24];
    chat_settings_quota_period(period, sizeof period, quota->period_seconds);
    snprintf(used, sizeof used, "%.0f%% used", quota->percent_used);
    int left = width * 45 / 100;
    int right = office_ui_columns(used) * p->ui->editing.cell_width;
    int track = width - left - right - 2 * GAP;
    text(p, quota->label ? quota->label : period, x, p->y, left, theme->text);
    text(p, used, x + width - right, p->y, right, theme->muted);
    if (p->info && track > 0) {
        float y = p->y + (float)(p->line - METER_HEIGHT) / 2;
        DrawRectangleRec((Rectangle){x + left + GAP, y, track, METER_HEIGHT}, theme->input);
        float fill = (float)(quota->percent_used > 100 ? 100 : quota->percent_used) / 100;
        DrawRectangleRec((Rectangle){x + left + GAP, y, track * fill, METER_HEIGHT}, theme->accent_border);
        double elapsed;
        if (track > METER_MARK_WIDTH && chat_settings_quota_elapsed(quota, now, &elapsed)) {
            int offset = (int)(elapsed * (track - METER_MARK_WIDTH) + 0.5);
            mark = (Rectangle){x + left + GAP + offset, p->y + (p->line - METER_MARK_HEIGHT) / 2, METER_MARK_WIDTH, METER_MARK_HEIGHT};
            DrawRectangleRec(mark, theme->text);
        }
    }
    if (chat_settings_quota_reset(reset, sizeof reset, quota->reset_unix, now))
        text(p, reset, x, p->y + p->line, width, theme->muted);
    p->y += 2 * p->line + GAP / 2;
    return mark;
}

static void accounts(Page *p) {
    Rectangle reload = right_button(p, REFRESH);
    heading(p, "Accounts");
    const Office_Theme *theme = office_theme();
    const ConnectionAccount *accounts[MODEL_HARNESS_COUNT] = {
        [MODEL_HARNESS_CODEX] = &saved.accounts.codex, [MODEL_HARNESS_CLAUDE] = &saved.accounts.claude,
        [MODEL_HARNESS_AGY] = &saved.accounts.agy, [MODEL_HARNESS_PI] = &saved.accounts.pi,
        [MODEL_HARNESS_COPILOT] = &saved.accounts.copilot,
    };
    const ConnectionProbe *probes[MODEL_HARNESS_COUNT] = {
        [MODEL_HARNESS_CODEX] = saved.accounts.codex_probe, [MODEL_HARNESS_CLAUDE] = saved.accounts.claude_probe,
        [MODEL_HARNESS_AGY] = saved.accounts.agy_probe, [MODEL_HARNESS_PI] = saved.accounts.pi_probe,
        [MODEL_HARNESS_COPILOT] = saved.accounts.copilot_probe,
    };
    time_t now = time(NULL);
    for (size_t i = 0; i < MODEL_HARNESS_COUNT; ++i) {
        Model_Harness h = provider_order[i];
        const ConnectionAccount *account = accounts[h];
        const char *status = account_status(h, account);
        int x = p->x + GAP, width = p->width - 2 * GAP;
        bool signed_in = !view.missing[h] && account->status == CONNECTION_CONNECTED;
        bool signed_out = !view.missing[h] && account->status == CONNECTION_SIGNED_OUT;
        bool pending = !view.missing[h] && account->status == CONNECTION_CHECKING;
        unsigned int quotas = signed_in ? account->quota_count : 0;
        int cell = p->ui->editing.cell_width;
        int badge_width = (office_ui_columns(status) + 1) * cell;
        bool badge = (signed_in || signed_out) && width >= badge_width + (office_ui_columns(agent_harnesses[h].label) + 1) * cell;
        int status_height = badge ? 0 : office_ui_cut_height(p->ui, status, width, STATUS_ROWS);
        int usage = quotas ? (int)quotas * (2 * p->line + GAP / 2) : signed_in || signed_out ? p->line : 0;
        Rectangle card = {p->x, p->y, p->width, 2 * GAP + p->line + status_height + usage};
        if (p->info) {
            office_ui_box(p->ui, card, theme->border, theme->panel);
            p->info->providers[h].status = status;
            p->info->providers[h].account = account;
        }
        p->y += GAP;
        text(p, agent_harnesses[h].label, x, p->y, badge ? width - badge_width - cell : width, theme->heading);
        if (badge && p->info) {
            int left = x + width - badge_width;
            int center = p->y + (p->line - ACCOUNT_STATUS_MARK) / 2;
            Color ink = signed_in ? theme->ok_text : theme->run_text;
            DrawRectangle(left, center, ACCOUNT_STATUS_MARK, ACCOUNT_STATUS_MARK, ink);
            text(p, status, left + cell, p->y, badge_width - cell, ink);
            p->info->providers[h].badge = (Rectangle){left, p->y, badge_width, p->line};
        }
        p->y += p->line;
        if (!badge) message(p, status, !signed_in && !pending, x, width);
        p->y += status_height;
        if (signed_in && !quotas) {
            const char *usage_status = connection_probe_running(probes[h]) ? "Checking usage limits..." :
                                                                               "No usage limits reported.";
            text(p, usage_status, x, p->y, width, theme->muted);
        }
        if (signed_out) text(p, "Limits unavailable.", x, p->y, width, theme->muted);
        for (unsigned int q = 0; q < quotas; ++q) {
            if (p->info) {
                if (q > 0) DrawLine(x, p->y - GAP / 4, x + width, p->y - GAP / 4, theme->border);
                p->info->providers[h].quotas[q] = (Rectangle){x, p->y, width, 2 * p->line};
            }
            Rectangle mark = quota_row(p, &account->quotas[q], x, width, now);
            if (p->info) p->info->providers[h].marks[q] = mark;
        }
        p->y = (int)(card.y + card.height) + GAP / 2;
    }
    if (button(p, REFRESH, reload, false)) refresh();
}

static void health(Page *p, const char *name, const char *status, Settings_Health health, int x, int width, int height) {
    const Office_Theme *theme = office_theme();
    if (p->info) office_ui_box(p->ui, (Rectangle){x, p->y, width, height},
                               theme->border, theme->panel);
    text(p, name, x + GAP, p->y + GAP, width - 2 * GAP, theme->heading);
    if (p->info) {
        Color ink = !health.issue ? theme->ok_text : health.checking ? theme->muted : theme->danger_text;
        int mark = p->y + GAP + p->line + (p->line - ACCOUNT_STATUS_MARK) / 2;
        DrawRectangle(x + GAP, mark, ACCOUNT_STATUS_MARK, ACCOUNT_STATUS_MARK, ink);
        office_ui_draw_cut(p->ui, status, x + 2 * GAP, p->y + GAP + p->line,
                           width - 3 * GAP, HEALTH_ROWS, ink);
    }
}

static void dictation(Page *p) {
    heading(p, "Dictation");
    int half = (p->width - GAP) / 2;
    Settings_Health mic = chat_settings_microphone_health(&saved), recorder = chat_settings_recorder_health(&saved);
    const char *input = mic.issue ? mic.issue : "Input detected";
    const char *device = recorder.issue ? recorder.issue : VOICE_RECORDER_NAME " available";
    if (p->info) p->info->microphone = input;
    int right = p->width - half - GAP;
    int device_height = office_ui_cut_height(p->ui, device, half - 3 * GAP, HEALTH_ROWS);
    int input_height = office_ui_cut_height(p->ui, input, right - 3 * GAP, HEALTH_ROWS);
    int height = 2 * GAP + p->line + (device_height > input_height ? device_height : input_height);
    health(p, "Recorder", device, recorder, p->x, half, height);
    health(p, "Microphone", input, mic, p->x + half + GAP, right, height);
    p->y += height + GAP;

    const struct {const char *name, *hint; char *value; size_t cap;} fields[] = {
        {ENDPOINT, "", view.speech.url, sizeof view.speech.url},
        {SPEECH_MODEL, "Optional", view.speech.model, sizeof view.speech.model},
        {KEY_VARIABLE, "Optional", view.speech.key_env, sizeof view.speech.key_env},
    };
    int step = p->line + office_settings_button_height(p->ui) + GAP;
    int card_height = 3 * step + STATUS_ROWS * p->line + 2 * GAP;
    if (p->info) office_ui_box(p->ui, (Rectangle){p->x, p->y, p->width, card_height}, office_theme()->border, office_theme()->panel);
    p->x += GAP;
    p->y += GAP;
    p->width -= 2 * GAP;
    for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i, p->y += step)
        field(p, fields[i].name, fields[i].hint, &view.speech_edit[i], fields[i].value, fields[i].cap, p->x, p->width);
    Rectangle save = right_button(p, SAVE);
    if (button(p, SAVE, save, true)) {
        const char *error = chat_settings_save_speech(&saved, &view.speech);
        view.speech_message = error ? error : "Saved.";
        view.speech_error = error != NULL;
    }
    const char *feedback = view.speech_message;
    bool error = view.speech_error;
    if (view.speech_message && !error && saved.speech.url[0]) {
        Settings_Health service = chat_settings_speech_health(&saved);
        if (service.issue) feedback = service.issue;
        error = service.issue && !service.checking;
    } else if ((!saved.speech_read || saved.speech_warning) && !feedback) {
        feedback = chat_settings_speech_health(&saved).issue;
        error = true;
    }
    if (p->info) {
        p->info->notice = feedback;
        p->info->endpoint = view.speech.url;
    }
    message(p, feedback, error, p->x, (int)save.x - p->x - GAP);
    p->y += STATUS_ROWS * p->line + GAP;
}

static void choose_harness(Model_Harness h) {
    view.harness = h;
    view.harness_open = false;
    view.model = (Catalog_Model){0};
    memset(view.model_edit, 0, sizeof view.model_edit);
    view.model_message = NULL;
}

static void change_model(const char *id, const char *name) {
    bool check_pi = view.accounts_checked && !view.missing[MODEL_HARNESS_PI];
    const char *error = chat_settings_save_model(&saved, view.harness, id, name, check_pi);
    view.model_message = error ? error : name ? "Model added." : "Model removed.";
    view.model_error = error != NULL;
    if (!error && name) {
        view.model = (Catalog_Model){0};
        memset(view.model_edit, 0, sizeof view.model_edit);
    }
}

static bool harness_select(Page *p, Rectangle area) {
    if (!p->info) return false;
    remember(p, HARNESS, area);
    const Office_Theme *theme = office_theme();
    Vector2 mouse = ui_mouse_position();
    bool hover = p->accept && CheckCollisionPointRec(mouse, p->clip) && CheckCollisionPointRec(mouse, area);
    if (hover) office_cues_point(area);
    office_ui_box(p->ui, area, hover || view.harness_open ? theme->accent_border : theme->border, theme->input);
    int y = area.y + (area.height - p->line) / 2;
    int x = (int)area.x + GAP, width = (int)area.width - 3 * GAP;
    text(p, agent_harnesses[view.harness].label, x, y, width, theme->text);
    text(p, view.harness_open ? "^" : "v", x + width, y, 2 * GAP, theme->text);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static void models(Page *p) {
    heading(p, "Models");
    const Office_Theme *theme = office_theme();
    const Model_List *list = &saved.models.lists[view.harness];
    int h = office_settings_button_height(p->ui), row = h + GAP / 2, model_height = 2 * p->line + GAP / 2;
    int form_height = p->line + h + 3 * GAP + STATUS_ROWS * p->line;
    int options = view.harness_open ? MODEL_HARNESS_COUNT * row : 0;
    int problem_height = saved.models_error || !list->count ? STATUS_ROWS * p->line : 0;
    int list_height = (int)list->count * model_height + problem_height;
    int card_height = p->line + row + options + list_height + 3 * GAP;
    if (p->info)
        office_ui_box(p->ui, (Rectangle){p->x, p->y, p->width, card_height}, theme->border, theme->panel);
    p->x += GAP;
    p->width -= 2 * GAP;
    p->y += GAP;
    text(p, HARNESS, p->x, p->y, p->width, theme->text);
    p->y += p->line;
    bool toggle = harness_select(p, (Rectangle){p->x, p->y, p->width, h});
    p->y += row;

    Model_Harness selected = view.harness;
    if (view.harness_open) {
        for (size_t i = 0; i < MODEL_HARNESS_COUNT; ++i, p->y += row) {
            Model_Harness item = provider_order[i];
            const char *name = agent_harnesses[item].label;
            if (button(p, name, (Rectangle){p->x, p->y, p->width, h}, false)) {
                selected = item;
                toggle = true;
            }
        }
    }

    p->y += GAP / 2;
    if (problem_height) {
        message(p, saved.models_error ? saved.models_error : "No models for this harness.", saved.models_error != NULL,
                p->x, p->width);
        p->y += problem_height;
    }
    const char *remove = NULL;
    for (size_t i = 0; i < list->count; ++i) {
        const Catalog_Model *model = &list->items[i];
        if (p->info) DrawLine(p->x, p->y - GAP / 4, p->x + p->width, p->y - GAP / 4, theme->border);
        Rectangle action = right_button(p, REMOVE);
        action.y += (model_height - h) / 2;
        int width = (int)action.x - p->x - GAP;
        text(p, model->label[0] ? model->label : model->id, p->x, p->y, width, theme->text);
        if (model->label[0]) text(p, model->id, p->x, p->y + p->line, width, theme->muted);
        if (button(p, REMOVE, action, false)) remove = model->id;
        p->y += model_height;
    }
    if (remove) change_model(remove, NULL);
    p->y += 3 * GAP;

    if (p->info)
        office_ui_box(p->ui, (Rectangle){p->x - GAP, p->y - GAP, p->width + 2 * GAP, form_height},
                      theme->border, theme->panel);
    int half = (p->width - GAP) / 2;
    field(p, DISPLAY_NAME, "Optional", &view.model_edit[0], view.model.label, sizeof view.model.label, p->x, half);
    field(p, MODEL_ID, "Model ID from harness", &view.model_edit[1], view.model.id, sizeof view.model.id,
          p->x + half + GAP, p->width - half - GAP);
    p->y += p->line + h + GAP;
    Rectangle add = right_button(p, ADD_MODEL);
    if (button(p, ADD_MODEL, add, true)) change_model(view.model.id, view.model.label);
    if (p->info) p->info->notice = view.model_message;
    message(p, view.model_message, view.model_error, p->x, (int)add.x - p->x - GAP);
    p->y += STATUS_ROWS * p->line + GAP;
    if (selected != view.harness) choose_harness(selected);
    else if (toggle) view.harness_open = !view.harness_open;
}

int office_settings_body(Office_UI *ui, Office_Settings_Page page, Rectangle body, Rectangle clip,
                         bool accept, Office_Settings_Info *info) {
    Page p = {ui, clip, (int)body.x, (int)body.y, (int)body.width, ui->editing.line_height, accept, info};
    if (page == OFFICE_SETTINGS_ACCOUNTS) accounts(&p);
    if (page == OFFICE_SETTINGS_DICTATION) dictation(&p);
    if (page == OFFICE_SETTINGS_MODELS) models(&p);
    return p.y - (int)body.y;
}
