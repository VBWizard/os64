/* THE FRONT DOOR'S CASE (IFRAME.md § The cluster and the window proxy, the
 * F.17 slice): a host that has only libdom's exported names stands up a
 * parent and two children of different origins from HTML bytes and reads
 * across them. This file is its own translation unit, compiled with the
 * public include directories alone, and test_dom_host.sh refuses it a
 * quoted #include, so nothing private can reach it. It is linked into the
 * DOM host's probe, which hands it the probe's check, a question about
 * whether every allocation came back, and a cut that fails one of the
 * binding's allocations. */
#include <dom/canvas.h>
#include <dom/dom.h>
#include <dom/frames.h>
#include <dom/media.h>
#include <dom/windows.h>
#include <html/html.h>
#include <page/page.h>
#include <way/csp.h>
#include <way/frame_policy.h>
#include <way/origin.h>
#include <way/sandbox.h>
#include <os64/js.h>
#include <os64/js_engine.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_dom_frames_door_inert.inc"

typedef void (*door_check_fn)(int passed, const char *name);
typedef bool (*door_settled_fn)(void);
/* The binding's `after`th allocation from now fails, and must: an arm no
 * allocation meets before the next call fails the probe at exit; 0 disarms. */
typedef void (*door_cut_fn)(size_t after);
/* Ends the arm with no complaint, for a sweep whose last cut may go
 * unreached: whether an allocation met it. */
typedef bool (*door_cut_end_fn)(void);
void dom_frames_door_cases(door_check_fn check, door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end);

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

/* The host's clocks, which stand still at 2 s unless a case moves them:
 * door_clock_ms moves both (and is put back to 0 before the case ends);
 * door_clock_us moves the microsecond clock alone (and is put back to
 * 2 s). */
static uint64_t door_clock_ms;
static uint64_t door_clock_us = 2000000;
static uint64_t door_ms(void *opaque) { (void)opaque; return 2000 + door_clock_ms; }
static uint64_t door_us(void *opaque) { (void)opaque; return door_clock_us + door_clock_ms * 1000; }

/* A blob URL store (with randomness for its names) and the MediaSource
 * switch every binding made while they are set is given; a case that sets
 * them puts them back before it ends. */
static os64_dom_blob_store_t *door_blobs;
static bool door_media_source;
/* DOM Range and the Selection API's members, for every binding made while
 * it is set; a case that sets it clears it before it ends. */
static bool door_ranges;

/* A realm the next entropy read retires before it answers, as a host whose
 * window ends while it is asked; the read clears it. */
static os64_js_realm_t *door_entropy_retires;
/* Every entropy read, so a case can say a member asked the host nothing. */
static unsigned door_entropy_reads;

/* A blob URL's UUID wants randomness: bytes spread as a random source's
 * are (xorshift64*), so no two names are one and their hashes fall in the
 * store's table as real names' do, runs of neighbours included. */
static bool door_entropy(void *opaque, uint8_t *out, size_t length)
{
    (void)opaque;
    static uint64_t state = 0x9e3779b97f4a7c15ull;
    door_entropy_reads++;
    for (size_t i = 0; i < length; i++) {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        out[i] = (uint8_t)((state * 0x2545f4914f6cdd1dull) >> 56);
    }
    if (door_entropy_retires != NULL) {
        os64_js_outcome_t out_retire;
        os64_js_realm_t *realm = door_entropy_retires;
        door_entropy_retires = NULL;
        door_check(os64_js_realm_retire(realm, OS64_JS_ABI_ID, &out_retire) == OS64_JS_OK,
            "frames door: the entropy read retires its window");
    }
    return true;
}

/* A binding made while it is set has door_entropy without blobs; a case
 * that sets it clears it before it makes the next binding. */
static bool door_random;

static os64_dom_options_t door_options(const char *url, bool modern)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = url;
    options.modern = modern;
    options.shadow_trees = modern;
    options.blobs = door_blobs;
    options.media_source = door_media_source;
    options.ranges = door_ranges;
    if (door_blobs || door_random) options.entropy = door_entropy;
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

/* A script run for its answer and counted as no check: whether it ran to
 * the end without throwing. */
static bool door_quiet(os64_js_realm_t *realm, const char *body)
{
    os64_js_outcome_t out;
    door_running_outcome = &out;
    os64_js_status_t status = os64_js_realm_run(realm, body, strlen(body), "frames door quiet", &out);
    door_running_outcome = NULL;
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
    way_origin_t root;          /* the origin the root was bound with */
    bool modern;
} DoorPage;

static bool door_open_showing(DoorPage *page, bool modern, bool settings, const char *html);

static bool door_open(DoorPage *page, bool modern, bool settings)
{
    return door_open_showing(page, modern, settings, door_parent_html);
}

static bool door_open_audio(DoorPage *page, bool modern, bool settings, const char *html,
    const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live);

static bool door_open_showing(DoorPage *page, bool modern, bool settings, const char *html)
{
    return door_open_audio(page, modern, settings, html, NULL, NULL);
}

/* How many times the usual memory a page opened now gets: a case that
 * fills the cluster's 65 contexts needs more than one page's worth. */
static size_t door_memory_scale = 1;
/* The engine's native stack budget a page opened now gets; 0, 256 KiB. */
static size_t door_stack_bytes;
/* The fallback base a page opened now is handed (os64_dom_options_t
 * .base_url); NULL, its address. */
static const char *door_root_base;
/* The sandbox word a page opened now is made with (os64_dom_options_t
 * .sandbox); 0, none. */
static uint32_t door_root_sandbox;

static bool door_open_at(DoorPage *page, bool modern, bool settings, const char *html,
    const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live, const char *url);

static bool door_open_audio(DoorPage *page, bool modern, bool settings, const char *html,
    const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live)
{
    return door_open_at(page, modern, settings, html, provider, live, NULL);
}

/* With a provider or a live table, the binding is made by the audio
 * constructor; with neither, by the plain one. The root is at `url` and of
 * its origin (an opaque one a token of the cluster's naming it), or, with
 * no `url`, https://a.test/parent of a.test. */
static bool door_open_at(DoorPage *page, bool modern, bool settings, const char *html,
    const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live, const char *url)
{
    memset(page, 0, sizeof(*page));
    page->modern = modern;
    size_t scale = door_memory_scale;
    os64_js_config_t config = {.limits = {scale * (64u << 20), door_stack_bytes ? door_stack_bytes : 256 * 1024,
        64 * 1024, 1000, 100}};
    os64_js_outcome_t out;
    if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &page->runtime, &out) != OS64_JS_OK)
        return false;
    os64_dom_cluster_limits_t limits = {scale * (64u << 20), scale * (16u << 20), scale * (8u << 20),
        scale * (256u << 20), scale * (128u << 20)};
    page->cluster = settings ? os64_dom_cluster_create_with_browser_jobs(page->runtime, &limits, &out)
                             : os64_dom_cluster_create(page->runtime, &limits, &out);
    page->realm = os64_js_primary_realm(page->runtime, OS64_JS_ABI_ID, &out);
    if (!page->cluster || !page->realm) return false;
    way_origin_of("https://a.test/", 0, &page->a);
    way_origin_of("https://b.test/", 0, &page->b);
    way_origin_t origin = page->a;
    if (url) {
        way_origin_of(url, 0, &origin);
        if (origin.opaque && !os64_dom_cluster_opaque_origin_for(page->cluster, &origin, &origin)) return false;
    }
    page->root = origin;
    DoorDocument d = door_parse(html);
    os64_dom_options_t options = door_options(url ? url : "https://a.test/parent", modern);
    if (!url) options.base_url = door_root_base;
    options.sandbox = door_root_sandbox;
    os64_dom_admission_t admission = provider || live
        ? os64_dom_create_in_realm_with_origin_and_audio(page->cluster, page->realm,
            d.document, d.state, &options, &origin, provider, live, &out)
        : os64_dom_create_in_realm_with_origin(page->cluster, page->realm,
            d.document, d.state, &options, &origin, &out);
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

/* What door_child_showing's options say of the document holding the frame. */
static os64_dom_holder_t door_holder;

/* What a child made while it is set is given to aim its links and forms. */
static bool (*door_child_follow)(void *, const os64_dom_follow_t *);
/* A child binding of `origin` showing `html`, not yet in a context; its
 * document goes to `*document` when that is not NULL. */
static os64_dom_child_t door_child_showing(DoorPage *page, const way_origin_t *origin, const char *url,
    const char *html, os64_html_document_t **document)
{
    DoorDocument d = door_parse(html);
    if (document) *document = d.document;
    os64_dom_options_t options = door_options(url, page->modern);
    options.holder = door_holder;
    options.follow = door_child_follow;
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
        os64_dom_context_discard(c1.context, 1, true, &out) == OS64_JS_OK &&
        !os64_dom_context_frame_element(c1.context, NULL),
        "frames door: the link is held until the discard releases it");

    door_close(&page);
    door_check(settled(), "frames door: teardown returns every allocation");
}

/* A frame's about:blank inherits its origin, and is a secure context by
 * that origin, not by its address: not under an http origin, yes under an
 * https one; one bound with an opaque origin takes its holder's answer, as
 * the host says it (options.holder). [SecureContext] members follow
 * (crypto.subtle, crypto.randomUUID). */
static void door_secure_cases(door_settled_fn settled)
{
    static const char html[] =
        "<!doctype html><html><head><title>parent</title></head><body>"
        "<iframe id=plain></iframe><iframe id=tls></iframe><iframe id=none></iframe></body></html>";
    static const char blank[] = "<html><head></head><body></body></html>";
    DoorPage page;
    door_check(door_open_showing(&page, true, true, html) && door_root(&page), "frames door secure: parent");
    way_origin_t http, opaque;
    way_origin_of("http://c.test/", 0, &http);
    door_check(os64_dom_cluster_opaque_origin(page.cluster, &opaque), "frames door secure: an opaque origin");
    os64_dom_child_t plain = door_child_showing(&page, &http, "about:blank", blank, NULL);
    os64_dom_child_t tls = door_child_showing(&page, &page.a, "about:blank", blank, NULL);
    os64_dom_child_t none = door_child_showing(&page, &opaque, "about:blank", blank, NULL);
    os64_dom_child_t page_http = door_child_showing(&page, &http, "http://c.test/page", blank, NULL);
    /* What the host says of the holder is an opaque about: document's
     * answer, and no other document's; with nothing said, `none` above, the
     * address answers. */
    door_holder = OS64_DOM_HOLDER_SECURE;
    os64_dom_child_t held_secure = door_child_showing(&page, &opaque, "about:blank#x", blank, NULL);
    door_holder = OS64_DOM_HOLDER_NONE;
    os64_dom_child_t none_other = door_child_showing(&page, &opaque, "about:blank#x", blank, NULL);
    door_holder = OS64_DOM_HOLDER_INSECURE;
    os64_dom_child_t held = door_child_showing(&page, &opaque, "about:srcdoc", blank, NULL);
    os64_dom_child_t held_tls = door_child_showing(&page, &page.a, "about:srcdoc", blank, NULL);
    os64_dom_child_t held_page = door_child_showing(&page, &page.a, "https://a.test/page", blank, NULL);
    door_holder = OS64_DOM_HOLDER_NONE;
    door_check(plain.state == OS64_DOM_CHILD_ACTIVE && tls.state == OS64_DOM_CHILD_ACTIVE &&
        none.state == OS64_DOM_CHILD_ACTIVE && page_http.state == OS64_DOM_CHILD_ACTIVE,
        "frames door secure: four children");
    os64_js_outcome_t out;
    os64_dom_context_result_t c1 = os64_dom_context_create(page.cluster, page.context, plain.binding,
        door_find(page.document->document, "plain"), "", &out);
    os64_dom_context_result_t c2 = os64_dom_context_create(page.cluster, page.context, tls.binding,
        door_find(page.document->document, "tls"), "", &out);
    os64_dom_context_result_t c3 = os64_dom_context_create(page.cluster, page.context, none.binding,
        door_find(page.document->document, "none"), "", &out);
    door_check(c1.context && c2.context && c3.context, "frames door secure: three contexts");
    door_run(plain.realm,
        "assert(isSecureContext===false,'not secure');"
        "assert(crypto.subtle===undefined&&!('subtle' in crypto)&&!('randomUUID' in crypto),'no secure members');",
        "frames door secure: an about:blank of an http origin is not a secure context");
    door_run(tls.realm,
        "assert(isSecureContext===true,'secure');"
        "assert(typeof crypto.subtle==='object'&&typeof crypto.randomUUID==='function','secure members');",
        "frames door secure: an about:blank of an https origin is one");
    door_run(none.realm, "assert(isSecureContext===true&&typeof crypto.subtle==='object','secure');",
        "frames door secure: an about:blank of an opaque origin no frame holds is one by its address");
    door_run(held_secure.realm, "assert(isSecureContext===true&&typeof crypto.subtle==='object','its holder');",
        "frames door secure: an about: document of an opaque origin is one in a holder that is one");
    door_run(none_other.realm, "assert(isSecureContext===false&&!('subtle' in crypto),'its address');",
        "frames door secure: one no frame holds is not one at an address that is not trustworthy");
    door_run(held.realm, "assert(isSecureContext===false&&!('subtle' in crypto),'not secure');",
        "frames door secure: an about:srcdoc of an opaque origin is not one in a holder that is not");
    door_run(held_tls.realm, "assert(isSecureContext===true,'its origin');",
        "frames door secure: an about:srcdoc of an https origin is judged by that origin");
    door_run(held_page.realm, "assert(isSecureContext===true,'its address');",
        "frames door secure: an https page is judged by its address alone");
    door_run(page_http.realm, "assert(isSecureContext===false,'its address');",
        "frames door secure: an http page by its address, as before");
    /* A data: or blob: document by its origin (Chrome 159, the frames-f3
     * kit's chrome_f316.txt D1.secure and B1.secure). */
    os64_dom_child_t data = door_child_showing(&page, &opaque, "data:text/html,x", blank, NULL);
    os64_dom_child_t blob_tls = door_child_showing(&page, &page.a, "blob:https://a.test/0b", blank, NULL);
    os64_dom_child_t blob_http = door_child_showing(&page, &http, "blob:http://c.test/0b", blank, NULL);
    os64_dom_child_t blob_none = door_child_showing(&page, &opaque, "blob:null/0b", blank, NULL);
    door_run(data.realm, "assert(isSecureContext===false,'opaque');",
        "frames door secure: a data: document, of an opaque origin, is not a secure context");
    door_run(blob_tls.realm, "assert(isSecureContext===true,'https');",
        "frames door secure: a blob: document of an https origin is one");
    door_run(blob_http.realm, "assert(isSecureContext===false,'http');",
        "frames door secure: a blob: document of an http origin is not");
    door_run(blob_none.realm, "assert(isSecureContext===false,'opaque');",
        "frames door secure: a blob: document of an opaque origin is not");
    door_close(&page);
    door_check(settled(), "frames door secure: teardown returns every allocation");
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
    door_run(page.realm,
        "document.body.append(loose);assert(loose.isConnected&&loose.contentWindow===null,'put back, no context');",
        "frames door elements: the refused iframe is put back");
    /* A frame's name has no cap of libdom's own (the cluster's budget is the
     * limit): 300 bytes are taken whole. */
    char name[301];
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    r = os64_dom_context_create(page.cluster, page.context, candidate.binding, loose, name, &out);
    size_t name_length = 0;
    const char *held = r.context ? os64_dom_window_name(candidate.binding, &name_length) : NULL;
    door_check(r.context && r.consumed && held && name_length == 300 && !memcmp(held, name, 300),
        "frames door elements: the refusals held nothing, and a name of 300 bytes is taken whole");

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
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, "frames door child refusals: discard");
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
     * a function it left with the parent reads its own window's members
     * answered from the browsing context, which answer for the window the
     * frame shows now, held to it, as Chrome 159's do (kit chrome_f36x.txt,
     * `cross old frameElement`, `old parent`, `old closed`): across origins
     * frameElement is a SecurityError, parent the page, closed false. */
    door_run(first.realm,
        "parent.oldReader=()=>{let fe;try{fe=frameElement}catch(e){fe=e.name}return [fe,parent,closed];};",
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
    door_run(page.realm, "const r=oldReader();assert(r[0]==='SecurityError'&&r[1]===window&&r[2]===false,String(r));",
        "frames door changes: the replaced document's realm reads its frame's window as it is now, held to its origin");

    door_check(os64_dom_context_discard(c2, 1, true, &out) == OS64_JS_OK && os64_dom_context_generation(c2) == 2 &&
        !os64_dom_context_frame_element(c2, NULL) && os64_dom_context_child(page.context, 1) == NULL &&
        os64_dom_context_discard(c2, 2, true, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door changes: discard releases the element and leaves a tombstone");
    door_run(page.realm,
        "assert(frames.length===1&&keptSecond.closed===true,'closed');"
        "const two=document.getElementById('two');"
        "assert(two.contentWindow===null&&two.contentDocument===null,'no context');",
        "frames door changes: a kept proxy of a discarded frame is closed");
    door_close(&page);
    door_check(settled(), "frames door changes: teardown returns every allocation");
}

/* THE MEMBERS ANSWERED FROM THE BROWSING CONTEXT, after the frame moved on
 * (core.c d_context_window): the old document's code reading them bare,
 * and the members it kept called on the frame's proxy, answer for the
 * window the frame shows now and are held to it with each member's own
 * cross-origin word. Every row is Chrome 159's (kit chrome_f36x.txt),
 * across origins (a.test to b.test) and within one, but the Location
 * object kept from the old window: it follows the document shown now
 * (window.c location_member), so across origins the page is refused it
 * and within one it reads the new address and its hash setter asks the
 * frame's navigation, where Chrome reads the old address and navigates
 * nothing (DIVERGENCES.md). The last row is a member answered from the old
 * window's own binding, called bare (core.c d_member_callback): across
 * origins the window shown now refuses the old code, and within one the
 * retired old window takes the timer and never runs it, as Chrome does
 * (kit chrome_f36_retired.txt, `rt_a navigated timer t`; timer.c
 * timer_set). */
static const char door_kept_leave[] =
    "const d=n=>{for(let o=window;o;o=Object.getPrototypeOf(o)){const x=Object.getOwnPropertyDescriptor(o,n);if(x)return x}};"
    "parent.oldF={name:()=>name,setName:v=>{name=v;return name},length:()=>length,parent:()=>parent,top:()=>top,"
    "frameElement:()=>frameElement,closed:()=>closed,opener:()=>opener,close:()=>close(),href:()=>location.href,"
    "setHash:v=>{location.hash=v;return location.hash},loc:location,closeM:close,timer:()=>typeof setTimeout(()=>{},0),g:{}};"
    "for(const n of ['name','length','parent','top','frameElement','closed','opener','location'])parent.oldF.g[n]=d(n);";
static const char door_kept_rows[] =
    "const o=oldF,P=frames[keptIndex];"
    "const t=f=>{try{const v=f();return v===null?'null':v===undefined?'undefined':v===window?'page':v===P?'proxy':"
    "typeof v==='object'?(v.nodeName||'object'):String(v)}catch(e){return e.name}};"
    "globalThis.keptRows=[t(o.name),t(()=>o.setName('r2')),t(()=>o.g.name.get.call(P)),t(()=>o.g.name.set.call(P,'r3')),"
    "t(o.length),t(()=>o.g.length.get.call(P)),t(o.parent),t(()=>o.g.parent.get.call(P)),t(o.top),"
    "t(()=>o.g.top.get.call(P)),t(o.frameElement),t(()=>o.g.frameElement.get.call(P)),t(o.closed),"
    "t(()=>o.g.closed.get.call(P)),t(o.opener),t(()=>o.g.opener.get.call(P)),t(o.href),"
    "t(()=>o.g.location.get.call(P).href),t(()=>o.loc.href),t(()=>{o.loc.hash='h1';return 'set'}),"
    "t(()=>o.setHash('h2')),t(()=>o.closeM.call(P)),t(o.close),t(()=>P.closed),t(o.timer)].join(',');";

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

/* A network that answers nothing by itself: it records what it was asked
 * and what was cancelled. */
typedef struct {
    unsigned started, cancelled;
    uint32_t tokens[4];
    uint64_t ids[4], cancelled_ids[4];
} DoorNet;

static uint64_t door_net_start(void *opaque, const os64_dom_request_t *request, uint32_t token)
{
    (void)request;
    DoorNet *n = opaque;
    if (n->started >= 4) return 0;
    n->tokens[n->started] = token;
    n->ids[n->started] = 100 + n->started;
    return n->ids[n->started++];
}

static void door_net_cancel(void *opaque, uint64_t id)
{
    DoorNet *n = opaque;
    if (n->cancelled < 4) n->cancelled_ids[n->cancelled] = id;
    n->cancelled++;
}

/* A CALLBACK THAT CAN NEVER RUN (libdom report.c d_capture_retired): the
 * page registers a removed frame's functions on its own live window. Each
 * registration answers as a live one does and the callback never runs, as
 * Chrome 159 answers (frames-f3 kit chrome_f36b.txt, the A rows): a timer,
 * a frame and an idle callback their handles, the rest undefined, a
 * handler read back as set. A remove finds nothing, an aborted signal
 * stays quiet, and the ones the page registered while the frame lived are
 * refused when they would run (libjs realm_call). A NodeFilter and a
 * forEach, whose answers the call needs at once, throw Chrome's Error
 * (chrome_f36b_ce.txt, `A TreeWalker filter`; chrome_f36b_e.txt, the H
 * rows). */
static void door_retired_callback_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door retired callback: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    door_check(c1 != NULL, "frames door retired callback: a child");
    door_run(page.realm, "globalThis.box={n:0,why:[]};", "frames door retired callback: the page's counter");
    door_run(first.realm,
        "const b=parent.box;parent.dead=w=>()=>{b.n++;b.why.push(w)};"
        "parent.deadObject={handleEvent(){b.n++;b.why.push('object')}};",
        "frames door retired callback: the frame makes its functions");
    door_run(page.realm,
        "setTimeout(dead('live timeout'),0);setInterval(dead('live interval'),0);requestAnimationFrame(dead('live frame'));"
        "addEventListener('early',dead('live listener'));document.body.onclick=dead('live handler');",
        "frames door retired callback: the page registers them while the frame lives");
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, "frames door retired callback: the frame is removed");
    door_run(page.realm,
        "const id=v=>typeof v==='number'&&v>0;"
        "assert(id(setTimeout(dead('timeout'),0)),'setTimeout');assert(id(setInterval(dead('interval'),0)),'setInterval');"
        "assert(id(requestAnimationFrame(dead('frame'))),'requestAnimationFrame');"
        "assert(id(requestIdleCallback(dead('idle'))),'requestIdleCallback');"
        "assert(queueMicrotask(dead('microtask'))===undefined,'queueMicrotask');"
        "const f=dead('listener');assert(addEventListener('x',f)===undefined,'addEventListener');"
        "assert(removeEventListener('x',f)===undefined,'removeEventListener');"
        "addEventListener('x',deadObject);"
        "const ac=new AbortController();"
        "addEventListener('x',dead('options'),{once:true,passive:true,signal:ac.signal});ac.abort();"
        "const h=dead('handler');document.body.onclick=h;assert(document.body.onclick===h,'the handler reads back');"
        "new MutationObserver(dead('mutation')).observe(document.body,{childList:true});"
        "new ResizeObserver(dead('resize')).observe(document.body);"
        "new IntersectionObserver(dead('intersection')).observe(document.body);"
        "const mc=new MessageChannel(),pm=dead('port');mc.port1.onmessage=pm;assert(mc.port1.onmessage===pm,'the port handler reads back');"
        "mc.port2.postMessage(1);"
        "const xhr=new XMLHttpRequest(),xl=dead('xhr');xhr.onload=xl;assert(xhr.onload===xl,'the request handler reads back');"
        "assert(navigator.mediaSession.setActionHandler('play',dead('session'))===undefined,'setActionHandler');"
        "let walked;try{document.createTreeWalker(document.body,1,dead('filter')).nextNode()}catch(e){walked=e}"
        "assert(walked&&walked.name==='Error'&&walked.message==='The provided callback is no longer runnable.',"
        "'a filter that can never run throws as Chrome does: '+walked);"
        "const fd=new FormData();fd.append('a','1');"
        "for(const [k,o] of [['URLSearchParams',new URLSearchParams('a=1')],['Headers',new Headers({a:'1'})],['FormData',fd]]){"
        "let each;try{o.forEach(dead(k))}catch(e){each=e}"
        "assert(each&&each.name==='Error'&&each.message==='The provided callback is no longer runnable.',"
        "k+'.forEach throws as Chrome does: '+each)}"
        /* A live object whose method is the frame's: Chrome runs both
         * (DEBTS, "A retired realm's code is refused"). */
        "let accepted;try{accepted=document.createTreeWalker(document.body,1,{acceptNode:dead('acceptNode')}).nextNode()}"
        "catch(e){accepted=e}"
        "assert(accepted instanceof Error&&accepted.name==='InvalidStateError',"
        "'a live filter object\\'s retired acceptNode: '+accepted);"
        "addEventListener('x',{handleEvent:dead('handleEvent')});"
        "dispatchEvent(new Event('x'));dispatchEvent(new Event('early'));"
        "document.body.dispatchEvent(new Event('click'));"
        "document.body.appendChild(document.createElement('p'));",
        "frames door retired callback: every registration answers as a live one");
    for (unsigned turn = 0; turn < 3; turn++) {
        os64_dom_timer_fire(page.binding, UINT64_MAX / 2, &out);
        os64_dom_animation_fire(page.binding, UINT64_MAX / 2, 16667, &out);
        os64_dom_idle_run(page.binding, &out);
        os64_dom_message_fire(page.binding, &out);
    }
    /* The media key the session's kept handler stands for: the call meets
     * the refusal and says nothing, and the handler keeps the action's
     * place, so the browser's own answer does not run in its stead. */
    os64_js_outcome_t press;
    door_check(os64_dom_media_session_action(page.binding, OS64_DOM_MEDIA_SESSION_PLAY, &press) &&
        press.status == OS64_JS_OK, "frames door retired callback: a play press meets the refusal quietly");
    os64_dom_media_session_t session;
    door_check(os64_dom_media_session_state(page.binding, &session) &&
        (session.handled & (1u << OS64_DOM_MEDIA_SESSION_PLAY)) != 0,
        "frames door retired callback: the kept handler still answers play, the default with it");
    door_run(page.realm, "assert(box.n===0,box.why.join());",
        "frames door retired callback: none of them ran, the ones registered while the frame lived included");
    door_check(os64_dom_timer_next(page.binding) == UINT64_MAX && os64_dom_animation_next(page.binding) == UINT64_MAX &&
        os64_dom_idle_next(page.binding) == UINT64_MAX,
        "frames door retired callback: no timer, frame or idle callback is left waiting");
    door_close(&page);
    door_check(settled(), "frames door retired callback: teardown returns every allocation");
}

static void door_still_view(void *opaque, os64_dom_view_t *out)
{
    (void)opaque;
    *out = (os64_dom_view_t){.width = 100, .height = 50};
}

/* A PROMISE A MEMBER'S STEPS MAKE IS ITS RECEIVER'S (libdom internal.h
 * d_object_realm): the page keeps a frame's promise-returning members,
 * removes the frame or navigates it away, and calls each on its own
 * objects. The steps' promise is the page's realm's and settles, its value
 * and a rejection the steps make the page's too, a streamed body's
 * included, while a refusal before the steps (an argument that does not
 * convert, a body already read, a name that is no custom element's, a
 * document with no fullscreen element) is a promise of the frame's realm
 * rejected with its error, and so is fetch's every network error, the
 * start the host refuses and the answer that is one: every row is Chrome
 * 159's (frames-f3 kit chrome_f36b_d.txt, the D rows; chrome_f36b_e.txt
 * and chrome_f36b_enav.txt, the E rows, a removed frame's and a navigated
 * one's alike). A promise of the retired realm's that waited could never
 * be settled, and neither could a SubtleCrypto answer whose settle queue
 * was asked for from it: the refused digest goes first, so it is what
 * asks. */
static void door_kept_promise_run(door_settled_fn settled, bool navigated)
{
    const char *gone = navigated ? "frames door kept promise (navigated)" : "frames door kept promise (removed)";
    char name[160];
    DoorPage page;
    os64_js_outcome_t out;
    snprintf(name, sizeof(name), "%s: parent", gone);
    door_check(door_open(&page, true, true) && door_root(&page), name);
    /* A view, so that the view steps run and settle fullscreen's promise. */
    os64_dom_view_provider_t view = {.read = door_still_view};
    os64_dom_set_view(page.binding, &view);
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    snprintf(name, sizeof(name), "%s: a child", gone);
    door_check(c1 != NULL, name);
    snprintf(name, sizeof(name), "%s: the frame's members kept", gone);
    door_run(first.realm,
        "parent.km={fetch,text:Response.prototype.text,json:Response.prototype.json,"
        "arrayBuffer:Response.prototype.arrayBuffer,bytes:Response.prototype.bytes,blob:Blob.prototype.text,"
        "blobAB:Blob.prototype.arrayBuffer,blobBytes:Blob.prototype.bytes,decode:HTMLImageElement.prototype.decode,"
        "wd:CustomElementRegistry.prototype.whenDefined,replace:CSSStyleSheet.prototype.replace,"
        "lock:ScreenOrientation.prototype.lock,fs:Element.prototype.requestFullscreen,"
        "exitFs:Document.prototype.exitFullscreen,"
        "play:HTMLMediaElement.prototype.play,digest:crypto.subtle&&SubtleCrypto.prototype.digest,"
        "P:Promise.prototype,O:Object};",
        name);
    if (navigated) {
        os64_dom_child_t next = door_child(&page, &page.a, "https://a.test/next");
        snprintf(name, sizeof(name), "%s: the frame is navigated away", gone);
        door_check(os64_dom_context_replace(c1, 1, next.binding, &out) == OS64_JS_OK, name);
    } else {
        snprintf(name, sizeof(name), "%s: the frame is removed", gone);
        door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, name);
    }
    DoorNet net = {0};
    os64_dom_network_t network = {.start = door_net_start, .cancel = door_net_cancel, .opaque = &net};
    os64_dom_set_network(page.binding, &network);
    snprintf(name, sizeof(name), "%s: each member called on the page's own object", gone);
    door_run(page.realm,
        "globalThis.r={};globalThis.mine={};"
        "const whose=v=>v instanceof Promise?'page':Object.getPrototypeOf(v)===km.P?'frame':'other';"
        "globalThis.of=v=>v===null||(typeof v!=='object'&&typeof v!=='function')?'prim':"
        "v instanceof Object?'page':v instanceof km.O?'frame':'other';"
        "globalThis.s=(k,f)=>{try{const p=f();mine[k]=whose(p);r[k]='none';"
        "p.then(v=>r[k]='ok:'+of(v),e=>r[k]='rejected:'+e.name+':'+of(e))}catch(e){r[k]='threw '+e.name}};"
        "const json=()=>new Response(new ReadableStream({start(c){c.enqueue(new Uint8Array([123,34,97,34,58,49,125]));c.close()}}));"
        "s('fetch',()=>km.fetch.call(window,'https://a.test/x'));"
        "s('fetch error',()=>km.fetch.call(window,'https://a.test/y'));"
        "s('text',()=>km.text.call(new Response('x')));"
        "s('json',()=>km.json.call(new Response('{\"a\":1}')));"
        "s('json bad',()=>km.json.call(new Response('{')));"
        "s('arrayBuffer',()=>km.arrayBuffer.call(new Response('x')));"
        "s('bytes',()=>km.bytes.call(new Response('x')));"
        "s('text streamed',()=>km.text.call(json()));"
        "s('json streamed',()=>km.json.call(json()));"
        "s('arrayBuffer streamed',()=>km.arrayBuffer.call(json()));"
        "s('blob',()=>km.blob.call(new Blob(['x'])));"
        "s('blob arrayBuffer',()=>km.blobAB.call(new Blob(['x'])));"
        "s('blob bytes',()=>km.blobBytes.call(new Blob(['x'])));"
        "s('decode',()=>km.decode.call(new Image()));"
        "s('wd',()=>km.wd.call(customElements,'kept-x'));customElements.define('kept-x',class extends HTMLElement{});"
        "s('replace',()=>km.replace.call(new CSSStyleSheet(),'p{}'));"
        "s('lock',()=>km.lock.call(screen.orientation,'any'));"
        "s('fs',()=>km.fs.call(document.body));"
        "s('exitFs',()=>km.exitFs.call(document));"
        "s('play',()=>km.play.call(document.createElement('audio')));"
        "if(km.digest)s('digest bad',()=>km.digest.call(crypto.subtle,'nope',new Uint8Array(1)));"
        "if(km.digest)s('digest',()=>km.digest.call(crypto.subtle,'SHA-1',new Uint8Array(1)));"
        "s('fetch none',()=>km.fetch.call(window));"
        "s('text used',()=>{const b=new Response('x');b.text();return km.text.call(b)});"
        "s('wd bad',()=>km.wd.call(customElements,'nodash'));"
        "s('lock none',()=>km.lock.call(screen.orientation));",
        name);
    /* The host answers the first fetch and fails the second; with no
     * network, the third is refused at its start. */
    snprintf(name, sizeof(name), "%s: the host was asked for both fetches", gone);
    door_check(net.started == 2, name);
    os64_dom_response_t ok = {.ok = true, .type = WAY_TYPE_BASIC, .status = 200, .status_text = "OK",
        .url = "https://a.test/x", .has_body = true, .body = "hi", .body_length = 2};
    os64_dom_response_t failed = {.ok = false};
    snprintf(name, sizeof(name), "%s: the host answers both", gone);
    door_check(os64_dom_fetched(page.binding, net.tokens[0], &ok, &out) == OS64_JS_OK &&
        os64_dom_fetched(page.binding, net.tokens[1], &failed, &out) == OS64_JS_OK, name);
    os64_dom_set_network(page.binding, NULL);
    snprintf(name, sizeof(name), "%s: a fetch with no network", gone);
    door_run(page.realm, "s('fetch refused',()=>km.fetch.call(window,'https://a.test/z'));", name);
    for (unsigned turn = 0; turn < 3; turn++) {
        os64_dom_timer_fire(page.binding, UINT64_MAX / 2, &out);
        os64_dom_animation_fire(page.binding, UINT64_MAX / 2, 16667, &out);
        os64_dom_idle_run(page.binding, &out);
        while (os64_dom_media_fire(page.binding, &out) || os64_dom_view_step(page.binding, &out)) {
        }
    }
    snprintf(name, sizeof(name), "%s: each promise, value and reason is the page's or the frame's as Chrome's", gone);
    door_run(page.realm,
        "const J=JSON.stringify(r)+JSON.stringify(mine);"
        "const want={fetch:'ok:page','fetch error':'rejected:TypeError:frame','fetch refused':'rejected:TypeError:frame',"
        "text:'ok:prim',json:'ok:page','json bad':'rejected:SyntaxError:page',arrayBuffer:'ok:page',bytes:'ok:page',"
        "'text streamed':'ok:prim','json streamed':'ok:page','arrayBuffer streamed':'ok:page',"
        "blob:'ok:prim','blob arrayBuffer':'ok:page','blob bytes':'ok:page',"
        "decode:'rejected:EncodingError:page',wd:/^ok/,replace:/^ok/,lock:'rejected:NotSupportedError:page',"
        "fs:'rejected:TypeError:page',exitFs:'rejected:TypeError:frame',play:'rejected:NotAllowedError:page',"
        "digest:/^ok/,'fetch none':/^rejected:\\w+:frame$/,'text used':/^rejected:\\w+:frame$/,"
        "'wd bad':/^rejected:\\w+:frame$/,'lock none':/^rejected:\\w+:frame$/,'digest bad':/^rejected:\\w+:frame$/};"
        "const before=['exitFs','fetch none','text used','wd bad','lock none','digest bad'];"
        "for(const k in want){if(!(k in mine)&&k.startsWith('digest'))continue;"
        "assert(mine[k]===(before.includes(k)?'frame':'page'),k+': whose promise '+J);"
        "const w=want[k];assert(typeof w==='string'?r[k]===w:w.test(r[k]),k+': '+r[k]+' '+J)}",
        name);
    door_close(&page);
    snprintf(name, sizeof(name), "%s: teardown returns every allocation", gone);
    door_check(settled(), name);
}

static void door_kept_promise_cases(door_settled_fn settled)
{
    door_kept_promise_run(settled, false);
    door_kept_promise_run(settled, true);
}

static const char *door_chrome_agent(void *opaque)
{
    (void)opaque;
    return "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
           "Chrome/159.0.0.0 Safari/537.36";
}

/* THE PAGE'S MEMBER ON A REMOVED FRAME'S OBJECT: the frame hands the page
 * its objects and is removed, and the page calls its own promise members
 * on them. None throws, and none runs a job in the retired realm: each
 * answers as the DEBTS row "The page's members on a removed frame's
 * objects settle where Chrome waits or refuses" records beside Chrome
 * 159's (frames-f3 kit chrome_f36b_e.txt, the G rows).
 * getHighEntropyValues and replace are Chrome's exactly. */
static void door_retired_receiver_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door retired receiver: parent");
    os64_dom_set_user_agent(page.binding, door_chrome_agent, NULL);
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_set_user_agent(first.binding, door_chrome_agent, NULL);
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    door_check(c1 != NULL, "frames door retired receiver: a child");
    door_run(first.realm,
        "parent.fo={uad:navigator.userAgentData,resp:new Response('x'),blob:new Blob(['x']),img:new Image(),"
        "audio:document.createElement('audio'),subtle:crypto.subtle,sheet:new CSSStyleSheet(),"
        "P:Promise.prototype,O:Object};",
        "frames door retired receiver: the frame's objects kept");
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK,
        "frames door retired receiver: the frame is removed");
    door_run(page.realm,
        "globalThis.r={};globalThis.mine={};"
        "const whose=v=>v instanceof Promise?'page':Object.getPrototypeOf(v)===fo.P?'frame':'other';"
        "const of=v=>v===null||(typeof v!=='object'&&typeof v!=='function')?'prim':"
        "v instanceof Object?'page':v instanceof fo.O?'frame':'other';"
        "const s=(k,f)=>{try{const p=f();mine[k]=whose(p);r[k]='none';"
        "p.then(v=>r[k]='ok:'+of(v),e=>r[k]='rejected:'+e.name+':'+of(e))}catch(e){r[k]='threw '+e.name}};"
        "s('text',()=>Response.prototype.text.call(fo.resp));"
        "s('blob',()=>Blob.prototype.text.call(fo.blob));"
        "s('decode',()=>HTMLImageElement.prototype.decode.call(fo.img));"
        "s('play',()=>HTMLMediaElement.prototype.play.call(fo.audio));"
        "if(crypto.subtle)s('digest',()=>SubtleCrypto.prototype.digest.call(fo.subtle,'SHA-1',new Uint8Array(1)));"
        "s('high',()=>NavigatorUAData.prototype.getHighEntropyValues.call(fo.uad,['platformVersion']));"
        "s('replace',()=>CSSStyleSheet.prototype.replace.call(fo.sheet,'p{}'));",
        "frames door retired receiver: each of the page's members called on the frame's object");
    for (unsigned turn = 0; turn < 3; turn++) {
        os64_dom_timer_fire(page.binding, UINT64_MAX / 2, &out);
        os64_dom_animation_fire(page.binding, UINT64_MAX / 2, 16667, &out);
        os64_dom_idle_run(page.binding, &out);
        while (os64_dom_media_fire(page.binding, &out) || os64_dom_view_step(page.binding, &out)) {
        }
    }
    door_run(page.realm,
        "const J=JSON.stringify(r)+JSON.stringify(mine);"
        "for(const k in r)assert(!r[k].startsWith('threw'),k+' throws nothing '+J);"
        "assert(mine.high==='frame'&&r.high==='none','getHighEntropyValues: the frame\\'s promise, never settled '+J);"
        "const want={text:'ok:prim',blob:'ok:prim',decode:'rejected:EncodingError:frame',"
        "play:'rejected:AbortError:frame',digest:'ok:frame',replace:'ok:frame'};"
        "for(const k in want){if(!(k in mine))continue;"
        "assert(mine[k]==='frame',k+': the frame\\'s promise, '+mine[k]);assert(r[k]===want[k],k+': '+r[k])}",
        "frames door retired receiver: none throws, and each answers as booked");
    door_close(&page);
    door_check(settled(), "frames door retired receiver: teardown returns every allocation");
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
        busy = busy && os64_dom_context_discard(first, os64_dom_context_generation(first), true, &out) == OS64_JS_BUSY;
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

/* THE ACT (dom/frames.h, os64_dom_frame_act_take; CLOCKS.md § 5): libdom
 * keeps when a script connected an iframe or set its src or srcdoc, for
 * the host's frame to begin at; and a frame's navigation request carries
 * when it was asked. The hook makes nothing: the host's frame is a pass
 * away. */
static void door_act_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    (void)opaque; (void)holder; (void)element;
}
static bool door_act_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
    os64_dom_frame_nav_snapshot_t *snapshot)
{
    (void)opaque; (void)source; (void)target; (void)snapshot;
    return true;
}
static bool door_act_allow(void *opaque, const os64_dom_frame_nav_request_t *request, os64_dom_frame_nav_phase_t phase)
{
    uint64_t *asked = opaque;
    if (phase == OS64_DOM_FRAME_NAV_ENQUEUE) asked[0] = request->asked_us;
    return true;
}
static void door_act_consume(void *opaque, const os64_dom_frame_nav_request_t *request)
{
    uint64_t *asked = opaque;
    asked[1] = request->asked_us;
}

static uint64_t door_act(DoorPage *page, const char *id)
{
    return os64_dom_frame_act_take(page->binding, door_find(page->document->document, id));
}

/* A FRAME'S POLICIES (dom/frames.h, os64_dom_frame_policies_take;
 * TRUSTED_TYPES.md § 5.3): what an iframe's document's policies were when it
 * was inserted and when its address was asked for, once they have changed. */
static bool door_policies(DoorPage *page, const char *id, bool born, const struct way_csp_list *want)
{
    struct way_csp_list *got = NULL;
    way_policy_t referrer = WAY_POLICY_UNSAID;
    bool kept = os64_dom_frame_policies_take(page->binding, door_find(page->document->document, id), born, &got,
                                             &referrer);
    bool right = kept && got == want && referrer == WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN;
    way_csp_release(got);
    return right;
}

/* The referrer policy remembered for an iframe, UNSAID for none; one no
 * case asks for where the answer and the policy disagree. */
static way_policy_t door_referrer(DoorPage *page, const char *id, bool born)
{
    struct way_csp_list *got = NULL;
    way_policy_t referrer = WAY_POLICY_ORIGIN;
    bool kept = os64_dom_frame_policies_take(page->binding, door_find(page->document->document, id), born, &got,
                                             &referrer);
    way_csp_release(got);
    return kept == (referrer != WAY_POLICY_UNSAID) ? referrer : WAY_POLICY_UNSAFE_URL;
}

static bool door_policies_none(DoorPage *page, const char *id, bool born)
{
    struct way_csp_list *got = NULL;
    way_policy_t referrer = WAY_POLICY_ORIGIN;
    return !os64_dom_frame_policies_take(page->binding, door_find(page->document->document, id), born, &got,
                                         &referrer) &&
           got == NULL && referrer == WAY_POLICY_UNSAID;
}

static void door_policies_cases(door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page) &&
        os64_dom_frames_wanted(page.cluster, door_act_wanted, NULL, &out) == OS64_JS_OK,
        "frames door policies: parent and the hook");
    door_run(page.realm,
        "globalThis.put=function(id){const f=document.createElement('iframe');f.id=id;"
        "return document.body.appendChild(f);};"
        "globalThis.meta=function(text){const m=document.createElement('meta');"
        "m.httpEquiv='Content-Security-Policy';m.content=text;document.head.appendChild(m);};"
        "put('early');put('again');document.body.insertAdjacentHTML('beforeend','<iframe id=markup></iframe>');"
        "meta('img-src *');",
        "frames door policies: three iframes, and a meta whose policy is not kept");
    door_check(door_policies_none(&page, "early", true) && door_policies_none(&page, "early", false),
        "frames door policies: nothing changed, nothing remembered");
    door_run(page.realm, "meta('trusted-types one');put('middle');", "frames door policies: a policy, then an iframe");
    struct way_csp_list *first = way_csp_hold(os64_dom_policies(page.binding));
    door_check(first != NULL && door_policies(&page, "early", true, NULL) && door_policies_none(&page, "early", true) &&
        door_policies(&page, "early", false, NULL) && door_policies_none(&page, "early", false),
        "frames door policies: an iframe there before has none, each handed out once");
    door_check(door_policies_none(&page, "middle", true), "frames door policies: one put in after has the document's");
    door_run(page.realm, "document.body.appendChild(document.getElementById('again'));meta('trusted-types two');",
        "frames door policies: an iframe put in again, then a second policy");
    struct way_csp_list *second = way_csp_hold(os64_dom_policies(page.binding));
    door_check(second != first && door_policies(&page, "again", true, first) && door_policies(&page, "middle", true, first),
        "frames door policies: each has what stood at its last insertion");
    door_check(door_policies(&page, "markup", true, NULL), "frames door policies: a second change leaves the first's memory");
    door_run(page.realm, "document.getElementById('middle').src='https://a.test/m';document.getElementById('markup').title='t';",
        "frames door policies: one's src set, another attribute of another's");
    door_check(door_policies(&page, "middle", false, second) && door_policies(&page, "markup", false, NULL),
        "frames door policies: an address asked for now has what stands now");
    door_run(page.realm, "globalThis.left=put('left');", "frames door policies: an iframe the page holds");
    const os64_html_node_t *left = door_find(page.document->document, "left");
    door_run(page.realm, "meta('trusted-types three');left.remove();",
        "frames door policies: an iframe remembered, then removed");
    struct way_csp_list *got = first;
    way_policy_t referrer;
    door_check(left != NULL && !os64_dom_frame_policies_take(page.binding, left, true, &got, &referrer) && got == NULL,
        "frames door policies: nothing is remembered of one that is out");
    door_run(page.realm, "document.body.appendChild(left);", "frames door policies: and put in again");
    door_check(door_policies_none(&page, "left", true), "frames door policies: a removal forgets");
    got = first;
    door_check(!os64_dom_frame_policies_take(NULL, door_find(page.document->document, "left"), true, &got, &referrer) &&
        got == NULL, "frames door policies: NULL answers false");
    /* The document's referrer policy is one of them: a word a meta says is
     * remembered as a changed list is, and one said again changes nothing. */
    door_run(page.realm, "globalThis.word=function(text){const m=document.createElement('meta');m.name='referrer';"
        "m.content=text;document.head.appendChild(m);};put('before');word('origin');put('after');word('origin');",
        "frames door policies: an iframe, a referrer word, an iframe, the same word");
    door_check(door_referrer(&page, "before", true) == WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN &&
        door_policies_none(&page, "after", true) && os64_dom_referrer_policy(page.binding) == WAY_POLICY_ORIGIN,
        "frames door policies: the iframe there first keeps the policy it was put in under");
    door_run(page.realm, "word('no-referrer');document.getElementById('before').src='https://a.test/n';word('same-origin');",
        "frames door policies: another word, an address asked for, a third");
    door_check(door_referrer(&page, "after", true) == WAY_POLICY_ORIGIN &&
        door_referrer(&page, "before", false) == WAY_POLICY_NO_REFERRER &&
        os64_dom_referrer_policy(page.binding) == WAY_POLICY_SAME_ORIGIN,
        "frames door policies: an ask keeps the policy it was made under");
    /* With no memory to remember it by, an iframe reads as unchanged. */
    size_t remembered = 0, unremembered = 0, wrong = 0;
    for (size_t at = 1; at < 200; at++) {
        char put[160], add[96];
        snprintf(put, sizeof(put), "document.querySelectorAll('.swept').forEach(e=>e.remove());"
            "for(let i=0;i<9;i++)put('swept'+i).className='swept';globalThis.n=%zu", at);
        snprintf(add, sizeof(add), "meta('trusted-types swept%zu');", at);
        struct way_csp_list *was = way_csp_hold(os64_dom_policies(page.binding));
        if (!door_quiet(page.realm, put)) wrong++;
        cut(at);
        (void)door_quiet(page.realm, add);
        bool met = cut_end();
        if (os64_dom_policies(page.binding) != was) {
            struct way_csp_list *had = NULL;
            bool kept = os64_dom_frame_policies_take(page.binding,
                door_find(page.document->document, "swept8"), true, &had, &referrer);
            if (kept ? had != was : had != NULL) wrong++;
            remembered += kept;
            unremembered += !kept;
            way_csp_release(had);
        }
        way_csp_release(was);
        if (!met) break;
    }
    door_check(wrong == 0 && remembered != 0 && unremembered != 0,
        "frames door policies: a sweep of refusals, remembered or read as unchanged");
    door_run(page.realm, "put('kept');meta('trusted-types four');", "frames door policies: rows left for the close");
    way_csp_release(first);
    way_csp_release(second);
    door_close(&page);
    door_check(settled(), "frames door policies: teardown returns every allocation");
}

static void door_act_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door act: parent");
    door_clock_us = 3000000;
    door_run(page.realm,
        "globalThis.f=document.createElement('iframe');f.id='act';f.src='https://a.test/x';"
        "document.body.appendChild(f);",
        "frames door act: an iframe appended with no hook");
    door_check(door_act(&page, "act") == 0, "frames door act: no hook, no act kept");
    door_check(os64_dom_frames_wanted(page.cluster, door_act_wanted, NULL, &out) == OS64_JS_OK,
        "frames door act: the hook");

    door_run(page.realm, "f.remove();document.body.appendChild(f);", "frames door act: appended again");
    door_check(door_act(&page, "act") == 3000000 && door_act(&page, "act") == 0,
        "frames door act: the append kept on its wrapper, and taken once");
    door_clock_us = 3500000;
    door_run(page.realm, "f.src='https://a.test/y';", "frames door act: its src set");
    door_check(door_act(&page, "act") == 3500000, "frames door act: a src set while connected");
    door_clock_us = 3600000;
    door_run(page.realm, "f.removeAttribute('src');", "frames door act: its src removed");
    door_check(door_act(&page, "act") == 3600000, "frames door act: a src removed while connected");
    door_clock_us = 3620000;
    door_run(page.realm, "f.setAttribute('srcdoc','<p>a</p>');", "frames door act: its srcdoc set");
    door_check(door_act(&page, "act") == 3620000, "frames door act: a srcdoc set while connected");
    /* A src set or removed under a srcdoc navigates nothing and is no act:
     * a srcdoc navigation not yet taken keeps its own instant, and the
     * srcdoc's removal is the act that navigates to the src. */
    door_clock_us = 3630000;
    door_run(page.realm, "f.setAttribute('srcdoc','<p>b</p>');", "frames door act: its srcdoc set again");
    door_clock_us = 3640000;
    door_run(page.realm, "f.src='https://a.test/w';", "frames door act: its src set under a srcdoc");
    door_check(door_act(&page, "act") == 3630000 && door_act(&page, "act") == 0,
        "frames door act: a src set under a srcdoc leaves the srcdoc's act");
    door_clock_us = 3650000;
    door_run(page.realm, "f.removeAttribute('src');f.src='https://a.test/v';",
        "frames door act: its src removed and set under a srcdoc");
    door_check(door_act(&page, "act") == 0, "frames door act: a src removed or set under a srcdoc is no act");
    door_clock_us = 3660000;
    door_run(page.realm, "f.removeAttribute('srcdoc');", "frames door act: its srcdoc removed");
    door_check(door_act(&page, "act") == 3660000 && door_act(&page, "act") == 0,
        "frames door act: a srcdoc removed while connected");
    door_clock_us = 3700000;
    /* Taken by the node the script still holds: once removed, no lookup in
     * the document finds it. */
    const os64_html_node_t *removed = door_find(page.document->document, "act");
    door_run(page.realm, "f.setAttribute('title','t');f.remove();f.src='https://a.test/z';",
        "frames door act: another attribute, then a src set while disconnected");
    door_check(removed != NULL && os64_dom_frame_act_take(page.binding, removed) == 0,
        "frames door act: neither is an act");

    door_clock_us = 4000000;
    door_run(page.realm,
        "const d=document.createElement('div');globalThis.g=document.createElement('iframe');g.id='nested';"
        "d.appendChild(g);const h=document.createElement('div');h.id='host';"
        "const s=h.attachShadow({mode:'open'});globalThis.k=document.createElement('iframe');k.id='shadowed';"
        "s.appendChild(k);d.appendChild(h);document.body.appendChild(d);"
        "document.body.insertAdjacentHTML('beforeend','<iframe id=parsed src=https://a.test/p></iframe>');",
        "frames door act: a subtree holding an iframe and a shadow tree holding one, then markup");
    door_check(door_act(&page, "nested") == 4000000 && door_act(&page, "shadowed") == 4000000,
        "frames door act: each iframe a placed subtree connects, shadow trees included, with or without src");
    door_check(door_act(&page, "parsed") == 0, "frames door act: an iframe no wrapper stands for keeps none");
    door_check(os64_dom_frame_act_take(NULL, door_find(page.document->document, "nested")) == 0 &&
        os64_dom_frame_act_take(page.binding, NULL) == 0, "frames door act: NULL answers 0");
    /* An iframe connected through a DocumentFragment, and a connected
     * subtree holding iframes moved: the document tells what left before
     * what was placed, and the placing is the act. */
    door_clock_us = 4200000;
    door_run(page.realm,
        "const fr=document.createDocumentFragment();const v=document.createElement('iframe');v.id='viafragment';"
        "fr.appendChild(v);document.body.appendChild(fr);",
        "frames door act: an iframe appended through a fragment");
    door_check(door_act(&page, "viafragment") == 4200000,
        "frames door act: an iframe a fragment connects is stamped at the append");
    door_clock_us = 4400000;
    door_run(page.realm, "document.body.appendChild(g.parentNode);",
        "frames door act: the subtree moved");
    door_check(door_act(&page, "nested") == 4400000 && door_act(&page, "shadowed") == 4400000,
        "frames door act: each iframe a moved subtree connects again is stamped at the move");

    /* A frame's navigation, asked of a child: accepted at the ask. */
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    uint64_t asked[2] = {1, 1};
    os64_dom_frame_nav_policy_t policy = {.opaque = asked, .snapshot = door_act_snapshot, .allow = door_act_allow};
    door_check(c1 && os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door act: a child and a policy that allows");
    door_clock_us = 5000000;
    door_run(page.realm, "frames[0].location.href='https://a.test/next';", "frames door act: a location set");
    door_clock_us = 5100000;
    door_check(os64_dom_context_navigation_dispatch(c1, door_act_consume, asked, &out),
        "frames door act: the request dispatched");
    door_check(asked[0] == 0 && asked[1] == 5000000,
        "frames door act: asked_us is 0 while the policy judges the ask, then the ask's instant");
    door_clock_us = 2000000;
    door_close(&page);
    door_check(settled(), "frames door act: teardown returns every allocation");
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
        "assert(f.contentWindow===null&&f.contentDocument===null,'the host made nothing');"
        "assert(frames[4]===undefined&&frames.length===5&&!(4 in frames),'counted, and read as nothing');",
        "frames door hook: a host that makes nothing answers null");
    door_check(w.calls == 1, "frames door hook: a refused frame is not asked for again at each read");
    door_run(page.realm,
        "const f=document.body.lastChild;f.remove();assert(frames.length===4,'gone');"
        "document.body.appendChild(f);assert(f.contentWindow===null,'asked again');",
        "frames door hook: a refused iframe put back is offered again");
    door_check(w.calls == 2, "frames door hook: asked once more, after it was put back");

    door_check(os64_dom_frames_wanted(page.cluster, NULL, NULL, &out) == OS64_JS_OK, "frames door hook: cleared");
    w.calls = 0;
    door_run(page.realm,
        "const f=document.createElement('iframe');document.body.appendChild(f);"
        "assert(f.contentWindow===null&&frames.length===4&&frames[4]===undefined,'no hook, nothing made');",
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

/* A policy that allows everything and counts what it was asked. */
typedef struct {
    unsigned asked;
    os64_dom_t *source, *target;
} DoorAsked;

static bool door_asked_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
    os64_dom_frame_nav_snapshot_t *snapshot)
{
    DoorAsked *asked = opaque;
    asked->asked++;
    asked->source = source;
    asked->target = target;
    snapshot->target_loaded = true;
    return true;
}

static bool door_asked_allow(void *opaque, const os64_dom_frame_nav_request_t *request, os64_dom_frame_nav_phase_t phase)
{
    (void)opaque; (void)request; (void)phase;
    return true;
}

/* What the binding's own queue holds, released; kind NONE when empty. A
 * followed link's or a sent form's address, with its record given back, is
 * left in `url`. */
static os64_dom_navigation_t door_take(os64_dom_t *binding, os64_html_document_t *document)
{
    os64_dom_navigation_t ask;
    if (!os64_dom_take_navigation(binding, &ask)) return ask;
    if (ask.node) os64_html_release(document, ask.node);
    if (ask.link && ask.link->href.url) snprintf(ask.url, sizeof(ask.url), "%s", ask.link->href.url);
    if (ask.form && ask.form->request.url) snprintf(ask.url, sizeof(ask.url), "%s", ask.form->request.url);
    os64_page_link_ask_free(ask.link);
    os64_page_form_ask_free(ask.form);
    ask.link = NULL;
    ask.form = NULL;
    return ask;
}

static const char door_nav_html[] =
    "<!doctype html><html><head><title>parent</title></head><body>"
    "<iframe id=one name=first></iframe><a id=link href=/linked>link</a>"
    "<form id=form action=/sent><button id=send name=go value=1>send</button></form></body></html>";
static const char door_nav_child_html[] =
    "<!doctype html><html><head><title>child</title></head><body><a id=link href=/inner>link</a></body></html>";

static void door_kept_context_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorAsked asked = {0};
    os64_dom_frame_nav_policy_t policy = {.opaque = &asked, .snapshot = door_asked_snapshot, .allow = door_asked_allow};
    door_check(door_open(&page, true, true) && door_root(&page) &&
        os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door kept context: parent and a policy");
    for (int cross = 1; cross >= 0; --cross) {
        const char *how = cross ? "across origins" : "within its origin";
        char name[160];
        const os64_html_node_t *element = door_find(page.document->document, cross ? "one" : "two");
        os64_dom_child_t old = door_child(&page, &page.a, cross ? "https://a.test/first" : "https://a.test/second");
        os64_dom_context_t *context =
            os64_dom_context_create(page.cluster, page.context, old.binding, element, "r1", &out).context;
        snprintf(name, sizeof(name), "frames door kept context %s: the frame", how);
        door_check(context != NULL, name);
        snprintf(name, sizeof(name), "frames door kept context %s: the old document leaves its readers", how);
        door_run(old.realm, door_kept_leave, name);
        os64_dom_child_t next = door_child(&page, cross ? &page.b : &page.a,
            cross ? "https://b.test/next" : "https://a.test/again");
        snprintf(name, sizeof(name), "frames door kept context %s: the frame moves on", how);
        door_check(os64_dom_context_replace(context, 1, next.binding, &out) == OS64_JS_OK, name);
        unsigned asks = asked.asked;
        snprintf(name, sizeof(name), "frames door kept context %s: each member's answer", how);
        door_run(page.realm, cross ? "globalThis.keptIndex=0;" : "globalThis.keptIndex=1;", name);
        door_run(page.realm, door_kept_rows, name);
        door_run(page.realm, cross
            ? "assert(keptRows==='SecurityError,SecurityError,SecurityError,SecurityError,0,0,page,page,page,page,"
              "SecurityError,SecurityError,false,false,null,null,SecurityError,SecurityError,SecurityError,SecurityError,"
              "SecurityError,undefined,undefined,false,SecurityError',keptRows);"
            : "assert(keptRows==='r1,r2,r2,undefined,0,0,page,page,page,page,IFRAME,IFRAME,false,false,null,null,"
              "https://a.test/again,https://a.test/again,https://a.test/again,set,,undefined,undefined,false,number',keptRows);",
            name);
        snprintf(name, sizeof(name), "frames door kept context %s: the window shown now keeps its name, or takes the set", how);
        door_run(next.realm, cross ? "assert(name==='r1',name);" : "assert(name==='r3',name);", name);
        os64_dom_navigation_t ask = door_take(next.binding, NULL);
        snprintf(name, sizeof(name), cross
            ? "frames door kept context %s: neither the kept Location nor the old code navigates"
            : "frames door kept context %s: the kept Location's hash asks the frame's navigation, the old code's nothing", how);
        door_check(asked.asked == asks + (cross ? 0u : 1u) && ask.kind == OS64_DOM_NAVIGATE_NONE, name);
        door_run(page.realm, "delete globalThis.oldF;delete globalThis.keptRows;", "frames door kept context: forgotten");
    }
    door_close(&page);
    door_check(settled(), "frames door kept context: teardown returns every allocation");
}

/* THE DISCARD'S REASON is the host's (os64_dom_context_discard's
 * `removed`): a page reaction whose handler is the frame's code runs after
 * a discard the host calls a removal, as Chrome runs a removed frame's,
 * and not after one it does not, which retires the frame as a navigation
 * does (libjs runtime.c, job_eligible's table). */
static void door_discard_reason_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door discard reason: parent");
    door_run(page.realm, "globalThis.box={};globalThis.ps=[];globalThis.rs=[];"
        "for(let i=0;i<2;i++)ps.push(new Promise(r=>rs.push(r)));",
        "frames door discard reason: the page's promises");
    for (int removed = 1; removed >= 0; --removed) {
        const os64_html_node_t *element = door_find(page.document->document, removed ? "one" : "two");
        os64_dom_child_t child = door_child(&page, &page.a, removed ? "https://a.test/gone" : "https://a.test/away");
        os64_dom_context_t *context =
            os64_dom_context_create(page.cluster, page.context, child.binding, element, "", &out).context;
        door_check(context != NULL, "frames door discard reason: a frame");
        door_run(child.realm, removed ? "const b=parent.box;parent.ps[0].then(()=>{b.removed=1});"
                                      : "const b=parent.box;parent.ps[1].then(()=>{b.away=1});",
            "frames door discard reason: the frame's code waits on the page's promise");
        door_check(os64_dom_context_discard(context, 1, removed, &out) == OS64_JS_OK,
            removed ? "frames door discard reason: discarded as a removal" : "frames door discard reason: discarded as no removal");
    }
    door_run(page.realm, "rs[0]();rs[1]();", "frames door discard reason: the page settles both");
    door_run(page.realm, "assert(box.removed===1&&box.away===undefined,JSON.stringify(box));",
        "frames door discard reason: the removed frame's reaction runs, the other's does not");
    door_close(&page);
    door_check(settled(), "frames door discard reason: teardown returns every allocation");
}

/* THE JOIN OF A FRAME THAT GOES (libjs patch 0067, the frames-f3 kit's
 * chrome_f318_ret.txt): the frame's own join of its own array, whose
 * element removes the frame, or navigates it, while the join runs, with
 * the array as its own element too. A removal marks the frame at once and
 * the host retires its realm at the discard after the script; a navigation
 * is an ask the host commits after it; and the host may retire the realm
 * from a callback inside the join. Each way the join answers Chrome's, and
 * the kept array joined again by the retired realm's join answers whole,
 * which a receiver left in the realm's set would not; the realm's context
 * is freed at the teardown, where the engine asserts no join is left. */
typedef struct {
    os64_js_realm_t *realm;
    unsigned calls;
    bool retired;
} DoorJoinRetire;

static void door_join_retire(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    (void)holder; (void)element;
    DoorJoinRetire *r = opaque;
    os64_js_outcome_t out;
    r->calls++;
    r->retired = os64_js_realm_retire(r->realm, OS64_JS_ABI_ID, &out) == OS64_JS_OK &&
                 os64_js_realm_is_retired(r->realm);
}

static const char door_join_kept[] =
    "assert(joined==='1,E,,3',joined);assert(keptJoin!==Array.prototype.join,'the frame\\'s own join');"
    "const again=kept.join();assert(again==='1,E,,3',again);"
    "const b=[5];b.push(b);const fresh=keptJoin.call(b);assert(fresh==='5,5,',fresh);assert(calls===2,calls);"
    "delete globalThis.kept;delete globalThis.keptJoin;delete globalThis.joined;delete globalThis.calls;";

static void door_join_retired_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorAsked asked = {0};
    os64_dom_frame_nav_policy_t policy = {.opaque = &asked, .snapshot = door_asked_snapshot, .allow = door_asked_allow};
    door_check(door_open(&page, true, true) && door_root(&page) &&
        os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door join: parent and a policy");
    static const char *const kActs[] = {
        "const f=frameElement;if(f)f.remove();",
        "location.href='https://a.test/next';",
        "const f=parent.document.createElement('iframe');parent.document.body.appendChild(f);f.contentWindow;",
    };
    static const char *const kHow[] = {"removed", "navigated", "retired by the host"};
    static const char *const kFrame[] = {"one", "two", "three"};
    door_run(page.realm, "const f=document.createElement('iframe');f.id='three';document.body.appendChild(f);",
        "frames door join: a third iframe");
    for (int how = 0; how < 3; ++how) {
        char name[160], script[640];
        const os64_html_node_t *element = door_find(page.document->document, kFrame[how]);
        os64_dom_child_t child = door_child(&page, &page.a, "https://a.test/joined");
        os64_dom_context_t *context = os64_dom_context_create(page.cluster, page.context, child.binding,
            element, "", &out).context;
        snprintf(name, sizeof(name), "frames door join %s: a frame", kHow[how]);
        door_check(context != NULL, name);
        DoorJoinRetire retire = {.realm = child.realm};
        if (how == 2)
            door_check(os64_dom_frames_wanted(page.cluster, door_join_retire, &retire, &out) == OS64_JS_OK,
                "frames door join retired by the host: the hook");
        unsigned asks = asked.asked;
        snprintf(script, sizeof(script),
            "const P=parent;P.calls=0;"
            "const a=[1,{toString(){if(P.calls++===0){%s}return 'E'}},0,3];a[2]=a;"
            "P.kept=a;P.keptJoin=Array.prototype.join;P.joined=a.join();", kActs[how]);
        snprintf(name, sizeof(name), "frames door join %s: the frame's own join", kHow[how]);
        door_run(child.realm, script, name);
        if (how == 0) {
            door_check(os64_dom_context_discard(context, os64_dom_context_generation(context), true, &out) ==
                OS64_JS_OK && os64_js_realm_is_retired(child.realm),
                "frames door join removed: the host's discard after the script retires the realm");
        } else if (how == 1) {
            os64_dom_child_t next = door_child(&page, &page.a, "https://a.test/next");
            door_check(asked.asked == asks + 1 &&
                os64_dom_context_replace(context, os64_dom_context_generation(context), next.binding, &out) ==
                OS64_JS_OK && os64_js_realm_is_retired(child.realm),
                "frames door join navigated: the ask, and the host's commit after the script retires the realm");
        } else {
            if (retire.calls != 1 || !retire.retired)
                fprintf(stderr, "frames door join retired by the host: calls=%u retired=%d\n", retire.calls,
                    retire.retired);
            door_check(retire.calls == 1 && retire.retired,
                "frames door join retired by the host: the realm retired inside the join");
            door_check(os64_dom_frames_wanted(page.cluster, NULL, NULL, &out) == OS64_JS_OK,
                "frames door join retired by the host: the hook cleared");
        }
        snprintf(name, sizeof(name), "frames door join %s: Chrome's answers, and the kept array joins whole", kHow[how]);
        door_run(page.realm, door_join_kept, name);
    }
    door_close(&page);
    door_check(settled(), "frames door join: teardown frees each realm's context and returns every allocation");
}

/* WHO ASKS decides where a navigation goes: a root's own document keeps the
 * binding's queue, with the node, submitter and delta the door cannot carry;
 * a framed document, and another document asking of the root, go through the
 * door (or, for history, are not made). */
static void door_navigation_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorAsked asked = {0};
    os64_dom_frame_nav_policy_t policy = {.opaque = &asked, .snapshot = door_asked_snapshot, .allow = door_asked_allow};
    door_check(door_open_showing(&page, true, true, door_nav_html) && door_root(&page) &&
        os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door navigation: a root and a policy");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_html_document_t *inner = NULL;
    os64_dom_child_t child = door_child_showing(&page, &page.a, "https://a.test/child", door_nav_child_html, &inner);
    os64_dom_context_result_t framed = os64_dom_context_create(page.cluster, page.context, child.binding, one, "first", &out);
    door_check(framed.context != NULL, "frames door navigation: a same-origin child");

    door_run(page.realm, "location.href='/next';", "frames door navigation: the root sets its own location");
    os64_dom_navigation_t ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_URL && !strcmp(ask.url, "https://a.test/next") && asked.asked == 0,
        "frames door navigation: the root's own location ask is the binding's, the policy not asked");
    door_run(page.realm, "location.replace('/instead');", "frames door navigation: the root replaces itself");
    ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_REPLACE && !strcmp(ask.url, "https://a.test/instead") && asked.asked == 0,
        "frames door navigation: the root's own replace is the binding's");
    door_run(page.realm, "location.reload();", "frames door navigation: the root reloads itself");
    ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_RELOAD && asked.asked == 0,
        "frames door navigation: the root's own reload is the binding's");
    door_run(page.realm, "history.back();", "frames door navigation: the root goes back");
    ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_HISTORY && ask.delta == -1,
        "frames door navigation: the root's own history call keeps its delta");
    door_run(page.realm, "document.getElementById('link').click();", "frames door navigation: the root's link");
    ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_FOLLOW && !strcmp(ask.url, "https://a.test/linked") && asked.asked == 0,
        "frames door navigation: the root's link is followed to its address");
    door_run(page.realm, "document.getElementById('send').click();", "frames door navigation: the root's form");
    ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_SUBMIT && !strcmp(ask.url, "https://a.test/sent?go=1") && asked.asked == 0,
        "frames door navigation: the root's form is submitted with its submitter");

    door_run(child.realm, "location.href='/elsewhere';", "frames door navigation: the child sets its own location");
    ask = door_take(child.binding, inner);
    door_check(ask.kind == OS64_DOM_NAVIGATE_NONE && asked.asked == 1 && asked.source == child.binding &&
        asked.target == child.binding, "frames door navigation: the child's own ask goes through the door");
    door_run(child.realm, "document.getElementById('link').click();history.back();",
        "frames door navigation: the child's link and history");
    ask = door_take(child.binding, inner);
    door_check(ask.kind == OS64_DOM_NAVIGATE_NONE && asked.asked == 1,
        "frames door navigation: the child's link and history are not made");

    door_run(child.realm, "parent.location.href='/from-child';",
        "frames door navigation: the child sets the root's location");
    ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_NONE && asked.asked == 2 && asked.source == child.binding &&
        asked.target == page.binding, "frames door navigation: a root asked by another binding goes through the door");
    door_run(child.realm, "parent.history.back();", "frames door navigation: the child sends the root back");
    ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_NONE && asked.asked == 2,
        "frames door navigation: a history call another binding makes of the root is not made");
    door_run(page.realm, "frames[0].location.href='/to-child';",
        "frames door navigation: the root sets the child's location");
    door_check(asked.asked == 3 && asked.source == page.binding && asked.target == child.binding &&
        door_take(page.binding, page.document).kind == OS64_DOM_NAVIGATE_NONE,
        "frames door navigation: the root asking of its child goes through the door");
    door_close(&page);
    door_check(settled(), "frames door navigation: teardown returns every allocation");
}

/* A CHILD'S LINK AND FORM ARE ITS HOST'S TO AIM (dom/dom.h, `follow`): each is
 * offered as it happens, taken or left, and one left goes nowhere, since a
 * child's binding keeps no queue. Then a host's own ask for a context lets
 * go of what waits at the context's doors (os64_dom_context_navigation_held). */
static struct { bool take; unsigned heard; char url[64]; } door_followed;
static bool door_follow(void *opaque, const os64_dom_follow_t *ask)
{
    (void)opaque;
    const char *url = ask->link ? ask->link->href.url : ask->form ? ask->form->request.url : NULL;
    snprintf(door_followed.url, sizeof(door_followed.url), "%s", url ? url : "(none)");
    door_followed.heard++;
    if (!door_followed.take) return false;
    os64_page_link_ask_free(ask->link);
    os64_page_form_ask_free(ask->form);
    os64_dom_blob_release(ask->blob);
    return true;
}
static void door_held_consume(void *opaque, const os64_dom_frame_nav_request_t *request)
{
    (void)request;
    ++*(unsigned *)opaque;
}

static void door_follow_cases(door_settled_fn settled)
{
    static const char inner_html[] = "<!doctype html><html><body><a id=link href=/inner>link</a>"
        "<form id=form action=/sent><button id=send name=go value=1>send</button></form></body></html>";
    DoorPage page;
    os64_js_outcome_t out;
    DoorAsked asked = {0};
    os64_dom_frame_nav_policy_t policy = {.opaque = &asked, .snapshot = door_asked_snapshot, .allow = door_asked_allow};
    door_check(door_open_showing(&page, true, true, door_nav_html) && door_root(&page) &&
        os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK, "frames door follow: a root");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_html_document_t *inner = NULL;
    door_child_follow = door_follow;
    os64_dom_child_t child = door_child_showing(&page, &page.a, "https://a.test/child", inner_html, &inner);
    door_child_follow = NULL;
    os64_dom_context_result_t framed = os64_dom_context_create(page.cluster, page.context, child.binding, one, "first", &out);
    door_check(framed.context != NULL, "frames door follow: a child whose host aims");
    for (int take = 0; take < 2; take++) {
        door_followed.take = take != 0;
        door_followed.heard = 0;
        door_run(child.realm, "document.getElementById('link').click();", "frames door follow: the child's link");
        door_check(door_followed.heard == 1 && !strcmp(door_followed.url, "https://a.test/inner"),
            "frames door follow: the host is offered the child's link");
        door_run(child.realm, "document.getElementById('send').click();", "frames door follow: the child's form");
        door_check(door_followed.heard == 2 && !strcmp(door_followed.url, "https://a.test/sent?go=1"),
            "frames door follow: the host is offered the child's form");
        door_check(door_take(child.binding, inner).kind == OS64_DOM_NAVIGATE_NONE && asked.asked == 0,
            "frames door follow: the child's binding keeps neither, and no policy is asked");
    }

    unsigned consumed = 0;
    door_run(page.realm, "frames[0].location.href='/to-child';document.getElementById('one').src='/src';",
        "frames door follow: the child's location, then its src, set");
    door_check(os64_html_iframe_navigate_marked(one), "frames door follow: the src is marked");
    os64_dom_context_navigation_held(framed.context);
    door_check(!os64_dom_context_navigation_dispatch(framed.context, door_held_consume, &consumed, &out) && consumed == 0 &&
        !os64_html_iframe_navigate_marked(one), "frames door follow: a held ask lets go of a frame's request and its mark");
    door_run(page.realm, "location.href='/own';", "frames door follow: the root's own location set");
    os64_dom_context_navigation_held(page.context);
    door_check(door_take(page.binding, page.document).kind == OS64_DOM_NAVIGATE_NONE,
        "frames door follow: a held ask lets go of the root's own");
    door_run(child.realm, "parent.location.href='/from-child';", "frames door follow: the root's location set by its child");
    os64_dom_context_navigation_held(page.context);
    door_check(!os64_dom_context_navigation_dispatch(page.context, door_held_consume, &consumed, &out) && consumed == 0,
        "frames door follow: a held ask lets go of another's request for the root");
    os64_dom_context_navigation_held(NULL);

    /* WHAT LEAVES THE DOCUMENT (os64_dom_navigation_leaves), asked of a root,
     * whose binding keeps its own link, and of a child's context. */
    enum { STAYS, LEAVES };
    static const struct { const char *name, *script; int what; } leaving[] = {
        {"nothing asked", "", STAYS},
        {"a location", "location.href='/next'", LEAVES},
        {"a location in this document", "location.href='#p'", STAYS},
        {"its own address with a query and a place", "location.href='?q=1#p'", LEAVES},
        {"replace()", "location.replace('/next')", LEAVES},
        {"its own code", "location.href='javascript:void 0'", STAYS},
        {"a reload", "location.reload()", LEAVES},
        {"a step in the history", "history.back()", STAYS},
        {"a link", "link.click()", LEAVES},
        {"a link to its own address", "link.href='';link.click()", LEAVES},
        {"a link to a place in it", "link.href='#p';link.click()", STAYS},
        {"a link to code", "link.href='JavaScript:void 0';link.click()", STAYS},
        {"a link to a new window, left to go in this one", "link.target='_BLANK';link.click()", LEAVES},
        {"a link to a window's name, left to go in this one", "link.target='w';link.click()", LEAVES},
        {"a place to a new window", "link.target='_blank';link.href='#p';link.click()", STAYS},
        {"code to a new window", "link.target='_blank';link.href='javascript:void 0';link.click()", STAYS},
        {"a download", "link.download='x';link.click()", STAYS},
        {"a link with an address that is none", "link.href='http://[';link.click()", STAYS},
        {"a form", "send.click()", LEAVES},
        {"a form to a new window, left to go in this one", "form.target='_BLANK';send.click()", LEAVES},
        {"a POST to one", "form.method='post';form.target='_blank';send.click()", LEAVES},
        {"a form that is code", "form.action='JavaScript:void 0';send.click()", STAYS},
        {"a dialog's form", "form.method='dialog';send.click()", STAYS},
        {"a location, then a link to a place", "location.href='/next';link.href='#p';link.click()", STAYS},
        {"a child asking of it", NULL, LEAVES},
    };
    for (size_t i = 0; i < sizeof(leaving) / sizeof(*leaving); i++) {
        char name[160], script[512];
        snprintf(name, sizeof(name), "frames door leaves: %s: the script", leaving[i].name);
        if (leaving[i].script != NULL) {
            snprintf(script, sizeof(script), "{const link=document.createElement('a');link.href='/linked';"
                "document.body.append(link);const send=document.getElementById('send'),form=send.form;"
                "form.target='';form.method='get';form.action='/sent';%s}", leaving[i].script);
            door_run(page.realm, script, name);
        } else {
            door_run(child.realm, "parent.location.href='/from-child';", name);
        }
        bool leaves = leaving[i].what == LEAVES;
        snprintf(name, sizeof(name), "frames door leaves: %s: %s", leaving[i].name, leaves ? "it does" : "it does not");
        door_check(os64_dom_navigation_leaves(page.binding) == leaves, name);
        (void)door_take(page.binding, page.document);
        os64_dom_context_navigation_held(page.context);
    }
    door_run(page.realm, "frames[0].location.href='/to-child';", "frames door leaves: a child's location set");
    door_check(os64_dom_navigation_leaves(child.binding), "frames door leaves: a child's, its request waiting: it does");
    door_run(page.realm, "frames[0].location.href='/child#p';", "frames door leaves: a child's place set");
    door_check(!os64_dom_navigation_leaves(child.binding), "frames door leaves: a child's, a place in it: it does not");
    door_check(!os64_dom_navigation_leaves(NULL), "frames door leaves: no document");
    door_close(&page);
    door_check(settled(), "frames door follow: teardown returns every allocation");
}

/* A provider and a renderer that do nothing but count, so the case can ask
 * whether the cluster's teardown gave back everything a script took. */
static struct { size_t reserved, reserves, opened, closed, sources, released; } door_audio;
static bool door_audio_reserve(void *opaque, size_t bytes)
{
    (void)opaque;
    door_audio.reserved += bytes;
    door_audio.reserves++;
    return true;
}
static void door_audio_release(void *opaque, size_t bytes) { (void)opaque; door_audio.reserved -= bytes; }
static void *door_audio_open(void) { door_audio.opened++; return &door_audio; }
static void door_audio_close(void *context) { (void)context; door_audio.closed++; }
static void door_audio_run(void *context, bool running) { (void)context; (void)running; }
static double door_audio_time(void *context) { (void)context; return 0; }
static void *door_audio_reserve_source(void *context) { (void)context; door_audio.sources++; return &door_audio.sources; }
static void door_audio_start(void *context, void *source, const float *const *planes, uint32_t channels,
    uint32_t length, float sample_rate, double when, double offset, double rate, bool connected)
{
    (void)context; (void)source; (void)planes; (void)channels; (void)length; (void)sample_rate;
    (void)when; (void)offset; (void)rate; (void)connected;
}
static void door_audio_update(void *context, void *source, double rate, bool connected, double stop)
{
    (void)context; (void)source; (void)rate; (void)connected; (void)stop;
}
static bool door_audio_ended(void *context, void *source) { (void)context; (void)source; return false; }
static void door_audio_source_release(void *context, void *source) { (void)context; (void)source; door_audio.released++; }

/* A document of many elements is admitted and given its root context: the
 * installation's reads of the global that miss reach the window's named
 * properties, which walk the document with no page's call to budget them,
 * and a page's own miss still walks it under its budget. */
static void door_large_cases(door_settled_fn settled)
{
    static char html[16384];
    size_t at = (size_t)snprintf(html, sizeof(html), "<!doctype html>");
    for (int i = 0; i < 300 && at < sizeof(html) - 64; i++)
        at += (size_t)snprintf(html + at, sizeof(html) - at, "<p>%d</p>", i);
    snprintf(html + at, sizeof(html) - at, "<p id=last>last</p>");
    DoorPage page;
    door_check(door_open_showing(&page, true, true, html) && door_root(&page),
        "frames door: a document of three hundred elements is admitted and gets its context");
    if (page.context)
        door_run(page.realm, "assert(typeof noSuchName === 'undefined' && window.last.id === 'last', "
            "'a miss and a named element, read through the walk');", "frames door: a large document's names");
    door_close(&page);
    door_check(settled(), "frames door large: teardown returns every allocation");
}

/* The names a binding's global-miss hook heard, joined by '|'. */
static char door_misses[256];

static void door_miss_heard(void *opaque, const char *name)
{
    (void)opaque;
    size_t at = strlen(door_misses);
    snprintf(door_misses + at, sizeof(door_misses) - at, "%s%s", at ? "|" : "", name);
}

/* What a member census and a listing census heard, into the buffer the
 * hook was given, joined by '|'. */
static void door_note(char *into, const char *text)
{
    size_t at = strlen(into);
    snprintf(into + at, 256 - at, "%s%s", at ? "|" : "", text);
}
static void door_member_heard(void *opaque, const char *interface, const char *name, bool statics)
{
    char line[128];
    snprintf(line, sizeof(line), "%s%s%s", interface, statics ? "::" : ".", name);
    door_note(opaque, line);
}
static void door_listed_heard(void *opaque, const char *interface, bool statics)
{
    char line[128];
    snprintf(line, sizeof(line), "list %s%s", interface, statics ? "::" : "");
    door_note(opaque, line);
}
static void door_global_heard(void *opaque, const char *name) { door_note(opaque, name); }
/* A question, marked `?` so the note says which hearings were reads. */
static void door_asked_heard(void *opaque, const char *name)
{
    char line[128];
    snprintf(line, sizeof(line), "?%s", name);
    door_note(opaque, line);
}
static void door_member_asked_heard(void *opaque, const char *interface, const char *name, bool statics)
{
    char line[128];
    snprintf(line, sizeof(line), "?%s%s%s", interface, statics ? "::" : ".", name);
    door_note(opaque, line);
}

/* A cluster member's `window` and `self` are its proxy: a miss read through
 * them is told to the hook as a bare name's is, and a name found is not. A
 * page's questions, told to its ask hooks, and its listings (libjs patches
 * 0063 and 0064) are heard as the window's global through its own proxy,
 * and another window's script reading, asking about or listing a window or
 * its objects is heard by that window's census, never the asker's
 * (door_census_cases has each form both ways). */
static void door_miss_cases(door_settled_fn settled)
{
    DoorPage page;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door miss: parent and its context");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_js_outcome_t out;
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_result_t c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one,
        "first", &out);
    door_check(c1.context && c1.consumed, "frames door miss: a same-origin child in its context");
    door_misses[0] = 0;
    os64_dom_set_global_miss(page.binding, door_miss_heard, NULL);
    door_run(page.realm,
        "assert(window.noSuchA===undefined&&self.noSuchB===undefined&&typeof noSuchC==='undefined','misses');"
        "assert(window.plain.id==='plain'&&typeof window.document==='object','found');",
        "frames door miss: the parent reads its own global");
    door_run(first.realm, "assert(parent.noSuchD===undefined,'the parent asked from the child');",
        "frames door miss: the child reads the parent");
    door_check(!strcmp(door_misses, "noSuchA|noSuchB|noSuchC"),
        "frames door miss: the hook heard the parent's three misses, through the proxy and bare, and not the "
        "read of a child whose census is off");
    if (strcmp(door_misses, "noSuchA|noSuchB|noSuchC"))
        fprintf(stderr, "frames door miss: heard %s\n", door_misses);
    /* What the page then gives a name answers by it and is heard no more;
     * renamed, the old name is a miss again; a child context keeps its name
     * over an element's. */
    door_misses[0] = 0;
    door_run(page.realm,
        "const late=document.createElement('p');late.id='noSuchA';document.body.append(late);"
        "assert(window.noSuchA===late,'given');late.id='renamedA';"
        "assert(window.noSuchA===undefined&&window.renamedA===late,'renamed');"
        "const twin=document.createElement('p');twin.id='first';document.body.append(twin);"
        "assert(window.first===frames[0],'the child keeps its name');twin.remove();late.remove();"
        "assert(window.renamedA===undefined,'removed');",
        "frames door miss: names the page gives, renames and removes");
    door_check(!strcmp(door_misses, "noSuchA|renamedA"),
        "frames door miss: the hook heard the renamed name and the removed one, and nothing found");
    if (strcmp(door_misses, "noSuchA|renamedA"))
        fprintf(stderr, "frames door miss: heard %s\n", door_misses);
    /* Questions and listings, each window with a census of its own. */
    static char parent_heard[256], child_heard[256];
    parent_heard[0] = child_heard[0] = 0;
    os64_dom_set_global_miss(page.binding, door_global_heard, parent_heard);
    os64_dom_set_member_miss(page.binding, door_member_heard, parent_heard);
    os64_dom_set_member_listed(page.binding, door_listed_heard, parent_heard);
    os64_dom_set_global_asked(page.binding, door_asked_heard, parent_heard);
    os64_dom_set_member_asked(page.binding, door_member_asked_heard, parent_heard);
    os64_dom_set_global_miss(first.binding, door_global_heard, child_heard);
    os64_dom_set_member_miss(first.binding, door_member_heard, child_heard);
    os64_dom_set_member_listed(first.binding, door_listed_heard, child_heard);
    os64_dom_set_global_asked(first.binding, door_asked_heard, child_heard);
    os64_dom_set_member_asked(first.binding, door_member_asked_heard, child_heard);
    /* Each window's reads go to its miss hook, through its own proxy's
       forward, and its questions to its ask hook. */
    door_run(page.realm,
        "assert(!('noSuchG' in window)&&!self.hasOwnProperty('noSuchH')&&Object.keys(window).length>0,'own');"
        "assert(window.noSuchR===undefined,'own read');"
        "assert(!('noSuchI' in navigator)&&!('noSuchJ' in frames[0]),'own navigator, and the child');"
        "assert(!frames[0].hasOwnProperty('noSuchO')&&Object.keys(frames[0]).length>0,'the child, by its own methods');"
        /* A name the window's named properties supply is the chain's: the
           own question answers no, as in any browser, and is no miss. */
        "assert('plain' in window&&!window.hasOwnProperty('plain')&&!Object.hasOwn(self,'plain'),'a named element');"
        "assert(Object.getOwnPropertyDescriptor(window,'plain')===undefined,'a named element has no own descriptor');",
        "frames door miss: the parent asks about itself, and about its child");
    /* A builtin runs in its own window's context: `parent.hasOwnProperty`
       and `parent.Object.keys` are the parent's methods, and the child's
       questions all the same. */
    door_run(first.realm,
        "assert(!('noSuchK' in parent)&&!parent.hasOwnProperty('noSuchL')&&Object.keys(parent).length>0,'parent');"
        "assert(!parent.Object.hasOwn(parent,'noSuchP')&&parent.Object.keys(parent).length>0,'parent, by its methods');"
        "assert(!('noSuchM' in parent.navigator)&&Object.keys(parent.navigator).length===0,'parent navigator');"
        "assert(!('noSuchN' in window)&&window.noSuchQ===undefined,'own');",
        "frames door miss: the child asks about the parent, its navigator, and itself");
    static const char parent_wanted[] = "?noSuchG|?noSuchH|list Window|noSuchR|?Navigator.noSuchI|"
        "?noSuchK|?noSuchL|list Window|?noSuchP|list Window|?Navigator.noSuchM|list Navigator";
    door_check(!strcmp(parent_heard, parent_wanted),
        "frames door miss: the parent's census heard its own questions, read and listing, each by its kind, "
        "and the child's about the parent");
    if (strcmp(parent_heard, parent_wanted))
        fprintf(stderr, "frames door miss: the parent heard %s\n", parent_heard);
    static const char child_wanted[] = "?noSuchJ|?noSuchO|list Window|?noSuchN|noSuchQ";
    door_check(!strcmp(child_heard, child_wanted),
        "frames door miss: the child's census heard its own question and read, and the parent's about the child");
    if (strcmp(child_heard, child_wanted))
        fprintf(stderr, "frames door miss: the child heard %s\n", child_heard);
    os64_dom_set_member_asked(first.binding, NULL, NULL);
    os64_dom_set_global_asked(first.binding, NULL, NULL);
    os64_dom_set_member_listed(first.binding, NULL, NULL);
    os64_dom_set_member_miss(first.binding, NULL, NULL);
    os64_dom_set_global_miss(first.binding, NULL, NULL);
    os64_dom_set_member_asked(page.binding, NULL, NULL);
    os64_dom_set_global_asked(page.binding, NULL, NULL);
    os64_dom_set_member_listed(page.binding, NULL, NULL);
    os64_dom_set_member_miss(page.binding, NULL, NULL);
    os64_dom_set_global_miss(page.binding, NULL, NULL);
    door_close(&page);
    door_check(settled(), "frames door miss: teardown returns every allocation");
}

/* Every census hook of `binding` into `heard`, or every one off with NULL. */
static void door_census(os64_dom_t *binding, char *heard)
{
    os64_dom_set_global_miss(binding, heard ? door_global_heard : NULL, heard);
    os64_dom_set_member_miss(binding, heard ? door_member_heard : NULL, heard);
    os64_dom_set_member_listed(binding, heard ? door_listed_heard : NULL, heard);
    os64_dom_set_global_asked(binding, heard ? door_asked_heard : NULL, heard);
    os64_dom_set_member_asked(binding, heard ? door_member_asked_heard : NULL, heard);
}

/* Whether `heard` is `wanted`, said on stderr when it is not; empties it. */
static void door_heard_is(char *heard, const char *wanted, const char *name)
{
    door_check(!strcmp(heard, wanted), name);
    if (strcmp(heard, wanted)) fprintf(stderr, "%s: heard \"%s\", wanted \"%s\"\n", name, heard, wanted);
    heard[0] = 0;
}

/* THE CENSUS ACROSS WINDOWS (libjs patch 0064, classic.c § THE MEMBER
 * CENSUS): a window's objects are heard by its own census whichever
 * window's script reads, asks or lists them, and only while the census is
 * on in that window, in the asking script's and in the window whose builtin
 * does it; a cross-origin window, and whatever a script of
 * another origin reaches of a window, is heard for nothing; a
 * removed frame's objects are heard while its provider admits it; a
 * navigated frame's kept proxy answers for its new window while that
 * window's global-miss hook is set. */
static void door_census_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door census: parent and its context");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    const os64_html_node_t *two = door_find(page.document->document, "two");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_child_t second = door_child(&page, &page.b, "https://b.test/second");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    os64_dom_context_t *c2 = os64_dom_context_create(page.cluster, page.context, second.binding, two, "second", &out).context;
    door_check(c1 && c2, "frames door census: a same-origin child and a cross-origin one");
    /* The child's constructor hung on the parent before the parent's census
     * is made is the child's object, named by the child. */
    door_run(page.realm, "window.HungNavigator=frames[0].Navigator;", "frames door census: the parent hangs a child's object");
    static char parent_heard[256], child_heard[256], cross_heard[256];
    parent_heard[0] = child_heard[0] = cross_heard[0] = 0;
    door_census(page.binding, parent_heard);
    door_census(first.binding, child_heard);
    door_census(second.binding, cross_heard);

    door_run(page.realm,
        "const w=frames[0];"
        "assert(w.noSuchA===undefined&&!('noSuchB' in w)&&!Object.hasOwn(w,'noSuchC')&&!w.hasOwnProperty('noSuchD'),'w');"
        "assert(Object.keys(w).length>0&&w.navigator.noSuchE===undefined&&w.Navigator.noSuchF===undefined,'list');"
        "assert(w.location.noSuchG===undefined&&!('noSuchH' in w.navigator)&&Object.keys(w.navigator).length===0,'m');"
        "assert(HungNavigator.noSuchW===undefined,'hung');",
        "frames door census: the parent reads, asks about and lists the child");
    door_heard_is(parent_heard, "", "frames door census: the parent's census hears none of the child's");
    door_heard_is(child_heard,
        "noSuchA|?noSuchB|?noSuchC|?noSuchD|list Window|Navigator.noSuchE|Navigator::noSuchF|Location.noSuchG|"
        "?Navigator.noSuchH|list Navigator|Navigator::noSuchW",
        "frames door census: the child's census hears each, by its kind, and the hung constructor as its own");
    door_run(first.realm,
        "const w=parent;"
        "assert(w.noSuchA===undefined&&!('noSuchB' in w)&&!Object.hasOwn(w,'noSuchC')&&!w.hasOwnProperty('noSuchD'),'w');"
        "assert(Object.keys(w).length>0&&w.navigator.noSuchE===undefined&&w.Navigator.noSuchF===undefined,'list');"
        "assert(w.location.noSuchG===undefined&&!('noSuchH' in w.navigator)&&Object.keys(w.navigator).length===0,'m');"
        "assert(top.noSuchI===undefined,'top');",
        "frames door census: the child reads, asks about and lists the parent");
    door_heard_is(child_heard, "", "frames door census: the child's census hears none of the parent's");
    door_heard_is(parent_heard,
        "noSuchA|?noSuchB|?noSuchC|?noSuchD|list Window|Navigator.noSuchE|Navigator::noSuchF|Location.noSuchG|"
        "?Navigator.noSuchH|list Navigator|noSuchI",
        "frames door census: the parent's census hears each, by its kind");

    /* Instances, in windows with an origin, where EventTarget.prototype is
     * exotic: the engine's field read resumed there is the receiver's own
     * miss, and so is Reflect.get from there for such a receiver, not for a
     * plain object. Another window's instances are that window's. */
    door_run(page.realm,
        "assert(HTMLElement.prototype.zzA===undefined&&performance.zzB===undefined,'prototype and performance');"
        "const t=new EventTarget();assert(t.zzC===undefined&&Reflect.get(EventTarget.prototype,'zzD',t)===undefined,'target');"
        "assert(Reflect.get(EventTarget.prototype,'zzE',{})===undefined&&new DOMPoint().zzF===undefined,'plain');"
        "assert(document.createElement('canvas').getContext('2d').zzG===undefined,'context');",
        "frames door census: instances in a window with an origin");
    door_heard_is(parent_heard, "HTMLElement.zzA|Performance.zzB|EventTarget.zzC|EventTarget.zzD|DOMPoint.zzF|"
        "CanvasRenderingContext2D.zzG", "frames door census: an instance is heard as its interface with an origin too");
    door_run(first.realm,
        "assert(new parent.DOMPoint().zzH===undefined,'point');"
        "assert(parent.document.createElement('canvas').getContext('2d').zzI===undefined,'context');"
        "assert(!('zzJ' in new parent.EventTarget()),'asked');",
        "frames door census: the child reads and asks about the parent's instances");
    door_heard_is(child_heard, "", "frames door census: the parent's instances are not the child's");
    door_heard_is(parent_heard, "DOMPoint.zzH|CanvasRenderingContext2D.zzI|?EventTarget.zzJ",
        "frames door census: the parent hears its instances, whoever reads them");

    /* Another origin: a read and a question are refused, and a listing gives
     * the cross-origin names, none of which is a fact about the window. */
    door_run(page.realm,
        "const w=frames[1];denied(()=>w.noSuchX);denied(()=>'noSuchY' in w);denied(()=>w.hasOwnProperty('noSuchZ'));"
        "assert(Object.getOwnPropertyNames(w).length>0,'cross keys');",
        "frames door census: the parent reaches for a cross-origin child");
    door_run(second.realm, "denied(()=>parent.noSuchX);assert(Object.getOwnPropertyNames(parent).length>0,'cross keys');",
        "frames door census: a cross-origin child reaches for the parent");
    door_heard_is(parent_heard, "", "frames door census: nothing of another origin, for the parent");
    door_heard_is(cross_heard, "", "frames door census: nothing of another origin, for the cross-origin child");
    /* The guarded Location is the one table object another origin reaches:
     * its listing for that origin is the cross-origin names, and its other
     * names are refused, so none of it is heard; from the window's own
     * origin each form is heard. */
    door_run(page.realm,
        "const l=frames[1].location;"
        "assert(Object.keys(l).length===0&&Object.getOwnPropertyNames(l).length===3,'cross names');"
        "for(const k in l)throw new Error('enumerable: '+k);denied(()=>JSON.stringify(l));"
        "denied(()=>'noSuchLa' in l);denied(()=>Object.hasOwn(l,'noSuchLb'));denied(()=>l.noSuchLc);"
        "denied(()=>Reflect.get(l,'noSuchLd'));",
        "frames door census: the parent lists and asks about a cross-origin child's location");
    door_heard_is(cross_heard, "", "frames door census: a cross-origin location's listing and questions, not heard");
    door_heard_is(parent_heard, "", "frames door census: nor heard by the asker");
    door_run(page.realm,
        "const l=frames[0].location;"
        "assert(Object.keys(l).length>0&&Object.getOwnPropertyNames(l).length>0,'names');"
        "for(const k in l);JSON.stringify(l);"
        "assert(!('noSuchLa' in l)&&!Object.hasOwn(l,'noSuchLb')&&l.noSuchLc===undefined,'asked');",
        "frames door census: the parent lists and asks about a same-origin child's location");
    door_heard_is(child_heard, "list Location|list Location|list Location|Location.toJSON|list Location|"
        "?Location.noSuchLa|?Location.noSuchLb|Location.noSuchLc",
        "frames door census: a same-origin location's listings and questions, heard by its window");
    door_heard_is(parent_heard, "", "frames door census: and not by the asker");
    /* A page may put a Proxy on its Location's chain; the census's chain
     * test runs none of its traps, and a chain with one on it is not
     * heard. */
    door_run(first.realm,
        "globalThis.locationHas=0;"
        "assert(Reflect.setPrototypeOf(Location.prototype,new Proxy(Object.prototype,"
        "{has(t,k){locationHas++;return Reflect.has(t,k);}})),'a Proxy on the chain');",
        "frames door census: the child puts a Proxy on its location's chain");
    door_run(page.realm, "assert(frames[0].location.noSuchLd===undefined,'read');",
        "frames door census: the parent reads a same-origin location past the Proxy");
    door_heard_is(child_heard, "", "frames door census: a location chain with a Proxy on it is not heard");
    door_run(first.realm,
        "assert(locationHas===0,'a has trap ran');"
        "assert(Reflect.setPrototypeOf(Location.prototype,Object.prototype),'restored');",
        "frames door census: and none of the Proxy's traps ran");

    /* Both windows' census, or no line: off in the child, which reads the
     * parent; then off in the parent, which the child reads. */
    door_census(first.binding, NULL);
    door_run(first.realm, "assert(parent.noSuchJ===undefined&&!('noSuchK' in parent.navigator),'asker off');",
        "frames door census: a child without its census reads the parent");
    door_heard_is(parent_heard, "", "frames door census: the asker's census off, nothing heard");
    door_run(page.realm, "assert(frames[0].noSuchL===undefined&&!('noSuchM' in frames[0].navigator),'owner off');",
        "frames door census: the parent reads a child without its census");
    door_heard_is(parent_heard, "", "frames door census: the object's census off, nothing heard by the asker");
    /* A question or listing whose maker has no census goes to the asker's,
     * whose table holds none of the child's constructor it hung before its
     * census was made. */
    door_run(page.realm,
        "assert(!('noSuchN' in HungNavigator)&&!('noSuchO' in HungNavigator.prototype),'hung asked');"
        "Object.keys(HungNavigator);Object.keys(HungNavigator.prototype);",
        "frames door census: the parent asks about and lists the hung constructor of a child without its census");
    door_heard_is(parent_heard, "", "frames door census: the asker's table holds no other window's object");
    /* A builtin runs in its own window's context, so the child calling the
     * parent's builtins on the parent's objects acts in the parent's
     * context: the census asks the child's too, the asking script's (libjs
     * patch 0064, js_census_script_realm; for the window's own forward
     * d_census_script_listens). */
    static const char parent_builtins[] =
        "const P=parent,n=P.navigator;"
        "assert(P.Object.keys(n).length===0&&P.Object.getOwnPropertyNames(n).length===0,'navigator listed');"
        "assert(P.Object.keys(P).length>0&&P.Object.getOwnPropertyNames(P).length>0,'window listed');"
        "assert(!P.Object.hasOwn(n,'noSuchBa')&&!P.Reflect.has(n,'noSuchBb'),'navigator asked');"
        "assert(!P.Object.hasOwn(P,'noSuchBc')&&!P.Reflect.has(P,'noSuchBd'),'window asked');"
        "assert(P.Reflect.get(n,'noSuchBe')===undefined&&P.Reflect.get(P,'noSuchBf')===undefined,'read');"
        "assert(P.Reflect.get(P.location,'noSuchBi')===undefined,'location read');";
    door_run(first.realm, parent_builtins, "frames door census: a child without its census calls the parent's builtins");
    door_heard_is(parent_heard, "", "frames door census: the asker's census off, the parent's builtins hear nothing");
    door_heard_is(child_heard, "", "frames door census: nor does the asker's");
    /* With no script on the stack, a builtin run as a promise's reaction
     * reads as a host does: its miss is heard on the object's context and
     * the one it runs in, and its listing and question are not heard. */
    door_run(first.realm,
        "const P=parent,n=P.navigator;"
        "Promise.resolve().then(P.Reflect.get.bind(null,n,'noSuchBg',n));"
        "Promise.resolve().then(P.Object.keys.bind(null,n));"
        "Promise.resolve().then(P.Object.hasOwn.bind(null,n,'noSuchBh'));",
        "frames door census: the parent's builtins as reactions, the child's census off");
    door_heard_is(parent_heard, "Navigator.noSuchBg",
        "frames door census: no script on the stack, the miss alone heard");
    door_census(first.binding, child_heard);
    door_run(first.realm, parent_builtins, "frames door census: the child, its census on, calls the parent's builtins");
    door_heard_is(parent_heard,
        "list Navigator|list Navigator|list Window|list Window|?Navigator.noSuchBa|?Navigator.noSuchBb|"
        "?noSuchBc|?noSuchBd|Navigator.noSuchBe|noSuchBf|Location.noSuchBi",
        "frames door census: the asker's census on, the parent hears each through its builtins");
    door_heard_is(child_heard, "", "frames door census: and the child's census hears none of it");
    /* A third window of the origin: the child's script reads it through the
     * parent's Reflect.get, so the window proxy's forward runs in the
     * parent's context, neither the object's nor the asker's. */
    door_run(page.realm, "const f=document.createElement('iframe');f.id='three';document.body.append(f);",
        "frames door census: the parent adds a third frame");
    const os64_html_node_t *three = door_find(page.document->document, "three");
    os64_dom_child_t third = door_child(&page, &page.a, "https://a.test/third");
    os64_dom_context_t *c3 = three ? os64_dom_context_create(page.cluster, page.context, third.binding, three,
        "third", &out).context : NULL;
    door_check(c3 != NULL, "frames door census: a third window of the child's origin");
    static char third_heard[256];
    third_heard[0] = 0;
    door_census(third.binding, third_heard);
    static const char third_read[] = "assert(parent.Reflect.get(parent.frames[2],'noSuchBj')===undefined,'third');";
    door_census(first.binding, NULL);
    door_run(first.realm, third_read, "frames door census: a child without its census reads a third window");
    door_heard_is(third_heard, "", "frames door census: the asker's census off, the third window hears nothing");
    door_census(first.binding, child_heard);
    door_run(first.realm, third_read, "frames door census: the child, its census on, reads a third window");
    door_heard_is(third_heard, "noSuchBj", "frames door census: the asker's census on, the third window hears it");
    door_heard_is(parent_heard, "", "frames door census: the parent, whose builtin read, hears none of it");
    door_census(third.binding, NULL);
    door_check(os64_dom_context_discard(c3, 1, true, &out) == OS64_JS_OK, "frames door census: the third frame is removed");

    /* A framed window's prototype chain takes no page's Proxy: each object
     * on it keeps its prototype, so the census's chain test (the proxy's
     * tail, JS_CensusChainLacks) meets only the platform's objects there. */
    door_run(first.realm,
        "const p=new Proxy({},{});let o=window;"
        "while((o=Object.getPrototypeOf(o))!==null)"
        "  assert(!Reflect.setPrototypeOf(o,p),'a Proxy took a place on the chain');",
        "frames door census: no object on a framed window's chain takes a page's Proxy");

    /* A navigated frame: the parent keeps its proxy and its navigator, and
     * the frame's next document, of the same origin, takes the context. The
     * old document's realm is retired, whose provider admits nothing, so its
     * navigator is heard for nothing; the kept proxy is the window it names
     * now, whichever realm made it. */
    door_run(page.realm, "globalThis.kept=frames[0];globalThis.keptNav=frames[0].navigator;",
        "frames door census: the parent keeps the child's proxy and navigator");
    os64_dom_child_t next = door_child(&page, &page.a, "https://a.test/next");
    static char next_heard[256];
    next_heard[0] = 0;
    door_census(next.binding, next_heard);
    door_check(os64_dom_context_replace(c1, 1, next.binding, &out) == OS64_JS_OK,
        "frames door census: the child's next document replaces it");
    door_run(page.realm,
        "assert(keptNav.noSuchO===undefined&&!('noSuchP' in keptNav),'old navigator');"
        "assert(!('noSuchQ' in kept)&&Object.keys(kept).length>0&&kept.noSuchR===undefined,'kept proxy');",
        "frames door census: the parent reads the old navigator and the kept proxy");
    door_heard_is(child_heard, "", "frames door census: a retired realm's objects are heard for nothing");
    door_heard_is(next_heard, "?noSuchQ|list Window|noSuchR",
        "frames door census: the kept proxy is heard as the next document's window");
    door_check(os64_dom_depart_finish(first.binding, &out) == OS64_JS_OK,
        "frames door census: the replaced document's departure finishes");
    door_run(page.realm,
        "assert(keptNav.noSuchO===undefined&&!('noSuchP' in keptNav),'old navigator');"
        "assert(!('noSuchS' in kept)&&Object.keys(kept).length>0,'kept proxy');",
        "frames door census: the parent asks again once the departure finished");
    door_heard_is(child_heard, "", "frames door census: a finished departure's objects are heard for nothing");
    door_heard_is(next_heard, "?noSuchS|list Window",
        "frames door census: after the finish the kept proxy is still the next document's window");
    /* The kept proxy was made before the next document, whose global-miss
     * hook, once cleared, keeps it from hearing a question or listing
     * through that proxy, whatever its ask and list hooks say. */
    os64_dom_set_global_miss(next.binding, NULL, NULL);
    door_run(page.realm, "assert(!('noSuchGa' in kept)&&Object.keys(kept).length>0,'kept proxy');",
        "frames door census: the parent asks about and lists a window whose global-miss hook is cleared");
    door_heard_is(next_heard, "", "frames door census: a window without its global-miss hook hears nothing");
    door_heard_is(parent_heard, "", "frames door census: nor does the asker");
    os64_dom_set_global_miss(next.binding, door_global_heard, next_heard);

    /* A removed frame: the parent keeps the next document's navigator, and
     * the context is discarded, which retires the document's realm as a
     * navigation retires the one it replaces; its provider gate then
     * admits nothing, so nothing is heard. */
    door_run(page.realm, "globalThis.keptNext=frames[0].navigator;", "frames door census: the parent keeps the navigator");
    door_check(os64_dom_context_discard(c1, 2, true, &out) == OS64_JS_OK, "frames door census: the frame is removed");
    door_run(page.realm,
        "assert(keptNext.noSuchT===undefined&&!('noSuchU' in keptNext),'removed frame navigator');"
        "assert(kept.closed===true,'closed');",
        "frames door census: the parent reads a removed frame's navigator");
    door_heard_is(next_heard, "", "frames door census: a removed frame's objects are heard for nothing");

    door_census(next.binding, NULL);
    door_census(second.binding, NULL);
    door_census(page.binding, NULL);
    door_close(&page);
    door_check(settled(), "frames door census: teardown returns every allocation");
}

/* A kept proxy whose maker never had the census (libjs patch 0064's
 * js_census_hearer, classic.c § THE MEMBER CENSUS): a context's proxy is
 * made in its first binding's realm when the context is made, before any
 * script, and keeps that realm for its life. The frame's first binding
 * never has a census hook; its next document, of the same origin, has
 * every one. The parent's question and listing through the kept proxy are
 * heard by the window the proxy names now, and with that window's census
 * off they are heard by nobody. */
static void door_census_maker_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door census maker: parent and its context");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    door_check(c1 != NULL, "frames door census maker: a frame whose first window has no census");
    static char parent_heard[256], next_heard[256];
    parent_heard[0] = next_heard[0] = 0;
    door_census(page.binding, parent_heard);
    door_run(page.realm, "globalThis.kept=frames[0];", "frames door census maker: the parent keeps the proxy");
    os64_dom_child_t next = door_child(&page, &page.a, "https://a.test/next");
    door_census(next.binding, next_heard);
    door_check(os64_dom_context_replace(c1, os64_dom_context_generation(c1), next.binding, &out) == OS64_JS_OK,
        "frames door census maker: the next document, census on, replaces it");
    door_run(page.realm, "assert(!('noSuchM1' in kept)&&Object.keys(kept).length>0,'kept proxy');",
        "frames door census maker: the parent asks about and lists the kept proxy");
    door_heard_is(next_heard, "?noSuchM1|list Window",
        "frames door census maker: heard by the window the proxy names, not its maker");
    door_heard_is(parent_heard, "", "frames door census maker: not by the asker");
    door_check(os64_dom_depart_finish(first.binding, &out) == OS64_JS_OK,
        "frames door census maker: the first document's departure finishes");
    door_run(page.realm, "assert(!('noSuchM2' in kept)&&Object.keys(kept).length>0,'kept proxy');",
        "frames door census maker: the parent asks again once the departure finished");
    door_heard_is(next_heard, "?noSuchM2|list Window",
        "frames door census maker: still heard by the window the proxy names");
    door_census(next.binding, NULL);
    door_run(page.realm, "assert(!('noSuchM3' in kept)&&Object.keys(kept).length>0,'kept proxy');",
        "frames door census maker: the parent asks once the named window's census is off");
    door_heard_is(next_heard, "", "frames door census maker: a named window with its census off hears nothing");
    door_heard_is(parent_heard, "", "frames door census maker: nor does the asker");
    door_census(page.binding, NULL);
    door_close(&page);
    door_check(settled(), "frames door census maker: teardown returns every allocation");
}

/* A page's own script on its own window, which the own-realm paths answer
 * without the access walk (d_own_realm), held to the answers the walk gives
 * when another realm asks: an author's accessor sees the window as `this`,
 * getter and setter, through `window.`, `self.`, `globalThis.` and a bare
 * name; `window.x` and a bare `x` are one property both ways; a receiver
 * that is not the window is kept; an index key and a child's name answer as
 * they do from anywhere. */
static const char door_own_script[] =
    "globalThis.seen=[];"
    "Object.defineProperty(window,'acc',{get(){seen.push(this===window&&this===self&&this===globalThis);return 5},"
        "set(v){seen.push(this===window&&v===6)},configurable:true});"
    "assert(window.acc===5&&self.acc===5&&globalThis.acc===5&&acc===5,'the getter answers');"
    "window.acc=6;self.acc=6;globalThis.acc=6;acc=6;"
    "assert(seen.length===8&&seen.every(x=>x),'an accessor sees the window: '+seen);"
    "Object.defineProperty(window,'strictWho',{get(){'use strict';return this},"
        "set(v){'use strict';seen.push(this)},configurable:true});"
    "assert(window.strictWho===window&&strictWho===window,'a strict getter');"
    "window.strictWho=1;assert(seen.pop()===window,'a strict setter');"
    "window.wx=1;assert(wx===1&&'wx' in window&&Object.keys(window).includes('wx'),'window.x, then x');"
    "var bx=2;assert(window.bx===2&&'bx' in window,'a var, then window.x');"
    "window.bx=3;assert(bx===3,'window.x writes the var');"
    "implicitX=4;assert(window.implicitX===4,'a sloppy assignment, then window.x');"
    "let lx=5;assert(window.lx===undefined&&!('lx' in window),'a let is no property');"
    "Object.defineProperty(window,'ro',{value:1,writable:false,configurable:true});"
    "window.ro=2;assert(window.ro===1,'a read-only property is kept');"
    "let refused;try{(function(){'use strict';window.ro=2})()}catch(e){refused=e.name}"
    "assert(refused==='TypeError','strict assignment to it throws');"
    "const other={};"
    "Object.defineProperty(window,'who',{get(){return this},set(v){this.put=v},configurable:true});"
    "assert(Reflect.get(window,'who',other)===other&&Reflect.get(window,'who')===window&&"
        "Reflect.get(window,'who',window)===window,'Reflect.get keeps its receiver');"
    "assert(Reflect.set(window,'who',7,other)&&other.put===7&&!('put' in window),'Reflect.set keeps its receiver');"
    "assert(Reflect.set(window,'who',8)&&window.put===8,'and the window is the window');"
    "assert(Reflect.set(window,'dataKey',9,other)&&other.dataKey===9&&!('dataKey' in window),'a data set lands on the receiver');"
    "assert(Reflect.has(window,'wx')&&!Reflect.has(window,'nothingHere'),'has');"
    "assert(window[0]===frames[0]&&window[1]===frames[1]&&window.length===2&&(0 in window)&&!(2 in window),'index keys');"
    "assert(window.first===frames[0],'a child by its name');"
    "assert(window[4294967294]===undefined&&!(4294967294 in window),'the largest index');"
    "window[4294967295]='big';assert(window['4294967295']==='big','one past it is a name');"
    "assert(!Reflect.set(window,'0',1)&&!Reflect.set(window,'4294967294',1),'an index is never set');"
    "refused=undefined;try{(function(){'use strict';window[0]=1})()}catch(e){refused=e.name}"
    "assert(refused==='TypeError','strict index assignment throws');"
    "globalThis.readOwn=k=>window[k];"
    "globalThis.topGet=Object.getOwnPropertyDescriptor(window,'top').get;";

/* The page, a same-origin child, a cross-origin child, and the same-origin
 * child's document replaced while a function it left behind is still held. */
static void door_own_realm_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door own realm: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    const os64_html_node_t *two = door_find(page.document->document, "two");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_child_t second = door_child(&page, &page.b, "https://b.test/second");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    os64_dom_context_t *c2 = os64_dom_context_create(page.cluster, page.context, second.binding, two, "second", &out).context;
    door_check(c1 && c2, "frames door own realm: two children");
    door_run(page.realm, door_own_script, "frames door own realm: the page's own window");
    /* An element's name read through the forward: the raw global's chain
     * reaches the named-properties object, and its index, as a bare name
     * does. A change marks the names it touches unknown, and the reads after
     * it walk for them; the host build checks each answer against a walk. */
    door_run(page.realm,
        "let e=document.createElement('div');e.id='nx';document.body.append(e);"
        "assert(window.nx===e&&nx===e&&('nx' in window)&&Reflect.has(window,'nx'),'a name, three ways');"
        "assert(window.ny===undefined&&typeof ny==='undefined'&&!('ny' in window),'an absent name, three ways');"
        "e.id='ny';"
        "assert(window.ny===e&&ny===e&&('ny' in window),'the new name after the change');"
        "assert(window.nx===undefined&&typeof nx==='undefined'&&!('nx' in window),'the old name after the change');"
        "let f=document.createElement('img');f.name='ny';document.body.append(f);"
        "assert(window.ny instanceof HTMLCollection&&window.ny.length===2&&ny.length===2&&window.ny[1]===f,'two');"
        "f.remove();e.remove();"
        "assert(window.ny===undefined&&typeof ny==='undefined'&&!('ny' in window),'removed');",
        "frames door own realm: an element's name through the forward, before and after a change");
    door_run(first.realm,
        "assert(parent.acc===5&&parent.wx===1&&parent.bx===3&&parent.who===parent,'a sibling reads');"
        "assert(Reflect.get(parent,'who',window)===window,'and keeps its receiver');"
        "parent.fromChild=1;assert(parent.fromChild===1&&Reflect.has(parent,'fromChild'),'a sibling writes');"
        "assert(parent[0]===window&&parent.first===window&&parent.length===2,'a sibling indexes');"
        "assert(parent.readOwn('wx')===1,'the page\\'s function, called from here, reads its own window');"
        "assert(Function.prototype.call.call(parent.topGet,parent)===parent,'its getter, through this realm\\'s call');"
        "globalThis.childRead=k=>parent[k];"
        "parent.leftRead=()=>window.x;parent.leftWrite=v=>{window.x=v};window.x='old';",
        "frames door own realm: a same-origin sibling");
    door_run(second.realm,
        "denied(()=>parent.acc);denied(()=>parent.wx);denied(()=>{parent.wx=2});denied(()=>Reflect.has(parent,'wx'));"
        "assert(parent.length===2&&parent[1]===window&&parent.top===parent,'the cross-origin set');",
        "frames door own realm: a cross-origin realm");
    door_run(page.realm,
        "assert(seen.length===9&&seen[8]===true,'the sibling\\'s read of the accessor saw the window');"
        "assert(wx===1&&fromChild===1,'the sibling\\'s write is the page\\'s');"
        "assert(frames[0].childRead('wx')===1,'the sibling\\'s function, called from here');"
        "assert(frames[0].Function.prototype.call.call(topGet,window)===window,'a getter through another realm\\'s call');"
        "assert(frames[0].x==='old'&&leftRead()==='old','the frame\\'s window before replacement');",
        "frames door own realm: the page after its children");
    os64_dom_child_t next = door_child(&page, &page.a, "https://a.test/next");
    door_check(os64_dom_context_replace(c1, 1, next.binding, &out) == OS64_JS_OK,
        "frames door own realm: the same-origin child is replaced");
    /* The departed code's `window` is the frame's proxy, which shows the
     * new same-origin document, as Chrome 159's does (kit
     * chrome_f36_nav.txt, `n_a nav same g window===frame` and `n_a nav
     * same w.document`): it reads and writes there. */
    door_run(page.realm,
        "assert(frames[0].x===undefined&&!('x' in frames[0]),'the new document has no x');"
        "assert(leftRead()===undefined,'the departed function reads the new window');"
        "leftWrite('late');assert(frames[0].x==='late','and writes it');"
        "frames[0].handed=leftRead;frames[0].handedWrite=leftWrite;",
        "frames door own realm: a departed document's function reaches the window its frame shows");
    door_run(next.realm,
        "assert(handed()==='late'&&x==='late','the departed function reads this window');"
        "handedWrite('later');assert(x==='later','and writes it');"
        "window.x='new';assert(x==='new'&&parent.frames[0].x==='new','the new document\\'s own window');",
        "frames door own realm: the new document, handed the departed function");
    door_close(&page);
    door_check(settled(), "frames door own realm: teardown returns every allocation");
}

/* A member taken from one same-origin window and called on another's
 * object acts on the object's window, and makes what it hands back in that
 * window's realm (internal.h § d_receiver_binding). Chrome 159's answers,
 * from the frames arc's probe: the frame's History.prototype.pushState
 * called on the page's history moves the page's address and state; the
 * page's, on the frame's history, the frame's; the frame's Selection
 * members read and change the page's selection; the frame's crypto.subtle
 * getter answers the page's SubtleCrypto; a plain object is refused with
 * a TypeError; a removed frame's history refuses with a SecurityError. */
static void door_receiver_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_ranges = true;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door receivers: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    door_check(c1 != NULL, "frames door receivers: a same-origin child");
    door_run(page.realm,
        "const f=frames[0],H=f.History.prototype;"
        "assert(H!==History.prototype,'the frame has its own interface');"
        "H.pushState.call(history,{k:1},'','/pushed');"
        "assert(location.pathname==='/pushed'&&f.location.pathname==='/first','the frame\\'s pushState moves the page');"
        "assert(history.state.k===1&&history.state instanceof Object&&!(history.state instanceof f.Object),"
        "'the page\\'s state, made in the page\\'s realm');"
        "assert(f.history.state===null,'the frame\\'s history is untouched');"
        "assert(Object.getOwnPropertyDescriptor(H,'state').get.call(history)===history.state,'the state getter');"
        "H.replaceState.call(history,{k:2},'');assert(history.state.k===2,'replaceState');"
        "assert(Object.getOwnPropertyDescriptor(H,'length').get.call(history)===history.length,'length');"
        "Object.getOwnPropertyDescriptor(H,'scrollRestoration').set.call(history,'manual');"
        "assert(history.scrollRestoration==='manual'&&f.history.scrollRestoration==='auto','scrollRestoration');"
        "History.prototype.pushState.call(f.history,{r:1},'','/moved');"
        "assert(f.location.pathname==='/moved'&&location.pathname==='/pushed','the page\\'s pushState moves the frame');"
        "assert(f.history.state.r===1&&f.history.state instanceof f.Object,'the frame\\'s state, in its realm');"
        "let e;try{H.pushState.call({},null,'')}catch(x){e=x}"
        "assert(e&&e.name==='TypeError','a plain object is refused');",
        "frames door receivers: History, both ways");
    door_run(page.realm,
        "const f=frames[0],S=f.Selection.prototype,s=getSelection();"
        "assert(S!==Selection.prototype&&s!==f.getSelection(),'two windows, two selections');"
        "S.selectAllChildren.call(s,document.getElementById('plain'));"
        "assert(s.rangeCount===1&&f.getSelection().rangeCount===0,'the frame\\'s member selects in the page');"
        "assert(Object.getOwnPropertyDescriptor(S,'rangeCount').get.call(s)===1,'and reads it');"
        "const r=S.getRangeAt.call(s,0);"
        "assert(r===s.getRangeAt(0)&&r instanceof Range&&!(r instanceof f.Range),'the range is the page\\'s');"
        "assert(S.toString.call(s)===s.toString(),'toString');"
        "S.removeAllRanges.call(s);assert(s.rangeCount===0,'removeAllRanges');"
        "Selection.prototype.selectAllChildren.call(f.getSelection(),f.document.body);"
        "assert(f.getSelection().rangeCount===1&&s.rangeCount===0,'the page\\'s member selects in the frame');"
        "assert(f.getSelection().getRangeAt(0) instanceof f.Range,'in the frame\\'s realm');"
        "let e;try{S.toString.call({})}catch(x){e=x}assert(e&&e.name==='TypeError','a plain object is refused');",
        "frames door receivers: Selection, both ways");
    door_run(page.realm,
        "const f=frames[0],g=Object.getOwnPropertyDescriptor(f.Crypto.prototype,'subtle').get;"
        "assert(g.call(crypto)===crypto.subtle&&crypto.subtle!==f.crypto.subtle,'the page\\'s SubtleCrypto');"
        "assert(Object.getOwnPropertyDescriptor(Crypto.prototype,'subtle').get.call(f.crypto)===f.crypto.subtle,"
        "'and the frame\\'s');"
        "let e;try{g.call({})}catch(x){e=x}assert(e&&e.name==='TypeError','a plain object is refused');"
        "globalThis.gone={h:f.history,len:Object.getOwnPropertyDescriptor(History.prototype,'length').get};",
        "frames door receivers: crypto.subtle, both ways");
    door_run(page.realm, "document.getElementById('one').remove();", "frames door receivers: the frame is removed");
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, "frames door receivers: discard");
    door_run(page.realm,
        "denied(()=>History.prototype.pushState.call(gone.h,null,''));denied(()=>gone.len.call(gone.h));"
        "assert(location.pathname==='/pushed','the page is untouched');",
        "frames door receivers: a removed frame's history refuses");
    door_close(&page);
    door_ranges = false;
    door_check(settled(), "frames door receivers: teardown returns every allocation");
}

/* The audio constructor installs AudioBuffer and AudioContext in a cluster
 * binding; the plain one does not; a table that breaks the standalone rules
 * is refused and consumes nothing. */
static void door_audio_cases(door_settled_fn settled)
{
    const os64_dom_web_audio_provider_t provider = {NULL, door_audio_reserve, door_audio_release};
    const os64_dom_audio_live_t live = {door_audio_open, door_audio_close, door_audio_run, door_audio_time,
        door_audio_reserve_source, door_audio_start, door_audio_update, door_audio_ended, door_audio_source_release};
    DoorPage page;
    memset(&door_audio, 0, sizeof(door_audio));
    door_check(door_open_audio(&page, true, true, door_parent_html, &provider, &live) && door_root(&page),
        "frames door audio: a root made with the audio constructor");
    door_run(page.realm,
        "assert(typeof AudioContext==='function'&&typeof AudioBuffer==='function','both exist');"
        "const b=new AudioBuffer({length:64,sampleRate:8000,numberOfChannels:2});"
        "assert(b.length===64&&b.numberOfChannels===2,'a buffer');"
        "const c=new AudioContext();assert(c.state!==undefined,'a context');",
        "frames door audio: AudioContext and AudioBuffer exist and work");
    door_check(door_audio.reserves == 2 && door_audio.opened == 1, "frames door audio: the tables are the binding's");
    door_close(&page);
    door_check(door_audio.reserved == 0 && door_audio.closed == door_audio.opened,
        "frames door audio: teardown gives the samples back and closes the context");
    door_check(settled(), "frames door audio: teardown returns every allocation");

    door_check(door_open(&page, true, true) && door_root(&page), "frames door audio: a root made without");
    door_run(page.realm,
        "assert(typeof AudioContext==='undefined'&&typeof AudioBuffer==='undefined','neither exists');",
        "frames door audio: without the tables neither interface exists");
    door_close(&page);
    door_check(settled(), "frames door audio: plain teardown returns every allocation");

    os64_js_config_t config = {.limits = {64u << 20, 256 * 1024, 64 * 1024, 1000, 100}};
    os64_js_outcome_t out;
    os64_js_runtime_t *runtime = NULL;
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    door_check(os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK,
        "frames door audio: refusal runtime");
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
    way_origin_t a;
    way_origin_of("https://a.test/", 0, &a);
    const os64_dom_web_audio_provider_t half = {NULL, door_audio_reserve, NULL};
    for (int which = 0; which < 2; ++which) {
        DoorDocument d = door_parse(door_parent_html);
        os64_dom_options_t options = door_options("https://a.test/parent", true);
        os64_dom_admission_t admission = os64_dom_create_in_realm_with_origin_and_audio(cluster, realm,
            d.document, d.state, &options, &a, which ? NULL : &half, which ? &live : NULL, &out);
        door_check(!admission.binding && !admission.consumed && out.status == OS64_JS_BAD_ARGUMENT,
            which ? "frames door audio: a renderer without a provider is refused, nothing consumed"
                  : "frames door audio: a provider missing a hook is refused, nothing consumed");
        door_unconsumed(&d, admission.consumed);
    }
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    door_check(settled(), "frames door audio: refusal teardown returns every allocation");
}

/* THE READERS WITH A HOOK (IFRAME.md, F.7.16 as built): a host that makes
 * a frame's context only when script touches it, as B1's will, and names it
 * by the iframe's name attribute at that moment. `length`, `frames[i]` and
 * named access count the document tree's iframes, untouched ones included,
 * and a touch through any of them asks the hook. */
typedef struct {
    DoorPage *page;
    unsigned calls, made;
    bool refuse;    /* make nothing: the frame is refused */
} DoorReader;

static void door_reader_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    DoorReader *r = opaque;
    r->calls++;
    if (holder != r->page->binding || r->refuse) return;
    const os64_html_attr_t *name = os64_html_attr(element, "name");
    os64_dom_child_t child = door_child(r->page, &r->page->a, "https://a.test/framed");
    if (child.state != OS64_DOM_CHILD_ACTIVE) return;
    os64_js_outcome_t out;
    if (os64_dom_context_create(r->page->cluster, r->page->context, child.binding, element,
            name ? name->value : "", &out).context)
        r->made++;
}

static const char door_reader_names_html[] =
    "<!doctype html><html><head><title>names</title></head><body>"
    "<img name=f><iframe id=one name=f></iframe><iframe id=two name=second></iframe>"
    "<iframe id=three></iframe><iframe id=four name=far></iframe></body></html>";

static void door_reader_name_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open_showing(&page, true, true, door_reader_names_html) && door_root(&page),
        "frames door readers, names: parent");
    DoorReader r = {.page = &page};
    door_check(os64_dom_frames_wanted(page.cluster, door_reader_wanted, &r, &out) == OS64_JS_OK,
        "frames door readers, names: the hook");
    os64_dom_child_t foreign = door_child(&page, &page.b, "https://b.test/foreign");
    door_check(os64_dom_context_create(page.cluster, page.context, foreign.binding,
        door_find(page.document->document, "three"), "x", &out).context != NULL,
        "frames door readers, names: the host makes a cross-origin frame itself");
    door_run(page.realm,
        "assert(frames.length===4&&window.length===4,'four frames, three untouched');"
        "assert('f' in window&&'second' in window&&'far' in window,'untouched frames are named by their attribute');"
        "assert(!('x' in window),'a cross-origin frame whose iframe does not say its name is not named');",
        "frames door readers, names: length and has-checks on untouched frames");
    door_check(r.calls == 0, "frames door readers, names: counting and has-checks make nothing");
    door_run(foreign.realm,
        "assert('second' in parent,'a has-check sees an untouched frame');"
        "const w=parent.far;assert(w!==undefined&&w===parent.frames[3],'reached by name');"
        "denied(()=>parent.nosuch);",
        "frames door readers, names: a cross-origin reader reaches an untouched frame by name");
    door_check(r.calls == 1 && r.made == 1,
        "frames door readers, names: the cross-origin read asked the hook once, its has-check not at all");
    door_run(page.realm,
        "const one=document.getElementById('one'),img=document.querySelector('img');"
        "const w=window.f;"
        "assert(w!==img&&w===frames[0]&&w===one.contentWindow&&w.name==='f','the frame comes before the image');",
        "frames door readers, names: an untouched frame's name, on the own-realm path, asks the hook");
    door_check(r.calls == 2 && r.made == 2, "frames door readers, names: asked once for the named frame");
    door_run(page.realm,
        "const two=document.getElementById('two');two.setAttribute('name','g');"
        "assert(!('second' in window)&&'g' in window,'the attribute as it reads now');"
        "const w=window.g;assert(w===frames[1]&&w.name==='g','made under the new name');"
        "two.setAttribute('name','second');"
        "assert(window.g===w&&!('second' in window),'a live frame answers by its context name');",
        "frames door readers, names: an untouched frame's name follows its attribute");
    door_check(r.calls == 3, "frames door readers, names: asked once for the renamed frame");
    door_close(&page);
    door_check(settled(), "frames door readers, names: teardown returns every allocation");
}

/* WHICH CHILD A NAME GIVES (window_child_given), a row a frame: `near` its
 * document is the parent's origin, `named` its iframe's name attribute, NULL
 * for none, `taken` a name its document gives itself, `asked` the name the
 * two askers look up, `found` whether it gives this frame. Chrome 159 says
 * the same of each, asked by the parent of itself and by a cross-origin
 * child of its parent. */
static const struct { bool near; const char *named, *taken, *asked; bool found; const char *what; } door_given[]={
    {true, "near", NULL, "near", true, "a same-origin child"},
    {false, "far", NULL, "far", true, "a cross-origin child"},
    {false, NULL, "own", "own", false, "a cross-origin child with no name attribute, called what it calls itself"},
    {true, NULL, "mine", "mine", true, "a same-origin child with no name attribute, called what it calls itself"},
    {false, "left", "went", "left", false, "a cross-origin child that took another name, by its attribute"},
    {false, "stayed", "came", "came", false, "a cross-origin child that took another name, by that name"},
    {false, "first", "twice", "twice", false, "two cross-origin children of a name, the first by its own taking"},
    {false, "twice", NULL, "twice", false, "and the second is hidden"},
    {false, "pair", NULL, "pair", true, "two children of a name, the first cross-origin"},
    {true, "pair", NULL, "pair", false, "and a same-origin second is hidden"},
    {false, "both", NULL, "both", true, "a cross-origin child and an element of its name"},
};
#define DOOR_GIVEN (sizeof(door_given)/sizeof(door_given[0]))

static void door_reader_given_cases(door_settled_fn settled, bool hooked)
{
    DoorPage page;
    os64_js_outcome_t out;
    char html[2048] = "<!doctype html><html><head><title>given</title></head><body><img id=pic name=both><img name=hers>", text[512];
    for (size_t i = 0; i < DOOR_GIVEN; i++) {
        snprintf(text, sizeof(text), door_given[i].named ? "<iframe id=k%zu name=%s></iframe>" : "<iframe id=k%zu></iframe>",
            i, door_given[i].named);
        strcat(html, text);
    }
    strcat(html, "<iframe id=alert name=alert></iframe><iframe id=top name=top></iframe><iframe id=asker></iframe></body></html>");
    door_check(door_open_showing(&page, true, true, html) && door_root(&page), "frames door names given: parent");
    os64_js_realm_t *asker = NULL, *far = NULL;
    static const char *const more[] = {"alert", "top", "asker"};
    for (size_t i = 0; i < DOOR_GIVEN + 3; i++) {
        bool row = i < DOOR_GIVEN, near = row && door_given[i].near;
        char id[8];
        snprintf(id, sizeof(id), "k%zu", i);
        const char *named = row ? door_given[i].named : i == DOOR_GIVEN + 2 ? NULL : more[i - DOOR_GIVEN];
        os64_dom_child_t child = door_child(&page, near ? &page.a : &page.b,
            near ? "https://a.test/child" : "https://b.test/child");
        door_check(child.state == OS64_DOM_CHILD_ACTIVE && os64_dom_context_create(page.cluster, page.context,
            child.binding, door_find(page.document->document, row ? id : more[i - DOOR_GIVEN]),
            named ? named : "", &out).context != NULL, "frames door names given: a child");
        asker = child.realm;
        if (i == 1) far = child.realm;
        if (row && door_given[i].taken) {
            snprintf(text, sizeof(text), "window.name='%s';", door_given[i].taken);
            door_run(child.realm, text, "frames door names given: a child names itself");
        }
    }
    DoorReader r = {.page = &page, .refuse = true};
    if (hooked)
        door_check(os64_dom_frames_wanted(page.cluster, door_reader_wanted, &r, &out) == OS64_JS_OK,
            "frames door names given: the hook");
    for (size_t i = 0; i < DOOR_GIVEN; i++) {
        const char *n = door_given[i].asked;
        char name[256];
        snprintf(name, sizeof(name), "frames door names given%s: %s", hooked ? ", a hook" : "", door_given[i].what);
        /* The own window: a miss is undefined. */
        snprintf(text, sizeof(text), "assert((window['%s']===window[%zu])===%s&&(frames['%s']===window[%zu])===%s);",
            n, i, door_given[i].found ? "true" : "false", n, i, door_given[i].found ? "true" : "false");
        door_run(page.realm, text, name);
        bool any = false;
        for (size_t k = 0; k < DOOR_GIVEN; k++) any |= door_given[k].found && !strcmp(door_given[k].asked, n);
        if (any)
            snprintf(text, sizeof(text), "const p=parent;assert((p['%s']===p[%zu])===%s&&(p.frames['%s']===p[%zu])===%s);"
                "assert(Reflect.has(p,'%s'));const d=Object.getOwnPropertyDescriptor(p,'%s');"
                "assert(d.value===p['%s']&&d.configurable&&!d.enumerable&&!d.writable&&!Reflect.ownKeys(p).includes('%s'));"
                "denied(()=>{p['%s']=1});denied(()=>delete p['%s']);",
                n, i, door_given[i].found ? "true" : "false", n, i, door_given[i].found ? "true" : "false", n, n, n, n, n, n);
        else
            snprintf(text, sizeof(text), "const p=parent;denied(()=>p['%s']);denied(()=>Reflect.has(p,'%s'));"
                "denied(()=>Object.getOwnPropertyDescriptor(p,'%s'));", n, n, n);
        door_run(asker, text, name);
        if (!any) {
            snprintf(text, sizeof(text), "assert(window['%s']===undefined&&!('%s' in window))", n, n);
            door_run(page.realm, text, name);
        }
    }
    door_run(page.realm, "assert(typeof alert==='function'&&top===window&&window.length===14);",
        "frames door names given: a Window's own names come before a child's");
    door_run(asker, "assert(parent.alert===parent[11]&&parent.top===parent&&parent.length===14);denied(()=>parent.pic);",
        "frames door names given: another origin is given a child called alert, its members before a child called top, no id");
    /* The attribute changed: the frame is called what it was, which is no
     * longer what the attribute reads. */
    door_run(page.realm, "const k=document.getElementById('k1');k.setAttribute('name','elsewhere');"
        "assert(window.far===undefined&&window.elsewhere===undefined);k.removeAttribute('name');assert(window.far===undefined)",
        "frames door names given: the attribute changed or taken away under a cross-origin child");
    door_run(asker, "denied(()=>parent.far);denied(()=>parent.elsewhere)",
        "frames door names given: and asked from another origin");
    door_run(page.realm, "document.getElementById('k1').setAttribute('name','far');assert(window.far===window[1]);"
        "const k=document.getElementById('k0');k.setAttribute('name','elsewhere');"
        "assert(window.near===window[0]&&window.elsewhere===undefined)",
        "frames door names given: the attribute put back; a same-origin child is given by the name it is called");
    door_run(far, "window.name='hers'", "frames door names given: a cross-origin child takes an element's name");
    door_run(page.realm, "assert(window.hers===document.querySelector('[name=hers]')&&window.far===undefined)",
        "frames door names given: and the name goes on giving the element");
    door_run(asker, "denied(()=>parent.hers)", "frames door names given: which another origin is not given");
    door_run(page.realm, "const k=document.getElementById('k1');k.setAttribute('name','hers');assert(window.hers===window[1]);"
        "k.setAttribute('name','far');assert(window.hers===document.querySelector('[name=hers]'))",
        "frames door names given: unless the page writes that name on its iframe");
    door_run(far, "window.name='far'", "frames door names given: the child takes its attribute's name back");
    door_run(asker, "assert(parent.far===parent[1])", "frames door names given: and is given by it again");
    door_check(r.calls == 0, "frames door names given: every frame had its context");
    door_close(&page);
    door_check(settled(), "frames door names given: teardown returns every allocation");
}

/* A REMOVED FRAME'S WINDOW GIVES NO CHILD, by name or by index, to a page it
 * is another origin to: its children's contexts stand until the host
 * discards it, and go unseen until then. */
static void door_reader_given_removed_case(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open_showing(&page, true, true, "<!doctype html><html><head><title>holder</title></head><body>"
        "<iframe id=outer name=outer></iframe></body></html>") && door_root(&page), "frames door removed names: parent");
    os64_html_document_t *inside = NULL;
    os64_dom_child_t outer = door_child_showing(&page, &page.b, "https://b.test/outer",
        "<!doctype html><html><head><title>outer</title></head><body><iframe id=inner name=inner></iframe></body></html>", &inside);
    os64_dom_context_t *context = os64_dom_context_create(page.cluster, page.context, outer.binding,
        door_find(page.document->document, "outer"), "outer", &out).context;
    os64_dom_child_t inner = door_child(&page, &page.b, "https://b.test/inner");
    door_check(context && os64_dom_context_create(page.cluster, context, inner.binding,
        door_find(inside->document, "inner"), "inner", &out).context, "frames door removed names: a frame in a frame");
    DoorReader r = {.page = &page, .refuse = true};
    door_check(os64_dom_frames_wanted(page.cluster, door_reader_wanted, &r, &out) == OS64_JS_OK,
        "frames door removed names: the hook, which hears of the removal");
    door_run(page.realm, "const f=document.getElementById('outer'),w=f.contentWindow;"
        "assert(w.inner!==undefined&&w.inner===w[0]&&'inner' in w,'given while the frame stands');f.remove();"
        "denied(()=>w[0]);denied(()=>w.inner);denied(()=>'inner' in w);denied(()=>Object.getOwnPropertyDescriptor(w,'inner'));",
        "frames door removed names: none once the frame is removed");
    door_close(&page);
    door_check(settled(), "frames door removed names: teardown returns every allocation");
}

static const char door_reader_html[] =
    "<!doctype html><html><head><title>readers</title></head><body>"
    "<iframe id=one name=first></iframe><iframe id=two name=second></iframe><div id=host></div></body></html>";

static void door_reader_removal_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open_showing(&page, true, true, door_reader_html) && door_root(&page),
        "frames door readers: parent");
    DoorReader r = {.page = &page};
    door_check(os64_dom_frames_wanted(page.cluster, door_reader_wanted, &r, &out) == OS64_JS_OK,
        "frames door readers: the hook");
    door_run(page.realm,
        "const list=document.querySelectorAll('iframe');"
        "const w1=frames[1];assert(w1===list[1].contentWindow&&w1.name==='second','the second first');"
        "const w0=window[0];assert(w0===list[0].contentWindow&&w0!==w1&&w0.name==='first','then the first');"
        "assert(frames[2]===undefined&&!(2 in frames),'nothing past the end');",
        "frames door readers: an index is tree order, whatever order the frames are made in");
    door_check(r.calls == 2 && r.made == 2, "frames door readers: an own-realm index asks the hook");
    door_run(page.realm,
        "const ifr=document.getElementById('one'),w=frames[0];ifr.remove();"
        "assert(frames.length===1,'counted no more');"
        "assert(w.closed===true&&w.parent===null&&w.top===null&&w.length===0,'closed at once');"
        "assert(ifr.contentWindow===null&&ifr.contentDocument===null,'the element holds no window');"
        "assert(frames[0]===document.getElementById('two').contentWindow&&window.first===undefined,'the rest move up');",
        "frames door readers: a removal is seen at once");
    door_check(r.calls == 2, "frames door readers: a removed iframe asks nothing");
    door_run(page.realm,
        "const ifr=document.getElementById('two'),w=ifr.contentWindow;"
        "ifr.remove();document.body.append(ifr);"
        "const n=ifr.contentWindow;"
        "assert(n!==null&&n!==w&&w.closed===true&&n.closed===false,'a new window; the old one stays closed');"
        "assert(frames.length===1&&frames[0]===n&&window.second===n,'the new one is counted and named');",
        "frames door readers: removed and put back in one task is a new frame");
    door_check(r.calls == 3 && r.made == 3, "frames door readers: the iframe put back asked again");
    door_run(page.realm,
        "const s=document.getElementById('host').attachShadow({mode:'open'});"
        "const f=document.createElement('iframe');f.name='shadowed';s.append(f);"
        "assert(frames.length===1,'not counted');"
        "const w=f.contentWindow;assert(w!==null&&w.parent===window,'a window through contentWindow');"
        "assert(frames.length===1&&frames[0]!==w&&frames[1]===undefined,'not at an index');"
        "assert(!('shadowed' in window)&&window.shadowed===undefined,'not named');",
        "frames door readers: an iframe in a shadow tree is not one of the window's frames");
    door_check(r.calls == 4 && r.made == 4, "frames door readers: the shadow tree's iframe was made on its touch");
    door_close(&page);
    door_check(settled(), "frames door readers: teardown returns every allocation");
}

/* FRAMES INSIDE A REMOVED FRAME are gone with it, as HTML destroys a removed
 * navigable's children: the outer frame's document holds two iframes, the
 * hook makes the first, and the outer iframe is removed. */
typedef struct {
    DoorPage *page;
    unsigned calls;
    os64_dom_t *outer;
    os64_dom_context_t *outer_context;
} DoorNested;

static const char door_nested_child_html[] =
    "<!doctype html><html><head><title>outer</title></head><body>"
    "<iframe id=inner name=inner></iframe><iframe id=spare name=spare></iframe></body></html>";

static void door_nested_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    DoorNested *n = opaque;
    n->calls++;
    os64_js_outcome_t out;
    if (holder == n->page->binding) {
        os64_dom_child_t child = door_child_showing(n->page, &n->page->a, "https://a.test/outer",
            door_nested_child_html, NULL);
        if (child.state != OS64_DOM_CHILD_ACTIVE) return;
        os64_dom_context_t *made = os64_dom_context_create(n->page->cluster, n->page->context, child.binding,
            element, "outer", &out).context;
        if (made) { n->outer = child.binding; n->outer_context = made; }
    } else if (holder == n->outer) {
        os64_dom_child_t child = door_child(n->page, &n->page->a, "https://a.test/inner");
        if (child.state == OS64_DOM_CHILD_ACTIVE)
            os64_dom_context_create(n->page->cluster, n->outer_context, child.binding, element, "inner", &out);
    }
}

static const char door_nested_html[] =
    "<!doctype html><html><head><title>nested</title></head><body>"
    "<div id=box><iframe id=outer name=outer></iframe></div><ul id=list></ul></body></html>";

static void door_reader_nested_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open_showing(&page, true, true, door_nested_html) && door_root(&page),
        "frames door readers, nested: parent");
    DoorNested n = {.page = &page};
    door_check(os64_dom_frames_wanted(page.cluster, door_nested_wanted, &n, &out) == OS64_JS_OK,
        "frames door readers, nested: the hook");
    door_run(page.realm,
        "const outer=document.getElementById('outer'),wa=outer.contentWindow;globalThis.outer=outer;"
        "globalThis.inner=wa.document.getElementById('inner');globalThis.spare=wa.document.getElementById('spare');"
        "const wb=inner.contentWindow;globalThis.wa=wa;globalThis.wb=wb;"
        "assert(wa!==null&&wb!==null&&wb.parent===wa&&wb.top===window&&wa.length===2,'a frame in a frame');",
        "frames door readers, nested: the outer frame and its first inner frame are made");
    door_check(n.calls == 2, "frames door readers, nested: one ask each");
    os64_dom_context_t *inner_context = os64_dom_context_child(n.outer_context, 0);
    uint64_t removed = os64_dom_cluster_frames_removed(page.cluster);
    door_check(inner_context && !os64_dom_context_removed(n.outer_context) && !os64_dom_context_removed(inner_context) &&
        !os64_dom_context_removed(NULL) && os64_dom_cluster_frames_removed(NULL) == 0,
        "frames door readers, nested: no context reads removed before a removal");
    door_run(page.realm,
        "const list=document.getElementById('list');"
        "list.innerHTML='<li>a</li><li>b</li>'+'<li>c</li>'.repeat(50);list.textContent='';"
        "const d=document.createElement('div');d.innerHTML='<p><b>x</b></p>';d.firstChild.remove();"
        "assert(!wa.closed&&!wb.closed&&frames.length===1&&frames[0]===wa,'removals elsewhere leave the frames');",
        "frames door readers, nested: a drained fragment, an emptied list and a detached removal mark nothing");
    door_check(os64_dom_cluster_frames_removed(page.cluster) == removed,
        "frames door readers, nested: removals elsewhere leave the count");
    door_run(page.realm,
        "document.getElementById('box').remove();"
        "assert(wa.closed===true&&wb.closed===true,'both windows close');"
        "assert(wb.parent===null&&wb.top===null&&wb.length===0,'the inner window has no parent, top or frames');"
        "assert(inner.contentWindow===null&&inner.contentDocument===null,'the inner iframe holds no window');"
        "assert(spare.contentWindow===null,'an untouched iframe in the removed frame is offered to nobody');"
        "assert(frames.length===0,'counted no more');",
        "frames door readers, nested: removing the outer iframe removes the frames in it");
    door_check(n.calls == 2, "frames door readers, nested: no iframe in the removed frame asked the hook");
    uint64_t outer_generation = os64_dom_context_generation(n.outer_context),
             inner_generation = os64_dom_context_generation(inner_context);
    door_check(os64_dom_cluster_frames_removed(page.cluster) == removed + 2 &&
        os64_dom_context_removed(n.outer_context) && os64_dom_context_removed(inner_context),
        "frames door readers, nested: the removal marks both contexts and counts each");
    door_check(os64_dom_context_active(n.outer_context, outer_generation) == n.outer &&
        os64_dom_context_active(inner_context, inner_generation) != NULL,
        "frames door readers, nested: a removed context still answers active until its discard");
    door_check(os64_dom_context_discard(inner_context, inner_generation, true, &out) == OS64_JS_OK &&
        os64_dom_context_discard(n.outer_context, outer_generation, true, &out) == OS64_JS_OK &&
        os64_dom_context_removed(n.outer_context) && os64_dom_context_removed(inner_context) &&
        !os64_dom_context_active(n.outer_context, outer_generation),
        "frames door readers, nested: the host's discard; a discarded context still reads removed");
    door_run(page.realm,
        "const box=document.createElement('div');document.body.append(box);"
        "box.append(outer);"
        "const na=outer.contentWindow;"
        "assert(na!==null&&na!==wa&&wa.closed&&wb.closed&&frames[0]===na,'a new outer frame; the old inner stays closed');",
        "frames door readers, nested: the outer iframe put back is a new frame");
    door_check(n.calls == 3, "frames door readers, nested: the outer iframe put back asked again");
    door_check(os64_dom_cluster_frames_removed(page.cluster) == removed + 2,
        "frames door readers, nested: a discard and a new frame leave the count");
    door_close(&page);
    door_check(settled(), "frames door readers, nested: teardown returns every allocation");
}

/* A FRAME WHOSE IFRAME MOVES is removed, as HTML runs an iframe's removing
 * steps at every move: one case per verb shape whose records libhtml tells
 * after all of its changes, with the iframe deep in what moves. A replace
 * that takes out the iframe's ancestor tells the iframe's removal with its
 * old parent already detached, which is what the watch must not pass over.
 * Each verb with a live frame (the old window closes, the iframe offers a
 * new frame) and with a refused one (the refusal is cleared, so the iframe
 * is offered to the hook again). */
static const char door_move_html[] =
    "<!doctype html><html><head><title>moves</title></head><body><div id=stage></div></body></html>";

static const char door_move_script[] =
    "globalThis.build=function(){const stage=document.getElementById('stage');stage.textContent='';"
    "const wrap=document.createElement('div'),p=document.createElement('p'),f=document.createElement('iframe'),"
    "sib=document.createElement('div');p.append(f);wrap.append(p);stage.append(wrap,sib);"
    "return {stage,wrap,p,f,sib};};"
    "globalThis.verbs={"
    "replaceChild:t=>t.stage.replaceChild(t.f,t.wrap),"
    "replaceWith:t=>t.wrap.replaceWith(t.f),"
    "replaceChildren:t=>t.stage.replaceChildren(t.f),"
    "append:t=>t.sib.append(t.f),"
    "insertBefore:t=>t.stage.insertBefore(t.f,t.wrap),"
    "replaceSelf:t=>t.p.replaceChild(t.f,t.f),"
    "ancestorMoved:t=>t.sib.append(t.wrap)};";

static void door_reader_move_cases(door_settled_fn settled)
{
    static const char *const verbs[] = {"replaceChild", "replaceWith", "replaceChildren", "append",
                                        "insertBefore", "replaceSelf", "ancestorMoved"};
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open_showing(&page, true, true, door_move_html) && door_root(&page),
        "frames door readers, moves: parent");
    DoorReader r = {.page = &page};
    door_check(os64_dom_frames_wanted(page.cluster, door_reader_wanted, &r, &out) == OS64_JS_OK,
        "frames door readers, moves: the hook");
    door_run(page.realm, door_move_script, "frames door readers, moves: the verbs");
    char script[768], name[128];
    for (size_t i = 0; i < sizeof(verbs) / sizeof(verbs[0]); ++i) {
        unsigned calls = r.calls;
        snprintf(script, sizeof(script),
            "const t=build(),w=t.f.contentWindow;assert(w!==null,'made');verbs.%s(t);"
            "assert(t.f.isConnected,'the iframe is still in the document');"
            "assert(w.closed===true,'the old window closes');"
            "const n=t.f.contentWindow;assert(n!==null&&n!==w&&!n.closed&&frames[0]===n,'a new frame');",
            verbs[i]);
        snprintf(name, sizeof(name), "frames door readers, moves: %s with a live frame", verbs[i]);
        door_run(page.realm, script, name);
        snprintf(name, sizeof(name), "frames door readers, moves: %s asks once to make, once after", verbs[i]);
        door_check(r.calls == calls + 2, name);

        r.refuse = true;
        snprintf(script, sizeof(script),
            "globalThis.t=build();assert(t.f.contentWindow===null&&t.f.contentWindow===null,'refused');");
        snprintf(name, sizeof(name), "frames door readers, moves: %s, the frame refused", verbs[i]);
        door_run(page.realm, script, name);
        snprintf(script, sizeof(script), "verbs.%s(t);", verbs[i]);
        door_run(page.realm, script, name);
        r.refuse = false;
        door_run(page.realm, "const n=t.f.contentWindow;assert(n!==null&&!n.closed,'offered again and made');",
            name);
        snprintf(name, sizeof(name), "frames door readers, moves: %s clears the refusal", verbs[i]);
        door_check(r.calls == calls + 4, name);
    }
    door_close(&page);
    door_check(settled(), "frames door readers, moves: teardown returns every allocation");
}

/* ENUMERATING THE WINDOW'S KEYS. The listing asks nothing, but `for (k in
 * window)` reads each listed key's descriptor back for its enumerable bit
 * (the engine's JS_GPN_ENUM_ONLY), and that read asks the hook for each
 * untouched frame, as a value read does. Pinned here as it stands; DEBTS
 * books it with its cure. */
static const char door_enum_html[] =
    "<!doctype html><html><head><title>keys</title></head><body>"
    "<iframe name=a></iframe><iframe name=b></iframe><iframe name=c></iframe></body></html>";

static void door_reader_enum_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open_showing(&page, true, true, door_enum_html) && door_root(&page),
        "frames door readers, keys: parent");
    DoorReader r = {.page = &page};
    door_check(os64_dom_frames_wanted(page.cluster, door_reader_wanted, &r, &out) == OS64_JS_OK,
        "frames door readers, keys: the hook");
    door_run(page.realm,
        "const keys=Reflect.ownKeys(window);assert(keys[0]==='0'&&keys[2]==='2'&&!keys.includes('3'),'three indices');",
        "frames door readers, keys: the listing alone");
    door_check(r.calls == 0, "frames door readers, keys: listing the keys asks nothing");
    door_run(page.realm,
        "const seen=[];for(const k in window)if(/^[0-9]+$/.test(k))seen.push(k);"
        "assert(seen.join()==='0,1,2','the indices enumerate');",
        "frames door readers, keys: for-in over the window");
    door_check(r.calls == 3 && r.made == 3,
        "frames door readers, keys: for-in's enumerability read asks the hook for each untouched frame (DEBTS)");
    door_close(&page);
    door_check(settled(), "frames door readers, keys: teardown returns every allocation");
}

/* The cluster's cap: the 65th touched frame holds no window, and reading it
 * again does not ask again. */
static void door_reader_cap_cases(door_settled_fn settled)
{
    static const char head[] = "<!doctype html><html><head><title>cap</title></head><body>";
    static const char frame[] = "<iframe></iframe>";
    char html[sizeof(head) + 66 * (sizeof(frame) - 1) + 32];
    size_t at = (size_t)snprintf(html, sizeof(html), "%s", head);
    for (unsigned i = 0; i < 66; ++i) at += (size_t)snprintf(html + at, sizeof(html) - at, "%s", frame);
    snprintf(html + at, sizeof(html) - at, "</body></html>");
    DoorPage page;
    os64_js_outcome_t out;
    door_memory_scale = 8;
    bool opened = door_open_showing(&page, true, true, html) && door_root(&page);
    door_memory_scale = 1;
    door_check(opened, "frames door readers, cap: parent");
    DoorReader r = {.page = &page};
    door_check(os64_dom_frames_wanted(page.cluster, door_reader_wanted, &r, &out) == OS64_JS_OK,
        "frames door readers, cap: the hook");
    door_run(page.realm,
        "const list=document.querySelectorAll('iframe');let made=0;"
        "for(const f of list)if(f.contentWindow)made++;"
        "assert(frames.length===66&&made===64,'64 children and the root fill the cluster: '+made);"
        "assert(list[64].contentWindow===null&&frames[64]===undefined,'the 65th has none');",
        "frames door readers, cap: frames past the cluster's cap hold no window");
    door_check(r.calls == 66 && r.made == 64, "frames door readers, cap: each refused frame was asked once");
    door_run(page.realm,
        "const list=document.querySelectorAll('iframe');"
        "assert(list[64].contentWindow===null&&list[65].contentDocument===null&&frames[65]===undefined,'still none');",
        "frames door readers, cap: reading a refused frame again");
    door_check(r.calls == 66, "frames door readers, cap: a refused frame is not asked for again");
    door_close(&page);
    door_check(settled(), "frames door readers, cap: teardown returns every allocation");
}

/* A FRAME'S OBSERVERS (IFRAME.md, F9f-2a): each binding's measurement for
 * its own document. Every target is a 10 by 10 box at the document's
 * origin, unclipped; RO sizes are `width` by 5 for a target in the document's
 * own tree, and no box for one elsewhere. The parent's view is 100 by
 * 50, the child's 200 by 100; a child that gives the implicit root gives
 * the window as 300 by 200 with the frame at (100, 50). */
typedef struct {
    os64_html_document_t *document;
    unsigned io_calls, ro_calls, implicit, explicit_null, refuse;
    bool give_root, foreign;
    double width, view_w, view_h;
    double left; /* the target's left edge */
} DoorMeasure;

static bool door_io(void *opaque, os64_dom_intersection_t *items, size_t count, os64_dom_geometry_stats_t *cost)
{
    (void)cost;
    DoorMeasure *m = opaque;
    m->io_calls++;
    if (m->refuse) {
        m->refuse--;
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        os64_dom_intersection_t *a = &items[i];
        door_check(os64_html_node_owner(a->target) == m->document, "frames door observers: a pair goes to its target's document");
        if (a->implicit) m->implicit++;
        else if (a->root == NULL) m->explicit_null++;
        a->boxed = a->contained = true;
        a->rect[0] = m->left;
        a->rect[1] = 0;
        a->rect[2] = m->left + 10;
        a->rect[3] = 10;
        a->clip[0] = a->clip[1] = -OS64_DOM_UNCLIPPED;
        a->clip[2] = a->clip[3] = OS64_DOM_UNCLIPPED;
        /* The window is given to every pair, a document root's too: the
         * binding reads it for an implicit root alone. */
        if (m->give_root) {
            a->root_given = true;
            a->root_foreign = m->foreign;
            double window[4] = {-100, -50, 200, 150}, own[4] = {0, 0, 300, 200};
            memcpy(a->root_rect, window, sizeof(window));
            memcpy(a->root_bounds, own, sizeof(own));
        }
    }
    return true;
}

static bool door_ro(void *opaque, os64_dom_resize_t *items, size_t count, os64_dom_geometry_stats_t *cost)
{
    (void)cost;
    DoorMeasure *m = opaque;
    m->ro_calls++;
    if (m->refuse) {
        m->refuse--;
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        const os64_html_node_t *root = items[i].target;
        while (root->parent != NULL) root = root->parent;
        items[i].boxed = root == m->document->document;
        if (!items[i].boxed) continue;
        items[i].content[0] = items[i].border[0] = items[i].device[0] = m->width;
        items[i].content[1] = items[i].border[1] = items[i].device[1] = 5;
    }
    return true;
}

static void door_view(void *opaque, os64_dom_view_t *out)
{
    DoorMeasure *m = opaque;
    *out = (os64_dom_view_t){.width = (int32_t)m->view_w, .height = (int32_t)m->view_h};
}

static bool door_io_step(DoorPage *page)
{
    os64_js_outcome_t out;
    bool due = os64_dom_intersections_update(page->binding);
    return due && os64_dom_intersections_fire(page->binding, &out) && out.status == OS64_JS_OK;
}

static bool door_ro_step(DoorPage *page)
{
    os64_js_outcome_t out;
    return os64_dom_resizes_step(page->binding, &out) && out.status == OS64_JS_OK;
}

static void door_observer_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door observers: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_html_document_t *inner = NULL;
    os64_dom_child_t first = door_child_showing(&page, &page.a, "https://a.test/first", door_child_html, &inner);
    door_check(os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context != NULL,
        "frames door observers: a child in its frame");
    DoorMeasure top = {.document = page.document, .width = 7, .view_w = 100, .view_h = 50};
    DoorMeasure child = {.document = inner, .width = 9, .view_w = 200, .view_h = 100};
    DoorMeasure *measures[2] = {&top, &child};
    os64_dom_t *bindings[2] = {page.binding, first.binding};
    for (int i = 0; i < 2; i++) {
        os64_dom_set_intersections(bindings[i], door_io, measures[i]);
        os64_dom_set_resizes(bindings[i], door_ro, measures[i]);
        os64_dom_view_provider_t view = {.read = door_view, .opaque = measures[i]};
        os64_dom_set_view(bindings[i], &view);
    }
    door_run(page.realm,
        "globalThis.D=document.getElementById('one').contentDocument;globalThis.T=D.getElementById('inside');"
        "globalThis.own=document.getElementById('plain');globalThis.rows=[];"
        "globalThis.row=e=>rows.push([e.target.id,e.isIntersecting,e.rootBounds?[e.rootBounds.left,e.rootBounds.top,"
        "e.rootBounds.width,e.rootBounds.height].join(','):'null'].join(':'));"
        "globalThis.io=new IntersectionObserver(es=>es.forEach(row));io.observe(own);io.observe(T);",
        "frames door observers: the parent observes its own element and the frame's");
    door_check(os64_dom_frames_observing(page.binding) == 0,
        "frames door observers: the top document's observers count nothing for the frames, its target in a frame too");

    /* The implicit root's pair goes to the target's document. */
    door_check(door_io_step(&page) && top.implicit == 1 && child.implicit == 1 && top.io_calls == 1 &&
        child.io_calls == 1, "frames door observers: an implicit-root pair is asked of its target's document");
    door_run(page.realm, "assert(rows.join()==='plain:true:0,0,100,50,inside:true:0,0,200,100',rows.join());rows=[];",
        "frames door observers: with no root given, each document's own viewport (the top's numbers unchanged)");

    /* A given implicit root: the window, met in the frame's coordinates
     * and reported in its own; rootMargin grows both. */
    child.give_root = true;
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row));io.observe(T);",
        "frames door observers: a fresh observer on the frame's element");
    door_check(door_io_step(&page), "frames door observers: the given root steps");
    door_run(page.realm, "assert(rows.join()==='inside:true:0,0,300,200',rows.join());rows=[];",
        "frames door observers: rootBounds is the window in its own coordinates");
    child.left = 210;
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row),{rootMargin:'50px'});"
        "io.observe(T);", "frames door observers: a margin reaching a target beside the window");
    door_check(door_io_step(&page), "frames door observers: the margin's step");
    door_run(page.realm, "assert(rows.join()==='inside:true:-50,-50,400,300',rows.join());rows=[];",
        "frames door observers: rootMargin grows the given root, and rootBounds with it");
    child.foreign = true;
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row),{rootMargin:'50px'});"
        "io.observe(T);", "frames door observers: the same margin, the target foreign to the top document");
    door_check(door_io_step(&page), "frames door observers: the foreign step");
    door_run(page.realm, "assert(rows.join()==='inside:false:null',rows.join());rows=[];",
        "frames door observers: a foreign target's rootBounds is null and rootMargin is not applied");
    child.foreign = false;
    child.left = 0;
    unsigned explicit_null = child.explicit_null;
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row),{root:D});io.observe(T);",
        "frames door observers: the frame's document as the root");
    door_check(door_io_step(&page) && child.explicit_null == explicit_null + 1,
        "frames door observers: a document root is asked as no implicit root");
    door_run(page.realm, "assert(rows.join()==='inside:true:0,0,200,100',rows.join());rows=[];",
        "frames door observers: a document root's rectangle is its own viewport, the given root unread");

    /* ONE REFUSING FRAME: the whole update waits for two, then the rest
     * are observed and its pairs stay owed until it answers. */
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row));io.observe(own);"
        "io.observe(T);", "frames door observers: a fresh observer on both");
    child.refuse = 10;
    bool held = true;
    for (int i = 0; i < 2; i++)
        held = held && !os64_dom_intersections_update(page.binding) && os64_dom_intersections_owed(page.binding);
    door_check(held, "frames door observers: a frame's refusal holds the update twice");
    door_check(door_io_step(&page) && os64_dom_intersections_owed(page.binding),
        "frames door observers: the third update observes the rest and stays owed");
    door_run(page.realm, "assert(rows.join()==='plain:true:0,0,100,50',rows.join());rows=[];",
        "frames door observers: the top's own target reports while its frame refuses");
    bool quiet = true;
    for (int i = 0; i < 20 && child.refuse > 0; i++)
        quiet = quiet && !os64_dom_intersections_update(page.binding) && os64_dom_intersections_owed(page.binding);
    door_check(quiet && child.refuse == 0, "frames door observers: ten refusals in a row, the pairs still owed");
    door_check(door_io_step(&page) && !os64_dom_intersections_owed(page.binding),
        "frames door observers: the frame answers and owes nothing more");
    door_run(page.realm, "assert(rows.join()==='inside:true:0,0,300,200',rows.join());rows=[];",
        "frames door observers: the passed-over target reports when its frame answers");
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row));io.observe(own);"
        "io.observe(T);", "frames door observers: a fresh observer again");
    child.refuse = 1;
    door_check(!os64_dom_intersections_update(page.binding) && door_io_step(&page),
        "frames door observers: once answered, a single refusal holds the whole update again");
    door_run(page.realm, "assert(rows.join()==='plain:true:0,0,100,50,inside:true:0,0,300,200',rows.join());rows=[];",
        "frames door observers: and the next reports both");
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row));io.observe(own);"
        "io.observe(T);", "frames door observers: a fresh observer, the top refusing");
    top.refuse = 5;
    held = true;
    for (int i = 0; i < 5; i++) held = held && !os64_dom_intersections_update(page.binding);
    door_check(held && door_io_step(&page), "frames door observers: the binding's own refusal holds every update");
    door_run(page.realm, "assert(rows.join()==='plain:true:0,0,100,50,inside:true:0,0,300,200',rows.join());rows=[];",
        "frames door observers: both report once the top answers");
    /* Both observed, both moved out: the passed-over pair is owed by the
     * update's undone work alone. */
    top.left = 200;
    child.left = 210;
    child.refuse = 10;
    held = true;
    for (int i = 0; i < 2; i++)
        held = held && !os64_dom_intersections_update(page.binding) && os64_dom_intersections_owed(page.binding);
    door_check(held && door_io_step(&page) && os64_dom_intersections_owed(page.binding),
        "frames door observers: an observed pair moved in a refusing frame stays owed");
    door_run(page.realm, "assert(rows.join()==='plain:false:0,0,100,50',rows.join());rows=[];",
        "frames door observers: the top's own change reports while its frame refuses");
    quiet = true;
    for (int i = 0; i < 20 && child.refuse > 0; i++)
        quiet = quiet && !os64_dom_intersections_update(page.binding) && os64_dom_intersections_owed(page.binding);
    door_check(quiet && door_io_step(&page), "frames door observers: the frame answers the moved pair");
    door_run(page.realm, "assert(rows.join()==='inside:false:0,0,300,200',rows.join());rows=[];",
        "frames door observers: the frame's change reported once it answers");
    top.left = child.left = 0;

    /* The same for resize observations. */
    door_run(page.realm,
        "globalThis.sizes=[];globalThis.ro=new ResizeObserver(es=>es.forEach(e=>sizes.push(e.target.id+':'+"
        "e.contentRect.width+'x'+e.contentRect.height)));ro.observe(own);ro.observe(T);",
        "frames door observers: the parent's ResizeObserver on both");
    child.refuse = 10;
    held = true;
    for (int i = 0; i < 2; i++)
        held = held && !os64_dom_resizes_step(page.binding, &out) && os64_dom_resizes_owed(page.binding);
    door_check(held, "frames door observers: a frame's refusal holds the resize step twice");
    door_check(door_ro_step(&page) && os64_dom_resizes_owed(page.binding),
        "frames door observers: the third step reports the rest and stays owed");
    door_run(page.realm, "assert(sizes.join()==='plain:7x5',sizes.join());sizes=[];",
        "frames door observers: the top's own target's size while its frame refuses");
    quiet = true;
    for (int i = 0; i < 20 && child.refuse > 0; i++)
        quiet = quiet && !os64_dom_resizes_step(page.binding, &out) && os64_dom_resizes_owed(page.binding);
    door_check(quiet && child.refuse == 0, "frames door observers: ten refused gathers, the target still owed");
    door_check(door_ro_step(&page) && !os64_dom_resizes_owed(page.binding),
        "frames door observers: the frame answers its target's size");
    door_run(page.realm, "assert(sizes.join()==='inside:9x5',sizes.join());sizes=[];",
        "frames door observers: the passed-over target's size");
    /* Both reported, both resized: the passed-over size is owed by the
     * step's undone work alone. */
    top.width = 8;
    child.width = 11;
    child.refuse = 10;
    held = true;
    for (int i = 0; i < 2; i++)
        held = held && !os64_dom_resizes_step(page.binding, &out) && os64_dom_resizes_owed(page.binding);
    door_check(held && door_ro_step(&page) && os64_dom_resizes_owed(page.binding),
        "frames door observers: a reported target resized in a refusing frame stays owed");
    door_run(page.realm, "assert(sizes.join()==='plain:8x5',sizes.join());sizes=[];",
        "frames door observers: the top's resize reports while its frame refuses");
    quiet = true;
    for (int i = 0; i < 20 && child.refuse > 0; i++)
        quiet = quiet && !os64_dom_resizes_step(page.binding, &out) && os64_dom_resizes_owed(page.binding);
    door_check(quiet && door_ro_step(&page), "frames door observers: the frame answers the new size");
    door_run(page.realm, "assert(sizes.join()==='inside:11x5',sizes.join());sizes=[];",
        "frames door observers: the frame's resize reported once it answers");
    top.width = 6;
    child.width = 12;
    top.refuse = 5;
    held = true;
    for (int i = 0; i < 5; i++) held = held && !os64_dom_resizes_step(page.binding, &out);
    door_check(held && door_ro_step(&page), "frames door observers: the binding's own refusal holds every resize step");
    door_run(page.realm, "assert(sizes.join()==='plain:6x5,inside:12x5',sizes.join());sizes=[];",
        "frames door observers: both sizes once the top answers");
    top.width = 7;
    child.width = 9;
    child.refuse = 1;
    door_check(!os64_dom_resizes_step(page.binding, &out) && door_ro_step(&page),
        "frames door observers: once answered, a single refusal holds the whole resize step again");
    door_run(page.realm, "assert(sizes.join()==='plain:7x5,inside:9x5',sizes.join());sizes=[];",
        "frames door observers: and the next reports both sizes");

    /* THE COUNT: a frame's own observers, and nothing else. */
    door_check(os64_dom_frames_observing(page.binding) == 0, "frames door observers: the count before the frame observes");
    door_run(first.realm, "globalThis.cio=new IntersectionObserver(()=>{});cio.observe(document.getElementById('inside'));",
        "frames door observers: the frame's IntersectionObserver");
    door_check(os64_dom_frames_observing(page.binding) == 1 && os64_dom_frames_observing(first.binding) == 1,
        "frames door observers: a frame's observation is counted, read from any member");
    door_run(first.realm, "globalThis.cro=new ResizeObserver(()=>{});cro.observe(document.body);",
        "frames door observers: the frame's ResizeObserver");
    door_check(os64_dom_frames_observing(page.binding) == 2, "frames door observers: both kinds are counted");
    door_run(first.realm, "cio.unobserve(document.getElementById('inside'));", "frames door observers: unobserve");
    door_check(os64_dom_frames_observing(page.binding) == 1, "frames door observers: unobserve counts down");
    door_run(first.realm, "cro.disconnect();", "frames door observers: disconnect");
    door_check(os64_dom_frames_observing(page.binding) == 0, "frames door observers: disconnect counts down");
    door_run(first.realm, "cio.observe(document.body);cro.observe(document.body);",
        "frames door observers: observing again");
    door_check(os64_dom_frames_observing(page.binding) == 2, "frames door observers: counted again");

    /* THE FRAME GOES (Firefox 161, captures/observer-frame-removed): the
     * parent's ResizeObserver reports once more at 0 by 0, and its
     * IntersectionObserver reports not intersecting. */
    door_run(page.realm, "io.disconnect();globalThis.io=new IntersectionObserver(es=>es.forEach(row));io.observe(T);"
        "ro.disconnect();ro.observe(T);", "frames door observers: the parent observes the frame's element alone");
    door_check(door_io_step(&page) && door_ro_step(&page), "frames door observers: the frame's element observed");
    door_run(page.realm, "assert(rows.join()==='inside:true:0,0,300,200'&&sizes.join()==='inside:9x5',rows.join()+sizes.join());"
        "rows=[];sizes=[];", "frames door observers: measured while the frame is there");
    door_check(os64_dom_depart(first.binding, &out) == OS64_JS_OK && os64_dom_depart_finish(first.binding, &out) == OS64_JS_OK,
        "frames door observers: the frame's document departs");
    door_check(os64_dom_frames_observing(page.binding) == 0, "frames door observers: a departed frame counts nothing");
    door_check(door_ro_step(&page) && !door_ro_step(&page), "frames door observers: one resize report after the frame goes");
    door_check(door_io_step(&page) && !door_io_step(&page), "frames door observers: one intersection report after the frame goes");
    door_run(page.realm, "assert(sizes.join()==='inside:0x0'&&rows.join()==='inside:false:0,0,0,0',sizes.join()+rows.join());",
        "frames door observers: 0 by 0, and not intersecting");
    door_close(&page);
    door_check(settled(), "frames door observers: teardown returns every allocation");
}

/* Two frames: whose refusals the patience counts (each member's own, and
 * never the binding's), a frame's final report when its document goes
 * (resize.c's gather and intersection.c's update keep the table), a target
 * adopted into a created document; then a frame with no observed target
 * going. */
static void door_observer_member_cases(door_settled_fn settled, door_cut_fn cut)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door members: parent");
    os64_html_document_t *inner_a = NULL, *inner_b = NULL;
    os64_dom_child_t a = door_child_showing(&page, &page.a, "https://a.test/first", door_child_html, &inner_a);
    os64_dom_child_t b = door_child_showing(&page, &page.a, "https://a.test/second", door_child_html, &inner_b);
    door_check(os64_dom_context_create(page.cluster, page.context, a.binding, door_find(page.document->document, "one"),
                   "first", &out).context != NULL &&
               os64_dom_context_create(page.cluster, page.context, b.binding, door_find(page.document->document, "two"),
                   "second", &out).context != NULL,
        "frames door members: a child in each frame");
    DoorMeasure top = {.document = page.document, .width = 7, .view_w = 100, .view_h = 50};
    DoorMeasure ma = {.document = inner_a, .width = 9, .view_w = 200, .view_h = 100};
    DoorMeasure mb = {.document = inner_b, .width = 11, .view_w = 200, .view_h = 100};
    DoorMeasure *measures[3] = {&top, &ma, &mb};
    os64_dom_t *bindings[3] = {page.binding, a.binding, b.binding};
    for (int i = 0; i < 3; i++) {
        os64_dom_set_intersections(bindings[i], door_io, measures[i]);
        os64_dom_set_resizes(bindings[i], door_ro, measures[i]);
        os64_dom_view_provider_t view = {.read = door_view, .opaque = measures[i]};
        os64_dom_set_view(bindings[i], &view);
    }
    door_run(page.realm,
        "globalThis.A=document.getElementById('one').contentDocument.getElementById('inside');"
        "globalThis.B=document.getElementById('two').contentDocument.getElementById('inside');"
        "globalThis.own=document.getElementById('plain');globalThis.rows=[];globalThis.sizes=[];"
        "globalThis.who=t=>t.ownerDocument===A.ownerDocument?'a':t.ownerDocument===B.ownerDocument?'b':t.id;"
        "globalThis.io=new IntersectionObserver(es=>es.forEach(e=>rows.push(who(e.target)+':'+e.isIntersecting)));"
        "globalThis.ro=new ResizeObserver(es=>es.forEach(e=>sizes.push(who(e.target)+':'+e.contentRect.width)));"
        "for(const t of [own,A,B]){io.observe(t);ro.observe(t)}"
        /* Watchers of B that, once armed, observe its document's body
         * from the callback delivering B's final report. */
        "globalThis.fin=[];globalThis.armed=false;globalThis.tag=t=>t===B?'B':'body';"
        "globalThis.io3=new IntersectionObserver(es=>es.forEach(e=>{fin.push('io:'+tag(e.target)+':'+e.isIntersecting);"
        "if(armed&&e.target===B)io3.observe(B.ownerDocument.body)}));"
        "globalThis.ro3=new ResizeObserver(es=>es.forEach(e=>{fin.push('ro:'+tag(e.target)+':'+e.contentRect.width);"
        "if(armed&&e.target===B)ro3.observe(B.ownerDocument.body)}));io3.observe(B);ro3.observe(B);",
        "frames door members: the parent observes its element and each frame's");
    door_check(door_io_step(&page) && door_ro_step(&page), "frames door members: the first steps");
    door_run(page.realm, "assert(rows.join()==='plain:true,a:true,b:true'&&sizes.join()==='plain:7,a:9,b:11',"
        "rows.join()+' '+sizes.join());rows=[];sizes=[];", "frames door members: all three measured");

    /* SCENARIO A: the binding's own document refuses twice, then a frame
     * refuses for the first time: the frame is waited for, as it would be
     * had the root never refused. */
    top.left = ma.left = mb.left = 500;
    top.width = ma.width = mb.width = 3;
    top.refuse = 2;
    bool held = !os64_dom_intersections_update(page.binding) && !os64_dom_intersections_update(page.binding);
    ma.refuse = 1;
    door_check(held && !os64_dom_intersections_update(page.binding),
        "frames door members: after the root's own refusals, a frame's first refusal holds the update");
    door_check(door_io_step(&page), "frames door members: and the next update observes all three");
    door_run(page.realm, "assert(rows.join()==='plain:false,a:false,b:false',rows.join());rows=[];",
        "frames door members: one measurement for every target");
    top.refuse = 2;
    held = !os64_dom_resizes_step(page.binding, &out) && !os64_dom_resizes_step(page.binding, &out);
    ma.refuse = 1;
    door_check(held && !os64_dom_resizes_step(page.binding, &out),
        "frames door members: after the root's own refusals, a frame's first refusal holds the resize step");
    door_check(door_ro_step(&page), "frames door members: and the next step reports all three");
    door_run(page.realm, "assert(sizes.join()==='plain:3,a:3,b:3',sizes.join());sizes=[];",
        "frames door members: every size from one gather");

    /* SCENARIO B: frame A refuses for good and is passed over; frame B's
     * first refusal is still waited for. */
    top.left = ma.left = mb.left = 0;
    top.width = ma.width = mb.width = 4;
    ma.refuse = 1000;
    held = !os64_dom_intersections_update(page.binding) && !os64_dom_intersections_update(page.binding);
    mb.refuse = 1;
    door_check(held && !os64_dom_intersections_update(page.binding),
        "frames door members: with one frame passed over, another's first refusal holds the update");
    door_check(door_io_step(&page) && os64_dom_intersections_owed(page.binding),
        "frames door members: then the rest are observed and the refusing frame's pair is owed");
    door_run(page.realm, "assert(rows.join()==='plain:true,b:true',rows.join());rows=[];",
        "frames door members: the root's and the answering frame's together");
    held = !os64_dom_resizes_step(page.binding, &out) && !os64_dom_resizes_step(page.binding, &out);
    mb.refuse = 1;
    door_check(held && !os64_dom_resizes_step(page.binding, &out),
        "frames door members: with one frame passed over, another's first refusal holds the resize step");
    door_check(door_ro_step(&page) && os64_dom_resizes_owed(page.binding),
        "frames door members: then the rest are reported and the refusing frame's target is owed");
    door_run(page.realm, "assert(sizes.join()==='plain:4,b:4',sizes.join());sizes=[];",
        "frames door members: the root's and the answering frame's sizes together");
    ma.refuse = 0;
    door_check(door_io_step(&page) && door_ro_step(&page) && !os64_dom_intersections_owed(page.binding) &&
        !os64_dom_resizes_owed(page.binding), "frames door members: the frame answers at last");
    door_run(page.realm, "assert(rows.join()==='a:true'&&sizes.join()==='a:4',rows.join()+' '+sizes.join());"
        "rows=[];sizes=[];", "frames door members: its pair and its size");

    /* THE FINAL REPORT, nothing else moving: frame B's document goes. */
    door_check(!os64_dom_intersections_owed(page.binding) && !os64_dom_resizes_owed(page.binding),
        "frames door members: nothing owed before the frame goes");
    door_run(page.realm, "fin=[];armed=true;", "frames door members: the watchers armed");
    door_check(os64_dom_depart(b.binding, &out) == OS64_JS_OK && os64_dom_depart_finish(b.binding, &out) == OS64_JS_OK,
        "frames door members: frame B's document departs");
    door_check(os64_dom_intersections_owed(page.binding) && os64_dom_resizes_owed(page.binding),
        "frames door members: its targets' final reports are owed, though nothing moved");
    door_check(door_io_step(&page) && door_ro_step(&page), "frames door members: one step each delivers them");
    /* The body, observed by the callbacks delivering B's finals: the
     * resize step passes it over for its depth (no deeper than B's), and
     * neither kind has reported it. Each is owed its own final. */
    door_check(os64_dom_intersections_owed(page.binding) && os64_dom_resizes_owed(page.binding),
        "frames door members: a target observed while the finals were delivered is owed its own");
    door_check(door_io_step(&page) && door_ro_step(&page), "frames door members: the next steps deliver it");
    door_run(page.realm, "assert(fin.join()==='io:B:false,ro:B:0,io:body:false,ro:body:0',fin.join());armed=false;",
        "frames door members: B's finals, then the body's, once each");
    door_check(!os64_dom_intersections_owed(page.binding) && !os64_dom_resizes_owed(page.binding) &&
        !os64_dom_intersections_update(page.binding) && !os64_dom_resizes_step(page.binding, &out),
        "frames door members: and nothing is owed or reported after");
    door_run(page.realm, "assert(rows.join()==='b:false'&&sizes.join()==='b:0',rows.join()+' '+sizes.join());"
        "rows=[];sizes=[];", "frames door members: not intersecting, and 0 by 0, once");

    /* OUT OF SERVICE, THEN GONE: frame A's realm is retired and its
     * departure waits; its target is left as it was until the finish. */
    door_check(os64_dom_depart(a.binding, &out) == OS64_JS_OK, "frames door members: frame A's document departs");
    /* A target in it observed for the first time now is owed nothing
     * either: it waits, as the one observed before does. */
    door_run(page.realm, "globalThis.late=[];globalThis.io2=new IntersectionObserver(es=>es.forEach(e=>late.push(e.isIntersecting)));"
        "io2.observe(A.ownerDocument.body);", "frames door members: a new target in the departing document");
    door_check(!os64_dom_intersections_owed(page.binding) && !os64_dom_resizes_owed(page.binding) &&
        !os64_dom_intersections_update(page.binding) && !os64_dom_resizes_step(page.binding, &out),
        "frames door members: out of service, its target owes and reports nothing");
    door_run(page.realm, "assert(rows.length===0&&sizes.length===0,rows.join()+' '+sizes.join());",
        "frames door members: its last state kept");
    /* Two more targets make each step's batch grow, the cut's
     * allocation: the first try fails, and the final reports wait. */
    door_run(page.realm, "for(const id of ['x','y']){const e=document.createElement('p');e.id=id;"
        "document.body.appendChild(e);io.observe(e);ro.observe(e)}", "frames door members: two targets more");
    door_check(os64_dom_depart_finish(a.binding, &out) == OS64_JS_OK, "frames door members: the departure finishes");
    door_check(os64_dom_intersections_owed(page.binding) && os64_dom_resizes_owed(page.binding),
        "frames door members: its final reports are owed");
    cut(1);
    bool starved = os64_dom_intersections_update(page.binding);
    cut(0);
    if (starved) (void)os64_dom_intersections_fire(page.binding, &out);
    cut(1);
    bool ran = os64_dom_resizes_step(page.binding, &out);
    cut(0);
    door_check(starved && !ran, "frames door members: the steps' batches are refused");
    door_run(page.realm, "assert(!rows.includes('a:false')&&!sizes.includes('a:0'),rows.join()+' '+sizes.join());",
        "frames door members: no final report from a step that failed");
    door_check(os64_dom_intersections_owed(page.binding) && os64_dom_resizes_owed(page.binding),
        "frames door members: still owed after the failed try");
    door_check(door_io_step(&page) && door_ro_step(&page), "frames door members: the retry");
    door_run(page.realm, "assert(rows.filter(r=>r[0]==='a').join()==='a:false'&&sizes.filter(s=>s[0]==='a').join()==='a:0',"
        "rows.join()+' '+sizes.join());rows=[];sizes=[];", "frames door members: the final reports, once, at the retry");
    door_check(!os64_dom_intersections_owed(page.binding) && !os64_dom_resizes_owed(page.binding),
        "frames door members: nothing owed after");

    /* A CREATED DOCUMENT is its creating member's (its nodes are in that
     * member's arena), so an observed element adopted into one is measured
     * by the member's provider, which finds no box: 0 by 0, once, as
     * outside a cluster (test_dom_resize.inc). */
    door_run(page.realm, "document.implementation.createHTMLDocument('').body.appendChild(own);",
        "frames door members: the parent's element adopted into a created document");
    door_check(door_ro_step(&page) && !door_ro_step(&page), "frames door members: one report for the adopted target");
    door_run(page.realm, "assert(sizes.join()==='plain:0',sizes.join());",
        "frames door members: 0 by 0, as with no cluster");
    door_close(&page);
    door_check(settled(), "frames door members: teardown returns every allocation");

    /* A FRAME WITH NO OBSERVED TARGET GOES: which intersection observers
     * watch a target in its document is not kept, so one update is owed,
     * finds nothing moved, reports nothing, and is owed no more; the resize
     * observer reads its targets' last reports and owes nothing. */
    door_check(door_open(&page, true, true) && door_root(&page), "frames door members: a second parent");
    a = door_child_showing(&page, &page.a, "https://a.test/first", door_child_html, &inner_a);
    door_check(os64_dom_context_create(page.cluster, page.context, a.binding, door_find(page.document->document, "one"),
                   "first", &out).context != NULL, "frames door members: its frame");
    top = (DoorMeasure){.document = page.document, .width = 7, .view_w = 100, .view_h = 50};
    os64_dom_set_intersections(page.binding, door_io, &top);
    os64_dom_set_resizes(page.binding, door_ro, &top);
    os64_dom_view_provider_t view = {.read = door_view, .opaque = &top};
    os64_dom_set_view(page.binding, &view);
    door_run(page.realm, "globalThis.rows=[];globalThis.sizes=[];const own=document.getElementById('plain');"
        "globalThis.io=new IntersectionObserver(es=>es.forEach(e=>rows.push(e.isIntersecting)));"
        "globalThis.ro=new ResizeObserver(es=>es.forEach(e=>sizes.push(e.contentRect.width)));io.observe(own);ro.observe(own);",
        "frames door members: the parent observes its own element alone");
    door_check(door_io_step(&page) && door_ro_step(&page), "frames door members: its first steps");
    door_check(os64_dom_depart(a.binding, &out) == OS64_JS_OK && os64_dom_depart_finish(a.binding, &out) == OS64_JS_OK,
        "frames door members: the frame's document departs");
    door_check(os64_dom_intersections_owed(page.binding) && !os64_dom_resizes_owed(page.binding),
        "frames door members: one intersection update is owed, and no resize step");
    door_check(!os64_dom_intersections_update(page.binding) && !os64_dom_resizes_step(page.binding, &out),
        "frames door members: and finds nothing moved");
    door_check(!os64_dom_intersections_owed(page.binding) && !os64_dom_resizes_owed(page.binding),
        "frames door members: and is owed no more");
    door_run(page.realm, "assert(rows.join()==='true'&&sizes.join()==='7',rows.join()+' '+sizes.join());",
        "frames door members: nothing reported but the first");
    door_close(&page);
    door_check(settled(), "frames door members: the second parent's teardown returns every allocation");
}

/* A FRAME'S FIRST DOCUMENT IN THE WINDOW IT WAS BORN WITH (dom/frames.h
 * § THE KEEP): an initial context's about:blank takes a same-origin
 * arrival into its own arena and keeps its window. The arrival is parsed
 * by the arena's own parser, made between the prepare and the commit. */
static const char door_blank_html[] = "<html><head></head><body></body></html>";
static const char door_arrived_html[] =
    "<!doctype html><html><head><title>arrived</title></head><body><p id=arrived>here</p></body></html>";

/* The about:blank a frame is born with, of origin a.test, with Range on so
 * that the Selection holds a range, its load done, in an initial context
 * under frame `frame` of the page. */
typedef struct {
    os64_dom_child_t child;
    os64_html_document_t *document;
    os64_dom_context_t *context;
} DoorBlank;

static DoorBlank door_blank(DoorPage *page, const char *frame)
{
    DoorBlank b = {0};
    DoorDocument d = door_parse(door_blank_html);
    b.document = d.document;
    os64_dom_options_t options = door_options("about:blank", page->modern);
    options.ranges = true;
    options.readiness = OS64_DOM_COMPLETE;
    os64_dom_installation_t installation = door_installation();
    os64_js_outcome_t out;
    b.child = os64_dom_create_child_with_origin(page->cluster, d.document, d.state, &options, &installation,
        &page->a, &out);
    door_unconsumed(&d, b.child.consumed);
    if (b.child.state == OS64_DOM_CHILD_ACTIVE)
        b.context = os64_dom_context_create_initial(page->cluster, page->context, b.child.binding,
            door_find(page->document->document, frame), frame, &out).context;
    return b;
}

static os64_html_parser_t *door_arrival_parser(os64_html_document_t *document)
{
    os64_html_options_t options = os64_html_options_default();
    options.charset = "utf-8";
    int64_t status = 0;
    return os64_html_parser_for_arrival(document, &options, &status);
}

static void door_arrival_feed(os64_html_parser_t *parser, const char *html)
{
    os64_html_parser_feed(parser, html, strlen(html));
    os64_html_parser_finish(parser);
}

/* The prepare asked while a script runs in the cluster: the frames hook,
 * called from the parent's script. */
typedef struct {
    DoorBlank *blank;
    os64_dom_keep_arrival_t *arrival;
    bool asked, busy;
} DoorKeepHook;

static void door_keep_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    (void)holder;
    (void)element;
    DoorKeepHook *h = opaque;
    os64_js_outcome_t out;
    h->asked = true;
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(h->blank->context, 1, h->blank->child.binding,
        h->arrival, &out);
    h->busy = !keep && out.status == OS64_JS_BUSY;
    os64_dom_context_keep_abandon(keep);
}

/* Who may keep, and each refusal of the prepare. */
static void door_keep_refusals(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep refusals: parent");
    door_check(!os64_dom_context_create_initial(page.cluster, NULL, page.binding, NULL, "", &out).context &&
        out.status == OS64_JS_BAD_ARGUMENT, "frames door keep refusals: a root is never initial");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep refusals: an initial context");
    way_origin_t opaque;
    door_check(os64_dom_cluster_opaque_origin(page.cluster, &opaque), "frames door keep refusals: an opaque origin");
    door_check(os64_dom_context_keeps(blank.context, 1, &page.a), "frames door keep refusals: same origin keeps");
    door_check(!os64_dom_context_keeps(blank.context, 1, &page.b) && !os64_dom_context_keeps(blank.context, 1, &opaque)
        && !os64_dom_context_keeps(blank.context, 2, &page.a) && !os64_dom_context_keeps(blank.context, 1, NULL),
        "frames door keep refusals: another origin, an opaque one, another generation and no origin do not");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_arrival_t other = {"https://b.test/first", NULL, &page.b, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_arrival_t nameless = {NULL, NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    bool refused = !os64_dom_context_keep_prepare(blank.context, 2, blank.child.binding, &arrival, &out) &&
        out.status == OS64_JS_BAD_ARGUMENT;
    refused = refused && !os64_dom_context_keep_prepare(blank.context, 1, page.binding, &arrival, &out) &&
        out.status == OS64_JS_BAD_ARGUMENT;
    refused = refused && !os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &other, &out) &&
        out.status == OS64_JS_BAD_ARGUMENT;
    refused = refused && !os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &nameless, &out) &&
        out.status == OS64_JS_BAD_ARGUMENT;
    refused = refused && !os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, NULL, &out) &&
        out.status == OS64_JS_BAD_ARGUMENT;
    door_check(refused, "frames door keep refusals: generation, binding, origin, address, record");

    /* Asked from inside a script (the frames hook): the cluster is busy. */
    DoorKeepHook hook = {.blank = &blank, .arrival = &arrival};
    door_check(os64_dom_frames_wanted(page.cluster, door_keep_wanted, &hook, &out) == OS64_JS_OK,
        "frames door keep refusals: the hook");
    door_run(page.realm, "document.getElementById('two').contentWindow;", "frames door keep refusals: a touch");
    door_check(hook.asked && hook.busy, "frames door keep refusals: busy while a script runs");
    door_check(os64_dom_frames_wanted(page.cluster, NULL, NULL, &out) == OS64_JS_OK,
        "frames door keep refusals: the hook cleared");

    /* An animation the window runs: not at rest. */
    door_run(blank.child.realm, "globalThis.a=document.body.animate([{opacity:0},{opacity:1}],1000);",
        "frames door keep refusals: an animation");
    door_check(!os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out) &&
        out.status == OS64_JS_BUSY, "frames door keep refusals: busy while the window animates");

    /* A context made by the plain create is not initial. */
    os64_dom_child_t plain = door_child_showing(&page, &page.a, "about:blank", door_blank_html, NULL);
    os64_dom_context_t *made = os64_dom_context_create(page.cluster, page.context, plain.binding,
        door_find(page.document->document, "two"), "two", &out).context;
    door_check(made && !os64_dom_context_keeps(made, 1, &page.a) &&
        !os64_dom_context_keep_prepare(made, 1, plain.binding, &arrival, &out) && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door keep refusals: a context the plain create made does not keep");

    /* A replace ends it, and a discard. */
    os64_dom_child_t next = door_child(&page, &page.a, "https://a.test/next");
    door_check(os64_dom_context_replace(blank.context, 1, next.binding, &out) == OS64_JS_OK &&
        !os64_dom_context_keeps(blank.context, 2, &page.a), "frames door keep refusals: a replace ends it");
    door_close(&page);
    door_check(settled(), "frames door keep refusals: teardown returns every allocation");

    /* Abandon, and a prepare under each allocation refused in turn. */
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep sweep: parent");
    blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep sweep: an initial context");
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    door_check(keep != NULL, "frames door keep sweep: a prepare");
    os64_dom_context_keep_abandon(keep);
    os64_dom_context_keep_abandon(NULL);
    door_check(os64_dom_context_keeps(blank.context, 1, &page.a), "frames door keep sweep: abandon changes nothing");
    door_close(&page);
    door_check(settled(), "frames door keep sweep: an abandoned keep returns every allocation");
}

/* The keep, and what the window answers after it. */
static void door_keep_cases(door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep: an initial context");
    os64_dom_t *window = blank.child.binding;
    os64_js_realm_t *realm = blank.child.realm;
    DoorNet net = {0};
    os64_dom_network_t network = {.start = door_net_start, .cancel = door_net_cancel, .opaque = &net};
    os64_dom_set_network(window, &network);
    static char heard[256];
    heard[0] = 0;
    door_census(window, heard);

    door_run(page.realm, "globalThis.kept=frames[0];globalThis.keptDoc=document.getElementById('one').contentDocument;",
        "frames door keep: the parent holds the frame's proxy and document");
    door_run(realm,
        "globalThis.w=window;globalThis.d1=document;globalThis.E=Element;globalThis.loc=location;"
        "globalThis.hist=history;globalThis.perf=performance;globalThis.nav=navigator;"
        "assert(document.readyState==='complete','the about:blank has loaded');"
        "globalThis.sel=getSelection();const p=document.createElement('p');p.id='old';p.textContent='old';"
        "document.body.appendChild(p);sel.selectAllChildren(p);assert(window.old===p,'named before');"
        "try{history.replaceState({a:1},'')}catch(e){}"
        "globalThis.s1=new CSSStyleSheet();globalThis.ran=[];"
        "setTimeout(()=>ran.push('timer'),0);"
        "addEventListener('message',e=>ran.push('message:'+e.data));postMessage('m','*');"
        "fetch('https://a.test/data').then(()=>ran.push('fetch-ok'),e=>ran.push('fetch:'+e.name));"
        "globalThis.x=new XMLHttpRequest();x.open('GET','https://a.test/x');"
        "for(const t of ['readystatechange','load','error','abort','loadend'])"
        "x.addEventListener(t,()=>ran.push('xhr-'+t+':'+x.readyState+':'+x.status));x.send();"
        "globalThis.y=new XMLHttpRequest();y.open('GET','https://a.test/y');"
        "for(const t of ['readystatechange','load','error','abort','loadend'])"
        "y.addEventListener(t,()=>ran.push('y-'+t+':'+y.readyState+':'+y.status));y.send();",
        "frames door keep: the about:blank takes objects, arms a timer and a message, and starts three requests");
    door_check(net.started == 3 && os64_dom_fetches_pending(window) == 3, "frames door keep: three requests out");
    /* The second XMLHttpRequest's head comes before the keep, so its body
     * is what the keep cuts. */
    os64_dom_response_t y_head = {.ok = true, .type = WAY_TYPE_BASIC, .status = 200, .status_text = "OK",
        .url = "https://a.test/y", .has_body = true};
    door_check(os64_dom_fetch_head(window, net.tokens[2], &y_head, &out) == OS64_JS_OK,
        "frames door keep: the second request's head");
    door_run(realm, "assert(ran.join()==='y-readystatechange:2:200',ran.join());ran.length=0;",
        "frames door keep: the second request has its head");
    door_heard_is(heard, "", "frames door keep: nothing heard before");

    os64_dom_keep_arrival_t arrival = {"https://a.test/first", "https://a.test/parent", &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    /* Every allocation the prepare makes, refused in turn: each refusal
     * leaves the window as it was. */
    os64_dom_keep_t *keep = NULL;
    bool swept = true;
    for (size_t at = 1; at < 64 && !keep; at++) {
        cut(at);
        keep = os64_dom_context_keep_prepare(blank.context, 1, window, &arrival, &out);
        bool met = cut_end();
        swept = swept && (keep ? !met : met && out.status == OS64_JS_ADMISSION_REFUSED);
    }
    door_check(swept && keep, "frames door keep: the prepare under each allocation refused, then whole");
    door_check(os64_dom_context_generation(blank.context) == 1 && os64_dom_context_keeps(blank.context, 1, &page.a),
        "frames door keep: the prepare changes nothing");
    door_run(realm, "assert(document===d1&&getSelection()===sel&&ran.length===0,'untouched');",
        "frames door keep: the window is untouched by the prepare");

    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    door_check(parser != NULL, "frames door keep: the arrival parser");
    door_check(os64_dom_context_keep_commit(keep, NULL, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door keep: a commit with no parser is refused and the record kept");
    /* The commit and its settle make nothing of the binding's: the census
     * needs its wrapper, so it is off for this, and on again after. */
    door_census(window, NULL);
    cut(1);
    os64_js_status_t committed = os64_dom_context_keep_commit(keep, parser, &out);
    bool allocated = cut_end();
    door_check(committed == OS64_JS_OK && !allocated, "frames door keep: the commit, allocating nothing");
    door_census(window, heard);
    door_check(os64_dom_context_generation(blank.context) == 2 && os64_dom_context_active(blank.context, 2) == window &&
        !os64_dom_context_keeps(blank.context, 2, &page.a), "frames door keep: the generation rose; no longer initial");
    door_check(!os64_dom_context_keep_prepare(blank.context, 1, window, &arrival, &out) &&
        os64_dom_context_discard(blank.context, 1, true, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door keep: the old generation acts no more");
    door_check(net.cancelled == 3 && net.cancelled_ids[0] == net.ids[0] && net.cancelled_ids[1] == net.ids[1] &&
        net.cancelled_ids[2] == net.ids[2] && os64_dom_fetches_pending(window) == 3,
        "frames door keep: every request cancelled with its producer, oldest first, their failures owed");
    door_arrival_feed(parser, door_arrived_html);

    door_run(realm,
        "assert(window===w&&globalThis===w&&Element===E&&location===loc&&history===hist,'same window');"
        "assert(performance===perf&&navigator===nav,'same objects');"
        "assert(document!==d1&&document.title==='arrived'&&document.getElementById('arrived'),'the arrival');"
        "assert(window.arrived===document.getElementById('arrived')&&window.old===undefined,'named access');"
        "assert(document.readyState==='loading'&&document.URL==='https://a.test/first','the arrival loading');"
        "assert(location.href==='https://a.test/first'&&document.referrer==='https://a.test/parent','address');"
        "assert(history.state===null,'state');"
        "assert(d1.defaultView===null&&d1.readyState==='complete','the old document has no window');"
        "assert(d1.createElement('div') instanceof Element,'its elements this realm\\'s');"
        "assert(d1.compatMode==='BackCompat'&&document.compatMode==='CSS1Compat','modes');"
        "assert(getSelection()!==sel&&getSelection()===document.getSelection()&&d1.getSelection()===null,'Selection');"
        "assert(getSelection().rangeCount===0,'a fresh Selection holds no range');"
        "const entries=performance.getEntriesByType('navigation');"
        "assert(entries.length===1&&entries[0].name==='https://a.test/first',entries.length&&entries[0].name);"
        "assert(isSecureContext===true,'secure');"
        "let refused=0;try{document.adoptedStyleSheets=[s1]}catch(e){refused+=e.name==='NotAllowedError'}"
        "const s2=new CSSStyleSheet();try{d1.adoptedStyleSheets=[s2]}catch(e){refused+=e.name==='NotAllowedError'}"
        "document.adoptedStyleSheets=[s2];assert(refused===2,'sheets keep their documents');"
        "assert(ran.length===0,ran.join());"
        "assert(document.noSuchK===undefined,'census');",
        "frames door keep: the window answers for the arrival, the old document for nothing");
    /* The window's own mark hears `window.old` (a global's miss has no
     * interface name), and the new document's mark its miss. */
    door_heard_is(heard, "old|Document.noSuchK", "frames door keep: the census hears the new document");
    door_run(page.realm,
        "const one=document.getElementById('one');"
        "assert(frames[0]===kept&&one.contentWindow===kept,'same proxy');"
        "assert(one.contentDocument!==keptDoc&&one.contentDocument.title==='arrived','its new document');",
        "frames door keep: the parent sees the same window with the new document");

    /* A host's late answer for a cut request is discarded. */
    os64_dom_response_t ok = {.ok = true, .type = WAY_TYPE_BASIC, .status = 200, .status_text = "OK",
        .url = "https://a.test/data", .has_body = true, .body = "x", .body_length = 1};
    door_check(os64_dom_fetched(window, net.tokens[0], &ok, &out) == OS64_JS_OK,
        "frames door keep: a late answer is taken without complaint");
    door_check(os64_dom_timer_fire(window, UINT64_MAX / 2, &out) && out.status == OS64_JS_OK,
        "frames door keep: the timer fires");
    unsigned fired = 0;
    while (os64_dom_message_fire(window, &out) && fired < 8) fired++;
    door_check(fired == 4 && os64_dom_fetches_pending(window) == 0,
        "frames door keep: the message and the three failures, each a task of its own");
    /* A cut XMLHttpRequest takes its abort steps, before its head or in its
     * body, as other browsers' do; a cut fetch rejects as a network error. */
    door_run(realm,
        "assert(ran.join()==='timer,message:m,fetch:TypeError,"
        "xhr-readystatechange:4:0,xhr-abort:4:0,xhr-loadend:4:0,"
        "y-readystatechange:4:0,y-abort:4:0,y-loadend:4:0',ran.join());",
        "frames door keep: the timer and message served; the fetch rejects, the requests abort");

    /* The old document takes open, write and close as a made document does. */
    door_run(realm,
        "assert(d1.open()===d1,'open');d1.write('<p>x');d1.close();"
        "assert(d1.documentElement.outerHTML==='<html><head></head><body><p>x</p></body></html>',"
        "d1.documentElement.outerHTML);"
        "assert(d1.readyState==='complete'&&d1.defaultView===null,'still windowless');"
        "assert(document.title==='arrived','the window\\'s document untouched');",
        "frames door keep: the old document is written as a made document is");
    door_census(window, NULL);
    door_close(&page);
    door_check(settled(), "frames door keep: teardown returns every allocation");

    /* The descendants go. */
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep descendants: parent");
    blank = door_blank(&page, "one");
    door_run(blank.child.realm, "const f=document.createElement('iframe');f.id='inner';document.body.appendChild(f);",
        "frames door keep descendants: the about:blank holds a frame");
    os64_dom_child_t inner = door_child(&page, &page.a, "https://a.test/inner");
    os64_dom_context_t *grand = os64_dom_context_create(page.cluster, blank.context, inner.binding,
        door_find(blank.document->document, "inner"), "inner", &out).context;
    door_check(grand != NULL, "frames door keep descendants: a child of the about:blank");
    keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    parser = door_arrival_parser(blank.document);
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door keep descendants: the keep");
    door_check(os64_dom_context_generation(grand) == 2 && !os64_dom_context_active(grand, 2),
        "frames door keep descendants: the child context is discarded");
    door_arrival_feed(parser, door_arrived_html);
    door_run(blank.child.realm, "assert(frames.length===0,'no frames');", "frames door keep descendants: none left");
    door_close(&page);
    door_check(settled(), "frames door keep descendants: teardown returns every allocation");
}

/* A violation raised in the first document, its event not yet heard when
 * the arrival takes the window: the window's listeners hear the arrival's
 * own violations and never that one (TRUSTED_TYPES.md § 5.11). */
static void door_keep_violation_case(door_settled_fn settled)
{
    static const char ask[] = "try{document.createElement('div').innerHTML='%s'}catch(e){refused++}";
    DoorPage page;
    os64_js_outcome_t out;
    char script[640], refuse[2][128];
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep violation: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep violation: an initial context");
    os64_dom_t *window = blank.child.binding;
    snprintf(refuse[0], sizeof(refuse[0]), ask, "first");
    snprintf(refuse[1], sizeof(refuse[1]), ask, "second");
    snprintf(script, sizeof(script),
        "globalThis.said=[];globalThis.refused=0;"
        "addEventListener('securitypolicyviolation',e=>said.push(e.sample));"
        "const m=document.createElement('meta');m.httpEquiv='Content-Security-Policy';"
        "m.content=\"require-trusted-types-for 'script'\";document.head.appendChild(m);%s"
        "assert(refused===1&&said.length===0,'refused, not yet heard');", refuse[0]);
    door_run(blank.child.realm, script, "frames door keep violation: the about:blank refuses a string");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0,
        os64_dom_policies(window), WAY_POLICY_ORIGIN, 200};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, window, &arrival, &out);
    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    way_policy_t before = os64_dom_referrer_policy(window);
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door keep violation: the keep");
    door_check(before == WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN &&
        os64_dom_referrer_policy(window) == WAY_POLICY_ORIGIN,
        "frames door keep violation: the arrival's referrer policy is the window's from the commit");
    door_arrival_feed(parser, door_arrived_html);
    door_run(blank.child.realm, refuse[1], "frames door keep violation: the arrival refuses one too");
    unsigned fired = 0;
    while (os64_dom_message_fire(window, &out) && fired < 8) fired++;
    door_run(blank.child.realm,
        "assert(refused===2&&said.join()==='Element innerHTML|second',refused+' '+said.join());",
        "frames door keep violation: the arrival's is heard, the first document's is not");
    door_close(&page);
    door_check(settled(), "frames door keep violation: teardown returns every allocation");
}

/* A kept window's clock (dom/frames.h § THE KEEP, CLOCKS.md § 5): an
 * arrival on the window's own time origin keeps its Performance; one on
 * another gives the window that origin, a new Performance with new timing
 * and navigation objects, and no marks. The door's clock reads 2 s, the
 * blank's origin is 1 s. */
static void door_keep_clock_cases(door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    DoorPage page;
    os64_js_outcome_t out;
    os64_dom_timing_t same, later;
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; ++i) same.at[i] = later.at[i] = OS64_DOM_TIMING_NOT_YET;
    same.type = later.type = OS64_DOM_NAVIGATE;
    same.redirects = later.redirects = 0;
    same.origin_us = 1000000;
    same.origin_epoch_us = 1234000007; /* one origin read twice: the wall clock may differ */
    later.origin_us = 1500000;
    later.origin_epoch_us = 1234500000;
    later.at[OS64_DOM_TIMING_FETCH_START] = 100000;

    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep clock: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep clock: an initial context");
    door_run(blank.child.realm,
        "globalThis.perf=performance;globalThis.tim=performance.timing;globalThis.nav=performance.navigation;"
        "performance.mark('before');assert(performance.now()===1000,String(performance.now()));"
        "assert(performance.timeOrigin===1234000,String(performance.timeOrigin));",
        "frames door keep clock: the blank's clock");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, &same, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door keep clock: a keep on the window's origin");
    door_arrival_feed(parser, door_arrived_html);
    door_run(blank.child.realm,
        "assert(performance===perf&&performance.timing===tim&&performance.navigation===nav,'the same objects');"
        "assert(performance.getEntriesByType('mark').length===1,'its marks');"
        "assert(performance.now()===1000&&performance.timeOrigin===1234000,'the same clock');",
        "frames door keep clock: the window's origin keeps the Performance");
    /* The act after a keep: the placement stamp the binding compares is the
     * arena's, which the promote moves and nothing moves back, so the
     * arrived document's first iframe is stamped. */
    door_check(os64_dom_frames_wanted(page.cluster, door_act_wanted, NULL, &out) == OS64_JS_OK,
        "frames door keep clock: the hook");
    door_clock_us = 2700000;
    door_run(blank.child.realm,
        "const f=document.createElement('iframe');f.id='after';document.body.appendChild(f);globalThis.after=f;",
        "frames door keep clock: an iframe appended to the arrived document");
    door_check(os64_dom_frame_act_take(blank.child.binding,
                   door_find(blank.document->document, "after")) == 2700000,
        "frames door keep clock: the arrived document's first iframe is stamped");
    door_clock_us = 2000000;
    door_close(&page);
    door_check(settled(), "frames door keep clock: teardown returns every allocation");

    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep clock again: parent");
    blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep clock again: an initial context");
    door_run(blank.child.realm,
        "globalThis.perf=performance;globalThis.tim=performance.timing;globalThis.nav=performance.navigation;"
        "globalThis.heard=0;perf.addEventListener('resourcetimingbufferfull',()=>heard++);"
        "performance.mark('before');"
        "assert(document.timeline.currentTime===1000,String(document.timeline.currentTime));",
        "frames door keep clock again: the blank's objects held, a listener on its Performance");
    arrival.timing = &later;
    keep = NULL;
    bool swept = true;
    for (size_t at = 1; at < 64 && !keep; at++) {
        cut(at);
        keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
        bool met = cut_end();
        swept = swept && (keep ? !met : met && out.status == OS64_JS_ADMISSION_REFUSED);
    }
    door_check(swept && keep, "frames door keep clock again: the prepare under each allocation refused, then whole");
    door_run(blank.child.realm, "assert(performance===perf&&performance.now()===1000,'untouched');",
        "frames door keep clock again: the prepare changes nothing");
    parser = door_arrival_parser(blank.document);
    cut(1);
    os64_js_status_t committed = parser ? os64_dom_context_keep_commit(keep, parser, &out) : OS64_JS_BAD_ARGUMENT;
    bool allocated = cut_end();
    door_check(committed == OS64_JS_OK && !allocated, "frames door keep clock again: the commit, allocating nothing");
    door_arrival_feed(parser, door_arrived_html);
    door_run(blank.child.realm,
        "assert(performance!==perf&&performance instanceof Performance,'a new Performance');"
        "assert(performance.timing!==tim&&performance.navigation!==nav,'new timing and navigation');"
        "assert(performance.getEntriesByType('mark').length===0,'no marks');"
        "assert(performance.now()===500,String(performance.now()));"
        "assert(performance.timeOrigin===1234500,String(performance.timeOrigin));"
        "assert(performance.timing.navigationStart===1234500,String(performance.timing.navigationStart));"
        "assert(performance.timing.fetchStart===1234600,String(performance.timing.fetchStart));"
        "const e=performance.getEntriesByType('navigation');"
        "assert(e.length===1&&e[0].name==='https://a.test/first'&&e[0].fetchStart===100,e.length&&e[0].fetchStart);"
        /* The timeline's sample was on the old origin, 500 ms ahead. */
        "assert(document.timeline.currentTime===500,String(document.timeline.currentTime));"
        /* The held Performance reads the window's clock (DEBTS.md § Clocks). */
        "assert(perf.now()===500&&perf.getEntriesByType('mark').length===0,'the held one reads the window');"
        "perf.dispatchEvent(new Event('resourcetimingbufferfull'));assert(heard===1,'its listener kept');",
        "frames door keep clock again: another origin, a new Performance on it");
    door_close(&page);
    door_check(settled(), "frames door keep clock again: teardown returns every allocation");
}

/* Every image is ready, and none of them is asked of the host: the old
 * document's and a made document's are in documents no window shows, for
 * which HTML loads nothing. */
static os64_dom_image_status_t door_image_acquire(void *opaque, const os64_html_node_t *node, bool pixels,
    os64_dom_image_view_t *view)
{
    (void)opaque;
    (void)node;
    (void)pixels;
    memset(view, 0, sizeof(*view));
    view->generation = 1;
    return OS64_DOM_IMAGE_READY;
}
static void door_image_release(void *opaque, os64_dom_image_view_t *view) { (void)opaque; (void)view; }

static void door_keep_image_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep images: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_run(blank.child.realm,
        "globalThis.im=document.createElement('img');im.src='https://a.test/i.png';document.body.appendChild(im);"
        "globalThis.md=document.implementation.createHTMLDocument('');globalThis.mi=md.createElement('img');"
        "mi.src='https://a.test/j.png';md.body.appendChild(mi);",
        "frames door keep images: an image in the about:blank and one in a made document");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door keep images: the keep");
    door_arrival_feed(parser, door_arrived_html);
    os64_dom_image_provider_t images = {.acquire = door_image_acquire, .release = door_image_release};
    os64_dom_set_images(blank.child.binding, &images);
    const os64_html_node_t *node = NULL;
    bool failed = true;
    door_check(!os64_dom_image_event(blank.child.binding, &node, &failed, true),
        "frames door keep images: an image of the old document, or of a made one, is owed no event");
    door_run(blank.child.realm,
        "for(const i of [im,mi])assert(i.complete&&i.naturalWidth===0&&i.currentSrc==='',i.src);"
        "const c=document.createElement('canvas').getContext('2d');c.drawImage(im,0,0);c.drawImage(mi,0,0);",
        "frames door keep images: it answers as an img with no picture, complete, and draws nothing");
    door_run(blank.child.realm, "document.body.appendChild(mi);",
        "frames door keep images: the made document's is put in the window's document");
    door_check(os64_dom_image_event(blank.child.binding, &node, &failed, true) && !failed &&
        os64_html_node_document(node) == blank.document->document &&
        !os64_dom_image_event(blank.child.binding, &node, &failed, true),
        "frames door keep images: there it is owed its load, once");
    door_close(&page);
    door_check(settled(), "frames door keep images: teardown returns every allocation");
}

/* decode() across same-origin documents: an img made in one window's
 * document and adopted into the other's is decoded there, and its kept
 * promise settles at the report of the provider that took the request,
 * which is the document's binding and not the wrapper's maker. One moved
 * to another document again before that is refused, as Chrome 159 refuses
 * it (Firefox 161 resolves it at the new document's load). */
static os64_dom_image_status_t door_decode_answer = OS64_DOM_IMAGE_PENDING;
static os64_dom_image_status_t door_decode_acquire(void *opaque, const os64_html_node_t *node, bool pixels,
    os64_dom_image_view_t *view)
{
    (void)opaque;
    (void)node;
    (void)pixels;
    static uint32_t pixel = 0xff00ff00;
    memset(view, 0, sizeof(*view));
    if (door_decode_answer == OS64_DOM_IMAGE_READY) {
        view->surface = (draw2d_surface_t){&pixel, 1, 1, 4, sizeof(pixel), DRAW2D_ARGB8_STRAIGHT};
        view->generation = 1;
    }
    return door_decode_answer;
}

/* The host's report for each finished img of `binding`'s: the event, not
 * dispatched, then the settle. How many settled. */
static unsigned door_decode_report(os64_dom_t *binding)
{
    unsigned settled = 0;
    const os64_html_node_t *node;
    bool failed;
    while (os64_dom_image_event(binding, &node, &failed, true)) {
        os64_js_outcome_t out;
        if (os64_dom_image_settle(binding, node, failed, &out)) {
            settled++;
            door_check(out.status == OS64_JS_OK, "frames door decode: a settle's task completes");
        }
    }
    return settled;
}

static void door_decode_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door decode: parent");
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    door_check(c1 != NULL, "frames door decode: a same-origin child");
    os64_dom_image_provider_t images = {.acquire = door_decode_acquire, .release = door_image_release};
    os64_dom_set_images(page.binding, &images);
    os64_dom_set_images(first.binding, &images);
    door_decode_answer = OS64_DOM_IMAGE_PENDING;
    door_run(first.realm, "globalThis.fi=document.createElement('img');fi.src='https://a.test/f.png';",
        "frames door decode: an img made in the frame");
    door_run(page.realm,
        "globalThis.got={};const f=frames[0].fi;document.adoptNode(f);document.body.appendChild(f);"
        "f.decode().then(()=>got.adopted='resolved',e=>got.adopted=e.name);"
        "globalThis.ti=document.createElement('img');ti.src='https://a.test/t.png';",
        "frames door decode: adopted into the top document and decoded there");
    door_run(first.realm,
        "globalThis.got={};const t=parent.ti;document.adoptNode(t);document.body.appendChild(t);"
        "t.decode().then(()=>got.mirror='resolved',e=>got.mirror=e.name);",
        "frames door decode: the mirror, made in the top document and decoded in the frame");
    door_run(page.realm, "assert(!('adopted' in got),'kept: '+got.adopted);", "frames door decode: kept");
    door_decode_answer = OS64_DOM_IMAGE_READY;
    unsigned top = door_decode_report(page.binding), frame = door_decode_report(first.binding);
    door_check(top == 1 && frame == 1, "frames door decode: each binding's report settles its own document's decode");
    door_run(page.realm, "assert(got.adopted==='resolved','adopted: '+got.adopted);",
        "frames door decode: the adopted img's decode resolves at the load");
    door_run(first.realm, "assert(got.mirror==='resolved','mirror: '+got.mirror);",
        "frames door decode: the mirror's decode resolves at the load");
    door_decode_answer = OS64_DOM_IMAGE_PENDING;
    door_run(page.realm,
        "const f=frames[0].fi;f.src='https://a.test/g.png';f.decode().then(()=>got.again='resolved',e=>got.again=e.name);",
        "frames door decode: the adopted img is asked again");
    door_run(page.realm, "assert(!('again' in got),'kept: '+got.again);frames[0].document.adoptNode(frames[0].fi);",
        "frames door decode: that decode is kept, and the img goes home");
    door_run(page.realm, "assert(got.again==='EncodingError','again: '+got.again);",
        "frames door decode: the move refuses that decode, whichever window made its wrapper");
    door_close(&page);
    door_check(settled(), "frames door decode: teardown returns every allocation");
}

/* With the modern switch off the window has no Selection and no timing
 * entry, and the engine may never have met their classes: the keep makes
 * neither and commits all the same. */
static void door_keep_classic_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, false, true) && door_root(&page), "frames door keep classic: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep classic: an initial context");
    door_run(blank.child.realm,
        "globalThis.w=window;globalThis.d1=document;window.mark='m';"
        "assert(typeof getSelection==='undefined'&&typeof performance==='undefined','classic');",
        "frames door keep classic: the about:blank has neither interface");
    /* Class ids are the process's, handed out in order: a thousand taken
     * here put the next one past this engine's class table, which is where
     * a Selection class first asked for now would land. */
    static JSClassID taken[1024];
    for (size_t i = 0; i < sizeof(taken) / sizeof(taken[0]); i++) (void)os64_js_class_id(&taken[i]);
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door keep classic: the keep");
    door_arrival_feed(parser, door_arrived_html);
    door_run(blank.child.realm,
        "assert(window===w&&window.mark==='m','the same window');"
        "assert(document!==d1&&document.getElementById('arrived'),'the arrival');",
        "frames door keep classic: the window shows the arrival");
    door_close(&page);
    door_check(settled(), "frames door keep classic: teardown returns every allocation");

    /* An arrival on another origin: the window has no Performance to make
     * again, and its events' times are read against the arrival's origin
     * all the same. */
    os64_dom_timing_t later;
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; ++i) later.at[i] = OS64_DOM_TIMING_NOT_YET;
    later.type = OS64_DOM_NAVIGATE;
    later.redirects = 0;
    later.origin_us = 1500000;
    later.origin_epoch_us = 1234500000;
    door_check(door_open(&page, false, true) && door_root(&page), "frames door keep classic clock: parent");
    blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep classic clock: an initial context");
    door_run(blank.child.realm,
        "assert(typeof performance==='undefined','classic');"
        "const t=document.createEvent('Event').timeStamp;assert(t===1000,String(t));",
        "frames door keep classic clock: an event's time on the blank's origin");
    arrival.timing = &later;
    keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    parser = door_arrival_parser(blank.document);
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door keep classic clock: a keep on another origin");
    door_arrival_feed(parser, door_arrived_html);
    door_run(blank.child.realm,
        "assert(typeof performance==='undefined','still classic');"
        "const u=document.createEvent('Event').timeStamp;assert(u===500,String(u));",
        "frames door keep classic clock: an event's time on the arrival's origin");
    door_close(&page);
    door_check(settled(), "frames door keep classic clock: teardown returns every allocation");
}

/* A cut XMLHttpRequest whose timeout is due before the commit's failure
 * comes: the timer runs first, as when it was queued first, and does
 * nothing; the failure takes the abort steps. A
 * cut fetch whose signal aborts before its failure comes rejects with the
 * failure's TypeError all the same. */
static void door_keep_timeout_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep timeout: parent");
    DoorBlank blank = door_blank(&page, "one");
    os64_dom_t *window = blank.child.binding;
    DoorNet net = {0};
    os64_dom_network_t network = {.start = door_net_start, .cancel = door_net_cancel, .opaque = &net};
    os64_dom_set_network(window, &network);
    door_run(blank.child.realm,
        "globalThis.ran=[];globalThis.x=new XMLHttpRequest();x.open('GET','https://a.test/x');x.timeout=1;"
        "for(const t of ['readystatechange','load','error','abort','timeout','loadend'])"
        "x.addEventListener(t,()=>ran.push(t+':'+x.readyState));x.send();"
        "globalThis.c=new AbortController();"
        "fetch('https://a.test/f',{signal:c.signal}).then(()=>ran.push('fetch-ok'),e=>ran.push('fetch:'+e.name));",
        "frames door keep timeout: a request with a timeout out, and a fetch with a signal");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, window, &arrival, &out);
    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    door_check(net.started == 2 && keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door keep timeout: the keep cuts both");
    door_arrival_feed(parser, door_arrived_html);
    door_check(os64_dom_timer_fire(window, UINT64_MAX / 2, &out) && out.status == OS64_JS_OK,
        "frames door keep timeout: the due timer runs first");
    door_run(blank.child.realm, "c.abort();", "frames door keep timeout: the fetch's signal aborts");
    unsigned fired = 0;
    while (os64_dom_message_fire(window, &out) && fired < 4) fired++;
    door_check(fired == 2 && os64_dom_fetches_pending(window) == 0, "frames door keep timeout: then the failures");
    door_run(blank.child.realm,
        "assert(ran.join()==='readystatechange:4,abort:4,loadend:4,fetch:TypeError',ran.join());",
        "frames door keep timeout: the request aborts and never times out; the fetch rejects as cut");
    door_close(&page);
    door_check(settled(), "frames door keep timeout: teardown returns every allocation");
}

/* The commit refuses an arrival whose parse has begun, a request started
 * since the prepare, and a record whose context has moved on to another
 * document, and a refusal changes nothing. The census, on throughout, is
 * told of the arrived document by the commit that brings it. */
static void door_keep_commit_refusals(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep commit refusals: parent");
    DoorBlank blank = door_blank(&page, "one");
    os64_dom_t *window = blank.child.binding;
    DoorNet net = {0};
    os64_dom_network_t network = {.start = door_net_start, .cancel = door_net_cancel, .opaque = &net};
    os64_dom_set_network(window, &network);
    static char heard[256];
    heard[0] = 0;
    door_census(window, heard);
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, window, &arrival, &out);
    os64_dom_keep_t *outlived = os64_dom_context_keep_prepare(blank.context, 1, window, &arrival, &out);
    door_check(keep && outlived, "frames door keep commit refusals: two records");
    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    door_check(parser && os64_html_parser_feed(parser, "<", 1) == OS64_HTML_OK &&
        os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door keep commit refusals: an arrival whose parse has begun");
    os64_html_parser_abandon(parser);
    door_run(blank.child.realm, "globalThis.ran=[];fetch('https://a.test/late').catch(e=>ran.push(e.name));",
        "frames door keep commit refusals: a request after the prepare");
    parser = door_arrival_parser(blank.document);
    door_check(net.started == 1 && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door keep commit refusals: a request started since the prepare");
    door_check(os64_dom_context_generation(blank.context) == 1 && os64_dom_context_keeps(blank.context, 1, &page.a) &&
        net.cancelled == 0, "frames door keep commit refusals: neither changed anything");
    os64_dom_context_keep_abandon(keep);
    keep = os64_dom_context_keep_prepare(blank.context, 1, window, &arrival, &out);
    door_check(keep && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK && net.cancelled == 1,
        "frames door keep commit refusals: a record prepared with the request out commits");
    door_arrival_feed(parser, door_arrived_html);
    unsigned fired = 0;
    while (os64_dom_message_fire(window, &out) && fired < 4) fired++;
    door_check(fired == 1 && os64_dom_fetches_pending(window) == 0, "frames door keep commit refusals: its failure");
    /* Nothing is out and the arena's parse is over, so only the record's
     * own context refuses it. */
    parser = door_arrival_parser(blank.document);
    door_check(parser && os64_dom_context_keep_commit(outlived, parser, &out) == OS64_JS_BAD_ARGUMENT &&
        os64_dom_context_generation(blank.context) == 2,
        "frames door keep commit refusals: a record its context outlived");
    os64_html_parser_abandon(parser);
    os64_dom_context_keep_abandon(outlived);
    door_run(blank.child.realm,
        "assert(ran.join()==='TypeError'&&document.getElementById('arrived'),ran.join());",
        "frames door keep commit refusals: the window shows the arrival, its request cut");
    heard[0] = 0;
    door_run(blank.child.realm, "void document.noSuchK;", "frames door keep commit refusals: a miss on the arrival");
    door_heard_is(heard, "Document.noSuchK", "frames door keep commit refusals: the census hears the arrived document");
    door_census(window, NULL);
    door_close(&page);
    door_check(settled(), "frames door keep commit refusals: teardown returns every allocation");
}

/* A host's CSS animations for one document: one record at most, which the
 * case writes, and a version it moves. */
static os64_dom_css_animation_t door_css_record;
static int32_t door_css_n;
static uint64_t door_css_version_value;
static int32_t door_css_count(void *opaque, bool current) { (void)opaque; (void)current; return door_css_n; }
static bool door_css_at(void *opaque, int32_t i, os64_dom_css_animation_t *out)
{
    (void)opaque;
    if (i < 0 || i >= door_css_n) return false;
    *out = door_css_record;
    return true;
}
static bool door_css_drive(void *opaque, uint64_t id, bool paused, bool canceled, double start, double hold,
    double rate)
{
    (void)opaque; (void)id; (void)paused; (void)canceled; (void)start; (void)hold; (void)rate;
    return false;
}
static uint64_t door_css_version(void *opaque) { (void)opaque; return door_css_version_value; }

/* And its CSS transitions: one record at most, as above. */
static os64_dom_css_transition_t door_tr_record;
static int32_t door_tr_n;
static int32_t door_tr_count(void *opaque) { (void)opaque; return door_tr_n; }
static bool door_tr_at(void *opaque, int32_t i, os64_dom_css_transition_t *out)
{
    (void)opaque;
    if (i < 0 || i >= door_tr_n) return false;
    *out = door_tr_record;
    return true;
}

/* The update step at `now` on the host's millisecond clock, the clocks
 * moved there first. */
static void door_css_step(os64_dom_t *binding, uint64_t now, const char *name)
{
    door_clock_ms = now - 2000;
    os64_js_outcome_t out;
    bool ran = os64_dom_web_animations_update(binding, now, OS64_DOM_FRAME_NOW, &out);
    door_check(ran && out.status == OS64_JS_OK, name);
}

/* The legacy types and the transition events' names in a frame
 * (TRANSITION_NAMES.md § Frames): the handler properties are the frame's
 * realm's own (fr01), a legacy listener or handler on the frame's element,
 * its document and its window hears the frame's CSS animation event and a
 * trusted transitionend (fr02 to fr04, a listener from the parent's realm
 * too), a trusted transitionend in the frame reaches none of the parent's
 * iframe element, document or window by either name (fr04), and the events
 * and TransitionEvent are the frame's realm's (fr05 to fr07). */
static void door_transition_names_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door transition names: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    os64_html_document_t *inner = NULL;
    os64_dom_child_t first = door_child_showing(&page, &page.a, "https://a.test/first", door_child_html, &inner);
    os64_dom_context_t *c1 = first.state == OS64_DOM_CHILD_ACTIVE
        ? os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context : NULL;
    door_check(c1 != NULL && inner != NULL, "frames door transition names: a same-origin child");
    if (!c1 || !inner) { door_close(&page); return; }
    const os64_html_node_t *inside = door_find(inner->document, "inside");
    door_run(first.realm,
        "for(const n of ['ontransitionrun','ontransitionstart','ontransitionend','ontransitioncancel',"
        "'onwebkitanimationstart','onwebkitanimationend','onwebkitanimationiteration','onwebkittransitionend']){"
        "assert(Object.getOwnPropertyDescriptor(window,n)&&Object.getOwnPropertyDescriptor(Document.prototype,n)&&"
        "Object.getOwnPropertyDescriptor(HTMLElement.prototype,n),n+' in the frame');"
        "assert(window[n]===null&&document[n]===null&&document.body[n]===null,n+' reads null');}",
        "frames door transition names fr01: the frame's handler properties");
    door_run(page.realm,
        "const w=frames[0];"
        "assert(w.TransitionEvent!==TransitionEvent&&w.AnimationEvent!==AnimationEvent,'the frame\\'s own interfaces');"
        "const e=new w.TransitionEvent('x');"
        "assert(e instanceof w.TransitionEvent&&!(e instanceof TransitionEvent)&&e instanceof w.Event&&"
        "!(e instanceof Event),'an event of the frame\\'s realm');"
        "assert(!(new TransitionEvent('x') instanceof w.TransitionEvent),'and one of the parent\\'s');"
        "assert(Object.getOwnPropertyDescriptor(w,'onwebkitanimationend').get!=="
        "Object.getOwnPropertyDescriptor(window,'onwebkitanimationend').get,'each window its own handler');",
        "frames door transition names fr07: TransitionEvent per realm");
    door_run(first.realm,
        "globalThis.L=[];const p=document.getElementById('inside');"
        "p.addEventListener('webkitAnimationEnd',e=>L.push('el:'+e.type+':'+e.eventPhase+':'+"
        "(e instanceof AnimationEvent)+':'+e.isTrusted));"
        "document.addEventListener('webkitAnimationEnd',e=>L.push('doc:'+e.type+':'+e.eventPhase));"
        "window.onwebkitanimationend=e=>L.push('win:'+e.type+':'+e.eventPhase);"
        "p.onwebkittransitionend=e=>L.push('el h:'+e.type+':'+(e instanceof Event)+':'+e.isTrusted);",
        "frames door transition names: the frame's legacy listeners and handlers");
    door_run(page.realm,
        "const w=frames[0];w.document.getElementById('inside').addEventListener('webkitAnimationEnd',"
        "e=>w.L.push('parent fn:'+e.type+':'+(e instanceof w.AnimationEvent)+':'+(e instanceof AnimationEvent)));",
        "frames door transition names fr03b: a listener from the parent's realm");
    os64_dom_css_animations_t css = {door_css_count, door_css_at, door_css_drive, door_css_version, NULL,
                                     door_tr_count, door_tr_at};
    door_tr_n = 0;
    door_css_n = 0;
    os64_dom_set_css_animations(first.binding, &css);
    door_check(os64_dom_listens(first.binding, "animationend") && !os64_dom_listens(page.binding, "animationcancel"),
        "frames door transition names: the frame's legacy listener makes its animationend worth making");
    door_css_step(first.binding, 2000, "frames door transition names: the first look");
    /* direction 0 and fill 0 are garb's normal and none. */
    door_css_record = (os64_dom_css_animation_t){.id = 1, .element = inside, .name = "fade", .name_len = 4,
        .start_ms = 2020, .rate = 1, .duration_ms = 100, .iterations = 1};
    door_css_n = 1;
    door_css_version_value++;
    door_css_step(first.binding, 2010, "frames door transition names: seen before it starts");
    door_css_step(first.binding, 2030, "frames door transition names: started");
    door_css_step(first.binding, 2130, "frames door transition names: ended");
    os64_dom_event_t event = {0};
    event.type = "transitionend";
    event.bubbles = true;
    bool prevented = false;
    door_check(os64_dom_dispatch(first.binding, inside, &event, &prevented, &out) == OS64_JS_OK,
        "frames door transition names: a trusted transitionend in the frame");
    door_run(first.realm,
        "assert(L.join()==='el:webkitAnimationEnd:2:true:true,parent fn:webkitAnimationEnd:true:false,"
        "doc:webkitAnimationEnd:3,win:webkitAnimationEnd:3,el h:webkitTransitionEnd:true:true',L.join());",
        "frames door transition names fr02 to fr06: the frame's legacy listeners hear the frame's events");
    door_run(page.realm,
        "globalThis.P=[];const r=who=>e=>P.push(who+':'+e.type);"
        "for(const t of ['animationend','webkitAnimationEnd','transitionend','webkitTransitionEnd']){"
        "document.getElementById('one').addEventListener(t,r('iframe'));document.addEventListener(t,r('doc'));"
        "window.addEventListener(t,r('win'));}",
        "frames door transition names fr04: the parent listens by every name");
    door_check(os64_dom_dispatch(first.binding, inside, &event, &prevented, &out) == OS64_JS_OK,
        "frames door transition names: another transitionend in the frame");
    door_run(page.realm, "assert(P.join()==='',P.join());",
        "frames door transition names fr04: nothing of the frame's dispatch reaches the parent");
    /* A CSS transition of the frame's document (TRANSITIONS.md § 8, Frames):
     * its four events are made in the frame's update step, as the frame's
     * realm's TransitionEvents, and none reaches the parent. */
    door_run(first.realm,
        "globalThis.T=[];for(const t of ['transitionrun','transitionstart','transitionend'])"
        "document.addEventListener(t,e=>T.push(e.type+':'+e.propertyName+':'+e.elapsedTime+':'+"
        "(e instanceof TransitionEvent)+':'+e.isTrusted));",
        "frames door transitions: the frame listens");
    door_tr_record = (os64_dom_css_transition_t){.id = 2, .element = inside, .property = "opacity",
        .property_len = 7, .state = OS64_DOM_TRANSITION_RUNNING, .started = true, .made_ms = 2190,
        .start_ms = 2200, .rate = 1, .active_ms = 100};
    door_tr_n = 1;
    door_css_version_value++;
    door_css_step(first.binding, 2200, "frames door transitions: started");
    door_css_step(first.binding, 2300, "frames door transitions: ended");
    door_run(first.realm,
        "assert(T.join()==='transitionrun:opacity:0:true:true,transitionstart:opacity:0:true:true,"
        "transitionend:opacity:0.1:true:true',T.join());",
        "frames door transitions: the frame's realm hears its run, start and end");
    door_run(page.realm,
        "assert(P.join()==='',P.join());",
        "frames door transitions: nothing reaches the parent");
    door_tr_n = 0;
    door_css_version_value++;
    os64_dom_set_css_animations(first.binding, NULL);
    door_close(&page);
    door_clock_ms = 0;
    door_check(settled(), "frames door transition names: teardown returns every allocation");
}

/* A window its initial document keeps across a commit refuses the keep
 * while its last step saw a CSS transition (TRANSITIONS.md § 6, Frames),
 * and keeps again once a step has seen the record go. */
static void door_keep_transition_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door keep transition: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door keep transition: an initial context");
    if (!blank.context) { door_close(&page); return; }
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    door_run(blank.child.realm, "document.addEventListener('transitionend',()=>{});",
        "frames door keep transition: a listener");
    os64_dom_css_animations_t css = {door_css_count, door_css_at, door_css_drive, door_css_version, NULL,
                                     door_tr_count, door_tr_at};
    door_css_n = 0;
    door_tr_record = (os64_dom_css_transition_t){.id = 3, .element = blank.document->document->first_child,
        .property = "opacity", .property_len = 7, .state = OS64_DOM_TRANSITION_RUNNING, .started = true,
        .made_ms = 2000, .start_ms = 2010, .rate = 1, .active_ms = 1000};
    door_tr_n = 1;
    door_css_version_value++;
    os64_dom_set_css_animations(blank.child.binding, &css);
    door_css_step(blank.child.binding, 2010, "frames door keep transition: the step sees it");
    door_check(!os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out) &&
        out.status == OS64_JS_BUSY, "frames door keep transition: busy while its step has seen a transition");
    door_tr_n = 0;
    door_css_version_value++;
    door_css_step(blank.child.binding, 2020, "frames door keep transition: the step sees it gone");
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    door_check(keep != NULL, "frames door keep transition: and keeps once it has");
    os64_dom_context_keep_abandon(keep);
    os64_dom_set_css_animations(blank.child.binding, NULL);
    door_close(&page);
    door_clock_ms = 0;
    door_check(settled(), "frames door keep transition: teardown returns every allocation");
}

/* A storage provider that records the origin each area was asked as, and
 * a cookie jar that counts what it was asked. */
typedef struct {
    char origin[64];
    unsigned asked;
} DoorStore;

static void door_store_heard(DoorStore *s, const char *origin)
{
    snprintf(s->origin, sizeof(s->origin), "%s", origin);
    s->asked++;
}

static uint64_t door_store_identity(void *opaque, const char *origin)
{
    door_store_heard(opaque, origin);
    return 1;
}

static int64_t door_store_load(void *opaque, const char *origin, void *out, size_t cap)
{
    (void)out;
    (void)cap;
    door_store_heard(opaque, origin);
    return 0;
}

static os64_dom_storage_status_t door_store_commit(void *opaque, const char *origin, const void *changes,
    size_t length)
{
    (void)changes;
    (void)length;
    door_store_heard(opaque, origin);
    return OS64_DOM_STORAGE_OK;
}

typedef struct {
    unsigned gets, sets;
} DoorJar;

static size_t door_jar_get(void *opaque, char *out, size_t cap, bool *whole)
{
    ((DoorJar *)opaque)->gets++;
    *whole = true;
    snprintf(out, cap, "k=v");
    return 3;
}

static void door_jar_set(void *opaque, const char *text, size_t length)
{
    (void)text;
    (void)length;
    ((DoorJar *)opaque)->sets++;
}

static void door_providers(os64_dom_t *binding, DoorStore *store, DoorJar *jar)
{
    const os64_dom_storage_t provider = {door_store_identity, door_store_load, door_store_commit, store};
    os64_dom_set_storage(binding, OS64_DOM_STORAGE_LOCAL, &provider);
    os64_dom_set_storage(binding, OS64_DOM_STORAGE_SESSION, &provider);
    const os64_dom_cookies_t cookies = {door_jar_get, door_jar_set, jar, NULL};
    os64_dom_set_cookies(binding, &cookies);
}

/* Every element a box at the origin: enough for a Range's rects to be made. */
static bool door_geometry(void *opaque, const os64_html_node_t *node, os64_dom_geometry_t *out)
{
    (void)opaque; (void)node;
    *out = (os64_dom_geometry_t){.need = out->need};
    return true;
}

/* THE INERT TABLE'S ROWS, CALLED (F36B PR (2)): the frame's objects and
 * constructors are taken as the frames-f3 W probe takes them, the frame is
 * removed, and every row of inert_rows.txt (door_inert_rows, generated) is
 * called as the probe called it: a member read or called with the probe's
 * arguments, a setter assigned, a constructor kept and made, and a member
 * of what it made. Each answer is put in the probe's words (a primitive's
 * kind, "[object X]", "ok", "throws <Name> <realm>") and compared with the
 * row's. A row the case cannot call fails it (an object the frame did not
 * give, a constructor that is no function), as does a name of the
 * generator's object list the case has no way to take; and what the rows
 * did beyond answering is checked (no timer fires, no cookie is written,
 * the microtasks run). Then the quiet-act count: one more for each quiet
 * door answer and each retired registration, none for a removal, a read
 * that asks no door, or a member that goes on as a live one's; and the
 * page's microtask queued through the retired window. */
static const char door_inert_take[] =
    "const w=frames[0],d=w.document,t=g=>{try{return g()}catch(e){return null}};"
    "const x={Error:w.Error,DOMException:w.DOMException};"
    "x.mark=t(()=>{const i=d.createElement('i');d.body.appendChild(i);return i});"
    "x.canvas=t(()=>{const c=d.createElement('canvas');c.width=c.height=4;d.body.appendChild(c);return c});"
    "x.ceClass=t(()=>w.Function('return class extends HTMLElement {}')());"
    "const o={win:w,doc:d,body:d.body,nav:t(()=>w.navigator),screen:t(()=>w.screen),perf:t(()=>w.performance),"
    "local:t(()=>w.localStorage),session:t(()=>w.sessionStorage),sel:t(()=>w.getSelection()),"
    "mql:t(()=>w.matchMedia('(min-width: 1px)')),hist:t(()=>w.history),crypto:t(()=>w.crypto),"
    "range:t(()=>d.createRange()),xhr:t(()=>new w.XMLHttpRequest()),style:t(()=>w.getComputedStyle(d.body)),"
    "mo:t(()=>new w.MutationObserver(()=>{})),ro:t(()=>new w.ResizeObserver(()=>{})),"
    "io:t(()=>new w.IntersectionObserver(()=>{})),anim:t(()=>x.mark.animate([{opacity:0},{opacity:1}],100000)),"
    "walker:t(()=>d.createTreeWalker(d.body)),vv:t(()=>w.visualViewport),ce:t(()=>w.customElements),"
    "ms:t(()=>w.navigator.mediaSession),impl:t(()=>d.implementation),canvas:x.canvas,"
    "ctx2d:t(()=>x.canvas.getContext('2d')),"
    "img:t(()=>{const i=d.createElement('img');d.body.appendChild(i);return i}),uad:t(()=>w.navigator.userAgentData)};"
    "const C={};for(const n of ctors.split(' '))C[n]=t(()=>w[n]);"
    "for(const n of objects.split(' '))assert(n in o,'the case takes the object '+n);"
    "globalThis.inert={x,o,C};globalThis.dead=w.Function('return ()=>{}')();";

static const char door_inert_call[] =
    "const {x,o,C}=inert;"
    "const fmt=v=>v===undefined?'undefined':v===null?'null':typeof v==='boolean'?String(v):"
    "typeof v==='number'?(v===0?(1/v<0?'-0':'0'):v!==v?'NaN':'number'):"
    "typeof v==='string'?(v===''?'\"\"':'string'):typeof v==='function'?'function':"
    "Array.isArray(v)?'array:'+v.length:Object.prototype.toString.call(v);"
    "const thrown=e=>'throws '+(e&&e.name?e.name:typeof e)+' '+"
    "(e instanceof Error||e instanceof DOMException?'page':e instanceof x.Error||e instanceof x.DOMException?'frame':'other');"
    /* The probe's arguments for the members the rows name (f36w_probe.js
     * argsFor); a member it gave none is called with none. */
    "const fire=()=>inert.fired++;"
    "const args=(holder,m)=>({setTimeout:[fire,50],setInterval:[fire,50],requestAnimationFrame:[fire],"
    "requestIdleCallback:[fire],queueMicrotask:[()=>inert.queued++],matchMedia:['(min-width: 1px)'],"
    "fetch:['f37_echo.txt'],sendBeacon:['f37_echo.txt'],scrollTo:[0,0],scrollBy:[0,0],scroll:[0,0],getPropertyValue:['color'],"
    "elementFromPoint:[1,1],elementsFromPoint:[1,1],getItem:['k'],removeItem:['k'],setItem:['k','v'],key:[0],"
    "define:['x-inert-'+(++inert.defined),x.ceClass],updatePlaybackRate:[1],animate:[[{opacity:0},{opacity:1}],1000],"
    "mark:['m'],measure:['m'],measureText:['x'],fillText:['x',0,0],drawImage:[x.canvas,0,0],"
    "postMessage:holder==='win'?['w','*']:['m']})[m]||[];"
    "const SETS={'body scrollLeft':1,'body scrollTop':1,'doc cookie':'f36w=1','win onmessage':null,"
    "'anim startTime':0};"
    "const CTOR_ARGS={MutationObserver:[()=>{}],ResizeObserver:[()=>{}],IntersectionObserver:[()=>{}],"
    "PerformanceObserver:[()=>{}]};"
    "const CTOR_MEMBER={'MessageChannel port1.postMessage()':m=>m.port1.postMessage('m'),"
    "'MediaSource addSourceBuffer()':m=>m.addSourceBuffer('video/mp4; codecs=\"avc1.42E01E\"')};"
    "inert.defined=0;inert.fired=0;inert.queued=0;"
    "const call=key=>{let p;"
    "if(p=key.match(/^set (\\w+) ([\\w$]+)$/)){const k=p[1]+' '+p[2];"
    "assert(k in SETS,'a setter the case knows: '+k);"
    "try{o[p[1]][p[2]]=SETS[k];return 'ok'}catch(e){return thrown(e)}}"
    "if(p=key.match(/^ctor (\\w+)(?: (.+))?$/)){let made;"
    "try{made=new C[p[1]](...(CTOR_ARGS[p[1]]||[]))}catch(e){return thrown(e)}"
    "if(!p[2])return fmt(made);const k=p[1]+' '+p[2];assert(k in CTOR_MEMBER,'a member the case knows: '+k);"
    "try{return fmt(CTOR_MEMBER[k](made))}catch(e){return thrown(e)}}"
    "if(p=key.match(/^static (\\w+)\\.([\\w$]+)\\(\\)$/)){"
    "try{return fmt(C[p[1]][p[2]](...args(p[1],p[2])))}catch(e){return thrown(e)}}"
    "p=key.match(/^(\\w+) ([\\w$]+)(\\(\\))?$/);assert(p,'a key the case can call: '+key);"
    "const h=o[p[1]];assert(h!==null&&h!==undefined,'the object '+p[1]+' was taken');"
    /* As the probe found a member: an object whose own names refuse (a
     * retired Storage) still has its prototypes' members called. */
    "let q=h,dsc;while(q){try{dsc=Object.getOwnPropertyDescriptor(q,p[2])}catch(e){dsc=undefined}"
    "if(dsc)break;q=Object.getPrototypeOf(q)}"
    "assert(dsc,p[1]+' has '+p[2]);"
    "try{if(p[3])return fmt(dsc.value.apply(h,args(p[1],p[2])));"
    "return fmt(dsc.get?dsc.get.call(h):dsc.value)}catch(e){return thrown(e)}};"
    "const wrong=[];let n=0;"
    "for(const r of rows){const at=r.lastIndexOf(' = '),key=r.slice(0,at),want=r.slice(at+3);"
    "const got=call(key);n++;if(got!==want)wrong.push(key+': '+got+', the row says '+want)}"
    "assert(n>0,'the rows are called');"
    "inert.queuedRows=rows.filter(r=>/^win queueMicrotask\\(\\)/.test(r)).length;"
    "assert(wrong.length===0,wrong.join('; '));";

/* A style that puts nothing: every property reads "" while the window lives. */
static bool door_no_style(void *opaque, const os64_html_node_t *element, os64_dom_computed_t *out)
{
    (void)opaque; (void)element; (void)out;
    return true;
}

static void door_inert_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorStore store = {0};
    DoorJar jar = {0};
    door_ranges = true;
    /* Only the page has randomness, so the retired frame's can only be its. */
    door_random = true;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door inert: parent");
    door_random = false;
    os64_dom_set_user_agent(page.binding, door_chrome_agent, NULL);
    const os64_html_node_t *one = door_find(page.document->document, "one");
    /* The frame has MediaSource, as Chrome's does, so its rows are called. */
    door_media_source = true;
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    door_media_source = false;
    os64_dom_set_user_agent(first.binding, door_chrome_agent, NULL);
    door_providers(first.binding, &store, &jar);
    DoorMeasure inner = {.view_w = 200, .view_h = 100};
    os64_dom_view_provider_t view = {.read = door_view, .opaque = &inner};
    os64_dom_set_view(first.binding, &view);
    os64_dom_set_geometry(first.binding, door_geometry, NULL);
    os64_dom_set_computed(first.binding, door_no_style, NULL);
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    door_check(c1 != NULL, "frames door inert: a same-origin child");
    /* The lists and the rows reach the script as JSON strings. */
    size_t cap = sizeof(door_inert_objects) + sizeof(door_inert_ctors) + 64;
    for (size_t i = 0; i < sizeof(door_inert_rows) / sizeof(door_inert_rows[0]); i++)
        cap += 2 * strlen(door_inert_rows[i]) + 4;
    char *rows = malloc(cap), *at = rows;
    if (!rows) abort();
    at += sprintf(at, "const objects='%s',ctors='%s',rows=[", door_inert_objects, door_inert_ctors);
    for (size_t i = 0; i < sizeof(door_inert_rows) / sizeof(door_inert_rows[0]); i++) {
        *at++ = '"';
        for (const char *c = door_inert_rows[i]; *c; c++) {
            if (*c == '"' || *c == '\\') *at++ = '\\';
            *at++ = *c;
        }
        *at++ = '"';
        *at++ = ',';
    }
    at += sprintf(at, "];");
    size_t length = strlen(rows) + sizeof(door_inert_take) + sizeof(door_inert_call);
    char *take = malloc(length), *call = malloc(length);
    if (!take || !call) abort();
    snprintf(take, length, "%s%s", rows, door_inert_take);
    snprintf(call, length, "%s%s", rows, door_inert_call);
    door_run(page.realm, take, "frames door inert: the frame's objects and constructors taken");
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, "frames door inert: the frame is removed");
    unsigned jar_sets = jar.sets;
    door_run(page.realm, call, "frames door inert: every row answers as Chrome 159 did");
    /* What the rows started (a fetch's rejection, a decode) settles. */
    for (unsigned turn = 0; turn < 3; turn++) {
        os64_dom_timer_fire(page.binding, UINT64_MAX / 2, &out);
        os64_dom_animation_fire(page.binding, UINT64_MAX / 2, 16667, &out);
        os64_dom_idle_run(page.binding, &out);
        while (os64_dom_media_fire(page.binding, &out) || os64_dom_view_step(page.binding, &out)) {
        }
    }
    /* An answer is not all a row is: none of the retired window's timers
     * or frames fires, its microtask runs (the engine row), its cookie
     * write reaches no jar, and its randomness is filled. */
    door_check(jar.sets == jar_sets, "frames door inert: the retired document's cookie reaches no jar");
    door_run(page.realm,
        "assert(inert.fired===0,'a retired window\\'s callback fired '+inert.fired+' times');"
        "assert(inert.queued===inert.queuedRows,'its microtasks ran '+inert.queued+' of '+inert.queuedRows);"
        "const r=inert.o.crypto.getRandomValues(new Uint8Array(16));"
        "assert(r.length===16&&r.some(b=>b!==0),'a retired window\\'s randomness is filled');"
        /* Its key is made too, from a live member's entropy, and its promise
         * answered: a key held by nothing the page keeps, so nothing is left
         * behind. */
        "const gk=inert.o.crypto.subtle.generateKey({name:'HMAC',hash:'SHA-256'},true,['sign']);"
        "assert(typeof gk.then==='function','a retired window\\'s generateKey answers a promise');",
        "frames door inert: what the rows did, beyond their answers");
    /* The quiet acts: a door answer each, and a retired registration each,
     * counted once and in the cluster. */
    uint64_t before = os64_dom_cluster_quiet_acts(page.cluster);
    door_run(page.realm,
        "const s=inert.o.screen;s.width;s.height;s.availTop;"
        "assert(inert.o.win.setTimeout(()=>{},0)===0,'a retired window\\'s timer is no timer');",
        "frames door inert: four members of a retired window");
    door_check(os64_dom_cluster_quiet_acts(page.cluster) == before + 4,
        "frames door inert: four quiet acts for four door answers");
    before = os64_dom_cluster_quiet_acts(page.cluster);
    door_run(page.realm, "setTimeout(dead,0);addEventListener('x',dead);addEventListener('x',dead);",
        "frames door inert: the page registers a retired function three times");
    door_check(os64_dom_cluster_quiet_acts(page.cluster) == before + 3,
        "frames door inert: three quiet acts for three registrations refused");
    door_run(page.realm,
        "removeEventListener('x',dead);inert.o.win.document;inert.o.win.onmessage=null;"
        "new inert.C.MutationObserver(()=>{});inert.o.walker.firstChild();"
        "inert.o.doc.createTreeWalker(inert.o.doc.body,1,{acceptNode:()=>1}).firstChild();"
        "inert.o.crypto.getRandomValues(new Uint8Array(1));"
        "assert(typeof inert.o.perf.now()==='number');"
        "assert(typeof inert.o.nav.platform==='string'&&typeof inert.o.nav.vendor==='string');",
        "frames door inert: removals, a read that asks no door, and members that go on");
    door_check(os64_dom_cluster_quiet_acts(page.cluster) == before + 3,
        "frames door inert: none is counted");
    /* A retired canvas's currentColor is the computed-style fallback's. */
    door_run(page.realm,
        "inert.o.ctx2d.fillStyle='#ff0000';inert.o.ctx2d.fillStyle='currentColor';"
        "assert(inert.o.ctx2d.fillStyle==='#000000','currentColor: '+inert.o.ctx2d.fillStyle);",
        "frames door inert: a retired canvas's currentColor");
    /* A retired range's rects: none, and one act for the member however
     * many nodes it selects. */
    before = os64_dom_cluster_quiet_acts(page.cluster);
    door_run(page.realm,
        "inert.o.range.selectNodeContents(inert.o.doc.body);"
        "assert(inert.o.range.getClientRects().length===0,'a retired range has rects');",
        "frames door inert: a retired range's rects");
    door_check(os64_dom_cluster_quiet_acts(page.cluster) == before + 1,
        "frames door inert: one quiet act for a range's rects");
    /* A retired window's request made after the removal and never opened:
     * send answers the row before the request's state is asked. */
    door_run(page.realm,
        "const u=new inert.C.XMLHttpRequest();let n='none';try{u.send()}catch(e){n=e.name}"
        "assert(n==='NetworkError','an unopened retired send: '+n);",
        "frames door inert: a retired window's request never opened");
    /* The retired realm's own code calling its window's members bare: the
     * call is taken, as Chrome 159 takes it (frames-f3 kit
     * chrome_f36_k4.txt, gtimer and gmicro), and the timer's delay, which
     * no capture would hold the settings for, never converted (timer.c
     * timer_set). */
    door_run(page.realm,
        "const gt=inert.o.win.Function('cb','delay','setTimeout(cb,delay);return \"set\"'),"
        "gm=inert.o.win.Function('cb','queueMicrotask(cb);return \"queued\"');"
        "let a,b,seen=0;try{a=gt(()=>{},{valueOf(){seen++;return 0}})}catch(e){a=e.name+': '+e.message}"
        "try{b=gm(()=>{})}catch(e){b=e.name+': '+e.message}"
        "assert(a==='set'&&b==='queued'&&seen===0,'bare: '+a+' / '+b+' / '+seen);",
        "frames door inert: the retired realm's code calls its window's members bare");
    /* Once the retired document's departure finishes its providers are
     * gone, and its geometry and computed style still answer their rows. */
    door_check(os64_dom_depart(first.binding, &out) == OS64_JS_OK &&
        os64_dom_depart_finish(first.binding, &out) == OS64_JS_OK,
        "frames door inert: the retired document's departure finishes");
    before = os64_dom_cluster_quiet_acts(page.cluster);
    door_run(page.realm,
        "const b=inert.o.doc.body;"
        "assert(b.offsetWidth===0&&b.offsetParent===null&&b.scrollLeft===0,'geometry: '+b.offsetWidth);"
        "assert(b.getClientRects().length===0&&b.getBoundingClientRect().width===0,'rects');"
        "assert(inert.o.win.getComputedStyle(b).getPropertyValue('color')==='','computed style');",
        "frames door inert: a departed document's geometry and computed style");
    door_check(os64_dom_cluster_quiet_acts(page.cluster) == before + 7,
        "frames door inert: a departed document's geometry is counted, once a member");
    /* The page's callback queued through the retired window's
     * queueMicrotask runs as the callback's window's, in its place among
     * the page's own, and what it throws is the page's to hear (frames-f3
     * kit chrome_f36w_mq.txt: MQ order, MQ throw). */
    door_run(page.realm,
        "globalThis.seen=[];inert.o.win.queueMicrotask(()=>seen.push('a'));queueMicrotask(()=>seen.push('b'));"
        "Promise.resolve().then(()=>seen.push('c'));",
        "frames door inert: a microtask through the retired window between the page's own");
    door_run(page.realm, "assert(seen.join('')==='abc','in order: '+seen.join(''));",
        "frames door inert: it ran, in its place");
    door_run(page.realm,
        "globalThis.heard='no';globalThis.onErr=e=>{heard=e.error instanceof Error?'page':"
        "e.error instanceof inert.x.Error?'frame':'other';e.preventDefault()};addEventListener('error',onErr);"
        "setTimeout(()=>inert.o.win.queueMicrotask(()=>{throw new Error('mq')}),0);",
        "frames door inert: a task queues a microtask through the retired window that throws");
    /* The page's task reports what its checkpoint threw, as a page's own
     * microtask's throw is reported. */
    door_check(os64_dom_timer_fire(page.binding, UINT64_MAX / 2, &out) && out.status == OS64_JS_EXCEPTION &&
        strstr(out.message, "mq") != NULL, "frames door inert: the throw is the page's task's failure");
    door_run(page.realm, "removeEventListener('error',onErr);assert(heard==='page','the page hears it: '+heard);",
        "frames door inert: the page's error event, with the page's Error");
    /* A second frame's code queues the page's callback and the frame is
     * removed in the same task. Its realm retires at the host's discard,
     * after the task, so the incumbent is live at the checkpoint and the
     * callback runs, through the retired window's queueMicrotask and
     * through a live one's: Firefox's answer, where Chrome 159 runs
     * neither (kit chrome_f36w_mq.txt, MQ incumbent ran and MQ incumbent
     * live target ran). DEBTS.md, "A frame removed by script stays a live
     * realm until its task ends", is the row this pins. */
    const os64_html_node_t *two = door_find(page.document->document, "two");
    os64_dom_child_t second = door_child(&page, &page.a, "https://a.test/second");
    os64_dom_context_t *c2 = os64_dom_context_create(page.cluster, page.context, second.binding, two, "second",
        &out).context;
    door_check(c2 != NULL, "frames door inert: a second child");
    door_run(page.realm,
        "globalThis.ran=[];const el=document.getElementById('two'),o=el.contentWindow;"
        "const call=o.Function('g','f','g.queueMicrotask(f)');"
        "call(inert.o.win,()=>ran.push('retired'));call(window,()=>ran.push('live'));el.remove();",
        "frames door inert: a frame queues the page's callbacks and is removed in the task");
    door_run(page.realm, "assert(ran.join()==='retired,live','both ran: '+ran.join());",
        "frames door inert: both run, the DEBTS row's answer and not Chrome's");
    door_check(os64_dom_context_discard(c2, 1, true, &out) == OS64_JS_OK, "frames door inert: the second is discarded");
    free(take);
    free(call);
    free(rows);
    door_run(page.realm,
        "delete globalThis.inert;delete globalThis.dead;delete globalThis.seen;delete globalThis.heard;"
        "delete globalThis.onErr;delete globalThis.ran;",
        "frames door inert: the page lets go");
    door_close(&page);
    door_ranges = false;
    door_check(settled(), "frames door inert: teardown returns every allocation");
}

/* Every element a 100 by 50 box, every Text one 40 by 10 rect, and every
 * property "100px": a measure that tells a live answer from a retired one. */
static bool door_box_geometry(void *opaque, const os64_html_node_t *node, os64_dom_geometry_t *out)
{
    (void)opaque; (void)node;
    *out = (os64_dom_geometry_t){.need = out->need, .boxed = true, .width = 100, .height = 50,
        .offset_width = 100, .offset_height = 50, .client_width = 100, .client_height = 50};
    return true;
}

static size_t door_box_text(void *opaque, const os64_html_node_t *node, size_t from, size_t to,
    double *out, size_t cap, os64_dom_geometry_stats_t *cost)
{
    (void)opaque; (void)node; (void)from; (void)to; (void)cost;
    if (cap < 1) return 1;
    out[0] = 0; out[1] = 0; out[2] = 40; out[3] = 10;
    return 1;
}

static bool door_box_style(void *opaque, const os64_html_node_t *element, os64_dom_computed_t *out)
{
    (void)opaque; (void)element;
    for (int32_t prop = 0; os64_dom_computed_put(out, prop, "100px", 5); prop++) {
    }
    return true;
}

static void door_box_measure(os64_dom_t *binding)
{
    os64_dom_set_geometry(binding, door_box_geometry, NULL);
    os64_dom_set_text_rects(binding, door_box_text, NULL);
    os64_dom_set_computed(binding, door_box_style, NULL);
}

/* What a removed frame's members measure is decided by where the measured
 * node lives: a Range the frame made over the page's nodes, an element the
 * frame made and the page adopted, the frame's getComputedStyle and
 * Element.prototype.getBoundingClientRect on the page's element, and a Range
 * the removed frame's constructor makes all measure the page's layout, while
 * the frame's own nodes measure nothing (frames-f3 kit chrome_f36b_r.txt,
 * the RR rows). A boundary set in another tree collapses the range there,
 * so a range's boundaries are one document's (RR range cross). */
static void door_departed_measure_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_ranges = true;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door measure: parent");
    os64_dom_child_t kid = door_child_showing(&page, &page.a, "https://a.test/first",
        "<!doctype html><body><div id=fbox>frame text</div></body>", NULL);
    door_box_measure(page.binding);
    door_box_measure(kid.binding);
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, kid.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    door_check(c1 != NULL, "frames door measure: a same-origin child");
    static const char rows[] =
        "globalThis.m={};const w=frames[0],fd=w.document,box=document.createElement('div');"
        "box.textContent='page text';document.body.append(box);"
        "const fbox=fd.getElementById('fbox'),ad=fd.createElement('div');document.body.append(ad);"
        "const rP=new w.Range();rP.selectNode(box);"
        "const rT=fd.createRange();rT.selectNodeContents(box.firstChild);"
        "const rF=new w.Range();rF.selectNode(fbox);"
        "const rX=new w.Range();rX.setStart(box,0);rX.setEnd(fbox,0);"
        "const bcr=w.Element.prototype.getBoundingClientRect,R=w.Range,gcs=w.getComputedStyle;"
        "m.rows={"
        "'range page bcr':()=>rP.getBoundingClientRect().width,"
        "'range page rects':()=>rP.getClientRects().length,"
        "'range page text rects':()=>rT.getClientRects().length,"
        "'range frame bcr':()=>rF.getBoundingClientRect().width,"
        "'range frame rects':()=>rF.getClientRects().length,"
        "'range cross':()=>rX.collapsed+' '+(rX.startContainer===fbox),"
        "'adopted bcr':()=>ad.getBoundingClientRect().width,"
        "'adopted offsetWidth':()=>ad.offsetWidth,"
        "'adopted page style':()=>getComputedStyle(ad).width,"
        "'adopted frame style':()=>gcs.call(w,ad).width,"
        "'frame style on page box':()=>gcs.call(w,box).width,"
        "'frame method on page box':()=>bcr.call(box).width,"
        "'frame element bcr':()=>fbox.getBoundingClientRect().width,"
        "'frame element style':()=>gcs.call(w,fbox).width,"
        "'range made after':()=>{const r=new R();r.selectNode(box);return r.getBoundingClientRect().width}};"
        "m.ask=()=>Object.keys(m.rows).map(k=>{let v;try{v=String(m.rows[k]())}catch(e){v='throws '+e.name}"
        "return k+' = '+v});"
        "m.check=(want,tag)=>{const got=m.ask(),w=want.split('; '),bad=got.filter((g,i)=>g!==w[i]);"
        "assert(bad.length===0&&got.length===w.length,tag+': '+bad.join('; '))};";
    door_run(page.realm, rows, "frames door measure: the frame's ranges, element and style taken");
    /* An element and the Text inside it: a rect each. */
    door_run(page.realm,
        "m.check('range page bcr = 100; range page rects = 2; range page text rects = 1; range frame bcr = 100; "
        "range frame rects = 2; range cross = true true; adopted bcr = 100; adopted offsetWidth = 100; "
        "adopted page style = 100px; adopted frame style = 100px; frame style on page box = 100px; "
        "frame method on page box = 100; frame element bcr = 100; frame element style = 100px; range made after = 100',"
        "'live');",
        "frames door measure: everything measures while the frame lives");
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, "frames door measure: the frame is removed");
    /* Retired: the page's nodes measure as before, the frame's nothing,
     * and only a read of the frame's own nodes is the retired window's
     * quiet act. */
    static const char retired[] =
        "range page bcr = 100; range page rects = 2; range page text rects = 1; range frame bcr = 0; "
        "range frame rects = 0; range cross = true true; adopted bcr = 100; adopted offsetWidth = 100; "
        "adopted page style = 100px; adopted frame style = 100px; frame style on page box = 100px; "
        "frame method on page box = 100; frame element bcr = 0; frame element style = ; range made after = 100";
    char check[2048];
    snprintf(check, sizeof(check), "m.check('%s','retired');", retired);
    uint64_t before = os64_dom_cluster_quiet_acts(page.cluster);
    door_run(page.realm, check, "frames door measure: retired, the page's nodes still measure");
    door_check(os64_dom_cluster_quiet_acts(page.cluster) == before + 4,
        "frames door measure: retired, a quiet act for each read of the frame's own nodes");
    /* Departed: the frame's providers are gone, and the answers stay. */
    door_check(os64_dom_depart(kid.binding, &out) == OS64_JS_OK &&
        os64_dom_depart_finish(kid.binding, &out) == OS64_JS_OK,
        "frames door measure: the frame's departure finishes");
    door_run(page.realm, check, "frames door measure: departed, the page's nodes still measure");
    door_run(page.realm, "delete globalThis.m;", "frames door measure: the rows go");
    door_close(&page);
    door_ranges = false;
    door_check(settled(), "frames door measure: teardown returns every allocation");
}

/* A document a frame made (DOMImplementation) is opened, written and closed
 * after the frame is removed, as while it lived, and an XML one throws
 * InvalidStateError from all four whoever owns it (frames-f3 kit
 * chrome_f36b_m.txt, the ML and MR rows). The departed rows are yonder's own
 * step past the capture: the frame's departure finished, the same answers,
 * and what the writes left open is returned at teardown. */
static void door_made_departed_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door made: parent");
    os64_dom_child_t kid = door_child_showing(&page, &page.a, "https://a.test/first",
        "<!doctype html><body>frame</body>", NULL);
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, kid.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    door_check(c1 != NULL, "frames door made: a same-origin child");
    static const char rows[] =
        "globalThis.m={};const impl=frames[0].document.implementation;"
        "m.make=()=>({xml:impl.createDocument(null,'x',null),html:impl.createHTMLDocument('t'),"
        "xml2:impl.createDocument(null,'x',null),html2:impl.createHTMLDocument('t')});"
        "m.ask=d=>{const r={"
        "'xml open':()=>{const v=d.xml.open();return v===d.xml?'itself':v},"
        "'xml write':()=>d.xml.write('<p>w</p>'),"
        "'xml writeln':()=>d.xml2.writeln('<p>w</p>'),"
        "'xml close':()=>d.xml2.close(),"
        "'html open':()=>{const v=d.html.open();return v===d.html?'itself':v},"
        "'html write':()=>d.html.write('<p id=w>w</p>'),"
        "'html written':()=>d.html.getElementById('w')?'yes':'no',"
        "'html close':()=>d.html.close(),"
        "'html2 write unopened':()=>d.html2.write('<p id=v>v</p>'),"
        "'html2 written':()=>d.html2.getElementById('v')?'yes':'no'};"
        "return Object.keys(r).map(k=>{let v;try{v=r[k]();v=v===undefined?'undefined':String(v)}"
        "catch(e){v='throws '+e.name}return k+' = '+v})};"
        "m.want='xml open = throws InvalidStateError; xml write = throws InvalidStateError; "
        "xml writeln = throws InvalidStateError; xml close = throws InvalidStateError; "
        "html open = itself; html write = undefined; html written = yes; html close = undefined; "
        "html2 write unopened = undefined; html2 written = yes';"
        "m.check=(d,tag)=>{const got=m.ask(d),w=m.want.split('; '),bad=got.filter((g,i)=>g!==w[i]);"
        "assert(bad.length===0&&got.length===w.length,tag+': '+bad.join('; '))};"
        "m.check(m.make(),'ML');m.gone=m.make();m.late=m.make();";
    door_run(page.realm, rows, "frames door made: the ML rows while the frame lives");
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, "frames door made: the frame is removed");
    door_run(page.realm, "m.check(m.gone,'MR');", "frames door made: the MR rows once the frame is removed");
    door_check(os64_dom_depart(kid.binding, &out) == OS64_JS_OK &&
        os64_dom_depart_finish(kid.binding, &out) == OS64_JS_OK,
        "frames door made: the frame's departure finishes");
    /* An open stream left on m.late's html2 for teardown to return. */
    door_run(page.realm, "m.check(m.late,'departed');m.late.html2.write('<p>open');",
        "frames door made: the same answers once the departure has finished");
    door_close(&page);
    door_check(settled(), "frames door made: teardown returns every allocation");
}

/* F3.7's second half: a member taken from another same-origin window acts
 * on, and makes what it makes in, its receiver's window; and a Storage
 * whose window has gone refuses with a SecurityError. */
static void door_receiver_window_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorStore store = {0};
    DoorJar jar = {0};
    door_ranges = true;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door receivers 2: parent");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    /* A child in quirks mode, so scrollingElement tells the windows apart. */
    os64_dom_child_t first = door_child_showing(&page, &page.a, "https://a.test/first",
        "<html><head><title>child</title></head><body><p id=inside>inside</p></body></html>", NULL);
    door_providers(first.binding, &store, &jar);
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding, one, "first", &out).context;
    door_check(c1 != NULL, "frames door receivers 2: a same-origin child");
    /* Two views, so a media query tells the windows apart. */
    DoorMeasure top = {.document = page.document, .view_w = 100, .view_h = 50};
    DoorMeasure inner = {.view_w = 200, .view_h = 100};
    os64_dom_view_provider_t view = {.read = door_view, .opaque = &top};
    os64_dom_set_view(page.binding, &view);
    view.opaque = &inner;
    os64_dom_set_view(first.binding, &view);
    os64_dom_set_geometry(page.binding, door_geometry, NULL);
    os64_dom_set_geometry(first.binding, door_geometry, NULL);
    door_run(page.realm,
        "const f=frames[0],P=f.Performance.prototype;"
        "P.mark.call(performance,'f37');"
        "assert(performance.getEntriesByName('f37').length===1&&f.performance.getEntriesByName('f37').length===0,"
        "'the frame\\'s mark records in the page\\'s buffer');"
        "assert(performance.getEntriesByName('f37')[0] instanceof PerformanceMark,'a mark of the page\\'s');"
        "assert(Object.getOwnPropertyDescriptor(P,'timeOrigin').get.call(performance)===performance.timeOrigin,"
        "'timeOrigin');"
        "assert(typeof P.now.call(performance)==='number','now');"
        "Performance.prototype.mark.call(f.performance,'back');"
        "assert(f.performance.getEntriesByName('back').length===1&&performance.getEntriesByName('back').length===0,"
        "'the page\\'s mark records in the frame\\'s');"
        "let e;try{P.now.call({})}catch(x){e=x}assert(e&&e.name==='TypeError','a plain object is refused');",
        "frames door receivers 2: Performance, both ways");
    /* Whose realm a member makes what it hands back in, and what it throws
     * in: Chrome 159's rows (the kit's chrome_f37r.txt) are the answers. */
    door_run(page.realm,
        "const f=frames[0],P=f.Performance.prototype,mine=(v,C,T)=>v instanceof C&&!(v instanceof T);"
        "assert(mine(P.getEntries.call(performance),Array,f.Array),'getEntries makes the page\\'s Array');"
        "assert(mine(P.getEntriesByType.call(performance,'mark'),Array,f.Array),'getEntriesByType');"
        "assert(mine(P.getEntriesByType.call(performance,'nothing'),Array,f.Array),'an unknown type\\'s empty Array');"
        "assert(mine(P.getEntriesByName.call(performance,'f37'),Array,f.Array),'getEntriesByName');"
        "assert(mine(Performance.prototype.getEntries.call(f.performance),f.Array,Array),'and the frame\\'s');"
        "const m=P.mark.call(performance,'made',{detail:{a:1}});"
        "assert(mine(m.detail,Object,f.Object),'a mark\\'s detail is copied into the page\\'s realm');"
        "assert(mine(performance.getEntriesByName('made')[0].detail,Object,f.Object),'the buffer holds the page\\'s');"
        "assert(mine(P.measure.call(performance,'span',{start:0,end:1,detail:{b:2}}).detail,Object,f.Object),"
        "'a measure\\'s detail');"
        "assert(mine(P.toJSON.call(performance),f.Object,Object),'toJSON\\'s object is the member\\'s own, as Chrome\\'s');"
        "let e;try{P.mark.call(performance,'navigationStart')}catch(x){e=x}"
        "assert(e&&e.name==='SyntaxError'&&e instanceof f.DOMException,'what mark throws is the member\\'s own');",
        "frames door receivers 2: Performance makes in the receiver's realm, throws in its own");
    door_run(page.realm,
        "const f=frames[0],mine=(v,C,T)=>v instanceof C&&!(v instanceof T),r=document.createRange();"
        "const box=document.createElement('div');document.body.append(box);r.selectNode(box);"
        "assert(mine(f.Range.prototype.getClientRects.call(r),DOMRectList,f.DOMRectList),'getClientRects');"
        "assert(mine(f.Range.prototype.getBoundingClientRect.call(r),DOMRect,f.DOMRect),'getBoundingClientRect');"
        "const fr=f.document.createRange();fr.selectNode(f.document.body.firstChild);"
        "assert(mine(Range.prototype.getClientRects.call(fr),f.DOMRectList,DOMRectList),'and the frame\\'s');"
        "box.remove();"
        "const s=f.getComputedStyle.call(window,document.body);"
        "assert(Object.getPrototypeOf(s)===Object.getPrototypeOf(getComputedStyle(document.body)),"
        "'getComputedStyle makes the page\\'s declaration');"
        "const D=f.Document.prototype;let e;try{D.createEvent.call(document,'Nope')}catch(x){e=x}"
        "assert(e&&e.name==='NotSupportedError'&&e instanceof f.DOMException&&!(e instanceof DOMException),"
        "'what createEvent throws is the member\\'s own');"
        "e=undefined;try{D.createEvent.call(document)}catch(x){e=x}"
        "assert(e instanceof f.TypeError&&!(e instanceof TypeError),'its missing name too');"
        "e=undefined;try{f.structuredClone.call(window,()=>{})}catch(x){e=x}"
        "assert(e&&e.name==='DataCloneError'&&e instanceof DOMException&&!(e instanceof f.DOMException),"
        "'structuredClone\\'s DataCloneError is the receiver\\'s, as Chrome\\'s');",
        "frames door receivers 2: rects, a computed style, and what makers throw");
    door_run(page.realm,
        "const f=frames[0],D=f.SubtleCrypto.prototype.digest;"
        "const p=D.call(crypto.subtle,'SHA-256',new Uint8Array(1));"
        "assert(p instanceof Promise&&!(p instanceof f.Promise),'the promise is the page\\'s');"
        "const q=SubtleCrypto.prototype.digest.call(f.crypto.subtle,'SHA-256',new Uint8Array(1));"
        "assert(q instanceof f.Promise&&!(q instanceof Promise),'and the frame\\'s');"
        "const r=D.call({},'SHA-256',new Uint8Array(1));"
        "assert(r instanceof f.Promise,'a plain object is refused by the frame\\'s own promise');",
        "frames door receivers 2: SubtleCrypto's methods, both ways");
    door_run(page.realm,
        "const f=frames[0],D=f.Document.prototype;"
        "const e=D.createEvent.call(document,'Event');"
        "assert(e instanceof Event&&!(e instanceof f.Event),'createEvent makes the page\\'s event');"
        "assert(Document.prototype.createEvent.call(f.document,'Event') instanceof f.Event,'and the frame\\'s');"
        "const r=D.createRange.call(document);"
        "assert(r instanceof Range&&!(r instanceof f.Range)&&r.startContainer===document,'createRange');"
        "const c=f.Range.prototype.cloneRange.call(r);"
        "assert(c instanceof Range&&!(c instanceof f.Range),'cloneRange');"
        "const w=D.createTreeWalker.call(document,document.body);"
        "assert(w instanceof TreeWalker&&!(w instanceof f.TreeWalker),'createTreeWalker');"
        "assert(f.TreeWalker.prototype.nextNode.call(w)===document.body.firstChild,'the walker walks the page');"
        "const s=Object.getOwnPropertyDescriptor(Document.prototype,'scrollingElement').get;"
        "assert(f.document.scrollingElement===f.document.body&&s.call(f.document)===f.document.body,"
        "'the page\\'s scrollingElement getter reads the frame\\'s document in its own (quirks) mode');"
        "let x;try{D.createEvent.call({},'Event')}catch(y){x=y}assert(x&&x.name==='TypeError','a plain object');",
        "frames door receivers 2: a document's makers, both ways");
    door_run(page.realm,
        "const f=frames[0];"
        "const q='(min-width: 150px)',m=f.matchMedia.call(window,q);"
        "assert(m instanceof MediaQueryList&&!(m instanceof f.MediaQueryList),'the page\\'s list');"
        "assert(m.matches===false&&f.matchMedia(q).matches===true,'judged against the page\\'s view');"
        "assert(Object.getOwnPropertyDescriptor(f.MediaQueryList.prototype,'matches').get.call(m)===false,"
        "'the frame\\'s matches getter reads the page\\'s list against the page\\'s view');"
        "f.EventTarget.prototype.addEventListener.call(m,'change',()=>{});"
        "const n=matchMedia.call(f,q);assert(n instanceof f.MediaQueryList&&n.matches===true,'and the frame\\'s');"
        "assert(Object.getOwnPropertyDescriptor(MediaQueryList.prototype,'matches').get.call(n)===true,"
        "'the page\\'s getter on the frame\\'s list');"
        "const c=f.structuredClone.call(window,{a:[1]});"
        "assert(c.a[0]===1&&c instanceof Object&&!(c instanceof f.Object)&&c.a instanceof Array,"
        "'structuredClone copies into the page\\'s realm');"
        "assert(structuredClone.call(f,{}) instanceof f.Object,'and into the frame\\'s');"
        "f.localStorage.setItem('k','1');globalThis.ls=f.localStorage;",
        "frames door receivers 2: matchMedia and structuredClone, both ways");
    door_run(page.realm, "const f=frames[0];"
        "globalThis.gone={h:f.history,sel:f.getSelection(),cr:f.crypto,perf:f.performance,d:f.document,"
        "rng:f.document.createRange(),R:f.Range,A:f.Array};"
        "globalThis.kept={push:f.History.prototype.pushState,st:f.setTimeout,ct:f.clearTimeout,"
        "now:f.Performance.prototype.now,mm:f.matchMedia,gcs:f.getComputedStyle};",
        "frames door receivers 2: the page keeps the frame's objects");
    door_run(page.realm, "document.getElementById('one').remove();", "frames door receivers 2: the frame is removed");
    door_check(os64_dom_context_discard(c1, 1, true, &out) == OS64_JS_OK, "frames door receivers 2: discard");
    /* MEMBERS KEPT FROM A REMOVED FRAME, CALLED ON THE PAGE'S OBJECTS (the
     * kit's chrome_f37k.txt, context K). `kept.push.call(history, ...)`
     * goes through the removed frame's own Function.prototype.call, so the
     * realm current before the member runs is the frame's, retired: the
     * receiver's tripwire and member_access ask it the origin question and
     * are answered, as Chrome 159 answers them, after the discard and after
     * the departure has finished. */
    static const char kKeptCalls[] =
        "kept.push.call(history,{kept:N},'');assert(history.state.kept===N,'pushState acts on the page');"
        "const id=kept.st.call(window,()=>{},1000);assert(typeof id==='number','setTimeout on the page');"
        "kept.ct.call(window,id);"
        "assert(typeof kept.now.call(performance)==='number','Performance.now on the page\\'s');"
        "assert(kept.mm.call(window,'(min-width: 50px)').matches===true,'matchMedia on the page');"
        "assert(Object.getPrototypeOf(kept.gcs.call(window,document.body))==="
        "Object.getPrototypeOf(getComputedStyle(document.body)),'getComputedStyle makes the page\\'s declaration');";
    char kept_script[sizeof kKeptCalls + 32];
    snprintf(kept_script, sizeof kept_script, "{const N=1;%s}", kKeptCalls);
    door_run(page.realm, kept_script, "frames door receivers 2: a removed frame's kept members act on the page");
    door_check(os64_dom_depart_finish(first.binding, &out) == OS64_JS_OK,
        "frames door receivers 2: the departure finishes");
    snprintf(kept_script, sizeof kept_script, "{const N=2;%s}", kKeptCalls);
    door_run(page.realm, kept_script,
        "frames door receivers 2: a removed frame's kept members act on the page, the departure finished");
    // Chrome 159's answers for the page's own members on a removed frame's
    // objects, the departure finished (the kit's chrome_f37r.txt, D rows).
    // The rows where yonder answers otherwise are DEBTS' (§ F3.7).
    door_run(page.realm,
        "const G=(o,n)=>{for(;o;o=Object.getPrototypeOf(o)){const d=Object.getOwnPropertyDescriptor(o,n);if(d)return d.get;}};"
        "denied(()=>History.prototype.pushState.call(gone.h,null,'','?y'));"
        "assert(G(Selection.prototype,'rangeCount').call(gone.sel)===0,'the Selection answers');"
        "assert(G(Crypto.prototype,'subtle').call(gone.cr)!==undefined,'the crypto answers');"
        "assert(typeof Performance.prototype.now.call(gone.perf)==='number','the Performance answers');"
        "const c=Range.prototype.cloneRange.call(gone.rng);"
        "assert(c instanceof gone.R&&!(c instanceof Range),'a Range is cloned in the frame\\'s realm');"
        "const m=Document.prototype.createRange.call(gone.d);"
        "assert(m instanceof gone.R&&!(m instanceof Range),'and made in it');"
        "assert(Performance.prototype.getEntries.call(gone.perf) instanceof gone.A,'its entries are the frame\\'s');"
        "let x;try{Document.prototype.createEvent.call(gone.d,'Nope')}catch(y){x=y}"
        "assert(x instanceof DOMException&&x.name==='NotSupportedError','a maker throws in its own realm');",
        "frames door receivers 2: a removed frame's objects, the departure finished");
    door_run(page.realm,
        "denied(()=>ls.getItem('k'));denied(()=>Storage.prototype.setItem.call(ls,'k','2'));denied(()=>ls.length);",
        "frames door receivers 2: a removed frame's Storage refuses with a SecurityError");
    door_close(&page);
    door_ranges = false;
    door_check(settled(), "frames door receivers 2: teardown returns every allocation");
}

/* A script named by `address`, as a host names one it fetched, that
 * throws: what onerror heard of it must satisfy `heard` (a JS expression
 * over `heardError`). */
static void door_thrown(os64_dom_t *binding, os64_js_realm_t *realm, const char *address, const char *heard,
    const char *what)
{
    door_run(realm, "globalThis.heardError='';onerror=m=>{heardError=String(m)};", what);
    char name[64];
    door_check(os64_dom_script_name(binding, address, name, sizeof(name)), what);
    static const char thrower[] = "throw new Error('t31')";
    os64_js_outcome_t out;
    os64_js_realm_run(realm, thrower, strlen(thrower), name, &out);
    door_check(os64_dom_script_ended(binding, address, &out), what);
    char body[256];
    snprintf(body, sizeof(body), "assert(%s,heardError);", heard);
    door_run(realm, body, what);
}

/* F3.1: what a document says of its own origin, and every check judged by
 * it, is the origin it was bound with, whatever its address says. An
 * about:blank of the parent's origin answers as the parent; a document of
 * an opaque origin at a tuple address answers as an opaque one, and is
 * refused storage and cookies; the parent, a root, is unchanged. */
static void door_origin_cases(door_settled_fn settled)
{
    static const char blank_html[] = "<html><head></head><body></body></html>";
    door_blobs = os64_dom_blob_store_new(OS64_DOM_BLOB_STORE_MAX);
    door_media_source = true;
    DoorPage page;
    door_check(door_blobs && door_open(&page, true, true) && door_root(&page), "frames door origin: parent");
    way_origin_t opaque;
    door_check(os64_dom_cluster_opaque_origin(page.cluster, &opaque), "frames door origin: an opaque origin");
    os64_dom_child_t blank = door_child_showing(&page, &page.a, "about:blank", blank_html, NULL);
    os64_dom_child_t sandboxed = door_child_showing(&page, &opaque, "https://a.test/child", blank_html, NULL);
    door_check(blank.state == OS64_DOM_CHILD_ACTIVE && sandboxed.state == OS64_DOM_CHILD_ACTIVE,
        "frames door origin: two children");
    os64_js_outcome_t out;
    os64_dom_context_result_t c1 = os64_dom_context_create(page.cluster, page.context, blank.binding,
        door_find(page.document->document, "one"), "", &out);
    os64_dom_context_result_t c2 = os64_dom_context_create(page.cluster, page.context, sandboxed.binding,
        door_find(page.document->document, "two"), "", &out);
    door_check(c1.context && c2.context, "frames door origin: two contexts");
    DoorStore parent_store = {0}, blank_store = {0}, sandboxed_store = {0};
    DoorJar parent_jar = {0}, blank_jar = {0}, sandboxed_jar = {0};
    door_providers(page.binding, &parent_store, &parent_jar);
    door_providers(blank.binding, &blank_store, &blank_jar);
    door_providers(sandboxed.binding, &sandboxed_store, &sandboxed_jar);

    door_run(page.realm,
        "assert(self.origin==='https://a.test',self.origin);assert(document.domain==='a.test',document.domain);"
        "localStorage.setItem('p','1');"
        "assert(URL.createObjectURL(new Blob(['x'])).startsWith('blob:https://a.test/'),'blob');"
        "assert(URL.createObjectURL(new MediaSource()).startsWith('blob:https://a.test/'),'media source');"
        "assert(document.cookie==='k=v','cookie');"
        "assert(Object.prototype.toString.call(document.getElementById('one').contentDocument)==="
        "'[object HTMLDocument]','a frame\\'s document');",
        "frames door origin: the root answers as before");
    door_check(!strcmp(parent_store.origin, "https://a.test"), "frames door origin: the root's storage key");

    door_run(blank.realm,
        "assert(self.origin==='https://a.test',self.origin);assert(location.origin==='null','its address');"
        "assert(document.domain==='a.test',document.domain);document.domain='a.test';"
        "localStorage.setItem('k','1');sessionStorage.setItem('k','1');"
        "assert(URL.createObjectURL(new Blob(['x'])).startsWith('blob:https://a.test/'),'blob');"
        "assert(URL.createObjectURL(new MediaSource()).startsWith('blob:https://a.test/'),'media source');"
        "assert(new Request('https://a.test/r',{referrer:'https://a.test/from'}).referrer==="
        "'https://a.test/from','same origin referrer');"
        "assert(new Request('https://a.test/r',{referrer:'https://b.test/from'}).referrer==='about:client',"
        "'another origin\\'s');"
        "assert(document.cookie==='k=v','cookie');document.cookie='x=1';",
        "frames door origin: an about:blank answers with its parent's origin");
    door_check(!strcmp(blank_store.origin, "https://a.test") && blank_jar.gets == 1 && blank_jar.sets == 1,
        "frames door origin: an about:blank's storage key and cookies are its parent's origin's");
    door_thrown(blank.binding, blank.realm, "https://a.test/s.js", "heardError.indexOf('t31')>=0",
        "frames door origin: an about:blank hears its parent origin's script unmuted");

    door_run(sandboxed.realm,
        "assert(self.origin==='null',self.origin);assert(location.origin==='https://a.test','its address');"
        "assert(document.domain==='',document.domain);denied(()=>{document.domain='a.test'});"
        "denied(()=>localStorage);denied(()=>sessionStorage);"
        "assert(URL.createObjectURL(new Blob(['x'])).startsWith('blob:null/'),'blob');"
        "assert(URL.createObjectURL(new MediaSource()).startsWith('blob:null/'),'media source');"
        "assert(new Request('https://a.test/r',{referrer:'https://a.test/from'}).referrer==='about:client',"
        "'its address\\'s origin is another');"
        "denied(()=>document.cookie);denied(()=>{document.cookie='x=1'});"
        "assert(document.implementation.createHTMLDocument('').cookie==='','a document with no window first');",
        "frames door origin: a document of an opaque origin at a tuple address answers as opaque");
    door_check(sandboxed_store.asked == 0 && sandboxed_jar.gets == 0 && sandboxed_jar.sets == 0,
        "frames door origin: an opaque origin asks no store and no jar");
    door_thrown(sandboxed.binding, sandboxed.realm, "https://a.test/s.js", "heardError==='Script error.'",
        "frames door origin: an opaque origin hears its address origin's script muted");
    door_run(page.realm, "globalThis.heardFrom=[];addEventListener('message',e=>heardFrom.push(e.origin));",
        "frames door origin: the root listens");
    door_run(blank.realm, "parent.postMessage('b','*');", "frames door origin: the about:blank posts");
    door_run(sandboxed.realm, "parent.postMessage('s','*');", "frames door origin: the opaque document posts");
    for (unsigned fired = 0; fired < 8 && os64_dom_message_fire(page.binding, &out); fired++) {}
    door_run(page.realm, "assert(heardFrom.join()==='https://a.test,null',heardFrom.join());",
        "frames door origin: a message carries its document's origin");
    door_close(&page);
    door_media_source = false;
    os64_dom_blob_store_free(door_blobs);
    door_blobs = NULL;
    door_check(settled(), "frames door origin: teardown returns every allocation");
}

/* The opaque origins that keep storage: a file document's, as other
 * browsers give it, and an about:blank's that inherits one; and those that
 * do not, a data: document's and one with no file mark. */
static void door_file_origin_cases(door_settled_fn settled)
{
    static const char blank_html[] = "<html><head></head><body></body></html>";
    DoorPage page;
    door_check(door_open_at(&page, true, true, door_parent_html, NULL, NULL, "file:///root.html") && door_root(&page),
        "frames door file origin: a file root");
    door_check(page.root.opaque && page.root.file, "frames door file origin: its token keeps the file mark");
    way_origin_t data;
    way_origin_of("data:text/html,x", 0, &data);
    door_check(data.opaque && !data.file && os64_dom_cluster_opaque_origin_for(page.cluster, &data, &data) &&
        !data.file, "frames door file origin: a data: token has no file mark");
    os64_dom_child_t blank = door_child_showing(&page, &page.root, "about:blank", blank_html, NULL);
    os64_dom_child_t of_data = door_child_showing(&page, &data, "data:text/html,x", blank_html, NULL);
    door_check(blank.state == OS64_DOM_CHILD_ACTIVE && of_data.state == OS64_DOM_CHILD_ACTIVE,
        "frames door file origin: two children");
    DoorStore root_store = {0}, blank_store = {0}, data_store = {0};
    DoorJar root_jar = {0}, blank_jar = {0}, data_jar = {0};
    door_providers(page.binding, &root_store, &root_jar);
    door_providers(blank.binding, &blank_store, &blank_jar);
    door_providers(of_data.binding, &data_store, &data_jar);
    static const char keeps[] =
        "assert(self.origin==='null',self.origin);"
        "localStorage.setItem('f','1');assert(localStorage.getItem('f')==='1','kept');"
        "sessionStorage.setItem('f','1');document.cookie;document.cookie='a=1';";
    door_run(page.realm, keeps, "frames door file origin: a file root keeps storage and cookies");
    door_run(blank.realm, keeps, "frames door file origin: and so does its about:blank");
    door_check(root_store.asked == 0 && blank_store.asked == 0,
        "frames door file origin: in memory alone, asking no store");
    door_run(of_data.realm, "denied(()=>localStorage);denied(()=>document.cookie);",
        "frames door file origin: a data: document is refused both");
    door_check(data_store.asked == 0 && data_jar.gets == 0, "frames door file origin: a data: document asks nothing");
    door_close(&page);
    door_check(settled(), "frames door file origin: teardown returns every allocation");
}

/* A born about:blank that touched storage, kept for its parent origin's
 * first document: the area, which a keep does not remake, is keyed by the
 * origin both documents are bound with from the first touch, so the kept
 * window reads its origin's store and not a map of an opaque key's. */
static void door_origin_keep_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_check(door_open(&page, true, true) && door_root(&page), "frames door origin keep: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door origin keep: an initial context");
    DoorStore store = {0};
    DoorJar jar = {0};
    door_providers(blank.child.binding, &store, &jar);
    door_run(blank.child.realm, "localStorage.setItem('born','1');",
        "frames door origin keep: the born about:blank touches storage");
    door_check(!strcmp(store.origin, "https://a.test"), "frames door origin keep: as its parent's origin");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    os64_html_parser_t *parser = door_arrival_parser(blank.document);
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door origin keep: the keep");
    door_arrival_feed(parser, door_arrived_html);
    door_run(blank.child.realm,
        "assert(self.origin==='https://a.test','its origin');"
        "assert(localStorage.getItem('born')==='1','the same area');",
        "frames door origin keep: the kept window reads the same area, its origin's");
    door_close(&page);
    door_check(settled(), "frames door origin keep: teardown returns every allocation");
}

/* HTMLDocument and XMLDocument, and object's and embed's members (probe
 * 2's first block and its kinds rows, as Chrome 159 answers them). */
static void door_kinds_cases(door_settled_fn settled)
{
    DoorPage page;
    door_check(door_open(&page, true, true), "frames door kinds: a page");
    door_run(page.realm,
        "const t=o=>Object.prototype.toString.call(o).slice(8,-1);"
        "assert(t(document)==='HTMLDocument'&&document instanceof HTMLDocument&&!(document instanceof XMLDocument),"
        "'the window\\'s');"
        "assert(document.constructor.name==='HTMLDocument','constructor');"
        "const chain=[];for(let p=Object.getPrototypeOf(document);p!==Node.prototype;p=Object.getPrototypeOf(p))"
        "chain.push(p.constructor.name);assert(chain.join('>')==='HTMLDocument>Document',chain.join('>'));"
        "assert(Object.getOwnPropertyNames(HTMLDocument.prototype).join()==='constructor','HTMLDocument own');"
        "assert(Object.getOwnPropertyNames(XMLDocument.prototype).join()==='constructor','XMLDocument own');"
        "assert(Object.getPrototypeOf(XMLDocument.prototype)===Document.prototype&&"
        "Object.getPrototypeOf(HTMLDocument)===Document&&HTMLDocument.length===0,'levels');"
        "for(const I of [HTMLDocument,XMLDocument]){let e;try{new I()}catch(x){e=x}"
        "assert(e instanceof TypeError,'illegal '+I.name)}"
        "assert(t(document.implementation.createHTMLDocument(''))==='HTMLDocument','createHTMLDocument');"
        "assert(t(new DOMParser().parseFromString('<p>','text/html'))==='HTMLDocument','DOMParser');"
        "assert(t(Document.parseHTMLUnsafe('<p>'))==='HTMLDocument','parseHTMLUnsafe');"
        "assert(t(document.createElement('template').content.ownerDocument)==='HTMLDocument','template');"
        "assert(t(document.implementation.createDocument(null,''))==='XMLDocument','createDocument');"
        "assert(t(document.implementation.createDocument('http://www.w3.org/1999/xhtml','html'))==='XMLDocument',"
        "'createDocument xhtml');"
        "assert(t(new Document())==='Document','new Document');"
        "function F(){}F.prototype=1;const made=Reflect.construct(Document,[],F);"
        "assert(Object.getPrototypeOf(made)===Document.prototype&&t(made)==='Document',"
        "'a new.target with no object prototype gives Document\\'s');"
        "function G(){}const given=Reflect.construct(Document,[],G);"
        "assert(Object.getPrototypeOf(given)===G.prototype,'an object prototype is taken');",
        "frames door kinds: HTMLDocument and XMLDocument");
    door_run(page.realm,
        "const t=o=>Object.prototype.toString.call(o).slice(8,-1);"
        "const o=document.createElement('object'),m=document.createElement('embed');"
        "assert(t(o)==='HTMLObjectElement'&&t(m)==='HTMLEmbedElement'&&o instanceof HTMLElement,'kinds');"
        "assert(o.contentDocument===null&&o.contentWindow===null&&o.getSVGDocument()===null&&"
        "m.getSVGDocument()===null,'nothing held');"
        "o.data='x.svg';assert(o.data==='https://a.test/x.svg'&&o.getAttribute('data')==='x.svg','data');"
        "o.type='image/svg+xml';o.name='n';o.useMap='#m';o.width='10';o.height='20';"
        "assert(o.getAttribute('usemap')==='#m'&&o.type==='image/svg+xml'&&o.name==='n'&&o.width==='10'&&"
        "o.height==='20','object reflections');"
        "m.src='p.bin';assert(m.src==='https://a.test/p.bin','src');m.type='t';m.width='1';m.height='2';"
        "assert(m.getAttribute('type')==='t'&&m.width==='1'&&m.height==='2','embed reflections');"
        "const get=(I,n)=>Object.getOwnPropertyDescriptor(I.prototype,n).get;"
        "for(const f of [()=>get(HTMLObjectElement,'contentDocument').call(m),"
        "()=>HTMLEmbedElement.prototype.getSVGDocument.call(document.body),"
        "()=>get(HTMLEmbedElement,'src').call(o),()=>get(HTMLObjectElement,'data').call(m)]){"
        "let e;try{f()}catch(x){e=x}assert(e instanceof TypeError,'brand '+f)}",
        "frames door kinds: object and embed");
    door_close(&page);
    door_check(door_open(&page, false, true), "frames door kinds: a page with the switch off");
    door_run(page.realm,
        "for(const n of ['HTMLDocument','XMLDocument','HTMLObjectElement','HTMLEmbedElement'])"
        "assert(!(n in window),n);"
        "const d=Object.getPrototypeOf(document);"
        "assert(Object.getOwnPropertyNames(d).length===0&&'createElement' in Object.getPrototypeOf(d),"
        "'the level is still there');"
        "const o=document.createElement('object');"
        "assert(!('contentDocument' in o)&&!('data' in o)&&!('getSVGDocument' in document.createElement('embed')),"
        "'no members');",
        "frames door kinds: the switch takes the names and members, not the levels");
    door_close(&page);
    door_check(settled(), "frames door kinds: teardown returns every allocation");
}

/* The born about:blank of door_blank with a fallback base of its own:
 * `base` handed as the host hands an inheriting document its creator's
 * base (os64_dom_options_t.base_url); NULL hands none. */
static DoorBlank door_blank_based(DoorPage *page, const char *frame, const char *base)
{
    DoorBlank b = {0};
    DoorDocument d = door_parse(door_blank_html);
    b.document = d.document;
    os64_dom_options_t options = door_options("about:blank", page->modern);
    options.base_url = base;
    options.readiness = OS64_DOM_COMPLETE;
    os64_dom_installation_t installation = door_installation();
    os64_js_outcome_t out;
    b.child = os64_dom_create_child_with_origin(page->cluster, d.document, d.state, &options, &installation,
        &page->a, &out);
    door_unconsumed(&d, b.child.consumed);
    if (b.child.state == OS64_DOM_CHILD_ACTIVE)
        b.context = os64_dom_context_create_initial(page->cluster, page->context, b.child.binding,
            door_find(page->document->document, frame), frame, &out).context;
    return b;
}

/* What a document resolves against before its own `<base href>` (HTML's
 * fallback base URL): its address, or the base the host handed it, which
 * every reader and resolver in the binding takes while location and the
 * document's URL still read the address; and the keep, which gives the
 * window the arrival's fallback base with its address. */
static const char door_base_reads[] =
    "const a=document.createElement('a');a.href='x.html';"
    "const img=document.createElement('img');img.src='p.png';"
    "const link=document.createElement('link');link.href='s.css';"
    "const base=document.createElement('base');"
    "const input=document.createElement('input');input.src='i.png';"
    "const form=document.createElement('form'),sent=document.createElement('form');sent.action='go';"
    "document.body.append(form,sent);"
    "globalThis.read={url:document.URL,href:location.href,baseURI:document.baseURI,a:a.href,"
    "pathname:a.pathname,img:img.src,link:link.href,base:base.href,input:input.src,action:form.action,"
    "sent:sent.action};form.remove();sent.remove();"
    "const sheet=document.createElement('link');sheet.rel='stylesheet';sheet.href='t.css';document.body.append(sheet);"
    "read.sheet=document.styleSheets.length?document.styleSheets[document.styleSheets.length-1].href:'none';"
    "sheet.remove();"
    "try{read.request=new Request('r').url}catch(e){read.request=e.name}"
    "let threw='';try{new XMLHttpRequest().open('GET','x')}catch(e){threw=e.name}read.xhr=threw;";
/* The resolutions a framed document's navigations make, through the door: a
 * sibling frame's and its own location's (the asker's base, which the
 * navigation authority takes), and open's, each what it threw or "ok". */
static const char door_base_navigations[] =
    "function tried(f){try{f();return 'ok'}catch(e){return e.name}}"
    "globalThis.navigated=[tried(()=>{parent.frames[0].location.href='sib'}),tried(()=>{location.href='nav'}),"
    "tried(()=>{open('pop','zz')})].join('|');";

/* A policy that allows everything and keeps the addresses it was asked. */
typedef struct {
    unsigned asked;
    char urls[4][OS64_DOM_URL_MAX];
} DoorBaseAsked;

static bool door_base_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
    os64_dom_frame_nav_snapshot_t *snapshot)
{
    (void)opaque; (void)source; (void)target;
    snapshot->target_loaded = true;
    return true;
}

static bool door_base_allow(void *opaque, const os64_dom_frame_nav_request_t *request, os64_dom_frame_nav_phase_t phase)
{
    DoorBaseAsked *asked = opaque;
    if (phase == OS64_DOM_FRAME_NAV_ENQUEUE && asked->asked < 4)
        snprintf(asked->urls[asked->asked++], OS64_DOM_URL_MAX, "%s", request->url);
    return true;
}

static void door_base_cases(door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorBaseAsked asked = {0};
    os64_dom_frame_nav_policy_t policy = {.opaque = &asked, .snapshot = door_base_snapshot, .allow = door_base_allow};

    /* A root handed a base: its own navigations resolve against it,
     * pushState's too, and the address it rewrites is its own. */
    door_root_base = "https://a.test/dir/page";
    door_check(door_open(&page, true, true) && door_root(&page), "frames door base: a root handed a base");
    door_root_base = NULL;
    door_run(page.realm, "location.href='nav';", "frames door base: the root sets its own location");
    os64_dom_navigation_t ask = door_take(page.binding, page.document);
    door_check(ask.kind == OS64_DOM_NAVIGATE_URL && !strcmp(ask.url, "https://a.test/dir/nav"),
        "frames door base: the root's own location resolves against its base");
    door_run(page.realm,
        "history.pushState(null,'','push');"
        "assert(location.href==='https://a.test/dir/push'&&document.baseURI==='https://a.test/dir/page',"
        "location.href+' '+document.baseURI);",
        "frames door base: the root's pushState resolves against its base, which it keeps");
    door_close(&page);
    door_check(settled(), "frames door base: the root's teardown returns every allocation");

    door_check(door_open(&page, true, true) && door_root(&page) &&
        os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door base: parent and a policy");
    DoorBlank based = door_blank_based(&page, "one", "https://a.test/dir/page#frag");
    DoorBlank plain = door_blank_based(&page, "two", NULL);
    door_check(based.context && plain.context, "frames door base: two born about:blanks, one handed a base");
    door_run(based.child.realm, door_base_reads, "frames door base: the reads");
    door_run(based.child.realm,
        "assert(read.url==='about:blank'&&read.href==='about:blank','the address is the document\\'s');"
        "assert(read.baseURI==='https://a.test/dir/page#frag',read.baseURI);"
        "assert(read.a==='https://a.test/dir/x.html'&&read.pathname==='/dir/x.html',read.a);"
        "assert(read.img==='https://a.test/dir/p.png'&&read.link==='https://a.test/dir/s.css',read.img+' '+read.link);"
        "assert(read.sheet==='https://a.test/dir/t.css','a sheet\\'s href: '+read.sheet);"
        "assert(read.base==='https://a.test/dir/page',read.base);"
        "assert(read.input==='https://a.test/dir/i.png'&&read.sent==='https://a.test/dir/go',read.input+' '+read.sent);"
        "assert(read.action==='about:blank','a form with no action reads the document\\'s address: '+read.action);"
        "assert(read.request==='https://a.test/dir/r',read.request);"
        "assert(read.xhr==='',read.xhr);",
        "frames door base: a relative address resolves against the handed base, the address stays about:blank");
    door_run(based.child.realm,
        "const b=document.createElement('base');b.href='../other/';document.head.appendChild(b);"
        "assert(document.baseURI==='https://a.test/other/',document.baseURI);"
        "assert(b.href==='https://a.test/other/',b.href);"
        "const a=document.createElement('a');a.href='y';assert(a.href==='https://a.test/other/y',a.href);"
        "b.remove();assert(document.baseURI==='https://a.test/dir/page#frag','the base gone');",
        "frames door base: its own <base href> resolves against the handed base and wins");
    door_run(plain.child.realm, door_base_reads, "frames door base: the reads with none handed");
    door_run(plain.child.realm,
        "assert(read.baseURI==='about:blank'&&read.a==='x.html'&&read.img==='p.png',read.baseURI+' '+read.a);"
        "assert(read.base==='about:blank'&&read.xhr==='SyntaxError'&&read.request==='TypeError',"
        "read.base+' '+read.xhr+' '+read.request);",
        "frames door base: with none handed, about:blank resolves nothing relative, as before");
    door_run(plain.child.realm, door_base_navigations,
        "frames door base: the navigations with none handed");
    door_run(plain.child.realm, "assert(navigated==='SyntaxError|SyntaxError|SyntaxError',navigated);",
        "frames door base: with none handed, a relative navigation, open and a sibling's navigation resolve nothing");
    door_check(asked.asked == 0, "frames door base: and nothing is asked of the door");

    /* The keep: the arrival's fallback base, handed or not, replaces the
     * about:blank's; its copy is one more allocation the prepare may be
     * refused. */
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(based.context, 1, based.child.binding, &arrival, &out);
    os64_html_parser_t *parser = keep ? door_arrival_parser(based.document) : NULL;
    door_check(parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door base: a kept arrival with no base handed");
    if (parser) door_arrival_feed(parser, door_arrived_html);
    door_run(based.child.realm, door_base_reads, "frames door base: the reads after the keep");
    door_run(based.child.realm,
        "assert(read.url==='https://a.test/first'&&read.baseURI==='https://a.test/first',read.baseURI);"
        "assert(read.a==='https://a.test/x.html',read.a);",
        "frames door base: the arrival's own address is its fallback base");

    os64_dom_keep_arrival_t inheriting = {"about:blank", NULL, &page.a, OS64_DOM_NO_DATE, "https://a.test/q/", NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    keep = NULL;
    bool swept = true;
    for (size_t at = 1; at < 64 && !keep; at++) {
        cut(at);
        keep = os64_dom_context_keep_prepare(plain.context, 1, plain.child.binding, &inheriting, &out);
        bool met = cut_end();
        swept = swept && (keep ? !met : met && out.status == OS64_JS_ADMISSION_REFUSED);
    }
    door_check(swept && keep, "frames door base: the prepare under each allocation refused, then whole");
    parser = keep ? door_arrival_parser(plain.document) : NULL;
    door_check(parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door base: a kept arrival handed a base");
    if (parser) door_arrival_feed(parser, door_arrived_html);
    door_run(plain.child.realm, door_base_reads, "frames door base: the reads after the second keep");
    door_run(plain.child.realm,
        "assert(read.url==='about:blank'&&read.baseURI==='https://a.test/q/',read.baseURI);"
        "assert(read.a==='https://a.test/q/x.html'&&read.xhr==='',read.a+' '+read.xhr);",
        "frames door base: the arrival's handed base is its fallback base");
    door_run(plain.child.realm, door_base_navigations, "frames door base: the navigations after the second keep");
    door_run(plain.child.realm, "assert(navigated==='ok|ok|ok',navigated);",
        "frames door base: a relative navigation, open and a sibling's navigation resolve against the handed base");
    door_check(asked.asked == 2 && !strcmp(asked.urls[0], "https://a.test/q/sib") &&
        !strcmp(asked.urls[1], "https://a.test/q/nav"),
        "frames door base: the door is asked the addresses the handed base resolves");
    door_close(&page);
    door_check(settled(), "frames door base: teardown returns every allocation");
}

/* THE SANDBOX (IFRAME.md § Sandbox, as built in F3.3a): the word a binding
 * is made with, the two rules that bind it to its parent and its origin,
 * and each door libdom shuts by it. */
static const char door_sandbox_html[] =
    "<!doctype html><html><head><title>sandboxed</title></head><body>"
    "<p id=inside onclick='globalThis.clicked=(globalThis.clicked|0)+1'>inside</p>"
    "<form id=f action='/sent'><input name=q value=v></form>"
    "<script id=classic>globalThis.parsed=1</script>"
    "<script id=module type=module>globalThis.parsed=2</script>"
    "<script id=map type=importmap>{\"imports\":{}}</script></body></html>";

/* What a sandboxed binding told its host: the sandbox's refusals, the
 * scripts a verb offered, the alerts shown. With `probe` set, the refusal
 * hook asks the binding for an import map, as a host calling back in from
 * inside the hook would, and keeps the answer in `inside`. */
typedef struct {
    unsigned told, offered, alerts;
    char last[96];
    os64_dom_t *probe;
    os64_js_status_t inside;
} DoorSandboxHeard;

static bool door_sandbox_map_entry(void *opaque, const char *scope, const char *key, const char *value);

static void door_sandbox_refused(void *opaque, const char *sentence)
{
    DoorSandboxHeard *h = opaque;
    h->told++;
    snprintf(h->last, sizeof(h->last), "%s", sentence);
    if (h->probe) {
        const os64_dom_import_map_walk_t walk = {NULL, door_sandbox_map_entry};
        os64_js_outcome_t out;
        h->inside = os64_dom_import_map(h->probe, "map", "{}", 2, &walk, &out);
    }
}

static os64_dom_script_answer_t door_sandbox_offered(void *opaque, const os64_html_node_t *script)
{
    (void)script;
    ((DoorSandboxHeard *)opaque)->offered++;
    return OS64_DOM_SCRIPT_RUN;
}

static void door_sandbox_alert(void *opaque, const char *utf8, size_t length)
{
    (void)utf8;
    (void)length;
    ((DoorSandboxHeard *)opaque)->alerts++;
}

static os64_dom_options_t door_sandbox_options(const char *url, bool modern, uint32_t word, DoorSandboxHeard *heard)
{
    os64_dom_options_t options = door_options(url, modern);
    options.sandbox = word;
    options.host_opaque = heard;
    options.sandbox_refused = door_sandbox_refused;
    options.script_connected = door_sandbox_offered;
    options.alert = door_sandbox_alert;
    options.alert_opaque = heard;
    return options;
}

/* A child of `origin` showing `html` with sandbox word `word`, not yet in a
 * context; its document goes to `*document` when that is not NULL. */
static os64_dom_child_t door_sandbox_child(DoorPage *page, const way_origin_t *origin, const char *html,
    uint32_t word, DoorSandboxHeard *heard, os64_html_document_t **document, os64_js_outcome_t *out)
{
    DoorDocument d = door_parse(html);
    if (document) *document = d.document;
    os64_dom_options_t options = door_sandbox_options("https://a.test/sandboxed", page->modern, word, heard);
    os64_dom_installation_t installation = door_installation();
    os64_dom_child_t child = os64_dom_create_child_with_origin(page->cluster, d.document, d.state, &options,
        &installation, origin, out);
    door_unconsumed(&d, child.consumed);
    return child;
}

/* The navigation a sandboxed frame asks, as the policy is handed it. */
typedef struct {
    unsigned asked;
    uint64_t restrictions;
} DoorSandboxNav;

static bool door_sandbox_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
    os64_dom_frame_nav_snapshot_t *snapshot)
{
    (void)opaque; (void)source; (void)target;
    snapshot->target_loaded = true;
    snapshot->restrictions = 0xdead;
    return true;
}

static bool door_sandbox_allow(void *opaque, const os64_dom_frame_nav_request_t *request,
    os64_dom_frame_nav_phase_t phase)
{
    DoorSandboxNav *nav = opaque;
    if (phase == OS64_DOM_FRAME_NAV_ENQUEUE) {
        nav->asked++;
        nav->restrictions = request->snapshot.restrictions;
    }
    return false;
}

static bool door_sandbox_map_entry(void *opaque, const char *scope, const char *key, const char *value)
{
    (void)opaque; (void)scope; (void)key; (void)value;
    return true;
}

/* Invariants 1 and 2: a frame's word holds its parent's, and a word that
 * refuses an origin is refused a tuple one, at every door that makes a
 * binding or gives a window a document. */
static void door_sandbox_invariant_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorSandboxHeard heard = {0};
    door_root_sandbox = WAY_SANDBOX_FORMS;
    bool opened = door_open(&page, true, true) && door_root(&page);
    door_root_sandbox = 0;
    door_check(opened, "frames door sandbox: a parent whose sandbox refuses forms");
    const os64_html_node_t *one = door_find(page.document->document, "one");
    const os64_html_node_t *two = door_find(page.document->document, "two");

    os64_dom_child_t lacking = door_sandbox_child(&page, &page.a, door_child_html, WAY_SANDBOX_SCRIPTS, &heard,
        NULL, &out);
    os64_dom_context_result_t made = os64_dom_context_create(page.cluster, page.context, lacking.binding, one,
        "first", &out);
    door_check(lacking.state == OS64_DOM_CHILD_ACTIVE && !made.context && !made.consumed &&
        out.status == OS64_JS_BAD_ARGUMENT, "frames door sandbox: a child whose word lacks its parent's bit is refused");
    os64_dom_child_t holding = door_sandbox_child(&page, &page.a, door_child_html,
        WAY_SANDBOX_FORMS | WAY_SANDBOX_SCRIPTS, &heard, NULL, &out);
    made = os64_dom_context_create(page.cluster, page.context, holding.binding, one, "first", &out);
    door_check(made.context && made.consumed, "frames door sandbox: a child whose word holds its parent's is made");
    os64_dom_child_t plain = door_child(&page, &page.a, "https://a.test/plain");
    door_check(os64_dom_context_replace(made.context, 1, plain.binding, &out) == OS64_JS_BAD_ARGUMENT,
        "frames door sandbox: a replacement whose word lacks the parent's bit is refused");
    os64_dom_child_t blank_lacking = door_sandbox_child(&page, &page.a, door_blank_html, 0, &heard, NULL, &out);
    door_check(!os64_dom_context_create_initial(page.cluster, page.context, blank_lacking.binding, two, "second",
        &out).context && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door sandbox: an initial about:blank whose word lacks the parent's bit is refused");

    door_check(door_sandbox_child(&page, &page.a, door_child_html, WAY_SANDBOX_FORMS | WAY_SANDBOX_ORIGIN, &heard,
        NULL, &out).state != OS64_DOM_CHILD_ACTIVE && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door sandbox: a word refusing an origin is refused a tuple origin");
    way_origin_t opaque;
    door_check(os64_dom_cluster_opaque_origin(page.cluster, &opaque) &&
        door_sandbox_child(&page, &opaque, door_child_html, WAY_SANDBOX_FORMS | WAY_SANDBOX_ORIGIN, &heard, NULL,
        &out).state == OS64_DOM_CHILD_ACTIVE, "frames door sandbox: ... and given an opaque one");
    DoorDocument d = door_parse(door_child_html);
    os64_dom_options_t options = door_sandbox_options("https://a.test/realm", true, WAY_SANDBOX_ORIGIN, &heard);
    os64_dom_admission_t admitted = os64_dom_create_in_realm_with_origin(page.cluster, page.realm, d.document,
        d.state, &options, &page.a, &out);
    door_unconsumed(&d, admitted.consumed);
    door_check(!admitted.binding && !admitted.consumed && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door sandbox: a binding made in a realm is refused a tuple origin too");
    door_close(&page);
    door_check(settled(), "frames door sandbox invariants: teardown returns every allocation");

    /* The keep: the arrival's word holds the parent's, refuses a tuple
     * origin when it refuses an origin, and is the window's from the commit,
     * with every door heard from again. */
    door_root_sandbox = WAY_SANDBOX_POINTER_LOCK;
    opened = door_open(&page, true, true) && door_root(&page);
    door_root_sandbox = 0;
    door_check(opened, "frames door sandbox keep: a parent whose sandbox refuses pointer lock");
    DoorSandboxHeard born = {0};
    DoorDocument bd = door_parse(door_blank_html);
    options = door_sandbox_options("about:blank", true, WAY_SANDBOX_POINTER_LOCK | WAY_SANDBOX_MODALS, &born);
    options.readiness = OS64_DOM_COMPLETE;
    os64_dom_installation_t installation = door_installation();
    os64_html_document_t *blank_document = bd.document;
    os64_dom_child_t blank = os64_dom_create_child_with_origin(page.cluster, bd.document, bd.state, &options,
        &installation, &page.a, &out);
    door_unconsumed(&bd, blank.consumed);
    os64_dom_context_t *context = blank.state == OS64_DOM_CHILD_ACTIVE
        ? os64_dom_context_create_initial(page.cluster, page.context, blank.binding,
              door_find(page.document->document, "one"), "one", &out).context : NULL;
    door_check(context != NULL, "frames door sandbox keep: a sandboxed born about:blank");
    door_run(blank.realm, "alert('one');alert('two');assert(confirm('?')===false&&prompt('?')===null);",
        "frames door sandbox keep: the born window's dialogs");
    door_check(born.alerts == 0 && born.told == 1, "frames door sandbox keep: none shown, one line told");
    door_run(blank.realm, "globalThis.fired=0;setTimeout(()=>{fired=1},0);setInterval(()=>{fired=2},5);",
        "frames door sandbox keep: the born window sets timers");
    door_check(os64_dom_timer_next(blank.binding) != UINT64_MAX, "frames door sandbox keep: they are queued");
    os64_dom_keep_arrival_t lacking_arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL,
        WAY_SANDBOX_SCRIPTS, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_arrival_t tuple_arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL,
        WAY_SANDBOX_POINTER_LOCK | WAY_SANDBOX_ORIGIN, NULL, WAY_POLICY_UNSAID, 0};
    door_check(!os64_dom_context_keep_prepare(context, 1, blank.binding, &lacking_arrival, &out) &&
        out.status == OS64_JS_BAD_ARGUMENT, "frames door sandbox keep: an arrival lacking the parent's bit is refused");
    door_check(!os64_dom_context_keep_prepare(context, 1, blank.binding, &tuple_arrival, &out) &&
        out.status == OS64_JS_BAD_ARGUMENT,
        "frames door sandbox keep: an arrival refusing an origin is refused its tuple one");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL,
        WAY_SANDBOX_POINTER_LOCK | WAY_SANDBOX_MODALS | WAY_SANDBOX_SCRIPTS, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(context, 1, blank.binding, &arrival, &out);
    os64_html_parser_t *parser = blank.consumed ? door_arrival_parser(blank_document) : NULL;
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door sandbox keep: the keep");
    if (parser) door_arrival_feed(parser, door_arrived_html);
    else os64_dom_context_keep_abandon(keep);
    door_check(!os64_dom_timer_fire(blank.binding, UINT64_MAX / 2, &out) &&
        os64_dom_timer_next(blank.binding) == UINT64_MAX,
        "frames door sandbox keep: the old document's timers meet the arrival's word and go unrun");
    door_run(blank.realm, "assert(fired===0,'unrun');alert('three');", "frames door sandbox keep: the arrival's dialog");
    door_check(born.alerts == 0 && born.told == 2, "frames door sandbox keep: the arrival's door is heard from again");
    door_close(&page);
    door_check(settled(), "frames door sandbox keep: teardown returns every allocation");

    /* A binding of its own is refused a word refusing an origin: it has no
     * opaque origin to be given. */
    DoorDocument own = door_parse(door_child_html);
    os64_js_config_t config = {.limits = {64u << 20, 256 * 1024, 64 * 1024, 1000, 100}};
    os64_js_runtime_t *runtime = NULL;
    if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &runtime, &out) != OS64_JS_OK)
        runtime = NULL;
    options = door_sandbox_options("https://a.test/own", true, WAY_SANDBOX_ORIGIN, &heard);
    os64_dom_t *refused = runtime ? os64_dom_create(runtime, own.document, own.state, &options, &out) : NULL;
    door_check(runtime && !refused && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door sandbox: a binding of its own refusing an origin is refused");
    if (refused) { os64_dom_drain(refused); os64_dom_free(refused); }
    if (runtime) os64_js_destroy(runtime);
    door_unconsumed(&own, false);
    door_check(settled(), "frames door sandbox: the refused binding leaves nothing behind");

    /* No origin at all would be its address's: a child made with none
     * (os64_dom_create_child; the door's entry needs an origin whatever
     * the word) is refused a word refusing an origin, and made without. A
     * page of its own, since a member with no origin holds every later
     * context back. */
    door_check(door_open(&page, true, true), "frames door sandbox: a cluster for children with no origin");
    for (int refusing = 1; refusing >= 0; refusing--) {
        DoorDocument nd = door_parse(door_child_html);
        os64_dom_options_t none_options = door_sandbox_options("https://a.test/none", true,
            refusing ? WAY_SANDBOX_FORMS | WAY_SANDBOX_ORIGIN : WAY_SANDBOX_FORMS, &heard);
        os64_dom_installation_t none_installation = door_installation();
        os64_dom_child_t none = os64_dom_create_child(page.cluster, nd.document, nd.state, &none_options,
            &none_installation, &out);
        door_unconsumed(&nd, none.consumed);
        door_check(refusing ? none.state != OS64_DOM_CHILD_ACTIVE && out.status == OS64_JS_BAD_ARGUMENT
                            : none.state == OS64_DOM_CHILD_ACTIVE,
            refusing ? "frames door sandbox: ... and no origin at all, which would be its address's"
                     : "frames door sandbox: a child with no origin and a word keeping one is made");
    }
    door_close(&page);
    door_check(settled(), "frames door sandbox: the children with no origin leave nothing behind");
}

/* A window handler across a keep: one compiled from the old document's
 * body attribute is the old document's and goes with it, so the arrival's
 * attribute of the same text is a new set, which a word refusing scripts
 * never compiles; one assigned as a function is the kept window's own and
 * still runs. The twin with no sandbox compiles the arrival's attribute.
 * An arrival with no such attribute leaves the slot empty, sandboxed or
 * not. */
static void door_sandbox_handler_keep_cases(door_settled_fn settled)
{
    static const char arrived[] =
        "<!DOCTYPE html><html><head></head><body onmessage=\"globalThis.attr_heard=1\"></body></html>";
    for (int flagged = 1; flagged >= 0; flagged--) {
        DoorPage page;
        os64_js_outcome_t out;
        door_check(door_open(&page, true, true) && door_root(&page), "frames door sandbox handlers: a parent");
        DoorBlank blank = door_blank(&page, "one");
        door_check(blank.context != NULL, "frames door sandbox handlers: a born about:blank with no sandbox");
        door_run(blank.child.realm,
            "document.body.setAttribute('onmessage','globalThis.attr_heard=1');"
            "assert(typeof onmessage==='function','compiled');"
            "onhashchange=()=>{globalThis.fn_heard=1};",
            "frames door sandbox handlers: one compiled from the body, one assigned");
        os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL,
            flagged ? WAY_SANDBOX_ALL & ~WAY_SANDBOX_ORIGIN : 0, NULL, WAY_POLICY_UNSAID, 0};
        os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
        os64_html_parser_t *parser = keep ? door_arrival_parser(blank.document) : NULL;
        door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
            "frames door sandbox handlers: the keep");
        if (parser) door_arrival_feed(parser, arrived);
        else os64_dom_context_keep_abandon(keep);
        door_run(blank.child.realm,
            flagged ? "dispatchEvent(new Event('message'));dispatchEvent(new Event('hashchange'));"
                      "assert(globalThis.attr_heard===undefined,'attribute');assert(onmessage===null,'none');"
                      "assert(globalThis.fn_heard===1,'assigned');"
                    : "dispatchEvent(new Event('message'));dispatchEvent(new Event('hashchange'));"
                      "assert(globalThis.attr_heard===1,'attribute');assert(globalThis.fn_heard===1,'assigned');",
            flagged ? "frames door sandbox handlers: the old attribute's handler is silent, the assigned one heard"
                    : "frames door sandbox handlers: with no sandbox the arrival's attribute is compiled");
        door_close(&page);
        door_check(settled(), "frames door sandbox handlers: teardown returns every allocation");
    }

    /* The arrival with no such attribute: the compiled handler goes with
     * the old document and nothing takes its slot, with a sandbox word
     * and without one. */
    static const char bare[] = "<!DOCTYPE html><html><head></head><body></body></html>";
    for (int flagged = 1; flagged >= 0; flagged--) {
        DoorPage page;
        os64_js_outcome_t out;
        door_check(door_open(&page, true, true) && door_root(&page), "frames door sandbox handlers: a parent");
        DoorBlank blank = door_blank(&page, "one");
        door_check(blank.context != NULL, "frames door sandbox handlers: a born about:blank with no sandbox");
        door_run(blank.child.realm,
            "document.body.setAttribute('onmessage','globalThis.attr_heard=1');"
            "assert(typeof onmessage==='function','compiled');",
            "frames door sandbox handlers: one compiled from the body");
        os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL,
            flagged ? WAY_SANDBOX_ALL & ~WAY_SANDBOX_ORIGIN : 0, NULL, WAY_POLICY_UNSAID, 0};
        os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
        os64_html_parser_t *parser = keep ? door_arrival_parser(blank.document) : NULL;
        door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
            "frames door sandbox handlers: the keep into a body with no handler");
        if (parser) door_arrival_feed(parser, bare);
        else os64_dom_context_keep_abandon(keep);
        door_run(blank.child.realm,
            "dispatchEvent(new Event('message'));"
            "assert(globalThis.attr_heard===undefined,'attribute');assert(onmessage===null,'none');",
            flagged ? "frames door sandbox handlers: a compiled handler is gone after a keep into a body without it"
                    : "frames door sandbox handlers: ... and with no sandbox too");
        door_close(&page);
        door_check(settled(), "frames door sandbox handlers: teardown returns every allocation");
    }
}

/* Each door a sandbox without allow-scripts, allow-forms and allow-modals
 * shuts, beside the same door open in a child with no sandbox; the hook
 * hears one line per door per document, and nothing allocates after the
 * first. What the flagged realm's own callbacks are handed by another
 * realm still runs, as it does in Chrome (DEBTS.md). */
static void door_sandbox_door_cases(door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    DoorPage page;
    os64_js_outcome_t out;
    DoorSandboxNav nav = {0};
    os64_dom_frame_nav_policy_t policy = {.opaque = &nav, .snapshot = door_sandbox_snapshot,
                                          .allow = door_sandbox_allow};
    door_check(door_open(&page, true, true) && door_root(&page) &&
        os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door sandbox doors: a parent and a policy");
    DoorSandboxHeard shut = {0}, open = {0};
    os64_html_document_t *shut_document = NULL, *open_document = NULL;
    const uint32_t word = WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC | WAY_SANDBOX_FORMS | WAY_SANDBOX_MODALS |
        WAY_SANDBOX_DOMAIN | WAY_SANDBOX_TOP;
    os64_dom_child_t sandboxed = door_sandbox_child(&page, &page.a, door_sandbox_html, word, &shut, &shut_document, &out);
    os64_dom_child_t free_child = door_sandbox_child(&page, &page.a, door_sandbox_html, 0, &open, &open_document, &out);
    door_check(os64_dom_context_create(page.cluster, page.context, sandboxed.binding,
        door_find(page.document->document, "one"), "first", &out).context &&
        os64_dom_context_create(page.cluster, page.context, free_child.binding,
        door_find(page.document->document, "two"), "second", &out).context,
        "frames door sandbox doors: a sandboxed child and a free one");

    /* The parser's scripts: start answers 0 for each kind and tells once.
     * The host, called back from inside the hook, is refused as
     * re-entrant. */
    shut.probe = sandboxed.binding;
    shut.inside = OS64_JS_OK;
    const char *kinds[] = {"classic", "module", "map"};
    for (int i = 0; i < 3; i++) {
        char name[96];
        snprintf(name, sizeof(name), "frames door sandbox doors: the parser's %s script is not to run", kinds[i]);
        door_check(os64_dom_script_start(sandboxed.binding, door_find(shut_document->document, kinds[i])) == 0 &&
            os64_dom_script_start(free_child.binding, door_find(open_document->document, kinds[i])) == 1, name);
    }
    door_check(shut.told == 1 && open.told == 0 && strstr(shut.last, "allow-scripts"),
        "frames door sandbox doors: three refused scripts are one line");
    door_check(shut.inside == OS64_JS_BUSY, "frames door sandbox doors: a host call from inside the hook is busy");
    shut.probe = NULL;
    const os64_dom_import_map_walk_t walk = {NULL, door_sandbox_map_entry};
    door_check(os64_dom_import_map(sandboxed.binding, "map", "{\"imports\":{}}", 14, &walk, &out) ==
        OS64_JS_BAD_ARGUMENT && os64_dom_import_map(free_child.binding, "map", "{\"imports\":{}}", 14, &walk, &out) ==
        OS64_JS_OK, "frames door sandbox doors: an import map is refused its parse");

    /* A script a verb connects: started, never offered. */
    const char *insert =
        "const d=document.getElementById('%s').contentDocument;"
        "const s=d.createElement('script');s.id='put';s.textContent='globalThis.inserted=1';d.body.appendChild(s);";
    char script[512];
    snprintf(script, sizeof(script), insert, "one");
    door_run(page.realm, script, "frames door sandbox doors: the parent inserts a script in the sandboxed child");
    snprintf(script, sizeof(script), insert, "two");
    door_run(page.realm, script, "frames door sandbox doors: ... and in the free one");
    door_check(shut.offered == 0 && open.offered == 1, "frames door sandbox doors: only the free child's is offered");
    door_run(sandboxed.realm, "assert(typeof inserted==='undefined','not run');",
        "frames door sandbox doors: the sandboxed child ran nothing");
    door_run(free_child.realm, "assert(inserted===1,'run');", "frames door sandbox doors: the free child ran it");
    /* The refused one is started all the same: moved into the free child it
     * is not offered there either. */
    door_run(page.realm,
        "const s=document.getElementById('one').contentDocument.getElementById('put');assert(s!==null,'found');"
        "document.getElementById('two').contentDocument.head.appendChild(s);",
        "frames door sandbox doors: the refused script is moved into the free child");
    door_check(open.offered == 1, "frames door sandbox doors: ... and is not offered there, being started");

    /* Handler attributes read as none and never run; a function the parent
     * sets runs. */
    door_run(sandboxed.realm,
        "const p=document.getElementById('inside');assert(p.onclick===null,'no handler');p.click();"
        "assert(typeof clicked==='undefined','not run');",
        "frames door sandbox doors: a handler attribute is none and does not run");
    door_run(free_child.realm,
        "const p=document.getElementById('inside');assert(typeof p.onclick==='function','a handler');p.click();"
        "assert(clicked===1,'run');",
        "frames door sandbox doors: ... and is a function that runs where nothing is sandboxed");
    door_run(page.realm,
        "const w=document.getElementById('one').contentWindow;globalThis.heard=0;"
        "w.document.getElementById('inside').addEventListener('click',()=>{heard++});"
        "w.document.getElementById('inside').onclick=()=>{heard+=10};"
        "w.document.getElementById('inside').click();assert(heard===11,'the parent\\'s run: '+heard);"
        "assert(w.eval('1+1')===2,'eval from outside');",
        "frames door sandbox doors: the parent's listeners and its call of eval run, as Chrome's do");

    /* Timers answer ids and queue nothing; clearing one is fine. */
    door_run(sandboxed.realm,
        "const a=setTimeout(()=>{},0),b=setInterval('x',1),c=setTimeout(Function('globalThis.t=1'),0);"
        "assert(a>0&&b>a&&c>b,'fresh ids');clearTimeout(a);clearInterval(b);",
        "frames door sandbox doors: a sandboxed window's timers answer ids");
    door_check(os64_dom_timer_next(sandboxed.binding) == UINT64_MAX,
        "frames door sandbox doors: ... and none is queued");
    door_run(free_child.realm, "setTimeout(()=>{},0);", "frames door sandbox doors: a free window's timer");
    door_check(os64_dom_timer_next(free_child.binding) != UINT64_MAX, "frames door sandbox doors: ... is queued");

    /* Scripting is disabled for the document: noscript parses as markup. */
    door_run(sandboxed.realm,
        "document.body.insertAdjacentHTML('beforeend','<noscript><b id=ns></b></noscript>');"
        "assert(document.getElementById('ns')!==null,'parsed');",
        "frames door sandbox doors: noscript's content is markup where scripting is disabled");
    door_run(free_child.realm,
        "document.body.insertAdjacentHTML('beforeend','<noscript><b id=ns></b></noscript>');"
        "assert(document.getElementById('ns')===null,'text');",
        "frames door sandbox doors: ... and text where it is enabled");

    /* Forms: nothing validated, fired or asked. */
    const char *form =
        "globalThis.submits=0;const f=document.getElementById('f');"
        "f.addEventListener('submit',e=>{submits++;e.preventDefault()});f.requestSubmit();f.submit();";
    door_run(sandboxed.realm, form, "frames door sandbox doors: a sandboxed form is submitted twice");
    door_run(sandboxed.realm, "assert(submits===0,'no event');", "frames door sandbox doors: ... and fires nothing");
    door_run(free_child.realm, form, "frames door sandbox doors: a free form is submitted");
    door_run(free_child.realm, "assert(submits===1,'its event');", "frames door sandbox doors: ... and fires submit");

    /* Modals: nothing shown; confirm false, prompt null. */
    door_run(sandboxed.realm, "alert('a');assert(confirm('b')===false&&prompt('c')===null,'answers');",
        "frames door sandbox doors: a sandboxed window's dialogs");
    door_run(free_child.realm, "alert('a');", "frames door sandbox doors: a free window's alert");
    door_check(shut.alerts == 0 && open.alerts == 1, "frames door sandbox doors: only the free alert is shown");

    /* document.domain: a SecurityError, allow-same-origin or not. */
    door_run(sandboxed.realm, "denied(()=>{document.domain='a.test'});",
        "frames door sandbox doors: a sandboxed document may not set its domain");
    door_run(free_child.realm, "document.domain='a.test';", "frames door sandbox doors: a free one may");
    door_check(shut.told == 4 && open.told == 0,
        "frames door sandbox doors: scripts, forms, modals and domain are one line each");

    /* The navigation a sandboxed frame asks carries its word. */
    door_run(sandboxed.realm, "try{top.location.href='/away'}catch(e){}",
        "frames door sandbox doors: the sandboxed child navigates its top");
    door_check(nav.asked == 1 && nav.restrictions == word,
        "frames door sandbox doors: the request's restrictions are the source's word, not the snapshot's");

    /* No allocation after the first refusal of a door. */
    door_run(page.realm,
        "const d=document.getElementById('one').contentDocument;"
        "for(let i=0;i<200;i++){const s=d.createElement('script');s.id='s'+i;s.textContent='1';d.head.append(s)}",
        "frames door sandbox doors: 200 more scripts, never started");
    os64_dom_t *binding = sandboxed.binding;
    const os64_html_node_t *nodes[200];
    bool found = true;
    for (int i = 0; i < 200; i++) {
        char id[8];
        snprintf(id, sizeof(id), "s%d", i);
        nodes[i] = door_find(shut_document->document, id);
        found = found && nodes[i] != NULL;
    }
    door_check(found, "frames door sandbox doors: the scripts are found");
    cut(1);
    bool refused = true;
    for (int i = 0; found && i < 200; i++) refused = refused && os64_dom_script_start(binding, nodes[i]) == 0;
    door_check(refused && !cut_end() && shut.told == 4,
        "frames door sandbox doors: 200 refusals after the first allocate nothing and tell nothing");
    door_close(&page);
    door_check(settled(), "frames door sandbox doors: teardown returns every allocation");

    /* A retired binding tells its host nothing: a sandboxed document its
     * frame replaced, asked to start a script after it. */
    door_check(door_open(&page, true, true) && door_root(&page), "frames door sandbox retired: a parent");
    DoorSandboxHeard gone = {0};
    os64_html_document_t *gone_document = NULL;
    os64_dom_child_t retiring = door_sandbox_child(&page, &page.a, door_sandbox_html, WAY_SANDBOX_SCRIPTS, &gone,
        &gone_document, &out);
    os64_dom_context_t *frame = os64_dom_context_create(page.cluster, page.context, retiring.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    os64_dom_child_t after = door_child(&page, &page.a, "https://a.test/after");
    door_check(frame && os64_dom_context_replace(frame, 1, after.binding, &out) == OS64_JS_OK,
        "frames door sandbox retired: the sandboxed document is replaced");
    os64_dom_script_start(retiring.binding, door_find(gone_document->document, "classic"));
    door_check(gone.told == 0, "frames door sandbox retired: its refusal is told to nobody");
    door_close(&page);
    door_check(settled(), "frames door sandbox retired: teardown returns every allocation");
}

/* THE BORN BLANK'S LOAD (frames.h, IFRAME.md § The born blank's load): an
 * iframe connected with no address hears the load of the about:blank it is
 * born with inside the call that connected it, through every verb, once a
 * connection; an addressed one, a fragment of about:blank and an iframe
 * with no window to belong to hear none. `once(f)` answers the ids of the
 * iframes whose load a capturing listener on the document heard inside
 * `f`. The reader hook makes a frame when script touches one, as yonder's
 * does. */
static const char door_birth_html[] =
    "<!doctype html><html><head><title>births</title></head><body>"
    "<div id=stage></div><div id=host></div></body></html>";

static const char door_birth_prelude[] =
    "globalThis.log=[];globalThis.st=document.getElementById('stage');"
    "document.addEventListener('load',e=>{if(e.target.localName==='iframe')log.push(e.target.id||'?')},true);"
    "globalThis.mk=function(id,attrs){const f=document.createElement('iframe');f.id=id;"
    "for(const k in attrs||{})f.setAttribute(k,attrs[k]);return f;};"
    "globalThis.once=function(f){log.length=0;f();return log.join();};";

/* A page showing `html` with its context, the reader hook set (`frames`)
 * or not, and the prelude run. */
static bool door_birth_open(DoorPage *page, DoorReader *r, bool frames, const char *html, const char *what)
{
    os64_js_outcome_t out;
    bool opened = door_open_showing(page, true, true, html) && door_root(page);
    *r = (DoorReader){.page = page};
    if (opened && frames) opened = os64_dom_frames_wanted(page->cluster, door_reader_wanted, r, &out) == OS64_JS_OK;
    door_check(opened, what);
    if (opened && door_run(page->realm, door_birth_prelude, what)) return true;
    if (page->runtime) door_close(page);
    return false;
}

static void door_birth_cases(door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    DoorPage page;
    DoorReader r;
    os64_js_outcome_t out;

    /* The kinds (K1-K5): no src, an empty one or spaces (Chrome strips them:
     * kit chrome_f35_class.txt), about:blank with or without a query,
     * sandboxed or not, each heard inside appendChild; a fragment
     * of about:blank, a fetched address, javascript:, srcdoc (empty
     * included) and about:srcdoc heard nothing inside it. */
    if (door_birth_open(&page, &r, true, door_birth_html, "frames door births: the page")) {
        door_run(page.realm,
            "const rows={none:{},empty:{src:''},spaces:{src:'  '},blank:{src:'about:blank'},spaced:{src:' about:blank '},"
            "query:{src:'about:blank?x'},sandbox:{sandbox:''},scripts:{sandbox:'allow-scripts'},"
            "frag:{src:'about:blank#x'},queryfrag:{src:'about:blank?x#y'},real:{src:'https://a.test/x'},"
            "js:{src:'javascript:void 0'},srcdoc:{srcdoc:'<p>x</p>'},emptydoc:{srcdoc:''},docurl:{src:'about:srcdoc'}};"
            "const fires=['none','empty','spaces','blank','spaced','query','sandbox','scripts'];"
            "for(const id in rows){const got=once(()=>st.appendChild(mk(id,rows[id])));"
            "assert(got===(fires.includes(id)?id:''),id+' heard '+got);}",
            "frames door births: which iframes are born blank (K1-K5)");
        door_check(r.calls == 0, "frames door births: a birth load makes no frame");
        door_run(page.realm,
            "let inside=null;const f=mk('touch');f.addEventListener('load',()=>{inside=f.contentWindow});"
            "st.append(f);assert(inside!==null&&inside===f.contentWindow,'a listener\\'s touch makes the window');",
            "frames door births: the listener's own touch reads the window");
        door_check(r.calls == 1, "frames door births: the touch asked the hook once");
        /* K6 and K7: a listener added after the insertion hears nothing,
         * now or at the host's later turn, and a src set after it leaves
         * the birth's load where it was. */
        door_run(page.realm,
            "const f=mk('late');assert(once(()=>st.append(f))==='late','the capture heard it');"
            "globalThis.lateHeard=0;f.addEventListener('load',()=>lateHeard++);"
            "assert(once(()=>{const g=mk('k7');st.append(g);g.src='https://a.test/y'})==='k7','K7');",
            "frames door births: a listener after, a src after (K6, K7)");
        door_check(!os64_dom_births(page.binding, &out), "frames door births: the host's turn finds nothing owed");
        door_run(page.realm, "assert(lateHeard===0,'K6: '+lateHeard);", "frames door births: the late listener heard none");
        /* Every verb that connects (K8). */
        door_run(page.realm,
            "const p=()=>{const a=document.createElement('p');st.append(a);return a;};"
            "const v={appendChild:()=>st.appendChild(mk('appendChild')),"
            "insertBefore:()=>st.insertBefore(mk('insertBefore'),p()),"
            "replaceChild:()=>{const a=p();log.length=0;st.replaceChild(mk('replaceChild'),a)},"
            "innerHTML:()=>{st.innerHTML='<iframe id=innerHTML></iframe>'},"
            "insertAdjacentHTML:()=>st.insertAdjacentHTML('beforeend','<iframe id=insertAdjacentHTML></iframe>'),"
            "append:()=>st.append(mk('append')),prepend:()=>st.prepend(mk('prepend')),"
            "before:()=>p().before(mk('before')),after:()=>p().after(mk('after')),"
            "replaceWith:()=>p().replaceWith(mk('replaceWith')),"
            "replaceChildren:()=>st.replaceChildren(mk('replaceChildren')),"
            "setHTMLUnsafe:()=>st.setHTMLUnsafe('<iframe id=setHTMLUnsafe></iframe>'),"
            "appendHTMLUnsafe:()=>st.appendHTMLUnsafe('<iframe id=appendHTMLUnsafe></iframe>')};"
            "for(const k in v){st.textContent='';const got=once(v[k]);assert(got===k,k+' heard '+got);}",
            "frames door births: each verb fires inside itself (K8)");
        /* A fragment of two (K9), the second connected when the first's
         * listener runs, its window not made until its own turn (and the
         * first's there, in its own load), then there; one whose first
         * removes the second, which hears nothing; and twelve, more than
         * the list holds in place. */
        door_run(page.realm,
            "st.textContent='';let fr=document.createDocumentFragment(),a=mk('fa'),b=mk('fb'),seen=null,mine=null;"
            "fr.append(a,b);a.addEventListener('load',()=>{seen=b.isConnected&&b.contentWindow===null;"
            "mine=a.contentWindow!==null});"
            "assert(once(()=>st.append(fr))==='fa,fb'&&seen===true&&mine===true,'K9: '+log+' '+seen+' '+mine);"
            "assert(b.contentWindow!==null,'K9: the second has its window after its turn');"
            "fr=document.createDocumentFragment();a=mk('ga');b=mk('gb');fr.append(a,b);"
            "a.addEventListener('load',()=>b.remove());"
            "assert(once(()=>st.append(fr))==='ga'&&!b.isConnected,'the removed second: '+log);"
            "fr=document.createDocumentFragment();const ids=[];"
            "for(let i=0;i<12;i++){fr.append(mk('m'+i));ids.push('m'+i);}"
            "assert(once(()=>st.append(fr))===ids.join(),'twelve: '+log);",
            "frames door births: fragments (K9)");
        /* The turn judges the attributes as they stand AT IT (Chrome 159,
         * kit chrome_f35_class.txt): a second whose src the first's
         * listener sets to an address hears nothing, and its debt is
         * TAKEN, so removing that src later owes nothing to any turn; one
         * set to about:blank?x hears its load at its turn. An address
         * removed after the insertion makes no load here either: the frame
         * owes its element's own, which is the host's. */
        door_run(page.realm,
            "st.textContent='';let fr=document.createDocumentFragment(),a=mk('ha'),b=mk('hb');fr.append(a,b);"
            "a.addEventListener('load',()=>{b.src='https://a.test/q'});"
            "assert(once(()=>st.append(fr))==='ha','an address set before its turn: '+log);"
            "globalThis.hb=b;"
            "fr=document.createDocumentFragment();a=mk('qa');const q=mk('qb');fr.append(a,q);"
            "a.addEventListener('load',()=>{q.src='about:blank?x'});"
            "assert(once(()=>st.append(fr))==='qa,qb','about:blank?x set before its turn: '+log);"
            "const rm=mk('rm',{src:'https://a.test/x'});"
            "assert(once(()=>{st.append(rm);rm.removeAttribute('src')})==='','an address removed after: '+log);"
            "log.length=0;hb.removeAttribute('src');",
            "frames door births: the attributes at the turn");
        door_check(!os64_dom_births(page.binding, &out), "frames door births: a debt the turn passed over stays taken");
        door_run(page.realm, "assert(log.length===0,'nothing heard later: '+log);",
            "frames door births: a removed src brings no load back");
        /* A turn stopped early (no memory for a load's event) takes the
         * debts after the stop: nothing waits for the host's next turn. A
         * verb's list (appendChild of a fragment) and a walk's (innerHTML)
         * alike. The sweep finds the cut that stops the turn wherever the
         * verb's own allocations put it. */
        static const struct { const char *what, *made, *verb; } stops[] = {
            {"a verb's list",
             "globalThis.stop=document.createDocumentFragment();"
             "for(let i=0;i<3;i++){const f=mk('s'+i);f.addEventListener('load',()=>{});stop.append(f);}",
             "st.append(stop)"},
            {"innerHTML's walk", "",
             "st.innerHTML='<iframe id=w0 onload=\"0\"></iframe><iframe id=w1 onload=\"0\"></iframe>"
             "<iframe id=w2 onload=\"0\"></iframe>'"},
        };
        for (size_t v = 0; v < sizeof stops / sizeof stops[0]; v++) {
            char made[512], verb[512], name[160];
            snprintf(made, sizeof(made), "st.textContent='';log.length=0;%s", stops[v].made);
            snprintf(verb, sizeof(verb),
                "globalThis.threw=false;try{%s}catch(x){threw=true}"
                "globalThis.before=log.length;globalThis.early=threw&&st.childNodes.length===3&&before<3;",
                stops[v].verb);
            bool stopped = false;
            for (size_t k = 1; k <= 16 && !stopped; k++) {
                snprintf(name, sizeof(name), "frames door births, early stop, %s: the nodes", stops[v].what);
                door_run(page.realm, made, name);
                cut(k);
                bool ran = door_quiet(page.realm, verb);
                (void)cut_end();
                if (!ran || !door_quiet(page.realm, "if(!early)throw 0;")) continue;
                stopped = true;
                snprintf(name, sizeof(name), "frames door births, early stop, %s: the rest were taken", stops[v].what);
                door_check(!os64_dom_births(page.binding, &out), name);
                snprintf(name, sizeof(name), "frames door births, early stop, %s: nothing heard later", stops[v].what);
                door_run(page.realm, "assert(log.length===before,'nothing heard at a later turn: '+log);", name);
            }
            snprintf(name, sizeof(name), "frames door births, early stop, %s: a cut stopped the turn", stops[v].what);
            door_check(stopped, name);
        }
        /* Disconnected then connected (K10), moved (K11, K12), cloned
         * (K13): one load a connection. */
        door_run(page.realm,
            "st.textContent='';const d=document.createElement('div');"
            "assert(once(()=>d.append(mk('k10')))==='','a disconnected tree hears none');"
            "assert(once(()=>st.append(d))==='k10','K10: '+log);"
            "const f=mk('k11');assert(once(()=>st.append(f))==='k11','K11 first');"
            "f.remove();assert(f.contentWindow===null,'no window after the removal');"
            "assert(once(()=>st.append(f))==='k11','K11 again: '+log);"
            "const q=document.createElement('p');st.prepend(q);"
            "assert(once(()=>st.insertBefore(f,q))==='k11','K12: '+log);"
            "const c=mk('k13');assert(once(()=>{st.append(c);st.append(c.cloneNode())})==='k13,k13','K13: '+log);",
            "frames door births: connections, moves and clones (K10-K13)");
        /* No window to belong to (K14): a template's contents, and a
         * document made by script. A shadow tree (K15), whose iframe's load
         * stops at its root. */
        door_run(page.realm,
            "assert(once(()=>{const t=document.createElement('template');st.append(t);"
            "t.content.append(mk('k14'));t.innerHTML='<iframe id=k14b></iframe>'})==='','K14 template: '+log);"
            "const x=document.implementation.createHTMLDocument('x'),g=x.createElement('iframe');let n=0;"
            "g.addEventListener('load',()=>n++);x.body.append(g);assert(n===0,'K14 windowless');"
            "const heard=[];const s=document.getElementById('host').attachShadow({mode:'open'});"
            "const f=mk('s1');f.addEventListener('load',()=>heard.push('s1'));s.append(f);"
            "const h=document.createElement('div'),s2=h.attachShadow({mode:'open'}),e=mk('s2');"
            "e.addEventListener('load',()=>heard.push('s2'));s2.append(e);assert(heard.join()==='s1','K15 first');"
            "document.body.append(h);assert(heard.join()==='s1,s2','K15: '+heard);",
            "frames door births: no window, and shadow trees (K14, K15)");
        /* Into a frame's document (K16), removed inside its own load (K17),
         * nested (K18), and a listener that throws (K19): onerror inside
         * the call, the next listener still run, the call returning. */
        door_run(page.realm,
            "st.textContent='';const f=mk('k16');st.append(f);const cd=f.contentDocument;let n=0;"
            "const g=cd.createElement('iframe');g.addEventListener('load',()=>n++);cd.body.append(g);"
            "assert(n===1,'K16: '+n);"
            "const h=mk('k17');h.addEventListener('load',()=>h.remove());st.append(h);"
            "assert(!h.isConnected&&h.contentWindow===null,'K17');"
            "const order=[];const a=mk('k18a');a.addEventListener('load',()=>{order.push('a-begin');"
            "const b=mk('k18b');b.addEventListener('load',()=>order.push('b'));st.append(b);order.push('a-end')});"
            "st.append(a);assert(order.join()==='a-begin,b,a-end','K18: '+order);"
            "const seen=[];onerror=m=>{seen.push('error:'+(/boom/.test(String(m))))};const t=mk('k19');"
            "t.addEventListener('load',()=>{seen.push('one');throw new Error('boom')});"
            "t.addEventListener('load',()=>seen.push('two'));st.append(t);seen.push('returned');onerror=null;"
            "assert(seen.join()==='one,error:true,two,returned','K19: '+seen);",
            "frames door births: a frame's document, removal, nesting and a throw (K16-K19)");
        /* The list is refused before the move when there is no memory for
         * it, and nothing changes. */
        door_run(page.realm,
            "st.textContent='';log.length=0;globalThis.big=document.createDocumentFragment();"
            "for(let i=0;i<12;i++)big.append(mk('n'+i));",
            "frames door births: a fragment of twelve made");
        cut(1);
        door_run(page.realm,
            "let e=null;try{st.append(big)}catch(x){e=x}"
            "assert(e&&e.name==='QuotaExceededError','refused: '+e);"
            "assert(big.childNodes.length===12&&st.childNodes.length===0&&log.length===0,"
            "'nothing moved: '+big.childNodes.length+' '+st.childNodes.length+' '+log);",
            "frames door births: no memory for the list refuses the verb");
        cut(0);
        door_close(&page);
        door_check(settled(), "frames door births: teardown returns every allocation");
    }

    /* The host's turn (os64_dom_births): the parser's iframes, owed since
     * they were parsed, hear their loads when the host turns them, an
     * `onload` attribute and a listener added since alike; an addressed
     * one is owed nothing, and a second turn finds nothing. */
    static const char parsed[] =
        "<!doctype html><html><head><title>parsed</title></head><body><div id=stage></div>"
        "<iframe id=p1 onload=\"heard.push('attr')\"></iframe><iframe id=p2></iframe>"
        "<iframe id=p3 src=\"https://a.test/z\" onload=\"heard.push('p3')\"></iframe></body></html>";
    if (door_birth_open(&page, &r, true, parsed, "frames door births, parsed: the page")) {
        door_run(page.realm, "globalThis.heard=[];", "frames door births, parsed: the record");
        door_check(os64_dom_births(page.binding, &out) && out.status == OS64_JS_OK,
            "frames door births, parsed: the host's turn dispatched");
        door_check(!os64_dom_births(page.binding, &out), "frames door births, parsed: a second turn finds none");
        door_run(page.realm, "assert(heard.join()==='attr'&&log.join()==='p1,p2','heard '+heard+' '+log);",
            "frames door births, parsed: each owed iframe heard once");
        door_close(&page);
        door_check(settled(), "frames door births, parsed: teardown returns every allocation");
    }
    /* An address set on a parsed iframe before the host's turn: the turn
     * still takes that debt (owed is the debt alone, whatever the
     * attributes say) and hears nothing for it; the address removed after
     * the turn is a navigation, which no later turn answers. */
    if (door_birth_open(&page, &r, true, parsed, "frames door births, parsed then addressed: the page")) {
        door_run(page.realm, "globalThis.heard=[];document.getElementById('p2').src='https://a.test/y';",
            "frames door births, parsed then addressed: p2 given an address");
        const os64_html_node_t *p2 = door_find(page.document->document, "p2");
        door_check(p2 != NULL && os64_html_iframe_born(p2), "frames door births, parsed then addressed: p2 is born still");
        door_check(os64_dom_births(page.binding, &out) && out.status == OS64_JS_OK,
            "frames door births, parsed then addressed: the host's turn dispatched");
        door_check(p2 != NULL && !os64_html_iframe_born(p2) && !os64_html_iframe_birth_loaded(p2),
            "frames door births, parsed then addressed: the turn judges p2 as it stands, born no more");
        door_run(page.realm, "assert(log.join()==='p1','heard '+log);document.getElementById('p2').removeAttribute('src');",
            "frames door births, parsed then addressed: p2 unheard, then its address removed");
        door_check(!os64_dom_births(page.binding, &out), "frames door births, parsed then addressed: no later turn finds p2");
        door_run(page.realm, "assert(log.join()==='p1','heard '+log);",
            "frames door births, parsed then addressed: p2 never heard");
        door_close(&page);
        door_check(settled(), "frames door births, parsed then addressed: teardown returns every allocation");
    }
    /* The count of lists in hand is held by the list and given back at its
     * end: the page's first list (a fragment of two) reads its second's
     * window null in the first's load, as K9 does; once the list has
     * ended, the parsed iframe still owed (the host has not turned it)
     * reads its window, being in no list. */
    if (door_birth_open(&page, &r, true, parsed, "frames door births, the count: the page")) {
        door_run(page.realm,
            "globalThis.heard=[];const fr=document.createDocumentFragment(),a=mk('ca'),b=mk('cb');let seen=null;"
            "fr.append(a,b);a.addEventListener('load',()=>{seen=b.contentWindow===null});"
            "assert(once(()=>st.append(fr))==='ca,cb'&&seen===true,'the first list: '+log+' '+seen);"
            "assert(document.getElementById('p2').contentWindow!==null,'after the list, an owed iframe in none');",
            "frames door births, the count: held by a list, given back at its end");
        door_close(&page);
        door_check(settled(), "frames door births, the count: teardown returns every allocation");
    }
    /* An owed iframe unlinked before the host's turn is owed no turn and
     * keeps no born document (libhtml's iframe_births_end), whatever
     * becomes of it: libhtml's own answers for the node, read after a
     * script removed it and kept it. */
    if (door_birth_open(&page, &r, true, parsed, "frames door births, unlinked: the page")) {
        const os64_html_node_t *root = page.document->document, *p2 = NULL;
        for (const os64_html_node_t *at = root; at != NULL && p2 == NULL;
             at = os64_html_shadow_including_next(root, at)) {
            const os64_html_attr_t *id = at->kind == OS64_HTML_ELEMENT ? os64_html_attr(at, "id") : NULL;
            if (id != NULL && strcmp(id->value, "p2") == 0) p2 = at;
        }
        door_check(p2 != NULL && os64_html_iframe_birth_owed(p2) && os64_html_iframe_born(p2),
            "frames door births, unlinked: the parsed iframe is owed, born");
        door_run(page.realm, "globalThis.gone=document.getElementById('p2');gone.remove();",
            "frames door births, unlinked: a script removes it and keeps it");
        door_check(p2 != NULL && !os64_html_iframe_birth_owed(p2) && !os64_html_iframe_born(p2) &&
                   !os64_html_iframe_birth_loaded(p2),
            "frames door births, unlinked: owed nothing, born no more, no load its own");
        door_run(page.realm, "document.body.append(gone);", "frames door births, unlinked: put back, its turn taken");
        door_check(p2 != NULL && !os64_html_iframe_birth_owed(p2) && os64_html_iframe_birth_loaded(p2),
            "frames door births, unlinked: the load of its new birth was its own");
        door_run(page.realm, "gone.src='f.html';", "frames door births, unlinked: sent to an address");
        door_check(p2 != NULL && !os64_html_iframe_born(p2) && os64_html_iframe_birth_loaded(p2),
            "frames door births, unlinked: born no more, and that load stays its own");
        door_run(page.realm, "gone.remove();document.body.append(gone);",
            "frames door births, unlinked: put back with the address");
        door_check(p2 != NULL && !os64_html_iframe_birth_loaded(p2),
            "frames door births, unlinked: this birth had no load of its own");
        door_close(&page);
        door_check(settled(), "frames door births, unlinked: teardown returns every allocation");
    }

    /* Frames off: no iframe hears a birth load, at a verb or at the host's
     * turn. */
    if (door_birth_open(&page, &r, false, parsed, "frames door births, frames off: the page")) {
        door_run(page.realm, "globalThis.heard=[];assert(once(()=>st.append(mk('off')))==='','off: '+log);",
            "frames door births, frames off: a verb fires nothing");
        door_check(!os64_dom_births(page.binding, &out), "frames door births, frames off: the host's turn fires nothing");
        door_run(page.realm, "assert(heard.length===0&&log.length===0,'heard '+heard+' '+log);",
            "frames door births, frames off: nothing heard");
        door_close(&page);
        door_check(settled(), "frames door births, frames off: teardown returns every allocation");
    }

    /* THE BOUND (Chrome 159 nests birth loads 43 deep, kit
     * chrome_f35_bound.txt): each load's listener inserts another iframe
     * with the same listener; the 44th is connected and hears nothing, and
     * no exception reaches the call or onerror. Once with stack for every
     * level, and once at the engine's small floor, where the engine's own
     * limit may come first: the document is sound either way. */
    static const char runaway[] =
        "let depth=0,deepest=0,threw=null;const errors=[];onerror=m=>{errors.push(String(m))};"
        "function R(){depth++;deepest=Math.max(deepest,depth);const g=document.createElement('iframe');"
        "g.addEventListener('load',R);st.append(g);depth--;}"
        "const f=mk('c0');f.addEventListener('load',R);try{st.append(f)}catch(x){threw=x}onerror=null;"
        "const count=st.querySelectorAll('iframe').length;"
        "const p=document.createElement('p');p.id='sound';st.append(p);"
        "assert(document.getElementById('sound')===p&&st.lastChild===p,'the document is sound');"
        "globalThis.bound={deepest,count,threw:String(threw),errors:errors.length};";
    door_stack_bytes = 4u << 20;
    if (door_birth_open(&page, &r, true, door_birth_html, "frames door births, the bound: the page")) {
        door_run(page.realm, runaway, "frames door births, the bound: the runaway");
        door_run(page.realm,
            "assert(bound.deepest===43&&bound.count===44&&bound.threw==='null'&&bound.errors===0,"
            "JSON.stringify(bound));",
            "frames door births, the bound: 43 deep, the 44th unheard, nothing thrown");
        door_close(&page);
        door_check(settled(), "frames door births, the bound: teardown returns every allocation");
    }
    door_stack_bytes = 128u << 10;
    if (door_birth_open(&page, &r, true, door_birth_html, "frames door births, the floor: the page")) {
        door_run(page.realm, runaway, "frames door births, the floor: the runaway");
        door_run(page.realm,
            "assert(bound.deepest>0&&bound.deepest<=43&&bound.count===bound.deepest+1&&bound.threw==='null',"
            "JSON.stringify(bound));",
            "frames door births, the floor: bounded, nothing reaching the call");
        door_close(&page);
        door_check(settled(), "frames door births, the floor: teardown returns every allocation");
    }
    door_stack_bytes = 0;
}

/* A store as a host keeps one: an image of a few short items, its identity
 * moved by every commit, the askings counted, the origin last asked as,
 * and a hook run inside the next commit (a host that runs a script while
 * its callback is out). */
#define DOOR_DISK_ITEMS 16
typedef struct {
    char key[DOOR_DISK_ITEMS][24], value[DOOR_DISK_ITEMS][48], origin[64];
    unsigned count, identities, loads, commits;
    uint64_t identity;
    void (*inside)(void *opaque);
    void *inside_opaque;
} DoorDisk;

static int door_disk_find(const DoorDisk *disk, const char *key, size_t length)
{
    for (unsigned i = 0; i < disk->count; i++)
        if (strlen(disk->key[i]) == length && !memcmp(disk->key[i], key, length)) return (int)i;
    return -1;
}

/* What the store holds for `key`, or NULL. */
static const char *door_disk_get(const DoorDisk *disk, const char *key)
{
    int at = door_disk_find(disk, key, strlen(key));
    return at < 0 ? NULL : disk->value[at];
}

static bool door_disk_put(void *opaque, const char *key, size_t key_length, const char *value, size_t value_length)
{
    DoorDisk *disk = opaque;
    int at = door_disk_find(disk, key, key_length);
    if (value == NULL) {
        if (at >= 0 && (unsigned)at != --disk->count) {
            memcpy(disk->key[at], disk->key[disk->count], sizeof(disk->key[at]));
            memcpy(disk->value[at], disk->value[disk->count], sizeof(disk->value[at]));
        }
        return true;
    }
    if (at < 0) {
        if (disk->count == DOOR_DISK_ITEMS || key_length >= sizeof(disk->key[0])) return true;
        at = (int)disk->count++;
        snprintf(disk->key[at], sizeof(disk->key[at]), "%.*s", (int)key_length, key);
    }
    snprintf(disk->value[at], sizeof(disk->value[at]), "%.*s", (int)value_length, value);
    return true;
}

static uint64_t door_disk_identity(void *opaque, const char *origin)
{
    DoorDisk *disk = opaque;
    snprintf(disk->origin, sizeof(disk->origin), "%s", origin);
    disk->identities++;
    return disk->identity;
}

static int64_t door_disk_load(void *opaque, const char *origin, void *out, size_t cap)
{
    DoorDisk *disk = opaque;
    snprintf(disk->origin, sizeof(disk->origin), "%s", origin);
    disk->loads++;
    char image[DOOR_DISK_ITEMS * 96 + 32];
    int length = snprintf(image, sizeof(image), "os64 storage 1\n");
    for (unsigned i = 0; i < disk->count; i++)
        length += snprintf(image + length, sizeof(image) - (size_t)length, "+%zu %zu\n%s%s\n", strlen(disk->key[i]),
            strlen(disk->value[i]), disk->key[i], disk->value[i]);
    if ((size_t)length <= cap) memcpy(out, image, (size_t)length);
    return length;
}

static os64_dom_storage_status_t door_disk_commit(void *opaque, const char *origin, const void *changes,
    size_t length)
{
    DoorDisk *disk = opaque;
    snprintf(disk->origin, sizeof(disk->origin), "%s", origin);
    disk->commits++;
    if (!os64_dom_storage_walk(changes, length, door_disk_put, disk)) return OS64_DOM_STORAGE_FAILED;
    disk->identity++;
    void (*inside)(void *) = disk->inside;
    disk->inside = NULL;
    if (inside) inside(disk->inside_opaque);
    return OS64_DOM_STORAGE_OK;
}

/* `binding`'s localStorage reaches `disk`; NULL, no provider. */
static void door_disk_provider(os64_dom_t *binding, DoorDisk *disk)
{
    const os64_dom_storage_t provider = {door_disk_identity, door_disk_load, door_disk_commit, disk};
    os64_dom_set_storage(binding, OS64_DOM_STORAGE_LOCAL, disk ? &provider : NULL);
}

static const char door_storage_html[] =
    "<!doctype html><html><head><title>parent</title></head><body>"
    "<iframe id=f0></iframe><iframe id=f1></iframe><iframe id=f2></iframe><iframe id=f3></iframe>"
    "<iframe id=f4></iframe><iframe id=f5></iframe><iframe id=f6></iframe></body></html>";
static const char door_storage_child_html[] = "<html><head></head><body></body></html>";

/* The page, with a frames hook as yonder sets one, so a frame whose iframe
 * is removed reads as removed from that moment. */
static bool door_storage_open(DoorPage *page)
{
    os64_js_outcome_t out;
    return door_open_showing(page, true, true, door_storage_html) && door_root(page) &&
        os64_dom_frames_wanted(page->cluster, door_act_wanted, NULL, &out) == OS64_JS_OK;
}

/* A child of `origin` at `url` (with sandbox word `sandbox`, which names
 * its own address), seated in the page's iframe `id`. */
static os64_dom_child_t door_storage_frame(DoorPage *page, const way_origin_t *origin, const char *url,
    uint32_t sandbox, const char *id)
{
    os64_js_outcome_t out;
    DoorSandboxHeard heard = {0};
    os64_dom_child_t child = sandbox
        ? door_sandbox_child(page, origin, door_storage_child_html, sandbox, &heard, NULL, &out)
        : door_child_showing(page, origin, url, door_storage_child_html, NULL);
    os64_dom_context_result_t made = os64_dom_context_create(page->cluster, page->context, child.binding,
        door_find(page->document->document, id), "", &out);
    door_check(child.state == OS64_DOM_CHILD_ACTIVE && made.context && made.consumed, url);
    return child;
}

/* The frame in iframe `id` gone: removed by a script of the page, its
 * context discarded and its binding's departure finished, as a host does. */
static void door_storage_remove(DoorPage *page, os64_dom_child_t *child, const char *id, const char *what)
{
    char script[96];
    snprintf(script, sizeof(script), "document.getElementById('%s').remove();", id);
    door_run(page->realm, script, what);
    os64_js_outcome_t out;
    os64_dom_context_t *context = NULL;
    for (unsigned i = 0; (context = os64_dom_context_child(page->context, i)) != NULL; i++)
        if (os64_dom_context_active(context, os64_dom_context_generation(context)) == child->binding) break;
    door_check(context && os64_dom_context_discard(context, os64_dom_context_generation(context), true, &out) == OS64_JS_OK &&
        os64_dom_depart_finish(child->binding, &out) == OS64_JS_OK, what);
}

typedef struct {
    os64_js_realm_t *realm;
    DoorDisk *disk;
    os64_js_status_t status;
    unsigned identities;
} DoorInsideRun;

/* A host that runs a script in another member while its own commit is
 * out: what the member's first touch asked the store is kept. */
static void door_inside_run(void *opaque)
{
    DoorInsideRun *run = opaque;
    static const char source[] = "localStorage.setItem('b','2');globalThis.heardA=localStorage.getItem('a');";
    unsigned before = run->disk->identities;
    os64_js_outcome_t out;
    run->status = os64_js_realm_run(run->realm, source, sizeof(source) - 1, "inside a commit", &out);
    run->identities = run->disk->identities - before;
}

/* F3.14: one storage area for each origin and kind, the cluster's, and each
 * same-origin window's Storage a view of it (IFRAME.md § As built F.14).
 * The page and its frames' rows are the kit's chrome_f314.txt. */
static void door_storage_share_cases(door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    DoorPage page;
    door_check(door_storage_open(&page),
        "frames door storage: the page");
    way_origin_t opaque;
    door_check(os64_dom_cluster_opaque_origin(page.cluster, &opaque), "frames door storage: an opaque origin");
    os64_dom_child_t blank = door_storage_frame(&page, &page.a, "about:blank", 0, "f0");
    os64_dom_child_t addressed = door_storage_frame(&page, &page.a, "https://a.test/first", 0, "f1");
    os64_dom_child_t srcdoc = door_storage_frame(&page, &page.a, "about:srcdoc", 0, "f2");
    os64_dom_child_t other = door_storage_frame(&page, &page.b, "https://b.test/other", 0, "f3");
    os64_dom_child_t kept = door_storage_frame(&page, &page.a, "sandbox allow-same-origin", WAY_SANDBOX_FORMS, "f4");
    os64_dom_child_t blob = door_storage_frame(&page, &page.a, "blob:https://a.test/0b", 0, "f5");
    os64_dom_child_t refused = door_storage_frame(&page, &opaque, "sandbox", WAY_SANDBOX_FORMS | WAY_SANDBOX_ORIGIN,
        "f6");
    DoorDisk disk = {0}, theirs = {0};
    os64_dom_t *ours[] = {page.binding, blank.binding, addressed.binding, srcdoc.binding, kept.binding,
        blob.binding, refused.binding};
    for (size_t i = 0; i < sizeof(ours) / sizeof(ours[0]); i++) door_disk_provider(ours[i], &disk);
    door_disk_provider(other.binding, &theirs);

    door_run(page.realm,
        "const b=frames[0],f=frames[1],s=frames[2];"
        "b.localStorage.setItem('a','1');"
        "assert(localStorage.getItem('a')==='1','the page reads a frame\\'s set in the same task');"
        "localStorage.setItem('c','3');"
        "assert(f.localStorage.getItem('c')==='3'&&s.localStorage.getItem('c')==='3','and its frames the page\\'s');"
        "f.localStorage.removeItem('a');"
        "assert(localStorage.getItem('a')===null&&b.localStorage.getItem('a')===null,'a removal too');"
        "s.sessionStorage.setItem('ss','x');"
        "assert(sessionStorage.getItem('ss')==='x'&&b.sessionStorage.getItem('ss')==='x','and session storage');"
        "assert(localStorage!==b.localStorage&&b.localStorage!==f.localStorage,'each window its own Storage');"
        "f.localStorage.setItem('d','4');"
        "const keys=w=>{const k=[];for(let i=0;i<w.localStorage.length;i++)k.push(w.localStorage.key(i));return k.join()};"
        "assert(localStorage.length===2&&keys(window)==='c,d'&&keys(b)==='c,d'&&keys(s)==='c,d'&&keys(f)==='c,d',"
        "'length and key() agree: '+keys(window));"
        "assert(Object.keys(f.localStorage).join()==='c,d'&&b.localStorage.d==='4'&&'c' in s.localStorage,"
        "'the named properties');"
        "localStorage.setItem('e','5');"
        "assert(Object.keys(b.localStorage).join()==='c,d,e'&&b.localStorage.hasOwnProperty('e'),"
        "'a set by the page is a frame\\'s own property at once');",
        "frames door storage: the page and its same-origin frames share each area in one task");
    door_check(disk.identities == 1 && disk.loads == 1 && disk.commits == 0 && !strcmp(disk.origin, "https://a.test"),
        "frames door storage: one asking of the store for the area, through the first window to touch it");
    door_run(other.realm,
        "assert(localStorage.length===0&&localStorage.getItem('c')===null&&localStorage.key(0)===null&&"
        "Object.keys(localStorage).length===0&&!('c' in localStorage),'another origin sees none of the page\\'s');"
        "localStorage.setItem('c','b');",
        "frames door storage: a cross-origin frame has its own origin's area");
    door_check(!strcmp(theirs.origin, "https://b.test"), "frames door storage: asked as its own origin");
    door_run(page.realm, "assert(localStorage.getItem('c')==='3'&&localStorage.length===3,'the page keeps its own');",
        "frames door storage: the cross-origin frame's set is not the page's");
    door_run(kept.realm, "assert(self.origin==='https://a.test'&&localStorage.getItem('c')==='3','a view');",
        "frames door storage: a sandboxed frame with allow-same-origin is a view of the page's area");
    door_run(blob.realm,
        "assert(localStorage.getItem('d')==='4','a view');localStorage.setItem('bl','1');",
        "frames door storage: a blob: frame, of the page's origin, is a view of its area");
    door_run(refused.realm, "denied(()=>localStorage);denied(()=>sessionStorage);",
        "frames door storage: a sandboxed frame without allow-same-origin is refused");
    door_run(page.realm, "assert(localStorage.getItem('bl')==='1','the blob: frame\\'s set');",
        "frames door storage: the page reads the blob: frame's set");

    os64_dom_storage_settle(page.binding);
    door_check(disk.commits == 1 && door_disk_get(&disk, "c") && !strcmp(door_disk_get(&disk, "c"), "3") &&
        door_disk_get(&disk, "bl") && !door_disk_get(&disk, "a"),
        "frames door storage: the page's settle commits every view's changes");
    for (size_t i = 1; i < sizeof(ours) / sizeof(ours[0]); i++) os64_dom_storage_settle(ours[i]);
    door_check(disk.commits == 1 && os64_dom_storage_due(blank.binding) == UINT64_MAX,
        "frames door storage: and leaves the frames' settles nothing to commit");
    door_disk_put(&disk, "m", 1, "moved", 5);
    disk.identity++;
    unsigned loads = disk.loads;
    door_run(srcdoc.realm, "assert(localStorage.getItem('m')==='moved','the store moved');",
        "frames door storage: a store moved by another window is read at the next task");
    door_run(page.realm, "assert(localStorage.getItem('m')==='moved'&&frames[0].localStorage.m==='moved','by all');",
        "frames door storage: by every view of the area");
    door_check(disk.loads == loads + 1, "frames door storage: read once for every view");

    door_run(page.realm,
        "localStorage.setItem('z','1');"
        "assert(frames[2].localStorage.getItem('z')==='1','before');",
        "frames door storage: a change not yet committed");
    os64_dom_storage_forget(page.binding);
    door_run(srcdoc.realm, "assert(localStorage.getItem('z')===null&&localStorage.getItem('m')==='moved','forgot');",
        "frames door storage: forgetting the page's areas forgets them for every view");

    door_run(page.realm,
        "const s=frames[1].localStorage;document.getElementById('f1').remove();"
        "denied(()=>s.getItem('c'));denied(()=>s.length);denied(()=>s.key(0));denied(()=>{s.x='1'});"
        "denied(()=>Storage.prototype.setItem.call(s,'k','v'));"
        "assert(localStorage.getItem('c')==='3','the page\\'s own still answers');",
        "frames door storage: a removed frame's Storage refuses in the task that removed it");
    door_close(&page);
    door_check(settled(), "frames door storage: teardown returns every allocation");

    /* The only writer, a frame removed in the task it wrote in: its change
     * is committed by the page's settle, or with no other view, by its own
     * binding's drain. */
    door_check(door_storage_open(&page),
        "frames door storage, removed writer: the page");
    os64_dom_child_t writer = door_storage_frame(&page, &page.a, "https://a.test/writer", 0, "f0");
    os64_dom_child_t alone = door_storage_frame(&page, &page.a, "https://a.test/alone", 0, "f1");
    memset(&disk, 0, sizeof(disk));
    door_disk_provider(page.binding, &disk);
    door_disk_provider(writer.binding, &disk);
    door_disk_provider(alone.binding, &disk);
    door_run(writer.realm, "localStorage.setItem('w','1');", "frames door storage, removed writer: the frame writes");
    door_run(page.realm,
        "const s=frames[0].localStorage;document.getElementById('f0').remove();denied(()=>s.length);"
        "assert(localStorage.getItem('w')==='1','the page\\'s own view holds it');",
        "frames door storage, removed writer: and is removed");
    os64_dom_storage_settle(page.binding);
    door_check(door_disk_get(&disk, "w") && disk.commits == 1,
        "frames door storage, removed writer: the page's settle commits its change");
    door_storage_remove(&page, &alone, "f1", "frames door storage, removed writer: the second frame goes");
    door_close(&page);
    door_check(settled(), "frames door storage, removed writer: teardown returns every allocation");

    door_check(door_storage_open(&page),
        "frames door storage, lone writer: the page");
    writer = door_storage_frame(&page, &page.a, "https://a.test/writer", 0, "f0");
    memset(&disk, 0, sizeof(disk));
    door_disk_provider(page.binding, &disk);
    door_disk_provider(writer.binding, &disk);
    door_run(writer.realm, "localStorage.setItem('w','1');", "frames door storage, lone writer: the frame writes");
    door_storage_remove(&page, &writer, "f0", "frames door storage, lone writer: and goes");
    door_check(door_disk_get(&disk, "w") && disk.commits == 1,
        "frames door storage, lone writer: its binding's drain commits its change");
    door_close(&page);
    door_check(settled(), "frames door storage, lone writer: teardown returns every allocation");

    /* A cluster whose members do not all have a provider: one without asks
     * nothing and commits nothing, and its changes are committed through a
     * member that has one. */
    door_check(door_storage_open(&page),
        "frames door storage, mixed: the page");
    os64_dom_child_t with = door_storage_frame(&page, &page.a, "https://a.test/with", 0, "f0");
    os64_dom_child_t without = door_storage_frame(&page, &page.a, "https://a.test/without", 0, "f1");
    memset(&disk, 0, sizeof(disk));
    door_disk_put(&disk, "s", 1, "stored", 6);
    disk.identity = 1;
    door_disk_provider(with.binding, &disk);
    door_run(page.realm, "assert(localStorage.getItem('s')===null,'no provider, no store');localStorage.setItem('p','1');",
        "frames door storage, mixed: the page, with no provider, touches first");
    door_run(without.realm, "localStorage.setItem('q','2');assert(localStorage.getItem('p')==='1','shared');",
        "frames door storage, mixed: a frame with none writes");
    door_check(disk.identities == 0 && disk.loads == 0, "frames door storage, mixed: neither asked the store");
    door_check(os64_dom_storage_due(page.binding) == UINT64_MAX && os64_dom_storage_due(without.binding) == UINT64_MAX &&
        os64_dom_storage_due(with.binding) == UINT64_MAX,
        "frames door storage, mixed: nothing is due before the member with a provider has a view");
    door_run(with.realm,
        "assert(localStorage.getItem('s')==='stored'&&localStorage.getItem('p')==='1'&&localStorage.getItem('q')==='2',"
        "'the store with the changes over it');",
        "frames door storage, mixed: the member with a provider reads the store");
    door_check(disk.identities == 1 && disk.loads == 1 && os64_dom_storage_due(with.binding) == 0 &&
        os64_dom_storage_due(page.binding) == UINT64_MAX,
        "frames door storage, mixed: due through it alone");
    os64_dom_storage_settle(page.binding);
    os64_dom_storage_settle(without.binding);
    door_check(disk.commits == 0, "frames door storage, mixed: a settle with no provider commits nothing");
    os64_dom_storage_settle(with.binding);
    door_check(disk.commits == 1 && door_disk_get(&disk, "p") && door_disk_get(&disk, "q"),
        "frames door storage, mixed: its settle commits every member's changes");
    door_run(without.realm, "localStorage.setItem('r','3');", "frames door storage, mixed: another change");
    door_storage_remove(&page, &without, "f1", "frames door storage, mixed: the member with none goes");
    door_check(disk.commits == 1 && os64_dom_storage_due(with.binding) != UINT64_MAX,
        "frames door storage, mixed: its drain commits nothing, and the change stays owed");
    door_clock_ms += OS64_DOM_STORAGE_COMMIT_MS;
    os64_dom_storage_settle(with.binding);
    door_check(disk.commits == 2 && door_disk_get(&disk, "r"),
        "frames door storage, mixed: committed through the member with a provider");
    door_clock_ms = 0;
    door_close(&page);
    door_check(settled(), "frames door storage, mixed: teardown returns every allocation");

    /* A frame's first read of an area the page made, under each of its
     * allocations refused: its view, and the page's changes handed over
     * before the store is read. A refusal leaves the area as it was, and a
     * later task's read is whole. */
    door_check(door_storage_open(&page), "frames door storage, sweep: the page");
    with = door_storage_frame(&page, &page.a, "https://a.test/with", 0, "f0");
    memset(&disk, 0, sizeof(disk));
    door_disk_put(&disk, "s", 1, "stored", 6);
    disk.identity = 1;
    door_disk_provider(with.binding, &disk);
    door_run(page.realm, "localStorage.setItem('p','1');", "frames door storage, sweep: the page, with no provider, writes");
    bool whole = false;
    for (size_t at = 1; at < 64 && !whole; at++) {
        static const char read[] = "try{globalThis.got=localStorage.getItem('s')+localStorage.getItem('p')}"
            "catch(e){globalThis.got=e.name}";
        os64_js_outcome_t out;
        cut(at);
        door_check(os64_js_realm_run(with.realm, read, sizeof(read) - 1, "sweep", &out) == OS64_JS_OK,
            "frames door storage, sweep: the read runs");
        whole = !cut_end();
        os64_dom_storage_settle(with.binding);
    }
    door_check(whole, "frames door storage, sweep: a read under every refusal, then whole");
    door_run(with.realm,
        "assert(localStorage.getItem('s')==='stored'&&localStorage.getItem('p')==='1','the store and the page\\'s set');",
        "frames door storage, sweep: what the frame reads after");
    door_clock_ms += OS64_DOM_STORAGE_COMMIT_MS;
    os64_dom_storage_settle(with.binding);
    door_check(door_disk_get(&disk, "p") && door_disk_get(&disk, "s"),
        "frames door storage, sweep: the page's set reaches the store");
    door_clock_ms = 0;
    door_close(&page);
    door_check(settled(), "frames door storage, sweep: teardown returns every allocation");

    /* A member's first touch while another member's provider is out: it
     * asks nothing, and the next task asks, as after a failed load. */
    door_check(door_storage_open(&page),
        "frames door storage, mid-loan: the page");
    os64_dom_child_t late = door_storage_frame(&page, &page.a, "https://a.test/late", 0, "f0");
    memset(&disk, 0, sizeof(disk));
    door_disk_provider(page.binding, &disk);
    door_disk_provider(late.binding, &disk);
    DoorInsideRun inside = {late.realm, &disk, -1, 0};
    disk.inside = door_inside_run;
    disk.inside_opaque = &inside;
    door_run(page.realm, "localStorage.setItem('a','1');", "frames door storage, mid-loan: the page writes");
    os64_dom_storage_settle(page.binding);
    door_check(disk.commits == 1 && inside.status == OS64_JS_OK && inside.identities == 0,
        "frames door storage, mid-loan: a script run inside the commit touches without asking");
    door_run(late.realm, "assert(heardA==='1','it read the area');", "frames door storage, mid-loan: what it read");
    unsigned asked = disk.identities;
    os64_dom_storage_settle(late.binding);
    door_run(late.realm, "assert(localStorage.getItem('b')==='2','its own');", "frames door storage, mid-loan: next task");
    door_check(disk.identities == asked + 1, "frames door storage, mid-loan: the next task asks");
    door_clock_ms += OS64_DOM_STORAGE_COMMIT_MS;
    os64_dom_storage_settle(late.binding);
    door_check(disk.commits == 2 && door_disk_get(&disk, "b") && door_disk_get(&disk, "a"),
        "frames door storage, mid-loan: what it wrote is committed");
    door_clock_ms = 0;
    door_close(&page);
    door_check(settled(), "frames door storage, mid-loan: teardown returns every allocation");

    /* The quota is the area's, counted once for every view. */
    door_check(door_storage_open(&page),
        "frames door storage, quota: the page");
    door_storage_frame(&page, &page.a, "https://a.test/quota", 0, "f0");
    door_run(page.realm,
        "const big='x'.repeat(1400000),f=frames[0];localStorage.setItem('q',big);"
        "let e;try{f.localStorage.setItem('r',big)}catch(x){e=x}"
        "assert(e&&e.name==='QuotaExceededError','the frame\\'s set passes the area\\'s quota');"
        "assert(f.localStorage.getItem('r')===null&&localStorage.length===1,'and changes nothing');"
        "f.localStorage.removeItem('q');f.localStorage.setItem('r',big);"
        "assert(localStorage.getItem('r').length===1400000,'room again once the page\\'s is gone');",
        "frames door storage, quota: counted once for every view");
    door_close(&page);
    door_check(settled(), "frames door storage, quota: teardown returns every allocation");
}

/* What a window of the page's origin records of each `storage` event it
 * hears (`heard`, taken by take()), and L(), the line a trusted one from a
 * write of the page's or a frame's should make: its key, old and new values,
 * url and storageArea, then isTrusted, bubbles, cancelable, its constructor
 * being this window's StorageEvent, its target this window, and its phase.
 * U names the page's and two frames' addresses, read while all are there. */
static const char door_storage_listen[] =
    "globalThis.heard=[];globalThis.take=()=>{const h=heard.join(';');heard.length=0;return h};"
    "globalThis.U={page:parent.document.URL,blank:parent.frames[0].document.URL,srcdoc:parent.frames[2].document.URL};"
    "globalThis.L=(k,o,n,u,a)=>[k,o,n,u,a||'local',true,false,false,true,true,2].map(v=>v===null?'':v).join('|');"
    "addEventListener('storage',e=>heard.push([e.key,e.oldValue,e.newValue,e.url,"
    "e.storageArea===localStorage?'local':e.storageArea===sessionStorage?'session':String(e.storageArea),"
    "e.isTrusted,e.bubbles,e.cancelable,e.constructor===StorageEvent,e.target===window,e.eventPhase]"
    ".map(v=>v===null?'':v).join('|')));";
/* A window of another origin records only that it heard one. */
static const char door_storage_listen_other[] =
    "globalThis.heard=[];globalThis.take=()=>{const h=heard.join(';');heard.length=0;return h};"
    "addEventListener('storage',e=>heard.push(String(e.key)));";

/* `body` as one task of `binding`'s, closed as a host closes one: the
 * script's own outcome, a clean one, is what the settle folds into. */
static void door_storage_task(os64_dom_t *binding, os64_js_realm_t *realm, const char *body, const char *what)
{
    door_run(realm, body, what);
    os64_js_outcome_t out;
    memset(&out, 0, sizeof(out));
    bool ended = os64_dom_script_ended(binding, what, &out);
    if (!ended || out.status != OS64_JS_OK)
        fprintf(stderr, "frames door task %s: ended=%d status=%d message=%s\n", what, ended, out.status, out.message);
    door_check(ended && out.status == OS64_JS_OK, what);
}

/* Every task the windows were given, run: how many. */
static unsigned door_storage_fire(os64_dom_t *const *bindings, size_t count)
{
    unsigned ran = 0;
    os64_js_outcome_t out;
    for (size_t i = 0; i < count; i++)
        while (ran < 256 && os64_dom_message_fire(bindings[i], &out)) {
            if (out.status != OS64_JS_OK)
                fprintf(stderr, "frames door storage task at %zu: status=%d message=%s\n", i, out.status, out.message);
            door_check(out.status == OS64_JS_OK, "frames door storage events: a task runs clean");
            ran++;
        }
    return ran;
}

/* What `realm`'s window heard since the last take must be `want`, a JS
 * expression. */
static void door_storage_heard(os64_js_realm_t *realm, const char *want, const char *what)
{
    char body[768];
    snprintf(body, sizeof(body), "{const h=take(),w=(%s);assert(h===w,'heard '+h+' wanted '+w)}", want);
    door_run(realm, body, what);
}

/* F3.14: the `storage` event. A write that changes an area tells every
 * other window of the page with the area's origin, each with a task of its
 * own queued as the writer's task closes; a window of another origin,
 * and the writer, hear nothing (the kit's chrome_f314.txt, its E rows). */
static void door_storage_event_cases(door_settled_fn settled)
{
    DoorPage page;
    door_check(door_storage_open(&page), "frames door storage events: the page");
    way_origin_t opaque;
    door_check(os64_dom_cluster_opaque_origin(page.cluster, &opaque), "frames door storage events: an opaque origin");
    os64_dom_child_t blank = door_storage_frame(&page, &page.a, "about:blank", 0, "f0");
    os64_dom_child_t addressed = door_storage_frame(&page, &page.a, "https://a.test/first", 0, "f1");
    os64_dom_child_t srcdoc = door_storage_frame(&page, &page.a, "about:srcdoc", 0, "f2");
    os64_dom_child_t other = door_storage_frame(&page, &page.b, "https://b.test/other", 0, "f3");
    os64_dom_child_t kept = door_storage_frame(&page, &page.a, "sandbox allow-same-origin", WAY_SANDBOX_FORMS, "f4");
    os64_dom_child_t blob = door_storage_frame(&page, &page.a, "blob:https://a.test/0b", 0, "f5");
    os64_dom_child_t refused = door_storage_frame(&page, &opaque, "sandbox", WAY_SANDBOX_FORMS | WAY_SANDBOX_ORIGIN,
        "f6");
    os64_dom_t *const all[] = {page.binding, blank.binding, addressed.binding, srcdoc.binding, other.binding,
        kept.binding, blob.binding, refused.binding};
    const size_t count = sizeof(all) / sizeof(all[0]);
    os64_js_realm_t *const same[] = {page.realm, blank.realm, addressed.realm, srcdoc.realm, kept.realm, blob.realm};
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++)
        door_run(same[i], door_storage_listen, "frames door storage events: a same-origin window listens");
    door_run(other.realm, door_storage_listen_other, "frames door storage events: the cross-origin frame listens");
    door_run(refused.realm, door_storage_listen_other, "frames door storage events: the opaque frame listens");

    /* A set of the page's: every same-origin frame hears it. */
    door_storage_task(page.binding, page.realm, "localStorage.setItem('k','v');",
        "frames door storage events: the page sets a key");
    door_check(door_storage_fire(all, count) == 5, "frames door storage events: five windows are given a task");
    door_storage_heard(page.realm, "''", "frames door storage events: the writer hears nothing");
    for (size_t i = 1; i < sizeof(same) / sizeof(same[0]); i++)
        door_storage_heard(same[i], "L('k',null,'v',U.page)",
            "frames door storage events: each same-origin frame hears the page's set, with every field");
    door_storage_heard(other.realm, "''", "frames door storage events: the cross-origin frame hears nothing");
    door_storage_heard(refused.realm, "''", "frames door storage events: the opaque sandboxed frame hears nothing");

    /* A frame's write: its url is the frame's, and the page hears it. */
    door_storage_task(page.binding, page.realm, "frames[0].localStorage.setItem('k','w');",
        "frames door storage events: the about:blank frame sets the key");
    door_storage_fire(all, count);
    door_storage_heard(blank.realm, "''", "frames door storage events: the frame that wrote hears nothing");
    door_storage_heard(page.realm, "L('k','v','w',U.blank)", "frames door storage events: the page hears it");
    door_storage_heard(srcdoc.realm, "L('k','v','w',U.blank)", "frames door storage events: and its siblings");
    for (size_t i = 2; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");
    door_storage_task(srcdoc.binding, srcdoc.realm, "localStorage.removeItem('k');",
        "frames door storage events: the srcdoc frame removes it");
    door_storage_fire(all, count);
    door_storage_heard(page.realm, "U.srcdoc==='about:srcdoc'?L('k','w',null,'about:srcdoc'):'srcdoc '+U.srcdoc",
        "frames door storage events: a removal, its url about:srcdoc");
    for (size_t i = 1; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");

    /* No change, no event: the same value, an absent key, an empty area. */
    door_storage_task(page.binding, page.realm, "localStorage.setItem('n','1');", "frames door storage events: n set");
    door_storage_fire(all, count);
    for (size_t i = 1; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");
    door_storage_task(page.binding, page.realm,
        "localStorage.setItem('n','1');localStorage.removeItem('absent');sessionStorage.clear();"
        "frames[1].sessionStorage.clear();",
        "frames door storage events: writes that change nothing");
    door_check(door_storage_fire(all, count) == 0, "frames door storage events: tell nobody");

    /* clear(): key and both values null; a named set; session storage. */
    door_storage_task(page.binding, page.realm,
        "localStorage.clear();localStorage.named='x';sessionStorage.setItem('ss','1');",
        "frames door storage events: a clear, a named set and a session set");
    door_storage_fire(all, count);
    door_storage_heard(kept.realm, "[L(null,null,null,U.page),L('named',null,'x',U.page),"
        "L('ss',null,'1',U.page,'session')].join(';')",
        "frames door storage events: in order, each storageArea the listener's own of its kind");

    /* Three writes in one task, the page's, a frame's and the page's again:
     * each window hears the others', in the order written. */
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");
    door_storage_task(page.binding, page.realm,
        "localStorage.setItem('t','1');frames[0].localStorage.setItem('t','2');localStorage.setItem('t','1');",
        "frames door storage events: three writes");
    door_storage_fire(all, count);
    door_storage_heard(page.realm, "L('t','1','2',U.blank)", "frames door storage events: the page hears the frame's");
    door_storage_heard(blank.realm, "L('t',null,'1',U.page)+';'+L('t','2','1',U.page)",
        "frames door storage events: the frame hears the page's two");
    door_storage_heard(srcdoc.realm, "[L('t',null,'1',U.page),L('t','1','2',U.blank),L('t','2','1',U.page)].join(';')",
        "frames door storage events: a sibling hears all three, in order");
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");

    /* The handler; and a listener added later in the writer's task hears. */
    door_run(addressed.realm, "assert('onstorage' in window&&onstorage===null,'present');"
        "onstorage=e=>{globalThis.viaHandler=e.key};", "frames door storage events: onstorage");
    door_storage_task(page.binding, page.realm,
        "localStorage.setItem('late','1');const s=frames[2];s.addEventListener('storage',e=>{s.lateHeard=e.key});",
        "frames door storage events: a listener added after the write");
    door_storage_fire(all, count);
    door_run(addressed.realm, "assert(viaHandler==='late','the handler heard');", "frames door storage events: onstorage heard");
    door_run(srcdoc.realm, "assert(lateHeard==='late','late');",
        "frames door storage events: a listener added after the write, in its task, hears it");
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");

    /* The cross-origin frame's write is heard by no window of the page's
     * origin, and by no window at all (it has no peer). */
    door_storage_task(other.binding, other.realm, "localStorage.setItem('c','b');",
        "frames door storage events: the cross-origin frame writes");
    door_check(door_storage_fire(all, count) == 0, "frames door storage events: and no window is told");

    /* A listener removed in the writer's task hears nothing, and is given
     * no task; a writer removed in it is heard by the rest, with its url. */
    door_storage_task(page.binding, page.realm, "localStorage.setItem('rm0','1');",
        "frames door storage events: the page writes, every listener there");
    unsigned before_removal = door_storage_fire(all, count);
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");
    door_storage_task(page.binding, page.realm,
        "localStorage.setItem('rm','1');document.getElementById('f1').remove();",
        "frames door storage events: the page writes and removes a listening frame");
    door_check(door_storage_fire(all, count) + 1 == before_removal,
        "frames door storage events: the removed frame is given no task");
    door_storage_heard(addressed.realm, "''", "frames door storage events: the removed frame hears nothing");
    door_storage_heard(srcdoc.realm, "L('rm',null,'1',U.page)", "frames door storage events: the rest do");
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");
    door_storage_task(page.binding, page.realm,
        "frames[0].localStorage.setItem('gone','1');document.getElementById('f0').remove();",
        "frames door storage events: a frame writes and is removed");
    door_storage_fire(all, count);
    door_storage_heard(page.realm, "L('gone',null,'1',U.blank)", "frames door storage events: the page hears the removed writer");
    door_storage_heard(kept.realm, "L('gone',null,'1',U.blank)", "frames door storage events: and its siblings");
    door_storage_heard(blank.realm, "''", "frames door storage events: the removed writer hears nothing");
    /* A window removed after its task was queued, before the task runs. */
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) door_run(same[i], "take()", "reset");
    door_storage_task(page.binding, page.realm, "localStorage.setItem('queued','1');",
        "frames door storage events: the page writes");
    door_run(page.realm, "document.getElementById('f5').remove();",
        "frames door storage events: a listening frame is removed before its task runs");
    door_storage_fire(all, count);
    door_storage_heard(blob.realm, "''", "frames door storage events: and hears nothing");
    door_storage_heard(kept.realm, "L('queued',null,'1',U.page)", "frames door storage events: its sibling hears it");
    door_close(&page);
    door_check(settled(), "frames door storage events: teardown returns every allocation");

    /* StorageEvent itself (the E rows' StorageEvent lines). */
    door_check(door_storage_open(&page), "frames door StorageEvent: the page");
    door_run(page.realm,
        "assert(typeof StorageEvent==='function'&&StorageEvent.length===1,'the interface');"
        "let e=new StorageEvent('storage',{key:'k',oldValue:null,newValue:'n',url:'u',storageArea:localStorage});"
        "assert([e.key,e.oldValue,e.newValue,e.url,e.storageArea===localStorage,e.isTrusted,e.bubbles].join('|')"
        "==='k||n|u|true|false|false','made');"
        "e=new StorageEvent('storage');"
        "assert(e.key===null&&e.oldValue===null&&e.newValue===null&&e.url===''&&e.storageArea===null,'defaults');"
        "let t;try{new StorageEvent('storage',{storageArea:{}})}catch(x){t=x}"
        "assert(t instanceof TypeError,'a storageArea that is no Storage');"
        "const read=[];new StorageEvent('storage',{get url(){read.push('url');return 'u'},"
        "get key(){read.push('key');return 'k'},get oldValue(){read.push('oldValue')},"
        "get newValue(){read.push('newValue')},get storageArea(){read.push('storageArea')}});"
        "assert(read.join()==='key,newValue,oldValue,storageArea,url','members read in name order: '+read);"
        "e=document.createEvent('StorageEvent');"
        "e.initStorageEvent('storage',false,false,'k','o','n','u',sessionStorage);"
        "assert([e.constructor.name,e.key,e.oldValue,e.newValue,e.url,e.storageArea===sessionStorage].join('|')"
        "==='StorageEvent|k|o|n|u|true','initStorageEvent');"
        "let h;addEventListener('storage',x=>{h=x});dispatchEvent(new StorageEvent('storage',{key:'syn'}));"
        "assert(h&&h.key==='syn'&&!h.isTrusted&&h.storageArea===null,'a synthetic event');"
        "assert(Object.getOwnPropertyNames(StorageEvent.prototype).join()==="
        "'constructor,key,oldValue,newValue,url,storageArea,initStorageEvent'||"
        "Object.getOwnPropertyNames(StorageEvent.prototype).join()==="
        "'key,oldValue,newValue,url,storageArea,initStorageEvent,constructor',"
        "Object.getOwnPropertyNames(StorageEvent.prototype).join());",
        "frames door StorageEvent: the interface, as Chrome 159 has it");
    door_close(&page);
    door_check(settled(), "frames door StorageEvent: teardown returns every allocation");
}

/* `binding`'s task closed as a host closes one, its script run before. */
static void door_storage_end(os64_dom_t *binding, const char *what)
{
    os64_js_outcome_t out;
    memset(&out, 0, sizeof(out));
    door_check(os64_dom_script_ended(binding, what, &out) && out.status == OS64_JS_OK, what);
}

/* A window made in the writer's task, after the write (the kit's
 * chrome_f314n.txt): the flush asks the cluster as it stands at the task's
 * close, so the new window hears the write when it listens by then, and a
 * listener added a task later hears nothing. Chrome 159's new window hears
 * it even when no window of the origin existed at the write; yonder made no
 * record then, so it hears nothing (DEBTS.md). */
static void door_storage_late_window_cases(door_settled_fn settled)
{
    DoorPage page;
    door_check(door_storage_open(&page), "frames door late window: the page");
    /* N0: no other window at the write. */
    door_run(page.realm, "localStorage.setItem('n0','v');", "frames door late window: the page writes alone");
    os64_dom_child_t first = door_storage_frame(&page, &page.a, "about:blank", 0, "f0");
    door_run(first.realm, door_storage_listen_other, "frames door late window: a window made after it listens");
    door_storage_end(page.binding, "frames door late window: the writer's task closes");
    os64_dom_t *const all[] = {page.binding, first.binding};
    door_check(door_storage_fire(all, 2) == 0, "frames door late window: no record, so no task");
    door_storage_heard(first.realm, "''", "frames door late window: the window made after a lone write hears nothing");
    /* N1: a listening window at the write, a second made after it. */
    door_run(page.realm, "localStorage.setItem('n1','v');", "frames door late window: the page writes again");
    os64_dom_child_t second = door_storage_frame(&page, &page.a, "about:blank", 0, "f1");
    door_run(second.realm, door_storage_listen_other, "frames door late window: the second window listens");
    /* N3: a third made after the write listens only a task later. */
    os64_dom_child_t third = door_storage_frame(&page, &page.a, "about:blank", 0, "f2");
    door_storage_end(page.binding, "frames door late window: the writer's task closes again");
    door_run(third.realm, door_storage_listen_other, "frames door late window: the third listens a task later");
    os64_dom_t *const three[] = {page.binding, first.binding, second.binding, third.binding};
    door_check(door_storage_fire(three, 4) == 2, "frames door late window: a task for each window listening at the close");
    door_storage_heard(first.realm, "'n1'", "frames door late window: the window present at the write hears it");
    door_storage_heard(second.realm, "'n1'", "frames door late window: the window made after it hears it too");
    door_storage_heard(third.realm, "''", "frames door late window: one that listened a task later hears nothing");
    door_close(&page);
    door_check(settled(), "frames door late window: teardown returns every allocation");

    /* N2: the window present at the write does not listen; the record is
     * made for it, and the window made after the write hears. */
    door_check(door_storage_open(&page), "frames door late window: a second page");
    os64_dom_child_t quiet = door_storage_frame(&page, &page.a, "about:blank", 0, "f0");
    door_run(page.realm, "localStorage.setItem('n2','v');", "frames door late window: the page writes");
    os64_dom_child_t late = door_storage_frame(&page, &page.a, "about:blank", 0, "f1");
    door_run(late.realm, door_storage_listen_other, "frames door late window: the window made after it listens");
    door_storage_end(page.binding, "frames door late window: the writer's task closes");
    os64_dom_t *const pair[] = {page.binding, quiet.binding, late.binding};
    door_check(door_storage_fire(pair, 3) == 1, "frames door late window: one task, for the listener");
    door_storage_heard(late.realm, "'n2'", "frames door late window: the window made after the write hears it");
    door_close(&page);
    door_check(settled(), "frames door late window: teardown returns every allocation");
}

/* WHOSE A BLOB URL IS (BLOB_URLS.md § 6): one store for the page's tree,
 * and the owner of an entry the window that named it. A frame's window
 * takes the URLs it named with it when its frame is removed (its
 * descendants' with it) and when its context shows another window (its
 * descendants' with it too); a discard that is no removal revokes nothing
 * (libdom cannot tell the page's own teardown, which leaves the page on
 * screen until the next is laid out, from the other reasons); and a kept
 * window, the same window under its next document, keeps them. */
static size_t door_blob_count(void) { return os64_dom_blob_store_usage(door_blobs).entries; }

static void door_blob_owner_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_blobs = os64_dom_blob_store_new(0);
    door_check(door_blobs && door_open(&page, true, true) && door_root(&page) &&
        os64_dom_frames_wanted(page.cluster, door_act_wanted, NULL, &out) == OS64_JS_OK,
        "frames door blob owner: a page with a store, its frames' removal watched");
    const char *make = "URL.createObjectURL(new Blob(['x']));";
    os64_html_document_t *first_doc = NULL;
    os64_dom_child_t first = door_child_showing(&page, &page.a, "https://a.test/first",
        "<!doctype html><body><iframe id=inner></iframe></body>", &first_doc);
    os64_html_document_t *second_doc = NULL;
    os64_dom_child_t second = door_child_showing(&page, &page.b, "https://b.test/second",
        "<!doctype html><body><iframe id=deep></iframe></body>", &second_doc);
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    os64_dom_context_t *c2 = os64_dom_context_create(page.cluster, page.context, second.binding,
        door_find(page.document->document, "two"), "second", &out).context;
    os64_dom_child_t inner = door_child(&page, &page.a, "https://a.test/inner");
    os64_dom_context_t *c3 = c1 && first_doc ? os64_dom_context_create(page.cluster, c1, inner.binding,
        door_find(first_doc->document, "inner"), "inner", &out).context : NULL;
    os64_dom_child_t deep = door_child(&page, &page.b, "https://b.test/deep");
    os64_dom_context_t *c4 = c2 && second_doc ? os64_dom_context_create(page.cluster, c2, deep.binding,
        door_find(second_doc->document, "deep"), "deep", &out).context : NULL;
    door_check(c1 && c2 && c3 && c4, "frames door blob owner: two frames, each with a frame of its own");
    door_run(page.realm, "globalThis.pageURL=URL.createObjectURL(new Blob(['x']));globalThis.keptURL=frames[0].URL;",
        "frames door blob owner: the page names one, and keeps the first frame's URL");
    door_run(second.realm, make, "frames door blob owner: the second frame names one");
    door_run(deep.realm, make, "frames door blob owner: its frame names one too");
    size_t others = os64_dom_blob_store_usage(door_blobs).bytes;
    /* Forty names of one window fill the table's runs, so revoking them
     * meets an entry of the same window moved into a slot just emptied. */
    door_run(first.realm, "for(let i=0;i<40;i++)URL.createObjectURL(new Blob(['a'+i]));",
        "frames door blob owner: the first frame names forty");
    door_run(inner.realm, make, "frames door blob owner: its frame names one");
    door_check(door_blob_count() == 44, "frames door blob owner: forty-four entries in the one store");

    door_run(page.realm, "document.getElementById('one').remove();", "frames door blob owner: the first frame removed");
    door_check(door_blob_count() == 3,
        "frames door blob owner: a removed frame's window takes its URLs, and its descendant's, at the removal");
    door_check(os64_dom_blob_store_usage(door_blobs).bytes == others,
        "frames door blob owner: and the store's bytes are the other windows' again");
    door_check(os64_dom_context_discard(c1, os64_dom_context_generation(c1), true, &out) == OS64_JS_OK &&
        door_blob_count() == 3, "frames door blob owner: the host's discard after it finds nothing more");
    /* The retired window names and strikes nothing (blob_url.c
     * retired_owner): "" as Chrome 159 answers, the host asked for no
     * entropy, and the page's entry of its origin stays. */
    unsigned reads = door_entropy_reads;
    door_run(page.realm,
        "assert(keptURL.createObjectURL(new Blob(['z']))==='','a retired window names a URL');"
        "assert(keptURL.revokeObjectURL(pageURL)===undefined);delete globalThis.keptURL;",
        "frames door blob owner: the removed frame's kept URL members");
    door_check(door_blob_count() == 3 && door_entropy_reads == reads,
        "frames door blob owner: a retired window's members leave the store as it was and ask no entropy");

    os64_dom_child_t next = door_child(&page, &page.b, "https://b.test/next");
    door_check(os64_dom_context_replace(c2, 1, next.binding, &out) == OS64_JS_OK && door_blob_count() == 1,
        "frames door blob owner: a navigated frame's old window takes its URLs, and its descendant's");
    door_run(next.realm, make, "frames door blob owner: the window shown now names one");
    door_check(os64_dom_context_discard(c2, 2, false, &out) == OS64_JS_OK && door_blob_count() == 2,
        "frames door blob owner: a discard that is no removal revokes nothing");
    door_close(&page);
    os64_dom_blob_store_free(door_blobs);
    door_blobs = NULL;
    door_check(settled(), "frames door blob owner: teardown returns every allocation");

    /* A window that retires while the host is asked for its URL's entropy,
     * the page still live (so the bytes come from the page): it names
     * nothing, as one retired before the call (blob_url.c create_url). */
    door_blobs = os64_dom_blob_store_new(0);
    door_check(door_blobs && door_open(&page, true, true) && door_root(&page),
        "frames door blob owner mid-call: a page with a store");
    door_media_source = true;
    os64_html_document_t *kid_doc = NULL, *media_doc = NULL;
    os64_dom_child_t kid = door_child_showing(&page, &page.a, "https://a.test/first",
        "<!doctype html><body></body>", &kid_doc);
    os64_dom_child_t media = door_child_showing(&page, &page.a, "https://a.test/second",
        "<!doctype html><body></body>", &media_doc);
    door_media_source = false;
    os64_dom_context_t *kc = os64_dom_context_create(page.cluster, page.context, kid.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    os64_dom_context_t *mc = os64_dom_context_create(page.cluster, page.context, media.binding,
        door_find(page.document->document, "two"), "second", &out).context;
    door_check(kc != NULL && mc != NULL, "frames door blob owner mid-call: two frames");
    door_run(page.realm, "globalThis.kidURL=frames[0].URL;", "frames door blob owner mid-call: the page keeps its URL");
    door_run(kid.realm, make, "frames door blob owner mid-call: the frame names one");
    door_check(door_blob_count() == 1, "frames door blob owner mid-call: one entry");
    door_entropy_retires = kid.realm;
    door_run(page.realm,
        "assert(kidURL.createObjectURL(new Blob(['w']))==='','named by a window gone mid-call');delete globalThis.kidURL;",
        "frames door blob owner mid-call: the frame's createObjectURL as its entropy retires it");
    door_check(door_entropy_retires == NULL && os64_js_realm_is_retired(kid.realm) && door_blob_count() == 1,
        "frames door blob owner mid-call: retired, and the store as it was");
    /* A MediaSource, named in MSE's registry and not the store, by the same
     * rule: a window that retires while its UUID is drawn names nothing,
     * and a retired one names nothing and asks for no entropy (blob_url.c
     * create_url's MediaSource branch). */
    door_run(media.realm,
        "globalThis.ms=new MediaSource();"
        "assert(URL.createObjectURL(ms).startsWith('blob:https://a.test/'),'a live window names its MediaSource');",
        "frames door blob owner mid-call: the second frame names a MediaSource");
    door_run(page.realm, "globalThis.mediaURL=frames[1].URL;globalThis.keptMS=frames[1].ms;",
        "frames door blob owner mid-call: the page keeps its URL and its MediaSource");
    door_entropy_retires = media.realm;
    door_run(page.realm,
        "assert(mediaURL.createObjectURL(keptMS)==='','a MediaSource named by a window gone mid-call');",
        "frames door blob owner mid-call: the MediaSource's createObjectURL as its entropy retires the frame");
    door_check(door_entropy_retires == NULL && os64_js_realm_is_retired(media.realm),
        "frames door blob owner mid-call: the MediaSource's window retired by the read");
    reads = door_entropy_reads;
    door_run(page.realm,
        "assert(mediaURL.createObjectURL(keptMS)==='','a retired window names a MediaSource');"
        "delete globalThis.mediaURL;delete globalThis.keptMS;",
        "frames door blob owner mid-call: a retired window's MediaSource createObjectURL");
    door_check(door_entropy_reads == reads, "frames door blob owner mid-call: a retired MediaSource's name asks no entropy");
    door_close(&page);
    os64_dom_blob_store_free(door_blobs);
    door_blobs = NULL;
    door_check(settled(), "frames door blob owner mid-call: teardown returns every allocation");

    /* The kept window: its URLs survive the next document. */
    door_blobs = os64_dom_blob_store_new(0);
    door_check(door_blobs && door_open(&page, true, true) && door_root(&page), "frames door blob owner keep: parent");
    DoorBlank blank = door_blank(&page, "one");
    door_check(blank.context != NULL, "frames door blob owner keep: an initial context");
    door_run(blank.child.realm, make, "frames door blob owner keep: the about:blank names one");
    os64_dom_keep_arrival_t arrival = {"https://a.test/first", NULL, &page.a, OS64_DOM_NO_DATE, NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out);
    os64_html_parser_t *parser = keep ? door_arrival_parser(blank.document) : NULL;
    door_check(parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door blob owner keep: kept for its next document");
    if (parser) door_arrival_feed(parser, door_arrived_html);
    door_check(door_blob_count() == 1, "frames door blob owner keep: the kept window keeps its URL");
    os64_dom_child_t after = door_child(&page, &page.a, "https://a.test/after");
    door_check(os64_dom_context_replace(blank.context, 2, after.binding, &out) == OS64_JS_OK && door_blob_count() == 0,
        "frames door blob owner keep: and takes it when the frame shows another window");
    door_close(&page);
    os64_dom_blob_store_free(door_blobs);
    door_blobs = NULL;
    door_check(settled(), "frames door blob owner keep: teardown returns every allocation");

    /* A host's discard for the frame's removal ends the window, whether or
     * not libdom saw the element go. */
    door_blobs = os64_dom_blob_store_new(0);
    door_check(door_blobs && door_open(&page, true, true) && door_root(&page),
        "frames door blob owner discard: parent");
    os64_dom_child_t gone = door_child(&page, &page.a, "https://a.test/gone");
    os64_dom_context_t *cg = os64_dom_context_create(page.cluster, page.context, gone.binding,
        door_find(page.document->document, "one"), "gone", &out).context;
    door_check(cg != NULL, "frames door blob owner discard: a frame");
    door_run(gone.realm, make, "frames door blob owner discard: its window names one");
    door_check(door_blob_count() == 1 &&
        os64_dom_context_discard(cg, os64_dom_context_generation(cg), true, &out) == OS64_JS_OK &&
        door_blob_count() == 0, "frames door blob owner discard: a discard for its removal takes its URL");
    door_close(&page);
    os64_dom_blob_store_free(door_blobs);
    door_blobs = NULL;
    door_check(settled(), "frames door blob owner discard: teardown returns every allocation");

    /* A host token is a binding's origin as a token of the cluster's is
     * (frames.h, os64_dom_host_opaque_origin): issued, it binds; one with
     * the bit that was never issued does not. */
    way_origin_t token, forged;
    door_check(os64_dom_host_opaque_origin(&token) && token.opaque && (token.id & OS64_DOM_HOST_TOKEN_BIT),
        "frames door host token: issued with the bit");
    forged = token;
    forged.id = OS64_DOM_HOST_TOKEN_BIT | ((token.id & ~OS64_DOM_HOST_TOKEN_BIT) + 1000);
    door_check(door_open(&page, true, true) && door_root(&page), "frames door host token: a cluster");
    DoorSandboxHeard heard = {0};
    door_check(door_sandbox_child(&page, &token, door_child_html, WAY_SANDBOX_ORIGIN, &heard, NULL, &out).state ==
        OS64_DOM_CHILD_ACTIVE, "frames door host token: an issued one binds a document its sandbox refuses an origin");
    door_check(door_sandbox_child(&page, &forged, door_child_html, WAY_SANDBOX_ORIGIN, &heard, NULL, &out).state !=
        OS64_DOM_CHILD_ACTIVE && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door host token: one never issued is refused");
    forged.id = OS64_DOM_HOST_TOKEN_BIT;
    door_check(door_sandbox_child(&page, &forged, door_child_html, WAY_SANDBOX_ORIGIN, &heard, NULL, &out).state !=
        OS64_DOM_CHILD_ACTIVE && out.status == OS64_JS_BAD_ARGUMENT,
        "frames door host token: the bit alone, which no token is, is refused");
    door_close(&page);
    door_check(settled(), "frames door host token: teardown returns every allocation");
}

/* A FRAME'S BLOB ADDRESS (frames.h, os64_dom_frame_blob_take; IFRAME.md
 * § data: and blob: frames): while the cluster has a hook, the entry an
 * iframe's blob: src names is taken where the src is set on it connected,
 * or where it is connected with one, by every door a script has (Chrome
 * 159 serves each of them revoked in the same script, the frames-f3 kit's
 * chrome_f316b.txt rows W2 to W5), and kept until the host takes it; the
 * written parses' rows (W0, W1) are the scripted host's, which writes into
 * a parsing page. A frame navigation request to a blob: address carries
 * the entry taken at its ask. */
static size_t door_frame_blob_length(DoorPage *page, const char *id)
{
    const os64_html_node_t *element = door_find(page->document->document, id);
    const os64_html_attr_t *src = element ? os64_html_attr(element, "src") : NULL;
    os64_dom_blob_t *blob = src ? os64_dom_frame_blob_take(page->binding, element, src->value) : NULL;
    size_t length = blob ? os64_dom_blob_length(blob) : 0;
    os64_dom_blob_release(blob);
    return length;
}
static void door_blob_consume(void *opaque, const os64_dom_frame_nav_request_t *request)
{
    size_t *length = opaque;
    *length = request->blob ? os64_dom_blob_length(request->blob) + 1 : 0;
}

static void door_frame_blob_cases(door_settled_fn settled)
{
    DoorPage page;
    os64_js_outcome_t out;
    door_blobs = os64_dom_blob_store_new(0);
    door_check(door_blobs && door_open(&page, true, true) && door_root(&page),
        "frames door frame blob: a page with a store");
    door_run(page.realm,
        "globalThis.mk=(s)=>URL.createObjectURL(new Blob([s],{type:'text/html'}));"
        "globalThis.f=document.createElement('iframe');f.id='early';document.body.appendChild(f);"
        "const u=mk('a');f.src=u;URL.revokeObjectURL(u);",
        "frames door frame blob: a src set and revoked before the hook");
    door_check(door_frame_blob_length(&page, "early") == 0, "frames door frame blob: no hook, nothing kept");
    door_check(os64_dom_frames_wanted(page.cluster, door_act_wanted, NULL, &out) == OS64_JS_OK,
        "frames door frame blob: the hook");

    door_run(page.realm,
        "const a=document.createElement('iframe');a.id='bysrc';document.body.appendChild(a);"
        "const u=mk('<p>src</p>');a.src=u;URL.revokeObjectURL(u);"
        "const b=document.createElement('iframe');b.id='byattr';document.body.appendChild(b);"
        "const v=mk('<p>attr</p>');b.setAttribute('src',v);URL.revokeObjectURL(v);"
        "const c=document.createElement('iframe');c.id='inserted';const w=mk('<p>insert</p>');c.src=w;"
        "document.body.appendChild(c);URL.revokeObjectURL(w);"
        "const x=mk('<p>innerHTML</p>');const d=document.createElement('div');document.body.appendChild(d);"
        "d.innerHTML='<iframe id=inner src='+x+'></iframe>';URL.revokeObjectURL(x);"
        "const y=mk('<p>adjacent</p>');document.body.insertAdjacentHTML('beforeend','<iframe id=adjacent src='+y+'></iframe>');"
        "URL.revokeObjectURL(y);"
        "const z=mk('<p>detached</p>');const e=document.createElement('div');"
        "e.innerHTML='<iframe id=detached src='+z+'></iframe>';document.body.appendChild(e);URL.revokeObjectURL(z);",
        "frames door frame blob: each door's src revoked in the same script");
    door_check(door_frame_blob_length(&page, "bysrc") == 10 && door_frame_blob_length(&page, "byattr") == 11 &&
        door_frame_blob_length(&page, "inserted") == 13 && door_frame_blob_length(&page, "inner") == 16 &&
        door_frame_blob_length(&page, "adjacent") == 15 && door_frame_blob_length(&page, "detached") == 15,
        "frames door frame blob: src, setAttribute, an insertion, innerHTML, insertAdjacentHTML and a detached "
        "tree appended each keep the entry");
    door_check(door_frame_blob_length(&page, "bysrc") == 0, "frames door frame blob: taken once");

    /* A later src replaces the row; another scheme, a srcdoc and a take
     * naming another address each leave none. */
    door_run(page.realm,
        "globalThis.r=document.createElement('iframe');r.id='again';document.body.appendChild(r);"
        "const u=mk('first');r.src=u;const v=mk('second!');r.src=v;URL.revokeObjectURL(u);URL.revokeObjectURL(v);",
        "frames door frame blob: two blob: srcs in a row");
    door_check(door_frame_blob_length(&page, "again") == 7, "frames door frame blob: the later src's entry is kept");
    door_run(page.realm,
        "const u=mk('x');r.src=u;r.src='https://a.test/web';URL.revokeObjectURL(u);",
        "frames door frame blob: a blob: src, then a web one");
    door_check(door_frame_blob_length(&page, "again") == 0, "frames door frame blob: another scheme leaves none");
    door_run(page.realm,
        "const u=mk('x');r.src=u;r.srcdoc='<p>s</p>';URL.revokeObjectURL(u);",
        "frames door frame blob: a blob: src under a srcdoc set after");
    door_check(door_frame_blob_length(&page, "again") == 0, "frames door frame blob: a srcdoc leaves none");
    door_run(page.realm,
        "r.removeAttribute('srcdoc');globalThis.kept=mk('x');r.src=kept;",
        "frames door frame blob: a blob: src left alive");
    const os64_html_node_t *again = door_find(page.document->document, "again");
    os64_dom_blob_t *other = again ? os64_dom_frame_blob_take(page.binding, again, "blob:https://a.test/other") : NULL;
    door_check(other == NULL && door_frame_blob_length(&page, "again") == 0,
        "frames door frame blob: a take naming another address answers NULL and lets the row go");
    door_run(page.realm,
        "const u=mk('x');r.src=u+'#frag';URL.revokeObjectURL(u);",
        "frames door frame blob: a blob: src with a fragment");
    os64_dom_blob_t *fragment = again ? os64_dom_frame_blob_take(page.binding, again, os64_html_attr(again, "src")->value) : NULL;
    door_check(fragment != NULL && os64_dom_blob_length(fragment) == 1,
        "frames door frame blob: the fragment apart, the address names its entry");
    os64_dom_blob_release(fragment);

    /* The iframe removed: its row goes at the removal, whoever still holds
     * the element; a src set while it is out is no take. */
    const os64_html_node_t *held = door_find(page.document->document, "again");
    door_run(page.realm, "const u=mk('x');r.src=u;r.remove();URL.revokeObjectURL(u);",
        "frames door frame blob: a src set, then the iframe removed");
    door_check(held && os64_dom_frame_blob_take(page.binding, held,
        os64_html_attr(held, "src")->value) == NULL,
        "frames door frame blob: a removed iframe's row goes with it");
    door_run(page.realm, "globalThis.late=mk('x');r.src=late;",
        "frames door frame blob: a src set while the iframe is out");
    door_check(os64_dom_frame_blob_take(page.binding, held, os64_html_attr(held, "src")->value) == NULL,
        "frames door frame blob: a disconnected iframe keeps none");
    door_run(page.realm, "document.body.appendChild(r);URL.revokeObjectURL(late);",
        "frames door frame blob: connected again with its blob: src");
    door_check(door_frame_blob_length(&page, "again") == 1, "frames door frame blob: the connection takes it");
    door_run(page.realm, "const u=mk('x');r.src=u;URL.revokeObjectURL(u);r.parentNode.removeChild(r);",
        "frames door frame blob: a removal by its parent");
    door_check(os64_dom_frame_blob_take(page.binding, held, os64_html_attr(held, "src")->value) == NULL,
        "frames door frame blob: removeChild lets the row go too");

    /* A src naming no entry, or another origin's, keeps nothing. */
    door_run(page.realm,
        "const g=document.createElement('iframe');g.id='gone';const u=mk('x');URL.revokeObjectURL(u);g.src=u;"
        "document.body.appendChild(g);",
        "frames door frame blob: a src revoked before it was set");
    door_check(door_frame_blob_length(&page, "gone") == 0, "frames door frame blob: a revoked address keeps nothing");

    /* WAY_FRAME_TREE_MAX rows a binding: the next iframe has none, and the
     * host takes its address late. */
    static const char many[] =
        "const d=document.createElement('div');d.id='many';document.body.appendChild(d);const u=mk('many');"
        "for(let i=0;i<70;i++){const m=document.createElement('iframe');m.id='m'+i;m.src=u;d.appendChild(m);}"
        "URL.revokeObjectURL(u);";
    door_run(page.realm, many, "frames door frame blob: seventy iframes given one blob: address");
    door_check(door_frame_blob_length(&page, "m64") == 0 && door_frame_blob_length(&page, "m63") == 4,
        "frames door frame blob: the 65th iframe has no row, the 64th has");
    char id[8];
    size_t rows = 1; /* m63's, taken above */
    for (int i = 0; i < 70; i++) {
        snprintf(id, sizeof(id), "m%d", i);
        rows += door_frame_blob_length(&page, id) == 4;
    }
    door_check(rows == WAY_FRAME_TREE_MAX, "frames door frame blob: at most WAY_FRAME_TREE_MAX rows a binding");
    door_run(page.realm, "document.getElementById('many').remove();", "frames door frame blob: the seventy removed");
    door_run(page.realm, many, "frames door frame blob: seventy more, the table full again");
    door_run(page.realm,
        "document.getElementById('many').remove();const u=mk('room');const m=document.createElement('iframe');"
        "m.id='room';m.src=u;document.body.appendChild(m);URL.revokeObjectURL(u);",
        "frames door frame blob: those removed, one more");
    door_check(door_frame_blob_length(&page, "room") == 4,
        "frames door frame blob: the removal let the full table's rows go");

    /* A kept window's promote tells the listener nothing, so the rows its
     * old document's iframes held, which no removal record will name, go
     * at the commit. */
    DoorBlank blank = door_blank(&page, "two");
    door_run(blank.child.realm,
        "globalThis.f=document.createElement('iframe');f.id='kept';document.body.appendChild(f);"
        "f.src=URL.createObjectURL(new Blob(['kept']));",
        "frames door frame blob: a blank's iframe given a blob: src");
    const os64_html_node_t *kept = blank.document ? door_find(blank.document->document, "kept") : NULL;
    char kept_url[128] = "";
    if (kept) snprintf(kept_url, sizeof(kept_url), "%s", os64_html_attr(kept, "src")->value);
    os64_dom_keep_arrival_t arrival = {"https://a.test/kept", "https://a.test/parent", &page.a, OS64_DOM_NO_DATE,
                                       NULL, NULL, 0, NULL, WAY_POLICY_UNSAID, 0};
    os64_dom_keep_t *keep = blank.context
        ? os64_dom_context_keep_prepare(blank.context, 1, blank.child.binding, &arrival, &out) : NULL;
    os64_html_parser_t *parser = keep ? door_arrival_parser(blank.document) : NULL;
    door_check(keep && parser && os64_dom_context_keep_commit(keep, parser, &out) == OS64_JS_OK,
        "frames door frame blob: the blank kept for its first document");
    if (parser) door_arrival_feed(parser, door_arrived_html);
    /* The old document lives on in the script's `f`; its row does not. */
    door_check(kept && os64_dom_frame_blob_take(blank.child.binding, kept, kept_url) == NULL,
        "frames door frame blob: the promote lets the old document's row go");

    /* A frame navigation request to a blob: address carries the entry. */
    os64_dom_child_t first = door_child(&page, &page.a, "https://a.test/first");
    os64_dom_context_t *c1 = os64_dom_context_create(page.cluster, page.context, first.binding,
        door_find(page.document->document, "one"), "first", &out).context;
    uint64_t asked[2] = {0, 0};
    os64_dom_frame_nav_policy_t policy = {.opaque = asked, .snapshot = door_act_snapshot, .allow = door_act_allow};
    door_check(c1 && os64_dom_frames_navigation_policy(page.cluster, &policy, &out) == OS64_JS_OK,
        "frames door frame blob: a child and a policy that allows");
    door_run(page.realm, "const u=mk('nav');frames[0].location.href=u;URL.revokeObjectURL(u);",
        "frames door frame blob: a location set to a blob: address, then revoked");
    size_t carried = 0;
    door_check(os64_dom_context_navigation_dispatch(c1, door_blob_consume, &carried, &out) && carried == 4,
        "frames door frame blob: the request carries the entry taken at its ask");
    door_run(page.realm,
        "const u=mk('one'),v=mk('three');frames[0].location.href=u;frames[0].location.href=v;"
        "URL.revokeObjectURL(u);URL.revokeObjectURL(v);",
        "frames door frame blob: two asks, the second replacing the first");
    carried = 0;
    door_check(os64_dom_context_navigation_dispatch(c1, door_blob_consume, &carried, &out) && carried == 6,
        "frames door frame blob: the replacing ask's entry is the one carried");
    door_run(page.realm, "frames[0].location.href='https://a.test/web';",
        "frames door frame blob: a location set to a web address");
    carried = 9;
    door_check(os64_dom_context_navigation_dispatch(c1, door_blob_consume, &carried, &out) && carried == 0,
        "frames door frame blob: a web address carries none");
    /* A navigation of the frame unmarks a src set and not yet followed, and
     * the entry kept for that src goes with the mark. */
    door_run(page.realm,
        "const u=mk('unmarked');document.getElementById('one').src=u;URL.revokeObjectURL(u);"
        "frames[0].location.href='https://a.test/web2';",
        "frames door frame blob: a blob: src set, then the frame's location set");
    door_check(door_frame_blob_length(&page, "one") == 0,
        "frames door frame blob: the location's ask lets the src's row go");
    carried = 9;
    door_check(os64_dom_context_navigation_dispatch(c1, door_blob_consume, &carried, &out) && carried == 0,
        "frames door frame blob: the location's request carries none");

    /* A request waiting on a removed frame is never performed: the removal
     * cancels it and lets go of its entry. */
    door_run(page.realm,
        "const u=mk('held');frames[0].location.href=u;URL.revokeObjectURL(u);"
        "document.getElementById('one').remove();",
        "frames door frame blob: an ask, then its iframe removed");
    carried = 9;
    door_check(!os64_dom_context_navigation_dispatch(c1, door_blob_consume, &carried, &out) && carried == 9,
        "frames door frame blob: the removal cancelled the request");
    door_close(&page);
    os64_dom_blob_store_free(door_blobs);
    door_blobs = NULL;
    door_check(settled(), "frames door frame blob: teardown returns every allocation");
}

void dom_frames_door_cases(door_check_fn check, door_settled_fn settled, door_cut_fn cut, door_cut_end_fn cut_end)
{
    door_check = check;
    /* First: no binding before it has installed a Selection, so the engine
     * has never met that class. */
    door_keep_classic_cases(settled);
    door_keep_refusals(settled);
    door_keep_cases(settled, cut, cut_end);
    door_keep_violation_case(settled);
    door_keep_clock_cases(settled, cut, cut_end);
    door_base_cases(settled, cut, cut_end);
    door_keep_image_cases(settled);
    door_decode_cases(settled);
    door_keep_timeout_cases(settled);
    door_keep_commit_refusals(settled);
    door_tree_cases(settled);
    door_secure_cases(settled);
    door_cluster_refusals(settled);
    door_element_cases(settled);
    door_child_refusals(settled);
    door_change_cases(settled);
    door_kept_context_cases(settled);
    door_discard_reason_cases(settled);
    door_join_retired_cases(settled);
    door_departure_cases(settled);
    door_retired_callback_cases(settled);
    door_kept_promise_cases(settled);
    door_retired_receiver_cases(settled);
    door_wanted_cases(settled);
    door_act_cases(settled);
    door_policies_cases(settled, cut, cut_end);
    door_classic_cases(settled);
    door_audio_cases(settled);
    door_large_cases(settled);
    door_miss_cases(settled);
    door_census_cases(settled);
    door_census_maker_cases(settled);
    door_own_realm_cases(settled);
    door_receiver_cases(settled);
    door_receiver_window_cases(settled);
    door_inert_cases(settled);
    door_departed_measure_cases(settled);
    door_made_departed_cases(settled);
    door_storage_share_cases(settled, cut, cut_end);
    door_storage_event_cases(settled);
    door_storage_late_window_cases(settled);
    door_navigation_cases(settled);
    door_follow_cases(settled);
    door_reader_name_cases(settled);
    door_reader_given_cases(settled, false);
    door_reader_given_cases(settled, true);
    door_reader_given_removed_case(settled);
    door_reader_removal_cases(settled);
    door_reader_nested_cases(settled);
    door_reader_move_cases(settled);
    door_birth_cases(settled, cut, cut_end);
    door_reader_enum_cases(settled);
    door_reader_cap_cases(settled);
    door_observer_cases(settled);
    door_observer_member_cases(settled, cut);
    door_transition_names_cases(settled);
    door_keep_transition_cases(settled);
    door_kinds_cases(settled);
    door_origin_keep_cases(settled);
    door_file_origin_cases(settled);
    door_origin_cases(settled);
    door_sandbox_invariant_cases(settled);
    door_sandbox_door_cases(settled, cut, cut_end);
    door_sandbox_handler_keep_cases(settled);
    door_blob_owner_cases(settled);
    door_frame_blob_cases(settled);
}
