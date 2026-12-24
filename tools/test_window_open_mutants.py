#!/usr/bin/env python3
"""One deliberate break at a time to the windows a script opens
(userland/libdom/window_open.inc, the post to another window in message.c
and lanes.inc, the context's end in browsing_context.inc, and the members
that answer for an opened window in window.c, browsing.c and
window_proxy.inc),
against tools/test_dom_host.sh --window-open: a mutant is CAUGHT when the
suite fails, MISSED when it passes, which means a test is missing and gets
written. A build failure is neither: every mutant must build under the
suite's -Werror, so one that would leave a static function with no caller
keeps the call and changes its answer. A name is lowercase letters, digits
and hyphens, the only names mutants_parallel.py's verdict line reads.

What is broken: the post's order (detach only on the host's OK, a port
whose waiting messages carry ports refused before anything is reserved, a
link not live reading nothing, FULL a QuotaExceededError, the pack the
host's on OK); a port across a link (its lane bounded and undone with a
refused post, its waiting messages sent behind it, a far partner posted to
by its lane, a close owed by a closed or departing end and told, kept owed
at FULL, a lane past the bound or a relay carrying a port refused, a
closed lane and a link's end ending lanes, bytes with no record a
messageerror, a lane's broken rule and an unread pack said to the host,
and a messageerror's ports never landed); the arrival's order (the
target origin checked against the document now, nothing listening
entering no engine, a refused pack a messageerror, a call inside a loan
refused; an engine failure while unpacking has no mutant, since the task
fails with or without its branch and the suite's arrival cuts hold that);
the handle (one a link while held, unlisted
when collected, `closed` asked, `close()` nothing on the parent's); the
mirror (its href kept only while the serial stands, gated by origin, its
origin the state's, a no never kept, a closed one empty for every
reader); the opened window (opener null once disowned or its link closed,
DISOWN told, close() only BY_SCRIPT, the bars, a frame no opened window, a
name kept across origins, `closed` read across origins); a context's end
(told on removal, after the commit, once, only for a frame, whatever the
host answered); window.open's steps (the features' booleans, noopener
and noreferrer out of the popup check, noreferrer and a null features,
the keywords' case and their answer with noopener, a named frame with
noopener navigated and null, the asker's own context first, an untouched
frame of its document offered to the hook, and the familiarity rule,
`_blank` sent with no name,
an unresolvable address, noopener null whatever the host answers, a window
not fully active asking nothing and answering null) and three-argument
document.open (refused from a removed frame).

The shape is test_clone_pack_mutants.py's: each mutant is applied to the
tree's copy of its file, the suite is run, and the file is put back from
the bytes read before the change, checked byte for byte, whatever
happens. Run it through tools/mutants_parallel.py, never beside another
harness that edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys

CASES = 'bash tools/test_dom_host.sh --window-open'
OPEN = 'userland/libdom/window_open.inc'
MESSAGE = 'userland/libdom/message.c'
CONTEXT = 'userland/libdom/browsing_context.inc'
WINDOW = 'userland/libdom/window.c'
BROWSING = 'userland/libdom/browsing.c'
PROXY = 'userland/libdom/window_proxy.inc'
LANES = 'userland/libdom/lanes.inc'
CORE = 'userland/libdom/core.c'

mutants = [
    # The post through a handle.
    ('detach-before-the-hosts-ok', LANES,
     '        os64_dom_link_answer_t answer = far_tell(post, &post->ask);\n',
     '        d_clone_detach(ctx, clone, transfer, count);\n'
     '        os64_dom_link_answer_t answer = far_tell(post, &post->ask);\n'),
    ('a-port-whose-messages-carry-ports-sent', LANES,
     '        if (c.carries) {\n', '        if (0 && c.carries) {\n'),
    ('a-closed-link-still-reads-the-value', MESSAGE,
     '    if (converted > 0 && !d_handle_live(h)) converted = 0;\n',
     '    if (0 && converted > 0 && !d_handle_live(h)) converted = 0;\n'),
    ('full-a-quiet-drop', LANES,
     '            result = answer == OS64_DOM_LINK_FULL ? -1 : 0;\n', '            result = 0;\n'),
    ('a-closed-post-detaches', LANES,
     '        } else {\n            if (answer == OS64_DOM_LINK_FULL)\n',
     '        } else {\n            if (answer == OS64_DOM_LINK_CLOSED) d_clone_detach(ctx, clone, transfer, count);\n'
     '            if (answer == OS64_DOM_LINK_FULL)\n'),
    ('the-pack-freed-after-ok', LANES,
     '            pack = NULL;\n            w.made = 0;\n', '            w.made = 0;\n'),

    # The arrival.
    ('the-target-origin-unchecked', OPEN,
     '        if (!way_origin_same(&asked, &mine)) return OS64_DOM_ARRIVAL_MISMATCH;\n',
     '        if (0 && !way_origin_same(&asked, &mine)) return OS64_DOM_ARRIVAL_MISMATCH;\n'),
    ('the-target-origin-judged-against-the-poster', OPEN,
     '        reader_origin(dom, &mine);\n',
     '        way_origin_of(message->origin, 0, &mine);\n'),
    ('an-unheard-arrival-enters-the-engine', OPEN,
     '    if (!os64_dom_listens(dom, "message") && !os64_dom_listens(dom, "messageerror"))\n'
     '        return OS64_DOM_ARRIVAL_UNHEARD;\n',
     ''),
    ('a-refused-pack-fired-as-message', OPEN,
     '        type = "messageerror";\n',
     '        type = "message";\n'),
    ('an-arrival-taken-inside-a-loan', OPEN,
     '(!message->pack && message->pack_length) ||\n        d_windows_quiescent(dom, outcome) != OS64_JS_OK) {\n',
     '(!message->pack && message->pack_length) ||\n        (0 && d_windows_quiescent(dom, outcome) != OS64_JS_OK)) {\n'),

    # The handle.
    ('a-new-handle-each-time', OPEN,
     '        if (h->link == link && h->parent == parent) return JS_DupValue(ctx, h->object);\n',
     '        if (0 && h->link == link && h->parent == parent) return JS_DupValue(ctx, h->object);\n'),
    ('a-collected-handle-left-listed', OPEN,
     '    handle_unlist(h);\n    descriptors_free(rt, h->cache);\n',
     '    if (0) handle_unlist(h);\n    descriptors_free(rt, h->cache);\n'),
    ('closed-judged-by-the-token', OPEN,
     '    case HK_CLOSED: return JS_NewBool(ctx, !d_handle_live(h));\n',
     '    case HK_CLOSED: return JS_NewBool(ctx, h->link == OS64_DOM_NO_LINK);\n'),
    ('close-on-the-parents-handle-sends-close', OPEN,
     '        if (!h->parent) {\n            os64_dom_t *source = reader->binding_origin',
     '        if (1) {\n            os64_dom_t *source = reader->binding_origin'),
    # A host's refusal of a handle's navigate (the asker's sandbox) throws
    # SecurityError; a close names the incumbent, whose sandbox the host
    # judges, and a refused window.close() leaves the window open.
    ('a-refused-navigate-not-thrown', OPEN,
     '    if (d_handle_tell(h, &ask) == OS64_DOM_LINK_REFUSED) return navigation_denied(ctx);\n',
     '    (void)d_handle_tell(h, &ask);\n'),
    ('close-names-the-reader', OPEN,
     '            os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_CLOSE, .source = source};\n',
     '            os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_CLOSE, .source = reader};\n'),
    ('a-refused-close-closes', OPEN,
     '    dom->closing = dom->windows.close_self(dom->windows.opaque, source);\n',
     '    (void)dom->windows.close_self(dom->windows.opaque, source);\n'),

    # The mirror Location.
    ('href-kept-past-a-serial-move', OPEN,
     '    if (JS_IsUndefined(h->href) || h->href_serial != state->serial) {\n',
     '    if (JS_IsUndefined(h->href)) {\n'),
    ('the-mirror-read-without-the-origin-gate', OPEN,
     '    if (!mirror_same(h, &state, reader)) result = navigation_denied(ctx);\n',
     '    if (0 && !mirror_same(h, &state, reader)) result = navigation_denied(ctx);\n'),
    ('the-mirrors-origin-from-its-address', OPEN,
     '        result = JS_NewString(ctx, way_origin_serialize(&state.origin, origin, sizeof(origin)) ? origin : "null");\n',
     '        result = way_origin_serialize(&state.origin, origin, sizeof(origin)) ? url_part(ctx, state.address, L_ORIGIN)'
     ' : JS_NewString(ctx, "null");\n'),
    ('a-no-kept-for-the-serial', OPEN,
     '    if (same && !reader->binding_origin) {\n',
     '    if (!reader->binding_origin) {\n'),
    ('a-closed-mirror-guarded', OPEN,
     '    if (state->closed) return true;\n',
     '    if (state->closed) return false;\n'),
    ('a-closed-mirror-reads-its-last-address', OPEN,
     '    else if (state.closed) result = JS_NewString(ctx, key == MK_ORIGIN ? "null" : "");\n',
     ''),
    ('a-closed-mirrors-origin-empty', OPEN,
     '    else if (state.closed) result = JS_NewString(ctx, key == MK_ORIGIN ? "null" : "");\n',
     '    else if (state.closed) result = JS_NewString(ctx, "");\n'),
    ('the-origin-parsed-at-each-read', OPEN,
     '    if (!reader->binding_origin && h->same_reader == reader && h->same_serial == state->serial) return true;\n',
     ''),

    # The opened window's own members.
    ('opener-read-once-disowned', OPEN,
     '    if (!window_top(dom) || dom->parent_link == OS64_DOM_NO_LINK || dom->disowned) return JS_NULL;\n',
     '    if (!window_top(dom) || dom->parent_link == OS64_DOM_NO_LINK) return JS_NULL;\n'),
    ('opener-read-over-a-closed-link', OPEN,
     '    return state.closed ? JS_NULL : d_handle(dom, ctx, dom->parent_link, true);\n',
     '    return state.closed && 0 ? JS_NULL : d_handle(dom, ctx, dom->parent_link, true);\n'),
    ('opener-null-not-told', OPEN,
     '    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_DISOWN};\n'
     '    (void)dom->windows.link(dom->windows.opaque, dom->parent_link, &ask);\n',
     ''),
    ('close-closes-a-window-no-script-opened', OPEN,
     '    if (!window_top(dom) || !(dom->opened_flags & OS64_DOM_OPENED_BY_SCRIPT) || dom->closing ||\n',
     '    if (!window_top(dom) || dom->closing ||\n'),
    ('a-frame-told-it-was-opened', OPEN,
     '    if (!top || top->closed || !d_delivery_active(top) || !window_top(top))\n',
     '    if (!top || top->closed || !d_delivery_active(top))\n'),
    ('a-popup-shows-its-bars', BROWSING,
     '        return JS_NewBool(ctx, !d_window_popup(dom));\n',
     '        return JS_NewBool(ctx, 1 || !d_window_popup(dom));\n'),
    ('an-opened-window-loses-its-name', CONTEXT,
     '        bool opened = was->parent_link != OS64_DOM_NO_LINK && !was->disowned;\n',
     '        bool opened = 0 && was->parent_link != OS64_DOM_NO_LINK && !was->disowned;\n'),
    ('a-closing-top-reads-open-across-origins', PROXY,
     '    case 4: return JS_NewBool(ctx, dom->closing || !context);\n',
     '    case 4: return JS_NewBool(ctx, !context);\n'),
    ('opener-across-origins-still-null', PROXY,
     '    case 10: return d_window_opener(dom, ctx);\n',
     '    case 10: return JS_NULL;\n'),

    # A context's end.
    ('not-ended-on-removal', CONTEXT,
     '        context_end_windows(at);\n',
     ''),
    ('ended-inside-the-commit', CONTEXT,
     '        at->ended_owed = at->asked_window;\n',
     '        context_end_windows(at);\n'),
    ('ended-twice', CONTEXT,
     '    at->asked_window = at->ended_owed = false;\n',
     '    at->ended_owed = false;\n'),
    ('the-top-files-under-its-root', OPEN,
     '    DBrowsingContext *filed = current && current->parent ? current : NULL;\n',
     '    DBrowsingContext *filed = current;\n'),
    ('asked-only-when-linked', OPEN,
     '    if (filed) filed->asked_window = true;\n',
     '    if (filed && !asked.noopener) filed->asked_window = true;\n'),

    # window.open's steps.
    ('null-features-read-as-text', OPEN,
     '        (argc < 3 || JS_IsUndefined(argv[2]) || JS_IsNull(argv[2]) ||\n',
     '        (argc < 3 || JS_IsUndefined(argv[2]) ||\n'),
    ('no-parsed-as-true', OPEN,
     '    if (value->length == 0 || span_is(value->text, value->length, "yes") ||\n',
     '    if (value->length == 0 || span_is(value->text, value->length, "yes") ||'
     ' span_is(value->text, value->length, "no") ||\n'),
    ('noopener-counted-for-the-popup-check', OPEN,
     '        if (feature != F_NOOPENER && feature != F_NOREFERRER) named++;\n',
     '        named++;\n'),
    ('noreferrer-without-noopener', OPEN,
     '    if (out->noreferrer) out->noopener = true;\n',
     ''),
    ('top-matched-case-sensitively', OPEN,
     '    else if (span_is(name, name_length, "_top")) chosen',
     '    else if (name_length == 4 && os64_memcmp(name, "_top", 4) == 0) chosen'),
    ('blank-sent-as-a-name', OPEN,
     '    else if (span_is(name, name_length, "_blank")) keyword = false, name_length = 0;\n',
     '    else if (span_is(name, name_length, "_blank")) keyword = false;\n'),
    ('an-unresolvable-address-opens-blank', OPEN,
     '        d_error(ctx, "SyntaxError", "open\'s address cannot be resolved against the entry document");\n'
     '        goto done;\n',
     '        address[0] = 0;\n'),
    ('a-keyword-with-noopener-null', OPEN,
     '        if (!keyword && asked.noopener) result = JS_NULL;\n',
     '        if (asked.noopener) result = JS_NULL;\n'),
    ('a-named-frame-with-noopener-returned', OPEN,
     '        if (!keyword && asked.noopener) result = JS_NULL;\n',
     '        if (0 && !keyword && asked.noopener) result = JS_NULL;\n'),
    ('a-named-frame-with-noopener-not-navigated', OPEN,
     '        if (address[0]) {\n',
     '        if (address[0] && (keyword || !asked.noopener)) {\n'),
    ('the-askers-own-context-not-first', OPEN,
     '    if (context_named(current, name, length)) {\n        *found = current;\n        return 1;\n    }\n',
     ''),
    ('an-untouched-frame-not-offered', OPEN,
     '        int made = window_frame_named(ctx, current, name, length, true, &child);\n',
     '        int made = window_frame_named(ctx, current, name, length, false, &child);\n'),
    ('an-unfamiliar-frame-found', OPEN,
     '        if (at != current && context_named(at, name, length) && context_familiar(asker, at)) {\n',
     '        if (at != current && context_named(at, name, length) && (1 || context_familiar(asker, at))) {\n'),
    ('noopener-handed-the-hosts-link', OPEN,
     '    if (link != OS64_DOM_NO_LINK && !asked.noopener) result = d_handle(dom, ctx, link, false);\n',
     '    if (link != OS64_DOM_NO_LINK) result = d_handle(dom, ctx, link, false);\n'),
    ('three-argument-document-open-not-routed', WINDOW,
     '        if (argc >= 3) {\n            if (made != NULL || !window_fully_active(dom))\n',
     '        if (argc >= 30) {\n            if (made != NULL || !window_fully_active(dom))\n'),
    ('document-open-from-a-removed-frame-routed', WINDOW,
     '            if (made != NULL || !window_fully_active(dom))\n',
     '            if (made != NULL || !d_delivery_active(dom))\n'),
    ('a-removed-frame-asks-the-host', OPEN,
     '    if (!entry || !d_delivery_active(entry) || !window_fully_active(dom)) {\n',
     '    if (!entry || !d_delivery_active(entry) || !d_delivery_active(dom)) {\n'),
    ('an-inactive-window-throws', OPEN,
     '    if (!entry || !d_delivery_active(entry) || !window_fully_active(dom)) {\n        result = JS_NULL;\n',
     '    if (!entry || !d_delivery_active(entry) || !window_fully_active(dom)) {\n'
     '        d_error(ctx, "InvalidStateError", "The document that called open is inactive");\n'),

    # A port across a link (WINDOW_OPEN.md § WO.6): its lane reserved and
    # bounded, a post taken whole or undone, what waits on it sent behind,
    # a far partner posted to by its lane, the lane's end owed and told,
    # the receiving side's rules, and a relay.
    ('lanes-past-the-bound-reserved', LANES,
     '    if (lanes_open(t, post->link) >= OS64_DOM_LANES_MAX) {\n',
     '    if (lanes_open(t, post->link) > OS64_DOM_LANES_MAX) {\n'),
    ('lanes-close-owed-count-to-the-bound', LANES,
     '        if (e->link == link && e->state != L_CLOSE_OWED) open++;\n',
     '        if (e->link == link) open++;\n'),
    ('a-refused-post-keeps-its-lanes', LANES,
     '    if (result <= 0 && entries != NULL) lanes_unreserve(ctx, entries, count);\n',
     '    if (0 && result <= 0 && entries != NULL) lanes_unreserve(ctx, entries, count);\n'),
    ('waiting-messages-left-behind', LANES,
     '        waiting_each(p, transfer[i], waiting_pack, &w);\n',
     '        if (0) waiting_each(p, transfer[i], waiting_pack, &w);\n'),
    ('a-drain-unlists-by-hand', MESSAGE,
     '        port_unlist(p);\n        DPort *partner = port_of(p->partner);\n',
     '        dom->ports = p->next;\n        p->previous = p->next = NULL;\n        DPort *partner = port_of(p->partner);\n'),
    ('a-port-in-flight-dropped-with-its-frame', LANES,
     '    if (!d_delivery_active(home) && to->shipped) home = dom;\n', ''),
    ('a-settle-ends-what-it-cannot-tell', LANES,
     '        if (!draining && provider != NULL && !d_delivery_active(provider)) {\n',
     '        if (!draining && provider != NULL && 0) {\n'),
    ('a-message-with-no-record-goes-empty', LANES,
     '    } else if ((record->pack = os64_malloc(1)) != NULL) {\n',
     '    } else if (0) {\n'),
    ('a-partnerless-port-leaves-its-lane-open', LANES,
     '        if (port_of(x->partner) == NULL) lane_owe(e);\n', ''),
    ('a-far-partner-posted-to-here', MESSAGE,
     '    if (partner != NULL && partner->far != NULL) return port_post_far(dom, ctx, p, argv[0], transfer, count);\n',
     '    if (0 && partner != NULL && partner->far != NULL) return port_post_far(dom, ctx, p, argv[0], transfer, count);\n'),
    ('a-closed-port-owes-no-close', MESSAGE,
     '    if (other != NULL && other->far != NULL) lane_owe(other->far);\n', ''),
    ('a-departing-page-keeps-its-far-pairs', MESSAGE,
     '        if (partner != NULL && partner->far != NULL) port_disentangle(dom->engine, p);\n',
     '        (void)partner;\n'),
    ('bytes-with-no-record-are-a-message', MESSAGE,
     '    if (message->clone == NULL)\n        return d_message_event_new(dom, ctx, "messageerror", JS_NULL, origin, source, JS_UNDEFINED,\n'
     '                                   message->posted_us);\n',
     ''),
    ('a-full-settle-ends-the-lane', LANES,
     '        if (lanes_tell(dom, e->link, &ask, draining, e->worker) == OS64_DOM_LINK_FULL && !draining) {\n',
     '        if (lanes_tell(dom, e->link, &ask, draining, e->worker) == OS64_DOM_LINK_FULL && draining) {\n'),
    ('a-drain-tells-nothing', LANES,
     '    if (provider != NULL) lanes_settle(t, provider, true);\n',
     '    if (0 && provider != NULL) lanes_settle(t, provider, true);\n'),
    ('a-lane-arriving-past-the-bound-opens', LANES,
     '    bool over = lanes_open(t, source->link) >= OS64_DOM_LANES_MAX;\n',
     '    bool over = lanes_open(t, source->link) > OS64_DOM_LANES_MAX;\n'),
    ('a-port-close-ends-nothing', LANES,
     '    if (e == NULL) return false;\n    lane_end(e);\n    return true;\n',
     '    if (e == NULL) return false;\n    return true;\n'),
    ('a-link-ended-ends-one-lane', LANES,
     '        lane_end(e);\n        e = t->first;\n', '        lane_end(e);\n        break;\n'),
    ('a-relay-carries-a-port', LANES,
     '    if (read != OS64_DOM_PACK_LANES_OK || lanes != 0) return OS64_DOM_PORT_DROPPED;\n',
     '    if (read != OS64_DOM_PACK_LANES_OK) return OS64_DOM_PORT_DROPPED;\n'),
    ('a-relay-full-is-not-said', LANES,
     '    if (answer == OS64_DOM_LINK_FULL) *full = true;\n', '    if (0 && answer == OS64_DOM_LINK_FULL) *full = true;\n'),
    ('a-lane-message-with-no-partner-queued', LANES,
     '    if (e->state == L_CLOSE_OWED || to == NULL || to->closed) return OS64_DOM_PORT_DROPPED;\n',
     '    if (to == NULL) return OS64_DOM_PORT_DROPPED;\n'),
    ('a-lane-rule-broken-is-an-error', LANES,
     '        } else if (message->clone == NULL && broke.rule == D_UNPACK_LANE) {\n            answer = OS64_DOM_PORT_BROKEN;\n',
     '        } else if (message->clone == NULL && broke.rule == D_UNPACK_LANE + 100) {\n            answer = OS64_DOM_PORT_BROKEN;\n'),
    ('a-messageerror-lands-its-ports', OPEN,
     '    if (!JS_IsException(event) && !a->refused) d_clone_land(ctx, clone);\n',
     '    if (!JS_IsException(event)) d_clone_land(ctx, clone);\n'),
    ('a-window-message-breaking-a-lane-is-not-said', OPEN,
     '    a->refusal->lane = broke.rule == D_UNPACK_LANE;\n', '    a->refusal->lane = false;\n'),
    ('an-unread-pack-is-not-said', OPEN,
     '    refusal->unread = !a.arrival.unpacked;\n', '    refusal->unread = false;\n'),
    ('a-departed-frame-keeps-its-lanes', CORE,
     '    d_message_far_end(dom);\n    d_workers_drain(dom);\n', '    d_workers_drain(dom);\n'),
    ('a-far-end-stops-at-the-first', MESSAGE,
     '            again = true;\n            break;\n', '            break;\n'),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/window-open-mutants'))
    parser.add_argument('--only', help='run the mutants whose name contains this')
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    args.logs.mkdir(parents=True, exist_ok=True)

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

    print(f'\nwindow.open mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
    if missed:
        print('missed: ' + ', '.join(missed))
    if unbuilt:
        print('did not build: ' + ', '.join(unbuilt))
    sys.exit(1 if missed or unbuilt else 0)


if __name__ == '__main__':
    main()
