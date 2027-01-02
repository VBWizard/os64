#!/usr/bin/env python3
"""One deliberate break at a time to a video lent to a canvas
(docs/design/pending/IMAGE_BITMAP.md, Slice 3): libmedia's still against
tools/test_media_player_fed_host.sh's stills, libdom's half against the DOM
host's `video-picture` part, yonder's pick against the scripts host's
`video-picture` group, and its session's origin against
tools/test_yonder_media_threads_host.sh. A mutant is CAUGHT when the suite
fails, MISSED when it passes, which means a test is missing and gets
written. A build failure is neither.

The stills need the pinned FFmpeg archive in OS64_FFMPEG_ARCHIVE
(userland/libav/manifest.json's archive_url).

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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/video-picture-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

PLAYER = 'userland/libmedia/media_player.c'
DOM = 'userland/libdom/media.c'
REPORT = 'userland/libdom/report.c'
CANVAS = 'userland/libdom/canvas_image.c'
BITMAP = 'userland/libdom/image_bitmap.c'
YONDER = 'userland/apps/yonder/yonder.c'
SESSION = 'userland/apps/yonder/media.c'
# Spelled as a quoted `tools/...` path: tools/mutants_parallel.py reads a
# flag's value (`--part video-picture`) only in that spelling, and runs a
# suite it read cut short as the worker's baseline, which then fails.
IN_DOM_SUITE = 'tools/test_dom_host.sh --part video-picture'
IN_DOM = 'bash ' + IN_DOM_SUITE
CASES = {PLAYER: 'STILLS=1 bash tools/test_media_player_fed_host.sh', DOM: IN_DOM, REPORT: IN_DOM,
         CANVAS: IN_DOM, BITMAP: IN_DOM,
         YONDER: 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=video-picture bash tools/test_yonder_scripts_host.sh',
         SESSION: 'bash tools/test_yonder_media_threads_host.sh'}

mutants = [
    # libmedia: the lock in the wait, the loan, the numbers, the last picture.
    ('wait-holds-the-lock', PLAYER, '        os64_lock_release(&p->lock);\n        (void)os64_sleep(1);\n'
     '        os64_lock_acquire(&p->lock);', '        (void)os64_sleep(1);'),
    ('lent-source-collected', PLAYER, '    if (f->source != NULL && f->source == p->lent)', '    if (false)'),
    ('lent-source-never-collected', PLAYER, '        p->lent_owed = false;\n        collect_add(&c, source);',
     '        p->lent_owed = false;'),
    ('lent-source-reconverted', PLAYER, ' && p->shown->source != p->lent &&', ' &&'),
    ('size-asked-meanwhile-forgotten', PLAYER, '    if (p->reconvert)\n        (void)os64_bell_ring(&p->picture_bell);'
     '     // a size asked meanwhile waited for the source\n', ''),
    ('same-picture-converted-again', PLAYER, '        if (p->shown->number == s->number)\n            break;\n', ''),
    ('reconversion-is-a-new-picture', PLAYER, 'number = shown_from->number;', 'number = ++p->numbered;'),
    ('scaler-kept-for-another-size', PLAYER,
     's->scaler == NULL || s->scaler_w != s->width || s->scaler_h != s->height', 's->scaler == NULL'),
    ('failed-player-lends', PLAYER, 'p->shown == NULL || p->failure != 0) {\n            os64_lock_release',
     'p->shown == NULL) {\n            os64_lock_release'),
    ('last-picture-dropped', PLAYER, '            p->last_unasked = e.handle;', '            frame_retire(p, e.handle, c);\n'
     '            p->last_unasked = NULL;'),
    ('size-told-since-forgotten', PLAYER,
     '        if (p->pic_w != 0 && (p->shown->w != p->pic_w || p->shown->h != p->pic_h)) {', '        if (false) {'),
    # libdom: which element lends, what is kept, charged, told and let go.
    ('failed-element-lends', DOM, 'm->dormant || m->error != 0 || m->ready < R_METADATA',
     'm->dormant || m->ready < R_METADATA'),
    ('kept-past-a-new-size', DOM, '    if (m->still != NULL && (m->still->lent.width != m->video_width || '
     'm->still->lent.height != m->video_height))\n        still_drop(dom, m);\n', ''),
    ('allocated-before-there-is-a-picture', DOM,
     '        if (host->still(host->opaque, m->session, &look) != OS64_DOM_MEDIA_STILL_READY) '
     'return OS64_DOM_IMAGE_PENDING;\n', '        (void)look;\n'),
    ('no-pixel-limit', DOM, '    if ((uint64_t)w * h > STILL_PIXELS) return "more pixels than one may hold";\n', ''),
    ('kept-from-the-first-ask', DOM, '    m->still->asked = true;\n', ''),
    ('kept-for-good', DOM, '    } else if (now >= m->still->asked_ms + STILL_KEPT_MS) {', '    } else if (now == UINT64_MAX) {'),
    ('asked-for-good', DOM, '        m->still->asked = false;\n', ''),
    ('parked-while-copied', DOM, ' || m->seeking || m->still != NULL)', ' || m->seeking)'),
    ('asked-again-in-a-task', DOM, '    if (m->still->task != *d_tasks(dom)) {', '    if (true) {'),
    ('one-picture-for-every-task', REPORT, '    ++*d_tasks(dom);\n', ''),
    ('converter-not-let-go', DOM,
     '        if (m->session != NULL && dom->media_provider.still_rest != NULL)\n'
     '            dom->media_provider.still_rest(dom->media_provider.opaque, m->session);\n', ''),
    ('no-turn-asked-for', DOM, 'if (m->still != NULL && m->still->asked_ms + STILL_KEPT_MS < next)', 'if (false)'),
    ('kept-past-the-session', DOM, '    still_drop(dom, m);\n    m->still_told = false;', '    m->still_told = false;'),
    ('refusal-told-every-ask', DOM, 'if (!m->still_told && dom->media_provider', 'if (dom->media_provider'),
    ('always-readable', DOM, 'view->origin_clean = lent->origin_clean;', 'view->origin_clean = true;'),
    ('refused-draw-throws', CANVAS, '||source_node->tag==OS64_HTML_TAG_VIDEO?JS_UNDEFINED:', '?JS_UNDEFINED:'),
    ('refused-bitmap-unusable', BITMAP,
     '        : status == OS64_DOM_IMAGE_REFUSED\n'
     '        ? refused(ctx, asked->as, "InvalidStateError", "The ImageBitmap could not be allocated.")\n'
     '        : unusable(ctx, asked);\n    d_image_return(&loan, &view);\n    return bitmap;\n}\n\nstatic JSValue from_canvas',
     '        : unusable(ctx, asked);\n    d_image_return(&loan, &view);\n    return bitmap;\n}\n\nstatic JSValue from_canvas'),
    ('bitmap-always-clean', BITMAP, '&(DBitmapSource){view.surface, false, view.origin_clean}, asked)\n'
     '        : status == OS64_DOM_IMAGE_REFUSED\n        ? refused(ctx, asked->as, "InvalidStateError", "The ImageBitmap',
     '&(DBitmapSource){view.surface, false, true}, asked)\n'
     '        : status == OS64_DOM_IMAGE_REFUSED\n        ? refused(ctx, asked->as, "InvalidStateError", "The ImageBitmap'),
    # yonder: who picks, the box told, the wake, the record, the origin. The
    # tree is built with unused names an error, so a mutant that takes the
    # only use of one away names it in a cast to void.
    ('picked-on-a-plane', YONDER, '    if (v != NULL && v->plane_state == OS64_MEDIA_PLANE_ON)\n        return;\n'
     '    int64_t blank', '    int64_t blank'),
    ('nothing-picked', YONDER, '    video_still_pick(session);\n', '    (void)video_still_pick;\n'),
    ('box-not-told', YONDER, '    if (v != NULL && changed)\n        video_frame_taken(v, &fr);', '    (void)changed;'),
    ('no-wake-for-the-kept', YONDER,
     '    deadline_offer(&d, yonder_scripts_media_next(g.page.scripts), PAST_FRAMES);\n', ''),
    ('refusal-not-on-the-record', YONDER, '    yonder_diag_failed(p != NULL ? frames_diag(p) : NULL, "video picture", said);\n',
     '    (void)p;\n'),
    ('opaque-response-readable', SESSION, '    if (got->type != WAY_TYPE_OPAQUE)\n        return;',
     '    (void)got;\n    return;'),
    ('file-readable-by-any', SESSION,
     'is_scheme(r->url, "file:") && (r->referrer == NULL || !is_scheme(r->referrer, "file://"))', 'false'),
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
                result = subprocess.run(['bash', '-c', CASES[source]], cwd=root, stdout=out, stderr=out, timeout=1500)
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
    built = re.search(r'\.(c|h|inc):\d+:\d+: error:', body) is None and 'undefined reference' not in body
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

print(f'\nvideo picture mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
