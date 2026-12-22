#!/usr/bin/env python3
"""One deliberate break at a time to a text field painted in the page's
order (docs/design/pending/FORMS_PAINT.md § 3 and § 4): which fields take
the focus, a press on a bar, the field's marks spread by its filters, and
what a key costs (the paint walk's group bounds kept between paints
included), against the cases that state those rules: the scripted page
harness's forms-paint gate (YONDER_FORMS_PAINT_ONLY) and its forms-cost
gate (YONDER_FORMS_COST_ONLY), each run with frames off and on, and for the
walk's own rules libflow's cases.
A mutant is CAUGHT when they fail, MISSED when they pass, which means a
test is missing and gets written. A build failure is neither.

The shape is test_yonder_scratch_mutants.py's: each mutant is applied to
the worktree's copy of its file, the cases are run, and the file is put
back from the bytes read before the change, checked byte for byte,
whatever happens. Run it from a clean tree, and never beside another
harness that edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-forms-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
args.logs.mkdir(parents=True, exist_ok=True)

root = pathlib.Path(subprocess.check_output(['git', 'rev-parse', '--show-toplevel'], text=True).strip())
YONDER = 'userland/apps/yonder/yonder.c'
UI = 'userland/libos64/ui.c'
TEXT = 'userland/libos64/ui_text.c'
PAINT_CASES = 'YONDER_FORMS_PAINT_ONLY=1 bash tools/test_yonder_scripts_host.sh'
COST_CASES = 'YONDER_FORMS_COST_ONLY=1 bash tools/test_yonder_scripts_host.sh'
CACHE = 'userland/apps/yonder/paint_cache.c'
FLOW = 'userland/libflow/flow.c'
SCRATCH_CASES = 'bash tools/test_libflow_host.sh && ' + COST_CASES

# (name, file, cases, old, new). Each breaks one rule the design states.
mutants = [
    # What a key costs: the field's rect alone, and no allocation of its own.
    ('a-keys-paint-allocates', YONDER, COST_CASES,
     '        if (fw->w->hidden || b->style->visibility != FLOW_VISIBLE)\n            return;\n',
     '        if (fw->w->hidden || b->style->visibility != FLOW_VISIBLE)\n            return;\n'
     '        os64_free(os64_malloc(64));\n'),
    ('a-key-repaints-the-whole-view', YONDER, COST_CASES,
     '    (void)tf;\n    if (scripts_live())\n        widget_input(user, IN_INPUT, NULL, 0, 0, false);',
     '    (void)tf;\n    os64_ui_mark_dirty(&g.ui, &g.view);\n    if (scripts_live())\n'
     '        widget_input(user, IN_INPUT, NULL, 0, 0, false);'),
    # Which fields take the focus.
    ('a-field-not-visible-takes-the-focus', YONDER, PAINT_CASES,
     '    return drawn && yonder_box_visible(b);',
     '    return drawn || yonder_box_visible(b);'),
    ('a-hidden-frames-field-takes-the-focus', YONDER, PAINT_CASES,
     '    return drawn && yonder_box_visible(b);',
     '    return (void)drawn, yonder_box_visible(b);'),
    ('a-covered-field-leaves-the-focus', YONDER, PAINT_CASES,
     '                      control_ghost(fw) ? ghost_focusable(b, true) : !page_covered(b, scroll_now()));',
     '                      !page_covered(b, scroll_now()));'),
    # A press on a bar is the bar's.
    ('a-press-on-a-bar-is-the-fields', YONDER, PAINT_CASES,
     '    if (hit_on_bar(&h))\n        return NULL;\n',
     '    (void)hit_on_bar;\n'),
    ('a-frames-bar-is-not-a-bar', YONDER, PAINT_CASES,
     '            if ((down && l->view_x >= content.w - BOX_BAR) || (across && l->view_y >= content.h - BOX_BAR))\n'
     '                return true;',
     '            (void)down, (void)across;'),
    ('a-boxs-bar-is-not-a-bar', YONDER, PAINT_CASES,
     '                (across && os64_rect_intersect(hz, cut, &drawn) && os64_rect_intersect(drawn, at, &hit)))\n'
     '                return true;',
     '                (across && os64_rect_intersect(hz, cut, &drawn) && os64_rect_intersect(drawn, at, &hit)))\n'
     '                (void)0;'),
    ('a-bars-cut-away-track-is-a-bar', YONDER, PAINT_CASES,
     '            if ((down && os64_rect_intersect(v, cut, &drawn) && os64_rect_intersect(drawn, at, &hit)) ||',
     '            if ((down && os64_rect_intersect(v, v, &drawn) && os64_rect_intersect(drawn, at, &hit)) ||'),
    ('a-bars-cut-is-not-its-clip', YONDER, PAINT_CASES,
     '    *cut = b->clipped ? flow_box_doc_clip(b, page_scroll(p)) : within;',
     '    *cut = within;'),
    # libui's entry keeps its promise.
    ('the-entry-keeps-a-paints-mark', UI, PAINT_CASES,
     '\tui->damage_count = damage_count;\n',
     '\t(void)damage_count;\n'),
    ('the-entry-paints-a-stray-widget', UI, PAINT_CASES,
     ' || w->cls->paint == 0 || !belongs_to(ui, w))',
     ' || w->cls->paint == 0)'),
    # The placeholder (P2).
    ('a-placeholder-is-not-handed', YONDER, PAINT_CASES,
     '        field_placeholder(fw, b);\n',
     '        (void)field_placeholder;\n'),
    ('a-placeholder-ignores-its-colour', YONDER, PAINT_CASES,
     '    uint32_t fg = b->style->placeholder_color & 0xffffffu;',
     '    uint32_t fg = b != NULL ? FLOW_PLACEHOLDER_GREY : 0;'),
    ('a-placeholder-blends-over-the-enabled-paper', TEXT, PAINT_CASES,
     'field_ink_over(tf->placeholder_fg, tf->placeholder_alpha, t->field_bg),',
     'field_ink_over(tf->placeholder_fg, tf->placeholder_alpha, ui->theme.field_bg),'),
    ('a-placeholder-is-drawn-opaque', YONDER, PAINT_CASES,
     '    uint8_t alpha = flow_alpha(b->style->placeholder_color);',
     '    uint8_t alpha = 255;'),
    ('a-date-takes-a-placeholder', YONDER, PAINT_CASES,
     '        return c->element == OS64_PAGE_EL_INPUT;\n    default:\n        return false;',
     '        return c->element == OS64_PAGE_EL_INPUT;\n    default:\n        return true;'),
    ('a-placeholder-keeps-its-line-breaks', YONDER, PAINT_CASES,
     "        if (*from != '\\n' && *from != '\\r')\n            want[n++] = *from;",
     '        want[n++] = *from;'),
    ('a-placeholder-shows-over-a-value', TEXT, PAINT_CASES,
     '\tif (tf->len == 0 && tf->placeholder_len > 0 &&\n',
     '\tif (tf->placeholder_len > 0 &&\n'),
    ('an-empty-fields-geometry-takes-the-slot', TEXT, PAINT_CASES,
     '\tif (tf->len == 0)\n\t\treturn OS64_FONT_OK;\n\treturn os64_ui_run_resolve',
     '\treturn os64_ui_run_resolve'),
    # A field's marks spread by its filters.
    ('a-blurred-fields-marks-are-not-spread', YONDER, PAINT_CASES,
     '    if (filtered)\n        flow_box_marks(fw->page->tree, b, page_scroll(fw->page), ghost_spread_mark, fw->page);',
     '    (void)filtered, (void)ghost_spread_mark;'),
    ('a-filter-round-a-frame-is-not-asked', YONDER, PAINT_CASES,
     '    for (const Page *c = fw->page; !filtered && c->parent != NULL; c = c->parent) {',
     '    for (const Page *c = fw->page; false && c->parent != NULL; c = c->parent) {'),
    ('a-frame-asks-its-own-box-alone', YONDER, PAINT_CASES,
     'box_filtered(flow_box_for(up->tree, c->frame));',
     'flow_box_for(up->tree, c->frame) != NULL && flow_box_for(up->tree, c->frame)->style->nfilter > 0;'),
    ('a-key-in-any-frame-repaints-the-view', YONDER, COST_CASES,
     '    bool filtered = box_filtered(b);\n',
     '    bool filtered = box_filtered(b);\n    if (fw->page->parent != NULL)\n'
     '        mark_whole(WHOLE_FRAME, false);\n'),
    # The paint walk's group bounds, kept between paints in the paint
    # cache's scratch, so a key's paint allocates nothing.
    ('the-paint-cache-lends-no-scratch', CACHE, COST_CASES,
     '    return c != NULL ? &c->walk : NULL;',
     '    return (void)c, NULL;'),
    ('the-walk-scratch-stays-busy', FLOW, SCRATCH_CASES,
     '    if (kept != NULL)\n        kept->busy = false;\n    else\n        os64_free(bounds);',
     '    if (kept == NULL)\n        os64_free(bounds);'),
    ('the-walk-scratch-is-never-busy', FLOW, SCRATCH_CASES,
     '    s->busy = true;\n    return s->bounds;',
     '    return s->bounds;'),
    ('the-walk-scratch-never-grows', FLOW, SCRATCH_CASES,
     '    if (n > s->cap) {',
     '    if (s->cap == 0) {'),
    ('a-walk-frees-the-scratch', FLOW, SCRATCH_CASES,
     '    if (kept != NULL)\n        kept->busy = false;\n    else\n        os64_free(bounds);',
     '    if (kept != NULL)\n        kept->busy = false;\n    os64_free(bounds);'),
    ('the-paint-cache-keeps-its-scratch', CACHE, COST_CASES,
     '    if (c != NULL)\n        flow_walk_scratch_release(&c->walk);\n',
     ''),
]

caught, missed, unbuilt = [], [], []
for name, rel, cases, old, new in mutants:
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

print(f'\nyonder forms mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
