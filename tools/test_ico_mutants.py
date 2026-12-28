#!/usr/bin/env python3
"""One deliberate break at a time to the ICO decoder's rules
(userland/libimage/ico.c: which picture, what a header may say, where every
read ends, the caps, the allocation), against tools/test_ico_host.py: a mutant
is CAUGHT when the suite fails, MISSED when it passes, which means a test is
missing and gets written. A build failure is neither.

Each mutant is applied to the tree's copy of the file, the suite is run, and
the file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it through tools/mutants_parallel.py.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/ico-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SOURCE = 'userland/libimage/ico.c'
CASES = 'python3 tools/test_ico_host.py'

mutants = [
    # The directory.
    ('signature-takes-reserved', 'len >= 4 && d[0] == 0 && d[1] == 0 &&', 'len >= 4 &&'),
    ('signature-refuses-a-cursor', '(d[2] == 1 || d[2] == 2)', 'd[2] == 1'),
    ('directory-past-the-file', '(len - ICO_HEADER) / ICO_ENTRY < count', '(len - ICO_HEADER) / ICO_ENTRY + 1 < count'),
    ('short-header-read', '    if (len < ICO_HEADER)\n        return OS64_IMAGE_MALFORMED;\n', ''),
    ('entries-uncapped', '    if (count > ICO_ENTRIES)\n        return OS64_IMAGE_LIMIT;\n', ''),
    ('entries-one-fewer', 'if (count > ICO_ENTRIES)', 'if (count >= ICO_ENTRIES)'),
    ('zero-width-is-zero', '.w = e[0] != 0 ? e[0] : 256', '.w = e[0]'),
    ('zero-height-is-zero', '.h = e[1] != 0 ? e[1] : 256', '.h = e[1]'),
    ('no-depth-from-colours', '    } else if (out.bits == 0) {', '    } else if (false) {'),
    ('hot-spot-is-a-depth', '    if (d[2] == 2) {\n        out.bits = 0;\n    } else if', '    if'),
    ('cursor-depth-from-colours', '    if (d[2] == 2) {\n        out.bits = 0;\n    } else if (out.bits == 0) {',
     '    if (d[2] == 2)\n        out.bits = 0;\n    if (out.bits == 0) {'),
    ('zero-colours-is-none', 'uint32_t colours = e[2] != 0 ? e[2] : 256;', 'uint32_t colours = e[2];'),
    # Which picture.
    ('smallest-area', 'area != other ? area > other', 'area != other ? area < other'),
    ('fewest-bits', ': a->bits > b->bits;', ': a->bits < b->bits;'),
    ('last-among-equals', ': a->bits > b->bits;', ': a->bits >= b->bits;'),
    ('want-ignored', '    if (want != 0) {\n        uint32_t as', '    if (false) {\n        uint32_t as'),
    ('want-prefers-smaller', 'return as >= want ? as < bs : as > bs;', 'return as >= want ? as > bs : as > bs;'),
    ('want-smallest-of-the-small', 'return as >= want ? as < bs : as > bs;', 'return as < bs;'),
    ('want-one-over', '                return as >= want;', '                return as > want;'),
    ('want-shorter-side', 'as = a->w > a->h ? a->w : a->h, bs = b->w > b->h ? b->w : b->h', 'as = a->w, bs = b->w'),
    # The picture's header.
    ('dib-short-header-read', '    if (len < 12)\n        return OS64_IMAGE_MALFORMED;\n', ''),
    ('dib-header-past-the-file', '    if (head > len)\n        return OS64_IMAGE_MALFORMED;\n', ''),
    ('dib-odd-header-read', '    if (!core && head < 40)\n        return OS64_IMAGE_UNSUPPORTED;\n', ''),
    ('core-four-byte-colours', 'colour_bytes = core ? 3 : 4', 'colour_bytes = 4'),
    ('compressed-taken', '        if (le32(d + 16) != 0)\n            return OS64_IMAGE_UNSUPPORTED;      // run lengths, or masks for the colours\n', ''),
    ('both-rasters-counted', 'h = (top_down ? -h : h) / 2;', 'h = (top_down ? -h : h);'),
    ('top-down-ignored', 'bool top_down = h < 0;', 'bool top_down = false;'),
    ('zero-height', 'if (w <= 0 || h == 0)', 'if (w <= 0)'),
    ('wide-uncapped', 'if (w > ICO_SIDE || h > ICO_SIDE)', 'if (h > ICO_SIDE)'),
    ('high-uncapped', 'if (w > ICO_SIDE || h > ICO_SIDE)', 'if (w > ICO_SIDE)'),
    ('side-one-fewer', 'if (w > ICO_SIDE || h > ICO_SIDE)', 'if (w >= ICO_SIDE || h >= ICO_SIDE)'),
    ('any-depth', 'if (bpp != 1 && bpp != 2 && bpp != 4', 'if (false && bpp != 1 && bpp != 2 && bpp != 4'),
    # The bytes.
    ('palette-past-the-file', '        if (left < (size_t)colours * colour_bytes)\n            return OS64_IMAGE_MALFORMED;\n', ''),
    ('palette-any-count', 'if (colours == 0 || colours > 1u << bpp)', 'if (colours == 0)'),
    ('raster-past-the-file', '    if (left < stride * high)\n        return OS64_IMAGE_MALFORMED;\n', ''),
    ('raster-one-short', 'if (left < stride * high)', 'if (left + 1 < stride * high)'),
    ('stride-unpadded', '((size_t)wide * bpp + 31) / 32 * 4,', '((size_t)wide * bpp + 7) / 8,'),
    ('mask-past-the-file', 'const uint8_t *hidden = under < mask_rows ?', 'const uint8_t *hidden = mask_rows != 0 ?'),
    ('mask-as-the-colours-go', 'mask + (size_t)under * mask_stride', 'mask + (size_t)y * mask_stride'),
    ('mask-from-the-top', 'mask + (size_t)under * mask_stride', 'mask + (size_t)(high - 1 - under) * mask_stride'),
    ('low-pixel-first', '(8u - bpp - (bit & 7u))', '(bit & 7u)'),
    ('green-not-widened', '(g << 3 | g >> 2)', '(g << 3)'),
    ('mask-ignored', 'if (hidden != NULL && mask_bit(hidden, x))', 'if (false && mask_bit(hidden, x))'),
    ('mask-over-alpha', '            if (bpp == 32) {\n', '            if (bpp == 32 && !(hidden != NULL && mask_bit(hidden, x))) {\n'),
    ('mask-low-bit-first', '(7u - (x & 7u))', '(x & 7u)'),
    ('index-past-the-palette', '                if (index < colours) {          // past the palette is black\n', '                {\n'),
    ('blue-and-red', "rgb = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);",
     "rgb = (b << 3 | b >> 2) << 16 | (g << 3 | g >> 2) << 8 | (r << 3 | r >> 2);"),
    # The entry's place, the PNG and the tries.
    ('offset-past-the-file', 'if (e->at > len || e->size > len - e->at)', 'if (e->size > len)'),
    ('size-unchecked', 'if (e->at > len || e->size > len - e->at)', 'if (e->at > len)'),
    ('png-magic-past-the-file', 'if (left < 8 || le32(p)', 'if (le32(p)'),
    ('png-uncapped', 'os64_png_decode(p, left, ICO_PIXELS, &image)', 'os64_png_decode(p, left, 0, &image)'),
    ('tries-uncapped', 'n < ICO_TRIES', 'n < (int)ICO_ENTRIES'),
    ('one-try', 'n < ICO_TRIES', 'n < 1'),
    ('last-refusal-told', '        if (first == OS64_IMAGE_OK)\n            first = status;', '        first = status;'),
    ('same-picture-again', '        tried[chosen / 64] |= (uint64_t)1 << (chosen % 64);\n', ''),
    ('no-memory-tries-the-next', 'if (status == OS64_IMAGE_OK || status == OS64_IMAGE_NO_MEMORY)', 'if (status == OS64_IMAGE_OK)'),
    ('no-memory-unchecked', '    if (pixels == NULL)\n        return OS64_IMAGE_NO_MEMORY;\n', ''),
]

caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / SOURCE
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {SOURCE}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=120)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {SOURCE} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = re.search(r'\.(c|h):\d+:\d+: error:', body) is None and 'undefined reference' not in body
    if not built:
        unbuilt.append(name)
        verdict = 'did not build'
    elif code != 0:
        caught.append(name)
        verdict = 'caught'
    else:
        missed.append(name)
        verdict = 'MISSED'
    print(f'{name}: {verdict}', flush=True)

print(f'\nico mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
