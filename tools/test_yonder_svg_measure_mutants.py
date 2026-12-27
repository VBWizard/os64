#!/usr/bin/env python3
"""One deliberate break at a time to SVG's measure (svg.c's measure
scenes, measure_refuses and kept geometry, svg.h says the rules; yonder.c's
provider and the Page's scenes; libdom's door for a frame's element;
libsvg's stroked outline; a dash under pathLength, in the picture and in
the outline), against the scripted-page host's SVG cases with the frames
switch on (YONDER_SVG_ONLY=1: the shapes, the refusal table, the scenes
made while a page streams, the outline's captured pages, and a frame's
element, the sanitized build's leak check among them); a row marked 'text'
(a text's box, length and characters, the kept geometry, and what is drawn)
runs the SVG host instead, whose cases lay text out with real faces, which
the scripted host has none of, count what the kept geometry was made from,
and read the picture's pixels; a row marked 'paint' runs libsvg's painting
suite, which refuses a render its memory one allocation at a time. A mutant
is CAUGHT when its cases fail,
MISSED when they pass, which means a test is missing and gets written. A
build failure is neither. The DOM members, SVGRect and SVGPoint are the DOM
host's (test_dom_mutants.py's `measure` set).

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
one counter, so a new tree has a new generation), a left-out shape's
refusal of a character read (a shape's geometry answers no characters
either), and in libdom the
retired owner's answer and the departed binding's provider (a gone window
is answered zeros before either is reached, and no script runs inside a
measure to retire its owner).

The scenes' byte cap has no mutant for another reason: the rows of texts'
tspans and links and their characters' records can reach it, but only
past some 100,000 rows or 350,000 characters (a row is 168 bytes, a record
48, the cap 16 MiB), a page far larger than these cases make.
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
OUTLINE = 'userland/libsvg/measure.c'
STROKE = 'userland/libsvg/stroke.c'
PATH = 'userland/libsvg/path.c'
PAINT = 'userland/libsvg/paint.c'
CUTTER = 'userland/libdraw2d/stroke.c'
CASES = 'YONDER_SVG_ONLY=1 YONDER_FRAMES=on bash tools/test_yonder_scripts_host.sh'
# The SVG host's run for a 'text' row, its builds under the tree's own tmp/
# (ignored by git; a mutants_parallel worker's TMPDIR). Spelled whole and
# quoted from `tools/` because that is the form mutants_parallel reads a
# suite's arguments in, for its baseline.
TEXT_CASES = 'tools/test_svg_core.py --yonder --output tmp/yonder-svg-measure-text'
# libsvg's own painting suite for a 'paint' row, spelled the same way.
PAINT_CASES = 'tools/test_svg_core.py --paint --output tmp/yonder-svg-measure-paint'

mutants = [
    # What a measure computes: geometry alone.
    ('measure-computes-paint', SVG, [('prop != GARB_TRANSFORM && !text_property(prop))',
                                      'prop != GARB_TRANSFORM && !text_property(prop) && false)')]),
    ('measure-reads-overflow', SVG, [('prop != GARB_TRANSFORM && !text_property(prop))',
                                      'prop != GARB_TRANSFORM && !text_property(prop) && prop != GARB_OVERFLOW_X && '
                                      'prop != GARB_OVERFLOW_Y)')]),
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
    ('left-out-zeros', SVG, [('    if ((node_kind(node) != SVG_NODE_PATH && !basic_shape(node) && !texty) || (q && !texty))\n        return SVG_OK;',
                              '    if (node)\n        return SVG_OK;')]),
    # The scenes: when one is stale, what it holds, what it costs.
    ('scene-version-kept', SVG, [('t->version != version || ', '')]),
    ('scene-generation-kept', SVG, [('t->generation != generation || ', '')]),
    ('scene-zoom-kept', SVG, [('t->zoom != zoom ||', 'false ||')]),
    ('scene-size-kept', SVG, [('(t->root == root && (t->width != rb->content.w || t->height != rb->content.h))',
                               '(false && t->root == root && (t->width != rb->content.w || t->height != rb->content.h))')]),
    ('scene-ungenerated-kept', SVG, [('        if (!generation)\n            measure_drop(m, s);', '        if (false)\n            measure_drop(m, s);')]),
    ('scene-bytes-uncounted', SVG, [('        m->bytes += bytes;\n    } else if (storage) {', '        m->bytes += 0;\n    } else if (storage) {')]),
    # The provider and the Page's scenes.
    ('provider-limit-as-engine', YONDER, [('    case SVG_LIMIT:\n        return OS64_GEOMETRY_LIMIT;\n',
                                           '    case SVG_LIMIT:\n        return OS64_GEOMETRY_ENGINE_ERROR;\n')]),
    ('page-scenes-leaked', YONDER, [('    yonder_svg_measures_free(p->svg_measures);\n    p->svg_measures = NULL;\n', '    p->svg_measures = NULL;\n')]),
    ('stream-scenes-leaked', YONDER, [('    yonder_svg_measures_free(g.stream.page.svg_measures);\n', '')]),
    ('page-move-ledger-kept', YONDER, [('        yonder_svg_measures_ledger(to->svg_measures, &(os64_geometry_memory_t){to, svg_allocate, svg_free});',
                                        '        (void)svg_allocate;')]),
    ('binding-measure-unset', SCRIPTS, [('    os64_dom_set_svg_measure(s->dom, s->options.svg_measure, s->options.opaque);\n', '')]),
    # libdom's door, for a frame's element.
    ('door-gone-window-measured', GEOMETRY, [('if (owner == NULL || d_window_gone(owner)) return JS_UNDEFINED;',
                                              'if (owner == NULL) return JS_UNDEFINED;')]),
    ('door-provider-not-left', GEOMETRY, [('    d_provider_leave(owner);\n    owner->geometry_stats.layouts', '    owner->geometry_stats.layouts')]),
    # A text's measure, against the SVG host's faces ('text').
    ('text-measure-skips-letter-spacing', SVG, [('prop == GARB_LETTER_SPACING || prop == GARB_WHITE_SPACE',
                                                 'false || prop == GARB_WHITE_SPACE')], 'text'),
    ('text-measure-omits-effects', SVG, [('(!w->a->measuring && text_effect_refused(w->a, n))',
                                          '(text_effect_refused(w->a, n))')], 'text'),
    ('text-box-advance-ignored', SVG, [('x1 = fmax(x1, gx + v.glyphs[i].advance_x / 64.0 * scale);',
                                        'x1 = fmax(x1, gx);')], 'text'),
    ('text-length-back-counts', SVG, [('        l->length += fmax(0, p->advance);', '        l->length += p->advance;')], 'text'),
    ('text-span-length-dropped', SVG, [('        *length += inner_length;', '        *length += 0 * inner_length;')], 'text'),
    ('text-span-box-max-for-min', SVG, [('fmin(box->min_x, inner.min_x)', 'fmax(box->min_x, inner.min_x)')], 'text'),
    ('text-row-length-unset', SVG, [('            entries[made].length = l->length;', '            entries[made].length = 0;')], 'text'),
    ('text-root-font-unzoomed', SVG, [('                 .root_font_px = box->style->font_size / (double)FLOW_UNITS_PER_PX * 1000 / zoom,\n'
                                       '                 .root_spacing_px = box->style->letter_spacing / (double)FLOW_UNITS_PER_PX * 1000 / zoom};\n'
                                       '    Map map;',
                                       '                 .root_font_px = box->style->font_size / (double)FLOW_UNITS_PER_PX,\n'
                                       '                 .root_spacing_px = box->style->letter_spacing / (double)FLOW_UNITS_PER_PX * 1000 / zoom};\n'
                                       '    Map map;')], 'text'),
    # Its characters (text_chars, chars_answer, the table's records).
    ('chars-pair-one-unit', SVG, [('for (int unit = 0; unit < 1 + ((c & 0xF8) == 0xF0); ++unit)',
                                   'for (int unit = 0; unit < 1; ++unit)')], 'text'),
    ('chars-spacing-unplaced', SVG, [('x = pen_x + at[0].x / 64.0 * scale + spacing * cluster;',
                                      'x = pen_x + at[0].x / 64.0 * scale;')], 'text'),
    ('chars-advance-unspaced', SVG, [('advance = (at[1].x - at[0].x) / 64.0 * scale + spacing;',
                                      'advance = (at[1].x - at[0].x) / 64.0 * scale;')], 'text'),
    ('chars-cluster-split', SVG, [('end = b0 + at[1].byte_offset;', 'end = b + 1;')], 'text'),
    ('chars-every-unit-leads', SVG, [('(TextChar){x, pen_y, advance, top, height, lead && !unit}',
                                      '(TextChar){x, pen_y, advance, top, height, true}')], 'text'),
    ('chars-cell-without-descent', SVG, [('pen_y + shift * scale - ascent, ascent + descent);',
                                          'pen_y + shift * scale - ascent, ascent);')], 'text'),
    ('chars-unsized-uncounted', SVG, [('    } else if (a->measuring) {\n        svg_status_t status = text_chars(',
                                       '    } else if (false) {\n        svg_status_t status = text_chars(')], 'text'),
    ('chars-anchor-unshifted', SVG, [('        l->chars[i].x += shift;', '        l->chars[i].x += 0 * shift;')], 'text'),
    ('answer-substring-every-unit', SVG, [('if (chars[i].lead || i == q->index)', 'if (true)')], 'text'),
    ('answer-substring-back-counts', SVG, [('out->length += fmax(0, chars[i].advance);',
                                            'out->length += chars[i].advance;')], 'text'),
    ('answer-extent-from-start', SVG, [('out->extent[0] = fmin(c->x, c->x + c->advance)', 'out->extent[0] = c->x')], 'text'),
    ('answer-hit-right-edge-in', SVG, [('q->x < x0 + fabs(c->advance)', 'q->x <= x0 + fabs(c->advance)')], 'text'),
    ('answer-hit-bottom-in', SVG, [('q->y < c->top + c->height', 'q->y <= c->top + c->height')], 'text'),
    ('answer-past-end-answered', SVG, [('q->index >= count) {', 'q->index > count) {')], 'text'),
    ('table-chars-at-zero', SVG, [('        l->base = nchars;', '        l->base = 0;')], 'text'),
    ('table-chars-uncopied', SVG, [('        if (l->nchars)\n'
                                    '            os64_memcpy(chars + l->base, l->chars, l->nchars * sizeof(*chars));\n', '')],
     'text'),
    ('table-chars-uncharged', SVG, [('size_t bytes = kept * sizeof(MeasureEntry) + nchars * sizeof(TextChar);',
                                     'size_t bytes = kept * sizeof(MeasureEntry) + 0 * nchars * sizeof(TextChar);')], 'text'),
    ('table-text-first-zero', SVG, [('            entries[made].first = l->base;', '            entries[made].first = 0;')], 'text'),
    ('table-span-first-unbased', SVG, [('.first = base + inner_first,', '.first = inner_first,')], 'text'),
    ('table-span-first-last', SVG, [('if (inner_chars && !*nchars)', 'if (inner_chars)')], 'text'),
    # The kept geometry: what it is compared by, and the stroke it is made from.
    ('kept-text-unread', SVG, [('(!text.size || !os64_memcmp(k->text, text.data, text.size)))', 'true)')], 'text'),
    ('kept-shape-unread', SVG, [('(!shape || shape_same(&k->shape, shape)) && ',
                                  '(!shape || shape_same(&k->shape, shape) || true) && ')], 'text'),
    ('kept-shape-for-a-path', SVG, [('k->shaped == (shape != NULL) && ', '')], 'text'),
    ('kept-outline-uncompared', SVG, [('if (k->outline && !stroke_same(&k->stroke, s)) {',
                                        'if (false && !stroke_same(&k->stroke, s)) {')], 'text'),
    ('kept-outline-made-each-read', SVG, [('if (k->outline && !stroke_same(&k->stroke, s)) {',
                                            'if (k->outline && (true || !stroke_same(&k->stroke, s))) {')], 'text'),
    ('kept-stays-after-a-refusal', SVG, [('    if (status != SVG_OK) {\n        kept_drop(m);\n        *out',
                                          '    if (status != SVG_OK) {\n        *out')], 'text'),
    ('kept-length-uncompared', SVG, [(' &&\n                a->path_length == b->path_length;', ';')], 'text'),
    ('stroke-length-unpassed', SVG, [('.dash = {s->dash, s->dashes, s->offset, s->path_length}',
                                       '.dash = {s->dash, s->dashes, s->offset, 0}')], 'text'),
    ('stroke-zero-length-dashed', SVG, [('if (s->dashes && !dash_path_length(node, &s->path_length))',
                                          'if (s->dashes && !dash_path_length(node, &s->path_length) && false)')], 'text'),
    ('outline-dash-unscaled', OUTLINE, [('dash_scale *= length / o->dash.path_length;', '(void)length;')]),
    # A dash's scale and its limit, which the picture and the outline share.
    ('dash-offset-unscaled', STROKE, [('.offset = in->offset * scale}', '.offset = in->offset}')], 'text'),
    ('dash-sliver', STROKE, [('    scale *= 1 + 0x1p-20;\n', '')]),
    ('draw-length-unread', SVG, [('!dash_path_length(n, &out->dash.path_length))',
                                   '!dash_path_length(n, &(double){0}))')], 'text'),
    ('draw-zero-length-dashed', SVG, [('!dash_path_length(n, &out->dash.path_length))',
                                        '!dash_path_length(n, &out->dash.path_length) && false)')], 'text'),
    ('dash-length-below-zero-solid', SVG, [('return length != 0;', 'return length > 0;')], 'text'),
    ('draw-length-after-the-map', STROKE, [('length / dash.path_length, 1, &dash)',
                                             'length * map->a / dash.path_length, 1, &dash)')], 'text'),
    ('draw-too-many-refuses', STROKE, [('if (calibrated && over) {', 'if (false && over) {')], 'text'),
    ('draw-too-many-in-part', STROKE, [('            a.center->count = a.caps->count = 0;\n', '')], 'text'),
    ('number-comma-unread', PATH, [("text.data[p.at] == ','", "text.data[p.at] == ',' && false")], 'text'),
    ('outline-dots-refused', OUTLINE, [('        svg_stroke_dots(c, center, caps, &style, &identity, SVG_DOT_REACH, DASH_ERROR);',
                                        '        (void)0;')]),
    ('dash-dot-upright', STROKE, [('along = length > 0 ? (Point){along.x / length, along.y / length} : (Point){1, 0};',
                                   'along = (Point){1, 0}; (void)length;')], 'text'),
    ('draw-dots-refused', STROKE, [('if (calibrated && c->why == SVG_OK) {', 'if (false && c->why == SVG_OK) {')], 'text'),
    ('draw-engine-limit-refuses', PAINT, [('        if (result == OS64_GEOMETRY_LIMIT && !r->refused &&',
                                            '        if (false && result == OS64_GEOMETRY_LIMIT && !r->refused &&')], 'text'),
    ('chain-unreadable-view-refuses', SVG, [('    if (!viewbox(node, v))\n        return SVG_OK;',
                                             '    if (!viewbox(node, v))\n'
                                             '        return *attr(node, "viewBox") ? SVG_MALFORMED : SVG_OK;')]),
    # How a viewBox and a preserveAspectRatio are read.
    ('view-ends-at-its-point', SVG, [("if (*c == '.' && !digit(c[1]))", "if (false && *c == '.' && !digit(c[1]))")], 'text'),
    ('view-past-a-float', SVG, [('if (!isfinite(read))', 'if (!isfinite(v[i]))')], 'text'),
    ('view-under-a-float', SVG, [('        if (!read)\n', '        if (false && !read)\n')], 'text'),
    ('view-fit-junk-kept', SVG, [('if (s.left || (!stretch && ay < 0)) {', 'if (!stretch && ay < 0) {')], 'text'),
    ('view-fit-slice-kept', SVG, [('stretch = slice = false;', 'stretch = false;')], 'text'),
    ('view-fit-stretch-kept', SVG, [('stretch = slice = false;', 'slice = false;')], 'text'),
    ('view-fit-wants-its-space', SVG, [('bool slice = take(&s, "slice");',
                                        'bool slice = s.left && space(s.p[-1]) && take(&s, "slice");')], 'text'),
    ('view-fit-leading-space', SVG, [('    ws(&s);\n    bool stretch', '    bool stretch')], 'text'),
    ('view-image-of-the-attribute', SVG, [('if (!viewbox(root, view_box)) {',
                                           'if ((void)view_box, !*attr(root, "viewBox")) {')], 'text'),
    # Memory refused is the picture's failure, whichever status it comes with.
    ('draw-refusal-is-the-limit', STROKE, [(': a.full || a.center->full || a.caps->full;', ': c->why == SVG_LIMIT;')], 'paint'),
    ('draw-refusal-beside-a-full-list', STROKE, [
        (': a.full || a.center->full || a.caps->full;',
         ': c->why == SVG_LIMIT && (a.full || a.center->count >= command_limit(c) || a.caps->count >= command_limit(c));')],
     'paint'),
    ('draw-engine-refusal-is-the-limit', PAINT, [('if (result == OS64_GEOMETRY_LIMIT && !r->refused &&',
                                                   'if (result == OS64_GEOMETRY_LIMIT &&')], 'paint'),
    ('dash-float-zero-kept', STROKE, [('if (values[i] <= 0x1p-150 * unit)', 'if (false && unit)')], 'text'),
    ('dash-float-zero-unscaled', STROKE, [('if (values[i] <= 0x1p-150 * unit)', 'if (values[i] <= 0x1p-150 + 0 * unit)')], 'text'),
    ('dash-still-step-refused', CUTTER, [('        double end = at + fmin(remaining, length - at);\n',
                                           '        double end = at + fmin(remaining, length - at);\n'
                                           '        if (remaining > 0 && at < length && end <= at) {\n'
                                           '            c->why = OS64_GEOMETRY_LIMIT;\n'
                                           '            return false;\n'
                                           '        }\n')], 'text'),
    ('chain-viewport-without-an-svg', SVG, [('.memory=*memory,\n        .cancelled',
                                             '.memory=*memory,.width=300,.height=150,\n        .cancelled')]),
    ('stroke-hidden-answers', SVG, [('stroke && !stroke_laid_out(&l, last, tree);',
                                      'false && !stroke_laid_out(&l, last, tree);')], 'text'),
    ('stroke-unscaled-in-hidden-containers', SVG, [('if (!hidden_container(n) && !(svg_named(n, "g") && !c.s.display))',
                                                    'if (true || hidden_container(n))')], 'text'),
    ('outline-path-lays-out', YONDER, [('if (stroke || !os64_streq(node->name, "path")) {', 'if (true) {')]),
    ('outline-refusal-throws', YONDER, [('if (stroke ? status == SVG_UNSUPPORTED || status == SVG_LIMIT || status == SVG_MALFORMED',
                                         'if (stroke ? false')]),
    ('outline-unresolved-is-detached', YONDER, [(': status == SVG_UNSUPPORTED && outside)', ': status == SVG_UNSUPPORTED && (outside || true))')]),
    ('fill-of-a-detached-throws', YONDER, [('    if(status==SVG_UNSUPPORTED && os64_html_shadow_including_root(node)->kind!=OS64_HTML_DOCUMENT)'
                                            'return OS64_GEOMETRY_OK;\n', '')]),
    ('outline-scenes-stay-behind', YONDER, [('    fresh.svg_measures = found->svg_measures;\n', '')]),
    ('fill-of-a-gone-frame', GEOMETRY, [('    if(!dom||d_window_gone(dom))return JS_FALSE;\n', '')]),
]

caught, missed, unbuilt = [], [], []
for name, rel, edits, *suite in mutants:
    if args.only and args.only not in name:
        continue
    # The docstring says which rows run which host, and why.
    cases = 'python3 ' + {'text': TEXT_CASES, 'paint': PAINT_CASES}[suite[0]] if suite else CASES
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
                result = subprocess.run(['bash', '-c', cases], cwd=root, stdout=out, stderr=out, timeout=2400)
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
