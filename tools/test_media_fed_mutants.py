#!/usr/bin/env python3
"""One deliberate break at a time to libmedia's fed media glue
(userland/libmedia/media_fed.c, and the quotas the track buffer takes from
it in media_track.c), against tools/test_media_fed_host.sh: a
mutant is CAUGHT when the suite fails, MISSED when it passes, which means a
test is missing and gets written. A build failure is neither.

The suite needs the pinned FFmpeg archive in OS64_FFMPEG_ARCHIVE
(userland/libav/manifest.json's archive_url). The shape is
test_media_fed_sound_mutants.py's: each mutant is applied to the tree's copy
of the file, the suite is run, and the file is put back from the bytes read
before the change, checked byte for byte, whatever happens. Run it through
tools/mutants_parallel.py (it needs no --with: the glue is in userland/); the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/media-fed-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

F = 'userland/libmedia/media_fed.c'
T = 'userland/libmedia/media_track.c'
CASES = 'bash tools/test_media_fed_host.sh "$OS64_FFMPEG_ARCHIVE"'

mutants = [
    # changeType's question (os64_media_fed_can_retype).
    ('can-retype-ignores-the-type', F,
     '    if (fed == 0 || buf == 0 || !os64_media_fed_type_supported(type))\n        return false;\n    media_fed_lock(fed);\n    bool can',
     '    if (fed == 0 || buf == 0 || type == 0)\n        return false;\n    media_fed_lock(fed);\n    bool can'),
    ('can-retype-takes-a-removed-buffer', F, 'bool can = listed(fed, buf);', 'bool can = true;'),
    # The retype (os64_media_fed_retype).
    ('retype-keeps-the-parser', F,
     '    os64_media_fragment_reset(&buf->parser);\n    os64_media_fragment_owe_init(&buf->parser);',
     '    os64_media_fragment_owe_init(&buf->parser);'),
    ('retype-owes-no-init', F, '    os64_media_fragment_owe_init(&buf->parser);\n', ''),
    ('retype-keeps-the-track-state', F,
     '    os64_media_buffer_reset_parser(&buf->track);\n    fed->ended = false;\n    result(buf, out);\n    ring(fed);          // the end is gone',
     '    fed->ended = false;\n    result(buf, out);\n    ring(fed);          // the end is gone'),
    ('retype-keeps-the-end', F,
     '    fed->ended = false;\n    result(buf, out);\n    ring(fed);          // the end is gone',
     '    result(buf, out);\n    ring(fed);          // the end is gone'),
    ('retype-drops-the-frames', F,
     '    os64_media_buffer_reset_parser(&buf->track);\n    fed->ended = false;\n    result(buf, out);',
     '    os64_media_buffer_reset_parser(&buf->track);\n    os64_media_buffer_remove(&buf->track, 0, OS64_MEDIA_TIME_MAX);\n'
     '    fed->ended = false;\n    result(buf, out);'),
    # The quota (os64_media_fed_quota, its spelling, and the track buffer's own quotas).
    ('a-quota-setter-is-ignored', F,
     '        b->track.quota_picture = fed->quota_picture;\n        b->track.quota_sound = fed->quota_sound;\n', ''),
    ('a-quota-of-0-is-not-the-default', F,
     'fed->quota_sound = sound_bytes ? sound_bytes : OS64_MEDIA_QUOTA_SOUND;', 'fed->quota_sound = sound_bytes;'),
    ('the-quotas-go-to-the-wrong-kinds', T,
     't->quota = t->kind == OS64_MEDIA_FRAGMENT_VIDEO ? b->quota_picture : b->quota_sound;',
     't->quota = t->kind == OS64_MEDIA_FRAGMENT_VIDEO ? b->quota_sound : b->quota_picture;'),
    ('a-buffer-before-its-init-is-held-to-the-default', T,
     'incoming > (b->quota_picture > b->quota_sound ? b->quota_picture : b->quota_sound)',
     'incoming > OS64_MEDIA_QUOTA_PICTURE'),
    ('the-spelling-takes-0', F, 'if (unit == 0 || n == 0 ||', 'if (unit == 0 ||'),
    ('the-spelling-takes-no-suffix', F, "*s == 'M' || *s == 'm' ? 1024u * 1024u : 0;", "*s == 'M' || *s == 'm' ? 1024u * 1024u : 1;"),
    ('the-spelling-takes-trailing-text', F, "if (bad == 0 && *p != '\\0')", "if (0 && bad == 0 && *p != '\\0')"),
    ('the-spelling-has-no-ceiling', F, 'n * unit > 4096ull * 1024 * 1024', '0'),
]

caught, missed, unbuilt = [], [], []
for name, target, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / target
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {target}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=900)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {target} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nmedia fed mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
