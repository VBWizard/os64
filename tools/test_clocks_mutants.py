#!/usr/bin/env python3
"""One deliberate break at a time to the page's clocks. The time for an
event (CLOCKS.md §§ 3 and 4, K1): libdom's stamp at the occurrence an
event signals (d_event_new_at), the floor at the time origin
(d_performance_at), a message stamped at its post, a pointer cancel
stamped as it is made, and yonder's one input, one stamp (input_us) and
load events at their milestones. A frame's clock (§ 5, K2): libdom's act
and the ask's instant, a removed frame's now() read through a live member,
a kept window re-originated by an arrival begun after it, and yonder's
frame timing from the act through the commit to the late realm. Against
the DOM host's performance, pointer, frame message, window.open, frames
door and provider retirement cases and the scripted-page host's pointer and
frames' clock, navigation and script cases: a mutant is CAUGHT when they
fail, MISSED when they pass, which means a test is missing and gets
written. A build failure is neither. Each verdict names the first case
that failed.

One row a rule, not one a line. Left without a row, each for its reason:
  - message_make's messageerror for a copy its reader refuses: no page
    can reach it (message.c's header says why), so no case can tell its
    stamp;
  - input_queue_in's is_input: a queued input's instant is read only by
    mouse_event, for kinds is_input names, so an instant stored for what
    an input causes is never read (the pointer clock classic case keeps
    the focus a Tab causes stamped as it is made);
  - timing_start_at's `at_us > now`: the act and the ask are read on the
    clock it compares with, which never runs back, so a row would survive
    by construction;
  - d_frame_act's frame_act_placed shortcut: dropping it, or its update,
    costs a rescan and changes no answer;
  - d_frame_act's hook test and its walk's depth: the cases that catch
    act-not-stamped-on-append and act-stamped-disconnected guard them;
  - d_performance_reorigin's epoch and keep_swap's timeline sample: same
    assignment block and same cases as reorigin-keeps-origin and
    arrival-never-reorigins;
  - d_performance_reorigin's reset of the buffer's count: the buffer it
    swaps in is empty, and every walk of a buffer skips an index that
    holds no entry, so a stale count lengthens walks and changes no
    answer;
  - keep_swap's origin test on the arrival's sample: a window with a
    navigation entry re-origins for every arrival on another origin
    (keep_prepare), so the test can fail only in a window with no
    Performance, where nothing reads the sample;
  - the ask's carry through scripts.c, member_renew's timing, the born
    blank's load pair, a frame's domLoading, domInteractive and memberless
    DOMContentLoaded: one mark or carry each on a path whose neighbour has
    a row (frame-ask-begins-at-start, late-realm-begins-now,
    blank-commit-unmarked, frame-fetch-unmarked,
    frame-load-end-only-with-member);
  - trip_send's fetchStart: its one case is in the whole scripted-page
    host, ten minutes a run for one mark.
A survivor among the rows named beside them brings these back.

The shape is test_yonder_frames_input_mutants.py's: each mutant is applied
to the tree's copy of its file, its cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it through tools/mutants_parallel.py; the per-mutant logs are
in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/clocks-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

EVENT = 'userland/libdom/event.c'
PERFORMANCE = 'userland/libdom/performance.c'
MESSAGE = 'userland/libdom/message.c'
LANES = 'userland/libdom/lanes.inc'
POINTER_C = 'userland/libdom/pointer.c'
CONTEXTS = 'userland/libdom/browsing_context.inc'
AUTHORITY = 'userland/libdom/navigation_authority.inc'
KEEP = 'userland/libdom/window_keep.inc'
YONDER = 'userland/apps/yonder/yonder.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
POINTER_INPUT = 'userland/apps/yonder/pointer_input.inc'
DOM = 'bash tools/test_dom_host.sh --performance'
DOM_POINTER = 'bash tools/test_dom_host.sh --pointer'
DOM_MESSAGES = 'bash tools/test_dom_host.sh --frame-message'
DOM_WINDOWS = 'bash tools/test_dom_host.sh --window-open'
DOM_DOOR = 'bash tools/test_dom_host.sh --frames-door'
DOM_RETIREMENT = 'bash tools/test_dom_host.sh --provider-retirement'
YONDER_POINTER = 'YONDER_POINTER_ONLY=1 bash tools/test_yonder_scripts_host.sh'
YONDER_FRAMES_CLOCK = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=clock bash tools/test_yonder_scripts_host.sh'
YONDER_FRAMES_NAV = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=nav bash tools/test_yonder_scripts_host.sh'
YONDER_FRAMES_SCRIPTS = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=scripts bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule the clocks keep;
# none supplies a replacement expectation.
mutants = [
    # An event's timeStamp is its occurrence on the page's timeline.
    ('event-stamped-at-its-making', EVENT,
     '    double time = d_performance_at(dom, at_us != 0 ? at_us : d_host_now_us(dom));',
     '    (void)at_us;\n    double time = d_performance_at(dom, d_host_now_us(dom));', DOM),
    ('host-event-unstamped', EVENT,
     '                                ev->bubbles, ev->cancelable, true, ev->at_us);',
     '                                ev->bubbles, ev->cancelable, true, 0);', DOM),
    ('ui-event-unstamped', EVENT,
     '                                    ev->cancelable, true, ev->at_us);',
     '                                    ev->cancelable, true, 0);', DOM_POINTER + ' && ' + YONDER_POINTER),
    ('message-event-unstamped', EVENT,
     'dom->message_prototype->value, type, false, false, true, posted_us);',
     'dom->message_prototype->value, type, false, false, true, 0 * posted_us);', DOM),
    ('before-the-origin-negative', PERFORMANCE,
     '    return at_us > dom->time_origin_us ? coarse((int64_t)(at_us - dom->time_origin_us)) : 0;',
     '    return coarse((int64_t)(at_us - dom->time_origin_us));', DOM),
    # A message is stamped at its post.
    ('window-post-unstamped', MESSAGE,
     '    uint64_t posted_us = converted > 0 ? d_host_now_us(target) : 0;',
     '    uint64_t posted_us = 0;', DOM),
    ('window-message-at-delivery', MESSAGE,
     '"message", data, origin, source, ports, message->posted_us);',
     '"message", data, origin, source, ports, 0);', DOM),
    ('port-post-unstamped', MESSAGE,
     '    uint64_t posted_us = clone != NULL ? d_host_now_us(dom) : 0;',
     '    uint64_t posted_us = 0;', DOM_MESSAGES),
    ('lane-arrival-unstamped', LANES,
     '                          .posted_us = d_host_now_us(home)};',
     '                          .posted_us = 0};', DOM_WINDOWS),
    # A cancel is no input of the person's.
    ('cancel-at-the-last-sample', POINTER_C,
     '    q->event.at_us = 0;\n',
     '', DOM_POINTER),
    # One input, one stamp (yonder).
    ('input-read-at-every-event', YONDER,
     '    if (s_event_us == 0)\n        s_event_us = yonder_now_us();\n    return s_event_us;',
     '    return yonder_now_us();', YONDER_POINTER),
    ('input-outside-an-event', YONDER,
     '    if (!s_event_open)\n        return 0;\n',
     '', YONDER_POINTER),
    ('input-stamp-kept-across-events', YONDER,
     '    s_event_us = 0;\n    // A key or a mouse event',
     '    // A key or a mouse event', YONDER_POINTER),
    ('window-news-is-an-input', YONDER,
     '    s_event_open = event->type == OS64_GUI_EVENT_KEY_DOWN || event->type == OS64_GUI_EVENT_KEY_UP ||\n',
     '    s_event_open = true ||\n', YONDER_POINTER),
    ('input-left-open', YONDER,
     '    moves_end(serial);\n    s_event_open = false;\n',
     '    moves_end(serial);\n', YONDER_POINTER),
    ('mouse-event-unstamped', YONDER,
     '.kind = OS64_DOM_EVENT_MOUSE, .at_us = in->at_us};',
     '.kind = OS64_DOM_EVENT_MOUSE};', YONDER_POINTER),
    ('key-unstamped', YONDER,
     '.kind = OS64_DOM_EVENT_KEY, .at_us = input_us(),',
     '.kind = OS64_DOM_EVENT_KEY,', YONDER_POINTER),
    ('pointer-sample-unstamped', POINTER_INPUT,
     '.buttons = s_pointer_buttons, .at_us = input_us(),',
     '.buttons = s_pointer_buttons,', YONDER_POINTER),
    # A load event at its milestone (yonder).
    ('root-load-at-its-dispatch', YONDER,
     '        loaded.at_us = page_mark(host, OS64_DOM_TIMING_DOM_COMPLETE);\n'
     '        yonder_scripts_mark(host, OS64_DOM_TIMING_LOAD_START, loaded.at_us);',
     '        page_mark(host, OS64_DOM_TIMING_DOM_COMPLETE);\n'
     '        page_mark(host, OS64_DOM_TIMING_LOAD_START);', YONDER_FRAMES_CLOCK),
    ('frame-load-at-its-dispatch', YONDER,
     '    loaded.at_us = frame_mark(c, OS64_DOM_TIMING_DOM_COMPLETE);\n'
     '    frame_mark_at(c, OS64_DOM_TIMING_LOAD_START, loaded.at_us);',
     '    frame_mark(c, OS64_DOM_TIMING_DOM_COMPLETE);\n'
     '    frame_mark(c, OS64_DOM_TIMING_LOAD_START);', YONDER_FRAMES_CLOCK),
    ('frame-dcl-at-its-dispatch', YONDER,
     '    loaded.at_us = frame_mark(c, OS64_DOM_TIMING_DOM_CONTENT_LOADED_START);',
     '    frame_mark(c, OS64_DOM_TIMING_DOM_CONTENT_LOADED_START);', YONDER_FRAMES_CLOCK),
    # A frame's navigation begins at the script's act (libdom).
    ('act-not-stamped-on-append', CONTEXTS,
     'frame_act_stamp(dom, node, &now);',
     '(void)now;', DOM_DOOR + ' && ' + YONDER_FRAMES_CLOCK),
    ('act-src-set-not-stamped', CONTEXTS,
     '            frame_act_stamp(dom, change->target, &now);\n',
     '            (void)now;\n', DOM_DOOR),
    ('act-srcdoc-set-not-stamped', CONTEXTS,
     'if (srcdoc || !os64_html_attr_ns(change->target, NULL, "srcdoc"))',
     'if (!srcdoc && !os64_html_attr_ns(change->target, NULL, "srcdoc"))', DOM_DOOR),
    ('act-src-under-srcdoc-stamped', CONTEXTS,
     'if (srcdoc || !os64_html_attr_ns(change->target, NULL, "srcdoc"))',
     'if (srcdoc || src)', DOM_DOOR),
    ('act-placement-taken-by-a-removal', CONTEXTS,
     ' || change->nadded == 0) return;',
     ') return;', DOM_DOOR),
    ('act-stamped-disconnected', CONTEXTS,
     # The stamp alone: the same test keeps a frame's blob and policy rows.
     '        if ((src || srcdoc) && frame_iframe(change->target) && frame_connected(dom, change->target)) {',
     '        if ((src || srcdoc) && frame_iframe(change->target) && !frame_connected(dom, change->target))\n'
     '            frame_act_stamp(dom, change->target, &now);\n'
     '        if ((src || srcdoc) && frame_iframe(change->target) && frame_connected(dom, change->target)) {', DOM_DOOR),
    ('act-take-keeps-the-instant', CONTEXTS,
     '    entry->more->frame_act_us = 0;\n',
     '', DOM_DOOR),
    ('ask-unstamped', AUTHORITY,
     'request.asked_us = d_host_now_us(source);',
     'request.asked_us = 0;', DOM_DOOR),
    # A removed frame's now() keeps ticking (libdom).
    ('removed-frame-clock-stops', PERFORMANCE,
     'if (owner.is == D_OWNER_INERT) *time = retired_time(dom);',
     'if (owner.is == D_OWNER_INERT) *time = ((void)retired_time, 0);', YONDER_FRAMES_CLOCK + ' && ' + DOM_RETIREMENT),
    ('retired-time-reads-its-own-host', PERFORMANCE,
     'return d_performance_at(dom, d_host_now_us(cluster->members[i]));',
     'return d_performance_at(dom, d_host_now_us(dom));', YONDER_FRAMES_CLOCK),
    # A kept window takes the origin of an arrival begun after it (libdom).
    ('reorigin-keeps-origin', PERFORMANCE,
     '    dom->time_origin_us = origin_us;\n',
     '    (void)origin_us;\n', YONDER_FRAMES_CLOCK + ' && ' + DOM_DOOR),
    ('arrival-never-reorigins', KEEP,
     'arrival->timing && arrival->timing->origin_us != binding->time_origin_us;',
     'false;', DOM_DOOR + ' && ' + YONDER_FRAMES_CLOCK),
    ('arrival-always-reorigins', KEEP,
     ' && arrival->timing->origin_us != binding->time_origin_us;',
     ' && true;', DOM_DOOR + ' && ' + YONDER_FRAMES_CLOCK),
    ('reorigin-needs-performance', KEEP,
     '    keep->reorigin = arrival->timing &&',
     '    keep->reorigin = binding->navigation_entry && arrival->timing &&', DOM_DOOR),
    ('arrival-timing-not-taken', KEEP,
     '        dom->timing_seen = keep->timing;\n',
     '        (void)keep->timing;\n', DOM_DOOR),
    # A frame's timing, from the act to the late realm (yonder).
    ('frame-birth-at-its-making', YONDER,
     'os64_dom_frame_act_take(yonder_scripts_binding(page_realm(p)), element));',
     '0);', YONDER_FRAMES_CLOCK),
    ('src-set-navigation-now', YONDER,
     'frame_navigate(c, os64_dom_frame_act_take(holder, c->frame), true);',
     'frame_navigate(c, ((void)holder, 0), true);', YONDER_FRAMES_CLOCK),
    ('frame-ask-begins-at-start', YONDER,
     '.at_us = nav->asked_us, .blob = nav->blob,',
     '.at_us = 0, .blob = nav->blob,', YONDER_FRAMES_CLOCK + ' && ' + YONDER_FRAMES_NAV),
    ('next-timing-at-start', YONDER,
     '    timing_start_at(&c->frame_next, NAV_GO, at_us);',
     '    (void)at_us;\n    timing_start_at(&c->frame_next, NAV_GO, 0);', YONDER_FRAMES_CLOCK),
    ('commit-keeps-old-timing', YONDER,
     '    c->frame_timing = c->frame_next;\n',
     '', YONDER_FRAMES_CLOCK),
    ('late-realm-begins-now', SCRIPTS,
     '    if (document != NULL && document->timing != NULL)\n        m->timing = *document->timing;',
     '    if (false)\n        m->timing = *document->timing;', YONDER_FRAMES_CLOCK),
    ('wall-origin-not-set-back', YONDER,
     ' / wall.ticks_per_second) -\n              (int64_t)(now - at_us)\n',
     ' / wall.ticks_per_second)\n', YONDER_FRAMES_CLOCK),
    ('blank-fetched', YONDER,
     '    t->at[OS64_DOM_TIMING_FETCH_START] = t->at[OS64_DOM_TIMING_RESPONSE_START] = OS64_DOM_TIMING_NOT_YET;\n',
     '', YONDER_FRAMES_CLOCK),
    ('blank-commit-unmarked', YONDER,
     '    timing_blank(&c->frame_next, yonder_now_us(), false);\n',
     '', YONDER_FRAMES_SCRIPTS + ' && ' + YONDER_FRAMES_CLOCK),
    ('frame-fetch-unmarked', YONDER,
     '    uint64_t fetched = l->srcdoc ? 0 : timing_mark(&c->frame_next, OS64_DOM_TIMING_FETCH_START);',
     '    uint64_t fetched = yonder_now_us();', YONDER_FRAMES_CLOCK),
    ('srcdoc-fetch-marked', YONDER,
     '    uint64_t fetched = l->srcdoc ? 0 : timing_mark(&c->frame_next, OS64_DOM_TIMING_FETCH_START);',
     '    uint64_t fetched = timing_mark(&c->frame_next, OS64_DOM_TIMING_FETCH_START);', YONDER_FRAMES_CLOCK),
    ('frame-load-end-only-with-member', YONDER,
     '        ran = yonder_frame_dispatch_fire(f, NULL, &loaded, out);\n'
     '    frame_mark(c, OS64_DOM_TIMING_LOAD_END);',
     '    {\n        ran = yonder_frame_dispatch_fire(f, NULL, &loaded, out);\n'
     '        frame_mark(c, OS64_DOM_TIMING_LOAD_END);\n    }', YONDER_FRAMES_CLOCK),
    ('frame-load-mark-on-document-early', YONDER,
     '    if (c->load != NULL && c->load->parser == NULL)\n        timing_mark(&c->frame_next, which);',
     '    if (false)\n        timing_mark(&c->frame_next, which);', YONDER_FRAMES_CLOCK),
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
    by = ''
    if not built:
        unbuilt.append(name)
        verdict = 'did not build'
    elif code != 0:
        caught.append(name)
        first = re.search(r'^FAIL: (.*)$', body, re.M)
        sanitizer = re.search(r'^(==\d+==ERROR: .*|.*runtime error: .*)$', body, re.M)
        seen = min((m for m in (first, sanitizer) if m is not None), key=lambda m: m.start(), default=None)
        verdict = 'caught'
        by = '\n    by ' + (seen.group(1) if seen is not None else f'exit {code}')
    else:
        missed.append(name)
        verdict = 'MISSED'
    # The verdict line alone is what tools/mutants_parallel.py reads (its
    # VERDICT pattern); the case that caught it follows on a line of its own.
    print(f'{name}: {verdict}{by}', flush=True)

print(f'\nclocks mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
