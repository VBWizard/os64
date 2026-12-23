#!/usr/bin/env python3
"""One deliberate break at a time to libhtml's declarative shadow roots:
made by the document and fragment parses (html.h,
os64_html_options_t.declarative; internal.h, h_stack_leave), copied out of
a fragment, struck by attachShadow, and written by getHTML's serializer,
against the libhtml host (tools/test_html_host.sh) or the
HTML DOM host (tools/test_html_dom_host.sh), whichever holds the case: a
mutant is caught when its suite fails, MISSED when it passes, which means a
test is missing and gets written. A build failure is neither.

Each is applied to the tree's copy of the file, the suite is run, and the
file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it through tools/mutants_parallel.py, never
beside another harness editing the same tree; the per-mutant logs are in
--logs.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/html-dsd-document-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

CORE = 'userland/libhtml/core.c'
TREE = 'userland/libhtml/tree.c'
INTERNAL = 'userland/libhtml/internal.h'
DOMC = 'userland/libhtml/dom.c'
FRAGMENT = 'userland/libhtml/fragment.c'
SERIALIZE = 'userland/libhtml/serialize.c'
# The fuzzer's minute is the suite's own business: a rule here answers to
# the hand cases.
HTML = 'bash tools/test_html_host.sh'
DOMH = 'bash tools/test_html_dom_host.sh'
ENV = dict(os.environ, HTML_FUZZ_SECONDS='1')

mutants = [
    # The policy reaches the parse: the page parser's from its options, an
    # arrival's from the options it was made with.
    ('parser-takes-the-policy', CORE, '    p->declarative = opt.declarative;\n', '', HTML),
    ('arrival-takes-the-policy', CORE,
     '    p->opt.charset = asked.charset ? p->charset_label.s : NULL;\n'
     '    p->opt.scripting = asked.scripting;\n'
     '    p->opt.declarative = p->declarative = asked.declarative;\n',
     '    p->opt.charset = asked.charset ? p->charset_label.s : NULL;\n'
     '    p->opt.scripting = asked.scripting;\n'
     '    p->opt.declarative = asked.declarative;\n', DOMH),
    # A document parse tells the root's birth to the change log.
    ('birth-logged', TREE, '    if (!p->fragment_context)\n        d_shadow_attached(p->d, host);\n', '', HTML),
    # A script in a declarative template's root is in its host's document,
    # and stops the parse; one in an ordinary template's contents does not.
    ('script-in-a-root-stops', TREE,
     'if (named(n, "template") && !(p->declarative && h_declarative_template(n)))',
     'if (named(n, "template"))', HTML),
    # A declarative template is one whose contents' word names another node.
    ('declarative-by-the-word', INTERNAL,
     'return n->template_contents && (const HNode *)*h_word(n->template_contents) != n;',
     'return n->template_contents != NULL;', HTML),
    # Leaving the stack, the template lets go of the root...
    ('leave-clears-contents', CORE, '    if (declarative)\n        n->template_contents = NULL;\n', '', HTML),
    # ...the stack's reference goes, once, whichever door the node left by...
    ('leave-drops-the-reference', CORE,
     '    d_ref(p->d, n, true, false);\n    if (!declarative || p->fragment_context)',
     '    if (!declarative || p->fragment_context)', HTML),
    ('trim-drops-once', CORE,
     '            h_stack_leave(p, n);\n        else if (n)', '            h_stack_leave(p, n);\n        if (n)', HTML),
    ('remove-index-drops-once', TREE,
     '        h_stack_leave(p, list->v[i]);\n    else if (list->v[i])',
     '        h_stack_leave(p, list->v[i]);\n    if (list->v[i])', HTML),
    # ...a fragment parse keeps it, its copy indexing nodes by their count...
    ('fragment-keeps-templates', CORE,
     '    if (!declarative || p->fragment_context)\n        return;\n    const HMeta',
     '    if (!declarative)\n        return;\n    const HMeta', HTML),
    # ...one something still refers to is kept and counted...
    ('held-template-kept', CORE, 'if (m->parser_refs || m->holds) {', 'if ((m->parser_refs || m->holds) && false) {',
     HTML),
    ('hold-referred-template-kept', CORE, 'if (m->parser_refs || m->holds) {', 'if (m->parser_refs) {', HTML),
    ('kept-template-counted', CORE, '        d_node_document_owner(n)->templates_kept++;\n', '', HTML),
    # ...and the rest are freed, alone, after the token's handler returns,
    # with what is left at the parser's release.
    ('left-template-listed', CORE, '    n->next = p->left_templates;\n    p->left_templates = n;\n', '', HTML),
    ('left-template-not-freed-at-once', CORE,
     '    n->next = p->left_templates;\n    p->left_templates = n;\n', '    d_node_free(p->d, n);\n', HTML),
    ('token-end-frees', TREE, '    if (p->left_templates)\n        h_templates_free(p);\n', '', HTML),
    ('release-frees', CORE,
     '    h_templates_free(p);\n    h_ref_set(p, &p->head, NULL);', '    h_ref_set(p, &p->head, NULL);', HTML),
    # Associating the inert template document leaves an open declarative
    # template's contents, its host's root, in the host's document.
    ('templates-skip-open-root', DOMC,
     'if (n->template_contents && !h_declarative_template(n) && os64_html_node_document(n) == document)',
     'if (n->template_contents && os64_html_node_document(n) == document)', HTML),
    # Which template is declarative (the fragment parse's and the
    # document's): a parse allowing it, a mode attribute naming open or
    # closed in any case, a host below the parse's own root with no root
    # yet that may host one, and the policy's answer; the flags its
    # attributes name, the depth limit, and the declarative bit.
    ('template-needs-the-policy', TREE, 'bool made = p->declarative && declarative_template(p, t) ?',
     'bool made = false && declarative_template(p, t) ?', HTML),
    ('mode-case-folded', TREE, ': ascii_ci_equal(mode->value, "open")   ? OS64_HTML_SHADOW_OPEN',
     ': h_eq(mode->value, "open")   ? OS64_HTML_SHADOW_OPEN', HTML),
    ('closed-mode', TREE, ': ascii_ci_equal(mode->value, "closed") ? OS64_HTML_SHADOW_CLOSED',
     ': ascii_ci_equal(mode->value, "closed") ? OS64_HTML_SHADOW_OPEN', HTML),
    # The stack's bottom is no host, and has no row: it is always an html
    # element, which the valid-host test refuses next, so no parse can
    # tell the bottom test gone.
    ('host-without-a-root', TREE, 'p->stack.n < 2 || host->shadow_root || !os64_html_valid_shadow_host(host)',
     'p->stack.n < 2 || !os64_html_valid_shadow_host(host)', HTML),
    ('host-valid', TREE, 'host->shadow_root || !os64_html_valid_shadow_host(host) ||\n',
     'host->shadow_root ||\n', HTML),
    ('policy-asked', TREE, '(p->declarative->refused && p->declarative->refused(p->declarative->opaque, host)))',
     '(false && p->declarative->refused(p->declarative->opaque, host)))', HTML),
    ('flag-delegates-focus', TREE, '        options |= OS64_HTML_SHADOW_DELEGATES_FOCUS;\n', '', HTML),
    ('flag-clonable', TREE, '        options |= OS64_HTML_SHADOW_CLONABLE;\n', '', HTML),
    ('flag-serializable', TREE, '        options |= OS64_HTML_SHADOW_SERIALIZABLE;\n', '', HTML),
    ('root-depth-limited', TREE, '    if (p->stack.n >= p->opt.max_depth) {\n        h_refuse(p, OS64_HTML_TOO_DEEP);\n        return true;',
     '    if (false) {\n        h_refuse(p, OS64_HTML_TOO_DEEP);\n        return true;', HTML),
    ('root-marked-declarative', TREE, 'd_shadow_link(p->d, host, root, options | OS64_HTML_SHADOW_DECLARATIVE);',
     'd_shadow_link(p->d, host, root, options);', HTML),
    # attachShadow on a declarative root takes the bit away.
    ('undeclare-clears', DOMC, '        root->shadow &= (uint8_t)~OS64_HTML_SHADOW_DECLARATIVE;\n',
     '        (void)root;\n', HTML),
    # A fragment parse's copy keeps each root with its flags and tells the
    # owner its roots arrived.
    ('copy-keeps-root-flags', FRAGMENT, '                copy->shadow = shadow->shadow;\n',
     '                copy->shadow = shadow->shadow & (uint8_t)~OS64_HTML_SHADOW_DECLARATIVE;\n', HTML),
    ('copy-roots-arrive', FRAGMENT, '    if (roots)\n        d_shadows_arrived(owner, out);\n', '', HTML),
    # getHTML writes the roots it is asked for, as the templates that would
    # make them again.
    ('serializable-root-picked', SERIALIZE,
     'if (pick->serializable && (root->shadow & OS64_HTML_SHADOW_SERIALIZABLE))', 'if (pick->serializable)', HTML),
    ('listed-root-picked', SERIALIZE, '        if (pick->roots[mid] == root)\n            return true;',
     '        if (false)\n            return true;', HTML),
    ('root-written-closed', SERIALIZE, 'literal(w, root->shadow & OS64_HTML_SHADOW_OPEN ?', 'literal(w, true ?', HTML),
    ('root-written-delegates-focus', SERIALIZE, '        literal(w, " shadowrootdelegatesfocus=\\"\\"");\n', '', HTML),
    ('root-written-serializable', SERIALIZE, '        literal(w, " shadowrootserializable=\\"\\"");\n', '', HTML),
    ('root-written-clonable', SERIALIZE, '        literal(w, " shadowrootclonable=\\"\\"");\n', '', HTML),
    # The walk's own top is never written as a template, and has no row:
    # getHTML writes children only, whose walk never asks it of the top.
]

caught, missed, unbuilt = [], [], []
for name, target, old, new, cases in mutants:
    if args.only and args.only not in name:
        continue
    path = root / target
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {target}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', cases], cwd=root, env=ENV, stdout=out, stderr=out,
                                        timeout=900)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {target} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = re.search(r'\.(c|h):\d+:\d+: error:', body) is None and 'undefined reference' not in body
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

print(f'\nhtml dsd document mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
