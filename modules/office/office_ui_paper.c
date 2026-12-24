#include "office_ui_paper.h"

#define BLOCK 2       // In borders.
#define TAIL_BLOCKS 4
#define HEAD_ROOM 10  // For the hair and the crown above the area of an employee, in room pixels.
#define SHADOW_ALPHA 0.22f

static int max_int(int a, int b) { return a > b ? a : b; }
static int min_int(int a, int b) { return a < b ? a : b; }
static int clamp_int(int value, int low, int high) { return max_int(low, min_int(value, high)); }

int office_paper_block(const Office_UI *ui) {
    return BLOCK * ui->border;
}

int office_paper_tail(const Office_UI *ui) {
    return TAIL_BLOCKS * office_paper_block(ui);
}

Rectangle office_paper_anchor(Office_View view, const Office_Worker *worker) {
    Rectangle anchor = office_view_rectangle(view, office_worker_area(worker));
    anchor.y -= HEAD_ROOM * view.scale;
    anchor.height += HEAD_ROOM * view.scale;
    return anchor;
}

Rectangle office_paper_place(const Office_UI *ui, Rectangle anchor, int width, int height) {
    int tail = office_paper_tail(ui), bottom = ui->height - OFFICE_UI_MARGIN, foot = (int)(anchor.y + anchor.height);
    int above = (int)anchor.y - tail - OFFICE_UI_MARGIN, below = bottom - foot - tail;
    int y = above >= height || above >= below ? (int)anchor.y - tail - height : foot + tail;
    int x = (int)(anchor.x + anchor.width / 2) - width / 2;
    return (Rectangle){clamp_int(x, OFFICE_UI_MARGIN, GetScreenWidth() - OFFICE_UI_MARGIN - width),
                       clamp_int(y, OFFICE_UI_MARGIN, bottom - height), width, height};
}

/* A box with stepped corners. insets has the blocks that are missing at each side of the outer rows. */
static void draw_steps(const Office_UI *ui, Rectangle area, const int *insets, int count, Color color) {
    int size = office_paper_block(ui), x = (int)area.x, y = (int)area.y, width = (int)area.width, bottom = y + (int)area.height;
    for (int i = 0; i < count; ++i) {
        int inset = insets[i] * size;
        DrawRectangle(x + inset, y + i * size, width - 2 * inset, size, color);
        DrawRectangle(x + inset, bottom - (i + 1) * size, width - 2 * inset, size, color);
    }
    DrawRectangle(x, y + count * size, width, bottom - y - 2 * count * size, color);
}

/* One side of the tail is straight. The other side has steps toward the middle of the paper. */
static void draw_tail(const Office_UI *ui, Rectangle area, Rectangle anchor, float alpha) {
    Color paper = Fade(OFFICE_PAPER_COLOR, alpha), ink = Fade(OFFICE_PAPER_INK, alpha);
    int size = office_paper_block(ui), corner = (TAIL_BLOCKS + 2) * size;
    int left = (int)area.x, right = left + (int)area.width;
    int tip = clamp_int((int)(anchor.x + anchor.width / 2), left + corner, right - corner);
    bool rightward = tip < (left + right) / 2, above = area.y < anchor.y;
    int edge = above ? (int)(area.y + area.height) - size : (int)area.y;
    for (int i = 0; i <= TAIL_BLOCKS; ++i) {
        int width = (TAIL_BLOCKS - i) * size, x = rightward ? tip : tip - width, y = above ? edge + i * size : edge - i * size;
        if (i) DrawRectangle(x - size, y, width + 2 * size, size, ink);
        DrawRectangle(x, y, width, size, paper);
        if (!i && above) DrawRectangle(x, y - size, width, size, paper);  // Open the dark edge too.
    }
}

/* Paper with an outline of one block, a dark edge at the bottom right, and a shadow on the floor. */
void office_paper_draw(const Office_UI *ui, Rectangle area, Rectangle anchor, float alpha) {
    static const int outline[] = {4, 2, 1, 1}, inside[] = {3, 1, 1};
    enum { OUTLINE_ROWS = sizeof outline / sizeof outline[0], INSIDE_ROWS = sizeof inside / sizeof inside[0] };
    int size = office_paper_block(ui);
    Rectangle inner = {area.x + size, area.y + size, area.width - 2 * size, area.height - 2 * size}, shadow = area;
    shadow.y += size + ui->border;
    draw_steps(ui, shadow, outline, OUTLINE_ROWS, Fade(BLACK, SHADOW_ALPHA * alpha));
    draw_steps(ui, area, outline, OUTLINE_ROWS, Fade(OFFICE_PAPER_INK, alpha));
    draw_steps(ui, inner, inside, INSIDE_ROWS, Fade(OFFICE_PAPER_SHADE, alpha));
    inner.width -= size;
    inner.height -= size;
    draw_steps(ui, inner, inside, INSIDE_ROWS, Fade(OFFICE_PAPER_COLOR, alpha));
    if (!CheckCollisionRecs(area, anchor)) draw_tail(ui, area, anchor, alpha);
}
