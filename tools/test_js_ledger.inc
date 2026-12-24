/* THE LEDGER through the runtime and the engine (os64_js_ledger_*,
 * js_engine.h; the arithmetic alone is tools/test_js_ledger_host.c): off it
 * answers nothing and costs the runtime nothing to ask; on, a script's
 * compile is COMPILE, its host calls are NATIVE by callee, a layout pushed
 * inside a host call is charged to that callee, script a host call runs is
 * ENGINE again, the kinds add up inside the host's own frame, and the
 * profile samples the running function by name; not started from inside a
 * call; reset and disable; and a
 * runtime destroyed with the ledger on and a frame left open. The collector's
 * counts, kept with or without the ledger, are collector_cases. */

static os64_js_runtime_t *ledger_fixture;

static void ledger_spin(unsigned n)
{
    volatile unsigned sink = 0;
    for (unsigned i = 0; i < n; i++)
        sink += i;
    (void)sink;
}

/* magic 1 works, 2 forces a "layout" (a host LAYOUT frame), 3 calls its
 * argument back, 4 tries to start the ledger from inside the call. */
static os64_js_status_t ledger_inner_enable = OS64_JS_OK;
static JSValue ledger_native(JSContext *context, JSValueConst self, int argc, JSValueConst *argv,
                             int magic, JSValue *data)
{
    (void)self; (void)data;
    ledger_spin(20000);
    if (magic == 2) {
        os64_js_ledger_push(ledger_fixture, OS64_JS_LEDGER_LAYOUT);
        ledger_spin(50000);
        os64_js_ledger_pop(ledger_fixture);
    }
    if (magic == 4)
        ledger_inner_enable = os64_js_ledger_enable(ledger_fixture, 0, 0);
    if (magic == 3 && argc > 0) {
        JSValue r = JS_Call(context, argv[0], JS_UNDEFINED, 0, NULL);
        if (JS_IsException(r)) return r;
        JS_FreeValue(context, r);
    }
    return JS_UNDEFINED;
}

static int ledger_install(os64_js_runtime_t *runtime, const char *name, int magic)
{
    os64_js_outcome_t outcome;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    if (context == NULL) return -1;
    JSValue global = JS_GetGlobalObject(context);
    JSValue value = JS_NewCFunctionData(context, ledger_native, 1, magic, 0, NULL);
    int result = JS_IsException(value) ? -1 : JS_SetPropertyStr(context, global, name, value);
    JS_FreeValue(context, global);
    return result;
}

static uint64_t ledger_sum(const os64_js_ledger_totals_t *t)
{
    uint64_t sum = 0;
    for (int k = 0; k < OS64_JS_LEDGER_KINDS; k++)
        sum += t->self[k];
    return sum;
}

/* A plain C function reads the caller's marker without opening another
 * NATIVE bracket. The data function exercises that bracket and reentry. */
static uint8_t marker_byte, marker_collected;
static unsigned marker_phases;
static uint8_t marker_read(void) { return __atomic_load_n(&marker_byte, __ATOMIC_RELAXED); }

static JSValue marker_peek(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    return JS_NewInt32(ctx, marker_read());
}

static JSValue marker_native(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                             int magic, JSValue *data)
{
    (void)self; (void)data;
    uint8_t before = marker_read();
    if (magic) {
        os64_js_ledger_disable(ledger_fixture);
        check(os64_js_ledger_enable(ledger_fixture, 0, 0) == OS64_JS_BUSY &&
              os64_js_marker_set(ledger_fixture, NULL, NULL) == OS64_JS_BUSY &&
              os64_js_marker_measure(ledger_fixture, NULL) == OS64_JS_BUSY,
              "marker: raw engine brackets reject observer replacement");
    }
    if (!argc) return JS_NewInt32(ctx, before);
    check(os64_js_marker_set(ledger_fixture, NULL, NULL) == OS64_JS_BUSY &&
          os64_js_marker_measure(ledger_fixture, NULL) == OS64_JS_BUSY,
          "marker: detach refused in an observed call");
    JSValue value = JS_Call(ctx, argv[0], JS_UNDEFINED, 0, NULL);
    check(marker_read() == before, "marker: reentry restores its caller");
    return value;
}

static void marker_finalizer(JSRuntime *rt, JSValue value)
{
    (void)rt; (void)value;
    marker_collected = marker_read();
}

static void marker_phase(bool finishing)
{
    marker_phases = marker_phases * 10 + (finishing ? 2 : 1);
}

static void marker_cases(void)
{
    os64_js_config_t config = fixture_config();
    config.limits.stack_bytes = 2u << 20;
    os64_js_outcome_t out;
    os64_js_runtime_t *runtime = NULL;
    if (os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &out) != OS64_JS_OK) {
        check(0, "marker: fixture runtime"); return;
    }
    ledger_fixture = runtime;
    JSContext *ctx = os64_js_context(runtime, OS64_JS_ABI_ID, &out);
    JSValue global = JS_GetGlobalObject(ctx);
    check(JS_SetPropertyStr(ctx, global, "peek", JS_NewCFunction(ctx, marker_peek, "peek", 0)) == 1 &&
          JS_SetPropertyStr(ctx, global, "native", JS_NewCFunctionData(ctx, marker_native, 1, 0, 0, NULL)) == 1,
          "marker: fixture functions");
    JS_FreeValue(ctx, global);

    os64_js_task_metrics_t metrics = {.active = true, .serial = 1};
    check(os64_js_marker_measure(runtime, &metrics) == OS64_JS_BAD_ARGUMENT,
          "dispatch: metrics require an attached marker");
    __atomic_store_n(&marker_byte, 42, __ATOMIC_RELAXED);
    cut_arm(&engine_cut, attempts + 1);
    os64_js_status_t status = os64_js_marker_set(runtime, &marker_byte, marker_phase);
    check(cut_end(&engine_cut) && status == OS64_JS_HOST_FAILURE && marker_read() == 42,
          "marker: failed allocation leaves host category alone");
    check(os64_js_marker_set(runtime, &marker_byte, marker_phase) == OS64_JS_OK,
          "marker: attach without ledger");
    os64_js_ledger_totals_t totals;
    check(execute_fixture(runtime, "if(peek()!==1||native()!==3||native(()=>peek())!==1)throw 1", &out)
          == OS64_JS_OK && marker_read() == 42 && !os64_js_ledger_totals(runtime, &totals),
          "marker: engine, native and explicit reentry without ledger");
    check(execute_fixture(runtime, "native(()=>{throw 1})", &out) == OS64_JS_EXCEPTION &&
          marker_read() == 42, "marker: unwind after throw");

    static JSClassID slot;
    JSClassID id = os64_js_class_id(&slot);
    JSClassDef def = {.class_name = "MarkerCycle", .finalizer = marker_finalizer};
    check(JS_NewClass(JS_GetRuntime(ctx), id, &def) == 0, "marker: finalizer installed");
    JSValue cycle = JS_NewObjectClass(ctx, id);
    check(JS_SetPropertyStr(ctx, cycle, "self", JS_DupValue(ctx, cycle)) == 1, "marker: self cycle");
    JS_FreeValue(ctx, cycle);
    JS_RunGC(JS_GetRuntime(ctx));
    check(marker_collected == OS64_JS_MARK_GC && marker_read() == 42,
          "marker: collector bracket and restoration outside a wrapper call");

    check(os64_js_marker_measure(runtime, &metrics) == OS64_JS_OK, "dispatch: attach owner counters");
    marker_phases = 0;
    check(execute_fixture(runtime, "Promise.resolve().then(()=>peek())", &out) == OS64_JS_OK &&
          marker_phases == 122, "marker: direct script, return and job drain");
    check(metrics.jobs == 1 && !metrics.discarded && metrics.longest_index == 1 &&
          metrics.job_ticks == metrics.longest_ticks && !metrics.clock_invalid && !metrics.in_job &&
          !metrics.polls, "dispatch: one job measured without enabling a profile");
    metrics.active = false;
    check(execute_fixture(runtime, "Promise.resolve().then(()=>1)", &out) == OS64_JS_OK &&
          metrics.jobs == 1, "dispatch: inactive owner ignores jobs");
    metrics = (os64_js_task_metrics_t){.active = true, .serial = 2};
    check(execute_fixture(runtime, "Promise.resolve().then(()=>1).then(()=>{throw 2}).catch(()=>3)", &out)
          == OS64_JS_OK && metrics.jobs == 3 && !metrics.in_job && metrics.longest_index >= 1 &&
          metrics.longest_index <= 3 && metrics.job_ticks >= metrics.longest_ticks,
          "dispatch: chained reactions and throw unwind");
    check(execute_fixture(runtime, "Promise.resolve().then(()=>1)", &out) == OS64_JS_OK &&
          metrics.jobs == 4, "dispatch: multiple drains accumulate while the owner is active");
    metrics = (os64_js_task_metrics_t){.active = true, .serial = 3, .in_job = true};
    check(execute_fixture(runtime, "Promise.resolve().then(()=>1)", &out) == OS64_JS_OK &&
          metrics.jobs == 1 && metrics.in_job && !metrics.job_ticks && !metrics.longest_index,
          "dispatch: a nested drain leaves timing to the enclosing job");
    metrics.in_job = false;
    marker_phases = 0;
    JSValue listener = JS_NewCFunction(ctx, marker_peek, "listener", 0);
    check(os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_BAD_ARGUMENT &&
          os64_js_task_begin(runtime, OS64_JS_ABI_ID, "marker", &out) == OS64_JS_OK &&
          os64_js_task_begin(runtime, OS64_JS_ABI_ID, "refused", &out) == OS64_JS_BUSY &&
          os64_js_call(runtime, OS64_JS_ABI_ID, listener, JS_UNDEFINED, 0, NULL, NULL, &out) == OS64_JS_OK &&
          os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK &&
          os64_js_call(runtime, OS64_JS_ABI_ID, listener, JS_UNDEFINED, 0, NULL, NULL, &out) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK &&
          marker_phases == 11212 && marker_read() == 42,
          "marker: a second listener resumes callback time after the first checkpoint");
    JS_FreeValue(ctx, listener);

    check(os64_js_marker_overflows(runtime) == 0 &&
          execute_fixture(runtime, "function dive(n){return n?native(()=>dive(n-1)):peek()}"
                          "if(dive(70)!==0||native()!==3)throw 1", &out) == OS64_JS_OK &&
          os64_js_marker_overflows(runtime) > 0 && marker_read() == 42,
          "marker: bounded overflow marks unknown and unwinds to known callers");
    check(os64_js_ledger_enable(runtime, 0, 0) == OS64_JS_OK &&
          execute_fixture(runtime, "if(native()!==3)throw 1", &out) == OS64_JS_OK &&
          os64_js_ledger_totals(runtime, &totals) && totals.open == 0 &&
          totals.count[OS64_JS_LEDGER_NATIVE] == 1, "marker: ledger coexists");
    check(os64_js_marker_set(runtime, NULL, NULL) == OS64_JS_OK &&
          execute_fixture(runtime, "if(native()!==42)throw 1", &out) == OS64_JS_OK &&
          os64_js_ledger_totals(runtime, &totals) && totals.count[OS64_JS_LEDGER_NATIVE] == 2,
          "marker: detach leaves ledger running");
    uint64_t detached = metrics.jobs;
    check(execute_fixture(runtime, "Promise.resolve().then(()=>1)", &out) == OS64_JS_OK &&
          metrics.jobs == detached, "dispatch: detaching stops jobs without disabling the ledger");
    check(os64_js_marker_set(runtime, &marker_byte, NULL) == OS64_JS_OK &&
          os64_js_marker_overflows(runtime) == 0, "marker: reattach resets counters");
    JSValue disable = JS_NewCFunctionData(ctx, marker_native, 0, 1, 0, NULL);
    JSValue result = JS_Call(ctx, disable, JS_UNDEFINED, 0, NULL);
    check(JS_IsNumber(result) && JS_VALUE_GET_INT(result) == OS64_JS_MARK_NATIVE &&
          marker_read() == 42 && !os64_js_ledger_totals(runtime, &totals) &&
          execute_fixture(runtime, "if(native()!==3)throw 1", &out) == OS64_JS_OK,
          "marker: disabling ledger inside a raw call leaves marker attached");
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, disable);
    fixture_runtime = runtime;
    check(install_native(runtime, "cancel", native_cancel) >= 0 &&
          execute_fixture(runtime, "native(()=>cancel())", &out) == OS64_JS_CANCELLED &&
          marker_read() == 42, "marker: cancellation unwinds the category");
    fixture_runtime = NULL;
    os64_js_destroy(runtime);
    ledger_fixture = NULL;
    check(marker_read() == 42, "marker: destroy with marker attached");
}

static void ledger_cases(void)
{
    marker_cases();
    os64_js_config_t config = fixture_config();
    config.limits.execution_ms = 60000;
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t outcome;
    if (os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &outcome) != OS64_JS_OK || runtime == NULL) {
        check(0, "ledger: the fixture runtime is made");
        return;
    }
    ledger_fixture = runtime;
    os64_js_ledger_totals_t t;
    check(ledger_install(runtime, "work", 1) == 1 && ledger_install(runtime, "layout", 2) == 1 &&
          ledger_install(runtime, "callback", 3) == 1 && ledger_install(runtime, "starter", 4) == 1,
          "ledger: host functions installed");
    check(execute_fixture(runtime, "starter();1", &outcome) == OS64_JS_OK && ledger_inner_enable == OS64_JS_BUSY &&
          !os64_js_ledger_totals(runtime, &t), "ledger: not started from inside a call");

    size_t cursor = 0;
    os64_js_ledger_callee_t c;
    os64_js_ledger_push(runtime, OS64_JS_LEDGER_ENGINE);
    os64_js_ledger_pop(runtime);
    check(!os64_js_ledger_totals(runtime, &t) && t.samples == 0 && !os64_js_ledger_callee(runtime, &cursor, &c),
          "ledger: off, it answers nothing and a push is nothing");
    check(os64_js_ledger_enable(runtime, OS64_JS_LEDGER_PROFILE, 0) == OS64_JS_BAD_ARGUMENT &&
          os64_js_ledger_enable(runtime, 0x80, 1) == OS64_JS_BAD_ARGUMENT &&
          os64_js_ledger_enable(NULL, 0, 0) == OS64_JS_BAD_ARGUMENT, "ledger: a bad period, flag or runtime refused");
    size_t initial = live;
    cut_arm(&engine_cut, attempts + 2);
    os64_js_status_t status = os64_js_ledger_enable(runtime, OS64_JS_LEDGER_PROFILE, 1);
    check(cut_end(&engine_cut) && status == OS64_JS_HOST_FAILURE && live == initial &&
          !os64_js_ledger_totals(runtime, &t), "ledger: failed profile allocation leaves a new ledger off");
    check(os64_js_ledger_enable(runtime, 0, 0) == OS64_JS_OK && live == initial + 1,
          "ledger: plain mode needs no profile allocation");
    os64_js_ledger_push(runtime, OS64_JS_LEDGER_LAYOUT);
    os64_js_ledger_pop(runtime);
    cut_arm(&engine_cut, attempts + 1);
    status = os64_js_ledger_enable(runtime, OS64_JS_LEDGER_PROFILE, 1);
    check(cut_end(&engine_cut) && status == OS64_JS_HOST_FAILURE && os64_js_ledger_totals(runtime, &t) &&
          t.count[OS64_JS_LEDGER_LAYOUT] == 1, "ledger: failed upgrade retains plain totals");
    check(os64_js_ledger_enable(runtime, OS64_JS_LEDGER_PROFILE, 20000) == OS64_JS_OK, "ledger: enabled with a profile");
    os64_js_ledger_reset(runtime);

    static const char source[] =
        "function hot(){let s=0;for(let i=0;i<300000;i++)s=(s+i*7)%1000003;return s}"
        "for(let k=0;k<10;k++)hot();work();layout();callback(function(){hot()});";
    uint64_t before = os64_js_ledger_now();
    os64_js_ledger_push(runtime, OS64_JS_LEDGER_ENGINE);
    os64_js_status_t ran = os64_js_run(runtime, source, sizeof(source) - 1, "ledger.js", &outcome);
    os64_js_ledger_pop(runtime);
    uint64_t after = os64_js_ledger_now();
    check(ran == OS64_JS_OK, "ledger: the measured script runs");
    check(os64_js_ledger_totals(runtime, &t) && t.open == 0, "ledger: every frame closed");
    check(t.count[OS64_JS_LEDGER_COMPILE] >= 1 && t.self[OS64_JS_LEDGER_COMPILE] > 0, "ledger: the compile is COMPILE");
    check(t.count[OS64_JS_LEDGER_NATIVE] == 3, "ledger: three host calls");
    check(t.count[OS64_JS_LEDGER_LAYOUT] == 1 && t.self[OS64_JS_LEDGER_LAYOUT] > 0, "ledger: the host's layout frame");
    check(t.count[OS64_JS_LEDGER_ENGINE] >= 3, "ledger: script, the run's own door and script a host call ran are ENGINE");
    check(t.self[OS64_JS_LEDGER_ENGINE] > t.self[OS64_JS_LEDGER_NATIVE], "ledger: the hot loop is the interpreter's");
    check(ledger_sum(&t) > 0 && ledger_sum(&t) <= after - before, "ledger: the kinds add up within the host's frame");
    bool forced = false, rows = 0;
    unsigned seen = 0;
    cursor = 0;
    while (os64_js_ledger_callee(runtime, &cursor, &c)) {
        seen++;
        rows = rows || (c.function == (const void *)ledger_native);
        if (c.magic == 2) forced = c.forced == 1 && c.forced_ticks > 0 && c.calls == 1;
    }
    check(seen == 3 && rows, "ledger: one row per callee, keyed by the function it was made with and its magic");
    check(forced, "ledger: the layout is charged to the callee that forced it");
    bool hot = false;
    os64_js_ledger_sample_t s;
    cursor = 0;
    while (os64_js_ledger_sample(runtime, &cursor, &s))
        hot = hot || (!strcmp(s.at.name, "hot") && !strcmp(s.at.file, "ledger.js") && s.at.line == 1 && s.ticks > 0);
    check(t.samples > 0 && hot, "ledger: the profile samples the hot function by name, file and line");

    os64_js_task_metrics_t m = {0};
    uint8_t byte = 0;
    check(os64_js_marker_set(runtime, &byte, NULL) == OS64_JS_OK &&
          os64_js_marker_measure(runtime, &m) == OS64_JS_OK,
          "dispatch: the owner can measure a job inside an existing profile");
    for (unsigned i = 1; i <= 2; ++i) {
        m = (os64_js_task_metrics_t){.active = true, .serial = i};
        check(execute_fixture(runtime, "Promise.resolve().then(hot)", &outcome) == OS64_JS_OK &&
              m.jobs == 1 && !m.in_job && m.job_polls > 0 && m.job_polls <= m.polls &&
              m.bytecode + m.c_frame + m.other == m.polls &&
              m.hottest_pair > 0 && m.hottest_pair <= m.bytecode && !m.missed,
              "dispatch: repeated bytecode samples are local to one dispatch without a ledger reset");
    }
    check(os64_js_marker_measure(runtime, NULL) == OS64_JS_OK &&
          os64_js_marker_set(runtime, NULL, NULL) == OS64_JS_OK,
          "dispatch: caller storage released before ledger reset");
    os64_js_ledger_reset(runtime);
    check(os64_js_ledger_totals(runtime, &t) && ledger_sum(&t) == 0 && t.samples == 0, "ledger: reset zeroes it");
    cursor = 0;
    check(!os64_js_ledger_sample(runtime, &cursor, &s), "ledger: reset hides the old profile rows");
    check(os64_js_ledger_enable(runtime, OS64_JS_LEDGER_PROFILE, 1) == OS64_JS_OK &&
          execute_fixture(runtime, "let wide=[];for(let i=0;i<640;i++)"
                           "wide.push(Function('for(let j=0;j<20000;j++);return '+i));"
                           "for(let i=0;i<wide.length;i++)if(wide[i]()!==i)throw i", &outcome) == OS64_JS_OK,
          "ledger: sample hundreds of distinct bytecode functions");
    check(os64_js_ledger_enable(runtime, 0, 0) == OS64_JS_OK && os64_js_ledger_totals(runtime, &t),
          "ledger: pausing sampling preserves the accumulated profile");
    uint64_t accounted = 0;
    cursor = 0;
    seen = 0;
    while (os64_js_ledger_sample(runtime, &cursor, &s)) {
        seen++;
        accounted += s.samples;
    }
    check(seen >= 640 && !t.samples_lost && accounted == t.samples,
          "ledger: iteration reaches late rows and accounts for the sample total");
    os64_js_ledger_disable(runtime);
    check(!os64_js_ledger_totals(runtime, &t), "ledger: disabled, it answers nothing");
    check(execute_fixture(runtime, "work();1", &outcome) == OS64_JS_OK, "ledger: disabled, script and host calls run");

    check(os64_js_ledger_enable(runtime, 0, 0) == OS64_JS_OK, "ledger: enabled again without a profile");
    os64_js_ledger_push(runtime, OS64_JS_LEDGER_ENGINE);
    os64_js_destroy(runtime);
    check(1, "ledger: a runtime destroyed with the ledger on and a frame open");
    ledger_fixture = NULL;
}

/* THE COLLECTOR'S COUNTS (os64_js_collector, patch 0047): kept whether or not
 * the ledger runs. Cycles made by script and left behind are what an
 * allocation-asked run frees; every run is counted, walked and timed; the
 * bytes after a run that freed cycles are fewer than before; and the counts
 * agree with the ledger's collector frames run for run. */
static void collector_cases(void)
{
    os64_js_collector_t c;
    os64_js_collector(NULL, &c);
    check(c.runs == 0 && c.walked == 0 && c.ticks == 0, "collector: NULL reads zero");
    os64_js_config_t config = fixture_config();
    config.limits.execution_ms = 60000;
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t outcome;
    if (os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &outcome) != OS64_JS_OK || runtime == NULL) {
        check(0, "collector: the fixture runtime is made");
        return;
    }
    os64_js_collector_t before;
    os64_js_collector(runtime, &before);
    check(before.threshold > 0, "collector: the next run's threshold is said");
    static const char cycles[] =
        "for(let i=0;i<200000;i++){const a={},b={a};a.b=b}1";
    check(execute_fixture(runtime, cycles, &outcome) == OS64_JS_OK, "collector: the cycles are made");
    os64_js_collector(runtime, &c);
    uint64_t runs = c.runs - before.runs;
    check(runs >= 1 && c.runs_by_allocation - before.runs_by_allocation == runs,
          "collector: the allocation threshold asked for every run");
    check(c.walked > before.walked && c.walked_most > 0 && c.walked_most <= c.walked,
          "collector: the runs walked the GC objects, and the most one run walked is said");
    check(c.freed - before.freed >= 1000, "collector: the runs freed the cycles left behind");
    check(c.bytes_after - before.bytes_after < c.bytes_before - before.bytes_before,
          "collector: a run that freed cycles leaves fewer bytes than it found");
    check(c.ticks > before.ticks && c.ticks_most > 0 && c.ticks_most <= c.ticks,
          "collector: each run timed on the ledger's clock, with the longest");
    check(os64_js_ledger_enable(runtime, 0, 0) == OS64_JS_OK, "collector: the ledger started beside it");
    os64_js_collector(runtime, &before);
    check(execute_fixture(runtime, cycles, &outcome) == OS64_JS_OK, "collector: the cycles are made again");
    os64_js_collector(runtime, &c);
    os64_js_ledger_totals_t t;
    check(os64_js_ledger_totals(runtime, &t) && c.runs - before.runs == t.count[OS64_JS_LEDGER_COLLECTOR] &&
          c.runs > before.runs, "collector: its runs are the ledger's collector frames, one for one");
    os64_js_destroy(runtime);
}

/* THE COLLECTOR UNDER THE LIMIT (patch 0048). With the heap's live part at
 * seven tenths of the limit, half as much again is past it: upstream's
 * threshold would wait for a heap the limit refuses, and a page making
 * garbage there would fail with the collector never asked. Here:
 * - garbage made with the live part at seven tenths, then at 99.2% of the
 *   limit, is collected and nothing is refused, and so is
 *   garbage of strings too large for the last stretch, which the margin
 *   leaves room for;
 * - a heap that is all live, from inside the margin (a sixteenth of the
 *   limit) to its refusal, is walked by at most 8 runs; dropped and filled
 *   again with garbage, it is collected;
 * - a host's threshold of -1 survives its own collection.
 * Each phase is a runtime of its own at the fixture's 16 MiB. */
#include "os64/fmt.h"
static os64_js_runtime_t *limit_runtime(void)
{
    os64_js_config_t config = fixture_config();
    config.limits.execution_ms = 60000;
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t outcome;
    if (os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &outcome) != OS64_JS_OK) return NULL;
    return runtime;
}

/* Live objects, each with a string of about a kilobyte, chained in a list
 * (so no array grows by a large step near the limit), until the heap holds
 * `share` thousandths of the engine's limit: in rounds that each go half the
 * way left at no less than 4 KiB an object, so a round overshoots by at
 * most an object. */
static bool limit_fill(os64_js_runtime_t *runtime, uint64_t limit, unsigned share)
{
    char source[256];
    size_t target = (size_t)(limit * share / 1000);
    for (size_t heap = os64_js_heap_bytes(runtime); heap < target; heap = os64_js_heap_bytes(runtime)) {
        size_t count = (target - heap) / 2 / 4096 + 1;
        os64_snprintf(source, sizeof(source),
                      "globalThis.live=globalThis.live||null;for(let i=0;i<%lu;i++)live={n:live,s:'x'.repeat(1000)+i};1",
                      (unsigned long)count);
        os64_js_outcome_t outcome;
        if (execute_fixture(runtime, source, &outcome) != OS64_JS_OK) return false;
    }
    return true;
}

static const char kLimitGarbage[] =
    "for(let i=0;i<40000;i++){const a={s:'y'.repeat(1000)+i},b={a};a.b=b}1";
/* Each cycle's string is made after its objects, and is larger than the
 * last stretch (a 256th of the limit) but well inside the margin: a run that
 * waited for the last stretch would leave no room for it. */
static const char kLimitLargeGarbage[] =
    "for(let i=0;i<400;i++){const a={},b={a};a.b=b;a.s='w'.repeat(200000)+i}1";

static void collector_limit_cases(void)
{
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = limit_runtime();
    if (runtime == NULL) {
        check(0, "limit: the fixture runtime is made");
        return;
    }
    os64_js_collector_t c;
    os64_js_collector(runtime, &c);
    uint64_t limit = c.limit;
    check(limit > 0 && limit <= fixture_config().limits.memory_bytes, "limit: the engine's limit is said");
    check(limit_fill(runtime, limit, 700), "limit: the live part filled to seven tenths");
    check(execute_fixture(runtime, kLimitGarbage, &outcome) == OS64_JS_OK,
          "limit: garbage beside a live part of seven tenths is collected, nothing refused");
    os64_js_collector(runtime, &c);
    check(c.runs_by_limit >= 1 && c.refused_by_limit == 0,
          "limit: the runs there waited for a threshold the limit lowered");
    check(c.threshold < limit, "limit: the next threshold is below the limit");
    check(execute_fixture(runtime, kLimitLargeGarbage, &outcome) == OS64_JS_OK,
          "limit: garbage of strings larger than the last stretch is collected with room left for each");
    os64_js_collector(runtime, &c);
    check(c.refused_by_limit == 0, "limit: nothing refused for them");
    os64_js_destroy(runtime);

    runtime = limit_runtime();
    if (runtime == NULL) {
        check(0, "limit: the second runtime is made");
        return;
    }
    check(limit_fill(runtime, limit, 992), "limit: the live part filled to 99.2% of the limit, past the step from it");
    check(execute_fixture(runtime, kLimitGarbage, &outcome) == OS64_JS_OK,
          "limit: garbage in the last stretch before the limit is collected");
    os64_js_collector(runtime, &c);
    check(c.refused_by_limit == 0 && c.threshold < limit, "limit: nothing refused, and the threshold below the limit");
    os64_js_destroy(runtime);

    runtime = limit_runtime();
    if (runtime == NULL) {
        check(0, "limit: the third runtime is made");
        return;
    }
    check(limit_fill(runtime, limit, 950), "limit: the live part filled inside the margin");
    os64_js_collector_t before;
    os64_js_collector(runtime, &before);
    check(execute_fixture(runtime, "for(let i=0;;i++)live={n:live,s:'z'.repeat(1000)+i}", &outcome) != OS64_JS_OK,
          "limit: a heap that is all live is refused at last");
    os64_js_collector(runtime, &c);
    check(c.refused_by_limit > before.refused_by_limit, "limit: the refusal is counted");
    check(c.runs - before.runs <= 8, "limit: at most 8 runs walk an all-live heap from inside the margin to its refusal");
    os64_js_destroy(runtime);

    /* Filled to 99.9% of the limit (a refusal fails a runtime for good, so
     * this one stops short of it), the last runs leave the heap nearer the
     * limit than a 256th; dropped whole, it shrinks far below that, and
     * filled again with cycles it is collected. */
    runtime = limit_runtime();
    if (runtime == NULL) {
        check(0, "limit: the shrinking runtime is made");
        return;
    }
    check(limit_fill(runtime, limit, 999), "limit: the live part filled to 99.9% of the limit");
    check(execute_fixture(runtime, "live=null;1", &outcome) == OS64_JS_OK, "limit: the live part dropped");
    os64_js_collector(runtime, &before);
    check(execute_fixture(runtime, kLimitGarbage, &outcome) == OS64_JS_OK,
          "limit: a heap that shrank and filled with garbage is collected, however full the last run left it");
    os64_js_collector(runtime, &c);
    check(c.runs > before.runs && c.refused_by_limit == before.refused_by_limit, "limit: runs came, nothing refused");
    os64_js_destroy(runtime);

    /* A host that turned automatic runs off (a threshold of -1) and collects
     * by hand keeps them off. */
    runtime = limit_runtime();
    os64_js_realm_t *realm = runtime != NULL ? os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &outcome) : NULL;
    JSContext *context = realm != NULL ? os64_js_realm_context(realm, OS64_JS_ABI_ID, &outcome) : NULL;
    if (context == NULL) {
        check(0, "limit: the fourth runtime and its context are made");
        if (runtime != NULL) os64_js_destroy(runtime);
        return;
    }
    JS_SetGCThreshold(JS_GetRuntime(context), (size_t)-1);
    JS_RunGC(JS_GetRuntime(context));
    os64_js_collector(runtime, &c);
    check(c.threshold == (uint64_t)(size_t)-1, "limit: a host's collection leaves automatic runs off");
    os64_js_destroy(runtime);
}
