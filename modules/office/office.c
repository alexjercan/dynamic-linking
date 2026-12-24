#define _POSIX_C_SOURCE 200809L

#include "../../src/module.h"
#include "../../src/ui.h"
#include "office_map.h"

#include <math.h>
#include <stdlib.h>

#define OFFICE_ASSETS "assets/office/"
#define OFFICE_STATE_VERSION 1u

#define EMPLOYEE_COUNT 8
#define EMPLOYEE_FRAMES 4
#define EMPLOYEE_POSES 13
#define TYPE_FRAME_RATE 6
#define PROP_FRAME_RATE 3
/* A seated employee moves up to reach the keyboard. The chair back covers the legs. */
#define SEATED_RISE 10
#define CHAIR_RISE 2
#define ERROR_TEXT_SIZE 20
#define HIGHLIGHT_ALPHA 0.8f

typedef enum {
    TEXTURE_ROOM,
    TEXTURE_RUG_WORK,
    TEXTURE_RUG_LOUNGE,
    TEXTURE_LIGHT,
    TEXTURE_CHAIR,
    TEXTURE_DESK_NUMBERS,
    TEXTURE_PROPS,
    TEXTURE_EMPLOYEES = TEXTURE_PROPS + OFFICE_PROP_KIND_COUNT,
    TEXTURE_COUNT = TEXTURE_EMPLOYEES + EMPLOYEE_COUNT,
} Texture_Id;

/* Frames of the room tile sheet. */
typedef enum {
    ROOM_FLOOR,
    ROOM_FLOOR_ALTERNATE,
    ROOM_WALL_TOP,
    ROOM_WALL_BOTTOM,
    ROOM_TILE_COUNT,
} Room_Tile;

/* Rows of an employee sheet. A directional pose has one row per Office_Direction. */
typedef enum {
    POSE_WALK = 0,
    POSE_IDLE = POSE_WALK + OFFICE_DIRECTION_COUNT,
    POSE_TALK = POSE_IDLE + OFFICE_DIRECTION_COUNT,
    POSE_TYPE = POSE_TALK + OFFICE_DIRECTION_COUNT,
} Employee_Pose;

_Static_assert(POSE_TYPE + 1 == EMPLOYEE_POSES, "The employee sheet rows changed");

typedef struct {
    const char *path;
    int width, height;  // Size of one frame.
    int frames;         // Frames from left to right.
} Sheet;

#define EMPLOYEE_SHEET(NUMBER) \
    {OFFICE_ASSETS "employee_" #NUMBER ".png", OFFICE_TILE_SIZE, \
     OFFICE_TILE_SIZE * EMPLOYEE_POSES, EMPLOYEE_FRAMES}

static const Sheet sheets[TEXTURE_COUNT] = {
    [TEXTURE_ROOM] = {OFFICE_ASSETS "room.png", 32, 32, ROOM_TILE_COUNT},
    [TEXTURE_RUG_WORK] = {OFFICE_ASSETS "rug_work.png", 32, 96, 3},
    [TEXTURE_RUG_LOUNGE] = {OFFICE_ASSETS "rug_lounge.png", 32, 96, 3},
    [TEXTURE_LIGHT] = {OFFICE_ASSETS "light.png", 96, 96, 1},
    [TEXTURE_CHAIR] = {OFFICE_ASSETS "chair.png", 32, 32, 1},
    [TEXTURE_DESK_NUMBERS] = {OFFICE_ASSETS "desk_numbers.png", 16, 16, OFFICE_DESK_COUNT},
    [TEXTURE_PROPS + OFFICE_DESK] = {OFFICE_ASSETS "desk.png", 96, 64, 3},
    [TEXTURE_PROPS + OFFICE_WHITEBOARD] = {OFFICE_ASSETS "whiteboard.png", 128, 64, 1},
    [TEXTURE_PROPS + OFFICE_SERVER_RACK] = {OFFICE_ASSETS "server_rack.png", 64, 64, 4},
    [TEXTURE_PROPS + OFFICE_PRINTER] = {OFFICE_ASSETS "printer.png", 64, 64, 3},
    [TEXTURE_PROPS + OFFICE_WATER_DISPENSER] = {OFFICE_ASSETS "water_dispenser.png", 32, 64, 2},
    [TEXTURE_PROPS + OFFICE_DOOR] = {OFFICE_ASSETS "door.png", 64, 64, 1},
    [TEXTURE_PROPS + OFFICE_SOFA] = {OFFICE_ASSETS "sofa.png", 96, 64, 1},
    [TEXTURE_PROPS + OFFICE_COFFEE_TABLE] = {OFFICE_ASSETS "coffee_table.png", 64, 32, 1},
    [TEXTURE_PROPS + OFFICE_PLANT] = {OFFICE_ASSETS "plant.png", 32, 64, 1},
    [TEXTURE_PROPS + OFFICE_LAMP] = {OFFICE_ASSETS "lamp.png", 32, 64, 1},
    [TEXTURE_PROPS + OFFICE_WINDOW] = {OFFICE_ASSETS "window.png", 64, 64, 1},
    [TEXTURE_PROPS + OFFICE_CLOCK] = {OFFICE_ASSETS "clock.png", 32, 32, 1},
    [TEXTURE_EMPLOYEES] = EMPLOYEE_SHEET(1), EMPLOYEE_SHEET(2), EMPLOYEE_SHEET(3),
    EMPLOYEE_SHEET(4), EMPLOYEE_SHEET(5), EMPLOYEE_SHEET(6), EMPLOYEE_SHEET(7), EMPLOYEE_SHEET(8),
};

/* This state moves to the next module generation. Textures do not, so a reload reads new art. */
typedef struct {
    double elapsed;
} Office_State;

static Office_State *state;
static Texture2D textures[TEXTURE_COUNT];
static bool tried_textures;
static const char *failed_asset;

static void unload_textures(void) {
    for (size_t i = 0; i < TEXTURE_COUNT; ++i) {
        if (textures[i].id != 0) UnloadTexture(textures[i]);
        textures[i] = (Texture2D){0};
    }
}

__attribute__((destructor)) static void unload(void) {
    unload_textures();
    free(state);
    state = NULL;
}

static void load_textures(void) {
    tried_textures = true;
    for (size_t i = 0; i < TEXTURE_COUNT; ++i) {
        const Sheet *sheet = &sheets[i];
        textures[i] = LoadTexture(sheet->path);
        if (textures[i].id == 0 || textures[i].width != sheet->width * sheet->frames ||
            textures[i].height != sheet->height) {
            TraceLog(LOG_ERROR, "OFFICE: Missing image or wrong size: %s", sheet->path);
            failed_asset = sheet->path;
            unload_textures();
            return;
        }
        SetTextureFilter(textures[i], TEXTURE_FILTER_POINT);
    }
    TraceLog(LOG_INFO, "OFFICE: Loaded %d images", TEXTURE_COUNT);
}

/* Draw part of a texture at a position in room pixels. */
static void draw_part(Office_View view, Texture_Id id, Rectangle source, int x, int y) {
    Rectangle target = {view.x + x * view.scale, view.y + y * view.scale,
                        source.width * view.scale, source.height * view.scale};
    DrawTexturePro(textures[id], source, target, (Vector2){0}, 0, WHITE);
}

static void draw_frame(Office_View view, Texture_Id id, int frame, int x, int y) {
    const Sheet *sheet = &sheets[id];
    draw_part(view, id, (Rectangle){frame * sheet->width, 0, sheet->width, sheet->height}, x, y);
}

static int rug_slice(int offset, int length) {
    return offset == 0 ? 0 : offset == length - 1 ? 2 : 1;
}

static void draw_rug(Office_View view, Texture_Id id, Office_Area area) {
    for (int y = 0; y < area.height; ++y) {
        for (int x = 0; x < area.width; ++x) {
            Rectangle source = {rug_slice(x, area.width) * OFFICE_TILE_SIZE,
                                rug_slice(y, area.height) * OFFICE_TILE_SIZE,
                                OFFICE_TILE_SIZE, OFFICE_TILE_SIZE};
            draw_part(view, id, source, (area.x + x) * OFFICE_TILE_SIZE,
                      (area.y + y) * OFFICE_TILE_SIZE);
        }
    }
}

static void draw_ground(Office_View view) {
    static const Office_Area work_rugs[] = {{0, 4, 20, 4}, {0, 9, 20, 4}};
    static const Office_Area lounge_rug = {23, 8, 6, 5};
    for (int y = 0; y < OFFICE_ROWS; ++y) {
        for (int x = 0; x < OFFICE_COLUMNS; ++x) {
            Room_Tile tile = y + 1 < OFFICE_WALL_ROWS ? ROOM_WALL_TOP :
                             y < OFFICE_WALL_ROWS ? ROOM_WALL_BOTTOM :
                             (x + y) % 2 ? ROOM_FLOOR_ALTERNATE : ROOM_FLOOR;
            draw_frame(view, TEXTURE_ROOM, tile, x * OFFICE_TILE_SIZE, y * OFFICE_TILE_SIZE);
        }
    }
    for (size_t i = 0; i < sizeof work_rugs / sizeof work_rugs[0]; ++i) {
        draw_rug(view, TEXTURE_RUG_WORK, work_rugs[i]);
    }
    draw_rug(view, TEXTURE_RUG_LOUNGE, lounge_rug);
}

static void draw_employee(Office_View view, int employee, int row, int frame, int x, int y) {
    Rectangle source = {frame * OFFICE_TILE_SIZE, row * OFFICE_TILE_SIZE,
                        OFFICE_TILE_SIZE, OFFICE_TILE_SIZE};
    draw_part(view, TEXTURE_EMPLOYEES + employee, source, x, y);
}

static int animation_frame(int rate, int offset, int frames) {
    return (int)fmod(floor(state->elapsed * rate) + offset, frames);
}

static int prop_frame(const Office_Prop *prop) {
    switch (prop->kind) {
    case OFFICE_DESK:
        // Frame 0 is a dark monitor. The preview employees are all at work.
        return 1 + animation_frame(PROP_FRAME_RATE, prop->number,
                                   sheets[TEXTURE_PROPS + OFFICE_DESK].frames - 1);
    case OFFICE_SERVER_RACK:
    case OFFICE_WATER_DISPENSER:
        return animation_frame(PROP_FRAME_RATE, 0, sheets[TEXTURE_PROPS + prop->kind].frames);
    default:
        return 0;
    }
}

static void draw_desk_details(Office_View view, const Office_Prop *prop) {
    int index = prop->number - 1;
    size_t count;
    Office_Tile seat = office_map_spots(OFFICE_ZONE_DESKS, &count)[index].tile;
    int x = seat.x * OFFICE_TILE_SIZE, y = seat.y * OFFICE_TILE_SIZE;
    draw_frame(view, TEXTURE_DESK_NUMBERS, index, prop->base.x * OFFICE_TILE_SIZE + 10,
               prop->base.y * OFFICE_TILE_SIZE + 9);
    // Show the full cast until agents drive the employees.
    draw_employee(view, index, POSE_TYPE, animation_frame(TYPE_FRAME_RATE, index, EMPLOYEE_FRAMES),
                  x, y - SEATED_RISE);
    draw_frame(view, TEXTURE_CHAIR, 0, x, y - CHAIR_RISE);
}

static void draw_props(Office_View view) {
    size_t count;
    const Office_Prop *props = office_map_props(&count);
    for (size_t i = 0; i < count; ++i) {
        if (props[i].kind != OFFICE_LAMP) continue;
        // Center the pool of light on the foot of the lamp.
        const Sheet *light = &sheets[TEXTURE_LIGHT];
        draw_frame(view, TEXTURE_LIGHT, 0,
                   props[i].base.x * OFFICE_TILE_SIZE + (OFFICE_TILE_SIZE - light->width) / 2,
                   props[i].base.y * OFFICE_TILE_SIZE + (OFFICE_TILE_SIZE - light->height) / 2);
    }
    for (size_t i = 0; i < count; ++i) {
        draw_frame(view, TEXTURE_PROPS + props[i].kind, prop_frame(&props[i]),
                   props[i].sprite.x * OFFICE_TILE_SIZE, props[i].sprite.y * OFFICE_TILE_SIZE);
        if (props[i].kind == OFFICE_DESK) draw_desk_details(view, &props[i]);
    }
}

static void handle_mouse(Office_View view) {
    Vector2 mouse = GetMousePosition();
    const Office_Prop *prop = office_view_prop(view, mouse);
    if (prop != NULL) {
        DrawRectangleLinesEx(office_view_area(view, prop->sprite), view.scale,
                             Fade(clanker_gruber.accent, HIGHLIGHT_ALPHA));
    }
    Office_Tile tile;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && office_view_tile(view, mouse, &tile)) {
        TraceLog(LOG_INFO, "OFFICE: Clicked tile %d,%d: %s %d", tile.x, tile.y,
                 prop != NULL ? office_prop_name(prop->kind) : "Floor",
                 prop != NULL ? prop->number : 0);
    }
}

static void update(float delta_seconds) {
    if (!tried_textures) load_textures();
    if (failed_asset != NULL) {
        DrawText(TextFormat("Office could not load %s", failed_asset), ERROR_TEXT_SIZE,
                 ERROR_TEXT_SIZE, ERROR_TEXT_SIZE, clanker_gruber.accent);
        return;
    }
    if (state == NULL) {
        state = calloc(1, sizeof *state);
        if (state == NULL) {
            TraceLog(LOG_FATAL, "OFFICE: Could not allocate the office state");
            return;
        }
    }
    state->elapsed += delta_seconds;
    Office_View view = office_view_fit(GetScreenWidth(), GetScreenHeight());
    draw_ground(view);
    draw_props(view);
    handle_mouse(view);
}

static void *reload_state(uint32_t *version) {
    *version = OFFICE_STATE_VERSION;
    return state;
}

static bool adopt_state(void *live, uint32_t version) {
    if (version != OFFICE_STATE_VERSION) return false;
    state = live;
    TraceLog(LOG_INFO, "OFFICE: Kept the office state at %.2f seconds", state->elapsed);
    return true;
}

static void release_state(void) {
    state = NULL;
}

const struct ClankerModule *clanker_module(void) {
    static const struct ClankerModule module = {
        .abi = CLANKER_ABI,
        .update = update,
        .reload_state = reload_state,
        .adopt_state = adopt_state,
        .release_state = release_state,
    };
    return &module;
}
