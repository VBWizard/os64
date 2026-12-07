#!/usr/bin/env python3
"""Judge a screendump of tools/pages/frames-paint.html in yonder (F.9.3).

    tools/frames_paint_probe.py on|off <shot.png>

The page's colours are exact, so each frame is found by its colour inside
the page's blue, wherever the window and the zoom put it, and judged by
where its colours lie against
one another. `on` (frames = on): the same-origin frame green with its red
strip at its top; the transparent frame of the other port showing its
magenta strip with the page's blue under it inside its border; the nested
frame's cyan inside its parent frame's yellow; the turned frame violet with
its orange strip at its BOTTOM. `off` (frames = off): none of those colours,
and the stand-in's pale panel. Prints one line a judgement and exits 1 if
any fails.
"""
import sys
from PIL import Image

BLUE, BLACK = (0x30, 0x50, 0xa0), (0, 0, 0)
GREEN, RED = (0x20, 0xc0, 0x20), (0xe0, 0x20, 0x20)
MAGENTA = (0xc0, 0x20, 0xc0)
YELLOW, CYAN = (0xf0, 0xc0, 0x20), (0x20, 0xc0, 0xc0)
VIOLET, ORANGE = (0x80, 0x20, 0xff), (0xff, 0x80, 0x00)
PANEL = (0xf0, 0xf0, 0xf0)


def boxes(img, area=None):
    """Each colour of interest's bounding box and pixel count, inside `area`
    (x0, y0, x1, y1, inclusive) or the whole picture."""
    want = {BLUE, GREEN, RED, MAGENTA, YELLOW, CYAN, VIOLET, ORANGE, PANEL}
    found = {}
    w, h = img.size
    x0, y0, x1, y1 = area if area is not None else (0, 0, w - 1, h - 1)
    px = img.load()
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            c = px[x, y][:3]
            if c in want:
                b = found.get(c)
                if b is None:
                    found[c] = [x, y, x, y, 1]
                else:
                    b[0] = min(b[0], x); b[1] = min(b[1], y)
                    b[2] = max(b[2], x); b[3] = max(b[3], y); b[4] += 1
    return found


def main():
    mode, path = sys.argv[1], sys.argv[2]
    img = Image.open(path).convert('RGB')
    px = img.load()
    # The page's view is where its blue is: the window's own icons share
    # some of the frames' colours, so only the view is read.
    whole = boxes(img)
    view = whole.get(BLUE)
    b = boxes(img, tuple(view[:4])) if view is not None else whole
    results = []

    def judge(ok, what):
        results.append(ok)
        print(('PASS ' if ok else 'FAIL ') + what)

    def has(c, least=200):
        return c in b and b[c][4] >= least

    if mode == 'off':
        judge(not any(has(c, 50) for c in (GREEN, MAGENTA, YELLOW, CYAN, VIOLET, ORANGE)),
              'frames off: no frame document is drawn')
        judge(has(PANEL, 2000), 'frames off: the stand-in panels are drawn')
        judge(has(BLUE, 20000), 'frames off: the page itself is drawn')
        return 0 if all(results) else 1

    judge(has(GREEN) and has(RED), 'same origin: its green and its red strip are drawn')
    if has(GREEN) and has(RED):
        g, r = b[GREEN], b[RED]
        judge(r[3] + 1 == g[1] and r[0] == g[0] and r[2] == g[2] and px[r[0], r[1] - 1][:3] == BLACK,
              'same origin: the strip is at the top of its document, as wide as the box')
        judge(px[g[0] - 1, (g[1] + g[3]) // 2][:3] == BLACK and px[g[0], g[3] + 1][:3] == BLACK,
              'same origin: the document is cut to its content box, the border round it')
    judge(has(MAGENTA), 'cross origin: the transparent frame draws its strip')
    if has(MAGENTA):
        m = b[MAGENTA]
        below = px[(m[0] + m[2]) // 2, m[3] + 10][:3]
        judge(below == BLUE, 'cross origin: the page shows through the frame under its strip')
    judge(has(YELLOW) and has(CYAN), 'nested: the frame and the frame inside it are drawn')
    if has(YELLOW) and has(CYAN):
        y, c = b[YELLOW], b[CYAN]
        judge(y[0] < c[0] and y[1] < c[1] and c[2] < y[2] and c[3] < y[3],
              'nested: the inner frame lies inside its parent frame')
    judge(has(VIOLET) and has(ORANGE), 'turned: the turned frame and its strip are drawn')
    if has(VIOLET) and has(ORANGE):
        v, o = b[VIOLET], b[ORANGE]
        judge(o[1] == v[3] + 1 and o[0] == v[0] and o[2] == v[2] and px[o[0], o[3] + 1][:3] == BLACK,
              'turned: its strip is at the bottom, turned with its box')
    return 0 if all(results) else 1


if __name__ == '__main__':
    sys.exit(main())
