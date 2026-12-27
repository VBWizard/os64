#!/usr/bin/env python3
"""One deliberate break at a time to what a frame's script reads (IFRAME.md
F.9.5, F9f-1, the as-built paragraphs for a frame's reads, its view, its
document's Page and its canvas, and the observers' providers asked of a
frame's document, F9f-2a), against the scripted-page host's frames
cases: a mutant is CAUGHT when they fail, and MISSED when they pass,
which means a test is missing and gets written. A build failure is neither.

The shape is test_yonder_frame_scripts_mutants.py's: each mutant is applied
to the worktree's copy of its file, the frames cases are run with the frames
switch on (YONDER_FRAMES_ONLY=on runs every frames family but the scripts',
YONDER_FRAMES_ONLY=scripts runs those), and the file is put back from the
bytes read before the change, checked byte for byte, whatever happens. Run
it from a clean tree, through tools/mutants_parallel.py; the per-mutant
logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-frames-reads-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

Y = 'userland/apps/yonder/yonder.c'
V = 'userland/libdom/view.c'
C = 'userland/libdom/canvas.c'
CASES = ('YONDER_FRAMES=on YONDER_FRAMES_ONLY=on bash tools/test_yonder_scripts_host.sh && '
         'YONDER_FRAMES=on YONDER_FRAMES_ONLY=scripts bash tools/test_yonder_scripts_host.sh')

# (name, file, old, new, harness). Each breaks one rule a frame's reads
# keep; none supplies a replacement expectation.
mutants = [
    # A: the document's slot.
    ('slot-never-set', Y, '    if (doc != NULL && p->parent != NULL)\n        doc->embedder = p;',
                            '    if (0)\n        doc->embedder = p;', CASES),
    ('slot-kept-on-leave', Y, '    os64_html_document_t *old = p->way.doc;\n    if (old != NULL && old->embedder == p)\n        old->embedder = NULL;\n', '', CASES),
    ('slot-root-unchecked', Y, '        if (i == n)\n            p = NULL;', '        if (0)\n            p = NULL;', CASES),
    ('going-frame-unanswered', Y, '    return p != NULL && p->parent != NULL ? p : NULL;',
                                    '    return p != NULL && p->parent != NULL && !p->frame_going ? p : NULL;', CASES),
    # B: the view is the box in the parent's current layout.
    ('view-cache-stale', Y, '    if (given == c->frame_view_tree && s_ticks_moved == c->frame_view_ticks && zoom == c->frame_view_zoom)',
                              '    if (c->frame_view_tree != 0)', CASES),
    ('view-own-layout', Y, '    out->width = boxed ? css_whole(p->frame_view_w, p->frame_view_zoom) : 0;',
                             '    out->width = p->tree != NULL ? css_whole(p->laid_width, p->laid_zoom) : 0;', CASES),
    ('view-parent-not-current', Y, '        if (!script_current(width, height, READ_RECTS))\n            return false;\n        tree = g.page.tree;',
                                     '        tree = g.page.tree;', CASES),
    # A view read past the paint's depth makes nothing current.
    ('view-past-depth-current', Y, '    if (frame_depth(c) > FRAME_PAINT_DEPTH) {\n        frame_view_none(',
                                     '    if (0 && frame_depth(c) > FRAME_PAINT_DEPTH) {\n        frame_view_none(', CASES),
    # C: a read records only before the first step.
    ('view-stepped-ignored', V, 'if (dom->view.told_by_reads && !dom->view_stepped) dom->view_seen.width = v.width;',
                                  'if (dom->view.told_by_reads) dom->view_seen.width = v.width;', CASES),
    # D3: no mark for a dead host.
    ('view-mark-dead-host', Y, '    if (c->frame_view_owed || !yonder_scripts_alive(yonder_frame_member(c->frame_host)))',
                                 '    if (c->frame_view_owed)', CASES),
    # E: the visit only on touches.
    ('canvas-visit-every-read', Y, '    if (touches != p->canvas_visited_at) {', '    if (1) {', CASES),
    ('canvas-touch-uncounted', C, '    if (e->dom->cluster) e->dom->cluster->canvas_touches++;\n    else e->dom->canvas_touches++;',
                                    '    (void)0;', CASES),
    # F: the area.
    ('area-missed', Y, '            hit = element_in(frame, flow_hit(fr.tree, at_x, at_y, fr.scroll), at_x, at_y, NULL, NULL);',
                         '            const flow_box_t *b = flow_hit(fr.tree, at_x, at_y, fr.scroll);\n'
                         '            while (b != NULL && b->node == NULL)\n                b = b->parent;\n'
                         '            hit = b != NULL ? b->node : NULL;', CASES),
    # Codex 4: the view step paced as the root's.
    ('view-unpaced', Y, ': (frame_view_due(frame, pass_ms(clock)) && frame_view_turn(frame, what, out)) ||',
                          ': (frame->frame_view_owed && frame_view_turn(frame, what, out)) ||', CASES),
    # Codex R2 1: judging a frame's view step reads no clock.
    ('view-due-reads-clock', Y, '                                  yonder_scripts_view_due(m, now));',
                                  '                                  yonder_scripts_view_due(m, ((void)now, yonder_now_ms())));', CASES),
    # Codex R2 2: one door for every layout attempt, refusals standing.
    ('lay-out-no-refusal-door', Y, '    if (frame_refusal_holds(c, zoom) && box.w == c->frame_judged.w && box.h == c->frame_judged.h) {\n        c->motion_owed = c->motion_owed_tick = c->motion_owed_finish = false;\n        c->motion_carried = 0;\n        return;\n    }\n    // The box',
                                     '    if (0) {\n        c->motion_owed = c->motion_owed_tick = c->motion_owed_finish = false;\n        c->motion_carried = 0;\n        return;\n    }\n    // The box', CASES),
    # Codex R2 3: one place decides a frame's view changed.
    ('view-found-owes-nothing', Y, '    sheets_rejudge(c);\n    frame_view_owe(c);\n    frames_view_inside(c, zoom);\n}',
                                     '    sheets_rejudge(c);\n    frames_view_inside(c, zoom);\n}', CASES),
    # Codex R3 1: a view change carried to the frames inside.
    ('view-inside-uncarried', Y, '    frame_view_owe(c);\n    frames_view_inside(c, zoom);\n}',
                               '    frame_view_owe(c);\n    (void)frames_view_inside;\n}', CASES),
    ('view-parent-unclamped', Y, '    if (c->parent->parent != NULL && (c->parent->frame_view_w <= 0 || c->parent->frame_view_h <= 0))\n        box = ',
                                   '    if (0)\n        box = ', CASES),
    # Codex R3 2: a frame with nothing laid out answers each kind's empty success.
    ('unlaid-svg-throws', Y, 'return read_unlaid_answers(doc)?OS64_GEOMETRY_OK:OS64_GEOMETRY_ENGINE_ERROR;',
                               'return OS64_GEOMETRY_ENGINE_ERROR;', CASES),
    ('intersections-frame-refuses', Y, '    (void)cost;\n    const os64_html_document_t *doc = opaque;\n    if (doc != NULL && doc != page_doc(&g.page) && frame_of_doc(doc) != NULL) {',
                                         '    (void)cost;\n    const os64_html_document_t *doc = opaque;\n    if (0) {', CASES),
    ('resizes-frame-refuses', Y, 'os64_dom_geometry_stats_t *cost)\n{\n    const os64_html_document_t *doc = opaque;\n    if (doc != NULL && doc != page_doc(&g.page) && frame_of_doc(doc) != NULL) {',
                                   'os64_dom_geometry_stats_t *cost)\n{\n    const os64_html_document_t *doc = opaque;\n    if (0) {', CASES),
    ('unlaid-answers-nothing', Y,'    return doc != page_doc(&g.page) && frame_of_doc(doc) != NULL;\n}\n\nstatic bool view_scroll(',
                                    '    return (void)doc, false;\n}\n\nstatic bool view_scroll(', CASES),
    ('walk-view-unfound', Y, '    if (c->parent->tree != NULL)\n        frame_view_found(c, c->frame_boxless ?',
                               '    if (0)\n        frame_view_found(c, c->frame_boxless ?', CASES),
    # The earlier round's, at their present sites.
    ('boxless-throws', Y, '        else if (ready)\n            os64_memset(out, 0, sizeof(*out));',
                            '        else\n            ready = false;', CASES),
    ('refused-reads-old-tree', Y, '            if (k->frame_judged.refused)\n                return;\n            continue;',
                                    '            continue;', CASES),
    ('frame-scroll-refuses', Y, '        if (layout_current(opaque, &env, &cost->layouts, &cost->elapsed_us) == NULL)\n            return true;',
                                  '        if (layout_current(opaque, &env, &cost->layouts, &cost->elapsed_us) == NULL)\n            return page_root(frame) != &g.page;', CASES),
    ('unshown-size-unchecked', Y, '        if (k->tree == NULL || k->laid_width != box.w || k->laid_height != box.h || k->laid_zoom != zoom ||',
                                    '        if (k->tree == NULL || k->laid_zoom != zoom ||', CASES),
    ('view-owed-not-moved', Y, '    to->frames_view_owed = from->frames_view_owed;\n', '', CASES),
    ('backdrop-unjoined', Y, '        if (x1 - x0 < INT32_MAX && y1 - y0 < INT32_MAX) {\n            os64_gui_rect_t part = {(int32_t)x0, (int32_t)y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};\n            os64_gui_rect_t wide = flow_backdrop_damage(c->tree',
                               '        if (0 && x1 - x0 < INT32_MAX && y1 - y0 < INT32_MAX) {\n            os64_gui_rect_t part = {(int32_t)x0, (int32_t)y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};\n            os64_gui_rect_t wide = flow_backdrop_damage(c->tree', CASES),
    ('canvas-offscreen-seen', Y, '    if (frame && !frame_on_screen(p))\n        return CANVAS_OUT_OF_VIEW;',
                                   '    if (0 && frame && !frame_on_screen(p))\n        return CANVAS_OUT_OF_VIEW;', CASES),
    ('view-turn-skipped', Y, ': (frame_view_due(frame, pass_ms(clock)) && frame_view_turn(frame, what, out)) ||',
                               ': (0 && frame_view_due(frame, pass_ms(clock)) && frame_view_turn(frame, what, out)) ||', CASES),
    ('unheard-view-unpaid', Y, '            for (Page *c = (Page *)frames_next_in(root, root); root->frames_view_owed > 0 && c != NULL;',
                                 '            for (Page *c = (Page *)frames_next_in(root, root); 0 && root->frames_view_owed > 0 && c != NULL;', CASES),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harness in mutants:
    if args.only and args.only not in name:
        continue
    path = root / rel
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {rel}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', harness], cwd=root, stdout=out, stderr=out, timeout=2400)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {rel} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nframe reads mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
