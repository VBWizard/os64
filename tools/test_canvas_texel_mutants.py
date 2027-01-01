#!/usr/bin/env python3
"""Break one image route rule at a time in a temporary copy of paint.c.

The oracle is the one run by bash tools/test_canvas_core.sh. Require a
passing baseline and an explicit failed comparison for a catch.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

mutants = [
    ('ignore-b', 'm->b != 0 || m->c != 0', 'm->c != 0'),
    ('ignore-c', 'm->b != 0 || m->c != 0', 'm->b != 0'),
    ('ignore-a', 'm->a == 1 && m->d == 1', 'm->d == 1'),
    ('ignore-d', 'm->a == 1 && m->d == 1', 'm->a == 1'),
    ('fractional-x', 'floor(m->tx) == m->tx && ', ''),
    ('fractional-y', ' && floor(m->ty) == m->ty', ''),
    ('huge-x', 'fabs(m->tx) <= 0x1p31 && ', ''),
    ('huge-y', 'fabs(m->ty) <= 0x1p31 &&', ''),
    ('nearest-filtered', 'if (!image->smoothing ||', 'if ('),
    ('ignore-clip', '!clipped && dest ==', 'dest =='),
    ('ignore-opacity', 'op.operation == DRAW2D_SOURCE_OVER && op.opacity == 65535', 'op.operation == DRAW2D_SOURCE_OVER'),
    ('ignore-operator', 'op.operation == DRAW2D_SOURCE_OVER && op.opacity == 65535', 'op.opacity == 65535'),
    ('wide-source', 'over && image->surface.format != DRAW2D_ARGB16_PREMULTIPLIED', 'over'),
    ('wide-destination', '!clipped && dest == DRAW2D_ARGB8_PREMULTIPLIED', '!clipped'),
    ('partial-store', 'cv == 255 && (p >> 24) == 255', '(p >> 24) == 255'),
    ('translucent-store', 'cv == 255 && (p >> 24) == 255', 'cv == 255'),
    ('skip-color', '!p || (straight && !(p >> 24))', '!(p >> 24)'),
    ('lower-clamp', 'if (center <= 0) return 0;', 'if (center <= 0) return extent - 1;'),
    ('upper-clamp', 'if (center >= extent) return extent - 1;', 'if (center >= extent) return 0;'),
    ('column', 'texel_index(map->a * ((double)origin_x + x + i + .5)', 'texel_index(map->a * ((double)origin_x + i + .5)'),
    ('row', 'texel_index(map->d * ((double)origin_y + y + .5)', 'texel_index(map->d * (y + .5)'),
    # To its loop's closing brace, which tells it from paint_scaled_over's.
    ('damage',
     'if (x + end > touched.x1) touched.x1 = x + end;\n            if (y < touched.y0) touched.y0 = y;\n'
     '            if (y + 1 > touched.y1) touched.y1 = y + 1;\n        }',
     'if (x + end > touched.x1) touched.x1 = x + end - 1;\n            if (y < touched.y0) touched.y0 = y;\n'
     '            if (y + 1 > touched.y1) touched.y1 = y + 1;\n        }'),
]

parser = argparse.ArgumentParser()
parser.add_argument('--only')
parser.add_argument('--logs', type=Path, default=Path('/tmp/canvas-texel-mutants'))
args = parser.parse_args()
args.logs.mkdir(parents=True, exist_ok=True)
root = Path(__file__).resolve().parent.parent
source = (root/'userland/libdraw2d/paint.c').read_text()
prefix, routes = source.split('draw2d_image_route_t draw2d_image_route(', 1)
prefix += 'draw2d_image_route_t draw2d_image_route('
driver = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"comparison failed: %s\n",#x); exit(1); } } while (0)
#include "test_draw2d_texels.inc"
int main(void) { texel_oracle(); return 0; }
'''
with tempfile.TemporaryDirectory() as tmp:
    paint = Path(tmp)/'paint.c'
    exe = Path(tmp)/'oracle'

    def run(name, text):
        paint.write_text(prefix + text)
        with (args.logs/(name+'.log')).open('w') as log:
            subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O1', '-ffp-contract=off',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-Iuserland/libdraw2d', '-Iuserland/libdraw2d/include',
                            '-Iuserland/libos64/include', '-Itools', str(paint), '-x', 'c', '-',
                            '-lm', '-o', str(exe)], cwd=root, input=driver, text=True, check=True,
                           stdout=log, stderr=log, timeout=120)
            result = subprocess.run([str(exe)], stdout=log, stderr=subprocess.STDOUT, timeout=120)
        return result.returncode

    if run('baseline', routes):
        raise SystemExit('baseline failed')
    caught = missed = 0
    for name, old, new in mutants:
        if args.only and args.only not in name:
            continue
        if routes.count(old) != 1:
            raise SystemExit(f'{name}: expected one match')
        code = run(name, routes.replace(old, new))
        if code == 1 and (args.logs/(name+'.log')).read_text().startswith('comparison failed:'):
            caught += 1
            print(f'{name}: caught', flush=True)
        else:
            missed += 1
            print(f'{name}: MISSED or unexpected failure', flush=True)
    print(f'Canvas image routes: {caught} caught, {missed} missed')
    raise SystemExit(int(missed != 0 or not caught))
