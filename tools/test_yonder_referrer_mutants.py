#!/usr/bin/env python3
"""One deliberate break at a time to the referrer policy (ORIGIN.md § 11a):
libway's words, headers and hop by hop Referer, the document's policy in
libdom, and whose word each of yonder's requests goes under, against the
harnesses that hold each rule. A mutant is CAUGHT when its harness fails,
and MISSED when it passes, which means a test is missing and gets written.
A build failure is neither.

The shape is test_yonder_frame_scripts_mutants.py's: each mutant is applied
to the worktree's copy of its file, its harness is run
(YONDER_FRAMES_ONLY=policy runs the scripted-page host's policy cases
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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-referrer-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

ORIGIN = 'userland/libway/origin.c'
METAS = 'userland/libdom/meta_policies.c'
CONTEXT = 'userland/libdom/browsing_context.inc'
WINDOW = 'userland/libdom/window.c'
YONDER = 'userland/apps/yonder/yonder.c'
FOLLOWED = 'userland/apps/yonder/followed.inc'
PRELOAD = 'userland/apps/yonder/style_preload.inc'
FETCH = 'userland/apps/yonder/fetch_job.c'
WAY = 'bash tools/test_way_origin_host.sh'
JOB = 'bash tools/test_yonder_fetch_job_host.sh'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=policy bash tools/test_yonder_scripts_host.sh'
WINDOWS = 'YONDER_FRAMES=on YONDER_WINDOWS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
LOAD = 'userland/libway/load.c'
LEG = 'bash tools/test_way_fetch_host.sh'
REPLAYS = 'YONDER_FRAMES=off bash tools/test_yonder_scripts_host.sh'
LIBFETCH = 'userland/libfetch/fetch.c'
FETCH_HOST = 'bash tools/test_fetch_host.sh'

# (name, file, old, new, harness)
mutants = [
    # 1. libway: the words, and what each hop sends
    ('unsaid-word-is-a-policy', ORIGIN,
     '    if ((unsigned)word < WAY_POLICY_UNSAID)\n        return word;\n    return (unsigned)document',
     '    if ((unsigned)word <= WAY_POLICY_UNSAID)\n        return word;\n    return (unsigned)document', WAY),
    ('old-words-everywhere', ORIGIN,
     '    if (way_policy_named(word, len, &policy) || who == WAY_POLICY_WRITER_PLAIN)',
     '    if (way_policy_named(word, len, &policy))', WAY),
    ('a-picture-reads-the-metas-words', ORIGIN,
     '        if ((who == WAY_POLICY_WRITER_META || kOld[i].picture) &&',
     '        if (', WAY),
    ('first-known-word-wins', ORIGIN,
     '        named |= way_policy_named(value + start, end - start, policy);',
     '        named = named || way_policy_named(value + start, end - start, policy);', WAY),
    ('hop-forgets-the-redirects-word', ORIGIN,
     '    r->policy = way_policy_or(r->heard, r->policy);\n    r->heard = WAY_POLICY_UNSAID;',
     '    r->heard = WAY_POLICY_UNSAID;', WAY),
    ('hop-cuts-from-the-whole-address', ORIGIN,
     '    os64_strcopy(r->from, sizeof(r->from), sent);\n    return r->from;',
     '    static char hop[sizeof(r->from)];\n    os64_strcopy(hop, sizeof(hop), sent);\n    return hop;', WAY),
    ('a-page-past-a-urls-room-has-no-origin', ORIGIN,
     "    while (page[n] != '\\0' && page[n] != '/' && page[n] != '?' && page[n] != '#')\n",
     "    while (page[n] != '\\0')\n", WAY),
    ('origins-last-byte-past-the-room', ORIGIN,
     '    if (cap < 2 || !way_origin_serialize(&from, out, cap - 1))',
     '    if (cap < 2 || !way_origin_serialize(&from, out, cap))', WAY),
    ('preflights-word-heard', FETCH,
     '    if (!h->preflight)\n        way_referer_hear(', '        way_referer_hear(', JOB),
    # 2. the document's own
    ('metas-name-case-kept', METAS,
     '!os64_streq_nocase(name->value, "referrer")', '!os64_streq(name->value, "referrer")', CASES),
    ('first-meta-wins', METAS,
     '        policy = way_policy_or(meta_word(at), policy);',
     '        if (policy == WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN) policy = way_policy_or(meta_word(at), policy);',
     CASES),
    ('meta-put-in-unheard', METAS, '            word_heard(dom, at, at, end);\n', '', CASES),
    ('meta-changed-unheard', METAS, ' word_heard(dom, change->target, NULL, NULL);', ' {}', CASES),
    ('metas-iframe-under-the-word-before', CONTEXT, '        if (node == put) after = true;\n',
     '        (void)put;\n', CASES),
    ('iframe-past-the-run-under-the-metas-word', CONTEXT, '        if (node == end) after = false;\n',
     '        (void)end;\n', CASES),
    # 3. the policy as it stood at the ask
    ('location-under-the-policy-now', YONDER,
     '    r.policy = way_policy_or(word, r.policy);', '    (void)word;', CASES),
    ('kept-link-under-the-policy-now', YONDER,
     '    link_followed(verdict, request, &asked, link_policy(link), ask, by);',
     '    (void)asked;\n    link_followed(verdict, request, NULL, link_policy(link), ask, by);', CASES),
    ('navigation-from-the-address-now', YONDER,
     '    if (now.page == NULL || now.page[0] == \'\\0\')\n        asked.page = "";\n    return asked;\n',
     '    asked.page = now.page;\n    return asked;\n', CASES),
    ('reload-as-the-page-stands', YONDER,
     '            reload_as(WAY_BY_PAGE, &asked);', '            reload_as(WAY_BY_PAGE, NULL);', CASES),
    ('downgrade-the-policy-allows-stripped', LIBFETCH,
     "    const bool judged = encrypted || !os64_streq(f->current.scheme, \"https\");\n",
     '    const bool judged = encrypted;\n', FETCH_HOST),
    ('proxied-https-referer-in-the-clear', LIBFETCH,
     "    const bool judged = encrypted || !os64_streq(f->current.scheme, \"https\");\n",
     '    const bool judged = true;\n', FETCH_HOST),
    ('kept-link-unmarked', WINDOW,
     '    dom->navigation.referrer_policy = dom->referrer_policy;\n', '', CASES),
    ('opens-noreferrer-forgotten', WINDOW,
     'dom->asked_noreferrer ? WAY_POLICY_NO_REFERRER : dom->referrer_policy;', 'dom->referrer_policy;', CASES),
    # 4. an element's word
    ('noreferrer-under-the-attribute', YONDER,
     '    if (admit_door(link->target, link->rel).noreferrer)\n        return WAY_POLICY_NO_REFERRER;\n', '', CASES),
    ('iframes-word-unread', YONDER,
     'element_policy(c->frame, WAY_POLICY_WRITER_PICTURE)', 'WAY_POLICY_UNSAID', CASES),
    ('sheets-word-unread', PRELOAD,
     '    r->policy = element_policy(node, WAY_POLICY_WRITER_PLAIN);\n', '', CASES),
    # 5. whom a document names
    ('srcdoc-names-itself', YONDER,
     '    while (p->parent != NULL && p->frame_srcdoc && !(p->sandbox & WAY_SANDBOX_ORIGIN))\n        p = p->parent;\n',
     '', CASES),
    ('made-document-under-the-default', YONDER,
     '    if (l->srcdoc || l->memory) {\n        l->head.csp = way_csp_hold(policies.csp);\n'
     '        l->head.referrer_policy = policies.referrer;\n',
     '    if (l->srcdoc || l->memory) {\n        l->head.csp = way_csp_hold(policies.csp);\n', CASES),
    ('a-blobs-referrer-is-its-makers-always', YONDER,
     "    if (hidden || !way_referrer_for(", "    if ((false && hidden) || !way_referrer_for(", CASES),
    ('no-binding-reads-no-meta', YONDER,
     '        p->referrer_said.policy = os64_dom_tree_referrer_policy(doc, p->referrer_policy);',
     '        p->referrer_said.policy = way_policy_or(p->referrer_policy, WAY_POLICY_UNSAID);', CASES),
    ('posts-origin-under-the-default', LOAD,
     'way_navigation_origin(&s->metadata, s->policy, ',
     'way_navigation_origin(&s->metadata, WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, ', LEG),
    ('posts-origin-by-a-redirects-word', LOAD,
     'way_navigation_origin(&s->metadata, s->policy, ',
     'way_navigation_origin(&s->metadata, way_policy_or(s->referer.heard, s->referer.policy), ', LEG),
    ('redirected-post-names-its-page', ORIGIN,
     '    r->left = r->left || !way_origin_same(&r->current, &next);\n', '', WAY),
    ('redirected-post-named-again-at-home', ORIGIN,
     '    r->left = r->left || !way_origin_same(&r->current, &next);\n',
     '    r->left = !way_origin_same(&r->origin, &next);\n', WAY),
    ('named-post-past-a-redirect-away', ORIGIN,
     '    if (r->left)\n        return os64_strcopy(out, cap, "null") < cap;\n    if (r->post_names_origin)\n        return true;\n',
     '    if (r->post_names_origin)\n        return true;\n    if (r->left)\n        return os64_strcopy(out, cap, "null") < cap;\n',
     WAY),
    ('posts-named-by-every-agent', YONDER,
     '    job->request.post_names_origin = way_identity_post_origin(job->identity);\n',
     '    job->request.post_names_origin = true;\n', CASES),
    ('posts-named-by-no-agent', YONDER,
     '    job->request.post_names_origin = way_identity_post_origin(job->identity);\n', '', CASES),
    ('reloaded-post-under-the-replys-policy', YONDER,
     '    trip->policy = asked.policy;\n', '    trip->policy = referrer.policy;\n', REPLAYS),
    # 6. another window
    ('windows-load-under-the-default', YONDER,
     '    ask->from_policy = (uint8_t)from.policy;', '    ask->from_policy = 0;', WINDOWS),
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

print(f'\nreferrer policy mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
