#ifndef OFFICE_MAP_H
#define OFFICE_MAP_H

#include <raylib.h>
#include <stdbool.h>
#include <stddef.h>

/* Sizes and frame order must match gen_assets.py. */
#define OFFICE_TILE_SIZE 32
#define OFFICE_COLUMNS 30
#define OFFICE_ROWS 16
#define OFFICE_WALL_ROWS 2
#define OFFICE_WIDTH (OFFICE_COLUMNS * OFFICE_TILE_SIZE)
#define OFFICE_HEIGHT (OFFICE_ROWS * OFFICE_TILE_SIZE)
#define OFFICE_DESK_COUNT 8

typedef struct {
    int x, y;
} Office_Tile;

typedef struct {
    int x, y, width, height;
} Office_Area;

typedef enum {
    OFFICE_DOWN,
    OFFICE_LEFT,
    OFFICE_RIGHT,
    OFFICE_UP,
    OFFICE_DIRECTION_COUNT,
} Office_Direction;

typedef enum {
    OFFICE_DESK,
    OFFICE_WHITEBOARD,
    OFFICE_SERVER_RACK,
    OFFICE_PRINTER,
    OFFICE_WATER_DISPENSER,
    OFFICE_DOOR,
    OFFICE_SOFA,
    OFFICE_COFFEE_TABLE,
    OFFICE_PLANT,
    OFFICE_LAMP,
    OFFICE_WINDOW,
    OFFICE_CLOCK,
    OFFICE_PROP_KIND_COUNT,
} Office_Prop_Kind;

typedef struct {
    Office_Prop_Kind kind;
    int number;          // Desk number from 1, or 0.
    Office_Area sprite;  // Tiles that the image covers. The image can extend above the base.
    Office_Area base;    // Tiles that block walking. Wall props have an empty base.
} Office_Prop;

/* Places where an agent stands or sits to use a part of the room. */
typedef enum {
    OFFICE_ZONE_DESKS,   // Spot i is the seat of desk i + 1.
    OFFICE_ZONE_WHITEBOARD,
    OFFICE_ZONE_SERVER_RACK,
    OFFICE_ZONE_PRINTER,
    OFFICE_ZONE_LOUNGE,
    OFFICE_ZONE_COFFEE_TABLE,
    OFFICE_ZONE_ENTRANCE,
    OFFICE_ZONE_COUNT,
} Office_Zone;

typedef struct {
    Office_Tile tile;
    Office_Direction facing;
} Office_Spot;

/* The room is centered and uses the largest whole-number scale that fits.
 * A window smaller than the room shows its center at 1x. */
typedef struct {
    int scale;
    int x, y;
} Office_View;

const Office_Prop *office_map_props(size_t *count);
const Office_Spot *office_map_spots(Office_Zone zone, size_t *count);
const char *office_prop_name(Office_Prop_Kind kind);
bool office_map_walkable(Office_Tile tile);

Office_View office_view_fit(int screen_width, int screen_height);
Rectangle office_view_area(Office_View view, Office_Area area);
/* Convert a rectangle in room pixels to the screen. */
Rectangle office_view_rectangle(Office_View view, Rectangle room);
/* Convert a screen point to room pixels. Returns false outside the room. */
bool office_view_point(Office_View view, Vector2 screen, Vector2 *room);
bool office_view_tile(Office_View view, Vector2 screen, Office_Tile *tile);
/* Return the front prop below a screen point, or NULL. */
const Office_Prop *office_view_prop(Office_View view, Vector2 screen);

#endif
