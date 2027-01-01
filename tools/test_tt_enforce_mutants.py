#!/usr/bin/env python3
"""One deliberate break at a time to TRUSTED TYPES' ENFORCEMENT
(docs/design/pending/TRUSTED_TYPES.md § 5): the check and its violation
events (userland/libdom/trusted_check.c), the sinks that ask it, the
policies a document is born with and hands on (yonder.c, load.c, libdom
browsing_context.inc), and the settings scope a policy's callback runs in
(libjs patch 0073). The judges are the replay of Chrome 159's enforcement
captures (tools/test_yonder_tt_enforce.sh, the pages a mutant names), the
DOM host's parts the mutants name, and the JS runtime host. A mutant
is CAUGHT when a judge fails, MISSED when all pass, which means a test is
missing and gets written. A build failure is neither.

The shape is test_trusted_types_mutants.py's: a mutant is applied to the
tree's copy of its file, its judges are run, and the file is put back from
the bytes read before the change, checked byte for byte, whatever happens.
A libjs patch is pinned by its hash in libjs/manifest.json, so a mutant of
one writes the manifest's hash for it, and both files are put back. Run it
through tools/mutants_parallel.py with `--with kernel --with DEBTS.md`
(yonder's hosts compile a file of the kernel's, and the replay looks its
excuses' rows up), never beside another harness that edits the
same tree; the per-mutant logs are in --logs.
"""
import argparse
import hashlib
import json
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/tt-enforce-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

TT = 'tools/test_dom_host.sh --part tt'
DOOR = 'tools/test_dom_host.sh --part frames-door'
REPORTS = 'tools/test_dom_host.sh --part report-retirement'
JS = 'tools/test_js_runtime_host.sh'
REPLAY = 'tools/test_yonder_tt_enforce.sh'
SINKS = (REPLAY, 'enforce/req')
SINKS_RO = (REPLAY, 'enforce/req_ro')
OPTIONS = (REPLAY, 'enforce_opt/req')
POLICIES = (REPLAY, 'policies')
DURING = (REPLAY, 'during')
NODES = (REPLAY, 'nodes')
REUSE = (REPLAY, 'reuse')
BIRTHS = (REPLAY, 'births')
DOCUMENTS = (REPLAY, 'documents')
INHERIT = (REPLAY, 'inherit')
JSURL = (REPLAY, 'jsurl')
JSSTRING = (REPLAY, 'jsstring')
SLOTS = (REPLAY, 'slots/req')
SEVERAL = (REPLAY, 'several')
MOVES = (REPLAY, 'moves')
WHERE = (REPLAY, 'where')
QUEUED = (REPLAY, 'queued')
CONVERTED = (REPLAY, 'converted')
SAID = (REPLAY, 'said')
STATUS = (REPLAY, 'status')
SCRIPTS = 'tools/test_yonder_scripts_host.sh'

CHECK_C = 'userland/libdom/trusted_check.c'
METAS_C = 'userland/libdom/meta_policies.c'
TYPES_C = 'userland/libdom/trusted_types.c'
WINDOW_C = 'userland/libdom/window.c'
REPORT_C = 'userland/libdom/report.c'
ATTR_C = 'userland/libdom/attr.c'
CORE_C = 'userland/libdom/core.c'
CONTENT_C = 'userland/libdom/content.c'
ELEMENTS_C = 'userland/libdom/elements.c'
RANGE_C = 'userland/libdom/range.c'
TIMER_C = 'userland/libdom/timer.c'
WORKER_C = 'userland/libdom/worker.c'
FOLLOWED_INC = 'userland/apps/yonder/followed.inc'
NAVIGATION_INC = 'userland/libdom/navigation_authority.inc'
HTML_DOM_C = 'userland/libhtml/dom.c'
CONTEXT_INC = 'userland/libdom/browsing_context.inc'
YONDER_C = 'userland/apps/yonder/yonder.c'
SCRIPTS_C = 'userland/apps/yonder/scripts.c'
LOAD_C = 'userland/libway/load.c'
SCOPE_PATCH = 'userland/libjs/patches/0073-settings-scope-depth.patch'
MANIFEST = 'userland/libjs/manifest.json'

mutants = [
    # The events.
    ('event-for-a-document-gone', CHECK_C, ' || violation->epoch != dom->trusted_epoch) return;', ' || violation->dom != dom) return;', (DOOR,)),
    ('event-address-keeps-its-fragment', CHECK_C, "url[length] != '\\0' && url[length] != '#'", "url[length] != '\\0'",
     (SAID,)),
    ('event-address-of-any-scheme', CHECK_C, '    if (!web) return scheme;\n', '    if (!web) return os64_strlen(url);\n',
     (POLICIES,)),
    ('sample-keeps-its-white-space', CHECK_C,
     "    while (at < length && (text[at] == ' ' || (text[at] >= '\\t' && text[at] <= '\\r'))) at++;\n", '', (SINKS,)),
    ('sample-a-unit-long', CHECK_C, '#define SAMPLE_UNITS 40', '#define SAMPLE_UNITS 41', (SINKS,)),
    ('sample-pair-counted-once', CHECK_C, 'units += size == 4 ? 2 : 1;', 'units += 1;', (SAID,)),
    ('sample-cuts-a-pair-off', CHECK_C, '            os64_memcpy(out + wrote, "\\xef\\xbf\\xbd", 3);\n            return wrote + 3;',
     '            return wrote;', (SINKS,)),
    ('function-sample-from-its-name', CHECK_C, 'os64_streq(sink, "Function")', 'os64_streq(sink, "function")', (SINKS,)),
    ('report-only-says-enforce', CHECK_C, '.enforce = policy->enforce,', '.enforce = true,', (SINKS_RO,)),
    ('events-for-the-first-policy', CHECK_C, 'violation_raise(judge, ctx, &policy, sink, text, length);\n',
     'if (!enforced) violation_raise(judge, ctx, &policy, sink, text, length);\n', (POLICIES,)),
    # The check.
    ('report-only-refuses', CHECK_C, 'enforced = enforced || policy.enforce;', 'enforced = true;', (SINKS_RO,)),
    ('any-policy-refuses', CHECK_C, '        if (!policy.requires) continue;\n', '', (POLICIES,)),
    ('a-throw-is-a-refusal', CHECK_C, 'if (*how == D_DEFAULT_THREW) return D_TRUSTED_FAILED;',
     'if (*how == D_DEFAULT_THREW) JS_FreeValue(ctx, JS_GetException(ctx));', (SINKS,)),
    ('default-policy-not-asked', CHECK_C, '    *how = d_trusted_default(judge, ctx, kind, text, sink, answer);',
     '    (void)kind; *how = D_DEFAULT_NO_POLICY;', (SINKS,)),
    ('answer-is-the-input', CHECK_C, '    if (*how == D_DEFAULT_ANSWERED) return D_TRUSTED_TAKEN;',
     '    if (*how == D_DEFAULT_ANSWERED) {\n'
     '        JS_FreeValue(ctx, *answer);\n'
     '        *answer = JS_DupValue(ctx, text);\n'
     '        return D_TRUSTED_TAKEN;\n    }', (SINKS,)),
    ('refusal-says-no-policy', CHECK_C, '    else if (how == D_DEFAULT_NO_CALLBACK)', '    else if (false)', (SINKS,)),
    ('window-gone-still-asks', CHECK_C, '!d_trusted_asks(judge) || d_window_gone(judge)) return text;',
     '!d_trusted_asks(judge)) return text;', (SAID,)),
    ('null-callback-is-an-answer', TYPES_C, 'if (JS_IsNull(given) || JS_IsUndefined(given)) return D_DEFAULT_NULL;',
     'if (JS_IsNull(given)) return D_DEFAULT_NULL;', (SINKS,)),
    ('sink-names-swapped', TYPES_C, 'JS_NewString(ctx, kKindNames[kind]), JS_NewString(ctx, sink)};',
     'JS_NewString(ctx, sink), JS_NewString(ctx, kKindNames[kind])};', (SINKS,)),
    ('null-is-its-name', TYPES_C, '(word != D_EMPTY_NONE && JS_IsNull(value))',
     '(word == D_EMPTY_NULLISH && JS_IsNull(value))', (SINKS,)),
    ('attribute-any-kind-passes', TYPES_C, 'trusted != NULL && (int)trusted->kind == kind)', 'trusted != NULL)', (SINKS,)),
    ('attribute-says-its-member', TYPES_C, '    sink.name = name_of;\n', '', (SINKS,)),
    ('attr-node-not-judged', ATTR_C, '    bool asked = d_trusted_asks(d_owner(dom, element));', '    bool asked = false;',
     (SINKS, DOCUMENTS)),
    ('attr-value-not-judged', ATTR_C, '    if (!d_trusted_asks(judge)) return true;', '    if (judge != NULL) return true;',
     (SINKS,)),
    ('write-each-on-its-own', TYPES_C, '    if (all || (!objects && !d_trusted_asks(judge))) return JS_UNDEFINED;',
     '    if (all || argc > 1 || (!objects && !d_trusted_asks(judge))) return JS_UNDEFINED;', (SINKS,)),
    # Parser options.
    ('trusted-options-asked', CHECK_C, '    if (options->from == D_OPTIONS_TRUSTED) return 1;\n', '', (OPTIONS,)),
    ('trusted-options-judge-markup', CHECK_C, 'if (options->from == D_OPTIONS_TRUSTED) return 1;',
     'if (options->from == D_OPTIONS_TRUSTED) return 0;', (OPTIONS,)),
    ('options-that-run-let-through', CHECK_C,
     'if (how != D_DEFAULT_NULL && !(options->from == D_OPTIONS_READ && options->run)) return 0;',
     'if (how != D_DEFAULT_NULL) return 0;', (OPTIONS,)),
    ('options-answer-unread', CHECK_C, 'read = d_html_options_value(ctx, answer, &options->run);', 'read = 0;', (OPTIONS,)),
    ('xml-document-asks-for-options', TYPES_C,
     'bool html = !node->xml_document && d_document_type(judge, d_node_document(judge, node)) == D_DOCUMENT_HTML;',
     'bool html = true;', (DOCUMENTS,)),
    # eval and Function.
    ('eval-changed-source-runs', CHECK_C, 'verdict == D_TRUSTED_TAKEN && JS_StrictEq(ctx, answer, source)',
     'verdict == D_TRUSTED_TAKEN', (SINKS,)),
    ('eval-trusted-judged', CHECK_C, 'judge->eval_error_ctor == NULL || trusted ||', 'judge->eval_error_ctor == NULL || (trusted && false) ||',
     (SINKS,)),
    ('eval-handler-judged-twice', CHECK_C, 'trusted || judge->trusted_handler ||', 'trusted ||', (SINKS,)),
    ('eval-asks-the-kept-bit', CHECK_C, '!way_csp_requires(judge->policies) ||\n        d_window_gone(judge)) return 0;',
     '!d_trusted_asks(judge) ||\n        d_window_gone(judge)) return 0;', (TT, REUSE)),
    ('eval-asked-with-modern-off', CHECK_C, 'judge == NULL || judge->eval_error_ctor == NULL ||', 'judge == NULL ||', (TT,)),
    # Names.
    ('name-report-only-refused', CHECK_C, '        if (!policy.enforce || answer == D_NAME_REFUSED) continue;',
     '        if (answer == D_NAME_REFUSED) continue;', (POLICIES,)),
    ('name-taken-says-disallowed', CHECK_C, 'false) ? D_NAME_TAKEN : D_NAME_REFUSED;', 'false) ? D_NAME_REFUSED : D_NAME_REFUSED;',
     (SAID,)),
    # <meta>.
    ('meta-anywhere', CHECK_C, '        if (node->tag == OS64_HTML_TAG_BODY) return NULL;\n',
     '        if (node->tag == OS64_HTML_TAG_BODY) return node;\n', (POLICIES,)),
    ('meta-attribute-set-unheard', METAS_C, '            d_csp_meta_heard(dom, change->target, NULL, NULL);', '            {}', (POLICIES,)),
    ('meta-report-only-heard', CHECK_C, 'os64_streq_nocase(equiv->value, "Content-Security-Policy")',
     '(os64_streq_nocase(equiv->value, "Content-Security-Policy") ||\n'
     '                             os64_streq_nocase(equiv->value, "Content-Security-Policy-Report-Only"))', (POLICIES,)),
    ('meta-policy-of-any-namespace', CHECK_C, 'os64_html_attr_ns(node, NULL, "http-equiv")', 'os64_html_attr(node, "http-equiv")',
     (SEVERAL,)),
    ('meta-content-of-any-namespace', CHECK_C, 'os64_html_attr_ns(node, NULL, "content")', 'os64_html_attr(node, "content")',
     (SEVERAL,)),
    ('meta-before-the-binding-unheard', CORE_C, '        d_metas_first(dom);\n', '', (SAID,)),
    # A script's text.
    ('script-slot-never-kept', CHECK_C, '    slot_keep(dom, script, copy, was.length);\n}\n\nvoid d_trusted_changed',
     '    d_free(dom, copy);\n}\n\nvoid d_trusted_changed', (NODES,)),
    ('script-made-has-its-text', CHECK_C, '        if (html_script(at)) slot_keep(dom, at, NULL, 0);', '        (void)dom;',
     (NODES, SINKS)),
    ('script-given-not-heard', CHECK_C, '    if (given != NULL && given->script == script) {',
     '    if (given != NULL && given->script == script && false) {', (NODES, SINKS)),
    ('script-gathers-one-added-node', CHECK_C, 'i < change->nadded && n != NULL; i++', 'i < 1 && n != NULL; i++', (SEVERAL,)),
    ('script-keeps-the-newest', CHECK_C, 'dom->kept_scripts[i] = dom->kept_scripts[i + 1];',
     'dom->kept_scripts[i] = dom->kept_scripts[dom->kept_script_count];', (TT,)),
    ('script-gone-from-its-tree-runs', WINDOW_C, 'kind == OS64_DOM_SCRIPT_NONE || !d_connected(script) ||',
     'kind == OS64_DOM_SCRIPT_NONE ||', (DURING,)),
    ('script-made-no-script-starts', WINDOW_C, 'kind == OS64_DOM_SCRIPT_NONE || !d_connected(script) ||',
     '!d_connected(script) ||', (MOVES,)),
    ('script-refused-forgets-its-src', WINDOW_C, 'if (judged < 0 || (judged == 0 && !src)) return judged;',
     'if (judged <= 0) return judged;', (MOVES,)),
    ('script-src-of-any-namespace', WINDOW_C,
     'bool src = os64_html_attr_ns(script, NULL, "src") != NULL;\n    if (judged < 0',
     'bool src = os64_html_attr(script, "src") != NULL;\n    if (judged < 0', (SEVERAL,)),
    ('script-moved-asked-by-its-first-window', WINDOW_C,
     '    os64_dom_script_kind_t kind = os64_dom_script_kind(script);\n    owner = d_owner(owner, script);\n',
     '    os64_dom_script_kind_t kind = os64_dom_script_kind(script);\n', (DURING,)),
    ('script-own-text-runs', WINDOW_C, 'run_inside(owner, script, text != NULL ? &prepared : NULL)',
     'run_inside(owner, script, NULL)', (NODES, SINKS)),
    ('script-of-no-window-unasked', WINDOW_C, '} else if (d_connected(script) && (runs ||',
     '} else if (d_in_window_tree(owner, script) && (runs ||', (DOCUMENTS,)),
    ('script-of-no-type-unasked', WINDOW_C, '(runs || d_trusted_asks(owner)) && script_prepare(',
     'runs && script_prepare(', (NODES, SINKS)),
    ('script-inline-own-text', SCRIPTS_C, '    if (given != NULL) {\n        it->source = length <= cap',
     '    if (given != NULL && false) {\n        it->source = length <= cap', (NODES, SINKS)),
    # Whose member the sink is, a script with no text, and one changed while
    # its parser read it.
    ('script-inherited-text-is-given', CONTENT_C, '        if (own) d_script_give(dom, &given, node, &string);',
     '        own = true;\n        if (own) d_script_give(dom, &given, node, &string);', (SLOTS,)),
    ('script-content-gives-nothing', ELEMENTS_C, 'script ? D_SCRIPT_CONTENT : D_TEXT_CONTENT, text)',
     'D_TEXT_CONTENT, text)', (SLOTS,)),
    ('script-inherits-its-content', ELEMENTS_C, '{"text", E_SCRIPT_TEXT}, {"textContent", E_SCRIPT_CONTENT}, ',
     '{"text", E_SCRIPT_TEXT}, ', (SLOTS,)),
    ('script-empty-unasked', WINDOW_C, 'if (!d_trusted_asks(owner) && script_empty(', 'if (script_empty(', (SLOTS,)),
    ('script-answered-nothing-starts', WINDOW_C, ' || judged_empty(script, text, length);\n    bool windowed', ';\n    bool windowed', (SLOTS,)),
    ('script-changed-while-read-is-the-parsers', CHECK_C, '    if (reading) {\n', '    if (reading) return;\n    if (reading) {\n',
     (SLOTS,)),
    ('script-parsers-text-is-a-change', HTML_DOM_C, '    c->parsed = d->parser_tells;', '    c->parsed = false;', (SLOTS, SINKS)),
    ('script-changed-while-read-unasked', SCRIPTS_C, '    it->asks = asks;\n', '    it->asks = false;\n', (SCRIPTS,)),
    ('script-refused-stays-started', CHECK_C, '    if (script != NULL) os64_html_set_binding(script,',
     '    if (script != NULL && false) os64_html_set_binding(script,', (SCRIPTS,)),
    ('script-changed-while-read-runs-anywhere', CHECK_C, '(script == NULL || d_script_to_run(dom, script, *text, *length))',
     '(script == NULL || dom != NULL)', (SCRIPTS,)),
    ('script-changed-while-read-forgets-its-src', CHECK_C, 'if ((judged > 0 || src) &&', 'if ((judged > 0 || (src && false)) &&',
     (SCRIPTS,)),
    ('script-given-a-src-runs-its-text', SCRIPTS_C, 'bool passed = src || os64_dom_script_kind(', 'bool passed = os64_dom_script_kind(',
     (SCRIPTS,)),
    ('script-made-a-module-runs-classic', SCRIPTS_C, 'src || os64_dom_script_kind(script) != OS64_DOM_SCRIPT_CLASSIC ||', 'src ||',
     (SCRIPTS,)),
    # Where a violation says it comes from.
    ('source-of-the-deciding-window', REPORT_C, '    *its = own != NULL && !own->closed ? own : dom;', '    *its = dom;', (WHERE,)),
    ('source-of-the-nearest-script', REPORT_C, '    if (realm != NULL && nearest != NULL && nearest != realm) return D_SCRIPT_PAGE;\n',
     '    if (realm != NULL && nearest != NULL && nearest != realm && false) return D_SCRIPT_PAGE;\n',
     (WHERE,)),
    ('source-of-eval-named', REPORT_C, "if (name != NULL && *line != 0 && name[0] != '<' && name[0] != '\\0')",
     "if (name != NULL && *line != 0 && name[0] != '\\0')", (WHERE,)),
    ('source-keeps-its-query', CHECK_C, 'report_address(source, true)', 'report_address(source, false)', (WHERE,)),
    ('source-error-names-the-page', REPORT_C, '    if (its == dom) return script;\n', '    if (dom != NULL) return its == dom ? script : D_SCRIPT_PAGE;\n',
     (REPORTS,)),
    # The Modern Web switch.
    ('asks-with-modern-off', 'userland/libdom/internal.h', 'return judge->trusted_asks && judge->eval_error_ctor != NULL;',
     'return judge->trusted_asks;', (TT,)),
    # An address's code.
    ('address-not-judged', CHECK_C, 'if (dom == NULL || dom->closed || !d_trusted_asks(dom)) return true;\n    if (os64_js_realm_task_begin',
     'if (dom == NULL || !dom->closed) return true;\n    if (os64_js_realm_task_begin', (JSURL,)),
    # Which policies a document has.
    ('window-forgets-it-asked', CORE_C, 'dom->trusted_asks = dom->trusted_asks || selected.policies_asked;',
     '(void)selected.policies_asked;', (TT, BIRTHS)),
    ('first-window-forgets', YONDER_C, 'way_origin_same(origin, &c->frame_origin)) && way_csp_requires(c->policies);',
     'way_origin_same(origin, &c->frame_origin)) && way_csp_requires(c->policies) && false;', (BIRTHS,)),
    ('birth-policies-of-now', YONDER_C, 'const Policies born = frame_policies(p, element, true);',
     'const Policies born = page_policies(p);', (BIRTHS,)),
    ('ask-policies-of-now', YONDER_C, 'const Policies policies = frame_policies(c->parent, c->frame, false);',
     'const Policies policies = page_policies(c->parent);', (BIRTHS,)),
    ('ask-not-noted', CONTEXT_INC, '    dom->frame_policies.at[i].asked = way_csp_hold(dom->policies);',
     '    dom->frame_policies.at[i].asked = NULL;', (DOOR, BIRTHS)),
    ('row-outlives-its-iframe', CONTEXT_INC, '        else frame_policies_drop_at(dom, i);', '        else i++;', (DOOR,)),
    ('row-born-twice', CONTEXT_INC, '        if (row->born_taken) return false;\n', '', (DOOR,)),
    ('javascript-document-has-none', YONDER_C, '    l->head.csp = policies.csp;\n',
     '    way_csp_release(policies.csp);\n', (JSSTRING,)),
    ('memory-document-status-none', YONDER_C, '        l->head.status = LOCAL_READ_STATUS;\n        l->head.body',
     '        l->head.body', (STATUS,)),
    ('javascript-document-status-its-own', YONDER_C,
     '    if (load == NULL || !load->javascript)\n        c->response_status', '    c->response_status',
     (STATUS,)),
    ('blank-keeps-the-status', YONDER_C, '    if (load == NULL || !load->javascript)\n        c->resp',
     '    if (head != NULL && (load == NULL || !load->javascript))\n        c->resp', (STATUS,)),
    ('page-status-always-200', YONDER_C,
     '        g.stream.page.response_status = g.stream.head.status > 0 ? (uint16_t)g.stream.head.status : 0;',
     '        g.stream.page.response_status = 200;', (STATUS,)),
    ('file-page-status-none', YONDER_C, '    g.stream.page.response_status = LOCAL_READ_STATUS;\n', '', (SCRIPTS,)),
    ('file-frame-status-none', YONDER_C, '        l->head.status = LOCAL_READ_STATUS;\n        os64_snprintf(',
     '        os64_snprintf(', (SCRIPTS,)),
    ('memory-document-has-none', YONDER_C, '    if (l->srcdoc || l->memory) {\n        l->head.csp', '    if (l->srcdoc) {\n        l->head.csp', (INHERIT,)),
    ('srcdoc-has-none', YONDER_C, '    if (l->srcdoc || l->memory) {\n        l->head.csp',
     '    if (l->memory && !l->srcdoc) {\n        l->head.csp', (INHERIT,)),
    ('head-policies-unheard', LOAD_C, '    s->csp = way_csp_hear(s->csp, name, name_len, value, value_len);\n', '', (POLICIES,)),
    ('page-status-unsaid', CORE_C, '    dom->options.policies = NULL;\n',
     '    dom->options.policies = NULL;\n    dom->options.response_status = 0;\n', (SAID,)),
    # A queued navigation keeps the policies it was asked under.
    ('blank-policies-of-now', YONDER_C,
     '    way_csp_list_t *csp = way_csp_hold(head != NULL ? head->csp : policies.csp);',
     '    way_csp_list_t *csp = head == NULL && origin == NULL ? page_policies(c->parent).csp\n'
     '                                                         : way_csp_hold(head != NULL ? head->csp : policies.csp);',
     (QUEUED,)),
    ('blank-of-the-attributes-has-none', YONDER_C, '} else if (frame_blank(c, NULL, NULL, policies, word)) {',
     '} else if (frame_blank(c, NULL, NULL, kNoPolicies, word)) {', (QUEUED,)),
    ('asked-blank-has-none', YONDER_C, 'frame_owe(c, frame_blank(c, NULL, ask, policies, word)',
     'frame_owe(c, frame_blank(c, NULL, ask, kNoPolicies, word)', (QUEUED,)),
    ('refused-frame-has-none', YONDER_C, 'NULL, inherit ? policies : kNoPolicies, word);',
     'NULL, kNoPolicies, word);\n    (void)policies;',
     (SCRIPTS,)),
    ('reload-of-an-address-has-none', YONDER_C, 'frame_navigate_to(p, again, &ask, ask.at_us, ask.policies,',
     'frame_navigate_to(p, again, &ask, ask.at_us, kNoPolicies,', (QUEUED,)),
    ('reload-of-a-srcdoc-has-none', YONDER_C, 'frame_navigate_to(p, NULL, &ask, ask.at_us, ask.policies,',
     'frame_navigate_to(p, NULL, &ask, ask.at_us, kNoPolicies,', (QUEUED,)),
    ('reload-of-a-srcdoc-by-itself', NAVIGATION_INC, '    return srcdoc && parent != NULL', '    return false && srcdoc && parent != NULL',
     (QUEUED,)),
    ('followed-blank-has-none', FOLLOWED_INC, '.policies = f->policies,', '.policies = kNoPolicies,', (QUEUED,)),
    ('followed-under-the-target', FOLLOWED_INC, 'followed_policies(c, target, f->url)', 'followed_policies(target, target, f->url)',
     (QUEUED,)),
    ('followed-srcdoc-under-its-asker', FOLLOWED_INC, 'page_policies(srcdoc ? target->parent : asker)',
     '((void)srcdoc, page_policies(asker))', (QUEUED,)),
    # Every argument converts, then the document is read and asked.
    ('text-asked-before-it-converts', TYPES_C, '    if (sink == NULL) return JS_DupValue(ctx, value);\n',
     '    if (sink == NULL || !d_trusted_asks(judge_of(dom, node))) return JS_DupValue(ctx, value);\n', (CONVERTED,)),
    ('text-judged-where-it-was', TYPES_C,
     '    bool trusted;\n    JSValue text = JS_IsString(value) ? JS_DupValue(ctx, value) : d_trusted_input(ctx, value, kind, sink, &trusted);\n'
     '    return d_trusted_check(judge_of(dom, node), ctx',
     '    bool trusted;\n    os64_dom_t *before = judge_of(dom, node);\n'
     '    JSValue text = JS_IsString(value) ? JS_DupValue(ctx, value) : d_trusted_input(ctx, value, kind, sink, &trusted);\n'
     '    return d_trusted_check(before, ctx', (CONVERTED,)),
    ('markup-judged-where-it-was', TYPES_C,
     '    bool trusted;\n    JSValue text = d_trusted_input(ctx, argv[0], D_TRUSTED_HTML, sink, &trusted);\n',
     '    bool trusted;\n    if (node != NULL) dom = d_owner(dom, node);\n    node = NULL;\n'
     '    JSValue text = d_trusted_input(ctx, argv[0], D_TRUSTED_HTML, sink, &trusted);\n', (CONVERTED,)),
    ('fragment-judged-where-it-was', TYPES_C,
     '    bool trusted;\n    JSValue text = d_trusted_input(ctx, value, D_TRUSTED_HTML, sink, &trusted);\n'
     '    if (JS_IsException(text)) return false;\n    os64_dom_t *judge = d_owner(dom, node);\n',
     '    bool trusted;\n    os64_dom_t *judge = d_owner(dom, node);\n'
     '    JSValue text = d_trusted_input(ctx, value, D_TRUSTED_HTML, sink, &trusted);\n'
     '    if (JS_IsException(text)) return false;\n', (CONVERTED,)),
    ('attribute-judged-where-it-was', TYPES_C,
     '    JSValue text = trusted != NULL ? JS_DupValue(ctx, trusted->text) : JS_ToString(ctx, value);\n'
     '    os64_dom_t *judge = judge_of(dom, element);\n',
     '    os64_dom_t *judge = judge_of(dom, element);\n'
     '    JSValue text = trusted != NULL ? JS_DupValue(ctx, trusted->text) : JS_ToString(ctx, value);\n', (CONVERTED,)),
    ('attribute-asked-before-it-converts', TYPES_C, '    DTrustedValue *trusted = value_of(value);\n    JSValue text = trusted != NULL ?',
     '    DTrustedValue *trusted = value_of(value);\n'
     '    if (trusted == NULL && !d_trusted_asks(judge_of(dom, element))) return JS_DupValue(ctx, value);\n'
     '    JSValue text = trusted != NULL ?', (CONVERTED,)),
    ('write-asked-before-it-converts', TYPES_C, 'if (all || (!objects && !d_trusted_asks(judge)))',
     '(void)objects;\n    if (all || !d_trusted_asks(judge))', (CONVERTED,)),
    ('timer-asked-before-its-delay', TIMER_C, '    int32_t delay = 0;\n    if (argc > 1',
     '    int32_t delay = 0;\n    if (!trusted && !d_trusted_asks(dom)) trusted = true;\n    if (argc > 1', (CONVERTED,)),
    ('worker-asked-before-its-options', WORKER_C, '    int dictionary = JS_IsException(given) ? -1',
     '    if (!trusted && !d_trusted_asks(dom)) trusted = true;\n    int dictionary = JS_IsException(given) ? -1', (CONVERTED,)),
    ('import-asked-one-at-a-time', WORKER_C,
     '        if (JS_IsException(each[i].given)) result = JS_EXCEPTION;\n    }\n'
     '    for (int i = 0; i < argc && !JS_IsException(result); i++) {\n        if (each[i].trusted) continue;\n',
     '        if (JS_IsException(each[i].given)) { result = JS_EXCEPTION; continue; }\n        if (each[i].trusted) continue;\n',
     (CONVERTED,)),
    ('range-start-read-before', RANGE_C,
     '        JSValue given = d_trusted_input(ctx, argv[0], D_TRUSTED_HTML, NULL, &trusted);\n'
     '        bool judged = !JS_IsException(given) &&\n            d_trusted_fragment(dom, bounds_of(r).start, ctx,\n',
     '        const os64_html_node_t *start = bounds_of(r).start;\n'
     '        JSValue given = d_trusted_input(ctx, argv[0], D_TRUSTED_HTML, NULL, &trusted);\n'
     '        bool judged = !JS_IsException(given) &&\n            d_trusted_fragment(dom, start, ctx,\n', (SAID,)),
    # The scope a callback runs in.
    ('settings-scopes-still-counted', SCOPE_PATCH,
     '@@ -3823,8 +3821,6 @@\n     rt = entry->rt;\n     if (rt->recovery_barrier)\n         return FALSE;\n'
     '-    if (rt->settings_depth == JS_SETTINGS_SCOPE_LIMIT)\n-        return FALSE;\n',
     '@@ -3823,8 +3821,8 @@\n     rt = entry->rt;\n     if (rt->recovery_barrier)\n         return FALSE;\n'
     '-    if (rt->settings_depth == JS_SETTINGS_SCOPE_LIMIT)\n+    if (rt->settings_depth == 64)\n         return FALSE;\n', (JS,)),
]


def pin(manifest_text, rel, patch_bytes):
    """The manifest with the patch's hash made the given bytes', as written."""
    manifest = json.loads(manifest_text)
    for entry in manifest['patches']:
        if rel.endswith(entry['path']):
            entry['sha256'] = hashlib.sha256(patch_bytes).hexdigest()
    return json.dumps(manifest, indent=2, ensure_ascii=False) + ('\n' if manifest_text.endswith('\n') else '')


caught, missed, unbuilt = [], [], []
manifest_path = root / MANIFEST
manifest_original = manifest_path.read_bytes()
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
        broken = text.replace(old, new)
        path.write_text(broken)
        if rel.endswith('.patch'):
            manifest_path.write_text(pin(manifest_original.decode(), rel, broken.encode()))
        with log.open('w') as out:
            for suite in suites:
                script, *words = suite.split() if isinstance(suite, str) else suite
                try:
                    result = subprocess.run(['bash', str(root / script), *words], cwd=root, stdout=out, stderr=out,
                                            timeout=2400)
                    codes.append(result.returncode)
                except subprocess.TimeoutExpired:
                    codes.append('timeout')
                if codes[-1] != 0:
                    break
    finally:
        path.write_bytes(original)
        manifest_path.write_bytes(manifest_original)
        if path.read_bytes() != original or manifest_path.read_bytes() != manifest_original:
            print(f'{name}: {rel} or the manifest WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = (re.search(r'\.(c|h|inc):\d+:\d+: error:', body) is None and 'undefined reference' not in body
             and 'QuickJS patch failed' not in body and 'QuickJS source hash mismatch' not in body)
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

print(f'\ntrusted types enforcement mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
