/* THE FRONT DOOR'S CASE (IFRAME.md § The cluster and the window proxy, the
 * F.17 slice): a host that has only libdom's exported names stands up a
 * parent and two children of different origins from HTML bytes and reads
 * across them. This file is its own translation unit, compiled with the
 * public include directories alone, and test_dom_host.sh refuses it a
 * quoted #include, so nothing private can reach it. It is linked into the
 * DOM host's probe, which hands it the probe's check and a question about
 * whether every allocation came back. */
#include <dom/dom.h>
#include <dom/frames.h>
#include <html/html.h>
#include <page/page.h>
#include <way/origin.h>
#include <os64/js.h>
#include <os64/js_engine.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*door_check_fn)(int passed, const char *name);
typedef bool (*door_settled_fn)(void);
void dom_frames_door_cases(door_check_fn check, door_settled_fn settled);

static door_check_fn door_check;
/* The outcome the script running now was given, which a host callback must
 * never see written. */
static os64_js_outcome_t *door_running_outcome;

static const char door_assert[] =
    "function assert(c,m){if(!c)throw new Error('assertion failed: '+(m||''))}"
    "function denied(f){let e;try{f()}catch(x){e=x}assert(e&&e.name==='SecurityError','SecurityError')}";

static const char door_parent_html[] =
    "<!doctype html><html><head><title>parent</title></head><body>"
    "<iframe id=one name=first></iframe><div><iframe id=two name=second></iframe></div>"
    "<p id=plain></p></body></html>";
static const char door_child_html[] =
    "<!doctype html><html><head><title>child</title></head><body><p id=inside>inside</p></body></html>";

typedef struct {
    os64_html_document_t *document;
    os64_page_state_t *state;
} DoorDocument;

static DoorDocument door_parse(const char *html)
{
    DoorDocument d = {0};
    os64_html_options_t options = os64_html_options_default();
    options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&options);
    if (!parser) return d;
    os64_html_parser_feed(parser, html, strlen(html));
    d.document = os64_html_parser_finish(parser);
    d.state = os64_page_state_create(d.document, 0);
    return d;
}

static void door_unconsumed(DoorDocument *d, bool consumed)
{
    if (!consumed) {
        os64_page_state_free(d->state);
        os64_html_document_free(d->document);
    }
    d->document = NULL;
    d->state = NULL;
}

/* The element whose id is `id`, by a walk of the public node fields, shadow
 * trees included. */
static const os64_html_node_t *door_find(const os64_html_node_t *node, const char *id)
{
    for (; node; node = node->next) {
        const os64_html_attr_t *attr = os64_html_attr(node, "id");
        if (attr && !strcmp(attr->value, id)) return node;
        const os64_html_node_t *inner = node->shadow_root ? door_find(node->shadow_root->first_child, id) : NULL;
        if (!inner) inner = door_find(node->first_child, id);
        if (inner) return inner;
    }
    return NULL;
}

static uint64_t door_ms(void *opaque) { (void)opaque; return 2000; }
static uint64_t door_us(void *opaque) { (void)opaque; return 2000000; }

static os64_dom_options_t door_options(const char *url, bool modern)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = url;
    options.modern = modern;
    options.shadow_trees = modern;
    options.now_ms = door_ms;
    options.now_us = door_us;
    return options;
}

static os64_dom_installation_t door_installation(void)
{
    os64_dom_installation_t installation = {.engine_headroom = OS64_DOM_CHILD_ENGINE_HEADROOM,
        .now_ms = 2000, .now_us = 2000000};
    installation.timing.origin_us = 1000000;
    installation.timing.origin_epoch_us = 1234000000;
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; ++i) installation.timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    return installation;
}

/* A script in `realm`, with assert and denied defined, in a block of its
 * own. */
static bool door_run(os64_js_realm_t *realm, const char *body, const char *name)
{
    size_t length = sizeof(door_assert) + strlen(body) + 3;
    char *source = malloc(length);
    if (!source) abort();
    snprintf(source, length, "%s{%s}", door_assert, body);
    os64_js_outcome_t out;
    door_running_outcome = &out;
    os64_js_status_t status = os64_js_realm_run(realm, source, strlen(source), name, &out);
    door_running_outcome = NULL;
    free(source);
    if (status != OS64_JS_OK)
        fprintf(stderr, "frames door script %s: status=%d message=%s\n%s\n", name, status, out.message,
            out.stack_trace);
    door_check(status == OS64_JS_OK, name);
    return status == OS64_JS_OK;
}

/* A parent of origin a.test showing door_parent_html, with its context. */
typedef struct {
    os64_js_runtime_t *runtime;
    os64_dom_cluster_t *cluster;
    os64_js_realm_t *realm;
    os64_dom_t *binding;
    os64_html_document_t *document;
    os64_dom_context_t *context;
    way_origin_t a, b;
    bool modern;
} DoorPage;

static bool door_open_showing(DoorPage *page, bool modern, bool settings, const char *html);

static bool door_open(DoorPage *page, bool modern, bool settings)
{
    return door_open_showing(page, modern, settings, door_parent_html);
}

static bool door_open_showing(DoorPage *page, bool modern, bool settings, const char *html)
{
    memset(page, 0, sizeof(*page));
    page->modern = modern;
    os64_js_config_t config = {.limits = {64u << 20, 256 * 1024, 64 * 1024, 1000, 100}};
    os64_js_outcome_t out;
    if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &page->runtime, &out) != OS64_JS_OK)
        return false;
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    page->cluster = settings ? os64_dom_cluster_create_with_browser_jobs(page->runtime, &limits, &out)
                             : os64_dom_cluster_create(page->runtime, &limits, &out);
    page->realm = os64_js_primary_realm(page->runtime, OS64_JS_ABI_ID, &out);
    if (!page->cluster || !page->realm) return false;
    way_origin_of("https://a.test/", 0, &page->a);
    way_origin_of("https://b.test/", 0, &page->b);
    DoorDocument d = door_parse(html);
    os64_dom_options_t options = door_options("https://a.test/parent", modern);
    os64_dom_admission_t admission = os64_dom_create_in_realm_with_origin(page->cluster, page->realm,
        d.document, d.state, &options, &page->a, &out);
    page->document = d.document;
    door_unconsumed(&d, admission.consumed);
    page->binding = admission.binding;
    return page->binding != NULL;
}

static bool door_root(DoorPage *page)
{
    os64_js_outcome_t out;
    os64_dom_context_result_t root = os64_dom_context_create(page->cluster, NULL, page->binding, NULL, "", &out);
    page->context = root.context;
    return root.context && root.consumed;
}

/* A child binding of `origin` showing `html`, not yet in a context; its
 * document goes to `*document` when that is not NULL. */
static os64_dom_child_t door_child_showing(DoorPage *page, const way_origin_t *origin, const char *url,
    const char *html, os64_html_document_t **document)
{
    DoorDocument d = door_parse(html);
    if (document) *document = d.document;
    os64_dom_options_t options = door_options(url, page->modern);
    os64_dom_installation_t installation = door_installation();
    os64_js_outcome_t out;
    os64_dom_child_t child = os64_dom_create_child_with_origin(page->cluster, d.document, d.state, &options,
        &installation, origin, &out);
    door_unconsumed(&d, child.consumed);
    return child;
}

static os64_dom_child_t door_child(DoorPage *page, const way_origin_t *origin, const char *url)
{
    return door_child_showing(page, origin, url, door_child_html, NULL);
}

static void door_close(DoorPage *page)
{
    os64_dom_cluster_drain(page->cluster);
    os64_js_destroy(page->runtime);
    os64_dom_cluster_free(page->cluster);
    memset(page, 0, sizeof(*page));
}

/* A parent and two children, made out of tree order, read from all three
 * realms and from the host. */
static void door_tree_cases(door_settled_fn settled)
{
    DoorPage page;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door: parent and its context");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    const os64_html_node_t *two = door_find(page.document->document, "two");
    const os64_html_node_t *plain = door_find(page.document->document, "plain");
    os64_js_outcome_t out;
    os64_dom_child_t second = door_child(&page, &page.b, "https://b.test/second");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    door_check(second.state == OS64_DOM_CHILD_ACTIVE && first.state == OS64_DOM_CHILD_ACTIVE,
        "frames door: two children installed");

    os64_dom_context_result_t refused = os64_dom_context_create(page.cluster, page.context, second.binding,
        plain, "second", &out);
    door_check(!refused.context && !refused.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door: an element that is not an iframe is refused, nothing consumed");
    refused = os64_dom_context_create(page.cluster, page.context, second.binding, NULL, "second", &out);
    door_check(!refused.context && !refused.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door: a child without its element is refused");
    refused = os64_dom_context_create(page.cluster, NULL, second.binding, two, "second", &out);
    door_check(!refused.context && !refused.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door: a root with an element is refused");

    os64_dom_context_result_t c2 = os64_dom_context_create(page.cluster, page.context, second.binding, two,
        "second", &out);
    os64_dom_context_result_t c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one,
        "first", &out);
    door_check(c1.context && c1.consumed && c2.context && c2.consumed, "frames door: two child contexts");
    os64_dom_child_t spare = door_child(&page, &page.a, "https://a.test/spare");
    refused = os64_dom_context_create(page.cluster, page.context, spare.binding, one, "again", &out);
    door_check(!refused.context && !refused.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door: an iframe holding a live context is refused a second");

    os64_dom_t *holder = NULL;
    door_check(os64_dom_context_child(page.context, 0) == c1.context &&
        os64_dom_context_child(page.context, 1) == c2.context && !os64_dom_context_child(page.context, 2),
        "frames door: children in their elements' tree order, not creation order");
    door_check(os64_dom_context_parent(c1.context) == page.context && os64_dom_context_top(c2.context) == page.context &&
        !os64_dom_context_parent(page.context) && os64_dom_context_generation(c1.context) == 1 &&
        os64_dom_context_active(c1.context, 1) == first.binding && !os64_dom_context_active(c1.context, 2),
        "frames door: the readers");
    door_check(os64_dom_context_frame_element(c2.context, &holder) == two && holder == page.binding &&
        !os64_dom_context_frame_element(page.context, &holder) && !holder,
        "frames door: a child's frame element and its holder; a root has none");

    door_run(page.realm,
        "assert(frames.length===2&&window.length===2,'length');"
        "assert(frames[0].name==='first','same-origin child first');"
        "denied(()=>frames[1].name);"
        "assert(frames[0].parent===window&&frames[1].parent===window&&frames[1].top===window,'parent');"
        "assert(globalThis===window&&this===window&&self===window&&document.defaultView===window,'identity');",
        "frames door: the parent reads its frames");
    door_run(first.realm,
        "assert(parent!==window&&parent===top,'parent');"
        "assert(parent.document.title==='parent','same-origin parent document');"
        "assert(parent.frames[0]===window&&window.name==='first','its own place');",
        "frames door: the same-origin child reads its parent");
    door_run(second.realm,
        "assert(parent===top&&parent.frames[1]===window,'parent');"
        "denied(()=>parent.document);",
        "frames door: the cross-origin child cannot read its parent's document");

    door_run(page.realm,
        "const one=document.getElementById('one'),two=document.getElementById('two');"
        "assert(one.contentWindow===frames[0]&&two.contentWindow===frames[1],'contentWindow is frames[i]');"
        "assert(one.contentWindow.parent===window&&two.contentWindow.parent===window,'its parent');"
        "const inner=one.contentDocument;"
        "assert(inner===frames[0].document&&inner.title==='child','same-origin contentDocument');"
        "assert(inner.body instanceof frames[0].HTMLElement&&!(inner.body instanceof HTMLElement),"
        "'the body is an element of the child realm');"
        "assert(two.contentDocument===null,'cross-origin contentDocument');"
        "denied(()=>two.contentWindow.document);"
        "assert(two.contentWindow.closed===false&&two.contentWindow.length===0&&"
        "two.contentWindow.window===two.contentWindow,'the cross-origin list still answers');"
        "assert(one.getSVGDocument()===null&&frameElement===null,'getSVGDocument; a root has no frameElement');"
        "assert(document.getElementById('plain').contentWindow===undefined,'only an iframe has the members');"
        "let refused;try{Object.getOwnPropertyDescriptor(HTMLIFrameElement.prototype,'contentWindow').get"
        ".call(document.body)}catch(e){refused=e}assert(refused instanceof TypeError,'brand check');",
        "frames door: the parent reads contentWindow and contentDocument");
    door_run(first.realm,
        "assert(frameElement===parent.document.getElementById('one'),'same-origin frameElement');"
        "assert(frameElement instanceof parent.HTMLIFrameElement,'an element of the parent realm');",
        "frames door: the same-origin child reads its frameElement");
    door_run(second.realm, "assert(frameElement===null,'cross-origin frameElement');",
        "frames door: the cross-origin child reads frameElement as null");

    /* The target name is the attribute at creation: changing it afterwards
     * renames nothing (WPT name-attribute.window.js; HTML's "create a new
     * child navigable" reads it once). */
    door_run(page.realm,
        "const one=document.getElementById('one');"
        "assert(one.name==='first','reflected name');"
        "one.name='renamed';assert(one.getAttribute('name')==='renamed','name sets the attribute');"
        "assert(one.contentWindow.name==='first','the context keeps its initial name');"
        "one.removeAttribute('name');assert(one.contentWindow.name==='first'&&one.name==='','still');",
        "frames door: changing the name attribute does not rename the context");
    door_run(first.realm, "assert(window.name==='first','from inside');",
        "frames door: the child reads its initial name");
    door_run(page.realm,
        "const f=document.createElement('iframe');"
        "assert(f.srcdoc===''&&f.allow===''&&f.width===''&&f.height===''&&f.allowFullscreen===false,'defaults');"
        "assert(f.referrerPolicy===''&&f.loading==='eager','enumerated defaults');"
        "f.srcdoc='<p>x</p>';f.allow='fullscreen';f.width='300';f.height='150';f.allowFullscreen=true;"
        "assert(f.getAttribute('srcdoc')==='<p>x</p>'&&f.getAttribute('allow')==='fullscreen'&&"
        "f.getAttribute('width')==='300'&&f.getAttribute('height')==='150'&&f.hasAttribute('allowfullscreen'),"
        "'the setters set the attributes');"
        "f.setAttribute('referrerpolicy','NO-REFERRER');assert(f.referrerPolicy==='no-referrer','limited, folded');"
        "f.setAttribute('referrerpolicy','bogus');assert(f.referrerPolicy==='','invalid reads empty');"
        "f.setAttribute('loading','LAZY');assert(f.loading==='lazy','lazy');"
        "f.setAttribute('loading','soon');assert(f.loading==='eager','invalid reads eager');"
        "const s=f.sandbox;assert(s===f.sandbox&&s instanceof DOMTokenList&&s.length===0,'one sandbox list');"
        "s.add('allow-scripts');assert(f.getAttribute('sandbox')==='allow-scripts','add writes the attribute');"
        "f.sandbox='allow-forms allow-same-origin';assert(s.length===2&&s.contains('allow-forms'),'PutForwards');"
        "assert(s.supports('allow-scripts')&&s.supports('ALLOW-POPUPS')&&!s.supports('allow-everything'),"
        "'supports names the keywords');",
        "frames door: HTMLIFrameElement's reflected members");

    /* A removed iframe answers nothing at once; the host's discard lets the
     * element go. */
    door_run(first.realm, "globalThis.readFrame=()=>frameElement;", "frames door: the child keeps a reader");
    door_run(page.realm,
        "const one=document.getElementById('one');one.remove();"
        "assert(one.contentWindow===null&&one.contentDocument===null,'removed');"
        "assert(frames[0].readFrame()===null,'the child reads its frameElement as null');",
        "frames door: a removed iframe answers null before the host discards");
    door_check(os64_dom_context_frame_element(c1.context, NULL) == one &&
        os64_dom_context_discard(c1.context, 1, &out) == OS64_JS_OK &&
        !os64_dom_context_frame_element(c1.context, NULL),
        "frames door: the link is held until the discard releases it");

    door_close(&page);
    door_check(settled(), "frames door: teardown returns every allocation");
}

/* The clusters the door will not publish in. */
static void door_cluster_refusals(door_settled_fn settled)
{
    os64_js_outcome_t out;
    DoorPage page;
    door_check(door_open(&page, true, false), "frames door refusals: a cluster without the settings");
    os64_dom_context_result_t r = os64_dom_context_create(page.cluster, NULL, page.binding, NULL, "", &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door refusals: no context without the composed callback settings");
    door_close(&page);

    door_check(door_open(&page, true, true), "frames door refusals: a cluster with an origin-less member");
    DoorDocument d = door_parse(door_child_html);
    os64_dom_options_t options = door_options("https://a.test/plain", true);
    os64_dom_installation_t installation = door_installation();
    os64_dom_child_t plain = os64_dom_create_child(page.cluster, d.document, d.state, &options, &installation, &out);
    door_unconsumed(&d, plain.consumed);
    r = os64_dom_context_create(page.cluster, NULL, page.binding, NULL, "", &out);
    door_check(plain.state == OS64_DOM_CHILD_ACTIVE && !r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door refusals: no context in a cluster with a member made without an origin");
    os64_dom_child_t none = door_child(&page, NULL, "https://a.test/none");
    door_check(none.state == OS64_DOM_CHILD_REFUSED && !none.consumed,
        "frames door refusals: the door's child needs an origin");
    door_close(&page);

    door_check(door_open(&page, true, true), "frames door refusals: a touched global");
    door_run(page.realm, "Object.defineProperty(globalThis,'globalThis',{value:1});",
        "frames door refusals: a script changes globalThis");
    r = os64_dom_context_create(page.cluster, NULL, page.binding, NULL, "", &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door refusals: a binding whose globalThis is not pristine is refused, not consumed");
    door_close(&page);
    door_check(settled(), "frames door refusals: teardown returns every allocation");
}

/* Which elements a child may take, its name's limit, and a frame inside a
 * shadow tree, placed in shadow-including tree order between light-tree
 * frames: before, the host's shadow tree, the host's own child, after. */
static const char door_shadow_html[] =
    "<!doctype html><html><head><title>shadow</title></head><body>"
    "<iframe id=before></iframe><div id=host><iframe id=light></iframe></div><iframe id=after></iframe>"
    "<iframe id=loose></iframe></body></html>";
static const char door_framed_child_html[] =
    "<!doctype html><html><body><iframe id=own></iframe></body></html>";

static void door_element_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open_showing(&page, true, true, door_shadow_html) && door_root(&page),
        "frames door elements: parent");
    const os64_html_node_t *loose = door_find(page.document->document, "loose");
    door_run(page.realm,
        "globalThis.loose=document.getElementById('loose');loose.remove();"
        "const shadow=document.getElementById('host').attachShadow({mode:'open'});"
        "const f=document.createElement('iframe');f.id='shadowed';shadow.append(f);"
        "assert(f.isConnected&&!loose.isConnected,'connected and not');",
        "frames door elements: a disconnected iframe and one in a shadow tree");
    os64_html_document_t *own_document = NULL;
    os64_dom_child_t framed = door_child_showing(&page, &page.a, "https://a.test/framed", door_framed_child_html,
        &own_document);
    const os64_html_node_t *own = framed.consumed ? door_find(own_document->document, "own") : NULL;
    os64_dom_child_t candidate = door_child(&page, &page.a, "https://a.test/candidate");
    door_check(loose && own && candidate.state == OS64_DOM_CHILD_ACTIVE, "frames door elements: the candidates");

    os64_dom_context_result_t r = os64_dom_context_create(page.cluster, page.context, candidate.binding, loose, "",
        &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door elements: a disconnected iframe of the parent's document is refused, nothing consumed");
    r = os64_dom_context_create(page.cluster, page.context, candidate.binding, own, "", &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door elements: an iframe of another document is refused, nothing consumed");
    char name[258];
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    r = os64_dom_context_create(page.cluster, page.context, candidate.binding,
        door_find(page.document->document, "before"), name, &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door elements: a name over 255 bytes is refused, nothing consumed");
    door_run(page.realm,
        "document.body.append(loose);assert(loose.isConnected&&loose.contentWindow===null,'put back, no context');",
        "frames door elements: the refused iframe is put back");
    name[255] = 0;
    r = os64_dom_context_create(page.cluster, page.context, candidate.binding, loose, name, &out);
    door_check(r.context && r.consumed,
        "frames door elements: the refusals held nothing, and a name of 255 bytes is taken");

    /* Made out of order, the frames land in shadow-including tree order. */
    static const char *const order[] = {"after", "light", "shadowed", "before"};
    os64_dom_context_t *made[4] = {0};
    for (unsigned i = 0; i < 4; ++i) {
        os64_dom_child_t child = door_child(&page, &page.a, "https://a.test/placed");
        made[i] = os64_dom_context_create(page.cluster, page.context, child.binding,
            door_find(page.document->document, order[i]), order[i], &out).context;
    }
    door_check(made[0] && made[1] && made[2] && made[3] &&
        os64_dom_context_child(page.context, 0) == made[3] && os64_dom_context_child(page.context, 1) == made[2] &&
        os64_dom_context_child(page.context, 2) == made[1] && os64_dom_context_child(page.context, 3) == made[0] &&
        os64_dom_context_child(page.context, 4) == r.context,
        "frames door elements: before, the shadow tree's frame, the host's child, after, then the frame put back");
    door_run(page.realm,
        "const shadowed=document.getElementById('host').shadowRoot.firstChild;"
        "assert(frames.length===5&&shadowed.contentWindow===frames[1]&&frames[1].name==='shadowed','frames[1]');"
        "assert(frames[0].name==='before'&&frames[2].name==='light'&&frames[3].name==='after','its neighbours');",
        "frames door elements: script reads the shadow tree's frame at its place");
    door_close(&page);
    door_check(settled(), "frames door elements: teardown returns every allocation");
}

/* A child's creation refuses under a provider loan (the navigation policy
 * runs under one), under a discarded or departed parent, and in a drained
 * cluster. */
typedef struct {
    DoorPage *page;
    os64_dom_t *candidate;
    const os64_html_node_t *element;
    os64_js_status_t status;
    bool consumed, asked;
} DoorLoan;

static bool door_loan_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
    os64_dom_frame_nav_snapshot_t *snapshot)
{
    (void)source; (void)target; (void)snapshot;
    DoorLoan *loan = opaque;
    os64_js_outcome_t out;
    os64_dom_context_result_t r = os64_dom_context_create(loan->page->cluster, loan->page->context, loan->candidate,
        loan->element, "", &out);
    loan->asked = true;
    loan->status = r.context ? OS64_JS_OK : out.status;
    loan->consumed = r.consumed;
    return false;
}

static bool door_loan_allow(void *opaque, const os64_dom_frame_nav_request_t *request, os64_dom_frame_nav_phase_t phase)
{
    (void)opaque; (void)request; (void)phase;
    return false;
}

static void door_child_refusals(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door child refusals: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    const os64_html_node_t *two = door_find(page.document->document, "two");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "", &out).context;
    os64_dom_child_t spare = door_child(&page, &page.a, "https://a.test/spare");
    DoorLoan loan = {.page = &page, .candidate = spare.binding, .element = two};
    os64_dom_frame_nav_policy_t policy = {.opaque = &loan, .snapshot = door_loan_snapshot, .allow = door_loan_allow};
    door_check(c1 && os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door child refusals: a child and a policy");
    door_run(page.realm, "denied(()=>{frames[0].location.href='https://a.test/next'});",
        "frames door child refusals: a navigation asks the policy");
    door_check(loan.asked && loan.status == OS64_JS_BUSY && !loan.consumed && !os64_dom_context_child(page.context, 1),
        "frames door child refusals: no child is made under a provider loan");

    os64_dom_child_t grandchild = door_child(&page, &page.a, "https://a.test/grandchild");
    door_check(os64_dom_context_discard(c1, 1, &out) == OS64_JS_OK, "frames door child refusals: discard");
    os64_dom_context_result_t r = os64_dom_context_create(page.cluster, c1, grandchild.binding, two, "", &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door child refusals: a discarded parent holds no frame");
    door_check(os64_dom_depart(page.binding, &out) == OS64_JS_OK, "frames door child refusals: the parent departs");
    r = os64_dom_context_create(page.cluster, page.context, spare.binding, two, "", &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door child refusals: a parent whose document departed holds no frame");
    door_check(os64_dom_depart_finish(page.binding, &out) == OS64_JS_OK,
        "frames door child refusals: the departure finishes");

    os64_dom_cluster_drain(page.cluster);
    r = os64_dom_context_create(page.cluster, page.context, spare.binding, two, "", &out);
    door_check(!r.context && !r.consumed && out.status == OS64_JS_FAILED_RUNTIME,
        "frames door child refusals: a drained cluster makes no child");
    door_close(&page);
    door_check(settled(), "frames door child refusals: teardown returns every allocation");
}

/* Replacement keeps the proxy and moves the generation; discard leaves a
 * tombstone; both let go of what they should. */
static void door_change_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door changes: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    const os64_html_node_t *two = door_find(page.document->document, "two");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_child_t second = door_child(&page, &page.a, "https://a.test/second");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    os64_dom_context_t *c2 = os64_dom_context_create(page.cluster, page.context, second.binding, two, "second", &out).context;
    door_check(c1 && c2, "frames door changes: two children");
    door_run(page.realm, "globalThis.kept=frames[0];globalThis.keptSecond=frames[1];",
        "frames door changes: the parent keeps both proxies");
    /* Replacement retires the old document's realm: it runs no script, and
     * a function it left with the parent is refused every member. */
    door_run(first.realm, "parent.oldReader=()=>[frameElement,parent,closed];",
        "frames door changes: the first document leaves a reader");

    os64_dom_child_t next = door_child(&page, &page.b, "https://b.test/next");
    door_check(os64_dom_context_replace(c1, 2, next.binding, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door changes: a stale generation is refused");
    door_check(os64_dom_context_replace(c1, 1, next.binding, &out) == OS64_JS_OK &&
        os64_dom_context_generation(c1) == 2 && os64_dom_context_active(c1, 2) == next.binding &&
        os64_dom_context_frame_element(c1, NULL) == one,
        "frames door changes: replace publishes, the generation rises, the element stays");
    door_run(page.realm,
        "assert(frames[0]===kept,'same proxy');denied(()=>kept.document);"
        "const one=document.getElementById('one');"
        "assert(one.contentWindow===kept&&one.contentDocument===null,'judged against the new document');",
        "frames door changes: the same proxy answers for the new cross-origin document");
    door_run(next.realm,
        "assert(parent===top&&parent.frames[0]===window,'new document in place');"
        "assert(frameElement===null,'cross-origin to its holder');",
        "frames door changes: the new document is the frame");
    door_run(page.realm, "denied(()=>oldReader());",
        "frames door changes: the replaced document's realm is retired and answers no member");

    door_check(os64_dom_context_discard(c2, 1, &out) == OS64_JS_OK && os64_dom_context_generation(c2) == 2 &&
        !os64_dom_context_frame_element(c2, NULL) && os64_dom_context_child(page.context, 1) == NULL &&
        os64_dom_context_discard(c2, 2, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door changes: discard releases the element and leaves a tombstone");
    door_run(page.realm,
        "assert(frames.length===1&&keptSecond.closed===true,'closed');"
        "const two=document.getElementById('two');"
        "assert(two.contentWindow===null&&two.contentDocument===null,'no context');",
        "frames door changes: a kept proxy of a discarded frame is closed");
    door_close(&page);
    door_check(settled(), "frames door changes: teardown returns every allocation");
}

/* The holder departs: script stops seeing the frame element at the
 * departure mark, and the finish lets it go. */
static void door_departure_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door departure: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    door_check(c1 != NULL, "frames door departure: a child");
    door_run(first.realm, "assert(frameElement!==null,'linked');", "frames door departure: linked before");
    door_check(os64_dom_depart(page.binding, &out) == OS64_JS_OK, "frames door departure: the parent departs");
    door_run(first.realm, "assert(frameElement===null,'unlinked');",
        "frames door departure: frameElement is null from the departure mark on");
    os64_dom_t *holder = NULL;
    door_check(os64_dom_context_frame_element(c1, &holder) == one && holder == page.binding,
        "frames door departure: the link stays until the finish");
    door_check(os64_dom_depart_finish(page.binding, &out) == OS64_JS_OK &&
        !os64_dom_context_frame_element(c1, &holder) && !holder,
        "frames door departure: the finish releases the link");
    door_close(&page);
    door_check(settled(), "frames door departure: teardown returns every allocation");
}

/* THE HOST'S HOOK: a script's own iframe answers in the same script. */
enum { WANT_ASKED, WANT_BOTH, WANT_NOTHING, WANT_FORBIDDEN };
typedef struct {
    DoorPage *page;
    unsigned calls, mode;
    const os64_html_node_t *other;
    os64_dom_context_t *made, *other_made;
    bool forbidden_refused, alias_refused, element_seen;
} DoorWanted;

static os64_dom_context_t *door_wanted_make(DoorWanted *w, const os64_html_node_t *element, const char *url)
{
    os64_js_outcome_t out;
    os64_dom_child_t child = door_child(w->page, &w->page->a, url);
    if (child.state != OS64_DOM_CHILD_ACTIVE) return NULL;
    return os64_dom_context_create(w->page->cluster, w->page->context, child.binding, element, "", &out).context;
}

static void door_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    DoorWanted *w = opaque;
    w->calls++;
    w->element_seen = element && holder == w->page->binding;
    if (!w->element_seen || w->mode == WANT_NOTHING) return;
    os64_js_outcome_t out;
    if (w->mode == WANT_FORBIDDEN) {
        os64_dom_child_t candidate = door_child(w->page, &w->page->a, "https://a.test/candidate");
        os64_dom_context_t *first = os64_dom_context_child(w->page->context, 0);
        bool busy = os64_dom_context_replace(first, os64_dom_context_generation(first), candidate.binding, &out) ==
            OS64_JS_BUSY;
        busy = busy && os64_dom_context_discard(first, os64_dom_context_generation(first), &out) == OS64_JS_BUSY;
        os64_dom_context_result_t root = os64_dom_context_create(w->page->cluster, NULL, candidate.binding, NULL, "",
            &out);
        busy = busy && !root.context && !root.consumed && out.status == OS64_JS_BUSY;
        busy = busy && os64_dom_frames_wanted(w->page->cluster, NULL, NULL, &out) == OS64_JS_BUSY;
        busy = busy && os64_dom_frames_navigation_policy(w->page->cluster, NULL, &out) == OS64_JS_BUSY;
        busy = busy && os64_dom_depart_finish(w->page->binding, &out) == OS64_JS_BUSY;
        w->forbidden_refused = busy && os64_dom_context_generation(first) == 1;
        /* The running script's outcome is refused without a write. */
        os64_js_outcome_t saved = *door_running_outcome;
        os64_dom_context_result_t alias = os64_dom_context_create(w->page->cluster, w->page->context,
            candidate.binding, element, "", door_running_outcome);
        w->alias_refused = !alias.context && !alias.consumed && !memcmp(&saved, door_running_outcome, sizeof(saved));
        /* So is a root binding's admission with no origin: the outcome is
         * asked about before the origin. */
        os64_dom_admission_t root_binding = os64_dom_create_in_realm_with_origin(w->page->cluster, w->page->realm,
            NULL, NULL, NULL, NULL, door_running_outcome);
        w->alias_refused = w->alias_refused && !root_binding.binding && !root_binding.consumed &&
            !memcmp(&saved, door_running_outcome, sizeof(saved));
    }
    w->made = door_wanted_make(w, element, "https://a.test/wanted");
    if (w->mode == WANT_BOTH) w->other_made = door_wanted_make(w, w->other, "https://a.test/other");
}

static void door_wanted_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door hook: parent");
    DoorWanted w = {.page = &page, .mode = WANT_BOTH, .other = door_find(page.document->document, "two")};
    door_check(os64_dom_frames_wanted(page.cluster, door_wanted, &w, &out) == OS64_JS_OK, "frames door hook: set");

    door_run(page.realm,
        "const one=document.getElementById('one'),two=document.getElementById('two');"
        "assert(one.contentWindow!==null&&one.contentWindow===frames[0],'the asked frame');"
        "assert(two.contentWindow===frames[1]&&frames.length===2,'and the other the host chose to make');",
        "frames door hook: one touch may bring several frames into being");
    door_check(w.calls == 1 && w.element_seen && w.made && w.other_made,
        "frames door hook: asked once, for the touched element; the second read found its context");

    w.mode = WANT_ASKED;
    w.calls = 0;
    door_run(page.realm,
        "const f=document.createElement('iframe');"
        "assert(f.contentWindow===null&&f.contentDocument===null,'a disconnected iframe asks nothing');"
        "document.body.appendChild(f);"
        "const w=f.contentWindow;"
        "assert(w!==null&&w===frames[2]&&w.parent===window&&w.top===window,'made inside the same script');"
        "const d=f.contentDocument;"
        "assert(d===w.document&&d.body instanceof w.HTMLElement&&!(d.body instanceof HTMLElement),"
        "'its document, of its own realm');",
        "frames door hook: an appended iframe's contentWindow in the same script");
    door_check(w.calls == 1, "frames door hook: the disconnected reads never reached the host");

    w.mode = WANT_FORBIDDEN;
    w.calls = 0;
    door_run(page.realm,
        "const f=document.createElement('iframe');document.body.appendChild(f);"
        "assert(f.contentWindow===frames[3],'made after the refusals');",
        "frames door hook: the host's other calls are refused inside the hook");
    door_check(w.calls == 1 && w.forbidden_refused && w.alias_refused && w.made,
        "frames door hook: replace, discard, root creation, policy and hook changes and a finish refuse BUSY, "
        "the running outcome is never written (by a child's context or a root binding's admission), and the "
        "child is still made");

    w.mode = WANT_NOTHING;
    w.calls = 0;
    door_run(page.realm,
        "const f=document.createElement('iframe');document.body.appendChild(f);"
        "assert(f.contentWindow===null&&f.contentDocument===null,'the host made nothing');",
        "frames door hook: a host that makes nothing answers null");
    door_check(w.calls == 2, "frames door hook: each read asks again");

    door_check(os64_dom_frames_wanted(page.cluster, NULL, NULL, &out) == OS64_JS_OK, "frames door hook: cleared");
    w.calls = 0;
    door_run(page.realm,
        "const f=document.createElement('iframe');document.body.appendChild(f);"
        "assert(f.contentWindow===null&&frames.length===4,'no hook, nothing made');",
        "frames door hook: with no hook the same script reads null");
    door_check(w.calls == 0, "frames door hook: a cleared hook is never called");
    door_close(&page);
    door_check(settled(), "frames door hook: teardown returns every allocation");
}

/* With the modern switch off, the frames row is gone whole; the windows
 * still know each other. */
static void door_classic_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, false, true) && door_root(&page), "frames door classic: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    door_check(os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context != NULL,
        "frames door classic: a child");
    door_run(page.realm,
        "const one=document.getElementById('one');"
        "assert(!('contentWindow' in one)&&!('contentDocument' in one)&&!('getSVGDocument' in one),'no members');"
        "assert(typeof HTMLIFrameElement==='undefined','no interface');"
        "assert(frames.length===1&&frames[0].parent===window,'the window tree');",
        "frames door classic: none of the members exist");
    door_close(&page);
    door_check(settled(), "frames door classic: teardown returns every allocation");
}

void dom_frames_door_cases(door_check_fn check, door_settled_fn settled)
{
    door_check = check;
    door_tree_cases(settled);
    door_cluster_refusals(settled);
    door_element_cases(settled);
    door_child_refusals(settled);
    door_change_cases(settled);
    door_departure_cases(settled);
    door_wanted_cases(settled);
    door_classic_cases(settled);
}
