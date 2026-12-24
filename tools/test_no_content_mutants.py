#!/usr/bin/env python3
"""One deliberate break at a time to a navigation answered 204 or 205
(IFRAME.md § No content): libway's judgement of the head against the libway
host (tools/test_way_fetch_host.sh, its no-content heads), and yonder's
answer to it, at the top and in a frame, against the scripted-page host's
no-content cases (YONDER_NO_CONTENT_ONLY, run with frames off and on). A
mutant is CAUGHT when its cases fail, and MISSED when they pass, which
means a test is missing and gets written. A build failure is neither.

The shape is test_window_name_mutants.py's: each mutant is applied to the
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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/no-content-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

LOAD = 'userland/libway/load.c'
TRIP = 'userland/apps/yonder/trip.c'
YONDER = 'userland/apps/yonder/yonder.c'
WAY = 'bash tools/test_way_fetch_host.sh'
NC = 'YONDER_NO_CONTENT_ONLY=1 bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # libway: both statuses, at the final head, after the framing, marked.
    ('way-204-is-a-page', LOAD,
     "    if (head->status == 204 || head->status == 205) {", "    if (head->status == 205) {", WAY),
    ('way-205-is-a-page', LOAD,
     "    if (head->status == 204 || head->status == 205) {", "    if (head->status == 204) {", WAY),
    ('way-no-mark', LOAD,
     "        s->no_content = head->status;", "        s->no_content = 0;", WAY),
    ('way-mark-outlives-its-load', LOAD,
     "    s->no_content = 0;\n    way_frame_load_t *frame = s->frame;",
     "    way_frame_load_t *frame = s->frame;", WAY),
    ('way-judged-before-the-framing', LOAD,
     "    if (frame != NULL && head != NULL) {\n        way_origin_t from;",
     "    if (head != NULL && (head->status == 204 || head->status == 205)) {\n"
     "        s->no_content = head->status;\n        os64_fetch_close(f);\n        return false;\n    }\n"
     "    if (frame != NULL && head != NULL) {\n        way_origin_t from;", WAY),
    # yonder: the mark reaches the window.
    ('trip-drops-the-mark', TRIP,
     "        verdict.no_content = leg.no_content;", "        verdict.no_content = 0;", NC),
    # yonder, the top: no document, nothing failed, the traversal ended, the
    # page's own status line back.
    ('top-no-content-is-a-failure', YONDER,
     "    if (!g.stream.verdict.page && g.stream.verdict.no_content != 0) {",
     "    if (!g.stream.verdict.page && g.stream.verdict.no_content < 0) {", NC),
    ('top-record-says-failed', YONDER,
     "    yonder_diag_fact(g.stream.diag, \"no content\", status);",
     "    yonder_diag_failed(g.stream.diag, \"load\", status);", NC),
    ('top-traversal-left-open', YONDER,
     "    stream_drop();\n    if (g.traversing)\n        traverse_end(true);\n    buttons_follow();",
     "    stream_drop();\n    buttons_follow();", NC),
    ('top-status-line-left-at-rest', YONDER,
     "    if (g.page.tree != NULL)\n        say_laid_out(g.laid_ms);\n    else\n        status_rest(\"\");\n}",
     "    status_rest(\"\");\n}", NC),
    # yonder, a frame: the document kept, no load heard, nothing its
    # navigation's start dropped given back, its release owed.
    ('frame-no-content-is-a-failure', YONDER,
     "        if (l->verdict.no_content != 0) {\n            frame_no_content(c);",
     "        if (l->verdict.no_content < 0) {\n            frame_no_content(c);", NC),
    ('frame-count-held', YONDER,
     "    if (c->frame_counted)\n        frame_owe(c, FRAME_OWES_RELEASE);\n",
     "", NC),
    ('frame-load-heard', YONDER,
     "        frame_owe(c, FRAME_OWES_RELEASE);\n}",
     "        frame_owe(c, FRAME_OWES_RELEASE);\n    frame_owe(c, FRAME_OWES_ELEMENT_LOAD);\n}", NC),
    ('frame-owed-given-back', YONDER,
     "        frame_owe(c, FRAME_OWES_RELEASE);\n}",
     "        frame_owe(c, FRAME_OWES_RELEASE);\n    c->frame_events_owed |= FRAME_OWES_DOM_LOADED | FRAME_OWES_LOAD;\n}", NC),
    # The release: held by the kept document's own frames, and by its
    # sheets only when a navigation parsed it (frame_release_ready).
    ('release-holds-written-sheets', YONDER,
     "    return c->frames_loading == 0 && (c->frame_written || !frame_sheets_coming(c, now));",
     "    return c->frames_loading == 0 && !frame_sheets_coming(c, now);", NC),
    ('release-ignores-frames', YONDER,
     "    return c->frames_loading == 0 && (c->frame_written || !frame_sheets_coming(c, now));",
     "    return c->frame_written || !frame_sheets_coming(c, now);", NC),
    ('release-ignores-sheets', YONDER,
     "    return c->frames_loading == 0 && (c->frame_written || !frame_sheets_coming(c, now));",
     "    (void)now;\n    return c->frames_loading == 0;", NC),
    ('release-task-leaves-nothing', YONDER,
     "    *what = \"load\";\n    frame_count_leave(c, FRAME_LEAVES_NO_CONTENT);\n    return false;",
     "    *what = \"load\";\n    c->frame_events_owed &= (uint8_t)~FRAME_OWES_RELEASE;\n    return false;", NC),
    ('leave-keeps-the-release', YONDER,
     "    c->frame_events_owed &= (uint8_t)~(FRAME_HOLDS_WAIT | FRAME_OWES_RELEASE);\n    if (!c->frame_counted)",
     "    c->frame_events_owed &= (uint8_t)~FRAME_HOLDS_WAIT;\n    if (!c->frame_counted)", NC),
    ('navigation-keeps-release', YONDER,
     "        frame_owe(c, FRAME_OWES_ABORTED);\n    }\n    c->frame_events_owed &= (uint8_t)~FRAME_OWES_DOCUMENT;",
     "        frame_owe(c, FRAME_OWES_ABORTED);\n    }\n"
     "    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT & ~FRAME_OWES_RELEASE);", NC),
    ('count-tests-ignore-release', YONDER,
     "#define FRAME_OWES_DOCUMENT     (FRAME_OWES_DOM_LOADED | FRAME_OWES_LOAD | FRAME_OWES_RELEASE)",
     "#define FRAME_OWES_DOCUMENT     (FRAME_OWES_DOM_LOADED | FRAME_OWES_LOAD)", NC),
    ('written-mark-outlives-its-document', YONDER,
     "    c->loaded = c->load_begun = c->frame_failed = c->frame_aborted = c->frame_kept = c->frame_written = false;",
     "    c->loaded = c->load_begun = c->frame_failed = c->frame_aborted = c->frame_kept = false;", NC),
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

print(f'\nno content mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
