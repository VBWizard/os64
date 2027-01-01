/* Native bytes/length/generation and named property lookup are independent
 * oracles for the private Window.name accessor and publication behavior. */
typedef struct { JSValue setter, receiver, value; size_t cut, allocations; } WindowNameCut;

static JSValue window_name_cut(JSContext *ctx, void *opaque)
{
    WindowNameCut *probe = opaque;
    size_t before = attempts;
    cut_arm(&engine_cut, probe->cut ? attempts + probe->cut : 0);
    JSValue result = JS_Call(ctx, probe->setter, probe->receiver, 1, &probe->value);
    cut_disarm(&engine_cut);
    probe->allocations = attempts - before;
    return result;
}

static void window_name_failure_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        size_t count = 0;
        for (size_t cut = 0; cut <= count; cut++) {
            CeFixture f; DBrowsingContext *c[5]; os64_js_outcome_t out;
            if (!identity_open(&f, policy, c)) { check(false, "Window.name cuts: fixture"); ce_close(&f); continue; }
            JSContext *ctx = ce_contexts[0];
            JSValue global = JS_GetGlobalObject(ctx);
            JSAtom atom = JS_NewAtom(ctx, "name"); JSPropertyDescriptor desc;
            check(JS_GetOwnProperty(ctx, &desc, global, atom) == 1, "Window.name cuts: own accessor");
            JS_FreeAtom(ctx, atom);
            WindowNameCut probe = {desc.setter, global, JS_NewString(ctx, "caf\xc3\xa9"), cut, 0};
            check(os64_js_realm_task_begin(ce_realms[0], OS64_JS_ABI_ID, "Window name cut", &out) == OS64_JS_OK,
                "Window.name cuts: checked task");
            JSValue result = JS_UNDEFINED;
            os64_js_status_t status = os64_js_realm_with_settings(ce_realms[0], ce_realms[0], OS64_JS_ABI_ID,
                window_name_cut, &probe, &result, &out);
            if (!cut) {
                count = probe.allocations;
                check(status == OS64_JS_OK && !JS_IsException(result) &&
                    c[0]->name_length == 5 && !memcmp(c[0]->name, "caf\xc3\xa9", 5), "Window.name cuts: measured conversion succeeds");
            } else check((status != OS64_JS_OK || JS_IsException(result)) &&
                c[0]->name_length == 8 && !memcmp(c[0]->name, "identity", 8), "Window.name cuts: conversion failure preserves bytes");
            if (JS_IsException(result)) JS_FreeValue(ctx, JS_GetException(ctx));
            JS_FreeValue(ctx, result); JS_FreeValue(ctx, probe.value);
            JS_FreeValue(ctx, desc.value); JS_FreeValue(ctx, desc.getter); JS_FreeValue(ctx, desc.setter); JS_FreeValue(ctx, global);
            check(os64_js_task_end(ce_runtime, OS64_JS_ABI_ID, &out) != OS64_JS_BUSY, "Window.name cuts: loans unwind");
            ce_close(&f);
            check(live == 0 && dom_live == 0 && !dom_allocations, "Window.name cuts: balanced teardown");
        }
        printf("Window.name conversion cuts policy %d: %zu\n", policy, count);
    }
}

/* A window with no frames (a binding in no cluster) keeps its name itself
 * (browsing_context.inc § THE WINDOW'S NAME): a script's set read back, the
 * host's set and read, a set the memory refuses keeping the old name, and
 * the binding's free giving it back (fixture_free's balance). */
static void window_name_frameless_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    size_t length = 1;
    const char *name = os64_dom_window_name(f.binding, &length);
    check(name != NULL && length == 0 && f.binding->frameless_name == NULL && !f.binding->browsing_context,
          "frameless name: a window with no frames starts with an empty name of its own");
    dom_script(&f, STORAGE_ASSERT "assert(name==='');name='a\\0b';assert(name==='a\\0b'&&name.length===3);"
                   "let d=Object.getOwnPropertyDescriptor(window,'name');"
                   "assert(typeof d.get==='function'&&typeof d.set==='function')", "frameless-name.js");
    name = os64_dom_window_name(f.binding, &length);
    check(name != NULL && name == f.binding->frameless_name && length == 3 && !memcmp(name, "a\0b", 3),
          "frameless name: the binding holds what its script set, NULs and all");
    check(os64_dom_window_name_set(f.binding, "carried", 7) == OS64_JS_OK, "frameless name: the host's set");
    dom_script(&f, STORAGE_ASSERT "assert(name==='carried')", "frameless-carried.js");
    cut_arm(&binding_cut, dom_attempts + 1);
    check(os64_dom_window_name_set(f.binding, "cut", 3) == OS64_JS_ADMISSION_REFUSED,
          "frameless name: a set the memory cannot take refuses");
    cut_disarm(&binding_cut);
    dom_script(&f, STORAGE_ASSERT "assert(name==='carried');name='n'.repeat(1<<20);assert(name.length===1<<20)",
               "frameless-kept.js");
    fixture_free(&f);
}

static void dom_window_name_cases(void)
{
    window_name_failure_cases();
    window_name_frameless_cases();
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f; DBrowsingContext *c[5]; os64_js_outcome_t out;
        if (!identity_open(&f, policy, c)) { check(false, "Window.name: fixture"); ce_close(&f); continue; }
        size_t charged = f.cluster->bytes, was = c[2]->name_length;
        uint64_t generation = c[2]->generation;
        check(d_browsing_context_rename(c[2], generation + 1, f.bindings[2], "bad", 3) == OS64_JS_BAD_ARGUMENT &&
              d_browsing_context_rename(c[2], generation, f.bindings[0], "bad", 3) == OS64_JS_BAD_ARGUMENT,
              "Window.name: stale publication and wrong target refuse");
        check(d_browsing_context_rename(c[2], generation, f.bindings[2], "native", 6) == OS64_JS_OK &&
              f.cluster->bytes == charged - was + 6 && c[2]->generation == generation,
              "Window.name: native rename charges the new length in the old one's place and preserves publication identity");
        /* The budget and the heap: either refusal keeps the old name. */
        size_t cap = f.cluster->limits.dom_bytes;
        f.cluster->limits.dom_bytes = f.cluster->bytes + 9;
        check(d_browsing_context_rename(c[2], generation, f.bindings[2], "fifteen-letters", 15) == OS64_JS_OK &&
              d_browsing_context_rename(c[2], generation, f.bindings[2], "sixteen-letters!", 16) == OS64_JS_ADMISSION_REFUSED &&
              c[2]->name_length == 15 && !memcmp(c[2]->name, "fifteen-letters", 15),
              "Window.name: a rename past the cluster's budget refuses and keeps the old name");
        f.cluster->limits.dom_bytes = cap;
        cut_arm(&binding_cut, dom_attempts + 1);
        check(d_browsing_context_rename(c[2], generation, f.bindings[2], "cut", 3) == OS64_JS_ADMISSION_REFUSED &&
              c[2]->name_length == 15 && !memcmp(c[2]->name, "fifteen-letters", 15),
              "Window.name: a rename the heap cannot take refuses and keeps the old name");
        cut_disarm(&binding_cut);
        check(d_browsing_context_rename(c[2], generation, f.bindings[2], "native", 6) == OS64_JS_OK &&
              f.cluster->bytes == charged - was + 6, "Window.name: the charge follows the name back down");
        /* The host's set on a framed binding is the context's rename. */
        check(os64_dom_window_name_set(f.bindings[2], "hosted", 6) == OS64_JS_OK && c[2]->name_length == 6 &&
              !memcmp(c[2]->name, "hosted", 6) && f.bindings[2]->frameless_name == NULL &&
              f.cluster->bytes == charged - was + 6,
              "Window.name: the host's set renames the context and keeps no name of the binding's own");
        check(os64_dom_window_name_set(f.bindings[2], "native", 6) == OS64_JS_OK && c[2]->name_length == 6 &&
              !memcmp(c[2]->name, "native", 6), "Window.name: the host's set puts the name back");
        size_t length = 0;
        check(os64_dom_window_name(f.bindings[2], &length) == c[2]->name && length == 6 &&
              os64_dom_window_name(f.bindings[0], &length) == c[0]->name && f.bindings[2]->frameless_name == NULL,
              "Window.name: the window's name is its context's, and a framed binding keeps no name of its own");
        realm_script(ce_realms[0],
            "assert(PC.name==='native'&&window.native===PC);"
            "let d=Object.getOwnPropertyDescriptor(window,'name');"
            "assert(d.enumerable&&d.configurable&&typeof d.get==='function'&&typeof d.set==='function');"
            "Reflect.apply(d.set,PC,['renamed']);assert(Reflect.apply(d.get,PC,[])==='renamed'&&window.renamed===PC&&window.native===undefined);"
            "let conversions=0,v={toString(){conversions++;return 'converted'}};"
            "denied(()=>Reflect.apply(d.set,PB,[v]));denied(()=>PB.name);assert(conversions===0);"
            "typeError(()=>Reflect.apply(d.set,{},[v]));assert(conversions===0);"
            "let traps=0,fake=new Proxy(PC,{get(){traps++;throw 1},getPrototypeOf(){traps++;throw 2}});"
            "typeError(()=>Reflect.apply(d.set,fake,[v]));assert(traps===0&&conversions===0);"
            "PC.name={toString(){PC.name='inner';return 'outer'}};assert(PC.name==='outer'&&window.outer===PC);"
            "let marker={};try{PC.name={toString(){throw marker}};assert(false)}catch(e){assert(e===marker)}assert(PC.name==='outer');"
            "typeError(()=>{PC.name=Symbol('bad')});assert(PC.name==='outer');"
            "for(let n of ['','a\\0b','\\0','caf\xc3\xa9','\\ud800','\\udc00','\\ud83d\\ude00','then']){"
            "PC.name=n;assert(PC.name===n);if(n)assert(window[n]===PC);else assert(window['']===undefined);}"
            "assert(window.a===undefined);PC.name='n'.repeat(256);assert(PC.name.length===256);"
            "PC.name='n'.repeat(1<<20);assert(PC.name.length===1<<20);"
            "PC.name=null;assert(PC.name==='null');PC.name=undefined;assert(PC.name==='undefined');PC.name='stable';",
            "Window.name: descriptor, conversions, receiver authority, exact strings, no cap of libdom's own and nested rename");
        check(d_browsing_context_name_length(c[2]) == 6 && !memcmp(d_browsing_context_name(c[2]), "stable", 6) &&
              c[2]->generation == generation && f.bindings[2]->frameless_name == NULL,
              "Window.name: independent native bytes, unchanged generation, and no second store");
        realm_script(ce_realms[1], "PB.name='stable'", "Window.name: first duplicate changed by its own origin");
        realm_script(ce_realms[0], "assert(window.stable===undefined);PC.name='uniqueChild';assert(window.uniqueChild===PC)",
            "Window.name: first foreign duplicate suppresses later same-origin child after rename");
        realm_script(ce_realms[2], "PC.name='uniqueChild'", "Window.name: child owns its name");
        realm_script(ce_realms[1], "assert(PA.uniqueChild===PC)", "Window.name: restricted foreign lookup sees renamed same-origin child");
        os64_dom_child_t next = location_candidate(&f, 0, "https://name.test/replacement");
        JSContext *ctx = os64_js_realm_context(next.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(ctx, next.binding, c[2]) == 0 &&
              d_browsing_context_replace(c[2], generation, next.binding, &out) == OS64_JS_OK,
              "Window.name: same-origin child publication");
        /* The departed window answers its context's name, as a navigated
         * frame's old code reads its frame's name in Chrome 159 (frames-f3
         * kit chrome_f36_wname.txt, `navigated read own`), and a set on it
         * renames the context (`navigated write own`). */
        realm_script(ce_realms[0], "assert(PC.name==='uniqueChild'&&window.uniqueChild===PC&&C.name==='uniqueChild');"
            "assert(Reflect.apply(d.get,C,[])==='uniqueChild');"
            "Reflect.apply(d.set,C,['viaOld']);assert(PC.name==='viaOld'&&window.viaOld===PC);PC.name='uniqueChild'",
            "Window.name: global property receiver follows proxy; explicit departed member receiver reads its context's name");
        os64_dom_child_t foreign = location_candidate(&f, 1, "https://name.test/foreign");
        ctx = os64_js_realm_context(foreign.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(ctx, foreign.binding, c[2]) == 0 &&
              d_browsing_context_replace(c[2], c[2]->generation, foreign.binding, &out) == OS64_JS_OK,
              "Window.name: foreign nested publication");
        realm_script(foreign.binding->realm, STORAGE_ASSERT "assert(name==='uniqueChild')",
            "Window.name: nested context preserves name across origin change");
        realm_script(ce_realms[0], "denied(()=>PC.name);assert(window.uniqueChild===undefined)",
            "Window.name: origin change grants no property authority");
        ce_close(&f);
        check(live == 0 && dom_live == 0 && !dom_allocations, "Window.name: balanced nested teardown");

        if (!identity_open(&f, policy, c)) { check(false, "Window.name: root fixture"); ce_close(&f); continue; }
        realm_script(ce_realms[0], "name='rootSecret'", "Window.name: root state");
        next = location_candidate(&f, 0, "https://name.test/root-same");
        ctx = os64_js_realm_context(next.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(ctx, next.binding, c[0]) == 0 &&
              d_browsing_context_replace(c[0], c[0]->generation, next.binding, &out) == OS64_JS_OK,
              "Window.name: same-origin root replacement");
        realm_script(next.binding->realm, STORAGE_ASSERT "assert(name==='rootSecret')", "Window.name: same-origin root preserves name");
        foreign = location_candidate(&f, 1, "https://name.test/root-foreign");
        ctx = os64_js_realm_context(foreign.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(ctx, foreign.binding, c[0]) == 0 &&
              d_browsing_context_replace(c[0], c[0]->generation, foreign.binding, &out) == OS64_JS_OK,
              "Window.name: cross-origin root replacement");
        /* Chrome 159 keeps a top-level name across origins and sites (the
         * frames-f3 kit's chrome_f38.txt, t_xback, t_xsite_back). */
        realm_script(foreign.binding->realm, STORAGE_ASSERT "assert(name==='rootSecret')",
            "Window.name: origin-changing root keeps its name");
        check(d_browsing_context_name_length(c[0]) == 10 && !memcmp(d_browsing_context_name(c[0]), "rootSecret", 10),
              "Window.name: native oracle of the kept name");
        ce_close(&f);
        check(live == 0 && dom_live == 0 && !dom_allocations, "Window.name: balanced root teardown");

        for (unsigned retired = 0; retired < 2; retired++) {
            if (!identity_open(&f, policy, c)) { check(false, "Window.name: reentry fixture"); ce_close(&f); continue; }
            JSValue global = JS_GetGlobalObject(ce_contexts[0]);
            check(JS_SetPropertyStr(ce_contexts[0], global, "retireNameRealm",
                JS_NewCFunctionMagic(ce_contexts[0], ce_retire, "retireNameRealm", 0,
                    JS_CFUNC_generic_magic, retired ? 2 : 0)) >= 0, "Window.name: retirement seam");
            JS_FreeValue(ce_contexts[0], global);
            /* A caller retired during the conversion still renames a window
             * of its origin, as a retired frame's code renames a live
             * same-origin frame in Chrome 159 (frames-f3 kit
             * chrome_f36_wname.txt, `write B`); a target retired during it
             * has changed under the conversion, and the rename refuses. */
            realm_script(ce_realms[0], retired
                ? "PC.name='before';let e;try{PC.name={toString(){retireNameRealm();return 'after'}}}catch(x){e=x}"
                  "assert(e&&e.name==='InvalidStateError')"
                : "PC.name='before';PC.name={toString(){retireNameRealm();return 'after'}}",
                "Window.name: conversion retirement rechecks caller and target");
            check(retired ? c[2]->name_length == 6 && !memcmp(c[2]->name, "before", 6)
                          : c[2]->name_length == 5 && !memcmp(c[2]->name, "after", 5),
                "Window.name: a retired target's rename commits no native bytes, a retired caller's does");
            ce_close(&f);
            check(live == 0 && dom_live == 0 && !dom_allocations, "Window.name: balanced reentry teardown");
        }
        if (authority_bindings_open(&f, policy, 0)) {
            realm_script(ce_realms[0], STORAGE_ASSERT
                "assert(name==='');let n=0;name={toString(){n++;return 'unassociated'}};assert(n===1&&name==='');",
                "Window.name: live unassociated Window converts then ignores assignment");
        } else check(false, "Window.name: unassociated fixture");
        ce_close(&f);
        check(live == 0 && dom_live == 0 && !dom_allocations, "Window.name: balanced unassociated teardown");
    }
}
