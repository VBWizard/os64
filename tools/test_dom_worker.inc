/* A DEDICATED WORKER'S BINDING (WORKERS.md § The binding): no document, the
 * worker floor (events, timers) and the modern rows exposed to workers. Its
 * global gains exactly the floor's names and the table's worker names, held
 * against the table as window's are (test_dom_modern.inc), so a row marked
 * for workers that installs a window's name, or reads the document, fails
 * here under the sanitizers. */

#define WORKER_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"

/* libdom's internal.h: the harness links the binding's own objects. */
const char *d_modern_worker_name(size_t index);

/* What the worker floor puts on the global beside the table's rows. */
static const char *const kWorkerFloor[] = {"Event", "setTimeout", "setInterval", "clearTimeout", "clearInterval"};

static os64_dom_options_t worker_options_for_test(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.url = "https://page.test/worker.js";
    options.now_ms = p2b_now_ms;
    options.now_us = p2b_now_us;
    options.entropy = blob_entropy;
    return options;
}

static void worker_fixture_free(DomFixture *f)
{
    if (f->binding) {
        memory_balanced(f->binding, "worker before drain");
        os64_dom_drain(f->binding);
        check(os64_dom_registry_count(f->binding) == 0, "worker: drain releases retained engine values");
    }
    os64_js_destroy(f->runtime);
    os64_dom_free(f->binding);
    memset(f, 0, sizeof(*f));
    if (live != 0 || dom_live != 0) fprintf(stderr, "worker teardown: live=%zu dom_live=%zu\n", live, dom_live);
    check(live == 0 && dom_live == 0 && !dom_allocations, "worker: teardown releases all native and engine storage");
}

static bool worker_listed(const char *name)
{
    for (size_t i = 0; i < sizeof(kWorkerFloor) / sizeof(kWorkerFloor[0]); i++)
        if (!strcmp(kWorkerFloor[i], name)) return true;
    for (size_t k = 0; d_modern_worker_name(k) != NULL; k++)
        if (!strcmp(d_modern_worker_name(k), name)) return true;
    return false;
}

static void dom_worker_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_dom_options_t options = worker_options_for_test();
    os64_dom_worker_settings_t settings = {&options, "w\0one", 5};
    os64_js_outcome_t out;

    /* The doors a worker's binding refuses. */
    DomFixture f = {.runtime = create_fixture(&config)};
    check(os64_dom_create_worker(f.runtime, NULL, &out) == NULL && out.status == OS64_JS_BAD_ARGUMENT,
          "worker: no settings is refused");
    os64_dom_options_t classic = options;
    classic.modern = false;
    os64_dom_worker_settings_t off = {&classic, NULL, 0};
    check(os64_dom_create_worker(f.runtime, &off, &out) == NULL && out.status == OS64_JS_BAD_ARGUMENT,
          "worker: a worker is a Modern Web surface");
    os64_dom_options_t nowhere = options;
    nowhere.url = NULL;
    os64_dom_worker_settings_t unplaced = {&nowhere, NULL, 0};
    check(os64_dom_create_worker(f.runtime, &unplaced, &out) == NULL && out.status == OS64_JS_BAD_ARGUMENT,
          "worker: a worker has its script's URL");
    worker_fixture_free(&f);

    /* The bare engine's global, for what the binding adds to it. */
    f.runtime = create_fixture(&config);
    size_t bare_count = 0;
    char **bare = modern_global_names(&f, &bare_count);
    worker_fixture_free(&f);

    f.runtime = create_fixture(&config);
    dom_attempts = 0;
    f.binding = os64_dom_create_worker(f.runtime, &settings, &out);
    size_t allocations = dom_attempts;
    check(f.binding != NULL && out.status == OS64_JS_OK, "worker: the binding is made with no document");
    if (f.binding == NULL) {
        fprintf(stderr, "worker: status=%d message=%s\n", out.status, out.message);
        modern_names_free(bare, bare_count);
        worker_fixture_free(&f);
        return;
    }
    size_t count = 0;
    char **names = modern_global_names(&f, &count);
    bool exact = names != NULL && bare != NULL;
    for (size_t i = 0; exact && i < count; i++)
        if (!modern_has(bare, bare_count, names[i]) && !worker_listed(names[i])) {
            fprintf(stderr, "worker: %s is on a worker's global and in no worker row\n", names[i]);
            exact = false;
        }
    for (size_t i = 0; exact && i < sizeof(kWorkerFloor) / sizeof(kWorkerFloor[0]); i++)
        if (!modern_has(names, count, kWorkerFloor[i])) {
            fprintf(stderr, "worker: the floor's %s is missing\n", kWorkerFloor[i]);
            exact = false;
        }
    for (size_t k = 0; exact && d_modern_worker_name(k) != NULL; k++)
        if (!modern_has(names, count, d_modern_worker_name(k))) {
            fprintf(stderr, "worker: the table lists %s for workers, which is not on the global\n",
                    d_modern_worker_name(k));
            exact = false;
        }
    check(exact, "worker: the global gains exactly the floor's and the worker rows' names");
    modern_names_free(names, count);
    modern_names_free(bare, bare_count);

    dom_script(&f, WORKER_ASSERT
        "assert(typeof document==='undefined'&&typeof window==='undefined'&&typeof Node==='undefined'&&"
        "typeof alert==='undefined'&&typeof localStorage==='undefined'&&typeof Window==='undefined','no document');"
        "var D=DedicatedWorkerGlobalScope,W=WorkerGlobalScope;"
        "assert(Object.getPrototypeOf(globalThis)===D.prototype&&Object.getPrototypeOf(D.prototype)===W.prototype&&"
        "Object.getPrototypeOf(W.prototype)===EventTarget.prototype&&Object.getPrototypeOf(D)===W&&"
        "Object.getPrototypeOf(W)===EventTarget,'the scopes chain to EventTarget');"
        "assert(globalThis instanceof D&&Object.prototype.toString.call(globalThis)==='[object DedicatedWorkerGlobalScope]');"
        "['self','location','navigator'].forEach(function(k){var d=Object.getOwnPropertyDescriptor(W.prototype,k);"
        "assert(d&&d.get&&!d.set&&!globalThis.hasOwnProperty(k),k+' is WorkerGlobalScope\\'s, read-only')});"
        "assert(self===globalThis&&W.prototype.__lookupGetter__('self').call(undefined)===globalThis);"
        "var threw=0;try{new W()}catch(e){threw=e instanceof TypeError}assert(threw,'WorkerGlobalScope is illegal to make');"
        "threw=0;try{new WorkerLocation()}catch(e){threw=e instanceof TypeError}assert(threw,'so is WorkerLocation');"
        "threw=0;try{W.prototype.__lookupGetter__('self').call({})}catch(e){threw=e instanceof TypeError}"
        "assert(threw,'a scope member refuses another receiver');"
        "assert(name==='w\\0one'&&name.length===5,'the name, NUL and all');"
        "var nd=Object.getOwnPropertyDescriptor(globalThis,'name');assert(nd.get&&nd.set&&nd.enumerable&&nd.configurable);"
        "name=7;nd=Object.getOwnPropertyDescriptor(globalThis,'name');"
        "assert(nd.value===7&&nd.writable&&!nd.get,'name is [Replaceable]');"
        "assert(location instanceof WorkerLocation&&location.href==='https://page.test/worker.js'&&"
        "location.origin==='https://page.test'&&location.protocol==='https:'&&location.host==='page.test'&&"
        "location.hostname==='page.test'&&location.port===''&&location.pathname==='/worker.js'&&"
        "location.search===''&&location.hash===''&&String(location)===location.href&&location===self.location);"
        "assert(Object.prototype.toString.call(location)==='[object WorkerLocation]');"
        "threw=0;try{WorkerLocation.prototype.__lookupGetter__('href').call({})}catch(e){threw=e instanceof TypeError}"
        "assert(threw,'WorkerLocation refuses another receiver');"
        "assert(navigator instanceof WorkerNavigator&&Object.prototype.toString.call(navigator)==='[object WorkerNavigator]');"
        "assert(navigator.appCodeName==='Mozilla'&&navigator.appName==='Netscape'&&navigator.product==='Gecko'&&"
        "typeof navigator.userAgent==='string'&&navigator.userAgent.length>0&&typeof navigator.appVersion==='string'&&"
        "typeof navigator.platform==='string'&&navigator.onLine===true&&navigator.hardwareConcurrency>0&&"
        "navigator.languages[0]===navigator.language&&navigator.languages===navigator.languages);"
        "assert(!('cookieEnabled' in navigator)&&!('plugins' in navigator)&&!('javaEnabled' in navigator)&&"
        "!('doNotTrack' in navigator),'WorkerNavigator has only what Chrome\\'s has');"
        "assert(typeof close==='function'&&close.length===0&&globalThis.hasOwnProperty('close'));"
        "assert(typeof fetch==='undefined'&&typeof XMLHttpRequest==='undefined'&&typeof FileReader==='undefined',"
        "'the relay\\'s surface waits for it');"
        "assert(typeof postMessage==='undefined','a window\\'s postMessage is not a worker\\'s');"
        "assert('onmessage' in globalThis&&'onerror' in globalThis&&'onunhandledrejection' in globalThis);"
        "assert(!('ononline' in globalThis)&&!('onoffline' in globalThis),'Chrome\\'s worker has neither');"
        "assert(!('timing' in performance)&&!('navigation' in performance)&&typeof performance.now()==='number');"
        "assert(typeof PerformanceNavigationTiming==='undefined'&&typeof PerformanceTiming==='undefined');"
        "assert(JSON.stringify(Object.keys(performance.toJSON()))==='[\"timeOrigin\"]');"
        "assert(PerformanceObserver.supportedEntryTypes.join()==='mark,measure');"
        "performance.mark('m');assert(performance.getEntries().length===1,'no navigation entry');"
        "assert(typeof DOMRect==='function'&&typeof DOMRectList==='undefined');"
        "assert(isSecureContext===true&&origin==='https://page.test');"
        "globalThis.heard=[];"
        "addEventListener('x',function(e){heard.push(e.type+':'+(e.target===globalThis))});"
        "dispatchEvent(new Event('x'));onerror=function(){heard.push('onerror')};"
        "reportError(new Error('r'));"
        "queueMicrotask(function(){heard.push('micro')});"
        "assert(atob(btoa('w'))==='w'&&structuredClone({a:[1]}).a[0]===1);"
        "assert(new URL('b','https://page.test/a').href==='https://page.test/b');"
        "assert(new TextDecoder().decode(new TextEncoder().encode('t'))==='t');"
        "assert(new DOMException('m','DataError').name==='DataError');"
        "var c=new AbortController();c.abort();assert(c.signal.aborted);"
        "crypto.getRandomValues(new Uint8Array(4));"
        "new Blob(['blob']).text().then(function(t){heard.push(t)});"
        "var mc=new MessageChannel();mc.port2.onmessage=function(e){heard.push('port:'+e.data)};"
        "mc.port1.postMessage('p');"
        "new ReadableStream({start:function(k){heard.push('stream');k.close()}});"
        "setTimeout(function(){heard.push('timer')},0);",
        "worker-floor");
    check(os64_dom_timer_fire(f.binding, p2b_ms, &out), "worker: a timer is delivered");
    dom_script(&f, WORKER_ASSERT
        "['x:true','onerror','micro','blob','stream','timer'].forEach(function(k){"
        "assert(heard.indexOf(k)>=0,k+' in '+heard.join())});",
        "worker-heard");
    check(!os64_dom_worker_closed(f.binding), "worker: open until its script closes it");
    dom_script(&f, "close();globalThis.after=1;", "worker-close");
    check(os64_dom_worker_closed(f.binding), "worker: close() marks the worker closing");
    dom_script(&f, WORKER_ASSERT "assert(after===1,'the task that closed ran to its end');", "worker-after-close");
    worker_fixture_free(&f);

    /* Every binding allocation a worker's creation makes, refused in turn:
     * the creation fails whole and gives everything back. */
    size_t refused = 0;
    for (size_t cut = 1; cut <= allocations; cut++) {
        f.runtime = create_fixture(&config);
        dom_attempts = 0;
        cut_arm(&binding_cut, cut);
        f.binding = os64_dom_create_worker(f.runtime, &settings, &out);
        cut_disarm(&binding_cut);
        if (!f.binding) refused++;
        check((f.binding != NULL) == (out.status == OS64_JS_OK),
              "worker: an allocation refused agrees with the binding's publication");
        worker_fixture_free(&f);
    }
    check(refused == allocations, "worker: every allocation of the creation is mandatory");
    printf("Worker DOM: refused each of %zu binding allocation points\n", allocations);
}
