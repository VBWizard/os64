#!/usr/bin/env python3
"""One deliberate break at a time to the front door's security rules
(userland/libdom: dom/frames.h over browsing_context.inc, frames.c and
browsing.c), against tools/test_dom_host.sh --frames-door: a mutant is CAUGHT
when the suite fails, MISSED when it passes, which means a test is missing
and gets written. A build failure is neither.

What is broken: the same-origin test of contentDocument and of frameElement;
the release of a frame element at discard and at its holder's departure
finish; and each refusal a child's creation keeps with script on the stack
(browsing_context.inc § A CHILD'S CREATION INSIDE A TASK), with the door's
own refusals of a cluster without the settings, an origin-less member, a
departed parent, an element outside the parent's tree and an element that
already holds a context; the discard of a record whose window identity
failed; and a root binding's refusal that would write an outcome an
enclosing call is using.

The shape is test_dom_wrapper_mutants.py's: each mutant is applied to the
tree's copy of its file, the suite is run, and the file is put back from the
bytes read before the change, checked byte for byte, whatever happens. Run
it through tools/mutants_parallel.py, never beside another harness that edits
the same tree; the per-mutant logs are in --logs.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/dom-frames-door-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

CASES = 'bash tools/test_dom_host.sh --frames-door'
CONTEXTS = 'userland/libdom/browsing_context.inc'
FRAMES = 'userland/libdom/frames.c'
BROWSING = 'userland/libdom/browsing.c'
CORE = 'userland/libdom/core.c'

mutants = [
    ('content-document-across-origins', FRAMES,
     '    if (!active || !d_delivery_active(active) || !dom->binding_origin || !active->binding_origin ||\n'
     '        !way_origin_same(dom->binding_origin, active->binding_origin))\n',
     '    if (!active || !d_delivery_active(active))\n'),
    ('frame-element-across-origins', BROWSING,
     '            if (!attached || !d_frame_link_live(browsing) || !context->binding_origin ||\n'
     '                !holder->binding_origin || !way_origin_same(context->binding_origin, holder->binding_origin))\n',
     '            if (!attached || !d_frame_link_live(browsing) || !holder)\n'),
    ('discard-keeps-the-frame-element', CONTEXTS,
     '        context_release_frame(context);\n        context_unlink(context);\n',
     '        context_unlink(context);\n'),
    ('departure-finish-keeps-the-frame-element', CORE,
     '    if (dom->cluster) d_context_release_frames(dom->cluster, dom);\n',
     ''),
    ('a-child-under-an-aliased-outcome', CONTEXTS,
     '        status = OS64_JS_OK;\n    }\n    if (status != OS64_JS_OK) return status;\n',
     '        status = OS64_JS_OK;\n    }\n    if (status != OS64_JS_OK && status != OS64_JS_BUSY) return status;\n'),
    ('a-child-in-a-poisoned-cluster', CONTEXTS,
     '    if (cluster->poisoned || cluster->drained) return outcome->status = OS64_JS_FAILED_RUNTIME;\n'
     '    if (cluster->recovering || cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;\n',
     '    if (cluster->drained) return outcome->status = OS64_JS_FAILED_RUNTIME;\n'
     '    if (cluster->recovering || cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;\n'),
    ('a-child-in-a-drained-cluster', CONTEXTS,
     '    if (cluster->poisoned || cluster->drained) return outcome->status = OS64_JS_FAILED_RUNTIME;\n'
     '    if (cluster->recovering || cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;\n',
     '    if (cluster->poisoned) return outcome->status = OS64_JS_FAILED_RUNTIME;\n'
     '    if (cluster->recovering || cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;\n'),
    ('a-child-while-recovering', CONTEXTS,
     '    if (cluster->recovering || cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;\n',
     '    if (cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;\n'),
    ('a-child-under-a-cluster-loan', CONTEXTS,
     '    if (cluster->recovering || cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;\n',
     '    if (cluster->recovering) return outcome->status = OS64_JS_BUSY;\n'),
    ('a-child-under-a-member-loan', CONTEXTS,
     '        if (cluster->members[i]->provider_borrows || cluster->members[i]->departure_finishing)\n',
     '        if (cluster->members[i]->departure_finishing)\n'),
    ('a-child-during-a-departure-finish', CONTEXTS,
     '        if (cluster->members[i]->provider_borrows || cluster->members[i]->departure_finishing)\n',
     '        if (cluster->members[i]->provider_borrows)\n'),
    # A DISCARDED parent is refused twice over (it has no active binding, so
    # the door finds no holder), so the dead parent broken here is a departed
    # one, which only the delivery test refuses.
    ('a-child-of-a-departed-parent', CONTEXTS,
     '(!context_member(cluster, parent) || parent->discarded || !d_delivery_active(parent->active))',
     '(!context_member(cluster, parent) || parent->discarded)'),
    ('an-element-holding-a-context-takes-another', CONTEXTS,
     '        if (at->frame_element == element) return false;\n',
     '        if (!at) return false;\n'),
    ('a-member-without-an-origin', CONTEXTS,
     '        if (!cluster->members[i]->binding_origin) return false;\n',
     '        if (!cluster->members[i]) return false;\n'),
    ('a-cluster-without-the-settings', CONTEXTS,
     '    if (!cluster->timer_settings || !cluster->listener_settings || !cluster->scheduled_settings ||\n'
     '        !cluster->handler_settings || !cluster->observer_settings || !cluster->custom_settings ||\n'
     '        !cluster->synchronous_settings || !cluster->stream_callback_settings) return false;\n',
     ''),
    ('a-frame-element-outside-the-parents-tree', CONTEXTS,
     '    if (os64_html_node_document(element) != document || os64_html_shadow_including_root(element) != document)\n'
     '        return false;\n',
     '    if (!document) return false;\n'),
    ('an-identity-failure-keeps-its-record', CONTEXTS,
     '    context_change_commit(context, NULL, true);\n    return result;\n',
     '    return result;\n'),
    ('a-root-binding-writes-an-aliased-outcome', CORE,
     '        if (status == OS64_JS_OK) outcome->status = OS64_JS_BAD_ARGUMENT;\n        return admission;\n',
     '        (void)status;\n        outcome->status = OS64_JS_BAD_ARGUMENT;\n        return admission;\n'),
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

print(f'\ndom frames door mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
