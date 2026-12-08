#!/usr/bin/env python3
"""One deliberate break at a time to a frame's observations in libdom
(intersection.c, resize.c, core.c; F9f-2a), against tools/test_dom_host.sh
--frames-door, whose door_observer_cases hold them, and the realm, retirement,
intersection and resize families (CASES): a mutant is CAUGHT when
the suite fails, MISSED when it passes, which means a test is missing and
gets written. A build failure is neither.

What is broken: an implicit-root pair measured by its target's document and
told it is the implicit root; a given root's arithmetic, its rootMargin and
its rootBounds, and a foreign target's null rootBounds with no margin; the
patience one refusing member is given before the rest are committed, the
binding's own refusal, the count starting again, and the passed-over work
owed, for both kinds; a target whose document's departure finished reported
at 0 by 0, and one whose document is only retired left alone; a target in
another window not met by the implicit root; and the count of the frames' observations, at observe, removal
and departure.

The shape is test_dom_frames_door_mutants.py's: each mutant is applied to
the tree's copy of its file, the suite is run, and the file is put back from
the bytes read before the change, checked byte for byte, whatever happens.
Run it through tools/mutants_parallel.py, never beside another harness that
edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/dom-frame-observers-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

# The door's cases, and the families that hold the observers' rules outside
# frames: a target in another window, a retired document's targets.
CASES = ' && '.join('bash tools/test_dom_host.sh ' + family for family in
                    ('--frames-door', '--realms', '--realm-retirement', '--intersection', '--resize'))
IO = 'userland/libdom/intersection.c'
RO = 'userland/libdom/resize.c'
CORE = 'userland/libdom/core.c'

mutants = [
    ('implicit-grouped-by-observer', IO,
     '            uint8_t g = o->root != NULL ? fixed : group_of_node(dom, groups, members, t->node, &cache);\n',
     '            uint8_t g = o->root != NULL ? fixed : group_of_binding(groups, members, dom);\n'
     '            (void)cache;\n'),
    ('implicit-flag-unset', IO,
     '.root = root, .implicit = o->root == NULL};\n',
     '.root = root, .implicit = false};\n'),
    ('given-root-ignored', IO,
     '    bool given = a != NULL && a->root == NULL && a->implicit && a->root_given;\n',
     '    bool given = false;\n'),
    ('given-root-for-a-document-root', IO,
     '    bool given = a != NULL && a->root == NULL && a->implicit && a->root_given;\n',
     '    bool given = a != NULL && a->root == NULL && a->root_given;\n'),
    ('foreign-margin-applied', IO,
     '    if (foreign)\n        for (int i = 0; i < 4; i++) root[i] = plain[i];\n    else\n        root_bounds(o, plain, root);\n',
     '    root_bounds(o, plain, root);\n'),
    ('foreign-bounds-reported', IO,
     'queue_entry(dom, o, t, time, reported, foreign, rect,',
     'queue_entry(dom, o, t, time, reported, false, rect,'),
    ('given-bounds-ungrown', IO,
     '        root_bounds(o, a->root_bounds, reported);\n',
     '        for (int i = 0; i < 4; i++) reported[i] = a->root_bounds[i];\n'),
    ('io-no-patience', IO,
     '            if (owner == dom || s->refusals < D_OBSERVER_PATIENCE) {\n'
     '                if (s->refusals < UINT8_MAX) s->refusals++;\n                return false;\n',
     '            if (owner == dom) {\n                return false;\n'),
    ('io-patience-forever', IO,
     '            if (owner == dom || s->refusals < D_OBSERVER_PATIENCE) {\n'
     '                if (s->refusals < UINT8_MAX) s->refusals++;\n                return false;\n',
     '            if (owner == dom || s->refusals < UINT8_MAX) {\n'
     '                if (s->refusals < UINT8_MAX) s->refusals++;\n                return false;\n'),
    ('io-own-refusal-passed-over', IO,
     '            if (owner == dom || s->refusals < D_OBSERVER_PATIENCE) {\n'
     '                if (s->refusals < UINT8_MAX) s->refusals++;\n                return false;\n',
     '            if (s->refusals < D_OBSERVER_PATIENCE) {\n'
     '                if (s->refusals < UINT8_MAX) s->refusals++;\n                return false;\n'),
    ('io-refusals-kept', IO,
     '    if (!deferred) s->refusals = 0;\n    s->undone = deferred;\n',
     '    s->undone = deferred;\n'),
    ('io-passed-over-not-owed', IO,
     '    if (!deferred) s->refusals = 0;\n    s->undone = deferred;\n',
     '    if (!deferred) s->refusals = 0;\n    s->undone = false;\n'),
    ('io-passed-over-committed', IO,
     '            if (group != NULL && group->deferred) continue;\n',
     ''),
    ('ro-no-patience', RO,
     '            if (owner == dom || s->refusals < D_OBSERVER_PATIENCE) {\n',
     '            if (owner == dom) {\n'),
    ('ro-own-refusal-passed-over', RO,
     '            if (owner == dom || s->refusals < D_OBSERVER_PATIENCE) {\n',
     '            if (s->refusals < D_OBSERVER_PATIENCE) {\n'),
    ('ro-refusals-kept', RO,
     '    if (!*deferred) s->refusals = 0;\n',
     ''),
    ('ro-passed-over-not-owed', RO,
     '    s->undone = active < 0 || deferred;\n',
     '    s->undone = active < 0;\n'),
    ('ro-gone-skipped', RO,
     '                if (!owner_gone(owner)) continue;\n',
     '                continue;\n'),
    ('ro-retired-reported', RO,
     '                if (!owner_gone(owner)) continue;\n',
     ''),
    ('ro-gone-means-retired', RO,
     '    return owner == NULL || owner->closed || owner->departure_finished;\n',
     '    return owner == NULL || owner->closed || !d_delivery_active(owner);\n'),
    ('ro-broadcast-cuts-the-gone', RO,
     '            if (!d_delivery_active(owner) && !owner_gone(owner)) t->active = false;\n',
     '            if (!d_delivery_active(owner)) t->active = false;\n'),
    ('implicit-other-window-measured', IO,
     '        if (top == NULL || d_browsing_context_top(groups[found].owner->browsing_context) != top) found = NO_GROUP;\n',
     '        (void)top;\n'),
    ('count-the-top-document', CORE,
     '    if (dom->cluster == NULL || dom->frame_observing_released || dom->browsing_context == NULL ||\n'
     '        dom->browsing_context->parent == NULL)\n',
     '    if (dom->cluster == NULL || dom->frame_observing_released || dom->browsing_context == NULL)\n'),
    ('count-removal-ignored', CORE,
     '    if (!counted || dom->frame_observing_released) return;\n    dom->frame_observing--;\n'
     '    dom->cluster->frames_observing--;\n',
     '    (void)counted;\n'),
    ('count-kept-at-departure', CORE,
     '    d_observing_release(dom);\n    /* Keep copied',
     '    /* Keep copied'),
    ('io-target-uncounted', IO,
     '    t->counted = d_observing_add(dom);\n',
     '    (void)d_observing_add(dom);\n'),
    ('ro-target-uncounted', RO,
     '    t->counted = d_observing_add(dom);\n',
     '    (void)d_observing_add(dom);\n'),
]

caught, missed, unbuilt = [], [], []
for name, relative, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / relative
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {relative}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out,
                                        env=dict(os.environ), timeout=2400)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {relative} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\ndom frame observers mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
