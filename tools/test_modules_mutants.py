#!/usr/bin/env python3
"""One deliberate break at a time to slice 3's ES modules — libjs's module
entry, yonder's module map, the script host's ordering and its error
reporting, the module preloads and the relList a loader asks before it
preloads — to the import maps after them, and to import.meta.resolve,
against the harnesses that hold each rule: a mutant is CAUGHT
when one of its harnesses fails, MISSED when they all pass, which means a
test is missing and gets written. A build failure is neither.

Each mutant is applied to the worktree's copy of its file, its harnesses
are run, and the file is put back from the bytes read before the change —
checked byte for byte — whatever happens. Nothing else is touched. Run it
from a clean tree, one run at a time, or through tools/mutants_parallel.py.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/modules-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

RUNTIME_C = 'userland/libjs/runtime/runtime.c'
MODULES_C = 'userland/apps/yonder/modules.c'
SCRIPTS_C = 'userland/apps/yonder/scripts.c'
YONDER_C = 'userland/apps/yonder/yonder.c'
WINDOW_C = 'userland/libdom/window.c'
REPORT_C = 'userland/libdom/report.c'
MIXIN_C = 'userland/libdom/mixin.c'
CLASSIC_C = 'userland/libdom/classic.c'
IMPORTMAP_C = 'userland/apps/yonder/importmap.c'
LIBDOM_MAP_C = 'userland/libdom/importmap.c'
RESOLVE_C = 'userland/libpage/resolve.c'
JS = 'tools/test_js_runtime_host.sh'
SCRIPTS = 'tools/test_yonder_scripts_host.sh'
DOM = 'tools/test_dom_host.sh'
IMPORTMAP = 'tools/test_importmap_host.sh'

# (name, file, old, new, harnesses). Each breaks one rule the slice
# states; none supplies a replacement expectation.
mutants = [
    # 1. libjs's module entry
    ('compile-resolves', RUNTIME_C,
     'JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY | JS_EVAL_FLAG_NO_RESOLVE);',
     'JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);', (JS,)),
    ('meta-is-the-name', RUNTIME_C, 'JS_VALUE_GET_PTR(value), name, url != NULL ? url : name) < 0',
     'JS_VALUE_GET_PTR(value), name, name) < 0', (JS,)),
    ('module-rejection-unhandled', RUNTIME_C, '    struct os64_js_module *module = handled ? NULL : module_of(runtime, promise);',
     '    struct os64_js_module *module = handled ? NULL : module_of(runtime, promise) != NULL ? NULL : NULL;', (JS,)),
    ('module-failure-unreported', RUNTIME_C,
     '        copy_text(module->failure.message, sizeof(module->failure.message), "module evaluation failed");\n    caught(runtime, context, reason);',
     '        copy_text(module->failure.message, sizeof(module->failure.message), "module evaluation failed");\n    (void)context;', (JS,)),
    ('sync-rejection-kept', RUNTIME_C, '        if (place != NULL && *place != NULL && *place != &rejection_removed) {',
     '        if (place != NULL && *place == NULL) {', (JS,)),
    ('state-never-pending', RUNTIME_C, '    default: return OS64_JS_MODULE_PENDING;', '    default: return OS64_JS_MODULE_FULFILLED;', (JS,)),
    ('compile-reports-to-host', RUNTIME_C,
     '            JSValue error = JS_GetException(runtime->context);\n            outcome->status = OS64_JS_EXCEPTION;',
     '            JSValue error = JS_GetException(runtime->context);\n            caught(runtime, runtime->context, error);\n            outcome->status = OS64_JS_EXCEPTION;',
     (JS,)),
    ('destroy-keeps-handles', RUNTIME_C, '    while (runtime->modules != NULL)\n        module_free(runtime, runtime->modules);',
     '    (void)module_free;', (JS,)),
    # 2. yonder's module map
    ('map-finds-nothing', MODULES_C, '        if (os64_streq(m->mods[i].name, name))\n            return (int32_t)i;',
     '        if (os64_streq(m->mods[i].name, name) && false)\n            return (int32_t)i;', (SCRIPTS,)),
    ('graph-ignores-fetching', MODULES_C, '        if (mod->state == MOD_FETCHING || mod->state == MOD_PENDING) {\n            result = YONDER_GRAPH_FETCHING;',
     '        if (mod->state == MOD_PENDING) {\n            result = YONDER_GRAPH_FETCHING;', (SCRIPTS,)),
    ('any-type-is-javascript', MODULES_C, '            typed = os64_dom_javascript_mime(h.value, h.value_len);',
     '            typed = true;', (SCRIPTS,)),
    ('bare-fails-the-graph', MODULES_C,
     '        record(m, from, why, "");\n        return;', '        fail(m, from, why);\n        return;', (SCRIPTS,)),
    ('syntax-error-fails-the-graph', MODULES_C, '        state_set(m, i, MOD_BROKEN);', '        state_set(m, i, MOD_FAILED);', (SCRIPTS,)),
    ('busy-compile-fails', MODULES_C, '        state_set(m, i, MOD_PENDING);\n        return;',
     '        fail(m, i, "busy");\n        return;', (SCRIPTS,)),
    ('classic-import-from-page', MODULES_C,
     '    } else if (of != OS64_DOM_IMPORT_ADDRESS) {', '    } else {', (SCRIPTS,)),
    ('no-handle-not-imported', MODULES_C, '        handle = mod->importer = importer_of(m, entry);',
     '        (void)importer_of;', (SCRIPTS,)),
    ('failed-run-heard-once', MODULES_C,
     '    if (mod->run && os64_js_realm_module_state(m->realm, handle, NULL) != OS64_JS_MODULE_REJECTED)',
     '    if (mod->run)', (SCRIPTS,)),
    ('dynamic-import-not-fetched', MODULES_C, '    if (m->net.run == NULL || !m->net.run(m->net.opaque, &ask, &response)) {',
     '    if (ask.url != NULL) {', (SCRIPTS,)),
    # What a request says is its asker's, and what failed is asked for again.
    ('imports-options-dropped', MODULES_C, '        fetch_start(m, dep, options, from);',
     '        fetch_start(m, dep, (os64_dom_script_options_t){0}, from);', (SCRIPTS,)),
    ('importer-is-no-referrer', MODULES_C, '        fetch_start(m, dep, options, from);',
     '        fetch_start(m, dep, options, ASKER_CLIENT);', (SCRIPTS,)),
    ('answers-policy-dropped', MODULES_C,
     '    (void)way_policy_of_headers(response->headers, response->headers_length, &m->mods[slot].options.policy);\n',
     '', (SCRIPTS,)),
    ('failed-stays-failed', MODULES_C, '    if (mod->state != MOD_FAILED || !mod->again)', '    if (true)', (SCRIPTS,)),
    ('failed-import-stays-failed', MODULES_C,
     '        if (!m->mods[i].again || call.call <= m->mods[i].failed_calls)', '        if (true)', (SCRIPTS,)),
    ('earlier-import-asks-again', MODULES_C,
     '        if (!m->mods[i].again || call.call <= m->mods[i].failed_calls)', '        if (!m->mods[i].again)', (SCRIPTS,)),
    ('muted-import-has-a-base', MODULES_C, '    if (of == OS64_DOM_IMPORT_NONE) {', '    if (false) {', (SCRIPTS,)),
    ('timers-import-names-the-page', MODULES_C, ' || of == OS64_DOM_IMPORT_TIMER ? "" : address);', ' ? "" : address);',
     (SCRIPTS,)),
    ('modules-error-in-the-pages-file', REPORT_C, '            f->filename = f->module;\n', '', (DOM,)),
    ('inline-modules-name-told', REPORT_C, " && !inline_module(name)) {",
     ' && (!inline_module(name) || true)) {', (DOM,)),
    ('other-sites-file-told', REPORT_C, '        if (!script_muted(its, framed)) f->filename = script_address(its, framed);',
     '        f->filename = script_address(its, framed);', (DOM,)),
    ('refused-record-is-the-pages', REPORT_C, ' : says ? D_SCRIPT_TIMER : D_SCRIPT_PAGE;', ' : D_SCRIPT_PAGE;', (DOM,)),
    ('frames-script-by-the-pages-table', REPORT_C, '        its = dom->cluster->members[window];\n', '',
     (SCRIPTS, DOM)),
    ('windows-script-unmarked', REPORT_C, '    int length = dom->script_window == 0\n',
     '    int length = true\n', (SCRIPTS, DOM)),
    ('preload-asks-at-every-look', MODULES_C, '    if (m != NULL && url != NULL && find(m, url) < 0)',
     '    if (m != NULL && url != NULL)', (SCRIPTS,)),
    ('part-loaded-taken-for-whole', MODULES_C, '    if (m->imported)\n        stopped_at(m, m->from);\n',
     '    (void)stopped_at;\n', (SCRIPTS,)),
    ('part-loaded-importer-missed', MODULES_C, '                    more = mod->partial = true;', '                    more = false;',
     (SCRIPTS,)),
    ('refused-reason-freed-early', MODULES_C, '    mod->why = why;\n',
     '    os64_free(mod->words);\n    mod->why = mod->words = copy(why);\n', (SCRIPTS,)),
    ('cap-asked-again', MODULES_C, '    mod->again = false;\n', '    mod->again = true;\n', (SCRIPTS,)),
    ('failed-evaluated-again', RUNTIME_C, '    if (module->run && JS_VALUE_GET_TAG(module->promise) == JS_TAG_OBJECT) {',
     '    if (false) {', (JS,)),
    ('takeover-unwalked', MODULES_C, '        m->taken = true;\n', '', (SCRIPTS,)),
    # 3. the script host's order and wiring
    ('parser-module-not-deferred', SCRIPTS_C,
     'parser && os64_html_attr_ns(script, NULL, "async") == NULL ? MODE_DEFER : MODE_ASYNC',
     'parser ? MODE_ASYNC : MODE_ASYNC', (SCRIPTS,)),
    ('nomodule-runs', SCRIPTS_C, '    if (!s->options.modern || os64_html_attr_ns(script, NULL, "nomodule") == NULL)\n        return false;',
     '    if (true)\n        return false;', (SCRIPTS,)),
    ('answer-progresses-nothing', SCRIPTS_C,
     '        yonder_modules_answered(s->modules, token, response, bytecode);\n        modules_progress(s);',
     '        yonder_modules_answered(s->modules, token, response, bytecode);', (SCRIPTS,)),
    ('step-never-settles', SCRIPTS_C, '    if (yonder_modules_settle(s->modules)) {', '    if (false) {', (SCRIPTS,)),
    ('modules-missing-with-modern', SCRIPTS_C, '    else if (kind == OS64_DOM_SCRIPT_MODULE)\n        yonder_diag_missing',
     '    if (kind == OS64_DOM_SCRIPT_MODULE)\n        yonder_diag_missing', (SCRIPTS,)),
    ('importmap-unrecorded', YONDER_C,
     '    if (g.stream.scripting && kind == OS64_DOM_SCRIPT_IMPORTMAP && !g.stream.modern)',
     '    if (false)', (SCRIPTS,)),
    ('stream-skips-modules', YONDER_C,
     '        (kind != OS64_DOM_SCRIPT_CLASSIC && !g.stream.modern))',
     '        kind != OS64_DOM_SCRIPT_CLASSIC)', (SCRIPTS,)),
    # 4. libdom's two exports
    ('mime-any', WINDOW_C, '    return javascript_type(value + start, essence - start, false);',
     '    return javascript_type(value + start, essence - start, false) || length != (size_t)-1;',
     (SCRIPTS,)),
    ('connected-skips-modules', WINDOW_C,
     'bool runs = os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE;',
     'bool runs = os64_dom_script_kind(script) == OS64_DOM_SCRIPT_CLASSIC;', (SCRIPTS,)),
    ('connected-skips-import-maps', WINDOW_C,
     'bool runs = os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE;',
     'bool runs = os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE &&\n'
     '            os64_dom_script_kind(script) != OS64_DOM_SCRIPT_IMPORTMAP;', (SCRIPTS,)),
    ('type-unreflected', MIXIN_C, '        {"type", R_TYPE, true, D_KIND(D_PROTO_SCRIPT)}, ',
     '        ', (SCRIPTS,)),
    ('script-address-none', REPORT_C, '    return script != D_NO_SCRIPT ? dom->script_names[script].address : NULL;',
     '    return script != D_NO_SCRIPT && name == NULL ? dom->script_names[script].address : NULL;', (SCRIPTS,)),
    # 5. module preloads, and the relList a loader asks before it preloads
    ('preload-unwalked', YONDER_C, '    yonder_scripts_preload(g.stream.scripts);\n', '', (SCRIPTS,)),
    ('preload-any-as', SCRIPTS_C,
     '           (as == NULL || as->value[0] == \'\\0\' || os64_streq_nocase(as->value, "script"));',
     '           (as == NULL || as != NULL);', (SCRIPTS,)),
    ('preload-rel-case-kept', SCRIPTS_C,
     "            same = (start[i] >= 'A' && start[i] <= 'Z' ? start[i] - 'A' + 'a' : start[i]) == token[i];",
     '            same = start[i] == token[i];', (SCRIPTS,)),
    ('rel-list-is-class', MIXIN_C, '    return entry->tokens == D_TOKENS_REL ? "rel" :',
     '    return entry->tokens == D_TOKENS_REL ? "class" :',
     (DOM,)),
    ('rel-supports-ungated', MIXIN_C, '        if (k == 1 && !dom->options.modern) continue;',
     '        if (k == 1 && dom == NULL) continue;', (DOM,)),
    ('rel-supports-case-kept', MIXIN_C,
     "               (token[n] >= 'A' && token[n] <= 'Z' ? token[n] - 'A' + 'a' : token[n]) == kinds[k][n])",
     '               token[n] == kinds[k][n])', (DOM,)),
    ('class-supports-answers', MIXIN_C,
     '                ? JS_ThrowTypeError(ctx, "DOMTokenList has no supported tokens")',
     '                ? JS_NewBool(ctx, false)', (DOM,)),
    ('supports-judges-token', MIXIN_C,
     '        ok = magic == T_CONTAINS || magic == T_SUPPORTS ? d_string(dom, ctx, argv[converted], &given[converted])',
     '        ok = magic == T_CONTAINS ? d_string(dom, ctx, argv[converted], &given[converted])', (DOM,)),
    # 6. import maps (MODERN_WEB.md § Import maps, as built): the map's
    # rules, the parse's JSON and errors, and the host's registration. The import map
    # host needs the WPT checkout: run with WPT_DIR set where it is not
    # .vendor/wpt.
    ('rules-ascending', IMPORTMAP_C, '        int order = order_n(list->rules[mid].key, key, n);',
     '        int order = -order_n(list->rules[mid].key, key, n);', (IMPORTMAP,)),
    # The scopes' order has no mutant: a scope is only ever looked up, so
    # any one order the lookup shares is the same map.
    ('first-duplicate-kept', IMPORTMAP_C, '        ok = rule_put(map, list, normalized, valid ? address : NULL, true);',
     '        ok = rule_put(map, list, normalized, valid ? address : NULL, false);', (IMPORTMAP,)),
    ('key-as-written', IMPORTMAP_C, '    char *normalized = url_like(key, base, &too_long);',
     '    char *normalized = NULL;\n    too_long = false;', (IMPORTMAP,)),
    ('slash-key-any-address', IMPORTMAP_C,
     '    bool valid = address != NULL && (!ends_with_slash(key) || ends_with_slash(address));',
     '    bool valid = address != NULL && (!ends_with_slash(key) || ends_with_slash(address) || true);', (IMPORTMAP,)),
    ('scope-prefix-as-written', IMPORTMAP_C, '        char *prefix = url_parse(scope, base);',
     '        char *prefix = copy(scope);', (IMPORTMAP,)),
    ('merge-new-wins', IMPORTMAP_C,
     '        if (!rule_put(map, into, incoming->rules[i].key, incoming->rules[i].url, false))',
     '        if (!rule_put(map, into, incoming->rules[i].key, incoming->rules[i].url, true))', (IMPORTMAP,)),
    ('merge-scopes-ignore-records', IMPORTMAP_C,
     '            if (scope != NULL)\n                drop_deciders(&scope->rules, record);',
     '            if (scope != NULL && false)\n                drop_deciders(&scope->rules, record);', (IMPORTMAP,)),
    ('merge-imports-ignore-records', IMPORTMAP_C,
     '        drop_extensions(&incoming->imports, window->records[r].specifier);', '        (void)drop_extensions;',
     (IMPORTMAP,)),
    ('merge-extensions-only-exact', IMPORTMAP_C,
     '    while (at > 0 && starts_with(list->rules[at - 1].key, specifier))',
     '    while (false && at > 0 && starts_with(list->rules[at - 1].key, specifier))', (IMPORTMAP,)),
    ('merge-deciders-exact-only', IMPORTMAP_C,
     '    for (size_t n = len - 1; record->prefixable && n > 0; n--)',
     '    for (size_t n = len - 1; record->prefixable && n > 0 && false; n--)', (IMPORTMAP,)),
    ('merge-keeps-dropped', IMPORTMAP_C, '        if (list->rules[i].dropped) {', '        if (false) {', (IMPORTMAP,)),
    # The merge's "specifier as a URL is null or special" has no mutant: a
    # prefix rule matches only a bare specifier or a special URL, so one
    # kept over a non-special record can change no resolution.
    ('prefix-on-any-url', IMPORTMAP_C, '    bool prefixes = as_url == NULL || special(as_url);',
     '    bool prefixes = as_url == NULL || special(as_url) || true;', (IMPORTMAP,)),
    ('prefixes-never-match', IMPORTMAP_C, '        if (n != len && (!prefixes || normalized[n - 1] != \'/\'))',
     '        if (n != len && (!prefixes || normalized[n - 1] != \'/\' || true))', (IMPORTMAP,)),
    ('backtrack-allowed', IMPORTMAP_C, '        if (!starts_with(joined, rule->url)) {',
     '        if (false) {', (IMPORTMAP,)),
    ('null-rule-falls-back', IMPORTMAP_C,
     '        if (rule->url == NULL)\n            return MATCH_BLOCKED;\n        if (n == len)',
     '        if (rule->url == NULL)\n            continue;\n        if (n == len)', (IMPORTMAP,)),
    ('scope-exact-only', IMPORTMAP_C,
     '            if (n != len && serialized[n - 1] != \'/\')\n                continue;\n            const Scope *scope',
     '            if (n != len)\n                continue;\n            const Scope *scope', (IMPORTMAP,)),
    ('resolution-unrecorded', IMPORTMAP_C,
     '        record_add(window, serialized, normalized, !url || special(as_url));', '        (void)record_add;',
     (IMPORTMAP,)),
    ('scopes-unread', IMPORTMAP_C,
     '            if (scope != NULL)\n                match = imports_match(&scope->rules',
     '            if (scope != NULL && false)\n                match = imports_match(&scope->rules', (IMPORTMAP,)),
    ('map-never-marked-started', SCRIPTS_C,
     '    (void)os64_dom_script_start(s->dom, script);\n    it = &s->items[index];\n    char base[OS64_DOM_URL_MAX];',
     '    it = &s->items[index];\n    char base[OS64_DOM_URL_MAX];', (SCRIPTS,)),
    ('parse-reads-inherited', LIBDOM_MAP_C, '    int found = JS_GetOwnProperty(ctx, &desc, object, atom);',
     '    JSValue inherited = JS_GetProperty(ctx, object, atom);\n'
     '    int found = JS_IsUndefined(inherited) ? 0 : 1;\n'
     '    desc = (JSPropertyDescriptor){0, inherited, JS_UNDEFINED, JS_UNDEFINED};', (DOM,)),
    ('parse-array-is-a-map', LIBDOM_MAP_C, '    return JS_IsObject(value) && JS_IsArray(ctx, value) == 0;',
     '    return JS_IsObject(value) && (ctx != NULL || ctx == NULL);', (DOM,)),
    ('parse-scopes-unchecked', LIBDOM_MAP_C,
     '    if (result == 0 && has_scopes) result = each_entry(ctx, scopes, scope_is_map, NULL);',
     '    if (result == 0 && has_scopes && false) result = each_entry(ctx, scopes, scope_is_map, NULL);', (DOM,)),
    ('parse-integrity-unchecked', LIBDOM_MAP_C,
     '    if (result == 0 && has_integrity && !is_map(ctx, integrity)) {',
     '    if (result == 0 && has_integrity && false) {', (DOM,)),
    ('parse-any-value-a-string', LIBDOM_MAP_C, '    if (JS_IsString(value)) {', '    if (!JS_IsUndefined(value)) {', (DOM,)),
    ('parse-refusal-kept', LIBDOM_MAP_C, '    if (kept) return 0;\n    JS_ThrowRangeError',
     '    if (kept || !kept) return 0;\n    JS_ThrowRangeError', (DOM,)),
    ('supports-no-importmap', LIBDOM_MAP_C,
     '(os64_streq(type, "classic") || os64_streq(type, "module") || os64_streq(type, "importmap"));',
     '(os64_streq(type, "classic") || os64_streq(type, "module"));', (DOM,)),
    ('importmap-kind-none', WINDOW_C,
     '        if (type_named(value, length, "importmap")) return OS64_DOM_SCRIPT_IMPORTMAP;\n', '', (SCRIPTS,)),
    ('script-type-trimmed-first', WINDOW_C,
     '        if (type_named(value, length, "module")) return OS64_DOM_SCRIPT_MODULE;\n'
     '        if (type_named(value, length, "importmap")) return OS64_DOM_SCRIPT_IMPORTMAP;\n'
     '        while (length != 0 && ascii_space((unsigned char)*value)) { value++; length--; }\n'
     '        while (length != 0 && ascii_space((unsigned char)value[length - 1])) length--;\n',
     '        while (length != 0 && ascii_space((unsigned char)*value)) { value++; length--; }\n'
     '        while (length != 0 && ascii_space((unsigned char)value[length - 1])) length--;\n'
     '        if (type_named(value, length, "module")) return OS64_DOM_SCRIPT_MODULE;\n'
     '        if (type_named(value, length, "importmap")) return OS64_DOM_SCRIPT_IMPORTMAP;\n', (DOM,)),
    ('parser-map-never-stops', SCRIPTS_C,
     '        s->blocking = (int32_t)(map - s->items);\n        return YONDER_STOP_BLOCK;',
     '        return YONDER_STOP_RESUME;', (SCRIPTS,)),
    ('map-never-merged', SCRIPTS_C, '    if (!yonder_modules_import_map(s->modules, walk.parsed)) {',
     '    yonder_import_map_free(walk.parsed);\n    if (false) {', (SCRIPTS,)),
    ('map-base-the-documents-url', SCRIPTS_C,
     '    else if (!os64_page_base_in(s->doc, fallback_base(s), base, sizeof(base)) || (it->base = keep(base)) == NULL)',
     '    else if ((void)base, (it->base = keep(s->url)) == NULL)', (SCRIPTS,)),
    ('connected-after-the-parse', YONDER_C,
     '            if (yonder_scripts_connected_pending(host))\n                return true;', '', (SCRIPTS,)),
    ('resolution-past-the-map', MODULES_C,
     '        (void)yonder_import_map_resolve(m->imports, m->mods[m->from].base, specifier, &url);',
     '        (void)yonder_import_map_resolve(NULL, m->mods[m->from].base, specifier, &url);', (SCRIPTS,)),
    ('classic-import-past-the-map', MODULES_C,
     '    (void)yonder_import_map_resolve(m->imports, address, specifier, &url);',
     '    (void)yonder_import_map_resolve(NULL, address, specifier, &url);', (SCRIPTS,)),
    ('inline-meta-the-documents', MODULES_C, '    compile(m, i, text, length, m->mods[i].base);',
     '    compile(m, i, text, length, m->mods[i].name);', (SCRIPTS,)),
    ('unmapped-says-no-map', MODULES_C, '                      : m->mapped ? "the import', '                      : false ? "the import',
     (SCRIPTS,)),
    # 7. a data: module at any length: it carries its source in its address
    # (os64_page_resolve_in_alloc), spelled as a short one is, and every
    # buffer it passes through is its own length.
    ('data-held-to-the-cap', RESOLVE_C, '    bool data = n >= OS64_URL_REF_MAX && (clean[0] | 0x20)',
     '    bool data = false && n >= OS64_URL_REF_MAX && (clean[0] | 0x20)', (IMPORTMAP, SCRIPTS)),
    ('data-scheme-as-written', RESOLVE_C, '        os64_memcpy(out, "data", 4);\n', '', (IMPORTMAP,)),
    ('too-long-is-bare', IMPORTMAP_C, '    Match match = too_long ? MATCH_FAILED : MATCH_NONE;',
     '    Match match = MATCH_NONE;', (IMPORTMAP,)),
    ('rethrow-name-cut', MODULES_C, "        for (const char *p = target; *p != '\\0'; p++) {",
     "        for (const char *p = target; *p != '\\0' && at + 4 < 2 * 8192 + 16; p++) {", (SCRIPTS,)),
    ('static-import-url-kept', MODULES_C, '    os64_free(url);\n    if (!depend(m, from, dep))',
     '    if (!depend(m, from, dep))', (SCRIPTS,)),
    # import.meta.resolve: the function, its words, and the census of import.meta
    ('meta-resolve-by-its-url', RUNTIME_C, ': JS_NewString(context, name);\n    JSValue resolve',
     ': JS_NewString(context, url);\n    JSValue resolve', (JS,)),
    ('meta-resolve-in-the-callers-realm', RUNTIME_C, 'JS_NewCFunctionDataOwnRealm(context, meta_resolve,',
     'JS_NewCFunctionData(context, meta_resolve,', (SCRIPTS,)),
    ('meta-resolve-nameless', RUNTIME_C, 'JS_NewString(context, "resolve"), JS_PROP_CONFIGURABLE',
     'JS_NewString(context, ""), JS_PROP_CONFIGURABLE', (JS,)),
    ('meta-resolve-nul-ends-it', RUNTIME_C, "        if (text[i] == '\\0') {", "        if (text[i] == '\\0') break;\n        if (false) {", (JS,)),
    ('meta-resolve-nul-leads', IMPORTMAP_C, "(unsigned char)*input <= 0x20 || nul_at(input)))\n        input +=",
     "(unsigned char)*input <= 0x20))\n        input +=", (SCRIPTS,)),
    ('meta-resolve-nul-trails', IMPORTMAP_C, ' || (end > 1 && nul_at(input + end - 2))))', '))', (SCRIPTS,)),
    ('meta-resolve-nul-inside-dropped', IMPORTMAP_C, '            os64_memcpy(out + at, "%00", 3);\n            at += 3;\n', '', (SCRIPTS,)),
    ('meta-resolve-surrogate-kept', RUNTIME_C, '(uint8_t)text[i + 1] >= 0xA0', '(uint8_t)text[i + 1] >= 0xC0', (JS,)),
    ('meta-resolve-hangul-lost', RUNTIME_C, '(uint8_t)text[i + 1] >= 0xA0', '(uint8_t)text[i + 1] >= 0x80', (JS,)),
    ('meta-resolve-host-words-lost', RUNTIME_C, '    else if (why != NULL) whole_throw(context, "%s", why);\n', '', (JS,)),
    ('meta-resolve-no-map', MODULES_C, 'yonder_import_map_resolve_by(m->imports, m->mods[i].base,',
     'yonder_import_map_resolve_by(NULL, m->mods[i].base,', (SCRIPTS,)),
    ('meta-resolve-by-its-name', MODULES_C, 'yonder_import_map_resolve_by(m->imports, m->mods[i].base,',
     'yonder_import_map_resolve_by(m->imports, base,', (SCRIPTS,)),
    ('meta-resolve-null-is-backtracking', MODULES_C, 'block.null ? OS64_JS_WORDS_META_NULL', 'false ? OS64_JS_WORDS_META_NULL',
     (SCRIPTS,)),
    ('meta-resolve-base-unsaid', MODULES_C, ': relative ? OS64_JS_WORDS_META_BASE', ': false ? OS64_JS_WORDS_META_BASE', (SCRIPTS,)),
    ('meta-resolve-blocker-unnamed', IMPORTMAP_C, '(yonder_specifier_block_t){copy(normalized), by->key,',
     '(yonder_specifier_block_t){copy(normalized), normalized,', (SCRIPTS,)),
    ('meta-layout-under-the-old-abi', 'userland/libjs/include/os64/js.h', '"os64-js/10;', '"os64-js/9;', (JS,)),
    ('meta-unmarked', RUNTIME_C, '    if (defined >= 0) JS_SetMemberMissHeard(meta, true);\n', '', (SCRIPTS,)),
    ('meta-unnamed', CLASSIC_C, '    return none ? &kImportMeta : NULL;', '    return NULL;', (SCRIPTS,)),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harnesses in mutants:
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
            for harness in harnesses:
                try:
                    result = subprocess.run(['bash', str(root / harness)], cwd=root, stdout=out, stderr=out,
                                            timeout=900)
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

print(f'\nmodules mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
