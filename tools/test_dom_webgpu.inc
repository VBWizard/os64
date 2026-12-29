/* WEBGPU WITH NO ADAPTER (libdom/webgpu.c; WEBGPU.md). The page script that
 * was run in Chrome 159 (tools/gpu_captures/webgpu_answers.js) is run in a
 * window and in a worker under Chrome's agent, and its rows are held to
 * Chrome's (chrome159_webgpu.txt) one for one, but for the rows named below,
 * where yonder's answer differs and is written beside Chrome's. Then what
 * the capture cannot show: a page that is no secure context, every reader
 * of a canvas's 2D context met with a 'webgpu' one, a retired window, the
 * collector, and each allocation refused in turn. Run with the gpu part. */

#define WGPU_CAPTURE "tools/gpu_captures/chrome159_webgpu.txt"
#define WGPU_SCRIPT "tools/gpu_captures/webgpu_answers.js"

/* The rows where yonder's answer is not the capture's, and what it is; a
 * NULL realm is both. */
static const struct { const char *realm, *question, *ours; } kWgpuDiffer[] = {
    /* The capture's machine is a Linux one: this is a Windows Chrome's
     * answer, and the format yonder's pictures are in (WEBGPU.md). */
    {NULL, "getPreferredCanvasFormat()", "string bgra8unorm"},
    /* The engine's words for a constructor called without `new`. */
    {NULL, "GPUValidationError(m)", "throws TypeError: must be called with new"},
    {NULL, "GPUOutOfMemoryError(m)", "throws TypeError: must be called with new"},
    {NULL, "GPUInternalError(m)", "throws TypeError: must be called with new"},
    {NULL, "GPUPipelineError(m)", "throws TypeError: must be called with new"},
    /* EventInit's `composed` is read where shadow trees are (event.c). */
    {"worker", "GPUUncapturedErrorEvent reads", "string bubbles,cancelable,error,TypeError"},
    /* structuredClone's words (clone.c). */
    {NULL, "gpu cloned", "throws DataCloneError(25): That object cannot be cloned"},
    {NULL, "a GPUInternalError cloned", "throws DataCloneError(25): That object cannot be cloned"},
    {NULL, "a GPUPipelineError cloned", "throws DataCloneError(25): That object cannot be cloned"},
    /* The canvas element's own words, and what it does not have. */
    {"window", "getContext of {}", "throws TypeError: Expected an HTMLCanvasElement"},
    {"window", "a 2d member of it", "throws TypeError: Expected a CanvasRenderingContext2D"},
    {"window", "as a pattern", "throws TypeError: createPattern is not a function"},
    {"window", "toBlob()", "throws TypeError: toBlob is not a function"},
};

/* Runs in the page: `capture`, `differ` (question to answer) and `realm`
 * on the global, the answers in `answered`. */
static const char kWgpuCompare[] = GPU_ASSERT
    "var want={},got={},bad=[];"
    "capture.split('\\n').forEach(l=>{var p=l.split('|');if(p[0]===realm)want[p[1]]=p.slice(2).join('|')});"
    "answered.forEach(l=>{var p=l.split('|');got[p[1]]=p.slice(2).join('|')});"
    "for(var q in differ){if(want[q]===differ[q])bad.push(q+': named as a difference and is none');want[q]=differ[q]}"
    "for(var q in want)if(got[q]!==want[q])bad.push(q+'\\n  ours   '+got[q]+'\\n  wanted '+want[q]);"
    "for(var q in got)if(!(q in want))bad.push(q+': no row of the capture\\'s');"
    "globalThis.compared=Object.keys(want).length;"
    "assert(compared>300,'the capture has its rows');"
    "bad.join('\\n')";

static void wgpu_answers_case(const char *realm, const char *capture, size_t length, const char *script)
{
    bool worker = !strcmp(realm, "worker");
    DomFixture f = {0};
    os64_js_outcome_t out;
    if (worker) {
        os64_js_config_t config = fixture_config();
        os64_dom_options_t options = worker_options_for_test();
        os64_dom_worker_settings_t settings = {&options, "w\0gpu", 5, OS64_DOM_NO_LINK, true};
        f.runtime = create_fixture(&config);
        f.binding = os64_dom_create_worker(f.runtime, &settings, &out);
        check(f.binding != NULL, "webgpu: a worker's binding");
    } else {
        os64_dom_options_t options = os64_dom_default_options();
        options.url = "https://page.test/";
        options.shadow_trees = options.ranges = true;   /* as yonder's are */
        f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
    }
    if (f.binding != NULL) {
        chrome_agent = GPU_AGENT;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        dom_script(&f, script, "webgpu: the capture's script");
        char start[128];
        snprintf(start, sizeof(start), "var realm='%s',answered=[];webgpu_answers(realm,function(r){answered=r});", realm);
        dom_script(&f, start, "webgpu: the answers asked for");
        for (int i = 0; i < 64 && os64_dom_message_fire(f.binding, &out); i++) {}
        JSContext *ctx = gpu_context(&f);
        JSValue global = JS_GetGlobalObject(ctx), differ = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, global, "capture", JS_NewStringLen(ctx, capture, length));
        for (size_t i = 0; i < sizeof(kWgpuDiffer) / sizeof(kWgpuDiffer[0]); i++)
            if (kWgpuDiffer[i].realm == NULL || !strcmp(kWgpuDiffer[i].realm, realm))
                JS_SetPropertyStr(ctx, differ, kWgpuDiffer[i].question, JS_NewString(ctx, kWgpuDiffer[i].ours));
        JS_SetPropertyStr(ctx, global, "differ", differ);
        JS_FreeValue(ctx, global);
        JSValue differs = JS_Eval(ctx, kWgpuCompare, strlen(kWgpuCompare), "webgpu: compare", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(differs)) differs = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, differs);
        if (text == NULL || *text) fprintf(stderr, "webgpu: a %s's rows that differ:\n%s\n", realm, text ? text : "?");
        check(text != NULL && !*text, worker ? "webgpu: a worker answers as Chrome's"
                                             : "webgpu: a window answers as Chrome's");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, differs);
    }
    if (worker) worker_fixture_free(&f);
    else fixture_free(&f);
}

/* A page that is no secure context, one of a plain http address: no name
 * of WebGPU's and no navigator.gpu, and a canvas that still gives the
 * context, of an interface nothing names (Chrome 159's, the capture in
 * WEBGPU.md). The install makes none of it there but the runtime's
 * classes: a window's engine bytes are printed for both. */
static void wgpu_insecure_cases(void)
{
    size_t bytes[2];
    for (int secure = 0; secure < 2; secure++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.url = secure ? "https://page.test/" : "http://page.test/";
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
        JSRuntime *engine = JS_GetRuntime(gpu_context(&f));
        JS_RunGC(engine);
        bytes[secure] = JS_GetMallocUsed(engine);
        uint64_t before = d_families_made;
        dom_script(&f, secure ? GPU_ASSERT
            "assert(Object.getOwnPropertyNames(window).filter(n=>/^(GPU|WGSL)/.test(n)).length===41&&"
            "'gpu' in navigator,'a secure page has them')"
            : GPU_ASSERT
            "assert(!Object.getOwnPropertyNames(window).some(n=>/^(GPU|WGSL)/.test(n)),'no name');"
            "assert(!('GPU' in window)&&!('GPUCanvasContext' in window)&&!('gpu' in navigator)&&"
            "!Navigator.prototype.hasOwnProperty('gpu'),'no navigator.gpu');"
            "assert('WebGLBuffer' in window,'another family is any page\\'s');",
            "webgpu: the names are a secure context's");
        check(d_families_made == before, "webgpu: asking whether the names are there makes no family");
        if (!secure) {
            dom_script(&f, GPU_ASSERT
                "var c=document.createElement('canvas'),x=c.getContext('webgpu');"
                "assert(Object.prototype.toString.call(x)==='[object GPUCanvasContext]'&&x.canvas===c&&"
                "x.getConfiguration()===null&&x.constructor.name==='GPUCanvasContext','the context');"
                "assert(c.getContext('webgpu')===x&&c.getContext('2d')===null,'its kind');"
                "assert(!('GPUCanvasContext' in window),'still unnamed');"
                "try{document.createElement('canvas').getContext('webgpu',{colorSpace:'x'});assert(false,'taken')}"
                "catch(e){assert(e instanceof TypeError&&e.message==='Failed to read the \\'colorSpace\\' property from "
                "\\'CanvasContextCreationAttributesModule\\': The provided value \\'x\\' is not a valid enum value of type "
                "PredefinedColorSpace.',e.message)}",
                "webgpu: an insecure page's canvas");
            check(d_families_made == before + 1, "webgpu: an insecure page's canvas makes the family");
        }
        fixture_free(&f);
    }
    printf("webgpu saving: a window's engine bytes, http %zu, https %zu\n", bytes[0], bytes[1]);
}

/* EVERY READER OF A CANVAS'S 2D CONTEXT, met with a canvas whose context
 * is WebGPU's. One canvas `c` with its context `x` and one in the page `d`
 * a row; what the host reads is asked after the script. */
static void wgpu_reader_cases(void)
{
    static const struct { const char *name, *script; } kRows[] = {
        {"getContext('2d') is null on it, before and after, and it is not disturbed",
         "assert(c.getContext('2d')===null&&c.getContext('2d',{alpha:false})===null&&c.getContext('webgpu')===x)"},
        {"a second canvas has a 2D context, which draws",
         "var o=document.createElement('canvas').getContext('2d');o.fillStyle='rgb(1,2,3)';o.fillRect(0,0,9,9);"
         "assert(o.getImageData(4,4,1,1).data.join()==='1,2,3,255')"},
        {"a 2D canvas gives no WebGPU context",
         "var o=document.createElement('canvas'),t=o.getContext('2d');"
         "assert(o.getContext('webgpu')===null&&o.getContext('2d')===t)"},
        {"a 2D method refuses it",
         "['save','fillRect','getImageData','drawImage'].forEach(n=>{var e;"
         "try{CanvasRenderingContext2D.prototype[n].call(x,0,0,1,1)}catch(y){e=y}assert(e instanceof TypeError,n)})"},
        {"a new width and height keep it",
         "c.width=20;c.setAttribute('height','30');c.removeAttribute('width');"
         "assert(c.getContext('webgpu')===x&&c.width===300&&c.height===30)"},
        {"its picture is a blank canvas's",
         "var b=document.createElement('canvas');b.width=b.height=c.width=c.height=8;"
         "assert(c.toDataURL()===b.toDataURL());assert(c.getContext('2d')===null&&c.getContext('webgpu')===x)"},
        {"drawn into a 2D canvas it changes nothing",
         "var o=document.createElement('canvas').getContext('2d');o.fillStyle='rgb(9,8,7)';o.fillRect(0,0,9,9);"
         "o.drawImage(c,0,0);assert(o.getImageData(1,1,1,1).data.join()==='9,8,7,255')"},
        {"a new size after its picture was read",
         "c.toDataURL();c.width=5;c.height=6;c.toDataURL();assert(c.getContext('webgpu')===x)"},
        {"a clone of it is a canvas of no kind",
         "var o=c.cloneNode(true);assert(o.getContext('2d')!==null&&c.getContext('2d')===null)"},
        {"out of the page and back", "c.remove();document.body.append(c);assert(c.getContext('webgpu')===x)"},
    };
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.url = "https://page.test/";
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
        dom_script(&f, "globalThis.c=document.createElement('canvas');c.id='bound';document.body.append(c);"
                       "globalThis.x=c.getContext('webgpu');", "webgpu readers: the canvas");
        uint64_t touches = os64_dom_canvas_touches(f.binding);
        char script[640];
        snprintf(script, sizeof(script), GPU_ASSERT "{%s}", kRows[i].script);
        dom_script(&f, script, kRows[i].name);
        os64_html_node_t *node = native_id(f.document->document, "bound");
        canvas_bitmap_t bitmap;
        check(node != NULL && !os64_dom_canvas_bitmap(f.binding, node, &bitmap), "webgpu readers: nothing to paint");
        if (i == 0 || i == 4)
            check(os64_dom_canvas_touches(f.binding) == touches, "webgpu readers: it is no canvas drawn on");
        fixture_free(&f);
    }
}

/* The collector: canvases and their contexts dropped after getContext keep
 * two records each, as a 2D one's do (a node's wrapper stays till its page
 * goes, DEBTS "Node collection beyond D6"), a collection walks them, and
 * the teardown accounts for them; a context held keeps its canvas, expandos
 * and all; and the navigator's objects are the same after a collection as
 * before it. */
static void wgpu_collector_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://page.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    JSRuntime *engine = JS_GetRuntime(gpu_context(&f));
    dom_script(&f, "document.createElement('canvas').getContext('webgpu');document.createElement('canvas').getContext('2d');"
                   "navigator.gpu.wgslLanguageFeatures.keys().next();", "webgpu collector: the family and the objects made");
    JS_RunGC(engine);
    size_t kept[2];
    for (int kind = 0; kind < 2; kind++) {
        size_t before = os64_dom_registry_count(f.binding);
        dom_script(&f, kind == 0 ? "globalThis.kind='2d'" : "globalThis.kind='webgpu'", "webgpu collector: a kind");
        dom_script(&f, "(()=>{for(var i=0;i<20;i++){var c=document.createElement('canvas');c.x=c.getContext(kind)}})()",
                   "webgpu collector: twenty dropped");
        JS_RunGC(engine);
        JS_RunGC(engine);
        kept[kind] = os64_dom_registry_count(f.binding) - before;
    }
    check(kept[0] == 40 && kept[1] == 40, "webgpu collector: a dropped canvas keeps what a 2D one does");
    dom_script(&f, "globalThis.held=(()=>{var c=document.createElement('canvas');c.mine=7;return c.getContext('webgpu')})();"
                   "globalThis.g=new WeakRef(navigator.gpu);globalThis.w=navigator.gpu.wgslLanguageFeatures",
               "webgpu collector: a context held alone");
    JS_RunGC(engine);
    JS_RunGC(engine);
    dom_script(&f, GPU_ASSERT "assert(held.canvas.mine===7&&held.canvas.getContext('webgpu')===held,'its canvas');"
                   "assert(g.deref()===navigator.gpu&&navigator.gpu.wgslLanguageFeatures===w,'the navigator\\'s');",
               "webgpu collector: what a held context keeps");
    fixture_free(&f);
}

/* A window whose frame has gone, its navigator.gpu held by the page:
 * requestAdapter's promise never settles, a refused ask still rejects,
 * and the other members answer as they did (Chrome 159's, WEBGPU.md). */
static void wgpu_retired_cases(void)
{
    CeFixture f;
    if (!authority_open(&f, OS64_JS_TEARDOWN_FATAL, 0)) {
        check(false, "webgpu retired: fixture");
        ce_close(&f);
        return;
    }
    realm_script(ce_realms[0],
        "globalThis.heard=[];globalThis.gpu=C.navigator.gpu;globalThis.set=gpu.wgslLanguageFeatures;"
        "gpu.requestAdapter().then(v=>heard.push('before '+v));", "webgpu retired: a frame's navigator.gpu");
    realm_script(ce_realms[0], GPU_ASSERT "assert(heard.join()==='before null',heard.join())",
                 "webgpu retired: a live frame's answers");
    realm_script(ce_realms[0], GPU_ASSERT
        "retireC();gpu.requestAdapter().then(v=>heard.push('after '+v),e=>heard.push('after '+e.name));"
        "gpu.requestAdapter(5).catch(e=>heard.push(e.name));"
        "assert(gpu.getPreferredCanvasFormat()==='bgra8unorm'&&gpu.wgslLanguageFeatures===set&&set.has('subgroup_id')&&"
        "[...set].length===set.size,'its other members');", "webgpu retired: asked once its frame has gone");
    realm_script(ce_realms[0], GPU_ASSERT "assert(heard.join()==='before null,TypeError',heard.join())",
                 "webgpu retired: the ask is never answered");
    ce_close(&f);
    /* tools/gpu_captures/chrome159_webgpu_detached.txt's rows. */
    if (!authority_open(&f, OS64_JS_TEARDOWN_FATAL, 0)) {
        check(false, "webgpu retired: a second fixture");
        ce_close(&f);
        return;
    }
    realm_script(ce_realms[0], GPU_ASSERT
        "var ask=C.GPU.prototype.requestAdapter,p=[ask.call(navigator.gpu),ask.call(navigator.gpu,5),"
        "ask.call(navigator.gpu,{powerPreference:'x'})];p.forEach(q=>q.catch(()=>{}));"
        "assert(p.map(q=>q instanceof Promise?'object':q instanceof C.Promise?'function':'?').join()==="
        "'object,function,function','whose promise')", "webgpu: a refused argument's promise is the function's realm's");
    ce_close(&f);
    if (!authority_open(&f, OS64_JS_TEARDOWN_FATAL, 0)) {
        check(false, "webgpu retired: a third fixture");
        ce_close(&f);
        return;
    }
    realm_script(ce_realms[0], GPU_ASSERT
        "globalThis.called=0;var nav=C.navigator,window3=C,hand=C.Function('parent.called++'),thrown='';"
        "retireC();var gpu=nav.gpu;"
        "assert(Object.prototype.toString.call(gpu)==='[object GPU]'&&nav.gpu===gpu&&"
        "gpu.wgslLanguageFeatures.size===13&&window3.GPU===undefined,'made after its frame has gone');"
        "try{navigator.gpu.wgslLanguageFeatures.forEach(hand)}catch(e){thrown=e.name}"
        "assert(thrown==='Error'&&called===0,'its function handed over: '+thrown+called)",
        "webgpu retired: navigator.gpu first read once its frame has gone");
    ce_close(&f);
}

/* What a page has changed by the time something is first made: the
 * iterators' tag is under the key the install read, and a message is the
 * page's whole text. */
static void wgpu_changed_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://page.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, GPU_ASSERT
        "var real=Symbol,read=0;Object.defineProperty(globalThis,'Symbol',{configurable:true,get(){read++;return {}}});"
        "var it=navigator.gpu.wgslLanguageFeatures.keys();"
        "assert(Object.prototype.toString.call(it)==='[object WGSLLanguageFeatures Iterator]'&&read===0&&"
        "it.next().value==='packed_4x8_integer_dot_product','read '+read);"
        "Object.defineProperty(globalThis,'Symbol',{value:real,configurable:true,writable:true,enumerable:false})",
        "webgpu: an iterator first made once Symbol is replaced");
    dom_script(&f, GPU_ASSERT
        "var e=new GPUPipelineError('a\\0b',{reason:'internal'}),d=new DOMException('c\\0d','e\\0f');"
        "assert(e.message==='a\\0b'&&d.message==='c\\0d'&&d.name==='e\\0f',JSON.stringify([e.message,d.message,d.name]))",
        "webgpu: a message with a NUL in it");
    fixture_free(&f);
}

/* Each of the engine's allocations refused in turn, a page a refusal: a
 * runtime keeps the first as its verdict, and a call that asks for the
 * verdict (one that rejects a promise, d_exception_catchable; one that
 * queues a task) then answers by it, so what lies past the asking is reached
 * only in a page that has had no refusal. The step runs once before the
 * refusal, so what a first use makes is not refused here. A refused step
 * leaves no exception behind it, and one that throws queues no task. */
static void engine_refusals(const os64_dom_options_t *options, const char *label, const char *step)
{
    size_t refused = 0;
    bool quiet = true, queued = false, done = false, answered = false;
    for (size_t cut = 1; cut < 4000 && !done; cut++) {
        DomFixture f = fixture_new(options);
        if (!fixture_ready(&f)) return;
        JSContext *ctx = gpu_context(&f);
        os64_js_outcome_t out;
        JS_SetInterruptHandler(JS_GetRuntime(ctx), NULL, NULL);
        char source[480];
        snprintf(source, sizeof(source), "(function(){return %s})", step);
        JSValue call = JS_Eval(ctx, source, strlen(source), "engine refusals", JS_EVAL_TYPE_GLOBAL);
        JS_FreeValue(ctx, JS_Call(ctx, call, JS_UNDEFINED, 0, NULL));
        while (os64_dom_message_next(f.binding) != UINT64_MAX && os64_dom_message_fire(f.binding, &out)) {}
        cut_arm(&engine_cut, attempts + cut);
        JSValue value = JS_Call(ctx, call, JS_UNDEFINED, 0, NULL);
        done = !cut_end(&engine_cut);
        if (!done) refused++;
        else answered = !JS_IsException(value) && !JS_IsUndefined(value);
        if (JS_IsException(value)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            queued = queued || os64_dom_message_next(f.binding) != UINT64_MAX;
        }
        quiet = quiet && !JS_HasException(ctx);
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, call);
        fixture_free(&f);
    }
    if (!done || !quiet || queued || !answered)
        fprintf(stderr, "%s: done %d quiet %d queued %d answered %d\n", label, done, quiet, queued, answered);
    check(done && quiet && !queued && answered, label);
    printf("%s %zu times\n", label, refused);
}

/* Each allocation refused in turn, the binding's and the engine's: a
 * refused step throws and leaves no exception behind it, and the step after
 * the last refusal answers as one never refused. One fixture a row and
 * side, since a step refused leaves nothing made; an object over
 * Function.prototype is held, as in gpu_sweep_cases. A step names the
 * global's names through globalThis: naming one alone would touch it when
 * the step is compiled. The runtime's interrupt is off: it stops every
 * script once an allocation of the engine's has been refused, whenever the
 * engine next asks it. A step that rejects has the engine's refusals a page
 * each (engine_refusals). */
static void wgpu_sweep_cases(void)
{
    static const char rejects[] = "a refused requestAdapter";
    static const struct { const char *name, *step; } kRows[] = {
        {"the family", "globalThis.GPUTexture"},
        {"every name of the family", "[globalThis.GPUBufferUsage,globalThis.GPUPipelineError].length"},
        {"navigator.gpu", "navigator.gpu"},
        {"the features", "[...navigator.gpu.wgslLanguageFeatures.entries()].length"},
        {"requestAdapter", "navigator.gpu.requestAdapter({powerPreference:'low-power'})"},
        {rejects, "navigator.gpu.requestAdapter(5)"},
        {"getContext", "document.createElement('canvas').getContext('webgpu',{alpha:1,colorSpace:'srgb'})"},
        {"GPUInternalError", "new globalThis.GPUInternalError('m').message"},
        {"GPUPipelineError", "new globalThis.GPUPipelineError('m',{reason:'internal'}).reason"},
        {"GPUUncapturedErrorEvent", "new globalThis.GPUUncapturedErrorEvent('t',{error:new globalThis.GPUInternalError('m')}).error"},
    };
    for (size_t row = 0; row < sizeof(kRows) / sizeof(kRows[0]); row++) {
        for (int side = 0; side < 2; side++) {
            os64_dom_options_t options = os64_dom_default_options();
            options.url = "https://page.test/";
            if (side != 0 && kRows[row].name == rejects) {
                engine_refusals(&options, "webgpu sweep: a refused requestAdapter, the engine's allocations refused",
                                kRows[row].step);
                continue;
            }
            DomFixture f = fixture_new(&options);
            if (!fixture_ready(&f)) return;
            JSContext *ctx = gpu_context(&f);
            JS_SetInterruptHandler(JS_GetRuntime(ctx), NULL, NULL);
            char source[320], label[160];
            snprintf(source, sizeof(source), "globalThis.held=Object.create(Function.prototype);(function(){return %s})",
                     kRows[row].step);
            JSValue step = JS_Eval(ctx, source, strlen(source), "webgpu sweep", JS_EVAL_TYPE_GLOBAL);
            size_t refused = 0;
            bool quiet = true, done = false;
            for (size_t cut = 1; cut < 60000 && !done; cut++) {
                if (side != 0) cut_arm(&engine_cut, attempts + cut);
                else cut_arm(&binding_cut, dom_attempts + cut);
                JSValue value = JS_Call(ctx, step, JS_UNDEFINED, 0, NULL);
                bool met = side != 0 ? cut_end(&engine_cut) : cut_end(&binding_cut);
                if (JS_IsException(value)) {
                    refused++;
                    JS_FreeValue(ctx, JS_GetException(ctx));
                } else if (met) refused++;
                quiet = quiet && !JS_HasException(ctx);
                JS_FreeValue(ctx, value);
                done = !met;
            }
            JSValue last = JS_Call(ctx, step, JS_UNDEFINED, 0, NULL);
            snprintf(label, sizeof(label), "webgpu sweep: %s, the %s's allocations refused", kRows[row].name,
                     side != 0 ? "engine" : "binding");
            if (!done || !quiet || JS_IsException(last)) {
                JSValue thrown = JS_GetException(ctx);
                const char *why = JS_ToCString(ctx, thrown);
                fprintf(stderr, "%s: done %d quiet %d last %d %s\n", label, done, quiet, JS_VALUE_GET_TAG(last),
                        why != NULL ? why : "?");
                JS_FreeCString(ctx, why);
                JS_FreeValue(ctx, thrown);
            }
            check(done && quiet && !JS_IsException(last) && !JS_IsUndefined(last), label);
            printf("%s %zu times\n", label, refused);
            JS_FreeValue(ctx, last);
            JS_FreeValue(ctx, step);
            check(gpu_family_whole(ctx), "webgpu sweep: the families are whole");
            fixture_free(&f);
        }
    }
}

static void dom_webgpu_cases(void)
{
    size_t length = 0, size = 0;
    char *capture = gpu_read(WGPU_CAPTURE, &length), *script = gpu_read(WGPU_SCRIPT, &size);
    check(capture != NULL && script != NULL, "webgpu: the capture and its page script are read");
    if (capture != NULL && script != NULL) {
        wgpu_answers_case("window", capture, length, script);
        wgpu_answers_case("worker", capture, length, script);
    }
    free(script);
    free(capture);
    wgpu_insecure_cases();
    wgpu_reader_cases();
    wgpu_collector_cases();
    wgpu_retired_cases();
    wgpu_changed_cases();
    wgpu_sweep_cases();
}
