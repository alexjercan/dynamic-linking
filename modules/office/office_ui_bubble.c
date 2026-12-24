#include "office_ui_bubble.h"

#include "office_tooltip.h"

#include <string.h>

#define PANEL_COLUMNS 66
#define PANEL_HEIGHT_PART 0.6f // Of the window. A long question can need more.
#define BLOCK 2       // One pixel of the bubble art, in borders.
#define TAIL_BLOCKS 4
#define HEAD_ROOM 10   // For the hair and the crown above the area of an employee, in room pixels.
#define SHADOW_ALPHA 0.22f
#define GAP 6
#define HISTORY_ROWS_MIN 3

#define CLOSE_LABEL "x"
#define STOP_LABEL "Stop"

/* Ink on paper. The bubble belongs to the room, so the themes of the computers do not change it. */
static const Color paper = {0xff, 0xfd, 0xf7, 255}, paper_shade = {0xe7, 0xe0, 0xd0, 255}, fold = {0xc7, 0xbe, 0xae, 255};
static const Color ink = {0x1c, 0x19, 0x17, 255}, soft_ink = {0x44, 0x40, 0x3c, 255}, faded_ink = {0x78, 0x71, 0x6c, 255};
static const Color emphasis = {0x9a, 0x34, 0x12, 255}, link_ink = {0x1d, 0x4e, 0xd8, 255}, failure = {0xb9, 0x1c, 0x1c, 255};
static const Color agent_fill = {0xf5, 0xf0, 0xe4, 255}, user_fill = {0xdb, 0xea, 0xfe, 255};
static const Color user_ink = {0x1e, 0x3a, 0x8a, 255}, user_shade = {0xbf, 0xdb, 0xfe, 255};
static const Color control = {0xef, 0xe9, 0xdc, 255}, gold = {0xfb, 0xbf, 0x24, 255};
static const Color card = {0xfe, 0xf3, 0xc7, 255}, card_hover = {0xfd, 0xe6, 0x8a, 255}, card_chosen = {0xfc, 0xd3, 0x4d, 255};

static struct {
    uint32_t agent, folder;
    bool opening;  // The click that opened the bubble must not use its controls.
    Rectangle area, anchor;
} bubble;

static int max_int(int a, int b) { return a > b ? a : b; }
static int min_int(int a, int b) { return a < b ? a : b; }
static int clamp_int(int value, int low, int high) { return max_int(low, min_int(value, high)); }

void office_bubble_unload(void) {
    if (bubble.agent != 0) office_chat_close();
    memset(&bubble, 0, sizeof bubble);
}

void office_bubble_save(const Agent_Namespaces *spaces) {
    if (bubble.agent != 0) office_chat_save(spaces);
}

void office_bubble_open(const Agent_Namespaces *spaces, uint32_t folder, uint32_t agent) {
    office_bubble_save(spaces);
    office_bubble_unload();
    if (agent == 0) return;
    bubble.agent = agent;
    bubble.folder = folder;
    bubble.opening = true;
    office_chat_open(spaces, folder, agent);
}

uint32_t office_bubble_agent(void) {
    return bubble.agent;
}

bool office_bubble_contains(Vector2 point) {
    return bubble.agent != 0 && CheckCollisionPointRec(point, bubble.area);
}

Office_Bubble_Info office_bubble_info(void) {
    Office_Bubble_Info info = {.area = bubble.area, .anchor = bubble.anchor};
    if (bubble.agent != 0) info.chat = office_chat_info();
    return info;
}

static bool button(const Office_UI *ui, const char *label, Rectangle area, bool enabled, Color fill, Color text) {
    bool hover = enabled && CheckCollisionPointRec(ui_mouse_position(), area);
    int b = ui->border, columns = office_ui_columns(label);
    if (!enabled) fill = control;
    if (hover) fill = ColorBrightness(fill, 0.4f);
    office_ui_box(ui, area, enabled ? ink : faded_ink, fill);
    DrawRectangle((int)area.x + b, (int)(area.y + area.height) - 2 * b, (int)area.width - 2 * b, b, ColorBrightness(fill, -0.15f));
    office_ui_text(ui, label, (int)(area.x + (area.width - columns * ui->editing.cell_width) / 2),
                   (int)(area.y + (area.height - ui->editing.line_height) / 2), columns, enabled ? text : faded_ink);
    return hover && ui_mouse_pressed(MOUSE_BUTTON_LEFT);
}

static bool chat_button(const Office_UI *ui, const char *label, Rectangle area, bool enabled, Office_Chat_Button kind) {
    switch (kind) {
    case OFFICE_CHAT_BUTTON_PRIMARY: return button(ui, label, area, enabled, gold, ink);
    case OFFICE_CHAT_BUTTON_RECORDING: return button(ui, label, area, enabled, failure, paper);
    case OFFICE_CHAT_BUTTON: break;
    }
    return button(ui, label, area, enabled, control, ink);
}

static const Office_Chat_Style chat_style = {
    .text = ink, .muted = faded_ink, .strong = emphasis, .link = link_ink,
    .good = soft_ink, .active = soft_ink, .failure = failure,
    .code = paper_shade, .rule = faded_ink, .thumb = soft_ink,
    .agent_fill = agent_fill, .agent_border = soft_ink,
    .user_fill = user_fill, .user_border = user_ink, .user_text = user_ink, .user_code = user_shade,
    .field = WHITE, .field_border = faded_ink, .field_active = ink,
    .card = card, .card_border = ink, .card_text = ink, .card_hover = card_hover, .card_chosen = card_chosen,
    .start_agent = true, .button = chat_button,
};

static int block(const Office_UI *ui) {
    return BLOCK * ui->border;
}

/* A box with stepped corners. insets has the blocks that are missing at each side of the outer rows. */
static void draw_steps(const Office_UI *ui, Rectangle area, const int *insets, int count, Color color) {
    int size = block(ui), x = (int)area.x, y = (int)area.y, width = (int)area.width, bottom = y + (int)area.height;
    for (int i = 0; i < count; ++i) {
        int inset = insets[i] * size;
        DrawRectangle(x + inset, y + i * size, width - 2 * inset, size, color);
        DrawRectangle(x + inset, bottom - (i + 1) * size, width - 2 * inset, size, color);
    }
    DrawRectangle(x, y + count * size, width, bottom - y - 2 * count * size, color);
}

/* Paper with an outline of one block, a dark edge at the bottom right, and a shadow on the floor. */
static void draw_frame(const Office_UI *ui) {
    static const int outline[] = {4, 2, 1, 1}, inside[] = {3, 1, 1};
    enum { OUTLINE_ROWS = sizeof outline / sizeof outline[0], INSIDE_ROWS = sizeof inside / sizeof inside[0] };
    int size = block(ui);
    Rectangle area = bubble.area, shadow = area;
    shadow.y += size + ui->border;
    draw_steps(ui, shadow, outline, OUTLINE_ROWS, Fade(BLACK, SHADOW_ALPHA));
    draw_steps(ui, area, outline, OUTLINE_ROWS, ink);
    area = (Rectangle){area.x + size, area.y + size, area.width - 2 * size, area.height - 2 * size};
    draw_steps(ui, area, inside, INSIDE_ROWS, paper_shade);
    area.width -= size;
    area.height -= size;
    draw_steps(ui, area, inside, INSIDE_ROWS, paper);
}

/* One side of the tail is straight. The other side has steps toward the middle of the bubble. */
static void draw_tail(const Office_UI *ui, bool above) {
    int size = block(ui), corner = (TAIL_BLOCKS + 2) * size;
    int left = (int)bubble.area.x, right = left + (int)bubble.area.width;
    int tip = clamp_int((int)(bubble.anchor.x + bubble.anchor.width / 2), left + corner, right - corner);
    bool rightward = tip < (left + right) / 2;
    int edge = above ? (int)(bubble.area.y + bubble.area.height) - size : (int)bubble.area.y;
    for (int i = 0; i <= TAIL_BLOCKS; ++i) {
        int width = (TAIL_BLOCKS - i) * size, x = rightward ? tip : tip - width, y = above ? edge + i * size : edge - i * size;
        if (i) DrawRectangle(x - size, y, width + 2 * size, size, ink);
        DrawRectangle(x, y, width, size, paper);
        if (!i && above) DrawRectangle(x, y - size, width, size, paper);  // Open the dark edge too.
    }
}

/* Put the bubble above the employee, or below it if there is more space. Returns true for above. */
static bool place(const Office_UI *ui, int width, int height) {
    int tail = TAIL_BLOCKS * block(ui), bottom = ui->height - OFFICE_UI_MARGIN;
    int above = (int)bubble.anchor.y - tail - OFFICE_UI_MARGIN;
    int below = bottom - (int)(bubble.anchor.y + bubble.anchor.height) - tail;
    bool up = above >= height || above >= below;
    int y = up ? (int)bubble.anchor.y - tail - height : (int)(bubble.anchor.y + bubble.anchor.height) + tail;
    int x = (int)(bubble.anchor.x + bubble.anchor.width / 2) - width / 2;
    bubble.area = (Rectangle){clamp_int(x, OFFICE_UI_MARGIN, GetScreenWidth() - OFFICE_UI_MARGIN - width),
                              clamp_int(y, OFFICE_UI_MARGIN, bottom - height), width, height};
    return up;
}

static void update_bubble(Office_UI *ui, Office_View view, Agent_Namespaces *spaces, const Office_Sim *sim) {
    const Office_Worker *worker = office_sim_worker(sim, bubble.agent);
    if (worker == NULL || (!bubble.opening && ui_key_pressed(KEY_ESCAPE))) {
        office_bubble_open(spaces, bubble.folder, 0);
        return;
    }
    office_chat_begin(ui, spaces, &chat_style);

    int pad = OFFICE_UI_PAD + ui->border + block(ui), line = ui->editing.line_height;
    int width = min_int(PANEL_COLUMNS * ui->editing.cell_width, GetScreenWidth() - 2 * OFFICE_UI_MARGIN), inner = width - 2 * pad;
    int header = office_ui_button_height(ui) + 2 * GAP + ui->border, footer = office_chat_input_height(ui, inner);
    const char *notice_text = office_chat_notice();
    int notice = notice_text != NULL ? office_ui_wrapped_height(ui, notice_text, inner) + GAP : 0;
    int content = office_chat_history_height(ui, inner);

    // The history takes the space that is left at the employee. A long question can cover the employee.
    bubble.anchor = office_view_rectangle(view, office_worker_area(worker));
    bubble.anchor.y -= HEAD_ROOM * view.scale;
    bubble.anchor.height += HEAD_ROOM * view.scale;
    int fixed = 2 * pad + header + GAP + notice + footer, tail = TAIL_BLOCKS * block(ui);
    int above = (int)bubble.anchor.y - tail - OFFICE_UI_MARGIN;
    int below = ui->height - OFFICE_UI_MARGIN - (int)(bubble.anchor.y + bubble.anchor.height) - tail;
    int space = min_int(max_int(above, below), (int)(ui->height * PANEL_HEIGHT_PART)) - fixed;
    int minimum = min_int(HISTORY_ROWS_MIN * line, max_int(ui->height - 2 * OFFICE_UI_MARGIN - fixed, 0));
    int history = max_int(min_int(max_int(content, line), space), minimum);
    bool up = place(ui, width, fixed + history);
    draw_frame(ui);
    if (!CheckCollisionRecs(bubble.area, bubble.anchor)) draw_tail(ui, up);

    int x = (int)bubble.area.x + pad, y = (int)bubble.area.y + pad, right = x + inner;
    const Agent_Summary *agent = &worker->info;
    int close_width = office_ui_button_width(ui, CLOSE_LABEL), height = office_ui_button_height(ui);
    right -= close_width;
    bool close = button(ui, CLOSE_LABEL, (Rectangle){right, y, close_width, height}, !bubble.opening, control, ink);
    bool stop = false;
    if (agent->busy == AGENT_ACTIVE || agent->busy == AGENT_REDIRECTING) {
        int stop_width = office_ui_button_width(ui, STOP_LABEL);
        right -= stop_width + GAP;
        stop = button(ui, STOP_LABEL, (Rectangle){right, y, stop_width, height}, !bubble.opening, control, failure);
    }
    office_ui_text(ui, TextFormat("%s - %s", agent->name, office_agent_state(agent)), x, y + ui->border,
                   (right - GAP - x) / ui->editing.cell_width, soft_ink);
    for (int dash = x; dash < x + inner; dash += 2 * block(ui))
        DrawRectangle(dash, y + height + GAP, min_int(block(ui), x + inner - dash), ui->border, fold);
    y += header;
    if (notice) office_ui_draw_wrapped(ui, notice_text, x, y + history + GAP, inner, failure);
    office_chat_update(ui, spaces, agent, (Rectangle){x, y, inner, history},
                       (Rectangle){x, y + history + GAP + notice, inner, footer}, !bubble.opening);
    bubble.opening = false;
    // This can change the question, so it runs after the drawing.
    if (stop) office_chat_cancel_turn(ui, spaces);
    if (close) office_bubble_open(spaces, bubble.folder, 0);
}

void office_bubble_update(Office_UI *ui, Office_View view, Agent_Namespaces *spaces, const Office_Sim *sim) {
    if (bubble.agent == 0) return;
    Editor_Colors theme = ui->editing.colors;
    ui->editing.colors = (Editor_Colors){
        .text = ink, .muted = faded_ink, .disabled = fold, .caret = ink, .selection = user_fill, .selection_strong = user_shade,
    };
    update_bubble(ui, view, spaces, sim);
    ui->editing.colors = theme;
}
