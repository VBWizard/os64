/* A PAGE SCRIPT'S ANSWERS HELD TO CHROME'S. A capture is made by one page
 * script, which asks a realm its questions and hands back its rows,
 * realm|question|answer; Chrome's are kept beside it. Here the same script
 * runs in a window's binding or a worker's under Chrome's agent, its rows
 * are held to the capture's one for one, and every row where yonder's
 * answer is another is named with that answer: one named that is none any
 * more fails too, as does a row on one side alone. */

/* A NULL realm is every realm. */
typedef struct { const char *realm, *question, *ours; } AnswerDiffers;
typedef struct {
    const char *label, *capture, *script;
    const char *function;            /* the script's, called with the realm and what takes the rows */
    int rows;                        /* fewer in a realm of the capture is a capture misread */
    const AnswerDiffers *differs;
    size_t differ_count;
} AnswersRun;

/* Runs in the page: `capture`, `differ` (question to answer), `rows` and
 * `realm` on the global, the answers in `answered`. */
static const char kAnswersCompare[] = GPU_ASSERT
    "var want={},got={},bad=[];"
    "capture.split('\\n').forEach(l=>{var p=l.split('|');if(p[0]===realm)want[p[1]]=p.slice(2).join('|')});"
    "answered.forEach(l=>{var p=l.split('|');got[p[1]]=p.slice(2).join('|')});"
    "for(var q in differ){if(want[q]===differ[q])bad.push(q+': named as a difference and is none');want[q]=differ[q]}"
    "for(var q in want)if(got[q]!==want[q])bad.push(q+'\\n  ours   '+got[q]+'\\n  wanted '+want[q]);"
    "for(var q in got)if(!(q in want))bad.push(q+': no row of the capture\\'s');"
    "assert(Object.keys(want).length>=rows,'the capture has its rows');"
    "bad.join('\\n')";

/* The binding's own tasks, each kind in its number's order, up to `until`
 * on the host's clock. */
static void answers_pump(os64_dom_t *dom, uint64_t until)
{
    os64_js_outcome_t out;
    for (int i = 0; i < 512; i++) {
        uint64_t number, next = os64_dom_timer_next(dom);
        os64_dom_task_t due = os64_dom_task_due(dom, p2b_ms, &number);
        if (due == OS64_DOM_TASK_MESSAGE) os64_dom_message_fire(dom, &out);
        else if (due == OS64_DOM_TASK_TIMER) os64_dom_timer_fire(dom, p2b_ms, &out);
        else if (next > p2b_ms && next <= until) p2b_ms = next;
        else return;
    }
}

static void answers_case(const AnswersRun *run, const char *url, bool worker, const char *capture, size_t length,
                         const char *script)
{
    const char *realm = worker ? "worker" : "window";
    char label[160];
    DomFixture f = {0};
    os64_js_outcome_t out;
    p2b_ms = 100;
    /* A script that asks one question after another does all of it in the
     * jobs of the turn it was called in. */
    os64_js_config_t config = fixture_config();
    config.limits.jobs_per_turn = 100000;
    config.limits.execution_ms = 20000;
    if (worker) {
        os64_dom_options_t options = worker_options_for_test();
        options.url = url;
        os64_dom_worker_settings_t settings = {&options, "", 0, OS64_DOM_NO_LINK, !strncmp(url, "https:", 6)};
        f.runtime = create_fixture(&config);
        f.binding = os64_dom_create_worker(f.runtime, &settings, &out);
        check(f.binding != NULL, "answers: a worker's binding");
    } else {
        os64_dom_options_t options = p2b_options(url);
        options.shadow_trees = options.ranges = true;
        f = fixture_configured(0, 0, &config);
        if (f.runtime != NULL && f.state != NULL)
            f.binding = os64_dom_create(f.runtime, f.document, f.state, &options, &out);
        if (!fixture_ready(&f)) return;
    }
    if (f.binding != NULL) {
        chrome_agent = GPU_AGENT;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        dom_script(&f, script, run->script);
        char start[160];
        snprintf(start, sizeof(start), "var realm='%s',rows=%d,answered=[];%s(realm,function(r){answered=r});",
                 realm, run->rows, run->function);
        dom_script(&f, start, run->function);
        answers_pump(f.binding, p2b_ms + 1000);
        JSContext *ctx = gpu_context(&f);
        JSValue global = JS_GetGlobalObject(ctx), differ = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, global, "capture", JS_NewStringLen(ctx, capture, length));
        for (size_t i = 0; i < run->differ_count; i++)
            if (run->differs[i].realm == NULL || !strcmp(run->differs[i].realm, realm))
                JS_SetPropertyStr(ctx, differ, run->differs[i].question, JS_NewString(ctx, run->differs[i].ours));
        JS_SetPropertyStr(ctx, global, "differ", differ);
        JS_FreeValue(ctx, global);
        JSValue differs = JS_Eval(ctx, kAnswersCompare, strlen(kAnswersCompare), "answers: compare", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(differs)) differs = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, differs);
        if (text == NULL || *text)
            fprintf(stderr, "%s: the rows of a %s at %s that differ:\n%s\n", run->label, realm, url, text ? text : "?");
        snprintf(label, sizeof(label), "%s: a %s at %s answers as Chrome's", run->label, realm, url);
        check(text != NULL && !*text, label);
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, differs);
    }
    if (worker) worker_fixture_free(&f);
    else fixture_free(&f);
}

/* A window and a worker at each of `urls`, a list that ends in NULL. */
static void answers_run(const AnswersRun *run, const char *const *urls)
{
    size_t length = 0, size = 0;
    char *capture = gpu_read(run->capture, &length), *script = gpu_read(run->script, &size);
    check(capture != NULL && script != NULL, "answers: the capture and its page script are read");
    for (int i = 0; capture != NULL && script != NULL && urls[i] != NULL; i++)
        for (int worker = 0; worker < 2; worker++) answers_case(run, urls[i], worker != 0, capture, length, script);
    free(script);
    free(capture);
}
