#!/usr/bin/env python3
"""One deliberate break at a time to the front door's security rules
(userland/libdom: dom/frames.h over browsing_context.inc, frames.c and
browsing.c, and what a document's origin decides), against tools/test_dom_host.sh --frames-door: a mutant is CAUGHT
when the suite fails, MISSED when it passes, which means a test is missing
and gets written. A build failure is neither.

What is broken: the same-origin test of contentDocument and of frameElement;
the release of a frame element at discard and at its holder's departure
finish; and each refusal a child's creation keeps with script on the stack
(browsing_context.inc § A CHILD'S CREATION INSIDE A TASK), with the door's
own refusals of a cluster without the settings, an origin-less member, a
departed parent, an element outside the parent's tree and an element that
already holds a context; the exception thrown when the host's frame hook or
navigation policy spends the script's time, or when a listener or a custom
element's reaction before this one did; the discard of a record whose window identity
failed; a root binding's refusal that would write an outcome an
enclosing call is using; and the keep (window_keep.inc, dom/frames.h § THE
KEEP): the refusals of its prepare and of its commit a host can reach, the
parts of the window it gives the arrived document, the Selection and timing
entry made only for a window that has them, and its requests cut oldest
first, each ending by its queued failure alone (fetch.c, xhr.c); and the
fallback base a host hands (os64_dom_options_t.base_url): its copy at
install and at the keep, and each resolver's use of it in place of the
document's address, where a form's missing action still reads the address.
And the document's origin (url.c d_document_origin): each check that asks
it put back on the address's origin, the refusal of storage and cookies to
an opaque origin and its exception for a file's, the file mark libway sets
and a re-tokening keeps, the HTMLDocument and XMLDocument prototypes, and
object's and embed's members. And the sandbox word (IFRAME.md § Sandbox):
a frame's word holding its parent's and a word refusing an origin refused
a tuple one, at each door that makes a binding or gives a window a
document; the doors it shuts (scripts by a verb and by the parser, import
maps, handler attributes, timers, noscript's parse, dialogs, forms,
document.domain), the window's handlers at a keep, the navigation
request's restrictions, and the one line per door per document, told as
every host hook is. And a retired realm (IFRAME.md § A retired realm): the
kind of its retirement and the host's reason for a discard, its jobs
closed when its page goes, the origin question it answers, access by
origin alone, each act's own gate, and the members a navigated-away window
answers from its browsing context, and a live window's registration of a
callback whose realm has retired, answered without running it at each
door (report.c d_capture_retired); and the owner's door (internal.h), a
retired window's member answering its inert row, counted, and the page's
microtask through it queued as the callback's window's, and a removed
frame's made document still opened, written and closed (implementation.c
writer_admit). And a page tree's blob URLs (BLOB_URLS.md § 6): a take and
a revoke held to the asker's origin, the host token an opaque origin with
no identity names and takes as, the owner a window's first createObjectURL
issues, each window's entries ended with it where a window ends, and a
host token honoured only as issued. A mutant naming a probe of its own
runs that probe instead of --frames-door.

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
# A mutant's own probe is written out as a whole command, as CASES is:
# tools/mutants_parallel.py finds the suites to run first by reading the
# commands written here, so a probe pieced together at run time would be
# read as the whole DOM suite.
IDENTITY = 'bash tools/test_dom_host.sh --window-identity'
OPENS = 'bash tools/test_dom_host.sh --window-open'
RETIREMENT = 'bash tools/test_dom_host.sh --retirement'
BLOBS = 'bash tools/test_dom_host.sh --blob'
CONTEXTS = 'userland/libdom/browsing_context.inc'
FRAMES = 'userland/libdom/frames.c'
BROWSING = 'userland/libdom/browsing.c'
CORE = 'userland/libdom/core.c'
INTERNAL = 'userland/libdom/internal.h'
VIEW = 'userland/libdom/view.c'
KEEP = 'userland/libdom/window_keep.inc'
FETCH = 'userland/libdom/fetch.c'
XHR = 'userland/libdom/xhr.c'
STORAGE = 'userland/libdom/storage.c'
URL = 'userland/libdom/url.c'
CLASSIC = 'userland/libdom/classic.c'
DOCUMENT = 'userland/libdom/document.c'
BLOB_URL = 'userland/libdom/blob_url.c'
MSE = 'userland/libdom/mse.c'
REPORT = 'userland/libdom/report.c'
MESSAGE = 'userland/libdom/message.c'
SHADOW = 'userland/libdom/shadow.c'
IMPLEMENTATION = 'userland/libdom/implementation.c'
ORIGIN = 'userland/libway/origin.c'
WINDOW = 'userland/libdom/window.c'
MIXIN = 'userland/libdom/mixin.c'
CONTROLS = 'userland/libdom/controls.c'
SHEETS = 'userland/libdom/sheets.c'
AUTHORITY = 'userland/libdom/navigation_authority.inc'
OPEN = 'userland/libdom/window_open.inc'
CLONE = 'userland/libdom/clone.c'
TIMER = 'userland/libdom/timer.c'
EVENT = 'userland/libdom/event.c'
ANIMATION = 'userland/libdom/animation.c'
IDLE = 'userland/libdom/idle.c'
OBSERVER = 'userland/libdom/observer.c'
RESIZE = 'userland/libdom/resize.c'
INTERSECTION = 'userland/libdom/intersection.c'
MEDIA_SESSION = 'userland/libdom/media_session.c'
BLOB = 'userland/libdom/blob.c'
CANVAS_IMAGE = 'userland/libdom/canvas_image.c'
MEDIA = 'userland/libdom/media.c'
FULLSCREEN = 'userland/libdom/fullscreen.c'
SCREEN = 'userland/libdom/screen.c'
CUSTOM = 'userland/libdom/custom.c'
ADOPTED = 'userland/libdom/adopted.c'
SUBTLE = 'userland/libdom/subtle.c'
CRYPTO = 'userland/libdom/crypto.c'
PERFORMANCE = 'userland/libdom/performance.c'
RANGE = 'userland/libdom/range.c'
GEOMETRY = 'userland/libdom/geometry.c'
CHROME = 'userland/libdom/chrome.c'
# A registration of a callback that can never run (report.c
# d_capture_retired) refused again, at each door that answers it quietly.
QUIET_REFUSAL = 'd_error(ctx, "InvalidStateError", "refused"); goto fail;'
OBSERVER_QUIET = '     * one\'s is, and never delivers. */\n    if (d_owner_look(dom, ctx).is == D_OWNER_THROWN) {\n'
OBSERVER_REFUSED = ('     * one\'s is, and never delivers. */\n'
                    '    if (d_owner_look(dom, ctx).is == D_OWNER_THROWN || !d_scheduled_live(ctx, &callback)) {\n')
IMPORTMAP = 'userland/libdom/importmap.c'
PREPARE = ('    if (!arrival || !arrival->url || !context_member(cluster, context) || binding != context->active ||\n'
           '        !os64_dom_context_keeps(context, expected, arrival->origin) ||\n')
COMMIT = ('    if (!arrival || !keep_context_fit(context, keep->expected) || context->active != dom ||\n'
          '        os64_html_document_may_promote(dom->document, arrival) != OS64_HTML_OK ||\n'
          '        os64_dom_fetches_pending(dom) > keep->failure_count)\n')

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
     '        if (at->frame_element == element && !at->frame_removed) return false;\n',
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
     '    context_change_commit(context, NULL, true, false);\n    return result;\n',
     '    return result;\n'),
    ('a-root-binding-writes-an-aliased-outcome', CORE,
     '        if (status == OS64_JS_OK) outcome->status = OS64_JS_BAD_ARGUMENT;\n        return admission;\n',
     '        (void)status;\n        outcome->status = OS64_JS_BAD_ARGUMENT;\n        return admission;\n'),
    # The keep's prepare: a record with an address, for the context's
    # active window, of a context that keeps; never while it is restless;
    # a refusal for memory says so.
    ('keep-prepare-without-a-record', KEEP, PREPARE, PREPARE.replace('!arrival || ', '')),
    ('keep-prepare-without-an-address', KEEP, PREPARE, PREPARE.replace('!arrival->url || ', '')),
    ('keep-prepare-for-another-binding', KEEP, PREPARE, PREPARE.replace(' binding != context->active ||', '')),
    ('keep-prepare-where-nothing-keeps', KEEP, PREPARE,
     PREPARE.replace('!os64_dom_context_keeps(context, expected, arrival->origin)', 'false')),
    ('keep-prepare-while-restless', KEEP,
     '    if (keep_restless(binding)) {\n', '    if (false && keep_restless(binding)) {\n'),
    ('keep-prepare-while-animating', KEEP,
     ' || dom->wa_count != 0 || dom->wa_nseen != 0 ||\n        dom->wa_tr_nseen != 0;\n', ';\n'),
    ('keep-prepare-no-memory-says-busy', KEEP,
     '    if (made) return keep;\n    if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));\n'
     '    keep_free(keep);\n    outcome->status = os64_js_realm_context(binding->realm, OS64_JS_ABI_ID, &access) ? OS64_JS_ADMISSION_REFUSED',
     '    if (made) return keep;\n    if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));\n'
     '    keep_free(keep);\n    outcome->status = os64_js_realm_context(binding->realm, OS64_JS_ABI_ID, &access) ? OS64_JS_BUSY'),
    # What it makes: the referrer, and a Selection and a timing entry
    # exactly when the window has them.
    ('keep-prepare-drops-the-referrer', KEEP,
     '        (!arrival->referrer || !arrival->referrer[0] || (keep->referrer = keep_copy(binding, arrival->referrer))) &&\n',
     ''),
    ('keep-prepare-no-selection', KEEP,
     '        (!binding->selection || (keep->selection = d_selection_fresh(binding, ctx))) &&\n', ''),
    ('keep-prepare-selection-always', KEEP,
     '        (!binding->selection || (keep->selection = d_selection_fresh(binding, ctx))) &&\n',
     '        (keep->selection = d_selection_fresh(binding, ctx)) &&\n'),
    ('keep-prepare-no-timing-entry', KEEP,
     '        (!binding->navigation_entry || (keep->entry = d_performance_entry_fresh(binding, ctx, arrival->url))) &&\n',
     ''),
    ('keep-prepare-timing-entry-always', KEEP,
     '        (!binding->navigation_entry || (keep->entry = d_performance_entry_fresh(binding, ctx, arrival->url))) &&\n',
     '        (keep->entry = d_performance_entry_fresh(binding, ctx, arrival->url)) &&\n'),
    # The commit: an arrival not yet begun, no request since the prepare,
    # and a record the context has not outlived; it discards the
    # descendants, and the context's generation rises and it is initial no
    # more.
    ('keep-commit-a-begun-arrival', KEEP, COMMIT,
     COMMIT.replace('        os64_html_document_may_promote(dom->document, arrival) != OS64_HTML_OK ||\n', '')),
    ('keep-commit-with-a-later-request', KEEP, COMMIT,
     COMMIT.replace(' ||\n        os64_dom_fetches_pending(dom) > keep->failure_count)', ')')),
    ('keep-commit-an-outlived-record', KEEP, COMMIT,
     COMMIT.replace(' !keep_context_fit(context, keep->expected) ||', '')),
    ('keep-commit-keeps-descendants', KEEP,
     '    context_discard_descendants(context, false, true);\n', ''),
    ('keep-commit-same-generation', KEEP, '    context->generation++;\n', ''),
    ('keep-commit-still-initial', KEEP, '    context->initial = false;\n', ''),
    # The window the arrived document is given: its address, referrer and
    # readiness, a null entry state, the fresh Selection, ranges and entry.
    ('keep-swap-old-address', KEEP, '    dom->url = keep->url;\n', ''),
    ('keep-swap-old-referrer', KEEP, '    dom->referrer = keep->referrer;\n', ''),
    ('keep-swap-old-readiness', KEEP, '    dom->readiness = OS64_DOM_LOADING;\n', ''),
    ('keep-swap-old-entry-state', KEEP,
     '    d_free(dom, dom->entry_state);\n    dom->entry_state = NULL;\n    dom->entry_state_length = 0;\n', ''),
    ('keep-swap-old-selection', KEEP,
     '        dom->selection = keep->selection;\n        keep->selection = selection;\n', '        (void)selection;\n'),
    ('keep-swap-old-ranges', KEEP, '    keep->holder = d_ranges_holder_swap(dom, keep->holder);\n', ''),
    ('keep-swap-old-timing-entry', KEEP,
     '    if (keep->entry) keep->entry = d_performance_entry_swap(dom, keep->entry);\n', ''),
    # The settle: the named index drained, the census told, the posted
    # failures the queue's.
    ('keep-settle-old-names', KEEP, '    d_window_index_drain(dom);\n', ''),
    ('keep-settle-census-unmarked', KEEP,
     '    if (ctx) d_census_mark_document(dom, ctx, keep->census, keep->census_name, keep->census_count);\n'
     '    else d_census_room_free(dom, keep->census, keep->census_name);\n',
     '    (void)ctx;\n    d_census_room_free(dom, keep->census, keep->census_name);\n'),
    ('keep-settle-frees-posted-failures', KEEP,
     '    for (size_t i = 0; i < used; i++) keep->failures[i] = NULL;\n', '    (void)used;\n'),
    # The cut: oldest first, marked, cancelled with its producer; its
    # failure the producer's door; nothing else answers it.
    ('cut-newest-first', FETCH,
     '            if (!r->cut) oldest = r;\n', '            if (!r->cut && oldest == NULL) oldest = r;\n'),
    ('cut-unmarked', FETCH, '        oldest->cut = true;\n', ''),
    ('cut-not-cancelled', FETCH,
     '        request_give_up(oldest, true);\n', ''),
    ('cut-answer-taken', FETCH,
     '    if (request == NULL || request->cut != cut || request->headed != body ||',
     '    (void)cut;\n    if (request == NULL || request->headed != body ||'),
    ('cut-headed-failed-as-whole', FETCH,
     '    if (!request->headed) request_step(dom, token, STEP_WHOLE, &failed,',
     '    if (true) request_step(dom, token, STEP_WHOLE, &failed,'),
    ('cut-fetch-signal-answers', FETCH, '    if (request != NULL && request->cut) return;\n', ''),
    ('cut-xhr-timeout-answers', XHR,
     '    if (request != NULL && request->cut) return JS_UNDEFINED;\n', '    (void)request;\n'),
    ('cut-xhr-says-error', XHR, '    return request->cut ? "abort" : "error";',
     '    (void)request;\n    return "error";'),
    # F3.1: the document's origin is the one it was bound with, and every
    # check below asks it (url.c d_document_origin); each mutant puts one
    # check back on the address's origin, or drops a rule of the refusal.
    ('origin-from-address', BROWSING,
     '        return JS_NewString(ctx, d_document_origin_text(context, origin, sizeof(origin)) ? origin : "null");',
     '        return JS_NewString(ctx, d_origin(context->url, origin, sizeof(origin)) ? origin : "null");'),
    ('storage-key-from-address', STORAGE,
     '    if (!d_document_origin_text(dom, area->origin, sizeof(area->origin)))',
     '    if (!d_origin(dom->url, area->origin, sizeof(area->origin)))'),
    ('storage-opaque-allowed', STORAGE,
     '        if (d_document_storage_refused(dom))\n'
     '            return d_error(ctx, "SecurityError", "Access is denied for this document");\n', ''),
    ('storage-file-denied', URL, '    return origin.opaque && !origin.file;', '    return origin.opaque;'),
    ('cookie-opaque-allowed', CLASSIC,
     '        if (d_document_storage_refused(dom))\n'
     '            return d_error(ctx, "SecurityError", "Access is denied for this document");\n', ''),
    ('cookie-averse-after-throw', CLASSIC,
     '        if (!d_window_document(dom, node)) return set ? JS_UNDEFINED : JS_NewString(ctx, "");\n',
     '        if (d_document_storage_refused(dom))\n'
     '            return d_error(ctx, "SecurityError", "Access is denied for this document");\n'
     '        if (!d_window_document(dom, node)) return set ? JS_UNDEFINED : JS_NewString(ctx, "");\n'),
    ('domain-get-from-address', DOCUMENT,
     '        d_document_origin(dom, &origin);\n        return JS_NewString(ctx, origin.opaque ? "" : origin.host);',
     '        way_origin_of(dom->url, 0, &origin);\n        return JS_NewString(ctx, origin.opaque ? "" : origin.host);'),
    ('domain-set-from-address', DOCUMENT,
     '    d_document_origin(dom, &origin);\n    bool allowed = false;',
     '    way_origin_of(dom->url, 0, &origin);\n    bool allowed = false;'),
    ('blob-origin-from-address', BLOB_URL,
     '    if (!d_document_origin_text(dom, origin, sizeof(origin)))',
     '    if (!d_origin(dom->url, origin, sizeof(origin)))'),
    ('mse-origin-from-address', MSE,
     '    if (!d_document_origin_text(dom, origin, sizeof(origin)))',
     '    if (!d_origin(dom->url, origin, sizeof(origin)))'),
    ('referrer-from-address', FETCH,
     '                d_document_origin(dom, &mine);', '                way_origin_of(dom->url, 0, &mine);'),
    ('muted-from-address', REPORT,
     '    return !d_document_origin_text(dom, page, sizeof(page)) || !os64_streq(page, script);',
     '    return !d_origin(dom->url, page, sizeof(page)) || !os64_streq(page, script);'),
    ('message-origin-from-address', MESSAGE,
     '    d_document_origin(dom, out);\n}', '    way_origin_of(dom->url, 0, out);\n}'),
    ('file-mark-dropped', ORIGIN, '        out->file = true;\n', ''),
    ('file-mark-not-kept', CORE, '    token.file = of->opaque && of->file;', '    token.file = false;'),
    ('html-document-unrefined', SHADOW,
     '    if (dom->html_document_proto != NULL && n->kind == OS64_HTML_DOCUMENT) return dom->html_document_proto->value;\n',
     ''),
    ('xml-document-as-html', IMPLEMENTATION,
     ': dom->xml_document_proto->value);', ': dom->html_document_proto->value);'),
    ('new-document-falls-back-to-html', IMPLEMENTATION,
     '    if (!JS_IsObject(prototype)) {\n', '    if (false) {\n'),
    ('object-members-gone', FRAMES,
     '    if (magic >= E_CONTENT_WINDOW) return JS_NULL;', '    if (magic >= E_CONTENT_WINDOW) return JS_UNDEFINED;'),
    ('embed-svg-gone', FRAMES,
     ': magic == E_SVG_DOCUMENT ? D_KIND(D_PROTO_OBJECT) | D_KIND(D_PROTO_EMBED) : D_KIND(D_PROTO_OBJECT);',
     ': D_KIND(D_PROTO_OBJECT);'),
    ('embedded-unbranded', FRAMES,
     '    if ((on & D_KIND(kind)) == 0) return JS_ThrowTypeError(ctx, "Illegal invocation");\n'
     '    if (magic >= E_CONTENT_WINDOW)',
     '    (void)on;\n    (void)kind;\n    if (magic >= E_CONTENT_WINDOW)'),
    # The fallback base (os64_dom_options_t.base_url): copied at install,
    # given by the keep, and what every resolver takes before the
    # document's <base href>, its address left to location and the URL.
    ('base-not-copied', CORE, '    if (selected.base_url != NULL) {\n', '    if (false) {\n'),
    ('base-fallback-is-address', WINDOW,
     '    return dom->base_url != NULL ? dom->base_url : dom->url;\n', '    return dom->url;\n'),
    ('base-resolve-by-address', WINDOW,
     '    return os64_dom_resolve(dom->document, page_base(dom), reference, out, cap);\n',
     '    return os64_dom_resolve(dom->document, page_url(dom), reference, out, cap);\n'),
    ('base-uri-by-address', MIXIN,
     '    const char *url = window && fallback != NULL ? fallback : "about:blank";\n',
     '    const char *url = window && dom->url != NULL ? dom->url : "about:blank";\n    (void)fallback;\n'),
    ('base-reflection-by-address', MIXIN,
     '            JSValue result = os64_dom_resolve(dom->document, d_fallback_base(dom), attr->value, absolute,',
     '            JSValue result = os64_dom_resolve(dom->document, dom->url, attr->value, absolute,'),
    ('base-hyperlink-by-address', MIXIN,
     '                        os64_dom_resolve(dom->document, d_fallback_base(dom), attr->value, absolute,',
     '                        os64_dom_resolve(dom->document, dom->url, attr->value, absolute,'),
    ('base-url-parse-by-address', URL,
     '    bool parsed = os64_dom_resolve(dom->document, fallback != NULL ? fallback : "about:blank", "", *out,\n',
     '    (void)fallback;\n    bool parsed = os64_dom_resolve(dom->document, dom->url != NULL ? dom->url : "about:blank", "", *out,\n'),
    ('base-control-url-by-address', CONTROLS,
     '    JSValue result = os64_dom_resolve(dom->document, d_fallback_base(dom), text, absolute, OS64_DOM_URL_MAX)\n',
     '    JSValue result = os64_dom_resolve(dom->document, dom->url, text, absolute, OS64_DOM_URL_MAX)\n'),
    ('base-base-href-by-address', CONTROLS,
     '    const char *own = d_window_document(dom, node) && fallback != NULL ? fallback : "about:blank";\n',
     '    const char *own = d_window_document(dom, node) && dom->url != NULL ? dom->url : "about:blank";\n    (void)fallback;\n'),
    ('base-form-action-by-base', CONTROLS,
     '            return JS_NewString(ctx, d_window_document(dom, node) && dom->url != NULL ? dom->url : "about:blank");\n',
     '            return JS_NewString(ctx, d_window_document(dom, node) && d_fallback_base(dom) != NULL\n'
     '                                     ? d_fallback_base(dom) : "about:blank");\n'),
    ('base-sheet-href-by-address', SHEETS,
     '    JSValue result = os64_dom_resolve(dom->document, d_fallback_base(dom), attr->value, absolute,',
     '    JSValue result = os64_dom_resolve(dom->document, dom->url, attr->value, absolute,'),
    ('base-image-src-by-address', CLASSIC,
     'os64_dom_resolve(dom->document,d_fallback_base(dom),text,absolute,sizeof(absolute))',
     'os64_dom_resolve(dom->document,dom->url,text,absolute,sizeof(absolute))'),
    ('base-authority-by-address', AUTHORITY,
     'os64_dom_resolve(entry->document, page_base(entry), text.data, request.url,',
     'os64_dom_resolve(entry->document, page_url(entry), text.data, request.url,'),
    ('base-open-by-address', OPEN,
     '        !os64_dom_resolve(entry->document, page_base(entry), url.data, address, sizeof(address))) {\n',
     '        !os64_dom_resolve(entry->document, page_url(entry), url.data, address, sizeof(address))) {\n'),
    ('base-keep-not-copied', KEEP,
     '        (!arrival->base_url || (keep->base_url = keep_copy(binding, arrival->base_url))) &&\n', ''),
    ('base-keep-old-kept', KEEP,
     '    char *url = dom->url, *referrer = dom->referrer, *base_url = dom->base_url;\n',
     '    char *url = dom->url, *referrer = dom->referrer, *base_url = keep->base_url;\n'
     '    keep->base_url = dom->base_url;\n'),
    # The sandbox word (IFRAME.md § Sandbox, as built in F3.3a): its two
    # invariants at each door that makes a binding or gives a window a
    # document, each door it shuts, and the one line per door per document.
    ('sandbox-child-lacks-parent-bit', CONTEXTS,
     '                      !sandbox_fits(parent, binding->options.sandbox)\n', '                      false\n'),
    ('sandbox-replace-lacks-parent-bit', CONTEXTS,
     '        (!discard && !sandbox_fits(context->parent, candidate->options.sandbox)))\n', '        false)\n'),
    ('sandbox-fits-ignores-parent', CONTEXTS, '    return (held & ~word) == 0;\n', '    (void)held; (void)word;\n    return true;\n'),
    ('sandbox-keep-lacks-parent-bit', KEEP, '        !sandbox_fits(context->parent, arrival->sandbox) ||\n', ''),
    ('sandbox-keep-tuple-origin', KEEP,
     '        ((arrival->sandbox & WAY_SANDBOX_ORIGIN) && !arrival->origin->opaque)) {\n', '        false) {\n'),
    ('sandbox-keep-word-not-taken', KEEP, '    dom->options.sandbox = keep->sandbox;\n', ''),
    ('sandbox-keep-doors-stay-told', KEEP, '    dom->sandbox_told = 0;\n', ''),
    ('sandbox-tuple-origin-allowed', CORE, '    if ((sandbox & WAY_SANDBOX_ORIGIN) && !origin->opaque) return false;\n',
     '    (void)sandbox;\n'),
    ('sandbox-child-without-origin', CORE, '        (!origin && (sandbox & WAY_SANDBOX_ORIGIN))) {\n', '        false) {\n'),
    ('sandbox-own-binding-origin', CORE,
     '    if ((selected.sandbox & WAY_SANDBOX_ORIGIN) && (!origin || !origin->opaque)) {\n', '    if (false) {\n'),
    ('sandbox-told-every-time', CORE, '    if (dom->sandbox_told & flag) return;\n', ''),
    # A verb's script is refused at two places (script_prepare's is for one its
    # policy moved), so what is broken is the marking, not the refusal.
    ('sandbox-verb-script-unmarked', WINDOW,
     '            if (runs && d_script_mark(owner, script) == 1)\n',
     '            if (runs && !owner->closed)\n'),
    ('sandbox-parser-script-runs', WINDOW,
     '    if (marked != 1 || !d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) return marked;\n', '    return marked;\n'),
    ('sandbox-import-map-parsed', IMPORTMAP,
     '    if (text[length] != \'\\0\' || walk->entry == NULL || d_sandboxed(dom, WAY_SANDBOX_SCRIPTS))\n',
     '    if (text[length] != \'\\0\' || walk->entry == NULL)\n'),
    ('sandbox-handler-compiled', EVENT,
     '    if (slot->handler == D_SLOT_UNCOMPILED && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) return JS_NULL;\n', ''),
    ('sandbox-timer-queued', TIMER,
     '    if ((!binding && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) || retired) {\n',
     '    if (retired) {\n'),
    ('sandbox-old-timer-runs', TIMER,
     '    if (dom != NULL && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS))\n        for (',
     '    if (false)\n        for ('),
    ('sandbox-noscript-scripting', IMPLEMENTATION,
     '    return dom->options.scripting && !d_sandboxed(dom, WAY_SANDBOX_SCRIPTS) && d_window_document(dom, node);',
     '    return dom->options.scripting && d_window_document(dom, node);'),
    ('sandbox-dialog-shown', CORE, '    if (d_sandboxed(dom, WAY_SANDBOX_MODALS))\n', '    if (false)\n'),
    ('sandbox-form-submits', WINDOW, '    if (d_sandboxed(document, WAY_SANDBOX_FORMS)) {\n', '    if (false) {\n'),
    ('sandbox-domain-set', DOCUMENT, '    if (window && d_sandboxed(dom, WAY_SANDBOX_DOMAIN)) {\n', '    if (false) {\n'),
    ('frame-hook-past-the-scripts-time', CONTEXTS,
     '    if (!d_work_check(holder, ctx, "Making the frame exceeded the script budget")) return -1;\n', '    (void)ctx;\n'),
    ('navigation-policy-past-the-scripts-time', AUTHORITY,
     '    if (!d_work_check(target, ctx, "Judging the navigation exceeded the script budget")) return JS_EXCEPTION;\n', ''),
    ('late-listener-ends-with-nothing-thrown', EVENT,
     '                if (d->host == NULL) d_error(d->ctx, "InvalidStateError", "Dispatching the event exceeded the script budget");\n', ''),
    ('late-reaction-ends-with-nothing-thrown', CUSTOM,
     '    d_error(ctx, "InvalidStateError", "The custom element\'s reactions exceeded the script budget");\n', '    (void)ctx;\n'),
    ('sandbox-restrictions-from-snapshot', AUTHORITY, '    request.snapshot.restrictions = source->options.sandbox;\n', ''),
    ('sandbox-keep-handlers-remembered', KEEP, '    d_window_handlers_forget(dom);\n', ''),
    ('sandbox-keep-compiled-handler-kept', EVENT,
     '            (slot->handler == D_SLOT_FUNCTION && slot->compiled)) {\n', '            false) {\n'),
    ('sandbox-keep-assigned-handler-dropped', EVENT,
     '            (slot->handler == D_SLOT_FUNCTION && slot->compiled)) {\n',
     '            slot->handler == D_SLOT_FUNCTION) {\n'),
    ('sandbox-hook-outside-provider', CORE,
     '    if (dom->options.sandbox_refused != NULL && d_provider_enter(dom)) {\n'
     '        dom->options.sandbox_refused(dom->options.host_opaque, sentence);\n'
     '        d_provider_leave(dom);\n'
     '    }\n',
     '    if (dom->options.sandbox_refused != NULL)\n'
     '        dom->options.sandbox_refused(dom->options.host_opaque, sentence);\n'),
    # A retired realm (IFRAME.md § A retired realm), against the window-identity
    # probe: the removal mark on a navigation and missing on a discard, a
    # removed frame's descendant retired as navigated, the page's drain
    # leaving a removed realm's jobs open, and an origin question answered
    # by a binding that may act.
    ('retire-navigation-as-removal', CONTEXTS,
     '    context_retire(context->active, discard && removed);\n', '    context_retire(context->active, true);\n',
     IDENTITY),
    ('retire-discard-as-navigation', CONTEXTS,
     '    context_retire(context->active, discard && removed);\n', '    context_retire(context->active, false);\n',
     IDENTITY),
    # The discard's reason is the host's (os64_dom_context_discard's
    # `removed`): every discard taken for a removal, against the frames door's
    # discard-reason case.
    ('retire-every-discard-removal', CONTEXTS,
     '    context_retire(context->active, discard && removed);\n', '    context_retire(context->active, discard);\n'),
    # A member answered from the browsing context (core.c d_context_window),
    # against the frames door's kept-context case: the caller not held to
    # the window shown now, and the old window answering for itself.
    ('context-member-unheld', CORE,
     '    return shown_access(shown, ctx, cross) ? shown : NULL;\n', '    (void)ctx, (void)cross;\n    return shown;\n'),
    ('context-member-old-window', CORE,
     '    return shown_access(shown, ctx, cross) ? shown : NULL;\n',
     '    return shown_access(shown, ctx, cross) ? dom : NULL;\n'),
    # The old code's bare call (core.c d_member_callback), not held to the
    # window its proxy shows now.
    ('context-bare-call-unheld', CORE,
     '        if (shown && shown != owner && !shown_access(shown, ctx, cross)) return NULL;\n',
     '        (void)shown;\n'),
    ('quiet-timer-refuses', TIMER,
     '    if ((!binding && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) || retired) {\n',
     '    if (retired) { ' + QUIET_REFUSAL + ' }\n'
     '    if (!binding && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) {\n'),
    ('quiet-frame-refuses', ANIMATION,
     '    if(d_capture_retired(callback.entry,&callback.captured)) {\n',
     '    if(d_capture_retired(callback.entry,&callback.captured)) {d_error(ctx,"InvalidStateError","refused");goto fail;}\n'
     '    if(0) {\n'),
    ('quiet-idle-refuses', IDLE,
     '    if (d_capture_retired(callback.entry, &callback.captured)) {\n        d_quiet_act(dom);\n',
     '    if (d_capture_retired(callback.entry, &callback.captured)) {\n        ' + QUIET_REFUSAL + '\n'),
    ('quiet-microtask-refuses', BROWSING,
     '    if (d_capture_retired(callback.entry, &callback.captured)) {\n        d_quiet_act(dom);\n',
     '    if (d_capture_retired(callback.entry, &callback.captured)) {\n        ' + QUIET_REFUSAL + '\n'),
    ('quiet-listener-refuses', EVENT,
     '        if (d_capture_retired(callback_entry, &captured)) {\n            d_quiet_act(dom);\n',
     '        if (d_capture_retired(callback_entry, &captured)) {\n'
     '            result = d_error(ctx, "InvalidStateError", "refused");\n'),
    ('quiet-handler-refuses', EVENT,
     '        d_error(ctx, "InvalidStateError", "Handler callback settings are unavailable");\n        return false;\n    }\n    return true;',
     '        d_error(ctx, "InvalidStateError", "Handler callback settings are unavailable");\n        return false;\n    }\n'
     '    if (d_capture_retired(*entry, captured)) {\n        os64_js_outcome_t refused;\n'
     '        os64_js_callback_clear(dom->runtime, OS64_JS_ABI_ID, captured, &refused);\n'
     '        d_error(ctx, "InvalidStateError", "refused");\n        return false;\n    }\n    return true;'),
    ('quiet-mutation-observer-refuses', OBSERVER, OBSERVER_QUIET, OBSERVER_REFUSED),
    ('quiet-resize-observer-refuses', RESIZE, OBSERVER_QUIET, OBSERVER_REFUSED),
    ('quiet-intersection-observer-refuses', INTERSECTION, OBSERVER_QUIET, OBSERVER_REFUSED),
    ('quiet-media-session-refuses', MEDIA_SESSION,
     '            if (d_owner_look(dom, ctx).is == D_OWNER_THROWN ||\n                (script',
     '            if (d_owner_look(dom, ctx).is == D_OWNER_THROWN || !d_scheduled_live(ctx, &callback) ||\n                (script'),
    ('quiet-filter-invalid-state', REPORT,
     '    JSValue error = JS_NewError(ctx);\n',
     '    return d_error(ctx, "InvalidStateError", "refused");\n    JSValue error = JS_NewError(ctx);\n'),
    ('quiet-retired-runs', REPORT,
     '    return captured->runtime != NULL &&\n           (os64_js_realm_is_retired(entry) || os64_js_realm_is_retired(captured->incumbent));',
     '    (void)entry;\n    return captured->runtime != NULL && os64_js_realm_is_retired(captured->incumbent);'),
    # A promise a member's steps make is the receiver's, a refusal before
    # them the member's (internal.h d_object_realm): each site put back.
    ('kept-fetch-member-promise', FETCH,
     '    JSValue promise = JS_NewPromiseCapability(made, resolving);\n',
     '    JSValue promise = JS_NewPromiseCapability(ctx, resolving);\n'),
    ('kept-fetch-start-receiver', FETCH,
     '    d_owner_t owner = d_request_start(dom, ctx, &host, fetch_answered, &out);',
     '    d_owner_t owner = d_request_start(dom, made, &host, fetch_answered, &out);'),
    ('kept-fetch-error-receiver', FETCH,
     '        JS_ThrowTypeError(d_object_realm(ctx, object), "Failed to fetch");',
     '        JS_ThrowTypeError(ctx, "Failed to fetch");'),
    ('kept-fetch-refusal-receiver', FETCH,
     'return d_promise_settled(ctx, JS_ThrowTypeError(ctx, "fetch needs an input"));',
     'return d_promise_settled(made, JS_ThrowTypeError(ctx, "fetch needs an input"));'),
    ('kept-body-member-promise', FETCH,
     '    return d_promise_settled(made, body_convert(maker, made, ',
     '    return d_promise_settled(ctx, body_convert(maker, made, '),
    ('kept-body-value-member', FETCH,
     '    return d_promise_settled(made, body_convert(maker, made, ',
     '    return d_promise_settled(made, body_convert(dom, ctx, '),
    ('kept-body-stream-member', FETCH,
     '        JSValue promise = d_stream_read_all_then(maker, made, b->stream, convert);',
     '        JSValue promise = d_stream_read_all_then(dom, ctx, b->stream, convert);'),
    ('kept-foreach-invalid-state', URL,
     '        /* d_synchronous_call asks at each call whether the callback can\n',
     '        if (!d_require_callback(dom, ctx, argv[0])) return JS_EXCEPTION;\n'
     '        /* d_synchronous_call asks at each call whether the callback can\n'),
    ('kept-headers-foreach-invalid-state', FETCH,
     '            /* d_synchronous_call asks whether the callback can still run. */\n',
     '            if (!d_require_callback(dom, ctx, argv[0])) { result = JS_EXCEPTION; break; }\n'),
    ('kept-formdata-foreach-invalid-state', BLOB,
     '            /* d_synchronous_call asks whether the callback can still run. */\n',
     '            if (!d_require_callback(dom, ctx, argv[0])) { result = JS_EXCEPTION; break; }\n'),
    ('kept-blob-value-member', BLOB,
     '                          : magic == B_ARRAY_BUFFER ? JS_NewArrayBufferCopy(own, ',
     '                          : magic == B_ARRAY_BUFFER ? JS_NewArrayBufferCopy(ctx, '),
    ('kept-exit-fullscreen-receiver', FULLSCREEN,
     '    if (f != NULL && (f->element == NULL || os64_html_node_document(f->element) != document))\n',
     '    if (false)\n'),
    ('kept-high-entropy-throws', CHROME,
     '        JS_FreeValue(ctx, resolving[1]);\n        return promise;\n    }\n    JSValue data[2] =',
     '        JS_FreeValue(ctx, resolving[1]);\n        JS_FreeValue(ctx, promise);\n'
     '        return JS_ThrowTypeError(ctx, "departed");\n    }\n    JSValue data[2] ='),
    ('kept-body-refusal-receiver', FETCH,
     '    if (b->has && b->used) return d_promise_settled(ctx, ',
     '    if (b->has && b->used) return d_promise_settled(d_object_realm(ctx, self), '),
    ('kept-blob-member-promise', BLOB,
     '        return settled(own, magic == B_TEXT ? ',
     '        return settled(ctx, magic == B_TEXT ? '),
    ('kept-decode-member-promise', CANVAS_IMAGE,
     'JS_NewPromiseCapability(d_object_realm(ctx,self),resolving);',
     'JS_NewPromiseCapability(ctx,resolving);'),
    ('kept-play-member-promise', MEDIA,
     '    JSValue promise = JS_NewPromiseCapability(d_receiver_realm(dom, ctx), resolving);\n',
     '    (void)dom;\n    JSValue promise = JS_NewPromiseCapability(ctx, resolving);\n'),
    ('kept-fullscreen-member-promise', FULLSCREEN,
     '    /* The steps\' promise is the element\'s owner window\'s (internal.h\n'
     '     * d_object_realm). */\n'
     '    JSValue result = answer(d_receiver_realm(owner, ctx), prefixed, &held);',
     '    JSValue result = answer(ctx, prefixed, &held);'),
    ('kept-lock-member-promise', SCREEN,
     '    JSContext *made = thrown ? ctx : d_object_realm(ctx, self);',
     '    (void)self;\n    JSContext *made = ctx;'),
    ('kept-lock-refusal-receiver', SCREEN,
     '    JSContext *made = thrown ? ctx : d_object_realm(ctx, self);',
     '    JSContext *made = d_object_realm(ctx, self);'),
    ('kept-defined-member-promise', CUSTOM,
     'JS_NewPromiseCapability(valid ? d_receiver_realm(dom, ctx) : ctx, resolving);',
     'JS_NewPromiseCapability(ctx, resolving);'),
    ('kept-defined-refusal-receiver', CUSTOM,
     'JS_NewPromiseCapability(valid ? d_receiver_realm(dom, ctx) : ctx, resolving);',
     'JS_NewPromiseCapability(d_receiver_realm(dom, ctx), resolving);'),
    ('kept-replace-member-promise', ADOPTED,
     'JS_NewPromiseCapability(JS_IsException(done) ? ctx : d_object_realm(ctx, self), resolving);',
     'JS_NewPromiseCapability(ctx, resolving);'),
    ('kept-subtle-refusal-receiver', SUBTLE,
     '    if (normalize(dom, c->member, algorithm, op, p) == 0) return 0;\n    c->refused = true;\n',
     '    if (normalize(dom, c->member, algorithm, op, p) == 0) return 0;\n'),
    ('kept-subtle-drain-member', SUBTLE,
     '        JSContext *queue = d_receiver_realm(dom, ctx);\n',
     '        JSContext *queue = ctx;\n'),
    ('retire-descendant-as-navigation', CONTEXTS,
     '        context_retire(at->active, removed);\n', '        context_retire(at->active, removed && false);\n',
     IDENTITY),
    ('retire-drain-leaves-jobs', CORE,
     '        (void)os64_js_realm_close_jobs(dom->realm, OS64_JS_ABI_ID, &closed);\n', '        (void)closed;\n',
     IDENTITY),
    ('retire-origin-asks-a-live-binding', CORE,
     '        if (binding->realm == realm && binding->binding_origin && !d_closed(binding)) return binding;\n',
     '        if (binding->realm == realm && binding->binding_origin && d_delivery_active(binding)) return binding;\n',
     IDENTITY),
    # A retired caller's access by origin alone (core.c member_access): a
    # retired sandboxed caller compared by its opaque origin, and a retired
    # caller given a cross-origin window's exempt members as a live one is.
    # Its test of a closed caller has no mutant: a cluster's bindings close
    # together, and a member of a closed one is refused before it
    # (context_refusal).
    ('retire-access-skips-origin', CORE,
     '        (!cross_origin && !way_origin_same(source->binding_origin, target->binding_origin))) {\n',
     '        (!cross_origin && d_delivery_active(source) &&\n'
     '         !way_origin_same(source->binding_origin, target->binding_origin))) {\n',
     IDENTITY),
    ('retire-access-refuses-exempt', CORE,
     '        (!cross_origin && !way_origin_same(source->binding_origin, target->binding_origin))) {\n',
     '        ((!cross_origin || !d_delivery_active(source)) &&\n'
     '         !way_origin_same(source->binding_origin, target->binding_origin))) {\n',
     IDENTITY),
    # The acts of a retired caller (window.c location_member, message.c,
    # window_open.inc): its navigations taken and dropped after the
    # conversion, its reload made, its post's source null once its context
    # shows another document, and its window.open's handle read by origin.
    ('retire-location-navigates', WINDOW,
     '            return JS_UNDEFINED;\n        }\n    }\n    if (context && !cross_origin && (reads_url',
     '        }\n    }\n    if (context && !cross_origin && (reads_url',
     IDENTITY),
    ('retire-location-unconverted', WINDOW,
     '        if (member != L_RELOAD) {\n            if (set || member == L_ASSIGN || member == L_REPLACE) {\n',
     '        if (member != L_RELOAD) {\n            if (false) {\n',
     IDENTITY),
    ('retire-location-reload-dropped', WINDOW,
     '        if (member != L_RELOAD) {\n', '        if (true) {\n',
     IDENTITY),
    ('retire-post-source-shown', MESSAGE,
     ': context->window != poster ? JS_NULL : d_window_proxy(', ': d_window_proxy(',
     IDENTITY),
    ('retire-open-reader-acts', OPEN,
     'any->binding_origin ? d_origin_binding(any, OS64_JS_SETTINGS_CURRENT) : any;',
     'any->binding_origin ? d_settings_binding(any, OS64_JS_SETTINGS_CURRENT) : any;',
     OPENS),
    ('retire-handle-navigate-refused', OPEN,
     '    if (!source && d_origin_binding(reader, OS64_JS_SETTINGS_INCUMBENT)) {\n',
     '    if (false) {\n',
     OPENS),
    # structuredClone: a removed window answers the page undefined, and a
    # call with no script's settings behind it (its Streams' tee) clones.
    ('retire-clone-answers-page', CLONE,
     '    if (!d_activity_eligible(dom) && caller != NULL && caller != dom->own_context) return JS_UNDEFINED;\n',
     '    (void)caller;\n', IDENTITY),
    ('retire-clone-refuses-engine-reactions', CLONE,
     '    if (!d_activity_eligible(dom) && caller != NULL && caller != dom->own_context) return JS_UNDEFINED;',
     '    if (!d_activity_eligible(dom) && caller != dom->own_context) return JS_UNDEFINED;', RETIREMENT),
    # Blob URLs: a take finds only the asker's origin's entry and says
    # which miss it was; a revoke ends only its own origin's.
    ('blob-take-any-origin', BLOB_URL,
     '        if (found != NULL && !way_origin_same(&found->origin, as)) {',
     '        if (false) {', BLOBS),
    ('blob-take-other-unsaid', BLOB_URL,
     '            found = NULL;\n            *answer = OS64_DOM_BLOB_OTHER;\n',
     '            found = NULL;\n', BLOBS),
    ('blob-take-found-unsaid', BLOB_URL,
     '            *answer = OS64_DOM_BLOB_FOUND;\n', '', BLOBS),
    ('blob-revoke-any-origin', BLOB_URL,
     '            if (gone != NULL && !way_origin_same(&gone->origin, &as))\n                gone = NULL;\n',
     '', BLOBS),
    # The origin a document names and takes as: its own, or for an opaque
    # one with no identity a host token, kept, carrying the file mark.
    ('blob-origin-no-token', BLOB_URL,
     '    *out = dom->blob_token;\n    out->file = origin.file;',
     '    *out = origin;', BLOBS),
    ('blob-origin-token-fresh', BLOB_URL,
     '    if (dom->blob_token.id == 0 && !os64_dom_host_opaque_origin(&dom->blob_token))',
     '    if (!os64_dom_host_opaque_origin(&dom->blob_token))', BLOBS),
    ('blob-origin-file-lost', BLOB_URL,
     '    out->file = origin.file;\n', '', BLOBS),
    # The owner: issued once at the first name, and every entry of it ends
    # with its window, past the lock, with its charge.
    ('blob-owner-never-issued', BLOB_URL,
     '    if (dom->blob_owner == 0)\n        dom->blob_owner = __atomic_add_fetch(&s_owners, 1, __ATOMIC_RELAXED);\n',
     '    (void)s_owners;\n'),
    ('blob-owner-issued-each-name', BLOB_URL,
     '    if (dom->blob_owner == 0)\n        dom->blob_owner = __atomic_add_fetch',
     '    if (true)\n        dom->blob_owner = __atomic_add_fetch'),
    ('blob-revoke-owner-first-only', BLOB_URL,
     '        while (s->slots[i] != NULL && s->slots[i]->owner == owner) {',
     '        if (s->slots[i] != NULL && s->slots[i]->owner == owner) {'),
    ('blob-revoke-owner-charge-kept', BLOB_URL,
     '            s->bytes -= gone->charge;\n            remove_at(s, i);', '            remove_at(s, i);'),
    ('blob-revoke-own-nothing', BLOB_URL,
     '    if (dom != NULL && dom->blob_owner != 0 && dom->options.blobs != NULL)\n        revoke_owner(',
     '    if (false)\n        revoke_owner('),
    # Where a window ends: a removed frame's subtree, a discarded
    # descendant, a context's own change, and which changes end it.
    ('remove-subtree-keeps-blobs', CONTEXTS,
     '        os64_dom_blob_revoke_own(at->active);\n        context_end_windows(at);\n',
     '        context_end_windows(at);\n'),
    ('discard-descendants-keep-blobs', CONTEXTS,
     '        if (ends) os64_dom_blob_revoke_own(at->active);\n        context_retire(at->active, removed);',
     '        (void)ends;\n        context_retire(at->active, removed);'),
    ('change-commit-keeps-blobs', CONTEXTS,
     '    if (ends) os64_dom_blob_revoke_own(context->active);\n    context_retire(context->active, discard && removed);',
     '    context_retire(context->active, discard && removed);'),
    ('window-ends-at-every-discard', CONTEXTS,
     '    return !discard || removed;', '    (void)discard;\n    (void)removed;\n    return true;'),
    ('window-ends-never-at-removal', CONTEXTS,
     '    return !discard || removed;', '    (void)removed;\n    return !discard;'),
    # A host token is an origin only as issued: the bit with a serial, at
    # most the last one handed out.
    ('host-token-refused', CORE,
     ' || host_token_issued(origin->id)', ' || (host_token_issued(origin->id) && false)'),
    ('host-token-bare-bit', CORE,
     '    return (id & OS64_DOM_HOST_TOKEN_BIT) && serial != 0 &&', '    return (id & OS64_DOM_HOST_TOKEN_BIT) &&'),
    ('host-token-unissued', CORE,
     '        serial <= __atomic_load_n(&s_host_tokens, __ATOMIC_RELAXED);', '        true;'),
    # The owner's door (internal.h § THE OWNER'S DOOR): a retired window's
    # member answers its row and is counted, one that goes on is not, a
    # binding with anything else wrong throws, the page's microtask through
    # a retired window is queued as the callback's window's, and a retired
    # window's randomness is a live member's.
    ('inert-answers-thrown', CORE,
     '        if (counted) d_quiet_act(dom);\n        return (d_owner_t){D_OWNER_INERT};',
     '        (void)counted;\n        d_error(ctx, "InvalidStateError", "refused");\n        return (d_owner_t){D_OWNER_THROWN};'),
    ('inert-uncounted', CORE,
     '        if (counted) d_quiet_act(dom);\n        return (d_owner_t){D_OWNER_INERT};',
     '        (void)counted;\n        return (d_owner_t){D_OWNER_INERT};'),
    # A member that goes on as a live window's (d_owner_look) counted as a
    # quiet answer.
    ('inert-look-counted', CORE,
     '    return owner_refused(dom, ctx, false);',
     '    return owner_refused(dom, ctx, true);'),
    # A retired window's randomness refused, where Chrome fills it.
    ('inert-randomness-refused', CRYPTO,
     '            if (cluster->members[i] != dom && d_delivery_active(cluster->members[i]))\n'
     '                return d_crypto_entropy(cluster->members[i], ctx, out, length);',
     '            if (false) return false;'),
    # A window that retires while its host is asked for randomness refuses,
    # where a live member fills it.
    ('retiring-randomness-refused', CRYPTO,
     '    if (!active) return d_crypto_entropy(dom, ctx, out, length);',
     '    if (!active) { d_error(ctx, "OperationError", refused); return false; }',
     RETIREMENT),
    # A window its host retired while asked believes the host's answer.
    ('retiring-cookie-enabled-believed', CLASSIC,
     '            if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE)\n'
     '                return d_owner_refusal(ctx, owner, D_INERT_NAVIGATOR_COOKIEENABLED);\n'
     '            return JS_NewBool(ctx, enabled);',
     '            return JS_NewBool(ctx, enabled);',
     RETIREMENT),
    # A retired window's own document refused by its host, where Chrome
    # answers.
    ('retired-document-refused', WINDOW,
     '        if (door.is == D_OWNER_INERT || window->leaving) {\n'
     '            for (int i = 0; magic <= W_WRITELN && i < argc; i++) {',
     '        if (window->leaving) {\n'
     '            for (int i = 0; magic <= W_WRITELN && i < argc; i++) {',
     RETIREMENT),
    # A write whose conversion retired the window handed to the host.
    ('converted-write-refused', WINDOW,
     '    d_owner_t door = d_owner_live(window, ctx);\n'
     '    if (door.is != D_OWNER_LIVE) {\n'
     '        d_free(dom, text);',
     '    d_owner_t door = {D_OWNER_LIVE};\n'
     '    if (door.is != D_OWNER_LIVE) {\n'
     '        d_free(dom, text);',
     RETIREMENT),
    # A member that goes on counted as a quiet act: the clock's, the
    # agent's derived members, a range's rects once per node.
    ('retired-clock-counted', PERFORMANCE,
     '    d_owner_t owner = d_owner_look(dom, ctx);\n    if (owner.is == D_OWNER_LIVE) {\n'
     '        *time = d_performance_now(dom);',
     '    d_owner_t owner = d_owner_live(dom, ctx);\n    if (owner.is == D_OWNER_LIVE) {\n'
     '        *time = d_performance_now(dom);'),
    ('retired-agent-derived-counted', CLASSIC,
     '    d_owner_t owner = d_owner_look(dom, ctx);\n    if (owner.is == D_OWNER_THROWN) return JS_EXCEPTION;\n'
     '    if (owner.is == D_OWNER_INERT && (magic == C_USER_AGENT',
     '    d_owner_t owner = d_owner_live(dom, ctx);\n    if (owner.is == D_OWNER_THROWN) return JS_EXCEPTION;\n'
     '    if (owner.is == D_OWNER_INERT && (magic == C_USER_AGENT'),
    ('retired-range-uncounted', RANGE,
     '    if (owner.is == D_OWNER_INERT) {\n        d_quiet_act(at);\n        r->count = 0;',
     '    if (owner.is == D_OWNER_INERT) {\n        r->count = 0;'),
    # A departed window, whose providers are gone, refusing for want of one.
    ('departed-geometry-refused', GEOMETRY,
     '        d_owner_t owner = d_owner_live(dom, ctx);\n        if (owner.is != D_OWNER_LIVE) return owner;\n'
     '        d_error(ctx, "InvalidStateError", "No layout provider is installed");',
     '        d_error(ctx, "InvalidStateError", "No layout provider is installed");'),
    ('departed-style-refused', VIEW,
     '    if (owner.is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, row);\n'
     '    return d_error(ctx, "InvalidStateError", "No style provider is installed");',
     '    (void)owner; (void)row;\n'
     '    return d_error(ctx, "InvalidStateError", "No style provider is installed");'),
    # A retired window asking the host for a blob URL's entropy.
    ('retired-blob-named', BLOB_URL,
     '    int retired = retired_owner(dom, ctx);\n'
     '    if (retired != 0) return retired > 0 ? JS_NewString(ctx, "") : JS_EXCEPTION;\n'
     '    if (dom->options.blobs == NULL)',
     '    int retired = retired_owner(dom, ctx);\n'
     '    if (retired < 0) return JS_EXCEPTION;\n'
     '    if (dom->options.blobs == NULL)'),
    # A window retired by its URL's entropy read naming an entry that
    # misses its revoke.
    ('retired-blob-named-mid-call', BLOB_URL,
     '    retired = owner_uuid(dom, ctx, uuid);\n'
     '    if (retired != 0) return retired > 0 ? JS_NewString(ctx, "") : JS_EXCEPTION;\n'
     '    if (dom->blob_owner == 0)',
     '    retired = owner_uuid(dom, ctx, uuid);\n'
     '    if (retired < 0) return JS_EXCEPTION;\n'
     '    if (dom->blob_owner == 0)'),
    # The door not asked again after a URL's UUID, for either registry.
    ('retired-url-uuid-unasked', BLOB_URL,
     '    if (!d_uuid_text(dom, ctx, uuid)) return -1;\n    return retired_owner(dom, ctx);',
     '    if (!d_uuid_text(dom, ctx, uuid)) return -1;\n    return 0;'),
    # A retired window drawing a MediaSource URL's UUID from a live member.
    ('retired-mse-asks-entropy', BLOB_URL,
     '        int retired = retired_owner(dom, ctx);\n        if (retired == 0) retired = owner_uuid(dom, ctx, uuid);',
     '        int retired = 0;\n        if (retired == 0) retired = owner_uuid(dom, ctx, uuid);'),
    # A retired window naming a MediaSource that outlives its drain.
    # A range's rects decided by the window it was made in, so a removed
    # frame's range over the page's nodes measures nothing.
    ('range-rects-maker-decides', RANGE,
     '    os64_dom_t *at = d_owner(dom, b.start);',
     '    os64_dom_t *at = dom;'),
    ('retired-mse-named', BLOB_URL,
     '        if (retired != 0) return retired > 0 ? JS_NewString(ctx, "") : JS_EXCEPTION;\n'
     '        return d_mse_url_create(dom, ctx, argv[0], uuid);',
     '        if (retired < 0) return JS_EXCEPTION;\n'
     '        return d_mse_url_create(dom, ctx, argv[0], uuid);'),
    # A retired window striking an entry of its origin.
    ('retired-blob-struck', BLOB_URL,
     '    if (retired != 0) {\n        JS_FreeCString(ctx, url);',
     '    if (retired < 0) {\n        JS_FreeCString(ctx, url);'),
    # A retired request never opened answering its state before the door.
    ('retired-send-state-first', XHR,
     '    if (door.is != D_OWNER_LIVE) {\n        if (door.is == D_OWNER_INERT) d_quiet_act(dom);',
     '    if (door.is == D_OWNER_THROWN) {\n        if (door.is == D_OWNER_INERT) d_quiet_act(dom);'),
    ('inert-refusal-undefined', INTERNAL,
     '    return owner.is == D_OWNER_INERT ? d_inert(ctx, row) : JS_EXCEPTION;',
     '    return owner.is == D_OWNER_INERT ? ((void)ctx, (void)row, JS_UNDEFINED) : JS_EXCEPTION;'),
    ('inert-microtask-queued-retired', BROWSING,
     '    os64_dom_t *queued = door.is == D_OWNER_INERT ? report : dom;',
     '    os64_dom_t *queued = dom;'),
    ('inert-listener-uncounted', EVENT,
     '            d_quiet_act(dom);\n            goto done;',
     '            goto done;'),
    ('inert-computed-fallback-lost', VIEW,
     '    if(look.is==D_OWNER_INERT)return JS_NewString(ctx,fallback);',
     '    if(look.is==D_OWNER_INERT)return JS_NewString(ctx,"inert");'),
    # A removed frame's made HTML document refused open, write and close
    # (what yonder did before Chrome's answer was taken: InvalidStateError).
    ('made-retired-refused', IMPLEMENTATION,
     '    if (d_owner_look(owner, ctx).is == D_OWNER_THROWN) return -1;',
     '    d_owner_t door = d_owner_look(owner, ctx);\n'
     '    if (door.is == D_OWNER_INERT) d_error(ctx, "InvalidStateError", "retired");\n'
     '    if (door.is != D_OWNER_LIVE) return -1;'),
]

caught, missed, unbuilt = [], [], []
for name, relative, old, new, *probe in mutants:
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
                cases = probe[0] if probe else CASES
                result = subprocess.run(['bash', '-c', cases], cwd=root, stdout=out, stderr=out,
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
