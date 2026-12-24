#!/usr/bin/env python3
"""One deliberate break at a time to WEB STORAGE ACROSS A PAGE'S WINDOWS
(userland/libdom/storage.c § ONE AREA FOR THE PAGE and § THE STORAGE
EVENT; IFRAME.md § As built (F.14)): one area per origin and kind, the
cluster's, each same-origin window's Storage a view of it, and a write that
changes it told to the page's other windows of its origin by a `storage`
event queued as the writer's task closes. A mutant is CAUGHT when its
suites fail, MISSED when they pass, which means a test is missing and gets
written. A build failure is neither.

What is broken: the area's key widened past the origin, an area per window,
the changes made with no provider not handed over, a first touch asking
while another member's provider is out, a provider-less drain dropping the
changes another view could commit, an area freed under its views; and for
the event: the writer hearing itself, another origin hearing, a window gone
hearing, a record made with no window to hear it, the cap ignored, an empty
clear told, the events never queued, the url not the writer's, the
storageArea of the wrong kind, a window gone before its task runs still
hearing, a lost task not counted, a refused record still writing, a native
task's state never released, and StorageEvent's storageArea check, its
dictionary's read order and createEvent's interface.

The shape is test_dom_receivers_mutants.py's: each mutant names the suites
that judge it, is applied to the tree's copy of its file, the suites are
run, and the file is put back from the bytes read before the change,
checked byte for byte, whatever happens. Run it through
tools/mutants_parallel.py, never beside another harness that edits the same
tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/dom-storage-frames-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

DOOR = 'tools/test_dom_host.sh --frames-door'
EVENTS = 'tools/test_dom_host.sh --part storage-events'
DOCUMENT = 'tools/test_dom_host.sh --part document'
STORAGE_C = 'userland/libdom/storage.c'
EVENT_C = 'userland/libdom/event.c'
REPORT_C = 'userland/libdom/report.c'
MESSAGE_C = 'userland/libdom/message.c'

mutants = [
    # One area for the page.
    ('area-key-widened', STORAGE_C,
     '    while (area != NULL && (area->which != which || !way_origin_same(&area->key, &origin))) area = area->next;',
     '    while (area != NULL && area->which != which) area = area->next;', (DOOR,)),
    ('area-per-window', STORAGE_C,
     '    return dom->cluster != NULL ? &dom->cluster->storage_areas : &dom->storage_areas;',
     '    return &dom->storage_areas;', (DOOR,)),
    ('area-unkept-not-handed-over', STORAGE_C,
     '    if (area->unkept && !hand_over(area)) return area;',
     '    if (area->unkept && false && !hand_over(area)) return area;', (DOOR,)),
    ('area-touch-mid-loan-asks', STORAGE_C,
     '    if (!kept(area) || area->asked || !reaches(dom, area) || d_provider_busy(dom)) return area;',
     '    if (!kept(area) || area->asked || !reaches(dom, area)) return area;', (DOOR,)),
    ('area-drain-drops-owed', STORAGE_C,
     '        if (view != NULL && !kept(view->area) && view->area->changes.count != 0) {',
     '        if (view != NULL && view->area->changes.count != 0) {', (DOOR,)),
    ('area-freed-under-views', STORAGE_C,
     '        if (area->views != NULL) continue;\n', '        if (area->views != NULL && false) continue;\n', (DOOR,)),
    # The storage event.
    ('event-writer-hears', STORAGE_C,
     '    if (member == writer || member->kind != D_KIND_WINDOW',
     '    if ((void)writer, member->kind != D_KIND_WINDOW', (DOOR,)),
    ('event-other-origin-hears', STORAGE_C,
     '    return way_origin_same(d_document_origin_at(member), key);\n}', '    return (void)key, true;\n}', (DOOR,)),
    ('event-classic-window-hears', STORAGE_C,
     ' || member->storage_event_prototype == NULL ||', ' ||', (EVENTS,)),
    ('event-any-window-listening', STORAGE_C,
     '!d_window_listens(member, D_EVENT_STORAGE)) continue;', '!d_event_listens(member, D_EVENT_STORAGE)) continue;',
     (DOOR,)),
    ('event-gone-hears', STORAGE_C,
     '        !d_activity_eligible(member) || d_window_gone(member))', '        !d_activity_eligible(member))', (DOOR,)),
    ('event-record-without-peer', STORAGE_C,
     '    if (!heard) return true;\n', '', (EVENTS,)),
    ('event-cap-ignored', STORAGE_C,
     '    if (size > RECORDS_MAX - view->area->record_bytes) {', '    if (false) {', (EVENTS,)),
    ('event-empty-clear-told', STORAGE_C,
     '        if (area->map.count == 0) return JS_UNDEFINED;\n', '', (DOOR,)),
    ('event-never-queued', REPORT_C, '    d_storage_events_flush(dom);\n', '', (DOOR,)),
    ('event-url-not-writer', STORAGE_C,
     '    const char *url = view->dom->url != NULL ? view->dom->url : "about:blank";',
     '    const char *url = "about:blank";', (DOOR,)),
    ('event-area-wrong-kind', STORAGE_C,
     '    JSValue area = storage_object(dom, ctx, record->which);',
     '    JSValue area = storage_object(dom, ctx, OS64_DOM_STORAGE_LOCAL);', (DOOR,)),
    ('event-run-gone-hears', STORAGE_C,
     '    if (!d_delivery_active(dom) || d_window_gone(dom) || !d_window_listens(dom, D_EVENT_STORAGE)) return;',
     '    if (!d_delivery_active(dom) || !d_window_listens(dom, D_EVENT_STORAGE)) return;', (DOOR,)),
    ('event-unqueued-uncounted', STORAGE_C, '                cluster->storage_events_unqueued++;\n', '', (EVENTS,)),
    ('event-refused-record-writes', STORAGE_C,
     '                     was ? was->value_length : 0, value->data, value->length, &record, &dropped))\n'
     '        return d_error(ctx, "QuotaExceededError", "Storage quota exceeded");',
     '                     was ? was->value_length : 0, value->data, value->length, &record, &dropped))\n'
     '        (void)0;', (EVENTS,)),
    ('event-native-never-released', MESSAGE_C,
     '    if (message->native_release != NULL) message->native_release(message->native);\n', '', (DOOR,)),
    # StorageEvent.
    ('storageevent-any-area', EVENT_C,
     '        if (!d_storage_is(value)) return JS_ThrowTypeError(', '        if (false) return JS_ThrowTypeError(',
     (DOOR,)),
    ('storageevent-read-order', EVENT_C,
     '    static const char *const names[] = {"key", "newValue", "oldValue", "storageArea", "url"};\n'
     '    static const int members[] = {SE_KEY, SE_NEW, SE_OLD, SE_AREA, SE_URL};',
     '    static const char *const names[] = {"key", "oldValue", "newValue", "url", "storageArea"};\n'
     '    static const int members[] = {SE_KEY, SE_OLD, SE_NEW, SE_URL, SE_AREA};', (DOOR,)),
    ('storageevent-create-plain', EVENT_C, '{"storageevent", C_STORAGE, 0}', '{"storageevent", C_UNBUILT, 0}',
     (DOCUMENT,)),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, suites in mutants:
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
    codes = []
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            for suite in suites:
                script, *flags = suite.split()
                try:
                    result = subprocess.run(['bash', str(root / script), *flags], cwd=root, stdout=out, stderr=out,
                                            timeout=2400)
                    codes.append(result.returncode)
                except subprocess.TimeoutExpired:
                    codes.append('timeout')
                if codes[-1] != 0:
                    break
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
    elif any(code != 0 for code in codes):
        caught.append(name)
        verdict = 'caught'
    else:
        missed.append(name)
        verdict = 'MISSED'
    print(f'{name}: {verdict}', flush=True)

print(f'\ndom storage frames mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
