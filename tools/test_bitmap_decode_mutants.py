#!/usr/bin/env python3
"""One deliberate break at a time to what a decode is charged: the figure a
file's header gives (libimage and its codecs), against
tools/test_image_memory_host.py, and the budget and the ownership of
createImageBitmap(blob)'s jobs, against tools/test_bitmap_decode_host.sh. A
mutant is CAUGHT when the suite fails, MISSED when it passes, which means a
test is missing and gets written. A build failure is neither.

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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/bitmap-decode-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

JOBS = 'userland/apps/yonder/bitmap_decode.c'
IMAGE = 'userland/libimage/image.c'
GIF = 'userland/libimage/gif.c'
PNG = 'userland/libpng/png.c'
JPEG = 'userland/libjpeg/port/decode.c'
WEBP = 'userland/libwebp/port/decode.c'
FIGURES = 'python3 tools/test_image_memory_host.py'
CASES = {JOBS: 'bash tools/test_bitmap_decode_host.sh', IMAGE: FIGURES, GIF: FIGURES, PNG: FIGURES, JPEG: FIGURES,
         WEBP: FIGURES}

mutants = [
    ('file-not-charged', JOBS, '.reserve = sizeof(*d) + length + memory', '.reserve = sizeof(*d) + memory'),
    ('figure-not-charged', JOBS, '.reserve = sizeof(*d) + length + memory', '.reserve = sizeof(*d) + length'),
    ('record-not-in-the-limit', JOBS, '*memory > BUDGET - sizeof(Decode) - *length', '*memory > BUDGET - *length'),
    ('file-not-in-the-limit', JOBS, '*memory > BUDGET - sizeof(Decode) - *length', '*memory > BUDGET - sizeof(Decode)'),
    ('worker-decodes-at-submit', JOBS, '    return create(false, bytes, length, memory);',
     '    Decode *d = create(false, bytes, length, memory);\n    if (d != NULL && d->input != NULL) decode(d);\n'
     '    return d;'),
    ('worker-in-the-windows-counts', JOBS, '    return create(false, bytes', '    return create(true, bytes'),
    ('worker-decodes-nothing', JOBS, '    if (d->input != NULL) decode(d);\n    return decoded', '    return decoded'),
    ('queued-files-unbounded', JOBS, """ ||
        length > BUDGET - __atomic_load_n(&s_decoder.inputs, __ATOMIC_ACQUIRE)""", ''),
    ('files-never-settle', JOBS,
     '    if (d->pooled) __atomic_sub_fetch(&s_decoder.inputs, d->length, __ATOMIC_RELEASE);\n', ''),
    ('files-settled-at-release', JOBS, '    os64_work_id_t id = d->id;\n    let_go(d);\n',
     '    os64_work_id_t id = d->id;\n    if (!__atomic_load_n(&d->finished, __ATOMIC_ACQUIRE)) {\n'
     '        __atomic_sub_fetch(&s_decoder.inputs, d->length, __ATOMIC_RELEASE);\n        d->length = 0;\n    }\n'
     '    let_go(d);\n'),
    ('file-charged-late', JOBS, """    if (pooled) __atomic_add_fetch(&s_decoder.inputs, length, __ATOMIC_ACQ_REL);
    d->input = os64_malloc(length);
""", """    d->input = os64_malloc(length);
    if (pooled) __atomic_add_fetch(&s_decoder.inputs, length, __ATOMIC_ACQ_REL);
"""),
    ('jobs-uncapped', JOBS, '__atomic_load_n(&s_decoder.jobs, __ATOMIC_ACQUIRE) == MAX_JOBS ||\n        ', ''),
    ('job-settled-at-release', JOBS, """    let_go(d);
    os64_work_cancel(s_decoder.pool, id);
""", """    __atomic_sub_fetch(&s_decoder.jobs, 1, __ATOMIC_RELEASE);
    let_go(d);
    os64_work_cancel(s_decoder.pool, id);
"""),
    ('picture-settled-when-read', JOBS, '? -1 : 0;\n    return decoded(d, pixels);\n',
     '? -1 : 0;\n    os64_work_cancel(s_decoder.pool, d->id);\n    return decoded(d, pixels);\n'),
    ('answered-before-it-ends', JOBS, 'if (!__atomic_load_n(&d->finished, __ATOMIC_ACQUIRE)) return',
     'if (0) return'),
    ('damaged-is-a-picture', JOBS, 'status == OS64_IMAGE_OK && told.why == NULL', 'status == OS64_IMAGE_OK'),
    ('window-hold-kept', JOBS, '    let_go(d);\n    os64_work_cancel(s_decoder.pool, id);\n',
     '    os64_work_cancel(s_decoder.pool, id);\n'),
    ('one-holder', JOBS, '    d->holders = 2;\n', ''),
    ('ppm-figure-short', IMAGE, """ppm_header(data, len, &head);
            if (status == OS64_IMAGE_OK)
                *bytes = (size_t)head.w * head.h * sizeof(uint32_t);""", """ppm_header(data, len, &head);
            if (status == OS64_IMAGE_OK)
                *bytes = (size_t)head.w * head.h * 3;"""),
    ('bmp-figure-short', IMAGE, """bmp_header(data, len, &head);
            if (status == OS64_IMAGE_OK)
                *bytes = (size_t)head.w * head.h * sizeof(uint32_t);""", """bmp_header(data, len, &head);
            if (status == OS64_IMAGE_OK)
                *bytes = (size_t)head.w * head.h * 3;"""),
    ('gif-tables-not-counted', GIF, ' * height * sizeof(uint32_t) + sizeof(gif_dictionary_t);',
     ' * height * sizeof(uint32_t);'),
    ('png-inflater-not-counted', PNG, '*bytes = pixels + rows + os64_zlib_memory();', '*bytes = pixels + rows;'),
    ('png-one-row', PNG, '*rows = info->max_row_size * 2u;', '*rows = info->max_row_size;'),
    ('jpeg-coefficients-not-counted', JPEG, 'if (jpeg_has_multiple_scans(j))', 'if (0)'),
    ('jpeg-figure-ignored', IMAGE, 'os64_jpeg_decode(data, len, 0, memory, &image)',
     'os64_jpeg_decode(data, len, 0, 0, &image)'),
    ('webp-planes-not-counted', WEBP, 'bytes += w * h * 6 + (', 'bytes += ('),
    ('webp-figure-ignored', IMAGE, 'os64_webp_decode(data, len, 0, memory, &image)',
     'os64_webp_decode(data, len, 0, 0, &image)'),
]

caught, missed, unbuilt = [], [], []
for name, source, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / source
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {source}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES[source]], cwd=root, stdout=out, stderr=out, timeout=240)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {source} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nbitmap decode mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
