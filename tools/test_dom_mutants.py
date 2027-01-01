#!/usr/bin/env python3
"""Compile contract mutants against retained fully sanitized host objects.

Each mutant is a copy of one libdom (or libpage) source with one rule broken,
compiled and linked against the DOM host suite's own sanitized objects and
run in the probe its set names; the worktree is never mutated. A mutant
counts only when it compiles and the host assertions or sanitizers fail; a
timeout or a signal alone is not a catch.

Run it through tools/mutants_parallel.py (test_dom_mutants.py:N, and --only
for a review round's few). Each worker's copy builds the objects once, with
SUITE under DOM_HOST_KEEP=1 in its own TMPDIR, and every mutant that worker
runs links against them. A path to objects kept by an earlier run may be
given instead. Without --only, a set flag picks the set; with --only, a name
is looked for in every set.

THE SETS, each with the probe it runs in: the D5 contracts (`base`, the
host's --mutants mode); D6 binding ownership (`reclaim`); D7a events, timers
and asks (`events`); F2 cluster ownership (`realms`); and the loop's
every-turn checks, their lists and the image check's quiet key (`turn`,
against the --canvas probe, test_dom_turn_checks.inc); and the Fullscreen
API's rules (`fullscreen`, against the --fullscreen probe,
test_dom_fullscreen.inc); and Media Source Extensions' rules (`mse`, against
the --mse probe, test_dom_mse.inc, MSE_DOM.md); and posting between windows
and a port moving (`messages`, against the --frame-message probe,
test_dom_frame_message.inc and test_dom_port_transfer.inc, IFRAME.md
§ postMessage); and a document a script made taking open(), write() and
close() (`made`, against the --made-write probe, test_dom_made_write.inc,
implementation.c § THE WRITER); and what a frame's window is born with
(`birth`, against the --frame-birth-cases probe, test_dom_frame_birth.inc,
IFRAME.md F.19); and the members the classic-methods cases read (`methods`,
against the --classic-methods probe, test_dom_cases.inc); and a style
sheet's rules (`sheets`, against the --sheet-rules probe,
test_dom_sheet_rules.inc, SHEET_RULES.md § 5); and the name-only interfaces,
SVG's tags and the census that names them (`names`, against the --name-only
probe, test_dom_name_only.inc and the member-miss cases, LIBDOM.md § The
name-only interfaces); and the members other browsers have (`members`,
against the --members probe, test_dom_members.inc, MEMBERS.md); and the
window's view and its computed style (`view`, against the --scroll probe,
test_dom_view.inc); and document.all with the named properties, deletion
and definition every collection shares (`collections`, against the
--document-all probe, test_dom_all.inc, LIBDOM.md § Objects and
collections); and the SVG measuring members with SVGRect and SVGPoint
(`measure`, against the --canvas probe, test_dom_svg_measure.inc).
"""
import argparse
import os
import pathlib
import shlex
import subprocess
import tempfile
import resource

parser=argparse.ArgumentParser()
parser.add_argument('objects',type=pathlib.Path,nargs='?',help='objects a DOM_HOST_KEEP=1 run kept (default: build them, once per TMPDIR)')
parser.add_argument('--logs',type=pathlib.Path,default=pathlib.Path('/tmp/dom-d5a-mutants'))
parser.add_argument('--reclaim',action='store_true',help='run D6 binding ownership mutants')
parser.add_argument('--events',action='store_true',help='run D7a event, timer and ask mutants')
parser.add_argument('--realms',action='store_true',help='run F2 cluster ownership mutants')
parser.add_argument('--turn',action='store_true',help="run the every-turn checks' list and quiet-key mutants")
parser.add_argument('--fullscreen',action='store_true',help="run the Fullscreen API's mutants")
parser.add_argument('--mse',action='store_true',help="run Media Source Extensions' mutants")
parser.add_argument('--messages',action='store_true',help="run the mutants of posting between windows")
parser.add_argument('--made',action='store_true',help="run the mutants of a made document's open, write and close")
parser.add_argument('--birth',action='store_true',help="run the mutants of what a frame's window is born with")
parser.add_argument('--methods',action='store_true',help="run the mutants the classic-methods cases catch")
parser.add_argument('--sheets',action='store_true',help="run the mutants of a style sheet's rules")
parser.add_argument('--names',action='store_true',help="run the mutants of the name-only interfaces and their census")
parser.add_argument('--members',action='store_true',help="run the mutants of the members other browsers have")
parser.add_argument('--view',action='store_true',help="run the mutants of the window's view and its computed style")
parser.add_argument('--collections',action='store_true',help="run the mutants of document.all and the collections' named properties")
parser.add_argument('--measure',action='store_true',help="run the mutants of the SVG measuring members, SVGRect and SVGPoint")
parser.add_argument('--only',default='',help='run only the mutants whose names hold this text, from every set')
parser.add_argument('--probe',default='',help='select an existing host probe, e.g. --probe=--clone')
args=parser.parse_args()
root=pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True,exist_ok=True)

# The suite whose objects the mutants link against, and the patience its
# build is given. A probe's run is held to PROBE_SECONDS by `timeout`.
SUITE='bash tools/test_dom_host.sh --core'
SUITE_TIMEOUT=2400
PROBE_SECONDS='45'
PROBES={'base':'--mutants','reclaim':'--reclaim','events':'--events','realms':'--realms','turn':'--canvas','fullscreen':'--fullscreen','mse':'--mse','messages':'--frame-message','made':'--made-write','birth':'--frame-birth-cases','methods':'--classic-methods','sheets':'--sheet-rules','names':'--name-only','members':'--members','scroll':'--scroll','jobs':'--browser-jobs','view':'--scroll','collections':'--document-all','measure':'--canvas'}

# Each mutation breaks a separately specified visible rule; it does not supply
# replacement expectations derived from the library's implementation.
mutants = [
    ('clone-state-routing', 'base', 'node', 'os64_page_node_clone(dom->state, node, deep != 0, &status)', 'os64_html_clone(dom->document, node, deep != 0, &status)'),
    ('character-data-state-routing', 'base', 'content', 'os64_page_node_set_text(d_owner(dom, node)->state, (os64_html_node_t *)node, string.data, string.length)', 'os64_html_set_text(d_owner(dom, node)->document, (os64_html_node_t *)node, string.data, string.length)'),
    ('clone-checked-dirty', 'base', 'page-state', 'fresh->on_dirty = old != NULL && old->on_dirty;', 'fresh->on_dirty = false;'),
    ('clone-clean-textarea', 'base', 'page-state', 'fresh->text_clean = textarea && !dirty;', 'fresh->text_clean = false;'),
    ('clone-template-descendants', 'base', 'page-state', 'if (source->template_contents != NULL && target->template_contents != NULL &&', 'if (false && source->template_contents != NULL && target->template_contents != NULL &&'),
    ('comment-parent-notification', 'base', 'page-state', 'tree_plan_textarea(&reserve, node->parent);\n    uint64_t version = p_version(state->doc);', 'tree_plan_textarea(&reserve, node->kind == OS64_HTML_COMMENT ? NULL : node->parent);\n    uint64_t version = p_version(state->doc);'),
    ('character-data-null', 'base', 'content', 'if (JS_IsNull(value) ||', 'if ((JS_IsNull(value) && property != D_DATA) ||'),
    ('generic-element-control-property', 'base', 'node', 'return D_KIND(D_PROTO_INPUT);', 'return D_KIND(D_PROTO_INPUT) | D_KIND(D_PROTO_ELEMENT);'),
    ('text-element-property', 'base', 'node', 'return D_PROTO_CHARACTER_DATA;', 'return D_PROTO_ELEMENT;'),
    ('wrapper-identity', 'base', 'node', 'if (entry != NULL) return JS_DupValue(ctx, entry->value);', 'if (entry != NULL && false) return JS_DupValue(ctx, entry->value);'),
    ('closed-callback', 'base', 'core', 'if (d_closed(dom)) return "DOM binding is closed";', 'if (dom == NULL) return "DOM binding is closed";'),
    ('binding-quota', 'base', 'core', 'if (total > dom->options.max_bytes - dom->bytes ||', 'if ((false && total > dom->options.max_bytes - dom->bytes) ||'),
    ('html-quota-name', 'base', 'core', 'else if (status <= OS64_HTML_TOO_LARGE && status >= OS64_HTML_WORK_EXHAUSTED)', 'else if (false && status <= OS64_HTML_TOO_LARGE && status >= OS64_HTML_WORK_EXHAUSTED)'),
    ('state-quota-name', 'base', 'core', 'status == -OS64_PAGE_REASON_NO_MEMORY ? "QuotaExceededError" : "TypeError"', 'status == -OS64_PAGE_REASON_NO_MEMORY ? "TypeError" : "TypeError"'),
    ('same-child-collection', 'base', 'collection', 'if (query != NULL) return JS_DupValue(ctx, query->entry->value);', 'if (query != NULL && false) return JS_DupValue(ctx, query->entry->value);'),
    ('live-query-version', 'base', 'collection', 'if (query->version == version) return true;', 'if (query->version != 0) return true;'),
    ('elements-only', 'base', 'collection', 'if (query->elements && node->kind != OS64_HTML_ELEMENT) return false;', 'if (false && query->elements && node->kind != OS64_HTML_ELEMENT) return false;'),
    ('html-query-case', 'base', 'collection', 'node->ns == OS64_HTML_NS_HTML ? query->folded : query->name', 'node->ns == OS64_HTML_NS_HTML ? query->name : query->name'),
    ('numeric-enumeration', 'base', 'collection', 'desc->flags = JS_PROP_CONFIGURABLE | (numeric ? JS_PROP_ENUMERABLE : 0);', 'desc->flags = JS_PROP_CONFIGURABLE;'),
    ('nul-conversion', 'base', 'content', 'if (c == 0) {', 'if (c == 0 && false) {'),
    ('surrogate-conversion', 'base', 'content', '} else if (c == 0xed && i + 2 < length &&', '} else if (c == 0xee && i + 2 < length &&'),
    ('attribute-state-routing', 'base', 'attr', 'os64_page_node_set_attr(d_owner(dom, node)->state, node, name, value, length, remove)', '(remove ? os64_html_remove_attr(d_owner(dom, node)->document, (os64_html_node_t *)node, name) : os64_html_set_attr(d_owner(dom, node)->document, (os64_html_node_t *)node, name, value, length))'),
    ('structural-state-routing', 'base', 'node', 'int64_t status = os64_page_node_insert(dom->state, parent, node, before);', 'int64_t status = os64_html_insert(dom->document, parent, node, before);'),
    ('registry-drain', 'base', 'core', 'dom->retained = 0;', 'dom->retained += 0;'),
    ('fragment-scripting-mode', 'base', 'content', 'string.length, d_scripting(dom, node), &status);', 'string.length, true, &status);'),
    ('numeric-readonly-hook', 'base', 'collection', 'return JS_DefineProperty(ctx, query->dom->index_guard->value, atom,\n                                  value,', 'return JS_DefineProperty(ctx, object, atom,\n                                  value,'),
    ('undefined-nullable-content', 'base', 'content', '(JS_IsUndefined(value) && (property == D_NODE_VALUE || property == D_TEXT_CONTENT))', '(false && JS_IsUndefined(value) && (property == D_NODE_VALUE || property == D_TEXT_CONTENT))'),
    ('attribute-name-equals', 'base', 'content', " || *at == '='", ''),
    ('error-prototype-setter', 'base', 'core', 'JS_DefinePropertyValueStr(ctx, error, "name", text, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE)', 'JS_SetPropertyStr(ctx, error, "name", text)'),
    ('selector-scope', 'base', 'collection', 'garb_selector_matches_in(list, i, element, scope)) return true;', 'garb_selector_matches_in(list, i, element, ((void)scope, NULL))) return true;'),
    ('selector-pseudo-elements', 'base', 'collection', 'if (garb_selector_pseudo(list, i) == GARB_PSEUDO_NONE &&', 'if (true &&'),
    ('static-list-length', 'base', 'collection', 'JS_NewUint32(ctx, found), 0) < 0) {', 'JS_NewUint32(ctx, 0), 0) < 0) {'),
    ('class-query-every-class', 'base', 'collection', 'if (attr == NULL || !d_has_token(attr->value, at, (size_t)(end - at), fold)) return false;', 'if (attr == NULL || ((void)fold, false)) return false;'),
    ('closest-walks-up', 'base', 'collection', 'for (const os64_html_node_t *at = element; at != NULL && at->kind == OS64_HTML_ELEMENT; at = at->parent)', 'for (const os64_html_node_t *at = element; at != NULL && at->kind == OS64_HTML_ELEMENT; at = NULL)'),
    ('before-skips-its-nodes', 'base', 'mixin', 'while (magic == D_BEFORE && previous != NULL && among(previous, args, count)) previous = previous->prev;', '(void)0;'),
    ('replacement-judged-before-it-moves', 'base', 'mixin', 'if (verdict < 0) { d_html_error(ctx, verdict); return -1; }', '(void)verdict;'),
    ('adjacent-text-is-text', 'base', 'mixin', 'os64_html_node_t *node = os64_html_create_text(dom->document, text->data, text->length, &status);\n    if (node == NULL) return d_html_error(ctx, status);', 'os64_html_node_t *node = os64_html_create_text(dom->document, text->data, 0, &status);\n    if (node == NULL) return d_html_error(ctx, status);'),
    ('replace-with-in-place', 'base', 'mixin', 'placed = self->parent == parent ? d_tree_change', 'placed = false ? d_tree_change'),
    ('adjacent-html-born-started', 'base', 'mixin', 'int placed = !run && d_script_mark_tree(dom, fragment, true) < 0', 'int placed = false'),
    ('contains-walks-up', 'base', 'mixin', 'while (other != NULL && other != self) other = other->parent;', 'if (other != NULL && other != self) other = other->parent;'),
    ('toggle-attribute-force', 'base', 'mixin', '} else if (present && force != 1) {', '} else if (present) {'),
    ('tokens-once', 'base', 'mixin', 'if (!seen) (*out)[(*count)++]', 'if (true) (*out)[(*count)++]'),
    ('tokens-no-empty-attribute', 'base', 'mixin', 'result = changed && !(attr == NULL && n == 0) ?', 'result = changed ?'),
    ('dataset-camel-case', 'base', 'mixin', "out[used++] = (char)(at[1] - ('a' - 'A')); at++;", 'out[used++] = *at;'),
    ('tabindex-focusable', 'base', 'mixin', 'return JS_NewInt32(ctx, focusable(self) ? 0 : -1);', 'return JS_NewInt32(ctx, ((void)focusable, -1));'),
    ('impl-same-object', 'base', 'implementation', 'if (entry->implementation != NULL) return JS_DupValue(ctx, entry->implementation->value);', 'if (false) return JS_DupValue(ctx, entry->implementation->value);'),
    ('impl-title-only-when-given', 'base', 'implementation', 'bool titled = argc > 0 && !JS_IsUndefined(argv[0]);', 'bool titled = argc > 0;'),
    ('impl-doctype-name-rule', 'base', 'implementation', "if (c == '\\0' || c == '>' || c == ' '", "if (c == '\\0' || c == ' '"),
    ('impl-owner-record-read', 'base', 'implementation', 'return os64_html_node_document(node);', 'return node->kind == OS64_HTML_DOCUMENT ? node : window_document(dom);'),
    ('impl-adoption-document', 'base', 'implementation', 'int64_t status = os64_page_node_adopt(dom->state, (os64_html_node_t *)document, (os64_html_node_t *)node);', 'int64_t status = OS64_HTML_OK;'),
    ('impl-made-in-records', 'base', 'implementation', 'if (os64_html_node_document(node) != document)', 'if (false && os64_html_node_document(node) != document)'),
    ('impl-scripting-per-document', 'base', 'implementation', 'return dom->options.scripting && !d_sandboxed(dom, WAY_SANDBOX_SCRIPTS) && d_window_document(dom, node);', 'return ((void)node, dom->options.scripting && !d_sandboxed(dom, WAY_SANDBOX_SCRIPTS));'),
    ('impl-xml-keeps-case', 'base', 'node', 'if (type == D_DOCUMENT_HTML) d_fold(string.data);', 'd_fold(string.data);'),
    ('impl-control-type-default', 'base', 'node', 'return JS_NewString(ctx, keywords == kInput ? "text" : "submit");', 'return JS_NewString(ctx, "submit");'),
    # A standalone binding's document origin is worked out at creation and
    # copied at every read (url.c d_document_origin), never parsed there; with
    # no memory to work it out the binding is refused (core.c allocate_binding).
    ('address-origin-memory-ignored', 'base', 'core', '    if (!d_address_origin(selected.url, &dom->address_origin)) {', '    if ((d_address_origin(selected.url, &dom->address_origin), false)) {'),
    ('document-origin-parsed-per-read', 'base', 'url','*out = dom->binding_origin != NULL ? *dom->binding_origin : dom->address_origin;', 'if (dom->binding_origin != NULL) *out = *dom->binding_origin; else d_address_origin(dom->url, out);'),
    ('impl-reflected-window-only', 'base', 'event', 'return d_window_document(dom, node) ? 1 : -1;', 'return ((void)dom, 1);'),
    ('impl-windowless-handler-compile', 'base', 'event', '!d_window_document(dom, entry->node))\n        return JS_NULL;', 'false)\n        return JS_NULL;'),
    ('impl-windowless-script-marked', 'base', 'window', '        if (!passed && d_script_mark(owner, script) == 1 && refused)', '        if (!passed && refused && d_script_mark(owner, script) == 1)'),
    ('impl-windowless-link', 'base', 'window', 'if (d_window_document(dom, node) && (html_element(node, OS64_HTML_TAG_A) || d_connected(node)))',
     'if (html_element(node, OS64_HTML_TAG_A) || d_connected(node))'),
    ('area-out-of-the-page-followed', 'base', 'window', '(html_element(node, OS64_HTML_TAG_A) || d_connected(node))', 'true'),
    ('impl-windowless-submit', 'base', 'window', 'if (!d_window_document(dom, form) || !d_connected(form)) return 1;', 'if (!d_connected(form)) return 1;'),
    ('impl-windowless-notify', 'base', 'window', 'if (dom->options.activate != NULL && d_window_document(dom, node))', 'if (dom->options.activate != NULL)'),
    ('impl-windowless-location', 'base', 'window', '    if (windowless(dom, self))\n        return magic & D_SET', '    if (((void)self, false))\n        return magic & D_SET'),
    ('impl-windowless-cookie', 'base', 'classic', 'if (!d_window_document(dom, node)) return set ? JS_UNDEFINED : JS_NewString(ctx, "");', '(void)0;'),
    ('impl-connected-any-document', 'base', 'window', 'return tree_root(node)->kind == OS64_HTML_DOCUMENT;', 'return ((void)node, false);'),
    ('impl-form-lookup-own-tree', 'base', 'collection', 'if (root->kind != OS64_HTML_DOCUMENT) root = query->owner;', 'root = query->owner;'),
    ('impl-checked-every-input', 'base', 'page-state', 'if (on == NULL || !node_kind(state, node, &element, &input) || element != OS64_PAGE_EL_INPUT)', 'if (on == NULL || !node_kind(state, node, &element, &input) || element != OS64_PAGE_EL_INPUT ||\n        (input != OS64_PAGE_INPUT_CHECKBOX && input != OS64_PAGE_INPUT_RADIO))'),
    ('attr-same-object', 'base', 'attr', 'DAttr *rec = record_of(dom, element, a->name);\n    if (rec == NULL) {', 'DAttr *rec = NULL;\n    if (rec == NULL) {'),
    ('attr-value-live', 'base', 'attr', 'if (element != NULL) return JS_NewString(ctx, os64_html_attr(element, rec->name)->value);', 'if (element != NULL) return JS_NewString(ctx, "");'),
    ('attr-written-through', 'base', 'attr', '    if (element != NULL) {\n        int64_t status = d_set_attr(', '    if (false) {\n        int64_t status = d_set_attr('),
    ('attr-detached-own-value', 'base', 'attr', '    rec->value = text->data;\n    rec->length = text->length;\n    text->data = NULL;', '    (void)0;'),
    ('attr-detached-at-door', 'base', 'attr', 'if (rec != NULL) detach(dom, rec, kept, kept_length);', 'd_free(dom, kept);'),
    ('attr-last-value-kept', 'base', 'attr', 'if (rec != NULL) detach(dom, rec, kept, kept_length);', 'if (rec != NULL) { d_free(dom, kept); detach(dom, rec, NULL, 0); }'),
    ('attr-removal-refused-whole', 'base', 'attr', 'if (a != NULL && kept == NULL) return OS64_HTML_NO_MEMORY;', '(void)0;'),
    ('attr-detached-document', 'base', 'attr', 'rec->document = document;\n    rec->entry->target = NULL;', 'rec->document = ((void)document, NULL);\n    rec->entry->target = NULL;'),
    ('attr-in-use', 'base', 'attr', 'if (at != NULL && at != element)\n        return d_error(ctx, "InUseAttributeError"', 'if (false)\n        return d_error(ctx, "InUseAttributeError"'),
    ('attr-own-element-answers-itself', 'base', 'attr', 'if (at == element) return JS_DupValue(ctx, value);', 'if (at == element) return JS_NULL;'),
    ('attr-replaced-detached', 'base', 'attr', 'if (gone != NULL) detach(dom, gone, kept, kept_length);', 'd_free(dom, kept);'),
    ('attr-namespace-kept-or-refused', 'base', 'attr', 'if (old != os64_html_attr(element, rec->name) || (old == NULL && rec->ns != NULL))', 'if (false)'),
    ('attr-handler-slot', 'base', 'attr', 'if (d_handler_attribute_set(dom, ctx, element, rec->name) < 0) {', 'if (false) {'),
    ('attr-remove-node-own-only', 'base', 'attr', 'if (rec->entry->target != element) return d_error(ctx, "NotFoundError"', 'if (rec->entry->target == NULL) return d_error(ctx, "NotFoundError"'),
    ('attr-create-folds', 'base', 'attr', 'else if (d_document_type(dom, document) == D_DOCUMENT_HTML) d_fold(name.data);', 'else (void)0;'),
    ('attr-prefix-only-in-namespace', 'base', 'attr', "const char *colon = ns != NULL ? os64_strchr(name, ':') : NULL;", "const char *colon = ((void)ns, os64_strchr(name, ':'));"),
    ('attr-names-unenumerable', 'base', 'attr', '.flags = JS_PROP_CONFIGURABLE | (numeric ? JS_PROP_ENUMERABLE : 0),', '.flags = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE,'),
    ('attr-uppercase-unlisted', 'base', 'attr', 'for (size_t i = 0; folds(element) && i < length; i++)', 'for (size_t i = 0; false && i < length; i++)'),
    ('attr-cursor-checked', 'base', 'attr', '    return c->element == element && c->head == element->attrs &&', '    return c->element == element; return c->head == element->attrs &&'),
    ('attr-names-behind-prototype', 'base', 'attr', '    int shown = visible(dom, ctx, object, atom);\n    *found =', '    int shown = 1;\n    *found ='),
    ('attr-looked-up-again', 'base', 'attr', '    int shown = visible(dom, ctx, object, atom);\n    *found = shown > 0 ? listed(dom, element, text, length) : NULL;', '    *found = listed(dom, element, text, length);\n    int shown = visible(dom, ctx, object, atom);\n    if (shown <= 0) *found = NULL;'),
    ('attr-own-property-hides-name', 'base', 'attr', '    if (own != 0) return own < 0 ? -1 : 0;', '    (void)own;'),
    ('attr-index-read-only', 'base', 'attr', 'return JS_DefineProperty(ctx, refused ? entry->dom->index_guard->value : object, atom,', 'return JS_DefineProperty(ctx, object, atom,'),
    ('attr-shadow-whole', 'base', 'attr', '        {"parentNode", A_NO_NODE, false}, {"parentElement", A_NO_NODE, false},', '        {"parentElement", A_NO_NODE, false},'),
    ('attr-an-event-target', 'base', 'attr', 'if (d_event_target(dom, ctx, attr, dom->attr_class, NULL) < 0) return -1;', '(void)0;'),
    ('attr-backstop-told', 'base', 'attr', 'if (dom->options.broken != NULL) dom->options.broken(dom->options.host_opaque, kBroken);', '(void)kBroken;'),
    ('attr-node-names-attr', 'base', 'node', '    if (node == NULL && d_is_attr(dom, value)) {', '    if (false) {'),
    ('attr-tree-arguments', 'base', 'node', 'if (d_is_attr(dom, argv[0]) || (needed == 2 && d_is_attr(dom, argv[1]))) {', 'if (false) {'),
    ('attr-door-remove-attribute', 'base', 'node', 'int64_t status = d_set_attr(dom, node, name.data, value.data, value.length, magic == D_REMOVE_ATTR);', 'int64_t status = os64_page_node_set_attr(dom->state, node, name.data, value.data, value.length, magic == D_REMOVE_ATTR);'),
    ('attr-convert-refused', 'base', 'mixin', '        if (args[i].attr) {\n            d_error(ctx, "HierarchyRequestError"', '        if (false) {\n            d_error(ctx, "HierarchyRequestError"'),
    ('attr-contained-by-none', 'base', 'mixin', 'if (argc < 1 || JS_IsNull(argv[0]) || d_is_attr(dom, argv[0])) return JS_FALSE;', 'if (argc < 1 || JS_IsNull(argv[0])) return JS_FALSE;'),
    ('wrapper-hold', 'reclaim', 'node', 'os64_html_hold(dom->document, node);', '(void)node;'),
    ('wrapper-release', 'reclaim', 'core', 'os64_html_release(dom->document, entry->node);', '(void)entry->node;'),
    ('query-root-hold', 'reclaim', 'collection', 'os64_html_hold(dom->document, root);', '(void)root;'),
    ('query-root-release', 'reclaim', 'collection', 'os64_html_release(dom->document, query->root);', '(void)query->root;'),
    ('query-answer-hold', 'reclaim', 'collection', 'os64_html_hold(query->dom->document, at);', '(void)at;'),
    ('query-answer-release', 'reclaim', 'collection', 'os64_html_release(query->dom->document, old[i]);', '(void)old[i];'),
    ('empty-content-consumption', 'reclaim', 'page-state', 'return node != NULL ? os64_html_insert(state->doc, (os64_html_node_t *)parent,\n            (os64_html_node_t *)node, NULL) : OS64_HTML_OK;', 'return OS64_HTML_OK;'),
    ('capture-top-down', 'events', 'event', 'for (size_t i = count; result == 0 && i > 1; i--)\n        result = invoke_target(d, path[i - 1], PHASE_CAPTURING, true);', 'for (size_t i = 2; result == 0 && i <= count; i++)\n        result = invoke_target(d, path[i - 1], PHASE_CAPTURING, true);'),
    ('target-capture-first', 'events', 'event', 'if (result == 0) result = invoke_target(d, path[0], PHASE_AT_TARGET, true);\n    if (result == 0) result = invoke_target(d, path[0], PHASE_AT_TARGET, false);', 'if (result == 0) result = invoke_target(d, path[0], PHASE_AT_TARGET, false);\n    if (result == 0) result = invoke_target(d, path[0], PHASE_AT_TARGET, true);'),
    ('bubbles-flag', 'events', 'event', 'result == 0 && event->bubbles && i < count', 'result == 0 && i < count'),
    ('window-in-path', 'events', 'event', 'bool to_window = node == NULL || (top == document_node(dom) && kind != D_EVENT_LOAD);', 'bool to_window = node == NULL || (top == NULL && kind != D_EVENT_LOAD);'),
    ('once-removed', 'events', 'event', 'if (listener->once) remove_listener(dom, entry, listener);', '(void)0;'),
    ('list-cut-at-reach', 'events', 'event', 'bool final = listener == last;', 'bool final = false;'),
    ('stop-immediate', 'events', 'event', 'if (event->stop_now) break;', '(void)0;'),
    ('stop-propagation', 'events', 'event', 'if (entry == NULL || event->stop) return 0;', 'if (entry == NULL) return 0;'),
    ('handler-false-cancels', 'events', 'event', 'if (state != NULL) cancel(state);', '(void)state;'),
    ('listener-false-ignored', 'events', 'event', 'if (listener->handler != D_LISTENER && JS_VALUE_GET_TAG(result) == JS_TAG_BOOL &&', 'if (JS_VALUE_GET_TAG(result) == JS_TAG_BOOL &&'),
    ('uncancelable', 'events', 'event', '    if (event->cancelable) event->canceled = true;', '    event->canceled = true;'),
    ('return-value-false', 'events', 'event', 'if (magic == E_RETURN_VALUE && !flag) cancel(event);', 'if (magic == E_RETURN_VALUE && flag) cancel(event);'),
    ('checkpoint-per-listener', 'events', 'event', 'os64_js_checkpoint(dom->runtime, OS64_JS_ABI_ID, &point);', 'os64_memset(&point, 0, sizeof(point));'),
    ('throwing-listener-next', 'events', 'event', 'if (!sticky(call.status)) {', 'if (call.status == OS64_JS_OK) {'),
    ('nested-error-reported', 'events', 'event', 'if (!d_exception_catchable(d->ctx)) {\n                        result = -1;', 'if (true) {\n                        result = -1;'),
    ('listener-dedupe', 'events', 'event', 'os64_strcmp(listener->type, type.data) == 0) found = listener;', 'os64_strcmp(listener->type, type.data) == 0 && magic == M_REMOVE) found = listener;'),
    ('document-scope', 'events', 'event', 'd_wrap(dom, ctx, document_node(dom)),\n        form != NULL', 'JS_NewObject(ctx),\n        form != NULL'),
    ('form-scope', 'events', 'event', 'form != NULL ? d_wrap(dom, ctx, form) : JS_NewObject(ctx),', 'form != NULL && false ? d_wrap(dom, ctx, form) : JS_NewObject(ctx),'),
    ('attribute-change-seen', 'events', 'event', '    if (text == NULL ? slot->seen == NULL : slot->seen != NULL && os64_strcmp(text, slot->seen) == 0)\n        return 0;', '    if (slot->handler != D_SLOT_EMPTY || text == NULL) return 0;'),
    ('failed-handler-absent', 'events', 'event', 'if (slot->handler == D_SLOT_UNCOMPILED && slot_compile(dom, ctx, entry, slot) < 0)', 'if ((slot->handler == D_SLOT_UNCOMPILED || slot->handler == D_SLOT_ERROR) && slot_compile(dom, ctx, entry, slot) < 0)'),
    ('body-reflects-window', 'events', 'event', 'return kind == D_EVENT_LOAD || kind == D_EVENT_FOCUS || kind == D_EVENT_BLUR;', 'return kind < 0;'),
    ('load-reads-document', 'events', 'event', 'node == NULL && d_event_kind(ev->type) == D_EVENT_LOAD};', 'false};'),
    ('parser-attribute-first', 'events', 'event', 'return slot_for(dom, ctx, entry, kind, entry != dom->window) != NULL ? 0 : -1;', 'return slot_for(dom, ctx, entry, kind, false) != NULL ? 0 : -1;'),
    ('window-attribute-before-a-listener', 'events', 'event', '        for (int kind = 0; entry == dom->window && kind < HANDLER_KINDS; kind++)', '        for (int kind = 0; entry == dom->window && kind < 0; kind++)'),
    ('window-late-attribute-last', 'events', 'event', 'return slot_for(dom, ctx, entry, kind, entry != dom->window) != NULL ? 0 : -1;', 'return slot_for(dom, ctx, entry, kind, true) != NULL ? 0 : -1;'),
    ('ancestor-attribute-wrapped', 'events', 'event', 'if (entry == NULL && element_has_handler(at, kind)) {', 'if (entry == NULL && element_has_handler(at, kind) && false) {'),
    ('silent-without-listeners', 'events', 'event', '    if (!os64_dom_listens(dom, ev->type)) return OS64_JS_OK;\n', '\n'),
    ('attribute-count-version', 'events', 'event', 'if (dom->attribute_scanned && dom->attribute_version == version) return dom->attribute_mask;', 'if (dom->attribute_scanned) return dom->attribute_mask;'),
    ('report-folded', 'events', 'event', '    if (outcome->status == OS64_JS_OK && dom->report.status != OS64_JS_OK) {\n        *outcome = dom->report;', '    if (false) {\n        *outcome = dom->report;'),
    ('listener-drain', 'events', 'event', '            set_callback(dom, listener, JS_UNDEFINED);', '            listener->callback = JS_UNDEFINED;'),
    ('timer-order', 'events', 'timer', '((*link)->due == timer->due && (*link)->id < timer->id)', '((*link)->due == timer->due && (*link)->id > timer->id)'),
    ('timer-negative-zero', 'events', 'timer', '    if (delay < 0) delay = 0;\n', '\n'),
    ('timer-cap', 'events', 'timer', 'if (dom->timer_count >= OS64_DOM_TIMERS_MAX', 'if (dom->timer_count > OS64_DOM_TIMERS_MAX'),
    ('timer-arguments', 'events', 'timer', 'timer->argc = extra;', 'timer->argc = 0;'),
    ('timer-clear', 'events', 'timer', 'if (timer != NULL) timer_free(dom, timer);', 'if (timer != NULL && false) timer_free(dom, timer);'),
    ('timer-drain', 'events', 'timer', '    for (DTimer *timer = dom->timers; timer != NULL; timer = timer->next)\n        release_values(dom, timer);', '    (void)0;'),
    ('navigation-last-wins', 'events', 'window', '    /* The last ask of a task wins, as the last location= does in a browser. */', '    if (dom->navigation.kind != OS64_DOM_NAVIGATE_NONE && kind != OS64_DOM_NAVIGATE_NONE) return;'),
    ('navigation-resolved', 'events', 'window', '    return os64_url_absolute(&base, reference, out, cap);', '    return os64_strcopy(out, cap, reference) < cap;'),
    ('hash-fragment', 'events', 'window', 'return set ? ask_url(dom, ctx, OS64_DOM_NAVIGATE_URL, value, true) : location_part(dom, ctx, magic);', 'return set ? ask_url(dom, ctx, OS64_DOM_NAVIGATE_URL, value, false) : location_part(dom, ctx, magic);'),
    ('checkbox-put-back', 'events', 'window', '        if (result == 0) {\n            int64_t status = os64_page_node_set_checked(dom->state, node, was);', '        if (false) {\n            int64_t status = os64_page_node_set_checked(dom->state, node, was);'),
    ('submit-event', 'events', 'window', 'return submit(dom, ctx, form, node, true);', 'return submit(dom, ctx, form, node, false);'),
    ('write-no-insertion-point-throws', 'events', 'window', '        if (host_write(window, text, length) == OS64_HTML_BAD_ARGUMENT)\n            return d_error(ctx, "InvalidStateError", WRITE_ENDED);', '        if (host_write(window, text, length) == OS64_HTML_BAD_ARGUMENT && false)\n            return d_error(ctx, "InvalidStateError", WRITE_ENDED);'),
    ('write-refusal-is-the-pages', 'events', 'window', '        if (host_write(window, text, length) == OS64_HTML_BAD_ARGUMENT)\n            return d_error(ctx, "InvalidStateError", WRITE_ENDED);', '        if (host_write(window, text, length) < 0)\n            return d_error(ctx, "InvalidStateError", WRITE_ENDED);'),
    ('write-joins-every-argument', 'events', 'window', '    for (; done < argc && ok; done++) {', '    for (; done < argc && done < 1 && ok; done++) {'),
    ('writeln-newline', 'events', 'window', "        if (line) text[at++] = '\\n';", '        (void)line;'),
    ('write-budget-before-host', 'events', 'window', '    if (ok && text == NULL) {\n        d_error(ctx, "QuotaExceededError", "document.write quota exceeded");\n        ok = false;\n    }', '    if (ok && text == NULL) return JS_UNDEFINED;'),
    ('open-asks-the-host', 'events', 'window', '        if (host_write(dom, "", 0) == OS64_HTML_BAD_ARGUMENT)\n            return d_error(ctx, "InvalidStateError", WRITE_ENDED);', '        (void)host_write;'),
    ('no-host-no-insertion-point', 'events', 'window', ': OS64_HTML_BAD_ARGUMENT;\n}', ': OS64_HTML_OK;\n}'),
    ('module-not-classic', 'events', 'window', 'if (i == 6) return OS64_DOM_SCRIPT_MODULE;', 'if (i == 6) return OS64_DOM_SCRIPT_CLASSIC;'),
    ('connected-once', 'events', 'window', 'if (!html_element(script, OS64_HTML_TAG_SCRIPT) || script_marked(script) ||', 'if (!html_element(script, OS64_HTML_TAG_SCRIPT) ||'),
    ('innerhtml-born-started', 'events', 'content', 'if (fragment != NULL && d_script_mark_tree(dom, fragment, true) < 0) status = OS64_HTML_NO_MEMORY;\n        else if', 'if (false) status = OS64_HTML_NO_MEMORY;\n        else if'),
    ('clone-carries-started', 'events', 'node', 'if (copy != NULL && d_script_copy_marks(dom, node, copy) >= 0 &&', 'if (copy != NULL &&'),
    ('script-attribute-slot', 'events', 'node', '} else if (d_handler_attribute_set(dom, ctx, node, name.data) < 0) {', '} else if (false) {'),
    ('script-mixins-connect', 'events', 'node', '    int ran = status >= 0 ? d_connected_run(dom, connects, found) : 0;', '    int ran = 0;'),
    ('round9-intersection-root-owner', 'realms', 'intersection', '    dom = d_owner(dom, o->root);\n    if (!d_window_document(dom, o->root)) return NULL;', '    if (!d_window_document(dom, o->root)) return NULL;'),
    ('round9-intersection-provider', 'realms', 'intersection', 'owner->intersections_provider != NULL &&\n            owner->intersections_provider(owner->intersections_opaque, s->batch + groups[i].at, count, &cost)', 'dom->intersections_provider != NULL &&\n            dom->intersections_provider(dom->intersections_opaque, s->batch + groups[i].at, count, &cost)'),
    ('round9-intersection-viewport', 'realms', 'intersection', 'if (owner->view.read != NULL) owner->view.read(owner->view.opaque, &view);', 'if (dom->view.read != NULL) dom->view.read(dom->view.opaque, &view);'),
    ('round9-intersection-target-document', 'realms', 'intersection', 'if (d_window_document(owner, t->node))\n                    s->batch[n++]', 'if (true)\n                    s->batch[n++]'),
    ('round9-intersection-source-provider', 'realms', 'intersection', 'if (s->observed == 0) return false;\n    s->undone = true;', 'if (s->observed == 0 || dom->intersections_provider == NULL) return false;\n    s->undone = true;'),
    ('round9-intersection-retry', 'realms', 'intersection', '(s->observed != 0 && s->undone) || s->owed != 0', 's->owed != 0'),
    ('round8-view-owner', 'realms', 'mixin', '    dom = owner->dom;\n    os64_js_outcome_t access;', '    os64_js_outcome_t access;'),
    ('round8-view-context', 'realms', 'mixin', '    os64_js_outcome_t access;\n    ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);\n    if (ctx == NULL) return JS_EXCEPTION;', '    (void)0;'),
    ('round8-sheet-document', 'realms', 'adopted', 'd_node_document(dom, root) != d_more_peek(sheet)->constructed->document', 'd_node_document(dom, root) != dom->document->document'),
    ('round8-sheet-array-owner', 'realms', 'adopted', '    dom = owner->dom;\n    os64_js_outcome_t access;', '    os64_js_outcome_t access;'),
    ('round8-sheet-copy-owner', 'realms', 'adopted', '    dom = entry->dom;\n    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;', '    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;'),
    ('round8-sheet-adoption-scan', 'realms', 'adopted', 'size_t members = dom->cluster != NULL ? dom->cluster->count : 1;', 'size_t members = 1;'),
    ('round8-sheet-array-touch', 'realms', 'adopted', 'os64_html_touch(owner->document, (os64_html_node_t *)root)', 'os64_html_touch(dom->document, (os64_html_node_t *)root)'),
    ('round8-resize-partition', 'realms', 'resize', 'os64_dom_t *owner = dom->cluster != NULL ? dom->cluster->members[i] : dom;', 'os64_dom_t *owner = dom;'),
    ('round8-resize-source-provider', 'realms', 'resize', 'if (out == NULL || s == NULL) return false;', 'if (out == NULL || s == NULL || dom->resizes_provider == NULL) return false;'),
    ('round7-report-owner', 'realms', 'validity', 'static int report(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)\n{\n    dom = d_owner(dom, node);', 'static int report(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)\n{'),
    ('round7-selection-owner', 'realms', 'selection', '    dom = d_owner(dom, node);\n    uint32_t now_start, now_end;', '    uint32_t now_start, now_end;'),
    ('round7-resize-owner', 'realms', 'resize', '    dom = o->dom;\n    struct DResizes *s = dom->resizes;', '    struct DResizes *s = dom->resizes;'),
    ('round7-intersection-owner', 'realms', 'intersection', '    dom = o->dom;\n    switch (magic) {', '    switch (magic) {'),
    ('round7-performance-owner', 'realms', 'performance', '    dom = d_callback(ctx, &o->anchor, OS64_JS_ABI_ID);\n    if (dom == NULL) return JS_EXCEPTION;', '    (void)0;'),
    ('round6-pointer-owner', 'realms', 'pointer', '    dom = d_owner(dom, node);\n    DPointer *p = &dom->pointer;', '    DPointer *p = &dom->pointer;'),
    ('round6-attr-clone-owner', 'realms', 'attr', 'static JSValue attr_clone(os64_dom_t *dom, JSContext *ctx, DAttr *rec, const os64_html_node_t *document)\n{\n    dom = d_owner(dom, document);', 'static JSValue attr_clone(os64_dom_t *dom, JSContext *ctx, DAttr *rec, const os64_html_node_t *document)\n{'),
    ('round6-attr-context', 'realms', 'attr', 'static DAttr *attr_make(os64_dom_t *dom, JSContext *ctx, const char *name, const char *ns)\n{\n    os64_js_outcome_t access;\n    ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);\n    if (ctx == NULL) return NULL;', 'static DAttr *attr_make(os64_dom_t *dom, JSContext *ctx, const char *name, const char *ns)\n{'),
    ('round6-attr-factory-owner', 'realms', 'attr', '    dom = d_owner(dom, document);\n    if (argc < (magic == M_CREATE ? 1 : 2))', '    if (argc < (magic == M_CREATE ? 1 : 2))'),
    ('round6-attr-view-owner', 'realms', 'attr', '    dom = d_creation_owner(dom, element);\n    DAttr *rec = record_for(dom, element, a);', '    DAttr *rec = record_for(dom, element, a);'),
    ('round6-map-owner', 'realms', 'attr', '    dom = owner->dom;\n    os64_js_outcome_t access;', '    os64_js_outcome_t access;'),
    ('round6-attr-child-list', 'realms', 'attr', 'static JSValue empty_child_nodes(os64_dom_t *dom, JSContext *ctx, DAttr *rec)\n{\n    dom = rec->entry->dom;', 'static JSValue empty_child_nodes(os64_dom_t *dom, JSContext *ctx, DAttr *rec)\n{'),
    ('round5-scroll-owner', 'realms', 'view', '    dom = d_owner(dom, element);\n', ''),
    ('round5-activation-after-owner', 'realms', 'window', '                       const DActivation *saved)\n{\n    dom = d_owner(dom, node);', '                       const DActivation *saved)\n{'),
    ('round5-submit-after-owner', 'realms', 'window', '    dom = d_owner(dom, form);\n    if (valid > 0 && result > 0', '    if (valid > 0 && result > 0'),
    ('round5-submit-after-connected', 'realms', 'window', 'valid > 0 && result > 0 && d_window_document(dom, form) && d_connected(form)', 'valid > 0 && result > 0 && d_window_document(dom, form)'),
    ('round5-notify-owner', 'realms', 'window', 'static void notify(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_activation_t what)\n{\n    dom = d_owner(dom, node);', 'static void notify(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_activation_t what)\n{'),
    ('round5-replacement-current-target', 'realms', 'webanimation', 'd_in_window_tree(d_owner(a->dom, wa_target(a)), wa_target(a)) && wa_data(a) != NULL &&', 'd_in_window_tree(a->dom, wa_target(a)) && wa_data(a) != NULL &&'),
    ('round5-replacement-order', 'realms', 'webanimation', 'heads[i]->serial < heads[first]->serial', 'heads[i]->serial > heads[first]->serial'),
    ('round5-replacement-cluster', 'realms', 'webanimation', 'size_t n = 0, members = animation_heads(dom, heads);\n    for (DWaAnimation *a; (a = animation_next(heads, members)) != NULL;) n += wa_replaceable(a);', 'size_t n = 0, members = 1; heads[0] = dom->wa_first;\n    for (DWaAnimation *a; (a = animation_next(heads, members)) != NULL;) n += wa_replaceable(a);'),
    ('round4-gradient-registry', 'realms', 'canvas', 'os64_dom_t *owner = dom->cluster ? dom->cluster->members[i] : dom;', 'os64_dom_t *owner = dom;'),
    ('round4-click-guard', 'realms', 'window', 'os64_dom_t *guard = d_creation_owner(dom, node);', 'os64_dom_t *guard = dom;'),
    ('round4-submit-guard', 'realms', 'window', 'os64_dom_t *guard = d_creation_owner(dom, form);', 'os64_dom_t *guard = dom;'),
    ('round4-host-submit-guard', 'realms', 'event', 'os64_dom_t *guard = submitting ? d_creation_owner(dom, node) : dom;', 'os64_dom_t *guard = dom;'),
    ('round4-host-validation-guard', 'realms', 'validity', 'os64_dom_t *guard = d_creation_owner(dom, form);', 'os64_dom_t *guard = dom;'),
    ('round4-event-receiver', 'realms', 'event', '    if (entry != NULL) dom = entry->node ? d_owner(dom, entry->node) : entry->dom;\n    if (magic == M_DISPATCH) {', '    if (magic == M_DISPATCH) {'),
    ('round4-window-registration', 'realms', 'event', 'for (int kind = 0; entry == dom->window && kind < HANDLER_KINDS; kind++)', 'for (int kind = 0; entry == registration->window && kind < HANDLER_KINDS; kind++)'),
    ('round4-window-compilation', 'realms', 'event', '    ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);\n    if (!ctx) return JS_EXCEPTION;\n    if (slot_refresh', '    if (entry->node) ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);\n    if (!ctx) return JS_EXCEPTION;\n    if (slot_refresh'),
    ('round3-base-uri-owner', 'realms', 'mixin', 'JSValue d_base_uri(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *self)\n{\n    dom = d_owner(dom, self);', 'JSValue d_base_uri(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *self)\n{'),
    ('round3-rendered-owner', 'realms', 'webanimation', 'static int target_rendered(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *target)\n{\n    dom = d_owner(dom, target);', 'static int target_rendered(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *target)\n{'),
    ('round3-handler-receiver', 'realms', 'event', '    dom = entry->node != NULL ? d_owner(dom, entry->node) : entry->dom;', '    (void)entry->dom;'),
    ('round3-handler-attribute', 'realms', 'event', 'int d_handler_attribute_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,\n                            const char *name)\n{\n    dom = d_owner(dom, node);', 'int d_handler_attribute_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,\n                            const char *name)\n{'),
    ('round2-onerror-target-window', 'realms', 'event', 'entry == entry->dom->window && state != NULL &&', 'entry == dom->window && state != NULL &&'),
    ('round2-animation-local-query', 'realms', 'webanimation', 'size_t members = animation_heads(dom, heads);', 'size_t members = 1; heads[0] = dom->wa_first;'),
    ('round2-animation-document-filter', 'realms', 'webanimation', 'return d_connected(target) && os64_html_node_document(target) == root;', 'return d_connected(target);'),
    ('round2-animation-composite-order', 'realms', 'webanimation', 'heads[i]->serial < heads[first]->serial', 'heads[i]->serial > heads[first]->serial'),
    ('review-options-length-owner', 'realms', 'options', '    dom = d_owner(dom, select);\n    uint32_t count = option_count(select);\n    while (count > wanted)', '    uint32_t count = option_count(select);\n    while (count > wanted)'),
    ('review-options-index-owner', 'realms', 'options', '    dom = d_owner(dom, select);\n    uint32_t count = option_count(select);\n    if (index >= count)', '    uint32_t count = option_count(select);\n    if (index >= count)'),
    ('review-class-query-owner', 'realms', 'collection', 'has_classes(d_owner(query->dom, query->root), node, query->named)', 'has_classes(query->dom, node, query->named)'),
    ('review-started-script-identity', 'realms', 'window', 'static bool script_marked(os64_dom_t *dom, const os64_html_node_t *node)\n{\n    dom = d_creation_owner(dom, node);', 'static bool script_marked(os64_dom_t *dom, const os64_html_node_t *node)\n{'),
    ('review-callback-realm', 'realms', 'event', 'if (!dom->cluster || !JS_IsFunction(ctx, callback)) return dom;', 'if (dom || !JS_IsFunction(ctx, callback)) return dom;'),
    ('realm-from-current-document', 'realms', 'node', 'uint8_t slot = os64_html_node_creation_realm(node);', 'uint8_t slot = os64_html_node_creation_realm(os64_html_node_document(node));'),
    ('receiver-uses-method-owner', 'realms', 'geometry', '    dom = d_owner(dom, element);', '    (void)element;'),
    ('binding-local-wrapper-cache', 'realms', 'node', 'DValue **table = dom->cluster ? dom->cluster->buckets : dom->buckets;\n    for (DValue *entry', 'DValue **table = dom->buckets;\n    for (DValue *entry'),
    ('release-to-caller-ledger', 'realms', 'core', '    dom = block->owner;', '    (void)block->owner;'),
    ('destination-custom-definition', 'realms', 'custom', 'if (recorded || element->ce == OS64_HTML_CE_CUSTOM) return recorded;', 'if (!dom->cluster && (recorded || element->ce == OS64_HTML_CE_CUSTOM)) return recorded;'),
    ('child-timer-primary-task', 'realms', 'timer', 'os64_js_realm_call(dom->realm, OS64_JS_ABI_ID, held,', 'os64_js_call(dom->runtime, OS64_JS_ABI_ID, held,'),
    ('child-report-primary-task', 'realms', 'report', 'os64_js_realm_call(dom->realm, OS64_JS_ABI_ID, dom->report_fire->value,', 'os64_js_call(dom->runtime, OS64_JS_ABI_ID, dom->report_fire->value,'),
    ('aggregate-dom-cap-ignored', 'realms', 'core', '(dom->cluster && total > dom->cluster->limits.dom_bytes - dom->cluster->bytes)', '(false && dom->cluster && total > dom->cluster->limits.dom_bytes - dom->cluster->bytes)'),
    ('turn-image-unlisted', 'turn', 'node', '        dom->images[dom->nimages++] = entry;\n', '        (void)0;\n'),
    ('turn-image-room-unmade', 'turn', 'node', '        !d_turn_list_room(dom, &dom->images, dom->nimages, &dom->images_cap, dom->nimages + 1)) {', '        false) {'),
    ('turn-image-made-unmoved', 'turn', 'node', '        d_images_moved(dom);\n    }\n    return JS_DupValue(ctx, entry->value);', '    }\n    return JS_DupValue(ctx, entry->value);'),
    ('turn-source-change-unmoved', 'turn', 'canvas_image', '    if(!same)d_image_decodes_changed(e);\n    d_images_moved(dom);\n}', '    if(!same)d_image_decodes_changed(e);\n}'),
    # An insertion's change that stops handing its adopted nodes to the
    # adopting steps: the turn's image list is not marked and no kept decode
    # is adopted; a catch by a check of either counts.
    ('turn-insertion-across-documents-unmoved', 'turn', 'custom', '        if (c->adopted_from != NULL) d_documents_adopted(dom, n, c->adopted_from, document);\n', '        (void)document;\n'),
    # The adopting steps themselves, without the doors: the turn rule alone.
    ('turn-documents-moved-unmarked', 'turn', 'node', '    d_images_moved(dom);\n    if (was != NULL && was != dom) d_images_moved(was);', '    if (was != NULL && was != dom) d_images_moved(was);'),
    ('turn-picture-source-change-unmoved', 'turn', 'canvas_image', '        if(moved)d_images_moved(dom);\n', '        (void)moved;\n'),
    ('turn-adoption-unmoved', 'turn', 'implementation', '    if (from != document) d_documents_adopted(dom, node, from, document);', '    (void)from;'),
    ('turn-key-ignores-answers', 'turn', 'canvas_image', 'uint64_t key=(answers^(serial*0x9E3779B97F4A7C15ull))*0xBF58476D1CE4E5B9ull;', 'uint64_t key=(1^(serial*0x9E3779B97F4A7C15ull))*0xBF58476D1CE4E5B9ull;'),
    ('turn-key-ignores-serial', 'turn', 'canvas_image', 'uint64_t key=(answers^(serial*0x9E3779B97F4A7C15ull))*0xBF58476D1CE4E5B9ull;', 'uint64_t key=(answers^(0*serial*0x9E3779B97F4A7C15ull))*0xBF58476D1CE4E5B9ull;'),
    ('turn-quiet-after-a-find', 'turn', 'canvas_image', '    if(owed||stop)return owed;', '    if(owed||stop){dom->image_quiet=quiet;return owed;}'),
    ('turn-quiet-unchecked', 'turn', 'canvas_image', '    if(quiet && quiet==dom->image_quiet)return false;', '    (void)0;'),
    ('turn-images-oldest-first', 'turn', 'canvas_image', 'owed=image_owed(dom,storage->images[k-1],node,failed,consume,&stop);', 'owed=image_owed(dom,storage->images[storage->nimages-k],node,failed,consume,&stop);'),
    ('turn-image-visits-uncounted', 'turn', 'canvas_image', '        dom->checks_visited+=visited;\n        if(owed||stop)return owed;', '        if(owed||stop)return owed;'),
    ('turn-canvas-untouched-by-a-method', 'turn', 'canvas', '    JSValue result = body(ctx, dom, e, argc, argv, magic);\n    d_canvas_touch(e);', '    JSValue result = body(ctx, dom, e, argc, argv, magic);'),
    ('turn-canvas-untouched-by-a-new-size', 'turn', 'canvas', '        e->more->canvas_reset_pending = true;\n        d_canvas_touch(e);', '        e->more->canvas_reset_pending = true;'),
    ('turn-canvas-never-leaves', 'turn', 'canvas', '            if (tell) {\n                storage->canvases[kept++] = e;', '            if (true) {\n                storage->canvases[kept++] = e;'),
    ('turn-canvas-away-stays-listed', 'turn', 'canvas', '    if(!d_in_window_tree(dom,e->node)){*tell=false;*away=true;return true;}', '    if(!d_in_window_tree(dom,e->node))return true;'),
    ('turn-canvas-never-back', 'turn', 'canvas', 'for (size_t i = 0; i < c->nadded && n != NULL; i++, n = n->next) canvases_back(dom, n);', 'if (0) canvases_back(dom, n);'),
    ('turn-canvas-back-from-a-detached-tree', 'turn', 'canvas', '*canvases_away(dom) != 0 && d_in_window_tree(dom, c->target)) {', '*canvases_away(dom) != 0) {'),
    ('turn-canvas-room-unmade', 'turn', 'canvas', '    if (supported && !d_turn_list_room(storage, &storage->canvases, storage->ncanvases, &storage->canvases_cap,\n                                       storage->contexts + 1))', '    if (false)'),
    ('turn-canvas-visits-uncounted', 'turn', 'canvas', '    dom->checks_visited+=visited;\n    d_provider_leave(dom);', '    (void)visited;\n    d_provider_leave(dom);'),
    ('turn-sweep-unlisted', 'turn', 'event', '                storage->sweeps[storage->nsweeps++] = entry;', '                (void)0;'),
    ('turn-sweep-flag-kept', 'turn', 'event', '        member->sweeps[i]->sweep_owed = false;', '        (void)0;'),
    ('fs-without-activation', 'fullscreen', 'fullscreen', '    } else if (!host && (f->provider.consume_activation == NULL ||', '    } else if (!host && false && (f->provider.consume_activation == NULL ||'),
    ('fs-host-needs-activation', 'fullscreen', 'fullscreen', '    } else if (!host && (f->provider.consume_activation == NULL ||', '    } else if ((host || !host) && (f->provider.consume_activation == NULL ||'),
    ('fs-host-skips-the-kind', 'fullscreen', 'fullscreen', '    else if (!may_be_fullscreen(owner, node))\n        refusal', '    else if (!host && !may_be_fullscreen(owner, node))\n        refusal'),
    ('fs-host-skips-the-change-under-way', 'fullscreen', 'fullscreen', '    else if (f->pending != NULL || f->leaving)\n        refusal', '    else if (!host && (f->pending != NULL || f->leaving))\n        refusal'),
    ('fs-allowed-without-provider', 'fullscreen', 'fullscreen', 'owner->fullscreen->has_provider && may_be_fullscreen(owner, element)', 'may_be_fullscreen(owner, element)'),
    ('fs-allowed-any-element', 'fullscreen', 'fullscreen', 'owner->fullscreen->has_provider && may_be_fullscreen(owner, element)', 'owner->fullscreen->has_provider'),
    ('fs-second-request-while-entering', 'fullscreen', 'fullscreen', '    else if (f->pending != NULL || f->leaving)', '    else if (f->leaving)'),
    ('fs-same-element-asks-again', 'fullscreen', 'fullscreen', '    else if (f->element == node) {\n        queue(', '    else if (false) {\n        queue('),
    ('fs-host-refusal-enters', 'fullscreen', 'fullscreen', '    if (!entered || !may_be_fullscreen(dom, node)) {', '    if (!may_be_fullscreen(dom, node)) {'),
    ('fs-disconnected-allowed', 'fullscreen', 'fullscreen', '    if (node->kind != OS64_HTML_ELEMENT || !d_in_window_tree(dom, node))\n        return false;', '    (void)dom;\n    if (node->kind != OS64_HTML_ELEMENT)\n        return false;'),
    ('fs-another-document-allowed', 'fullscreen', 'fullscreen', '    if (node->kind != OS64_HTML_ELEMENT || !d_in_window_tree(dom, node))\n        return false;', '    (void)dom;\n    if (node->kind != OS64_HTML_ELEMENT || !d_connected(node))\n        return false;'),
    ('fs-moved-counts-as-in', 'fullscreen', 'fullscreen', '!f->leaving && !d_in_window_tree(dom, f->element) &&', '!f->leaving && !d_connected(f->element) &&'),
    ('fs-state-bit-never-set', 'fullscreen', 'fullscreen', '    set_bit(node, true);', '    (void)0;'),
    ('fs-cleared-where-it-was-set', 'fullscreen', 'fullscreen', '    (void)os64_html_set_state(os64_html_node_owner(node), (os64_html_node_t *)node, state);',
     '    static os64_html_document_t *first;\n    if (on)\n        first = os64_html_node_owner(node);\n    (void)os64_html_set_state(first, (os64_html_node_t *)node, state);'),
    ('fs-replaced-keeps-old', 'fullscreen', 'fullscreen', '        unfullscreen(dom);      /* replaced', '        (void)0;      /* replaced'),
    ('fs-removal-unseen', 'fullscreen', 'fullscreen', '        f->check = true;', '        (void)0;'),
    ('fs-host-exit-keeps-element', 'fullscreen', 'fullscreen', '    if (f->element != NULL) {\n        unfullscreen(dom);\n    } else', '    if (false) {\n        unfullscreen(dom);\n    } else'),
    # (Not run: exit_fullscreen's `f->element == NULL` alone, since the
    # document test after it refuses a NULL element the same way.)
    ('fs-exit-never-asks-host', 'fullscreen', 'fullscreen', '    f->leave = held;\n    if (f->provider.leave != NULL)\n        f->provider.leave(f->provider.opaque);', '    f->leave = held;'),
    ('fs-refusal-resolves', 'fullscreen', 'fullscreen', 't->refusal != NULL ? t->promise.reject : t->promise.resolve', 't->promise.resolve'),
    ('fs-change-does-not-bubble', 'fullscreen', 'fullscreen', 'd_event_new(dom, ctx, type, true, false, true)', 'd_event_new(dom, ctx, type, false, false, true)'),
    ('fs-no-webkit-twin', 'fullscreen', 'fullscreen', 'if (d_delivery_active(dom) && os64_dom_listens(dom, prefixed))', 'if (false && os64_dom_listens(dom, prefixed))'),
    ('fs-error-named-change', 'fullscreen', 'fullscreen', 'const char *type = t->error ? "fullscreenerror" : "fullscreenchange";', 'const char *type = "fullscreenchange";'),
    ('fs-no-provider-allowed', 'fullscreen', 'fullscreen', '    if (!f->has_provider)\n        refusal', '    if (false)\n        refusal'),
    ('fs-drain-keeps-the-bit', 'fullscreen', 'fullscreen', '    if (f->element != NULL)\n        set_bit(f->element, false);', '    (void)0;'),
    ('fs-record-never-freed', 'fullscreen', 'fullscreen', '    d_free(dom, dom->fullscreen);\n    dom->fullscreen = NULL;', '    dom->fullscreen = NULL;'),
    # Media Source Extensions (mse.c, and its share of media.c and blob_url.c):
    # each breaks one row of MSE_DOM.md's tables.
    ('mse-count-table-unbounded', 'mse', 'mse', '    if (c->type_count == OS64_DOM_MSE_TYPES_MAX) {\n        c->types_others++;\n        return;\n    }', '    if (c->type_count == OS64_DOM_MSE_TYPES_MAX + 1) {\n        c->types_others++;\n        return;\n    }'),
    ('mse-count-others-lost', 'mse', 'mse', '        c->types_others++;\n        return;', '        return;'),
    ('mse-count-type-cut-short', 'mse', 'mse', "    for (; type[n] != '\\0' && n < sizeof(kept) - 1; n++)", "    for (; type[n] != '\\0' && n < sizeof(kept) - 9; n++)"),
    ('mse-count-unprintable-kept', 'mse', 'mse', "        kept[n] = type[n] >= 0x20 && type[n] < 0x7f ? type[n] : '?';", '        kept[n] = type[n];'),
    ('mse-count-repeat-is-new', 'mse', 'mse', '            c->types[i].asked++;\n            return;', '            c->types[i].asked++;'),
    ('mse-count-answer-lost', 'mse', 'mse', '    t->yes = yes;', '    t->yes = yes && false;'),
    ('mse-count-yes-unsummed', 'mse', 'mse', '        dom->mse->counts.type_yes += yes;', '        dom->mse->counts.type_yes += 0;'),
    ('mse-count-full-as-memory', 'mse', 'mse', '        dom->mse->counts.quota_full++;', '        dom->mse->counts.quota_memory++;'),
    ('mse-count-abort-before-checks', 'mse', 'mse', '    if (b->removing) return d_error(ctx, "InvalidStateError", "A removal is running");\n    dom->mse->counts.aborts++;', '    dom->mse->counts.aborts++;\n    if (b->removing) return d_error(ctx, "InvalidStateError", "A removal is running");'),
    ('mse-count-add-refusal-unseen', 'mse', 'mse', '    else if (!type_playable(dom, type)) {\n        c->buffers_refused++;', '    else if (!type_playable(dom, type)) {'),
    ('mse-count-end-kind-lost', 'mse', 'mse', '        dom->mse->counts.ends[error == END_NETWORK ? OS64_DOM_MSE_END_NETWORK\n                              : error == END_DECODE ? OS64_DOM_MSE_END_DECODE : OS64_DOM_MSE_END_NONE]++;', '        dom->mse->counts.ends[OS64_DOM_MSE_END_NETWORK]++;'),
    ('mse-count-attach-unseen', 'mse', 'mse', '    dom->mse->counts.attached++;\n', ''),
    ('mse-live-bar-absent', 'mse', 'media', '    } else if (isinf(m->duration) && fed && fed_seekable_count != 0 && fed_seekable.end > fed_seekable.start) {', '    } else if (false) {'),
    ('mse-bar-span-ignored', 'mse', 'media', '    out->seekable = f.seekable && m->ready >= R_METADATA && out->bar_to > out->bar_from;', '    out->seekable = f.seekable && m->ready >= R_METADATA && isfinite(m->duration) && m->duration > 0;'),
    ('mse-bar-not-the-window', 'mse', 'media', '        out->bar_to = fed_seekable.end;', '        out->bar_to = m->duration;'),
    ('mse-type-codecs-required', 'mse', 'mse', '    if (codecs == NULL) return false;', '    if (codecs == NULL) return true;'),
    ('mse-type-level-unbounded', 'mse', 'mse', 'return level > 0 && level <= 0x33 ? 1 : 0;', 'return level > 0 ? 1 : 0;'),
    ('mse-type-any-profile', 'mse', 'mse', '        if (profile != 0x42 && profile != 0x4D && profile != 0x64) return 0;', '        (void)profile;'),
    ('mse-type-he-aac-yes', 'mse', 'mse', '    if (same_nocase(c, n, "mp4a.40.2")) return 2;', '    if (n >= 8 && same_nocase(c, 8, "mp4a.40.")) return 2;'),
    ('mse-type-audio-takes-video', 'mse', 'mse', '    return video || pictures == 0;', '    return true;'),
    ('mse-type-two-of-a-kind', 'mse', 'mse', '    if (pictures > 1 || sounds > 1 || pictures + sounds == 0) return false;', '    if (pictures + sounds == 0) return false;'),
    ('mse-type-yes-without-host', 'mse', 'mse', '        bool yes = host(dom)->open != NULL && ', '        bool yes = '),
    ('mse-add-unbounded', 'mse', 'mse', '    else if (s->count >= MSE_BUFFERS_MAX)', '    else if (s->count >= 4)'),
    ('mse-add-unannounced', 'mse', 'mse', '                s->count++;\n                list_event(dom, s->list, "addsourcebuffer");', '                s->count++;'),
    ('mse-never-active', 'mse', 'mse', '                s->active[i] = true;\n                list_event(dom, s->active_list, "addsourcebuffer");', '                list_event(dom, s->active_list, "addsourcebuffer");'),
    ('mse-metadata-one-buffer', 'mse', 'mse', '        if (b == NULL || !b->first_init) return false;\n    }\n    return true;', '        if (b != NULL && b->first_init) return true;\n    }\n    return false;'),
    ('mse-metadata-next-turn', 'mse', 'mse', '            if (d_mse_probed(dom, s->self)) d_media_fed_metadata(dom, s->media);', '            (void)0;'),
    ('mse-init-no-duration-zero', 'mse', 'mse', 'isnan(r->init_duration) ? INFINITY : r->init_duration', 'isnan(r->init_duration) ? 0 : r->init_duration'),
    ('mse-group-end-ignored', 'mse', 'mse', '(isnan(s->duration) || r->group_end > s->duration)', '(isnan(s->duration))'),
    ('mse-duration-no-floor', 'mse', 'mse', '    if (value < top) value = top;', '    (void)top;'),
    ('mse-duration-below-frames', 'mse', 'mse', 'value < b->highest_pts) {', 'value < b->highest_pts - 1000) {'),
    ('mse-append-while-updating', 'mse', 'mse', '    if (b->updating) return d_error(ctx, "InvalidStateError", "The SourceBuffer is updating");\n    if (d_media_fed_has_error', '    if (d_media_fed_has_error'),
    ('mse-append-after-element-error', 'mse', 'mse', '    if (d_media_fed_has_error(s->media)) return', '    if (false) return'),
    ('mse-append-stays-ended', 'mse', 'mse', '    reopen(dom, s);\n    bool room', '    bool room'),
    ('mse-append-over-quota', 'mse', 'mse', 'host(dom)->evict(host(dom)->opaque, s->session, b->handle, length);', '(host(dom)->evict(host(dom)->opaque, s->session, b->handle, length) || true);'),
    ('mse-append-no-updatestart', 'mse', 'mse', '    buffer_event(dom, b, "updatestart");\n    b->pending = d_media_queue_work(dom, b->self, append_run', '    b->pending = d_media_queue_work(dom, b->self, append_run'),
    ('mse-updateend-before-update', 'mse', 'mse', '    buffer_event(dom, b, "update");\n    buffer_event(dom, b, "updateend");\n}\n\nstatic void work_left', '    buffer_event(dom, b, "updateend");\n    buffer_event(dom, b, "update");\n}\n\nstatic void work_left'),
    ('mse-append-error-order', 'mse', 'mse', '    buffer_event(dom, b, "error");\n    buffer_event(dom, b, "updateend");\n    end_of_stream', '    buffer_event(dom, b, "updateend");\n    buffer_event(dom, b, "error");\n    end_of_stream'),
    ('mse-append-error-no-end', 'mse', 'mse', '    end_of_stream(dom, s, END_DECODE);\n}\n\nstatic uint32_t index_of', '    (void)0;\n}\n\nstatic uint32_t index_of'),
    ('mse-abort-runs-queued', 'mse', 'mse', '        work_cancel(dom, b);\n        b->updating = false;\n        buffer_event(dom, b, "abort");', '        b->updating = false;\n        buffer_event(dom, b, "abort");'),
    ('mse-abort-keeps-window', 'mse', 'mse', '    b->window_start = 0;\n    b->window_end = INFINITY;\n    d_provider_leave(dom);', '    d_provider_leave(dom);'),
    ('mse-abort-during-removal', 'mse', 'mse', '    if (b->removing) return d_error(ctx, "InvalidStateError", "A removal is running");', '    (void)0;'),
    ('mse-remove-empty-range', 'mse', 'mse', '    if (isnan(end) || end <= start)', '    if (isnan(end))'),
    ('mse-remove-past-duration', 'mse', 'mse', '    if (start < 0 || start > s->duration)', '    if (start < 0)'),
    ('mse-rsb-silent', 'mse', 'mse', '        b->removing = false;\n        buffer_event(dom, b, "abort");\n        buffer_event(dom, b, "updateend");\n    }\n    if (s->active[i])', '        b->removing = false;\n    }\n    if (s->active[i])'),
    ('mse-rsb-active-unannounced', 'mse', 'mse', '    if (s->active[i]) list_event(dom, s->active_list, "removesourcebuffer");', '    (void)0;'),
    ('mse-detach-removal-aborts', 'mse', 'mse', '        if (!removal) {', '        if (!removal || true) {'),
    ('mse-detach-append-silent', 'mse', 'mse', '        if (!removal) {', '        if (!removal && false) {'),
    ('mse-detach-no-sourceclose', 'mse', 'mse', '    source_event(dom, s, "sourceclose");', '    (void)0;'),
    ('mse-detach-host-kept', 'mse', 'mse', '    if (s->session != NULL && host(dom)->close != NULL) host(dom)->close(host(dom)->opaque, s->session);', '    (void)0;'),
    ('mse-attach-twice', 'mse', 'mse', '    if (s == NULL || s->ready != MS_CLOSED || host(dom)->open == NULL) return false;', '    if (s == NULL || host(dom)->open == NULL) return false;'),
    ('mse-offset-not-moved', 'mse', 'mse', '    if (isfinite(r->timestamp_offset)) b->offset = r->timestamp_offset;', '    (void)0;'),
    ('mse-offset-mid-segment', 'mse', 'mse', '        if (b->parsing_media) return d_error(ctx, "InvalidStateError", "A media segment is being parsed");\n        b->offset = v;', '        b->offset = v;'),
    ('mse-pending-taken-as-done', 'mse', 'mse', '    if (r->status == OS64_DOM_FED_PENDING) {\n        struct DMseState *m = dom->mse;', '    if (false) {\n        struct DMseState *m = dom->mse;'),
    ('mse-end-keeps-duration', 'mse', 'mse', '        (void)duration_change(dom, NULL, s, highest_end_of(dom, s));', '        (void)0;'),
    ('mse-end-host-unheard', 'mse', 'mse', '        if (s->session != NULL && host(dom)->end != NULL) host(dom)->end(host(dom)->opaque, s->session);', '        (void)0;'),
    ('mse-decode-in-play-open', 'mse', 'mse', '    s->ready = MS_ENDED;\n    source_event(dom, s, "sourceended");\n}', '    (void)0;\n}'),
    ('mse-ended-buffered-own-end', 'mse', 'mse', '            if (s->active[i] && counts[i] > 0) each[i][counts[i] - 1].end = highest;', '            (void)0;'),
    ('mse-buffered-union', 'mse', 'mse', '        n = intersect(now, n, each[i], counts[i], next, D_RANGES_MAX);', '        n = counts[i];\n        (void)intersect;\n        os64_memcpy(next, each[i], sizeof(next[0]) * n);'),
    ('mse-seekable-infinite-whole', 'mse', 'mse', '    if (s->duration != INFINITY) {', '    if (true) {'),
    ('mse-seekable-live-ignored', 'mse', 'mse', '    if (s->live) {', '    if (false) {'),
    ('mse-sb-buffered-new-object', 'mse', 'mse', '    if (!JS_IsUndefined(b->buffered) && n == b->cached_count &&', '    if (false && n == b->cached_count &&'),
    ('mse-url-never-revoked', 'mse', 'blob_url', '    if (os64_strlen(url) == length) d_mse_url_revoke(dom, url);', '    (void)0;'),
    ('mse-event-target-unheld', 'mse', 'media', '    t->object = JS_DupValueRT(dom->engine, object);\n    t->plain = target;', '    t->object = JS_UNDEFINED;\n    (void)object;\n    t->plain = target;'),
    # (Not run: a work task left unheld (d_media_queue_work's dup). Its SourceBuffer
    # is held by its MediaSource's list until a removal or detach, and both cancel
    # the task and queue abort and updateend behind it, which hold the buffer past
    # the cancelled task's turn: no case can make the work task the last holder.)
    ('mse-cancelled-work-runs', 'mse', 'media', '= t->cancelled ? NULL : t->run;', '= t->run;'),
    ('mse-fed-goes-dormant', 'mse', 'media', 'JS_IsUndefined(m->fed) && m->paused', 'm->paused'),
    ('mse-mode-assignment-unsaid', 'mse', 'mse', 'push_settings(dom, b, b->mode == OS64_DOM_FED_SEQUENCE ? OS64_DOM_FED_GROUP_AT_END : OS64_DOM_FED_GROUP_KEEP);', 'push_settings(dom, b, OS64_DOM_FED_GROUP_KEEP);'),
    ('mse-early-detach-before-error', 'mse', 'media', '        queue(dom, m, "error", SETTLE_NOT_SUPPORTED);\n        session_close(dom, m);\n        return;\n    }', '        session_close(dom, m);\n        queue(dom, m, "error", SETTLE_NOT_SUPPORTED);\n        return;\n    }'),
    ('mse-early-children-error', 'mse', 'media', '        if (m->from_children) {\n            source_failed(dom, m, why);\n            return;\n        }', '        (void)source_failed;'),
    ('mse-fed-seek-unclamped', 'mse', 'media', '        if (t > range.end) t = range.end;\n    } else if', '        (void)0;\n    } else if'),
    ('mse-host-type-ignored', 'mse', 'mse', '           (host(dom)->type_supported == NULL || host(dom)->type_supported(host(dom)->opaque, type));', '           (host(dom)->type_supported == NULL || true);'),
    ('mse-error-before-init', 'mse', 'mse', '    take_result(b, r);\n    if (r->inits > 0) {', '    if (r->status == OS64_DOM_FED_ERROR) {\n        append_error(dom, s, b);\n        return;\n    }\n    take_result(b, r);\n    if (r->inits > 0) {'),
    ('mse-view-seekable-from-session', 'mse', 'media', '        f.seekable = fed_seekable_count != 0;', '        (void)fed_seekable_count;'),
    ('mse-list-reader-binding', 'mse', 'mse', '    DSourceBufferList *l = list_of(obj);\n    DMediaSource *s = l != NULL ? source_of(l->dom, l->source) : NULL;\n    uint32_t index;', '    DSourceBufferList *l = list_of(obj);\n    DMediaSource *s = l != NULL ? source_of(d_binding(ctx), l->source) : NULL;\n    uint32_t index;'),
    ('mse-quality-total-shown', 'mse', 'media', '    *shown = f.frames_shown + f.frames_dropped;', '    *shown = f.frames_shown;'),
    ('mse-switch-ignored', 'mse', 'media', '    if (dom->options.media_source && d_mse_install(dom, ctx, global) < 0) return -1;', '    if (d_mse_install(dom, ctx, global) < 0) return -1;'),
    ('mse-quality-without-switch', 'mse', 'video', '    if (dom->options.media_source &&\n        (d_method', '    if (true &&\n        (d_method'),
    ('mse-early-failure-attached', 'mse', 'media', '        queue(dom, m, "error", SETTLE_NOT_SUPPORTED);\n        session_close(dom, m);\n        return;\n    }', '        queue(dom, m, "error", SETTLE_NOT_SUPPORTED);\n        return;\n    }'),
    ('mse-shrink-keeps-position', 'mse', 'media', '    if (m->ready >= R_METADATA && (m->seeking ? m->seek_to : m->position) > duration) seek(dom, m, duration);', '    (void)0;'),
    ('mse-fed-seek-asks-session', 'mse', 'media', '    if (!JS_IsUndefined(m->fed)) {\n        os64_dom_fed_range_t range;\n        if (d_mse_seekable(dom, m->fed, &range) == 0) return;\n        if (t < range.start) t = range.start;\n        if (t > range.end) t = range.end;\n    } else if (m->session != NULL && dom->media_provider.facts != NULL) {', '    if (m->session != NULL && dom->media_provider.facts != NULL) {'),
    ('mse-ranges-never-ended', 'mse', 'mse', 'b->handle, s->ready == MS_ENDED, out, cap, &top);', 'b->handle, false, out, cap, &top);'),
    ('mse-offset-assignment-unsaid', 'mse', 'mse', '        push_settings(dom, b, OS64_DOM_FED_GROUP_AT_OFFSET);', '        push_settings(dom, b, OS64_DOM_FED_GROUP_KEEP);'),
    ('mse-parent-before-conversion', 'mse', 'mse', '        double v;\n        if (JS_ToFloat64(ctx, &v, value) < 0) return JS_EXCEPTION;\n        if (!isfinite(v)) return JS_ThrowTypeError(ctx, "The offset is not finite");\n        if ((s = parent_of(dom, b)) == NULL) return removed_error(ctx);', '        double v;\n        s = parent_of(dom, b);\n        if (JS_ToFloat64(ctx, &v, value) < 0) return JS_EXCEPTION;\n        if (!isfinite(v)) return JS_ThrowTypeError(ctx, "The offset is not finite");\n        if (s == NULL) return removed_error(ctx);'),
    ('mse-change-type-empty-allowed', 'mse', 'mse', "    if (type[0] == '\\0') result = JS_ThrowTypeError(ctx, \"The type is empty\");\n    else if (s == NULL) result = removed_error(ctx);", "    if (false) result = JS_ThrowTypeError(ctx, \"The type is empty\");\n    else if (s == NULL) result = removed_error(ctx);"),
    ('mse-change-type-removed-unseen', 'mse', 'mse', '    else if (s == NULL) result = removed_error(ctx);', '    else if (s == NULL) result = d_error(ctx, "NotSupportedError", "removed");'),
    ('mse-change-type-while-updating', 'mse', 'mse', '    else if (b->updating) result = d_error(ctx, "InvalidStateError", "The SourceBuffer is updating");\n    else if (host(dom)->can_retype', '    else if (false) result = d_error(ctx, "InvalidStateError", "The SourceBuffer is updating");\n    else if (host(dom)->can_retype'),
    ('mse-change-type-table-skipped', 'mse', 'mse', '             !type_playable(dom, type))\n        result = d_error(ctx, "NotSupportedError", "This SourceBuffer cannot change to that type");', '             false)\n        result = d_error(ctx, "NotSupportedError", "This SourceBuffer cannot change to that type");'),
    ('mse-change-type-host-no-ignored', 'mse', 'mse', '        if (!host(dom)->can_retype(host(dom)->opaque, s->session, b->handle, type)) {', '        if (false && !host(dom)->can_retype(host(dom)->opaque, s->session, b->handle, type)) {'),
    ('mse-change-type-refusal-reopens', 'mse', 'mse', '            d_provider_leave(dom);\n            result = d_error(ctx, "NotSupportedError", "This SourceBuffer cannot change to that type");', '            reopen(dom, s);\n            d_provider_leave(dom);\n            result = d_error(ctx, "NotSupportedError", "This SourceBuffer cannot change to that type");'),
    ('mse-change-type-no-reopen', 'mse', 'mse', '            reopen(dom, s);\n            os64_dom_fed_result_t r', '            os64_dom_fed_result_t r'),
    ('mse-change-type-result-lost', 'mse', 'mse', '            host(dom)->retype(host(dom)->opaque, s->session, b->handle, type, &r);\n            take_result(b, &r);', '            host(dom)->retype(host(dom)->opaque, s->session, b->handle, type, &r);'),
    ('mse-change-type-no-retype', 'mse', 'mse', '            host(dom)->retype(host(dom)->opaque, s->session, b->handle, type, &r);\n', ''),
    ('message-origin-unjudged', 'messages', 'message', '    return way_origin_same(&origin, message->target);', '    return true;'),
    ('message-opaque-by-text', 'messages', 'message', '    return way_origin_same(&origin, message->target);', '    return (origin.opaque && message->target->opaque) || way_origin_same(&origin, message->target);'),
    ('message-opaque-slash-any', 'messages', 'message', 'message->target_kind = origin.opaque && origin.id == 0 ? T_POSTER : T_ORIGIN;', 'message->target_kind = origin.opaque ? T_POSTER : T_ORIGIN;'),
    ('message-poster-current', 'messages', 'message', 'd_origin_binding(target, OS64_JS_SETTINGS_INCUMBENT) : target;', 'd_origin_binding(target, OS64_JS_SETTINGS_CURRENT) : target;'),
    ('message-poster-target', 'messages', 'message', ': target->binding_origin != NULL ? d_origin_binding(target, OS64_JS_SETTINGS_INCUMBENT) : target;', ': target;'),
    ('message-source-target', 'messages', 'message', ': context->window != poster ? JS_NULL : d_window_proxy(ctx, poster->browsing_context);', ': context->window != poster ? JS_NULL : d_window_proxy(ctx, poster->browsing_context);\n        if (poster->browsing_context != NULL && target->browsing_context != NULL) { JS_FreeValue(ctx, message->source); message->source = d_window_proxy(ctx, target->browsing_context); }'),
    ('message-inactive-target-written', 'messages', 'message', '    if (!d_delivery_active(target)) return JS_UNDEFINED;\n    os64_dom_t *current', '    os64_dom_t *current'),
    ('message-target-retired-queued', 'messages', 'message', '    return d_delivery_active(target) ? 1 : 0;', '    return target != NULL ? 1 : 0;'),
    ('message-poster-retired-refused', 'messages', 'message', ': target->binding_origin != NULL ? d_origin_binding(target, OS64_JS_SETTINGS_INCUMBENT) : target;', ': target->binding_origin != NULL ? d_settings_binding(target, OS64_JS_SETTINGS_INCUMBENT) : target;'),
    ('message-contextless-poster-posts', 'messages', 'message', '    if (poster->binding_origin != NULL && poster->browsing_context == NULL) {', '    if (false) {'),
    ('message-retired-method-borrows-caller', 'messages', 'message', '    if (current == NULL && target->binding_origin != NULL) {\n        d_error(ctx, "InvalidStateError", "The postMessage method\'s document is inactive");\n        return JS_EXCEPTION;\n    }', '    if (current == NULL) current = d_binding(ctx);'),
    ('message-writer-retired-writes', 'messages', 'message', '    if (!d_delivery_active(current)) {', '    if (current == NULL) {'),
    ('message-slash-by-current', 'messages', 'message', '        message_origin(poster, &origin);\n        message->target_kind', '        (void)poster;\n        message_origin(dom, &origin);\n        message->target_kind'),
    ('message-departed-target-fires', 'messages', 'message', '    if (outcome == NULL || !d_delivery_active(dom)) return false;\n    for (bool dropped = false; d_delivery_active(dom) && dom->messages != NULL; dropped = true) {', '    if (outcome == NULL) return false;\n    for (bool dropped = false; dom->messages != NULL; dropped = true) {'),
    ('message-departure-keeps-queue', 'messages', 'message', '    while (dom->messages != NULL) {\n        DMessage *message = dom->messages;\n        dom->messages = message->next;\n        message_free(dom, message);\n    }\n    dom->messages_last = NULL;\n    DMessage *work = NULL;', '    DMessage *work = NULL;'),
    # A port moving (IFRAME.md's F.18). (Not written: the ports landed before
    # their event exists. Only a refused event tells the two orders apart, and
    # the frame-message probe runs no allocation sweep.)
    ('port-transfers-itself', 'messages', 'message', '        if (same_object(transfer[i], self)) {', '        if (false) {'),
    ('port-doomed-delivered', 'messages', 'message', '        } else if (same_object(transfer[i], p->partner)) doomed = true;', '        } else if (false) doomed = true;'),
    ('port-detached-transferred', 'messages', 'clone', '            } else if (port < 0) {\n                data_clone_error(&w, "A MessagePort that is closed or transferred cannot be transferred");', '            } else if (false) {\n                data_clone_error(&w, "A MessagePort that is closed or transferred cannot be transferred");'),
    ('port-ship-leaves-queue', 'messages', 'message', '            if (message->run == NULL && same_object(message->port, port)) {', '            if (false) {'),
    ('port-ship-stays-started', 'messages', 'message', '        p->started = false;\n        DMessage **link', '        DMessage **link'),
    ('port-land-keeps-partner', 'messages', 'message', '        other->partner = JS_DupValue(ctx, arrived);\n        JS_FreeValue(ctx, old);', '        (void)old;\n        (void)ctx;'),
    ('port-arrives-started', 'messages', 'message', '    a->pending_ports = s->pending_ports;\n', '    a->pending_ports = s->pending_ports;\n    a->started = true;\n'),
    ('port-give-up-entangled', 'messages', 'message', '    DMessage *work = pending_take(p, NULL);\n    port_disentangle(rt, p);\n    messages_free(dom, work);', '    (void)rt;\n    DMessage *work = pending_take(p, NULL);\n    messages_free(dom, work);'),
    # The give-up left to the finalizers, one nested in the next: the nest case
    # overflows its 1 MiB stack.
    ('port-give-up-recursive', 'messages', 'message', '            if (carried == NULL) continue;\n            work = pending_take(carried, work);', '            if (carried == NULL) continue;\n            continue;\n            work = pending_take(carried, work);'),
    ('port-never-sent', 'messages', 'clone', '            if (clone != NULL && i < clone->transfer_count) clone->transfers[i].sent = true;', '            (void)clone;'),
    # What a frame's window is born with (IFRAME.md F.19): the console and
    # Intl given to a child's realm, a birth the engine would refuse refused
    # before anything is consumed, and the birth before the binding.
    # (Not written: an install's refusal ignored. Its refusals are an engine
    # allocation failing, which is sticky, so the binding's installation after
    # it fails the creation the same way.)
    ('birth-no-console', 'birth', 'core', 'if (setup->birth->output_names != 0 &&', 'if (false && setup->birth->output_names != 0 &&'),
    ('birth-no-intl', 'birth', 'core', 'if (setup->birth->locale != NULL && os64_js_realm_install_intl', 'if (false && setup->birth->locale != NULL && os64_js_realm_install_intl'),
    ('birth-unchecked', 'birth', 'core', '!birth_valid(&installation->birth) ||', '(birth_valid(&installation->birth), false) ||'),
    ('birth-after-binding', 'birth', 'core', '    os64_js_outcome_t out;\n    if (setup->birth->output_names != 0 &&', '    os64_js_outcome_t out;\n    if (install_binding(setup->dom, ctx) != 0) return OS64_JS_ADMISSION_REFUSED;\n    if (setup->birth->output_names != 0 &&'),
    ('port-list-reversed', 'messages', 'clone', '            ports[count++] = clone->transfers[i].arrived;', '            ports[clone->ports - 1 - count++] = clone->transfers[i].arrived;'),
    ('port-list-unfrozen', 'messages', 'clone', '    JSValue array = d_frozen_array(ctx, ports, count);', '    JSValue array = JS_NewArray(ctx);\n    for (size_t k = 0; !JS_IsException(array) && k < count; k++)\n        JS_SetPropertyUint32(ctx, array, (uint32_t)k, JS_DupValue(ctx, ports[k]));'),
    ('port-pending-gate-inverted', 'messages', 'message', '    if (p->pending_ports != 0)\n', '    if (p->pending_ports == 0)\n'),
    ('port-mark-unheld', 'messages', 'message', '    JS_MarkValue(rt, p->partner, mark);\n    if (p->pending_ports', '    JS_MarkValue(rt, p->partner, mark);\n    JS_MarkValue(rt, p->partner, mark);\n    if (p->pending_ports'),
    ('port-hold-unmarked', 'messages', 'clone', '        JS_MarkValue(rt, clone->transfers[i].port, mark);\n', ''),
    ('port-ship-tail-stale', 'messages', 'message', '        dom->messages_last = kept;', '        (void)kept;'),
    ('made-guard', 'made', 'implementation', '    if (writer != NULL && writer->writing) {', '    if (false) {'),
    ('made-xml-throws', 'made', 'implementation', '    if (d_document_type(owner, document) != D_DOCUMENT_HTML) {', '    if (false) {'),
    ('made-write-during-close-opens', 'made', 'implementation', '    if (writer == NULL || writer->parser == NULL) writer = writer_open(owner, ctx, document, writer);', '    if (writer == NULL) writer = writer_open(owner, ctx, document, writer);'),
    ('made-close-refinds-by-generation', 'made', 'implementation', '        writer = writer_again(owner, document, generation);\n    }\n    /* Done,', '        writer = writer_find(owner, document);\n    }\n    /* Done,'),
    ('made-refused-ignores-later', 'made', 'implementation', '    if (writer != NULL && !writer->refused) {', '    if (writer != NULL) {'),
    ('made-refusal-told', 'made', 'implementation', '                owner->options.refused(owner->options.host_opaque, kWriteRefused);', '                (void)kWriteRefused;'),
    ('made-refusal-throws', 'made', 'implementation', '    return status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;\n}', '    return JS_UNDEFINED;\n}'),
    ('made-bad-text-copied', 'made', 'implementation', '    if (status != OS64_HTML_BAD_TEXT) return status;', '    return status;'),
    ('made-many-pieces-allocated', 'made', 'implementation', '    if (argc > WRITE_PIECES) {', '    if (false) {'),
    ('made-writeln-newline', 'made', 'implementation', '        if (line && status == OS64_HTML_OK && !thrown) status = os64_html_parser_append(writer->parser, "\\n", 1);', '        (void)line;'),
    ('made-open-erases', 'made', 'implementation', '    d_handlers_erase(owner, document);\n', ''),
    ('made-open-removes', 'made', 'implementation', '    while (document->first_child != NULL)\n        if (d_tree_change(', '    while (false)\n        if (d_tree_change('),
    ('made-reopen-abandons-old', 'made', 'implementation', '    if (writer->parser != NULL) os64_html_parser_abandon(writer->parser);\n    writer->parser = parser;', '    writer->parser = parser;'),
    ('made-close-without-parser', 'made', 'implementation', '    if (writer == NULL || writer->parser == NULL) return JS_UNDEFINED;', '    if (writer == NULL) return JS_UNDEFINED;'),
    ('made-dcl-bubbles', 'made', 'implementation', '        {OS64_DOM_INTERACTIVE, "DOMContentLoaded", true},', '        {OS64_DOM_INTERACTIVE, "DOMContentLoaded", false},'),
    ('made-close-completes', 'made', 'implementation', '        {OS64_DOM_COMPLETE, "readystatechange", false},', '        {OS64_DOM_INTERACTIVE, "readystatechange", false},'),
    ('made-closed-mode-kept', 'made', 'implementation', '                                                    : (os64_html_quirks_t)document->quirks;', '                                                    : OS64_HTML_NO_QUIRKS;'),
    ('made-erase-descendants', 'made', 'event', 'at = os64_html_shadow_including_next(document, at))\n        erase_entry(dom, d_find(dom, at));', 'at = NULL)\n        erase_entry(dom, d_find(dom, at));'),
    ('made-erase-handlers', 'made', 'event', '            slot_state(dom, slot, D_SLOT_EMPTY);\n    listeners_changed(dom, entry);', '            (void)slot;\n    listeners_changed(dom, entry);'),
    ('made-erase-ready-attributes', 'made', 'event', '        if (!handler_element(at)) continue;\n        DValue *entry = NULL;', '        if (true) continue;\n        DValue *entry = NULL;'),
    ('made-foreign-refused', 'made', 'window', '    if (window != dom && (window->options.reopen == NULL ||', '    if (false && window != dom && (window->options.reopen == NULL ||'),
    ('made-window-document-not-made', 'made', 'window', '    if (node != owner->document->document) return node;', '    return node;'),
    ('made-ready-state', 'made', 'document', 'kStates[window ? dom->readiness : d_made_readiness(dom, document)]', 'kStates[dom->readiness]'),
    ('made-compat-mode', 'made', 'document', '(window ? dom->document->quirks : d_made_quirks(dom, document))', '(dom->document->quirks)'),
    ('made-departure-abandons', 'made', 'core', '     * reopens what this closes. */\n    d_writers_abandon(dom);', '     * reopens what this closes. */'),
    ('made-drain-abandons', 'made', 'core', '&closed);\n    }\n    d_writers_abandon(dom);', '&closed);\n    }'),
    ('made-free-abandons', 'made', 'core', '    d_writers_abandon(dom);\n    /* A handle is unlisted when', '    /* A handle is unlisted when'),
    ('made-refused-open-mode-kept', 'made', 'implementation',
     '    if (d_handlers_erase_ready(owner, ctx, document) < 0) {\n        d_free(owner, made);\n        return NULL;\n    }\n'
     '    int64_t status = OS64_HTML_OK;\n    DValue *entry = d_find(owner, document);\n'
     '    os64_html_parser_t *parser = os64_html_parser_for_document_declarative(\n'
     '        owner->document, (os64_html_node_t *)document, D_BINDING_STARTED,\n'
     '        d_more_peek(entry)->declarative_roots && owner->options.shadow_trees ? &kNoRegistry : NULL, &status);\n',
     '    int64_t status = OS64_HTML_OK;\n    DValue *entry = d_find(owner, document);\n'
     '    os64_html_parser_t *parser = os64_html_parser_for_document_declarative(\n'
     '        owner->document, (os64_html_node_t *)document, D_BINDING_STARTED,\n'
     '        d_more_peek(entry)->declarative_roots && owner->options.shadow_trees ? &kNoRegistry : NULL, &status);\n'
     '    if (parser != NULL && d_handlers_erase_ready(owner, ctx, document) < 0) {\n'
     '        os64_html_parser_abandon(parser);\n        d_free(owner, made);\n        return NULL;\n    }\n'),
    # A script's text (elements.c): its own accessor, and its child text.
    ('script-text-installed', 'methods', 'elements',
     '{"text", E_SCRIPT_TEXT}, {"textContent"', '{"textContent"'),
    ('script-text-is-child-text', 'methods', 'elements',
     'return magic == E_ANCHOR_TEXT || magic == E_SCRIPT_CONTENT ? d_content_get(', 'return magic != E_TITLE_TEXT ? d_content_get('),
    # The name-only interfaces (name_only.c, svg_geometry.c's tags; LIBDOM.md
    # § The name-only interfaces), held to the SVG capture, and the census
    # that names them.
    ('svg-tag-neighbour', 'names', 'svg_geometry', 'if (order == 0) return dom->svg_tag_rows[mid];',
     'if (order == 0) return dom->svg_tag_rows[mid + 1 < D_SVG_TAGS ? mid + 1 : mid];'),
    ('svg-tag-case-folded', 'names', 'svg_geometry', 'int order = os64_strcmp(n->name, kTags[mid].tag);',
     'int order = os64_streq_nocase(n->name, kTags[mid].tag) ? 0 : os64_strcmp(n->name, kTags[mid].tag);'),
    ('name-only-wrong-parent', 'names', 'name_only', '{"SVGCircleElement", "SVGGeometryElement", NULL},',
     '{"SVGCircleElement", "SVGGraphicsElement", NULL},'),
    ('name-only-prototype-constant', 'names', 'name_only', ' || constants_put(ctx, prototype, r->constants) < 0', ''),
    ('name-only-window-enumerable', 'names', 'name_only', 'JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {',
     'JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE) < 0) {'),
    ('census-untold-svg-prototypes', 'names', 'classic',
     'if (fine && (proto.flags & JS_PROP_GETSET) == 0 && JS_IsObject(proto.value))',
     "if (fine && (proto.flags & JS_PROP_GETSET) == 0 && JS_IsObject(proto.value) &&\n"
     "                    !(name[0] == 'S' && name[1] == 'V' && name[2] == 'G'))"),
    # A style sheet's rules (rules.c; SHEET_RULES.md § 5, SR.2's design § 11).
    ('sheets-import-count', 'sheets', 'rules', '        if (kind == GARB_RULE_IMPORT && taken++ >= imports) continue;',
     '        (void)imports;\n        if (kind == GARB_RULE_IMPORT && taken++ < 0) continue;'),
    ('sheets-charset-listed', 'sheets', 'rules', 'if (kind == GARB_RULE_NONE || kind == GARB_RULE_CHARSET) continue;',
     'if (kind == GARB_RULE_NONE) continue;'),
    ('sheets-index-past', 'sheets', 'rules', '    if (index > r->n) {\n        failed', '    if (index >= r->n) {\n        failed'),
    ('sheets-one-rule', 'sheets', 'rules', '    if (status != GARB_OK) {\n        failed = d_error(ctx, "SyntaxError"',
     '    if (status != GARB_OK && status != GARB_EXTRA_INPUT) {\n        failed = d_error(ctx, "SyntaxError"'),
    ('sheets-kind-none-taken', 'sheets', 'rules', 'else if (kind == GARB_RULE_NONE) failed', 'else if (false) failed'),
    ('sheets-import-after-style', 'sheets', 'rules', 'kind == GARB_RULE_IMPORT && index > lead)',
     'kind == GARB_RULE_IMPORT && index > lead + 1)'),
    ('sheets-style-before-import', 'sheets', 'rules', '&& index < import_end)', '&& index + 1 < import_end)'),
    ('sheets-layer-before-import-refused', 'sheets', 'rules',
     'kind != GARB_RULE_IMPORT && kind != GARB_RULE_LAYER_STATEMENT && index < import_end',
     'kind != GARB_RULE_IMPORT && index < import_end'),
    ('sheets-constructed-import', 'sheets', 'rules', 'else if (kind == GARB_RULE_IMPORT && d_sheet_constructed(sheet))',
     'else if (false && d_sheet_constructed(sheet))'),
    ('sheets-throw-changes', 'sheets', 'rules', '    if (JS_IsException(failed)) goto done;\n    DScratch',
     '    sheet_changed(sheet, r);\n    if (JS_IsException(failed)) goto done;\n    DScratch'),
    ('sheets-no-generation', 'sheets', 'rules', '    else r->generation++;', '    else (void)0;'),
    ('sheets-no-touch', 'sheets', 'rules', '    d_sheet_root_touch(sheet->dom, root);\n}', '    (void)root;\n}'),
    ('sheets-made-document-touches', 'sheets', 'adopted', '    if (owner != NULL && d_in_window_tree(owner, root))',
     '    if (owner != NULL)'),
    ('sheets-touch-detached', 'sheets', 'rules', '    if (r->detached) return;\n    if (d_sheet_constructed(sheet)) {',
     '    (void)r;\n    if (d_sheet_constructed(sheet)) {'),
    ('sheets-delete-keeps-parent', 'sheets', 'rules', '    rule->sheet = NULL;\n    if (rule->wrapper', '    if (rule->wrapper'),
    ('sheets-delete-keeps-holder', 'sheets', 'rules',
     '    if (rule->wrapper != NULL) d_view_release(dom->engine, rule->wrapper);\n    else rule_free(dom, rule);',
     '    if (rule->wrapper == NULL) rule_free(dom, rule);'),
    ('sheets-wrapper-each-time', 'sheets', 'rules',
     '    if (rule->wrapper != NULL) return JS_DupValue(ctx, rule->wrapper->value);\n', ''),
    ('sheets-list-each-time', 'sheets', 'rules', '    if (r->list != NULL) return JS_DupValue(ctx, r->list->value);\n', ''),
    ('sheets-list-unread', 'sheets', 'rules', 'return sheet_read(ctx, *sheet, r) < 0 ? NULL : r;', 'return r;'),
    ('sheets-css-text-stale', 'sheets', 'rules', '    rule_strings_drop(dom, rule);\n    if (rule->sheet != NULL) sheet_changed',
     '    if (rule->sheet != NULL) sheet_changed'),
    ('sheets-selector-bad-throws', 'sheets', 'rules', '    if (kind != GARB_RULE_STYLE) {\n        result = 0;',
     '    if (kind != GARB_RULE_STYLE) {\n        result = -1;'),
    ('sheets-style-store-window-reading', 'sheets', 'style', 'return (Store){entry->dom, dom, NULL, rule, d_rule_quirks(rule)};',
     'return (Store){entry->dom, dom, NULL, rule, entry->dom->document->quirks == OS64_HTML_QUIRKS};'),
    ('sheets-detach-children', 'sheets', 'rules',
     '    if ((target->binding & D_BINDING_SHEET) && !link_element(target)) sheet_detach(dom, target);\n}', '}'),
    ('sheets-detach-text', 'sheets', 'rules', '            sheet_detach(dom, parent);\n        return;', '            (void)parent;\n        return;'),
    ('sheets-detach-attr', 'sheets', 'rules', '    if (!link_element(node)) return os64_streq(name, "type");',
     '    if (!link_element(node)) return false;'),
    ('sheets-detach-move', 'sheets', 'rules',
     '    for (; node != NULL; node = os64_html_shadow_including_parent(node))\n        if (node->binding & D_BINDING_SHEET_RUN) return true;\n    return false;',
     '    return node != NULL && (node->binding & D_BINDING_SHEET_RUN);'),
    ('sheets-detach-shadow', 'sheets', 'rules', 'node = os64_html_shadow_including_parent(node))', 'node = node->parent)'),
    ('sheets-detached-owner', 'sheets', 'sheets', 'return !d_sheet_detached(entry) && associated(node)', 'return associated(node)'),
    ('sheets-home-binding', 'sheets', 'sheets', 'os64_dom_t *home = owner->dom->sheet_prototype != NULL ? owner->dom : dom;',
     'os64_dom_t *home = dom;'),
    ('sheets-replace-keeps-rules', 'sheets', 'adopted', '    d_sheet_rules_reset(dom, entry);\n', ''),
    ('sheets-joined-stale', 'sheets', 'rules', 'if (r->joined_made && r->joined_generation == generation) return true;',
     'if (r->joined_made) return true;'),
    ('sheets-host-unchanged', 'sheets', 'rules', 'if (r == NULL || !r->changed) return false;\n    *out',
     'if (r == NULL) return false;\n    *out'),
    ('sheets-adopted-old-text', 'sheets', 'adopted', '        (void)d_sheet_rules_joined(list->sheets[i], &out[i].text, &out[i].length);\n', ''),
    # A Changed sheet's text is its rules' joined or none (dom.h).
    ('sheets-failed-join-hands-old-text', 'sheets', 'rules', '    bool made = joined_text(sheet, r);',
     '    if (!joined_text(sheet, r)) return false;\n    bool made = true;'),
    ('sheets-failed-join-answers-false', 'sheets', 'rules',
     '    (void)d_sheet_rules_joined(sheet, &out->text, &out->length);\n    return true;',
     '    return d_sheet_rules_joined(sheet, &out->text, &out->length) && out->text != NULL;'),
    ('sheets-linked-rules', 'sheets', 'rules', '    if (linked(sheet)) return d_error(ctx, "SecurityError"',
     '    if (linked(sheet) && false) return d_error(ctx, "SecurityError"'),
    ('sheets-convert-after', 'sheets', 'rules',
     '    if (!d_string(dom, ctx, argv[0], &text)) return JS_EXCEPTION;\n'
     '    if (argc > 1 && JS_ToUint32(ctx, &index, argv[1]) < 0) {\n'
     '        d_string_free(dom, &text);\n        return JS_EXCEPTION;\n    }\n'
     '    struct DSheetRules *r = rules_of(ctx, sheet);\n'
     '    if (r == NULL || sheet_read(ctx, sheet, r) < 0) {\n'
     '        d_string_free(dom, &text);\n        return JS_EXCEPTION;\n    }\n',
     '    struct DSheetRules *r = rules_of(ctx, sheet);\n'
     '    if (r == NULL || sheet_read(ctx, sheet, r) < 0) return JS_EXCEPTION;\n'
     '    if (!d_string(dom, ctx, argv[0], &text)) return JS_EXCEPTION;\n'
     '    if (argc > 1 && JS_ToUint32(ctx, &index, argv[1]) < 0) {\n'
     '        d_string_free(dom, &text);\n        return JS_EXCEPTION;\n    }\n'),
    # A sheet's disabled flag, and a link asked for again (SHEET_RULES.md § 8).
    ('sheets-disabled-same-value-touches', 'sheets', 'rules', '    if (d_sheet_disabled(sheet) == disabled) return 0;\n', ''),
    ('sheets-disabled-untouched', 'sheets', 'rules', '    r->disabled = disabled;\n    sheet_touch(sheet, r);', '    r->disabled = disabled;'),
    ('sheets-disabled-moves-generation', 'sheets', 'rules', '    r->disabled = disabled;\n    sheet_touch(sheet, r);',
     '    r->disabled = disabled;\n    sheet_changed(sheet, r);'),
    ('sheets-disabled-host-never-told', 'sheets', 'rules', '    return sheet != NULL && d_sheet_disabled(sheet);\n}\n\n/* ── Links',
     '    return sheet != NULL && false;\n}\n\n/* ── Links'),
    ('sheets-disabled-adoption-untold', 'sheets', 'adopted', 'text->length, d_sheet_disabled(list->sheets[i])};', 'text->length, false};'),
    ('sheets-disabled-option-ignored', 'sheets', 'adopted', '    *disabled = set > 0;\n', ''),
    ('sheets-disabled-option-any-value', 'sheets', 'adopted', '    if (!JS_IsObject(argv[0])) {\n        JS_ThrowTypeError(ctx, "CSSStyleSheet\'s',
     '    if (false) {\n        JS_ThrowTypeError(ctx, "CSSStyleSheet\'s'),
    ('sheets-style-enabling-makes-a-sheet', 'sheets', 'sheets', '    if (sheet == NULL && !disabled) return JS_UNDEFINED;\n', ''),
    ('sheets-style-disabled-out-of-tree', 'sheets', 'sheets', '    if (!associated(node)) return set ? JS_UNDEFINED : JS_FALSE;\n', ''),
    ('sheets-link-disabled-keeps', 'sheets', 'rules', 'if (os64_streq(name, "disabled") || !os64_page_names_sheet(node)) return true;',
     'if (!os64_page_names_sheet(node) && !os64_streq(name, "disabled")) return true;'),
    ('sheets-link-unnamed-keeps', 'sheets', 'rules', 'if (os64_streq(name, "disabled") || !os64_page_names_sheet(node)) return true;',
     'if (os64_streq(name, "disabled")) return true;'),
    ('sheets-link-same-href-makes', 'sheets', 'rules',
     '    return os64_strlen(now->value) != change->attr_old_len ||\n           os64_memcmp(now->value, change->attr_old, change->attr_old_len) != 0;',
     '    return true;'),
    ('sheets-link-type-keeps', 'sheets', 'rules', 'if (!os64_streq(name, "href") && !os64_streq(name, "type")) return false;',
     'if (!os64_streq(name, "href")) return false;'),
    ('sheets-link-put-on-is-enabling', 'sheets', 'rules', '        change->attr_old == NULL || !os64_streq(change->attr_name, "disabled") ||\n        os64_html_attr_ns(change->target, NULL, "disabled") != NULL)',
     '        !os64_streq(change->attr_name, "disabled"))'),
    ('sheets-link-enabled-first-version-kept', 'sheets', 'rules',
     '    if (i == dom->nlinks_enabled) dom->nlinks_enabled++;\n    dom->links_enabled[i] =',
     '    if (i != dom->nlinks_enabled) return;\n    dom->nlinks_enabled++;\n    dom->links_enabled[i] ='),
    ('sheets-link-enabled-any-link', 'sheets', 'rules', '        if (dom->links_enabled[i].node == link) return', '        if (link != NULL) return'),
    # The members other browsers have (MEMBERS.md). Slice 0: Document's
    # location refuses a receiver that is not a document.
    ('members-location-any-receiver', 'members', 'window',
     'if (node == NULL || node->kind != OS64_HTML_DOCUMENT || !d_same_cluster(entry->dom, dom))',
     'if (false)'),
    ('members-location-document-as-window', 'members', 'window',
     'd_accessor(dom, ctx, document_prototype, "location", location_property, LOCATION_OF_DOCUMENT, true) < 0',
     'd_accessor(dom, ctx, document_prototype, "location", location_property, LOCATION_OF_WINDOW, true) < 0'),
    # Slice 1: the style object's names are its own, by Chrome's shape.
    ('members-style-undrawn-any-agent', 'members', 'style',
     '} else if (found != NULL && found->undrawn && dom->chrome_major != 0) {',
     '} else if (found != NULL && found->undrawn) {'),
    ('members-style-null-is-text', 'members', 'style',
     'if (!JS_IsNull(value) && !d_string(dom,ctx,value,&text)) return -1;',
     'if (!d_string(dom,ctx,value,&text)) return -1;'),
    ('members-style-undrawn-keeps', 'members', 'style',
     'if (key->kind == D_STYLE_DRAWN && d_reactions_push(dom,ctx) == 0) {\n        Store store = store_of(dom,entry);\n        result = write(&store,ctx,garb_prop_name_at(key->at),',
     'if (key->kind != D_STYLE_NONE && d_reactions_push(dom,ctx) == 0) {\n        Store store = store_of(dom,entry);\n        result = write(&store,ctx,garb_prop_name_at(key->at),'),
    ('members-style-modern-ignored', 'members', 'style',
     '} else if (found != NULL && !found->undrawn && (dom->options.modern || !kDrawn[found->at].modern)) {',
     '} else if (found != NULL && !found->undrawn) {'),
    ('members-style-listed-unmerged', 'members', 'style',
     'const char *take = a != NULL && (b == NULL || os64_strcmp(a,b) < 0) ? a : b;',
     'const char *take = a != NULL ? a : b;'),
    ('members-style-index-quiet', 'members', 'style',
     'JS_PROP_HAS_VALUE | (flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT)));\n        return name_write(entry,ctx,&key,value);',
     'JS_PROP_HAS_VALUE);\n        return name_write(entry,ctx,&key,value);'),
    ('members-style-any-receiver', 'members', 'style',
     'bool own = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object);\n    if (own && key.kind != D_STYLE_NONE) {',
     'bool own = true;\n    if (own && key.kind != D_STYLE_NONE) {'),
    ('members-style-define-ordinary', 'members', 'style',
     'return flags & JS_PROP_HAS_VALUE ? name_write(entry,ctx,&key,value) : 1;',
     'return JS_DefineProperty(ctx,object,atom,value,getter,setter,flags | JS_PROP_NO_EXOTIC);'),
    ('members-style-computed-not-asked', 'members', 'style',
     'if (entry == NULL && JS_GetOpaque(self,dom->computed_class) != NULL) {',
     'if (false) {'),
    ('members-style-set-deferred', 'members', 'style',
     'if (key->kind == D_STYLE_DRAWN && d_reactions_push(dom,ctx) == 0) {\n        Store store = store_of(dom,entry);\n        result = write(&store,ctx,garb_prop_name_at(key->at),text.data != NULL ? text.data : "","");\n        if (d_reactions_pop(dom,ctx) < 0 && !JS_IsException(result)) {',
     'if (key->kind == D_STYLE_DRAWN) {\n        Store store = store_of(dom,entry);\n        result = write(&store,ctx,garb_prop_name_at(key->at),text.data != NULL ? text.data : "","");\n        if (false) {'),
    ('members-computed-set-kept', 'members', 'view',
     '        d_error(ctx, "NoModificationAllowedError", READ_ONLY);\n        return -1;\n    }\n    if (own && key.kind == D_STYLE_INDEX)',
     '        return 1;\n    }\n    if (own && key.kind == D_STYLE_INDEX)'),
    ('members-computed-undrawn-read', 'members', 'view',
     ': key.kind == D_STYLE_DRAWN ? computed_name(c->dom, ctx, c, key.at) : JS_NewString(ctx, "");',
     ': computed_name(c->dom, ctx, c, key.at);'),
    # A set through another receiver (Codex round 1, Chrome 159's answers):
    # a present index stands as writable data, so the chain is not asked
    # and the receiver's own property decides; a name never writes the
    # declaration it was not set on.
    ('members-style-present-index-asks-chain', 'members', 'style',
     'if (present) return d_style_set_on_receiver(ctx,entry->dom->index_guard->value,atom,value,receiver,flags);',
     'if (false) return d_style_set_on_receiver(ctx,entry->dom->index_guard->value,atom,value,receiver,flags);'),
    ('members-computed-present-index-asks-chain', 'members', 'view',
     'if (present) return d_style_set_on_receiver(ctx, c->dom->index_guard->value, atom, value, receiver, flags);',
     'if (false) return d_style_set_on_receiver(ctx, c->dom->index_guard->value, atom, value, receiver, flags);'),
    ('members-set-on-receiver-unread', 'members', 'style',
     'bool refused = (desc.flags & JS_PROP_GETSET) || !(desc.flags & JS_PROP_WRITABLE);',
     'bool refused = false;'),
    # With no prototype, a define over whatever the receiver holds.
    ('members-style-no-prototype-defines', 'members', 'style',
     '        return d_style_set_on_receiver(ctx,entry != NULL ? entry->dom->index_guard->value : JS_UNDEFINED,atom,\n'
     '                                       value,receiver,flags);',
     '        return JS_DefineProperty(ctx,receiver,atom,value,JS_UNDEFINED,JS_UNDEFINED,JS_PROP_C_W_E |\n'
     '                                 JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE |\n'
     '                                 JS_PROP_HAS_CONFIGURABLE | (flags & JS_PROP_THROW));'),
    ('members-computed-no-prototype-defines', 'members', 'view',
     '        return d_style_set_on_receiver(ctx, c != NULL ? c->dom->index_guard->value : JS_UNDEFINED, atom, value,\n'
     '                                       receiver, flags);',
     '        return JS_DefineProperty(ctx, receiver, atom, value, JS_UNDEFINED, JS_UNDEFINED, JS_PROP_C_W_E |\n'
     '                                 JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE |\n'
     '                                 JS_PROP_HAS_CONFIGURABLE | (flags & JS_PROP_THROW));'),
    ('members-computed-any-receiver', 'members', 'view',
     'bool own = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object);\n    if (own && key.kind != D_STYLE_NONE && !computed_open(ctx, c)) return -1;',
     'bool own = true;\n    if (own && key.kind != D_STYLE_NONE && !computed_open(ctx, c)) return -1;'),
    # The cold read: a name an accessor shadows is listed once, both
    # declarations refuse preventExtensions, and a define's attributes
    # change nothing.
    ('members-style-shadow-listed', 'members', 'style',
     'for (int64_t i = 0; listed && i < over; i++) listed = ordinary[i].atom != entries[used].atom;',
     'for (int64_t i = 0; false && i < over; i++) listed = ordinary[i].atom != entries[used].atom;'),
    ('members-style-shadow-unmarked', 'members', 'style',
     'if (result > 0 && key.spelled) entry->style_shadow |= D_STYLE_SHADOWED;',
     'if (false) entry->style_shadow |= D_STYLE_SHADOWED;'),
    ('members-style-shadow-forgets', 'members', 'style',
     'if (!key.spelled) continue;',
     'if (key.kind == D_STYLE_NONE) continue;'),
    ('members-style-over-name-hidden', 'members', 'style',
     'if (!(flags & JS_PROP_HAS_ENUMERABLE)) flags |= JS_PROP_HAS_ENUMERABLE | JS_PROP_ENUMERABLE;',
     ''),
    ('members-style-extensible', 'members', 'style',
     '    (void)ctx; (void)object;\n    return 0;',
     '    (void)ctx; (void)object;\n    return 1;'),
    ('members-style-define-attributes', 'members', 'style',
     'if (key.kind == D_STYLE_INDEX || (key.kind != D_STYLE_NONE && !accessor)) {\n        if ((entry = style_receiver(ctx,object)) == NULL) return -1;',
     'if (key.kind == D_STYLE_INDEX || (key.kind != D_STYLE_NONE && !accessor && (flags & JS_PROP_WRITABLE))) {\n        if ((entry = style_receiver(ctx,object)) == NULL) return -1;'),
    ('members-computed-shadow-unmarked', 'members', 'view',
     'if (result > 0 && key.spelled) c->shadow |= D_STYLE_SHADOWED;',
     'if (false) c->shadow |= D_STYLE_SHADOWED;'),
    ('members-computed-define-asks-nothing', 'members', 'view',
     '                       JS_PROP_HAS_CONFIGURABLE)))\n            return 1;',
     '                       JS_PROP_HAS_CONFIGURABLE)))\n            return 0;'),
    ('members-computed-define-attribute-kept', 'members', 'view',
     'if (!(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE |',
     'if (!(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE |'),
    # Slice 2: a member's brand is its interface; the reflections read as
    # Chrome's; the nonce slot, a script's force async and the aria
    # element reflections keep their rules.
    ('members-brand-unchecked', 'members', 'members',
     '    if (!implements(owner, node, row)) return JS_ThrowTypeError(ctx, "Illegal invocation");',
     '    (void)implements;'),
    ('members-nullable-reads-empty', 'members', 'controls',
     'case K_STRING_NULLABLE: return attr != NULL ? JS_NewString(ctx, attr->value) : JS_NULL;',
     'case K_STRING_NULLABLE: return JS_NewString(ctx, attr != NULL ? attr->value : "");'),
    ('members-null-removes-ignored', 'members', 'members',
     '    if (set && row->null_removes && (JS_IsNull(value) || JS_IsUndefined(value)))\n'
     '        return set_text(owner, ctx, node, row->rule.attribute, NULL);',
     '    (void)set_text;'),
    ('members-nullable-undefined-is-text', 'members', 'controls',
     '(JS_IsNull(value) || JS_IsUndefined(value))) {',
     'JS_IsNull(value)) {'),
    ('members-image-cors-undefined-is-text', 'members', 'canvas_image',
     'if(!argc||JS_IsNull(argv[0])||JS_IsUndefined(argv[0])) {',
     'if(argc&&JS_IsNull(argv[0])) {'),
    ('members-nonce-attribute-keeps-slot', 'members', 'members',
     '        d_free(entry->dom, more->nonce);\n        more->nonce = NULL;\n        more->nonce_set = false;\n        return;',
     '        return;'),
    ('members-nonce-clone-drops', 'members', 'members',
     '        if (d_more_peek(was)->nonce_set) {',
     '        if (false) {'),
    ('members-nonce-clone-asks-own-binding', 'members', 'members',
     'for (size_t i = 0; !any && dom->cluster != NULL',
     'for (size_t i = 0; false && dom->cluster != NULL'),
    ('members-nonce-clone-skips-shadow', 'members', 'members',
     'd_clone_walk_next(from, a), *next_b = d_clone_walk_next(to, b);',
     'd_walk_next(from, a), *next_b = d_walk_next(to, b);'),
    ('members-made-skips-shadow', 'members', 'members',
     'at = d_made_walk_next(made, at))',
     'at = d_walk_next(made, at))'),
    ('members-empty-id-names', 'members', 'members',
     'if (length == 0) return NULL;',
     'if (length == 0 && false) return NULL;'),
    ('members-aria-store-has-prototype', 'members', 'members',
     'JS_NewObjectProto(ctx, JS_NULL)',
     'JS_NewArray(ctx)'),
    ('members-aria-kept-assigned', 'members', 'members',
     'JS_DefinePropertyValueUint32(ctx, kept, held++, weak, JS_PROP_C_W_E)',
     'JS_SetPropertyUint32(ctx, kept, held++, weak)'),
    ('members-namespaced-change-steps', 'members', 'attr',
     'bool steps = a != NULL ? a->ns == NULL :',
     'bool steps = a != NULL ? true :'),
    ('members-nonce-reads-namespaced', 'members', 'members',
     'os64_html_attr_ns(node, NULL, "nonce")',
     'os64_html_attr(node, "nonce")'),
    ('members-element-sequence-unchecked', 'members', 'blob',
     '{ return sequence(dom,ctx,value,max,out,count,SEQ_ELEMENTS); }',
     '{ return sequence(dom,ctx,value,max,out,count,SEQ_ANY); }'),
    ('members-template-not-walked', 'members', 'window',
     'if (walk != WALK_CONNECTS && at->template_contents != NULL) return at->template_contents;',
     ''),
    ('members-force-async-never-set', 'members', 'members',
     'os64_html_set_binding(at, (uint8_t)(at->binding | D_BINDING_FORCE_ASYNC |\n',
     'os64_html_set_binding(at, (uint8_t)(at->binding |\n'),
    ('members-force-async-kept', 'members', 'members',
     '            os64_html_set_binding(node, (uint8_t)(node->binding & ~D_BINDING_FORCE_ASYNC));',
     '            os64_html_set_binding(node, node->binding);'),
    ('members-aria-any-scope', 'members', 'members',
     '    if (element != NULL && in_scope(node, element)) return target;',
     '    if (element != NULL && (in_scope(node, element) || true)) return target;'),
    ('members-aria-list-uncached', 'members', 'members',
     '    if (same) {\n        items_free(dom, ctx, items, count);\n        return cached;',
     '    if (false) {\n        items_free(dom, ctx, items, count);\n        return cached;'),
    ('members-aria-list-repeats', 'members', 'members',
     '        if (again) continue;',
     '        (void)again;'),
    ('members-aria-attribute-keeps-set', 'members', 'members',
     '            more->aria_cleared |= (uint8_t)(1u << (rule->number >> 8));',
     '            (void)more;'),
    ('members-aria-null-keeps-set', 'members', 'members',
     '        if (entry->more != NULL) entry->more->aria_cleared |= (uint8_t)(1u << slot);',
     '        (void)entry;'),
    ('members-color-without-body', 'members', 'members',
     '    return body != NULL && html_is(body, OS64_HTML_TAG_BODY) ? body : NULL;',
     '    return body;'),
    ('members-decodes-unadopted', 'members', 'node',
     '    d_images_adopted(was, root);',
     '    (void)root;'),
    # The HTML family (test_dom_members_html.inc): parseHTMLUnsafe and its
    # document's writes make declarative roots, the setHTMLUnsafe members
    # place what their fragment parse made, getHTML picks the roots it
    # writes, and attachShadow takes a declarative root over.
    ('members-unsafe-parse-allows-roots', 'members', 'implementation',
     'dom->options.shadow_trees ? &kNoRegistry : NULL, &status);',
     'NULL, &status);'),
    ('members-unsafe-parse-marks-writer', 'members', 'implementation',
     '    more->declarative_roots = true;\n',
     '    (void)more;\n'),
    ('members-writer-roots-any-document', 'members', 'implementation',
     'd_more_peek(entry)->declarative_roots && owner->options.shadow_trees ? &kNoRegistry : NULL, &status);',
     '((void)entry, true) && owner->options.shadow_trees ? &kNoRegistry : NULL, &status);'),
    ('members-writer-roots-never', 'members', 'implementation',
     'd_more_peek(entry)->declarative_roots && owner->options.shadow_trees ? &kNoRegistry : NULL, &status);',
     '((void)entry, (const os64_html_declarative_t *)NULL), &status);'),
    ('members-template-mode-ungated', 'members', 'members',
     'false, M_REFLECT, 0, 0, 0, true},',
     'false, M_REFLECT, 0, 0, 0, false},'),
    ('members-fragment-roots-unrefused', 'members', 'content',
     '    return d_custom_name_disables_shadow(opaque, host);',
     '    (void)opaque;\n    (void)host;\n    return false;'),
    ('members-sanitizer-allowed', 'members', 'content',
     '    if (given) {\n        d_error(ctx, "NotSupportedError",',
     '    if ((void)given, false) {\n        d_error(ctx, "NotSupportedError",'),
    ('members-beside-html-allowed', 'members', 'content',
     '    if (*context == NULL || (*context)->kind != OS64_HTML_ELEMENT ||\n'
     '        ((*context)->ns == OS64_HTML_NS_HTML && (*context)->tag == OS64_HTML_TAG_HTML)) {',
     '    if (*context == NULL || (*context)->kind != OS64_HTML_ELEMENT) {'),
    ('members-beside-no-parent-throws', 'members', 'content',
     '    if (*parent == NULL) return 0;',
     '    if (*parent == NULL) return -1;'),
    ('members-serializable-unread', 'members', 'content',
     '        pick.serializable = serializable != 0;',
     '        pick.serializable = false;'),
    ('members-roots-any-fragment', 'members', 'content',
     '                if (root == NULL || os64_html_shadow_host(root) == NULL) {',
     '                if (root == NULL) {'),
    ('members-roots-unsorted', 'members', 'content',
     '            roots_sort(roots, count);\n',
     '            (void)roots_sort;\n'),
    ('members-template-markup-on-template', 'members', 'content',
     '    if (parent == node && node->template_contents != NULL) parent = node->template_contents;\n',
     ''),
    ('members-fragment-roots-never', 'members', 'content',
     '        : dom->options.shadow_trees\n        ? os64_html_parse_fragment_declarative(',
     '        : false\n        ? os64_html_parse_fragment_declarative('),
    ('members-prepend-appends', 'members', 'content',
     'D_INSERT, parent, fragment, parent->first_child); break;',
     'D_APPEND, parent, fragment, NULL); break;'),
    ('members-after-before', 'members', 'content',
     'D_INSERT, parent, fragment, node->next); break;',
     'D_INSERT, parent, fragment, node); break;'),
    ('members-html-element-inside-allowed', 'members', 'content',
     '    else if (magic != D_HTML_SET && host == NULL && node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_HTML) {',
     '    else if (false) {'),
    # A script the HTML family inserts is born started (test_dom_events.inc,
    # the script flags): the events probe counts the scripts connected.
    ('members-scripts-unmarked', 'events', 'content',
     '    if (!options.run && d_script_mark_tree(dom, fragment, true) < 0)\n        d_error(ctx, "QuotaExceededError", "DOM script mark quota exceeded");',
     '    if (false)\n        d_error(ctx, "QuotaExceededError", "DOM script mark quota exceeded");'),
    ('members-attach-declarative-refused', 'members', 'shadow',
     '        if (!os64_html_shadow_declarative(current) || !same)',
     '        if (true || !same)'),
    ('members-attach-mode-unchecked', 'members', 'shadow',
     '        if (!os64_html_shadow_declarative(current) || !same)',
     '        if (!os64_html_shadow_declarative(current) || ((void)same, false))'),
    ('members-attach-stays-declarative', 'members', 'shadow',
     '        os64_html_shadow_undeclare(dom->document, current);\n',
     ''),
    ('members-name-never-disables', 'members', 'custom',
     '    const DDefinition *d = definition_named(dom->custom, element->name);\n    return d != NULL && d->disable_shadow;',
     '    const DDefinition *d = definition_named(dom->custom, element->name);\n    return d != NULL && false;'),
    # The style split (test_dom_view.inc): a longhand read from inside a
    # shorthand, and the shorthand written as the rest of its longhands.
    ('split-read-shorthand-silent', 'scroll', 'style',
     'else if (k >= 0 || count == GARB_DECL_HELD) {',
     'else if (false && (k >= 0 || count == GARB_DECL_HELD)) {'),
    ('split-read-long-value-lost', 'scroll', 'style',
     'held = into == stack ? NULL : into;', 'held = NULL;'),
    # The scroll position is read with the layout the host put off made.
    ('scroll-is-read-before-its-layout', 'scroll', 'view',
     '    if (magic <= V_PAGE_Y_OFFSET) {', '    if (false) {'),
    ('every-view-member-asks-for-the-layout', 'scroll', 'view',
     '    if (magic <= V_PAGE_Y_OFFSET) {', '    if (true) {'),
    ('the-scrolls-layout-is-not-charged', 'scroll', 'view',
     '        dom->view.scroll_current(dom->view.opaque, &cost);\n        d_provider_leave(dom);\n        charge(dom, cost.layouts, cost.elapsed_us);',
     '        dom->view.scroll_current(dom->view.opaque, &cost);\n        d_provider_leave(dom);'),
    ('split-shorthand-as-alias', 'scroll', 'view',
     'if (name_at < 0 || garb_prop_shorthand_at(name_at)) return -1;', 'if (name_at < 0) return -1;'),
    # A background whose split is refused at its image leaves no longhand
    # written before it ("split: a background splits, its attachment kept").
    ('split-refusal-half-written', 'scroll', 'style',
     'if (written != 2) { out->used = mark;return written; }', 'if (written != 2) { (void)mark;return written; }'),
    # With the Modern Web switch off `background` drops its attachment while
    # the writer writes its longhands, so the split's garb_decl_splits test
    # is what keeps it whole ("split, modern off: ...").
    ('split-read-unsplit-answers', 'scroll', 'style',
     'size_t n = k >= 0 && (longhand == GARB_FONT_VARIATION_SETTINGS ||\n                    garb_decl_splits(&parsed.decl,modern_off,sets,count)) ?',
     'size_t n = k >= 0 && (modern_off || true) ?'),
    ('split-unsplit-split', 'scroll', 'style',
     'if (!shared || !garb_decl_splits(d,!store->dom->options.modern,sets,count)) return 1;',
     'if (!shared) return 1;'),
    ('split-important-dropped', 'scroll', 'style',
     'if (important) { os64_memcpy(out->text + out->used,"!important",10);out->used += 10; }', '(void)important;'),
    ('split-past-quota', 'scroll', 'style',
     'if (need > STYLE_MAX || out->used + need > STYLE_MAX) {', 'if (need > STYLE_MAX) {'),
    ('split-never', 'scroll', 'style',
     'else if (valid > 0 && count > 0 && !target.custom)', 'else if (false)'),
    ('split-removal-of-nothing-writes', 'scroll', 'style', 'if (value_len == 0 && !removed) {', 'if (false && !removed) {'),
    ('split-unanswered-leaves-earlier', 'scroll', 'style', 'if (sets_it && n == GARB_WRITE_REFUSED) {', 'if (false) {'),
    ('split-grown-room-past-the-cap', 'scroll', 'style', 'if (need > STYLE_MAX || out->used + need > STYLE_MAX) {',
     'if (out->used + need < out->cap) return true;\n    if (need > STYLE_MAX || out->used + need > STYLE_MAX) {'),
    # The work counter: a check is never reached, or made at every call.
    ('work-threshold-never', 'jobs', 'core', 'if (units < left) {', 'if (units < left || true) {'),
    ('work-always-reads', 'jobs', 'core', 'if (units < left) {', 'if (units < left && false) {'),
    # A call that ends without an answer is not charged: one ending with an
    # exception, or a set the reading refuses.
    ('work-failed-call-uncounted', 'jobs', 'style',
     'if (JS_IsException(result)) { d_work_count(store->work,bytes);return result; }',
     'if (JS_IsException(result)) return result;'),
    ('work-refused-set-uncharged', 'jobs', 'style',
     'result = charged(store,ctx,walked + built.used,result);',
     'if (built.text != NULL) result = charged(store,ctx,walked + built.used,result);'),
    # A computed `transition` from its longhands (view.c transition_value;
    # TRANSITIONS.md § 9).
    ('view-transition-duration-left-out-before-a-delay', 'view', 'view',
     'bool write[5] = {false, !initial[1] || !initial[3], !initial[2], !initial[3], !initial[4]};',
     'bool write[5] = {false, !initial[1], !initial[2], !initial[3], !initial[4]};'),
    ('view-transition-all-always-written', 'view', 'view',
     '        write[0] = !initial[0] || !(write[1] || write[2] || write[3] || write[4]);',
     '        write[0] = true;'),
    ('view-transition-lists-held-at-their-last', 'view', 'view',
     '(void)list_item(text[k], length[k], i % counts[k], &part[k], &part_length[k]);',
     '(void)list_item(text[k], length[k], i < counts[k] ? i : counts[k] - 1, &part[k], &part_length[k]);'),
    ('view-transition-split-inside-an-easing', 'view', 'view',
     "        if (i < length && text[i] == '(') depth++;", "        if (false) depth++;"),
    ('view-transition-items-of-the-durations', 'view', 'view',
     '    for (int32_t i = 0; i < counts[0]; i++) {\n        const char *part[5];',
     '    for (int32_t i = 0; i < counts[1]; i++) {\n        const char *part[5];'),
    ('view-transition-answers-nothing', 'view', 'view',
     '    if (short_is_transition(s)) return transition_value(dom, ctx, text, length);\n',
     '    if (false && short_is_transition(s)) return transition_value(dom, ctx, text, length);\n'),
    # document.all (all.c; LIBDOM.md § Objects and collections). Its names:
    # an id names any element, a name only HTML's "all"-named kinds.
    ('docall-name-kinds-only', 'collections', 'all',
     '    default:\n        return false;\n    }\n}', '    default:\n        return true;\n    }\n}'),
    ('docall-id-names-any', 'collections', 'all',
     '    if (id != NULL && os64_streq(id->value, name)) return true;', '    (void)id;'),
    # Only an array index is an index: no leading zero, nothing from 2^32-1.
    ('docall-index-leading-zero', 'collections', 'all',
     '    if (length == 0 || (text[0] == \'0\' && length != 1)) return false;', '    if (length == 0) return false;'),
    ('docall-index-below-top', 'collections', 'all',
     '        if (index >= UINT32_MAX) return false;\n    }\n    *result', '        if (index > UINT32_MAX) return false;\n    }\n    *result'),
    # Presence is a scan for the first element supplying the name.
    ('docall-supplied-scans', 'collections', 'all',
     '        if (d_all_named_match(query->nodes[i], name)) return true;', '        if (false) return true;'),
    # One element answers itself, two or more a collection.
    ('docall-named-one-element', 'collections', 'all',
     '    if (count == 1) return d_wrap(query->dom, ctx, query->nodes[first]);', '    if (count == 99) return d_wrap(query->dom, ctx, query->nodes[first]);'),
    ('docall-named-two-collection', 'collections', 'all',
     'i < query->count && count < 2; i++)', 'i < query->count && count < 1; i++)'),
    # The keys: indices, then each name once, an array index's name left
    # out, the ordinary own properties and the chain's names left out; the
    # index count taken before the chain runs page code.
    ('docall-keys-index-snapshot', 'collections', 'all',
     '    if (result == 0) result = d_index_names(ctx, indices, &entries, &count);',
     '    if (result == 0) result = d_index_names(ctx, query->count, &entries, &count);'),
    ('docall-keys-array-index-left-out', 'collections', 'all',
     "if (text == NULL || *text == '\\0' || array_index(text, os64_strlen(text), &index)) continue;",
     "if (text == NULL || *text == '\\0' || ((void)index, false)) continue;"),
    ('docall-keys-once', 'collections', 'all',
     'seen = names[k] == atom;', 'seen = false;'),
    ('docall-keys-ordinary-dropped', 'collections', 'all',
     'int own = result == 0 ? JS_GetOwnProperty(ctx, NULL, object, names[k]) : -1;', 'int own = result == 0 ? 0 : -1;'),
    ('docall-keys-ordinary-only-set', 'collections', 'all',
     '    query->ordinary_only = true;', '    query->ordinary_only = false;'),
    ('docall-keys-ordinary-only-cleared', 'collections', 'all',
     '    query->ordinary_only = false;\n    held = kept;', '    held = kept;'),
    ('docall-keys-chain-hides', 'collections', 'all',
     'int shadowed = result == 0 && !JS_IsNull(prototype) ? JS_HasProperty(ctx, prototype, names[k]) : result;',
     'int shadowed = result;'),
    # item(), namedItem() and the call.
    ('docall-item-undefined-absent', 'collections', 'all',
     '    if (argc < 1 || JS_IsUndefined(argv[0])) return JS_NULL;', '    if (argc < 1) return JS_NULL;'),
    ('docall-item-integer-no-string', 'collections', 'all',
     'if (JS_VALUE_GET_TAG(argv[0]) == JS_TAG_INT && JS_VALUE_GET_INT(argv[0]) >= 0) {', 'if (false) {'),
    ('docall-item-index-string', 'collections', 'all',
     '    else if (array_index(text, name.length, &index)) result', '    else if (false) result'),
    ('docall-callable', 'collections', 'all',
     '    return indexed_or_named(query, ctx, argc, argv);\n}\n\n/* A document', '    (void)argc; (void)argv;\n    return JS_NULL;\n}\n\n/* A document'),
    ('docall-named-item-required', 'collections', 'all',
     'if (argc < 1) return JS_ThrowTypeError(ctx, "Missing collection name");', 'if (argc < 1) return JS_NULL;'),
    # The document's object: kept, of its kind, [[IsHTMLDDA]].
    ('docall-same-object', 'collections', 'all',
     '    if (kept != NULL) return JS_DupValue(ctx, kept->entry->value);', '    if (kept != NULL && false) return JS_DupValue(ctx, kept->entry->value);'),
    ('docall-kind-is-all', 'collections', 'all',
     '    query->kind = D_QUERY_DOCUMENT_ALL;\n', ''),
    ('docall-html-dda', 'collections', 'all',
     '    JS_SetIsHTMLDDA(ctx, value);\n', ''),
    # The collections' hooks (collection.c): a name is visible when the
    # chain does not have it, asked before the elements are read, and the
    # query refreshed after.
    ('docall-supplied-all-rules', 'collections', 'collection',
     '    if (query->kind == D_QUERY_DOCUMENT_ALL) return d_all_supplied(query, name);\n', ''),
    ('docall-key-chain-first', 'collections', 'collection',
     'int reserved = JS_IsException(prototype) ? -1 : JS_IsNull(prototype) ? 0 : JS_HasProperty(ctx, prototype, atom);',
     'int reserved = JS_IsException(prototype) ? -1 : 0;'),
    ('docall-own-ordinary-only', 'collections', 'collection',
     '    if (query->ordinary_only) return 0;\n', ''),
    ('docall-own-refresh-after-chain', 'collections', 'collection',
     '        if (query_receiver(ctx, object) != query || !refresh(query, ctx)) {\n            JS_FreeCString(ctx, name);',
     '        if (query_receiver(ctx, object) != query) {\n            JS_FreeCString(ctx, name);'),
    ('docall-own-presence-makes-nothing', 'collections', 'collection',
     '        if (desc == NULL) {\n            bool supplied', '        if (false) {\n            bool supplied'),
    ('docall-own-all-value', 'collections', 'collection',
     'value = query->kind == D_QUERY_DOCUMENT_ALL ? d_all_named(query, ctx, name)', 'value = false ? d_all_named(query, ctx, name)'),
    ('docall-delete-index-in-range', 'collections', 'collection',
     '        return index < query->count ? 0 : 1;', '        return 1;'),
    ('docall-delete-index-refresh', 'collections', 'collection',
     '        if (!refresh(query, ctx)) return -1;\n        return index < query->count ? 0 : 1;', '        return index < query->count ? 0 : 1;'),
    ('docall-delete-unnamed-deletes', 'collections', 'collection',
     '    if (name == NULL) return 1;', '    if (name == NULL) return 0;'),
    ('docall-delete-supplied-refused', 'collections', 'collection',
     '        : named_supplied(query, name) ? 0 : 1;', '        : 1;'),
    ('docall-delete-name-refresh', 'collections', 'collection',
     '    int deleted = query_receiver(ctx, object) != query || !refresh(query, ctx) ? -1', '    int deleted = query_receiver(ctx, object) != query ? -1'),
    ('docall-define-supplied-refused', 'collections', 'collection',
     '        if (supplied)\n            return JS_DefineProperty(', '        if (false && supplied)\n            return JS_DefineProperty('),
    ('docall-define-refreshes', 'collections', 'collection',
     '    int supplied = !refresh(query, ctx) ? -1 : d_all_supplied(query, name) ? 1 : 0;', '    int supplied = d_all_supplied(query, name) ? 1 : 0;'),
    # getBBox, getComputedTextLength, the per-character members,
    # createSVGRect, createSVGPoint, SVGRect and SVGPoint (svg_geometry.c;
    # SVG_MEASURE's slice 1a, SVG_TEXT.md § 9), against a fake measure
    # provider; what a real layout answers is
    # test_yonder_svg_measure_mutants.py's.
    ('measure-bbox-any-svg-element', 'measure', 'svg_geometry',
     '{"getBBox", "SVGGraphicsElement",', '{"getBBox", "SVGElement",'),
    ('measure-create-rect-any-graphics', 'measure', 'svg_geometry',
     'd_name_only_inherits(tag_row(dom, n), "SVGSVGElement")) return JS_ThrowTypeError(ctx, "Illegal invocation");\n    const double zeros[4]',
     'd_name_only_inherits(tag_row(dom, n), "SVGGraphicsElement")) return JS_ThrowTypeError(ctx, "Illegal invocation");\n    const double zeros[4]'),
    ('measure-create-point-any-graphics', 'measure', 'svg_geometry',
     'd_name_only_inherits(tag_row(dom, n), "SVGSVGElement")) return JS_ThrowTypeError(ctx, "Illegal invocation");\n    const double zeros[2]',
     'd_name_only_inherits(tag_row(dom, n), "SVGGraphicsElement")) return JS_ThrowTypeError(ctx, "Illegal invocation");\n    const double zeros[2]'),
    ('measure-created-point-not-zeros', 'measure', 'svg_geometry', 'const double zeros[2] = {0, 0};', 'const double zeros[2] = {0, 1};'),
    ('measure-inherits-own-row-only', 'measure', 'name_only',
     '        row = kRows[row].parent != NULL ? d_name_only_row(kRows[row].parent) : -1;', '        row = -1;'),
    # Doubles held, and every conversion to the storage a double's.
    ('measure-floats-held-as-doubles', 'measure', 'svg_geometry', 'typedef float SvgFloat;', 'typedef double SvgFloat;'),
    ('measure-rect-takes-past-halfway', 'measure', 'svg_geometry', 'fabs(v) >= 0x1.ffffffp+127', 'fabs(v) >= 0x1p+128'),
    ('measure-rect-takes-non-finite', 'measure', 'svg_geometry', '!(!isfinite(v) || fabs(v)', '!(false || fabs(v)'),
    ('measure-rect-unbranded-read', 'measure', 'svg_geometry',
     '    if (r == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");\n    int which',
     '    if (r == NULL) return JS_UNDEFINED;\n    int which'),
    ('measure-float-wrong-slot', 'measure', 'svg_geometry', '    f[which] = (SvgFloat)v;', '    f[which ^ 1] = (SvgFloat)v;'),
    ('measure-rect-read-only', 'measure', 'svg_geometry',
     'd_accessor(dom,ctx,rect,kRectNames[i],svg_rect_member,i,true)', 'd_accessor(dom,ctx,rect,kRectNames[i],svg_rect_member,i,false)'),
    ('measure-no-provider-zeros', 'measure', 'svg_geometry',
     'return d_error(ctx, "InvalidStateError", "No SVG geometry provider");', 'return JS_UNDEFINED;'),
    ('measure-refusal-answered', 'measure', 'svg_geometry',
     '    if (result != OS64_GEOMETRY_OK)\n        return d_error(ctx,', '    if (false)\n        return d_error(ctx,'),
    ('measure-limit-not-quota', 'measure', 'svg_geometry',
     'result == OS64_GEOMETRY_LIMIT || result == OS64_GEOMETRY_NO_MEMORY ? "QuotaExceededError"', 'false ? "QuotaExceededError"'),
    ('measure-box-crossed', 'measure', 'svg_geometry',
     'const double box[4] = {answer.x, answer.y,', 'const double box[4] = {answer.y, answer.x,'),
    ('measure-created-rect-not-zeros', 'measure', 'svg_geometry',
     'const double zeros[4] = {0, 0, 0, 0};', 'const double zeros[4] = {0, 0, 0, 1};'),
    ('measure-length-a-double', 'measure', 'svg_geometry',
     'case TEXT_SUBSTRING: return JS_NewFloat64(ctx, (double)(float)a.length);',
     'case TEXT_SUBSTRING: return JS_NewFloat64(ctx, a.length);'),
    ('measure-text-any-svg-element', 'measure', 'svg_geometry',
     'if (!d_name_only_inherits(tag_row(dom, n), how->brand))', 'if (!d_name_only_inherits(tag_row(dom, n), "SVGElement"))'),
    ('measure-arguments-optional', 'measure', 'svg_geometry',
     '    if (!svg_arity(ctx, argc, distance ? 1 : how->indices, how->name, how->brand)) return JS_EXCEPTION;\n', ''),
    ('measure-count-unconverted', 'measure', 'svg_geometry', 'for (int i = 0; i < how->indices; i++)', 'for (int i = 0; i < how->indices && i < 1; i++)'),
    ('measure-point-unread', 'measure', 'svg_geometry', '    if (how->point) {', '    if (false) {'),
    ('measure-index-past-answered', 'measure', 'svg_geometry',
     'how->ask == OS64_DOM_SVG_SUBSTRING) && a.none)', 'how->ask == OS64_DOM_SVG_SUBSTRING) && false)'),
    ('measure-start-is-end', 'measure', 'svg_geometry', 'case TEXT_START: return svg_point_new(ctx, a.start);',
     'case TEXT_START: return svg_point_new(ctx, a.end);'),
    ('measure-extent-crossed', 'measure', 'svg_geometry', 'const double box[4] = {a.x, a.y, a.width, a.height};',
     'const double box[4] = {a.x, a.y, a.height, a.width};'),
    ('measure-hit-off-by-one', 'measure', 'svg_geometry', 'case TEXT_AT: return JS_NewInt32(ctx, a.at);',
     'case TEXT_AT: return JS_NewInt32(ctx, a.at + 1);'),
    ('measure-select-unchecked', 'measure', 'svg_geometry',
     '[TEXT_SELECT] = {"selectSubString", "SVGTextContentElement", OS64_DOM_SVG_SUBSTRING, 2, false}',
     '[TEXT_SELECT] = {"selectSubString", "SVGTextContentElement", OS64_DOM_SVG_COUNT, 2, false}'),
    ('measure-point-unbranded-read', 'measure', 'svg_geometry',
     '    if (p == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");\n    int which',
     '    if (p == NULL) return JS_UNDEFINED;\n    int which'),
    ('measure-point-read-only', 'measure', 'svg_geometry',
     'd_accessor(dom,ctx,point,kPointNames[i],svg_point_member,i,true)', 'd_accessor(dom,ctx,point,kPointNames[i],svg_point_member,i,false)'),
    ('measure-matrix-transform-accepts', 'measure', 'svg_geometry',
     '    SvgMatrix *x = svg_matrix_argument(ctx, argc, argv, "matrixTransform", "SVGPoint");',
     '    if (argc > 0 && svg_matrix_of(argv[0]) == NULL) return JS_DupValue(ctx, self);\n'
     '    SvgMatrix *x = svg_matrix_argument(ctx, argc, argv, "matrixTransform", "SVGPoint");'),
    # The outline's members and pathLength's object.
    ('measure-stroke-nowhere-asked', 'measure', 'svg_geometry',
     '        if (how->ask == OS64_DOM_SVG_STROKE && (!isfinite(p[0]) || !isfinite(p[1]))) return JS_UNDEFINED;\n', ''),
    ('measure-outline-none-is-zero', 'measure', 'svg_geometry', 'return a.none ? d_error(', 'return false ? d_error('),
    ('measure-outline-empty-answered', 'measure', 'svg_geometry', 'if (a.none || a.empty)', 'if (a.none)'),
    ('measure-outline-length-a-double', 'measure', 'svg_geometry',
     '                      : JS_NewFloat64(ctx, (double)(float)a.length);', '                      : JS_NewFloat64(ctx, a.length);'),
    ('measure-number-made-each-read', 'measure', 'svg_geometry', '    more->path_length = entry;\n', ''),
    ('measure-number-in-the-caller', 'names','svg_geometry', '    dom = owner->dom;\n    os64_js_outcome_t access;',
     '    os64_js_outcome_t access;'),
    ('measure-number-keeps-zeros', 'measure', 'svg_geometry', "while (s[length - 1] == '0') length--;", ''),
    ('measure-number-non-finite-written', 'measure', 'svg_geometry', '        if (!svg_float_finite(v))\n            return JS_ThrowTypeError(ctx, "Failed to set',
     '        if (false)\n            return JS_ThrowTypeError(ctx, "Failed to set'),
]

# Runtime output is bounded independently of compiler object sizes. Never read
# a mutant's unbounded log into memory; a timeout/signal alone is not a catch.
# A catch is a failed exit whose log carries a failed check, a sanitizer's
# report, the engine's own invariant line (libjs's assert: a collection
# that met a reference count a broken mark function left wrong), or one of
# libhtml's lifetime fatals (a group or document freed with a parser still
# open, a node released that nothing holds: a hold some wrapper or collection
# should have taken).
def child_limits():
    resource.setrlimit(resource.RLIMIT_FSIZE, (8*1024*1024, 8*1024*1024))
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))

if args.only:
    mutants=[m for m in mutants if args.only in m[0]]
else:
    chosen='realms' if args.realms else 'reclaim' if args.reclaim else 'events' if args.events else 'turn' if args.turn else 'fullscreen' if args.fullscreen else 'mse' if args.mse else 'messages' if args.messages else 'made' if args.made else 'birth' if args.birth else 'methods' if args.methods else 'sheets' if args.sheets else 'names' if args.names else 'members' if args.members else 'view' if args.view else 'collections' if args.collections else 'measure' if args.measure else 'base'
    mutants=[m for m in mutants if m[1]==chosen]

def mode_of(m): return args.probe or PROBES[m[1]]

# The objects: given, or built once in this TMPDIR and found there again.
# Built here, the suite has run its own probe on them (SUITE's arguments).
suite_probes=set()
if args.objects is None:
    tmp=pathlib.Path(os.environ.get('TMPDIR') or tempfile.gettempdir())
    note=tmp/'os64-dom-mutants-objects'
    kept=pathlib.Path(note.read_text().strip()) if note.exists() else None
    if kept is None or not (kept/'sanitized-core-probe').exists():
        with (args.logs/'objects.log').open('w') as log:
            built=subprocess.run(['bash','-c',SUITE],cwd=root,env=dict(os.environ,DOM_HOST_KEEP='1'),
                                 stdout=log,stderr=subprocess.STDOUT,timeout=SUITE_TIMEOUT)
        said=[l for l in (args.logs/'objects.log').read_text(errors='replace').splitlines()
              if l.startswith('DOM host artifacts: ')]
        if built.returncode or not said: raise SystemExit(f'the DOM host suite did not build its objects; see {args.logs}/objects.log')
        # The line names the folder, then says in parentheses when it is swept.
        kept=pathlib.Path(said[-1].split(': ',1)[1].split(' (',1)[0])
        note.write_text(str(kept))
        suite_probes={' '.join(shlex.split(SUITE)[2:])}
    args.objects=kept

# Every probe the chosen mutants run is run once unmutated first, and one
# that fails stops the run: a probe already failing would read every mutant
# as caught. The one exception is a probe the suite passed in this run while
# building the objects. Objects given or found again were built by some
# earlier run on some earlier tree, so their suite covers nothing here.
for mode in sorted({mode_of(m) for m in mutants} - suite_probes):
    with (args.logs/f'baseline{mode}.log').open('w') as log:
        result=subprocess.run(['timeout',PROBE_SECONDS,str(args.objects/'sanitized-core-probe'),mode],stdout=log,stderr=log,preexec_fn=child_limits)
    if result.returncode: raise SystemExit(f'host baseline {mode} failed; no mutants run')

flags=['-O2','-g','-std=gnu11','-Wall','-Wextra','-Werror','-ffreestanding','-fno-builtin','-fno-tree-loop-distribute-patterns','-fno-stack-protector','-DOS64_JS_TARGET','-fsanitize=address,undefined','-fno-sanitize-recover=all']
for directory in ['libway/include','libsvg/include','libcanvas/include','libdraw2d/include','libpng/include','libxml/include','libmath/include','libjs/port','libjs/include','libdom/include','libdom','libgarb/include','libhtml/include','libpage/include','libpage/upstream/ryu','libos64/include']:
    flags+=['-I'+str(root/'userland'/directory)]
flags+=['-I'+str(root/'abi/include'),'-isystem',str(root/'userland/obj/js/upstream')]
flags+=['-Dd_alloc=dom_host_private_alloc','-Dos64_malloc=dom_host_malloc','-Dos64_calloc=dom_host_calloc','-Dos64_realloc=dom_host_realloc','-Dos64_free=dom_host_free','-Dos64_malloc_size=dom_host_malloc_size']
raw=subprocess.check_output(['make','-s','-C',str(root/'userland'),'math-host-flags'],text=True)
maths=[]
for line in raw.splitlines():
    if line.startswith('MATH_OBJS='): maths=shlex.split(line.split('=',1)[1])[0].split()
objects=sorted(args.objects.glob('*.o'))
# A mutant links the sanitized probe's objects: the target profile's flag is
# the other probe's, and the two define the same name.
objects=[p for p in objects if p.name not in ('userland_libos64_str.c.o','profile-target.o')]
objects.append(args.objects/'userland_libos64_str.c.o-local')
if not (args.objects/'engine-quickjs.o').exists(): raise SystemExit('fully sanitized baseline objects required')
# Each verdict is said on a line of its own as the runner reads it
# (`name: caught`, `name: MISSED`, `name: did not build`).
caught=compiled=0
with tempfile.TemporaryDirectory(prefix='os64-dom-mutants.') as directory:
    directory=pathlib.Path(directory)
    for name,group,unit,old,new in mutants:
        run_mode=mode_of((name,group))
        page_unit=unit.removeprefix('page-') if unit.startswith('page-') else None
        source=(root/'userland'/('libpage' if page_unit else 'libdom')/f'{page_unit or unit}.c').read_text()
        if source.count(old)!=1:
            print(f'ANCHOR ERROR {name}: {source.count(old)} matches\n{name}: did not build',flush=True);continue
        path=directory/f'{name}.c';path.write_text(source.replace(old,new))
        obj=directory/f'{name}.o';binary=directory/name
        with (args.logs/f'{name}.log').open('w') as log:
            unit_flags=['-I'+str(root/'userland/libpage'),*flags[:-6]] if page_unit else flags
            result=subprocess.run(['cc',*unit_flags,'-c',str(path),'-o',str(obj)],stdout=log,stderr=log)
            if result.returncode: print(f'COMPILE ERROR {name}\n{name}: did not build',flush=True);continue
            replaced=f'userland_libpage_{page_unit}.c.o' if page_unit else f'dom-{unit}.o'
            selected=[p for p in objects if p.name!=replaced]
            result=subprocess.run(['cc','-fsanitize=address,undefined','-pthread','-Wl,-z,noexecstack','-Wl,--wrap=d_location_exotic_install','-Wl,--wrap=d_window_named_prototype','-Wl,--wrap=os64_html_iframe_birth_owed',*maths,*map(str,selected),str(obj),'-o',str(binary)],cwd=root,stdout=log,stderr=log)
            if result.returncode: print(f'LINK ERROR {name}\n{name}: did not build',flush=True);continue
            compiled+=1
            result=subprocess.run(['timeout',PROBE_SECONDS,str(binary),run_mode],stdout=log,stderr=log,preexec_fn=child_limits)
            if result.returncode==124:
                print(f'TIMEOUT {name} (not counted)\n{name}: MISSED',flush=True);continue
            log.flush()
            with (args.logs/f'{name}.log').open('rb') as evidence:
                excerpt=evidence.read(128*1024).decode('utf-8', errors='replace')
            recognized=result.returncode and any(mark in excerpt for mark in
                ['FAIL:', 'ERROR: AddressSanitizer', 'runtime error:', 'engine invariant failure:',
                 'libhtml: group freed with live borrowers', 'libhtml: a document was freed while',
                 'libhtml: release of a node that is not held'])
            if recognized:
                caught+=1;print(f'CAUGHT {name}\n{name}: caught',flush=True)
            else: print(f'NOT CAUGHT {name} (exit {result.returncode})\n{name}: MISSED',flush=True)
print(f'DOM mutants: {caught} caught / {compiled} compiling / {len(mutants)} proposed; logs {args.logs}')
raise SystemExit(0 if caught==compiled==len(mutants) else 1)
