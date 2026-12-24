# Office

Office is a pixel-art room that will show agents at work. It is a hot-reload
module in `modules/office/`. This version draws the room and a preview of the
eight employees at their desks. The employees are not connected to agents yet.

```fish
nix develop --command make run-office
```

`make office-register` prints the registration command for a loader that
already runs.

## Room

The room is 30 x 16 tiles of 32 x 32 pixels. It uses the largest whole-number
scale that fits the window and stays centered. There is no pan. A window
smaller than 960 x 512 shows the center of the room at 1x.

`office_map.c` is the source for the prop positions, the blocked tiles, and
the spots where agents stand or sit. It also converts screen points to tiles
and props. Hover a prop to highlight it. Click to log the tile and prop.

## Art

`modules/office/gen_assets.py` draws all files in `assets/office/`. It needs
only the Python standard library. Edit the script, not the PNG files.

```fish
make office-assets
python3 modules/office/gen_assets.py --check
```

The loader watches the PNG files, so new art appears in the open window.
Restart the loader after you add a file, because the watch list is fixed at
registration. Image sizes and frame order must match `office_map.h` and the
sheet table in `office.c`. A missing image or a wrong size is an error.

Each employee sheet has four frames per row. The rows are walk, idle, and talk
(down, left, right, up for each), then type.

## Test

```fish
python3 tests/test_office_room.py
```

Set `OFFICE_SCREENSHOT_DIR` to a folder to save 1x and 2x screenshots. This
needs ImageMagick.
