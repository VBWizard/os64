#!/usr/bin/env python3
"""One deliberate break at a time to TRUSTED TYPES' API with nothing
enforced (docs/design/pending/TRUSTED_TYPES.md § 3): the policies, the
values and the type lookups (userland/libdom/trusted_types.c), the sinks
that read a trusted value's kept text, the engine's question for eval and
Function (libjs patches 0071 and 0072), SecurityPolicyViolationEvent's constructor
(event.c) and which of the family's names a worker has (families.c). The
judge is the DOM host's `tt` part, or for document.write the replay's page
`said`, which hold each to Chrome 159's rows. A mutant is CAUGHT when its
judge fails, MISSED when it passes, which means a test is missing and gets
written. A build failure is neither.

The shape is test_dom_receivers_mutants.py's: each mutant is applied to the
tree's copy of its file, its suites are run, and the file is put back from
the bytes read before the change, checked byte for byte, whatever happens.
A patch of libjs is pinned by its hash in libjs/manifest.json, so a mutant
of one writes the manifest's hash for it, and both files are put back.
Run it through tools/mutants_parallel.py with `--with kernel --with
DEBTS.md` (the replay's needs), never beside another harness that edits the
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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/trusted-types-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

TT = 'tools/test_dom_host.sh --part tt'
SAID = 'tools/test_yonder_tt_enforce.sh said'
TYPES_C = 'userland/libdom/trusted_types.c'
CONTENT_C = 'userland/libdom/content.c'
ELEMENTS_C = 'userland/libdom/elements.c'
ATTR_C = 'userland/libdom/attr.c'
NODE_C = 'userland/libdom/node.c'
MIXIN_C = 'userland/libdom/mixin.c'
RANGE_C = 'userland/libdom/range.c'
MADE_C = 'userland/libdom/implementation.c'
WINDOW_C = 'userland/libdom/window.c'
TIMER_C = 'userland/libdom/timer.c'
WORKER_C = 'userland/libdom/worker.c'
FRAMES_C = 'userland/libdom/frames.c'
EVENT_C = 'userland/libdom/event.c'
REPORT_C = 'userland/libdom/report.c'
FAMILIES_C = 'userland/libdom/families.c'
EVAL_PATCH = 'userland/libjs/patches/0071-host-code-for-eval.patch'
COMPILE_PATCH = 'userland/libjs/patches/0072-host-can-compile.patch'
MANIFEST = 'userland/libjs/manifest.json'

mutants = [
    ('text-any-kind', TYPES_C,
     '    if (d_trusted_is(value, kind)) return JS_DupValue(ctx, value_of(value)->text);\n    if (sink == NULL',
     '    if (value_of(value) != NULL) return JS_DupValue(ctx, value_of(value)->text);\n    if (sink == NULL', (TT,)),
    ('text-through-to-string', TYPES_C,
     '    if (d_trusted_is(value, kind)) return JS_DupValue(ctx, value_of(value)->text);\n    if (sink == NULL',
     '    if (sink == NULL', (TT,)),
    ('attribute-through-to-string', TYPES_C,
     '    JSValue text = trusted != NULL ? JS_DupValue(ctx, trusted->text) : JS_ToString(ctx, value);',
     '    JSValue text = JS_ToString(ctx, value);', (TT,)),
    ('eval-any-kind', TYPES_C,
     '    if (trusted != NULL && trusted->kind == D_TRUSTED_SCRIPT) return',
     '    if (trusted != NULL) return', (TT,)),
    ('eval-never-mine', TYPES_C,
     '    if (trusted != NULL && trusted->kind == D_TRUSTED_SCRIPT) return JS_DupValue(ctx, trusted->text);\n',
     '    (void)ctx; (void)trusted;\n', (TT,)),
    ('options-brand-lost', TYPES_C,
     '    if (!JS_IsObject(value) || JS_GetClassID(value) != os64_js_class_id(&options_slot)) return false;',
     '    if (true) return false;', (TT,)),
    ('create-further-arguments-dropped', TYPES_C,
     'callbacks[callback], JS_UNDEFINED, count, args);',
     'callbacks[callback], JS_UNDEFINED, 1, args);', (TT,)),
    ('create-called-on-the-name', TYPES_C,
     'callbacks[callback], JS_UNDEFINED, count, args);',
     'callbacks[callback], policy->name, count, args);', (TT,)),
    ('create-null-answer-kept', TYPES_C,
     'JSValue text = JS_IsUndefined(answer) || JS_IsNull(answer) ? ',
     'JSValue text = JS_IsUndefined(answer) ? ', (TT,)),
    ('create-input-unconverted', TYPES_C,
     '    JSValue input = JS_ToString(ctx, argv[0]);',
     '    JSValue input = JS_DupValue(ctx, argv[0]);', (TT,)),
    ('script-url-keeps-surrogates', TYPES_C,
     '    if (kind != D_TRUSTED_SCRIPT_URL) return JS_ToString(ctx, answer);',
     '    if (kind != D_TRUSTED_SCRIPT_URL || true) return JS_ToString(ctx, answer);', (TT,)),
    ('parser-options-answer-any-value', TYPES_C,
     '    int converted = parser_options_value(ctx, answer, &run);',
     '    int converted = 0;', (TT,)),
    ('policy-default-by-prefix', TYPES_C,
     'length == 7 && os64_memcmp(text, "default", 7) == 0',
     'length >= 7 && os64_memcmp(text, "default", 7) == 0', (TT,)),
    ('policy-default-twice', TYPES_C,
     '    if (verdict == D_NAME_ADMITTED && *is_default && !JS_IsNull(factory->default_policy)) verdict = D_NAME_TAKEN;\n',
     '', (TT,)),
    ('policy-default-not-kept', TYPES_C,
     '    if (is_default) factory->default_policy = JS_DupValue(ctx, object);\n',
     '', (TT,)),
    ('policy-callback-any-value', TYPES_C,
     '        } else if (!JS_IsUndefined(callback) && !JS_IsFunction(ctx, callback)) {',
     '        } else if (false) {', (TT,)),
    ('policy-options-any-value', TYPES_C,
     '    if (!failed && !JS_IsUndefined(options) && !JS_IsNull(options) && !JS_IsObject(options)) {',
     '    if (false) {', (TT,)),
    ('type-handler-any-element-namespace', TYPES_C,
     'attr_ns.text == NULL && ns != NS_OTHER && is_handler(name)',
     'attr_ns.text == NULL && is_handler(name)', (TT,)),
    ('type-handler-any-attribute-namespace', TYPES_C,
     'attr_ns.text == NULL && ns != NS_OTHER && is_handler(name)',
     'ns != NS_OTHER && is_handler(name)', (TT,)),
    ('type-xlink-href-unknown', TYPES_C,
     '            (attr_ns.text == NULL || (row->ns == D_TRUSTED_NS_SVG && name_is(attr_ns, kXlinkNs))))',
     '            (attr_ns.text == NULL || (false && name_is(attr_ns, kXlinkNs))))', (TT,)),
    ('type-longer-name-matches', TYPES_C,
     '        if (r == 0) return 1;',
     '        if (r == 0) return 0;', (TT,)),
    ('type-shorter-name-matches', TYPES_C,
     '    return row[name.length] == 0 ? 0 : -1;',
     '    return 0;', (TT,)),
    ('type-attribute-case-kept', TYPES_C,
     'type_arg(&args, 3, false), type_arg(&args, 1, true));',
     'type_arg(&args, 3, false), type_arg(&args, 1, false));', (TT,)),
    ('type-property-case-folded', TYPES_C,
     'name = type_arg(&args, 1, false);',
     'name = type_arg(&args, 1, true);', (TT,)),
    ('type-empty-namespace-kept', TYPES_C,
     '        if (i >= 2 && args->length[i] == 0) {',
     '        if (false) {', (TT,)),
    ('mapping-any-namespace', TYPES_C,
     '        if (length > 0) return JS_NULL;\n',
     '', (TT,)),
    ('to-string-any-kind', TYPES_C,
     '        if (value == NULL || value->kind != kind) return d_throw_receiver',
     '        (void)kind;\n'
     '        if (value == NULL) return d_throw_receiver', (TT,)),
    ('empty-made-each-read', TYPES_C,
     '            factory->empty[which] = made;\n'
     '        }',
     '            return made;\n'
     '        }', (TT,)),
    ('is-any-kind', TYPES_C,
     'value != NULL && (int)value->kind == asked',
     'value != NULL', (TT,)),
    ('factory-made-when-retired', TYPES_C,
     '    if (dom->realm != NULL && os64_js_realm_is_retired(dom->realm)) return JS_UNDEFINED;\n',
     '', (TT,)),
    ('create-policy-when-retired', TYPES_C,
     '    if (!failed && dom->realm != NULL && os64_js_realm_is_retired(dom->realm)) {\n',
     '    if (false) {\n', (TT,)),
    ('create-policy-in-the-members-window', TYPES_C,
     '    case D_TRUSTED_M_CREATE_POLICY:\n'
     '        if ((dom = d_receiver_admit(dom, ctx, factory->owner, "Illegal invocation")) == NULL) return JS_EXCEPTION;\n',
     '    case D_TRUSTED_M_CREATE_POLICY:\n', (TT,)),
    ('empty-in-the-members-window', TYPES_C,
     '        int which = member == D_TRUSTED_M_EMPTY_HTML ? 0 : 1;\n'
     '        if ((dom = d_receiver_admit(dom, ctx, factory->owner, "Illegal invocation")) == NULL) return JS_EXCEPTION;\n',
     '        int which = member == D_TRUSTED_M_EMPTY_HTML ? 0 : 1;\n', (TT,)),
    ('create-in-the-members-window', TYPES_C,
     '        if ((dom = d_receiver_admit(dom, ctx, policy->owner, "Illegal invocation")) == NULL) return JS_EXCEPTION;\n',
     '', (TT,)),
    ('callback-of-a-window-gone-runs', TYPES_C,
     'd_synchronous_call(dom, ctx, &policy->callbacks[callback], JS_UNDEFINED, count, args);',
     'JS_Call(ctx, policy->callbacks[callback].captured.value, JS_UNDEFINED, count, args); (void)dom;', (TT,)),
    ('gone-codes-callback-refused-when-handed-over', REPORT_C,
     '    if (incumbent != NULL) {',
     '    if (false) {', (TT,)),
    ('callback-handed-the-members-dictionary', TYPES_C,
     'JS_NewObject(d_object_realm(ctx, policy->callbacks[CB_PARSER_OPTIONS].captured.value));',
     'JS_NewObject(ctx);', (TT,)),
    ('callbacks-not-released', TYPES_C,
     '    for (int i = 0; i < CB_COUNT; i++) d_synchronous_clear(rt, &policy->callbacks[i]);\n',
     '', (TT,)),
    ('factory-in-callers-realm', TYPES_C,
     '    JSContext *own = d_receiver_realm(dom, ctx);\n'
     '    if (d_family_make',
     '    JSContext *own = ctx;\n'
     '    if (d_family_make', (TT,)),
    ('factory-any-worker-receiver', TYPES_C,
     '    if (d_is_worker(dom) && !JS_IsUndefined(self) && !JS_IsNull(self) && !d_same_object(self, dom->window))\n'
     '        return d_throw_receiver(ctx, "Expected a WorkerGlobalScope");\n',
     '', (TT,)),
    ('sink-text-content', NODE_C,
     '        JSValue result = d_content_set(dom, ctx, node, magic, own);\n',
     '        JSValue result = d_content_set(dom, ctx, node, magic, value);\n', (TT,)),
    ('text-content-node-value-too', NODE_C,
     '    if (set && magic == D_TEXT_CONTENT) {\n',
     '    if (set && (magic == D_TEXT_CONTENT || magic == D_NODE_VALUE)) {\n', (TT,)),
    ('text-content-attribute', ATTR_C,
     'magic == A_TEXT_CONTENT\n                        ? d_trusted_string',
     'false\n                        ? d_trusted_string', (TT,)),
    ('text-content-attribute-value-too', ATTR_C,
     'magic == A_TEXT_CONTENT\n                        ? d_trusted_string',
     'true\n                        ? d_trusted_string', (TT,)),
    ('nodes-argument-through-to-string', MIXIN_C,
     '        } else if (!d_trusted_string(dom, NULL, ctx, argv[i], D_TRUSTED_SCRIPT, NULL, &(*args)[i].text)) {\n',
     '        } else if (!d_string(dom, ctx, argv[i], &(*args)[i].text)) {\n', (TT,)),
    ('sink-inner-html', CONTENT_C,
     '        converted = d_trusted_fragment(dom, node, ctx, sink, value, &options, &string);',
     '        converted = sink != NULL && d_string(dom, ctx, value, &string);', (TT,)),
    ('sink-inner-text', CONTENT_C,
     '    JSValue given = outer ? JS_DupValue(ctx, value)\n',
     '    JSValue given = true ? JS_DupValue(ctx, value)\n', (TT,)),
    ('outer-text-takes-a-script', CONTENT_C,
     '    JSValue given = outer ? JS_DupValue(ctx, value)\n',
     '    JSValue given = false ? JS_DupValue(ctx, value)\n', (TT,)),
    ('sink-html-unsafe', CONTENT_C,
     '    if (!d_trusted_markup(dom, node, ctx, &sink, argc, argv, &options, &markup)) return JS_EXCEPTION;',
     '    if (!d_string(dom, ctx, argv[0], &markup) ||\n'
     '        d_html_options(ctx, sink.member, sink.interface, argc, argv, &options) < 0) return JS_EXCEPTION;', (TT,)),
    ('options-primitive-taken', CONTENT_C,
     '    if (!JS_IsUndefined(options) && !JS_IsNull(options) && !JS_IsObject(options)) {\n'
     '        bool overloaded',
     '    if (false) {\n'
     '        bool overloaded', (TT,)),
    ('options-overload-words', CONTENT_C,
     'overloaded && JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8',
     'false && overloaded', (TT,)),
    ('sink-script-text', ELEMENTS_C,
     '    JSValue given = !script ? JS_DupValue(ctx, value)',
     '    JSValue given = magic != E_SCRIPT_CONTENT ? JS_DupValue(ctx, value)', (TT,)),
    ('sink-set-attribute-ns', ATTR_C,
     '!d_string(dom, ctx, given, &value)) result = JS_EXCEPTION;',
     '!d_string(dom, ctx, argv[2], &value)) result = JS_EXCEPTION;', (TT,)),
    ('sink-set-attribute', NODE_C,
     '        bool converted = !JS_IsException(given) && d_string(dom, ctx, given, &value);',
     '        bool converted = !JS_IsException(given) && d_string(dom, ctx, argv[1], &value);', (TT,)),
    ('sink-insert-adjacent-html', MIXIN_C,
     '    } else if (magic == D_ADJACENT_HTML\n'
     '                   /*',
     '    } else if (false\n'
     '                   /*', (TT,)),
    ('sink-script-src', MIXIN_C,
     '    bool converted = magic == R_URL && is_html(self, OS64_HTML_TAG_SCRIPT)\n',
     '    bool converted = false\n', (TT,)),
    ('sink-contextual-fragment', RANGE_C,
     '                               trusted ? argv[0] : given, &options, &markup);',
     '                               trusted ? JS_UNDEFINED : given, &options, &markup);', (TT,)),
    ('sink-dom-parser', MADE_C,
     '    JSValue string = d_trusted_input(ctx, argv[0], D_TRUSTED_HTML, NULL, &trusted);',
     '    JSValue string = (trusted = d_trusted_is(argv[0], D_TRUSTED_HTML), JS_ToString(ctx, argv[0]));', (TT,)),
    ('sink-parse-html-unsafe', MADE_C,
     '    if (!d_trusted_markup(dom, NULL, ctx, D_SINK_OF("Document", "parseHTMLUnsafe", D_SINK_CALL, D_EMPTY_NONE), argc,\n'
     '                          argv, &options, &text))',
     '    if (!d_string(dom, ctx, argv[0], &text) ||\n'
     '        d_html_options(ctx, "parseHTMLUnsafe", "Document", argc, argv, &options) < 0)', (TT,)),
    ('sink-made-document-write', MADE_C,
     '        pieces[made] = JS_ToString(ctx, given);',
     '        pieces[made] = JS_ToString(ctx, argv[made]);', (TT,)),
    ('sink-document-write', WINDOW_C,
     '        ok = d_trusted_string(dom, NULL, ctx, argv[done], D_TRUSTED_HTML, NULL, &parts[done]);',
     '        ok = d_string(dom, ctx, argv[done], &parts[done]);', (SAID,)),
    ('sink-string-timer', TIMER_C,
     '        code = d_trusted_input(ctx, handler, D_TRUSTED_SCRIPT, NULL, &trusted);',
     '        code = d_trusted_input(ctx, handler, D_TRUSTED_HTML, NULL, &trusted);', (TT,)),
    ('sink-import-scripts', WORKER_C,
     '        int parsed = d_url_parse(dom, ctx, each[i].given, &each[i].url);',
     '        int parsed = d_url_parse(dom, ctx, argv[i], &each[i].url);', (TT,)),
    ('sink-worker-constructor', WORKER_C,
     'ok = ok && !JS_IsException(given) && d_string_text(dom, ctx, given, &url, true);',
     'ok = ok && !JS_IsException(given) && d_string_text(dom, ctx, argv[0], &url, true);', (TT,)),
    ('sink-srcdoc', FRAMES_C,
     '        if (magic != F_SRCDOC) return',
     '        if (true) return', (TT,)),
    ('sink-embedded-url', FRAMES_C,
     '    JSValue given = kEmbeddedRows[magic].kind != K_URL ? ',
     '    JSValue given = true ? ', (TT,)),
    ('violation-does-not-bubble', EVENT_C,
     '    event->spve_event = true;\n'
     '    event->bubbles = true;\n',
     '    event->spve_event = true;\n', (TT,)),
    ('violation-cancelable', EVENT_C,
     '    event->bubbles = true;\n'
     '    event->cancelable = false;\n'
     '    event->composed = true;\n',
     '    event->bubbles = true;\n'
     '    event->composed = true;\n', (TT,)),
    ('violation-not-composed', EVENT_C,
     '    event->cancelable = false;\n'
     '    event->composed = true;\n'
     '    JS_FreeValue(ctx, event->detail[0]);',
     '    event->cancelable = false;\n'
     '    JS_FreeValue(ctx, event->detail[0]);', (TT,)),
    ('violation-disposition-by-prefix', EVENT_C,
     '        bool known = word != NULL && length == os64_strlen(word) &&\n',
     '        bool known = word != NULL &&\n', (TT,)),
    ('violation-status-not-short', EVENT_C,
     'kSpveInit[i].field == D_SPVE_STATUS_CODE ? (uint16_t)n : n',
     'n', (TT,)),
    ('violation-position-unsigned', EVENT_C,
     '            : JS_NewInt32(ctx, kSpveInit[i].field == D_SPVE_STATUS_CODE ? (uint16_t)n : n);',
     '            : JS_NewUint32(ctx, kSpveInit[i].field == D_SPVE_STATUS_CODE ? (uint16_t)n : (uint32_t)n);', (TT,)),
    ('violation-any-event', EVENT_C,
     '    if (event == NULL || !event->spve_event) return d_throw_receiver',
     '    if (event == NULL) return d_throw_receiver', (TT,)),
    ('family-every-name-in-a-worker', FAMILIES_C,
     '    return (!d_is_worker(dom) || kFamilyInterfaces[row].workers) &&\n',
     '    return\n', (TT,)),
    ('family-every-member-in-a-worker', FAMILIES_C,
     '        if (!worker || member->workers)\n',
     '        if (worker || member->workers || true)\n', (TT,)),
    # 0072 rewrites the line that asks the host, and has 0071's test of the
    # answer as its context, so the break is there and on that one line.
    ('eval-not-mine-converted', COMPILE_PATCH,
     '+        code = rt->host_code_for_eval(ctx, val, rt->host_code_for_eval_opaque);\n',
     '+        code = rt->host_code_for_eval(ctx, val, rt->host_code_for_eval_opaque); '
     'if (JS_IsUndefined(code)) { code = JS_ToString(ctx, val); }\n', (TT,)),
    ('function-host-not-asked', EVAL_PATCH,
     '+    if (JS_IsObject(v) && ctx->rt->host_code_for_eval) {\n',
     '+    if (0 && ctx->rt->host_code_for_eval) {\n', (TT,)),
]


def pin(manifest_text, rel, patch_bytes):
    """The manifest with the hash of the patch at `rel` made these bytes', as
    written."""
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

print(f'\ntrusted types mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
