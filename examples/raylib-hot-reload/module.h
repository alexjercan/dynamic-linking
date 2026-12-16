#ifndef HOT_RELOAD_MODULE_H
#define HOT_RELOAD_MODULE_H

/* Called once per frame between BeginDrawing() and EndDrawing(). */
typedef void (*AppUpdate)(void);
void app_update(void);

#endif
