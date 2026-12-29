/* NOTIFICATIONS, WHERE THE ANSWER IS NO (libdom/notification.c;
 * NOTIFICATION.md). The page script that was run in a Chrome 159 whose
 * person has blocked notifications (tools/notification_captures) is run in
 * a window and a worker, secure and not, and its rows held to Chrome's
 * (test_dom_answers.inc). Then what the capture cannot show: a page left
 * with its tasks waiting, a frame and a sandboxed one, a window whose frame
 * has gone, the collector, addresses at their limits, and each allocation
 * refused in turn. */

/* The rows where yonder's answer is not the capture's, and what it is. */
static const AnswerDiffers kNoteDiffer[] = {
    /* The engine's words for a constructor called without `new`. */
    {NULL, "Notification(t)", "throws TypeError: must be called with new"},
    /* An unsigned long long past what a signed one holds, by WebIDL; Chrome
     * answers 2^63 for every one of them. */
    {NULL, "timestamp -1", "number 18446744073709552000"},
    {NULL, "timestamp -2", "number 18446744073709552000"},
    /* new.target with no prototype of its own: the interface's, by WebIDL,
     * as Firefox has it. */
    {NULL, "made by Reflect over no prototype", "string its own"},
    /* structuredClone's words (clone.c). */
    {NULL, "cloned", "throws DataCloneError(25): That object cannot be cloned"},
    {NULL, "data a function", "throws DataCloneError(25): A function cannot be cloned"},
    {NULL, "data a symbol", "throws DataCloneError(25): A Symbol cannot be cloned"},
    /* An event has no toStringTag of its own (DEBTS.md, "An event says
     * [object Object]"), and a worker's no `composed`. */
    {"window", "heard", "error,[object Object],true,false,false,false,true,true,2,true > onerror 1 true"},
    {"worker", "heard", "error,[object Object],true,false,false,,true,true,2,true > onerror 1 true"},
    /* The capture's worker is a blob:'s, against which no relative address
     * parses; this one has an address of its own. */
    {"worker", "icon", "string ORIGIN/a.png,ORIGIN/a.png,,,data:,x,ORIGIN/b.png"},
    {"worker", "badge", "string ORIGIN/a.png,ORIGIN/a.png,,,data:,x,ORIGIN/b.png"},
    {"worker", "image", "string ORIGIN/a.png,ORIGIN/a.png,,,data:,x,ORIGIN/b.png"},
};

/* A page left with its error or its answer waiting: the queue goes with the
 * page, what waited in it is released unheard, and nothing runs. (A page
 * that is left is not kept: going back loads it anew, so no task can wait
 * in one that is not shown.) */
static void note_left_cases(void)
{
    static const struct { const char *name, *script; unsigned waits; } kRows[] = {
        {"an error", "new Notification('t',{data:{a:1},vibrate:[1]}).onerror=heard", 1},
        {"an answer", "Notification.requestPermission(heard).then(heard)", 1},
        {"an answer with no callback", "Notification.requestPermission().then(heard)", 1},
        {"each, twice", "for(var i=0;i<2;i++){new Notification('t').onerror=heard;Notification.requestPermission(heard)}", 4},
    };
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++) {
        for (int left = 0; left < 2; left++) {
            char label[160];
            os64_js_outcome_t out;
            p2b_ms = 100;
            os64_dom_options_t options = p2b_options("https://page.test/");
            DomFixture f = fixture_new(&options);
            if (!fixture_ready(&f)) return;
            dom_script(&f, "globalThis.times=0;globalThis.heard=()=>{times++};", "notification left: the page");
            dom_script(&f, kRows[i].script, "notification left: what waits");
            snprintf(label, sizeof(label), "notification left: %s waits", kRows[i].name);
            check(os64_dom_message_next(f.binding) != UINT64_MAX, label);
            if (left) {
                os64_dom_drain(f.binding);
                snprintf(label, sizeof(label), "notification left: %s goes with its page", kRows[i].name);
                check(!os64_dom_message_fire(f.binding, &out) && os64_dom_message_next(f.binding) == UINT64_MAX, label);
            } else {
                unsigned ran = 0;
                while (ran < 16 && os64_dom_message_fire(f.binding, &out)) ran++;
                snprintf(label, sizeof(label), "notification left: %s, a task each, where the page stays", kRows[i].name);
                check(ran == kRows[i].waits, label);
                dom_script(&f, GPU_ASSERT "assert(times>0,'heard')", "notification left: and is heard");
            }
            fixture_free(&f);
        }
    }
}

/* Every window and frame has its own, a sandboxed frame of an opaque origin
 * too, and each is told no; and the page's hold on a frame's Notification
 * once that frame has gone: nothing is made and nothing asked, and what
 * waited is never heard. */
static void note_frame_cases(void)
{
    CeFixture f;
    os64_js_outcome_t out;
    if (!authority_open(&f, OS64_JS_TEARDOWN_FATAL, 0)) {
        check(false, "notification frames: fixture");
        ce_close(&f);
        return;
    }
    for (unsigned i = 0; i < 5; i++) {
        realm_script(ce_realms[i],
            "globalThis.heard=[];Notification.requestPermission(p=>heard.push('callback '+p)).then(p=>heard.push('promise '+p));"
            "globalThis.n=new Notification('t');n.onerror=e=>heard.push('error '+(e.target===n));heard.push(Notification.permission);",
            "notification frames: a frame asks");
        for (int k = 0; k < 8 && os64_dom_message_fire(f.bindings[i], &out); k++) {}
        realm_script(ce_realms[i], GPU_ASSERT
            "assert(heard.join()==='denied,callback denied,promise denied,error true',heard.join())",
            "notification frames: a frame is told no");
    }
    realm_script(ce_realms[0], GPU_ASSERT
        "assert(C.Notification!==Notification&&new C.Notification('t') instanceof C.Notification,'its own');"
        "globalThis.gone=[];globalThis.N=C.Notification;globalThis.theirs=C.eval('(function(){})');"
        "N.requestPermission(p=>gone.push(p)).then(p=>gone.push(p));new N('t').onerror=()=>gone.push('error');"
        "globalThis.kept=new N('kept');retireC();var e;"
        "try{new N('t')}catch(x){e=x}"
        "assert(e&&e.message==='Illegal invocation.'&&e.name==='TypeError',String(e));"
        "assert(N.permission==='denied'&&N.maxActions===2&&N.requestPermission()===undefined&&kept.title==='kept','the rest');",
        "notification frames: a window whose frame has gone");
    for (int k = 0; k < 8 && os64_dom_message_fire(f.bindings[2], &out); k++) {}
    realm_script(ce_realms[0], GPU_ASSERT "assert(gone.length===0,gone.join());"
        "globalThis.after=[];Notification.requestPermission(theirs).then(p=>after.push(p));",
        "notification frames: what waited there is never heard");
    for (int k = 0; k < 8 && os64_dom_message_fire(f.bindings[0], &out); k++) {}
    realm_script(ce_realms[0], GPU_ASSERT "assert(after.join()==='denied',after.join())",
                 "notification frames: a callback of a window that has gone is as none");
    ce_close(&f);
}

/* The collector: one nobody holds lives till its error is told, and goes
 * after it, listeners and all; one the page holds keeps its data. */
static void note_collector_cases(void)
{
    p2b_ms = 100;
    os64_dom_options_t options = p2b_options("https://page.test/");
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    JSRuntime *engine = JS_GetRuntime(gpu_context(&f));
    os64_js_outcome_t out;
    dom_script(&f, "globalThis.told=0;(()=>{var n=new Notification('t',{data:{a:1}});n.self=n;"
                   "n.addEventListener('error',()=>{told+=n.data.a});globalThis.w=new WeakRef(n)})();"
                   "globalThis.held=new Notification('h',{data:{b:2}});held.mine=7;", "notification collector: one dropped, one held");
    JS_RunGC(engine);
    dom_script(&f, GPU_ASSERT "assert(w.deref()!==undefined,'waiting')", "notification collector: it waits for its error");
    size_t registry = os64_dom_registry_count(f.binding);
    for (int i = 0; i < 8 && os64_dom_message_fire(f.binding, &out); i++) {}
    JS_RunGC(engine);
    JS_RunGC(engine);
    dom_script(&f, GPU_ASSERT "assert(told===1&&w.deref()===undefined,'told, then gone');"
                   "assert(held.data.b===2&&held.mine===7,'the held one')", "notification collector: told, and gone");
    check(os64_dom_registry_count(f.binding) <= registry, "notification collector: nothing of it is retained");
    fixture_free(&f);
}

/* An address is read against the page's base as it is when the page makes
 * the object, and one longer than an address here may be is "", as one that
 * does not parse. */
static void note_address_cases(void)
{
    p2b_ms = 100;
    os64_dom_options_t options = p2b_options("https://page.test/dir/page");
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, GPU_ASSERT
        "var icon=v=>new Notification('t',{icon:v}).icon;"
        "assert(icon('a.png')==='https://page.test/dir/a.png','the page\\'s');"
        "var b=document.createElement('base');b.href='https://other.test/x/';document.head.append(b);"
        "var n=new Notification('t',{icon:'a.png',badge:'../b',image:'?c'});"
        "assert(n.icon==='https://other.test/x/a.png'&&n.badge==='https://other.test/b'&&n.image==='https://other.test/x/?c',n.icon);"
        "b.remove();assert(n.icon==='https://other.test/x/a.png','it does not move with the base');"
        "assert(icon('data:,'+'x'.repeat(4000)).length===4006,'a long one');"
        "assert(icon('data:,'+'x'.repeat(20000))==='','one past the limit');",
        "notification: its addresses");
    fixture_free(&f);
}

/* Each allocation refused in turn, the binding's and the engine's: a
 * refused step throws, leaves no exception behind it and queues no task,
 * and the step after the last refusal answers as one never refused. The
 * runtime's interrupt is off, as in wgpu_sweep_cases. */
static void note_sweep_cases(void)
{
    static const struct { const char *name, *step; } kRows[] = {
        {"the constructor", "new globalThis.Notification('t',{actions:[],badge:'/b',body:'x',data:{a:[1]},dir:'rtl',icon:'/i',"
                            "image:'/m',lang:'fr',renotify:1,tag:'g',timestamp:5,vibrate:[1,2,3]}).vibrate.length"},
        {"a refused constructor", "(()=>{try{new globalThis.Notification('t',{actions:[{action:'a'}]})}catch(e){"
                                  "if(!/title/.test(e.message))throw e;return 1}})()"},
        {"requestPermission", "globalThis.Notification.requestPermission(function(){}).then"},
        {"a refused requestPermission", "globalThis.Notification.requestPermission(5).then"},
    };
    for (size_t row = 0; row < sizeof(kRows) / sizeof(kRows[0]); row++) {
        for (int side = 0; side < 2; side++) {
            p2b_ms = 100;
            os64_dom_options_t options = p2b_options("https://page.test/");
            DomFixture f = fixture_new(&options);
            if (!fixture_ready(&f)) return;
            JSContext *ctx = gpu_context(&f);
            JS_SetInterruptHandler(JS_GetRuntime(ctx), NULL, NULL);
            os64_js_outcome_t out;
            char source[480], label[160];
            snprintf(source, sizeof(source), "globalThis.held=Object.create(Function.prototype);(function(){return %s})",
                     kRows[row].step);
            JSValue step = JS_Eval(ctx, source, strlen(source), "notification sweep", JS_EVAL_TYPE_GLOBAL);
            size_t refused = 0;
            bool quiet = true, queued = false, done = false;
            for (size_t cut = 1; cut < 60000 && !done; cut++) {
                if (side != 0) cut_arm(&engine_cut, attempts + cut);
                else cut_arm(&binding_cut, dom_attempts + cut);
                JSValue value = JS_Call(ctx, step, JS_UNDEFINED, 0, NULL);
                bool met = side != 0 ? cut_end(&engine_cut) : cut_end(&binding_cut);
                bool threw = JS_IsException(value);
                if (threw) JS_FreeValue(ctx, JS_GetException(ctx));
                if (met) refused++;
                quiet = quiet && !JS_HasException(ctx);
                queued = queued || (threw && os64_dom_message_next(f.binding) != UINT64_MAX);
                JS_FreeValue(ctx, value);
                for (int i = 0; i < 4 && os64_dom_message_fire(f.binding, &out); i++) {}
                done = !met;
            }
            JSValue last = JS_Call(ctx, step, JS_UNDEFINED, 0, NULL);
            snprintf(label, sizeof(label), "notification sweep: %s, the %s's allocations refused", kRows[row].name,
                     side != 0 ? "engine" : "binding");
            if (!done || !quiet || queued || JS_IsException(last)) {
                JSValue thrown = JS_GetException(ctx);
                const char *why = JS_ToCString(ctx, thrown);
                fprintf(stderr, "%s: done %d quiet %d queued %d last %d %s\n", label, done, quiet, queued,
                        JS_VALUE_GET_TAG(last), why != NULL ? why : "?");
                JS_FreeCString(ctx, why);
                JS_FreeValue(ctx, thrown);
            }
            check(done && quiet && !queued && !JS_IsException(last) && !JS_IsUndefined(last), label);
            printf("%s %zu times\n", label, refused);
            JS_FreeValue(ctx, last);
            JS_FreeValue(ctx, step);
            fixture_free(&f);
        }
    }
}

/* And in the tasks themselves, a page a refusal: whatever is refused, the
 * task ends, the page's storage is accounted for (fixture_free), and with
 * nothing refused both are heard. */
static void note_task_sweep_cases(void)
{
    for (int side = 0; side < 2; side++) {
        size_t refused = 0;
        bool done = false;
        for (size_t cut = 1; cut < 400 && !done; cut++) {
            p2b_ms = 100;
            os64_dom_options_t options = p2b_options("https://page.test/");
            DomFixture f = fixture_new(&options);
            if (!fixture_ready(&f)) return;
            os64_js_outcome_t out;
            dom_script(&f, "globalThis.heard=[];new Notification('t').onerror=()=>heard.push('error');"
                           "Notification.requestPermission(p=>{heard.push(p)}).then(p=>heard.push(p));",
                       "notification tasks: both asked");
            if (side != 0) cut_arm(&engine_cut, attempts + cut);
            else cut_arm(&binding_cut, dom_attempts + cut);
            for (int i = 0; i < 4 && os64_dom_message_fire(f.binding, &out); i++) {}
            bool met = side != 0 ? cut_end(&engine_cut) : cut_end(&binding_cut);
            if (met) refused++;
            else {
                dom_script(&f, GPU_ASSERT "assert(heard.join()==='error,denied,denied',heard.join())",
                           "notification tasks: both heard");
                done = true;
            }
            fixture_free(&f);
        }
        check(done, "notification tasks: the sweep ends");
        printf("notification tasks: the %s's allocations refused %zu times\n", side != 0 ? "engine" : "binding", refused);
    }
}

static void dom_notification_cases(void)
{
    static const AnswersRun run = {
        "notification", "tools/notification_captures/chrome159_blocked.txt",
        "tools/notification_captures/notification_answers.js", "notification_answers", 190,
        kNoteDiffer, sizeof(kNoteDiffer) / sizeof(kNoteDiffer[0])};
    static const char *const urls[] = {"https://page.test/", "http://page.test/", NULL};
    answers_run(&run, urls);
    note_left_cases();
    note_frame_cases();
    note_collector_cases();
    note_address_cases();
    note_sweep_cases();
    note_task_sweep_cases();
}
