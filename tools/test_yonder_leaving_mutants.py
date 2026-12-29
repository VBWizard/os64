#!/usr/bin/env python3
"""One deliberate break at a time to a page's leaving (LEAVING.md): the
permissions policy (libway), libdom's events and what a document being left
may no longer do, and yonder's telling, its time and its requests, against
the harnesses that hold each rule. A mutant is CAUGHT when its harness
fails, and MISSED when it passes, which means a test is missing and gets
written. A build failure is neither.

The shape is test_yonder_outlive_mutants.py's: each mutant is applied to
the worktree's copy of its file, its harness is run
(YONDER_FRAMES_ONLY=leaving runs the scripted-page host's cases of these
alone), and the file is put back from the bytes read before the change,
checked byte for byte, whatever happens. Run it from a clean tree, through
tools/mutants_parallel.py with --with kernel; the per-mutant logs are in
--logs. The grammar a header's items share is test_opener_policy_mutants.py's.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-leaving-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

POLICY = 'userland/libway/permissions_policy.c'
LOAD = 'userland/libway/load.c'
EVENT = 'userland/libdom/event.c'
WINDOW = 'userland/libdom/window.c'
FETCH = 'userland/libdom/fetch.c'
XHR = 'userland/libdom/xhr.c'
CORE = 'userland/libdom/core.c'
OPEN = 'userland/libdom/window_open.inc'
SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
SOURCES = 'userland/apps/yonder/image_sources.inc'
POLICIES = 'bash tools/test_permissions_policy_host.sh 3000'
WAY = 'bash tools/test_way_fetch_host.sh'
DOM = 'bash tools/test_dom_host.sh --leaving'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=leaving bash tools/test_yonder_scripts_host.sh'
NAMES = 'YONDER_FRAMES=on YONDER_WINDOW_NAME_ONLY=1 bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness)
mutants = [
    # 1. the header
    ('a-refused-line-still-read', POLICY,
     '    bool newer = !heard->refused && heard->unload.said;', '    bool newer = heard->unload.said;', POLICIES),
    ('the-older-header-wins', POLICY,
     '    return list_gives(newer ? &heard->unload : &heard->old_unload, self, asker);',
     '    return list_gives(newer && !heard->old_unload.said ? &heard->unload : &heard->old_unload, self, asker);',
     POLICIES),
    ('the-older-header-unread', POLICY,
     '    return list_gives(newer ? &heard->unload : &heard->old_unload, self, asker);',
     '    return newer && list_gives(&heard->unload, self, asker);', POLICIES),
    ('self-as-a-string', POLICY,
     '    else if (!string && len == 4 && os64_memcmp(token, "self", 4) == 0)',
     '    else if (len == 4 && os64_memcmp(token, "self", 4) == 0)', POLICIES),
    ('an-origin-as-a-token', POLICY,
     '    else if (string)\n        name_origin(list, token, len);', '    else\n        name_origin(list, token, len);',
     POLICIES),
    ('the-first-member-wins', POLICY,
     '            list = unload;\n            os64_memset(list, 0, sizeof(*list));',
     '            list = unload->said ? NULL : unload;\n            if (list == NULL)\n                list = &(way_allowlist_t){0};',
     POLICIES),
    ('a-trailing-comma-taken', POLICY,
     '            return false;                       // a comma with nothing after it',
     '            return true;                        // a comma with nothing after it', POLICIES),
    ('an-open-list-taken', POLICY,
     '    return false;                               // no closing parenthesis',
     '    return true;                                // no closing parenthesis', POLICIES),
    ('a-wildcard-names-its-base', POLICY, '    return whole > n + 1 && ', '    return whole >= n && ', POLICIES),
    ('a-wildcard-ends-inside-a-label', POLICY,
     "asker->host[whole - n - 1] == '.' &&\n           ", '', POLICIES),
    ('a-wildcard-on-any-port', POLICY, 'named.port == asker->port &&\n           ', '', POLICIES),
    ('old-feature-alone-names-nobody', POLICY,
     '        if (ours && bare)\n            unload->self = true;', '        (void)bare;', POLICIES),
    ('load-hears-no-permissions', LOAD,
     '    way_permissions_hear(&s->permissions, name, name_len, value, value_len);\n', '', WAY),
    ('a-redirects-permissions-kept', LOAD,
     '    s->permissions_hop = s->permissions;\n    os64_memset(&s->permissions, 0, sizeof(s->permissions));',
     '    s->permissions_hop = s->permissions;', WAY),

    # 2. libdom: the events, and a document being left
    ('the-word-said-at-a-removal', EVENT,
     '    if (delta > 0 && listener->kind == D_EVENT_UNLOAD &&', '    if (listener->kind == D_EVENT_UNLOAD &&', DOM),
    ('a-refused-attribute-compiles', EVENT,
     '        (kind != D_EVENT_UNLOAD || dom->options.unload_refused == NULL);',
     '        (kind != D_EVENT_UNLOAD || true);', DOM),
    ('an-attribute-never-compiles', EVENT,
     '        (kind != D_EVENT_UNLOAD || dom->options.unload_refused == NULL);',
     '        kind != D_EVENT_UNLOAD;', DOM),
    ('window-is-the-target', EVENT,
     '(kind == D_EVENT_LOAD || page_kind(kind))', 'kind == D_EVENT_LOAD', DOM),
    ('persisted-of-any-event', EVENT,
     '    if (event == NULL || !event->page_transition) return', '    if (event == NULL) return', DOM),
    ('persisted-unread', EVENT, '    event->persisted = persisted != 0;', '    event->persisted = false;', DOM),
    ('a-request-of-a-leaving-dies', FETCH,
     'r->outlives = request->outlives || dom->leaving;', 'r->outlives = request->outlives;', DOM),
    ('a-leaving-waits-for-the-network', XHR, '    bool ran = !dom->leaving && ', '    bool ran = ', DOM),
    ('a-leaving-asks-the-person', CORE, 'else if (magic == 0 && !dom->leaving && ', 'else if (magic == 0 && ', DOM),
    ('a-leaving-opens-a-window', OPEN,
     '!window_fully_active(dom) || dom->leaving) {', '!window_fully_active(dom)) {', DOM),
    ('a-leaving-writes-itself', WINDOW,
     'door.is == D_OWNER_INERT || window->leaving) {', 'door.is == D_OWNER_INERT) {', DOM),
    ('a-leaving-moves-the-session', WINDOW,
     'dom->history_host.update != NULL && !dom->leaving) {', 'dom->history_host.update != NULL) {', DOM),

    # 3. yonder
    ('told-twice', YONDER, '    if (p->left)\n        return;\n', '', CASES),
    ('a-closing-window-as-a-navigation', YONDER, '{.type = kLeft[closing][i]}', '{.type = kLeft[0][i + 0 * closing]}', CASES),
    ('unload-whatever-the-policy', YONDER,
     '            if (yonder_scripts_unload_refused(host))\n                continue;', '            (void)0;', CASES),
    ('never-hidden', YONDER, '            yonder_scripts_hide(host);\n', '', CASES),
    ('each-event-its-own-time', YONDER,
     '        int64_t left_ms = (until - os64_micros()) / 1000;',
     '        until = leaving_deadline();\n        int64_t left_ms = (until - os64_micros()) / 1000;', CASES),
    ('no-time-of-its-own', YONDER,
     '        yonder_scripts_leave_limit(host, (uint64_t)left_ms < own_ms ? (uint64_t)left_ms : own_ms);\n',
     '        (void)own_ms;\n', CASES),
    ('a-picture-asked-is-dropped', YONDER, '        pictures_outlive(p, before);\n',
     '        if (g.nasks < 0)\n            pictures_outlive(p, before);\n', CASES),
    ('a-page-not-shown-asks-for-none', SOURCES,
     '!page_root(p)->frames_departed:p->leaving;', '!page_root(p)->frames_departed:false;', CASES),
    ('a-frames-picture-is-dropped', YONDER,
     '        pictures_outlive_in(c, before, owner);\n', '        (void)c;\n', CASES),
    ('a-frames-picture-to-the-pool', YONDER,
     '    if (page_root(p)->leaving)\n        return;\n    bool refused', '    if (p->leaving)\n        return;\n    bool refused',
     CASES),
    ('an-event-owed-hides-the-rest', SCRIPTS,
     '{ if(s&&!s->dead)os64_dom_images_read(s->dom); }', '{ (void)yonder_scripts_images_pending(s); }', CASES),
    ('a-left-frame-waits-for-its-view', SOURCES,
     ' && !image_view_known(p) && !page_root(p)->leaving)return;', ' && !image_view_known(p))return;', CASES),
    ('what-was-asked-before-goes-too', YONDER,
     '        if (s->generation > before && s->display >= 0)', '        if (before + 1 > 0 && s->display >= 0)', CASES),
    ('a-page-not-shown-not-read-first', YONDER,
     '    if (p != &g.page)\n        yonder_scripts_images_read', '    if (p == NULL)\n        yonder_scripts_images_read', CASES),
    ('never-shown', YONDER,
     '            (void)page_event_task(host, NULL, &show);\n', '            (void)show;\n', CASES),
    ('unload-told-across-origins', YONDER,
     '    if (left.opaque || arriving.opaque || !way_origin_same(&left, &arriving))\n        return;\n    timing_mark_at',
     '    if (left.opaque || arriving.opaque)\n        return;\n    timing_mark_at', CASES),
    ('unload-told-past-a-crossed-redirect', YONDER,
     '    if (g.page.unload_end == 0 || g.stream.head.crossed)', '    if (g.page.unload_end == 0)', CASES),
    ('every-agent-asks', YONDER,
     'way_identity_unload_asks(g.way.identity) && !way_permissions_unload', '!way_permissions_unload', CASES),
    ('a-dead-page-woken-for-nothing', SCRIPTS,
     '        if ((named & (os64_dom_handler_bit("pagehide") | (s->options.unload_refused ? 0 : unload))) == 0)\n'
     '            return false;\n', '', CASES),
    ('a-widget-ask-holds-the-page', YONDER, '        asks_forget(asks);\n',
     '        if (g.nasks < 0)\n            asks_forget(asks);\n', CASES),
    ('a-later-ask-takes-the-page-with-it', YONDER,
     '    if (g.nasks > kept)\n        g.nasks = kept;\n', '', CASES),
    ('a-page-that-navigates-as-it-ends-untold', YONDER,
     '            page_told_left(&fresh, false, leaving_deadline());\n', '            (void)0;\n', CASES),
    ('a-frames-doors-stay-open', SCRIPTS,
     '            os64_dom_leaving(f->own->dom);\n', '            (void)0;\n', CASES),
    ('a-new-frames-doors-stay-open', SCRIPTS,
     '    if (m->root->leaving)\n        os64_dom_leaving(m->dom);\n', '', CASES),
    ('the-name-a-listener-set-carried', YONDER,
     'yonder_scripts_leaving(root) ? NULL : yonder_scripts_window_name', 'yonder_scripts_window_name', NAMES),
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

print(f'\nleaving mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
