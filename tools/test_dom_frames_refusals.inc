/* The refusals a child context's creation keeps that no exported call can
 * provoke at will (browsing_context.inc § A CHILD'S CREATION INSIDE A TASK):
 * a recovering or poisoned cluster, one member's provider loan, a member's
 * departure finish, a cluster-wide provider loan. Each is set on the
 * private record for one attempt and put back, so the case proves that
 * check and no other. Beside them, the third result state (consumed, no
 * context), which only the host suite's native allocation cut can provoke,
 * and a script whose time a host spends, in a hook or in a layout: the call
 * that finds it spent throws.
 * The door's own case (test_dom_frames_door.c) proves the rest through
 * exported names. */
#include <dom/frames.h>

static const char frames_refusal_html[] =
    "<!doctype html><html><body><iframe id=one></iframe></body></html>";

static os64_html_document_t *frames_refusal_parse(const char *html)
{
    os64_html_options_t options = os64_html_options_default();
    options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&options);
    os64_html_parser_feed(parser, html, strlen(html));
    return os64_html_parser_finish(parser);
}

static os64_dom_child_t frames_refusal_child(os64_dom_cluster_t *cluster, const os64_dom_options_t *options,
    const way_origin_t *origin)
{
    os64_html_document_t *inner = frames_refusal_parse("<!doctype html><p>child</p>");
    os64_page_state_t *inner_state = os64_page_state_create(inner, 0);
    os64_dom_installation_t installation = {.engine_headroom = OS64_DOM_CHILD_ENGINE_HEADROOM,
        .now_ms = 2000, .now_us = 2000000};
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; i++) installation.timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    os64_js_outcome_t out;
    os64_dom_child_t child = os64_dom_create_child_with_origin(cluster, inner, inner_state, options, &installation,
        origin, &out);
    if (!child.consumed) { os64_page_state_free(inner_state); os64_html_document_free(inner); }
    return child;
}

/* THE THIRD RESULT, mid-task: the record is made, its window identity is
 * not (a native allocation cut inside the identity's preparation), so the
 * door discards the record, departs the binding and lets the element go,
 * all from inside the host's hook with the parent's script on the stack. */
typedef struct {
    os64_dom_cluster_t *cluster;
    os64_dom_context_t *parent;
    const os64_dom_options_t *options;
    const way_origin_t *origin;
    os64_dom_t *failed;
    os64_js_status_t failed_status;
    bool unlinked, made_after, cut_too_far;
} FramesIdentityHook;

static void frames_identity_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    (void)holder;
    FramesIdentityHook *h = opaque;
    os64_js_outcome_t out;
    os64_dom_child_t candidate = frames_refusal_child(h->cluster, h->options, h->origin);
    /* A cut that lands before the record (its allocation) is an unconsumed
     * refusal and the candidate is tried again with the next cut. */
    for (size_t cut = 1; candidate.binding && cut < 4096; cut++) {
        cut_arm(&binding_cut, dom_attempts + cut);
        os64_dom_context_result_t r = os64_dom_context_create(h->cluster, h->parent, candidate.binding, element, "",
            &out);
        cut_disarm(&binding_cut);
        if (r.context) { h->cut_too_far = true; return; }
        if (r.consumed) {
            h->failed = candidate.binding;
            h->failed_status = out.status;
            h->unlinked = !os64_dom_context_child(h->parent, 0);
            break;
        }
    }
    os64_dom_child_t again = frames_refusal_child(h->cluster, h->options, h->origin);
    h->made_after = again.binding &&
        os64_dom_context_create(h->cluster, h->parent, again.binding, element, "", &out).context != NULL;
}

static void dom_frames_identity_failure_case(void)
{
    os64_js_config_t config = fixture_config();
    config.limits.memory_bytes = 64u << 20;
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t out;
    check(os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK, "frames identity failure: runtime");
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
    way_origin_t origin;
    way_origin_of("https://a.test/", 0, &origin);
    os64_html_document_t *document = frames_refusal_parse(frames_refusal_html);
    os64_page_state_t *state = os64_page_state_create(document, 0);
    os64_dom_options_t options = p2b_options("https://a.test/");
    options.modern = true;
    os64_dom_admission_t root = os64_dom_create_in_realm_with_origin(cluster, realm, document, state, &options,
        &origin, &out);
    os64_dom_context_t *context = root.binding ?
        os64_dom_context_create(cluster, NULL, root.binding, NULL, "", &out).context : NULL;
    FramesIdentityHook h = {.cluster = cluster, .parent = context, .options = &options, .origin = &origin};
    check(context && os64_dom_frames_wanted(cluster, frames_identity_wanted, &h, &out) == OS64_JS_OK,
        "frames identity failure: a parent and the hook");
    if (context) {
        static const char source[] =
            "const f=document.getElementById('one');"
            "if(f.contentWindow===null||f.contentWindow!==frames[0]||frames.length!==1)"
            "throw new Error('the frame made after the failure answers');";
        os64_js_status_t ran = os64_js_realm_run(realm, source, sizeof(source) - 1, "frames identity failure", &out);
        if (ran != OS64_JS_OK) fprintf(stderr, "frames identity failure: status=%d message=%s\n", ran, out.message);
        check(ran == OS64_JS_OK && !h.cut_too_far && h.failed && h.failed_status == OS64_JS_ADMISSION_REFUSED &&
            h.unlinked && h.made_after,
            "frames identity failure: mid-task, consumed with no context, the record gone and the element free "
            "for the next context");
        check(h.failed && os64_dom_depart_finish(h.failed, &out) == OS64_JS_OK,
            "frames identity failure: the consumed binding was departed");
    }
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    check(live == 0 && dom_live == 0 && !dom_allocations, "frames identity failure: teardown returns every allocation");
}

/* What a page's own script was answered after its runtime stopped admitting
 * it, as `note` heard it, and the runtime `cancelNow` cancels. */
static char frames_admission_noted[512];
static os64_js_runtime_t *frames_admission_runtime;

static JSValue frames_admission_note(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    const char *text = argc > 0 ? JS_ToCString(ctx, argv[0]) : NULL;
    if (text) {
        size_t at = strlen(frames_admission_noted);
        snprintf(frames_admission_noted + at, sizeof(frames_admission_noted) - at, "%s%s", at ? "," : "", text);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue frames_admission_cancel(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)ctx; (void)self; (void)argc; (void)argv;
    os64_js_cancel(frames_admission_runtime);
    return JS_UNDEFINED;
}

/* THE RUNTIME'S ADMISSION, on the own-realm paths (d_own_realm): after a
 * memory-limit failure the page's script caught, each operation those paths
 * serve (a Window member, `window.x` get, set and `in`, a plain DOM native)
 * is answered as the full path answers, because a fast path that finds the
 * runtime refusing takes the full path; and after its runtime is cancelled
 * from inside the script, the first of them is refused and ends the script.
 * The answers are the ones the build before the own-realm paths gives. */
static void dom_frames_admission_case(void)
{
    static const char probes[] =
        "const probe=(what,f)=>{let r;try{r=f();r='ok:'+typeof r}catch(e){r=(e&&e.name)||'thrown'}note(what+'='+r)};"
        "probe('document',()=>document);probe('name',()=>window.name);"
        "probe('get',()=>window.wx);probe('set',()=>{window.wx=2});probe('in',()=>'wx' in window);"
        "probe('native',()=>doc.createElement('p'));";
    /* After a cancel the first operation is refused by its full path, and
     * an error raised on a cancelled runtime cannot be caught
     * (d_exception_catchable), so it ends the script and nothing is heard.
     * A fast path that answered instead would be heard. */
    static const struct { const char *name, *trigger, *expected; } modes[] = {
        {"memory", "try{new Uint8Array(128*1024*1024)}catch(e){}",
         "document=SecurityError,name=SecurityError,get=SecurityError,set=SecurityError,in=SecurityError,native=ok:object"},
        {"cancel", "cancelNow();", ""},
    };
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        os64_js_config_t config = fixture_config();
        config.limits.memory_bytes = 64u << 20;
        os64_js_runtime_t *runtime = NULL;
        os64_js_outcome_t out;
        check(os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK, "frames admission: runtime");
        os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
        os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
        os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
        way_origin_t origin;
        way_origin_of("https://a.test/", 0, &origin);
        os64_html_document_t *document = frames_refusal_parse(frames_refusal_html);
        os64_page_state_t *state = os64_page_state_create(document, 0);
        os64_dom_options_t options = p2b_options("https://a.test/");
        options.modern = true;
        os64_dom_admission_t root = os64_dom_create_in_realm_with_origin(cluster, realm, document, state, &options,
            &origin, &out);
        os64_dom_context_t *context = root.binding ?
            os64_dom_context_create(cluster, NULL, root.binding, NULL, "", &out).context : NULL;
        check(context != NULL, "frames admission: a page in its context");
        if (context) {
            JSContext *ctx = os64_js_realm_context(realm, OS64_JS_ABI_ID, &out);
            JSValue global = JS_GetGlobalObject(ctx);
            check(JS_SetPropertyStr(ctx, global, "note", JS_NewCFunction(ctx, frames_admission_note, "note", 1)) == 1 &&
                JS_SetPropertyStr(ctx, global, "cancelNow",
                    JS_NewCFunction(ctx, frames_admission_cancel, "cancelNow", 0)) == 1,
                "frames admission: the host's note and cancel");
            JS_FreeValue(ctx, global);
            static const char healthy[] =
                "window.wx=1;globalThis.doc=document;if(doc.title!==''||window.wx!==1)throw new Error('healthy');";
            check(os64_js_realm_run(realm, healthy, sizeof(healthy) - 1, "admission healthy", &out) == OS64_JS_OK,
                "frames admission: the page answers while healthy");
            frames_admission_noted[0] = 0;
            frames_admission_runtime = runtime;
            char source[1024];
            snprintf(source, sizeof(source), "%s%s", modes[i].trigger, probes);
            os64_js_status_t ran = os64_js_realm_run(realm, source, strlen(source), "admission refused", &out);
            frames_admission_runtime = NULL;
            fprintf(stderr, "frames admission %s: status %d, heard %s\n", modes[i].name, ran, frames_admission_noted);
            check(ran != OS64_JS_OK && !strcmp(frames_admission_noted, modes[i].expected),
                i ? "frames admission: after a cancel, the first own-realm operation is refused and ends the script"
                  : "frames admission: after a caught memory-limit failure, each own-realm operation is answered as "
                    "the full path answers");
        }
        os64_dom_cluster_drain(cluster);
        os64_js_destroy(runtime);
        os64_dom_cluster_free(cluster);
        check(live == 0 && dom_live == 0 && !dom_allocations, "frames admission: teardown returns every allocation");
    }
}

/* A HOST THAT ANSWERS PAST THE SCRIPT'S TIME: the hook that makes a frame
 * and the policy that judges a navigation run inside the script's own
 * budget, so one that spends it throws at the read or the navigation that
 * asked, and the script ends out of time whatever its own catch does. */
static unsigned frames_late_asked;
static void frames_late(void)
{
    frames_late_asked++;
    dom_clock += 60000000;
}

static void frames_late_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    (void)opaque; (void)holder; (void)element;
    frames_late();
}

static bool frames_late_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
    os64_dom_frame_nav_snapshot_t *snapshot)
{
    (void)opaque; (void)source; (void)target;
    snapshot->target_loaded = true;
    frames_late();
    return true;
}

static bool frames_late_allow(void *opaque, const os64_dom_frame_nav_request_t *request,
    os64_dom_frame_nav_phase_t phase)
{
    (void)opaque; (void)request; (void)phase;
    return true;
}

static void dom_frames_late_case(void)
{
    static const struct { const char *act, *asked; bool made; } rows[] = {
        {"document.querySelector('iframe').contentWindow", "frames late: an iframe's contentWindow ends the script", false},
        {"window[0]", "frames late: a window's frame by its index ends the script", false},
        {"window.called", "frames late: a window's frame by its name ends the script", false},
        {"window[0].location.href='https://a.test/next'", "frames late: a frame's navigation ends the script", true},
    };
    int64_t clock = dom_clock;
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        os64_js_config_t config = fixture_config();
        config.limits.memory_bytes = 64u << 20;
        os64_js_runtime_t *runtime = NULL;
        os64_js_outcome_t out;
        check(os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK, "frames late: runtime");
        os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
        os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
        os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
        way_origin_t origin;
        way_origin_of("https://a.test/", 0, &origin);
        os64_html_document_t *document =
            frames_refusal_parse("<!doctype html><html><body><iframe id=one name=called></iframe></body></html>");
        os64_page_state_t *state = os64_page_state_create(document, 0);
        os64_dom_options_t options = p2b_options("https://a.test/");
        options.modern = true;
        os64_dom_admission_t root = os64_dom_create_in_realm_with_origin(cluster, realm, document, state, &options,
            &origin, &out);
        os64_dom_context_t *context = root.binding ?
            os64_dom_context_create(cluster, NULL, root.binding, NULL, "", &out).context : NULL;
        os64_dom_frame_nav_policy_t policy = {.snapshot = frames_late_snapshot, .allow = frames_late_allow};
        check(context != NULL && os64_dom_frames_navigation_policy(cluster, &policy, &out) == OS64_JS_OK &&
            os64_dom_frames_wanted(cluster, frames_late_wanted, NULL, &out) == OS64_JS_OK,
            "frames late: a page, a policy and a hook");
        if (context && rows[i].made) {
            os64_dom_child_t child = frames_refusal_child(cluster, &options, &origin);
            check(child.binding && os64_dom_context_create(cluster, context, child.binding,
                native_id(document->document, "one"), "called", &out).context != NULL,
                "frames late: the frame to navigate");
        }
        if (context) {
            JSContext *ctx = os64_js_realm_context(realm, OS64_JS_ABI_ID, &out);
            JSValue global = JS_GetGlobalObject(ctx);
            check(JS_SetPropertyStr(ctx, global, "note", JS_NewCFunction(ctx, frames_admission_note, "note", 1)) == 1,
                "frames late: the host's note");
            JS_FreeValue(ctx, global);
            frames_admission_noted[0] = 0;
            frames_late_asked = 0;
            char source[256];
            /* The frame's own window throws its own Error, and an exception
             * that was never thrown is of no type. */
            snprintf(source, sizeof(source), "try{%s;note('went on')}catch(e){note(typeof e==='object'?'thrown':'no error, '+typeof e)}",
                rows[i].act);
            os64_js_status_t ran = os64_js_realm_run(realm, source, strlen(source), "frames late", &out);
            bool ended = ran == OS64_JS_LIMIT && frames_late_asked == 1 &&
                os64_streq(frames_admission_noted, "thrown");
            if (!ended) fprintf(stderr, "frames late: %s: status %d, asked %u, heard [%s]\n", rows[i].act, ran,
                frames_late_asked, frames_admission_noted);
            check(ended, rows[i].asked);
        }
        os64_dom_cluster_drain(cluster);
        os64_js_destroy(runtime);
        os64_dom_cluster_free(cluster);
        check(live == 0 && dom_live == 0 && !dom_allocations, "frames late: teardown returns every allocation");
        dom_clock = clock;
    }
}

/* A layout that takes sixty seconds; `opaque` counts the asks. */
static bool dom_late_geometry(void *opaque, const os64_html_node_t *node, os64_dom_geometry_t *out)
{
    (void)node;
    ++*(unsigned *)opaque;
    *out = (os64_dom_geometry_t){.need = out->need, .layouts = 1, .elapsed_us = 60000000};
    dom_clock += 60000000;
    return true;
}

/* THE NEXT ONE AFTER A LATE ONE. A listener, a reaction or a constructor
 * whose layout read spends the script's time may catch that read's throw
 * and return, and the runtime has failed by the time the next is due. The
 * call that runs them throws then, so the script that made it hears of it.
 * On a binding with no origin: one with settings ends the first call by an
 * exception no script catches. */
static void dom_late_caller_case(void)
{
    static const struct { const char *act, *asked; } rows[] = {
        {"var n=document.createElement('p');n.addEventListener('x',late);n.addEventListener('x',function(){note('second')});"
         "make=()=>n.dispatchEvent(new Event('x'))", "late caller: an event's next listener"},
        {"customElements.define('x-late',class extends HTMLElement{connectedCallback(){late()}});"
         "var h=document.createElement('p');document.body.append(h);"
         "make=()=>{h.innerHTML='<x-late></x-late><x-late></x-late>'}", "late caller: a custom element's next reaction"},
        {"var h=document.createElement('p');document.body.append(h);h.innerHTML='<x-up></x-up><x-up></x-up>';"
         "make=()=>customElements.define('x-up',class extends HTMLElement{constructor(){super();late()}})",
         "late caller: the next element to upgrade"},
    };
    int64_t clock = dom_clock;
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        DomFixture f = fixture_new(NULL);
        if (!fixture_ready(&f)) return;
        unsigned layouts = 0;
        os64_dom_set_geometry(f.binding, dom_late_geometry, &layouts);
        os64_js_outcome_t out;
        JSContext *ctx = os64_js_context(f.runtime, OS64_JS_ABI_ID, &out);
        JSValue global = JS_GetGlobalObject(ctx);
        check(JS_SetPropertyStr(ctx, global, "note", JS_NewCFunction(ctx, frames_admission_note, "note", 1)) == 1,
            "late caller: the host's note");
        JS_FreeValue(ctx, global);
        frames_admission_noted[0] = 0;
        char source[1024];
        snprintf(source, sizeof(source), "var make,late=()=>{try{document.body.offsetWidth}catch(e){note('late')}};%s;"
            "try{make();note('went on')}catch(e){note(e instanceof Error?'thrown':'no error, '+typeof e)}", rows[i].act);
        os64_js_status_t ran = os64_js_run(f.runtime, source, strlen(source), "late caller", &out);
        bool thrown = ran == OS64_JS_LIMIT && layouts == 1 && os64_streq(frames_admission_noted, "late,thrown");
        if (!thrown) fprintf(stderr, "%s: status %d, layouts %u, heard [%s]\n", rows[i].asked, ran, layouts,
            frames_admission_noted);
        check(thrown, rows[i].asked);
        dom_clock = clock;
        fixture_free(&f);
    }
}

static void dom_frames_refusal_cases(void)
{
    dom_frames_identity_failure_case();
    dom_frames_admission_case();
    dom_frames_late_case();
    dom_late_caller_case();
    os64_js_config_t config = fixture_config();
    config.limits.memory_bytes = 64u << 20;
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t out;
    check(os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK, "frames refusals: runtime");
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
    way_origin_t origin;
    way_origin_of("https://a.test/", 0, &origin);
    os64_html_document_t *document = frames_refusal_parse(frames_refusal_html);
    os64_page_state_t *state = os64_page_state_create(document, 0);
    os64_dom_options_t options = p2b_options("https://a.test/");
    os64_dom_admission_t root = os64_dom_create_in_realm_with_origin(cluster, realm, document, state, &options,
        &origin, &out);
    check(root.binding && root.consumed, "frames refusals: parent binding");
    os64_dom_context_t *context = os64_dom_context_create(cluster, NULL, root.binding, NULL, "", &out).context;
    const os64_html_node_t *one = native_id(document->document, "one");
    os64_dom_child_t child = frames_refusal_child(cluster, &options, &origin);
    check(context && one && child.state == OS64_DOM_CHILD_ACTIVE, "frames refusals: a context and a candidate");
    if (context && one && child.binding) {
        for (unsigned which = 0; which < 5; which++) {
            bool *flag = which == 0 ? &cluster->recovering : which == 1 ? &cluster->poisoned
                       : which == 3 ? &root.binding->departure_finishing : NULL;
            size_t *loan = which == 2 ? &root.binding->provider_borrows : which == 4 ? &cluster->provider_borrows
                         : NULL;
            if (flag) *flag = true;
            else ++*loan;
            os64_dom_context_result_t r = os64_dom_context_create(cluster, context, child.binding, one, "", &out);
            os64_js_status_t expected = which == 1 ? OS64_JS_FAILED_RUNTIME : OS64_JS_BUSY;
            if (flag) *flag = false;
            else --*loan;
            check(!r.context && !r.consumed && out.status == expected && !child.binding->browsing_context,
                which == 0 ? "frames refusals: a recovering cluster makes no child"
                : which == 1 ? "frames refusals: a poisoned cluster makes no child"
                : which == 2 ? "frames refusals: one member's provider loan refuses a child"
                : which == 3 ? "frames refusals: a member's departure finish refuses a child"
                : "frames refusals: a cluster-wide provider loan refuses a child");
        }
        os64_dom_context_result_t made = os64_dom_context_create(cluster, context, child.binding, one, "", &out);
        check(made.context && made.consumed, "frames refusals: with every flag put back the child is made");
    }
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    check(live == 0 && dom_live == 0 && !dom_allocations, "frames refusals: teardown returns every allocation");
}
