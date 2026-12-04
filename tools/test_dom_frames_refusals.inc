/* The refusals a child context's creation keeps that no exported call can
 * provoke at will (browsing_context.inc § A CHILD'S CREATION INSIDE A TASK):
 * a recovering or poisoned cluster, one member's provider loan, a member's
 * departure finish, a cluster-wide provider loan. Each is set on the private record for one attempt and
 * put back, so the case proves that check and no other. The door's own case
 * (test_dom_frames_door.c) proves the rest through exported names. */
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

static void dom_frames_refusal_cases(void)
{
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
    os64_html_document_t *inner = frames_refusal_parse("<!doctype html><p>child</p>");
    os64_page_state_t *inner_state = os64_page_state_create(inner, 0);
    os64_dom_installation_t installation = {.engine_headroom = OS64_DOM_CHILD_ENGINE_HEADROOM,
        .now_ms = 2000, .now_us = 2000000};
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; i++) installation.timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    os64_dom_child_t child = os64_dom_create_child_with_origin(cluster, inner, inner_state, &options, &installation,
        &origin, &out);
    if (!child.consumed) { os64_page_state_free(inner_state); os64_html_document_free(inner); }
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
