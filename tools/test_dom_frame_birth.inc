/* WHAT A FRAME'S WINDOW IS BORN WITH (IFRAME.md F.19): the installation's
 * `birth` gives a child's realm a console of its own, writing where the
 * page's lines go, and Intl when the host asks for it, before the binding is
 * installed, so the child's first script finds both. Each child is made the
 * two ways a host makes one: from the host with no script running (the
 * parser's frame, a navigation's new realm), and from inside the parent's
 * script (a frame a script inserts), which borrows the parent's turn. The
 * engine half (what an install refused part way leaves) is the engine
 * sweep's here; the binding's native sweeps run with a birth given
 * (test_dom_child_install.inc). */

/* A parent page born as a host would make it, its console and Intl given
 * through the runtime's own installers before the cluster exists; the
 * child's birth copies it. */
static bool birth_open(ChildInstallFixture *f, int policy, bool modern, size_t engine_cap)
{
    memset(f,0,sizeof(*f));
    os64_js_config_t config=fixture_config(); config.limits.memory_bytes=engine_cap;
    os64_js_outcome_t out;
    check(os64_js_create_with_teardown(&config,policy,OS64_JS_ABI_ID,&f->runtime,&out)==OS64_JS_OK,
          "frame birth: runtime created");
    if (!f->runtime) return false;
    f->installation.birth=(os64_dom_realm_birth_t){OS64_JS_OUTPUT_CONSOLE,1,modern?OS64_JS_LOCALE:NULL};
    check(os64_js_install_output(f->runtime,1,OS64_JS_OUTPUT_CONSOLE,&out)==OS64_JS_OK &&
          (!modern || os64_js_install_intl(f->runtime,OS64_JS_LOCALE,&out)==OS64_JS_OK),
          "frame birth: the page's realm born first");
    os64_dom_cluster_limits_t limits={64u<<20,16u<<20,8u<<20,256u<<20,128u<<20};
    f->cluster=os64_dom_cluster_create(f->runtime,&limits,&out);
    f->parent=os64_js_primary_realm(f->runtime,OS64_JS_ABI_ID,&out);
    f->options=p2b_options("https://a.test/"); f->options.modern=modern;
    f->options.shadow_trees=true; f->options.ranges=true;
    DomFixture doc=child_install_document();
    os64_dom_admission_t a=os64_dom_create_in_realm(f->cluster,f->parent,doc.document,doc.state,&f->options,&out);
    f->binding=a.binding;
    if (!a.consumed) { os64_page_state_free(doc.state); os64_html_document_free(doc.document); }
    check(a.binding && a.consumed,"frame birth: parent installed");
    f->installation.engine_headroom=OS64_DOM_CHILD_ENGINE_HEADROOM;
    f->installation.now_ms=2000; f->installation.now_us=2000000;
    f->installation.timing.origin_us=1000000;
    f->installation.timing.origin_epoch_us=1234000000;
    for (unsigned i=0;i<OS64_DOM_TIMING_COUNT;++i) f->installation.timing.at[i]=OS64_DOM_TIMING_NOT_YET;
    return f->binding!=NULL;
}

static bool birth_output_has(const char *text)
{
    size_t n=strlen(text);
    for (size_t i=0;i+n<=output_len;++i) if (!memcmp(output+i,text,n)) return true;
    return false;
}

/* What a child's scripts read, and what its console writes. `name` is the
 * global the parent sees it by. */
static void birth_child_reads(ChildInstallFixture *f, os64_dom_child_t child, bool modern, const char *name)
{
    char script[1024];
    snprintf(script,sizeof(script),STORAGE_ASSERT
        "assert(typeof console==='object'&&typeof console.log==='function','console');"
        "const log=console.log.bind(console);log('frame birth %s');"
        "assert(typeof Intl===%s,'Intl '+typeof Intl);"
        "%s"
        "console.count('k');console.time('t');",
        name,modern?"'object'":"'undefined'",
        modern?"assert(new Intl.NumberFormat('en-US').format(1234.5)==='1,234.5','NumberFormat');":"");
    char line[64];
    snprintf(line,sizeof(line),"frame birth %s\n",name);
    output_len=0;
    realm_script(child.realm,script,"frame birth: a child's console and Intl are there at its first script");
    check(birth_output_has(line),"frame birth: a child's console.log reaches the page's output");
    check(birth_output_has("k: 1\n"),"frame birth: a child's counts are its own");
    child_install_publish(f,child,name);
    snprintf(script,sizeof(script),STORAGE_ASSERT
        "assert(%s.console!==console,'console identity');"
        "assert(Object.getPrototypeOf(%s.console.log)===%s.Function.prototype,'console realm');"
        "assert(%s.Intl===undefined||%s.Intl!==Intl,'Intl identity');",
        name,name,name,name,name);
    realm_script(f->parent,script,"frame birth: a child's console and Intl are not the page's");
    /* The group the page opens does not indent the child, and the child's
     * count and timer do not meet the page's. */
    output_len=0;
    realm_script(f->parent,"console.countReset('k');console.group('g');console.count('k');console.count('k');",
                 "frame birth: the page's group");
    snprintf(script,sizeof(script),"console.log('%s inside');console.count('k');console.timeEnd('t');",name);
    realm_script(child.realm,script,"frame birth: the child's lines during the page's group");
    realm_script(f->parent,"console.groupEnd();","frame birth: the page's group ends");
    snprintf(line,sizeof(line),"\n%s inside\n",name);
    check(birth_output_has(line),"frame birth: the page's group depth is not the child's");
    check(birth_output_has("  k: 2\n") && birth_output_has(" inside\nk: 2\n"),
          "frame birth: the page's count and the child's each count their own");
    check(birth_output_has("\nt: "),"frame birth: the child's timer is its own");
}

static JSValue birth_nested(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    os64_js_outcome_t out;
    ChildInstallFixture *f=child_install_current;
    f->child=os64_dom_create_child(f->cluster,f->pending.document,f->pending.state,&f->options,&f->installation,&out);
    return JS_NewInt32(ctx,f->child.state);
}

static void dom_frame_birth_cases(void)
{
    for (int policy=OS64_JS_TEARDOWN_FATAL;policy<=OS64_JS_TEARDOWN_RECLAIM;++policy)
    for (unsigned modern=0;modern<2;++modern) {
        ChildInstallFixture f;
        if (!birth_open(&f,policy,modern,64u<<20)) { child_install_close(&f,policy); continue; }
        os64_js_outcome_t out;
        /* The host's child, with no script running. */
        f.pending=child_install_document();
        os64_dom_child_t hosted=os64_dom_create_child(f.cluster,f.pending.document,f.pending.state,
                                                      &f.options,&f.installation,&out);
        check(hosted.state==OS64_DOM_CHILD_ACTIVE,"frame birth: a child made by the host");
        child_install_unconsumed(&f.pending,hosted);
        if (hosted.state==OS64_DOM_CHILD_ACTIVE) birth_child_reads(&f,hosted,modern,"H");
        /* A script's child, inside the parent's turn. */
        JSContext *ctx=os64_js_realm_context(f.parent,OS64_JS_ABI_ID,&out);
        JSValue global=JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx,global,"makeChild",JS_NewCFunction(ctx,birth_nested,"makeChild",0));
        JS_FreeValue(ctx,global);
        child_install_current=&f;
        f.pending=child_install_document();
        realm_script(f.parent,STORAGE_ASSERT "assert(makeChild()===1,'a script makes a child');",
                     "frame birth: a child made inside the page's script");
        child_install_current=NULL;
        child_install_unconsumed(&f.pending,f.child);
        if (f.child.state==OS64_DOM_CHILD_ACTIVE) birth_child_reads(&f,f.child,modern,"S");
        /* A child given nothing has neither, as before births. */
        f.installation.birth=(os64_dom_realm_birth_t){0};
        f.pending=child_install_document();
        os64_dom_child_t bare=os64_dom_create_child(f.cluster,f.pending.document,f.pending.state,
                                                    &f.options,&f.installation,&out);
        child_install_unconsumed(&f.pending,bare);
        if (bare.state==OS64_DOM_CHILD_ACTIVE)
            realm_script(bare.realm,STORAGE_ASSERT "assert(typeof console==='undefined'&&typeof Intl==='undefined');",
                         "frame birth: a child given no birth has no console and no Intl");
        else check(false,"frame birth: a child given no birth");
        /* A birth the engine would refuse is refused before anything is
         * consumed. */
        const os64_dom_realm_birth_t bad[]={{0x80u,1,NULL},{OS64_JS_OUTPUT_CONSOLE,-1,NULL},{0,0,""}};
        for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i) {
            f.installation.birth=bad[i];
            f.pending=child_install_document();
            size_t before=dom_attempts;
            os64_dom_child_t refused=os64_dom_create_child(f.cluster,f.pending.document,f.pending.state,
                                                           &f.options,&f.installation,&out);
            check(refused.state==OS64_DOM_CHILD_REFUSED && !refused.consumed && !refused.binding &&
                  out.status==OS64_JS_BAD_ARGUMENT && dom_attempts==before,
                  "frame birth: a birth the engine would refuse is refused unconsumed");
            child_install_unconsumed(&f.pending,refused);
        }
        child_install_close(&f,policy);
    }
}


/* THE ENGINE SWEEP OVER A BIRTH. A child's creation allocates in order:
 * the binding's shell, the realm's stage, the birth, then the binding's
 * install. The stage's count is a stage made and retired alone, the birth's
 * a creation given it less one given nothing, and every allocation from the
 * first through the birth's last, with 64 to spare for the shell, is refused
 * in turn (a stride past the first 64, as libjs's own Intl sweep, so the
 * sanitized run stays short). An engine refusal anywhere in a child's
 * creation is the shared failure: CHILD_RUNTIME_FAILED, the page's script
 * refused after, and the teardown returns everything taken. */
static size_t birth_shared, birth_first_shared;
static size_t birth_engine_run(bool modern, bool with_birth, size_t cut)
{
    ChildInstallFixture f;
    if (!birth_open(&f,OS64_JS_TEARDOWN_RECLAIM,modern,64u<<20)) abort();
    if (!with_birth) f.installation.birth=(os64_dom_realm_birth_t){0};
    f.pending=child_install_document();
    os64_js_outcome_t out;
    size_t before=attempts;
    if (cut) cut_arm(&engine_cut,attempts+cut);
    os64_dom_child_t child=os64_dom_create_child(f.cluster,f.pending.document,f.pending.state,
                                                 &f.options,&f.installation,&out);
    cut_disarm(&engine_cut);
    size_t made=attempts-before;
    child_install_unconsumed(&f.pending,child);
    if (cut) {
        if (made<cut) fprintf(stderr,"frame birth: engine cut %zu unreached (made %zu)\n",cut,made);
        check(made>=cut,"frame birth: an engine cut in the birth is reached");
        /* The count is every allocation the process makes, so a cut may
         * land on one of the binding's own: refused unconsumed before the
         * stage, a failed child after it, the page usable either way. */
        bool shared=child.state==OS64_DOM_CHILD_RUNTIME_FAILED;
        check(shared || (child.state==OS64_DOM_CHILD_REFUSED && !child.consumed) ||
              (child.state==OS64_DOM_CHILD_FAILED && child.consumed && os64_js_realm_is_retired(child.realm)),
              "frame birth: a refusal in a child's birth is a refusal");
        check(os64_js_realm_run(f.parent,"1",1,"after-birth-cut",&out)==(shared?OS64_JS_FAILED_RUNTIME:OS64_JS_OK),
              "frame birth: an engine refusal refuses the page's script after, a binding's does not");
        birth_shared+=shared;
        if (shared && birth_first_shared==0) birth_first_shared=cut;
        dom_sweeps++;
    } else check(child.state==OS64_DOM_CHILD_ACTIVE,"frame birth: the measured creation succeeds");
    child_install_close(&f,OS64_JS_TEARDOWN_RECLAIM);
    return made;
}

static size_t birth_stage_count(bool modern)
{
    ChildInstallFixture f;
    if (!birth_open(&f,OS64_JS_TEARDOWN_RECLAIM,modern,64u<<20)) abort();
    os64_js_outcome_t out, retired;
    os64_js_realm_t *realm=NULL;
    size_t before=attempts;
    check(os64_js_realm_stage(f.runtime,OS64_JS_ABI_ID,OS64_DOM_CHILD_ENGINE_HEADROOM,&realm,&out)==OS64_JS_OK,
          "frame birth: a stage measured alone");
    size_t made=attempts-before;
    if (realm) (void)os64_js_realm_retire(realm,OS64_JS_ABI_ID,&retired);
    child_install_close(&f,OS64_JS_TEARDOWN_RECLAIM);
    return made;
}

static void dom_frame_birth_engine_sweep(void)
{
    for (unsigned modern=0;modern<2;++modern) {
        /* Intl's first install in a process compiles what later ones read. */
        (void)birth_engine_run(modern,true,0);
        size_t bare=birth_engine_run(modern,false,0), born=birth_engine_run(modern,true,0);
        size_t stage=birth_stage_count(modern), birth=born>bare?born-bare:0;
        check(birth>0,"frame birth: a birth makes engine allocations");
        size_t last=stage+birth+64, stride=birth/400+1, swept=0;
        birth_shared=birth_first_shared=0;
        for (size_t cut=1;cut<=last;cut+=cut<64?1:stride,++swept) {
            birth_engine_run(modern,true,cut);
            if (failures) { fprintf(stderr,"frame birth engine sweep stopped at cut %zu\n",cut); return; }
        }
        check(birth_shared>0,"frame birth: the sweep reaches the engine's allocations");
        /* The first shared failure is the stage's first allocation, the
         * shell's before it: the birth's last is the stage's and the birth's
         * counts after it, and a sweep that ends there has missed none. */
        check(birth_first_shared>0 && birth_first_shared+stage+birth<=last,
              "frame birth: the sweep runs past the birth's last allocation");
        fprintf(stderr,"frame birth engine sweep: modern %u stage %zu birth %zu cuts %zu engine refusals %zu\n",
                modern,stage,birth,swept,birth_shared);
    }
}

/* WHAT A BIRTH COSTS, printed and not judged: one child's creation given
 * nothing, a console, and a console with Intl, each the median of a run of
 * creations in fresh pages taken in turns, in the host's own time
 * (CLOCK_MONOTONIC: the probe's os64_micros is a clock that stands still)
 * and in the engine's heap bytes the child keeps. */
#include <time.h>
static int birth_cost_order(const void *a, const void *b)
{ uint64_t x=*(const uint64_t *)a, y=*(const uint64_t *)b; return x<y?-1:x>y; }
static void dom_frame_birth_cost(void)
{
    /* A classic page's binding, then a modern one's, each given nothing and
     * the birth its page has; a modern one also given a console alone, so
     * the difference of each pair is one facility's. */
    static const struct { bool modern; unsigned birth; const char *name; } kinds[]={
        {false,0,"classic, given nothing"},{false,1,"classic, given console"},
        {true,0,"modern, given nothing"},{true,1,"modern, given console"},{true,2,"modern, given console and Intl"}};
    enum { KINDS=sizeof(kinds)/sizeof(kinds[0]), RUNS=41 };
    static uint64_t samples[KINDS][RUNS];
    size_t kept[KINDS]={0};
    /* The kinds take turns, so a machine busy for a while slows each alike. */
    for (unsigned run=0;run<=RUNS;++run)
    for (unsigned kind=0;kind<KINDS;++kind) {
        uint64_t *ns=samples[kind];
        {
            ChildInstallFixture f;
            if (!birth_open(&f,OS64_JS_TEARDOWN_RECLAIM,kinds[kind].modern,64u<<20)) abort();
            if (kinds[kind].birth==0) f.installation.birth=(os64_dom_realm_birth_t){0};
            if (kinds[kind].birth==1) f.installation.birth.locale=NULL;
            f.pending=child_install_document();
            os64_js_outcome_t out;
            size_t before=os64_js_heap_bytes(f.runtime);
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC,&t0);
            os64_dom_child_t child=os64_dom_create_child(f.cluster,f.pending.document,f.pending.state,
                                                         &f.options,&f.installation,&out);
            clock_gettime(CLOCK_MONOTONIC,&t1);
            check(child.state==OS64_DOM_CHILD_ACTIVE,"frame birth: a measured creation succeeds");
            /* The first run warms what a process compiles once. */
            if (run) {
                ns[run-1]=(uint64_t)(t1.tv_sec-t0.tv_sec)*1000000000u+(uint64_t)(t1.tv_nsec-t0.tv_nsec);
                kept[kind]=os64_js_heap_bytes(f.runtime)-before;
            }
            child_install_unconsumed(&f.pending,child);
            child_install_close(&f,OS64_JS_TEARDOWN_RECLAIM);
        }
    }
    for (unsigned kind=0;kind<KINDS;++kind) {
        qsort(samples[kind],RUNS,sizeof(samples[kind][0]),birth_cost_order);
        fprintf(stderr,"frame birth cost: %s: median %llu us host time (fastest %llu), engine heap kept %zu bytes\n",
                kinds[kind].name,(unsigned long long)(samples[kind][RUNS/2]/1000),
                (unsigned long long)(samples[kind][0]/1000),kept[kind]);
    }
}
