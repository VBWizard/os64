#!/usr/bin/env python3
"""Write tools/pages/png-damaged.html: PNGs with one thing wrong each, carried
in the page as data: addresses, and beside each what a person should see
(docs/design/pending/PNG_FORMS.md). Run it again after changing it."""
from pathlib import Path
import base64
import struct
import zlib

PAGES = Path(__file__).resolve().parent / "pages"
SIDE = 96
BANDS = [(204, 40, 40), (232, 136, 32), (236, 208, 48), (56, 160, 72), (48, 96, 200), (128, 64, 168)]
PASSES = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def chunk(kind, body=b"", wrong=0):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) ^ wrong)


def header(w, h, depth=8, colour=2, interlace=0):
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, colour, 0, 0, interlace))


def pixel(x, y):
    """Six bands, red at the top, and a white disc in the middle of them."""
    inside = (x - 47.5) ** 2 + (y - 47.5) ** 2 < 26 ** 2
    return (255, 255, 255) if inside else BANDS[y * 6 // SIDE]


def line(y, x0=0, dx=1):
    return b"\0" + bytes(v for x in range(x0, SIDE, dx) for v in pixel(x, y))


END = chunk(b"IEND")
HEAD = header(SIDE, SIDE)
ROWS = [line(y) for y in range(SIDE)]
RAW = b"".join(ROWS)
PACKED = zlib.compress(RAW, 9)
HALF = zlib.compress(b"".join(ROWS[:48]), 0)
# The first four passes: one pixel in each block of 2 by 4 or so.
COARSE = b"".join(line(y, x0, dx) for x0, y0, dx, dy in PASSES[:4] for y in range(y0, SIDE, dy))
WIDE = 100000
RAMP = zlib.compress(b"\0" + bytes(x * 256 // WIDE for x in range(WIDE)), 9)

LOADS, FAILS = f"loaded, {SIDE} by {SIDE}", "did not load"
CARDS = [
    ("Nothing wrong with it", HEAD + chunk(b"IDAT", PACKED) + END, LOADS,
     "Six bands of colour, red at the top and purple at the bottom, and a white disc in the middle. Compare the others with this one."),
    ("The file stops halfway", HEAD + chunk(b"IDAT", zlib.compress(RAW, 0))[:8 + len(HALF) - 4], LOADS,
     "The top half: red, orange and yellow, and the top half of the disc. Under them the striped paper shows through."),
    ("An early copy, coarse first, that stops", header(SIDE, SIDE, 8, 2, 1) + chunk(b"IDAT", zlib.compress(COARSE)) + END, LOADS,
     "The whole picture, but rough: the disc has a jagged edge made of small blocks. No stripes show."),
    ("A wrong checksum at the end", HEAD + chunk(b"IDAT", PACKED[:-1] + bytes([PACKED[-1] ^ 1]), 1) + END, LOADS,
     "The same as the first one."),
    ("No end, and other bytes after it", HEAD + chunk(b"IDAT", PACKED) + b"not a chunk at all", LOADS,
     "The same as the first one."),
    ("Its list of colours is missing", header(SIDE, SIDE, 8, 3) + chunk(b"IDAT", zlib.compress(bytes(SIDE * (SIDE + 1)))) + END, LOADS,
     "Only the striped paper: it loads, and has no colour to draw."),
    ("Its first lines are damaged", HEAD[:-1] + bytes([HEAD[-1] ^ 1]) + chunk(b"IDAT", PACKED) + END, FAILS,
     "No picture. The browser's own mark for a broken picture may be there."),
    ("100000 wide and 1 high, stretched", header(WIDE, 1, 8, 0) + chunk(b"IDAT", RAMP) + END, f"loaded, {WIDE} by 1",
     "A smooth run from black on the left to white on the right."),
]


def main():
    cards = []
    for title, data, told, see in CARDS:
        address = "data:image/png;base64," + base64.b64encode(data).decode()
        cards.append(f'<div class="card"><h2>{len(cards) + 1}. {title}</h2>\n'
                     f'<div class="paper"><img width="192" height="192" alt="" data-told="{told}" src="{address}"></div>\n'
                     f'<p>{see}</p><p class="told">Waiting for the picture.</p></div>\n')
    half = base64.b64encode(CARDS[1][1]).decode()
    cards.append(f'<div class="card"><h2>{len(cards) + 1}. Number 2 again, as a box\'s background</h2>\n'
                 f'<div class="paper"><div class="back" style="background-image:url(data:image/png;base64,{half})"></div></div>\n'
                 '<p>The same as number 2.</p></div>\n')
    page = '''<!doctype html>
<!-- Written by tools/generate_png_damaged_page.py: change that, and run it. -->
<html lang="en"><head><meta charset="utf-8"><title>Damaged PNGs</title>
<style>
body { margin:20px; background:#fff; color:#222; font:16px sans-serif; }
h1 { font-size:24px; margin:0 0 6px; } h2 { font-size:16px; margin:0 0 8px; }
.card { display:inline-block; vertical-align:top; width:250px; margin:0 12px 16px 0; padding:12px; border:1px solid #bbb; }
.paper { width:192px; height:192px; background:repeating-linear-gradient(45deg, #dde6ee 0 8px, #f7fafc 8px 16px); }
.paper img { display:block; }
.back { width:192px; height:192px; background-size:192px 192px; }
.card p { margin:8px 0 0; } .good { color:#17692b; } .bad { color:#b00020; font-weight:bold; }
</style></head><body>
<h1>Damaged PNGs</h1>
<p>There is nothing to click. Look at each square and compare it with the words under it.
The last line of a card is the page's own check of what the browser told it; it should be green.
The squares are drawn on striped paper, so stripes mean that nothing was drawn there.</p>
''' + "".join(cards) + '''<script>
for (const img of document.querySelectorAll("img")) {
  const line = img.closest(".card").querySelector(".told");
  const say = told => {
    const good = told === img.dataset.told;
    line.className = "told " + (good ? "good" : "bad");
    line.textContent = "The page was told: " + told + (good ? "." : ". It should have been: " + img.dataset.told + ".");
  };
  const judge = () => say(img.naturalWidth ? "loaded, " + img.naturalWidth + " by " + img.naturalHeight : "did not load");
  if (img.complete) judge(); else { img.onload = judge; img.onerror = judge; }
}
</script></body></html>
'''
    (PAGES / "png-damaged.html").write_text(page)


if __name__ == "__main__":
    main()
