/* Check the Office map: free spots, reachable zones, view scaling and hit tests. */
#include "office_map.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            exit(EXIT_FAILURE); \
        } \
    } while (0)

static bool reached[OFFICE_ROWS][OFFICE_COLUMNS];

static void flood(int x, int y) {
    if (!office_map_walkable((Office_Tile){x, y}) || reached[y][x]) return;
    reached[y][x] = true;
    flood(x + 1, y);
    flood(x - 1, y);
    flood(x, y + 1);
    flood(x, y - 1);
}

int main(void) {
    size_t count;
    const Office_Spot *entrance = office_map_spots(OFFICE_ZONE_ENTRANCE, &count);
    flood(entrance[0].tile.x, entrance[0].tile.y);

    bool used[OFFICE_ROWS][OFFICE_COLUMNS] = {0};
    for (Office_Zone zone = 0; zone < OFFICE_ZONE_COUNT; ++zone) {
        const Office_Spot *spots = office_map_spots(zone, &count);
        CHECK(count > 0);
        for (size_t i = 0; i < count; ++i) {
            Office_Tile tile = spots[i].tile;
            CHECK(reached[tile.y][tile.x]);
            CHECK(!used[tile.y][tile.x]);
            used[tile.y][tile.x] = true;
        }
    }

    const Office_Prop *props = office_map_props(&count);
    int desks = 0;
    for (size_t i = 0; i < count; ++i) {
        CHECK(office_prop_name(props[i].kind) != NULL);
        if (i > 0) {
            CHECK(props[i].sprite.y + props[i].sprite.height >=
                  props[i - 1].sprite.y + props[i - 1].sprite.height);
        }
        if (props[i].kind == OFFICE_DESK) CHECK(props[i].number == ++desks);
    }
    CHECK(desks == OFFICE_DESK_COUNT);
    CHECK(!office_map_walkable((Office_Tile){0, OFFICE_WALL_ROWS - 1}));
    CHECK(!office_map_walkable((Office_Tile){-1, 5}));
    CHECK(!office_map_walkable((Office_Tile){0, OFFICE_ROWS}));

    CHECK(office_view_fit(OFFICE_WIDTH, OFFICE_HEIGHT).scale == 1);
    CHECK(office_view_fit(OFFICE_WIDTH * 2 - 1, OFFICE_HEIGHT * 2).scale == 1);
    CHECK(office_view_fit(OFFICE_WIDTH * 2, OFFICE_HEIGHT * 2).scale == 2);
    CHECK(office_view_fit(OFFICE_WIDTH * 3, OFFICE_HEIGHT * 4).scale == 3);
    Office_View small = office_view_fit(640, 360);
    CHECK(small.scale == 1 && small.x == -160 && small.y == -76);

    Office_View view = office_view_fit(OFFICE_WIDTH * 2 + 20, OFFICE_HEIGHT * 2 + 10);
    CHECK(view.x == 10 && view.y == 5);
    Office_Tile tile;
    CHECK(!office_view_tile(view, (Vector2){9, 5}, &tile));
    CHECK(office_view_tile(view, (Vector2){10, 5}, &tile) && tile.x == 0 && tile.y == 0);
    CHECK(office_view_tile(view, (Vector2){10 + 64, 5 + 63}, &tile) && tile.x == 1 && tile.y == 0);
    CHECK(!office_view_tile(view, (Vector2){10 + OFFICE_WIDTH * 2, 5}, &tile));
    CHECK(office_view_prop(view, (Vector2){10, 5}) == NULL);
    return EXIT_SUCCESS;
}
