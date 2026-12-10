#!/usr/bin/env python3
"""Judge a screendump of tools/pages/frames-lamplighter.html in yonder.

    tools/frames_mask_probe.py <shot.png>

One shot with frames = on, the game playing in its frame. The game draws
its keeper, rocks and boats as boxes cut by SVG masks (lamplighter.html),
so a frame that never sends for its masks' pictures hides them, and the
page's own checks, which read where the keeper is, still pass. This reads
the pixels instead:

- the keeper's body: its gradient runs from #ffe7a3 to #ff9f43, so its
  colours lie on one line in green and blue; its upper half (blue 110 to
  160) is judged, which no other colour of the harbour's lies on (the
  lantern ring's conic gradient stays below blue 93, the tower's and the
  lit lamps' pale yellows above 160). The game's header draws its title in
  the same gradient, on its own dark background, so a pixel counts only
  with the harbour's water beside it (WATER_REACH pixels in any direction);
- a rock: #41536f exactly, a colour the game gives rocks alone;
- a boat's hull (#b5543c), counted and printed, not judged: a level need
  not have a boat.

The keeper starts in the harbour's bottom-left tile: the shot must show
that corner of the frame.

Prints one line a judgement and exits 1 if any fails.
"""
import sys
from PIL import Image

KEEPER_MIN, ROCK_MIN = 20, 20
ROCK, HULL = (0x41, 0x53, 0x6f), (0xb5, 0x54, 0x3c)
WATER_REACH = 12

results = []


def judge(ok, what):
    results.append(ok)
    print(('PASS ' if ok else 'FAIL ') + what)


def keeper_body(c):
    """On the body's gradient, in its upper half."""
    r, g, b = c
    return r >= 248 and 110 <= b <= 160 and abs(g - (159 + 0.75 * (b - 67))) <= 5


def water(c):
    """The harbour's water: its gradient (#0d2c4f to #123a5c) under the
    swell's faint lines; the header's background (#0b1630) is darker in
    green and blue."""
    r, g, b = c
    return r <= 40 and 38 <= g <= 75 and 70 <= b <= 110


def near_water(img, x, y):
    w, h = img.size
    for dy in range(-WATER_REACH, WATER_REACH + 1, 2):
        for dx in range(-WATER_REACH, WATER_REACH + 1, 2):
            if 0 <= x + dx < w and 0 <= y + dy < h and water(img.getpixel((x + dx, y + dy))):
                return True
    return False


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    img = Image.open(sys.argv[1]).convert('RGB')
    width = img.size[0]
    keeper = rocks = hulls = 0
    for i, c in enumerate(img.getdata()):
        if keeper_body(c):
            keeper += near_water(img, i % width, i // width)
        elif c == ROCK:
            rocks += 1
        elif c == HULL:
            hulls += 1
    judge(keeper >= KEEPER_MIN, "the keeper's body is drawn (%d pixels of its gradient)" % keeper)
    judge(rocks >= ROCK_MIN, 'the rocks are drawn (%d pixels of their colour)' % rocks)
    print('NOTE boats: %d pixels of a hull' % hulls)
    return 0 if all(results) else 1


if __name__ == '__main__':
    sys.exit(main())
