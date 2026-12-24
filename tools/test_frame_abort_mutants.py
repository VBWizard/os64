#!/usr/bin/env python3
"""One deliberate break at a time to a frame's navigation aborting its
document (IFRAME.md § A frame's navigation aborts its document): yonder's
door (frame_abort, frame_abort_state, frame_parse_end_work and the owed
readystatechange), the member's half (scripts.c yonder_scripts_abort,
yonder_scripts_complete, yonder_frame_aborted_fire) and libdom's
(os64_dom_abort), against the scripted-page host's abort cases
(YONDER_FRAMES_ONLY=abort), its frame script cases (=scripts) and the
DOM host's document and navigation authority cases (--document,
--navigation-authority). A mutant is CAUGHT when
its cases fail, and MISSED when they pass, which means a test is missing
and gets written. A build failure is neither.

The shape is test_no_content_mutants.py's: each mutant is applied to the
worktree's copy of its file, its cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py; the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/frame-abort-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

YONDER = 'userland/apps/yonder/yonder.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
DOCUMENT = 'userland/libdom/document.c'
ABORT = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=abort bash tools/test_yonder_scripts_host.sh'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=scripts bash tools/test_yonder_scripts_host.sh'
DOM = 'bash tools/test_dom_host.sh --document'
NAV = 'bash tools/test_dom_host.sh --navigation-authority'
WINDOW = 'userland/libdom/window.c'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # The door is reached, and does each of its steps.
    ('frame-abort-not-called', YONDER,
     '        verdict = WAY_FRAME_BLANK;\n    }\n    frame_abort(c);',
     '        verdict = WAY_FRAME_BLANK;\n    }\n    (void)frame_abort;\n    frame_load_end(c, true);', ABORT),
    ('abort-finishes', YONDER,
     '        page_doc_set(c, os64_html_parser_abandon(l->parser));\n        l->parser = NULL;\n'
     '        frame_parse_end_work(c);\n',
     '', ABORT),
    ('abort-skips-parse-end', YONDER,
     '        l->parser = NULL;\n        frame_parse_end_work(c);\n',
     '        l->parser = NULL;\n', ABORT),
    ('parse-end-marks-interactive', YONDER,
     '        l->parser = NULL;\n        frame_parse_end_work(c);\n',
     '        l->parser = NULL;\n        frame_parse_over(c);\n', ABORT),
    # Its scripts: what waits for the parse is released, and nothing else.
    ('abort-releases-async', SCRIPTS,
     '        if ((s->items[i].mode == MODE_BLOCKING || s->items[i].mode == MODE_DEFER) &&\n'
     '            s->items[i].state != STATE_DONE)',
     '        if (s->items[i].state != STATE_DONE)', CASES),
    ('abort-keeps-defer', SCRIPTS,
     '        if ((s->items[i].mode == MODE_BLOCKING || s->items[i].mode == MODE_DEFER) &&',
     '        if ((s->items[i].mode == MODE_BLOCKING) &&', ABORT),
    ('abort-keeps-blocking', SCRIPTS,
     '        if ((s->items[i].mode == MODE_BLOCKING || s->items[i].mode == MODE_DEFER) &&',
     '        if ((s->items[i].mode == MODE_DEFER) &&', CASES),
    # Its readiness, in the member's mirror, in the binding and on the Page.
    # (The member's own mirror of the readiness moving has no mutant: it is
    # what a binding made after the move would be made with, and a frame's
    # member is bound when it joins, so no case reaches one; it keeps the
    # mirror true for the dispatches that read it.)
    ('abort-readiness-unmoved-binding', DOCUMENT,
     '    dom->readiness = OS64_DOM_COMPLETE;\n    /* Queued as d_performance_loaded queues it',
     '    /* Queued as d_performance_loaded queues it', ABORT),
    ('abort-entry-not-queued', DOCUMENT,
     '    dom->navigation_queued = dom->navigation_entry != NULL;\n    return true;',
     '    return true;', DOM),
    ('memberless-not-aborted', YONDER,
     '    document->loaded = c->load_begun || !c->frame_navigated || c->frame_aborted;',
     '    document->loaded = c->load_begun || !c->frame_navigated;', ABORT),
    ('abort-marks-no-complete', YONDER,
     '        frame_mark(c, OS64_DOM_TIMING_DOM_COMPLETE);\n        frame_owe(c, FRAME_OWES_ABORTED);',
     '        frame_owe(c, FRAME_OWES_ABORTED);', ABORT),
    # The one readystatechange: owed, fired, once, and gone with its
    # document.
    ('abort-owes-no-readystatechange', YONDER,
     '        frame_mark(c, OS64_DOM_TIMING_DOM_COMPLETE);\n        frame_owe(c, FRAME_OWES_ABORTED);',
     '        frame_mark(c, OS64_DOM_TIMING_DOM_COMPLETE);', ABORT),
    ('abort-fires-twice', YONDER,
     '    if (frame_abort_state(c, m, yonder_scripts_abort(m))) {\n        frame_mark(c, OS64_DOM_TIMING_DOM_COMPLETE);',
     '    if (frame_abort_state(c, m, yonder_scripts_abort(m)) || true) {\n'
     '        frame_mark(c, OS64_DOM_TIMING_DOM_COMPLETE);', ABORT),
    # The readiness decides, not the flags: a written document already
    # "complete" moves nothing, and one written and not closed moves.
    ('abort-decides-from-flags', YONDER,
     '    if (member == NULL)\n        moved = c->frame_navigated',
     '    (void)member;\n    moved = c->frame_navigated', ABORT),
    # The turn names the realm of the bit it runs.
    ('realm-ignores-aborted', YONDER,
     'realm = owed && !(bits & FRAME_OWES_ABORTED) && (bits & FRAME_OWES_ELEMENT_LOAD)',
     'realm = owed && (bits & FRAME_OWES_ELEMENT_LOAD)', ABORT),
    ('aborted-unheard', SCRIPTS,
     '    os64_dom_event_t changed = {.type = "readystatechange"};\n'
     '    return yonder_frame_dispatch_fire(f, f->own->doc->document, &changed, out);',
     '    return false;', ABORT),
    ('renavigation-drops-aborted-owed', YONDER,
     '        frame_owe(c, FRAME_OWES_ABORTED);\n    }\n'
     '    c->frame_events_owed &= (uint8_t)~FRAME_OWES_DOCUMENT;',
     '        frame_owe(c, FRAME_OWES_ABORTED);\n    }\n'
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_ABORTED);', ABORT),
    ('commit-keeps-aborted-owed', YONDER,
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_HASHCHANGE | FRAME_OWES_ABORTED);\n'
     '    c->frame_load_muted = c->frame_load_unheard = false;',
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_HASHCHANGE);\n'
     '    c->frame_load_muted = c->frame_load_unheard = false;', ABORT),
    ('reopen-keeps-aborted-owed', YONDER,
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_HASHCHANGE | FRAME_OWES_ABORTED);\n'
     '    for (int32_t i = 0; i < c->nevents; i++)',
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_HASHCHANGE);\n'
     '    for (int32_t i = 0; i < c->nevents; i++)', ABORT),
    # The removal's readiness.
    ('removal-no-abort', YONDER,
     '    if (removed) {\n        yonder_scripts_t *m = yonder_frame_member(c->frame_host);\n'
     '        (void)frame_abort_state(c, m, yonder_scripts_complete(m));\n    }\n',
     '', ABORT),
    # The tripwire, and the reading's count of the documents a 204 kept.
    ('abort-inside-tripwire-silent', YONDER,
     '    if (yonder_scripts_running(m))\n        s_frames_abort_inside++;\n',
     '', ABORT),
    ('kept-read-as-loading', YONDER,
     '        else if (c->frame_kept && c->load == NULL && !c->frame_going)\n            stopped++;\n',
     '', ABORT),
    # A 204 keeps the aborted document as it is.
    ('no-content-gives-the-owed-back', YONDER,
     '    c->frame_kept = true;\n    if (c->frame_counted)\n        frame_owe(c, FRAME_OWES_RELEASE);\n}',
     '    c->frame_kept = true;\n    if (c->frame_counted)\n        frame_owe(c, FRAME_OWES_RELEASE);\n'
     '    c->frame_aborted = false;\n}', ABORT),
    # document.open() ends a frame's navigation not yet followed.
    ('open-keeps-frame-request', WINDOW,
     '        d_navigation_cancel(context);\n        if (context->frame_element)',
     '        if (context->frame_element)', ABORT),
    ('open-keeps-src-mark', WINDOW,
     '        if (context->frame_element) os64_html_iframe_navigate_clear(context->frame_element);\n',
     '', ABORT),
    # A top-level window's own request is libdom's case alone: yonder's
    # root refuses open() after its parse.
    ('open-cancels-root-ask', WINDOW,
     '    if (context && context->parent) {\n        d_navigation_cancel(context);',
     '    if (context) {\n        d_navigation_cancel(context);', NAV),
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

print(f'\nframe abort mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
