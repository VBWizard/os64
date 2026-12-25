/* Prepare before the first script. Raw globals exchanged by the trusted host
 * are independent identity oracles, not a browser publication surface. */
static bool identity_open_mode(CeFixture *f, int policy, DBrowsingContext **contexts, unsigned mode)
{
    if (!authority_bindings_open(f, policy, mode)) return false;
    os64_js_outcome_t out;
    for (unsigned i = 0; i < 5; i++) {
        contexts[i] = d_browsing_context_create(f->cluster, i ? contexts[0] : NULL,
            f->bindings[i], "identity", &out);
        if (!contexts[i] || d_window_identity_prepare(ce_contexts[i], f->bindings[i], contexts[i]) < 0)
            return false;
        check(d_window_identity_prepare(ce_contexts[i], f->bindings[i], contexts[i]) == 0,
            "identity: preparation idempotent");
    }
    for (unsigned i = 0; i < 5; i++) {
        JSContext *ctx = ce_contexts[i];
        JSValue global = JS_GetGlobalObject(ctx);
        for (unsigned j = 0; j < 5; j++) {
            char raw[] = {(char)('A' + j), 0}, proxy[] = {'P', (char)('A' + j), 0};
            check(JS_SetPropertyStr(ctx, global, raw, JS_GetGlobalObject(ce_contexts[j])) >= 0 &&
                  JS_SetPropertyStr(ctx, global, proxy, d_window_proxy(ctx, contexts[j])) >= 0,
                  "identity: trusted independent raw/proxy exchange");
        }
        JS_FreeValue(ctx, global);
        realm_script(ce_realms[i], STORAGE_ASSERT
            "function denied(f){let e;try{f()}catch(x){e=x}assert(e&&e.name==='SecurityError')}"
            "function typeError(f){let e;try{f()}catch(x){e=x}assert(e&&e.name==='TypeError')}",
            "identity: first script setup");
    }
    return true;
}

static bool identity_open(CeFixture *f, int policy, DBrowsingContext **contexts)
{
    return identity_open_mode(f, policy, contexts, 0);
}

static void identity_failure_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        for (unsigned mode = 0; mode < 2; mode++) {
            CeFixture f;
            if (!authority_bindings_open(&f, policy, 0)) { ce_close(&f); continue; }
            os64_js_outcome_t out;
            DBrowsingContext *context = d_browsing_context_create(f.cluster, NULL, f.bindings[0], "failure", &out);
            realm_script(ce_realms[0], STORAGE_ASSERT
                "var touched=0;var raw=this;", "identity refusal: fixture sentinel");
            realm_script(ce_realms[0], mode
                ? "Object.defineProperty(this,'globalThis',{value:17,writable:false,configurable:false})"
                : "Object.defineProperty(this,'globalThis',{get(){touched++;return 17},configurable:true})",
                "identity refusal: altered bootstrap descriptor");
            check(d_window_identity_prepare(ce_contexts[0], f.bindings[0], context) < 0 &&
                  !f.bindings[0]->window_identity && !context->proxy,
                  "identity refusal: no partial engine identity or proxy publication");
            JS_FreeValue(ce_contexts[0], JS_GetException(ce_contexts[0]));
            realm_script(ce_realms[0], "assert(this===raw&&touched===0&&(function(){return this})()===raw)",
                "identity refusal: getters not invoked and engine receiver unchanged");
            ce_close(&f);
        }
        for (unsigned native = 0; native < 2; native++) {
            size_t count = 0;
            for (size_t cut = 0; cut <= count; cut++) {
                CeFixture f;
                if (!authority_bindings_open(&f, policy, 0)) { ce_close(&f); continue; }
                os64_js_outcome_t out;
                DBrowsingContext *context = d_browsing_context_create(f.cluster, NULL, f.bindings[0], "cut", &out);
                JSValue raw = JS_GetGlobalObject(ce_contexts[0]);
                check(JS_SetPropertyStr(ce_contexts[0], raw, "raw", JS_DupValue(ce_contexts[0], raw)) >= 0,
                    "identity cuts: independent raw oracle");
                JS_FreeValue(ce_contexts[0], raw);
                size_t before = native ? dom_attempts : attempts;
                if (native) cut_arm(&binding_cut, cut ? before + cut : 0);
                else cut_arm(&engine_cut, cut ? before + cut : 0);
                int result = d_window_identity_prepare(ce_contexts[0], f.bindings[0], context);
                size_t used = (native ? dom_attempts : attempts) - before;
                cut_disarm(&engine_cut); cut_disarm(&binding_cut);
                if (!cut) { count = used; check(result == 0, "identity cuts: measure preparation"); }
                else {
                    check(result < 0 && !f.bindings[0]->window_identity, "identity cuts: preparation refused");
                    JS_FreeValue(ce_contexts[0], JS_GetException(ce_contexts[0]));
                    JSValue global = JS_GetGlobalObject(ce_contexts[0]);
                    JSValue visible = JS_GetPropertyStr(ce_contexts[0], global, "globalThis");
                    check(JS_IsObject(visible) && JS_VALUE_GET_PTR(visible) == JS_VALUE_GET_PTR(global),
                        "identity cuts: globalThis property remains raw");
                    JS_FreeValue(ce_contexts[0], visible);
                    JS_FreeValue(ce_contexts[0], global);
                    /* Engine OOM follows the runtime's failure policy. Native
                     * DOM refusal can be retried without masking that policy. */
                    if (native) {
                        realm_script(ce_realms[0], STORAGE_ASSERT "assert(this===raw&&globalThis===raw)",
                            "identity cuts: native refusal preserves engine receiver");
                        check(d_window_identity_prepare(ce_contexts[0], f.bindings[0], context) == 0,
                            "identity cuts: native refusal retry succeeds");
                    }
                }
                if (!cut || native)
                    realm_script(ce_realms[0], STORAGE_ASSERT "assert(this!==raw&&this===globalThis&&this===window)",
                        "identity cuts: successful identity is coherent");
                ce_close(&f);
                check(live == 0 && dom_live == 0 && !dom_allocations, "identity cuts: balanced teardown");
            }
            printf("Window identity cuts policy %d native %u: %zu\n", policy, native, count);
        }
    }
}

/* The retired cases' navigation policy: it allows every request and keeps
 * the last one's kind and target. */
typedef struct { unsigned allowed; os64_dom_navigation_kind_t kind; os64_dom_t *target; } IdentityNavs;

static bool identity_nav_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
                                  os64_dom_frame_nav_snapshot_t *s)
{
    (void)opaque; (void)source; (void)target;
    s->target_loaded = true;
    return true;
}

static bool identity_nav_allow(void *opaque, const os64_dom_frame_nav_request_t *r, os64_dom_frame_nav_phase_t p)
{
    IdentityNavs *navs = opaque;
    (void)p;
    navs->allowed++;
    navs->kind = r->kind;
    navs->target = r->target;
    return true;
}

/* A RETIRED REALM'S CODE AND ITS KEPT WINDOW (IFRAME.md § A removed frame's
 * window), each row with Chrome 159's answer (kit chrome_f36.txt,
 * chrome_f36_nav.txt). Page A (origin a), C same origin, B another, D
 * sandboxed (opaque), E opaque. C navigates to a same-origin document N2,
 * which is then removed; B navigates to a document of the page's origin; D
 * and E are removed, E with G, a frame inside it. Jobs wait on the page's
 * pP; settled after it all. */
/* A realm's performance.memory, kept as `mi` and its numbers as `mem`;
 * `readMem` is its own code reading them again, which a realm keeps once
 * it is retired. */
#define MEMORY_READ "globalThis.readMem=()=>{const m=performance.memory;" \
    "return [m.usedJSHeapSize,m.totalJSHeapSize,m.jsHeapSizeLimit].join()};" \
    "globalThis.mi=performance.memory;globalThis.mem=readMem();"

static void identity_retired_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f; DBrowsingContext *c[5]; os64_js_outcome_t out;
        if (!identity_open(&f, policy, c)) { check(false, "retired: fixture"); ce_close(&f); continue; }
        realm_script(ce_realms[0],
            "globalThis.log=[];globalThis.pP=new Promise(r=>globalThis.settle=r);"
            "globalThis.pQ=new Promise(r=>globalThis.settleQ=r);globalThis.pageCb=()=>log.push('pageCb');"
            "for(const g of [B,C,D,E]){g.log=log;g.pP=pP;g.pQ=pQ;g.pageCb=pageCb}",
            "retired: the page's promise and log");
        /* performance.memory is the runtime's, and a page is one runtime
         * (IFRAME.md § 2): every frame, the sandboxed one too, reads the
         * page's sample, each through a MemoryInfo of its own realm. Each
         * reads in its own realm (another origin's members are refused to
         * the page) on a clock that stands still, so one sample serves
         * all. */
        for (unsigned i = 0; i < 5; i++)
            realm_script(ce_realms[i], MEMORY_READ, "retired: a frame reads performance.memory");
        realm_script(ce_realms[0],
            "for(const g of [B,C,D,E]){assert(g.mem===mem,'every frame reads the page\\'s heap: '+g.mem+' '+mem);"
            "assert(Object.getPrototypeOf(g.mi)!==Object.getPrototypeOf(mi),'its MemoryInfo is its realm\\'s')}"
            /* Chrome makes it in the receiver's realm, whichever realm's
             * getter is called (kit perf_memory pm_xrealm.html). */
            "{const get=w=>Object.getOwnPropertyDescriptor(w.Performance.prototype,'memory').get;"
            "assert(Object.getPrototypeOf(get(C).call(performance))===Object.getPrototypeOf(mi),'the frame\\'s getter on ours');"
            "assert(Object.getPrototypeOf(get(window).call(C.performance))===Object.getPrototypeOf(C.mi),'ours on the frame\\'s')}",
            "retired: every frame reads the page's memory");
        realm_script(ce_realms[2],
            "globalThis.keptDoc=document;"
            "globalThis.oldRead=()=>({w:window===PC,s:self===PC,g:globalThis===PC,d:document===keptDoc,"
            "v:document.defaultView,nd:window.document,t:(()=>{try{setTimeout(()=>{},0);return 'set'}catch(e){return e.name}})(),"
            "pd:(()=>{try{PA.document;return 'read'}catch(e){return e.name}})()});"
            "globalThis.work=async()=>{await pP;log.push('old')};globalThis.addOld=()=>log.push('oldThen');"
            "globalThis.reg=()=>pP.then(pageCb);"
            "globalThis.oldPost=()=>PA.postMessage('old','*');"
            "globalThis.oldNav=()=>{const L=PA.location,r=[];for(const f of [()=>{L.href='https://replacement.test/h'},"
            "()=>L.assign('https://replacement.test/a'),()=>L.replace('https://replacement.test/r'),()=>{L.hash='x'},"
            "()=>{L.search='?s'},()=>{L.pathname='/p'},()=>{L.href='http://['},"
            "()=>{L.href={toString(){throw new RangeError('c')}}}])"
            "try{r.push(String(f()))}catch(e){r.push(e.name)}return r.join()};"
            "globalThis.oldReload=()=>PA.location.reload();",
            "retired: the same-origin frame's kept code");
        realm_script(ce_realms[1],
            "globalThis.keptDoc=document;"
            "globalThis.oldRead=()=>{let r={w:window===PB,s:self===PB,g:globalThis===PB,d:document===keptDoc,"
            "v:document.defaultView};try{window.document;r.nd='read'}catch(e){r.nd=e.name}"
            "try{setTimeout(()=>{},0);r.t='set'}catch(e){r.t=e.name}return r};"
            "globalThis.oldX=()=>{const r=[];for(const f of [()=>PA.document,()=>PA.localStorage,()=>PA.alert('x'),"
            "()=>{PA.f36=1},()=>PA.focus()])try{f();r.push('ok')}catch(e){r.push(e.name)}return r.join()};",
            "retired: the cross-origin frame's kept code");
        realm_script(ce_realms[3],
            "globalThis.peek=()=>{try{PA.document;return 'read'}catch(e){return e.name}};"
            "globalThis.peekB=()=>{try{PB.document;return 'read'}catch(e){return e.name}};"
            "globalThis.workS=async()=>{await pP;log.push('s:'+peek())};",
            "retired: the sandboxed frame's kept code");
        realm_script(ce_realms[4], "globalThis.workQ=async()=>{await pQ;log.push('q')};",
            "retired: the frame whose job waits past the page");
        realm_script(ce_realms[0], "C.work();pP.then(C.addOld);D.workS();E.workQ();",
            "retired: jobs wait on the page's promises");

        os64_dom_child_t n2 = location_candidate(&f, 0, "https://replacement.test/n2");
        JSContext *n2ctx = os64_js_realm_context(n2.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(n2ctx, n2.binding, c[2]) == 0 &&
              d_browsing_context_replace(c[2], c[2]->generation, n2.binding, &out) == OS64_JS_OK,
              "retired: C navigates to a same-origin document");
        os64_dom_child_t nb = location_candidate(&f, 0, "https://replacement.test/nb");
        JSContext *nbctx = os64_js_realm_context(nb.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(nbctx, nb.binding, c[1]) == 0 &&
              d_browsing_context_replace(c[1], c[1]->generation, nb.binding, &out) == OS64_JS_OK,
              "retired: B navigates to a document of the page's origin");
        /* Chrome: the old code's window, self and globalThis are the frame's
         * proxy, which shows the NEW window: its document same origin, a
         * SecurityError across origins; its own document is the old one,
         * with no view. A bare setTimeout is held to the window shown
         * (SecurityError across origins); same origin it is taken and runs
         * nothing, in Chrome and here (kit chrome_f36_retired.txt,
         * `rt_a navigated timer t`: libdom timer.c timer_set). Another
         * window of its origin is the old code's to read, the page's
         * document included (kit chrome_f36_retired.txt, `rt_a navigated
         * doc t`). */
        realm_script(ce_realms[0],
            "{let r=C.oldRead();assert(r.w&&r.s&&r.g,'the old code\\'s window is the proxy');"
            "assert(r.d&&r.v===null,'its document is its own, with no view: '+r.d+' '+(r.v===PC?'PC':String(r.v)));"
            "assert(r.nd===PC.document&&r.nd!==C.keptDoc,'same origin: the new document');"
            "let x=B.oldRead();assert(x.w&&x.s&&x.g&&x.d&&x.v===null,'across origins: the proxy, the old document');"
            "assert(x.nd==='SecurityError','across origins: the new document refused: '+x.nd);"
            "assert(x.t==='SecurityError','across origins: a bare setTimeout refused: '+x.t);"
            /* Across origins the retired code is refused every member a
             * live caller is refused, and given focus as one is (kit
             * chrome_f36_retired.txt, `rt_a navigated <act> X`). */
            "assert(B.oldX()==='SecurityError,SecurityError,SecurityError,SecurityError,ok','across origins: '+B.oldX());"
            "assert(r.t==='set','same origin: a bare setTimeout is taken: '+r.t);"
            "assert(r.pd==='read','another window of its origin read: '+r.pd);}"
            "C.reg();PC.pP=pP;PC.log=log;",
            "retired: a navigated-away realm's code reads its window and document");
        /* Its navigations of the page are taken and dropped, a bad address
         * too, once the value is a string (a throwing conversion throws, as
         * WebIDL's conversion does before any step), and the page's
         * address, history and navigation queue are as
         * they were (kit chrome_f36_retired.txt, `rt_a navigated hrefset
         * t`, `rt_b navigated assign t`, `sethash t`, `badhref t`, `hist
         * t`). Its post is posted, with null for its source, since its
         * context shows another document, and its origin (`rt_a navigated
         * pm t`). */
        realm_script(ce_realms[0],
            "globalThis.got=[];onmessage=e=>got.push([e.data,e.source===null?'null':e.source===PA?'PA':"
            "e.source===PE?'PE':e.source===globalThis.PG?'PG':'other',e.origin]);"
            "globalThis.hr=location.href;globalThis.hl=(()=>{try{return history.length}catch(e){return e.name}})();"
            "{const n=C.oldNav();assert(n==='undefined,undefined,undefined,undefined,undefined,undefined,undefined,RangeError',"
            "'a retired caller\\'s navigations: '+n);}"
            "assert(location.href===hr,'the page stays');"
            "assert(hl===(()=>{try{return history.length}catch(e){return e.name}})(),'its history too');"
            "C.oldPost();postMessage('self','*');",
            "retired: a navigated-away realm's navigations and its post");
        os64_dom_navigation_t ask;
        check(!os64_dom_take_navigation(f.bindings[0], &ask), "retired: no navigation of the page was asked");
        /* A reload names the document alone, and Chrome reloads for the
         * retired code (`rt_b navigated reload S`): through the cluster's
         * door, since the code asking is not the page's own. */
        IdentityNavs navs = {0};
        os64_dom_frame_nav_policy_t nav_policy = {.opaque = &navs, .snapshot = identity_nav_snapshot,
                                                  .allow = identity_nav_allow};
        check(os64_dom_frames_navigation_policy(f.cluster, &nav_policy, &out) == OS64_JS_OK,
              "retired: a navigation policy");
        realm_script(ce_realms[0], "assert(C.oldReload()===undefined,'its reload returns');",
            "retired: a navigated-away realm's code reloads the page");
        check(navs.allowed != 0 && navs.kind == OS64_DOM_NAVIGATE_RELOAD && navs.target == f.bindings[0],
              "retired: and the page's reload was asked");
        while (os64_dom_message_fire(f.bindings[0], &out)) {}
        realm_script(ce_realms[0],
            "assert(got.length===2&&got[0][0]==='old'&&got[0][1]==='null'&&got[1][0]==='self'&&got[1][1]==='PA'&&"
            "got[0][2]===got[1][2],'the old code\\'s post: '+JSON.stringify(got));got.length=0;",
            "retired: a navigated-away poster's message has no source and keeps its origin");
        realm_script(n2.binding->realm, MEMORY_READ, "retired: the new document reads performance.memory");
        realm_script(n2.binding->realm,
            "globalThis.keptN=document;globalThis.workN=async()=>{await pP;log.push('new')};"
            "globalThis.addNew=()=>log.push('newThen');"
            "globalThis.newRead=()=>({w:window,d:document===keptN,v:document.defaultView,c:closed});",
            "retired: the new document's code");
        realm_script(ce_realms[0], "PC.workN();pP.then(PC.addNew);globalThis.keptW=PC;globalThis.n2Doc=PC.document;",
            "retired: the new document's jobs wait on the page's promise");
        /* G, a frame inside E: removed with E, so its realm is a removed
         * one too, and its job runs. */
        os64_dom_child_t g = location_candidate(&f, 0, "https://replacement.test/g");
        DBrowsingContext *gc = d_browsing_context_create(f.cluster, c[4], g.binding, "identity", &out);
        JSContext *gctx = os64_js_realm_context(g.binding->realm, OS64_JS_ABI_ID, &out);
        check(gc && gctx && d_window_identity_prepare(gctx, g.binding, gc) == 0, "retired: a frame inside E");
        if (gctx) {
            JSValue page = JS_GetGlobalObject(ce_contexts[0]), inner = JS_GetGlobalObject(gctx);
            JS_SetPropertyStr(gctx, inner, "pP", JS_GetPropertyStr(ce_contexts[0], page, "pP"));
            JS_SetPropertyStr(gctx, inner, "log", JS_GetPropertyStr(ce_contexts[0], page, "log"));
            JS_SetPropertyStr(gctx, inner, "PA", d_window_proxy(gctx, c[0]));
            JS_SetPropertyStr(ce_contexts[0], page, "G", JS_DupValue(gctx, inner));
            JS_SetPropertyStr(ce_contexts[0], page, "PG", d_window_proxy(ce_contexts[0], gc));
            JS_FreeValue(gctx, inner);
            JS_FreeValue(ce_contexts[0], page);
        }
        realm_script(g.binding->realm, "(async()=>{await pP;log.push('g')})();"
            "globalThis.postG=()=>PA.postMessage('g','*');",
            "retired: the inner frame's job waits on the page's promise");
        check(d_browsing_context_discard(c[2], c[2]->generation, &out) == OS64_JS_OK &&
              d_browsing_context_discard(c[3], c[3]->generation, &out) == OS64_JS_OK &&
              d_browsing_context_discard(c[4], c[4]->generation, &out) == OS64_JS_OK,
              "retired: C (now N2), D and E removed");
        /* A removed frame's own code still reads performance.memory: the
         * page's sample, timed by the page's clock. */
        realm_script(ce_realms[0],
            "{const now=readMem();for(const g of [D,E,keptW])"
            "assert(g.readMem()===now,'a removed frame reads the page\\'s heap: '+g.readMem()+' '+now);}",
            "retired: a removed frame's memory is the page's");
        /* Chrome's kept window after its removal: closed, no parent, top or
         * frame element, its document kept with no view, its address the
         * document's; its eval and its own code still answer. */
        realm_script(ce_realms[0],
            "assert(keptW.closed===true&&keptW.parent===null&&keptW.top===null&&keptW.frameElement===null);"
            "assert(keptW.document===n2Doc&&n2Doc.defaultView===null,'the document kept, with no view');"
            "assert(keptW.location.href==='https://replacement.test/n2','the address: '+keptW.location.href);"
            "assert(typeof keptW.eval==='function'&&keptW.eval('1+1')===2,'the kept window\\'s eval');"
            "{let n=keptW.newRead();assert(n.w===keptW&&n.d&&n.v===null&&n.c===true,'its own code');}"
            /* Its origin is opaque, so it reads no window of the page's,
             * the page's own or a frame's (B now shows one). */
            "assert(D.peek()==='SecurityError'&&D.peekB()==='SecurityError','a removed sandboxed frame\\'s code reads no page');"
            /* A removed same-origin frame's post: its proxy the source (kit
             * chrome_f36_retired.txt, `rt_a removed pm t`). */
            "G.postG();"
            /* Chrome 159 (kit chrome_f36_recv.txt, sc and scplain): the
             * kept window's structuredClone answers undefined, a plain
             * value too, and a port in its transfer list stays the page's. */
            "{const mc=new MessageChannel();"
            "assert(keptW.structuredClone(1,{transfer:[mc.port1]})===undefined,'a transfer answers undefined');"
            "assert(keptW.structuredClone({a:1})===undefined,'a plain clone answers undefined');"
            "const moved=structuredClone(mc.port1,{transfer:[mc.port1]});"
            "assert(moved instanceof MessagePort&&moved!==mc.port1,'the port was never detached');}"
            "settle(1);",
            "retired: a removed frame's kept window, read by the page and by its own code");
        while (os64_dom_message_fire(f.bindings[0], &out)) {}
        /* The reply through its source is taken and heard by nobody (kit
         * chrome_f36_retired.txt, `rt_b removed reply t`). */
        realm_script(ce_realms[0],
            "assert(got.length===1&&got[0][0]==='g'&&got[0][1]==='PG'&&got[0][2]===origin,"
            "'the removed frame\\'s post: '+JSON.stringify(got));"
            "assert(PG.postMessage('reply','*')===undefined,'the reply is taken');"
            /* Its window's name reads "" and a set converts and changes
             * nothing (kit chrome_f36_wname.txt, `removed read own` and
             * `removed write own`). */
            "{const nd=Object.getOwnPropertyDescriptor(window,'name');let n=0;"
            "assert(Reflect.apply(nd.get,G,[])==='','a removed window\\'s name reads empty');"
            "Reflect.apply(nd.set,G,[{toString(){n++;return 'g2'}}]);"
            "assert(n===1&&Reflect.apply(nd.get,G,[])==='','its set converts and changes nothing');}",
            "retired: a removed poster's message has its proxy for its source");
        check(os64_dom_message_next(g.binding) == UINT64_MAX && g.binding->messages_held == 0,
              "retired: and the reply waits on no queue");
        /* Chrome: a removed realm's continuation and handler run, a navigated
         * one's do not, whoever registered the reaction, and a realm
         * navigated and then removed stays navigated; a removed sandboxed
         * frame's job runs and is refused the page; a frame removed with
         * its parent is a removed one. */
        realm_script(ce_realms[0],
            "assert(log.join()==='s:SecurityError,pageCb,new,newThen,g','jobs: '+log.join())",
            "retired: the jobs of removed and navigated realms");
        /* The page drained: the removed frame's job waiting on pQ runs no
         * more, and a closed page's code is refused the frames' windows. */
        os64_dom_cluster_drain(f.cluster);
        realm_script(ce_realms[0], "settleQ(1)", "retired: the page settles after its drain");
        realm_script(ce_realms[0],
            "assert(!log.includes('q'),'a removed frame\\'s job after the drain');"
            "{let threw=false;try{PB.closed}catch(e){threw=true}assert(threw,'a closed page reads no window');}",
            "retired: nothing of a removed frame runs once the page is drained");
        ce_close(&f);
        check(live == 0 && dom_live == 0 && !dom_allocations, "retired: both teardown policies balance ownership");
    }
}

static void dom_window_identity_cases(void)
{
    identity_failure_cases();
    identity_retired_cases();
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f; DBrowsingContext *c[5]; os64_js_outcome_t out;
        if (!identity_open(&f, policy, c)) { check(false, "identity: fixture"); ce_close(&f); continue; }
        realm_script(ce_realms[0],
            "assert(this===PA&&globalThis===PA&&window===PA&&self===PA&&frames===PA&&A!==PA);"
            "assert(document.defaultView===PA&&PC.document.defaultView===PC);"
            "assert((function(){return this})()===PA&&(0,eval)('this')===PA&&eval('this')===PA);"
            "assert(Function('return this')()===PA&&C.Function('return this')()===PC);"
            "assert((function(){'use strict';return this})()===undefined);"
            "assert(Reflect.apply(function(){return this},null,[])===PA);"
            "assert(Object.getOwnPropertyDescriptor(A,'globalThis').value===PA);"
            "var identityVar=17;assert(A.identityVar===17&&PA.identityVar===17);PA.identityVar=18;assert(identityVar===18);"
            "globalThis.savedDocument=document;globalThis.savedChild=PC.document;"
            "globalThis.viewGetter=Object.getOwnPropertyDescriptor(Document.prototype,'defaultView').get;"
            "assert(viewGetter.call(PC.document)===PC&&viewGetter.call(document.implementation.createHTMLDocument())===null);"
            "assert(new UIEvent('test',{view:PB}).view===PB&&new UIEvent('test',{view:C}).view===PC);"
            "assert(new MouseEvent('test',{relatedTarget:PC}).relatedTarget===PC);"
            "assert(new MessageEvent('test',{source:PB}).source===PB&&new MessageEvent('test',{source:C}).source===PC);"
            "assert(new FocusEvent('test',{relatedTarget:B}).relatedTarget===PB);"
            "let traps=0, fake=new Proxy(PA,{get(){traps++;throw 1},getPrototypeOf(){traps++;throw 1}});"
            "typeError(()=>new UIEvent('test',{view:fake}));typeError(()=>new MouseEvent('test',{relatedTarget:fake}));assert(traps===0);",
            "identity: global engines, storage, document receivers and UI conversion");
        realm_script(ce_realms[0],
            "globalThis.eventCalls=0;globalThis.hostCalls=0;globalThis.timerCalls=0;globalThis.frameCalls=0;"
            "addEventListener('identity',function(e){'use strict';assert(this===PA&&e.target===PA&&e.currentTarget===PA);"
                "assert(e.composedPath().length===1&&e.composedPath()[0]===PA);eventCalls++});"
            "let objectListener={handleEvent(e){assert(this===objectListener&&e.currentTarget===PA);eventCalls++}};"
            "addEventListener('identity',objectListener);PA.dispatchEvent(new Event('identity'));assert(eventCalls===2);"
            "addEventListener('bubble',function(e){assert(this===PA&&e.currentTarget===PA&&e.target===document.body);"
                "assert(e.composedPath().slice(-1)[0]===PA);eventCalls++});"
            "document.body.dispatchEvent(new Event('bubble',{bubbles:true}));assert(eventCalls===3);"
            "document.body.onload=function(e){'use strict';assert(this===PA&&e.currentTarget===PA);hostCalls++};"
            "addEventListener('mousemove',function(e){assert(e.view===PA&&e.currentTarget===PA);hostCalls++});"
            "addEventListener('host',function(e){'use strict';assert(this===PA&&e.target===PA&&e.currentTarget===PA);hostCalls++});"
            "onerror=function(){'use strict';assert(this===PA);eventCalls++;return true};"
            "dispatchEvent(new ErrorEvent('error',{message:'identity'}));assert(eventCalls===4);"
            "setTimeout(function(x){'use strict';assert(this===PA&&x===42);timerCalls++},0,42);"
            "requestAnimationFrame(function(){assert(this===PA);frameCalls++});"
            "requestAnimationFrame(function(){'use strict';assert(this===undefined);frameCalls++});"
            "denied(()=>Reflect.apply(A.addEventListener,PB,['bad',()=>{}]));",
            "identity: script events, reflected handlers, foreign target denial and scheduled receivers");
        bool prevented = false;
        os64_dom_event_t host = {.type="host"}, load = {.type="load"};
        check(os64_dom_dispatch(f.bindings[0], NULL, &host, &prevented, &out) == OS64_JS_OK &&
              os64_dom_dispatch(f.bindings[0], NULL, &load, &prevented, &out) == OS64_JS_OK,
              "identity: host Window dispatch");
        os64_dom_event_t move = {.type="mousemove", .kind=OS64_DOM_EVENT_MOUSE};
        check(os64_dom_dispatch(f.bindings[0], NULL, &move, &prevented, &out) == OS64_JS_OK,
              "identity: host UI view");
        check(os64_dom_timer_fire(f.bindings[0], os64_dom_timer_next(f.bindings[0]), &out) && out.status == OS64_JS_OK,
              "identity: timer invocation");
        check(os64_dom_animation_fire(f.bindings[0], 1000, OS64_DOM_FRAME_NOW, &out) && out.status == OS64_JS_OK,
              "identity: animation invocation");
        realm_script(ce_realms[0], "assert(hostCalls===3&&timerCalls===1&&frameCalls===2)",
            "identity: host callback evidence");
        realm_script(ce_realms[2],
            "globalThis.oldEvents=0;addEventListener('replace',()=>{oldEvents++});",
            "identity: outgoing document listener");
        os64_dom_child_t child = location_candidate(&f, 0, "https://replacement.test/identity");
        check(d_browsing_context_replace(c[2], c[2]->generation, child.binding, &out) == OS64_JS_BAD_ARGUMENT &&
              c[2]->active == f.bindings[2] && d_delivery_active(f.bindings[2]),
              "identity: unprepared replacement refuses before retirement");
        JSContext *ctx = os64_js_realm_context(child.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(ce_contexts[0], child.binding, c[2]) < 0 && !child.binding->window_identity,
              "identity: wrong engine context refuses");
        JS_FreeValue(ce_contexts[0], JS_GetException(ce_contexts[0]));
        check(d_window_identity_prepare(ctx, child.binding, c[2]) == 0, "identity: replacement preparation");
        check(d_browsing_context_replace(c[1], c[1]->generation, child.binding, &out) == OS64_JS_BAD_ARGUMENT &&
              d_delivery_active(f.bindings[1]), "identity: preparation cannot publish to another context");
        size_t attempts = dom_attempts;
        check(d_browsing_context_replace(c[2], c[2]->generation, child.binding, &out) == OS64_JS_OK &&
              dom_attempts == attempts, "identity: allocation-free publication");
        realm_script(child.binding->realm, STORAGE_ASSERT
            "assert(this===window&&globalThis===window&&document.defaultView===window);"
            "globalThis.newEvents=0;addEventListener('replace',function(e){assert(this===window&&e.target===window);newEvents++});",
            "identity: replacement first script");
        /* Chrome 159: a document navigated away from has no defaultView
         * (kit chrome_f36_nav.txt, old doc defaultView null). */
        realm_script(ce_realms[0],
            "assert(savedChild.defaultView===null&&PC.document!==savedChild&&viewGetter.call(savedChild)===null);"
            "assert(PC.document.defaultView===PC);"
            "PC.dispatchEvent(new PC.Event('replace'));assert(PC.newEvents===1&&C.oldEvents===0);"
            "assert(PC!==C&&C.globalThis===PC);",
            "identity: an outgoing document has no view, current target, isolated outgoing listeners");
        os64_dom_child_t cross = location_candidate(&f, 1, "https://replacement.test/cross");
        JSContext *cross_ctx = os64_js_realm_context(cross.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(cross_ctx, cross.binding, c[2]) == 0 &&
              d_browsing_context_replace(c[2], c[2]->generation, cross.binding, &out) == OS64_JS_OK,
              "identity: cross-origin replacement prepared and published");
        realm_script(ce_realms[0],
            "assert(savedChild.defaultView===null&&C.globalThis===PC);denied(()=>PC.document);"
            "assert(new MessageEvent('test',{source:PC}).source===PC);",
            "identity: stable identity grants no cross-origin property authority");
        check(d_browsing_context_discard(c[2], c[2]->generation, &out) == OS64_JS_OK,
            "identity: discard replacement");
        realm_script(ce_realms[0], "assert(savedChild.defaultView===null&&PC.closed)",
            "identity: the proxy survives discard; an outgoing document still has no view");
        realm_script(ce_realms[0],
            "globalThis=23;assert(this===PA&&(function(){return this})()===PA);"
            "assert(delete A.globalThis&&this===PA&&(0,eval)('this')===PA);"
            "self=17;frames=18;assert(window===PA&&self===17&&frames===18&&document.defaultView===PA);"
            "let wd=Object.getOwnPropertyDescriptor(A,'window');let dd=Object.getOwnPropertyDescriptor(A,'document');"
            "assert(!wd.configurable&&!dd.configurable&&!wd.set&&!dd.set);",
            "identity: mutable aliases do not replace the engine identity or unforgeable members");
        ce_close(&f);
        check(live == 0 && dom_live == 0 && !dom_allocations, "identity: both teardown policies balance ownership");
    }
}
