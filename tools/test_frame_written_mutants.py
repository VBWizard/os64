#!/usr/bin/env python3
"""One deliberate break at a time to a frame's document reopened (IFRAME.md
§ A frame's document reopened): libdom's half against the DOM host's own
reopening host (tools/test_dom_frame_write.inc, `--frame-write`) and
yonder's against the scripted-page host's written cases
(tools/test_yonder_frames_written.inc, YONDER_FRAMES_ONLY=written, and
for a reopened about:blank a script asked for, the blank cases'
tools/test_yonder_frames_blank.inc, YONDER_FRAMES_ONLY=blank). A
mutant is CAUGHT when its cases fail, and MISSED when they pass, which
means a test is missing and gets written. A build failure is neither.
libhtml's reopen parser has its own mutants
(tools/test_html_made_mutants.py's reopen rows).

The shape is test_yonder_frame_scripts_mutants.py's: each mutant is applied
to the worktree's copy of its file, its cases are run, and the file is put
back from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py; the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/frame-written-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

WINDOW = 'userland/libdom/window.c'
DOCUMENT = 'userland/libdom/document.c'
EVENT = 'userland/libdom/event.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
DOM = 'bash tools/test_dom_host.sh --frame-write'
WRITTEN = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=written bash tools/test_yonder_scripts_host.sh'
BLANK = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=blank bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # libdom: open() over a running script of the parser answers the
    # document, and the open steps keep their order and their erase.
    ('open-answers-at-a-point', WINDOW,
     '    if (reopen_insertion(window) == OS64_DOM_INSERTION_POINT) return 1;\n', '', DOM),
    ('open-refusal-changes-nothing', WINDOW,
     '    if (status != OS64_HTML_OK) {\n        d_free(window, address);',
     '    if (status == 99) {\n        d_free(window, address);', DOM),
    ('open-erases-document-listeners', WINDOW,
     '    d_handlers_erase(window, document);\n    d_window_handlers_erase(window);\n',
     '    d_window_handlers_erase(window);\n', DOM),
    ('open-erases-window-listeners', WINDOW,
     '    d_handlers_erase(window, document);\n    d_window_handlers_erase(window);\n',
     '    d_handlers_erase(window, document);\n', DOM),
    ('open-address-is-the-entry-documents', WINDOW,
     '        if (member->realm == realm && d_delivery_active(member)) return member;',
     '        if (member->realm == realm && d_delivery_active(member)) return caller;', DOM),
    ('open-address-drops-fragment', WINDOW,
     'copy_text(window, from, before_fragment(from))', 'copy_text(window, from, os64_strlen(from))', DOM),
    # A document its own script opens keeps its address, its base and what
    # goes with them, in each of the three that hold them.
    ('open-by-itself-drops-the-base', WINDOW,
     '    if (entry != window) {\n        const char *from = page_url(entry);',
     '    if (true) {\n        const char *from = page_url(entry);', DOM),
    ('member-opened-by-itself-drops-the-base', SCRIPTS,
     '        s->requester = NULL;\n    }\n    s->options.reopen->commit(',
     '        s->requester = NULL;\n    }\n    os64_free(s->base);\n    s->base = NULL;\n    s->options.reopen->commit(', WRITTEN),
    ('frame-opened-by-itself-inherits-nothing', YONDER,
     '        c->frame_inherits = c->frame_srcdoc = c->frame_memory = false;\n    }\n',
     '        c->frame_inherits = c->frame_srcdoc = c->frame_memory = false;\n    }\n    c->frame_inherits = false;\n', WRITTEN),
    ('frame-opened-by-itself-is-another-kind', YONDER,
     '        c->frame_inherits = c->frame_srcdoc = c->frame_memory = false;\n    }\n',
     '        c->frame_inherits = c->frame_srcdoc = c->frame_memory = false;\n    }\n    c->frame_srcdoc = c->frame_memory = false;\n', WRITTEN),
    ('frame-opened-by-itself-drops-the-base-it-was-given', YONDER,
     '    if (url != NULL) {\n        os64_free(c->frame_base);\n        c->frame_base = NULL;\n',
     '    os64_free(c->frame_base);\n    c->frame_base = NULL;\n    if (url != NULL) {\n', WRITTEN),
    ('member-opened-by-itself-drops-its-cookies-address', SCRIPTS,
     '        s->requester = NULL;\n    }\n    s->options.reopen->commit(',
     '        s->requester = NULL;\n    }\n    os64_free(s->requester);\n    s->requester = NULL;\n    s->options.reopen->commit(', WRITTEN),
    ('frame-opened-by-itself-is-no-longer-asked', YONDER,
     '    if (url != NULL) {\n        os64_free(c->frame_base);\n',
     '    c->frame_asked = false;\n    if (url != NULL) {\n        os64_free(c->frame_base);\n', WRITTEN),
    ('frame-opened-by-itself-loses-its-holders-cookies', YONDER,
     '    if (url != NULL) {\n        os64_free(c->frame_base);\n',
     '    c->frame_holders_cookies = false;\n    if (url != NULL) {\n        os64_free(c->frame_base);\n', WRITTEN),
    ('open-base-is-the-new-address', WINDOW,
     '        d_free(window, window->base_url);\n        window->base_url = NULL;\n', '', WRITTEN),
    ('open-readiness-loading', WINDOW,
     '    window->readiness = OS64_DOM_LOADING;\n    if (d_provider_enter(window)) {\n        reopen->commit(',
     '    if (d_provider_enter(window)) {\n        reopen->commit(', DOM),
    # libdom: where a write goes.
    ('write-ignored-when-held', WINDOW,
     '        if (at == OS64_DOM_INSERTION_NONE_IGNORED) return JS_UNDEFINED;\n', '', DOM),
    ('write-at-the-point', WINDOW,
     '    if (at == OS64_DOM_INSERTION_POINT) {\n        if (host_write(window, text, length)',
     '    if (at == 99) {\n        if (host_write(window, text, length)', DOM),
    ('settle-runs-the-written-script', WINDOW,
     '    while (status != OS64_HTML_BAD_ARGUMENT && w->inside != NULL) {',
     '    while (false && w->inside != NULL) {', DOM),
    # libdom: the end, in Chrome's order.
    ('end-dcl-unless-held', WINDOW,
     '    if ((w->end & OS64_DOM_WRITTEN_DOM_LOADED) && written_fire(window, document, "DOMContentLoaded", true) < 0)',
     '    if (written_fire(window, document, "DOMContentLoaded", true) < 0)', DOM),
    ('end-complete-whatever-is-held', WINDOW,
     '    if (written_readiness(window, OS64_DOM_COMPLETE) < 0) return -1;\n'
     '    if (!(w->end & OS64_DOM_WRITTEN_LOAD) || !written_goes_on(window, reopened) || window->window_loading) return 0;',
     '    if (!(w->end & OS64_DOM_WRITTEN_LOAD) || !written_goes_on(window, reopened) || window->window_loading) return 0;\n'
     '    if (written_readiness(window, OS64_DOM_COMPLETE) < 0) return -1;', DOM),
    ('end-load-unless-held', WINDOW,
     '    if (!(w->end & OS64_DOM_WRITTEN_LOAD) || !written_goes_on',
     '    if (!written_goes_on', DOM),
    # libdom: a reopen before the window's load ends the sequence, at each
    # boundary (the DOMContentLoaded and "complete" ones a kept difference).
    ('end-stops-at-a-reopen-at-interactive', WINDOW,
     '    if (written_readiness(window, OS64_DOM_INTERACTIVE) < 0) return -1;\n'
     '    if (!written_goes_on(window, reopened)) return 0;\n',
     '    if (written_readiness(window, OS64_DOM_INTERACTIVE) < 0) return -1;\n', DOM),
    ('end-stops-at-a-reopen', WINDOW,
     '        return -1;\n    if (!written_goes_on(window, reopened)) return 0;\n'
     '    if (written_readiness(window, OS64_DOM_COMPLETE) < 0) return -1;',
     '        return -1;\n    if (written_readiness(window, OS64_DOM_COMPLETE) < 0) return -1;', DOM),
    ('end-stops-at-a-reopen-at-complete', WINDOW,
     ' || !written_goes_on(window, reopened) || window->window_loading) return 0;',
     ' || window->window_loading) return 0;', DOM),
    ('end-goes-on-asks-the-reopen', WINDOW,
     '    return window->reopened == reopened && d_delivery_active(window);',
     '    return (void)reopened, d_delivery_active(window);', DOM),
    # libdom: one end, one element load. A reopen inside the window's load
    # leaves the element its load; a document reopened and ended inside
    # the window's load, the end's own dispatch or the host's, fires none.
    ('end-element-load-kept-after-a-reopen', WINDOW,
     '    if (result == 0 && parent != NULL && d_in_window_tree(parent, w->element)) {',
     '    if (result == 0 && written_goes_on(window, reopened) && parent != NULL &&\n'
     '        d_in_window_tree(parent, w->element)) {', DOM),
    ('end-inside-the-load-fires-no-load', WINDOW,
     ' || !written_goes_on(window, reopened) || window->window_loading) return 0;',
     ' || !written_goes_on(window, reopened)) return 0;', DOM),
    ('end-marks-its-window-load', WINDOW,
     '    window->window_loading = true;\n    int result = written_fire(window, NULL, "load", false);',
     '    int result = written_fire(window, NULL, "load", false);', DOM),
    ('host-dispatch-marks-the-window-load', EVENT,
     '    dom->window_loading = loading || window_load;',
     '    dom->window_loading = loading;', WRITTEN),
    ('commit-told-the-element-is-hearing', WINDOW,
     '                       window->written_muted || d_birth_hearing(window));',
     '                       d_birth_hearing(window));', DOM),
    ('open-origin-is-the-documents', WINDOW,
     '    if (entry != window && (entry == NULL || !way_origin_same(&theirs, &mine))) {',
     '    if (entry != window && entry == NULL) {', DOM),
    ('open-refuses-a-table-without-prepare', WINDOW,
     '    if (reopen->prepare == NULL || reopen->commit == NULL) {\n        d_error(ctx, "InvalidStateError", WRITE_ENDED);',
     '    if (false) {\n        d_error(ctx, "InvalidStateError", WRITE_ENDED);', DOM),
    ('end-event-in-its-owner-realm', WINDOW,
     '    os64_dom_t *owner = node != NULL ? d_owner(window, node) : window;\n    if (!d_delivery_active(owner)) return 0;',
     '    os64_dom_t *owner = window;\n    if (!d_delivery_active(owner)) return 0;', DOM),
    # libdom: a dispatch finding the readiness already there moves nothing.
    ('already-there-moves-nothing', DOCUMENT,
     '    if (next == dom->readiness) return false;\n', '', DOM),
    # yonder's member: the insertion point, the counter, the items.
    ('member-point-while-writing', SCRIPTS,
     '    if (s->writing)\n        return OS64_DOM_INSERTION_POINT;\n', '', WRITTEN),
    ('member-counts-scripts-from-files', SCRIPTS,
     '    if (holds)\n        s->destructive++;\n', '', WRITTEN),
    ('member-releases-old-items', SCRIPTS,
     '    if (status == OS64_HTML_OK)\n        reopen_release(s);\n',
     '    if (status == OS64_HTML_OK && s->dead)\n        reopen_release(s);\n', WRITTEN),
    ('member-base-is-the-new-address', SCRIPTS,
     '        os64_free(s->base);\n        s->base = NULL;\n        os64_free(s->requester);',
     '        os64_free(s->requester);', WRITTEN),
    ('member-keeps-the-running-item', SCRIPTS,
     '        bool open = (int32_t)i == s->running;', '        bool open = false;', WRITTEN),
    ('member-written-script-gives-the-point-back', SCRIPTS,
     '    if (it->written)\n        s->writing = it->writing_before;\n', '', WRITTEN),
    # yonder's window: the WRITTEN load.
    ('load-scripting-is-the-frames', YONDER,
     '    opt.scripting = frame_runs_own_scripts(c, c->sandbox);', '    opt.scripting = false;', WRITTEN),
    ('commit-drops-the-old-document', YONDER,
     '    frame_document_drop(c);\n    os64_page_free(c->way.model);',
     '    os64_page_free(c->way.model);', WRITTEN),
    ('commit-forgets-what-was-owed', YONDER,
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_HASHCHANGE | FRAME_OWES_ABORTED);\n'
     '    for (int32_t i = 0; i < c->nevents; i++)',
     '    for (int32_t i = 0; i < c->nevents; i++)', WRITTEN),
    ('written-load-ends-with-its-frame', YONDER,
     '    if (l->state == FRAME_LOAD_WRITTEN) {\n        (void)os64_html_parser_abandon(l->parser);\n',
     '    if (l->state == FRAME_LOAD_WRITTEN) {\n', WRITTEN),
    ('a-write-finds-a-written-parser', YONDER,
     '    return c != NULL && c->load != NULL && c->load->state == FRAME_LOAD_WRITTEN ? c->load->parser : NULL;',
     '    return c != NULL && c == NULL ? c->load->parser : NULL;', WRITTEN),
    ('append-waits-behind-a-stop', YONDER,
     '    if (c->load->stopped)\n        return OS64_HTML_SCRIPT;\n    return frame_written_parsed(c, r, out);',
     '    return frame_written_parsed(c, r, out);', WRITTEN),
    ('close-leaves-the-end-to-the-stop', YONDER,
     '    if (r == OS64_HTML_SCRIPT && (l->stopped || l->inside))\n        return OS64_HTML_OK;\n', '', WRITTEN),
    ('end-holds-for-frames-and-style', YONDER,
     '    if (!frame_load_ready(c, now) || frame_written_holds(c->way.doc)) {',
     '    if (!frame_load_ready(c, now) || (frame_written_holds(c->way.doc) && c == NULL)) {', WRITTEN),
    ('end-element-load-muted-in-yonder', YONDER,
     '    out->element = c->frame_load_muted ? NULL : c->frame;',
     '    out->element = c->frame;', WRITTEN),
    # yonder: the mute flag is the reopened document's.
    ('mute-flag-set-at-the-reopen', YONDER,
     '    c->frame_load_muted |= muted || c->frame_load_hearing;\n', '    (void)muted;\n', WRITTEN),
    ('mute-flag-from-the-turn', YONDER,
     '    c->frame_load_muted |= muted || c->frame_load_hearing;',
     '    c->frame_load_muted |= muted;', WRITTEN),
    ('mute-flag-read-by-the-turn', YONDER,
     '        !frames_connected(c->frame_doc, element) || c->frame_load_muted)',
     '        !frames_connected(c->frame_doc, element))', WRITTEN),
    ('mute-flag-cleared-by-the-next-commit', YONDER,
     '    c->frame_load_muted = c->frame_load_unheard = false;\n', '    c->frame_load_unheard = false;\n', WRITTEN),
    # yonder: a reopened about:blank a script asked for is the opener's.
    ('reopen-ends-the-asked-blank', YONDER,
     '        os64_free(c->frame_base);\n        c->frame_base = NULL;\n        c->frame_asked = c->frame_holders_cookies = false;\n', '', BLANK),
    # An end held inside the window's own load owes a load nobody hears
    # (os64_dom_written_t.window_loading, Page.frame_load_unheard): libdom
    # tells it, yonder marks it on both holding paths, and the load step
    # takes it with nothing dispatched.
    ('window-loading-told-to-the-host', WINDOW,
     '    out->window_loading = window->window_loading;\n', '', DOM),
    ('held-unheard-on-the-deferring-path', YONDER,
     '        frame_owe(c, FRAME_OWES_LOAD);\n        c->frame_load_unheard = out->window_loading;\n'
     '        return;\n    }\n    out->end |= OS64_DOM_WRITTEN_DOM_LOADED;',
     '        frame_owe(c, FRAME_OWES_LOAD);\n        return;\n    }\n    out->end |= OS64_DOM_WRITTEN_DOM_LOADED;',
     WRITTEN),
    ('held-unheard-on-the-held-path', YONDER,
     '    if (!frame_load_ready(c, now) || frame_written_holds(c->way.doc)) {\n        frame_owe(c, FRAME_OWES_LOAD);\n'
     '        c->frame_load_unheard = out->window_loading;\n',
     '    if (!frame_load_ready(c, now) || frame_written_holds(c->way.doc)) {\n        frame_owe(c, FRAME_OWES_LOAD);\n',
     WRITTEN),
    ('unheard-load-fires-nothing', YONDER,
     '    if (c->frame_load_unheard) {\n        c->frame_load_unheard = false;\n',
     '    if (false) {\n        c->frame_load_unheard = false;\n', WRITTEN),
    # yonder: a written document never closed is laid out as it grows.
    ('written-parse-is-laid-out', YONDER,
     '    if (c->load != NULL && c->load->parser != NULL && c->load->state != FRAME_LOAD_WRITTEN) {',
     '    if (c->load != NULL && c->load->parser != NULL) {', WRITTEN),
    # yonder: a refusal inside the call births and departs nothing there.
    ('refusal-ends-as-the-end-does', YONDER,
     '        frame_written_over(c, out, "bigger or deeper than this browser reads; what was read is shown");',
     '        frame_load_stops(c, "bigger or deeper than this browser reads; what was read is shown");', WRITTEN),
    ('refusal-owes-its-events', YONDER,
     '        c->frame_events_owed |= FRAME_OWES_DOM_LOADED;\n        frame_owe(c, FRAME_OWES_LOAD);\n        return;\n'
     '    }\n    out->end = OS64_DOM_WRITTEN_ENDED;',
     '        return;\n    }\n    out->end = OS64_DOM_WRITTEN_ENDED;', WRITTEN),
    # yonder's member: the counter lowered before the script's load, and
    # what the reopened document inherited let go.
    ('destructive-lowered-before-the-load', SCRIPTS,
     '        os64_dom_set_current_script(s->dom, NULL);\n        holds = destructive_end(s, holds);\n',
     '        os64_dom_set_current_script(s->dom, NULL);\n', WRITTEN),
    ('reopen-asks-cookies-as-its-address', SCRIPTS,
     '        os64_free(s->requester);\n        s->requester = NULL;\n    }\n    s->options.reopen->commit(',
     '    }\n    s->options.reopen->commit(', WRITTEN),
    ('reopen-is-no-srcdoc-document', YONDER,
     '    c->frame_inherits = c->frame_srcdoc = c->frame_memory = false;',
     '    c->frame_inherits = c->frame_memory = false;', WRITTEN),
    ('reopen-keeps-its-inherited-encryption', YONDER,
     '    c->encrypted = page_encrypted(c);\n    if (c->frame_referrer == NULL) {', '    if (c->frame_referrer == NULL) {', WRITTEN),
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

print(f'\nframe written mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
