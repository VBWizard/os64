#include "internal.h"
#include <os64/fmt.h>

/* THE TRUSTED TYPES CHECK (docs/design/pending/TRUSTED_TYPES.md § 5): what a
 * sink does with a value that is not of its kind where the deciding
 * document's policies require one, the securitypolicyviolation event a
 * refusal raises, the policies a document's `<meta>` elements add, and the
 * text a script is known to have been given.
 *
 * The list is the deciding document's (os64_dom_t's `policies`), fixed by
 * the sink before anything runs. A value is converted, the document's
 * default policy is asked, and only when it does not answer is the list
 * read, as it stands THEN: a `<meta>` policy the callback added counts for
 * the sink that called it. Every policy in it that requires raises an event
 * of its own; one that is enforced refuses the value.
 *
 * Nothing learned before the callback is used after it but the deciding
 * document's binding, which outlives the script that is running. */

/* ── The violation event ───────────────────────────────────────────── */

/* A violation, whole, until its task fires: every field copied, since the
 * policy, the script and the document's address may each go first. */
typedef struct {
    os64_dom_t *dom;
    uint32_t epoch;             /* the document's (os64_dom_t's trusted_epoch) */
    bool enforce, requires;     /* requires: the directive, else trusted-types */
    uint16_t status;
    uint32_t line, column;
    struct { size_t at, length; } text[5];
    char bytes[];
} DViolation;
enum { V_DOCUMENT, V_REFERRER, V_POLICY, V_SOURCE, V_SAMPLE };

static void violation_release(void *native)
{
    DViolation *violation = native;
    d_free(violation->dom, violation);
}

static JSValue violation_event(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    const DViolation *v = arg;
    const char *directive = v->requires ? "require-trusted-types-for" : "trusted-types";
    #define V_TEXT(which) JS_NewStringLen(ctx, v->bytes + v->text[which].at, v->text[which].length)
    JSValue fields[D_SPVE_FIELDS] = {
        [D_SPVE_DOCUMENT_URI] = V_TEXT(V_DOCUMENT), [D_SPVE_REFERRER] = V_TEXT(V_REFERRER),
        [D_SPVE_BLOCKED_URI] = JS_NewString(ctx, v->requires ? "trusted-types-sink" : "trusted-types-policy"),
        [D_SPVE_VIOLATED_DIRECTIVE] = JS_NewString(ctx, directive),
        [D_SPVE_EFFECTIVE_DIRECTIVE] = JS_NewString(ctx, directive),
        [D_SPVE_ORIGINAL_POLICY] = V_TEXT(V_POLICY),
        [D_SPVE_DISPOSITION] = JS_NewString(ctx, v->enforce ? "enforce" : "report"),
        [D_SPVE_SOURCE_FILE] = V_TEXT(V_SOURCE), [D_SPVE_STATUS_CODE] = JS_NewInt32(ctx, v->status),
        [D_SPVE_LINE_NUMBER] = JS_NewUint32(ctx, v->line), [D_SPVE_COLUMN_NUMBER] = JS_NewUint32(ctx, v->column),
        [D_SPVE_SAMPLE] = V_TEXT(V_SAMPLE),
    };
    #undef V_TEXT
    return d_spve_event_new(dom, ctx, fields);
}

/* Its task: heard at the document it was raised for, and a worker's at its
 * global. One whose document has gone, or whose window shows another now,
 * is heard by nobody. */
static void violation_run(os64_dom_t *dom, void *native, os64_js_outcome_t *outcome)
{
    const DViolation *violation = native;
    if (!d_delivery_active(dom) || d_window_gone(dom) || violation->epoch != dom->trusted_epoch) return;
    (void)d_host_dispatch(dom, dom->document != NULL ? dom->document->document : NULL, NULL,
                          "securitypolicyviolation", violation_event, native, NULL, outcome);
}

/* An address as a report may show it (CSP3's "strip URL for use in
 * reports"): its scheme alone unless it is an http or https one, and that
 * without its fragment. Chrome shows a source file without its query too,
 * and so do we (`source`; chrome_hand_where.txt). The length of `url` to
 * show. */
static size_t report_address(const char *url, bool source)
{
    size_t scheme = 0, length = 0;
    while (url[scheme] != '\0' && url[scheme] != ':') scheme++;
    bool web = (scheme == 4 && os64_memcmp(url, "http", 4) == 0) || (scheme == 5 && os64_memcmp(url, "https", 5) == 0);
    if (!web) return scheme;
    while (url[length] != '\0' && url[length] != '#' && !(source && url[length] == '?')) length++;
    return length;
}

#define SAMPLE_UNITS 40
#define SAMPLE_BYTES (3 * SAMPLE_UNITS)

/* The first SAMPLE_UNITS UTF-16 units of `text` past its leading white
 * space, into `out` (SAMPLE_BYTES of it): the bytes written. A pair cut in
 * half is U+FFFD (D12). */
static size_t sample_cut(const char *text, size_t length, char *out)
{
    size_t at = 0, wrote = 0;
    while (at < length && (text[at] == ' ' || (text[at] >= '\t' && text[at] <= '\r'))) at++;
    for (int units = 0; units < SAMPLE_UNITS && at < length;) {
        unsigned char lead = (unsigned char)text[at];
        size_t size = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        if (size > length - at) break;
        if (size == 4 && units + 1 == SAMPLE_UNITS) {
            os64_memcpy(out + wrote, "\xef\xbf\xbd", 3);
            return wrote + 3;
        }
        os64_memcpy(out + wrote, text + at, size);
        wrote += size;
        at += size;
        units += size == 4 ? 2 : 1;
    }
    return wrote;
}

/* One violation of `policy` queued for the document `dom` shows: of
 * require-trusted-types-for with `sink` and the refused text, or, with no
 * sink, of trusted-types with the refused name. False when there was no
 * memory for it: the event is lost and what was decided stands. */
static bool violation_queue(os64_dom_t *dom, JSContext *ctx, const way_csp_policy_t *policy, const char *sink,
                            const char *text, size_t length)
{
    char sample[64 + SAMPLE_BYTES];
    size_t sampled = 0;
    if (sink != NULL) sampled = (size_t)os64_snprintf(sample, sizeof(sample) - SAMPLE_BYTES, "%s|", sink);
    /* What a constructor assembled is shown from its parameters on. */
    if (sink != NULL && os64_streq(sink, "Function")) {
        size_t skip = 1;
        while (skip < length && text[skip] != '(') skip++;
        text += skip;
        length -= skip;
    }
    sampled += sample_cut(text, length, sample + sampled);
    uint32_t line, column;
    const char *source = d_running_place(dom, ctx, &line, &column);
    const char *address = dom->url != NULL ? dom->url : "about:blank";
    const char *referrer = dom->referrer != NULL ? dom->referrer : "";
    struct { const char *text; size_t length; } from[] = {
        [V_DOCUMENT] = {address, report_address(address, false)}, [V_REFERRER] = {referrer, os64_strlen(referrer)},
        [V_POLICY] = {policy->text, policy->text_len}, [V_SOURCE] = {source, report_address(source, true)},
        [V_SAMPLE] = {sample, sampled},
    };
    size_t size = 0;
    for (size_t i = 0; i < sizeof(from) / sizeof(from[0]); i++) size += from[i].length;
    DViolation *violation = d_alloc(dom, sizeof(*violation) + size);
    if (violation == NULL) return false;
    *violation = (DViolation){.dom = dom, .epoch = dom->trusted_epoch, .enforce = policy->enforce,
                              .requires = sink != NULL, .status = dom->options.response_status,
                              .line = line, .column = column};
    size_t at = 0;
    for (size_t i = 0; i < sizeof(from) / sizeof(from[0]); i++) {
        violation->text[i].at = at;
        violation->text[i].length = from[i].length;
        if (from[i].length != 0) os64_memcpy(violation->bytes + at, from[i].text, from[i].length);
        at += from[i].length;
    }
    if (d_message_native(dom, "securitypolicyviolation", violation_run, violation, violation_release)) return true;
    violation_release(violation);
    return false;
}

static void violation_raise(os64_dom_t *dom, JSContext *ctx, const way_csp_policy_t *policy, const char *sink,
                            const char *text, size_t length)
{
    if (violation_queue(dom, ctx, policy, sink, text, length)) return;
    if (dom->options.broken != NULL && d_provider_enter(dom)) {
        dom->options.broken(dom->options.host_opaque,
                            "A Trusted Types violation's event was lost: there was no memory for it");
        d_provider_leave(dom);
    }
}

/* ── The check ─────────────────────────────────────────────────────── */

/* Each requiring policy of `judge`'s list raises its event for `text`
 * refused by `sink`; whether one of them is enforced. The list read is the
 * one in hand when this is called, held, since no event runs here. */
static bool refuse(os64_dom_t *judge, JSContext *ctx, const char *sink, const char *text, size_t length)
{
    way_csp_list_t *list = way_csp_hold(judge->policies);
    way_csp_policy_t policy;
    bool enforced = false;
    for (size_t i = 0; way_csp_at(list, i, &policy); i++) {
        if (!policy.requires) continue;
        violation_raise(judge, ctx, &policy, sink, text, length);
        enforced = enforced || policy.enforce;
    }
    way_csp_release(list);
    return enforced;
}

DTrustedVerdict d_trusted_judge(os64_dom_t *judge, JSContext *ctx, JSValueConst text, DTrustedKind kind,
                                const char *sink, JSValue *answer, DTrustedDefault *how)
{
    *how = d_trusted_default(judge, ctx, kind, text, sink, answer);
    if (*how == D_DEFAULT_THREW) return D_TRUSTED_FAILED;
    if (*how == D_DEFAULT_ANSWERED) return D_TRUSTED_TAKEN;
    size_t length;
    const char *bytes = JS_ToCStringLen(ctx, &length, text);
    if (bytes == NULL) return D_TRUSTED_FAILED;
    bool refused = refuse(judge, ctx, sink, bytes, length);
    JS_FreeCString(ctx, bytes);
    if (refused) return D_TRUSTED_REFUSED;
    *answer = JS_DupValue(ctx, text);
    return D_TRUSTED_TAKEN;
}

/* A TypeError of `sink`'s member, its reason `reason`. */
static JSValue sink_failed(JSContext *ctx, const DTrustedSink *sink, const char *reason)
{
    if (sink->verb == D_SINK_CALL) return d_failed_to(ctx, sink->member, sink->interface, reason);
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8) return JS_ThrowTypeError(ctx, "%s", reason);
    if (sink->verb == D_SINK_CONSTRUCT)
        return JS_ThrowTypeError(ctx, "Failed to construct '%s': %s", sink->interface, reason);
    return JS_ThrowTypeError(ctx, "Failed to set the '%s' property on '%s': %s", sink->member, sink->interface, reason);
}

/* The TypeError a sink's refusal is, in Chrome's words: `needs` what was
 * asked for ("This document requires 'TrustedHTML' assignment"), `type` the
 * type a default policy would have made. */
static JSValue refusal(JSContext *ctx, const DTrustedSink *sink, const char *needs, const char *type,
                       DTrustedDefault how)
{
    char reason[240];
    if (how == D_DEFAULT_NULL)
        os64_snprintf(reason, sizeof(reason), "%s and the 'default' policy failed to execute.", needs);
    else if (how == D_DEFAULT_NO_CALLBACK)
        os64_snprintf(reason, sizeof(reason), "%s and no 'default' policy for '%s' has been defined.", needs, type);
    else
        os64_snprintf(reason, sizeof(reason), "%s.", needs);
    return sink_failed(ctx, sink, reason);
}

JSValue d_trusted_check(os64_dom_t *judge, JSContext *ctx, JSValue text, DTrustedKind kind, const DTrustedSink *sink)
{
    if (JS_IsException(text) || !d_trusted_asks(judge) || d_window_gone(judge)) return text;
    JSValue answer = JS_UNDEFINED;
    DTrustedDefault how;
    DTrustedVerdict verdict = d_trusted_judge(judge, ctx, text, kind, sink->name, &answer, &how);
    JS_FreeValue(ctx, text);
    if (verdict == D_TRUSTED_TAKEN) return answer;
    if (verdict == D_TRUSTED_FAILED) return JS_EXCEPTION;
    const char *type = d_trusted_kind_name(kind);
    char needs[80];
    os64_snprintf(needs, sizeof(needs), "This document requires '%s' assignment", type);
    return refusal(ctx, sink, needs, type, how);
}

/* The parser options' own check (TRUSTED_TYPES.md § 5.7), before the
 * markup's. 1: the options in `*options` are a policy's, and the markup is
 * taken as it is; 0: they stand as given, and the markup is judged; -1
 * thrown. */
static int options_check(os64_dom_t *judge, JSContext *ctx, const DTrustedSink *sink, DHtmlOptions *options)
{
    static const char kType[] = "TrustedHTMLParserOptions";
    if (options->from == D_OPTIONS_TRUSTED) return 1;
    JSValue answer = JS_UNDEFINED;
    DTrustedDefault how = d_trusted_default_options(judge, ctx, options->run, sink->name, &answer);
    if (how == D_DEFAULT_THREW) return -1;
    if (how == D_DEFAULT_ANSWERED) {
        int read = -1;
        if (JS_IsObject(answer)) read = d_html_options_value(ctx, answer, &options->run);
        else sink_failed(ctx, sink, "The provided value is not of type 'SetHTMLUnsafeOptions'.");
        JS_FreeValue(ctx, answer);
        return read < 0 ? -1 : 1;
    }
    /* With no callback to ask, options that allow no more than none would
     * are let through to the markup's check. */
    if (how != D_DEFAULT_NULL && !(options->from == D_OPTIONS_READ && options->run)) return 0;
    if (!refuse(judge, ctx, sink->name, "", 0)) return 0;
    refusal(ctx, sink, how == D_DEFAULT_NO_POLICY ? "This document requires 'TrustedHTMLParserOptions' assignment"
                     : "The TrustedHTMLParserOptions parser options transform failed", kType, how);
    return -1;
}

JSValue d_trusted_markup_check(os64_dom_t *judge, JSContext *ctx, JSValue text, bool trusted,
                               const DTrustedSink *sink, DHtmlOptions *options)
{
    if (d_window_gone(judge)) return text;
    int taken = options_check(judge, ctx, sink, options);
    if (taken < 0) {
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    return taken > 0 || trusted ? text : d_trusted_check(judge, ctx, text, D_TRUSTED_HTML, sink);
}

/* ── A string about to be compiled ─────────────────────────────────── */

/* eval's text, or the function a constructor assembled, judged as a
 * TrustedScript sink that takes nothing but the source itself: a policy may
 * allow it, not change it (TRUSTED_TYPES.md § 5.9). Whatever refuses it,
 * the page hears one error; the engine's own failure is left as it is. */
int d_trusted_compile(JSContext *ctx, JSValueConst source, int kind, JS_BOOL trusted, void *opaque)
{
    (void)opaque;
    os64_dom_t *judge = d_binding_any(ctx);
    /* The list as it stands, never the kept window's bit: Chrome's eval does
     * not ask there (chrome_hand_reuse.txt). The engine asks this of every
     * realm of its runtime, one Modern Web is off for included. */
    if (judge == NULL || judge->eval_error_ctor == NULL || trusted || judge->trusted_handler || !way_csp_requires(judge->policies) ||
        d_window_gone(judge)) return 0;
    JSValue answer = JS_UNDEFINED;
    DTrustedDefault how;
    DTrustedVerdict verdict = d_trusted_judge(judge, ctx, source, D_TRUSTED_SCRIPT,
                                              kind == JS_HOST_COMPILE_EVAL ? "eval" : "Function", &answer, &how);
    if (verdict == D_TRUSTED_FAILED) {
        if (!d_exception_catchable(ctx)) return -1;
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    bool same = verdict == D_TRUSTED_TAKEN && JS_StrictEq(ctx, answer, source);
    JS_FreeValue(ctx, answer);
    if (same) return 0;
    JSValue words = JS_NewString(ctx, "Evaluating a string as JavaScript violates this document's Trusted Type "
                                      "assignment requirements.");
    JSValue error = JS_IsException(words) ? words
        : JS_CallConstructor(ctx, judge->eval_error_ctor->value, 1, (JSValueConst *)&words);
    JS_FreeValue(ctx, words);
    if (!JS_IsException(error)) JS_Throw(ctx, error);
    return -1;
}

/* ── A policy's name ───────────────────────────────────────────────── */

DTrustedName d_trusted_name(os64_dom_t *dom, JSContext *ctx, const char *name, size_t length, bool taken)
{
    way_csp_list_t *list = way_csp_hold(dom->policies);
    way_csp_policy_t policy;
    DTrustedName answer = D_NAME_ADMITTED;
    for (size_t i = 0; way_csp_at(list, i, &policy); i++) {
        if (way_csp_name(&policy, name, length, taken)) continue;
        violation_raise(dom, ctx, &policy, NULL, name, length);
        if (!policy.enforce || answer == D_NAME_REFUSED) continue;
        answer = way_csp_name(&policy, name, length, false) ? D_NAME_TAKEN : D_NAME_REFUSED;
    }
    way_csp_release(list);
    return answer;
}

/* ── A document's <meta> policies ──────────────────────────────────── */

/* The policy text of `node`, a `<meta http-equiv="Content-Security-Policy">`
 * with a content, or NULL. */
static const os64_html_attr_t *meta_policy(const os64_html_node_t *node)
{
    if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML || node->tag != OS64_HTML_TAG_META) return NULL;
    const os64_html_attr_t *equiv = os64_html_attr_ns(node, NULL, "http-equiv");
    return equiv != NULL && os64_streq_nocase(equiv->value, "Content-Security-Policy")
        ? os64_html_attr_ns(node, NULL, "content") : NULL;
}

static const os64_html_node_t *enclosing_head(const os64_html_node_t *node)
{
    for (; node != NULL; node = node->parent) {
        if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML) continue;
        if (node->tag == OS64_HTML_TAG_BODY) return NULL;
        if (node->tag == OS64_HTML_TAG_HEAD) return node;
    }
    return NULL;
}

/* `list`, consumed, with the policies of every such meta under `root`. */
static way_csp_list_t *metas_under(const os64_html_node_t *root, way_csp_list_t *list)
{
    for (const os64_html_node_t *at = root; at != NULL; at = d_walk_next(root, at)) {
        const os64_html_attr_t *content = meta_policy(at);
        if (content != NULL) list = way_csp_meta(list, content->value, os64_strlen(content->value));
    }
    return list;
}

way_csp_list_t *os64_dom_head_policies(const os64_html_document_t *document, way_csp_list_t *list)
{
    const os64_html_node_t *head = document != NULL ? d_document_part(document->document, false) : NULL;
    return head != NULL ? metas_under(head, list) : list;
}

/* Policies are only ever added to a document: `heard`'s are taken as its
 * list, which any list handed out before stays apart from. */
static void metas_heard(os64_dom_t *dom, const os64_html_node_t *under)
{
    way_csp_list_t *held = dom->policies, *was = way_csp_hold(held);
    dom->policies = NULL;
    d_policies_take(dom, metas_under(under, held));
    /* A list somebody else holds is never added to in place, so a new
     * pointer is a new policy. */
    if (dom->policies != was) d_frame_policies_note(dom, was, dom->referrer_policy);
    way_csp_release(was);
}

void d_metas_first(os64_dom_t *dom)
{
    const os64_html_node_t *head = d_document_part(dom->document->document, false);
    if (head != NULL) metas_heard(dom, head);
}

/* What a change says of the document's policies (TRUSTED_TYPES.md § 5.3): a
 * meta put under its head, by a verb or by its parser, and one there whose
 * `content` or `http-equiv` is set, is read before the verb returns. A meta
 * gone takes nothing back, and one put in again is read again. */
static void metas_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    const os64_html_node_t *target = change->target;
    if (change->kind == OS64_HTML_CHANGE_ATTR) {
        if (target->tag != OS64_HTML_TAG_META || change->attr_ns != NULL || meta_policy(target) == NULL ||
            !(os64_streq(change->attr_name, "content") || os64_streq(change->attr_name, "http-equiv")) ||
            enclosing_head(target) == NULL || !d_in_window_tree(dom, target)) return;
        metas_heard(dom, target);
        return;
    }
    const os64_html_node_t *at = change->added;
    for (size_t i = 0; i < change->nadded && at != NULL; i++, at = at->next) {
        if (at->kind != OS64_HTML_ELEMENT || (at->tag != OS64_HTML_TAG_META && at->first_child == NULL)) continue;
        /* A head, or the root that holds one, brings its own. */
        const os64_html_node_t *under = target->kind == OS64_HTML_DOCUMENT ? d_document_part(target, false)
            : at->tag == OS64_HTML_TAG_HEAD || enclosing_head(target) != NULL ? at : NULL;
        if (under != NULL && d_in_window_tree(dom, target)) metas_heard(dom, under);
    }
}

/* ── A script's text (TRUSTED_TYPES.md § 5.10) ─────────────────────── */

/* The slot, "the text a compliant sink or a parser gave this script", kept
 * as a state: with D_BINDING_SCRIPT_TEXT clear it is the child text as it
 * stands, which is every parser's script as it is born. Set, it is the text
 * the binding's table holds for the node, or "" when the table holds none,
 * which is a script a script made, any clone, one adopted from another
 * window, and one there was no room for: each is asked about, so the way it
 * errs is the safe one.
 *
 * An entry names its node and holds it no longer: a node made at an address
 * the table still has drops the entry as it is born (d_script_made), and one
 * a parser made reads none until its first change writes one. */
#define KEPT_SCRIPTS 64
struct DKeptScript {
    const os64_html_node_t *node;
    char *text;
    size_t length;
};

/* The entries stay in the order they were written: a full table drops its
 * first, the oldest. */
static void kept_drop(os64_dom_t *dom, const os64_html_node_t *script)
{
    for (uint32_t i = 0; i < dom->kept_script_count; i++)
        if (dom->kept_scripts[i].node == script) {
            d_free(dom, dom->kept_scripts[i].text);
            dom->kept_script_count--;
            for (; i < dom->kept_script_count; i++) dom->kept_scripts[i] = dom->kept_scripts[i + 1];
            return;
        }
}

/* `script`'s slot is `text`, taken, from here; NULL is "". */
static void slot_keep(os64_dom_t *dom, const os64_html_node_t *script, char *text, size_t length)
{
    kept_drop(dom, script);
    os64_html_set_binding(script, (uint8_t)(script->binding | D_BINDING_SCRIPT_TEXT));
    if (text == NULL) return;
    if (dom->kept_scripts == NULL) dom->kept_scripts = d_alloc(dom, KEPT_SCRIPTS * sizeof(*dom->kept_scripts));
    if (dom->kept_scripts == NULL) {
        d_free(dom, text);
        return;
    }
    if (dom->kept_script_count == KEPT_SCRIPTS) kept_drop(dom, dom->kept_scripts[0].node);
    dom->kept_scripts[dom->kept_script_count++] = (struct DKeptScript){script, text, length};
}

/* `script` has started: its slot is never read again. */
void d_script_text_started(os64_dom_t *dom, const os64_html_node_t *script)
{
    if (script->binding & D_BINDING_SCRIPT_TEXT) kept_drop(dom, script);
}

void d_script_text_drain(os64_dom_t *dom)
{
    for (uint32_t i = 0; i < dom->kept_script_count; i++) d_free(dom, dom->kept_scripts[i].text);
    d_free(dom, dom->kept_scripts);
    dom->kept_scripts = NULL;
    dom->kept_script_count = 0;
}

static bool html_script(const os64_html_node_t *node)
{
    return node != NULL && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
        node->tag == OS64_HTML_TAG_SCRIPT;
}

void d_script_made(os64_dom_t *dom, const os64_html_node_t *made)
{
    d_members_made(made);
    for (const os64_html_node_t *at = made; at != NULL; at = d_made_walk_next(made, at))
        if (html_script(at)) slot_keep(dom, at, NULL, 0);
}

/* Whether `script`'s child text is `text`. */
static bool child_text_is(const os64_html_node_t *script, const char *text, size_t length)
{
    size_t at = 0;
    for (const os64_html_node_t *n = script->first_child; n != NULL; n = n->next) {
        if (n->kind != OS64_HTML_TEXT || n->text_len == 0) continue;
        if (n->text_len > length - at || os64_memcmp(n->text, text + at, n->text_len) != 0) return false;
        at += n->text_len;
    }
    return at == length;
}

static bool slot_matches(const os64_dom_t *dom, const os64_html_node_t *script)
{
    if (!(script->binding & D_BINDING_SCRIPT_TEXT)) return true;
    for (uint32_t i = 0; i < dom->kept_script_count; i++)
        if (dom->kept_scripts[i].node == script)
            return child_text_is(script, dom->kept_scripts[i].text, dom->kept_scripts[i].length);
    return child_text_is(script, "", 0);
}

/* A script's child text gathered in pieces: measured with `out` NULL, then
 * copied. */
typedef struct { char *out; size_t length; } Gather;
static void gather(Gather *g, const char *text, size_t length)
{
    if (g->out != NULL && length != 0) os64_memcpy(g->out + g->length, text, length);
    g->length += length;
}

/* `script`'s child text as it was before `change` to it. */
static void gather_before(Gather *g, const os64_html_node_t *script, const os64_html_change_t *change)
{
    bool children = change->kind == OS64_HTML_CHANGE_CHILDREN;
    const os64_html_node_t *n = script->first_child;
    for (;;) {
        if (children && n != NULL && n == change->added)
            for (size_t i = 0; i < change->nadded && n != NULL; i++) n = n->next;
        if (children && n == change->next_sibling) {
            const os64_html_node_t *gone = change->removed;
            for (size_t i = 0; i < change->nremoved && gone != NULL; i++, gone = gone->next)
                if (gone->kind == OS64_HTML_TEXT) gather(g, gone->text, gone->text_len);
        }
        if (n == NULL) return;
        if (n == change->target) gather(g, change->text_old, change->text_old_len);
        else if (n->kind == OS64_HTML_TEXT) gather(g, n->text, n->text_len);
        n = n->next;
    }
}

/* A change to an unstarted script's child text, by anything but its parser.
 * One of its own members setting it (`script_given`) leaves the slot what
 * that member was given, "the child text" when the two are the same, as
 * they are but for an innerText with a line break.
 *
 * One its parser is still reading has no text given yet, only what a member
 * gave it: a change now takes the parser's word for the whole script away,
 * whatever the parser adds after it. */
static void script_text_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    const os64_html_node_t *script = change->kind == OS64_HTML_CHANGE_TEXT ? change->target->parent : change->target;
    if (change->parsed || !html_script(script) ||
        (script->binding & (D_BINDING_STARTED | OS64_HTML_BINDING_CUT))) return;
    bool reading = os64_html_text_unfinished(script);
    const DScriptGiven *given = dom->script_given;
    if (given != NULL && given->script == script) {
        /* The set is one change, heard here. What the script does next, or
         * a policy asked about it, is no member's doing. */
        dom->script_given = given->before;
        kept_drop(dom, script);
        if (!reading && child_text_is(script, given->text, given->length)) {
            os64_html_set_binding(script, (uint8_t)(script->binding & ~D_BINDING_SCRIPT_TEXT));
            return;
        }
        char *copy = d_alloc(dom, given->length + 1);
        if (copy != NULL && given->length != 0) os64_memcpy(copy, given->text, given->length);
        slot_keep(dom, script, copy, given->length);
        return;
    }
    if (script->binding & D_BINDING_SCRIPT_TEXT) return;
    if (reading) {
        slot_keep(dom, script, NULL, 0);
        return;
    }
    Gather was = {0};
    gather_before(&was, script, change);
    char *copy = d_alloc(dom, was.length + 1);
    if (copy != NULL) {
        was = (Gather){.out = copy};
        gather_before(&was, script, change);
    }
    slot_keep(dom, script, copy, was.length);
}

void d_trusted_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind == OS64_HTML_CHANGE_CHILDREN || change->kind == OS64_HTML_CHANGE_TEXT)
        script_text_changed(dom, change);
    if (change->kind != OS64_HTML_CHANGE_TEXT) metas_changed(dom, change);
}

void d_script_give(os64_dom_t *dom, DScriptGiven *given, const os64_html_node_t *node, const DString *text)
{
    *given = (DScriptGiven){dom->script_given, node, text->data != NULL ? text->data : "", text->length};
    if (!html_script(node) || (node->binding & D_BINDING_STARTED)) return;
    dom->script_given = given;
    /* A set that changes nothing tells the listener nothing: "" over "". */
    slot_keep(dom, node, NULL, 0);
}

void d_script_given_end(os64_dom_t *dom, const DScriptGiven *given)
{
    if (dom->script_given == given) dom->script_given = given->before;
}

/* A text about to run, asked about as `sink`: 1 with `*text` what runs, an
 * os64_malloc'd copy; 0, refused; -1 with an exception nothing may catch
 * pending. What a policy throws is dropped: a text that does not run tells
 * the page nothing but its event. */
static int run_judged(os64_dom_t *dom, JSContext *ctx, const char *source, size_t source_length, const char *sink,
                      char **text, size_t *length)
{
    *text = NULL;
    JSValue asked = JS_NewStringLen(ctx, source, source_length), answer = JS_UNDEFINED;
    DTrustedDefault how;
    DTrustedVerdict verdict = JS_IsException(asked) ? D_TRUSTED_FAILED
        : d_trusted_judge(dom, ctx, asked, D_TRUSTED_SCRIPT, sink, &answer, &how);
    JS_FreeValue(ctx, asked);
    const char *bytes = verdict == D_TRUSTED_TAKEN ? JS_ToCStringLen(ctx, length, answer) : NULL;
    if (bytes != NULL) *text = os64_malloc(*length + 1);
    if (*text != NULL) os64_memcpy(*text, bytes, *length + 1);
    if (bytes != NULL) JS_FreeCString(ctx, bytes);
    JS_FreeValue(ctx, answer);
    if (JS_HasException(ctx)) {
        if (!d_exception_catchable(ctx)) {
            os64_free(*text);
            *text = NULL;
            return -1;
        }
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    return *text != NULL;
}

/* Where the document asks, a script's text at prepare that is not its
 * slot's is judged (§ 5.10). */
int d_script_judged(os64_dom_t *dom, const os64_html_node_t *script, char **text, size_t *length)
{
    *text = NULL;
    if (!d_trusted_asks(dom) || slot_matches(dom, script)) return 1;
    JSContext *ctx = os64_js_query_realm_context(&dom->query, dom->realm);
    if (ctx == NULL) return 0;
    static const os64_html_change_t kNone = {.kind = OS64_HTML_CHANGE_ATTR};
    Gather own = {0};
    gather_before(&own, script, &kNone);
    char *copy = os64_malloc(own.length + 1);
    if (copy == NULL) return 0;
    own = (Gather){.out = copy};
    gather_before(&own, script, &kNone);
    int judged = run_judged(dom, ctx, copy, own.length, "HTMLScriptElement text", text, length);
    os64_free(copy);
    return judged;
}

bool os64_dom_script_asks(const os64_dom_t *dom, const os64_html_node_t *script)
{
    return dom != NULL && !dom->closed && d_trusted_asks(dom) && html_script(script) && !slot_matches(dom, script);
}

/* Code about to run in this document outside any script's: a `javascript:`
 * address's (§ 5.6, row 28), or that of a script its parser handed over with
 * a text not all the parser's. Judged as a task of its own, since a policy's
 * callback may run. */
bool os64_dom_source_judged(os64_dom_t *dom, const os64_html_node_t *script, const char *source,
                            size_t source_length, char **text, size_t *length, os64_js_outcome_t *outcome)
{
    *text = NULL;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || dom->closed || !d_trusted_asks(dom)) return true;
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, script != NULL ? "script text" : "javascript: address",
                                 outcome) != OS64_JS_OK)
        return false;
    /* A script is asked about before it is started, so that one the policy
     * connects again runs for that connect too; refused, or no longer to be
     * run here, it is left unstarted and asked about when it is next
     * connected, its slot by now "" (chrome_hand_parsed.txt). */
    if (script != NULL) os64_html_set_binding(script, (uint8_t)(script->binding & ~D_BINDING_STARTED));
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    int judged = ctx == NULL ? 0
        : run_judged(dom, ctx, source, source_length, script != NULL ? "HTMLScriptElement text" : "Location href",
                     text, length);
    os64_js_status_t status = d_task_finish(dom, outcome);
    /* A script given a `src` meanwhile runs that, its text refused or not. */
    bool src = judged == 0 && script != NULL && os64_html_attr_ns(script, NULL, "src") != NULL;
    if ((judged > 0 || src) && (status == OS64_JS_OK || status == OS64_JS_EXCEPTION) &&
        (script == NULL || d_script_to_run(dom, script, *text, *length)))
        return true;
    os64_free(*text);
    *text = NULL;
    return false;
}
