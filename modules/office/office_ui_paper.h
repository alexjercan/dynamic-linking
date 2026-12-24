#ifndef OFFICE_UI_PAPER_H
#define OFFICE_UI_PAPER_H

#include "office_sim.h"
#include "office_ui.h"

/* The paper of the speech bubbles: ink on paper, with a tail that points at an employee. It belongs
 * to the room, so the themes of the computers do not change it. */
#define OFFICE_PAPER_COLOR ((Color){0xff, 0xfd, 0xf7, 255})
#define OFFICE_PAPER_SHADE ((Color){0xe7, 0xe0, 0xd0, 255})
#define OFFICE_PAPER_INK ((Color){0x1c, 0x19, 0x17, 255})

/* The size of one pixel of the paper art, and of the space for the tail. */
int office_paper_block(const Office_UI *ui);
int office_paper_tail(const Office_UI *ui);
/* The part of the screen that the tail points at: an employee with its hair and crown. */
Rectangle office_paper_anchor(Office_View view, const Office_Worker *worker);
/* An area above the anchor, or below it if there is more space. It stays inside the window. */
Rectangle office_paper_place(const Office_UI *ui, Rectangle anchor, int width, int height);
/* The tail is missing if the paper covers the anchor. */
void office_paper_draw(const Office_UI *ui, Rectangle area, Rectangle anchor, float alpha);

#endif
