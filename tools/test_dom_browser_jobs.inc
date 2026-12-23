/* Standalone callback composition must not depend on grouped document ownership.
 * Sample early and late binding allocation refusals on the new constructor. */
static void dom_browser_jobs_cases(void)
{
    size_t allocations=0, refused=0;
    for(unsigned cut=0;cut<12;cut++) {
        DomFixture f=fixture_base(0,0,64u<<20);
        os64_dom_options_t options=os64_dom_default_options();
        options.modern=true; options.shadow_trees=true; options.ranges=true;
        options.url="https://browser.test/";
        options.now_ms=p2b_now_ms; options.now_us=p2b_now_us;
        dom_attempts=0;
        cut_arm(&binding_cut, cut==0?0:cut<9?cut:allocations-(11-cut));
        os64_js_outcome_t out;
        f.binding=os64_dom_create_with_browser_jobs(f.runtime,f.document,f.state,&options,&out);
        if(cut==0)allocations=dom_attempts;
        cut_disarm(&binding_cut);
        if(cut) {
            if(!f.binding)refused++;
            check((f.binding!=NULL)==(out.status==OS64_JS_OK),
                  "browser DOM: sampled allocation result agrees with binding publication");
        }
        else {
            check(f.binding!=NULL,"browser DOM: composed standalone installation succeeds");
            if(f.binding) {
                const char *source="globalThis.seen=[];"
                  "let b=document.getElementById('box');"
                  "b.addEventListener('x',()=>seen.push('listener'));b.dispatchEvent(new Event('x'));"
                  "b.onclick=()=>seen.push('handler');b.dispatchEvent(new Event('click'));"
                  "new MutationObserver(()=>seen.push('observer')).observe(b,{attributes:true});b.setAttribute('data-x','1');"
                  "class C extends HTMLElement{connectedCallback(){seen.push('custom')}}customElements.define('x-job',C);"
                  "document.body.appendChild(document.createElement('x-job'));"
                  "document.createTreeWalker(b,NodeFilter.SHOW_ELEMENT,{acceptNode(){seen.push('filter');return NodeFilter.FILTER_ACCEPT}}).nextNode();"
                  "new ReadableStream({start(c){seen.push('stream');c.close()}});"
                  "queueMicrotask(()=>seen.push('micro'));setTimeout(()=>seen.push('timer'),0);";
                check(os64_js_run(f.runtime,source,strlen(source),"browser-dom",&out)==OS64_JS_OK,
                      "browser DOM: standalone callbacks capture and execute settings");
                check(os64_dom_timer_fire(f.binding,p2b_ms,&out),"browser DOM: timer delivery executes");
                source="for(const x of ['listener','handler','observer','custom','filter','stream','micro','timer'])"
                       "if(!seen.includes(x))throw Error(x)";
                check(os64_js_run(f.runtime,source,strlen(source),"browser-dom-check",&out)==OS64_JS_OK,
                      "browser DOM: callback families compose without a cluster");
            }
        }
        fixture_free(&f);
    }
    check(refused>=8,"browser DOM: mandatory early allocations refuse construction");
    printf("Browser DOM: sampled 11 of %zu binding allocation points\n",allocations);
}

/* reads(): how many times the host's clock has been read. */
static JSValue browser_clock_reads(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    return JS_NewInt64(ctx, (int64_t)dom_clock_reads);
}

/* A callback reached inside a call borrows it and reads no clock
 * (CONTRACT.md § Fast queries), whichever fast form invokes it: a listener
 * dispatched from script, a tree walker's filter and a stream's size
 * callback (the synchronous form), and a custom element's reaction (a
 * scheduled callback run inside the call). Each family's hundred callbacks
 * read the clock between the first's start and the last's: none of their
 * own, and one at most from the engine's interrupt handler, should its
 * 10000 polls fall due among theirs. Both ways yonder makes the binding:
 * the job policy alone, and with the frames switch on (a cluster, the
 * binding in its realm, a browsing context). */
static void dom_browser_jobs_clock_case(void)
{
    for(int frames=0;frames<2;frames++) {
    os64_js_config_t config=fixture_config();config.limits.memory_bytes=64u<<20;
    DomFixture f=fixture_configured(0,0,&config);
    os64_dom_options_t options=p2b_options("https://a.test/");
    os64_js_outcome_t out;
    os64_dom_cluster_t *cluster=NULL;
    os64_js_realm_t *realm=NULL;
    bool owned=false;
    if(frames) {
        const os64_dom_cluster_limits_t limits={64u<<20,16u<<20,8u<<20,256u<<20,128u<<20};
        cluster=os64_dom_cluster_create_with_browser_jobs(f.runtime,&limits,&out);
        realm=cluster?os64_js_primary_realm(f.runtime,OS64_JS_ABI_ID,&out):NULL;
        way_origin_t origin;
        way_origin_of("https://a.test/",0,&origin);
        /* The cluster's binding owns the document and the page state. */
        os64_dom_admission_t root=realm?os64_dom_create_in_realm_with_origin(cluster,realm,f.document,f.state,
            &options,&origin,&out):(os64_dom_admission_t){0};
        owned=root.binding!=NULL||root.consumed;
        f.binding=root.binding;
        if(f.binding&&!os64_dom_context_create(cluster,NULL,f.binding,NULL,"",&out).context)f.binding=NULL;
    }
    else f.binding=os64_dom_create_with_browser_jobs(f.runtime,f.document,f.state,&options,&out);
    check(f.binding!=NULL,frames?"browser DOM clock, frames on: binding and context created":"browser DOM clock: binding created");
    if(f.binding) {
        JSContext *ctx=os64_js_context(f.runtime,OS64_JS_ABI_ID,&out);
        JSValue global=JS_GetGlobalObject(ctx);
        check(JS_SetPropertyStr(ctx,global,"reads",JS_NewCFunction(ctx,browser_clock_reads,"reads",0))>=0,
              "browser DOM clock: counter installed");
        JS_FreeValue(ctx,global);
        const char *source="globalThis.marks={};function mark(k){(marks[k]=marks[k]||[]).push(reads())}"
          "const b=document.getElementById('box');"
          "for(let i=0;i<100;i++)b.addEventListener('x',()=>mark('listener'));b.dispatchEvent(new Event('x'));"
          "const list=b.appendChild(document.createElement('div'));"
          "for(let i=0;i<100;i++)list.appendChild(document.createElement('i'));"
          "const w=document.createTreeWalker(list,NodeFilter.SHOW_ELEMENT,{acceptNode(){mark('filter');return NodeFilter.FILTER_ACCEPT}});"
          "while(w.nextNode());"
          "new ReadableStream({start(c){for(let i=0;i<100;i++)c.enqueue(i)}},{highWaterMark:1e9,size(){mark('stream');return 1}});"
          "class C extends HTMLElement{connectedCallback(){mark('custom')}}customElements.define('x-clock',C);"
          "for(let i=0;i<100;i++)document.body.appendChild(document.createElement('x-clock'));"
          "globalThis.spans=['listener','filter','stream','custom'].map(k=>marks[k]&&marks[k].length===100?marks[k][99]-marks[k][0]:-1);";
        os64_js_status_t ran=frames?os64_js_realm_run(realm,source,strlen(source),"browser-clock",&out)
                                   :os64_js_run(f.runtime,source,strlen(source),"browser-clock",&out);
        check(ran==OS64_JS_OK,"browser DOM clock: the callbacks ran");
        const char *names[]={"listener","walker filter","stream size","custom element reaction"};
        global=JS_GetGlobalObject(ctx);
        JSValue spans=JS_GetPropertyStr(ctx,global,"spans");
        for(uint32_t i=0;i<4;i++) {
            JSValue span=JS_GetPropertyUint32(ctx,spans,i);int32_t n=-1;
            char message[128];
            snprintf(message,sizeof(message),"browser DOM clock%s: a borrowed %s reads the clock no times",
                     frames?", frames on":"",names[i]);
            check(JS_ToInt32(ctx,&n,span)==0&&n>=0&&n<=1,message);
            JS_FreeValue(ctx,span);
        }
        JS_FreeValue(ctx,spans);JS_FreeValue(ctx,global);
    }
    if(frames) {
        if(cluster)os64_dom_cluster_drain(cluster);
        os64_js_destroy(f.runtime);
        if(cluster)os64_dom_cluster_free(cluster);
        if(!owned) {
            os64_page_state_free(f.state);
            os64_html_document_free(f.document);
        }
        check(live==0&&dom_live==0&&!dom_allocations,"browser DOM clock, frames on: teardown returns every allocation");
    }
    else fixture_free(&f);
    }
}

/* A loop of `loop` (which counts its calls in `n`), run with a clock that
 * spends the budget in a few reads after `setup` ran with a still one, on
 * a binding of its own (`max_bytes` of heap, 0 for the default), stops at
 * the budget within a few thresholds' worth of calls when each call walks
 * `bytes` or more of declaration text: whatever ends a call, an answer, a
 * refused value or an exception, its walk is charged. */
static void style_work_stops(const char *setup, const char *loop, int32_t bytes, size_t max_bytes, const char *what)
{
    os64_js_config_t config=fixture_config();config.limits.memory_bytes=64u<<20;
    DomFixture f=fixture_configured(0,0,&config);
    os64_dom_options_t options=p2b_options("https://a.test/");
    if(max_bytes) options.max_bytes=max_bytes;
    os64_js_outcome_t out;
    char message[200];
    f.binding=os64_dom_create_with_browser_jobs(f.runtime,f.document,f.state,&options,&out);
    snprintf(message,sizeof(message),"style work: %s: binding created",what);
    check(f.binding!=NULL,message);
    if(f.binding) {
        JSContext *ctx=os64_js_context(f.runtime,OS64_JS_ABI_ID,&out);
        os64_js_status_t ran=os64_js_run(f.runtime,setup,strlen(setup),"style-work-setup",&out);
        if(ran!=OS64_JS_OK) fprintf(stderr,"style work: %s: setup: %s\n",what,out.message);
        snprintf(message,sizeof(message),"style work: %s: set up",what);
        check(ran==OS64_JS_OK,message);
        dom_clock_step=200000;
        ran=os64_js_run(f.runtime,loop,strlen(loop),"style-work-loop",&out);
        dom_clock_step=0;
        snprintf(message,sizeof(message),"style work: %s: stopped by the budget",what);
        check(ran!=OS64_JS_OK&&out.status==OS64_JS_LIMIT,message);
        JSValue global=JS_GetGlobalObject(ctx);
        JSValue nv=JS_GetPropertyStr(ctx,global,"n");int32_t n=-1;
        int32_t per=16384/bytes>0?16384/bytes:1;
        bool counted=JS_ToInt32(ctx,&n,nv)==0;
        snprintf(message,sizeof(message),
                 "style work: %s: stopped after %d calls of %d bytes or more (%d to a threshold)",what,n,bytes,per);
        check(counted&&n>=1&&n<=8*per,message);
        printf("Style work: %s: %d calls of %d bytes or more (%d to a threshold)\n",what,n,bytes,per);
        JS_FreeValue(ctx,nv);JS_FreeValue(ctx,global);
    }
    fixture_free(&f);
}

/* The work counter (internal.h § The work counter): a loop of inline style
 * reads reads the clock once for each D_WORK_CHECK bytes of declaration
 * text walked, not once a read; and with a clock that runs out the budget
 * in a few reads, a loop of them is stopped within a few thresholds' worth
 * of reads, as are loops of calls that end without an answer: sets the
 * reading refuses, sets carrying their own !important, sets refused at the
 * text's cap, and reads that fail. LEN is the style's text; the bounds
 * allow the engine's own interrupt handler a few reads of its own among
 * the loop's. */
static void dom_style_work_case(void)
{
    os64_js_config_t config=fixture_config();config.limits.memory_bytes=64u<<20;
    DomFixture f=fixture_configured(0,0,&config);
    os64_dom_options_t options=p2b_options("https://a.test/");
    os64_js_outcome_t out;
    f.binding=os64_dom_create_with_browser_jobs(f.runtime,f.document,f.state,&options,&out);
    check(f.binding!=NULL,"style work: binding created");
    if(f.binding) {
        JSContext *ctx=os64_js_context(f.runtime,OS64_JS_ABI_ID,&out);
        JSValue global=JS_GetGlobalObject(ctx);
        check(JS_SetPropertyStr(ctx,global,"reads",JS_NewCFunction(ctx,browser_clock_reads,"reads",0))>=0,
              "style work: counter installed");
        JS_FreeValue(ctx,global);
        const char *count="const st=document.getElementById('box').style;st.cssText='left: 1px; top: 2px; color: green';"
          "globalThis.len=st.cssText.length;let sink;const r0=reads();"
          "for(let i=0;i<20000;i++)sink=st.left;globalThis.spent=reads()-r0;";
        check(os64_js_run(f.runtime,count,strlen(count),"style-work",&out)==OS64_JS_OK,"style work: the reads ran");
        global=JS_GetGlobalObject(ctx);
        JSValue lv=JS_GetPropertyStr(ctx,global,"len"),sv=JS_GetPropertyStr(ctx,global,"spent");
        int32_t len=0,spent=-1;
        check(JS_ToInt32(ctx,&len,lv)==0&&JS_ToInt32(ctx,&spent,sv)==0&&len>0,"style work: the counts were kept");
        int32_t due=(int32_t)(20000u*(uint32_t)len/16384u);
        char message[160];
        snprintf(message,sizeof(message),"style work: 20000 reads of %d bytes read the clock %d times, about %d due",
                 len,spent,due);
        check(spent>=due&&spent<=due+8,message);
        JS_FreeValue(ctx,lv);JS_FreeValue(ctx,sv);JS_FreeValue(ctx,global);
        const char *stop="globalThis.n=0;for(;;){n++;sink=st.left}";
        dom_clock_step=200000;
        os64_js_status_t ran=os64_js_run(f.runtime,stop,strlen(stop),"style-work-stop",&out);
        dom_clock_step=0;
        check(ran!=OS64_JS_OK&&out.status==OS64_JS_LIMIT,"style work: a loop of reads is stopped by the budget");
        global=JS_GetGlobalObject(ctx);
        JSValue nv=JS_GetPropertyStr(ctx,global,"n");int32_t n=-1;
        int32_t per=16384/len;
        check(JS_ToInt32(ctx,&n,nv)==0&&n>=per&&n<=8*per,
              "style work: the loop stopped within a few thresholds' worth of reads");
        printf("Style work: 20000 reads of %d bytes read the clock %d times (%d due); "
               "a loop with the budget running out made %d reads (%d to a threshold)\n",len,spent,due,n,per);
        JS_FreeValue(ctx,nv);JS_FreeValue(ctx,global);
    }
    fixture_free(&f);
    const char *kilo="const st=document.getElementById('box').style;st.cssText='left:1px;top:2px;--p:'+'x'.repeat(1000);";
    style_work_stops(kilo,"globalThis.n=0;for(;;){n++;st.left='bogus'}",1000,0,"sets the reading refuses");
    style_work_stops(kilo,"globalThis.n=0;for(;;){n++;st.left='1px !important'}",1000,0,
                     "sets carrying their own !important");
    // Under the cap as written, the split of `border` takes it past.
    style_work_stops("const st=document.getElementById('box').style;"
        "st.cssText='--p:'+'x'.repeat(65400)+';border:1px solid red';"
        "try{st.borderTopColor='blue';throw Error('no refusal')}catch(e){if(e.name!=='QuotaExceededError')throw e}"
        "if(document.getElementById('box').getAttribute('style').length!==65425)throw Error('the refusal changed the text');",
        "globalThis.n=0;for(;;){n++;try{st.borderTopColor='blue'}catch(e){if(e.name!=='QuotaExceededError')throw e}}",
        65400,0,"sets refused at the text's cap");
    // A read whose answer, written from a shorthand into 512 bytes or more,
    // is heap the binding has no room left for.
    style_work_stops("const st=document.getElementById('box').style;"
        "st.cssText='animation:'+'a'.repeat(700)+' 1s';"
        "globalThis.keep=[];try{for(;;)keep.push(document.createElement('i'))}catch(e){}"
        "try{st.animationName;throw Error('the read answered')}catch(e){if(e.name!=='QuotaExceededError')throw e}",
        "globalThis.n=0;for(;;){n++;try{st.animationName}catch(e){if(e.name!=='QuotaExceededError')throw e}}",
        700,512*1024,"reads that fail");
}

static void dom_browser_jobs_budget_case(void)
{
    os64_js_config_t config=fixture_config();config.limits.memory_bytes=64u<<20;
    config.limits.jobs_per_turn=2;
    DomFixture f=fixture_configured(0,0,&config);
    os64_dom_options_t options=p2b_options("https://browser.test/");
    os64_js_outcome_t out;
    f.binding=os64_dom_create_with_browser_jobs(f.runtime,f.document,f.state,&options,&out);
    check(f.binding!=NULL,"browser DOM budget: binding created");
    if(f.binding) {
        const char *source="globalThis.cleaned=0;globalThis.reported=0;globalThis.followed=0;"
          "onerror=()=>{reported++;queueMicrotask(()=>followed++)};"
          "globalThis.reg=new FinalizationRegistry(()=>{cleaned++;queueMicrotask(()=>{});throw Error('cleanup')});"
          "let t={};t.self=t;reg.register(t,1);t=null";
        check(os64_js_run(f.runtime,source,strlen(source),"browser-budget",&out)==OS64_JS_OK,
              "browser DOM budget: cleanup and reporting configured");
        JSContext *ctx=os64_js_context(f.runtime,OS64_JS_ABI_ID,&out);
        JS_RunGC(JS_GetRuntime(ctx));JS_RunGC(JS_GetRuntime(ctx));
        check(os64_dom_finalization_task_fire(f.binding,&out)&&out.status==OS64_JS_LIMIT&&out.limit==OS64_JS_LIMIT_JOBS,
              "browser DOM budget: report microtask cannot renew cleanup budget");
        JSValue global=JS_GetGlobalObject(ctx);
        const char *names[]={"cleaned","reported","followed"};
        for(unsigned i=0;i<3;i++) {
            JSValue value=JS_GetPropertyStr(ctx,global,names[i]);int32_t n=-1;
            check(JS_ToInt32(ctx,&n,value)==0&&n==(i==2?0:1),
                  "browser DOM budget: cleanup and report run once before over-budget microtask refuses");
            JS_FreeValue(ctx,value);
        }
        JS_FreeValue(ctx,global);
    }
    fixture_free(&f);
}
