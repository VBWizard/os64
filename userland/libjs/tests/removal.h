#ifndef OS64_JS_REMOVAL_CASES_H
#define OS64_JS_REMOVAL_CASES_H
#include "os64/js_callbacks.h"
/* A realm retired by its frame's REMOVAL beside one retired by a NAVIGATION,
 * under each set of settings libdom offers a host: promise and finalization
 * settings, and the browser jobs yonder's cluster takes (neutral promise
 * reactions and finalization tasks). Each row is
 * runtime.c's job table (job_eligible) with Chrome 159's answer from the
 * kit's chrome_f36_nav.txt: page A, frame realm B, live sibling C. */
/* Which settings the next fixture takes: false promise and finalization
 * settings, true browser jobs (removal_cases sets it). */
static bool s_removal_browser;

static os64_js_runtime_t *removal_fixture(unsigned policy, uint64_t jobs, os64_js_realm_t **a,
                                          os64_js_realm_t **b, os64_js_realm_t **c)
{
    os64_js_config_t config = fixture_config();
    config.limits.jobs_per_turn = jobs;
    os64_js_outcome_t out;
    os64_js_runtime_t *runtime = NULL;
    check(os64_js_create_with_teardown(&config, policy ? OS64_JS_TEARDOWN_RECLAIM : OS64_JS_TEARDOWN_FATAL,
          OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK, "removal runtime created");
    if (!runtime) return NULL;
    check(s_removal_browser ? os64_js_enable_browser_jobs(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK
          : os64_js_enable_promise_settings(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK &&
            os64_js_enable_finalization_settings(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK,
          "removal runtime takes libdom's settings");
    *a = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
    *b = NULL; *c = NULL;
    check(os64_js_realm_create(runtime, OS64_JS_ABI_ID, b, &out) == OS64_JS_OK &&
          os64_js_realm_create(runtime, OS64_JS_ABI_ID, c, &out) == OS64_JS_OK, "removal realms created");
    if (!*b || !*c) { os64_js_destroy(runtime); return NULL; }
    JSContext *ac = os64_js_realm_context(*a, OS64_JS_ABI_ID, &out);
    JSContext *bc = os64_js_realm_context(*b, OS64_JS_ABI_ID, &out);
    check(realm_execute(*a, "globalThis.log=[];globalThis.addA=()=>log.push('A');"
          "globalThis.pA=new Promise(r=>globalThis.finishA=r)", &out) == OS64_JS_OK, "removal page fixtures");
    realm_share(ac, bc, "log"); realm_share(ac, bc, "pA"); realm_share(ac, bc, "addA");
    check(realm_execute(*b, "globalThis.addB=()=>log.push('B');"
          "globalThis.thenB=f=>pA.then(f);"
          "globalThis.workB=async()=>{await pA;log.push('awaitB');await 0;await 0;log.push('await3B')};"
          "globalThis.spinB=async()=>{for(;;)await 0};"
          "globalThis.registryB=()=>new FinalizationRegistry(()=>{})", &out) == OS64_JS_OK,
          "removal frame fixtures");
    const char *names[] = {"addB", "thenB", "workB", "spinB", "registryB"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) realm_share(bc, ac, names[i]);
    return runtime;
}

static os64_js_status_t removal_retire(os64_js_realm_t *realm, bool removed, os64_js_outcome_t *out)
{
    return (removed ? os64_js_realm_retire_removed : os64_js_realm_retire)(realm, OS64_JS_ABI_ID, out);
}

/* Promise jobs. Before the retirement: the page's pA.then(addB) and the
 * frame's async function waiting on pA. After it: the frame's code
 * registers pA.then(addA), which captures the retired frame as incumbent
 * (the wild TypeError was this capture refused). */
static void removal_promise_cases(unsigned policy, bool removed)
{
    os64_js_realm_t *a, *b, *c;
    os64_js_runtime_t *runtime = removal_fixture(policy, 100, &a, &b, &c);
    if (!runtime) return;
    os64_js_outcome_t out;
    check(realm_execute(a, "pA.then(addB);workB()", &out) == OS64_JS_OK, "removal: jobs wait on the page's promise");
    check(removal_retire(b, removed, &out) == OS64_JS_OK && os64_js_realm_is_retired(b), "removal: the frame realm retires");
    check(realm_execute(a, "globalThis.registered=true;try{thenB(addA)}catch(e){registered=String(e)}finishA(1)", &out) == OS64_JS_OK,
          "removal: the page settles after the frame's code registered a reaction");
    /* Chrome: old code's .then(pageCb) 1 both ways; page .then(oldFn) and
     * the old async after await (and after three) 1 removed, 0 navigated. */
    check(realm_execute(a, removed
          ? "if(registered!==true||log.join()!=='B,awaitB,A,await3B')throw log.join()+'|'+registered"
          : "if(registered!==true||log.join()!=='A')throw log.join()+'|'+registered", &out) == OS64_JS_OK,
          removed ? "removal: a removed frame's handler, continuation and registration all run"
                  : "removal: a navigated frame's registration runs, its handler and continuation do not");
    check(realm_execute(c, "true", &out) == OS64_JS_OK, "removal: the live sibling is untouched");
    os64_js_destroy(runtime);
}

static JSValue removal_spin_body(JSContext *ctx, void *opaque)
{
    (void)opaque;
    return JS_Eval(ctx, "spinB()", 7, "removal-spin", JS_EVAL_TYPE_GLOBAL);
}

/* The frame's endless `for(;;) await 0`, left live or removed while it
 * spins: either way the turn takes at most jobs_per_turn jobs and reports
 * the limit, so a removed frame's loop is stopped where a live one's is. */
static void removal_spin_cases(unsigned policy, bool removed)
{
    os64_js_realm_t *a, *b, *c;
    os64_js_runtime_t *runtime = removal_fixture(policy, 8, &a, &b, &c);
    if (!runtime) return;
    os64_js_outcome_t out;
    JSValue value = JS_UNDEFINED;
    check(os64_js_realm_task_begin(a, OS64_JS_ABI_ID, "removal-spin", &out) == OS64_JS_OK &&
          os64_js_realm_with_settings(a, NULL, OS64_JS_ABI_ID, removal_spin_body, NULL, &value, &out) == OS64_JS_OK,
          "removal: the frame's endless await starts");
    JS_FreeValue(os64_js_realm_context(a, OS64_JS_ABI_ID, &(os64_js_outcome_t){0}), value);
    if (removed) check(removal_retire(b, true, &out) == OS64_JS_OK, "removal: the spinning frame is removed");
    check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_LIMIT && out.limit == OS64_JS_LIMIT_JOBS &&
          out.jobs_executed == 8 && out.jobs_discarded == 0,
          removed ? "removal: a removed frame's endless await stops at the turn's job cap"
                  : "removal: a live frame's endless await stops at the turn's job cap");
    (void)c;
    os64_js_destroy(runtime);
}

/* A retired realm's code may not register a FinalizationRegistry: its
 * cleanup would run for a realm that acts on nothing. */
static void removal_registry_cases(unsigned policy, bool removed)
{
    os64_js_realm_t *a, *b, *c;
    os64_js_runtime_t *runtime = removal_fixture(policy, 100, &a, &b, &c);
    if (!runtime) return;
    os64_js_outcome_t out;
    check(removal_retire(b, removed, &out) == OS64_JS_OK, "removal: the frame realm retires before registering");
    check(realm_execute(a, "let refused=false;try{registryB()}catch(e){refused=e.name==='TypeError'&&/incumbent/.test(e.message)}if(!refused)throw 1", &out) == OS64_JS_OK,
          "removal: a retired realm's FinalizationRegistry is refused either way");
    (void)c;
    os64_js_destroy(runtime);
}

/* The page that kept a removed realm's jobs going goes (libdom's cluster
 * drain closes the retired realms' jobs): the removed frame's pending
 * continuation and its handler on the page's promise run no more. A live
 * realm's jobs cannot be closed. */
static void removal_close_cases(unsigned policy)
{
    os64_js_realm_t *a, *b, *c;
    os64_js_runtime_t *runtime = removal_fixture(policy, 100, &a, &b, &c);
    if (!runtime) return;
    os64_js_outcome_t out;
    check(os64_js_realm_close_jobs(b, OS64_JS_ABI_ID, &out) == OS64_JS_ADMISSION_REFUSED,
          "removal: a live realm's jobs are not closed");
    check(realm_execute(a, "pA.then(addB);workB()", &out) == OS64_JS_OK, "removal close: jobs wait on the page's promise");
    check(removal_retire(b, true, &out) == OS64_JS_OK && os64_js_realm_close_jobs(b, OS64_JS_ABI_ID, &out) == OS64_JS_OK &&
          os64_js_realm_close_jobs(b, OS64_JS_ABI_ID, &out) == OS64_JS_OK, "removal close: removed, then closed twice");
    check(realm_execute(a, "pA.then(addA);finishA(1)", &out) == OS64_JS_OK, "removal close: the page settles");
    check(realm_execute(a, "if(log.join()!=='A')throw log.join()", &out) == OS64_JS_OK,
          "removal close: a closed removed realm's handler and continuation do not run");
    (void)c;
    os64_js_destroy(runtime);
}

static void removal_cases(void)
{
    for (unsigned policy = 0; policy < 2; policy++) {
        s_removal_browser = true;
        removal_close_cases(policy);
    }
    for (unsigned browser = 0; browser < 2; browser++)
    for (unsigned policy = 0; policy < 2; policy++)
        for (unsigned removed = 0; removed < 2; removed++) {
            s_removal_browser = browser;
            removal_promise_cases(policy, removed);
            removal_spin_cases(policy, removed);
            removal_registry_cases(policy, removed);
        }
}
#endif
