#!/usr/bin/env python3
"""One deliberate break at a time to a response's sandbox (IFRAME.md
§ Sandbox, as built in F3.19): libway hearing it on the leg and keeping a
redirect's aside (load.c), the one maker of a document's word
(way_sandbox_document), and yonder's readers of it: a frame's head, a
page's head, the page's origin and Referer, its scripts' requests and the
navigations it asks, its scripts with frames off, its meta refresh, its
javascript: addresses, a person's submission of its forms, a person's
press of a control in no form, the mixed content its requests,
pictures and frames are judged by, and the origin and Referer its src
scripts, media elements, a person's Save, an attachment it navigates to
and its own reload ask with, and the mixed content its media is judged
by. Against libway's fetch host
(tools/test_way_fetch_host.sh), its sandbox host
(tools/test_way_sandbox_host.sh), the media threads host
(tools/test_yonder_media_threads_host.sh) and the scripted-page host's CSP
cases (YONDER_FRAMES_ONLY=csp, both frames modes). A mutant is CAUGHT when its
cases fail, and MISSED when they pass, which means a test is missing and
gets written. A build failure is neither.

The shape is test_frame_abort_mutants.py's: each mutant is applied to the
worktree's copy of its file, its cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py; the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-csp-sandbox-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

LOAD = 'userland/libway/load.c'
SANDBOX_H = 'userland/libway/include/way/sandbox.h'
YONDER = 'userland/apps/yonder/yonder.c'
FRAMES_INPUT = 'userland/apps/yonder/frames_input.inc'
SCRIPTS = 'userland/apps/yonder/scripts.c'
PICTURE = 'userland/apps/yonder/picture.c'
MEDIA = 'userland/apps/yonder/media.c'
POLICY = 'userland/libway/frame_policy.c'
FETCH = 'bash tools/test_way_fetch_host.sh'
WORD = 'bash tools/test_way_sandbox_host.sh'
CSP = 'YONDER_FRAMES_ONLY=csp bash tools/test_yonder_scripts_host.sh'
MEDIA_THREADS = 'bash tools/test_yonder_media_threads_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # libway: the leg hears the header, a redirect's word is set aside (a
    # frame's shown one too), the next load starts empty, and a load
    # stopped at a redirect shows its.
    ('csp-header-not-heard', LOAD,
     '    s->sandbox = way_csp_sandbox_hear(s->sandbox, name, name_len, value, value_len);\n', '', FETCH),
    ('csp-hop-word-kept', LOAD,
     '    s->sandbox_hop = s->sandbox;\n    s->sandbox = 0;\n', '    s->sandbox_hop = s->sandbox;\n', FETCH),
    ('csp-leg-word-kept', LOAD,
     '    s->sandbox = s->sandbox_hop = 0;\n', '    s->sandbox_hop = 0;\n', FETCH),
    ('csp-frame-shown-redirect-drops-word', LOAD,
     '        s->coop_hop = s->coop;\n        s->sandbox_hop = s->sandbox;\n',
     '        s->coop_hop = s->coop;\n', FETCH),
    ('csp-stopped-shows-final', LOAD,
     '    out->head.sandbox = stopped ? s->sandbox_hop : s->sandbox;',
     '    out->head.sandbox = s->sandbox;', FETCH),
    # The maker.
    ('csp-document-drops-response', SANDBOX_H,
     '    return way_sandbox_union(way_sandbox_union(holder, way_sandbox_parse(attr, attr_len)), response);',
     '    (void)response;\n    return way_sandbox_union(holder, way_sandbox_parse(attr, attr_len));', WORD),
    # yonder: the heads.
    ('frame-head-ignored', YONDER,
     '    l->sandbox = way_sandbox_document(l->sandbox, NULL, 0, l->head.sandbox);',
     '    l->sandbox = way_sandbox_document(l->sandbox, NULL, 0, 0);', CSP),
    ('root-head-ignored', YONDER,
     '    g.stream.page.sandbox = way_sandbox_document(0, NULL, 0, response);',
     '    g.stream.page.sandbox = way_sandbox_document(0, NULL, 0, 0);', CSP),
    ('root-word-not-shown', YONDER,
     '    fresh.sandbox = found->sandbox;\n', '', CSP),
    ('root-word-unsaid', YONDER,
     '    sandbox_said(g.stream.diag, g.stream.head.url, response);\n', '', CSP),
    # yonder: what the page's word decides.
    ('root-origin-tuple', YONDER,
     '    else if (p->sandbox & WAY_SANDBOX_ORIGIN)\n        *out = p->sandbox_origin;\n    else\n        way_origin_of(page_address(p, &cap), 0, out);',
     '    else\n        way_origin_of(page_address(p, &cap), 0, out);', CSP),
    ('root-referrer-kept', YONDER,
     '    return p->sandbox & WAY_SANDBOX_ORIGIN ? "" : page_address(p, &cap);', '    return page_address(p, &cap);', CSP),
    ('frames-off-scripts', YONDER,
     '    return g.stream.scripting && !(word & WAY_SANDBOX_SCRIPTS) &&\n'
     '           (s_frames_switch || !(word & WAY_SANDBOX_ORIGIN));',
     '    return g.stream.scripting && !(word & WAY_SANDBOX_SCRIPTS);', CSP),
    ('frames-off-host', YONDER,
     '    return s_frames_switch || !(g.stream.page.sandbox & WAY_SANDBOX_ORIGIN);', '    return true;', CSP),
    ('frames-off-scripting-mode', YONDER,
     '    return p->scripting && !(p->sandbox & WAY_SANDBOX_SCRIPTS) &&\n'
     '           (s_frames_switch || !(p->sandbox & WAY_SANDBOX_ORIGIN));',
     '    return p->scripting && !(p->sandbox & WAY_SANDBOX_SCRIPTS);', CSP),
    ('refresh-ignores-sandbox', YONDER,
     '    if (g.page.sandbox & WAY_SANDBOX_AUTOMATIC) {', '    if (false) {', CSP),
    ('binding-origin-tuple', SCRIPTS,
     '    if (s->options.sandbox & WAY_SANDBOX_ORIGIN) {\n        if (s->options.sandbox_origin.opaque',
     '    if (false) {\n        if (s->options.sandbox_origin.opaque', CSP),
    ('root-requester-tuple', SCRIPTS,
     '    if (s == NULL || (s->frame == NULL && !(s->options.sandbox & WAY_SANDBOX_ORIGIN)))',
     '    if (s == NULL || s->frame == NULL)', CSP),
    ('root-navigation-from-address', YONDER,
     '    if (g.page.sandbox & WAY_SANDBOX_ORIGIN) {\n        page_origin(&g.page, storage);\n        *initiator = storage;\n'
     '    }\n    return page_referrer(&g.page);',
     '    (void)storage;\n    return (Referrer){g.page.way.url, page_referrer_policy(&g.page)};', CSP),
    ('root-form-validates-first', YONDER,
     '    if (form_sandbox_refuses(p) || !page_validates_in(p, control, how, &validated)',
     '    if ((how != OS64_PAGE_ACTIVATE_CONTROL && form_sandbox_refuses(p)) ||\n'
     '        !page_validates_in(p, control, how, &validated)', CSP),
    ('root-implicit-validates-first', YONDER,
     '    if (form_sandbox_refuses(p) || !page_validates_in(p, control, how, &validated)',
     '    if ((how != OS64_PAGE_ACTIVATE_IMPLICIT && form_sandbox_refuses(p)) ||\n'
     '        !page_validates_in(p, control, how, &validated)', CSP),
    ('implicit-sandbox-stops-the-click', YONDER,
     '    if (control >= 0 && os64_page_submitter(page_model(p), what, &submitter)) {\n',
     '    if (control >= 0 && os64_page_submitter(page_model(p), what, &submitter)) {\n'
     '        if (form_sandbox_refuses(p))\n            return;\n', CSP),
    ('jsaddress-ignores-sandbox', SCRIPTS,
     '    if (s->options.sandbox & WAY_SANDBOX_SCRIPTS) {\n        sandbox_refused(s, "a javascript: address',
     '    if (false) {\n        sandbox_refused(s, "a javascript: address', CSP),
    # Mixed content from a page its response refuses an origin: judged by
    # its address, for its requests, its pictures and its frames' chain.
    ('mixed-precursor-ignored', YONDER,
     '    if (p->parent != NULL || !(p->sandbox & WAY_SANDBOX_ORIGIN))\n        return false;\n    way_origin_t o;',
     '    if (true)\n        return false;\n    way_origin_t o;', CSP),
    ('mixed-frame-not-told', YONDER,
     '    frame->prohibits_mixed = page_precursor_prohibits_mixed(page_root(c));\n', '', CSP),
    ('mixed-picture-not-told', PICTURE,
     '        request.request.prohibits_mixed=j->prohibits_mixed;\n', '', CSP),
    ('mixed-frame-policy-unsaid', POLICY,
     '    prohibited = prohibited && n > 0;       // no chain is no frame\n',
     '    prohibited = false;\n', FETCH),
    ('media-origin-tuple', YONDER,
     '        (void)script_requester(host, serial != 0 ? serial : 1, &origin);\n',
     '        way_origin_of(yonder_scripts_url(host), serial != 0 ? serial : 1, &origin);\n', CSP),
    ('media-referrer-named', YONDER,
     '    yonder_media_request_t r = {url,   origin, media_prohibits_mixed(host),\n'
     '                                from.page, from.policy, serial,',
     '    yonder_media_request_t r = {url,   origin, media_prohibits_mixed(host),\n'
     '                                yonder_scripts_url(host), from.policy, serial,', CSP),
    ('media-mixed-not-asked', YONDER,
     '    return p != NULL && request_prohibits_mixed(p);\n',
     '    return p != NULL && p == NULL;\n', CSP),
    ('media-mixed-not-carried', MEDIA,
     '    job->request.prohibits_mixed = m->prohibits_mixed;\n', '', MEDIA_THREADS),
    ('download-save-page-tuple', YONDER,
     '        way_origin_of(from.page, 0, &own);\n        initiator = &own;\n    }\n'
     '    way_metadata_navigation(out, WAY_BY_PERSON, initiator);\n',
     '        initiator = &own;\n    }\n    way_origin_of(g.page.way.url, 0, &own);\n'
     '    way_metadata_navigation(out, WAY_BY_PERSON, &own);\n', CSP),
    ('download-save-names-page', YONDER,
     '    download_ask(url, referrer_as(from, word), &asked, NULL, blob);\n',
     '    from.page = g.page.way.url;\n    download_ask(url, referrer_as(from, word), &asked, NULL, blob);\n', CSP),
    ('download-save-forgets-its-word', YONDER,
     '    download_ask(url, referrer_as(from, word), &asked, NULL, blob);\n',
     '    (void)word;\n    download_ask(url, from, &asked, NULL, blob);\n', CSP),
    ('attachment-asked-from-referrer', YONDER,
     '        way_metadata_t asked = g.stream.page.asked;\n',
     '        way_metadata_t asked;\n        way_origin_t asked_from;\n'
     '        way_origin_of(referrer, 0, &asked_from);\n'
     '        way_metadata_navigation(&asked, referrer[0] != \'\\0\' ? WAY_BY_PERSON : WAY_BY_BROWSER, &asked_from);\n',
     CSP),
    ('reload-page-tuple', YONDER,
     '    start_trip_as(url, NULL, from, initiator, NAV_RELOAD, by, NULL);\n',
     '    way_origin_of(url, 0, &storage);\n'
     '    start_trip_as(url, NULL, from, initiator, NAV_RELOAD, by, NULL);\n', CSP),
    ('src-script-before-binding', SCRIPTS,
     '    if (s == NULL || (s->frame == NULL && !(s->options.sandbox & WAY_SANDBOX_ORIGIN)))\n',
     '    if (s == NULL || (s->frame == NULL && (s->kept == NULL || !(s->options.sandbox & WAY_SANDBOX_ORIGIN))))\n',
     CSP),
    ('resend-page-tuple', YONDER,
     '    if (initiator != NULL)\n        g.pending_initiator = *initiator;\n',
     '    if (false)\n        g.pending_initiator = *initiator;\n', CSP),
    # A control in no form: whose scripts may answer it, and the doors that
    # reach the sentence.
    ('formless-quiet-by-the-pages-scripts', YONDER,
     '    bool scripts_own_it = scripts_live() && page_scripting(p) &&',
     '    bool scripts_own_it = scripts_live() &&', CSP),
    ('formless-button-stops-short', YONDER,
     '        if (c->submits)\n            form_send(p, control, OS64_PAGE_ACTIVATE_CONTROL)',
     '        if (false)\n            form_send(p, control, OS64_PAGE_ACTIVATE_CONTROL)', CSP),
    ('formless-reset-goes-to-the-door', YONDER,
     '        if (c->submits)\n            form_send(p, control, OS64_PAGE_ACTIVATE_CONTROL)',
     '        if (true)\n            form_send(p, control, OS64_PAGE_ACTIVATE_CONTROL)', CSP),
    ('formless-click-quiet-in-a-frame', FRAMES_INPUT,
     '                !(bound && control->form >= 0))',
     '                !bound)', CSP),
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

print(f'\nyonder csp sandbox mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
