#!/usr/bin/env python3
"""One deliberate break at a time to DOM's legacy event types and the
transition events' names in libdom (event.c § THE LEGACY TYPES,
webanimation.c's AnimationEvent and TransitionEvent; TRANSITION_NAMES.md),
against tools/test_dom_host.sh --transition-names and --frames-door (CASES):
a mutant is CAUGHT when the suite fails, MISSED when it passes, which means
a test is missing and gets written. A build failure is neither.

What is broken: what "found" counts (the capture flag, a removed record, the
first pass's cut, past which a listener added while it runs would run in
it, an empty slot, a slot not yet compiled or one
that failed to compile, a slot not brought up to date before it is counted)
and whether it is asked at all; the trusted gate; each entry of the legacy map, and a twin for a type
that has none; the type put back; os64_dom_listens answering for the twin;
the handler name's lowercase; the path's wrapper for a legacy attribute;
the handlers installed for the new kinds; and AnimationEvent's and
TransitionEvent's members, constructor and createEvent's row.

Three rules have no mutant, because no page can tell them apart: the twin's
pass never runs once propagation has stopped, since a stop made at an
earlier object ends the invoke before either pass, and a first pass that
found nothing ran no listener that could stop it; invoke_at's look for a
legacy attribute on a node that had no wrapper when the path was built,
since a script can reach that node, and change its attributes, only
through a wrapper; and the look the path's building
makes, since a node it leaves without a wrapper is looked at again by
invoke_at before its invoke. Either look alone serves; the mutant that
breaks path_entry's reading of the legacy kind breaks both.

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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/transition-names-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

# Each command is written whole: tools/mutants_parallel.py reads the suites
# to run unmutated from this text.
CASES = ('bash tools/test_dom_host.sh --transition-names && '
         'bash tools/test_dom_host.sh --frames-door')
EV = 'userland/libdom/event.c'
WA = 'userland/libdom/webanimation.c'

TYPED = ('        bool typed = !listener->removed && (fits || found != NULL) && '
         'os64_strcmp(listener->type, event->type) == 0;\n')
FOUND = '        if (typed && found != NULL && (!slot || listener->handler != D_SLOT_EMPTY)) *found = true;\n'

mutants = [
    # WHAT FOUND COUNTS.
    ('found-heeds-capture', EV, TYPED,
     '        bool typed = !listener->removed && fits && os64_strcmp(listener->type, event->type) == 0;\n'),
    ('found-counts-removed', EV, FOUND,
     '        if ((typed || os64_strcmp(listener->type, event->type) == 0) && found != NULL &&\n'
     '            (!slot || listener->handler != D_SLOT_EMPTY)) *found = true;\n'),
    ('found-counts-empty-slot', EV, FOUND,
     '        if (typed && found != NULL) *found = true;\n'),
    ('found-skips-error-slot', EV, FOUND,
     '        if (typed && found != NULL && (!slot || (listener->handler != D_SLOT_EMPTY &&\n'
     '            listener->handler != D_SLOT_ERROR))) *found = true;\n'),
    ('found-skips-uncompiled-slot', EV, FOUND,
     '        if (typed && found != NULL && (!slot || (listener->handler != D_SLOT_EMPTY &&\n'
     '            listener->handler != D_SLOT_UNCOMPILED))) *found = true;\n'),
    ('found-slot-not-refreshed', EV,
     '        if (typed && slot && (runs || found != NULL) && slot_refresh(dom, d->ctx, entry, listener) < 0)\n',
     '        if (typed && slot && runs && slot_refresh(dom, d->ctx, entry, listener) < 0)\n'),
    ('found-past-the-cut', EV,
     '            if (event->stop_now) break;\n        }\n        if (final) break;\n    }\n    return result;\n',
     '            if (event->stop_now) break;\n        }\n        if (final && found == NULL) break;\n    }\n'
     '    return result;\n'),
    ('found-ignored', EV,
     '    if (result < 0 || legacy < 0 || found || event->stop) return result;\n',
     '    if (result < 0 || legacy < 0 || event->stop) return result;\n'),
    # THE TRUSTED GATE AND THE MAP.
    ('untrusted-offered', EV,
     '    int legacy = event->trusted ? legacy_kind(kind) : -1;\n    bool found = false;\n',
     '    int legacy = legacy_kind(kind);\n    bool found = false;\n'),
    ('no-start-twin', EV,
     '    case D_EVENT_ANIMATIONSTART: return D_EVENT_WEBKIT_ANIMATIONSTART;\n',
     '    case D_EVENT_ANIMATIONSTART: return -1;\n'),
    ('no-end-twin', EV,
     '    case D_EVENT_ANIMATIONEND: return D_EVENT_WEBKIT_ANIMATIONEND;\n',
     '    case D_EVENT_ANIMATIONEND: return -1;\n'),
    ('no-iteration-twin', EV,
     '    case D_EVENT_ANIMATIONITERATION: return D_EVENT_WEBKIT_ANIMATIONITERATION;\n',
     '    case D_EVENT_ANIMATIONITERATION: return -1;\n'),
    ('no-transitionend-twin', EV,
     '    case D_EVENT_TRANSITIONEND: return D_EVENT_WEBKIT_TRANSITIONEND;\n',
     '    case D_EVENT_TRANSITIONEND: return -1;\n'),
    ('cancel-given-a-twin', EV,
     '    default: return -1;\n    }\n}\n\n/* A kind\'s handler name',
     '    case D_EVENT_ANIMATIONCANCEL: return D_EVENT_WEBKIT_ANIMATIONEND;\n'
     '    default: return -1;\n    }\n}\n\n/* A kind\'s handler name'),
    ('iteration-twin-is-start', EV,
     '    case D_EVENT_ANIMATIONITERATION: return D_EVENT_WEBKIT_ANIMATIONITERATION;\n',
     '    case D_EVENT_ANIMATIONITERATION: return D_EVENT_WEBKIT_ANIMATIONSTART;\n'),
    ('type-not-put-back', EV,
     '    event->type = own;\n    return result;\n',
     '    (void)own;\n    return result;\n'),
    # WHO ASKS.
    ('listens-without-twin', EV,
     '    return listens_kind(dom, kind) || (legacy >= 0 && listens_kind(dom, legacy));\n',
     '    (void)legacy;\n    return listens_kind(dom, kind);\n'),
    ('handler-name-unfolded', EV,
     "        name[at++] = *c >= 'A' && *c <= 'Z' ? (char)(*c + ('a' - 'A')) : *c;\n",
     '        name[at++] = *c;\n'),
    ('path-ignores-legacy-attribute', EV,
     '        (element_has_handler(dom, at, kind) || (legacy >= 0 && element_has_handler(dom, at, legacy)))) {\n',
     '        element_has_handler(dom, at, kind)) {\n        (void)legacy;\n'),
    ('no-legacy-handlers', EV,
     '    D_EVENT_TIMEUPDATE, T_TOGGLE, D_EVENT_VOLUMECHANGE, D_EVENT_WAITING, D_EVENT_WEBKIT_ANIMATIONEND,\n'
     '    D_EVENT_WEBKIT_ANIMATIONITERATION, D_EVENT_WEBKIT_ANIMATIONSTART, D_EVENT_WEBKIT_TRANSITIONEND, T_WHEEL,\n',
     '    D_EVENT_TIMEUPDATE, T_TOGGLE, D_EVENT_VOLUMECHANGE, D_EVENT_WAITING,\n    T_WHEEL,\n'),
    # THE INTERFACES.
    ('getter-any-css-event', EV,
     '    if (event == NULL || event->css_event != interface)\n',
     '    if (event == NULL || event->css_event == D_CSS_EVENT_NONE)\n'),
    ('getter-pseudo-is-name', EV,
     '    return JS_DupValue(ctx, event->detail[member == S_NAME ? 0 : 1]);\n',
     '    return JS_DupValue(ctx, event->detail[0]);\n'),
    ('css-event-made-a-transition', WA,
     '                    d_css_event_set(dom, ctx, event, D_CSS_EVENT_ANIMATION, e->name, e->name_len, e->elapsed,\n',
     '                    d_css_event_set(dom, ctx, event, D_CSS_EVENT_TRANSITION, e->name, e->name_len, e->elapsed,\n'),
    ('transition-init-in-animation-order', WA,
     '    bool ok = transition ? css_init_elapsed(ctx, init, &elapsed) == 0 &&\n'
     '                           css_init_string(ctx, init, "propertyName", &name, &name_len) == 0\n',
     '    bool ok = transition ? css_init_string(ctx, init, "propertyName", &name, &name_len) == 0 &&\n'
     '                           css_init_elapsed(ctx, init, &elapsed) == 0\n'),
    ('elapsed-unrestricted', WA,
     '    if (!isfinite(*out)) {\n        JS_ThrowTypeError(ctx, "elapsedTime is a finite number");\n',
     '    if (false) {\n        JS_ThrowTypeError(ctx, "elapsedTime is a finite number");\n'),
    ('create-event-refuses-transition', EV,
     '        {"transitionevent", C_TRANSITION, 0}, ',
     ''),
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

print(f'\ntransition names mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
