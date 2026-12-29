/* THE FAMILIES (libdom/families.c, LIBDOM.md § The families): interfaces
 * named on the global from the install and made on a page's first touch of
 * one of them. Each family's interfaces are held to Chrome 159's capture
 * kept in the tree (tools/gpu_captures/chrome159_m2a2.txt), row for row as
 * the capture's own page writes them (mp_m2a2.js beside it, whose
 * interfaceRows this runs), in a window, a frame of another origin, one of
 * the page's origin, an opaque one as a sandboxed frame is, and a worker.
 * Then when a family is made: never by the install or by a listing of the
 * global itself, but by a listing of a window proxy (a debt, pinned both
 * ways), and once for all its names by a touch; a touch whose allocations are refused
 * leaves it unmade and the next touch makes it; a retired realm's untouched
 * names read undefined (tools/gpu_captures/detached_chrome159.txt) and a
 * touched one keeps its interface; a drained binding's names read
 * undefined. Families made are counted by libdom's d_families_made. What
 * WebGPU's objects answer is test_dom_webgpu.inc's. Run with the gpu
 * part. */

/* families.c's count of families made (libdom/internal.h). */
extern uint64_t d_families_made;

#define GPU_CAPTURE "tools/gpu_captures/chrome159_m2a2.txt"
#define GPU_PAGE_SCRIPT "tools/gpu_captures/mp_m2a2.js"
#define GPU_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"
#define GPU_AGENT "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) " \
    "Chrome/159.0.0.0 Safari/537.36"
#define GPU_WEBGL "['WebGLObject','WebGLBuffer','WebGLFramebuffer','WebGLProgram','WebGLQuery','WebGLRenderbuffer'," \
    "'WebGLSampler','WebGLShader','WebGLSync','WebGLTexture','WebGLTransformFeedback','WebGLVertexArrayObject'," \
    "'WebGLContextEvent']"

static char *gpu_read(const char *path, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    char *text = NULL;
    long size = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    if (size > 0 && fseek(file, 0, SEEK_SET) == 0 && (text = malloc((size_t)size + 1)) != NULL) {
        if (fread(text, 1, (size_t)size, file) == (size_t)size) {
            text[size] = 0;
            *length = (size_t)size;
        } else {
            free(text);
            text = NULL;
        }
    }
    fclose(file);
    return text;
}

/* The script that holds a realm to the capture: the capture's own page
 * script up to its list of interfaces, closed so that `M2` is its
 * interfaceRows, then each family name's rows compared with the top
 * window's rows in the capture (the realm's own name dropped from both). */
static char *gpu_check_script(void)
{
    size_t length = 0;
    char *page = gpu_read(GPU_PAGE_SCRIPT, &length);
    char *cut = page != NULL ? strstr(page, "    function interfaces() {") : NULL;
    if (cut == NULL) {
        free(page);
        return NULL;
    }
    static const char kCompare[] =
        "return interfaceRows;})();" GPU_ASSERT
        "var want={};capture.split('\\n').forEach(function(l){var p=l.split('|');"
        "if(p[0]==='top'&&/^(global|ctor|static|proto)$/.test(p[1])&&names.indexOf(p[2])>=0)"
        "(want[p[2]]=want[p[2]]||[]).push(p.slice(1).join('|'));});"
        "names.forEach(function(n){var rows=[];M2('x',n,rows);"
        "var got=rows.map(function(r){return r.split('|').slice(1).join('|')}).sort().join('\\n');"
        "var w=(want[n]||[]).sort().join('\\n');"
        "assert(w!==''&&got===w,n+' is not the capture\\'s:\\n'+got+'\\nwanted\\n'+w);});";
    size_t head = (size_t)(cut - page);
    char *script = malloc(head + sizeof(kCompare));
    if (script != NULL) {
        memcpy(script, page, head);
        memcpy(script + head, kCompare, sizeof(kCompare));
    }
    free(page);
    return script;
}

/* `capture` and `names` on a context's global, WebGPU's names among them
 * where the realm has them (test_dom_webgpu.inc says which do). */
static bool gpu_hand(JSContext *ctx, const char *capture, size_t length)
{
    static const char kNames[] = GPU_WEBGL
        ".concat('GPU' in globalThis?capture.match(/^top\\|global\\|(GPU|WGSL)\\w*/gm).map(l=>l.split('|')[2]):[])";
    JSValue global = JS_GetGlobalObject(ctx);
    bool ok = JS_SetPropertyStr(ctx, global, "capture", JS_NewStringLen(ctx, capture, length)) >= 0;
    JSValue names = JS_Eval(ctx, kNames, strlen(kNames), "gpu-names.js", JS_EVAL_TYPE_GLOBAL);
    ok = ok && !JS_IsException(names) && JS_SetPropertyStr(ctx, global, "names", names) >= 0;
    if (!ok) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, global);
    return ok;
}

static JSContext *gpu_context(DomFixture *f)
{
    os64_js_outcome_t outcome;
    return os64_js_context(f->runtime, OS64_JS_ABI_ID, &outcome);
}

/* What a page does with a WebGLContextEvent and a WebGL object's
 * interface. */
static const char kGpuEvent[] = GPU_ASSERT
    "var e=new WebGLContextEvent('webglcontextlost',{statusMessage:'gone',cancelable:true,bubbles:true});"
    "assert(e.statusMessage==='gone'&&e.type==='webglcontextlost'&&e.cancelable&&e.bubbles&&!e.isTrusted,'its members');"
    "assert(e instanceof Event&&Object.getPrototypeOf(e)===WebGLContextEvent.prototype,'an Event of its own prototype');"
    "assert(Object.prototype.toString.call(e)==='[object WebGLContextEvent]','its tag');"
    "assert(new WebGLContextEvent('t').statusMessage===''&&new WebGLContextEvent('t',{statusMessage:7}).statusMessage==='7',"
    "'statusMessage is a DOMString, empty by default');"
    "var threw='none';try{new WebGLContextEvent()}catch(x){threw=x.name}assert(threw==='TypeError','a type is required');"
    "threw='none';try{WebGLContextEvent('t')}catch(x){threw=x.name}assert(threw==='TypeError','called, not constructed');"
    "var get=Object.getOwnPropertyDescriptor(WebGLContextEvent.prototype,'statusMessage').get;"
    "threw='none';try{get.call(new Event('t'))}catch(x){threw=x.name}assert(threw==='TypeError','another receiver');"
    "class Lost extends WebGLContextEvent{};var l=new Lost('t',{statusMessage:'s'});"
    "assert(Object.getPrototypeOf(l)===Lost.prototype&&l.statusMessage==='s','a subclass');"
    "var heard='';var t=new EventTarget();t.addEventListener('webglcontextlost',function(x){heard=x.statusMessage});"
    "t.dispatchEvent(e);assert(heard==='gone','dispatched');"
    "threw='none';try{new WebGLBuffer()}catch(x){threw=x.name}assert(threw==='TypeError','WebGLBuffer: no constructor');"
    "assert(Object.getPrototypeOf(WebGLBuffer)===WebGLObject&&"
    "Object.getPrototypeOf(WebGLBuffer.prototype)===WebGLObject.prototype,'a WebGLObject');";

/* Every listing of the window a page makes, none of which makes a family:
 * the ones that take enumerable names alone read a host autoinit's flag
 * from its shape (libjs CONTRACT.md § Host autoinits). */
/* Each listing on its own: a getter it runs (this fixture's window has
 * one that refuses an opaque document) may throw, which ends that listing
 * and no other. The ones that run no getter must finish; the ones that
 * get values are held to the end by the runtime suite's listings. */
static const char kGpuListings[] = GPU_ASSERT
    "[function(){Object.keys(window)},function(){Object.values(window)},function(){Object.entries(window)},"
    "function(){JSON.stringify(window)},function(){({...window})},function(){Object.assign({},window)},"
    "function(){for(var k in window);},function(){Object.getOwnPropertyNames(window)},"
    "function(){Reflect.ownKeys(window)}].forEach(function(f,i){try{f()}catch(x){"
    "assert([0,6,7,8].indexOf(i)<0,'listing '+i+' threw: '+x)}});"
    "assert('WebGLBuffer' in window&&'WebGLContextEvent' in self,'named');"
    "assert(Object.getOwnPropertyNames(window).indexOf('WebGLShader')>=0,'listed');"
    "assert(Object.keys(window).indexOf('WebGLBuffer')<0,'not enumerable');";

/* The window: made by no listing, once by a touch, then the capture and a
 * WebGLContextEvent; and the descriptor listing, which must make every
 * family, since it reads each name's descriptor. */
static void gpu_window_cases(const char *capture, size_t capture_length, const char *check_script)
{
    for (int exact = 0; exact < 2; exact++) {
        DomFixture f = fixture_new(NULL);
        if (!fixture_ready(&f)) return;
        if (exact) {
            chrome_agent = GPU_AGENT;
            os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        }
        uint64_t before = d_families_made;
        JSRuntime *engine = JS_GetRuntime(gpu_context(&f));
        JS_RunGC(engine);
        size_t window_bytes = JS_GetMallocUsed(engine);
        dom_script(&f, "Object.keys(window)", "gpu: Object.keys of the window");
        JS_RunGC(engine);
        if (!exact)
            printf("gpu saving: frames off, a window's engine bytes %zu; Object.keys(window) leaves %ld\n",
                   window_bytes, (long)JS_GetMallocUsed(engine) - (long)window_bytes);
        dom_script(&f, kGpuListings, "gpu: every listing of the window");
        check(d_families_made == before, "gpu: no listing makes a family");
        JS_RunGC(engine);
        size_t engine_before = JS_GetMallocUsed(engine), attempts_before = attempts;
        dom_script(&f, GPU_ASSERT "assert(typeof globalThis.WebGLBuffer==='function','a touch')", "gpu: a touch");
        JS_RunGC(engine);
        long made_bytes = (long)JS_GetMallocUsed(engine) - (long)engine_before;
        size_t made_attempts = attempts - attempts_before;
        check(d_families_made == before + 1, "gpu: a touch makes the family");
        dom_script(&f, GPU_ASSERT "assert(typeof WebGLShader==='function'&&WebGLContextEvent.length===1,'the rest')",
                   "gpu: the family's other names");
        check(d_families_made == before + 1, "gpu: the family is made once for all its names");
        if (!exact)
            printf("gpu: the WebGL family made costs %ld engine bytes and %zu host allocations\n", made_bytes,
                   made_attempts);
        check(gpu_hand(gpu_context(&f), capture, capture_length), "gpu: the capture handed to the page");
        dom_script(&f, check_script, exact ? "gpu: the window is the capture's, under Chrome's agent"
                                           : "gpu: the window is the capture's, under the default agent");
        dom_script(&f, kGpuEvent, "gpu: a WebGLContextEvent");
        fixture_free(&f);
    }
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    uint64_t before = d_families_made;
    dom_script(&f, "Object.getOwnPropertyDescriptors(window)", "gpu: the descriptor listing");
    check(d_families_made == before + D_FAMILY_COUNT, "gpu: the descriptor listing makes every family");
    fixture_free(&f);
}

/* Whether every name of the family's, and of WebGPU's where the realm has
 * it, is a whole interface: a function named for its name, with a
 * prototype whose constructor it is, and every other function on that
 * prototype named for its key; or a namespace, an object with its name's
 * tag. A function whose `name` could not be defined reads
 * Function.prototype's empty one. */
static const char kGpuWhole[] =
    "Object.getOwnPropertyNames(globalThis).filter(n=>/^(WebGL|GPU|WGSL)/.test(n)).every(n=>{"
    "const C=globalThis[n];if(typeof C==='object')return String(C)==='[object '+n+']';if(typeof C!=='function'||C.name!==n||typeof C.prototype!=='object')return false;"
    "return Object.getOwnPropertyNames(C.prototype).every(k=>{if(k==='constructor')return C.prototype.constructor===C;"
    "const d=Object.getOwnPropertyDescriptor(C.prototype,k);"
    "return (typeof d.value!=='function'||d.value.name===k)&&(typeof d.get!=='function'||d.get.name==='get '+k);});})"
    "||(()=>{throw Error('a half-made family');})()";

/* The global's own names that begin "WebGL", counted by a listing that
 * makes nothing; -1 when the listing fails. */
static int gpu_family_names(JSContext *ctx, JSValueConst global)
{
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, global, JS_GPN_STRING_MASK) < 0) return -1;
    int found = 0;
    for (uint32_t i = 0; i < count; i++) {
        const char *name = JS_AtomToCString(ctx, names[i].atom);
        if (name != NULL && strncmp(name, "WebGL", 5) == 0) found++;
        if (name != NULL) JS_FreeCString(ctx, name);
    }
    JS_FreePropertyEnum(ctx, names, count);
    return found;
}

/* Asked of the engine directly: a refused host allocation leaves the
 * runtime's own runner refusing every later script, which is the
 * runner's rule and not the family's. */
static bool gpu_family_whole(JSContext *ctx)
{
    JSValue whole = JS_Eval(ctx, kGpuWhole, sizeof(kGpuWhole) - 1, "gpu sweep: whole", JS_EVAL_TYPE_GLOBAL);
    bool ok = JS_IsBool(whole) && JS_ToBool(ctx, whole);
    if (JS_IsException(whole)) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        fprintf(stderr, "gpu sweep: whole: %s\n", text != NULL ? text : "(unreadable)");
        if (text != NULL) JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
    }
    JS_FreeValue(ctx, whole);
    return ok;
}

/* Each allocation of a first touch refused in turn: the binding's, the
 * engine's, and the engine's again with an object over
 * Function.prototype held before the touch, which is what lets the
 * engine's function constructors return a function with an exception
 * pending (its `length` or `name` not defined). A refused touch throws,
 * makes nothing, leaves the name an autoinit and nothing pending; the next
 * touch, with memory restored, makes the whole family. */
static void gpu_sweep_cases(void)
{
    static const char *const kSide[] = {"binding", "engine", "engine, Function.prototype held,"};
    for (int side = 0; side < 3; side++) {
        size_t refused = 0;
        for (size_t cut = 1; cut < 4096; cut++) {
            DomFixture f = fixture_new(NULL);
            if (!fixture_ready(&f)) return;
            if (side == 2 && !dom_script(&f, "globalThis.held=Object.create(Function.prototype)",
                                         "gpu sweep: an object over Function.prototype held")) {
                fixture_free(&f);
                return;
            }
            JSContext *ctx = gpu_context(&f);
            JSValue global = JS_GetGlobalObject(ctx);
            uint64_t before = d_families_made;
            int names = gpu_family_names(ctx, global);
            if (side != 0) cut_arm(&engine_cut, attempts + cut);
            else cut_arm(&binding_cut, dom_attempts + cut);
            JSValue value = JS_GetPropertyStr(ctx, global, "WebGLTexture");
            bool met = side != 0 ? cut_end(&engine_cut) : cut_end(&binding_cut);
            bool threw = JS_IsException(value);
            if (threw) JS_FreeValue(ctx, JS_GetException(ctx));
            check(!JS_HasException(ctx), "gpu sweep: a touch leaves no exception pending");
            JS_FreeValue(ctx, value);
            if (threw) {
                refused++;
                check(d_families_made == before, "gpu sweep: a refused touch makes nothing");
                check(names > 0 && gpu_family_names(ctx, global) == names,
                      "gpu sweep: a refused touch leaves every name");
                JSValue again = JS_GetPropertyStr(ctx, global, "WebGLTexture");
                check(JS_IsFunction(ctx, again) && d_families_made == before + 1,
                      "gpu sweep: the next touch makes the family");
                JS_FreeValue(ctx, again);
            } else {
                check(d_families_made == before + 1, "gpu sweep: a touch that succeeds makes it");
            }
            check(gpu_family_whole(ctx), "gpu sweep: the family made is whole");
            JS_FreeValue(ctx, global);
            fixture_free(&f);
            if (!met) break;
        }
        printf("gpu sweep: a first touch's %s allocations refused %zu times\n", kSide[side], refused);
        check(refused > 0, "gpu sweep: a first touch was refused");
    }
}

/* A worker's global has the families too, the same capture's rows. */
static void gpu_worker_cases(const char *capture, size_t capture_length, const char *check_script)
{
    os64_js_config_t config = fixture_config();
    os64_dom_options_t options = worker_options_for_test();
    os64_dom_worker_settings_t settings = {&options, "w\0gpu", 5, OS64_DOM_NO_LINK, true};
    os64_js_outcome_t out;
    DomFixture f = {.runtime = create_fixture(&config)};
    uint64_t before = d_families_made;
    f.binding = os64_dom_create_worker(f.runtime, &settings, &out);
    check(f.binding != NULL, "gpu: a worker's binding");
    if (f.binding != NULL) {
        check(gpu_hand(gpu_context(&f), capture, capture_length), "gpu: the capture handed to the worker");
        check(d_families_made == before, "gpu: a worker's install makes no family");
        dom_script(&f, check_script, "gpu: a worker is the capture's");
        dom_script(&f, GPU_ASSERT "assert(new WebGLContextEvent('t',{statusMessage:'w'}).statusMessage==='w','made')",
                   "gpu: a worker's WebGLContextEvent");
    }
    worker_fixture_free(&f);
}

/* Five windows in one page (authority_open): A, the page; B of another
 * origin; C of A's; D and E opaque, as a sandboxed frame is. Each is the
 * capture's and has interfaces of its own. Then A holds their windows and
 * they are retired: a name touched first keeps its interface, and a name
 * of a family never made reads undefined, a data property, writable and
 * configurable, the same at every read, and the family stays unmade
 * (Chrome 159, removed and navigated away alike). */
static void gpu_frame_cases(const char *capture, size_t capture_length, const char *check_script)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f;
        if (!authority_open(&f, policy, 0)) {
            check(false, "gpu frames: fixture");
            ce_close(&f);
            continue;
        }
        for (unsigned i = 0; i < 4; i++) {
            check(gpu_hand(ce_contexts[i], capture, capture_length), "gpu frames: the capture handed to a frame");
            realm_script(ce_realms[i], check_script, "gpu frames: a frame is the capture's");
        }
        realm_script(ce_realms[0], GPU_ASSERT
            "assert(B.WebGLBuffer!==WebGLBuffer&&C.WebGLBuffer!==WebGLBuffer&&D.WebGLBuffer!==WebGLBuffer,'its own');"
            "assert(Object.getPrototypeOf(C.WebGLBuffer)===C.WebGLObject,'a frame\\'s parent is its own');"
            "assert(Object.getPrototypeOf(C.WebGLContextEvent.prototype)===C.Event.prototype,'and its Event');",
            "gpu frames: each window has its own family");
        realm_script(ce_realms[0], GPU_ASSERT
            "var touched=C.WebGLShader;retireB();retireC();"
            "assert(typeof B.WebGLShader==='function'&&C.WebGLShader===touched,'a touched name keeps its interface');",
            "gpu frames: a retired window's touched names");
        uint64_t untouched = d_families_made;
        realm_script(ce_realms[0], GPU_ASSERT
            "retireE();var d=Object.getOwnPropertyDescriptor(E,'WebGLTexture');"
            "assert(d&&d.value===undefined&&d.writable&&!d.enumerable&&d.configurable,'undefined, writable, configurable');"
            "assert('WebGLSync' in E&&E.WebGLSync===undefined&&E.WebGLSync===undefined,'the same at every read');",
            "gpu frames: a retired window's untouched names read undefined");
        check(d_families_made == untouched, "gpu frames: a retired window's family is not made");
        ce_close(&f);
    }
}

/* A window with a browsing context, reached through its window proxy
 * (identity_open): a listing of the proxy reads each name's descriptor
 * through it, which makes every family, and a listing of the raw global
 * makes none (DEBTS.md, "A window proxy's listings make every family";
 * these pins flip when the proxy answers flags alone), unless it reads
 * values: `trustedTypes` is an enumerable accessor, and its getter makes
 * the Trusted Types family for the factory it answers. One fresh page a
 * row; A's globalThis is its proxy, PC a same-origin frame's proxy, C
 * that frame's raw global, whose JSON walks on into its own `window`, a
 * proxy, and so makes every family of C's. The last rows read one name of
 * each family, a family a row. Printed: what one Object.keys leaves
 * behind in the engine after a collection, and what each family does. */
static void gpu_proxy_cases(void)
{
    enum { EVERY = D_FAMILY_COUNT, GETTER = 1 };
    static const struct { const char *source; unsigned makes; } kRows[] = {
        {"Object.keys(globalThis)", EVERY}, {"for(var k in globalThis);", EVERY}, {"({...globalThis})", EVERY},
        {"Object.assign({},globalThis)", EVERY}, {"JSON.stringify(globalThis)", EVERY}, {"Object.keys(PC)", EVERY},
        {"Object.getOwnPropertyNames(globalThis)", 0}, {"Reflect.ownKeys(globalThis)", 0},
        {"Object.keys(C)", 0}, {"for(var k in C);", 0}, {"({...C})", GETTER}, {"Object.assign({},C)", GETTER},
        {"JSON.stringify(C)", EVERY},
        {"WebGLBuffer", 1}, {"TrustedHTML", 1}, {"GPU", 1}, {"Notification", 1},
    };
    enum { FIRST_NAME = sizeof(kRows) / sizeof(kRows[0]) - D_FAMILY_COUNT };
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++) {
        CeFixture f;
        DBrowsingContext *contexts[5];
        if (!identity_open(&f, OS64_JS_TEARDOWN_FATAL, contexts)) {
            check(false, "gpu proxy: fixture");
            ce_close(&f);
            continue;
        }
        char source[160];
        snprintf(source, sizeof(source), "try{%s}catch(x){}", kRows[i].source);
        JSRuntime *engine = JS_GetRuntime(ce_contexts[0]);
        JS_RunGC(engine);
        size_t bytes = JS_GetMallocUsed(engine);
        uint64_t before = d_families_made;
        os64_js_outcome_t out;
        char label[200];
        snprintf(label, sizeof(label), "gpu proxy: %s makes %s", kRows[i].source,
                 kRows[i].makes == EVERY ? "every family" : i >= FIRST_NAME ? "its own family" :
                 kRows[i].makes ? "the Trusted Types family" : "none");
        check(os64_js_realm_run(ce_realms[0], source, strlen(source), "gpu proxy", &out) == OS64_JS_OK &&
              d_families_made - before == kRows[i].makes, label);
        JS_RunGC(engine);
        if (i == 0 || i == 8 || i >= FIRST_NAME)
            printf("gpu saving: frames on, %s leaves %ld engine bytes (window and frames %zu before)\n",
                   kRows[i].source, (long)JS_GetMallocUsed(engine) - (long)bytes, bytes);
        ce_close(&f);
    }
}

/* A drained binding's values are released, so a name still untouched
 * reads undefined from the engine that outlives it, and nothing is made;
 * the names nobody touched then die with the engine, their records freed
 * after it (under ASan, a read of a record would be reported). */
static void gpu_drained_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    uint64_t before = d_families_made;
    os64_dom_drain(f.binding);
    JSContext *ctx = gpu_context(&f);
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue late = JS_GetPropertyStr(ctx, global, "WebGLProgram");
    check(JS_IsUndefined(late) && d_families_made == before,
          "gpu: a drained binding's untouched name reads undefined and makes nothing");
    JS_FreeValue(ctx, late);
    JS_FreeValue(ctx, global);
    fixture_free(&f);
}

#include "test_dom_answers.inc"
#include "test_dom_webgpu.inc"

static void dom_gpu_cases(void)
{
    dom_webgpu_cases();
    size_t length = 0;
    char *capture = gpu_read(GPU_CAPTURE, &length);
    char *script = gpu_check_script();
    check(capture != NULL && script != NULL, "gpu: the capture and its page script are read");
    if (capture != NULL && script != NULL) {
        gpu_window_cases(capture, length, script);
        gpu_worker_cases(capture, length, script);
        gpu_frame_cases(capture, length, script);
        gpu_drained_cases();
        gpu_proxy_cases();
        gpu_sweep_cases();
    }
    free(script);
    free(capture);
}
