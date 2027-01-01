/* F3.14, WHAT A STORAGE EVENT COSTS (libdom/storage.c § THE STORAGE EVENT):
 * the binding's allocations and the cluster's lost events, which the frames
 * door cannot count. The windows are frame messages' (fm_open): the parent
 * A, its same-origin child C and the cross-origin child B, bindings 0, 2
 * and 1. What each window hears of a write is the door's to prove. */

static const char se_listen[] =
    "globalThis.storageHeard=[];addEventListener('storage',e=>storageHeard.push(e.key+'='+e.newValue));";

/* Every task `binding` has queued, run, failures allowed (a sweep's cut may
 * land in one): how many ran, and in `*failed` (when given) how many of
 * them failed. */
static unsigned se_drain_counted(os64_dom_t *binding, unsigned *failed)
{
    os64_js_outcome_t out;
    unsigned ran = 0;
    while (ran < 64 && os64_dom_message_fire(binding, &out)) {
        ran++;
        if (failed != NULL && out.status != OS64_JS_OK) ++*failed;
    }
    return ran;
}

static unsigned se_drain(os64_dom_t *binding)
{
    return se_drain_counted(binding, NULL);
}

/* `body` run in `writer`'s realm as one task, closed as a host closes one. */
static void se_task(CeFixture *f, unsigned writer, const char *body, const char *what)
{
    fm_script(ce_realms[writer], body, what);
    os64_js_outcome_t out;
    check(os64_dom_script_ended(f->bindings[writer], what, &out), what);
}

/* A write no window can hear allocates nothing for its events: B, whose
 * origin no other window has, writes a thousand keys with A and C
 * listening, at exactly the cost of C's thousand less the records C's make
 * for A (who does not listen, so the records end at the task's close and
 * queue nothing). Each writer's area is fresh and touched once first. */
static void se_no_peer_cases(void)
{
    CeFixture f;
    DBrowsingContext *c[5];
    if (!fm_open(&f, OS64_JS_TEARDOWN_FATAL, 0, c)) { check(false, "storage events: fixture"); ce_close(&f); return; }
    static const char thousand[] = "for(let i=0;i<1000;i++)localStorage.setItem('k'+i,'v'+i);";
    fm_script(ce_realms[0], se_listen, "storage events: A listens");
    fm_script(ce_realms[2], se_listen, "storage events: C listens");
    fm_script(ce_realms[1], "localStorage.length", "storage events: B's area made");
    uint64_t records = d_storage_records();
    size_t before = dom_attempts;
    se_task(&f, 1, thousand, "storage events: B writes a thousand keys");
    size_t lone = dom_attempts - before;
    check(d_storage_records() == records, "storage events: a write no window can hear makes no record");
    check(se_drain(f.bindings[0]) == 0 && se_drain(f.bindings[2]) == 0,
          "storage events: and no window of another origin is given a task");
    ce_close(&f);

    if (!fm_open(&f, OS64_JS_TEARDOWN_FATAL, 0, c)) { check(false, "storage events: fixture"); ce_close(&f); return; }
    fm_script(ce_realms[2], "localStorage.length", "storage events: C's area made");
    records = d_storage_records();
    before = dom_attempts;
    se_task(&f, 2, thousand, "storage events: C writes a thousand keys, A its peer, listening to nothing");
    size_t peered = dom_attempts - before;
    check(d_storage_records() - records == 1000, "storage events: a write A could hear makes a record");
    check(lone == peered - 1000, "storage events: B's writes cost what C's cost less their records");
    check(se_drain(f.bindings[0]) == 0 && fm_empty(f.bindings[0]),
          "storage events: a window that does not listen is given no task");
    ce_close(&f);
}

/* The records one task's writes hold on an area stop at twice the quota:
 * past it a write has no event, counted, and the next task's writes are
 * heard again. Five rewrites of a million characters fit (the first holds
 * no old value), the sixth and seventh do not, a short eighth does. */
static void se_cap_cases(void)
{
    CeFixture f;
    DBrowsingContext *c[5];
    if (!fm_open(&f, OS64_JS_TEARDOWN_FATAL, 0, c)) { check(false, "storage events: fixture"); ce_close(&f); return; }
    fm_script(ce_realms[0], se_listen, "storage events, cap: A listens");
    se_task(&f, 2,
            "for(const l of 'abcdefg')localStorage.setItem('x',l.repeat(1e6));localStorage.setItem('y','1');",
            "storage events, cap: C rewrites a million characters seven times in one task");
    check(f.cluster->storage_events_dropped == 2, "storage events, cap: the two past the cap are dropped and counted");
    check(se_drain(f.bindings[0]) == 6, "storage events, cap: the six within it are each A's task");
    fm_script(ce_realms[0],
              "assert(storageHeard.map(h=>h.slice(0,3)).join()==='x=a,x=b,x=c,x=d,x=e,y=1',storageHeard.join());"
              "storageHeard.length=0;",
              "storage events, cap: A hears the kept ones, in order");
    se_task(&f, 2, "localStorage.setItem('x','h'.repeat(1e6));", "storage events, cap: the next task rewrites again");
    check(se_drain(f.bindings[0]) == 1 && f.cluster->storage_events_dropped == 2,
          "storage events, cap: the next task's write is heard");
    ce_close(&f);
}

/* Every allocation a heard write makes, failed in turn, from the write to
 * the listener's event: a write whose record cannot be made throws and
 * changes nothing; a task that cannot be queued is counted; nothing is
 * kept in either case. */
static void se_sweep_cases(void)
{
    CeFixture f;
    DBrowsingContext *c[5];
    if (!fm_open(&f, OS64_JS_TEARDOWN_FATAL, 0, c)) { check(false, "storage events: fixture"); ce_close(&f); return; }
    fm_script(ce_realms[0], se_listen, "storage events, sweep: A listens");
    fm_script(ce_realms[2], "localStorage.setItem('warm','1')", "storage events, sweep: C's area made");
    os64_js_outcome_t out;
    os64_dom_script_ended(f.bindings[2], "warm", &out);
    se_drain(f.bindings[0]);
    bool reached = true;
    unsigned refused = 0, unqueued = 0, heard = 0;
    for (size_t at = 1; reached && at < 64; at++) {
        char body[256];
        snprintf(body, sizeof(body), "globalThis.caught='';try{localStorage.setItem('s%zu','v')}catch(e){caught=e.name}",
                 at);
        uint64_t lost = f.cluster->storage_events_unqueued;
        fm_script(ce_realms[0], "storageHeard.length=0;", "storage events, sweep: reset");
        cut_arm(&binding_cut, dom_attempts + at);
        fm_script(ce_realms[2], body, "storage events, sweep: C writes");
        os64_dom_script_ended(f.bindings[2], "sweep", &out);
        unsigned failed = 0;
        se_drain_counted(f.bindings[0], &failed);
        reached = cut_end(&binding_cut);
        char verdict[512];
        snprintf(verdict, sizeof(verdict),
                 "{const wrote=localStorage.getItem('s%zu');"
                 "globalThis.verdict=C.caught==='QuotaExceededError'?(wrote===null&&!storageHeard.length?'refused':'bad'):"
                 "C.caught!==''?'bad '+C.caught:wrote!=='v'?'bad value':"
                 "storageHeard.length===1&&storageHeard[0]==='s%zu=v'?'heard':!storageHeard.length?'silent':'bad heard';}",
                 at, at);
        fm_script(ce_realms[0], verdict, "storage events, sweep: the verdict");
        JSValue global = JS_GetGlobalObject(ce_contexts[0]);
        JSValue v = JS_GetPropertyStr(ce_contexts[0], global, "verdict");
        const char *text = JS_ToCString(ce_contexts[0], v);
        /* Silent is a lost event only when the flush counted it or A's
         * task failed: a write made with no record would be silent too. */
        bool lost_task = f.cluster->storage_events_unqueued == lost + 1;
        bool silent = text && !strcmp(text, "silent") && (lost_task || failed == 1);
        if (text && !strcmp(text, "refused")) refused++;
        else if (text && !strcmp(text, "heard")) heard++;
        else if (silent && lost_task) unqueued++;
        check(text && (!strcmp(text, "refused") || !strcmp(text, "heard") || silent),
              "storage events, sweep: each cut refuses the write, or loses the event, or is heard");
        if (text) JS_FreeCString(ce_contexts[0], text);
        JS_FreeValue(ce_contexts[0], v);
        JS_FreeValue(ce_contexts[0], global);
    }
    check(!reached, "storage events, sweep: a cut past the last allocation is reached by none");
    check(refused > 0 && unqueued > 0 && heard > 0,
          "storage events, sweep: the record's refusal, the task's and the event heard were each met");
    ce_close(&f);
}

/* A cluster of a page made with the Modern Web's objects and a same-origin
 * frame made without them (fm_open's mode 4: C has no Storage and no
 * StorageEvent): C listens for `storage` and hears nothing of A's write,
 * no record is made for it, and no task is queued to it. */
static void se_mixed_cases(void)
{
    CeFixture f;
    DBrowsingContext *c[5];
    if (!fm_open(&f, OS64_JS_TEARDOWN_FATAL, 4, c)) { check(false, "storage events, mixed: fixture"); ce_close(&f); return; }
    fm_script(ce_realms[2],
              "assert(!('localStorage' in window)&&!('StorageEvent' in window),'C has neither');"
              "globalThis.storageHeard=[];addEventListener('storage',e=>storageHeard.push(e.key));",
              "storage events, mixed: C, made without them, listens");
    uint64_t records = d_storage_records();
    se_task(&f, 0, "localStorage.setItem('mixed','1');", "storage events, mixed: A writes");
    check(d_storage_records() == records, "storage events, mixed: no record for a window that cannot hear");
    check(se_drain(f.bindings[2]) == 0 && fm_empty(f.bindings[2]), "storage events, mixed: and no task for it");
    fm_script(ce_realms[2], "assert(storageHeard.length===0,storageHeard.join());",
              "storage events, mixed: C heard nothing");
    ce_close(&f);
}

static void dom_storage_events_cases(void)
{
    se_mixed_cases();
    se_no_peer_cases();
    se_cap_cases();
    se_sweep_cases();
}
