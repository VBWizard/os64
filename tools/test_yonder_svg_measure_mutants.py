#!/usr/bin/env python3
"""One deliberate break at a time to getBBox's measure (svg.c's measure
scenes and measure_refuses, svg.h says the rules; yonder.c's provider and
the Page's scenes; libdom's door for a frame's element), against the
scripted-page host's SVG cases with the frames switch on
(YONDER_SVG_ONLY=1: the shapes, the refusal table, the scenes made while a
page streams, and a frame's element, the sanitized build's leak check
among them): a mutant is CAUGHT when they fail, MISSED when they pass,
which means a test is missing and gets written. A build failure is
neither. SVGRect's members and getBBox's brand are the DOM host's
(test_dom_mutants.py's `measure` set).

The shape is test_yonder_canvas_keep_mutants.py's, with a mutant allowed
several edits: each is applied to the worktree's copy of its file, the
cases are run, and the file is put back from the bytes read before the
change, checked byte for byte, whatever happens. Run it from a clean tree,
through tools/mutants_parallel.py; the per-mutant logs are in --logs.

A guard that another guard always stands in front of has no mutant here,
since breaking it alone changes nothing a case can see: the colour guard
behind a measure's property skip (a measure computes only display,
visibility, transform and text's own properties, so the colour it reads
is never used), the scene key's tree (a tree's generation is drawn from
one counter, so a new tree has a new generation), and in libdom the
retired owner's answer and the departed binding's provider (a gone window
is answered zeros before either is reached, and no script runs inside a
measure to retire its owner).

The scenes' byte cap has no mutant for another reason: the rows of texts'
tspans and links can reach it, but only past some 300,000 rows (a row is
56 bytes, the cap 16 MiB), a page far larger than these cases make.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-svg-measure-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SVG = 'userland/apps/yonder/svg.c'
YONDER = 'userland/apps/yonder/yonder.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
GEOMETRY = 'userland/libdom/svg_geometry.c'
CASES = 'YONDER_SVG_ONLY=1 YONDER_FRAMES=on bash tools/test_yonder_scripts_host.sh'

mutants = [
    # What a measure computes: geometry alone.
    ('measure-computes-paint', SVG, [('if (a->measuring && prop != GARB_DISPLAY && prop != GARB_VISIBILITY && prop != GARB_TRANSFORM &&\n'
                                      '                !text_property(prop))',
                                      'if (a->measuring && false && !text_property(prop))')]),
    ('measure-reads-overflow', SVG, [('if (a->measuring && prop != GARB_DISPLAY && prop != GARB_VISIBILITY && prop != GARB_TRANSFORM &&\n'
                                      '                !text_property(prop))',
                                      'if (a->measuring && prop != GARB_DISPLAY && prop != GARB_VISIBILITY && prop != GARB_TRANSFORM &&\n'
                                      '                !text_property(prop) && prop != GARB_OVERFLOW_X && prop != GARB_OVERFLOW_Y)')]),
    ('measure-bad-transform-refuses', SVG, [('                if (!a->measuring)\n                    return SVG_MALFORMED;',
                                             '                return SVG_MALFORMED;')]),
    ('measure-bad-transform-kept', SVG, [('                c->s.transform = identity;\n', '')]),
    ('measure-effects-refuse', SVG, [('sizeof(unsupported) / sizeof(unsupported[0]) && !a->measuring; ++i)',
                                      'sizeof(unsupported) / sizeof(unsupported[0]); ++i)')]),
    # measure_refuses and its three callers.
    ('measure-refuses-nothing', SVG, [('    if (!a->measuring || (status != SVG_UNSUPPORTED && status != SVG_MALFORMED))\n        return false;',
                                       '    if (a || (status != SVG_UNSUPPORTED && status != SVG_MALFORMED))\n        return false;')]),
    ('measure-refuses-limits', SVG, [('    if (!a->measuring || (status != SVG_UNSUPPORTED && status != SVG_MALFORMED))\n        return false;',
                                      '    if (!a->measuring || status == SVG_OK)\n        return false;')]),
    ('measure-use-host-unmarked', SVG, [('if (host != instance && host && !a->instances[host].refused)',
                                         'if (false && host != instance && host && !a->instances[host].refused)')]),
    ('measure-refused-shape-keeps-points', SVG, [('        *out = (svg_shape_t){.kind = SVG_SHAPE_POLYLINE, .points = {"", 0}};\n', '')]),
    ('measure-style-refusal-ends-measure', SVG, [('    if (measure_refuses(a, r->instance, status, MEASURE_REFUSED_OMITTED)) {',
                                                  '    if (false && measure_refuses(a, r->instance, status, MEASURE_REFUSED_OMITTED)) {')]),
    ('measure-refused-element-drawn', SVG, [('    if (measure_refuses(a, r->instance, status, MEASURE_REFUSED_OMITTED)) {\n'
                                             '        *out = svg_initial_style();\n        out->display = false;',
                                             '    if (measure_refuses(a, r->instance, status, MEASURE_REFUSED_OMITTED)) {\n'
                                             '        *out = svg_initial_style();\n        out->display = true;')]),
    ('measure-reference-refusal-ends-measure', SVG, [('    if (measure_refuses(a, r->instance, status, MEASURE_REFUSED_ITEM)) {\n        *source = 0;',
                                                      '    if (false && measure_refuses(a, r->instance, status, MEASURE_REFUSED_ITEM)) {\n        *source = 0;')]),
    # The table: its rows, its order, its reads.
    ('table-omitted-uncounted', SVG, [('        kept += a.instances[i].refused == MEASURE_REFUSED_OMITTED && !a.instances[i].instanced;',
                                       '        kept += 0;')]),
    ('table-keeps-instances', SVG, [('        kept += !a.instances[items[i].instance].instanced && items[i].kind != SVG_NODE_GLYPHS;',
                                     '        kept += items[i].kind != SVG_NODE_GLYPHS;'),
                                    ('        if (a.instances[items[i].instance].instanced || items[i].kind == SVG_NODE_GLYPHS)\n',
                                     '        if (items[i].kind == SVG_NODE_GLYPHS)\n')]),
    ('table-unsorted', SVG, [('        sort_entries(entries, made);', '        (void)sort_entries;')]),
    ('table-find-wrong-half', SVG, [('        if ((uintptr_t)s->entries[mid].node < (uintptr_t)n)\n            low = mid + 1;',
                                     '        if ((uintptr_t)s->entries[mid].node > (uintptr_t)n)\n            low = mid + 1;')]),
    ('read-refused-answered', SVG, [('        if (e && e->refused)\n            status = SVG_UNSUPPORTED;',
                                     '        if (false && e && e->refused)\n            status = SVG_UNSUPPORTED;')]),
    ('read-refused-ancestor-ignored', SVG, [('            if (held && held->refused) {', '            if (false && held && held->refused) {')]),
    ('read-refused-ancestor-takes-shapes', SVG, [('!e && up && node_kind(node) != SVG_NODE_PATH && !basic_shape(node);',
                                                  '!e && up;')]),
    # One item's box.
    ('box-use-xy-dropped', SVG, [('            box[0] += x, box[1] += y;', '            box[0] += 0 * x, box[1] += 0 * y;')]),
    ('box-empty-shape-unplaced', SVG, [('    if (b.empty && item->kind == SVG_NODE_SHAPE) {', '    if (false && b.empty && item->kind == SVG_NODE_SHAPE) {')]),
    ('box-ellipse-from-centre', SVG, [('box[0] = s->x - s->rx, box[1] = s->y - s->ry,', 'box[0] = s->x, box[1] = s->y,')]),
    ('left-out-display-none-measured', SVG, [('        if (keyword(winner(cascade, n, GARB_DISPLAY), "none"))\n            return SVG_OK;\n    if (texty)',
                                              '        if (false && keyword(winner(cascade, n, GARB_DISPLAY), "none"))\n            return SVG_OK;\n    if (texty)')]),
    ('left-out-zeros', SVG, [('    if (node_kind(node) != SVG_NODE_PATH && !basic_shape(node) && !texty)\n        return SVG_OK;\n    for (const os64_html_node_t *n = node;',
                              '    if (node)\n        return SVG_OK;\n    for (const os64_html_node_t *n = node;')]),
    # The scenes: when one is stale, what it holds, what it costs.
    ('scene-version-kept', SVG, [('t->version != version || ', '')]),
    ('scene-generation-kept', SVG, [('t->generation != generation || ', '')]),
    ('scene-zoom-kept', SVG, [('t->zoom != zoom ||', 'false ||')]),
    ('scene-size-kept', SVG, [('(t->root == root && (t->width != rb->content.w || t->height != rb->content.h))',
                               '(false && t->root == root && (t->width != rb->content.w || t->height != rb->content.h))')]),
    ('scene-ungenerated-kept', SVG, [('        if (!generation)\n            measure_drop(m, s);', '        if (false)\n            measure_drop(m, s);')]),
    ('scene-bytes-uncounted', SVG, [('        m->bytes += bytes;\n    } else if (storage) {', '        m->bytes += 0;\n    } else if (storage) {')]),
    # The provider and the Page's scenes.
    ('provider-limit-as-engine', YONDER, [('    case SVG_LIMIT:\n        return OS64_GEOMETRY_LIMIT;\n    case SVG_NO_MEMORY:\n        return OS64_GEOMETRY_NO_MEMORY;\n    case SVG_CANCELLED:\n        return OS64_GEOMETRY_CANCELLED;\n    default:\n        return OS64_GEOMETRY_ENGINE_ERROR;\n    }\n}\n\n// getComputedStyle',
                                           '    case SVG_LIMIT:\n        return OS64_GEOMETRY_ENGINE_ERROR;\n    case SVG_NO_MEMORY:\n        return OS64_GEOMETRY_NO_MEMORY;\n    case SVG_CANCELLED:\n        return OS64_GEOMETRY_CANCELLED;\n    default:\n        return OS64_GEOMETRY_ENGINE_ERROR;\n    }\n}\n\n// getComputedStyle')]),
    ('page-scenes-leaked', YONDER, [('    yonder_svg_measures_free(p->svg_measures);\n    p->svg_measures = NULL;\n', '    p->svg_measures = NULL;\n')]),
    ('stream-scenes-leaked', YONDER, [('    yonder_svg_measures_free(g.stream.page.svg_measures);\n', '')]),
    ('page-move-ledger-kept', YONDER, [('        yonder_svg_measures_ledger(to->svg_measures, &(os64_geometry_memory_t){to, svg_allocate, svg_free});',
                                        '        (void)svg_allocate;')]),
    ('binding-measure-unset', SCRIPTS, [('    os64_dom_set_svg_measure(s->dom, s->options.svg_measure, s->options.opaque);\n', '')]),
    # libdom's door, for a frame's element.
    ('door-gone-window-measured', GEOMETRY, [('if (owner == NULL || d_window_gone(owner)) return JS_UNDEFINED;',
                                              'if (owner == NULL) return JS_UNDEFINED;')]),
    ('door-provider-not-left', GEOMETRY, [('    d_provider_leave(owner);\n    owner->geometry_stats.layouts', '    owner->geometry_stats.layouts')]),
]

caught, missed, unbuilt = [], [], []
for name, rel, edits in mutants:
    if args.only and args.only not in name:
        continue
    path = root / rel
    original = path.read_bytes()
    text = original.decode()
    absent = [old for old, _ in edits if text.count(old) != 1]
    if absent:
        print(f'{name}: the text to break is not found once in {rel}', file=sys.stderr)
        unbuilt.append(name)
        continue
    for old, new in edits:
        text = text.replace(old, new)
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text)
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=2400)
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

print(f'\nyonder svg measure mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
