#!/usr/bin/env python3
"""One deliberate break at a time to a text field's box from its CSS
(docs/design/pending/FORMS_PAINT.md § 6, P3a): the user agent's declarations
and the author's over them, the size from the face's widths and its
rounding, the face with no average of its own, the well's conditions, the
disabled look, the bare widget that paints content and no paper, an atomic
inline's content box, §10.4's limits at the default size, and the inks the
painter hands the widget, against the cases that state those rules:
libflow's field cases (--fields), the font backend's, yonder's painter and
the scripted page harness's forms-paint gate.
A mutant is CAUGHT when they fail, MISSED when they pass, which means a
test is missing and gets written. A build failure is neither.

The shape is test_yonder_forms_mutants.py's: each mutant is applied to the
worktree's copy of its file, the cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, and never beside another harness that
edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/forms-field-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
args.logs.mkdir(parents=True, exist_ok=True)

root = pathlib.Path(subprocess.check_output(['git', 'rev-parse', '--show-toplevel'], text=True).strip())
STYLE = 'userland/libflow/style.c'
BOXES = 'userland/libflow/boxes.c'
LAYOUT = 'userland/libflow/layout.c'
FLOW = 'userland/libflow/flow.c'
BACKEND = 'userland/libfreetype/port/backend.c'
TEXT = 'userland/libos64/ui_text.c'
PAINT = 'userland/apps/yonder/paint.c'
YONDER = 'userland/apps/yonder/yonder.c'
FIELDS = 'bash tools/test_libflow_host.sh --fields'
FONTS = 'python3 tools/test_freetype_host.py --plain'
PAINTER = 'bash tools/test_yonder_host.sh'
PAINT_CASES = 'YONDER_FORMS_PAINT_ONLY=1 bash tools/test_yonder_scripts_host.sh'

# (name, file, cases, old, new). Each breaks one rule the design states.
mutants = [
    # The user agent's declarations, which the author's beat.
    ('the-chapters-field-declarations-beat-the-authors', STYLE, FIELDS,
     '        if (f_text_field(n)) {\n            sp.s.field = FLOW_FIELD_BOX;',
     '        if (f_text_field(n)) {\n            field_sheet(c, n, &sp);\n            sp.s.field = FLOW_FIELD_BOX;'),
    ('an-unknown-input-type-is-no-text-field', BOXES, FIELDS,
     'kOthers[k]))\n            return false;\n    return true;',
     'kOthers[k]))\n            return false;\n    return false;'),
    # The size: the formula's terms, the face's metrics at the style's own
    # size, and the two roundings.
    ('the-field-width-drops-the-extent', LAYOUT, FIELDS,
     '        r->w = positive_attr(node, "size", 20) * avg + (extent_term ? extent - avg : 0);',
     '        r->w = positive_attr(node, "size", 20) * avg + (extent_term ? 0 : 0);'),
    ('the-textarea-width-drops-the-scrollbar', LAYOUT, FIELDS,
     '        r->w = positive_attr(node, "cols", 20) * avg + f_css_units(l->env, 15);',
     '        r->w = positive_attr(node, "cols", 20) * avg;'),
    ('the-field-takes-the-metrics-at-the-opened-size', LAYOUT, FIELDS,
     '    int64_t avg = mul_div(f.info.avg_advance, s->font_size, opened);',
     '    int64_t avg = f.info.avg_advance;'),
    ('the-average-is-not-rounded', LAYOUT, FIELDS,
     '    int64_t whole = (avg * 1000 / z + 32) / 64;\n    avg = f_css_units(l->env, whole > 0 ? whole : 1);',
     '    int64_t whole;'),
    ('the-field-height-is-not-rounded', LAYOUT, FIELDS,
     '    r->h = f_css_units(l->env, whole > 0 ? whole : 1);',
     '    r->h = mul_div(line, area ? positive_attr(node, "rows", 2) : 1, 1);'),
    # A face with no average of its own: no extent term.
    ('a-face-with-no-average-gets-the-extent-term', LAYOUT, FIELDS,
     '    bool extent_term = f.info.max_extent > 0;',
     '    bool extent_term = true;'),
    ('a-face-with-no-average-answers-an-extent', BACKEND, FONTS,
     '( !own ? 0 : box > 0 ? box',
     '( (void)own, box > 0 ? box'),
    # The well: a text field, whose appearance is not none, with no author
    # box; the author's box is its background, border or radius.
    ('the-well-ignores-the-author-box', STYLE, FIELDS,
     's->appearance != FLOW_APPEARANCE_NONE && !s->author_box ? FLOW_FIELD_WELL',
     's->appearance != FLOW_APPEARANCE_NONE ? FLOW_FIELD_WELL'),
    ('an-author-background-is-no-box', STYLE, FIELDS,
     '    if (author_declares(st, GARB_BACKGROUND_COLOR) || author_declares(st, GARB_BACKGROUND_IMAGE))\n'
     '        return true;\n',
     ''),
    ('a-text-field-is-never-settled', STYLE, FIELDS,
     '            sp.s.field = FLOW_FIELD_BOX;\n            f_field_settle(&sp.s);',
     '            sp.s.field = FLOW_FIELD_BOX;'),
    ('the-painter-draws-no-well', PAINT, PAINTER + ' && ' + PAINT_CASES,
     '            if (b->style->field == FLOW_FIELD_WELL)\n                well(p, b);\n            else\n'
     '                frame(p, b);',
     '            if (false)\n                well(p, b);\n            frame(p, b);'),
    # Disabled is the matcher's :disabled, a disabled fieldset's included.
    ('disabled-is-the-attribute-alone', STYLE, FIELDS,
     '    if (garb_element_disabled(n)) {',
     '    if (has(n, "disabled")) {'),
    # The bare widget paints content and no paper.
    ('a-bare-field-paints-its-panel', TEXT, PAINT_CASES,
     '\t// A bare field\'s box is the app\'s, drawn before it.\n\tif (!tf->bare) {',
     '\t// A bare field\'s box is the app\'s, drawn before it.\n\tif (true) {'),
    ('a-bare-fields-text-carries-paper', TEXT, PAINT_CASES,
     '\tbool inked = tf->bare && tf->inks.inked;\n\tif (tf->bare)',
     '\tbool inked = tf->bare && tf->inks.inked;\n\tif (false)'),
    # An atomic inline's content box, inside its left and top sides.
    ('an-atomic-inlines-content-box-is-not-placed', FLOW, FIELDS + ' && ' + PAINTER,
     '    if (fr->kind == FF_ATOMIC)\n        b->content = rect_of(',
     '    if (false)\n        b->content = rect_of('),
    ('an-atomic-inlines-content-box-takes-the-right-side', LAYOUT, FIELDS + ' && ' + PAINTER,
     '            g->frame_l = st->border_width[FLOW_LEFT] + len(st->padding[FLOW_LEFT], cw);',
     '            g->frame_l = st->border_width[FLOW_RIGHT] + len(st->padding[FLOW_RIGHT], cw);'),
    # §10.4's limits hold a default size.
    ('the-limits-skip-a-default-size', LAYOUT, FIELDS,
     '    if (w_set || h_set || !awaiting)',
     '    if (w_set || h_set || (awaiting && false))'),
    # The inks: the painter hands them, the bare widget draws in them.
    ('the-painter-hands-no-inks', PAINT, PAINTER + ' && ' + PAINT_CASES,
     '                          b->style->field != FLOW_FIELD_NONE ? &ink : NULL);',
     '                          b->style->field != FLOW_FIELD_NONE && false ? &ink : NULL);'),
    ('the-glass-drops-the-inks', YONDER, PAINT_CASES,
     '        if (ink != NULL)\n            os64_ui_textfield_inks(',
     '        if (false)\n            os64_ui_textfield_inks('),
    ('a-bare-field-ignores-its-inks', TEXT, PAINT_CASES,
     '\tbool inked = tf->bare && tf->inks.inked;',
     '\tbool inked = false;'),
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

print(f'\nforms field mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
