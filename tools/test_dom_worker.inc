/* A DEDICATED WORKER'S BINDING (WORKERS.md § The binding): no document, the
 * worker floor (events, timers) and the modern rows exposed to workers. Its
 * global and WorkerGlobalScope.prototype, where WorkerGlobalScope's members
 * live, gain exactly the floor's names and the table's worker names, held
 * against the table as window's are (test_dom_modern.inc), so a row marked
 * for workers that installs a window's name, or reads the document, fails
 * here under the sanitizers. */

#define WORKER_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"

/* libdom's internal.h: the harness links the binding's own objects. */
const char *d_modern_worker_name(size_t index);

/* The global's own names and WorkerGlobalScope.prototype's but its
 * `constructor` (the global's prototype's prototype, as a binding made
 * with the modern rows has it), sorted; NULL for none. */
static char **worker_global_names(DomFixture *f, size_t *n)
{
    char **own = modern_global_names(f, n);
    os64_js_outcome_t outcome;
    JSContext *ctx = own != NULL ? os64_js_context(f->runtime, OS64_JS_ABI_ID, &outcome) : NULL;
    if (ctx == NULL) return own;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue dedicated = JS_GetPrototype(ctx, global);
    JSValue scope = JS_IsObject(dedicated) ? JS_GetPrototype(ctx, dedicated) : JS_UNDEFINED;
    JSPropertyEnum *props = NULL;
    uint32_t count = 0;
    if (JS_IsObject(scope) && JS_GetOwnPropertyNames(ctx, &props, &count, scope, JS_GPN_STRING_MASK) == 0) {
        own = realloc(own, sizeof(*own) * (*n + count + 1));
        if (!own) abort();
        for (uint32_t i = 0; i < count; i++) {
            const char *name = JS_AtomToCString(ctx, props[i].atom);
            if (name != NULL && strcmp(name, "constructor") != 0) own[(*n)++] = strdup(name);
            JS_FreeCString(ctx, name);
        }
        JS_FreePropertyEnum(ctx, props, count);
        qsort(own, *n, sizeof(*own), modern_name_order);
    }
    JS_FreeValue(ctx, scope);
    JS_FreeValue(ctx, dedicated);
    JS_FreeValue(ctx, global);
    return own;
}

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
    os64_dom_worker_settings_t settings = {&options, "w\0one", 5, OS64_DOM_NO_LINK, true};
    os64_js_outcome_t out;

    /* The doors a worker's binding refuses. */
    DomFixture f = {.runtime = create_fixture(&config)};
    check(os64_dom_create_worker(f.runtime, NULL, &out) == NULL && out.status == OS64_JS_BAD_ARGUMENT,
          "worker: no settings is refused");
    os64_dom_options_t classic = options;
    classic.modern = false;
    os64_dom_worker_settings_t off = {&classic, NULL, 0, OS64_DOM_NO_LINK, true};
    check(os64_dom_create_worker(f.runtime, &off, &out) == NULL && out.status == OS64_JS_BAD_ARGUMENT,
          "worker: a worker is a Modern Web surface");
    os64_dom_options_t nowhere = options;
    nowhere.url = NULL;
    os64_dom_worker_settings_t unplaced = {&nowhere, NULL, 0, OS64_DOM_NO_LINK, true};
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
    char **names = worker_global_names(&f, &count);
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
    check(exact, "worker: the global and its scope gain exactly the floor's and the worker rows' names");
    modern_names_free(names, count);
    modern_names_free(bare, bare_count);

    dom_script(&f, WORKER_ASSERT
        "assert(typeof document==='undefined'&&typeof window==='undefined'&&typeof Node==='undefined'&&typeof Image==='undefined'&&"
        "typeof alert==='undefined'&&typeof localStorage==='undefined'&&typeof Window==='undefined','no document');"
        "assert(typeof UIEvent==='undefined'&&typeof InputDeviceCapabilities==='undefined','no UI events');"
        /* Chrome 159 exposes the interface to a worker and gives its
         * navigator no member (kit frames-f3/click CLICK3_STATE.md, U1). */
        "assert(typeof UserActivation==='function'&&!('userActivation' in navigator),'UserActivation, no member');"
        "var D=DedicatedWorkerGlobalScope,W=WorkerGlobalScope;"
        "assert(Object.getPrototypeOf(globalThis)===D.prototype&&Object.getPrototypeOf(D.prototype)===W.prototype&&"
        "Object.getPrototypeOf(W.prototype)===EventTarget.prototype&&Object.getPrototypeOf(D)===W&&"
        "Object.getPrototypeOf(W)===EventTarget,'the scopes chain to EventTarget');"
        "assert(globalThis instanceof D&&Object.prototype.toString.call(globalThis)==='[object DedicatedWorkerGlobalScope]');"
        "['self','location','navigator'].forEach(function(k){var d=Object.getOwnPropertyDescriptor(W.prototype,k);"
        "assert(d&&d.get&&!d.set&&!globalThis.hasOwnProperty(k),k+' is WorkerGlobalScope\\'s, read-only')});"
        /* WorkerGlobalScope's members on its prototype, in Chrome's order
         * (the kit's capture), each as the window's global has it. */
        "var order=['self','location','onerror','onlanguagechange','navigator','onrejectionhandled',"
        "'onunhandledrejection','origin','isSecureContext','crossOriginIsolated','performance','trustedTypes','crypto','atob','btoa',"
        "'clearInterval','clearTimeout','fetch','importScripts','queueMicrotask','reportError','setInterval','setTimeout',"
        "'structuredClone',"
        "'constructor'];"
        "assert(Object.getOwnPropertyNames(W.prototype).join()===order.join(),'the scope\\'s members, in order: '+"
        "Object.getOwnPropertyNames(W.prototype).join());"
        "order.forEach(function(k){assert(!globalThis.hasOwnProperty(k),k+' is not the global\\'s own')});"
        "assert(Object.getOwnPropertyNames(D.prototype).join()==='constructor','the dedicated scope\\'s prototype');"
        "var sd=Object.getOwnPropertyDescriptor(W.prototype,'setTimeout'),od=Object.getOwnPropertyDescriptor(W.prototype,'onerror');"
        "assert(typeof sd.value==='function'&&sd.writable&&sd.configurable,'a method keeps its shape');"
        "assert(od.get&&od.set&&od.configurable,'a handler keeps its shape');"
        "var lc=function(){};onlanguagechange=lc;"
        "assert(self.onlanguagechange===lc&&!globalThis.hasOwnProperty('onlanguagechange'),'a handler set through the prototype');"
        "onlanguagechange=null;"
        "assert(self.setTimeout===setTimeout&&typeof atob('YQ==')==='string'&&self.structuredClone(1)===1&&"
        "typeof performance.now()==='number','the moved members answer from the prototype, bare and on self');"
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
        "!('doNotTrack' in navigator)&&!('sendBeacon' in navigator),'WorkerNavigator has only what Chrome\\'s has');"
        "assert(typeof close==='function'&&close.length===0&&globalThis.hasOwnProperty('close'));"
        "assert(typeof fetch==='function'&&typeof XMLHttpRequest==='function'&&typeof FileReader==='function',"
        "'a worker\\'s requests are its own (the relay)');"
        "assert(typeof postMessage==='function'&&globalThis.hasOwnProperty('postMessage')&&postMessage.length===1);"
        "postMessage({unheard:1});"
        "assert('onmessage' in globalThis&&'onerror' in globalThis&&'onunhandledrejection' in globalThis);"
        "assert(!('ononline' in globalThis)&&!('onoffline' in globalThis),'Chrome\\'s worker has neither');"
        "assert(!('timing' in performance)&&!('navigation' in performance)&&!('memory' in performance)&&typeof performance.now()==='number');"
        "assert(typeof PerformanceNavigationTiming==='undefined'&&typeof PerformanceTiming==='undefined');"
        "assert(JSON.stringify(Object.keys(performance.toJSON()))==='[\"timeOrigin\"]');"
        "assert(PerformanceObserver.supportedEntryTypes.join()==='mark,measure');"
        "performance.mark('m');assert(performance.getEntries().length===1,'no navigation entry');"
        "assert(typeof DOMRect==='function'&&typeof DOMRectList==='undefined');"
        "assert(typeof DataTransfer==='undefined'&&typeof DataTransferItemList==='undefined'&&"
        "typeof DataTransferItem==='undefined'&&typeof HTMLFrameElement==='undefined','Chrome\\'s worker has none');"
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

/* A WORKER IS A LINK (WORKERS.md § The binding): a window's binding and a
 * worker's, each with a host that records what it is asked and keeps the
 * packs it takes, the packs then carried to the other side by hand, as
 * yonder's loop carries them across threads. */

/* A lane's record the host was asked to carry: a PORT_POST (a POST's or a
 * PORT_POST's `follow` among them) or a PORT_CLOSE (pack NULL). */
typedef struct {
    os64_dom_link_verb_t verb;
    os64_dom_link_t link;
    uint32_t lane;
    uint8_t *pack;
    size_t length;
} HostRecord;

typedef struct {
    bool refuse;                       /* start answers OS64_DOM_NO_LINK */
    os64_dom_link_answer_t answer;     /* what link answers */
    uint8_t role;                      /* the low bit of each lane it gives: 0 the owner, 1 the worker */
    uint32_t lanes;                    /* lanes given */
    HostRecord rec[80];
    int recs;
    int starts, posts, terminates, reports, gones;
    os64_dom_link_t given, terminated, gone;
    char url[256], name[64];
    char said[512];                    /* each report's message and a ';', in order */
    size_t name_length;
    os64_dom_credentials_t credentials;
    uint8_t *pack[16];
    size_t length[16];
    char message[256], filename[256];
    uint32_t line, column;
} WorkerHost;

static os64_dom_link_t worker_host_start(void *opaque, os64_dom_t *source, const char *url, const char *name,
                                         size_t name_length, os64_dom_credentials_t credentials)
{
    WorkerHost *h = opaque;
    (void)source;
    h->starts++;
    snprintf(h->url, sizeof(h->url), "%s", url);
    h->name_length = name_length < sizeof(h->name) ? name_length : sizeof(h->name);
    memcpy(h->name, name, h->name_length);
    h->credentials = credentials;
    if (h->refuse) return OS64_DOM_NO_LINK;
    return h->given = ((os64_dom_link_t)h->starts << 4) | 15;
}

static void worker_host_record(WorkerHost *h, os64_dom_link_verb_t verb, os64_dom_link_t link, uint32_t lane,
                               uint8_t *pack, size_t length)
{
    if (h->recs < (int)(sizeof(h->rec) / sizeof(h->rec[0])))
        h->rec[h->recs++] = (HostRecord){verb, link, lane, pack, length};
    else
        os64_dom_pack_free(pack);
}

/* The link as yonder's carries it: a lane `(count << 1) | role`, a POST's
 * pack kept, and every lane's record queued in order behind it. */
static os64_dom_link_answer_t worker_host_link(void *opaque, os64_dom_link_t worker, const os64_dom_link_ask_t *ask)
{
    WorkerHost *h = opaque;
    if (h->answer != OS64_DOM_LINK_OK) return h->answer;
    switch (ask->verb) {
    case OS64_DOM_LINK_LANE:
        *ask->new_lane = (++h->lanes << 1) | h->role;
        return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_PORT_CLOSE:
        worker_host_record(h, ask->verb, worker, ask->lane, NULL, 0);
        return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_PORT_POST:
        worker_host_record(h, ask->verb, worker, ask->lane, ask->pack, ask->pack_length);
        break;
    case OS64_DOM_LINK_POST:
        if (h->posts < 16) {
            h->pack[h->posts] = ask->pack;
            h->length[h->posts] = ask->pack_length;
        } else {
            os64_dom_pack_free(ask->pack);
        }
        h->posts++;
        break;
    default:
        return OS64_DOM_LINK_CLOSED;
    }
    for (size_t i = 0; i < ask->follow_count; i++)
        worker_host_record(h, OS64_DOM_LINK_PORT_POST, worker, ask->follow[i].lane, ask->follow[i].pack,
                           ask->follow[i].pack_length);
    return OS64_DOM_LINK_OK;
}

static void worker_host_terminate(void *opaque, os64_dom_link_t worker)
{
    WorkerHost *h = opaque;
    h->terminates++;
    h->terminated = worker;
}

static void worker_host_owner_gone(void *opaque, os64_dom_link_t worker)
{
    WorkerHost *h = opaque;
    h->gones++;
    h->gone = worker;
}

static void worker_host_report(void *opaque, os64_dom_link_t worker, const os64_dom_worker_report_t *report)
{
    WorkerHost *h = opaque;
    (void)worker;
    h->reports++;
    size_t at = strlen(h->said);
    snprintf(h->said + at, sizeof(h->said) - at, "%s;", report->message);
    snprintf(h->message, sizeof(h->message), "%s", report->message);
    snprintf(h->filename, sizeof(h->filename), "%s", report->filename);
    h->line = report->line;
    h->column = report->column;
}

/* fixture_free's steps for a window freed while a worker's fixture still
 * lives: the native counts are the worker's teardown's to check, after
 * both are gone. */
static void worker_window_free(DomFixture *f)
{
    memory_balanced(f->binding, "worker link: the window before drain");
    os64_dom_drain(f->binding);
    check(os64_dom_registry_count(f->binding) == 0, "worker link: the window's drain releases its values");
    os64_js_destroy(f->runtime);
    os64_dom_free(f->binding);
    os64_page_state_free(f->state);
    os64_html_document_free(f->document);
    memset(f, 0, sizeof(*f));
}

static void worker_host_free(WorkerHost *h)
{
    for (int i = 0; i < h->posts && i < 16; i++) os64_dom_pack_free(h->pack[i]);
    h->posts = 0;
    for (int i = 0; i < h->recs; i++) os64_dom_pack_free(h->rec[i].pack);
    h->recs = 0;
}

/* The lane records `from` holds carried to the binding at the other end, in
 * order, as yonder's loop carries them: each PORT_POST to
 * os64_dom_port_message with the sender's role, each PORT_CLOSE to
 * os64_dom_port_closed. Each answer is written to `answers` as one letter
 * (D delivered, E error, R relayed, X dropped, N no lane, B broken, F
 * refused; C closed, c a close for no lane); the records are freed. */
static void worker_host_carry(WorkerHost *from, os64_dom_t *to, char *answers, size_t cap)
{
    static const char letters[] = {[OS64_DOM_PORT_DELIVERED] = 'D', [OS64_DOM_PORT_ERROR] = 'E',
                                   [OS64_DOM_PORT_RELAYED] = 'R', [OS64_DOM_PORT_DROPPED] = 'X',
                                   [OS64_DOM_PORT_NO_LANE] = 'N', [OS64_DOM_PORT_BROKEN] = 'B',
                                   [OS64_DOM_PORT_REFUSED] = 'F'};
    size_t at = 0;
    for (int i = 0; i < from->recs; i++) {
        HostRecord *r = &from->rec[i];
        char letter;
        if (r->verb == OS64_DOM_LINK_PORT_CLOSE) {
            letter = os64_dom_port_closed(to, r->link, r->lane) ? 'C' : 'c';
        } else {
            os64_js_outcome_t out;
            letter = letters[os64_dom_port_message(to, r->link, r->lane, from->role, r->pack, r->length, NULL, &out)];
        }
        if (at + 1 < cap) answers[at++] = letter;
        os64_dom_pack_free(r->pack);
    }
    if (cap != 0) answers[at] = '\0';
    from->recs = 0;
}

#define WORKER_THROWS "function throws(f,k){try{f()}catch(e){return typeof k==='string'?e.name===k:e instanceof k}return false}"

static void dom_worker_link_cases(void)
{
    WorkerHost page = {0}, inner = {0};
    os64_js_outcome_t out;
    os64_dom_arrival_refusal_t refusal;
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.url = "https://page.test/dir/page.html";
    options.now_ms = p2b_now_ms;
    options.now_us = p2b_now_us;
    options.entropy = blob_entropy;
    DomFixture w = fixture_base(0, 0, 0);
    if (w.runtime != NULL && w.state != NULL) w.binding = os64_dom_create(w.runtime, w.document, w.state, &options, &out);
    check(w.binding != NULL, "worker link: the window's binding is made");
    if (w.binding == NULL) {
        fixture_free(&w);
        return;
    }
    const os64_dom_workers_t page_provider = {.opaque = &page, .start = worker_host_start, .link = worker_host_link,
                                              .terminate = worker_host_terminate,
                                              .owner_gone = worker_host_owner_gone, .report = worker_host_report};
    os64_dom_set_workers(w.binding, &page_provider);

    dom_script(&w, WORKER_ASSERT WORKER_THROWS
        "assert(typeof Worker==='function'&&Worker.length===1&&Object.getPrototypeOf(Worker)===EventTarget);"
        "var P=Worker.prototype;assert(Object.getPrototypeOf(P)===EventTarget.prototype);"
        "assert(['postMessage','terminate','onmessage','onerror'].every(function(k){return P.hasOwnProperty(k)}));"
        "assert(!('onmessageerror' in P),'Chrome\\'s Worker has no onmessageerror');"
        "assert(throws(function(){Worker('w.js')},TypeError),'new is needed');"
        "assert(throws(function(){new Worker()},TypeError),'a URL is needed');"
        "assert(throws(function(){new Worker('https://other.test/w.js')},'SecurityError'));"
        "assert(throws(function(){new Worker('http://[')},'SyntaxError'));"
        "assert(throws(function(){new Worker('w.js',{type:'module'})},'NotSupportedError'));"
        "assert(throws(function(){new Worker('w.js',{type:'x'})},TypeError));"
        "assert(throws(function(){new Worker('w.js',{credentials:'x'})},TypeError));"
        "assert(throws(function(){new Worker('w.js',5)},TypeError));",
        "worker link: the constructor's errors");
    check(page.starts == 0, "worker link: a constructor that throws starts nothing");

    dom_script(&w, WORKER_ASSERT WORKER_THROWS
        "globalThis.got=[];globalThis.errs=[];"
        "globalThis.w=new Worker('w.js',{name:'n\\u00e9',credentials:'include'});"
        "assert(w instanceof Worker&&w instanceof EventTarget);"
        "w.onmessage=function(e){got.push(e.data,e.origin,e.source,e.ports.length,e instanceof MessageEvent)};"
        "w.addEventListener('error',function(e){errs.push(e.constructor.name+':'+e.message+':'+e.filename+':'+"
        "e.lineno+':'+e.colno+':'+e.error+':'+e.cancelable)});"
        "w.postMessage({a:[1,2]});w.postMessage(1,[]);w.postMessage(2,{transfer:[]});"
        "assert(throws(function(){w.postMessage()},TypeError));"
        "assert(throws(function(){w.postMessage(1,5)},TypeError));"
        "assert(throws(function(){w.postMessage(function(){})},'DataCloneError'));"
        "var b=new ArrayBuffer(8);w.postMessage(b,[b]);assert(b.byteLength===0,'a buffer taken is detached');",
        "worker link: start and post");
    os64_dom_link_t first = page.given;
    check(page.starts == 1 && first != OS64_DOM_NO_LINK && !strcmp(page.url, "https://page.test/dir/w.js") &&
          page.name_length == 3 && !memcmp(page.name, "n\xc3\xa9", 3) &&
          page.credentials == OS64_DOM_CREDENTIALS_INCLUDE,
          "worker link: start is given the URL resolved, the name and the credentials");
    check(page.posts == 4, "worker link: each post the page made reached the host, and no refused one");
    page.answer = OS64_DOM_LINK_CLOSED;
    dom_script(&w, WORKER_ASSERT "var c=new ArrayBuffer(8);w.postMessage(c,[c]);assert(c.byteLength===8);",
               "worker link: a post the host does not take detaches nothing");
    page.answer = OS64_DOM_LINK_FULL;
    dom_script(&w, WORKER_ASSERT WORKER_THROWS "assert(throws(function(){w.postMessage(1)},'QuotaExceededError'));",
               "worker link: a full link refuses");
    page.answer = OS64_DOM_LINK_OK;
    check(page.posts == 4, "worker link: neither reached the host");

    /* The worker's side. */
    os64_js_config_t config = fixture_config();
    DomFixture k = {.runtime = create_fixture(&config)};
    os64_dom_options_t inner_options = worker_options_for_test();
    inner_options.url = "https://page.test/dir/w.js";
    os64_dom_worker_settings_t settings = {&inner_options, "n\xc3\xa9", 3, first, true};
    k.binding = os64_dom_create_worker(k.runtime, &settings, &out);
    check(k.binding != NULL, "worker link: the worker's binding is made");
    if (k.binding == NULL) {
        worker_host_free(&page);
        worker_window_free(&w);
        worker_fixture_free(&k);
        return;
    }
    const os64_dom_workers_t inner_provider = {.opaque = &inner, .link = worker_host_link,
                                               .report = worker_host_report};
    os64_dom_set_workers(k.binding, &inner_provider);
    dom_script(&k, WORKER_ASSERT WORKER_THROWS
        "assert(name==='n\\u00e9');"
        "assert(throws(function(){new Worker('w.js')},'NotSupportedError'),'no nested worker');"
        "globalThis.heard=[];"
        "onmessage=function(e){heard.push(e.data);"
        "postMessage({echo:e.data,origin:e.origin,source:e.source,ports:e.ports.length})};"
        "addEventListener('messageerror',function(e){heard.push('me:'+e.data)});",
        "worker link: the worker listens");
    check(os64_dom_worker_message(k.binding, first, page.pack[0], page.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE && !refusal.unread, "worker link: the page's message fires at the worker's global");
    check(os64_dom_worker_message(k.binding, first + 16, page.pack[0], page.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_UNHEARD, "worker link: a worker hears its own link alone");
    static const uint8_t junk[3] = {1, 2, 3};
    check(os64_dom_worker_message(k.binding, first, junk, sizeof(junk), &refusal, &out) == OS64_DOM_ARRIVAL_ERROR &&
          refusal.rule != 0, "worker link: bytes that are no pack are a messageerror");
    check(os64_dom_worker_message(k.binding, first, page.pack[3], page.length[3], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE, "worker link: a transferred buffer arrives");
    dom_script(&k, WORKER_ASSERT
        "assert(heard.length===3&&heard[0].a[1]===2&&heard[1]==='me:null',heard.join());"
        "assert(heard[2] instanceof ArrayBuffer&&heard[2].byteLength===8);",
        "worker link: what the worker heard");
    check(inner.posts == 2, "worker link: the worker's answers reached its host");

    check(os64_dom_worker_message(w.binding, first, inner.pack[0], inner.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE, "worker link: the worker's message fires at the Worker object");
    dom_script(&w, WORKER_ASSERT
        "assert(got.length===5&&got[0].echo.a[1]===2&&got[0].origin===''&&got[0].source===null&&got[0].ports===0);"
        "assert(got[1]===''&&got[2]===null&&got[3]===0&&got[4]===true,'origin \"\", no source, no ports');",
        "worker link: what the page heard");

    /* An error the worker's global did not cancel goes to its host; one it
     * cancelled does not. */
    dom_script(&k, "reportError(new Error('boom'));", "worker link: an error in the worker");
    check(inner.reports == 1 && !strcmp(inner.message, "Uncaught Error: boom") &&
          !strcmp(inner.filename, "https://page.test/dir/w.js"),
          "worker link: an error nothing cancelled is reported to the owner");
    dom_script(&k, "onerror=function(){return true};reportError(new Error('quiet'));onerror=null;"
                   "addEventListener('error',function(e){e.preventDefault()},{once:true});reportError(new Error('q2'));",
               "worker link: errors the worker cancels");
    check(inner.reports == 1, "worker link: a cancelled error stays in the worker");
    dom_script(&k, WORKER_ASSERT
        "onerror=function(m,f,l,c,e){globalThis.five=[m,f,l,c,e&&e.message]};reportError(new Error('loud'));"
        "onerror=null;assert(five[0]==='Uncaught Error: loud'&&five[1]==='https://page.test/dir/w.js'&&five[4]==='loud');",
        "worker link: the worker's onerror has its five arguments");
    check(inner.reports == 2 && !strcmp(inner.message, "Uncaught Error: loud"),
          "worker link: an onerror that returns nothing does not cancel");
    /* An onerror that throws: its error is dispatched at no global and goes
     * on to the Worker after the one it was handling (the kit's capture of
     * Chrome). */
    inner.said[0] = '\0';
    dom_script(&k, "onerror=function(){throw new Error('in handler')};reportError(new Error('outer'));onerror=null;",
               "worker link: an onerror that throws");
    check(inner.reports == 4 && !strcmp(inner.said, "Uncaught Error: outer;Uncaught Error: in handler;"),
          "worker link: an error onerror throws reaches the owner after the one it handled");

    dom_script(&w, "globalThis.winerr=[];onerror=function(m,f,l,c,e){winerr.push(m+'|'+f+'|'+l+'|'+c+'|'+e)};",
               "worker link: the page listens for errors");
    const os64_dom_worker_report_t report = {"Uncaught Error: boom", "https://page.test/dir/w.js", 3, 7};
    bool unhandled = false;
    check(os64_dom_worker_error(w.binding, first, &report, &unhandled, &out) == OS64_JS_OK && unhandled,
          "worker link: the error door, and nobody cancelled it");
    dom_script(&w, WORKER_ASSERT
        "assert(errs[0]==='ErrorEvent:Uncaught Error: boom:https://page.test/dir/w.js:3:7:null:true',errs[0]);"
        "assert(winerr[0]==='Uncaught Error: boom|https://page.test/dir/w.js|3|7|null',winerr[0]);",
        "worker link: an ErrorEvent at the Worker, then at the page's global");
    dom_script(&w, "onerror=function(){winerr.push('cancel');return true};", "worker link: the page's global cancels");
    check(os64_dom_worker_error(w.binding, first, &report, &unhandled, &out) == OS64_JS_OK && !unhandled,
          "worker link: cancelled at the page's global, handled");
    dom_script(&w, "onerror=function(m,f,l,c,e){winerr.push(m+'|'+f+'|'+l+'|'+c+'|'+e)};winerr.length=1;"
                   "w.onerror=function(e){e.preventDefault()};", "worker link: the page cancels");
    check(os64_dom_worker_error(w.binding, first, &report, &unhandled, &out) == OS64_JS_OK && !unhandled,
          "worker link: the error door again, handled");
    dom_script(&w, WORKER_ASSERT "assert(errs.length===3&&winerr.length===1,errs.length+' '+winerr.length);",
               "worker link: cancelled at the Worker, the page's global hears nothing");

    /* An end: a failure fires a plain error, and nothing is heard after. */
    dom_script(&w, "globalThis.w2=new Worker('data:text/javascript,1');"
                   "w2.onerror=function(e){errs.push('w2:'+e.constructor.name+':'+e.cancelable)};"
                   "w2.onmessage=function(){got.push('late')};", "worker link: a data: worker");
    os64_dom_link_t second = page.given;
    check(page.starts == 2 && second != first && !strncmp(page.url, "data:", 5), "worker link: a data: URL starts");
    check(os64_dom_worker_ended(w.binding, second, true, &out) == OS64_JS_OK, "worker link: the end door");
    check(os64_dom_worker_message(w.binding, second, inner.pack[0], inner.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_UNHEARD, "worker link: nothing reaches an ended worker's object");
    dom_script(&w, WORKER_ASSERT "assert(errs[3]==='w2:Event:true'&&got.length===5,errs.join());",
               "worker link: a failed end is a plain cancelable error");

    /* A worker the host cannot start: its object hears error from a task. */
    page.refuse = true;
    dom_script(&w, "globalThis.w3=new Worker('w.js');w3.onerror=function(e){errs.push('w3:'+e.type)};",
               "worker link: a worker the host refuses");
    page.refuse = false;
    for (int i = 0; i < 8 && os64_dom_message_fire(w.binding, &out); i++) {}
    dom_script(&w, WORKER_ASSERT "assert(errs[4]==='w3:error',errs.join());",
               "worker link: the refused worker's object hears error");
    /* ...unless terminate() came before that task (Chrome, capture10). */
    int told = page.terminates;
    page.refuse = true;
    dom_script(&w, "globalThis.w4=new Worker('w.js');w4.onerror=function(e){errs.push('w4:'+e.type)};w4.terminate();",
               "worker link: a refused worker, terminated at once");
    page.refuse = false;
    for (int i = 0; i < 8 && os64_dom_message_fire(w.binding, &out); i++) {}
    check(page.terminates == told, "worker link: a worker never started tells the host nothing at terminate");
    dom_script(&w, WORKER_ASSERT "assert(errs.length===5,errs.join());",
               "worker link: a refused worker terminated first hears no error");

    /* terminate(): told once, then nothing heard, posted or fired. */
    int posts = page.posts;
    dom_script(&w, "w.terminate();w.terminate();w.postMessage('after');", "worker link: terminate");
    check(page.terminates == 1 && page.terminated == first && page.posts == posts,
          "worker link: terminate is told once, and a post after it goes nowhere");
    check(os64_dom_worker_message(w.binding, first, inner.pack[0], inner.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_UNHEARD, "worker link: a terminated worker's message is dropped");
    check(os64_dom_worker_error(w.binding, first, &report, &unhandled, &out) == OS64_JS_OK && !unhandled &&
          os64_dom_worker_ended(w.binding, first, true, &out) == OS64_JS_OK,
          "worker link: its error, dropped and so not unhandled, and its end");
    dom_script(&w, WORKER_ASSERT "assert(errs.length===5&&winerr.length===1&&got.length===5);",
               "worker link: a terminated worker's object hears nothing");

    /* A Worker nothing references is held while its worker lives. */
    dom_script(&w, "(function(){var x=new Worker('w.js');x.onmessage=function(e){globalThis.kept=e.data}})();",
               "worker link: a worker dropped at once");
    os64_dom_link_t dropped = page.given;
    os64_js_outcome_t gc;
    JS_RunGC(JS_GetRuntime(os64_js_context(w.runtime, OS64_JS_ABI_ID, &gc)));
    check(os64_dom_worker_message(w.binding, dropped, inner.pack[0], inner.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE, "worker link: a dropped Worker is held while its worker lives");
    dom_script(&w, WORKER_ASSERT "assert(kept.echo.a[1]===2);", "worker link: and hears its message");

    /* close(): the worker hears nothing after. */
    dom_script(&k, "close();", "worker link: the worker closes");
    check(os64_dom_worker_closed(k.binding) &&
          os64_dom_worker_message(k.binding, first, page.pack[0], page.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_UNHEARD, "worker link: a closed worker hears nothing");

    /* The window's drain: the host is told of each worker it still held,
     * and of none whose end it took. */
    check(page.gones == 0, "worker link: no owner gone before the drain");
    worker_host_free(&page);
    worker_host_free(&inner);
    worker_window_free(&w);
    check(page.gones == 1 && page.gone == dropped, "worker link: the drain tells the host its live worker's owner is gone");
    worker_fixture_free(&k);
}

static void lane_count(void *opaque, uint32_t lane)
{
    uint32_t *last = opaque;
    *last = lane;
}

/* A PORT CROSSES A WORKER'S LINK (WORKERS.md § W3, as built), as the kit's
 * workers/capture15 has Chrome do it: a port each way, the messages that
 * waited behind one, a close told by the worker's settle, a pack nobody
 * unpacked closed back, a relay from one worker's lane to another's, the
 * bound, and terminate() ending the owner's lanes without a word. */
static void dom_worker_port_cases(void)
{
    WorkerHost page = {.role = 0}, inner = {.role = 1};
    os64_js_outcome_t out;
    os64_dom_arrival_refusal_t refusal;
    char said[96];
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.url = "https://page.test/dir/page.html";
    options.now_ms = p2b_now_ms;
    options.now_us = p2b_now_us;
    options.entropy = blob_entropy;
    DomFixture w = fixture_base(0, 0, 0);
    if (w.runtime != NULL && w.state != NULL) w.binding = os64_dom_create(w.runtime, w.document, w.state, &options, &out);
    check(w.binding != NULL, "worker port: the window's binding is made");
    if (w.binding == NULL) {
        fixture_free(&w);
        return;
    }
    const os64_dom_workers_t page_provider = {.opaque = &page, .start = worker_host_start, .link = worker_host_link,
                                              .terminate = worker_host_terminate,
                                              .owner_gone = worker_host_owner_gone, .report = worker_host_report};
    os64_dom_set_workers(w.binding, &page_provider);
    dom_script(&w, "globalThis.got=[];globalThis.w=new Worker('w.js');"
                   "w.onmessage=function(e){got.push(e.data);if(e.ports.length)globalThis.taken=e.ports[0]};",
               "worker port: a worker");
    os64_dom_link_t first = page.given;

    os64_js_config_t config = fixture_config();
    DomFixture k = {.runtime = create_fixture(&config)};
    os64_dom_options_t inner_options = worker_options_for_test();
    inner_options.url = "https://page.test/dir/w.js";
    os64_dom_worker_settings_t settings = {&inner_options, NULL, 0, first, true};
    k.binding = os64_dom_create_worker(k.runtime, &settings, &out);
    check(k.binding != NULL, "worker port: the worker's binding is made");
    if (k.binding == NULL) {
        worker_host_free(&page);
        worker_window_free(&w);
        worker_fixture_free(&k);
        return;
    }
    const os64_dom_workers_t inner_provider = {.opaque = &inner, .link = worker_host_link,
                                               .report = worker_host_report};
    os64_dom_set_workers(k.binding, &inner_provider);
    dom_script(&k, "globalThis.heard=[];"
                   "onmessage=function(e){var d=e.data,p=e.ports[0];"
                   "heard.push(d+':'+e.ports.length+':'+Object.isFrozen(e.ports)+':'+(p instanceof MessagePort));"
                   "if(d==='port')p.onmessage=function(m){heard.push(m.data+'|'+m.origin+'|'+(m.source===null)+'|'+"
                   "(m.target===p));p.postMessage('pong:'+m.data)};"
                   "if(d==='waiting')p.onmessage=function(m){heard.push('w:'+m.data)};"
                   "if(d==='give'){var c=new MessageChannel();globalThis.kept=c.port1;"
                   "c.port1.onmessage=function(m){postMessage('gave:'+m.data)};postMessage('take',[c.port2])}"
                   "if(d==='shut')p.close();};",
               "worker port: the worker listens");

    /* A port to the worker: one lane, the owner's (low bit 0). */
    dom_script(&w, "globalThis.mc=new MessageChannel();globalThis.back=[];"
                   "mc.port1.onmessage=function(e){back.push(e.data+'|'+e.origin+'|'+(e.source===null)+'|'+e.ports.length)};"
                   "w.postMessage('port',[mc.port2]);",
               "worker port: the page sends a port");
    check(page.posts == 1 && page.lanes == 1 && page.recs == 0, "worker port: one POST, one lane asked");
    uint32_t lane = 0;
    check(os64_dom_pack_lanes(page.pack[0], page.length[0], 0, lane_count, &lane) == OS64_DOM_PACK_LANES_OK &&
          lane == 2, "worker port: the pack names the owner's lane");
    check(os64_dom_lanes_live(w.binding, first) == 1, "worker port: the page holds the lane");
    check(os64_dom_worker_message(k.binding, first, page.pack[0], page.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE && !refusal.unread, "worker port: the worker hears it");
    check(os64_dom_lanes_live(k.binding, first) == 1, "worker port: the worker holds the lane");
    dom_script(&w, "mc.port1.postMessage('ping');", "worker port: the page posts on its port");
    worker_host_carry(&page, k.binding, said, sizeof(said));
    check(!strcmp(said, "D"), "worker port: the page's port message reaches the worker's port");
    for (int i = 0; i < 4 && os64_dom_message_fire(k.binding, &out); i++) {}
    worker_host_carry(&inner, w.binding, said, sizeof(said));
    check(!strcmp(said, "D"), "worker port: the worker's answer comes back on the lane");
    for (int i = 0; i < 4 && os64_dom_message_fire(w.binding, &out); i++) {}
    dom_script(&k, WORKER_ASSERT "assert(heard.join()==='port:1:true:true,ping||true|true',heard.join());",
               "worker port: the worker's events (capture15)");
    dom_script(&w, WORKER_ASSERT "assert(back.join()==='pong:ping||true|0',back.join());",
               "worker port: the page's event (capture15)");

    /* Messages that waited behind a port go with it, in order. */
    dom_script(&w, "var c=new MessageChannel();c.port1.postMessage('w1');c.port1.postMessage('w2');"
                   "w.postMessage('waiting',[c.port2]);",
               "worker port: a port with messages waiting");
    check(page.posts == 2 && page.recs == 2 && page.rec[0].lane == 4 && page.rec[1].lane == 4,
          "worker port: the waiting messages follow the POST on its lane");
    check(os64_dom_worker_message(k.binding, first, page.pack[1], page.length[1], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE, "worker port: the worker hears the port");
    worker_host_carry(&page, k.binding, said, sizeof(said));
    check(!strcmp(said, "DD"), "worker port: both waiting messages reach it");
    for (int i = 0; i < 4 && os64_dom_message_fire(k.binding, &out); i++) {}
    dom_script(&k, WORKER_ASSERT "assert(heard.slice(2).join()==='waiting:1:true:true,w:w1,w:w2',heard.join());",
               "worker port: in order (capture15)");

    /* A port from the worker: the worker's lane (low bit 1). */
    dom_script(&k, "onmessage({data:'give',ports:[]});", "worker port: the worker gives a port");
    check(inner.posts == 1 && inner.lanes == 1, "worker port: the worker asked its own lane");
    check(os64_dom_pack_lanes(inner.pack[0], inner.length[0], 1, lane_count, &lane) == OS64_DOM_PACK_LANES_OK &&
          lane == 3, "worker port: the pack names the worker's lane");
    check(os64_dom_worker_message(w.binding, first, inner.pack[0], inner.length[0], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE, "worker port: the page hears the port");
    dom_script(&w, "taken.postMessage('reply');", "worker port: the page answers on it");
    worker_host_carry(&page, k.binding, said, sizeof(said));
    check(!strcmp(said, "D"), "worker port: the page's answer reaches the worker's end");
    for (int i = 0; i < 4 && os64_dom_message_fire(k.binding, &out); i++) {}
    check(inner.posts == 2, "worker port: the worker's end heard it and said so");
    check(os64_dom_worker_message(w.binding, first, inner.pack[1], inner.length[1], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE, "worker port: the page hears that");
    dom_script(&w, WORKER_ASSERT "assert(got.join()==='take,gave:reply',got.join());",
               "worker port: what the page heard on the Worker");

    /* close() in the worker owes the lane's close; its settle tells it. */
    dom_script(&k, "kept.close();", "worker port: the worker closes its end");
    check(os64_dom_lanes_owed(k.binding) == 1, "worker port: the close is owed");
    os64_dom_lanes_settle(k.binding);
    check(os64_dom_lanes_owed(k.binding) == 0 && inner.recs == 1 && inner.rec[0].verb == OS64_DOM_LINK_PORT_CLOSE &&
          inner.rec[0].lane == 3, "worker port: the worker's settle tells PORT_CLOSE");
    size_t live = os64_dom_lanes_live(w.binding, first);
    worker_host_carry(&inner, w.binding, said, sizeof(said));
    check(!strcmp(said, "C") && os64_dom_lanes_live(w.binding, first) == live - 1,
          "worker port: the page's lane ends at the close");

    /* A pack nobody unpacked: its lanes are the host's to close back. */
    dom_script(&w, "var u=new MessageChannel();globalThis.unheard=u.port1;w.postMessage('lost',[u.port2]);",
               "worker port: a port the worker will not hear");
    check(os64_dom_worker_message(k.binding, first + 16, page.pack[2], page.length[2], &refusal, &out) ==
          OS64_DOM_ARRIVAL_UNHEARD && refusal.unread, "worker port: unheard, and unread");
    check(os64_dom_pack_lanes(page.pack[2], page.length[2], 0, lane_count, &lane) == OS64_DOM_PACK_LANES_OK &&
          os64_dom_port_closed(w.binding, first, lane), "worker port: its lane closed back at the page");

    /* A relay: the port the worker gave, sent on to a second worker. The
     * page's far ports pair the two lanes, so the second worker's message
     * goes on, unread, down the first's lane. */
    dom_script(&k, "onmessage({data:'give',ports:[]});", "worker port: the worker gives another port");
    check(os64_dom_worker_message(w.binding, first, inner.pack[2], inner.length[2], &refusal, &out) ==
          OS64_DOM_ARRIVAL_MESSAGE, "worker port: the page hears it");
    dom_script(&w, "globalThis.w2=new Worker('w2.js');w2.postMessage('on',[taken]);", "worker port: sent on");
    os64_dom_link_t second = page.given;
    uint32_t relayed = 0;
    check(os64_dom_pack_lanes(page.pack[3], page.length[3], 0, lane_count, &relayed) == OS64_DOM_PACK_LANES_OK &&
          relayed != 0, "worker port: a lane of the second worker's link");
    int before = page.recs;
    check(os64_dom_port_message(w.binding, second, relayed, 1, inner.pack[1], inner.length[1], NULL, &out) ==
          OS64_DOM_PORT_RELAYED && page.recs == before + 1 && page.rec[before].link == first &&
          page.rec[before].lane == 5, "worker port: relayed down the first worker's lane");
    worker_host_carry(&page, k.binding, said, sizeof(said));

    /* The bound: 64 lanes a link in one runtime. */
    dom_script(&w, WORKER_ASSERT WORKER_THROWS
        "var n=0;for(;;){var c=new MessageChannel();try{w.postMessage(0,[c.port2])}catch(e){globalThis.over=e;break}n++}"
        "assert(over.name==='DataCloneError'&&/worker/.test(over.message),over);"
        "globalThis.reached=n;",
        "worker port: the bound");
    check(os64_dom_lanes_live(w.binding, first) == OS64_DOM_LANES_MAX, "worker port: 64 lanes and no more");

    /* terminate(): the owner's lanes end without a word, and a post on a
     * port paired across them throws nothing and goes nowhere. */
    dom_script(&w, "w.terminate();mc.port1.postMessage('after');", "worker port: terminate with ports live");
    check(os64_dom_lanes_live(w.binding, first) == 0 && page.recs == 0 && page.terminates == 1,
          "worker port: terminate ends the lanes, and nothing is said on them");
    /* The second worker's lane was paired through the page with one of
     * the first's: the pair broken, its close is owed and told. */
    check(os64_dom_lanes_live(w.binding, second) == 0 && os64_dom_lanes_owed(w.binding) == 1,
          "worker port: the relayed lane's partner is gone, so its close is owed");
    os64_dom_lanes_settle(w.binding);
    check(page.recs == 1 && page.rec[0].verb == OS64_DOM_LINK_PORT_CLOSE && page.rec[0].link == second &&
          page.rec[0].lane == relayed && os64_dom_lanes_owed(w.binding) == 0,
          "worker port: the page's settle tells the second worker PORT_CLOSE");

    /* A departing owner's drain ends its workers' lanes itself, so a lane
     * whose far port is another document's (a frame's Worker given the top
     * document's port) does not outlive the departure. Called alone here,
     * where the ports' own far end is not. */
    dom_script(&w, "globalThis.w3=new Worker('w3.js');var c3=new MessageChannel();globalThis.kept3=c3.port1;"
                   "w3.postMessage('on',[c3.port2]);",
               "worker port: a third worker holds a lane");
    os64_dom_link_t third = page.given;
    check(os64_dom_lanes_live(w.binding, third) == 1, "worker port: the page holds the third worker's lane");
    int gones = page.gones;
    d_workers_drain(w.binding);
    check(page.gones > gones, "worker port: the drain tells the host its workers' owner is gone");
    check(os64_dom_lanes_live(w.binding, third) == 0, "worker port: the owner's drain ends its worker's lanes");

    worker_host_free(&page);
    worker_host_free(&inner);
    worker_window_free(&w);
    worker_fixture_free(&k);
}

/* UNDER THE CHROME AGENT a worker's global is given what Chrome's is (the
 * kit's capture): NavigatorUAData, WorkerNavigator's deviceMemory and
 * userAgentData on a secure page, the native form and V8's words; no
 * chrome, no doNotTrack, no PDF viewer. Another agent takes them away,
 * and a `chrome` of the page's own stays. */
static void dom_worker_chrome_cases(void)
{
    os64_js_outcome_t out;
    os64_js_config_t config = fixture_config();
    DomFixture k = {.runtime = create_fixture(&config)};
    os64_dom_options_t options = worker_options_for_test();
    options.memory = (uint64_t)16 << 30;
    os64_dom_worker_settings_t settings = {&options, NULL, 0, OS64_DOM_NO_LINK, true};
    k.binding = os64_dom_create_worker(k.runtime, &settings, &out);
    check(k.binding != NULL, "worker chrome: the worker's binding is made");
    if (k.binding == NULL) {
        worker_fixture_free(&k);
        return;
    }
    dom_script(&k, WORKER_ASSERT
        "assert(typeof NavigatorUAData==='undefined'&&!('userAgentData' in navigator)&&!('deviceMemory' in navigator));"
        "globalThis.chrome='mine';",
        "worker chrome: nothing of Chrome's under yonder's own agent");
    /* A worker's realm has its own joins in progress (libjs patch 0067):
     * the frames-f3 kit's chrome_f318_ret.txt, a cyclic join in a worker. */
    dom_script(&k, WORKER_ASSERT
        "var a=[1,2];a.push(a);var n=[1,[2,[3]]];n[1][1].push(n);var t=new Uint8Array([7,8]);"
        "var o={toLocaleString:function(){return 'L'+t.toLocaleString()}};"
        "var said=[a.join(),String(a),n.join(),[o,a].toLocaleString()].join('|');"
        "assert(said==='1,2,|1,2,|1,2,3,|L7,8,1,2,',said);",
        "worker chrome: a cyclic join in a worker answers as Chrome's");
    chrome_agent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
                   "Chrome/158.0.0.0 Safari/537.36";
    os64_dom_set_user_agent(k.binding, chrome_agent_of, NULL);
    dom_script(&k, WORKER_ASSERT
        "var W=WorkerNavigator.prototype;"
        "assert(typeof NavigatorUAData==='function'&&navigator.userAgentData instanceof NavigatorUAData);"
        "assert(W.hasOwnProperty('userAgentData')&&W.hasOwnProperty('deviceMemory')&&navigator.deviceMemory===16);"
        "assert(navigator.userAgentData.platform==='Windows'&&navigator.userAgentData.mobile===false);"
        "assert(navigator.userAgentData.brands.length>0);"
        "assert(!('doNotTrack' in navigator),'no doNotTrack in a worker');"
        "assert(chrome==='mine','no chrome object, and the page\\'s own stays');"
        "assert(typeof Plugin==='undefined'&&typeof MimeType==='undefined'&&typeof PluginArray==='undefined');"
        "assert(typeof Navigator==='undefined','a worker has WorkerNavigator alone');"
        "assert(String(Math.max)==='function max() { [native code] }',String(Math.max));"
        "var e;try{Object.getOwnPropertyDescriptor(W,'deviceMemory').get.call({})}catch(x){e=x}"
        "assert(e&&e.message==='Illegal invocation',e&&e.message);",
        "worker chrome: Chrome's worker members");
    dom_script(&k, WORKER_ASSERT
        "globalThis.pending=navigator.userAgentData.getHighEntropyValues(['platformVersion']);"
        "pending.then(function(v){globalThis.hev=v.platformVersion});",
        "worker chrome: getHighEntropyValues");
    for (int i = 0; i < 4 && os64_dom_timer_fire(k.binding, os64_dom_timer_next(k.binding), &out); i++) {}
    dom_script(&k, WORKER_ASSERT "assert(hev==='10.0.0',String(hev));", "worker chrome: its values arrive");
    chrome_agent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:158.0) Gecko/20100101 Firefox/158.0";
    os64_dom_set_user_agent(k.binding, chrome_agent_of, NULL);
    dom_script(&k, WORKER_ASSERT
        "assert(typeof NavigatorUAData==='undefined'&&!('userAgentData' in navigator)&&!('deviceMemory' in navigator));"
        "assert(chrome==='mine','another agent leaves the page\\'s chrome');"
        "assert(String(Math.max)!=='function max() { [native code] }');",
        "worker chrome: another agent takes them away");
    worker_fixture_free(&k);
    chrome_agent = NULL;
}

/* A WORKER'S SECURE CONTEXT IS ITS OWNER'S (WORKERS.md § Secure contexts):
 * the settings' answer, at every address a script can come from, one that
 * says the opposite included, with the members a secure context alone has
 * there or not there by it. */
static void dom_worker_secure_cases(void)
{
    static const char *const kAddresses[] = {"https://page.test/worker.js", "http://page.test/worker.js",
        "blob:https://page.test/0b", "blob:http://page.test/0b", "data:text/javascript,0"};
    os64_js_outcome_t out;
    os64_js_config_t config = fixture_config();
    chrome_agent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
                   "Chrome/158.0.0.0 Safari/537.36";
    for (size_t i = 0; i < sizeof(kAddresses) / sizeof(kAddresses[0]); i++)
        for (int secure = 0; secure < 2; secure++) {
            DomFixture k = {.runtime = create_fixture(&config)};
            os64_dom_options_t options = worker_options_for_test();
            options.url = kAddresses[i];
            options.memory = (uint64_t)16 << 30;
            os64_dom_worker_settings_t settings = {&options, NULL, 0, OS64_DOM_NO_LINK, secure != 0};
            k.binding = os64_dom_create_worker(k.runtime, &settings, &out);
            check(k.binding != NULL, "worker secure: the worker's binding is made");
            if (k.binding != NULL) {
                check(os64_dom_secure_context(k.binding) == (secure != 0),
                      "worker secure: the host reads the owner's answer back");
                os64_dom_set_user_agent(k.binding, chrome_agent_of, NULL);
                dom_script(&k, secure
                    ? WORKER_ASSERT "assert(isSecureContext===true&&typeof crypto.subtle==='object'&&"
                      "typeof crypto.randomUUID==='function'&&typeof CryptoKey==='function'&&"
                      "typeof SubtleCrypto==='function'&&navigator.deviceMemory===16&&"
                      "typeof navigator.userAgentData==='object');"
                    : WORKER_ASSERT "assert(isSecureContext===false&&!('subtle' in crypto)&&!('randomUUID' in crypto)&&"
                      "typeof CryptoKey==='undefined'&&typeof SubtleCrypto==='undefined'&&"
                      "!('deviceMemory' in navigator)&&!('userAgentData' in navigator));",
                    "worker secure: the owner's answer, whatever the address says");
            }
            worker_fixture_free(&k);
        }
    chrome_agent = NULL;
}

/* A WORKER'S REQUESTS (WORKERS.md § Fetch): fetch, XMLHttpRequest and
 * FileReader on a worker's binding against the fetch cases' fake network,
 * named from the worker's own address; and importScripts against a host
 * that has a few scripts, as Chrome runs it (the kit's workers/capture11). */

typedef struct {
    int imports, releases;
    bool stopped;                      /* a stop asked said yes */
    int reports;                       /* the worker's errors told to its owner */
    char message[160], filename[96];
    uint32_t line;
} ImportHost;

static const struct {
    const char *url, *source, *final;
    bool muted;
} kImports[] = {
    {"https://page.test/a.js", "self.A=(self.A||0)+1", NULL, false},
    {"https://page.test/b.js", "self.B=1", NULL, false},
    {"https://page.test/throw.js", "throw new Error('boom')", NULL, false},
    {"https://page.test/syntax.js", "var = ;", NULL, false},
    {"https://other.test/throw.js", "throw new Error('boom')", NULL, true},
    {"https://other.test/syntax.js", "var = ;", NULL, true},
    {"https://other.test/ok.js", "self.C=6", NULL, true},
    {"https://page.test/nest.js", "importScripts('b.js');self.N=1", NULL, false},
    {"https://page.test/where.js", "self.W=new Error().stack", "https://page.test/moved.js", false},
    {"https://page.test/deep.js", "importScripts('throw.js')", NULL, false},
    {"https://page.test/deeper.js", "\n\nimportScripts('syntax.js')", NULL, false},
    {"https://other.test/later.js", "self.later=function(){throw new Error('secret')}", NULL, true},
};

static bool import_host_import(void *opaque, const char *url, bool (*stop)(void *), void *stop_ctx,
                               os64_dom_import_t *script)
{
    ImportHost *h = opaque;
    h->imports++;
    if (stop(stop_ctx)) h->stopped = true;
    for (size_t i = 0; i < sizeof(kImports) / sizeof(kImports[0]); i++)
        if (!strcmp(kImports[i].url, url)) {
            *script = (os64_dom_import_t){kImports[i].source, strlen(kImports[i].source),
                                          kImports[i].final != NULL ? kImports[i].final : kImports[i].url,
                                          kImports[i].muted};
            return true;
        }
    return false;
}

static void import_host_release(void *opaque, os64_dom_import_t *script)
{
    ImportHost *h = opaque;
    (void)script;
    h->releases++;
}

static void import_host_report(void *opaque, os64_dom_link_t worker, const os64_dom_worker_report_t *report)
{
    ImportHost *h = opaque;
    (void)worker;
    h->reports++;
    snprintf(h->message, sizeof(h->message), "%s", report->message);
    snprintf(h->filename, sizeof(h->filename), "%s", report->filename);
    h->line = report->line;
}

/* `source` run as the worker's script at its own address is, named as the
 * host names it, and ended. */
static void import_named_run(DomFixture *k, const char *source, const char *what)
{
    char name[32];
    os64_js_outcome_t out;
    check(os64_dom_script_name(k->binding, "https://page.test/worker.js", name, sizeof(name)), what);
    os64_js_run(k->runtime, source, strlen(source), name, &out);
    (void)os64_dom_script_ended(k->binding, name, &out);
}

static void dom_worker_fetch_cases(void)
{
    os64_js_outcome_t out;
    os64_js_config_t config = fixture_config();
    DomFixture k = {.runtime = create_fixture(&config)};
    os64_dom_options_t options = worker_options_for_test();
    os64_dom_worker_settings_t settings = {&options, NULL, 0, OS64_DOM_NO_LINK, true};
    k.binding = os64_dom_create_worker(k.runtime, &settings, &out);
    check(k.binding != NULL, "worker fetch: the worker's binding is made");
    if (k.binding == NULL) {
        worker_fixture_free(&k);
        return;
    }
    ImportHost imports = {0};
    const os64_dom_workers_t provider = {.opaque = &imports, .report = import_host_report,
                                         .import = import_host_import, .import_release = import_host_release};
    os64_dom_set_workers(k.binding, &provider);
    FakeNet net = {0};
    const os64_dom_network_t network = {net_start, net_cancel, net_run, net_release, &net, net_more, NULL};
    os64_dom_set_network(k.binding, &network);

    dom_script(&k, WORKER_ASSERT
        "var S=WorkerGlobalScope.prototype;"
        "assert(typeof importScripts==='function'&&importScripts.length===0);"
        "assert(S.hasOwnProperty('importScripts')&&!self.hasOwnProperty('importScripts'),'importScripts is the scope\\'s');"
        "assert(S.hasOwnProperty('fetch')&&!self.hasOwnProperty('fetch'),'fetch is the scope\\'s');"
        "assert([XMLHttpRequest,XMLHttpRequestUpload,ProgressEvent,FileReader,Headers,Request,Response]"
        ".every(function(f){return typeof f==='function'}));"
        "assert(importScripts()===undefined);"
        "importScripts('a.js');assert(A===1);"
        "importScripts('a.js','/a.js');assert(A===3,'each runs, in order, one named twice twice');"
        "function err(f){try{f()}catch(e){return e.name+':'+e.message}return 'none'}"
        "var F=\"Failed to execute 'importScripts' on 'WorkerGlobalScope': \";"
        "var e=err(function(){importScripts('missing.js')});"
        "assert(e==='NetworkError:'+F+\"The script at 'https://page.test/missing.js' failed to load.\",e);"
        "e=err(function(){importScripts('http://[')});"
        "assert(e==='SyntaxError:'+F+\"The URL 'http://[' is invalid.\",e);"
        "assert(err(function(){importScripts('throw.js')})==='Error:boom','a script\\'s own exception');"
        "e=err(function(){importScripts('syntax.js')});"
        "assert(e.indexOf('SyntaxError:'+F)===0&&e.length>('SyntaxError:'+F).length,e);"
        "e=err(function(){importScripts('https://other.test/throw.js')});"
        "assert(e==='NetworkError:'+F+\"The script at 'https://other.test/throw.js' failed to load.\",e);"
        "e=err(function(){importScripts('https://other.test/syntax.js')});"
        "assert(e.indexOf('NetworkError:')===0,'a muted script\\'s compile error says nothing of it: '+e);"
        "importScripts('https://other.test/ok.js');assert(C===6,'a muted script runs');"
        "self.A=0;self.B=0;e=err(function(){importScripts('a.js','missing.js','b.js')});"
        "assert(e.indexOf('NetworkError:')===0&&A===1&&B===0,'a failure stops the rest');"
        "self.A=0;e=err(function(){importScripts('a.js','http://[')});"
        "assert(e.indexOf('SyntaxError:')===0&&A===0,'every URL is parsed before any is fetched');"
        "importScripts('nest.js');assert(N===1&&B===1,'an imported script imports');"
        "importScripts('where.js');assert(W.indexOf('moved.js')>=0,'its errors name its final address: '+W);"
        "e=err(function(){importScripts({toString:function(){throw new TypeError('t')}})});"
        "assert(e==='TypeError:t',e);",
        "worker fetch: importScripts");
    check(imports.imports == 14 && imports.releases == 12,
          "worker fetch: each URL is asked once in order, and each script had is given back");
    check(!imports.stopped, "worker fetch: an active task's stop says no");

    /* An error that leaves an imported script uncaught is that script's:
     * the error event names its address and its place, however deep the
     * import (the kit's workers/capture12); one caught there and another
     * thrown after are the worker's own. */
    import_named_run(&k, "importScripts('deep.js')", "worker fetch: a nested import's throw");
    check(imports.reports == 1 && !strcmp(imports.message, "Uncaught Error: boom") &&
          !strcmp(imports.filename, "https://page.test/throw.js") && imports.line == 1,
          "worker fetch: an import's uncaught throw names the import");
    import_named_run(&k, "importScripts('deeper.js')", "worker fetch: a nested import's compile error");
    check(imports.reports == 2 && strstr(imports.message, "Uncaught SyntaxError: Failed to execute 'importScripts'") ==
          imports.message && !strcmp(imports.filename, "https://page.test/syntax.js") && imports.line == 1,
          "worker fetch: an import's uncaught compile error names the import");
    import_named_run(&k, "try{importScripts('throw.js')}catch(e){}\nthrow new Error('mine')",
                     "worker fetch: an import's error caught, then the worker's own");
    check(imports.reports == 3 && !strcmp(imports.message, "Uncaught Error: mine") &&
          !strcmp(imports.filename, "https://page.test/worker.js") && imports.line == 2,
          "worker fetch: a caught import error leaves the next one the worker's");
    /* A muted import's code is another origin's wherever it runs later: a
     * callback of its own that throws is "Script error." (HTML's muted
     * errors). */
    import_named_run(&k, "importScripts('https://other.test/later.js');queueMicrotask(later)",
                     "worker fetch: a muted import's callback throws");
    check(imports.reports == 4 && !strcmp(imports.message, "Script error.") && imports.filename[0] == '\0',
          "worker fetch: a muted import's later throw says nothing of it");

    const os64_dom_workers_t none = {0};
    os64_dom_set_workers(k.binding, &none);
    dom_script(&k, WORKER_ASSERT
        "var e;try{importScripts('a.js')}catch(x){e=x}assert(e&&e.name==='NetworkError');",
        "worker fetch: with no host import, a script cannot be had");

    dom_script(&k, WORKER_ASSERT
        "globalThis.got=null;fetch('x.txt').then(function(r){return r.text()}).then(function(t){got=t});"
        "globalThis.piece=null;fetch('s.txt').then(function(r){return r.body.getReader().read()})"
        ".then(function(c){piece=new TextDecoder().decode(c.value)});",
        "worker fetch: fetch asks the host");
    check(net.count == 2 && !strcmp(net.seen[0].url, "https://page.test/x.txt") &&
          !strcmp(net.seen[0].referrer, "https://page.test/worker.js") && net.seen[0].mode == WAY_MODE_CORS,
          "worker fetch: the request is named from the worker's address");
    os64_dom_response_t whole = net_answer_of(200, "https://page.test/x.txt", "", "hi");
    check(net_answer(&k, &net, 0, &whole) == OS64_JS_OK, "worker fetch: a whole answer is a task");
    os64_dom_response_t head = net_answer_of(200, "https://page.test/s.txt", "", NULL);
    head.has_body = true;
    check(net_head(&k, &net, 1, &head) == OS64_JS_OK && net_piece(&k, &net, 1, "ab") == OS64_JS_OK &&
          net_end(&k, &net, 1, true) == OS64_JS_OK, "worker fetch: a streamed answer's steps are tasks");
    check(net.seen[1].mores > 0, "worker fetch: the body's reader asks for more");
    dom_script(&k, WORKER_ASSERT "assert(got==='hi',String(got));assert(piece==='ab',String(piece));",
               "worker fetch: both answers reach the script");

    net.run_ok = true;
    net.run_answer = net_answer_of(200, "https://page.test/y.txt", "", "sync");
    dom_script(&k, WORKER_ASSERT
        "var x=new XMLHttpRequest();x.open('GET','y.txt',false);x.send();"
        "assert(x.status===200&&x.responseText==='sync',x.status+' '+x.responseText);",
        "worker fetch: a synchronous XMLHttpRequest");
    check(net.runs == 1 && net.releases == 1 && !strcmp(net.seen[net.count - 1].referrer, "https://page.test/worker.js"),
          "worker fetch: the synchronous request is run by the host and given back");
    /* A worker's synchronous request may have a response type and a
     * timeout; "document" and responseXML are a window's (the kit's
     * workers/capture13). */
    dom_script(&k, WORKER_ASSERT
        "assert(!('responseXML' in XMLHttpRequest.prototype),'responseXML');"
        "var x=new XMLHttpRequest();x.open('GET','y.txt',false);x.responseType='arraybuffer';x.send();"
        "assert(x.response instanceof ArrayBuffer&&x.response.byteLength===4,String(x.response));"
        "x=new XMLHttpRequest();x.open('GET','y.txt',false);x.responseType='document';"
        "assert(x.responseType==='',x.responseType);x.timeout=300;assert(x.timeout===300);",
        "worker fetch: a synchronous request with a response type");
    net.run_stalls = true;
    net.run_ms = &p2b_ms;
    unsigned runs = net.runs, releases = net.releases;
    dom_script(&k, WORKER_ASSERT
        "var x=new XMLHttpRequest(),ev=[],e=null;"
        "['readystatechange','timeout','error','loadend'].forEach(function(n){"
        "x.addEventListener(n,function(){ev.push(n+x.readyState)})});"
        "x.open('GET','y.txt',false);x.timeout=300;try{x.send()}catch(c){e=c}"
        "assert(e&&e.name==='TimeoutError',String(e));"
        "assert(x.readyState===4&&x.status===0,x.readyState+' '+x.status);"
        "assert(ev.join()==='readystatechange1',ev.join());",
        "worker fetch: a synchronous request's timeout");
    check(net.run_stopped && net.runs == runs + 1 && net.releases == releases,
          "worker fetch: the timed-out request was stopped, nothing to give back");
    net.run_stalls = net.run_stopped = false;
    /* An answer that arrives after the timeout, before the host asked
     * again, is a timeout and is given back; one that arrives before it
     * is the response. */
    net.run_late_ms = 1000;
    releases = net.releases;
    dom_script(&k, WORKER_ASSERT
        "var x=new XMLHttpRequest(),e=null;x.open('GET','y.txt',false);x.timeout=300;"
        "try{x.send()}catch(c){e=c}"
        "assert(e&&e.name==='TimeoutError',String(e));assert(x.status===0,String(x.status));",
        "worker fetch: an answer after the timeout is a timeout");
    check(net.releases == releases + 1, "worker fetch: the late answer was given back");
    net.run_late_ms = 100;
    dom_script(&k, WORKER_ASSERT
        "var x=new XMLHttpRequest();x.open('GET','y.txt',false);x.timeout=300;x.send();"
        "assert(x.status===200&&x.responseText==='sync',x.status+' '+x.responseText);",
        "worker fetch: an answer before the timeout is the response");
    net.run_late_ms = 0;
    net.run_ms = NULL;

    dom_script(&k, WORKER_ASSERT
        "globalThis.read=null;var fr=new FileReader();fr.onload=function(){read=fr.result};"
        "fr.readAsText(new Blob(['fr']));",
        "worker fetch: FileReader reads");
    for (int i = 0; i < 4 && os64_dom_message_fire(k.binding, &out); i++) {}
    dom_script(&k, WORKER_ASSERT "assert(read==='fr',String(read));", "worker fetch: FileReader's answer");
    worker_fixture_free(&k);
}
