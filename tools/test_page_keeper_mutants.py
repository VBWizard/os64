#!/usr/bin/env python3
"""One deliberate break at a time to the lane that writes a kept page
(YONDER_DIAGNOSTICS.md, the lane's table): the lane itself (page_keeper.c),
the record's half (diag.c) and the window's (yonder.c), against the
harnesses that hold each rule. A mutant is CAUGHT when its harness fails,
and MISSED when it passes, which means a test is missing and gets written.
A build failure is neither.

The shape is test_yonder_outlive_mutants.py's: each mutant is applied to the
worktree's copy of its file, its harness is run (YONDER_DIAG_ONLY=1 runs the
scripted-page host's diagnostics cases alone), and the file is put back from
the bytes read before the change, checked byte for byte, whatever happens.
Run it from a clean tree, through tools/mutants_parallel.py with --with
kernel; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/page-keeper-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

LANE = 'userland/apps/yonder/page_keeper.c'
DIAG = 'userland/apps/yonder/diag.c'
YONDER = 'userland/apps/yonder/yonder.c'
LANES = 'bash tools/test_page_keeper_host.sh'
CASES = 'YONDER_FRAMES=on YONDER_DIAG_ONLY=1 bash tools/test_yonder_scripts_host.sh'

mutants = [
    # ── The lane ──
    ('an-index-a-job', LANE,
     '    while (job != NULL && job->page == page) {\n',
     '    while (job != NULL && job->page == page && run == 0) {\n', LANES),
    ('a-run-takes-another-pages-jobs', LANE,
     '    while (job != NULL && job->page == page) {\n',
     '    while (job != NULL) {\n', LANES),
    ('a-failed-page-goes-on', LANE,
     '        if (!page_failed(page)) {\n            const char *why',
     '        if (true) {\n            const char *why', LANES),
    ('a-failed-write-is-not-said', LANE,
     '            if (why != NULL)\n                yonder_kept_page_fail(page, why);\n',
     '            if (why != NULL)\n                (void)why;\n', LANES),
    ('a-failed-index-is-not-said', LANE,
     '        if (!indexed)\n            yonder_kept_page_fail(page, YONDER_KEPT_FAILED_STEP);\n', '', LANES),
    ('lines-told-with-no-index', LANE,
     '    if (indexed)\n        page->state.lines = page->lines;\n',
     '    page->state.lines = page->lines;\n', LANES),
    ('a-line-without-its-file', LANE,
     '    if (job->bytes != NULL && !write_in(page, job->file, job->bytes, job->n))\n'
     '        return YONDER_KEPT_FAILED_STEP;\n',
     '    if (job->bytes != NULL)\n        (void)write_in(page, job->file, job->bytes, job->n);\n', LANES),
    ('the-pages-bytes-over-what-is-there', LANE,
     'job->bytes != NULL ? job->bytes : "", job->n, true)',
     'job->bytes != NULL ? job->bytes : "", job->n, false)', LANES),
    ('the-first-reason-does-not-stand', LANE,
     '    if (page->state.failed == NULL)\n        page->state.failed = why;\n',
     '    page->state.failed = why;\n', LANES),
    ('no-budget', LANE,
     '        lane->waits++;\n        yonder_page_keeper_wait(lane);\n',
     '        lane->waits++;\n', LANES),
    ('the-budget-never-comes-back', LANE,
     '        lane->held -= job->held;\n        os64_lock_release(&lane->lock);\n        job_free(job);\n',
     '        os64_lock_release(&lane->lock);\n        job_free(job);\n', LANES),
    ('a-dropped-page-freed-under-its-jobs', LANE,
     '    bool last = page->state.out == 0;\n',
     '    bool last = true;\n', LANES),
    ('a-dropped-page-never-freed', LANE,
     '    bool last = page->dropped && page->state.out == 0;\n',
     '    bool last = false;\n', LANES),
    ('the-window-is-not-rung', LANE,
     '        if (lane->ops.ring != NULL)\n            lane->ops.ring();\n', '', LANES),
    ('the-seat-never-ends', LANE,
     '    lane->state = SEAT_ENDED;\n', '', LANES),
    ('no-thread-and-nothing-said', LANE,
     '    yonder_kept_page_fail(page, YONDER_KEPT_NO_THREAD);\n', '', LANES),
    ('a-refused-copy-is-not-said', LANE,
     '    if (job == NULL) {\n        yonder_kept_page_fail(page, YONDER_KEPT_NO_MEMORY);\n        return NULL;\n',
     '    if (job == NULL) {\n        return NULL;\n', LANES),
    ('a-free-that-does-not-wait', LANE,
     '    yonder_page_keeper_wait(lane);\n    os64_free(lane);\n',
     '    os64_free(lane);\n', LANES),
    # ── The record ──
    ('a-write-with-jobs-out-owes-nothing', DIAG,
     '        c->record->keep.owed = keep_follow(c->record);\n',
     '        (void)keep_follow(c->record);\n', CASES),
    ('lines-not-taken-from-the-lane', DIAG,
     '    os64_snprintf(count, sizeof(count), "%lu", (unsigned long)now.lines);\n',
     '    os64_snprintf(count, sizeof(count), "%lu", (unsigned long)(now.lines + now.out));\n', CASES),
    ('whole-before-the-bytes-are-there', DIAG,
     '    else if (now.bytes)\n        yonder_diag_head_fact(d, "kept", "whole");\n',
     '    else\n        yonder_diag_head_fact(d, "kept", "whole");\n', CASES),
    ('a-lanes-failure-is-not-on-the-record', DIAG,
     '    if (now.failed != NULL)\n        (void)keep_none(d, now.failed);\n    else if (now.bytes)\n',
     '    if (now.bytes)\n', CASES),
    # ── The window ──
    ('an-owed-record-is-let-go', YONDER,
     '    if (!yonder_diag_keep_owed(d)) {\n        yonder_diag_free(d);\n        return;\n    }\n',
     '    if (true) {\n        yonder_diag_free(d);\n        return;\n    }\n', CASES),
    ('the-bell-writes-nothing', YONDER,
     '    if (yonder_diag_keep_due(d))\n        (void)diag_put(d);\n', '', CASES),
    ('quiet-with-jobs-out', YONDER,
     '    return yonder_page_keeper_out(s_keeper) == 0 && s_parked == NULL && !yonder_diag_keep_owed(g.page.diag) &&\n'
     '           !yonder_diag_keep_owed(g.stream.diag) && !yonder_diag_keep_owed(g.coming.page.diag);\n',
     '    return true;\n', CASES),
    ('leaving-does-not-write-what-is-owed', YONDER,
     '    yonder_page_keeper_wait(s_keeper);\n    kept_turn();\n    yonder_page_keeper_free(s_keeper);\n',
     '    yonder_page_keeper_free(s_keeper);\n', CASES),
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

print(f'\npage keeper mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
