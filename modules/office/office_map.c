#include "office_map.h"

#define COUNT(array) (sizeof (array) / sizeof (array)[0])

#define DESK(NUMBER, X, Y) \
    {OFFICE_DESK, NUMBER, {X, (Y) - 1, 3, 2}, {X, Y, 3, 1}}
#define WALL_PROP(KIND, X, Y, WIDTH, HEIGHT) \
    {KIND, 0, {X, Y, WIDTH, HEIGHT}, {0}}
/* A standing prop is two tiles high and blocks its bottom row. */
#define FLOOR_PROP(KIND, X, Y, WIDTH) \
    {KIND, 0, {X, (Y) - 1, WIDTH, 2}, {X, Y, WIDTH, 1}}

/* Sorted by the bottom of the sprite, so later props are in front. */
static const Office_Prop props[] = {
    WALL_PROP(OFFICE_CLOCK, 13, 0, 1, 1),
    WALL_PROP(OFFICE_WINDOW, 2, 0, 2, 2),
    WALL_PROP(OFFICE_WINDOW, 5, 0, 2, 2),
    WALL_PROP(OFFICE_WHITEBOARD, 8, 0, 4, 2),
    WALL_PROP(OFFICE_DOOR, 15, 0, 2, 2),
    WALL_PROP(OFFICE_WINDOW, 18, 0, 2, 2),
    WALL_PROP(OFFICE_WINDOW, 24, 0, 2, 2),
    FLOOR_PROP(OFFICE_PLANT, 0, 2, 1),
    FLOOR_PROP(OFFICE_PRINTER, 21, 2, 2),
    FLOOR_PROP(OFFICE_SERVER_RACK, 27, 2, 2),
    DESK(1, 1, 5),
    DESK(2, 6, 5),
    DESK(3, 11, 5),
    DESK(4, 16, 5),
    FLOOR_PROP(OFFICE_WATER_DISPENSER, 22, 7, 1),
    FLOOR_PROP(OFFICE_SOFA, 24, 7, 3),
    FLOOR_PROP(OFFICE_LAMP, 28, 7, 1),
    DESK(5, 1, 10),
    DESK(6, 6, 10),
    DESK(7, 11, 10),
    DESK(8, 16, 10),
    {OFFICE_COFFEE_TABLE, 0, {25, 10, 2, 1}, {25, 10, 2, 1}},
    FLOOR_PROP(OFFICE_LAMP, 0, 14, 1),
    FLOOR_PROP(OFFICE_PLANT, 20, 14, 1),
    FLOOR_PROP(OFFICE_PLANT, 29, 14, 1),
};

static const Office_Spot desk_spots[OFFICE_DESK_COUNT] = {
    {{2, 6}, OFFICE_UP},  {{7, 6}, OFFICE_UP},  {{12, 6}, OFFICE_UP},  {{17, 6}, OFFICE_UP},
    {{2, 11}, OFFICE_UP}, {{7, 11}, OFFICE_UP}, {{12, 11}, OFFICE_UP}, {{17, 11}, OFFICE_UP},
};
static const Office_Spot whiteboard_spots[] = {
    {{9, 2}, OFFICE_UP}, {{10, 2}, OFFICE_UP}, {{8, 2}, OFFICE_UP}, {{11, 2}, OFFICE_UP},
};
static const Office_Spot server_spots[] = {{{27, 3}, OFFICE_UP}, {{28, 3}, OFFICE_UP}};
static const Office_Spot printer_spots[] = {{{21, 3}, OFFICE_UP}, {{22, 3}, OFFICE_UP}};
/* One spot for each desk, so all agents can be idle at the same time. */
static const Office_Spot lounge_spots[OFFICE_DESK_COUNT] = {
    {{22, 8}, OFFICE_UP},   {{23, 10}, OFFICE_RIGHT}, {{28, 10}, OFFICE_LEFT}, {{25, 12}, OFFICE_UP},
    {{26, 8}, OFFICE_DOWN}, {{24, 8}, OFFICE_DOWN},   {{28, 8}, OFFICE_LEFT},  {{27, 12}, OFFICE_UP},
};
/* Around the table, for a meeting of everybody. */
static const Office_Spot coffee_spots[OFFICE_DESK_COUNT] = {
    {{25, 9}, OFFICE_DOWN},   {{26, 11}, OFFICE_UP},  {{24, 10}, OFFICE_RIGHT}, {{27, 10}, OFFICE_LEFT},
    {{26, 9}, OFFICE_DOWN},   {{25, 11}, OFFICE_UP},  {{24, 11}, OFFICE_RIGHT}, {{27, 11}, OFFICE_LEFT},
};
static const Office_Spot entrance_spots[] = {{{15, 2}, OFFICE_DOWN}, {{16, 2}, OFFICE_DOWN}};

static const struct {
    const Office_Spot *spots;
    size_t count;
} zones[OFFICE_ZONE_COUNT] = {
    [OFFICE_ZONE_DESKS] = {desk_spots, COUNT(desk_spots)},
    [OFFICE_ZONE_WHITEBOARD] = {whiteboard_spots, COUNT(whiteboard_spots)},
    [OFFICE_ZONE_SERVER_RACK] = {server_spots, COUNT(server_spots)},
    [OFFICE_ZONE_PRINTER] = {printer_spots, COUNT(printer_spots)},
    [OFFICE_ZONE_LOUNGE] = {lounge_spots, COUNT(lounge_spots)},
    [OFFICE_ZONE_COFFEE_TABLE] = {coffee_spots, COUNT(coffee_spots)},
    [OFFICE_ZONE_ENTRANCE] = {entrance_spots, COUNT(entrance_spots)},
};

static const char *const prop_names[OFFICE_PROP_KIND_COUNT] = {
    [OFFICE_DESK] = "Desk",
    [OFFICE_WHITEBOARD] = "Whiteboard",
    [OFFICE_SERVER_RACK] = "Server rack",
    [OFFICE_PRINTER] = "Printer",
    [OFFICE_WATER_DISPENSER] = "Water dispenser",
    [OFFICE_DOOR] = "Door",
    [OFFICE_SOFA] = "Sofa",
    [OFFICE_COFFEE_TABLE] = "Coffee table",
    [OFFICE_PLANT] = "Plant",
    [OFFICE_LAMP] = "Lamp",
    [OFFICE_WINDOW] = "Window",
    [OFFICE_CLOCK] = "Clock",
};

const Office_Prop *office_map_props(size_t *count) {
    *count = COUNT(props);
    return props;
}

const Office_Spot *office_map_spots(Office_Zone zone, size_t *count) {
    *count = zones[zone].count;
    return zones[zone].spots;
}

const char *office_prop_name(Office_Prop_Kind kind) {
    return prop_names[kind];
}

static bool area_contains(Office_Area area, Office_Tile tile) {
    return tile.x >= area.x && tile.x < area.x + area.width &&
           tile.y >= area.y && tile.y < area.y + area.height;
}

bool office_map_walkable(Office_Tile tile) {
    const Office_Area ground = {0, OFFICE_WALL_ROWS, OFFICE_COLUMNS, OFFICE_ROWS - OFFICE_WALL_ROWS};
    if (!area_contains(ground, tile)) return false;
    for (size_t i = 0; i < COUNT(props); ++i) {
        if (area_contains(props[i].base, tile)) return false;
    }
    return true;
}

Office_View office_view_fit(int screen_width, int screen_height) {
    int horizontal = screen_width / OFFICE_WIDTH, vertical = screen_height / OFFICE_HEIGHT;
    int scale = horizontal < vertical ? horizontal : vertical;
    if (scale < 1) scale = 1;
    return (Office_View){
        .scale = scale,
        .x = (screen_width - OFFICE_WIDTH * scale) / 2,
        .y = (screen_height - OFFICE_HEIGHT * scale) / 2,
    };
}

Rectangle office_view_rectangle(Office_View view, Rectangle room) {
    return (Rectangle){view.x + room.x * view.scale, view.y + room.y * view.scale,
                       room.width * view.scale, room.height * view.scale};
}

Rectangle office_view_area(Office_View view, Office_Area area) {
    return office_view_rectangle(view, (Rectangle){
        area.x * OFFICE_TILE_SIZE, area.y * OFFICE_TILE_SIZE,
        area.width * OFFICE_TILE_SIZE, area.height * OFFICE_TILE_SIZE});
}

bool office_view_point(Office_View view, Vector2 screen, Vector2 *room) {
    float x = (screen.x - view.x) / view.scale, y = (screen.y - view.y) / view.scale;
    if (x < 0 || y < 0 || x >= OFFICE_WIDTH || y >= OFFICE_HEIGHT) return false;
    *room = (Vector2){x, y};
    return true;
}

bool office_view_tile(Office_View view, Vector2 screen, Office_Tile *tile) {
    Vector2 room;
    if (!office_view_point(view, screen, &room)) return false;
    *tile = (Office_Tile){(int)room.x / OFFICE_TILE_SIZE, (int)room.y / OFFICE_TILE_SIZE};
    return true;
}

const Office_Prop *office_view_prop(Office_View view, Vector2 screen) {
    Office_Tile tile;
    if (!office_view_tile(view, screen, &tile)) return NULL;
    for (size_t i = COUNT(props); i-- > 0;) {
        if (area_contains(props[i].sprite, tile)) return &props[i];
    }
    return NULL;
}
