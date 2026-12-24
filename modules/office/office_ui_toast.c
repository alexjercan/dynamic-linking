#include "office_ui_toast.h"

#include "office_ui_paper.h"

#define COLUMNS 32
#define ROWS 2

/* Of the last frame. A higher desk is in front. */
static struct {
    uint32_t agent;
    Rectangle area;
} shown[OFFICE_DESK_COUNT];

uint32_t office_toast_at(Vector2 point) {
    for (size_t i = OFFICE_DESK_COUNT; i-- > 0;)
        if (shown[i].agent != 0 && CheckCollisionPointRec(point, shown[i].area)) return shown[i].agent;
    return 0;
}

Rectangle office_toast_area(size_t index) {
    return shown[index].area;
}

void office_toast_draw(Office_UI *ui, Office_View view, const Office_Sim *sim) {
    int cell = ui->editing.cell_width, block = office_paper_block(ui);
    int side = OFFICE_UI_PAD + block, pad = OFFICE_UI_PAD / 2 + block;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &sim->workers[i];
        const char *text = worker->toast.text;
        float alpha = office_worker_toast_alpha(worker);
        Rectangle last = shown[i].agent == worker->info.id ? shown[i].area : (Rectangle){0};
        shown[i].agent = alpha > 0 ? worker->info.id : 0;
        shown[i].area = (Rectangle){0};
        if (alpha <= 0) continue;
        int columns = office_ui_columns(text);
        int width = (columns < COLUMNS ? columns : COLUMNS) * cell;
        int height = office_ui_cut_height(ui, text, width, ROWS);
        Rectangle anchor = office_paper_anchor(view, worker);
        Rectangle area = office_paper_place(ui, anchor, width + 2 * side, height + 2 * pad);
        // The employee can walk away, but the popup must not leave the mouse of the user.
        if (worker->toast.held && last.width == area.width && last.height == area.height &&
            (last.x != area.x || last.y != area.y)) {
            area = last;
            anchor = last;  // Without a tail, because nobody stands there.
        }
        office_paper_draw(ui, area, anchor, alpha);
        office_ui_draw_cut(ui, text, (int)area.x + side, (int)area.y + pad, width, ROWS, Fade(OFFICE_PAPER_INK, alpha));
        shown[i].area = area;
    }
}
