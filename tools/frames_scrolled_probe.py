#!/usr/bin/env python3
"""Judge screendumps of tools/pages/frames-scrolled.html in yonder (F.9.4).

    tools/frames_scrolled_probe.py <load.png> <frame.png> <moved.png> <page.png>

Four shots with frames = on: the page as loaded; then after the wheel over
frame #a; then after the wheel over frame #d, in a box moved by translate;
then after a notch over frame #c (scrolling=no). The page's red strip is
found in the first shot and the frames are judged at their places from it,
at the page's 1:1 scale (the black border where it should be says the
scale is right). Loaded: #a green with its bar over its right edge, #b
opened at #far (orange, no green), #c green to its right edge (no bar),
#d's border where the translate puts it and its bar. After the wheel over
#a: the page has not moved and #a's yellow begins higher than it did.
After the wheel over #d: the page has not moved, #d's yellow has come into
its view, and #a is as it was. After the notch over #c: the page has
scrolled (its strip is gone from its place) and #c still shows green
under its top border. Prints one line a judgement and exits 1 if any
fails.
"""
import sys
from PIL import Image

BLUE, BLACK, RED = (0x30, 0x50, 0xa0), (0, 0, 0), (0xe0, 0x20, 0x20)
GREEN, YELLOW, CYAN = (0x20, 0xc0, 0x20), (0xf0, 0xc0, 0x20), (0x20, 0xc0, 0xc0)
ORANGE, VIOLET = (0xff, 0x80, 0x00), (0x80, 0x20, 0xff)
BANDS = (GREEN, YELLOW, CYAN, ORANGE, VIOLET)
# Each frame's content box, from the page's origin: x, y, w, h.
# #d's is its wrapper's corner (430, 270) moved by (-10, 10), within its border.
A, B, C, D = (24, 34, 380, 400), (434, 34, 380, 100), (434, 154, 380, 100), (424, 284, 380, 160)

results = []


def judge(ok, what):
    results.append(ok)
    print(('PASS ' if ok else 'FAIL ') + what)


def origin(img):
    """The red strip's top-left: the page's (0, 0)."""
    px = img.load()
    w, h = img.size
    for y in range(h):
        for x in range(w - 200):
            if all(px[x + i, y][:3] == RED for i in range(0, 200, 10)):
                return x, y
    return None


def at(px, o, box, dx, dy):
    return px[o[0] + box[0] + dx, o[1] + box[1] + dy][:3]


def first_not_green(px, o, box, dx):
    """How far down `box` the column `dx` stops being green (its height if never)."""
    for dy in range(box[3]):
        if at(px, o, box, dx, dy) != GREEN:
            return dy
    return box[3]


def main():
    load, frame, moved, page = (Image.open(p).convert('RGB') for p in sys.argv[1:5])
    o = origin(load)
    judge(o is not None, 'loaded: the page is drawn, its red strip found')
    if o is None:
        return 1
    p = load.load()
    judge(at(p, o, A, -1, 100) == BLACK and at(p, o, A, 0, 100) != BLACK and at(p, o, B, 100, -1) == BLACK,
          'loaded: the frames\' borders are where the page puts them (scale 1:1)')
    judge(at(p, o, A, 100, 100) == GREEN and at(p, o, A, A[2] - 2, 100) not in BANDS,
          '#a: its document at the top, its bar over its right edge')
    judge(first_not_green(p, o, A, 100) == 300 and at(p, o, A, 100, 320) == YELLOW,
          '#a: unscrolled, its yellow 300px down')
    judge(at(p, o, B, 100, 20) == ORANGE and at(p, o, B, 100, B[3] - 20) == ORANGE,
          '#b: opened at its fragment, #far filling its view')
    judge(at(p, o, C, 100, 50) == GREEN and at(p, o, C, C[2] - 2, 50) == GREEN,
          '#c: scrolling=no, green to its right edge, no bar')
    # #d's view is short, so its thumb is short: it is judged near the top.
    judge(at(p, o, D, -1, 50) == BLACK and at(p, o, D, 0, 50) == GREEN and at(p, o, D, D[2] - 2, 5) not in BANDS
          and first_not_green(p, o, D, 100) == D[3],
          '#d: where the translate moves its box, green through its view, its bar over its right edge')

    f = frame.load()
    judge(origin(frame) == o, 'wheel over #a: the page did not move')
    turned = first_not_green(f, o, A, 100)
    judge(turned < 300 and at(f, o, A, 100, turned + 2) in BANDS[1:],
          '#a: scrolled by the wheel, its yellow now %dpx down' % turned)
    judge(at(f, o, B, 100, 20) == ORANGE and at(f, o, C, 100, 50) == GREEN,
          'wheel over #a: #b and #c unchanged')

    m = moved.load()
    judge(origin(moved) == o, 'wheel over #d: the page did not move')
    judge(first_not_green(m, o, D, 100) < D[3] and at(m, o, D, 100, D[3] - 4) in BANDS[1:],
          '#d: scrolled by the wheel through the translated box, its yellow now %dpx down'
          % first_not_green(m, o, D, 100))
    judge(first_not_green(m, o, A, 100) == turned, 'wheel over #d: #a unchanged')

    g = page.load()
    judge(page.load()[o[0] + 100, o[1] + 4][:3] != RED, 'wheel over #c: the page scrolled')
    # #c's content is the last band colour below a black run in a column
    # through #b and #c, past #d's right edge: below #b's bottom border is
    # the page's blue, below #c's bottom border the page's blue again.
    x = o[0] + C[0] + C[2] - 5
    last, prev = None, None
    for y in range(page.size[1]):
        c = g[x, y][:3]
        if prev == BLACK and c != BLACK and c in BANDS:
            last = c
        prev = c
    judge(last == GREEN, '#c: not scrolled by the wheel, green under its top border')
    return 0 if all(results) else 1


if __name__ == '__main__':
    sys.exit(main())
