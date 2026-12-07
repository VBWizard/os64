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
  160) is judged, which no other colour of the game's lies on (the lantern
  ring's conic gradient stays below blue 93, the tower's and the lit
  lamps' pale yellows above 160);
- a rock: #41536f exactly, a colour the game gives rocks alone;
- a boat's hull (#b5543c), counted and printed, not judged: a level need
  not have a boat.

Prints one line a judgement and exits 1 if any fails.
"""
import sys
from PIL import Image

KEEPER_MIN, ROCK_MIN = 20, 20
ROCK, HULL = (0x41, 0x53, 0x6f), (0xb5, 0x54, 0x3c)

results = []


def judge(ok, what):
    results.append(ok)
    print(('PASS ' if ok else 'FAIL ') + what)


def keeper_body(c):
    """On the body's gradient, in its upper half."""
    r, g, b = c
    return r >= 248 and 110 <= b <= 160 and abs(g - (159 + 0.75 * (b - 67))) <= 5


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    img = Image.open(sys.argv[1]).convert('RGB')
    keeper = rocks = hulls = 0
    for c in img.getdata():
        if keeper_body(c):
            keeper += 1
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
