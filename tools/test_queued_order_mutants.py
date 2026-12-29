#!/usr/bin/env python3
"""One deliberate break at a time to the order of the queued tasks
(docs/design/pending/MODERN_WEB.md § The order of the queued tasks): the
numbers a page's messages and timers take, the look that numbers a timer
fallen due, and the turns of a page, a frame and a worker that hold them
against what other threads queued. A mutant is CAUGHT when the harness that
holds its rule fails, and MISSED when it passes, which means a test is
missing and gets written. A build failure is neither.

The shape is test_yonder_loop_mutants.py's: each mutant is applied to the
tree's copy of its file, the harness is run, and the file is put back from
the bytes read before the change, checked byte for byte, whatever happens.
Run it from a clean tree, and never beside another harness that edits the
same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/queued-order-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

TIMER = 'userland/libdom/timer.c'
MESSAGE = 'userland/libdom/message.c'
YONDER = 'userland/apps/yonder/yonder.c'
WORKER = 'userland/apps/yonder/worker.c'
LINKS = 'userland/apps/yonder/links.c'
PAGE = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=turns bash tools/test_yonder_scripts_host.sh'
WORKERS = 'YONDER_FRAMES=on YONDER_WORKERS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
WINDOWS = 'YONDER_FRAMES=on YONDER_WINDOWS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
NUMBERS = 'bash tools/test_yonder_workers_host.sh'
DOM = 'bash tools/test_dom_host.sh --p2b'
LINK = 'bash tools/test_yonder_links_host.sh'

# (name, file, old, new, harness). Each breaks one rule the design states.
mutants = [
    # The numbers
    ('a-zero-timer-waits-for-a-look', TIMER,
     'timer->delay == 0 ? os64_dom_task_number() : 0;', '0;', PAGE),
    ('a-look-numbers-none', TIMER,
     'timer != NULL && timer->due <= now; timer = timer->next) {',
     'timer != NULL && timer->due <= now && false; timer = timer->next) {', PAGE),
    ('the-queued-timer-hides-the-waiting', TIMER,
     'return waiting != NULL && waiting->due < dom->timers->due ? waiting->due : dom->timers->due;',
     '(void)waiting;\n    return dom->timers->due;', DOM),
    ('a-timer-before-every-message', TIMER,
     'd_timer_number(dom) < message) {', 'd_timer_number(dom) != UINT64_MAX) {', PAGE),
    ('a-message-before-every-timer', TIMER,
     'd_timer_number(dom) < message) {', 'message == UINT64_MAX && d_timer_number(dom) < message) {', PAGE),
    ('a-dropped-message-passes-a-timer', MESSAGE,
     '(d_timer_number(dom) < message->number || before < message->number)', '(before < message->number)', DOM),
    ('a-dropped-message-passes-what-the-host-holds', MESSAGE,
     '(d_timer_number(dom) < message->number || before < message->number)',
     '(d_timer_number(dom) < message->number || before == 0)', DOM),
    # A page's turn and a frame's
    ('the-turn-does-not-look', YONDER,
     '    (void)yonder_scripts_task_due(host, now, &number);\n    task_source_t src', '    (void)number;\n    task_source_t src', PAGE),
    ('a-frames-turn-does-not-look', YONDER,
     '    (void)yonder_frame_task_due(f, now, &number);\n    *what = "script";', '    (void)number;\n    *what = "script";', PAGE),
    ('a-window-message-before-every-other', YONDER,
     'if (link < own && link < worker) {', 'if (link < YONDER_NEVER) {', WINDOWS),
    ('a-worker-message-before-the-pages-own', YONDER,
     '        } else if (worker < own) {', '        } else if (worker < YONDER_NEVER) {', WORKERS),
    ('a-worker-message-after-the-pages-own', YONDER,
     '        } else if (worker < own) {', '        } else if (worker < YONDER_NEVER && next == OS64_DOM_TASK_NONE) {',
     WORKERS),
    ('a-lane-record-ends-the-turn', YONDER,
     '            if (workers_fire(owner, host, frame, out))\n                return true;\n',
     '            return workers_fire(owner, host, frame, out);\n', WORKERS),
    ('a-dropped-message-passes-the-workers', YONDER,
     'yonder_scripts_message_fire(host, others, out)', 'yonder_scripts_message_fire(host, YONDER_NEVER, out)', WORKERS),
    ('a-worker-past-a-dropped-message-fires-its-timer', WORKER,
     'if (!(own == OS64_DOM_TASK_MESSAGE ? os64_dom_message_fire_until(s->dom, next, &out)\n'
     '                                       : os64_dom_timer_fire(s->dom, now, &out)))',
     'if (!(own == OS64_DOM_TASK_MESSAGE && os64_dom_message_fire_until(s->dom, next, &out)) &&\n'
     '        !os64_dom_timer_fire(s->dom, now, &out))', WORKERS),
    ('a-worker-reads-the-clock-every-pass', WORKER,
     'os64_dom_timer_next(s->dom) != UINT64_MAX ? yonder_now_ms() : 0, number;', 'yonder_now_ms(), number;', NUMBERS),
    ('a-turn-stopped-asking-rings-nothing', YONDER,
     '    s_queued_left = true;\n', '    s_queued_left = false;\n', WORKERS),
    # A worker's
    ('what-the-page-sent-before-the-workers-own', WORKER,
     'bool took = next < number && inbox_take(sent, &it);',
     'bool took = next != UINT64_MAX && inbox_take(sent, &it);', NUMBERS),
    ('what-the-page-sent-after-the-workers-own', WORKER,
     'bool took = next < number && inbox_take(sent, &it);',
     'bool took = next != UINT64_MAX && own == OS64_DOM_TASK_NONE && inbox_take(sent, &it);', WORKERS),
    ('news-twice-running', WORKER,
     'bool passed = s->relayed && own != OS64_DOM_TASK_NONE;', 'bool passed = false;', NUMBERS),
    ('news-passed-over-is-not-looked-for', WORKER, '        return passed;\n', '        return false;\n', NUMBERS),
    ('an-ended-worker-numbered-first', WORKER,
     '        number = r->ended_number;', '        number = 1;', NUMBERS),
    # A window's link
    ('a-link-message-has-no-number', LINKS,
     '    n->number = s->t->env.number();\n', '    n->number = 1;\n', LINK),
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
                result = subprocess.run(['bash', '-c', harness], cwd=root, stdout=out, stderr=out, timeout=900)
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

print(f'\nqueued order mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
