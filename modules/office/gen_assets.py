#!/usr/bin/env python3
"""Generate the Office pixel art. The output has no random or time-dependent input.

Usage: gen_assets.py [--check] [DIRECTORY]
Sizes and frame order must match office_map.h.
"""

import argparse
from pathlib import Path
import struct
import sys
import zlib


TILE = 32
DEFAULT_DIRECTORY = Path(__file__).resolve().parents[2] / "assets" / "office"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"

OUTLINE = (34, 32, 52)
SHADOW = (20, 18, 36, 70)
WHITE = (244, 244, 236)
PAPER = (226, 226, 214)
STEEL = (150, 160, 176)
STEEL_DARK = (102, 112, 132)
STEEL_LIGHT = (194, 204, 214)
DARK = (52, 54, 72)
DARKER = (38, 40, 56)
WOOD = (176, 118, 72)
WOOD_LIGHT = (206, 150, 96)
WOOD_DARK = (128, 80, 52)
GREEN = (74, 156, 84)
GREEN_LIGHT = (124, 198, 96)
GREEN_DARK = (42, 108, 74)
RED = (208, 72, 72)
BLUE = (76, 126, 206)
BLUE_LIGHT = (140, 200, 240)
YELLOW = (248, 208, 88)
CYAN = (104, 224, 208)


def shade(color, amount):
    return tuple(max(0, min(255, channel + amount)) for channel in color[:3])


class Canvas:
    def __init__(self, width, height):
        self.width, self.height = width, height
        self.pixels = [(0, 0, 0, 0)] * (width * height)

    def get(self, x, y):
        if 0 <= x < self.width and 0 <= y < self.height:
            return self.pixels[y * self.width + x]
        return (0, 0, 0, 0)

    def dot(self, x, y, color):
        if 0 <= x < self.width and 0 <= y < self.height:
            self.pixels[y * self.width + x] = color if len(color) == 4 else (*color, 255)

    def rect(self, x, y, width, height, color):
        for row in range(y, y + height):
            for column in range(x, x + width):
                self.dot(column, row, color)

    def rounded(self, x, y, width, height, color):
        """Fill a rectangle without its four corner pixels."""
        self.rect(x + 1, y, width - 2, height, color)
        self.rect(x, y + 1, width, height - 2, color)

    def ellipse(self, x, y, width, height, color):
        for row in range(height):
            for column in range(width):
                dx = (2 * column + 1 - width) / width
                dy = (2 * row + 1 - height) / height
                if dx * dx + dy * dy <= 1:
                    self.dot(x + column, y + row, color)

    def paste(self, other, x, y):
        for row in range(other.height):
            for column in range(other.width):
                color = other.get(column, row)
                if color[3]:
                    self.dot(x + column, y + row, color)

    def flipped(self):
        result = Canvas(self.width, self.height)
        for y in range(self.height):
            for x in range(self.width):
                result.dot(self.width - 1 - x, y, self.get(x, y))
        return result

    def outline(self, color=OUTLINE):
        """Draw a one-pixel outline in the empty pixels around the shape."""
        edge = [(x, y) for y in range(self.height) for x in range(self.width)
                if not self.get(x, y)[3] and any(
                    self.get(x + dx, y + dy)[3] for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))]
        for x, y in edge:
            self.dot(x, y, color)

    def under(self, x, y, width, height, color=SHADOW):
        """Draw a ground shadow behind the shape."""
        shadow = Canvas(self.width, self.height)
        shadow.ellipse(x, y, width, height, color)
        for index, pixel in enumerate(shadow.pixels):
            if pixel[3] and not self.pixels[index][3]:
                self.pixels[index] = pixel

    def raw(self):
        rows = bytearray()
        for y in range(self.height):
            rows.append(0)
            for pixel in self.pixels[y * self.width:(y + 1) * self.width]:
                rows.extend(pixel)
        return bytes(rows)

    def png(self):
        def chunk(kind, data):
            return (struct.pack(">I", len(data)) + kind + data +
                    struct.pack(">I", zlib.crc32(kind + data)))
        header = struct.pack(">IIBBBBB", self.width, self.height, 8, 6, 0, 0, 0)
        return (PNG_SIGNATURE + chunk(b"IHDR", header) +
                chunk(b"IDAT", zlib.compress(self.raw(), 9)) + chunk(b"IEND", b""))


def sheet(frames):
    result = Canvas(sum(frame.width for frame in frames), frames[0].height)
    x = 0
    for frame in frames:
        result.paste(frame, x, 0)
        x += frame.width
    return result


# Characters -----------------------------------------------------------------

DOWN, LEFT, RIGHT, UP = range(4)
WALK, IDLE, TALK, TYPE = "walk", "idle", "talk", "type"
FRAMES = 4

# Skin, hair, hair style, shirt, trousers, accessory.
EMPLOYEES = (
    ((246, 204, 164), (98, 62, 44), "short", (74, 122, 206), (58, 64, 96), "tie"),
    ((222, 168, 124), (44, 38, 54), "long", (212, 84, 96), (62, 56, 84), None),
    ((150, 98, 70), (36, 30, 42), "curly", (242, 186, 72), (74, 84, 116), "glasses"),
    ((250, 214, 180), (228, 128, 58), "spiky", (82, 164, 100), (92, 74, 62), None),
    ((240, 196, 156), (236, 204, 112), "bun", (152, 104, 196), (54, 58, 88), None),
    ((198, 140, 98), (62, 46, 44), "beard", (224, 224, 216), (84, 92, 110), "tie"),
    ((112, 72, 56), (46, 40, 58), "cap", (64, 172, 172), (48, 52, 78), None),
    ((248, 210, 178), (120, 92, 188), "long", (70, 74, 98), (112, 70, 90), "headphones"),
)


def draw_hair(c, y, style, hair, direction):
    light, dark = shade(hair, 26), shade(hair, -22)
    if direction == UP:
        c.rounded(9, y, 14, 11, hair)
        c.rect(11, y + 1, 7, 1, light)
        c.rect(10, y + 10, 12, 1, dark)
    elif direction == DOWN:
        c.rounded(9, y, 14, 5, hair)
        c.rect(9, y + 4, 2, 4, hair)
        c.rect(21, y + 4, 2, 4, hair)
        c.rect(11, y + 5, 4, 1, hair)
        c.rect(12, y + 1, 6, 1, light)
    else:
        c.rounded(9, y, 13, 5, hair)
        c.rect(9, y + 3, 6, 7, hair)
        c.rect(15, y + 5, 2, 1, hair)
        c.rect(11, y + 1, 6, 1, light)
        c.rect(9, y + 9, 5, 1, dark)

    if style == "long":
        if direction == UP:
            c.rounded(8, y + 5, 16, 11, hair)
            c.rect(10, y + 15, 12, 1, dark)
            c.rect(12, y + 7, 1, 6, light)
        elif direction == DOWN:
            c.rect(8, y + 4, 2, 11, hair)
            c.rect(22, y + 4, 2, 11, hair)
        else:
            c.rect(8, y + 4, 5, 12, hair)
            c.rect(8, y + 15, 5, 1, dark)
    elif style == "curly":
        for x in (8, 11, 14, 17, 20):
            c.rounded(x, y - 2, 4, 4, hair)
            c.dot(x + 1, y - 1, light)
        if direction in (DOWN, UP):
            c.rect(8, y + 1, 1, 6, hair)
            c.rect(23, y + 1, 1, 6, hair)
        else:
            c.rect(8, y + 1, 1, 7, hair)
    elif style == "spiky":
        for x, height in ((9, 2), (12, 3), (15, 4), (18, 3), (21, 2)):
            c.rect(x, y - height + 1, 2, height, hair)
            c.dot(x, y - height + 1, light)
    elif style == "bun":
        x = 13 if direction in (DOWN, UP) else 8
        c.rounded(x, y - 4, 6, 5, hair)
        c.rect(x + 1, y - 3, 2, 1, light)
    elif style == "cap":
        cap = RED
        c.rounded(9, y - 1, 14, 5, cap)
        c.rect(11, y, 5, 1, shade(cap, 36))
        if direction == DOWN:
            c.rect(9, y + 4, 14, 2, shade(cap, -44))
        elif direction == UP:
            c.rect(13, y + 3, 6, 1, WHITE)
        else:
            c.rect(16, y + 4, 9, 2, shade(cap, -44))


def draw_person(employee, direction, pose, frame):
    if direction == LEFT:
        return draw_person(employee, RIGHT, pose, frame).flipped()
    skin, hair, style, shirt, trousers, accessory = employee
    c = Canvas(TILE, TILE)
    step = {1: 1, 3: -1}.get(frame, 0) if pose == WALK else 0
    bob = 1 if step else 0
    if pose == IDLE and frame in (1, 2):
        bob = -1
    head, body = 7 - bob, 19 - max(bob, 0)
    skin_dark, shirt_dark = shade(skin, -34), shade(shirt, -30)
    shoes = DARKER

    # Legs. A lifted foot is two pixels shorter.
    if direction == RIGHT:
        spread = 3 * abs(step)
        c.rect(13 - spread // 2, 25, 4, 4, shade(trousers, -18))
        c.rect(15 + spread // 2, 25, 4, 4, trousers)
        c.rect(13 - spread // 2, 28, 5, 2, shoes)
        c.rect(15 + spread // 2, 28, 5, 2, shoes)
    else:
        left, right = (2 if step > 0 else 0), (2 if step < 0 else 0)
        c.rect(12, 25, 4, 4 - left, trousers)
        c.rect(17, 25, 4, 4 - right, shade(trousers, -12))
        c.rect(12, 28 - left, 4, 2, shoes)
        c.rect(17, 28 - right, 4, 2, shoes)
        c.rect(12, 24, 9, 2, trousers)

    # Body.
    if direction == RIGHT:
        c.rounded(12, body, 8, 7, shirt)
        c.rect(12, body + 5, 7, 1, shirt_dark)
    else:
        c.rounded(10, body, 12, 7, shirt)
        c.rect(11, body + 5, 10, 1, shirt_dark)
        if direction == DOWN:
            c.rect(14, body, 4, 1, skin_dark)
            if accessory == "tie":
                c.rect(15, body + 1, 2, 4, RED if shirt != RED else BLUE)

    # Arms.
    gesture = pose == TALK and frame in (1, 2)
    if direction == RIGHT:
        if gesture:
            c.rect(16, body + 1, 6, 2, shirt_dark)
            c.rect(21, body - (frame - 1), 3, 3, skin)
        else:
            swing = 3 * step
            c.rect(14 + swing, body + 1, 3, 4, shirt_dark)
            c.rect(14 + swing, body + 5, 3, 2, skin)
    elif pose == TYPE:
        left, right = (frame % 2), 1 - (frame % 2)
        c.rect(8, body + 1, 3, 4, shirt_dark)
        c.rect(21, body + 1, 3, 4, shirt_dark)
        c.rect(8, body - 1 + left, 3, 2, skin)
        c.rect(21, body - 1 + right, 3, 2, skin)
    else:
        c.rect(8, body + 1 + max(step, 0), 3, 4, shirt_dark)
        c.rect(8, body + 5 + max(step, 0), 3, 2, skin)
        if gesture:
            c.rect(21, body, 3, 3, shirt_dark)
            c.rect(22, body - 3 + frame, 3, 3, skin)
        else:
            c.rect(21, body + 1 + max(-step, 0), 3, 4, shirt_dark)
            c.rect(21, body + 5 + max(-step, 0), 3, 2, skin)

    # Head.
    if direction == RIGHT:
        c.rounded(9, head + 1, 13, 12, skin)
        c.rect(11, head + 12, 9, 1, skin_dark)
    else:
        c.rounded(9, head + 1, 14, 12, skin)
        c.rect(10, head + 12, 12, 1, skin_dark)
        c.rect(8, head + 7, 1, 3, skin)
        c.rect(23, head + 7, 1, 3, skin)
    if style == "beard":
        if direction == DOWN:
            c.rect(10, head + 10, 12, 3, hair)
            c.rect(9, head + 8, 2, 3, hair)
            c.rect(21, head + 8, 2, 3, hair)
        elif direction == RIGHT:
            c.rect(12, head + 10, 9, 3, hair)
            c.rect(11, head + 8, 3, 3, hair)
    draw_hair(c, head, style, hair, direction)

    # Face.
    blink = pose == IDLE and frame == 3
    eyes = {DOWN: (12, 18), RIGHT: (18,)}.get(direction, ())
    for x in eyes:
        if blink:
            c.rect(x, head + 9, 2, 1, skin_dark)
        else:
            c.rect(x, head + 7, 2, 3, OUTLINE)
            c.dot(x, head + 7, WHITE)
    if direction == DOWN and style != "beard":
        c.dot(11, head + 10, shade(skin, -18))
        c.dot(20, head + 10, shade(skin, -18))
    if pose == TALK and direction != UP:
        x = 15 if direction == DOWN else 19
        c.rect(x, head + 11, 2, 1 + frame % 2, (142, 48, 60))
    if accessory == "glasses" and direction != UP:
        for x in eyes:
            for px, py in ((-1, 0), (-1, 1), (-1, 2), (2, 0), (2, 1), (2, 2)):
                c.dot(x + px, head + 7 + py, DARK)
            c.rect(x - 1, head + 6, 4, 1, DARK)
        if direction == DOWN:
            c.rect(15, head + 7, 2, 1, DARK)
    if accessory == "headphones":
        c.rect(10, head - 1, 12, 1, CYAN)
        if direction == RIGHT:
            c.rounded(12, head + 5, 4, 5, CYAN)
        else:
            c.rect(7, head + 5, 2, 5, CYAN)
            c.rect(23, head + 5, 2, 5, CYAN)
    c.outline()
    c.under(7, 27, 18, 5)
    return c


def employee_sheet(employee):
    rows = [(direction, pose) for pose in (WALK, IDLE, TALK)
            for direction in (DOWN, LEFT, RIGHT, UP)] + [(UP, TYPE)]
    result = Canvas(TILE * FRAMES, TILE * len(rows))
    for row, (direction, pose) in enumerate(rows):
        for frame in range(FRAMES):
            result.paste(draw_person(employee, direction, pose, frame), frame * TILE, row * TILE)
    return result


# Room -----------------------------------------------------------------------

def floor_tile(base, joint):
    c = Canvas(TILE, TILE)
    c.rect(0, 0, TILE, TILE, base)
    for y in range(0, TILE, 8):
        c.rect(0, y, TILE, 1, shade(base, 10))
        c.rect(0, y + 7, TILE, 1, shade(base, -20))
        c.rect((joint + y * 2) % TILE, y, 1, 8, shade(base, -20))
        c.rect((joint + y * 2 + 9) % (TILE - 7), y + 3, 6, 1, shade(base, -8))
    return c


def wall_tile(lower):
    c = Canvas(TILE, TILE)
    paint = (204, 214, 214)
    c.rect(0, 0, TILE, TILE, paint)
    for x in range(0, TILE, 16):
        c.rect(x, 0, 1, TILE, shade(paint, -10))
    if lower:
        c.rect(0, 14, TILE, 18, (128, 148, 164))
        c.rect(0, 12, TILE, 2, WHITE)
        c.rect(0, 14, TILE, 1, (92, 110, 130))
        for x in range(0, TILE, 16):
            c.rect(x, 15, 1, 11, (108, 128, 146))
        c.rect(0, 26, TILE, 5, (84, 92, 112))
        c.rect(0, 26, TILE, 1, (116, 126, 146))
        c.rect(0, 31, TILE, 1, OUTLINE)
    else:
        c.rect(0, 0, TILE, 5, DARK)
        c.rect(0, 5, TILE, 2, STEEL)
        c.rect(0, 7, TILE, 1, shade(paint, -28))
    return c


def room_tiles():
    base = (218, 180, 134)
    return sheet([floor_tile(base, 5), floor_tile(shade(base, -5), 19),
                  wall_tile(False), wall_tile(True)])


def rug(base, trim):
    """Return a 3x3 grid of tiles: corners, edges and centre."""
    size = TILE * 3
    c = Canvas(size, size)
    c.rounded(2, 2, size - 4, size - 4, shade(base, -30))
    c.rect(4, 4, size - 8, size - 8, trim)
    c.rect(6, 6, size - 12, size - 12, base)
    for y in range(8, size - 8):
        for x in range(8, size - 8):
            if x % 8 == y % 8 == 0:
                c.dot(x, y, shade(base, 16))
            elif x % 8 == y % 8 == 4:
                c.dot(x, y, shade(base, -14))
    return c


# Props ----------------------------------------------------------------------

def desk(frame):
    """Frame 0 has a dark monitor. Frames 1 and 2 show scrolling code."""
    c = Canvas(96, 64)
    c.rect(6, 48, 6, 13, WOOD_DARK)
    c.rect(84, 48, 6, 13, WOOD_DARK)
    c.rect(12, 48, 72, 6, shade(WOOD_DARK, -24))
    c.rect(64, 46, 22, 14, WOOD)
    for y in (48, 54):
        c.rect(66, y, 18, 5, WOOD_LIGHT)
        c.rect(73, y + 2, 4, 1, WOOD_DARK)
    c.rounded(2, 30, 92, 16, WOOD_LIGHT)
    c.rect(3, 31, 90, 1, shade(WOOD_LIGHT, 28))
    c.rect(2, 42, 92, 5, WOOD)
    c.rect(3, 46, 90, 1, WOOD_DARK)
    # Monitor, keyboard and mouse.
    c.rect(44, 30, 8, 5, STEEL_DARK)
    c.rect(40, 34, 16, 2, STEEL_DARK)
    c.rounded(30, 6, 36, 25, STEEL_LIGHT)
    c.rect(32, 28, 32, 2, STEEL)
    c.rect(32, 8, 32, 19, DARKER)
    if frame:
        c.rect(32, 8, 32, 19, (30, 48, 76))
        code = (14, 22, 9, 18, 25, 12, 20)
        colors = (CYAN, YELLOW, GREEN_LIGHT, BLUE_LIGHT)
        for line in range(5):
            index = line + frame * 2
            c.rect(34 + index % 3 * 2, 10 + line * 3, code[index % 7], 1, colors[index % 4])
    else:
        c.rect(34, 10, 6, 1, STEEL_DARK)
        c.rect(34, 11, 3, 1, STEEL_DARK)
    c.dot(62, 29, GREEN_LIGHT if frame else RED)
    c.rounded(35, 37, 24, 5, PAPER)
    for x in range(37, 57, 2):
        c.dot(x, 38, STEEL)
        c.dot(x + 1, 40, STEEL)
    c.rounded(62, 38, 4, 5, WHITE)
    # Papers, mug and pencil pot.
    c.rect(9, 32, 14, 9, WHITE)
    c.rect(7, 34, 14, 8, PAPER)
    for y in (36, 38, 40):
        c.rect(9, y, 9, 1, STEEL)
    c.rounded(73, 32, 7, 8, RED)
    c.rect(74, 33, 5, 1, (90, 50, 44))
    c.rect(80, 34, 2, 3, RED)
    c.rect(85, 33, 5, 7, BLUE)
    c.rect(85, 28, 1, 5, YELLOW)
    c.rect(87, 27, 1, 6, GREEN)
    c.rect(89, 29, 1, 4, RED)
    c.outline()
    c.under(3, 55, 90, 9)
    return c


def chair():
    """The back covers the lower part of a seated employee."""
    c = Canvas(TILE, TILE)
    fabric = (72, 82, 116)
    c.rect(15, 24, 2, 4, STEEL_DARK)
    c.rect(9, 27, 14, 2, STEEL_DARK)
    c.rect(8, 28, 3, 2, DARKER)
    c.rect(21, 28, 3, 2, DARKER)
    c.rounded(8, 15, 16, 10, fabric)
    c.rect(10, 16, 12, 1, shade(fabric, 30))
    c.rect(10, 22, 12, 1, shade(fabric, -22))
    c.outline()
    c.under(6, 27, 20, 5)
    return c


DIGITS = ("111101101101111", "010110010010111", "111001111100111", "111001111001111",
          "101101111001001", "111100111001111", "111100111101111", "111001001001001",
          "111101111101111")


def desk_number(number):
    c = Canvas(16, 16)
    c.rounded(3, 3, 10, 10, YELLOW)
    c.rect(4, 11, 8, 1, shade(YELLOW, -50))
    for index, bit in enumerate(DIGITS[number]):
        if bit == "1":
            c.dot(6 + index % 3, 5 + index // 3, OUTLINE)
    c.outline()
    return c


def whiteboard():
    c = Canvas(128, 64)
    c.rounded(3, 9, 122, 44, STEEL_LIGHT)
    c.rect(6, 12, 116, 37, WHITE)
    c.rect(6, 48, 116, 1, PAPER)
    c.rect(20, 51, 88, 4, STEEL)
    # Three columns of sticky notes, like a to-do board.
    for column, (x, color) in enumerate(((12, RED), (49, YELLOW), (86, GREEN))):
        c.rect(x, 15, 26, 2, color)
        for row in range(3 - column % 2):
            note = ((250, 224, 118), (154, 212, 236), (246, 170, 178))[(row + column) % 3]
            left, top = x + row % 2 * 13, 20 + row // 2 * 13
            c.rect(left, top, 11, 11, note)
            c.rect(left + 2, top + 3, 7, 1, STEEL_DARK)
            c.rect(left + 2, top + 6, 5, 1, STEEL_DARK)
            c.rect(left, top + 10, 11, 1, shade(note, -36))
    c.rect(44, 14, 1, 32, PAPER)
    c.rect(81, 14, 1, 32, PAPER)
    for x, color in ((30, RED), (42, BLUE), (54, GREEN)):
        c.rect(x, 50, 8, 2, color)
    c.rect(88, 49, 12, 3, DARK)
    c.outline()
    return c


MORNING, DAY, EVENING, NIGHT = range(4)
# High sky, low sky, clouds, buildings, and which of their windows have light: 2 is each second one.
SKIES = (
    ((244, 178, 150), (252, 214, 168), (255, 236, 220), (150, 128, 158), 3),
    ((132, 200, 236), (168, 220, 238), WHITE, (100, 142, 178), 1),
    ((116, 84, 150), (240, 136, 104), (222, 150, 160), (78, 62, 106), 2),
    ((24, 28, 62), (38, 44, 88), None, (20, 22, 44), 2),
)


def window(look):
    high, low, cloud, building, lit = SKIES[look]
    c = Canvas(64, 64)
    c.rect(4, 11, 56, 38, WHITE)
    c.rect(7, 14, 50, 32, high)
    c.rect(7, 34, 50, 12, low)
    if look in (MORNING, EVENING):
        c.rect(7, 27, 50, 7, tuple((a + b) // 2 for a, b in zip(high, low)))
    if look == MORNING:
        c.ellipse(40, 27, 10, 10, (255, 240, 176))
    elif look == EVENING:
        c.ellipse(13, 28, 10, 10, (255, 206, 112))
    elif look == NIGHT:
        for x, y in ((11, 17), (18, 24), (25, 18), (36, 25), (53, 27), (28, 27), (38, 16)):
            c.dot(x, y, (226, 230, 255))
        c.ellipse(43, 16, 9, 9, (244, 240, 208))
        c.ellipse(41, 15, 8, 8, high)
    if cloud:
        for x, y, width in ((12, 18, 12), (38, 22, 14)):
            c.rounded(x, y, width, 4, cloud)
            c.rounded(x + 3, y - 2, width - 6, 4, cloud)
    number = 0
    for x, top, width in ((8, 36, 8), (17, 31, 7), (25, 38, 9), (36, 33, 8), (45, 37, 11)):
        c.rect(x, top, width, 46 - top, building)
        for y in range(top + 2, 45, 3):
            for column in (2, 5):
                number += 1
                if number % lit == 0:
                    c.dot(x + column, y, YELLOW)
    c.rect(31, 14, 2, 32, WHITE)
    c.rect(7, 29, 50, 2, WHITE)
    c.rect(2, 48, 60, 4, STEEL_LIGHT)
    c.outline()
    return c


def clock():
    """The face without hands. The code draws them for the time of day, around the pixel (15, 16)."""
    c = Canvas(TILE, TILE)
    c.ellipse(3, 4, 25, 25, STEEL_DARK)
    c.ellipse(5, 6, 21, 21, WHITE)
    for x, y, width, height in ((15, 7, 1, 2), (15, 24, 1, 2), (6, 16, 2, 1), (23, 16, 2, 1)):
        c.rect(x, y, width, height, STEEL_DARK)
    c.outline()
    return c


def door():
    c = Canvas(64, 64)
    c.rect(4, 6, 56, 57, WOOD_DARK)
    for x in (8, 33):
        c.rect(x, 10, 23, 53, WOOD)
        c.rect(x, 10, 23, 1, WOOD_LIGHT)
        c.rect(x + 4, 15, 15, 20, BLUE_LIGHT)
        c.rect(x + 6, 17, 3, 11, WHITE)
        c.rect(x + 4, 41, 15, 17, shade(WOOD, -18))
        c.rect(x + 4, 41, 15, 1, WOOD_DARK)
    c.rect(28, 38, 2, 5, YELLOW)
    c.rect(34, 38, 2, 5, YELLOW)
    c.outline()
    return c


def server_rack(frame):
    c = Canvas(64, 64)
    c.rounded(4, 5, 56, 55, DARK)
    c.rect(6, 6, 52, 2, shade(DARK, 30))
    for bay in (7, 34):
        c.rect(bay, 10, 23, 45, DARKER)
        for row in range(7):
            y = 11 + row * 6
            c.rect(bay + 1, y, 21, 5, (74, 80, 104))
            c.rect(bay + 1, y, 21, 1, (100, 108, 134))
            for slot in range(4):
                c.rect(bay + 3 + slot * 3, y + 2, 2, 1, DARKER)
            lit = (row * 3 + frame + bay) % 4
            c.rect(bay + 16, y + 2, 2, 1, GREEN_LIGHT if lit else GREEN_DARK)
            c.rect(bay + 19, y + 2, 2, 1, YELLOW if lit == 2 else BLUE)
    c.rect(8, 57, 48, 2, DARKER)
    c.outline()
    c.under(2, 54, 60, 10)
    return c


def printer(frame):
    """Frame 0 is idle. Frames 1 and 2 feed a page."""
    c = Canvas(64, 64)
    c.rect(8, 40, 48, 20, STEEL)
    for x in (10, 33):
        c.rect(x, 43, 21, 15, STEEL_LIGHT)
        c.rect(x + 8, 45, 5, 2, STEEL_DARK)
    c.rect(18, 8, 26, 10, WHITE)
    c.rect(20, 10, 22, 1, STEEL)
    c.rounded(8, 16, 48, 24, PAPER)
    c.rect(10, 17, 44, 2, WHITE)
    c.rect(10, 35, 44, 4, STEEL)
    c.rect(14, 26, 32, 4, DARK)
    c.rect(48, 21, 5, 4, BLUE_LIGHT if frame else DARK)
    c.rect(48, 27, 2, 2, GREEN_LIGHT)
    c.rect(51, 27, 2, 2, YELLOW if frame else STEEL_DARK)
    length = (3, 7, 12)[frame]
    c.rect(18, 28, 24, length, WHITE)
    for y in range(30, 28 + length - 1, 3):
        c.rect(21, y, 16, 1, STEEL)
    c.outline()
    c.under(5, 54, 54, 10)
    return c


def water_dispenser(frame):
    c = Canvas(TILE, 64)
    c.rounded(8, 4, 16, 21, (120, 188, 232))
    c.rect(10, 6, 3, 15, (196, 232, 248))
    c.rect(9, 6, 14, 2, (186, 224, 244))
    for x, y in (((17, 18), (20, 13)), ((18, 14), (15, 9)))[frame]:
        c.rect(x, y, 2, 2, WHITE)
    c.rect(11, 24, 10, 3, STEEL)
    c.rounded(6, 27, 20, 33, WHITE)
    c.rect(23, 28, 2, 31, STEEL_LIGHT)
    c.rect(9, 33, 14, 11, STEEL_DARK)
    c.rect(11, 34, 3, 4, BLUE)
    c.rect(18, 34, 3, 4, RED)
    c.rect(9, 43, 14, 2, DARK)
    c.rect(9, 49, 14, 8, STEEL_LIGHT)
    c.outline()
    c.under(3, 55, 26, 8)
    return c


def plant():
    c = Canvas(TILE, 64)
    leaves = ((13, 12, 7, 24), (5, 20, 10, 9), (18, 17, 10, 10), (3, 30, 12, 8),
              (18, 29, 11, 9), (9, 24, 14, 16))
    for index, (x, y, width, height) in enumerate(leaves):
        c.ellipse(x, y, width, height, (GREEN, GREEN_DARK, GREEN)[index % 3])
        c.rect(x + width // 2 - 1, y + 3, 1, height - 6, GREEN_LIGHT)
    c.rect(15, 38, 2, 6, WOOD_DARK)
    c.rounded(7, 43, 18, 5, (222, 128, 88))
    c.rect(9, 48, 14, 11, (196, 100, 70))
    c.rect(10, 48, 3, 10, (222, 128, 88))
    c.outline()
    c.under(4, 54, 24, 8)
    return c


def lamp(on):
    c = Canvas(TILE, 64)
    bright, stripe, edge = (YELLOW, (255, 232, 150), shade(YELLOW, -50)) if on else (
        (206, 196, 164), (222, 214, 186), (150, 140, 112))
    c.rect(15, 24, 2, 33, STEEL_DARK)
    c.rounded(9, 56, 14, 4, DARK)
    for row in range(14):
        half = 5 + row // 3
        c.rect(16 - half, 10 + row, half * 2, 1, bright if row % 5 else stripe)
    c.rect(8, 24, 16, 1, edge)
    c.outline()
    c.under(6, 55, 20, 7)
    return c


def light():
    """A warm pool of light in flat bands, drawn on top of the floor."""
    c = Canvas(96, 96)
    for inset, alpha in ((0, 14), (10, 26), (22, 40)):
        c.ellipse(inset, inset, 96 - 2 * inset, 96 - 2 * inset, (255, 236, 150, alpha))
    return c


def glow(width, height, color, levels):
    """Light for the light layer, in flat bands from the edge to the center. Black adds no light."""
    c = Canvas(width, height)
    c.rect(0, 0, width, height, (0, 0, 0))
    for band, level in enumerate(levels):
        x, y = width * band // (2 * len(levels)), height * band // (2 * len(levels))
        c.ellipse(x, y, width - 2 * x, height - 2 * y, tuple(round(channel * level) for channel in color))
    return c


def sofa():
    c = Canvas(96, 64)
    base = (206, 96, 92)
    c.rounded(4, 20, 88, 28, shade(base, -18))
    c.rect(6, 21, 84, 2, shade(base, 24))
    c.rect(47, 24, 1, 14, shade(base, -44))
    c.rounded(12, 38, 36, 14, base)
    c.rounded(48, 38, 36, 14, base)
    c.rect(14, 39, 32, 1, shade(base, 32))
    c.rect(50, 39, 32, 1, shade(base, 32))
    c.rect(8, 51, 80, 7, shade(base, -40))
    for x in (3, 83):
        c.rounded(x, 30, 10, 28, shade(base, 8))
        c.rect(x + 2, 31, 6, 1, shade(base, 38))
    c.rounded(18, 29, 13, 12, YELLOW)
    c.rect(20, 31, 6, 1, shade(YELLOW, 30))
    c.outline()
    c.under(2, 54, 92, 9)
    return c


def coffee_table():
    c = Canvas(64, TILE)
    c.rect(8, 20, 4, 9, WOOD_DARK)
    c.rect(52, 20, 4, 9, WOOD_DARK)
    c.rounded(4, 5, 56, 15, WOOD_LIGHT)
    c.rect(5, 18, 54, 4, WOOD)
    c.rect(6, 6, 52, 1, shade(WOOD_LIGHT, 28))
    c.rect(13, 9, 14, 8, BLUE)
    c.rect(15, 11, 8, 1, WHITE)
    c.rect(13, 16, 14, 1, WHITE)
    c.rounded(40, 7, 8, 8, WHITE)
    c.rect(41, 8, 6, 2, (110, 66, 46))
    c.outline()
    c.under(3, 23, 58, 8)
    return c


def box():
    """An open carton with the things of a fired employee. It stands on the lower edge of the image."""
    c = Canvas(TILE, TILE)
    carton = (200, 152, 98)
    # A plant, a rolled poster, and a mug look out of the box.
    c.rect(10, 15, 1, 5, GREEN_DARK)
    c.rect(8, 14, 2, 3, GREEN)
    c.rect(11, 13, 2, 3, GREEN_LIGHT)
    c.rect(10, 12, 1, 3, GREEN)
    c.rect(15, 11, 3, 9, PAPER)
    c.rect(15, 11, 1, 9, WHITE)
    c.rect(15, 14, 3, 1, RED)
    c.rect(20, 16, 3, 4, BLUE)
    c.rect(20, 16, 3, 1, BLUE_LIGHT)
    c.rect(7, 20, 18, 10, carton)
    c.rect(7, 20, 18, 2, shade(carton, 28))
    c.rect(7, 28, 18, 2, shade(carton, -34))
    c.rect(15, 22, 2, 8, shade(carton, 44))
    c.rect(9, 24, 4, 2, shade(carton, -70))
    c.rect(19, 24, 4, 2, shade(carton, -70))
    c.outline()
    return c


def badge(symbol):
    c = Canvas(TILE, TILE)
    fill = WHITE if symbol == "?" else YELLOW
    c.rounded(6, 4, 20, 18, fill)
    c.rect(13, 22, 6, 2, fill)
    c.rect(15, 24, 2, 2, fill)
    ink = BLUE if symbol == "?" else (196, 48, 56)
    if symbol == "?":
        c.rect(13, 7, 6, 2, ink)
        c.rect(11, 8, 3, 3, ink)
        c.rect(18, 8, 3, 4, ink)
        c.rect(15, 11, 4, 2, ink)
        c.rect(15, 12, 3, 3, ink)
    else:
        c.rect(14, 7, 4, 6, ink)
        c.rect(15, 13, 2, 2, ink)
    c.rect(15, 17, 2 if symbol == "!" else 3, 3, ink)
    c.outline()
    return c


def speech(dots):
    c = Canvas(TILE, TILE)
    c.rounded(4, 6, 24, 15, WHITE)
    c.rect(13, 21, 5, 2, WHITE)
    c.rect(14, 23, 2, 2, WHITE)
    for dot in range(dots):
        c.rect(9 + dot * 6, 12, 3, 3, DARK)
    c.outline()
    return c


HOURGLASS_INSETS = (0, 0, 1, 2, 3, 3, 2, 1, 0, 0)
SAND = (236, 170, 60)
GLASS = (206, 226, 238)


def hourglass(sand, turned=False):
    """A job runs. sand has the rows of the glass with sand. A turned glass lies on its side."""
    c = Canvas(TILE, TILE)
    c.rounded(6, 4, 20, 18, WHITE)
    c.rect(13, 22, 6, 2, WHITE)
    c.rect(15, 24, 2, 2, WHITE)

    def rect(x, y, width, height, color):
        # The glass is 12 pixels wide and 14 pixels high.
        if turned:
            c.rect(9 + y, 7 + x, height, width, color)
        else:
            c.rect(10 + x, 6 + y, width, height, color)

    for y in (0, 12):
        rect(0, y, 12, 2, WOOD_DARK)
    for row, inset in enumerate(HOURGLASS_INSETS):
        rect(1 + inset, 2 + row, 10 - 2 * inset, 1, DARK)
        rect(2 + inset, 2 + row, 8 - 2 * inset, 1, GLASS)
        if turned:
            # The sand lies on the lower side of the glass.
            depth = min(3, 8 - 2 * inset)
            rect(10 - inset - depth, 2 + row, depth, 1, SAND)
        elif row in sand:
            rect(2 + inset, 2 + row, 8 - 2 * inset, 1, SAND)
    c.outline()
    return c


def file_icons():
    """The icons of the files at the printer, in the order of Office_File_Kind in office_ui_window.h."""
    size = 16
    icons = [Canvas(size, size) for _ in range(10)]
    other, web, image, video, audio, text, pdf, data, code, archive = icons
    for page in (other, text, pdf):
        page.rect(3, 1, 10, 14, WHITE)
        page.rect(10, 1, 3, 3, (0, 0, 0, 0))
        page.rect(10, 1, 1, 3, STEEL)
        page.rect(10, 3, 3, 1, STEEL)
    for y, width in ((5, 6), (7, 6), (9, 4), (11, 6)):
        text.rect(5, y, width, 1, BLUE)
    pdf.rect(1, 6, 14, 7, RED)
    for x, rows in ((3, ("###", "# #", "###", "#  ", "#  ")), (7, ("## ", "# #", "# #", "# #", "## ")), (11, ("###", "#  ", "## ", "#  ", "#  "))):
        for y, row in enumerate(rows):
            for step, pixel in enumerate(row):
                if pixel == "#":
                    pdf.dot(x + step, 7 + y, WHITE)
    web.rect(1, 2, 14, 12, WHITE)
    web.rect(1, 2, 14, 3, BLUE)
    for x, color in ((2, RED), (4, YELLOW), (6, GREEN_LIGHT)):
        web.dot(x, 3, color)
    web.ellipse(4, 6, 8, 7, BLUE_LIGHT)
    web.rect(4, 9, 8, 1, BLUE)
    web.rect(7, 6, 2, 7, BLUE)
    image.rect(1, 2, 14, 12, WHITE)
    image.rect(2, 3, 12, 10, BLUE_LIGHT)
    image.rect(10, 4, 3, 3, YELLOW)
    for step in range(5):
        image.rect(5 - step, 7 + step, 2 + 2 * step, 1, GREEN)
    image.rect(9, 9, 3, 1, GREEN_DARK)
    image.rect(8, 10, 6, 1, GREEN_DARK)
    image.rect(2, 11, 12, 2, GREEN_DARK)
    image.rect(1, 2, 1, 12, WHITE)
    video.rect(1, 2, 14, 12, STEEL)
    video.rect(4, 3, 8, 10, DARKER)
    for y in (3, 6, 9, 12):
        for x in (2, 13):
            video.dot(x, y, DARKER)
    for step, height in enumerate((7, 5, 3, 1)):
        video.rect(6 + step, 5 + step, 1, height, WHITE)
    audio.rect(5, 2, 8, 3, CYAN)
    audio.rect(5, 2, 1, 10, CYAN)
    audio.rect(12, 2, 1, 9, CYAN)
    audio.ellipse(2, 10, 4, 4, CYAN)
    audio.ellipse(9, 9, 4, 4, CYAN)
    data.rect(1, 2, 14, 12, WHITE)
    data.rect(1, 2, 14, 3, GREEN)
    for y in (7, 10):
        data.rect(1, y, 14, 1, STEEL)
    for x in (5, 10):
        data.rect(x, 5, 1, 9, STEEL)
    code.rounded(1, 2, 14, 12, DARKER)
    for step, inset in enumerate((2, 1, 0, 1, 2)):
        code.rect(3 + inset, 6 + step, 2, 1, YELLOW)
        code.rect(11 - inset, 6 + step, 2, 1, YELLOW)
        code.dot(8 - (step > 2) + (step < 2), 6 + step, WHITE)
    archive.rect(1, 3, 6, 3, WOOD)
    archive.rect(1, 5, 14, 9, SAND)
    for step in range(4):
        archive.rect(8 + step % 2, 5 + step, 1, 1, DARK)
    archive.rect(8, 9, 2, 3, STEEL_LIGHT)
    for icon in icons:
        icon.outline()
    return sheet(icons)


def tool_icons():
    """The icons of the tool calls, in the order of Office_Icon in office_tool.h."""
    size = 16
    icons = [Canvas(size, size) for _ in range(12)]
    read, write, terminal, search, board, rack, print_, network, gear, memo, aside, directory = icons
    read.rect(3, 1, 8, 14, WHITE)
    read.rect(11, 4, 2, 11, WHITE)
    read.rect(11, 3, 1, 1, STEEL_LIGHT)
    read.rect(9, 1, 1, 4, STEEL)
    read.rect(9, 4, 4, 1, STEEL)
    for y, width in ((6, 6), (8, 6), (10, 4), (12, 6)):
        read.rect(5, y, width, 1, BLUE)
    write.rounded(1, 1, 14, 14, BLUE)
    write.rect(4, 1, 8, 5, STEEL_LIGHT)
    write.rect(9, 2, 2, 3, DARK)
    write.rect(3, 8, 10, 7, WHITE)
    write.rect(5, 10, 6, 1, STEEL)
    write.rect(5, 12, 6, 1, STEEL)
    terminal.rounded(1, 2, 14, 12, STEEL)
    terminal.rect(2, 4, 12, 9, DARKER)
    for x, y in ((4, 6), (5, 7), (6, 8), (5, 9), (4, 10)):
        terminal.dot(x, y, GREEN_LIGHT)
    terminal.rect(8, 10, 4, 1, GREEN_LIGHT)
    search.ellipse(1, 1, 10, 10, STEEL)
    search.ellipse(3, 3, 6, 6, BLUE_LIGHT)
    search.rect(4, 4, 2, 1, WHITE)
    for step in range(5):
        search.rect(9 + step, 9 + step, 2, 2, WOOD)
    board.rect(1, 2, 14, 10, WOOD)
    board.rect(2, 3, 12, 8, WHITE)
    for y, color in ((4, GREEN), (6, YELLOW), (8, RED)):
        board.rect(3, y, 2, 1, color)
        board.rect(6, y, 6, 1, STEEL_DARK)
    board.rect(4, 12, 2, 3, WOOD_DARK)
    board.rect(10, 12, 2, 3, WOOD_DARK)
    rack.rect(2, 1, 12, 14, STEEL_DARK)
    for y, color in ((2, GREEN_LIGHT), (6, GREEN_LIGHT), (10, YELLOW)):
        rack.rect(3, y, 10, 3, DARKER)
        rack.dot(4, y + 1, color)
        rack.dot(6, y + 1, CYAN)
        rack.rect(8, y + 1, 4, 1, STEEL)
    print_.rect(4, 1, 8, 5, WHITE)
    print_.rect(5, 3, 6, 1, STEEL)
    print_.rounded(1, 6, 14, 6, STEEL_LIGHT)
    print_.rect(2, 9, 12, 1, STEEL_DARK)
    print_.dot(12, 7, GREEN)
    print_.rect(4, 10, 8, 5, WHITE)
    print_.rect(5, 12, 6, 1, BLUE)
    network.rect(7, 5, 2, 4, STEEL)
    network.rect(3, 8, 10, 2, STEEL)
    network.rect(5, 1, 6, 5, BLUE)
    network.rect(6, 2, 4, 3, BLUE_LIGHT)
    for x in (1, 10):
        network.rect(x, 10, 5, 4, GREEN)
        network.rect(x + 1, 11, 3, 2, GREEN_LIGHT)
    gear.rect(6, 1, 4, 14, STEEL)
    gear.rect(1, 6, 14, 4, STEEL)
    for x, y in ((3, 3), (11, 3), (3, 11), (11, 11)):
        gear.rect(x, y, 2, 2, STEEL)
    gear.ellipse(3, 3, 10, 10, STEEL_LIGHT)
    gear.ellipse(6, 6, 4, 4, DARK)
    memo.rect(1, 3, 14, 10, PAPER)
    for step in range(6):
        memo.dot(2 + step, 4 + step, STEEL_DARK)
        memo.dot(13 - step, 4 + step, STEEL_DARK)
    memo.rect(1, 12, 14, 1, STEEL)
    aside.rounded(1, 2, 14, 9, WHITE)
    aside.rect(4, 11, 3, 1, WHITE)
    aside.rect(4, 12, 2, 1, WHITE)
    for x in (4, 7, 10):
        aside.rect(x, 6, 2, 2, BLUE)
    for x, y, color in ((1, 3, GREEN), (9, 3, YELLOW), (5, 6, BLUE)):  # Three employees.
        directory.rect(x + 1, y - 1, 4, 4, PAPER)
        directory.rect(x + 1, y - 2, 4, 2, WOOD_DARK)
        directory.rect(x, y + 3, 6, 5, color)
    for icon in icons:
        icon.outline()
    return sheet(icons)


def assets():
    result = {
        "room.png": room_tiles(),
        "rug_work.png": rug((112, 142, 176), (154, 180, 204)),
        "rug_lounge.png": rug((190, 116, 104), (232, 188, 132)),
        "desk.png": sheet([desk(frame) for frame in range(3)]),
        "desk_numbers.png": sheet([desk_number(number) for number in range(1, 9)]),
        "chair.png": chair(),
        "whiteboard.png": whiteboard(),
        "window.png": sheet([window(look) for look in (MORNING, DAY, EVENING, NIGHT)]),
        "clock.png": clock(),
        "door.png": door(),
        "server_rack.png": sheet([server_rack(frame) for frame in range(4)]),
        "printer.png": sheet([printer(frame) for frame in range(3)]),
        "water_dispenser.png": sheet([water_dispenser(frame) for frame in range(2)]),
        "plant.png": plant(),
        "lamp.png": sheet([lamp(on) for on in (False, True)]),
        "light.png": light(),
        "glow_lamp.png": glow(300, 260, (255, 206, 132), (0.10, 0.20, 0.31, 0.43, 0.56, 0.70, 0.86)),
        "glow_screen.png": glow(112, 84, (120, 170, 255), (0.14, 0.24, 0.36)),
        "glow_rack.png": glow(90, 80, (90, 220, 170), (0.12, 0.20, 0.30)),
        "sofa.png": sofa(),
        "coffee_table.png": coffee_table(),
        "box.png": box(),
        "tool_icons.png": tool_icons(),
        "file_icons.png": file_icons(),
        "badges.png": sheet([badge("?"), badge("!"), *(speech(dots) for dots in (1, 2, 3)),
                             hourglass((1, 2, 3, 4)), hourglass((2, 3, 4, 5, 8, 9)), hourglass((4, 7, 8, 9)), hourglass((), turned=True)]),
    }
    for index, employee in enumerate(EMPLOYEES, 1):
        result[f"employee_{index}.png"] = employee_sheet(employee)
    return result


def png_pixels(data):
    """Decode the header and pixels of a file that this script wrote.

    zlib versions can compress the same pixels differently, so --check does not compare files.
    """
    if data[:len(PNG_SIGNATURE)] != PNG_SIGNATURE:
        raise ValueError("not a PNG file")
    offset, header, body = len(PNG_SIGNATURE), b"", b""
    while offset < len(data):
        length, kind = struct.unpack_from(">I4s", data, offset)
        payload = data[offset + 8:offset + 8 + length]
        if kind == b"IHDR":
            header = payload
        elif kind == b"IDAT":
            body += payload
        offset += length + 12
    return header, zlib.decompress(body)


def main():
    parser = argparse.ArgumentParser(description="Generate the Office pixel art.")
    parser.add_argument("directory", nargs="?", type=Path, default=DEFAULT_DIRECTORY)
    parser.add_argument("--check", action="store_true",
                        help="compare the existing files with the generated pixels")
    options = parser.parse_args()
    generated = assets()
    if options.check:
        present = {path.name for path in options.directory.glob("*.png")}
        wrong = present ^ generated.keys()
        for name in present & generated.keys():
            if png_pixels((options.directory / name).read_bytes()) != png_pixels(
                    generated[name].png()):
                wrong.add(name)
        if wrong:
            sys.exit(f"Out of date: {', '.join(sorted(wrong))}")
        return
    options.directory.mkdir(parents=True, exist_ok=True)
    for name, canvas in generated.items():
        (options.directory / name).write_bytes(canvas.png())


if __name__ == "__main__":
    main()
