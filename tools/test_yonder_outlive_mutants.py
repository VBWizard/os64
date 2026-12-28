#!/usr/bin/env python3
"""One deliberate break at a time to the requests that outlive their page
(ORIGIN.md § 13a): the lane (outlive.c), navigator.sendBeacon and a
`keepalive` fetch in libdom, the beacon's lines in libway and in the fetch
job, and yonder's half, against the harnesses that hold each rule. A mutant
is CAUGHT when its harness fails, and MISSED when it passes, which means a
test is missing and gets written. A build failure is neither.

The shape is test_yonder_referrer_mutants.py's: each mutant is applied to
the worktree's copy of its file, its harness is run
(YONDER_FRAMES_ONLY=outliving runs the scripted-page host's cases of these
alone), and the file is put back from the bytes read before the change,
checked byte for byte, whatever happens. Run it from a clean tree, through
tools/mutants_parallel.py with --with kernel; the per-mutant logs are in
--logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-outlive-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

LANE = 'userland/apps/yonder/outlive.c'
YONDER = 'userland/apps/yonder/yonder.c'
JOB = 'userland/apps/yonder/fetch_job.c'
AGENT = 'userland/apps/yonder/agent.c'
ORIGIN = 'userland/libway/origin.c'
DOM = 'userland/libdom/fetch.c'
LANES = 'bash tools/test_outlive_host.sh'
WAY = 'bash tools/test_way_origin_host.sh'
JOBS = 'bash tools/test_yonder_fetch_job_host.sh'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=outliving bash tools/test_yonder_scripts_host.sh'
FETCHES = 'bash tools/test_dom_host.sh --fetch'
WORKERS = 'bash tools/test_dom_host.sh --worker'
YONDERS = 'bash tools/test_yonder_host.sh'

# (name, file, old, new, harness)
mutants = [
    # 1. the lane
    ('one-body-past-the-budget-taken', LANE,
     '    if (lane == NULL || bytes > OS64_DOM_OUTLIVING_MAX)\n        return 0;',
     '    if (lane == NULL)\n        return 0;\n    bytes = bytes > OS64_DOM_OUTLIVING_MAX ? 0 : bytes;', LANES),
    ('budget-is-everybodys', LANE,
     '        if (list->owner == owner && !list->cancelled)', '        if ((void)owner, !list->cancelled)', LANES),
    ('cancelled-bytes-still-counted', LANE,
     '        if (list->owner == owner && !list->cancelled)', '        if (list->owner == owner)', LANES),
    ('running-bytes-not-counted', LANE,
     'bytes_of(lane->waiting, owner) + bytes_of(lane->running, owner) + bytes_of(lane->finished, owner)',
     'bytes_of(lane->waiting, owner) + bytes_of(lane->finished, owner)', LANES),
    ('lane-never-full', LANE,
     'lane->held >= YONDER_OUTLIVE_MAX || ', '', LANES),
    ('unserved-job-taken', LANE,
     '    bool served = true;\n    for (const Out *at', '    bool served = true;\n    o = NULL;\n    for (const Out *at', LANES),
    ('a-thread-ends-without-saying', LANE,
     '    seat->state = SEAT_ENDED;\n', '', LANES),
    ('ended-seat-not-had-again', LANE,
     '        if (state == SEAT_ENDED)\n            seat_empty(lane, seat);\n',
     '        if (state == SEAT_ENDED)\n            continue;\n', LANES),
    ('handle-left-open', LANE,
     '    (void)os64_close((int32_t)seat->thread);        // a join leaves the handle open\n', '', LANES),
    ('cancelled-answer-handed-over', LANE,
     '        bool given = !o->cancelled;', '        bool given = true;', LANES),
    ('cancelled-job-run', LANE,
     '        if (!is_cancelled(o))\n', '', LANES),
    ('finish-waits-for-nothing', LANE,
     '    while (finish_step(lane) && os64_micros() < until_us)', '    (void)until_us;\n    while (false)', LANES),
    ('finish-past-its-time', LANE,
     '    while (finish_step(lane) && os64_micros() < until_us)', '    (void)until_us;\n    while (finish_step(lane))', LANES),
    ('finish-cancels-nothing', LANE,
     '    cancel_in(lane->running, 0);\n    os64_lock_release(&lane->lock);\n    // A seat',
     '    os64_lock_release(&lane->lock);\n    // A seat', LANES),
    # 2. libdom: the call, and whose request goes on
    ('departing-page-cancels-all', DOM,
     '    if (departing && r->outlives && r->network.leave != NULL)', '    if (departing && false)', FETCHES),
    ('departing-page-cancels-none', DOM,
     '    if (departing && r->outlives && r->network.leave != NULL)',
     '    if (departing && r->network.leave != NULL)', FETCHES),
    ('an-abort-leaves-it-out', DOM,
     '    if (departing && r->outlives && r->network.leave != NULL)',
     '    if ((departing || true) && r->outlives && r->network.leave != NULL)', FETCHES),
    ('keepalive-not-said', DOM,
     '.initiator = OS64_DOM_BY_FETCH, .outlives = q->keepalive,', '.initiator = OS64_DOM_BY_FETCH,', FETCHES),
    ('beacon-to-any-scheme', DOM,
     '    if (!(scheme == 4 && os64_memcmp(url, "http", 4) == 0) && !(scheme == 5 && os64_memcmp(url, "https", 5) == 0)) {',
     '    if (scheme == 0) {', FETCHES),
    ('beacon-reads-a-stream', DOM,
     '    if (streamed) {\n        answer', '    if (false) {\n        answer', FETCHES),
    ('beacon-past-the-budget-sent', DOM,
     '    if (body.length > OS64_DOM_OUTLIVING_MAX) goto out;\n', '', FETCHES),
    ('json-beacon-not-asked-about', DOM,
     'body.type, type_length)) mode = WAY_MODE_CORS;', 'body.type, type_length)) mode = WAY_MODE_NO_CORS;', FETCHES),
    ('beacon-with-no-type', DOM,
     '    if (has_type) {\n        static const char kName[] = "Content-Type";',
     '    if (false) {\n        static const char kName[] = "Content-Type";', FETCHES),
    ('beacon-always-true', DOM,
     '    answer = owner.is == D_OWNER_LIVE ? JS_NewBool(ctx, taken)',
     '    answer = owner.is == D_OWNER_LIVE ? JS_NewBool(ctx, taken || true)', FETCHES),
    ('worker-has-a-beacon', DOM,
     '    if (!d_is_worker(dom) && dom->navigator != NULL) {', '    if (dom->navigator != NULL) {', WORKERS),
    # 3. the lines
    ('beacons-preflight-says-beacon', ORIGIN,
     '    way_dest_t row = m->preflight ? WAY_DEST_EMPTY : m->dest;', '    way_dest_t row = m->dest;', WAY),
    ('beacon-is-a-plain-fetch', JOB,
     'j->script ? WAY_DEST_SCRIPT : j->beacon ? WAY_DEST_BEACON : WAY_DEST_EMPTY',
     'j->script ? WAY_DEST_SCRIPT : WAY_DEST_EMPTY', JOBS),
    ('beacons-long-answer-fails', JOB,
     ' && destination != WAY_DEST_BEACON) {', ') {', JOBS),
    ('chromes-beacon-line', AGENT, '[WAY_DEST_BEACON] = "u=4, i"', '[WAY_DEST_BEACON] = "u=1, i"', YONDERS),
    ('firefoxs-beacon-line', AGENT, '[WAY_DEST_BEACON] = "u=6"', '[WAY_DEST_BEACON] = "u=4"', YONDERS),
    # 4. yonder
    ('beacon-on-the-pool', YONDER,
     '    uint64_t id = q->outlives ? yonder_outlive_submit(', '    uint64_t id = false ? yonder_outlive_submit(', CASES),
    ('mixed-beacon-taken', YONDER,
     '    if (job->beacon && way_request_mixed(&job->request, job->url)) {', '    if (false) {', CASES),
    ('the-next-documents-answer', YONDER,
     '    if (host != NULL && job->outlives != 0 && yonder_scripts_document_serial(host) != job->outlives)\n        host = NULL;\n',
     '', CASES),
    ('leaving-cancels-the-lane', YONDER,
     '{\n    (void)opaque;\n    streamed_cancel(job);\n}',
     '{\n    (void)opaque;\n    yonder_outlive_cancel(s_outlive, job);\n    streamed_cancel(job);\n}', CASES),
    ('lane-orphaned-with-the-pool', YONDER,
     '        if (!e->reaped && (e->id & YONDER_OUTLIVE_ID) == 0)', '        if (!e->reaped)', CASES),
    ('budget-is-the-windows', YONDER, 'job, job->body_len, job->outlives)', 'job, job->body_len, serial)', CASES),
    ('beacon-not-marked', YONDER, 'job->beacon ? " (beacon)" : ""', 'job->beacon ? "" : ""', CASES),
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

print(f'\noutliving request mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
