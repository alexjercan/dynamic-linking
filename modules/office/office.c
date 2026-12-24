#define _POSIX_C_SOURCE 200809L

#include "office.h"
#include "../../src/ui.h"
#include "../agent/state_writer.h"
#include "office_cues.h"
#include "office_map.h"
#include "office_recent.h"
#include "office_sfx.h"
#include "office_sim.h"
#include "office_light.h"
#include "office_theme.h"
#include "office_tooltip.h"
#include "office_ui_bubble.h"
#include "office_ui_clock.h"
#include "office_ui_coffee.h"
#include "office_ui_folder.h"
#include "office_ui_monitor.h"
#include "office_ui_props.h"
#include "office_ui_toast.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <rlgl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define OFFICE_ASSETS "assets/office/"
#define OFFICE_RESOURCES "."
/* The folder where the agents of this office work. */
#define OFFICE_FOLDER_VARIABLE "CLANKER_OFFICE_FOLDER"
/* Bump when Office_State or Office_Sim changes. The state also holds the agent manager. */
#define OFFICE_LAYOUT_VERSION 9u
#define OFFICE_LAYOUT_LIMIT 1000u
#define OFFICE_STATE_VERSION (AGENT_MANAGER_STATE_VERSION * OFFICE_LAYOUT_LIMIT + OFFICE_LAYOUT_VERSION)
#define EVENT_BATCH 16

#define EMPLOYEE_COUNT 8
#define EMPLOYEE_FRAMES 4
#define EMPLOYEE_POSES 13
#define TYPE_FRAME_RATE 6
#define PROP_FRAME_RATE 3
#define WALK_FRAME_RATE 8
#define IDLE_FRAME_RATE 2
#define TALK_FRAME_RATE 5
#define SPEECH_FRAME_RATE 3
#define HOURGLASS_FRAME_RATE 2
/* The chair back covers the legs of a seated employee. */
#define CHAIR_RISE 2
/* The plate with the name of the agent, on top of its monitor. */
#define PLATE_COLUMNS 16
#define AWAY_PLATE_COLUMNS 24
#define PLATE_PAD 4
#define PLATE_DROP 6
#define ERROR_TEXT_SIZE 20
#define FONT_ERROR "Office could not load " CLANKER_FONT_PATH
#define MISSING_ERROR "This folder does not exist."
#define FOLDER_ERROR "Office could not open its folder. See the terminal."
#define HIGHLIGHT_ALPHA 0.8f
#define LINE_ALPHA 0.9f
#define LINE_WIDTH 2
/* Position of overhead art above the image of an employee, in room pixels. */
#define BADGE_RISE 24
#define BADGE_PULSE_RATE 5.0
#define BADGE_PULSE 2.0
/* Position of the box of a new or fired employee, from the image of the employee, in room pixels. */
#define BOX_DESK_RISE 48
#define BOX_CARRY_RISE 3
#define BOX_BEHIND_RISE 12  // The body hides a lower box.
#define BOX_SIDE 7
/* The clock, in room pixels. The hands turn around the center of its sheet. */
#define CLOCK_CENTER_X 15
#define CLOCK_CENTER_Y 16
#define CLOCK_RADIUS 10
#define HOUR_HAND 5
#define MINUTE_HAND 8
#define HOUR_COLOR ((Color){52, 54, 72, 255})
#define MINUTE_COLOR ((Color){208, 72, 72, 255})

typedef enum {
    TEXTURE_ROOM,
    TEXTURE_RUG_WORK,
    TEXTURE_RUG_LOUNGE,
    TEXTURE_LIGHT,
    TEXTURE_GLOW_LAMP,
    TEXTURE_GLOW_SCREEN,
    TEXTURE_GLOW_RACK,
    TEXTURE_CHAIR,
    TEXTURE_DESK_NUMBERS,
    TEXTURE_BADGES,
    TEXTURE_BOX,
    TEXTURE_TOOL_ICONS,
    TEXTURE_FILE_ICONS,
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

/* Frames of the lamp sheet. */
typedef enum { LAMP_OFF, LAMP_ON, LAMP_FRAME_COUNT } Lamp_Frame;

/* Frames of the badge sheet. */
typedef enum {
    BADGE_QUESTION,
    BADGE_ERROR,
    BADGE_SPEECH,
    BADGE_SPEECH_COUNT = 3,
    BADGE_HOURGLASS = BADGE_SPEECH + BADGE_SPEECH_COUNT,
    BADGE_HOURGLASS_COUNT = 4,
    BADGE_COUNT = BADGE_HOURGLASS + BADGE_HOURGLASS_COUNT,
    BADGE_NONE = BADGE_COUNT,
} Badge;

/* Rows of an employee sheet. A directional pose has one row per Office_Direction. */
typedef enum {
    POSE_WALK = 0,
    POSE_IDLE = POSE_WALK + OFFICE_DIRECTION_COUNT,
    POSE_TALK = POSE_IDLE + OFFICE_DIRECTION_COUNT,
    POSE_TYPE = POSE_TALK + OFFICE_DIRECTION_COUNT,
} Employee_Pose;

_Static_assert(EMPLOYEE_COUNT == AGENT_OFFICE_AVATARS, "Each avatar needs an employee sheet");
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
    [TEXTURE_GLOW_LAMP] = {OFFICE_ASSETS "glow_lamp.png", 300, 260, 1},
    [TEXTURE_GLOW_SCREEN] = {OFFICE_ASSETS "glow_screen.png", 112, 84, 1},
    [TEXTURE_GLOW_RACK] = {OFFICE_ASSETS "glow_rack.png", 90, 80, 1},
    [TEXTURE_CHAIR] = {OFFICE_ASSETS "chair.png", 32, 32, 1},
    [TEXTURE_DESK_NUMBERS] = {OFFICE_ASSETS "desk_numbers.png", 16, 16, OFFICE_DESK_COUNT},
    [TEXTURE_BADGES] = {OFFICE_ASSETS "badges.png", 32, 32, BADGE_COUNT},
    [TEXTURE_BOX] = {OFFICE_ASSETS "box.png", 32, 32, 1},
    [TEXTURE_TOOL_ICONS] = {OFFICE_ASSETS "tool_icons.png", OFFICE_ICON_SIZE, OFFICE_ICON_SIZE, OFFICE_ICON_COUNT},
    [TEXTURE_FILE_ICONS] = {OFFICE_ASSETS "file_icons.png", OFFICE_ICON_SIZE, OFFICE_ICON_SIZE, OFFICE_FILE_KIND_COUNT},
    [TEXTURE_PROPS + OFFICE_DESK] = {OFFICE_ASSETS "desk.png", 96, 64, 3},
    [TEXTURE_PROPS + OFFICE_WHITEBOARD] = {OFFICE_ASSETS "whiteboard.png", 128, 64, 1},
    [TEXTURE_PROPS + OFFICE_SERVER_RACK] = {OFFICE_ASSETS "server_rack.png", 64, 64, 4},
    [TEXTURE_PROPS + OFFICE_PRINTER] = {OFFICE_ASSETS "printer.png", 64, 64, 3},
    [TEXTURE_PROPS + OFFICE_WATER_DISPENSER] = {OFFICE_ASSETS "water_dispenser.png", 32, 64, 2},
    [TEXTURE_PROPS + OFFICE_DOOR] = {OFFICE_ASSETS "door.png", 64, 64, 1},
    [TEXTURE_PROPS + OFFICE_SOFA] = {OFFICE_ASSETS "sofa.png", 96, 64, 1},
    [TEXTURE_PROPS + OFFICE_COFFEE_TABLE] = {OFFICE_ASSETS "coffee_table.png", 64, 32, 1},
    [TEXTURE_PROPS + OFFICE_PLANT] = {OFFICE_ASSETS "plant.png", 32, 64, 1},
    [TEXTURE_PROPS + OFFICE_LAMP] = {OFFICE_ASSETS "lamp.png", 32, 64, LAMP_FRAME_COUNT},
    [TEXTURE_PROPS + OFFICE_WINDOW] = {OFFICE_ASSETS "window.png", 64, 64, OFFICE_LOOK_COUNT},
    [TEXTURE_PROPS + OFFICE_CLOCK] = {OFFICE_ASSETS "clock.png", 32, 32, 1},
    [TEXTURE_EMPLOYEES] = EMPLOYEE_SHEET(1), EMPLOYEE_SHEET(2), EMPLOYEE_SHEET(3),
    EMPLOYEE_SHEET(4), EMPLOYEE_SHEET(5), EMPLOYEE_SHEET(6), EMPLOYEE_SHEET(7), EMPLOYEE_SHEET(8),
};

/* This state moves to the next module generation. Textures do not, so a reload reads new art. */
typedef struct {
    double elapsed;
    Agent_Namespaces *spaces;
    Office_Sim sim;
    uint32_t bubble_agent;  // The open chat bubble. Valid only during a reload.
} Office_State;

static Office_State *state;
static const char *office_error;
// The loader has its own title, and draws its status bar below the room. A standalone program has only the Office.
static bool standalone;
static Office_Tooltip tooltip;  // Of this frame.
static Texture2D textures[TEXTURE_COUNT];
static int clock_time;       // Of this frame, in seconds after midnight.
static Office_Light light;   // Of this frame.
/* The light of the whole room at 1x. Drawn again only when what it shows changes. */
static struct {
    RenderTexture2D target;
    bool drawn;
    Color tint;
    unsigned char lamps;
    unsigned screens;  // One bit for each desk.
} layer;
static bool tried_textures;
static const char *failed_asset;
static bool tried_themes, restored_settings, previewed_settings;
static const char *theme_error;
static Rectangle nameplates[OFFICE_DESK_COUNT];  // Of the last frame, for tests. Empty for a free desk.

static void unload_textures(void) {
    for (size_t i = 0; i < TEXTURE_COUNT; ++i) {
        if (textures[i].id != 0) UnloadTexture(textures[i]);
        textures[i] = (Texture2D){0};
    }
    if (layer.target.id != 0) UnloadRenderTexture(layer.target);
    layer.target = (RenderTexture2D){0};
    layer.drawn = false;
}

/* Save the unsent text, close all windows, and stop the agents. */
static void close_office(void) {
    // After a reload, the next generation has the state and the saved text.
    if (state != NULL) {
        office_bubble_save(state->spaces);
        office_monitor_save(state->spaces);
    }
    office_bubble_unload();
    office_monitor_close();
    office_folder_close();
    office_clock_close();
    office_props_unload();
    if (state == NULL) return;
    agent_namespaces_destroy(state->spaces);
    free(state);
    state = NULL;
}

/* A standalone program calls this before the window closes. After that, there is nothing left to unload. */
__attribute__((destructor)) void clanker_office_shutdown(void) {
    unload_textures();
    office_ui_unload();
    office_sfx_unload();
    chat_input_release();
    bool open = state != NULL;
    close_office();
    if (open) state_writer_stop();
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
    layer.target = LoadRenderTexture(OFFICE_WIDTH, OFFICE_HEIGHT);
    if (layer.target.id == 0) {
        TraceLog(LOG_ERROR, "OFFICE: Could not create the light layer");
        failed_asset = "the light layer";
        unload_textures();
        return;
    }
    TraceLog(LOG_INFO, "OFFICE: Loaded %d images", TEXTURE_COUNT);
}

/* Draw part of a texture at a position in room pixels. */
static void draw_part(Office_View view, Texture_Id id, Rectangle source, int x, int y, Color tint) {
    Rectangle target = office_view_rectangle(view, (Rectangle){x, y, source.width, source.height});
    DrawTexturePro(textures[id], source, target, (Vector2){0}, 0, tint);
}

static void draw_tinted(Office_View view, Texture_Id id, int frame, int x, int y, Color tint) {
    const Sheet *sheet = &sheets[id];
    draw_part(view, id, (Rectangle){frame * sheet->width, 0, sheet->width, sheet->height}, x, y, tint);
}

static void draw_frame(Office_View view, Texture_Id id, int frame, int x, int y) {
    draw_tinted(view, id, frame, x, y, WHITE);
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
                      (area.y + y) * OFFICE_TILE_SIZE, WHITE);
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

static int animation_frame(int rate, int offset, int frames) {
    return (int)fmod(floor(state->elapsed * rate) + offset, frames);
}

static bool anyone_uses(Office_Place place) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &state->sim.workers[i];
        if (worker->info.id && !worker->info.away && worker->arrived && worker->place == place) return true;
    }
    return false;
}

static bool any_background_job(void) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
        if (state->sim.workers[i].info.background_active) return true;
    return false;
}

static int prop_frame(const Office_Prop *prop) {
    int frames = sheets[TEXTURE_PROPS + prop->kind].frames;
    switch (prop->kind) {
    case OFFICE_DESK:
        // Frame 0 is a dark monitor. The others show code.
        return office_worker_seated(&state->sim.workers[prop->number - 1])
                   ? 1 + animation_frame(PROP_FRAME_RATE, prop->number, frames - 1) : 0;
    case OFFICE_SERVER_RACK:
        return any_background_job() || anyone_uses(OFFICE_AT_SERVER_RACK) ? animation_frame(PROP_FRAME_RATE, 0, frames) : 0;
    case OFFICE_PRINTER:
        // Frame 0 is idle. The others feed a page.
        return anyone_uses(OFFICE_AT_PRINTER) ? 1 + animation_frame(PROP_FRAME_RATE, 0, frames - 1) : 0;
    case OFFICE_WATER_DISPENSER:
        return animation_frame(PROP_FRAME_RATE, 0, frames);
    default:
        return 0;
    }
}

/* Room text has the size of the window text, so that it stays readable at each scale. */
static void draw_nameplate(const Office_UI *ui, Office_View view, const Office_Prop *desk) {
    const Agent_Summary *agent = &state->sim.workers[desk->number - 1].info;
    const char *name = agent->away ? TextFormat("%s: Away", agent->name) : agent->name;
    Rectangle area = office_view_area(view, desk->sprite), *plate = &nameplates[desk->number - 1];
    int columns = office_ui_columns(name), pad = PLATE_PAD + ui->border;
    const char *reason = agent->away ? agent_away_reason(agent) : "";
    const char *back = agent->away ? office_agent_return(agent) : "";
    if (agent->away) {
        int detail = office_ui_columns(reason), reset = office_ui_columns(back);
        if (detail > columns) columns = detail;
        if (reset > columns) columns = reset;
    }
    int limit = agent->away ? AWAY_PLATE_COLUMNS : PLATE_COLUMNS;
    if (columns > limit) columns = limit;
    plate->width = columns * ui->editing.cell_width + 2 * pad;
    plate->height = (agent->away ? 3 : 1) * ui->editing.line_height + 2 * ui->border;
    plate->x = (int)(area.x + (area.width - plate->width) / 2);
    plate->y = area.y + PLATE_DROP * view.scale - plate->height;
    office_ui_panel(ui, *plate, office_theme()->border);
    int x = (int)plate->x + pad, y = (int)plate->y + ui->border;
    office_ui_text(ui, name, x, y, columns, agent->away ? office_theme()->heading : office_theme()->text);
    if (agent->away) {
        office_ui_text(ui, reason, x, y + ui->editing.line_height, columns, office_theme()->text);
        office_ui_text(ui, back, x, y + 2 * ui->editing.line_height, columns, office_theme()->muted);
    }
}

/* After the light, so that the names are easy to read at night. */
static void draw_nameplates(const Office_UI *ui, Office_View view) {
    size_t count;
    const Office_Prop *props = office_map_props(&count);
    for (size_t i = 0; i < count; ++i) {
        if (props[i].kind != OFFICE_DESK) continue;
        nameplates[props[i].number - 1] = (Rectangle){0};
        if (state->sim.workers[props[i].number - 1].info.id) draw_nameplate(ui, view, &props[i]);
    }
}

/* Whole room pixels, like the art. */
static void draw_hand(Office_View view, int x, int y, float angle, int length, Color color) {
    for (int i = 0; i <= length; ++i)
        DrawRectangleRec(office_view_rectangle(view, (Rectangle){
            x + lroundf(i * sinf(angle * DEG2RAD)), y - lroundf(i * cosf(angle * DEG2RAD)), 1, 1}), color);
}

static void draw_prop(Office_View view, const Office_Prop *prop) {
    Texture_Id id = TEXTURE_PROPS + prop->kind;
    int x = prop->sprite.x * OFFICE_TILE_SIZE, y = prop->sprite.y * OFFICE_TILE_SIZE;
    switch (prop->kind) {
    case OFFICE_WINDOW:
        draw_frame(view, id, light.from, x, y);
        draw_tinted(view, id, light.to, x, y, Fade(WHITE, light.fade));
        break;
    case OFFICE_LAMP:
        draw_frame(view, id, LAMP_OFF, x, y);
        draw_tinted(view, id, LAMP_ON, x, y, (Color){255, 255, 255, light.lamps});
        break;
    case OFFICE_CLOCK:
        draw_frame(view, id, 0, x, y);
        draw_hand(view, x + CLOCK_CENTER_X, y + CLOCK_CENTER_Y, office_light_minute_angle(clock_time), MINUTE_HAND, MINUTE_COLOR);
        draw_hand(view, x + CLOCK_CENTER_X, y + CLOCK_CENTER_Y, office_light_hour_angle(clock_time), HOUR_HAND, HOUR_COLOR);
        break;
    case OFFICE_DESK:
        draw_frame(view, id, prop_frame(prop), x, y);
        draw_frame(view, TEXTURE_DESK_NUMBERS, prop->number - 1, prop->base.x * OFFICE_TILE_SIZE + 10,
                   prop->base.y * OFFICE_TILE_SIZE + 9);
        break;
    default: draw_frame(view, id, prop_frame(prop), x, y);
    }
}

static void draw_chair(Office_View view, size_t desk) {
    size_t count;
    Office_Tile seat = office_map_spots(OFFICE_ZONE_DESKS, &count)[desk].tile;
    draw_frame(view, TEXTURE_CHAIR, 0, seat.x * OFFICE_TILE_SIZE, seat.y * OFFICE_TILE_SIZE - CHAIR_RISE);
}

static void draw_employee(Office_View view, const Office_Worker *worker, int row, int frame, Color tint) {
    Rectangle source = {frame * OFFICE_TILE_SIZE, row * OFFICE_TILE_SIZE, OFFICE_TILE_SIZE, OFFICE_TILE_SIZE};
    Rectangle area = office_worker_area(worker);
    draw_part(view, TEXTURE_EMPLOYEES + worker->info.avatar - 1, source, area.x, area.y, tint);
}

/* The box stands on the desk, or the employee carries it in front of its body. */
static void draw_box_owner(Office_View view, const Office_Worker *worker, bool on_desk, Color tint) {
    static const int sides[OFFICE_DIRECTION_COUNT] = {[OFFICE_LEFT] = -BOX_SIDE, [OFFICE_RIGHT] = BOX_SIDE};
    Rectangle area = office_worker_area(worker), box = {0, 0, OFFICE_TILE_SIZE, OFFICE_TILE_SIZE};
    bool walks = office_worker_walking(worker);
    int frame = animation_frame(on_desk ? TALK_FRAME_RATE : walks ? WALK_FRAME_RATE : IDLE_FRAME_RATE,
                                (int)worker->info.desk, EMPLOYEE_FRAMES);
    int row = (on_desk ? POSE_TALK : walks ? POSE_WALK : POSE_IDLE) + worker->facing;
    bool behind = worker->facing == OFFICE_UP;
    int rise = on_desk ? BOX_DESK_RISE : (behind ? BOX_BEHIND_RISE : BOX_CARRY_RISE) + frame % 2;
    int x = area.x + sides[worker->facing], y = area.y - rise;
    if (behind) draw_part(view, TEXTURE_BOX, box, x, y, tint);
    draw_employee(view, worker, row, frame, tint);
    if (!behind) draw_part(view, TEXTURE_BOX, box, x, y, tint);
}

/* Answers in a meeting. */
static bool speaks_at_table(const Office_Worker *worker) {
    return worker->arrived && worker->place == OFFICE_AT_COFFEE_TABLE && worker->info.busy;
}

static void draw_worker(Office_View view, size_t desk) {
    const Office_Worker *worker = &state->sim.workers[desk];
    if (worker->carrying_box) {
        draw_box_owner(view, worker, worker->unpack_left > 0, Fade(WHITE, office_worker_alpha(worker)));
        return;
    }
    int row = POSE_IDLE + worker->facing, rate = IDLE_FRAME_RATE;
    if (office_worker_walking(worker)) {
        row = POSE_WALK + worker->facing;
        rate = WALK_FRAME_RATE;
    } else if (office_worker_typing(worker)) {
        row = POSE_TYPE;
        rate = TYPE_FRAME_RATE;
    } else if (worker->arrived && (worker->place == OFFICE_AT_AGENT || worker->place == OFFICE_AT_WHITEBOARD || speaks_at_table(worker))) {
        row = POSE_TALK + worker->facing;  // At the whiteboard, this pose looks like writing.
        rate = TALK_FRAME_RATE;
    }
    draw_employee(view, worker, row, animation_frame(rate, (int)desk, EMPLOYEE_FRAMES), WHITE);
    if (office_worker_seated(worker)) draw_chair(view, desk);
}

static void draw_leaver(Office_View view, const Office_Leaver *leaver) {
    const Office_Worker *worker = &leaver->worker;
    if (leaver->stage == OFFICE_LEAVER_TO_DESK) {
        int pose = office_worker_walking(worker) ? POSE_WALK : POSE_IDLE;
        int rate = office_worker_walking(worker) ? WALK_FRAME_RATE : IDLE_FRAME_RATE;
        draw_employee(view, worker, pose + worker->facing,
                      animation_frame(rate, (int)worker->info.desk, EMPLOYEE_FRAMES), WHITE);
        return;
    }
    draw_box_owner(view, worker, leaver->stage == OFFICE_LEAVER_PACKS, Fade(WHITE, office_leaver_alpha(leaver)));
}

static void draw_lights(Office_View view) {
    if (light.lamps == 0) return;
    size_t count;
    const Office_Prop *props = office_map_props(&count);
    for (size_t i = 0; i < count; ++i) {
        if (props[i].kind != OFFICE_LAMP) continue;
        // Center the pool of light on the foot of the lamp.
        const Sheet *pool = &sheets[TEXTURE_LIGHT];
        draw_tinted(view, TEXTURE_LIGHT, 0,
                    props[i].base.x * OFFICE_TILE_SIZE + (OFFICE_TILE_SIZE - pool->width) / 2,
                    props[i].base.y * OFFICE_TILE_SIZE + (OFFICE_TILE_SIZE - pool->height) / 2,
                    (Color){255, 255, 255, light.lamps});
    }
}

static void add_glow(Office_View view, Texture_Id id, int center_x, int center_y, Color strength) {
    draw_tinted(view, id, 0, center_x - sheets[id].width / 2, center_y - sheets[id].height / 2, strength);
}

/* The light of one prop: its glow, and the parts that shine and so keep their full color. */
static void add_prop_light(Office_View view, const Office_Prop *prop, Color strength) {
    int x = prop->sprite.x * OFFICE_TILE_SIZE, y = prop->sprite.y * OFFICE_TILE_SIZE;
    switch (prop->kind) {
    case OFFICE_WINDOW:
        DrawRectangle(x + 7, y + 14, 50, 32, WHITE);
        break;
    case OFFICE_CLOCK:
        DrawCircle(x + CLOCK_CENTER_X, y + CLOCK_CENTER_Y, CLOCK_RADIUS, strength);
        break;
    case OFFICE_LAMP:
        add_glow(view, TEXTURE_GLOW_LAMP, x + 16, y + 34, strength);
        DrawRectangle(x + 7, y + 9, 18, 16, strength);
        break;
    case OFFICE_SERVER_RACK:
        add_glow(view, TEXTURE_GLOW_RACK, x + 32, y + 40, strength);
        break;
    case OFFICE_DESK:
        if (!(layer.screens >> (prop->number - 1) & 1)) break;
        add_glow(view, TEXTURE_GLOW_SCREEN, x + 48, y + 28, strength);
        DrawRectangle(x + 32, y + 8, 32, 19, WHITE);
        break;
    default: break;
    }
}

static void update_layer(void) {
    unsigned screens = 0;
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
        if (office_worker_seated(&state->sim.workers[i])) screens |= 1u << i;
    if (layer.drawn && ColorIsEqual(layer.tint, light.tint) && layer.lamps == light.lamps && layer.screens == screens) return;
    layer.drawn = true;
    layer.tint = light.tint;
    layer.lamps = light.lamps;
    layer.screens = screens;
    size_t count;
    const Office_Prop *props = office_map_props(&count);
    const Office_View room = {.scale = 1};
    BeginTextureMode(layer.target);
    ClearBackground(light.tint);
    // Add each light without a hard limit, so that lights that overlap keep their color.
    rlSetBlendFactors(RL_ONE_MINUS_DST_COLOR, RL_ONE, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    for (size_t i = 0; i < count; ++i)
        add_prop_light(room, &props[i], (Color){light.lamps, light.lamps, light.lamps, 255});
    EndBlendMode();
    EndTextureMode();
}

/* Multiply the room by its light. By day there is nothing to do. */
static void draw_layer(Office_View view) {
    if (light.lamps == 0 && ColorIsEqual(light.tint, WHITE)) return;
    update_layer();
    BeginBlendMode(BLEND_MULTIPLIED);
    // A render texture is upside down.
    DrawTexturePro(layer.target.texture, (Rectangle){0, 0, OFFICE_WIDTH, -OFFICE_HEIGHT},
                   office_view_rectangle(view, (Rectangle){0, 0, OFFICE_WIDTH, OFFICE_HEIGHT}), (Vector2){0}, 0, WHITE);
    EndBlendMode();
}

/* Draw row by row from the back, so that employees walk behind and in front of the props. */
static void draw_room(Office_View view) {
    size_t count, seats, next = 0;
    const Office_Prop *props = office_map_props(&count);
    const Office_Spot *desks = office_map_spots(OFFICE_ZONE_DESKS, &seats);
    for (int bottom = 1; bottom <= OFFICE_HEIGHT; ++bottom) {
        for (; next < count && (props[next].sprite.y + props[next].sprite.height) * OFFICE_TILE_SIZE <= bottom; ++next)
            draw_prop(view, &props[next]);
        for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i)
            if ((desks[i].tile.y + 1) * OFFICE_TILE_SIZE == bottom && !office_worker_seated(&state->sim.workers[i]))
                draw_chair(view, i);
        for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
            const Office_Worker *worker = &state->sim.workers[i];
            if (!worker->info.id || worker->info.away) continue;
            int feet = office_worker_seated(worker) ? (worker->tile.y + 1) * OFFICE_TILE_SIZE
                                                    : (int)office_worker_area(worker).y + OFFICE_TILE_SIZE;
            if (feet == bottom) draw_worker(view, i);
        }
        for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
            const Office_Leaver *leaver = &state->sim.leavers[i];
            if (leaver->stage != OFFICE_LEAVER_NONE &&
                (int)office_worker_area(&leaver->worker).y + OFFICE_TILE_SIZE == bottom) draw_leaver(view, leaver);
        }
    }
}

static void draw_badge(Office_View view, const Office_Worker *worker, int frame, int rise) {
    Rectangle area = office_worker_area(worker);
    draw_frame(view, TEXTURE_BADGES, frame, area.x, area.y - rise);
}

/* The first frame of the badge that shows the state of an agent. */
static Badge state_badge(const Office_Worker *worker) {
    if (worker->info.waiting) return BADGE_QUESTION;
    if (worker->info.failed) return BADGE_ERROR;
    if (worker->toast.left > 0) return BADGE_NONE;  // The popup shows what it says.
    if (office_worker_thinking(worker) || (worker->arrived && worker->place == OFFICE_AT_AGENT) || speaks_at_table(worker))
        return BADGE_SPEECH;
    return office_worker_waits_for_job(worker) ? BADGE_HOURGLASS : BADGE_NONE;
}

static void draw_badges(Office_View view) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *worker = &state->sim.workers[i];
        if (!worker->info.id || worker->info.away) continue;
        Badge badge = state_badge(worker);
        if (badge == BADGE_NONE) continue;
        int frame = 0, rise = BADGE_RISE;
        if (badge == BADGE_SPEECH) frame = animation_frame(SPEECH_FRAME_RATE, 0, BADGE_SPEECH_COUNT);
        else if (badge == BADGE_HOURGLASS) frame = animation_frame(HOURGLASS_FRAME_RATE, 0, BADGE_HOURGLASS_COUNT);
        else rise += (int)lround(BADGE_PULSE * sin(state->elapsed * BADGE_PULSE_RATE));
        draw_badge(view, worker, (int)badge + frame, rise);
    }
}

static Vector2 worker_center(Office_View view, const Office_Worker *worker) {
    Rectangle area = office_view_rectangle(view, office_worker_area(worker));
    return (Vector2){area.x + area.width / 2, area.y + area.height / 2};
}

/* Show who the hovered agent reports to, and who reports to it. */
static void draw_hierarchy(Office_View view, const Office_Worker *worker) {
    for (size_t i = 0; i < OFFICE_DESK_COUNT; ++i) {
        const Office_Worker *other = &state->sim.workers[i];
        if (!other->info.id || other->info.away) continue;
        bool parent = other->info.id == worker->info.reporting_to;
        if (!parent && other->info.reporting_to != worker->info.id) continue;
        DrawLineEx(worker_center(view, worker), worker_center(view, other), LINE_WIDTH * view.scale,
                   Fade(parent ? clanker_gruber.accent : clanker_gruber.user_accent, LINE_ALPHA));
    }
}

/* The face of an employee who looks at the user. */
static void draw_portrait(uint32_t avatar, Rectangle area) {
    Rectangle source = {0, (POSE_IDLE + OFFICE_DOWN) * OFFICE_TILE_SIZE, OFFICE_TILE_SIZE, OFFICE_TILE_SIZE};
    DrawTexturePro(textures[TEXTURE_EMPLOYEES + avatar - 1], source, area, (Vector2){0}, 0, WHITE);
}

static void draw_icon(int texture, int frame, Rectangle area) {
    Rectangle source = {frame * OFFICE_ICON_SIZE, 0, OFFICE_ICON_SIZE, OFFICE_ICON_SIZE};
    DrawTexturePro(textures[texture], source, area, (Vector2){0}, 0, WHITE);
}

static void draw_tool_icon(Office_Icon icon, Rectangle area) {
    draw_icon(TEXTURE_TOOL_ICONS, icon, area);
}

static void draw_file_icon(Office_File_Kind kind, Rectangle area) {
    draw_icon(TEXTURE_FILE_ICONS, kind, area);
}

static const Office_Monitor_Host monitor_host = {OFFICE_RESOURCES, draw_portrait, draw_tool_icon};

static void open_monitor(uint32_t folder, uint32_t desk) {
    office_monitor_open(&monitor_host, state->spaces, folder, &state->sim, desk);
}

/* The number of a desk opens its computer. An open window or bubble gets the keys instead. */
static void handle_keys(void) {
    _Static_assert(OFFICE_DESK_COUNT <= KEY_NINE - KEY_ZERO, "each desk has a number key");
    if (office_monitor_desk() || office_clock_is_open() || office_props_is_open() || office_folder_is_open() ||
        office_bubble_agent() || ui_ctrl_down() || ui_alt_down() || ui_super_down()) return;
    for (int i = 0; i < OFFICE_DESK_COUNT; ++i) {
        if (!ui_key_pressed(KEY_ONE + i) && !ui_key_pressed(KEY_KP_1 + i)) continue;
        open_monitor(agent_namespaces_at(state->spaces, 0), (uint32_t)i + 1);
        return;
    }
}

/* The folder of the open office. */
static const char *open_path(void) {
    return agent_namespaces_view(state->spaces, agent_namespaces_at(state->spaces, 0)).path;
}

/* The chat bubble and the computer of an agent show the text already. */
static void drop_read_toasts(void) {
    uint32_t desk = office_monitor_desk();
    office_sim_drop_toast(&state->sim, office_bubble_agent());
    if (desk) office_sim_drop_toast(&state->sim, state->sim.workers[desk - 1].info.id);
}

static const Office_Prop *away_sign_at(Vector2 mouse) {
    size_t count;
    const Office_Prop *props = office_map_props(&count);
    for (size_t i = 0; i < count; ++i) {
        if (props[i].kind != OFFICE_DESK) continue;
        size_t desk = props[i].number - 1;
        if (state->sim.workers[desk].info.away && CheckCollisionPointRec(mouse, nameplates[desk])) return &props[i];
    }
    return NULL;
}

/* Hover shows a tooltip, or keeps a popup. A click on an agent or its popup opens its bubble, and a click outside closes it. */
static void handle_mouse(const Office_UI *ui, Office_View view) {
    tooltip.count = 0;
    Vector2 mouse = ui_mouse_position(), room;
    bool free_mouse = mouse.y < ui->height && !office_monitor_desk() && !office_clock_is_open() &&
                      !office_props_is_open() && !office_folder_is_open() && !office_bubble_contains(mouse);
    uint32_t folder = agent_namespaces_at(state->spaces, 0), open = office_bubble_agent();
    uint32_t speaker = free_mouse ? office_toast_at(mouse) : 0;
    office_sim_hold_toast(&state->sim, speaker);
    if (!free_mouse) return;
    if (speaker) {
        if (ui_mouse_pressed(MOUSE_BUTTON_LEFT)) {
            const Office_Worker *worker = office_sim_worker(&state->sim, speaker);
            if (worker && worker->info.away) open_monitor(folder, worker->info.desk);
            else office_bubble_open(state->spaces, folder, speaker);
        }
        return;
    }
    const Office_Prop *sign = away_sign_at(mouse);
    const Office_Prop *prop = sign ? sign : office_view_prop(view, mouse);
    const Office_Worker *worker = !sign && office_view_point(view, mouse, &room) ? office_sim_at(&state->sim, room) : NULL;
    if (worker != NULL) {
        draw_hierarchy(view, worker);
        DrawRectangleLinesEx(office_view_rectangle(view, office_worker_area(worker)), view.scale,
                             Fade(clanker_gruber.accent, HIGHLIGHT_ALPHA));
        office_tooltip_agent(&tooltip, state->spaces, folder, &state->sim, worker);
    } else if (prop != NULL) {
        DrawRectangleLinesEx(office_view_area(view, prop->sprite), view.scale,
                             Fade(clanker_gruber.accent, HIGHLIGHT_ALPHA));
        office_tooltip_prop(&tooltip, state->spaces, folder, &state->sim, prop, clock_time);
    }
    if (!ui_mouse_pressed(MOUSE_BUTTON_LEFT)) return;
    uint32_t clicked = worker != NULL ? worker->info.id : 0;
    // A second click on the same agent closes its bubble.
    if (open || clicked) office_bubble_open(state->spaces, folder, clicked != open ? clicked : 0);
    // A click that closes the bubble does nothing else.
    if (!open && worker == NULL && prop != NULL) {
        if (prop->kind == OFFICE_DESK) open_monitor(folder, (uint32_t)prop->number);
        if (prop->kind == OFFICE_CLOCK) office_clock_open(NULL, OFFICE_RESOURCES);
        if (prop->kind == OFFICE_DOOR) office_folder_open(open_path(), true);
        if (prop->kind == OFFICE_WATER_DISPENSER) office_cues_play(OFFICE_SFX_water_glug);
        if (office_props_has_window(prop->kind)) office_props_open(prop->kind, folder);
    }
    Office_Tile tile;
    if (worker != NULL) {
        TraceLog(LOG_INFO, "OFFICE: Clicked agent %u", clicked);
    } else if (office_view_tile(view, mouse, &tile)) {
        TraceLog(LOG_INFO, "OFFICE: Clicked tile %d,%d: %s %d", tile.x, tile.y,
                 prop != NULL ? office_prop_name(prop->kind) : "Floor",
                 prop != NULL ? prop->number : 0);
    }
}

/* Open the office of a folder in place of the open one. Returns NULL, or an error that keeps the old one open. */
static const char *open_folder(const char *folder) {
    char path[PATH_MAX];
    const char *error = NULL;
    Office_State *next = NULL;
    if (!platform_path_resolve(folder, path, sizeof path) || !platform_path_is_directory(path)) error = MISSING_ERROR;
    else if (state != NULL && strcmp(path, open_path()) == 0) return NULL;
    else if ((next = calloc(1, sizeof *next)) == NULL) error = "Office could not allocate its state";
    else if ((next->spaces = agent_office_open(OFFICE_RESOURCES, path)) == NULL) error = FOLDER_ERROR;
    if (error != NULL) {
        free(next);
        TraceLog(LOG_ERROR, "OFFICE: %s", error);
        return error;
    }
    close_office();
    office_cues_forget_room();
    state = next;
    restored_settings = false;
    TraceLog(LOG_INFO, "OFFICE: Opened %s", path);
    if (!office_recent_add(path)) TraceLog(LOG_ERROR, "OFFICE: Could not save the recent offices: %s", strerror(errno));
    if (standalone) SetWindowTitle(TextFormat("%s - Office", GetFileName(path)));
    return NULL;
}

static void open_office(void) {
    const char *folder = getenv(OFFICE_FOLDER_VARIABLE);
    if (folder != NULL && folder[0] != '\0') {
        office_error = open_folder(folder);
        return;
    }
    office_error = "Set " OFFICE_FOLDER_VARIABLE " to the folder of the office";
    TraceLog(LOG_ERROR, "OFFICE: %s", office_error);
}

bool clanker_office_start(const char *folder) {
    standalone = true;
    return open_folder(folder) == NULL;
}

void clanker_office_choose(const char *folder) {
    standalone = true;
    office_folder_open(folder, false);
}

static void choose_folder(Office_UI *ui) {
    const char *folder = office_folder_update(ui);
    if (folder == NULL) return;
    const char *error = open_folder(folder);
    if (error == NULL) office_folder_close();
    else office_folder_notice(error);
}

/* Without an open office, the directory has the settings of the last one. */
static void preview_settings(void) {
    previewed_settings = true;
    const char *last = office_folder_last(), *problem = last != NULL ? office_clock_preview(last) : NULL;
    if (problem != NULL) office_folder_notice(problem);
}

static void update_agents(float delta_seconds) {
    agent_namespaces_tick(state->spaces);
    uint32_t folder = agent_namespaces_at(state->spaces, 0);
    Agent_Summary agents[OFFICE_DESK_COUNT];
    size_t count = 0;
    const Agent_Summary *agent;
    while (count < OFFICE_DESK_COUNT && (agent = agent_namespaces_agent(state->spaces, folder, count)) != NULL)
        agents[count++] = *agent;
    office_sim_sync(&state->sim, agents, count);
    Agent_Event events[EVENT_BATCH];
    uint64_t lost;
    size_t received;
    while ((received = agent_namespaces_events(state->spaces, folder, events, EVENT_BATCH, &lost)) > 0 || lost > 0) {
        if (lost > 0) TraceLog(LOG_WARNING, "OFFICE: Missed %llu agent events", (unsigned long long)lost);
        for (size_t i = 0; i < received; ++i) {
            const Agent_Event *event = &events[i];
            office_sim_event(&state->sim, event);
            if (event->kind == AGENT_EVENT_AWAY || event->kind == AGENT_EVENT_LEAD || event->kind == AGENT_EVENT_RETURNED)
                office_coffee_availability(state->spaces, folder, event);
        }
    }
    office_sim_update(&state->sim, delta_seconds);
}

/* Do what the user chose at the coffee table. */
static void gather(void) {
    Office_Coffee_Call call = office_coffee_take_call();
    if (call == OFFICE_COFFEE_NO_CALL) return;
    office_sim_gather(&state->sim, call == OFFICE_COFFEE_MEETING);
    office_cues_play(OFFICE_SFX_coffee_gather);
    if (call == OFFICE_COFFEE_BREAK) office_props_close();  // There is nothing to read, so show the room.
}

static void draw_error(const char *text) {
    DrawText(text, ERROR_TEXT_SIZE, ERROR_TEXT_SIZE, ERROR_TEXT_SIZE, clanker_gruber.accent);
}

static void update_office(float delta_seconds) {
    int height = GetScreenHeight() - (standalone ? 0 : CLANKER_STATUS_HEIGHT);
    Office_View view = office_view_fit(GetScreenWidth(), height);
    if (!tried_themes) {
        tried_themes = true;
        theme_error = office_themes_load();
    }
    Office_UI *ui = office_ui_begin(view, height, delta_seconds);
    if (state == NULL && office_folder_is_open()) {
        if (theme_error != NULL) draw_error(theme_error);
        else if (ui == NULL) draw_error(FONT_ERROR);
        else {
            if (!previewed_settings) preview_settings();
            choose_folder(ui);
        }
        return;
    }
    if (state == NULL && office_error == NULL) open_office();
    if (state != NULL) {
        state->elapsed += delta_seconds;
        office_coffee_open(draw_portrait);
        update_agents(delta_seconds);  // Agents continue to work when the art is broken.
    }
    if (!tried_textures) load_textures();
    if (failed_asset != NULL) {
        draw_error(TextFormat("Office could not load %s", failed_asset));
        return;
    }
    if (state == NULL) {
        draw_error(office_error);
        return;
    }
    if (theme_error != NULL) {
        draw_error(theme_error);
        return;
    }
    if (ui == NULL) {
        draw_error(FONT_ERROR);
        return;
    }
    if (!restored_settings) {
        restored_settings = true;
        office_settings_load();
        const char *problem = office_clock_restore(state->spaces);
        if (problem != NULL) office_clock_open(problem, OFFICE_RESOURCES);
    }
    clock_time = office_light_now();
    light = office_light_at(clock_time);
    draw_ground(view);
    draw_lights(view);
    draw_room(view);
    draw_layer(view);
    draw_nameplates(ui, view);
    handle_keys();
    handle_mouse(ui, view);
    drop_read_toasts();
    office_cues_room(&state->sim, delta_seconds, time(NULL));
    draw_badges(view);
    office_toast_draw(ui, view, &state->sim);
    office_bubble_update(ui, view, state->spaces, &state->sim);
    office_monitor_update(ui, state->spaces, &state->sim);
    office_clock_update(ui, state->spaces);
    office_coffee_tick(state->spaces, agent_namespaces_at(state->spaces, 0));
    office_props_update(ui, state->spaces, &state->sim, draw_file_icon);
    gather();
    office_tooltip_draw(ui, &tooltip, GetMousePosition());
    if (office_folder_is_open()) choose_folder(ui);  // Last, because it can replace the state.
}

static void update(float delta_seconds) {
    chat_input_begin_frame();
    office_settings_poll();
    update_office(delta_seconds);
    office_cues_windows((Office_Cues_Windows){
        .desk = office_monitor_desk(), .bubble = office_bubble_agent(), .clock = office_clock_is_open(),
        .prop = office_props_is_open(), .folder = office_folder_is_open(),
    }, ui_mouse_position(), ui_mouse_pressed(MOUSE_BUTTON_LEFT));
}

static void *reload_state(uint32_t *version) {
    office_clock_close();
    if (state != NULL) {
        state->bubble_agent = office_bubble_agent();
        office_bubble_save(state->spaces);
        office_monitor_save(state->spaces);
    }
    // The writer thread runs code from this module, so it must finish before the module unloads.
    state_writer_stop();
    *version = OFFICE_STATE_VERSION;
    return state;
}

static bool adopt_state(void *live, uint32_t version) {
    if (state != NULL || version != OFFICE_STATE_VERSION) return false;
    state = live;
    office_bubble_open(state->spaces, agent_namespaces_at(state->spaces, 0), state->bubble_agent);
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
