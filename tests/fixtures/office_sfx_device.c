/* Load the files through raylib and play one. The working folder has the assets. */
#include "office_sfx.h"

int main(void) {
    office_sfx_set_enabled(true);
    bool played = office_sfx_play(OFFICE_SFX_ui_click);
    office_sfx_unload();
    return played ? 0 : 1;
}
