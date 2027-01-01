/* Reuse R1's heap, syscall and fatal-exit fixtures. Its renamed entry keeps
 * those fixture checks available without running them in this wrapper suite. */
#define main js_port_fixture_main
#define os64_write js_port_fixture_write
#include "test_js_port_host.c"
#undef os64_write
#undef main
#include <pthread.h>
#include <sched.h>
#include "../userland/libjs/tests/cases.h"
#include "os64/io.h"
#define JS_TEARDOWN_HOST
#include "../userland/libjs/tests/teardown.h"

/* Observe the runtime's native call boundary without replacing execution.
 * The module watcher test checks which captured intrinsic is invoked. */
static JSContext *realm_watch_context;
static JSValue realm_watch_then;
static unsigned realm_watch_calls;
JSValue js_realm_observed_call(JSContext *context, JSValueConst function,
                               JSValueConst self, int argc, JSValueConst *argv)
{
    if (realm_watch_context != NULL) {
        check(context == realm_watch_context && JS_VALUE_GET_TAG(function) == JS_VALUE_GET_TAG(realm_watch_then) &&
              JS_VALUE_GET_PTR(function) == JS_VALUE_GET_PTR(realm_watch_then),
              "module watcher invokes its owner's captured intrinsic then");
        realm_watch_calls++;
    }
    return JS_Call(context, function, self, argc, argv);
}

static const char *input_bytes;
static size_t input_length, input_position, read_limit = SIZE_MAX;
static unsigned input_opens, input_closes;
static int64_t open_error, read_error, close_error, output_error;
static size_t read_fail_at = SIZE_MAX, output_fail_at = SIZE_MAX;
static int64_t loading_time;
static int64_t monotonic = 10000000, clock_step;
static os64_js_runtime_t *cancel_on_read;
static size_t cancel_read_at;

int64_t os64_open(const char *path, const char *mode)
{
    check(path != NULL && strcmp(mode, "r") == 0, "file helper opens read-only");
    input_opens++;
    input_position = 0;
    return open_error ? open_error : 73;
}
int64_t os64_read(int32_t handle, void *buffer, size_t size)
{
    check(handle == 73 && size != 0, "file helper reads its owned input");
    if (input_position >= read_fail_at) return read_error;
    size_t n = input_length - input_position;
    size_t before = input_position;
    if (n > size) n = size;
    if (n > read_limit) n = read_limit;
    memcpy(buffer, input_bytes + input_position, n);
    input_position += n;
    monotonic += loading_time;
    if (cancel_on_read && before >= cancel_read_at) os64_js_cancel(cancel_on_read);
    return (int64_t)n;
}
int64_t os64_close(int32_t handle)
{
    check(handle == 73, "file helper closes its owned input");
    input_closes++;
    return close_error;
}
static bool realm_output_recording;
static char realm_output_bytes[2][512];
static size_t realm_output_lengths[2];
/* Handle 103 records each write apart, so line mode's one write a line can
 * be counted. */
static char line_writes[8][1100];
static size_t line_write_lengths[8], line_write_count;
/* Handle 44, the console cases' own plain-mode output: room for a line at
 * its cap, and the writes counted, one a console line. */
static char console_bytes[65536];
static size_t console_len, console_writes;
int64_t os64_write(int32_t handle, const void *bytes, size_t size)
{
    if (realm_output_recording && (handle == 101 || handle == 102)) {
        unsigned at = (unsigned)(handle - 101);
        if (size >= sizeof(realm_output_bytes[at]) - realm_output_lengths[at]) return -1;
        memcpy(realm_output_bytes[at] + realm_output_lengths[at], bytes, size);
        realm_output_lengths[at] += size;
        return (int64_t)size;
    }
    if (handle == 103) {
        if (line_write_count == 8 || size >= sizeof(line_writes[0])) return -1;
        memcpy(line_writes[line_write_count], bytes, size);
        line_writes[line_write_count][size] = '\0';
        line_write_lengths[line_write_count++] = size;
        return (int64_t)size;
    }
    if (handle == 44) {
        console_writes++;
        if (size > sizeof(console_bytes) - 1 - console_len) return -1;
        memcpy(console_bytes + console_len, bytes, size);
        console_len += size;
        console_bytes[console_len] = '\0';
        return (int64_t)size;
    }
    if (handle != 2 && output_len >= output_fail_at) return output_error;
    return js_port_fixture_write(handle, bytes, size);
}

static int clock_error;
static int64_t clock_reads;
int64_t os64_micros(void)
{
    clock_reads++;
    if (clock_error) return clock_error;
    monotonic += clock_step;
    return monotonic;
}

static void tracked_allocator_cases(void)
{
    JSPortAllocator owner = {.allocation_limit = 4096, .tracked = true};
    JSMallocState state = {.malloc_limit = SIZE_MAX, .opaque = &owner};
    const JSMallocFunctions *f = &jsport_tracked_malloc_functions;
    void *a = f->js_malloc(&state, 17);
    check(a != NULL && (uintptr_t)a % _Alignof(max_align_t) == 0 &&
          f->js_malloc_usable_size(a) >= 17 && owner.live_blocks == 1 &&
          owner.live_bytes == state.malloc_size, "tracked payload is aligned and metadata is charged");
    if (a == NULL) return;
    memset(a, 0x5a, 17);
    void *b = f->js_malloc(&state, 31);
    check(b != NULL && owner.live_blocks == 2, "ledger links a second block");
    size_t bytes = state.malloc_size;
    owner.allocation_limit = bytes;
    check(f->js_realloc(&state, a, 4096) == NULL && state.malloc_size == bytes &&
          owner.live_bytes == bytes && ((unsigned char *)a)[16] == 0x5a,
          "tracked over-budget growth preserves bytes links and charge");
    owner.allocation_limit = SIZE_MAX;
    check(f->js_malloc(&state, SIZE_MAX) == NULL && f->js_realloc(&state, a, SIZE_MAX) == NULL &&
          owner.live_bytes == bytes, "tracked header arithmetic refuses overflow");
    cut_arm(&engine_cut, attempts + 1);
    check(f->js_realloc(&state, a, 4096) == NULL && owner.live_bytes == bytes,
          "tracked allocation refusal preserves the ledger");
    cut_disarm(&engine_cut);
    a = f->js_realloc(&state, a, 257);
    check(a != NULL && ((unsigned char *)a)[16] == 0x5a && owner.live_blocks == 2 &&
          owner.live_bytes == state.malloc_size, "tracked resize replaces an interior ledger link");
    f->js_free(&state, b);
    check(owner.live_blocks == 1 && owner.live_bytes == state.malloc_size,
          "tracked free repairs neighboring links");
    check(f->js_realloc(&state, a, 0) == NULL && owner.live_blocks == 0 &&
          owner.live_bytes == 0 && state.malloc_size == 0, "tracked zero resize releases the ledger");
    void *raw = f->js_malloc(&state, 111);
    check(raw != NULL && owner.live_blocks == 1, "direct reclamation fixture allocated");
    jsport_allocator_reclaim(&owner);
    check(owner.blocks == NULL && owner.live_blocks == 0 && owner.live_bytes == 0 && live == 0,
          "ledger bulk reclaim frees storage without allocator state or engine entry");
}

static void tracked_construction_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t outcome;
    size_t begin = attempts;
    check(os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM,
          OS64_JS_ABI_ID, &runtime, &outcome) == OS64_JS_OK, "tracked constructor baseline");
    size_t inventory = attempts - begin;
    if (runtime == NULL) return;
    os64_js_destroy(runtime);
    for (size_t cut = 1; cut <= inventory; cut++) {
        cut_arm(&engine_cut, attempts + cut);
        os64_js_status_t result = os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM,
            OS64_JS_ABI_ID, &runtime, &outcome);
        cut_disarm(&engine_cut);
        check(result == OS64_JS_HOST_FAILURE && runtime == NULL && live == 0,
              "tracked constructor allocation refusal publishes no handle and reclaims its ledger");
        if (runtime != NULL) os64_js_destroy(runtime);
    }
    runtime = create_fixture(&config);
    if (runtime == NULL) return;
    size_t baseline = live;
    for (unsigned i = 0; i < 3; i++) {
        os64_js_runtime_t *leaking = NULL;
        check(os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM,
              OS64_JS_ABI_ID, &leaking, &outcome) == OS64_JS_OK, "peer leaking runtime constructed");
        if (leaking == NULL) break;
        JSContext *context = os64_js_context(leaking, OS64_JS_ABI_ID, &outcome);
        check(!JS_IsException(JS_NewObject(context)), "peer object deliberately lost");
        os64_js_teardown_report_t report;
        os64_js_destroy_report(leaking, &report);
        check(report.leaked && live == baseline && execute_fixture(runtime, "42", &outcome) == OS64_JS_OK,
              "reclamation leaves a separate runtime and its allocations usable");
    }
    os64_js_destroy(runtime);
}

/* Patch 0013: a prototype set whose shape copy is refused gives back the
 * reference it took on the new prototype. Two fresh objects share their
 * shape, so setting one's prototype must copy it. The set's allocations
 * are counted on a first run and each refused in turn (as the compile
 * sweep does: the target core's arenas may make none to count, the
 * instrumented engine makes the copy's own), and after every one the
 * runtime's teardown finds nothing left. */
static void set_prototype_refused_cases(void)
{
    os64_js_config_t config = fixture_config();
    size_t count = 0;
    {
        os64_js_runtime_t *runtime = NULL;
        os64_js_outcome_t outcome;
        if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID,
                                         &runtime, &outcome) != OS64_JS_OK || runtime == NULL) {
            check(false, "prototype set fixture constructed");
            return;
        }
        JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
        JSValue proto = JS_NewObject(context), object = JS_NewObject(context), sibling = JS_NewObject(context);
        size_t start = attempts;
        check(JS_SetPrototype(context, object, proto) == 1, "an unrefused prototype set succeeds");
        count = attempts - start;
        JS_FreeValue(context, sibling);
        JS_FreeValue(context, object);
        JS_FreeValue(context, proto);
        os64_js_teardown_report_t report;
        os64_js_destroy_report(runtime, &report);
        check(!report.leaked, "an unrefused prototype set leaves nothing for teardown");
    }
    unsigned refused = 0;
    for (size_t cut = 1; cut <= count; cut++) {
        os64_js_runtime_t *runtime = NULL;
        os64_js_outcome_t outcome;
        if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID,
                                         &runtime, &outcome) != OS64_JS_OK || runtime == NULL) {
            check(false, "prototype set fixture constructed");
            return;
        }
        JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
        JSValue proto = JS_NewObject(context), object = JS_NewObject(context), sibling = JS_NewObject(context);
        cut_arm(&engine_cut, attempts + cut);
        int set = JS_SetPrototype(context, object, proto);
        cut_disarm(&engine_cut);
        if (set < 0) {
            refused++;
            JS_FreeValue(context, JS_GetException(context));
        }
        JS_FreeValue(context, sibling);
        JS_FreeValue(context, object);
        JS_FreeValue(context, proto);
        os64_js_teardown_report_t report;
        os64_js_destroy_report(runtime, &report);
        check(!report.leaked, "a prototype set, refused or not, leaves nothing for teardown to find");
    }
    check(refused == count, "each of the set's allocations, refused, refuses the set");
}

static void clock_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    config.limits.execution_ms = 10;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    clock_step = 1000;
    check(execute_fixture(runtime, "try{for(;;){}}catch(e){}", &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_EXECUTION, "caught interrupt remains execution limit");
    clock_step = 0; os64_js_destroy(runtime);
    runtime = create_fixture(&config);
    if (!runtime) return;
    const char *source = "Promise.resolve().then(()=>{});";
    check(os64_js_eval(runtime, source, strlen(source), "deadline.js", &outcome) == OS64_JS_OK && outcome.jobs_pending,
          "deadline test queues work");
    monotonic += 10000;
    check(os64_js_drain_jobs(runtime, 0, &outcome) == OS64_JS_BAD_ARGUMENT && outcome.jobs_pending,
          "bad slice leaves expired turn unmodified");
    check(os64_js_eval(runtime, "true", 4, "busy", &outcome) == OS64_JS_BUSY,
          "busy evaluation cannot replace expired turn");
    check(os64_js_drain_jobs(runtime, 1, &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_EXECUTION && outcome.jobs_executed == 0,
          "resumed slice keeps original deadline");
    os64_js_destroy(runtime);
    runtime = create_fixture(&config);
    if (!runtime) return;
    clock_step = 1000;
    check(execute_fixture(runtime, "throw {toString(){for(;;){}}}", &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_EXECUTION, "exception conversion retains execution budget");
    clock_step = 0; os64_js_destroy(runtime);
    runtime = create_fixture(&config);
    if (!runtime) return;
    clock_error = -17;
    check(execute_fixture(runtime, "true", &outcome) == OS64_JS_HOST_FAILURE && outcome.host_error == -17,
          "runtime clock failure preserves host code");
    clock_error = 0; os64_js_destroy(runtime);
    clock_error = -19; runtime = (void *)1;
    check(os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &outcome) == OS64_JS_HOST_FAILURE &&
          outcome.host_error == -19 && !runtime, "constructor clock failure publishes no runtime");
    clock_error = 0;
}

static void diagnostic_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    os64_js_outcome_t outcome;
    check(execute_fixture(runtime, "throw {toString(){throw Error('secondary')},get stack(){throw Error('stack')}}",
          &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "unavailable"),
          "secondary diagnostic exceptions keep fixed fallback");
    check(execute_fixture(runtime, "true", &outcome) == OS64_JS_OK, "secondary exceptions are cleared");
    char name[512]; memset(name, 'n', sizeof(name)); name[sizeof(name)-1] = 0;
    const char *source = "throw Error('x'.repeat(2048))";
    check(os64_js_run(runtime, source, strlen(source), name, &outcome) == OS64_JS_EXCEPTION &&
          outcome.diagnostic_truncated && strlen(outcome.message) == OS64_JS_MESSAGE_CAP-1 &&
          strlen(outcome.source_name) == OS64_JS_SOURCE_NAME_CAP-1 &&
          outcome.line == 0 && outcome.column == 0, "diagnostics truncate and mark unavailable structured location");
    check(execute_fixture(runtime,
          "globalThis.touched=false;const e=new Error('safe');Object.defineProperty(e,'message',{get(){touched=true;throw 1}});"
          "Object.defineProperty(e,'stack',{get(){touched=true;throw 1}});Promise.reject(e)", &outcome) == OS64_JS_UNHANDLED_REJECTION,
          "rejection checkpoint avoids Error accessors");
    check(execute_fixture(runtime, "if(touched)throw Error('getter ran')", &outcome) == OS64_JS_OK,
          "rejection accessors did not execute");
    /* The uncaught report as Chrome's (CHROME_LIKE.md CL.40): an Error's head
     * from what its chain holds as data and a Proxy by its kind, running
     * nothing; any other object by ToString. A name held by an accessor is
     * no name, and nothing further up is asked. */
    check(execute_fixture(runtime,
          "globalThis.ran='';class GE extends Error{};"
          "Object.defineProperty(GE.prototype,'name',{get(){ran+='name';return 'G'}});"
          "const g=new GE('held');g.toString=function(){ran+='toString';return 'T'};throw g", &outcome) ==
          OS64_JS_EXCEPTION && strcmp(outcome.message, "held") == 0, "an uncaught Error's head is its data");
    check(execute_fixture(runtime,
          "throw new Proxy(new Error('p'),{get(){ran+='get'},getPrototypeOf(){ran+='proto';return null}})",
          &outcome) == OS64_JS_EXCEPTION && strcmp(outcome.message, "[object Proxy]") == 0,
          "an uncaught Proxy is named by its kind");
    check(execute_fixture(runtime, "throw {toString(){ran+='plain';return 'plain text'}}", &outcome) ==
          OS64_JS_EXCEPTION && strcmp(outcome.message, "plain text") == 0, "an uncaught object is its ToString");
    check(execute_fixture(runtime, "throw Symbol('thrown')", &outcome) == OS64_JS_EXCEPTION &&
          strcmp(outcome.message, "Symbol(thrown)") == 0, "an uncaught Symbol is its description");
    check(execute_fixture(runtime, "if(ran!=='plain')throw Error('ran '+ran)", &outcome) == OS64_JS_OK,
          "the uncaught report ran only the plain object's ToString");
    /* The name and the message: the first of each on the whole chain, as
     * data (chrome_f317r.txt's `uncaught` rows). */
    static const struct { const char *script, *head, *name; } kHeads[] = {
        {"class A extends TypeError{};class B extends A{};class C extends B{};throw new C('m')", "TypeError: m",
         "a name three up"},
        {"var e=new Error('m'),p=e;for(var i=0;i<10;i++){var q=Object.create(Object.getPrototypeOf(p));"
         "Object.setPrototypeOf(p,q);p=q}p.name='Top';throw e", "Top: m", "a name ten up"},
        {"var e=new Error('m'),p=Object.create(Error.prototype);Object.defineProperty(p,'name',{get(){ran+='g'}});"
         "Object.setPrototypeOf(e,Object.create(p));throw e", "m",
         "an accessor name, nothing further up asked"},
        {"var e=new Error('m');e.name=42;throw e", "m", "a name that is not a string"},
        {"var e=new Error('m');e.name='';throw e", "m", "an empty name"},
        {"var e=new Error('m');Object.setPrototypeOf(e,null);throw e", "m", "no name on the chain"},
        {"var e=new Error('m');Object.setPrototypeOf(e,new Proxy(Error.prototype,{get(){ran+='p'},"
         "getOwnPropertyDescriptor(){ran+='p'}}));throw e", "m", "a Proxy ends the walk, asked nothing"},
        {"var e=new Error('m'),n=Object.create(new Proxy(Error.prototype,{get(){ran+='p'}}));n.name='Named';"
         "Object.setPrototypeOf(e,n);throw e", "Named: m", "a name before the Proxy"},
        {"var f=function(){};Object.setPrototypeOf(f,Error.prototype);var e=new Error('m');"
         "Object.setPrototypeOf(e,Object.create(f));throw e", "f: m", "a function's own name"},
        {"var e=new Error();Object.defineProperty(e,'message',{get(){ran+='m'}});throw e", "Error",
         "an accessor message"},
        {"var e=new Error();Object.setPrototypeOf(e,Object.create(Object.create(Error.prototype,"
         "{message:{value:'pm'}})));throw e", "Error: pm", "a message two up"},
    };
    for (size_t i = 0; i < sizeof(kHeads) / sizeof(kHeads[0]); i++) {
        char name[96];
        snprintf(name, sizeof(name), "an uncaught Error's head: %s", kHeads[i].name);
        char script[512];
        snprintf(script, sizeof(script), "(function(){%s})()", kHeads[i].script);
        check(execute_fixture(runtime, script, &outcome) == OS64_JS_EXCEPTION &&
              strcmp(outcome.message, kHeads[i].head) == 0, name);
    }
    check(execute_fixture(runtime, "if(ran!=='plain')throw Error('ran '+ran)", &outcome) == OS64_JS_OK,
          "the heads ran no getter and no trap");
    os64_js_destroy(runtime);
}

/* Patch 0014: the v flag's ClassSetCharacter rules hold inside a class and
 * a class string, and nowhere else: an atom outside a class may be a slash,
 * a hyphen or a doubled punctuator, as it may be with the u flag. */
static void regexp_unicode_sets_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    os64_js_outcome_t outcome;
    check(execute_fixture(runtime,
          "if(!new RegExp('^(?:http://a-b.example)$','v').test('http://a-b.example'))throw Error('slash, hyphen');"
          "if(!/a::b@@c/v.test('a::b@@c'))throw Error('doubled punctuators outside a class');"
          "if(new RegExp('^(?:a/b)$','v').test('a-b'))throw Error('the slash is a character');", &outcome) == OS64_JS_OK,
          "a v-flag atom outside a class may be a slash, a hyphen or a doubled punctuator");
    static const char *const refused[] = {"/[a-]/v", "/[(]/v", "/[a&&&b]/v", "/[\\q{a/b}]/v", "/[\\q{a::b}]/v"};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
        check(execute_fixture(runtime, refused[i], &outcome) == OS64_JS_EXCEPTION, "a v-flag class keeps its rules");
    check(execute_fixture(runtime, "if(!/[\\q{a\\-b}]/v.test('a-b'))throw Error('escaped')", &outcome) == OS64_JS_OK,
          "a class string's escaped hyphen is a class atom's");
    os64_js_destroy(runtime);
}

static void allocation_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    for (size_t budget = 4096; budget <= 1024*1024; budget *= 2) {
        config.limits.memory_bytes = budget;
        os64_js_runtime_t *limited = NULL;
        os64_js_status_t result = os64_js_create(&config, OS64_JS_ABI_ID, &limited, &outcome);
        check((result == OS64_JS_LIMIT && outcome.limit == OS64_JS_LIMIT_MEMORY && !limited) ||
              (result == OS64_JS_OK && limited), "constructor ceiling uses recoverable memory verdict");
        os64_js_destroy(limited);
        check(live == 0, "constructor ceiling reclaims partial engine");
    }
    config = fixture_config();
    size_t start = attempts;
    os64_js_runtime_t *runtime = create_fixture(&config);
    size_t allocations = attempts - start;
    if (!runtime) return;
    os64_js_destroy(runtime);
    for (size_t i = 1; i <= allocations; i++) {
        cut_arm(&engine_cut, attempts + i);
        runtime = NULL;
        os64_js_status_t value = os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &outcome);
        cut_disarm(&engine_cut);
        check(value == OS64_JS_HOST_FAILURE && !runtime && outcome.host_error == 0,
              "constructor allocation failure is unpublished and classified");
        if (runtime) os64_js_destroy(runtime);
        check(live == 0, "partial constructor reclaims native and engine storage");
    }
    runtime = create_fixture(&config);
    if (!runtime) return;
    char source[8192]; memset(source, ' ', sizeof(source)); memcpy(source, "true", 4);
    cut_arm(&engine_cut, attempts + 1);
    check(os64_js_run(runtime, source, sizeof(source), "allocation.js", &outcome) == OS64_JS_HOST_FAILURE,
          "source buffer allocation failure is host failure");
    cut_disarm(&engine_cut);
    check(os64_js_eval(runtime, "true", 4, "after", &outcome) == OS64_JS_FAILED_RUNTIME,
          "allocation failure retires runtime");
    os64_js_destroy(runtime);
}

/* Every allocation an eval of one script makes is failed in turn, on a
 * fresh raw engine that has run the script whole once: no cut crashes or
 * asserts, each cut that lets the script finish answers its value, each
 * cut it cannot finish answers exactly InternalError: "out of memory", and
 * the engine's storage is all reclaimed. The whole run is counted as the
 * bound, but what it made for the first time (the script's atoms) a later
 * eval finds made, so the sweep ends at the first cut no allocation meets.
 * Both probes run it (tools/test_js_runtime_host.sh): the target core
 * fails an arena at a time, the instrumented engine each small allocation
 * alone, which is what reaches the parser's paths. */
static void compile_failure_sweep(const char *name, const char *source)
{
    JSRuntime *engine = JS_NewRuntime();
    JSContext *context = engine != NULL ? JS_NewContext(engine) : NULL;
    if (context == NULL) {
        check(false, "compile failure: an engine to compile in");
        if (engine) JS_FreeRuntime(engine);
        return;
    }
    size_t length = strlen(source);
    size_t start = attempts;
    JSValue whole = JS_Eval(context, source, length, "compile.js", JS_EVAL_TYPE_GLOBAL);
    size_t count = attempts - start;
    int32_t expected = 0;
    check(!JS_IsException(whole) && JS_ToInt32(context, &expected, whole) == 0, "compile failure: the script runs whole");
    JS_FreeValue(context, whole);
    unsigned out_of_memory = 0, wrong = 0;
    size_t swept = 0;
    for (size_t cut = 1; cut <= count; cut++) {
        cut_arm(&engine_cut, attempts + cut);
        JSValue value = JS_Eval(context, source, length, "compile.js", JS_EVAL_TYPE_GLOBAL);
        bool reached = cut_end(&engine_cut);
        if (!JS_IsException(value)) {
            int32_t got = 0;
            if (JS_ToInt32(context, &got, value) != 0 || got != expected) {
                fprintf(stderr, "compile failure: %s cut %zu answered %d, not %d\n",
                        name, cut, (int)got, (int)expected);
                wrong++;
            }
            JS_FreeValue(context, value);
            if (!reached) break;
            swept++;
            continue;
        }
        swept++;
        JSValue error = JS_GetException(context);
        const char *text = JS_ToCString(context, error);
        if (text != NULL && strcmp(text, "InternalError: out of memory") == 0) out_of_memory++;
        else {
            fprintf(stderr, "compile failure: %s cut %zu answered %s\n", name, cut, text != NULL ? text : "(no text)");
            wrong++;
        }
        if (text) JS_FreeCString(context, text);
        JS_FreeValue(context, error);
    }
    printf("libjs compile failure: %s: %zu cuts, %u out of memory\n", name, swept, out_of_memory);
    check(wrong == 0, "compile failure: each cut is the script's value or out of memory");
    check(out_of_memory > 0, "compile failure: the sweep reaches cuts that are out of memory");
    JS_FreeContext(context);
    JS_FreeRuntime(engine);
    check(live == 0, "compile failure: every cut's storage is reclaimed");
}

/* Patches 0010 and 0011a: an out-of-memory while a script is parsed and
 * made into functions is an exception through the paths they cover. Each
 * script is named for what its sweep reaches:
 * - nested: 0010's script (a child's bytecode emit cut short, read as
 *   another instruction); on the instrumented engine it also reaches a
 *   failed constant-pool add (upstream asserted), a failed closure-variable
 *   add for a local of an enclosing function (upstream's "stack
 *   underflow"), a failed resolve_scope_var read as the next position, and
 *   an emit failure get_lvalue named "invalid assignment left-hand side".
 * - eval_closure: a direct eval in strict code, whose compiled function
 *   reaches the eval's closure and a global through closure-variable adds.
 * - args_arrow, name_arrow: an arrow reading its enclosing function's
 *   `arguments` or name, whose failed add upstream captured as a wild
 *   argument slot (a SEGV).
 * - args_local, name_local: a function reading its own `arguments` or
 *   name, whose failed add upstream looked up as a global (a
 *   ReferenceError, or the wrong answer).
 * - with, eval_var, eval_arg, eval_with (and patch 0017): the
 *   closure-variable adds 0011a checks for a with object, a sloppy direct
 *   eval's variable object, its parameter-scope variable object, and the
 *   variables of code a direct eval compiles inside a with, plus the
 *   assignment through a with (OP_scope_make_ref). A with or a variable
 *   object is tested through a label, so each also reaches resolve_labels
 *   with its output buffer or a relocation refused, which 0017 made an
 *   exception and a clean free. */
static void compile_failure_cases(void)
{
    compile_failure_sweep("nested",
        "(function outer(seed){var total=seed;"
        "function inner(step){var a=step+1,b=a*2,c=b-3,d=c/4,e=d%5,f=e+total;"
        "return [a,b,c,d,e,f,'alpha','beta','gamma','delta'].length+f}"
        "return inner(1)+inner(2)+inner(3)+total})(1)");
    compile_failure_sweep("eval_closure",
        "(function(){'use strict';var v=41;return eval('(function(){return v+1})')()})()");
    compile_failure_sweep("args_arrow", "(function f(){return (()=>arguments.length)()})(1,2)");
    compile_failure_sweep("name_arrow", "(function h(){return (()=>typeof h)().length})()");
    compile_failure_sweep("args_local", "(function f(){return arguments.length})(1,2)");
    compile_failure_sweep("name_local", "(function g(){return (typeof g).length})()");
    compile_failure_sweep("with", "(function(o){var t=0;with(o){(function(){t=x+1})()}return t})({x:41})");
    compile_failure_sweep("eval_var", "var q=1;(function(){eval('var y=40');return function(){return y+q+1}})()()");
    compile_failure_sweep("eval_arg", "var q=40;(function(a=eval('1'),f=function(){return a+q+1}){return f()})()");
    compile_failure_sweep("eval_with", "(function(o){with(o){return eval('(function(){return w+1})')()}})({w:41})");
}

/* Sweeps that reach a parser out-of-memory path DEBTS.md still books, so
 * the suite does not run them; `--compile-failure-pending [name]` runs
 * them by hand, and each becomes a suite case when its path is paid.
 * - loop_arrow_class: an arrow and a destructuring swap (the lookahead
 *   that swallows a failed atom, then a SyntaxError) and a class method's
 *   `this` (a failed pseudo-variable add, a wrong value), with a loop
 *   through resolve_labels besides (0017 paid that part). */
static void compile_failure_pending(const char *only)
{
    static const struct { const char *name, *source; } pending[] = {
        {"loop_arrow_class",
         "(function outer(seed){var total=seed;"
         "function inner(step){var a=step+1,b=a*2,c=b-3,d=c/4,e=d%5,f=e+total;"
         "return [a,b,c,d,e,f,'alpha','beta','gamma','delta'].length+f}"
         "var sum=(x,y)=>x+y,p=1,q=2;[p,q]=[q,p];"
         "for(var i=0;i<3;i++)total=sum(total,inner(i)+p);"
         "class Box{v=total;get(){return this.v}}"
         "return new Box().get()})(1)"},
    };
    for (size_t i = 0; i < sizeof(pending) / sizeof(pending[0]); i++)
        if (only == NULL || !strcmp(only, pending[i].name)) compile_failure_sweep(pending[i].name, pending[i].source);
}

static JSClassID shared_slot, distinct_slots[8], shared_ids[8];
static void *class_worker(void *opaque)
{
    size_t index = (size_t)opaque;
    for (size_t i = 0; i < 1000; i++) {
        shared_ids[index] = os64_js_class_id(&shared_slot);
        (void)os64_js_class_id(&distinct_slots[index]);
    }
    return NULL;
}
static unsigned cancel_ready;
static JSValue native_ready(JSContext *context, JSValueConst self, int argc, JSValueConst *args)
{
    (void)context; (void)self; (void)argc; (void)args;
    __atomic_store_n(&cancel_ready, 1, __ATOMIC_RELEASE);
    return JS_UNDEFINED;
}
static void *cancel_worker(void *opaque)
{
    while (!__atomic_load_n(&cancel_ready, __ATOMIC_ACQUIRE)) sched_yield();
    os64_js_cancel(opaque);
    return NULL;
}
static void thread_cases(void)
{
    pthread_t threads[8];
    size_t count = 0;
    for (; count < 8; count++) if (pthread_create(&threads[count], NULL, class_worker, (void *)count)) break;
    check(count == 8, "class workers created");
    for (size_t i = 0; i < count; i++) pthread_join(threads[i], NULL);
    for (size_t i = 0; i < count; i++) {
        check(shared_ids[i] == shared_slot && shared_slot && distinct_slots[i] != shared_slot,
              "concurrent class slot gets one shared ID");
        for (size_t j = 0; j < i; j++) check(distinct_slots[i] != distinct_slots[j], "distinct concurrent class IDs");
    }
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(install_native(runtime, "ready", native_ready) >= 0, "cancellation rendezvous installed");
    pthread_t worker;
    int created = pthread_create(&worker, NULL, cancel_worker, runtime);
    check(!created, "cancellation worker created");
    if (!created) {
        os64_js_outcome_t outcome;
        check(execute_fixture(runtime, "ready();for(;;){}", &outcome) == OS64_JS_CANCELLED,
              "cross-thread cancellation interrupts active owner");
        pthread_join(worker, NULL);
    }
    os64_js_destroy(runtime);
}

static void reset_io(const char *source)
{
    input_bytes = source;
    input_length = strlen(source);
    input_opens = input_closes = 0;
    open_error = read_error = close_error = output_error = 0;
    read_fail_at = output_fail_at = read_limit = SIZE_MAX;
    loading_time = 0;
    cancel_on_read = NULL;
    cancel_read_at = 0;
    output_len = 0; write_limit = SIZE_MAX;
}

static void file_boundary_cases(void)
{
    char source[8193];
    for (size_t capacity = 4096; capacity <= 8192; capacity *= 2) {
        os64_js_config_t config = file_boundary_config(capacity);
        os64_js_outcome_t outcome;
        for (size_t extra = 0; extra <= 1; extra++) {
            size_t length = capacity - 1 + extra;
            memset(source, ' ', length);
            memcpy(source, "true", 4);
            source[length] = 0;
            reset_io(source);
            os64_js_runtime_t *runtime = create_fixture(&config);
            if (!runtime) return;
            check(os64_js_run(runtime, source, length, "boundary.js", &outcome) == OS64_JS_OK,
                  "boundary source evaluates within the measured memory budget");
            os64_js_destroy(runtime);
            runtime = create_fixture(&config);
            if (!runtime) return;
            os64_js_status_t result = os64_js_run_file(runtime, "boundary.js", &outcome);
            check(result == OS64_JS_OK || (extra != 0 && result == OS64_JS_LIMIT &&
                  outcome.limit == OS64_JS_LIMIT_MEMORY),
                  "EOF boundary fits the budget and extra input respects the memory ceiling");
            check(input_closes == 1, "boundary load closes its input");
            os64_js_destroy(runtime);
            check(live == 0, "boundary fixtures release all allocations");
        }
    }
    for (unsigned mode = 0; mode < 4; mode++) {
        memset(source, ' ', 4096);
        source[0] = '(';
        memcpy(source + 4091, "true)", 5);
        source[mode == 2 ? 4095 : 4096] = 0;
        reset_io(source);
        os64_js_config_t config = mode == 3 ? fixture_config() : file_boundary_config(4096);
        os64_js_runtime_t *runtime = create_fixture(&config);
        if (!runtime) return;
        if (mode == 0) { read_fail_at = 4095; read_error = -45; close_error = OS64_CLOSE_DEFERRED; }
        if (mode == 1 || mode == 2) { cancel_on_read = runtime; cancel_read_at = 4095; }
        if (mode == 3) read_limit = 137;
        os64_js_outcome_t outcome;
        os64_js_status_t result = os64_js_run_file(runtime, "probe.js", &outcome);
        check(mode == 0 ? result == OS64_JS_HOST_FAILURE && outcome.host_error == -45 :
              mode < 3 ? result == OS64_JS_CANCELLED : result == OS64_JS_OK,
              "boundary probe preserves read error, cancellation and the extra source byte");
        check(input_closes == 1, "probe outcomes close the owned input");
        cancel_on_read = NULL;
        os64_js_destroy(runtime);
        check(live == 0, "probe outcomes release source and runtime allocations");
    }
    reset_io("");
}

static void file_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    reset_io("globalThis.loaded=0;Promise.resolve().then(()=>loaded=42)");
    read_limit = 7; loading_time = 2000000;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(os64_js_run_file(runtime, "fixture.js", &outcome) == OS64_JS_OK &&
          outcome.jobs_executed == 1 && input_closes == 1 &&
          strcmp(outcome.source_name, "fixture.js") == 0,
          "short file reads drain jobs and loading time precedes deadline");
    loading_time = 0;
    check(execute_fixture(runtime, "if(loaded!==42)throw 1", &outcome) == OS64_JS_OK,
          "file source executed in owned context");
    check(os64_js_run_file(runtime, NULL, &outcome) == OS64_JS_BAD_ARGUMENT && input_opens == 1,
          "invalid file path has no IO side effects");
    const char *queued = "Promise.resolve().then(()=>{})";
    check(os64_js_eval(runtime, queued, strlen(queued), "queued", &outcome) == OS64_JS_OK && outcome.jobs_pending,
          "file busy case queues a turn");
    check(os64_js_run_file(runtime, "busy.js", &outcome) == OS64_JS_BUSY && input_opens == 1 && outcome.jobs_pending,
          "file busy refusal preserves queue without opening input");
    os64_js_destroy(runtime);
    for (unsigned mode = 0; mode < 5; mode++) {
        reset_io("globalThis.mustNotRun=true");
        if (mode == 0) open_error = -31;
        if (mode == 1) { read_error = -32; read_fail_at = 0; }
        if (mode == 2) close_error = OS64_CLOSE_NOT_COMMITTED;
        if (mode == 3) close_error = OS64_CLOSE_DEFERRED;
        if (mode == 4) { read_error = -32; read_fail_at = 0; close_error = OS64_CLOSE_DEFERRED; }
        runtime = create_fixture(&config);
        if (!runtime) return;
        int64_t expected = mode == 0 ? -31 : mode == 1 || mode == 4 ? -32 : close_error;
        check(os64_js_run_file(runtime, "errors.js", &outcome) == OS64_JS_HOST_FAILURE &&
              outcome.host_error == expected && input_closes == (mode != 0),
              "file failure preserves first service code and closes owned input");
        check(os64_js_eval(runtime, "true", 4, "after", &outcome) == OS64_JS_FAILED_RUNTIME,
              "file host failure retires runtime");
        os64_js_destroy(runtime);
    }
    config.limits.source_bytes = 4;
    for (unsigned mode = 0; mode < 3; mode++) {
        reset_io(mode == 0 ? "" : mode == 1 ? "true" : "true;");
        runtime = create_fixture(&config);
        if (!runtime) return;
        os64_js_status_t result = os64_js_run_file(runtime, "boundary.js", &outcome);
        check((mode < 2 ? result == OS64_JS_OK : result == OS64_JS_LIMIT && outcome.limit == OS64_JS_LIMIT_SOURCE) &&
              input_closes == 1, "empty, exact and oversized file boundaries close input");
        os64_js_destroy(runtime);
    }
    config = fixture_config();
    char source[12000]; memset(source, ' ', sizeof(source)); memcpy(source, "true", 4); source[sizeof(source)-1] = 0;
    for (unsigned mode = 0; mode < 2; mode++) {
        reset_io(source);
        runtime = create_fixture(&config);
        if (!runtime) return;
        cut_arm(&engine_cut, attempts + mode + 1);
        check(os64_js_run_file(runtime, "allocation.js", &outcome) == OS64_JS_HOST_FAILURE &&
              input_closes == 1, "file initial and growth allocation failures close input");
        check(input_position == (mode == 0 ? 0 : 4096),
              "growth allocation refusal follows the confirmed extra input byte");
        cut_disarm(&engine_cut); os64_js_destroy(runtime);
        check(live == 0, "file allocation failure reclaims buffers and engine");
    }
    reset_io("throw Error('file exception')");
    runtime = create_fixture(&config);
    if (!runtime) return;
    check(os64_js_run_file(runtime, "throw.js", &outcome) == OS64_JS_EXCEPTION && input_closes == 1 &&
          strstr(outcome.message, "file exception"), "file exception retains primary diagnostic");
    check(execute_fixture(runtime, "true", &outcome) == OS64_JS_OK, "file script exception remains reusable");
    os64_js_destroy(runtime);
    reset_io("true");
    int64_t saved_time = monotonic;
    monotonic = INT64_MAX - 2500;
    config.limits.execution_ms = 1;
    runtime = create_fixture(&config);
    if (!runtime) { monotonic = saved_time; return; }
    check(execute_fixture(runtime, "Promise.resolve().then(()=>{})", &outcome) == OS64_JS_OK &&
          outcome.jobs_executed == 1, "file deadline overflow case has prior completed turn");
    loading_time = 1000;
    check(os64_js_run_file(runtime, "overflow.js", &outcome) == OS64_JS_BAD_ARGUMENT && input_closes == 1,
          "late file deadline overflow closes input and rejects execution");
    loading_time = 0;
    check(os64_js_drain_jobs(runtime, 1, &outcome) == OS64_JS_OK && outcome.jobs_executed == 1 &&
          strcmp(outcome.source_name, "runtime-fixture.js") == 0, "file bad argument preserves prior runtime state");
    os64_js_destroy(runtime); monotonic = saved_time;
    config = fixture_config(); reset_io("true");
    runtime = create_fixture(&config);
    if (!runtime) return;
    cancel_on_read = runtime;
    check(os64_js_run_file(runtime, "cancel.js", &outcome) == OS64_JS_CANCELLED && input_closes == 1,
          "cancellation between file reads closes input before execution");
    cancel_on_read = NULL; os64_js_destroy(runtime);
    char *large = malloc(700000);
    check(large != NULL, "large file fixture allocated");
    if (large) {
        memset(large, ' ', 699999); large[699999] = 0;
        reset_io(large); config.limits.memory_bytes = 1024*1024; config.limits.source_bytes = 1024*1024;
        runtime = create_fixture(&config);
        if (runtime) {
            check(os64_js_run_file(runtime, "memory.js", &outcome) == OS64_JS_LIMIT &&
                  outcome.limit == OS64_JS_LIMIT_MEMORY && input_closes == 1,
                  "file buffer growth shares runtime memory ceiling");
            os64_js_destroy(runtime);
        }
        free(large);
    }
    reset_io("");
}

/* The Console Standard's namespace: levels print as log, assert says why,
 * groups indent, and counts and timers keep their labels. */
static void console_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    reset_io("");
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_CONSOLE, &outcome) == OS64_JS_OK,
          "console namespace installed");
    check(execute_fixture(runtime,
          "console.info('i',1);console.warn('w');console.error('e');console.debug('d');"
          "console.trace('t');console.dir('o');console.table('r');"
          "console.assert(true,'quiet');console.assert(1===2,'sum is',3);console.assert(false);"
          "console.assert(0,{toString(){return 'obj'}});console.assert();"
          "console.group('g');console.log('in');console.groupCollapsed();console.log('deeper');"
          "console.groupEnd();console.groupEnd();console.groupEnd();console.log('out');"
          "console.group('h');console.clear();console.log('flat');"
          "console.count();console.count();console.count('x');console.countReset('x');console.count('x');"
          "console.countReset('nope');console.time('t');console.time('t');console.timeLog('nope');"
          "console.timeEnd('nope');"
          "for(const n of ['log','assert','groupCollapsed','timeEnd'])"
          "  if(console[n].name!==n||console[n].length!==0)throw Error('named '+n);"
          "console.timeLog('t','more');console.timeEnd('t');console.timeEnd('t')",
          &outcome) == OS64_JS_OK, "console methods run");
    const char expected[] =
        "i 1\nw\ne\nd\nt\no\nr\n"
        "Assertion failed: sum is 3\nAssertion failed\nAssertion failed [object Object]\nAssertion failed\n"
        "g\n  in\n    deeper\nout\nh\nflat\n"
        "default: 1\ndefault: 2\nx: 1\nx: 1\nCount for 'nope' does not exist\n"
        "Timer 't' already exists\nTimer 'nope' does not exist\nTimer 'nope' does not exist\n";
    size_t n = sizeof(expected) - 1;
    check(output_len > n && memcmp(output, expected, n) == 0, "console lines as the standard prints them");
    /* Then `t: <ms>ms more`, `t: <ms>ms`, and the ended timer is gone. */
    char tail[256] = {0};
    memcpy(tail, output + n, output_len - n < sizeof(tail) - 1 ? output_len - n : sizeof(tail) - 1);
    char *second = strchr(tail, '\n');
    check(strncmp(tail, "t: ", 3) == 0 && second != NULL && strncmp(second - 7, "ms more", 7) == 0 &&
          strncmp(second + 1, "t: ", 3) == 0 && strstr(second + 1, "ms\nTimer 't' does not exist\n") != NULL,
          "console timers log, end, and forget");
    os64_js_destroy(runtime);
}

/* Line mode: each line one write, beginning with the prefix (before a
 * group's indent); a line past the buffer in pieces, only the first
 * prefixed; a prefix past 64 bytes refused. */
static void console_lines_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    reset_io("");
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    char long_prefix[66];
    memset(long_prefix, 'p', 65);
    long_prefix[65] = '\0';
    check(os64_js_install_output_lines(runtime, 103, OS64_JS_OUTPUT_CONSOLE, long_prefix, &outcome) ==
              OS64_JS_BAD_ARGUMENT, "a prefix past 64 bytes is refused");
    check(os64_js_install_output_lines(runtime, 103, OS64_JS_OUTPUT_CONSOLE | OS64_JS_OUTPUT_PRINT, "[w] ",
                                       &outcome) == OS64_JS_OK, "line mode installed");
    line_write_count = 0;
    check(execute_fixture(runtime,
          "console.log('a', 1, 'b');console.group('g');console.log('in');console.groupEnd();print('p', 2);"
          "console.log('x'.repeat(1100));",
          &outcome) == OS64_JS_OK, "lines written in line mode");
    check(line_write_count == 6, "one write a line, and two for the long one");
    check(line_write_count > 3 && strcmp(line_writes[0], "[w] a 1 b\n") == 0 &&
          strcmp(line_writes[1], "[w] g\n") == 0 && strcmp(line_writes[2], "[w]   in\n") == 0 &&
          strcmp(line_writes[3], "[w] p 2\n") == 0, "each line begins with the prefix, before the indent");
    check(line_write_count == 6 && line_write_lengths[4] == 1024 && memcmp(line_writes[4], "[w] xxx", 7) == 0 &&
          line_write_lengths[5] == 1100 - (1024 - 4) + 1 && line_writes[5][0] == 'x' &&
          line_writes[5][line_write_lengths[5] - 1] == '\n', "a long line's second piece carries no prefix");
    os64_js_destroy(runtime);
}

/* An Error prints as its name and message and then its stack, the stack's
 * lines indented with its console group, without running a getter it
 * holds; print writes one the same way. */
static void console_error_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    reset_io("");
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_CONSOLE | OS64_JS_OUTPUT_PRINT, &outcome) == OS64_JS_OK,
          "console and print installed");
    check(execute_fixture(runtime,
          "function thrower(){throw new TypeError('boom')}"
          "let e;try{thrower()}catch(x){e=x}"
          "Object.defineProperty(e,'trap',{get(){throw Error('getter ran')},enumerable:true});"
          "console.group('g');console.log('x',e);console.groupEnd();print(e);",
          &outcome) == OS64_JS_OK, "an Error printed without running its getter");
    char text[2048] = {0};
    memcpy(text, output, output_len < sizeof(text) - 1 ? output_len : sizeof(text) - 1);
    char *grouped = strstr(text, "g\n  x TypeError: boom\n      at thrower (");
    char *printed = strstr(text, "\nTypeError: boom\n    at thrower (");
    check(grouped != NULL, "a console line's Error: name, message, and its stack indented with the group");
    check(printed != NULL, "print's Error: name, message, and its stack");
    check(strstr(text, "getter ran") == NULL && strstr(text, "trap") == NULL,
          "no page code runs, and the Error's other properties are not printed");
    reset_io("");
    check(execute_fixture(runtime,
          "const f=new Error('y');f.stack='one\\n\\ntwo';f.when=new Date(NaN);"
          "console.group();console.log(f);console.groupEnd();",
          &outcome) == OS64_JS_OK, "an Error with a stack of its own and an invalid Date printed");
    char second[512] = {0};
    memcpy(second, output, output_len < sizeof(second) - 1 ? output_len : sizeof(second) - 1);
    check(strcmp(second, "  Error: y\n  one\n\n  two\n") == 0, "no line is only an indent");
    /* Concatenated strings, a NUL, and fields the head may not read. */
    reset_io("");
    check(execute_fixture(runtime,
          "const g=new Error('x');g.message='pre-'+'m'.repeat(3);g.stack='at a\\n'+'at b';print(g);"
          "const r=new RangeError('a\\0b');delete r.stack;print(r);"
          "const h=new Error('q');delete h.stack;"
          "Object.defineProperty(h,'name',{get(){throw Error('name getter ran')}});print(h);"
          "const k=new Error('z');delete k.stack;Object.setPrototypeOf(k,new Proxy({},{getOwnPropertyDescriptor(){"
          "throw Error('trap ran')}}));print(k);",
          &outcome) == OS64_JS_OK, "Errors with page-made fields printed");
    static const char third[] = "Error: pre-mmm\nat a\nat b\nRangeError: a\0b\nq\n";
    check(output_len > sizeof(third) - 1 && memcmp(output, third, sizeof(third) - 1) == 0,
          "concatenated message and stack whole, a NUL kept, an accessor name not called");
    check(output_len >= 3 && memcmp(output + output_len - 3, "\nz\n", 3) == 0,
          "a Proxy prototype is not asked");
    /* Under the v8 dialect a stack begins with the head, so it is printed
     * alone, as Chrome's console prints it; one the page wrote is too. */
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(context != NULL && JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for printing");
    reset_io("");
    check(execute_fixture(runtime,
          "function v8thrower(){throw new TypeError('boom')}"
          "let v;try{v8thrower()}catch(x){v=x}"
          "console.group('g');console.log(v);console.groupEnd();"
          "const w=new Error('w');w.stack='mine\\n';print(w);",
          &outcome) == OS64_JS_OK, "Errors printed under the v8 dialect");
    char fourth[1024] = {0};
    memcpy(fourth, output, output_len < sizeof(fourth) - 1 ? output_len : sizeof(fourth) - 1);
    const char *head = strstr(fourth, "TypeError: boom");
    check(strncmp(fourth, "g\n  TypeError: boom\n      at v8thrower (", 40) == 0 &&
          head != NULL && strstr(head + 1, "TypeError: boom") == NULL &&
          output_len >= 5 && memcmp(output + output_len - 5, "mine\n", 5) == 0 &&
          strstr(fourth, "Error: w") == NULL,
          "v8: a stack printed alone, its head written once, a page's stack as written");
    os64_js_destroy(runtime);
}

/* THE CONSOLE RUNS WHAT OTHER BROWSERS RUN (console.inc; CHROME_LIKE.md
 * CL.37 to CL.39). Every hook a value has counts itself; each call is held
 * to the hooks Chrome 159 runs for it with nothing attached, and the line
 * it writes, or that it writes none. The page's harness: */
static const char kConsoleHarness[] =
    "var n=Object.create(null),bad=[];function bump(k){n[k]=(n[k]||0)+1}"
    "function take(){var k=Object.keys(n).sort(),s=k.map(function(x){return x+':'+n[x]}).join(' ');"
    "  n=Object.create(null);return s||'0'}"
    "function want(id,got,w){if(got!==w)bad.push(id+' got '+got+' want '+w)}"
    "function hooks(id,f,w,ret){var r;try{r=f();r=r===undefined?'u':'?'+r}catch(e){r='!'+e.name}"
    "  want(id,take()+'|'+r,w+'|'+(ret||'u'))}"
    "function tagged(){return {get [Symbol.toStringTag](){bump('tag');return 'Tagged'}}}"
    "function prim(){var o=tagged();o[Symbol.toPrimitive]=function(h){bump('prim '+h);return 'P'};return o}"
    "function done(){if(bad.length)throw Error(bad.join('; '))}";

static unsigned console_marks;
static JSValue console_mark(JSContext *context, JSValueConst self, int argc, JSValueConst *args)
{
    (void)context; (void)self; (void)argc; (void)args;
    console_marks++;
    return JS_UNDEFINED;
}

/* A native whose throw no script can catch, the runtime not failed: what a
 * host's native does when what it ran was stopped. */
static JSValue console_stop(JSContext *context, JSValueConst self, int argc, JSValueConst *args)
{
    (void)self; (void)argc; (void)args;
    JSValue thrown = JS_ThrowInternalError(context, "stopped");
    JS_SetUncatchableException(context, true);
    return thrown;
}

/* `body` after the harness, in a fresh runtime with the console on handle
 * 44, in the v8 error dialect while console_v8 is set; the outcome's
 * status. */
static bool console_v8;
static os64_js_status_t console_page(const os64_js_config_t *config, const char *body, os64_js_outcome_t *outcome)
{
    reset_io("");
    console_len = console_writes = 0;
    console_bytes[0] = '\0';
    console_marks = 0;
    os64_js_runtime_t *runtime = create_fixture(config);
    if (!runtime) return OS64_JS_HOST_FAILURE;
    char *source = malloc(sizeof(kConsoleHarness) + strlen(body) + 8);
    os64_js_status_t status = OS64_JS_HOST_FAILURE;
    if (source != NULL && os64_js_install_output(runtime, 44, OS64_JS_OUTPUT_CONSOLE, outcome) == OS64_JS_OK &&
        install_native(runtime, "mark", console_mark) >= 0 && install_native(runtime, "stop", console_stop) >= 0) {
        strcpy(source, kConsoleHarness);
        strcat(source, body);
        JSContext *context = console_v8 ? os64_js_context(runtime, OS64_JS_ABI_ID, outcome) : NULL;
        if (!console_v8 || (context != NULL && JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0))
            status = execute_fixture(runtime, source, outcome);
    }
    free(source);
    os64_js_destroy(runtime);
    return status;
}

static bool console_output_is(const char *expected)
{
    return console_len == strlen(expected) && memcmp(console_bytes, expected, console_len) == 0;
}

static void console_quiet_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    /* Each argument's text (C3): what runs, and the text. */
    os64_js_status_t status = console_page(&config,
        "hooks('prim',function(){return console.log(prim())},'tag:1');"
        "hooks('plain',function(){return console.log({toString(){bump('toString');return 'S'},"
        "  valueOf(){bump('valueOf');return 1}})},'0');"
        "var ph=new Proxy({},{get(t,k){bump('lookup '+String(k))}});"
        "hooks('proxy',function(){return console.log(new Proxy({},ph),new Proxy(function(){},ph),"
        "  new Proxy(new Error('p'),ph),new Proxy([1],ph))},'0');"
        "var s=new String('box');s.toString=function(){bump('toString');return 'B'};"
        "s.valueOf=function(){bump('valueOf');return 'V'};"
        "Object.defineProperty(s,Symbol.toStringTag,{get(){bump('tag');return 'T'}});"
        "var nb=new Number(5);nb.valueOf=function(){bump('valueOf');return 6};"
        "hooks('wrappers',function(){return console.log(s,nb,new Boolean(false))},'0');"
        "var e=new Error('m');delete e.stack;e.toString=function(){bump('toString');return 'E'};"
        "hooks('error',function(){return console.log(e)},'toString:1');"
        "class GE extends Error{};"
        "Object.defineProperty(GE.prototype,'name',{get(){bump('name');return 'GetterError'}});"
        "Object.defineProperty(GE.prototype,'message',{get(){bump('message');return 'gm'}});"
        "var g=new GE();delete g.stack;"
        "hooks('error getters',function(){return console.log(g)},'message:1 name:1');"
        "function f(){};f.toString=function(){bump('fn');return 'function f'};"
        "var r=/r/;r.toString=function(){bump('re');return '/r/'};var d=new Date(0);"
        "Object.defineProperty(d,Symbol.toPrimitive,{value:function(h){bump('date '+h);return 'D'}});"
        "hooks('ToString kinds',function(){return console.log(f,r,d)},'date string:1 fn:1 re:1');"
        "var a=[1,0,3];Object.defineProperty(a,1,{get(){bump('get 1');return 'two'}});"
        "hooks('array',function(){return console.log(a)},'get 1:1');"
        "Object.defineProperty(Array.prototype,1,{get(){bump('proto 1');return 'P1'},configurable:true});"
        "hooks('holes',function(){return console.log([1,,3])},'proto 1:1');delete Array.prototype[1];"
        "hooks('elements',function(){return console.log([null,undefined,tagged(),true,Symbol('in'),5n,-0,'str'])},"
        "  'tag:1');"
        "hooks('primitives',function(){return console.log(Symbol('s'),10n,-0,undefined,null,true)},'0');"
        "var u=new Uint8Array(2);Object.defineProperty(u,Symbol.toStringTag,{get(){bump('tag');return 'Tagged'}});"
        "u.toString=function(){bump('toString');return 'U'};"
        "hooks('tags',function(){return console.log((function(){return arguments})(1),Object.create(null),u)},"
        "  'tag:1');"
        "var c=[1];c.push(c);hooks('cycle',function(){return console.log(c,[c,[c]])},'0');"
        "class T{get [Symbol.toStringTag](){bump('class tag');return 'ClassTag'}};"
        "hooks('class tag',function(){return console.log(new T())},'class tag:1');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is(
        "[object Tagged]\n[object Object]\n[object Proxy] [object Proxy] [object Proxy] [object Proxy]\n"
        "box 5 false\nE\nGetterError: gm\nfunction f /r/ D\n1,two,3\n1,P1,3\n"
        ",,[object Tagged],true,Symbol(in),5n,0,str\nSymbol(s) 10n 0 undefined null true\n"
        "[object Arguments] [object Object] [object Tagged]\n1, 1,,1,\n[object ClassTag]\n"),
        "console: each argument's text runs only what Chrome runs");

    /* The walk's limits (C4), per argument; an argument past one fails, and
     * a line left empty is not written. */
    status = console_page(&config,
        "function sized(len,c){var x=new Array(len).fill(0);"
        "  Object.defineProperty(x,0,{get(){bump(c+' first');return 'f'}});"
        "  Object.defineProperty(x,len-1,{get(){bump(c+' last');return 'l'}});return x}"
        "hooks('10000',function(){return console.log(sized(10000,'a'))},'a first:1 a last:1');"
        "hooks('10001',function(){return console.log(sized(10001,'b'))},'0');"
        "hooks('two arrays',function(){return console.log([new Array(5000).fill(0),sized(5000,'c')])},'0');"
        "hooks('two arguments',function(){return console.log(new Array(5000).fill(0),sized(5000,'d'))},"
        "  'd first:1 d last:1');"
        "function deep(depth){var x=[],cur=x;for(var i=1;i<depth;i++){var m=[];cur.push(m);cur=m}"
        "  cur.push(tagged());return x}"
        "hooks('depth 33',function(){return console.log(deep(33))},'tag:1');"
        "hooks('depth 34',function(){return console.log(deep(34))},'0');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    size_t lines = 0;
    for (size_t i = 0; i < console_len; i++) lines += console_bytes[i] == '\n';
    check(lines == 3 && console_len > 16384 && memcmp(console_bytes, "f,0,0,0", 7) == 0 &&
          strstr(console_bytes, " ... (3615 more bytes)\n") != NULL &&
          memcmp(console_bytes + console_len - 16, "[object Tagged]\n", 16) == 0,
          "console: 10,000 elements and 33 arrays walked, past either nothing written");

    /* A throw in the text step is the page's: its argument fails, leaving no
     * text, and the call returns (C5); a hook's own line comes first (C6). */
    status = console_page(&config,
        "var e=new Error('x');e.toString=function(){bump('toString');throw Error('boom')};"
        "hooks('error throws',function(){return console.log('before',e)},'toString:1');"
        "var d=new Date(0);Object.defineProperty(d,Symbol.toPrimitive,{value:function(){bump('date');"
        "  throw Error('boom')}});"
        "hooks('date throws',function(){return console.log(d)},'date:1');"
        "var t={};Object.defineProperty(t,Symbol.toStringTag,{get(){bump('tag');throw Error('boom')}});"
        "hooks('tag throws',function(){return console.log(t)},'tag:2');"
        "var ts={toString(){bump('toString');return 'TS'}};"
        "Object.defineProperty(ts,Symbol.toStringTag,{get(){bump('tag');throw Error('boom')}});"
        "hooks('tag throws, own toString',function(){return console.log(ts)},'tag:1 toString:1');"
        "hooks('reentry',function(){return console.log('OUTER %s',{toString(){bump('toString');"
        "  console.log('INNER');return 's'}},'tail')},'toString:1');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is("before \nINNER\nOUTER s tail\n"),
          "console: a failed argument leaves no text, an empty line no bytes, and a hook's line comes out first");

    /* The Formatter (C2), and the methods without one. */
    status = console_page(&config,
        "hooks('%s',function(){return console.log('a %s b',prim())},'prim string:1');"
        "hooks('%d of valueOf',function(){return console.log('%d',{valueOf(){bump('valueOf');return 7}})},'0');"
        "hooks('%o',function(){return console.log('%o!',prim())},'tag:1');"
        "hooks('%c',function(){return console.log('x%cy',prim())},'tag:1');"
        "hooks('%%',function(){return console.log('100%% %s','ok')},'0');"
        "hooks('unknown, too few',function(){return console.log('%x %s %s','one')},'0');"
        "hooks('too many',function(){return console.log('%s','a',prim())},'tag:1');"
        "hooks('numbers',function(){return console.log('%d %i %f %d',Symbol('q'),' 42px','3.5abc',10n)},'0');"
        "hooks('later string',function(){return console.log(1,'%s',prim())},'tag:1');"
        "hooks('dir',function(){return console.dir('%s',prim())},'tag:1');"
        "hooks('table',function(){return console.table('%s',prim())},'tag:1');"
        "hooks('assert',function(){return console.assert(false,'%s',prim())},'prim string:1');"
        "hooks('trace',function(){return console.trace('%s',prim())},'prim string:1');"
        "hooks('%s throws',function(){return console.log('%s',{toString(){bump('toString');throw Error('t')}})},"
        "  'toString:1','!Error');"
        "hooks('%o throws',function(){return console.log('%o',{toString(){bump('toString');throw Error('t')}})},"
        "  '0');"
        "console.time('L');hooks('timeLog',function(){return console.timeLog('L','%s',prim())},'tag:1');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    static const char formatted[] =
        "a P b\nNaN\n[object Tagged]!\nxy\n100% ok\n%x one %s\na [object Tagged]\nNaN 42 3.5 10\n"
        "1 %s [object Tagged]\n%s [object Tagged]\n%s [object Tagged]\nAssertion failed: P\nP\n"
        "[object Object]\nL: ";
    check(console_len > sizeof(formatted) - 1 && memcmp(console_bytes, formatted, sizeof(formatted) - 1) == 0 &&
          memcmp(console_bytes + console_len - 22, "ms %s [object Tagged]\n", 22) == 0,
          "console: the Formatter converts %s %d %i %f, the text replaces every directive");

    /* Labels are DOMStrings (C1). */
    status = console_page(&config,
        "hooks('count',function(){return console.count(prim())},'prim string:1');"
        "hooks('count valueOf',function(){return console.count({valueOf(){bump('valueOf');return 'V'}})},'0');"
        "hooks('count cyclic',function(){var c=[1];c.push(c);return console.count(c)},'0');"
        "hooks('count Symbol',function(){return console.count(Symbol())},'0','!TypeError');"
        "hooks('count null proto',function(){return console.count(Object.create(null))},'0','!TypeError');"
        "hooks('count throws',function(){return console.count({toString(){bump('toString');throw Error()}})},"
        "  'toString:1','!Error');"
        "hooks('timeEnd extra',function(){return console.timeEnd('none',prim())},'0');"
        "hooks('countReset extra',function(){return console.countReset('none',prim())},'0');"
        "hooks('profile',function(){return console.profile(prim())},'prim string:1');"
        "hooks('profileEnd',function(){return console.profileEnd()},'0');"
        "hooks('timeStamp Symbol',function(){return console.timeStamp(Symbol())},'0','!TypeError');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is("P: 1\n[object Object]: 1\n1,: 1\nTimer 'none' does not exist\n"
                            "Count for 'none' does not exist\n"),
          "console: labels by ToString, a cyclic array's as its join (Chrome 159: it runs), a Symbol refused, "
          "profile and timeStamp write nothing");

    /* The namespace as other browsers shape it. */
    status = console_page(&config,
        "var t=Object.getOwnPropertyDescriptor(console,Symbol.toStringTag),"
        "  g=Object.getOwnPropertyDescriptor(globalThis,'console'),"
        "  between=Object.getPrototypeOf(console);"
        "want('class',Object.prototype.toString.call(console),'[object console]');"
        "want('tag',t.value+t.writable+t.enumerable+t.configurable,'consolefalsefalsetrue');"
        "want('global',''+g.writable+g.enumerable+g.configurable,'truefalsetrue');"
        "want('chain',Object.getPrototypeOf(between)===Object.prototype&&"
        "  Reflect.ownKeys(between).length===0,true);"
        "want('keys',Object.keys(console).join(' '),'debug error info log warn dir dirxml table trace group "
        "groupCollapsed groupEnd clear count countReset assert profile profileEnd time timeLog timeEnd timeStamp');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);

    /* An Error's text: its own data stack, else ToString's text. */
    status = console_page(&config,
        "var a=new Error('d');a.stack='S1\\nS2\\n';"
        "var b=new Error('a');Object.defineProperty(b,'stack',{get(){bump('stack');return 'NO'}});"
        "var c=new Error('x');delete c.stack;var d=new Error('y');d.stack=5;"
        "hooks('stacks',function(){return console.log(a);},'0');"
        "hooks('stack accessor, deleted, not a string',function(){console.log(b);console.log(c);console.log(d)},"
        "  '0');"
        "console.group('g');console.log(a);console.log('l1\\nl2\\n\\nl4');console.groupEnd();"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is("Error: d\nS1\nS2\nError: a\nError: x\nError: y\ng\n  Error: d\n  S1\n  S2\n"
                            "  l1\n  l2\n\n  l4\n"),
          "console: an Error by its own data stack, else by ToString; later lines indented with the group");

    /* One write a line, and the text's cap. */
    status = console_page(&config, "console.log('a',1,{},[2,3],new Error('e'))", &outcome);
    check(status == OS64_JS_OK && console_writes == 1, "console: a line of several values and a stack is one write");
    status = console_page(&config, "console.group('g');console.log('x'.repeat(20000))", &outcome);
    check(status == OS64_JS_OK && console_writes == 2 && console_len == 2 + 16384 + 23 &&
          memcmp(console_bytes + 2, "  xxx", 5) == 0 &&
          memcmp(console_bytes + console_len - 23, " ... (3618 more bytes)\n", 23) == 0,
          "console: a line stops at 16,384 bytes, its indent counted, and says how many more there were");

    /* What a script cannot catch leaves the call: the interrupt at the
     * execution limit, the memory limit and a native's uncatchable throw,
     * inside a hook in the text step, end the turn before the page's next
     * statement. */
    clock_step = 1000;
    status = console_page(&config, "var e=new Error('i');e.toString=function(){for(;;){}};"
                          "try{console.log(e)}catch(x){mark()}mark()", &outcome);
    clock_step = 0;
    check(status == OS64_JS_LIMIT && outcome.limit == OS64_JS_LIMIT_EXECUTION && console_marks == 0 &&
          console_len == 0, "console: the interrupt in a hook leaves the call");
    status = console_page(&config, "var e=new Error('o');e.toString=function(){var a=[];for(;;)a.push(new Array(4096).fill(1))};"
                          "console.log(e);mark()", &outcome);
    check(status == OS64_JS_LIMIT && outcome.limit == OS64_JS_LIMIT_MEMORY && console_marks == 0 &&
          console_len == 0, "console: the memory limit in a hook leaves the call");
    status = console_page(&config, "var e=new Error('u');e.toString=function(){stop()};"
                          "try{console.log(e)}catch(x){mark()}mark()", &outcome);
    check(status == OS64_JS_EXCEPTION && console_marks == 0 && console_len == 0,
          "console: a native's uncatchable throw in a hook leaves the call, the runtime not failed");
    /* A stack overflow is the page's like any throw: a hook that logs
     * itself fails the innermost argument, so that line is not written, and
     * returns; under %s it leaves the call (chrome_f317_overflow.txt). */
    status = console_page(&config,
        "var depth=0,e=new Error('m');delete e.stack;"
        "e.toString=function(){depth++;console.log(this);return 'x'};"
        "want('overflow in the text',console.log(e),undefined);"
        "var o={toString(){console.log('%s',this);return 'x'}},ov='';"
        "try{console.log('%s',o)}catch(x){ov=x instanceof Error?'threw':'?'}"
        "want('overflow under %s',ov,'threw');want('deep',depth>10,true);mark();done()", &outcome);
    bool all_x = console_len > 0 && console_len % 2 == 0;
    for (size_t i = 0; i + 1 < console_len && all_x; i += 2)
        all_x = console_bytes[i] == 'x' && console_bytes[i + 1] == '\n';
    check(status == OS64_JS_OK && console_marks == 1 && all_x,
          "console: a self-logging hook's overflow drops its line in the text step and throws under %s");
}

/* EACH ARGUMENT FAILS BY ITSELF (C5 restated, chrome_f317r.txt's `arg`,
 * `elem`, `get`, `after`, `limit` and `empty` rows): a failed argument
 * leaves no text and the next is described; inside one, a description that
 * throws stops the walk, a read that throws is skipped and the walk goes on
 * to the next text. */
static const char kConsoleFailing[] =
    "function et(c){var e=new Error(c);delete e.stack;e.toString=function(){bump('toString '+c);throw Error(c)};"
    "  return e}"
    "function tg(c){return {get [Symbol.toStringTag](){bump('tag '+c);return c}}}"
    "function tb(c){return {get [Symbol.toStringTag](){bump('tag '+c);throw Error(c)}}}"
    "function gt(a,i){Object.defineProperty(a,i,{get(){bump('get');throw Error('g')}});return a}"
    "function nest(n){var x=[],c=x;for(var i=1;i<n;i++){var m=[];c.push(m);c=m}return x}";

static os64_js_status_t console_failing_page(const os64_js_config_t *config, const char *body,
                                             os64_js_outcome_t *outcome)
{
    char *source = malloc(sizeof(kConsoleFailing) + strlen(body) + 1);
    if (source == NULL) return OS64_JS_HOST_FAILURE;
    strcpy(source, kConsoleFailing);
    strcat(source, body);
    os64_js_status_t status = console_page(config, source, outcome);
    free(source);
    return status;
}

static void console_argument_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    /* The arguments, under each method with data and each directive. */
    os64_js_status_t status = console_failing_page(&config,
        "hooks('first',function(){return console.log(et('a'),tg('b'),'p')},'tag b:1 toString a:1');"
        "hooks('middle',function(){return console.log(tg('a'),et('b'),'p')},'tag a:1 toString b:1');"
        "hooks('last',function(){return console.log(tg('a'),'p',et('b'))},'tag a:1 toString b:1');"
        "hooks('alone',function(){return console.log(et('a'))},'toString a:1');"
        "hooks('twice',function(){return console.log(et('a'),et('b'))},'toString a:1 toString b:1');"
        "hooks('info',function(){return console.info(et('a'),tg('b'))},'tag b:1 toString a:1');"
        "hooks('error',function(){return console.error(et('a'),tg('b'))},'tag b:1 toString a:1');"
        "hooks('assert',function(){return console.assert(false,et('a'),tg('b'))},'tag b:1 toString a:1');"
        "hooks('%o',function(){return console.log('<%o>',et('a'),tg('b'))},'tag b:1 toString a:1');"
        "hooks('%_',function(){return console.log('<%_> <%s>',tg('a'),'B')},'tag a:1');"
        "hooks('%_ fails',function(){return console.log('%_|',et('a'),'z')},'toString a:1');"
        "hooks('empty',function(){console.log('');console.log();console.log([]);console.info('')},'0');"
        "hooks('two empty',function(){return console.log('','')},'0');"
        "hooks('group, its label failed',function(){return console.group(et('a'))},'toString a:1');"
        "console.log('in');console.groupEnd();console.log('out');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is(" [object b] p\n[object a]  p\n[object a] p \n \n [object b]\n [object b]\n"
                            "Assertion failed  [object b]\n<> [object b]\n<> <B>\n| z\n \n  in\nout\n"),
          "console: a failed argument leaves no text, the next described; an empty line is not written; "
          "a group whose label failed opens");

    /* Inside an argument. */
    status = console_failing_page(&config,
        "hooks('description stops',function(){return console.log([tg('a'),et('b'),tg('c')])},"
        "  'tag a:1 toString b:1');"
        "hooks('then an argument',function(){return console.log([tg('a'),et('b'),tg('c')],'q')},"
        "  'tag a:1 toString b:1');"
        "hooks('tag throw stops',function(){return console.log([tg('a'),tb('b'),tg('c')])},'tag a:1 tag b:2');"
        "hooks('read skipped',function(){return console.log(gt([tg('a'),0,tg('c')],1))},'get:1 tag a:1 tag c:1');"
        "hooks('reads skipped',function(){return console.log(gt(gt([0,0,tg('c')],0),1))},'get:2 tag c:1');"
        "var self=[];self.push(self);"
        "hooks('no text yet',function(){return console.log(gt([0,null,undefined,new Proxy({},{}),self,tg('c'),"
        "  tg('d')],0))},'get:1 tag c:1');"
        "hooks('string stops',function(){return console.log(gt([0,'x',tg('c')],0))},'get:1');"
        "hooks('number stops',function(){return console.log(gt([0,7,tg('c')],0))},'get:1');"
        "hooks('nested',function(){return console.log(gt([0,[tg('b')],tg('c')],0))},'get:1 tag b:1');"
        "hooks('wrapper stops',function(){return console.log(gt([0,Object(Symbol('s')),tg('c')],0))},'get:1');"
        "var e=new Error('e');delete e.stack;e.toString=function(){bump('toString e');return 'E'};"
        "hooks('error stops',function(){return console.log(gt([0,e,tg('c')],0))},'get:1 toString e:1');"
        "hooks('over depth stops',function(){return console.log([tg('a'),nest(33),tg('c')],'q')},'tag a:1');"
        "hooks('over budget stops',function(){return console.log([tg('a'),new Array(9998).fill(0),tg('c')],"
        "  tg('d'))},'tag a:1 tag d:1');"
        "hooks('second argument',function(){return console.log(gt([0,tg('a')],0),tg('b'),tg('c'))},"
        "  'get:1 tag a:1 tag b:1 tag c:1');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is(" q\n q\n [object d]\n [object b] [object c]\n"),
          "console: a description that throws stops the walk; a read that throws is skipped to the next text");
    /* Under the v8 dialect an Error is its stack alone, which is text too. */
    console_v8 = true;
    status = console_failing_page(&config,
        "var e=new Error('e');e.stack='STACK';"
        "hooks('v8 stack after a skipped read',function(){return console.log(gt([0,e,tg('c')],0),'q')},'get:1');"
        "done()", &outcome);
    console_v8 = false;
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is(" q\n"), "console: an Error's v8 stack after a skipped read stops the walk");

    /* What a script cannot catch leaves the call wherever it is thrown. */
    status = console_failing_page(&config,
        "var t={get [Symbol.toStringTag](){stop()}};try{console.log('a',t,'b')}catch(x){mark()}mark()", &outcome);
    check(status == OS64_JS_EXCEPTION && console_marks == 0 && console_len == 0,
          "console: an uncatchable throw from a tag getter, not the last argument, leaves the call");
    /* ... before the ToString a catchable one would have run next. */
    status = console_failing_page(&config,
        "var t={get [Symbol.toStringTag](){stop()},toString(){mark();return 's'}};"
        "try{console.log(t,'b')}catch(x){mark()}mark()", &outcome);
    check(status == OS64_JS_EXCEPTION && console_marks == 0 && console_len == 0,
          "console: an uncatchable throw from a tag getter runs no ToString after it");
    status = console_failing_page(&config,
        "var k=0,t={get [Symbol.toStringTag](){if(k++)stop();throw Error('t')}};"
        "try{console.log(t,'b')}catch(x){mark()}mark()", &outcome);
    check(status == OS64_JS_EXCEPTION && console_marks == 0 && console_len == 0,
          "console: an uncatchable throw from the ToString after a tag's throw leaves the call");
    status = console_failing_page(&config,
        "var u=gt([0,0],0);Object.defineProperty(u,1,{get(){stop()}});"
        "try{console.log(u,'x')}catch(x){mark()}mark()", &outcome);
    check(status == OS64_JS_EXCEPTION && console_marks == 0 && console_len == 0,
          "console: an uncatchable read after a skipped one leaves the call");
    status = console_failing_page(&config,
        "try{console.log(et('a'),{get [Symbol.toStringTag](){stop()}},'x')}catch(x){mark()}mark()", &outcome);
    check(status == OS64_JS_EXCEPTION && console_marks == 0 && console_len == 0,
          "console: an uncatchable throw after a failed argument leaves the call");

    /* The Symbol and BigInt objects as their primitive, running nothing. */
    status = console_page(&config,
        "Object.defineProperty(Symbol.prototype,Symbol.toStringTag,{get(){bump('sym tag');return 'T'},"
        "  configurable:true});"
        "Symbol.prototype.toString=function(){bump('sym toString');return 'S'};"
        "BigInt.prototype.toString=function(){bump('big toString');return 'B'};"
        "Object.defineProperty(BigInt.prototype,Symbol.toStringTag,{get(){bump('big tag');return 'T'}});"
        "hooks('wrappers',function(){return console.log(Object(Symbol('q')),Object(10n),"
        "  [Object(Symbol('r')),Object(5n)])},'0');"
        "done()", &outcome);
    check(status == OS64_JS_OK, outcome.message);
    check(console_output_is("Symbol(q) 10n Symbol(r),5n\n"), "console: a Symbol or BigInt object as its primitive");

    /* The cap never cuts a character: a sequence the cap would split is
     * left out whole, at every offset of every length. */
    static const char *const kSequences[] = {"\xc3\xa9", "\xe2\x82\xac", "\xf0\x9f\x98\x80"};
    static const char *const kEscapes[] = {"\\u00e9", "\\u20ac", "\\ud83d\\ude00"};
    for (size_t k = 0; k < 3; k++) {
        size_t size = strlen(kSequences[k]);
        for (size_t fit = 0; fit <= size; fit++) {
            char body[128];
            size_t before = 16384 - fit;
            snprintf(body, sizeof(body), "console.log('x'.repeat(%zu)+'%s'+'z')", before, kEscapes[k]);
            status = console_page(&config, body, &outcome);
            size_t kept = fit == size ? size : 0;
            char tail[48];
            snprintf(tail, sizeof(tail), " ... (%zu more bytes)\n", size - kept + 1);
            bool cut = status == OS64_JS_OK && console_len == before + kept + strlen(tail) &&
                       console_bytes[before - 1] == 'x' && memcmp(console_bytes + before, kSequences[k], kept) == 0 &&
                       memcmp(console_bytes + before + kept, tail, strlen(tail)) == 0;
            char name[96];
            snprintf(name, sizeof(name), "console: a %zu-byte character with %zu of its bytes inside the cap", size, fit);
            check(cut, name);
        }
    }
}

/* A worker's console is the same line in line mode: the same steps, the
 * prefix first. */
static void console_quiet_lines_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    reset_io("");
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(os64_js_install_output_lines(runtime, 103, OS64_JS_OUTPUT_CONSOLE, "[w] ", &outcome) == OS64_JS_OK,
          "line mode installed for the worker's console");
    line_write_count = 0;
    char *source = malloc(sizeof(kConsoleHarness) + 512);
    if (source != NULL) {
        strcpy(source, kConsoleHarness);
        strcat(source, "hooks('worker',function(){return console.log('a %s',prim(),{toString(){bump('toString')}},"
                       "tagged())},'prim string:1 tag:1');"
                       "hooks('worker drop',function(){return console.log(deep())},'0');"
                       "function deep(){var x=[],c=x;for(var i=0;i<40;i++){var m=[];c.push(m);c=m}return x}"
                       "done()");
        check(execute_fixture(runtime, source, &outcome) == OS64_JS_OK, outcome.message);
    }
    free(source);
    check(line_write_count == 1 && strcmp(line_writes[0], "[w] a P [object Object] [object Tagged]\n") == 0,
          "a worker's console line: the same steps and text, one write");
    os64_js_destroy(runtime);
}

/* WHERE AN ERROR WAS MADE (libjs patch 0053, CHROME_LIKE.md § 5): the
 * frames the engine captured, under the scripts' compiled names, whatever
 * the page wrote in `stack` or whatever address a host names them by. */
static const char *error_stack_address(void *opaque, const char *name)
{
    (void)opaque;
    return strcmp(name, "runtime-fixture.js") == 0 ? "https://example.test/fixture.js" : NULL;
}

static bool error_stack_of(os64_js_runtime_t *runtime, const char *global, char *out, size_t cap, bool *truncated)
{
    os64_js_outcome_t outcome;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue object = JS_GetGlobalObject(context);
    JSValue value = JS_GetPropertyStr(context, object, global);
    bool held = os64_js_error_stack(context, value, out, cap, truncated);
    JS_FreeValue(context, value);
    JS_FreeValue(context, object);
    return held;
}

static void error_stack_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(JS_GetErrorDialect(context) == JS_ERROR_DIALECT_DEFAULT, "a realm is born in the default dialect");
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0 && JS_GetErrorDialect(context) == JS_ERROR_DIALECT_V8 &&
          JS_SetErrorDialect(context, JS_ERROR_DIALECT_DEFAULT) == 0, "the dialect is set and read back");
    check(JS_SetErrorDialect(context, (JSErrorDialect)7) < 0 && JS_GetErrorDialect(context) == JS_ERROR_DIALECT_DEFAULT,
          "an unknown dialect is refused, and the dialect is as it was");
    JS_FreeValue(context, JS_GetException(context));
    check(execute_fixture(runtime,
          "function inner(){return new Error('made')}\n"
          "function outer(){return inner()}\n"
          "globalThis.made=outer();globalThis.plain={};globalThis.mapped=[1].map(function cb(){return new Error('m')})[0];"
          "globalThis.written=new Error('w');written.stack='    at f (elsewhere.js:99:7)\\n';"
          "globalThis.removed=new TypeError('r');delete removed.stack;",
          &outcome) == OS64_JS_OK, "errors made");
    char text[512];
    bool truncated = true;
    check(error_stack_of(runtime, "made", text, sizeof(text), &truncated) && !truncated &&
          strcmp(text, "    at inner (runtime-fixture.js:1:34)\n    at outer (runtime-fixture.js:2:18)\n"
                       "    at <eval> (runtime-fixture.js:3:22)\n") == 0,
          "each frame: its function, the compiled name, the line and column");
    check(error_stack_of(runtime, "mapped", text, sizeof(text), &truncated) &&
          strcmp(text, "    at cb (runtime-fixture.js:3:101)\n    at map (native)\n"
                       "    at <eval> (runtime-fixture.js:3:70)\n") == 0,
          "a native frame is named and placed nowhere");
    check(error_stack_of(runtime, "written", text, sizeof(text), &truncated) &&
          strstr(text, "elsewhere") == NULL && strstr(text, "runtime-fixture.js:3:") != NULL,
          "a stack the script wrote is not the frames");
    check(error_stack_of(runtime, "removed", text, sizeof(text), &truncated) &&
          strstr(text, "runtime-fixture.js:3:") != NULL, "nor is one it deleted");
    check(!error_stack_of(runtime, "plain", text, sizeof(text), &truncated) && text[0] == '\0' && !truncated,
          "a value that is no Error holds no frames");
    check(error_stack_of(runtime, "made", text, 20, &truncated) && truncated && strlen(text) < 20,
          "frames past the space are cut, and said to be");
    /* A function's name is the page's to write: one that breaks the line
     * or imitates a place is written so that each frame is still one line
     * and its place is the frame's own. */
    check(execute_fixture(runtime,
          "function f(){return new Error('forged')}\n"
          "Object.defineProperty(f,'name',{value:'x (forged.js:9:9)\\n    at y'});\n"
          "function g(){return f()}Object.defineProperty(g,'name',{value:'forged.js:8:8\\r'});\n"
          "globalThis.forged=g();",
          &outcome) == OS64_JS_OK, "an error made under forged names");
    static const char kForged[] = "    at x (forged.js:9:9)?    at y (runtime-fixture.js:1:30)\n"
                                  "    at forged.js:8:8? (runtime-fixture.js:3:14)\n"
                                  "    at <eval> (runtime-fixture.js:4:20)\n";
    bool forged = error_stack_of(runtime, "forged", text, sizeof(text), &truncated) && strcmp(text, kForged) == 0;
    if (!forged) fprintf(stderr, "forged names: said\n%s", text);
    check(forged,
          "a name's line breaks are written as '?', so a frame is one line ending in its own place");

    /* An address for the page's text; the frames keep the compiled name. */
    JS_SetScriptAddressHandler(context, error_stack_address, NULL);
    check(execute_fixture(runtime,
          "function where(){return new Error('here')}\nglobalThis.named=where();"
          "if(named.stack.indexOf('    at where (https://example.test/fixture.js:1:34)')!==0)throw Error(named.stack);"
          "\nthrow named;",
          &outcome) == OS64_JS_EXCEPTION, "a script names its frames by address, then throws");
    check(strstr(outcome.stack_trace, "    at where (runtime-fixture.js:1:34)") == outcome.stack_trace,
          "the outcome's frames are under the compiled name");
    check(execute_fixture(runtime, "\n var = 1", &outcome) == OS64_JS_EXCEPTION &&
          strstr(outcome.stack_trace, "    at runtime-fixture.js:2:6") == outcome.stack_trace,
          "a script that did not compile: its place, under the compiled name");
    check(execute_fixture(runtime,
          "globalThis.lost=null;Promise.reject(new RangeError('later')).catch(function(){});"
          "globalThis.reason=new Error('why');reason.stack='nowhere';Promise.reject(reason);",
          &outcome) == OS64_JS_UNHANDLED_REJECTION &&
          strstr(outcome.stack_trace, "nowhere") == NULL &&
          strstr(outcome.stack_trace, "    at <eval> (runtime-fixture.js:1:") == outcome.stack_trace,
          "a rejection's frames are the capture too");
    JS_SetScriptAddressHandler(context, NULL, NULL);
    os64_js_destroy(runtime);
}

/* AN ERROR MADE WITH NO FRAMES TAKES ITS FIRST THROW'S (libjs patch 0061,
 * CHROME_LIKE.md CL.30): an Error a host makes with a `stack` of its own,
 * as libdom's structured clone reader does, holds no frames until script
 * throws it; then it holds the throw's, keeps them when thrown again, and
 * its `stack` stays as it was, in both dialects. One never thrown holds
 * none. */
static const char kFramelessStack[] = "Error: kept\n    at original (elsewhere.js:9:9)";

static JSValue frameless_error(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    (void)this_value; (void)argc; (void)argv;
    JSValue error = JS_NewError(ctx);
    if (JS_IsException(error)) return error;
    if (JS_DefinePropertyValueStr(ctx, error, "message", JS_NewString(ctx, "kept"),
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 ||
        JS_DefinePropertyValueStr(ctx, error, "stack", JS_NewString(ctx, kFramelessStack),
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return error;
}

static void error_frameless_throw_cases(void)
{
    for (int v8 = 0; v8 < 2; v8++) {
        os64_js_config_t config = fixture_config();
        os64_js_outcome_t outcome;
        os64_js_runtime_t *runtime = create_fixture(&config);
        if (!runtime) return;
        JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
        check(JS_SetErrorDialect(context, v8 ? JS_ERROR_DIALECT_V8 : JS_ERROR_DIALECT_DEFAULT) == 0,
              "frameless: the dialect");
        JSValue global = JS_GetGlobalObject(context);
        check(JS_SetPropertyStr(context, global, "frameless",
                                JS_NewCFunction(context, frameless_error, "frameless", 0)) >= 0,
              "frameless: the maker is installed");
        JS_FreeValue(context, global);
        char text[512];
        bool truncated = false;
        check(execute_fixture(runtime, "globalThis.idle=frameless();", &outcome) == OS64_JS_OK &&
              !error_stack_of(runtime, "idle", text, sizeof(text), &truncated) && text[0] == '\0',
              "frameless: an Error made with a stack of its own holds no frames");
        check(execute_fixture(runtime,
              "function thrower(){\n  throw frameless()}\n"
              "try{thrower()}catch(e){globalThis.first=e}\n"
              "if(first.stack!==" "'Error: kept\\n    at original (elsewhere.js:9:9)'" ")throw Error(first.stack);",
              &outcome) == OS64_JS_OK, "frameless: thrown and caught, its stack as it was");
        bool thrown = error_stack_of(runtime, "first", text, sizeof(text), &truncated) &&
                      strcmp(text, "    at thrower (runtime-fixture.js:2:3)\n"
                                   "    at <eval> (runtime-fixture.js:3:12)\n") == 0;
        if (!thrown) fprintf(stderr, "frameless thrown (%s): said\n%s", v8 ? "v8" : "default", text);
        check(thrown, "frameless: it holds the frames of its throw");
        check(execute_fixture(runtime,
              "try{(function again(){\n\n throw first})()}catch(e){}\n"
              "if(first.stack!==" "'Error: kept\\n    at original (elsewhere.js:9:9)'" ")throw Error(first.stack);",
              &outcome) == OS64_JS_OK &&
              error_stack_of(runtime, "first", text, sizeof(text), &truncated) &&
              strcmp(text, "    at thrower (runtime-fixture.js:2:3)\n"
                           "    at <eval> (runtime-fixture.js:3:12)\n") == 0,
              "frameless: thrown again, it keeps its first throw's");
        check(execute_fixture(runtime, "\n throw frameless()", &outcome) == OS64_JS_EXCEPTION &&
              strcmp(outcome.stack_trace, "    at <eval> (runtime-fixture.js:2:2)\n") == 0,
              "frameless: an uncaught throw's outcome has the throw's frames");
        check(execute_fixture(runtime, "Promise.reject(frameless())", &outcome) == OS64_JS_UNHANDLED_REJECTION &&
              outcome.stack_trace[0] == '\0', "frameless: one rejected and never thrown holds none");
        os64_js_destroy(runtime);
    }
}

/* A HOST IMPLEMENTATION'S FRAME (libjs patch 0062, CHROME_LIKE.md § 5,
 * CL.30): a function of a script prepared as a host implementation, as
 * libdom's Streams script is, is captured as JS_ERROR_FRAME_HOST with its
 * name, file and place, and the host's record writes it as it writes a
 * script's. Under v8, a limit that stops inside the implementation still
 * takes the frames on to the page's. */
static bool frame_kinds_are(os64_js_runtime_t *runtime, const char *global, const JSErrorFrameKind *kinds, int count,
                            const char *first_name, const char *first_file, int first_line)
{
    os64_js_outcome_t outcome;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue object = JS_GetGlobalObject(context);
    JSValue value = JS_GetPropertyStr(context, object, global);
    bool same = JS_GetErrorFrames(context, value, 0, NULL, 0) == count;
    for (int i = 0; same && i < count; i++) {
        JSErrorFrame frame;
        same = JS_GetErrorFrames(context, value, i, &frame, 1) == count && frame.kind == kinds[i];
        if (same && i == 0) {
            const char *name = JS_ToCString(context, frame.name);
            const char *file = JS_AtomToCString(context, frame.file);
            same = name != NULL && file != NULL && strcmp(name, first_name) == 0 && strcmp(file, first_file) == 0 &&
                   frame.line == first_line && frame.column > 0;
            JS_FreeCString(context, name);
            JS_FreeCString(context, file);
        }
    }
    JS_FreeValue(context, value);
    JS_FreeValue(context, object);
    return same;
}

static void error_host_frame_cases(void)
{
    static const char kHost[] = "globalThis.hostThrow = function hostThrow() {\n"
                                "  throw new RangeError('host');\n"
                                "};\n";
    for (int v8 = 0; v8 < 2; v8++) {
        os64_js_config_t config = fixture_config();
        os64_js_outcome_t outcome;
        os64_js_runtime_t *runtime = create_fixture(&config);
        if (!runtime) return;
        JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
        check(JS_SetErrorDialect(context, v8 ? JS_ERROR_DIALECT_V8 : JS_ERROR_DIALECT_DEFAULT) == 0,
              "host frame: the dialect");
        JSValue code = JS_Eval(context, kHost, sizeof(kHost) - 1, "host-impl.js",
                               JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        bool prepared = !JS_IsException(code) && JS_PrepareHostImplementation(context, code);
        check(prepared, "host frame: the implementation is prepared");
        if (!prepared) {
            JS_FreeValue(context, code);
            os64_js_destroy(runtime);
            return;
        }
        JSValue ran = JS_EvalFunction(context, code);
        check(!JS_IsException(ran), "host frame: the implementation runs");
        JS_FreeValue(context, ran);
        static const JSErrorFrameKind kKinds[] = {JS_ERROR_FRAME_HOST, JS_ERROR_FRAME_SCRIPT};
        char text[512];
        bool truncated = false;
        check(execute_fixture(runtime, "\ntry{hostThrow()}catch(e){globalThis.caught=e}", &outcome) == OS64_JS_OK &&
              frame_kinds_are(runtime, "caught", kKinds, 2, "hostThrow", "host-impl.js", 2),
              "host frame: the implementation's frame is HOST, with its name, file and line");
        bool written = error_stack_of(runtime, "caught", text, sizeof(text), &truncated) &&
                       strcmp(text, "    at hostThrow (host-impl.js:2:23)\n"
                                    "    at <eval> (runtime-fixture.js:2:14)\n") == 0;
        if (!written) fprintf(stderr, "host frame (%s): the record said\n%s", v8 ? "v8" : "default", text);
        check(written, "host frame: the host's record writes it as a script's frame");
        if (v8) {
            check(execute_fixture(runtime, "Error.stackTraceLimit=0;\ntry{hostThrow()}catch(e){globalThis.limited=e}"
                                           "Error.stackTraceLimit=10;", &outcome) == OS64_JS_OK &&
                  frame_kinds_are(runtime, "limited", kKinds, 2, "hostThrow", "host-impl.js", 2),
                  "host frame: under a limit of 0 the frames run on to the page's");
        }
        os64_js_destroy(runtime);
    }
}

/* THE V8 DIALECT (libjs patch 0054, CHROME_LIKE.md § 5 CL.12): `stack` in
 * V8's form, Error's two members and the own keys in V8's order, from the
 * reference report and V8's source; and all of it gone again under the
 * default. A frame's column is the engine's own (DEBTS.md). */
static bool dialect_says(os64_js_runtime_t *runtime, const char *source, const char *expected)
{
    os64_js_outcome_t outcome;
    char script[1024];
    snprintf(script, sizeof(script), "globalThis.said=String((function(){%s})());", source);
    if (execute_fixture(runtime, script, &outcome) != OS64_JS_OK) return false;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue object = JS_GetGlobalObject(context);
    JSValue value = JS_GetPropertyStr(context, object, "said");
    const char *text = JS_ToCString(context, value);
    bool same = text != NULL && strcmp(text, expected) == 0;
    if (!same) fprintf(stderr, "dialect: %s\n  said     %s\n  expected %s\n", source, text ? text : "(none)", expected);
    JS_FreeCString(context, text);
    JS_FreeValue(context, value);
    JS_FreeValue(context, object);
    return same;
}

static void error_dialect_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JS_SetScriptAddressHandler(context, error_stack_address, NULL);
    check(execute_fixture(runtime,
          "globalThis.kept=null;"
          "globalThis.keys=function(o){return Object.getOwnPropertyNames(o).join()};",
          &outcome) == OS64_JS_OK, "the dialect's fixture");
    check(dialect_says(runtime, "return keys(Error)+'|'+keys(Error.prototype)+'|'+keys(new Error('x'))",
                       "length,name,isError,prototype|toString,name,message,constructor|message,stack"),
          "the default: QuickJS's members and order");
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect is set");
    /* The reference report's errorCtorOwn, errorProtoOwn and errorOwn. */
    check(dialect_says(runtime, "return keys(Error)+'|'+keys(Error.prototype)+'|'+keys(new Error('x'))+'|'+"
                                "keys(new Error('x',{cause:1}))",
                       "length,name,prototype,captureStackTrace,isError,stackTraceLimit|"
                       "constructor,name,message,toString|stack,message|stack,message,cause"),
          "v8: Error's members and every order as Chrome's");
    check(dialect_says(runtime, "var f=Error.captureStackTrace,d=Object.getOwnPropertyDescriptor(Error,'stackTraceLimit');"
                                "kept=f;return [typeof f,f.length,f.name,Error.stackTraceLimit,d.writable,d.enumerable,"
                                "d.configurable,Object.getOwnPropertyDescriptor(Error,'captureStackTrace').enumerable,"
                                "Function.prototype.toString.call(f).indexOf('[native code]')>0]",
                       "function,2,captureStackTrace,10,true,true,true,false,true"),
          "captureStackTrace is a native function of length 2; stackTraceLimit is 10, writable, enumerable");
    /* The reference report's stack: two named frames, a nameless one placed
     * alone, then the frame that called it. */
    check(dialect_says(runtime, "function inner(){return new Error('probe')}\n"
                                "function outer(){return inner()}\n"
                                "function tryv(f){return f()}\n"
                                "return tryv(function(){return outer()}).stack",
                       "Error: probe\n"
                       "    at inner (https://example.test/fixture.js:1:69)\n"
                       "    at outer (https://example.test/fixture.js:2:18)\n"
                       "    at https://example.test/fixture.js:4:24\n"
                       "    at tryv (https://example.test/fixture.js:3:18)\n"
                       "    at https://example.test/fixture.js:4:12\n"
                       "    at https://example.test/fixture.js:4:48"),
          "v8: the first line, then V8's named and nameless frames");
    check(dialect_says(runtime, "try{[1].map(function m(){throw new RangeError('r')})}catch(e){return e.stack}",
                       "RangeError: r\n"
                       "    at m (https://example.test/fixture.js:1:81)\n"
                       "    at map (<anonymous>)\n"
                       "    at https://example.test/fixture.js:1:47\n"
                       "    at https://example.test/fixture.js:1:115"),
          "v8: a native frame is placed at <anonymous>");
    check(dialect_says(runtime, "var e=new TypeError('');return e.stack.split('\\n')[0]+'|'+"
                                "new Error().stack.split('\\n')[0]+'|'+"
                                "(function(){var o={name:'',message:'only'};Error.captureStackTrace(o);"
                                "return o.stack.split('\\n')[0]})()",
                       "TypeError|Error|only"),
          "v8: an empty message, no message, and an empty name");
    check(dialect_says(runtime, "class NE extends Error{constructor(m){super(m);this.name='NE'}}"
                                "var e=new NE('late');e.message='later';return e.stack.split('\\n')[0]",
                       "NE: later"),
          "v8: the first line is written at the first read");
    check(dialect_says(runtime, "var e=new Error('w');e.stack='mine';var d=new Error('d');delete d.stack;"
                                "return e.stack+'|'+d.stack+'|'+keys(d)",
                       "mine|undefined|message"),
          "v8: a stack the page writes or deletes is the page's");
    check(dialect_says(runtime, "try{null.x}catch(e){return e.stack.split('\\n').slice(1).join('|')}",
                       "    at https://example.test/fixture.js:1:44|    at https://example.test/fixture.js:1:104"),
          "v8: a thrown error's frames");
    check(dialect_says(runtime, "var e=new Error('once');try{throw e}catch(x){};"
                                "delete e.stack;try{throw e}catch(x){return String(x.stack)}",
                       "undefined"),
          "v8: an error is not laid out again where it is thrown");
    check(dialect_says(runtime, "Error.stackTraceLimit=1;var a=new Error('one').stack;"
                                "Error.stackTraceLimit=0;var b=new Error('none').stack;"
                                "Error.stackTraceLimit=-5;var c=new Error('neg').stack;"
                                "Error.stackTraceLimit='3';var d=new Error('str').stack;"
                                "delete Error.stackTraceLimit;var f=new Error('gone').stack;"
                                "Error.stackTraceLimit=10;return [a.split('\\n').length,b,c,d,f].map(String).join('|')",
                       "2|Error: none|Error: neg|undefined|undefined"),
          "v8: stackTraceLimit limits the frames; a value not a number lays out none");
    check(dialect_says(runtime, "var o={};(function f(){Error.captureStackTrace(o)})();"
                                "var p={};function C(){Error.captureStackTrace(p,C)}(function g(){C()})();"
                                "var q={name:'N',message:'m'};Error.captureStackTrace(q,Math.max);"
                                "return [o.stack.split('\\n').slice(0,2).join('|'),p.stack.split('\\n').slice(0,2).join('|'),"
                                "q.stack,Object.getOwnPropertyDescriptor(o,'stack').enumerable,"
                                "Error.captureStackTrace(o)].join(' ; ')",
                       "Error|    at f (https://example.test/fixture.js:1:82) ; "
                       "Error|    at g (https://example.test/fixture.js:1:156) ; N: m ; false ; "),
          "v8: captureStackTrace from its caller, below constructorOpt, and none when it is not on the stack");
    check(dialect_says(runtime, "var out=[];[5,undefined,Object.freeze({})].forEach(function(t){"
                                "try{Error.captureStackTrace(t);out.push('no')}catch(e){out.push(e.name+': '+e.message)}});"
                                "var o={};Object.defineProperty(o,'stack',{value:1});"
                                "try{Error.captureStackTrace(o)}catch(e){out.push(e.message)}"
                                "var r={stack:1,after:2};Error.captureStackTrace(r);out.push(keys(r));return out.join('|')",
                       "TypeError: invalid_argument|TypeError: invalid_argument|"
                       "TypeError: Cannot define property stack, object is not extensible|"
                       "Cannot redefine property: stack|stack,after"),
          "v8: captureStackTrace's refusals, and a stack replaced where it stands");
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_DEFAULT) == 0, "back to the default");
    check(dialect_says(runtime, "var out=[keys(Error),keys(Error.prototype),keys(new Error('x')),"
                                "new Error('d').stack.split('\\n')[0]];"
                                "try{kept({})}catch(e){out.push(e.message)}return out.join('|')",
                       "length,name,isError,prototype|toString,name,message,constructor|message,stack|"
                       "    at <anonymous> (https://example.test/fixture.js:1:109)|Illegal invocation"),
          "the default again: QuickJS's members, order and stack; a kept captureStackTrace refuses");
    JS_SetScriptAddressHandler(context, NULL, NULL);
    os64_js_destroy(runtime);
}

/* A HOST'S AUTOINIT (libjs patch 0070): the property costs nothing until
 * something asks for its value, then the host's init makes it. A refused
 * init leaves it an autoinit to ask again,
 * the engine never reads the descriptor except to call its init, and the
 * realm the property was defined in is the one the init runs in. A raw
 * engine, so nothing but the engine stands between the host and the
 * property. */
typedef struct {
    JSAutoInitHost host;   /* first, so the engine's pointer is the record's */
    JSContext *realm;      /* the context each call ran in */
    int calls, refuse;     /* calls made; calls to refuse before answering */
    int leave;             /* calls to answer a value with an exception left pending */
} HostAutoInit;

static JSValue host_autoinit(JSContext *ctx, JSValueConst obj, JSAtom atom, JSAutoInitHost *host)
{
    (void)obj; (void)atom;
    HostAutoInit *record = (HostAutoInit *)host;
    record->calls++;
    record->realm = ctx;
    if (record->refuse > 0) {
        record->refuse--;
        return JS_ThrowTypeError(ctx, "refused");
    }
    if (record->leave > 0) {
        record->leave--;
        JS_FreeValue(ctx, JS_ThrowTypeError(ctx, "left"));
    }
    return JS_NewInt32(ctx, 100 + record->calls);
}

static bool host_autoinit_says(JSContext *ctx, const char *source, const char *expected)
{
    JSValue value = JS_Eval(ctx, source, strlen(source), "autoinit.js", JS_EVAL_TYPE_GLOBAL);
    const char *text = JS_IsException(value) ? NULL : JS_ToCString(ctx, value);
    bool same = text != NULL && strcmp(text, expected) == 0;
    if (!same) fprintf(stderr, "autoinit: `%s` answered %s, not %s\n", source, text ? text : "an exception", expected);
    if (text) JS_FreeCString(ctx, text);
    if (JS_IsException(value)) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, value);
    return same;
}

static bool host_autoinit_throws(JSContext *ctx, const char *source)
{
    JSValue value = JS_Eval(ctx, source, strlen(source), "autoinit.js", JS_EVAL_TYPE_GLOBAL);
    bool threw = JS_IsException(value);
    if (threw) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, value);
    return threw;
}

static int host_autoinit_define_flags(JSContext *ctx, JSValueConst obj, const char *name, HostAutoInit *record,
                                      int flags)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    int result = JS_DefineAutoInitHostProperty(ctx, obj, atom, &record->host, flags);
    JS_FreeAtom(ctx, atom);
    return result;
}

/* Writable and configurable, not enumerable: as libdom defines a family's
 * names, and as Chrome 159 has every interface object on the global. */
static int host_autoinit_define(JSContext *ctx, JSValueConst obj, const char *name, HostAutoInit *record)
{
    return host_autoinit_define_flags(ctx, obj, name, record, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

/* The engine bytes one script leaves behind once the collector has run. */
static long host_autoinit_bytes(JSContext *ctx, const char *source)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    JS_RunGC(rt);
    size_t before = JS_GetMallocUsed(rt);
    JS_FreeValue(ctx, JS_Eval(ctx, source, strlen(source), "bytes.js", JS_EVAL_TYPE_GLOBAL));
    JS_RunGC(rt);
    return (long)JS_GetMallocUsed(rt) - (long)before;
}

/* How many of a family's names one listing makes: `count` names defined
 * as libdom defines a family's (writable, configurable, not enumerable,
 * as Chrome 159 has every interface object on the global) on a fresh
 * object `w`, the source run, and the inits counted. -1 when the source
 * threw. */
static int host_autoinit_listing(JSContext *ctx, const char *source, int count)
{
    HostAutoInit record = {.host = {host_autoinit}};
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue w = JS_NewObject(ctx);
    char name[16];
    for (int i = 0; i < count; i++) {
        snprintf(name, sizeof(name), "Fam%d", i);
        if (host_autoinit_define(ctx, w, name, &record) < 0) record.calls = -1000;
    }
    JS_SetPropertyStr(ctx, global, "w", w);
    JS_FreeValue(ctx, global);
    JSValue value = JS_Eval(ctx, source, strlen(source), "listing.js", JS_EVAL_TYPE_GLOBAL);
    bool threw = JS_IsException(value);
    if (threw) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, value);
    /* `w` goes with the next listing's, and its names with it: the record
     * is asked nothing more once this returns. */
    JS_Eval(ctx, "w=undefined", 11, "listing.js", JS_EVAL_TYPE_GLOBAL);
    return threw ? -1 : record.calls;
}

static void host_autoinit_cases(void)
{
    JSRuntime *engine = JS_NewRuntime();
    JSContext *ctx = engine ? JS_NewContext(engine) : NULL;
    JSContext *other = ctx ? JS_NewContext(engine) : NULL;
    if (!other) {
        check(false, "autoinit: an engine with two contexts");
        if (ctx) JS_FreeContext(ctx);
        if (engine) JS_FreeRuntime(engine);
        return;
    }
    JSValue global = JS_GetGlobalObject(ctx);

    /* The doors that ask and the doors that do not. */
    HostAutoInit plain = {.host = {host_autoinit}};
    JSValue object = JS_NewObject(ctx);
    check(host_autoinit_define(ctx, object, "lazy", &plain) == 0 &&
          JS_SetPropertyStr(ctx, global, "o", JS_DupValue(ctx, object)) >= 0, "autoinit: defined");
    check(host_autoinit_says(ctx, "''+('lazy' in o)", "true") && plain.calls == 0, "autoinit: `in` makes nothing");
    check(host_autoinit_says(ctx, "''+Object.getOwnPropertyNames(o)", "lazy") && plain.calls == 0,
          "autoinit: listing the names makes nothing");
    check(host_autoinit_says(ctx, "var n=0;for(var k in o)n++;''+n", "0") && plain.calls == 0,
          "autoinit: for-in makes nothing");
    check(host_autoinit_says(ctx, "''+delete o.nothing", "true") && plain.calls == 0,
          "autoinit: a delete of another name makes nothing");
    check(host_autoinit_says(ctx, "var d=Object.getOwnPropertyDescriptor(o,'lazy');"
                                  "[d.value,d.writable,d.enumerable,d.configurable].join()", "101,true,false,true") &&
          plain.calls == 1 && plain.realm == ctx, "autoinit: the descriptor asks once, in its realm, with the definer's flags");
    check(host_autoinit_says(ctx, "''+o.lazy+o.lazy", "101101") && plain.calls == 1,
          "autoinit: once made, a plain value");
    /* What each listing of an object holding a family's names makes.
     * Upstream lists every own name and asks each whether it is still
     * enumerable, a descriptor read; a host autoinit's shape answers that
     * instead (patch 0070), so a listing makes only what it gets. */
    static const struct { const char *source; int makes; } listings[] = {
        {"Object.keys(w)", 0}, {"Object.values(w)", 0}, {"Object.entries(w)", 0}, {"JSON.stringify(w)", 0},
        {"({...w})", 0}, {"Object.assign({},w)", 0}, {"for(var k in w);", 0}, {"Object.getOwnPropertyNames(w)", 0},
        {"Reflect.ownKeys(w)", 0}, {"Object.getOwnPropertyDescriptors(w)", 13},
    };
    for (size_t i = 0; i < sizeof(listings) / sizeof(listings[0]); i++) {
        int makes = host_autoinit_listing(ctx, listings[i].source, 13);
        if (makes != listings[i].makes) fprintf(stderr, "autoinit: %s made %d of 13\n", listings[i].source, makes);
        check(makes == listings[i].makes, "autoinit: a listing makes what it gets and no more");
    }
    HostAutoInit keyed = {.host = {host_autoinit}};
    check(host_autoinit_define(ctx, global, "lazyKeyed", &keyed) == 0 &&
          host_autoinit_says(ctx, "''+Object.keys(globalThis).indexOf('lazyKeyed')", "-1") && keyed.calls == 0,
          "autoinit: Object.keys of the global makes nothing and lists no name that is not enumerable");
    /* An enumerable one: the keys list it unmade, and values and entries
     * make it by their get. */
    HostAutoInit listed = {.host = {host_autoinit}};
    JSValue e = JS_NewObject(ctx);
    check(host_autoinit_define_flags(ctx, e, "lazyE", &listed, JS_PROP_C_W_E) == 0 &&
          JS_SetPropertyStr(ctx, global, "e", e) >= 0, "autoinit: an enumerable one");
    check(host_autoinit_says(ctx, "Object.keys(e)+JSON.stringify(Object.keys(e))", "lazyE[\"lazyE\"]") &&
          listed.calls == 0, "autoinit: the keys list an enumerable one and make nothing");
    check(host_autoinit_says(ctx, "''+Object.values(e)+Object.entries(e)", "101lazyE,101") && listed.calls == 1,
          "autoinit: values and entries make it by their get");
    HostAutoInit spread = {.host = {host_autoinit}}, assigned = {.host = {host_autoinit}};
    JSValue s1 = JS_NewObject(ctx), s2 = JS_NewObject(ctx);
    check(host_autoinit_define_flags(ctx, s1, "lazyS", &spread, JS_PROP_C_W_E) == 0 &&
          host_autoinit_define_flags(ctx, s2, "lazyA", &assigned, JS_PROP_C_W_E) == 0 &&
          JS_SetPropertyStr(ctx, global, "s1", s1) >= 0 && JS_SetPropertyStr(ctx, global, "s2", s2) >= 0,
          "autoinit: enumerable ones to spread and assign");
    check(host_autoinit_says(ctx, "var listed='';for(var k in s1)listed+=k;listed", "lazyS") && spread.calls == 0,
          "autoinit: for-in lists an enumerable one and asks nothing");
    check(host_autoinit_says(ctx, "''+({...s1}).lazyS+Object.assign({},s2).lazyA", "101101") &&
          spread.calls == 1 && assigned.calls == 1, "autoinit: a spread and Object.assign make an enumerable one");
    /* Only an ordinary extensible object takes one: an exotic object's own
     * hooks would never see it. */
    HostAutoInit refused_kind = {.host = {host_autoinit}};
    JSValue sealed = JS_Eval(ctx, "Object.preventExtensions({})", 28, "autoinit.js", JS_EVAL_TYPE_GLOBAL);
    JSValue exotic = JS_Eval(ctx, "new Proxy({},{})", 16, "autoinit.js", JS_EVAL_TYPE_GLOBAL);
    JSValue array = JS_Eval(ctx, "[1,2]", 5, "autoinit.js", JS_EVAL_TYPE_GLOBAL);
    check(host_autoinit_define(ctx, sealed, "lazyX", &refused_kind) < 0 &&
          host_autoinit_define(ctx, exotic, "lazyX", &refused_kind) < 0 &&
          host_autoinit_define(ctx, array, "lazyX", &refused_kind) < 0 && refused_kind.calls == 0,
          "autoinit: an object not extensible, a proxy and an array are refused");
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, sealed);
    JS_FreeValue(ctx, exotic);
    JS_FreeValue(ctx, array);
    /* Each name is looked up when its turn comes, so what an earlier getter
     * of the same walk did is what counts: a name it deleted is skipped, a
     * name it made is a value. */
    HostAutoInit walk_gone = {.host = {host_autoinit}}, walk_early = {.host = {host_autoinit}};
    static const char kWalk[] = "({get a(){delete walked.lazyGone;return 'a'},get b(){return 'b'+walked.lazyEarly}})";
    JSValue walk = JS_Eval(ctx, kWalk, strlen(kWalk), "autoinit.js", JS_EVAL_TYPE_GLOBAL);
    check(host_autoinit_define_flags(ctx, walk, "lazyGone", &walk_gone, JS_PROP_C_W_E) == 0 &&
          host_autoinit_define_flags(ctx, walk, "lazyEarly", &walk_early, JS_PROP_C_W_E) == 0 &&
          JS_SetPropertyStr(ctx, global, "walked", walk) >= 0, "autoinit: a walk whose getters change it");
    check(host_autoinit_says(ctx, "''+Object.values(walked)", "a,b101,101") && walk_gone.calls == 0 && walk_early.calls == 1,
          "autoinit: a name an earlier getter deleted is skipped, one it made is a value");
    /* No flag of an autoinit changes while it is one: a define makes it
     * first, so the keys then read the value's flags. */
    HostAutoInit redefined = {.host = {host_autoinit}};
    JSValue r = JS_NewObject(ctx);
    check(host_autoinit_define(ctx, r, "lazyR", &redefined) == 0 && JS_SetPropertyStr(ctx, global, "r", r) >= 0,
          "autoinit: one to redefine");
    check(host_autoinit_says(ctx, "Object.defineProperty(r,'lazyR',{enumerable:true});''+Object.keys(r)", "lazyR") &&
          redefined.calls == 1, "autoinit: a define that changes a flag makes it first");
    /* A delete removes one unasked. */
    HostAutoInit deleted = {.host = {host_autoinit}};
    check(host_autoinit_define(ctx, global, "lazyDeleted", &deleted) == 0 &&
          host_autoinit_says(ctx, "''+delete globalThis.lazyDeleted+('lazyDeleted' in globalThis)", "truefalse") &&
          deleted.calls == 0, "autoinit: a delete removes it unasked");
    /* Upstream's own ids are untouched: a function's prototype, its
     * autoinit, is still made by Object.keys, whose bytes stay behind; the
     * same keys of a function whose prototype was made leave none. */
    static const char kFunctions[] = "var unmade=function(){},made=function(){};made.prototype;Object.keys(made);";
    JS_FreeValue(ctx, JS_Eval(ctx, kFunctions, strlen(kFunctions), "autoinit.js", JS_EVAL_TYPE_GLOBAL));
    long unmade_bytes = host_autoinit_bytes(ctx, "Object.keys(unmade)");
    long made_bytes = host_autoinit_bytes(ctx, "Object.keys(made)");
    check(unmade_bytes > made_bytes, "autoinit: upstream's own autoinit is still made by Object.keys");
    JSAtom lazy = JS_NewAtom(ctx, "lazy");
    check(JS_DefineAutoInitHostProperty(ctx, object, lazy, &plain.host, 0) == -1 &&
          host_autoinit_says(ctx, "''+o.lazy", "101"), "autoinit: an existing property is refused, and kept");
    JS_FreeValue(ctx, JS_GetException(ctx));
    check(JS_DefineAutoInitHostProperty(ctx, JS_NewInt32(ctx, 1), lazy, &plain.host, 0) == -1,
          "autoinit: a primitive is refused");
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeAtom(ctx, lazy);

    /* A refused init leaves the property to ask again: on an object, and
     * on the global object, whose value lives in a reference. */
    HostAutoInit again = {.host = {host_autoinit}, .refuse = 1};
    JSValue second = JS_NewObject(ctx);
    check(host_autoinit_define(ctx, second, "lazy", &again) == 0 &&
          JS_SetPropertyStr(ctx, global, "p", JS_DupValue(ctx, second)) >= 0, "autoinit: a second defined");
    check(host_autoinit_says(ctx, "try{p.lazy;'made'}catch(e){e.message}", "refused") && again.calls == 1,
          "autoinit: the init's refusal is the touch's");
    check(host_autoinit_says(ctx, "''+Object.getOwnPropertyNames(p)+p.lazy+p.lazy", "lazy102102") && again.calls == 2,
          "autoinit: after a refusal the next touch asks again, and its answer is kept");
    HostAutoInit global_again = {.host = {host_autoinit}, .refuse = 1};
    check(host_autoinit_define(ctx, global, "lazyGlobal", &global_again) == 0, "autoinit: a global defined");
    check(host_autoinit_says(ctx, "try{globalThis.lazyGlobal;'made'}catch(e){e.message}", "refused") &&
          global_again.calls == 1, "autoinit: a global's refusal is the touch's");
    check(host_autoinit_says(ctx, "''+lazyGlobal+globalThis.lazyGlobal+(lazyGlobal=7)+'.'+lazyGlobal", "1021027.7") &&
          global_again.calls == 2, "autoinit: a global asks again, then is a writable variable");
    /* A value answered with an exception the init left pending is a
     * refusal: the value freed, the property still an autoinit, the
     * exception the touch's. One pending before the init ran is the
     * caller's, and the init's value is kept. */
    HostAutoInit left = {.host = {host_autoinit}, .leave = 1};
    check(host_autoinit_define(ctx, global, "lazyLeft", &left) == 0, "autoinit: a global whose init leaves one");
    check(host_autoinit_says(ctx, "try{globalThis.lazyLeft;'made'}catch(e){e.message}", "left") && left.calls == 1,
          "autoinit: a value answered with an exception the init left is refused, the exception the touch's");
    check(host_autoinit_says(ctx, "''+Object.getOwnPropertyNames(globalThis).includes('lazyLeft')+lazyLeft+lazyLeft",
                             "true102102") && left.calls == 2,
          "autoinit: after it the name is still there to ask, and the next touch makes it");
    HostAutoInit caller = {.host = {host_autoinit}, .leave = 1};
    JSValue third = JS_NewObject(ctx);
    check(host_autoinit_define(ctx, third, "lazy", &caller) == 0, "autoinit: one touched under the caller's exception");
    JS_FreeValue(ctx, JS_ThrowRangeError(ctx, "caller"));
    JSValue under = JS_GetPropertyStr(ctx, third, "lazy");
    JSValue pending_now = JS_GetException(ctx);
    const char *pending_text = JS_ToCString(ctx, pending_now);
    JSValue made_again = JS_GetPropertyStr(ctx, third, "lazy");
    int32_t under_value = 0, again_value = 0;
    JS_ToInt32(ctx, &under_value, under);
    JS_ToInt32(ctx, &again_value, made_again);
    check(under_value == 101 && again_value == 101 && caller.calls == 1 && pending_text != NULL &&
              strstr(pending_text, "left") != NULL && !JS_HasException(ctx),
          "autoinit: under the caller's exception the init is judged by its answer, its value kept");
    if (pending_text) JS_FreeCString(ctx, pending_text);
    JS_FreeValue(ctx, pending_now);
    JS_FreeValue(ctx, under);
    JS_FreeValue(ctx, made_again);
    JS_FreeValue(ctx, third);
    /* A script that names a global binds the name when it starts, before
     * any of its code runs (upstream's closure of the global variables):
     * an untaken branch's name is made, and a refused init is the
     * script's, outside any try it holds. */
    HostAutoInit bound = {.host = {host_autoinit}, .refuse = 1};
    check(host_autoinit_define(ctx, global, "lazyBound", &bound) == 0, "autoinit: a global to bind");
    check(host_autoinit_throws(ctx, "try{if(false)lazyBound;'ran'}catch(e){'caught'}") && bound.calls == 1,
          "autoinit: a refused binding fails the script before it runs");
    check(host_autoinit_says(ctx, "if(false)lazyBound;'ran'", "ran") && bound.calls == 2,
          "autoinit: a name in an untaken branch is made when the script starts");


    /* An object of one realm touched from another: the init runs in the
     * realm that defined the property. */
    HostAutoInit foreign = {.host = {host_autoinit}};
    JSValue theirs = JS_NewObject(ctx);
    JSValue other_global = JS_GetGlobalObject(other);
    check(host_autoinit_define(ctx, theirs, "lazy", &foreign) == 0 &&
          JS_SetPropertyStr(other, other_global, "q", JS_DupValue(ctx, theirs)) >= 0, "autoinit: handed to another realm");
    check(host_autoinit_says(other, "''+q.lazy", "101") && foreign.realm == ctx,
          "autoinit: touched from another realm, made in its own");
    JS_FreeValue(other, other_global);

    /* The descriptor is the host's: a property that dies unasked never
     * reads it, so the host may free it first (ASan's probe sees a read of
     * freed memory). The object dies with its realm's other objects. */
    HostAutoInit *gone = malloc(sizeof(*gone));
    *gone = (HostAutoInit){.host = {host_autoinit}};
    JSValue doomed = JS_NewObject(ctx);
    check(host_autoinit_define(ctx, doomed, "lazy", gone) == 0 &&
          host_autoinit_define(ctx, global, "lazyDoomed", gone) == 0, "autoinit: defined on a descriptor to free");
    free(gone);
    JS_FreeValue(ctx, doomed);
    JS_RunGC(engine);

    JS_FreeValue(ctx, theirs);
    JS_FreeValue(ctx, second);
    JS_FreeValue(ctx, object);
    JS_FreeValue(ctx, global);
    JS_FreeContext(other);
    JS_FreeContext(ctx);
    JS_FreeRuntime(engine);
    check(plain.calls == 1 && again.calls == 2 && global_again.calls == 2 && foreign.calls == 1 && bound.calls == 2 &&
          keyed.calls == 0 && listed.calls == 1 && walk_gone.calls == 0 && walk_early.calls == 1 && redefined.calls == 1 &&
          deleted.calls == 0 && spread.calls == 1 && assigned.calls == 1,
          "autoinit: teardown asks no init");
}

/* WHAT AN OBJECT HANDED TO EVAL STANDS FOR (libjs patch 0071): the host's
 * callback is asked for an object argument alone, its string is evaluated
 * with the eval's own scope, any other answer gives the object back, its
 * exception is eval's, and with no callback eval is upstream's. The
 * callback here says an object with a string `code` stands for it, and
 * throws for one with `boom`. A raw engine. */
typedef struct {
    int calls;
    JSContext *realm;
} EvalCode;

static JSValue eval_code_for(JSContext *ctx, JSValueConst obj, void *opaque)
{
    EvalCode *record = opaque;
    record->calls++;
    record->realm = ctx;
    JSValue boom = JS_GetPropertyStr(ctx, obj, "boom");
    bool refuse = !JS_IsUndefined(boom);
    JS_FreeValue(ctx, boom);
    if (refuse) return JS_ThrowTypeError(ctx, "refused");
    JSValue code = JS_GetPropertyStr(ctx, obj, "code");
    if (JS_IsString(code)) return code;
    JS_FreeValue(ctx, code);
    return JS_UNDEFINED;
}

static void eval_code_cases(void)
{
    JSRuntime *engine = JS_NewRuntime();
    JSContext *ctx = engine ? JS_NewContext(engine) : NULL;
    JSContext *other = ctx ? JS_NewContext(engine) : NULL;
    if (!other) {
        check(false, "eval code: an engine with two contexts");
        if (ctx) JS_FreeContext(ctx);
        if (engine) JS_FreeRuntime(engine);
        return;
    }
    /* No callback: an object comes back unevaluated, whatever it holds. */
    check(host_autoinit_says(ctx, "var o={code:'6*7',toString(){return '1+1'}};''+(eval(o)===o)+((0,eval)(o)===o)",
                             "truetrue"),
          "eval code: with no callback an object comes back itself, direct and indirect");
    check(host_autoinit_says(ctx, "''+Function({code:'return 6',toString(){return 'return 7'}})()", "7"),
          "eval code: with no callback the Function constructor converts an object with ToString");

    EvalCode record = {0};
    JS_SetHostCodeForEval(engine, eval_code_for, &record);
    check(host_autoinit_says(ctx, "''+eval({code:'6*7'})", "42") && record.calls == 1,
          "eval code: direct eval evaluates the code the callback answers");
    check(host_autoinit_says(ctx, "''+(0,eval)({code:'6*7'})", "42") && record.calls == 2,
          "eval code: indirect eval evaluates it too");
    check(host_autoinit_says(ctx, "''+(function(){var x=5;return eval({code:'x+1'})})()", "6") && record.calls == 3,
          "eval code: direct eval runs the answer in the caller's scope");
    check(host_autoinit_says(ctx, "var p={};''+(eval(p)===p)", "true") && record.calls == 4,
          "eval code: an object the callback answers nothing for comes back itself");
    check(host_autoinit_says(ctx, "''+eval('1+2')+eval(5)+eval(null)+eval(undefined)", "35nullundefined") &&
              record.calls == 4,
          "eval code: a string or a primitive is not asked about");
    check(host_autoinit_says(ctx, "try{eval({boom:1});'no'}catch(e){e.message}", "refused") && record.calls == 5,
          "eval code: the callback's exception is eval's");
    check(host_autoinit_says(other, "''+eval({code:'2+2'})", "4") && record.calls == 6 && record.realm == other,
          "eval code: the callback is given the realm whose eval ran");
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "O", JS_GetGlobalObject(other));
    JS_FreeValue(ctx, global);
    check(host_autoinit_says(ctx, "''+O.eval({code:'typeof O'})", "undefined") && record.calls == 7 &&
              record.realm == other,
          "eval code: another realm's eval, called from this one, is asked and evaluates in its own realm");

    /* The Function constructor and its kin: each object argument, left to
     * right, is asked before its ToString (TRUSTED_TYPES.md § 3.4's order,
     * from the hand capture's `order` section). A plain object's toString
     * records itself in `calls`; an object with `code` stands for code. */
    static const char *const kKin[] = {
        "Function", "(function*(){}).constructor", "(async function(){}).constructor",
        "(async function*(){}).constructor",
    };
    for (size_t i = 0; i < sizeof(kKin) / sizeof(kKin[0]); i++) {
        char source[640];
        int before = record.calls;
        snprintf(source, sizeof(source),
                 "var calls=[];function plain(n,t){return {toString(){calls.push(n);return t}}}"
                 "var f=(%s)(plain('p1','a'),{code:'b'},plain('p3','c'),{code:'return a+b+c'});"
                 "var t=f.toString();calls.join()+'|'+(t.indexOf('anonymous(a,b,c')>=0&&t.indexOf('return a+b+c')>=0)",
                 kKin[i]);
        check(host_autoinit_says(ctx, source, "p1,p3|true") && record.calls == before + 4 && record.realm == ctx,
              "eval code: a constructor of the Function kin takes the code a trusted argument stands for and "
              "converts the others with ToString, left to right");
    }
    int asked = record.calls;
    check(host_autoinit_says(ctx, "var calls=[];var f=Function({code:'x'},"
                                  "{toString(){calls.push('body');return 'return x'}});calls.join()+'|'+f(9)",
                             "body|9") &&
              record.calls == asked + 2,
          "eval code: a trusted parameter and a plain body: only the body's toString runs");
    check(host_autoinit_says(ctx, "var calls=[];''+Function({code:'return 7',"
                                  "toString(){calls.push('ts');return 'return 1'}})()+'|'+calls.join()",
                             "7|") &&
              record.calls == asked + 3,
          "eval code: an argument the callback answers for is read without its toString");
    check(host_autoinit_says(ctx, "var calls=[];try{Function({toString(){calls.push('thrower');throw RangeError('r')}},"
                                  "{code:'return 1'});'no'}catch(e){e.name+'|'+calls.join()}",
                             "RangeError|thrower") &&
              record.calls == asked + 4,
          "eval code: a toString that throws ends the conversion; nothing after it is asked about");
    check(host_autoinit_says(ctx, "try{Function({boom:1});'no'}catch(e){e.message}", "refused") &&
              record.calls == asked + 5,
          "eval code: the callback's exception is the Function constructor's");
    check(host_autoinit_says(ctx, "''+Function('a','return a*2')(4)+Function(5)()", "8undefined") &&
              record.calls == asked + 5,
          "eval code: a string or a primitive argument is not asked about");
    check(host_autoinit_says(ctx, "''+O.Function({code:'return typeof O'})()", "undefined") &&
              record.calls == asked + 6 && record.realm == other,
          "eval code: another realm's Function constructor is asked in its own realm and compiles there");

    JS_SetHostCodeForEval(engine, NULL, NULL);
    check(host_autoinit_says(ctx, "var q={code:'6*7'};''+(eval(q)===q)", "true") && record.calls == asked + 6,
          "eval code: with the callback taken away eval is upstream's again");
    check(host_autoinit_says(ctx, "''+Function({code:'return 6',toString(){return 'return 7'}})()", "7") &&
              record.calls == asked + 6,
          "eval code: with the callback taken away the Function constructor is upstream's again");
    JS_FreeContext(other);
    JS_FreeContext(ctx);
    JS_FreeRuntime(engine);
}

/* WHETHER A STRING MAY BE COMPILED (libjs patch 0072): the host's callback
 * is asked by eval and by the Function constructor's kin, and by nothing
 * else, before the parse and in the realm of the function called. It may run
 * script and collect; what compiles is the string it was asked about. The
 * callback here keeps what it was handed and does as `how` says. A raw
 * engine. */
typedef struct {
    int calls, kind, deep;
    bool trusted, string;
    char source[200];
    JSContext *realm;
    enum { COMPILE_YES, COMPILE_NO, COMPILE_SCRIPT, COMPILE_NEST, COMPILE_ENDLESS, COMPILE_COLLECT } how;
    const char *script;
} CanCompile;

static int can_compile(JSContext *ctx, JSValueConst source, int kind, JS_BOOL trusted, void *opaque)
{
    CanCompile *record = opaque;
    record->calls++;
    record->kind = kind;
    record->trusted = trusted;
    record->string = JS_IsString(source);
    record->realm = ctx;
    const char *text = JS_ToCString(ctx, source);
    if (text == NULL) return -1;
    snprintf(record->source, sizeof(record->source), "%s", text);
    JS_FreeCString(ctx, text);
    switch (record->how) {
    case COMPILE_YES: return 0;
    case COMPILE_NO: JS_ThrowRangeError(ctx, "not compiled"); return -1;
    case COMPILE_COLLECT: JS_RunGC(JS_GetRuntime(ctx)); return 0;
    case COMPILE_NEST:
        if (record->deep != 0) return 0;
        break;
    case COMPILE_SCRIPT:
    case COMPILE_ENDLESS: break;
    }
    record->deep++;
    JSValue answer;
    if (record->how == COMPILE_SCRIPT) {
        answer = JS_Eval(ctx, record->script, strlen(record->script), "<callback>", JS_EVAL_TYPE_GLOBAL);
    } else {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue again = JS_GetPropertyStr(ctx, global, kind == JS_HOST_COMPILE_EVAL ? "Function" : "eval");
        JSValue inner = JS_NewString(ctx, "globalThis.inner=(globalThis.inner||0)+1");
        answer = JS_Call(ctx, again, JS_UNDEFINED, 1, (JSValueConst *)&inner);
        JS_FreeValue(ctx, inner);
        JS_FreeValue(ctx, again);
        JS_FreeValue(ctx, global);
    }
    record->deep--;
    bool threw = JS_IsException(answer);
    JS_FreeValue(ctx, answer);
    return threw ? -1 : 0;
}

static void can_compile_cases(void)
{
    JSRuntime *engine = JS_NewRuntime();
    JSContext *ctx = engine ? JS_NewContext(engine) : NULL;
    JSContext *other = ctx ? JS_NewContext(engine) : NULL;
    if (!other) {
        check(false, "can compile: an engine with two contexts");
        if (ctx) JS_FreeContext(ctx);
        if (engine) JS_FreeRuntime(engine);
        return;
    }
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "O", JS_GetGlobalObject(other));
    JS_FreeValue(ctx, global);
    /* The four constructors, and how each spells the function it assembles. */
    static const struct {
        const char *maker, *source;
    } kKin[] = {
        {"Function", "(function anonymous(a,b\n) {\nreturn 1\n})"},
        {"(function*(){}).constructor", "(function* anonymous(a,b\n) {\nreturn 1\n})"},
        {"(async function(){}).constructor", "(async function anonymous(a,b\n) {\nreturn 1\n})"},
        {"(async function*(){}).constructor", "(async function* anonymous(a,b\n) {\nreturn 1\n})"},
    };
    static const char kUse[] = "''+eval('1+1')+(0,eval)('2+1')+eval(...['2+2'])+(function(){var x=5;return eval('x')})()+"
                               "Function('return 6')()+[...(function*(){}).constructor('yield 7')()]+eval('')";
    check(host_autoinit_says(ctx, kUse, "234567undefined"), "can compile: with no callback everything compiles");

    CanCompile record = {.how = COMPILE_YES};
    JS_SetHostCodeForEval(engine, eval_code_for, &(EvalCode){0});
    JS_SetHostCanCompile(engine, can_compile, &record);
    check(host_autoinit_says(ctx, kUse, "234567undefined") && record.calls == 7,
          "can compile: one that says yes changes nothing, and each is asked about once");
    static const struct {
        const char *call, *want, *source;
        bool trusted;
    } kEval[] = {
        {"''+eval('6*7')", "42", "6*7", false},
        {"''+(0,eval)('6*7')", "42", "6*7", false},
        {"''+eval(...['6*7'])", "42", "6*7", false},
        {"''+eval('')", "undefined", "", false},
        {"''+eval({code:'6*7'})", "42", "6*7", true},
        {"''+(0,eval)({code:'6*7'})", "42", "6*7", true},
        {"''+eval('6*'+'7'.repeat(1))", "42", "6*7", false},
    };
    for (size_t i = 0; i < sizeof(kEval) / sizeof(kEval[0]); i++) {
        record = (CanCompile){.how = COMPILE_YES};
        check(host_autoinit_says(ctx, kEval[i].call, kEval[i].want) && record.calls == 1 &&
                  record.kind == JS_HOST_COMPILE_EVAL && record.trusted == kEval[i].trusted && record.string &&
                  strcmp(record.source, kEval[i].source) == 0 && record.realm == ctx,
              "can compile: eval asks once, with the string it will compile and whether an object stood for it");
    }
    record = (CanCompile){.how = COMPILE_NO};
    check(host_autoinit_says(ctx, "var p={};''+eval(5)+eval(null)+eval()+(eval(p)===p)+eval(...[])",
                             "5nullundefinedtrueundefined") && record.calls == 0,
          "can compile: eval of what is no code asks nothing");
    check(host_autoinit_says(ctx, "var e=O.eval;''+(function(eval){return eval('1',2)})((a,b)=>a+b)", "12") && record.calls == 0,
          "can compile: a call of something else named eval asks nothing");
    for (size_t i = 0; i < sizeof(kKin) / sizeof(kKin[0]); i++) {
        char call[300];
        record = (CanCompile){.how = COMPILE_YES};
        snprintf(call, sizeof(call), "typeof (%s)('a',{code:'b'},{code:'return 1'})", kKin[i].maker);
        check(host_autoinit_says(ctx, call, "function") && record.calls == 1 && record.kind == JS_HOST_COMPILE_FUNCTION &&
                  !record.trusted && record.string && strcmp(record.source, kKin[i].source) == 0,
              "can compile: a constructor of the Function kin asks once, with the whole function, trusted never");
        record = (CanCompile){.how = COMPILE_NO};
        snprintf(call, sizeof(call), "try{(%s)('return 1');'compiled'}catch(e){e.name+' '+e.message}", kKin[i].maker);
        check(host_autoinit_says(ctx, call, "RangeError not compiled") && record.calls == 1,
              "can compile: refused, the callback's error is the constructor's");
    }
    record = (CanCompile){.how = COMPILE_YES};
    check(host_autoinit_says(ctx, "typeof Function()", "function") && record.calls == 1 &&
              strcmp(record.source, "(function anonymous(\n) {\n\n})") == 0,
          "can compile: Function with no arguments is asked about too");
    /* A refusal comes before the parse, and nothing has run. */
    static const char *const kRefused[] = {
        "var ran=0;try{eval('ran=1');'c'}catch(e){e.name+ran}",
        "var ran=0;try{(0,eval)('ran=1');'c'}catch(e){e.name+ran}",
        "var ran=0;try{eval(...['ran=1']);'c'}catch(e){e.name+ran}",
        "var ran=0;try{eval({code:'ran=1'});'c'}catch(e){e.name+ran}",
        "var ran=0;try{eval('}{');'c'}catch(e){e.name+ran}",
        "var ran=0;try{Function('}{');'c'}catch(e){e.name+ran}",
        "var ran=0;try{Function({toString(){ran=0;return '('}},'');'c'}catch(e){e.name+ran}",
    };
    for (size_t i = 0; i < sizeof(kRefused) / sizeof(kRefused[0]); i++) {
        record = (CanCompile){.how = COMPILE_NO};
        check(host_autoinit_says(ctx, kRefused[i], "RangeError0") && record.calls == 1,
              "can compile: refused, the callback's error is what is thrown, a syntax error or not, and nothing ran");
    }
    /* The realm is the function's own, whoever calls it. */
    record = (CanCompile){.how = COMPILE_YES};
    check(host_autoinit_says(ctx, "''+O.eval('typeof O')", "undefined") && record.realm == other,
          "can compile: another realm's eval asks in its own realm");
    record = (CanCompile){.how = COMPILE_YES};
    check(host_autoinit_says(ctx, "''+O.Function('return typeof O')()", "undefined") && record.realm == other,
          "can compile: and its Function constructor");
    /* The callback runs script: itself eval and Function, once and with no
     * end; what was eval's argument changed under it; a collection when the
     * engine alone holds the source. */
    record = (CanCompile){.how = COMPILE_NEST};
    check(host_autoinit_says(ctx, "inner=0;''+eval('6*7')+Function('return inner')()", "421") && record.calls == 4,
          "can compile: a callback that compiles is asked again, and the outer string then compiles");
    record = (CanCompile){.how = COMPILE_ENDLESS};
    check(host_autoinit_says(ctx, "try{eval('1');'compiled'}catch(e){e.name+': '+e.message}", "RangeError: stack overflow") && record.calls > 4,
          "can compile: one that compiles without end is stopped by the engine's own stack check");
    record = (CanCompile){.how = COMPILE_ENDLESS};
    check(host_autoinit_says(ctx, "try{Function('1');'compiled'}catch(e){e.name+': '+e.message}", "RangeError: stack overflow"),
          "can compile: from the Function constructor too");
    record = (CanCompile){.how = COMPILE_SCRIPT, .script = "globalThis.s='\"after\"';0"};
    check(host_autoinit_says(ctx, "globalThis.s='\"be'+'fore\"';eval(s)+eval(...[s])+s", "beforeafter\"after\""),
          "can compile: the string asked about is the one compiled, whatever the callback did to where it came from");
    record = (CanCompile){.how = COMPILE_SCRIPT, .script = "globalThis.seen=typeof hidden;0"};
    check(host_autoinit_says(ctx, "(function(){var hidden=3;return eval('hidden')+seen})()", "3undefined"),
          "can compile: a direct eval's source sees the caller's variables, and the callback does not");
    record = (CanCompile){.how = COMPILE_COLLECT};
    check(host_autoinit_says(ctx, "''+eval('6'+'*7'.slice(0))+(0,eval)(['6','7'].join('+'))+"
                                  "eval({get code(){return ['7','7'].join('*')}})+Function('return '+[8].join())()",
                             "4213498") && record.calls == 4,
          "can compile: a collection inside the callback leaves the source");

    record = (CanCompile){.how = COMPILE_NO};
    JS_SetHostCanCompile(engine, NULL, NULL);
    check(host_autoinit_says(ctx, kUse, "234567undefined") && record.calls == 0,
          "can compile: with the callback taken away nothing is asked");
    JS_SetHostCodeForEval(engine, NULL, NULL);
    JS_FreeContext(other);
    JS_FreeContext(ctx);
    JS_FreeRuntime(engine);
}

/* A SCRIPT COMPILED UNDER A NUMBER (`js 1` compiles a file named 1 under
 * its name): the engine keeps an integer name as a tagged atom, which has
 * no string of its own, and an Error's stack, its frames and the outcome
 * name the script by the number in either dialect. */
static void numeric_name_cases(void)
{
    static const char *const kNames[] = {"123", "0"};
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JS_SetScriptAddressHandler(context, error_stack_address, NULL);
    for (int dialect = 0; dialect < 2; dialect++) {
        check(JS_SetErrorDialect(context, dialect ? JS_ERROR_DIALECT_V8 : JS_ERROR_DIALECT_DEFAULT) == 0,
              "a numeric name's dialect");
        for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); i++) {
            char source[256], place[32];
            snprintf(place, sizeof(place), "(%s:3:", kNames[i]);
            snprintf(source, sizeof(source),
                     "function f(){return new Error('x').stack}\n var s=f();"
                     "if(s.indexOf('%s:2:')<0)throw Error('stack: '+s);\nnull.x", kNames[i]);
            check(os64_js_run(runtime, source, strlen(source), kNames[i], &outcome) == OS64_JS_EXCEPTION &&
                  strstr(outcome.message, "stack:") == NULL && strstr(outcome.stack_trace, place) != NULL &&
                  strcmp(outcome.source_name, kNames[i]) == 0,
                  "a script compiled under a number: its stack, then an engine error, name the number");
        }
    }
    JS_SetScriptAddressHandler(context, NULL, NULL);
    os64_js_destroy(runtime);
}

/* V8'S EDGES (libjs patches 0054 and 0055, CHROME_LIKE.md § 5 CL.11 and
 * CL.12), each in Chrome 159's words (the kit's
 * chrome-like/d5/chrome_batch2b_g5.txt): JSON that begins with a literal
 * and goes on, a first line whose name or message is a primitive that is
 * not a string, and captureStackTrace given a proxy. */
static void v8_edge_cases(void)
{
    static const struct { const char *json, *said; } kJson[] = {
        {"truex", "SyntaxError: Unexpected non-whitespace character after JSON at position 4 (line 1 column 5)"},
        {"[truex]", "SyntaxError: Expected ',' or ']' after array element in JSON at position 5 (line 1 column 6)"},
        {" \\n truex", "SyntaxError: Unexpected non-whitespace character after JSON at position 7 (line 2 column 6)"},
        {"nullx", "SyntaxError: Unexpected non-whitespace character after JSON at position 4 (line 1 column 5)"},
        {"falsey", "SyntaxError: Unexpected non-whitespace character after JSON at position 5 (line 1 column 6)"},
        {"{\"a\":truex}", "SyntaxError: Expected ',' or '}' after property value in JSON at position 9 (line 1 column 10)"},
        {"true1", "SyntaxError: Unexpected non-whitespace character after JSON at position 4 (line 1 column 5)"},
        {"truefalse", "SyntaxError: Unexpected non-whitespace character after JSON at position 4 (line 1 column 5)"},
        {"[1,truex]", "SyntaxError: Expected ',' or ']' after array element in JSON at position 7 (line 1 column 8)"},
        {"tru", "SyntaxError: Unexpected end of JSON input"},
        {"trux", "SyntaxError: Unexpected token 'x', \"trux\" is not valid JSON"},
        {"[trux]", "SyntaxError: Unexpected token 'x', \"[trux]\" is not valid JSON"},
    };
    static const struct { const char *name, *said; } kNames[] = {
        {"5", "5: m"}, {"true", "true: m"}, {"false", "false: m"}, {"null", "null: m"},
        {"undefined", "Error: m"}, {"-0", "0: m"}, {"1.5", "1.5: m"}, {"NaN", "NaN: m"},
        {"1n", "1: m"}, {"''", "m"},
        /* an object's text only its own code gives: the fallback, DEBTS.md */
        {"{toString(){return 'TS'}}", "Error: m"},
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for its edges");
    for (size_t i = 0; i < sizeof(kJson) / sizeof(kJson[0]); i++) {
        char source[256];
        snprintf(source, sizeof(source), "try{JSON.parse('%s');return 'parsed'}catch(e){return e.name+': '+e.message}",
                 kJson[i].json);
        check(dialect_says(runtime, source, kJson[i].said), "v8: JSON's words where a literal goes on, as Chrome's");
    }
    for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); i++) {
        char source[256];
        snprintf(source, sizeof(source), "var e=new Error('m');e.name=%s;return e.stack.split('\\n')[0]", kNames[i].name);
        check(dialect_says(runtime, source, kNames[i].said), "v8: a primitive name is the first line's text, as Chrome's");
    }
    check(dialect_says(runtime, "var e={name:'N',message:5};Error.captureStackTrace(e);"
                                "var f={name:'N',message:true};Error.captureStackTrace(f);"
                                "return e.stack.split('\\n')[0]+'|'+f.stack.split('\\n')[0]",
                       "N: 5|N: true"),
          "v8: so is a primitive message");
    check(dialect_says(runtime, "var r=[];[new Proxy({},{}),new Proxy(function(){},{})].forEach(function(p){"
                                "try{Error.captureStackTrace(p);r.push('defined')}catch(e){r.push(e.name+': '+e.message)}"
                                "r.push('stack' in p)});return r.join()",
                       "TypeError: invalid_argument,false,TypeError: invalid_argument,false"),
          "v8: captureStackTrace refuses a proxy, as V8 takes a JSObject alone");
    os64_js_destroy(runtime);
}

/* CAPTURESTACKTRACE'S REFUSALS (libjs patch 0054, CHROME_LIKE.md § 5
 * CL.12), in Chrome 159's words (the kit's chrome-like/d5/
 * chrome_batch2b_r1.txt): the same for an Error.stackTraceLimit that is a
 * number, deleted or a string, and with constructorOpt absent, on the
 * stack or not: a proxy, an object that is not extensible, then an own
 * `stack` that is not configurable. One taken is a `stack` that is not
 * enumerable and is configurable, and reads undefined when the limit is no
 * number. (Chrome's is an accessor and ours a data property: DEBTS.md.) */
static void capture_refusal_cases(void)
{
    static const char *const kLimits[] = {"10", "'deleted'", "'3'"};
    static const char *const kOpts[] = {"'none'", "'on'", "'off'"};
    static const struct { const char *target, *numbered, *unnumbered; } kTargets[] = {
        {"Object.freeze({})",
         "TypeError: Cannot define property stack, object is not extensible ; none ; undefined", NULL},
        {"Object.preventExtensions({stack:1})",
         "TypeError: Cannot define property stack, object is not extensible ; true/true ; 1", NULL},
        {"Object.preventExtensions(Object.defineProperty({},'stack',{value:1,writable:true}))",
         "TypeError: Cannot define property stack, object is not extensible ; false/false ; 1", NULL},
        {"Object.defineProperty({},'stack',{value:1})",
         "TypeError: Cannot redefine property: stack ; false/false ; 1", NULL},
        {"Object.defineProperty({},'stack',{value:1,writable:true})",
         "TypeError: Cannot redefine property: stack ; false/false ; 1", NULL},
        {"Object.defineProperty({},'stack',{get:function(){return 'g'}})",
         "TypeError: Cannot redefine property: stack ; false/false ; g", NULL},
        {"new Proxy({},{})", "TypeError: invalid_argument ; none ; undefined", NULL},
        {"{}", "ok ; false/true ; Error", "ok ; false/true ; undefined"},
        {"new Error('e')", "ok ; false/true ; Error: e", "ok ; false/true ; undefined"},
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for captureStackTrace's refusals");
    check(execute_fixture(runtime,
          "globalThis.cst=function(limit,opt,target){var save=Error.stackTraceLimit,o=target(),r;"
          "if(limit==='deleted')delete Error.stackTraceLimit;else Error.stackTraceLimit=limit;"
          "try{Error.captureStackTrace(o,opt==='none'?undefined:opt==='on'?cstRun:Math.max);r='ok'}"
          "catch(e){r=e.name+': '+e.message}Error.stackTraceLimit=save;"
          "var d=Object.getOwnPropertyDescriptor(o,'stack');"
          "return r+' ; '+(d?d.enumerable+'/'+d.configurable:'none')+' ; '+"
          "(typeof o.stack=='string'?o.stack.split('\\n')[0]:String(o.stack))};"
          "globalThis.cstRun=function(l,o,t){return cst(l,o,t)};",
          &outcome) == OS64_JS_OK, "captureStackTrace's refusals' fixture");
    for (size_t l = 0; l < sizeof(kLimits) / sizeof(kLimits[0]); l++)
        for (size_t o = 0; o < sizeof(kOpts) / sizeof(kOpts[0]); o++)
            for (size_t t = 0; t < sizeof(kTargets) / sizeof(kTargets[0]); t++) {
                char source[512];
                snprintf(source, sizeof(source), "return cstRun(%s,%s,function(){return %s})",
                         kLimits[l], kOpts[o], kTargets[t].target);
                check(dialect_says(runtime, source,
                                   l == 0 || !kTargets[t].unnumbered ? kTargets[t].numbered
                                                                     : kTargets[t].unnumbered),
                      "v8: captureStackTrace refuses alike whatever the limit and constructorOpt, as Chrome");
            }
    os64_js_destroy(runtime);
}

/* A ROPE IS A STRING (libjs patches 0053 to 0055): a page that joins a
 * piece longer than 512 units to another makes a rope, which JS_IsString
 * calls a string and which is laid out unlike one. An error's name and
 * message, a function's name, a constructor's name and a Symbol.toStringTag
 * that are ropes are written whole, and say what the same text made flat
 * says; so does a rope made deep by a loop of joins. Each answer is
 * compared with the flat text's, and its head is read, so a rope written as
 * no name fails as surely as one read as a JSString. */
static void rope_cases(void)
{
    static const struct { const char *rope, *flat, *head; } kTexts[] = {
        {"'R'+big", "('R'+big).slice(0)", "Rxxx"},
        {"deep()", "deep().slice(0)", "dXXX"},
    };
    /* each returns what the text in `n` gives, with `h` its head */
    static const struct { const char *body, *what; bool v8_only; } kSites[] = {
        {"var e=new Error('m');e.message=n;return e.stack.split('\\n')[0]",
         "an Error's message that is a rope, through its stack", true},
        {"var e=new Error('m');e.name=n;return e.stack.split('\\n')[0]",
         "an Error's name that is a rope, through its stack", true},
        {"var o={name:n,message:n};Error.captureStackTrace(o);return o.stack.split('\\n')[0]",
         "a name and a message that are ropes, through captureStackTrace", true},
        {"var e=new Error('m');e.message=n;try{new e}catch(x){return x.message}",
         "an engine TypeError writing an Error whose message is a rope", true},
        {"function C(){}Object.defineProperty(C,'name',{value:n});try{new(new C)}catch(x){return x.message}",
         "an engine TypeError writing an object whose constructor's name is a rope", true},
        {"var o={toString:function(){return 'z'}};o[Symbol.toStringTag]=n;try{new o}catch(x){return x.message}",
         "an engine TypeError writing an object whose Symbol.toStringTag is a rope", true},
        {"var f=function(){return new Error('m').stack};Object.defineProperty(f,'name',{value:n});"
         "return f().split('\\n').filter(function(l){return l.indexOf('    at '+h)==0})[0]",
         "a frame whose function's name is a rope", false},
        {"try{new(Object.defineProperty(()=>1,'name',{value:n}))}catch(x){return x.message}",
         "an engine TypeError naming a function whose name is a rope", false},
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(execute_fixture(runtime,
          "globalThis.big='x'.repeat(600);"
          "globalThis.deep=function(){var s='d';for(var i=0;i<200;i++)s=s+(i%2?big:big.toUpperCase());return s};",
          &outcome) == OS64_JS_OK, "the ropes' fixture");
    for (int dialect = 0; dialect < 2; dialect++) {
        check(JS_SetErrorDialect(context, dialect ? JS_ERROR_DIALECT_V8 : JS_ERROR_DIALECT_DEFAULT) == 0,
              "a rope's dialect");
        for (size_t s = 0; s < sizeof(kSites) / sizeof(kSites[0]); s++) {
            if (kSites[s].v8_only && !dialect) continue;
            for (size_t t = 0; t < sizeof(kTexts) / sizeof(kTexts[0]); t++) {
                char source[1024];
                snprintf(source, sizeof(source),
                         "var h='%s';function at(n){%s}var r=at(%s),f=at(%s);"
                         "return [typeof r=='string'&&r===f,typeof r=='string'&&r.indexOf(h)>=0]",
                         kTexts[t].head, kSites[s].body, kTexts[t].rope, kTexts[t].flat);
                check(dialect_says(runtime, source, "true,true"), kSites[s].what);
            }
        }
    }
    os64_js_destroy(runtime);
}

/* A NUL IS A UNIT LIKE ANY OTHER (libjs patch 0054, CHROME_LIKE.md § 5
 * CL.12): under v8 the first line of `stack` holds an error's name and
 * message whole, a NUL included, through the property and through
 * captureStackTrace, and a frame's function name is written whole too;
 * the frames still follow the first line. Each answer is the first line as
 * JSON, its length, and whether every later line is a frame, from Chrome
 * 159's (the kit's chrome-like/d5/chrome_r2_nul.txt). */
static void nul_cases(void)
{
    static const struct { const char *body, *expected, *what; } kCases[] = {
        {"return J(new Error('a\\0b').stack)", "\"Error: a\\u0000b\" 10 true",
         "a message holding a NUL"},
        {"var e=new Error('m');e.name='N\\0x';return J(e.stack)", "\"N\\u0000x: m\" 6 true",
         "a name holding a NUL"},
        {"var e=new Error('a\\0b');e.name='N\\0x';return J(e.stack)", "\"N\\u0000x: a\\u0000b\" 8 true",
         "a name and a message holding a NUL"},
        {"return J(new TypeError('\\0').stack)", "\"TypeError: \\u0000\" 12 true",
         "a message that is a NUL alone"},
        {"var e=new Error('');e.name='\\0';return J(e.stack)", "\"\\u0000\" 1 true",
         "a name that is a NUL alone, the message empty"},
        {"var o={name:'N\\0x',message:'a\\0b'};Error.captureStackTrace(o);return J(o.stack)",
         "\"N\\u0000x: a\\u0000b\" 8 true", "both through captureStackTrace"},
        {"var o={message:'a\\0b'};Error.captureStackTrace(o);return J(o.stack)",
         "\"Error: a\\u0000b\" 10 true", "a message through captureStackTrace"},
        {"var o={name:'N\\0x'};Error.captureStackTrace(o);return J(o.stack)",
         "\"N\\u0000x\" 3 true", "a name through captureStackTrace"},
        {"var o=new Error('a\\0b');Error.captureStackTrace(o);return J(o.stack)",
         "\"Error: a\\u0000b\" 10 true", "an Error through captureStackTrace"},
        {"var h={['f\\0g']:function(){return new Error('e').stack}};"
         "return JSON.stringify(h['f\\0g']().split('\\n')[1].replace(/ \\(.*\\)$/,''))",
         "\"    at f\\u0000g\"", "a frame whose function's name holds a NUL"},
        {"var h={['f\\0g']:function(){return inner()}};function inner(){return new Error('e').stack}"
         "var l=h['f\\0g']().split('\\n');return l.length>3&&JSON.stringify(l[2].replace(/ \\(.*\\)$/,''))",
         "\"    at f\\u0000g\"", "a frame holding a NUL, and the frame below it"},
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(execute_fixture(runtime,
          "globalThis.J=function(s){var l=s.split('\\n');return JSON.stringify(l[0])+' '+l[0].length+' '+"
          "(l.length>1&&l.slice(1).every(function(x){return x.indexOf('    at ')==0}))};",
          &outcome) == OS64_JS_OK, "the NULs' fixture");
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the NULs' dialect");
    for (size_t c = 0; c < sizeof(kCases) / sizeof(kCases[0]); c++)
        check(dialect_says(runtime, kCases[c].body, kCases[c].expected), kCases[c].what);
    os64_js_destroy(runtime);
}

/* THE HOST'S ADDRESS IS READ BACK AS GIVEN (libjs patch 0054): a v8
 * stack's frames wait for the first read in an escaped form, in which a
 * C0 is an escape, so an address holding the bytes C0 80, or a lone C0,
 * is still the host's bytes at the read: a frame's place under v8 is the
 * text the default dialect shows for it. */
static const char *escape_address(void *opaque, const char *name)
{
    return strcmp(name, "runtime-fixture.js") == 0 ? (const char *)opaque : NULL;
}

static void address_escape_cases(void)
{
    static const char *const kAddresses[] = {"https://a.test/x\xc0\x80y.js", "https://a.test/x\xc0y.js",
                                             "https://a.test/\xc0\xc0\x81\xc0"};
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(execute_fixture(runtime,
          "globalThis.place=function(){var l=(function f(){return new Error('e')})().stack.split('\\n');"
          "for(var i=0;i<l.length;i++){var m=/^    at f \\((.*):\\d+:\\d+\\)$/.exec(l[i]);if(m)return m[1]}return 'none'};",
          &outcome) == OS64_JS_OK, "the addresses' fixture");
    for (size_t a = 0; a < sizeof(kAddresses) / sizeof(kAddresses[0]); a++) {
        JS_SetScriptAddressHandler(context, escape_address, (void *)kAddresses[a]);
        check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_DEFAULT) == 0, "the address's default dialect");
        check(execute_fixture(runtime, "globalThis.shown=place()", &outcome) == OS64_JS_OK, "the default's place");
        check(dialect_says(runtime, "return shown!=='none'&&shown.indexOf('https://a.test/')==0", "true"),
              "the default dialect shows the host's address");
        check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the address's v8 dialect");
        check(dialect_says(runtime, "var p=place();return p===shown||JSON.stringify([p,shown])", "true"),
              "under v8 a frame's place is the host's address as the default shows it");
    }
    JS_SetScriptAddressHandler(context, NULL, NULL);
    os64_js_destroy(runtime);
}

/* WHAT AN UNREAD ERROR COSTS (libjs patch 0054, CHROME_LIKE.md § 5 CL.12):
 * errors of one class made the same way share their shapes in either
 * dialect, and under v8 an error never read holds Error.stackTraceLimit's
 * frames, whatever the stack's depth, in a buffer no larger than what was
 * written. The text written for a frame is shorter than the room a frame
 * is claimed, so a buffer kept at its claim holds more than the frames'
 * own text and their records. */
static size_t shape_count(JSContext *context)
{
    JSMemoryUsage usage;
    JS_ComputeMemoryUsage(JS_GetRuntime(context), &usage);
    return (size_t)usage.shape_count;
}

static size_t unread_error_bytes(os64_js_runtime_t *runtime, JSContext *context, int limit, int depth)
{
    os64_js_outcome_t outcome;
    char source[160];
    check(execute_fixture(runtime, "kept.length=0", &outcome) == OS64_JS_OK, "the kept errors let go");
    JS_RunGC(JS_GetRuntime(context));
    size_t before = os64_js_heap_bytes(runtime);
    snprintf(source, sizeof(source), "Error.stackTraceLimit=%d;for(var i=0;i<1000;i++)kept.push(deep(%d))", limit, depth);
    check(execute_fixture(runtime, source, &outcome) == OS64_JS_OK, "a thousand errors made and kept");
    JS_RunGC(JS_GetRuntime(context));
    return (os64_js_heap_bytes(runtime) - before) / 1000;
}

static void error_cost_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(execute_fixture(runtime, "globalThis.kept=new Array(2000).fill(0);kept.length=0;"
                                   "globalThis.deep=function(n){return n?deep(n-1):new Error('x')}", &outcome) == OS64_JS_OK,
          "the cost fixture");
    for (int v8 = 0; v8 < 2; v8++) {
        check(JS_SetErrorDialect(context, v8 ? JS_ERROR_DIALECT_V8 : JS_ERROR_DIALECT_DEFAULT) == 0, "the cost's dialect");
        check(execute_fixture(runtime, "kept.push(new Error('x'));try{null.x}catch(e){kept.push(e)}", &outcome) == OS64_JS_OK,
              "the first of each kind");
        size_t shapes = shape_count(context);
        check(execute_fixture(runtime, "for(var i=0;i<1000;i++){kept.push(new Error('x'));try{null.x}catch(e){kept.push(e)}}",
                              &outcome) == OS64_JS_OK, "a thousand of each kind");
        size_t grown = shape_count(context) - shapes;
        if (grown >= 8) fprintf(stderr, "error cost: %zu more shapes under %s\n", grown, v8 ? "v8" : "the default");
        check(grown < 8, "errors made the same way share their shapes");
    }
    /* The text 57 more frames write, from errors read for it. */
    check(execute_fixture(runtime, "Error.stackTraceLimit=60;var w=deep(60).stack.length;"
                                   "Error.stackTraceLimit=3;globalThis.wrote=w-deep(60).stack.length", &outcome) == OS64_JS_OK,
          "the frames' text measured");
    JSValue global = JS_GetGlobalObject(context), wrote_value = JS_GetPropertyStr(context, global, "wrote");
    int32_t wrote = 0;
    check(JS_ToInt32(context, &wrote, wrote_value) == 0 && wrote > 57 * 30, "57 frames write their text");
    JS_FreeValue(context, wrote_value);
    JS_FreeValue(context, global);
    size_t shallow = unread_error_bytes(runtime, context, 3, 3), deeper = unread_error_bytes(runtime, context, 3, 60);
    size_t wide = unread_error_bytes(runtime, context, 60, 60);
    /* a frame's record is a JSErrorFrame, at most 48 bytes */
    bool bounded = deeper <= shallow + 16 && wide <= deeper + (size_t)wrote + 57 * 48;
    if (!bounded)
        fprintf(stderr, "error cost: %zu bytes an error 3 deep, %zu 60 deep, %zu 60 deep at a limit of 60 (its text %d more)\n",
                shallow, deeper, wide, wrote);
    check(bounded, "under v8 an unread error holds the limit's frames, whatever the depth, and no more than was written");
    os64_js_destroy(runtime);
}

/* THE V8 DIALECT'S WORDS (libjs patch 0055, CHROME_LIKE.md § 5 CL.11): the
 * reference report's engine.errors probes, and three families the report
 * does not try, each in QuickJS's words under the default and V8's under
 * v8 (the report's where it has one). undefCall's callee expression is
 * V8's to print and yonder names the method (DEBTS.md). */
/* Symbol.dispose and Symbol.asyncDispose (libjs patch 0056, CHROME_LIKE.md
 * § 5 CL.31): well-known symbols as Chrome has them, in either dialect. */
static void symbol_dispose_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(dialect_says(runtime,
                       "return ['dispose','asyncDispose'].map(function(k){var d=Object.getOwnPropertyDescriptor(Symbol,k);"
                       "return typeof d.value+' '+d.value.description+' '+d.writable+d.enumerable+d.configurable"
                       "+' '+(Symbol.for(d.value.description)!==d.value)}).join('|')",
                       "symbol Symbol.dispose falsefalsefalse true|symbol Symbol.asyncDispose falsefalsefalse true"),
          "Symbol.dispose and Symbol.asyncDispose are well-known symbols");
    os64_js_destroy(runtime);
}

static JSValue legacy_caller_of(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc;
    return JS_GetLegacyFunctionCaller(ctx, argv[0]);
}

/* A sloppy function's caller (libjs patch 0057, CHROME_LIKE.md § 5 CL.32),
 * against what Chrome 159 answered (the kit's chrome-like/d5/
 * chrome_caller*.txt); the refusal in each dialect's words. */
static void legacy_caller_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue global = JS_GetGlobalObject(context);
    check(JS_SetPropertyStr(context, global, "callerOf", JS_NewCFunction(context, legacy_caller_of, "callerOf", 1)) >= 0,
          "the caller probe is installed");
    JS_FreeValue(context, global);
    static const char kCallers[] =
        "function f(){return callerOf(f)}"
        "function g2(){return f()}"
        "function g3(){'use strict';return f()}"
        "function g5(){return eval('f()')}"
        "function* g8(){yield f()}"
        "class C{m(){return f()}}"
        "var o={get x(){return f()}};"
        "return [typeof f(), g2()===g2, g3()===null, [1].map(function m(){return f()})[0].name,"
        "g5()===g5, callerOf(f)===null, [1].map(f)[0]===null, g8().next().value===g8, o.x===Object.getOwnPropertyDescriptor(o,'x').get,"
        "new C().m()===null, callerOf(Function('return 1'))===null].join()";
    check(dialect_says(runtime, kCallers, "function,true,true,m,true,true,true,true,true,true,true"),
          "a function's caller is the one V8 finds");
    static const char kRefused[] =
        "return [function(){'use strict'}, ()=>1, Math.max, function*(){}, ({m(){}}).m, class{}, function(){}.bind()]"
        ".map(function(x){try{callerOf(x);return 'none'}catch(e){return e.name+': '+e.message}}).join('|')";
    check(dialect_says(runtime, kRefused,
                       "TypeError: legacy caller is unavailable for this function|"
                       "TypeError: legacy caller is unavailable for this function|"
                       "TypeError: legacy caller requires an ordinary function|"
                       "TypeError: legacy caller requires an ordinary function|"
                       "TypeError: legacy caller is unavailable for this function|"
                       "TypeError: legacy caller is unavailable for this function|"
                       "TypeError: legacy caller requires an ordinary function"),
          "the default: what has no caller is refused in libjs's words");
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for the refusal");
    {
        char expected[1200] = "";
        static const char kPill[] = "TypeError: 'caller', 'callee', and 'arguments' properties may not be accessed on "
                                    "strict mode functions or the arguments objects for calls to them";
        for (int i = 0; i < 7; i++) {
            strcat(expected, kPill);
            if (i < 6) strcat(expected, "|");
        }
        check(dialect_says(runtime, kRefused, expected), "v8: what has no caller is refused in V8's words");
    }
    os64_js_destroy(runtime);
}

/* RegExp's legacy statics (libjs patch 0058, CHROME_LIKE.md § 5 CL.33):
 * the kit's chrome-like/d5/regexp.html, answered as Chrome 159 answered it
 * (chrome_regexp.txt), in a realm that installed them; one that did not
 * has none, and each realm keeps its own. */
static void regexp_legacy_cases(void)
{
    static const char kProbe[] =
        "var out=[];function t(n,f){try{out.push(n+' = '+JSON.stringify(f()))}catch(e){out.push(n+' ! '+e.nam"
        "e+': '+e.message)}}\nt('initial',function(){return [RegExp.$1,RegExp.input,RegExp.lastMatch,RegExp.l"
        "astParen,RegExp.leftContext,RegExp.rightContext]});\nt('desc lastMatch',function(){var d=Object.getO"
        "wnPropertyDescriptor(RegExp,'lastMatch');return [typeof d.get,typeof d.set,d.enumerable,d.configurab"
        "le,d.get.name,d.set&&d.set.name,d.get.length]});\nt('desc input',function(){var d=Object.getOwnPrope"
        "rtyDescriptor(RegExp,'input');return [typeof d.get,typeof d.set,d.get.name,d.set.name,d.get===Object"
        ".getOwnPropertyDescriptor(RegExp,'$_').get]});\nt('desc $1',function(){var d=Object.getOwnPropertyDe"
        "scriptor(RegExp,'$1');return [d.get.name,typeof d.set,d.set&&d.set.name]});\nt('match',function(){/("
        "a)(b)?(c)/.exec('xxacyy');return [RegExp.$1,RegExp.$2,RegExp.$3,RegExp.$4,RegExp.lastMatch,RegExp.la"
        "stParen,RegExp.leftContext,RegExp.rightContext,RegExp.input,RegExp['$_'],RegExp['$&'],RegExp['$+'],R"
        "egExp['$`'],RegExp[\"$'\"]]});\nt('fail keeps',function(){/zzz/.exec('abc');return [RegExp.$1,RegExp"
        ".input]});\nt('set input',function(){RegExp.input=5;return [RegExp.input,typeof RegExp.input,RegExp."
        "leftContext]});\nt('set lastMatch',function(){RegExp.lastMatch='q';return RegExp.lastMatch});\nt('st"
        "rict set lastMatch',function(){'use strict';RegExp.lastMatch='q';return RegExp.lastMatch});\nt('subc"
        "lass',function(){class R extends RegExp{};new R('(q)').exec('q');return [RegExp.$1,RegExp.input]});\n"
        "t('after subclass, plain',function(){/(w)/.exec('w');return RegExp.$1});\nt('getter on other this',f"
        "unction(){return Object.getOwnPropertyDescriptor(RegExp,'$1').get.call({})});\nt('inherited',functio"
        "n(){var C=function(){};Object.setPrototypeOf(C,RegExp);return C.$1});\nt('subclass static',function("
        "){class R2 extends RegExp{};return R2.$1});\nt('replace',function(){'abcabc'.replace(/(b)(c)/g,'x');"
        "return [RegExp.$1,RegExp.$2,RegExp.leftContext,RegExp.rightContext,RegExp.lastMatch]});\nt('test',fu"
        "nction(){/(t)e/.test('xtest');return [RegExp.$1,RegExp.rightContext]});\nt('str match g',function(){"
        "'a1b2'.match(/\\d/g);return [RegExp.lastMatch,RegExp.leftContext]});\nt('split',function(){'a,b'.spl"
        "it(/(,)/);return [RegExp.$1,RegExp.input]});\nt('many groups',function(){/(a)(b)(c)(d)(e)(f)(g)(h)(i"
        ")(j)(k)/.exec('abcdefghijk');return [RegExp.$9,RegExp.lastParen]});\nt('unicode',function(){/(é)/u.e"
        "xec('xéy');return [RegExp.$1,RegExp.leftContext]});\nt('compile subclass',function(){class R3 extend"
        "s RegExp{};var r=new R3('a');r.compile('b');return r.source});\nt('keys',function(){return Object.ge"
        "tOwnPropertyNames(RegExp).join()});\nglobalThis.said=out.join('\\n');";
    static const char kChrome[] =
        "initial = [\"\",\"\",\"\",\"\",\"\",\"\"]\ndesc lastMatch = [\"function\",\"function\",false,true,\""
        "get lastMatch\",\"set lastMatch\",0]\ndesc input = [\"function\",\"function\",\"get input\",\"set in"
        "put\",false]\ndesc $1 = [\"get $1\",\"function\",\"set $1\"]\nmatch = [\"a\",\"\",\"c\",\"\",\"ac\","
        "\"c\",\"xx\",\"yy\",\"xxacyy\",\"xxacyy\",\"ac\",\"c\",\"xx\",\"yy\"]\nfail keeps = [\"a\",\"xxacyy\""
        "]\nset input = [\"5\",\"string\",\"xx\"]\nset lastMatch = \"ac\"\nstrict set lastMatch = \"ac\"\nsub"
        "class = [\"q\",\"q\"]\nafter subclass, plain = \"w\"\ngetter on other this = \"w\"\ninherited = \"w\""
        "\nsubclass static = \"w\"\nreplace = [\"b\",\"c\",\"abca\",\"\",\"bc\"]\ntest = [\"t\",\"st\"]\nstr "
        "match g = [\"2\",\"a1b\"]\nsplit = [\",\",\"a,b\"]\nmany groups = [\"i\",\"k\"]\nunicode = [\"é\",\""
        "x\"]\ncompile subclass = \"b\"\nkeys = \"length,name,prototype,input,$_,lastMatch,$&,lastParen,$+,le"
        "ftContext,$`,rightContext,$',$1,$2,$3,$4,$5,$6,$7,$8,$9,escape\"";
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(dialect_says(runtime, "return typeof Object.getOwnPropertyDescriptor(RegExp,'$1')", "undefined"),
          "a realm that did not install the statics has none");
    check(JS_InstallLegacyRegExpStatics(context) == 0 && JS_InstallLegacyRegExpStatics(context) == 0,
          "the statics install, and a second install changes nothing");
    check(execute_fixture(runtime, kProbe, &outcome) == OS64_JS_OK, "the statics probe runs");
    JSValue global = JS_GetGlobalObject(context);
    JSValue said = JS_GetPropertyStr(context, global, "said");
    const char *text = JS_ToCString(context, said);
    check(text != NULL && strcmp(text, kChrome) == 0, "the statics answer as Chrome's do");
    if (text != NULL && strcmp(text, kChrome) != 0) fprintf(stderr, "statics said:\n%s\n", text);
    JS_FreeCString(context, text);
    JS_FreeValue(context, said);
    /* Another realm's regular expression records in its own realm, whoever
     * calls it (the kit's chrome_regexp_realm.txt, from an iframe). */
    os64_js_realm_t *other = NULL;
    JSContext *other_context = NULL;
    if (os64_js_realm_create(runtime, OS64_JS_ABI_ID, &other, &outcome) == OS64_JS_OK)
        other_context = os64_js_realm_context(other, OS64_JS_ABI_ID, &outcome);
    check(other_context != NULL && JS_InstallLegacyRegExpStatics(other_context) == 0, "a second realm installs its statics");
    if (other_context != NULL) {
        JSValue other_global = JS_GetGlobalObject(other_context);
        check(JS_SetPropertyStr(context, global, "F", other_global) >= 0, "the second realm is reachable");
        check(dialect_says(runtime,
                           "var out=[];/(a)/.exec('a');new F.RegExp('(z)').exec('z');"
                           "out.push('after other-realm exec: '+JSON.stringify([RegExp.$1,F.RegExp.$1]));"
                           "F.eval(\"/(q)/.exec('q')\");"
                           "out.push('after frame-script exec: '+JSON.stringify([RegExp.$1,F.RegExp.$1]));"
                           "'k'.replace(new F.RegExp('(k)'),'');"
                           "out.push('after replace with other-realm regexp: '+JSON.stringify([RegExp.$1,F.RegExp.$1]));"
                           "F.String.prototype.replace.call('m',/(m)/,'');"
                           "out.push('after other-realm replace with own regexp: '+JSON.stringify([RegExp.$1,F.RegExp.$1]));"
                           "return out.join('\\n')",
                           "after other-realm exec: [\"a\",\"z\"]\n"
        "after frame-script exec: [\"a\",\"q\"]\n"
        "after replace with other-realm regexp: [\"a\",\"k\"]\n"
        "after other-realm replace with own regexp: [\"m\",\"k\"]"),
              "each realm keeps the matches of its own regular expressions");
        /* A match is recorded in the realm of the exec that ran it, and a
         * method finding no callable exec matches in its own realm: which of
         * this realm's statics and the other's ("local", "frame") each match
         * wrote, as Chrome 159 answered with F an iframe (the kit's
         * chrome-like/d5/chrome_r2_regexp.txt). */
        static const struct { const char *call, *writes; } kWhose[] = {
            {"FP.exec.call(/(x)/,'x')", "frame"},
            {"FP.test.call(/(x)/,'x')", "local"},
            {"FP[Symbol.replace].call(/(x)/,'x','')", "local"},
            {"FP[Symbol.replace].call(/(x)/,'x','$1')", "local"},
            {"FP[Symbol.replace].call(/(x)/,'x',function(){return ''})", "local"},
            {"FP[Symbol.replace].call(/(x)/g,'x','')", "local"},
            {"FP[Symbol.match].call(/(x)/,'x')", "local"},
            {"FP[Symbol.match].call(/(x)/g,'x')", "local"},
            {"var it=FP[Symbol.matchAll].call(/(x)/g,'x');while(!it.next().done){}", "local"},
            {"FP[Symbol.search].call(/(x)/,'x')", "local"},
            {"FP[Symbol.split].call(/(x)/,'x')", "local"},
            {"F.String.prototype.replace.call('x',/(x)/,'')", "local"},
            {"F.String.prototype.replaceAll.call('x',/(x)/g,'')", "local"},
            {"F.String.prototype.match.call('x',/(x)/)", "local"},
            {"F.String.prototype.search.call('x',/(x)/)", "local"},
            {"F.String.prototype.split.call('x',/(x)/)", "local"},
            {"LP.exec.call(FR(),'x')", "local"},
            {"LP.test.call(FR(),'x')", "frame"},
            {"LP[Symbol.replace].call(FR(),'x','')", "frame"},
            {"LP[Symbol.replace].call(FR(),'x',function(){return ''})", "frame"},
            {"LP[Symbol.match].call(FR(),'x')", "frame"},
            {"LP[Symbol.match].call(FR('g'),'x')", "frame"},
            {"var it=LP[Symbol.matchAll].call(FR('g'),'x');while(!it.next().done){}", "frame"},
            {"LP[Symbol.search].call(FR(),'x')", "frame"},
            {"LP[Symbol.split].call(FR(),'x')", "frame"},
            {"'x'.replace(FR(),'')", "frame"},
            {"'x'.match(FR())", "frame"},
            {"'x'.replace(/(x)/,'')", "local"},
            {"FP[Symbol.replace].call(FR(),'x','')", "frame"},
            {"var r=FR();r.exec=LP.exec;FP[Symbol.replace].call(r,'x','')", "local"},
            {"var r=/(x)/;r.exec=FP.exec;LP[Symbol.replace].call(r,'x','')", "frame"},
            {"var r=/(x)/;r.exec=5;FP[Symbol.match].call(r,'x')", "frame"},
            {"var r=/(x)/;r.exec=5;FP[Symbol.replace].call(r,'x','')", "frame"},
            {"var r=/(x)/;r.exec=5;FP.test.call(r,'x')", "frame"},
            {"var r=FR();r.exec=5;LP[Symbol.match].call(r,'x')", "local"},
            {"var r=FR();r.exec=5;LP[Symbol.replace].call(r,'x','')", "local"},
            {"F.String.prototype.match.call('x','(x)')", "frame"},
            {"F.String.prototype.search.call('x','(x)')", "frame"},
            {"var it=F.String.prototype.matchAll.call('x','(x)');while(!it.next().done){}", "frame"},
            {"'x'.match('(x)')", "local"},
        };
        for (size_t i = 0; i < sizeof(kWhose) / sizeof(kWhose[0]); i++) {
            char source[1024];
            snprintf(source, sizeof(source),
                     "/(r)/.exec('r');F.eval(\"/(s)/.exec('s')\");"
                     "var FP=F.RegExp.prototype,LP=RegExp.prototype;"
                     "function FR(f){return new F.RegExp('(x)',f||'')}%s;"
                     "var a=RegExp.$1==='x',b=F.RegExp.$1==='x';"
                     "return a&&b?'both':a?'local':b?'frame':'neither'", kWhose[i].call);
            check(dialect_says(runtime, source, kWhose[i].writes),
                  "a match is recorded in the realm Chrome records it in");
        }
    }
    JS_FreeValue(context, global);
    os64_js_destroy(runtime);
}

/* THE JOIN'S CYCLE CHECK (patch 0067, CHROME_LIKE.md CL.41): the
 * frames-f3 kit's f318/f318_join.js with F a second realm and without its
 * console row and the two nests kJoinChrome leaves out, beside the answers
 * Chrome 159 gave it with F an iframe, under the v8 dialect, whose stack
 * overflow is V8's RangeError. */
static const char kJoinProbe[] =
    "(function () {\nvar rows = [];\nfunction row(k, f) {\nvar v;\ntry { v = f(); v = typeof v === 'strin"
    "g' ? JSON.stringify(v) : String(v); }\ncatch (e) { v = '!' + (e && e.name) + ': ' + (e && e.message)"
    "; }\nrows.push(k + ' = ' + v);\n}\nvar W = F;\nvar self = [1, 2]; self.push(self);\nrow('self join',"
    " function () { return self.join(); });\nrow('self join(\"-\")', function () { return self.join('-');"
    " });\nrow('self toString', function () { return self.toString(); });\nrow('self String()', function "
    "() { return String(self); });\nrow('self template', function () { return `${self}`; });\nrow('self +"
    " \"\"', function () { return self + ''; });\nrow('self toLocaleString', function () { return self.to"
    "LocaleString(); });\nvar front = []; front.push(front, 1);\nrow('self first join', function () { ret"
    "urn front.join(); });\nvar holes = [null, undefined, , 4]; holes.push(holes);\nrow('self with holes "
    "join', function () { return holes.join(); });\nrow('self join twice, same answer', function () { ret"
    "urn self.join() === self.join(); });\nvar n = [1, [2, [3]]]; n[1][1].push(n);\nrow('nested 3 deep jo"
    "in', function () { return n.join(); });\nrow('nested inner join', function () { return n[1][1].join("
    "); });\nvar a2 = [1], b2 = [2, a2]; a2.push(b2);\nrow('two arrays a.join', function () { return a2.j"
    "oin(); });\nrow('two arrays b.join', function () { return b2.join(); });\nvar x = [1];\nrow('shared,"
    " no cycle [x,x]', function () { return [x, x].join(); });\nrow('shared, no cycle [x,[x]]', function "
    "() { return [x, [x]].join(); });\nrow('shared, no cycle [x,[x,[x]]]', function () { return [x, [x, ["
    "x]]].join('|'); });\nvar r1 = [1]; r1.push({toString: function () { return 'T(' + r1.join('-') + ')'"
    "; }});\nrow('element toString joins the array', function () { return r1.join(); });\nvar r2 = [1], r"
    "2b = [r2]; r2.push({toString: function () { return 'T(' + r2b.join() + ')'; }});\nrow('element toStr"
    "ing joins an array holding it', function () { return r2.join(); });\nvar r3 = [1]; r3.push({toString"
    ": function () { return 'T(' + String(r3) + ')'; }});\nrow('element toString String()s the array', fu"
    "nction () { return r3.join(); });\nvar r4 = [1, 2]; var inner4;\nObject.defineProperty(r4, 0, {get: "
    "function () { inner4 = r4.join('+'); return 'g'; }});\nrow('join in own index getter, outer', functi"
    "on () { return r4.join(); });\nrow('join in own index getter, inner', function () { return inner4; }"
    ");\nvar r5 = [7]; var lenReads = 0, idxReads = 0;\nvar o5 = {get length() { lenReads++; return 2; }}"
    ";\nObject.defineProperty(o5, 0, {get: function () { idxReads++; return 'z'; }});\nObject.definePrope"
    "rty(o5, 1, {get: function () { idxReads++; return {toString: function () { return 'I(' + Array.proto"
    "type.join.call(o5, sep5) + ')'; }}; }});\nvar sepReads = 0, sep5 = {toString: function () { sepReads"
    "++; return ';'; }};\nrow('re-entry on array-like, result', function () { return Array.prototype.join"
    ".call(o5, sep5); });\nrow('re-entry on array-like, length reads', function () { return lenReads; });"
    "\nrow('re-entry on array-like, index reads', function () { return idxReads; });\nrow('re-entry on ar"
    "ray-like, separator reads', function () { return sepReads; });\nvar depth6 = 0, a6 = [1, 2];\nvar se"
    "p6 = {toString: function () { depth6++; if (depth6 > 4) return 'stop'; return '<' + a6.join(sep6) + "
    "'>'; }};\nrow('separator toString joins the array, result', function () { return a6.join(sep6); });"
    "\nrow('separator toString joins the array, depth', function () { return depth6; });\nvar throwNow = "
    "true, t1 = [1, {toString: function () { if (throwNow) throw new Error('t'); return 'ok'; }}];\nrow('"
    "throwing element, first', function () { return t1.join(); });\nthrowNow = false;\nrow('throwing elem"
    "ent, after', function () { return t1.join(); });\nthrowNow = true;\nvar t2in = [1, t1], t2out = [0, "
    "t2in];\nrow('throw two deep, first', function () { return t2out.join(); });\nthrowNow = false;\nrow("
    "'throw two deep, inner after', function () { return t2in.join(); });\nrow('throw two deep, outer aft"
    "er', function () { return t2out.join(); });\nvar t3 = [1]; var t3n = 0;\nt3.push({toString: function"
    " () { t3n++; if (t3n === 1) { try { t3.join(); } catch (e) {} throw new Error('t3'); } return 'T3:' "
    "+ t3.join(); }});\nrow('throw after an inner join, first', function () { return t3.join(); });\nrow("
    "'throw after an inner join, after', function () { return t3.join(); });\nvar t4 = [1]; t4.push(t4); "
    "var t4thrown = false;\nt4.push({toString: function () { if (!t4thrown) { t4thrown = true; throw new "
    "RangeError('t4'); } return 'k'; }});\nrow('cyclic and throwing, first', function () { return t4.join"
    "(); });\nrow('cyclic and throwing, after', function () { return t4.join(); });\nvar l1 = [{toLocaleS"
    "tring: function () { return 'L[' + l1.join() + ']'; }}];\nrow('toLocaleString element joins', functi"
    "on () { return l1.toLocaleString(); });\nvar l2 = [{toString: function () { return 'S[' + l2.toLocal"
    "eString() + ']'; }, toLocaleString: function () { return 'l'; }}];\nrow('join element toLocaleString"
    "s', function () { return l2.join(); });\nvar j1 = [1, 2]; j1.join = function () { return 'J'; };\nro"
    "w('own join replaced, String()', function () { return String(j1); });\nvar j2 = [1, 2]; j2.join = 5;"
    "\nrow('own join not callable, String()', function () { return String(j2); });\nvar j3 = [1]; j3.push"
    "(j3); j3.join = function () { return 'J3:' + Array.prototype.join.call(this); };\nrow('own join wrap"
    "s join on a cycle', function () { return String(j3); });\nvar al = {length: 2, 0: 'x'}; al[1] = al; "
    "al.toString = function () { return Array.prototype.join.call(this); };\nrow('array-like holding itse"
    "lf', function () { return Array.prototype.join.call(al); });\nvar pa = [1], pp = new Proxy(pa, {}); "
    "pa.push(pp);\nrow('array holding a Proxy of itself', function () { return pa.join(); });\nrow('the P"
    "roxy joined', function () { return pp.join(); });\nrow('string receiver', function () { return Array"
    ".prototype.join.call('abc'); });\nvar c1 = [1], c1b = new W.Array(); c1b.push(2, c1); c1.push(c1b);"
    "\nrow('cross-realm two arrays, ours', function () { return c1.join(); });\nrow('cross-realm two arra"
    "ys, theirs', function () { return c1b.join(); });\nvar cr = []; var crReads = 0;\nObject.definePrope"
    "rty(cr, 0, {get: function () { crReads++; return cr; }, configurable: true}); cr.length = 1;\nrow('s"
    "elf via our join, result', function () { crReads = 0; return Array.prototype.join.call(cr); });\nrow"
    "('self via our join, index reads', function () { return crReads; });\nrow('self via their join, resu"
    "lt', function () { crReads = 0; return W.Array.prototype.join.call(cr); });\nrow('self via their joi"
    "n, index reads', function () { return crReads; });\nvar cw = new W.Array(); cw.push(cw);\nrow('their"
    " self-array, our join', function () { return Array.prototype.join.call(cw); });\nrow('their self-arr"
    "ay, String()', function () { return String(cw); });\nvar ta = new Uint8Array([1, 2]);\nrow('typed jo"
    "in', function () { return ta.join(); });\nvar td = 0, saved = Number.prototype.toLocaleString;\nNumb"
    "er.prototype.toLocaleString = function () { td++; if (td > 4) return 'stop'; return 'n(' + ta.toLoca"
    "leString() + ')'; };\nrow('typed toLocaleString re-entered by Number, result', function () { td = 0;"
    " return ta.toLocaleString(); });\nrow('typed toLocaleString re-entered by Number, depth', function ("
    ") { return td; });\nrow('Array toLocaleString on typed re-entered, result', function () { td = 0; re"
    "turn Array.prototype.toLocaleString.call(ta); });\nrow('Array toLocaleString on typed re-entered, de"
    "pth', function () { return td; });\nvar na = [1, 2];\nNumber.prototype.toLocaleString = function () "
    "{ td++; if (td > 4) return 'stop'; return 'n(' + na.toLocaleString() + ')'; };\nrow('Array toLocaleS"
    "tring re-entered by Number, result', function () { td = 0; return na.toLocaleString(); });\nrow('Arr"
    "ay toLocaleString re-entered by Number, depth', function () { return td; });\nNumber.prototype.toLoc"
    "aleString = saved;\nvar tsd = 0, tsep = {toString: function () { tsd++; if (tsd > 4) return 'stop'; "
    "return '<' + ta.join(tsep) + '>'; }};\nrow('typed separator re-enters, result', function () { return"
    " ta.join(tsep); });\nrow('typed separator re-enters, depth', function () { return tsd; });\nfunction"
    " deep(d) { var top = [0], cur = top; for (var i = 0; i < d; i++) { var nx = [i]; cur.push(nx); cur ="
    " nx; } return top; }\n[100, 1000, 100000].forEach(function (d) {\nvar arr = deep(d);\nr"
    "ow('nested ' + d + ' no cycle, length', function () { return arr.join().length; });\n});\nvar dc = d"
    "eep(1000), dcl = dc; while (dcl.length > 1) dcl = dcl[1]; dcl.push(dc);\nrow('nested 1000 with cycle"
    " at the bottom, length', function () { return dc.join().length; });\nrows.push('DONE');\nglobalThis."
    "said = rows.join('\\n');\n})();";
/* The kit's chrome_f318_join.txt but for three rows: the console's, which
 * the console page holds, and the nests 3,000 and 10,000 deep, where the
 * answer is the stack's and not the join's (V8's stack holds the first and
 * not the second; QuickJS's frames are a different size in each build
 * here, so no one budget gives both builds Chrome's answer at both, CL.41). */
static const char kJoinChrome[] =
    "self join = \"1,2,\"\nself join(\"-\") = \"1-2-\"\nself toString = \"1,2,\"\nself String() = \"1,2,"
    "\"\nself template = \"1,2,\"\nself + \"\" = \"1,2,\"\nself toLocaleString = \"1,2,\"\nself first joi"
    "n = \",1\"\nself with holes join = \",,,4,\"\nself join twice, same answer = true\nnested 3 deep joi"
    "n = \"1,2,3,\"\nnested inner join = \"3,1,2,\"\ntwo arrays a.join = \"1,2,\"\ntwo arrays b.join = \""
    "2,1,\"\nshared, no cycle [x,x] = \"1,1\"\nshared, no cycle [x,[x]] = \"1,1\"\nshared, no cycle [x,[x"
    ",[x]]] = \"1|1,1\"\nelement toString joins the array = \"1,T()\"\nelement toString joins an array ho"
    "lding it = \"1,T()\"\nelement toString String()s the array = \"1,T()\"\njoin in own index getter, ou"
    "ter = \"g,2\"\njoin in own index getter, inner = \"\"\nre-entry on array-like, result = \"z;I()\"\nr"
    "e-entry on array-like, length reads = 2\nre-entry on array-like, index reads = 2\nre-entry on array-"
    "like, separator reads = 2\nseparator toString joins the array, result = \"1<1<1<1<1stop2>2>2>2>2\"\n"
    "separator toString joins the array, depth = 5\nthrowing element, first = !Error: t\nthrowing element"
    ", after = \"1,ok\"\nthrow two deep, first = !Error: t\nthrow two deep, inner after = \"1,1,ok\"\nthr"
    "ow two deep, outer after = \"0,1,1,ok\"\nthrow after an inner join, first = !Error: t3\nthrow after "
    "an inner join, after = \"1,T3:\"\ncyclic and throwing, first = !RangeError: t4\ncyclic and throwing,"
    " after = \"1,,k\"\ntoLocaleString element joins = \"L[]\"\njoin element toLocaleStrings = \"S[]\"\no"
    "wn join replaced, String() = \"J\"\nown join not callable, String() = \"[object Array]\"\nown join w"
    "raps join on a cycle = \"J3:1,J3:\"\narray-like holding itself = \"x,\"\narray holding a Proxy of it"
    "self = \"1,1,\"\nthe Proxy joined = \"1,\"\nstring receiver = \"a,b,c\"\ncross-realm two arrays, our"
    "s = \"1,2,\"\ncross-realm two arrays, theirs = \"2,1,\"\nself via our join, result = \"\"\nself via "
    "our join, index reads = 1\nself via their join, result = \"\"\nself via their join, index reads = 2"
    "\ntheir self-array, our join = \"\"\ntheir self-array, String() = \"\"\ntyped join = \"1,2\"\ntyped "
    "toLocaleString re-entered by Number, result = \"n(),n()\"\ntyped toLocaleString re-entered by Number"
    ", depth = 2\nArray toLocaleString on typed re-entered, result = \"n(),n()\"\nArray toLocaleString on"
    " typed re-entered, depth = 2\nArray toLocaleString re-entered by Number, result = \"n(),n()\"\nArray"
    " toLocaleString re-entered by Number, depth = 2\ntyped separator re-enters, result = \"1<1<1<1<1stop"
    "2>2>2>2>2\"\ntyped separator re-enters, depth = 5\nnested 100 no cycle, length = 291\nnested 1000 no"
    " cycle, length = 3891\nnested 100000 no cycle, length = !RangeError: Maximum call s"
    "tack size exceeded\nnested 1000 with cycle at the bottom, length = 3892\nDONE";

/* What each element's toLocaleString is given and how the two
 * toLocaleStrings read, as Chrome 159 answers (the frames-f3 kit's
 * chrome_f318_tls.txt): the locales and the options, two arguments
 * whatever the caller passed, to an Array's elements and a typed array's
 * alike. These rows hold in a realm with Intl or without it. */
static const char kJoinLocaleProbe[] =
    "var rows=[];function row(k,f){var v;try{v=f();v=typeof v==='string'?JSON.stringify(v):String(v)}"
    "catch(e){v='!'+(e&&e.name)+': '+(e&&e.message)}rows.push(k+' = '+v)}"
    "function argc(){return{toLocaleString:function(){return arguments.length+':'+"
    "[].map.call(arguments,function(a){return typeof a}).join('/')}}}"
    "function typed(){var s=Number.prototype.toLocaleString;Number.prototype.toLocaleString=argc().toLocaleString;"
    "try{return Uint8Array.prototype.toLocaleString.apply(new Uint8Array([1]),arguments)}"
    "finally{Number.prototype.toLocaleString=s}}"
    "row('arguments, none',function(){return[argc()].toLocaleString()});"
    "row('arguments, one',function(){return[argc()].toLocaleString('de')});"
    "row('arguments, two',function(){return[argc()].toLocaleString('de',{})});"
    "row('arguments, three',function(){return[argc()].toLocaleString('de',{},3)});"
    "row('typed arguments, none',function(){return typed()});"
    "row('typed arguments, three',function(){return typed('de',{},3)});"
    "row('not callable',function(){return[{toLocaleString:5}].toLocaleString()});"
    "row('not callable, others',function(){var w=[];['s',{},null,undefined].forEach(function(f){"
    "try{[{toLocaleString:f}].toLocaleString()}catch(e){w.push(e.name+': '+e.message)}});"
    "var s=Number.prototype.toLocaleString;Number.prototype.toLocaleString=5;"
    "try{new Uint8Array([1]).toLocaleString()}catch(e){w.push(e.name+': '+e.message)}"
    "finally{Number.prototype.toLocaleString=s}return w.join(' ; ')});"
    "row('holes',function(){return[1,,null,undefined,2].toLocaleString()});"
    "row('length and name',function(){var f=Array.prototype.toLocaleString;return f.length+' '+f.name});"
    "row('typed length and name',function(){var f=Object.getPrototypeOf(Uint8Array.prototype).toLocaleString;"
    "return f.length+' '+f.name});"
    "row('re-entry on array-like, result and reads',function(){var len=0,idx=0,o={get length(){len++;return 2}};"
    "Object.defineProperty(o,0,{get:function(){idx++;return{toLocaleString:function(){"
    "return 'I('+Array.prototype.toLocaleString.call(o)+')'}}}});"
    "Object.defineProperty(o,1,{get:function(){idx++;return 'z'}});"
    "return Array.prototype.toLocaleString.call(o)+' len '+len+' idx '+idx});"
    "row('element toLocaleString getter reads',function(){var n=0,e={};Object.defineProperty(e,'toLocaleString',"
    "{get:function(){n++;return function(){return 'e'}}});return[e,e].toLocaleString()+' '+n});"
    "row('primitive this, strict',function(){var s=Number.prototype.toLocaleString;"
    "Number.prototype.toLocaleString=function(){'use strict';return typeof this};"
    "try{return[5].toLocaleString()}finally{Number.prototype.toLocaleString=s}});"
    "globalThis.said=rows.join('\\n')";
static const char kJoinLocaleChrome[] =
    "arguments, none = \"2:undefined/undefined\"\narguments, one = \"2:string/undefined\"\n"
    "arguments, two = \"2:string/object\"\narguments, three = \"2:string/object\"\n"
    "typed arguments, none = \"2:undefined/undefined\"\ntyped arguments, three = \"2:string/object\"\n"
    "not callable = !TypeError: number 5 is not a function\n"
    "not callable, others = \"TypeError: string \\\"s\\\" is not a function ; TypeError: object is not a function ; "
    "TypeError: object null is not a function ; TypeError: undefined is not a function ; "
    "TypeError: number 5 is not a function\"\nholes = \"1,,,,2\"\n"
    "length and name = \"0 toLocaleString\"\ntyped length and name = \"0 toLocaleString\"\n"
    "re-entry on array-like, result and reads = \"I(),z len 2 idx 2\"\n"
    "element toLocaleString getter reads = \"e,e 2\"\nprimitive this, strict = \"number\"";
/* And with Intl installed, what Intl does with what it is given, an
 * Array's elements and a typed array's alike (the same capture). */
static const char kJoinIntlProbe[] =
    "var o={style:'currency',currency:'EUR'},n=0,t=0,c={get style(){n++;return 'decimal'}},"
    "d={get style(){t++;return 'decimal'}};[1,2,3].toLocaleString('en',c);new Uint8Array([1,2,3]).toLocaleString('en',d);"
    "globalThis.said=[[1234.5].toLocaleString('en',o),new Float64Array([1234.5]).toLocaleString('en',o),"
    "new BigInt64Array([12345n]).toLocaleString('en',o),[12345n].toLocaleString('en',o),"
    "[1234.5,new Date(0),null,'x'].toLocaleString('en-US',{timeZone:'UTC'}),n,t].join(' ; ')";
static const char kJoinIntlChrome[] =
    "\xe2\x82\xac" "1,234.50 ; \xe2\x82\xac" "1,234.50 ; \xe2\x82\xac" "12,345.00 ; \xe2\x82\xac" "12,345.00 ; "
    "1,234.5,1/1/1970, 12:00:00 AM,,x ; 3 ; 3";

/* A runtime for the join's cases: room for a 100,000-deep nest of arrays
 * and a stack budget a 1,000-deep join fits in under the sanitizers
 * (join_cycle_cases gives the thread the stack), in the v8 dialect, with
 * `F` the global of a second realm; with `intl`, both realms have Intl
 * installed, as every realm yonder runs does. */
#define JOIN_STACK_BYTES (16u << 20)
static os64_js_runtime_t *join_runtime(bool intl)
{
    os64_js_config_t config = fixture_config();
    config.limits.memory_bytes = 64u << 20;
    config.limits.stack_bytes = JOIN_STACK_BYTES;
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return NULL;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    os64_js_realm_t *other = NULL;
    JSContext *other_context = NULL;
    if (os64_js_realm_create(runtime, OS64_JS_ABI_ID, &other, &outcome) == OS64_JS_OK)
        other_context = os64_js_realm_context(other, OS64_JS_ABI_ID, &outcome);
    bool ready = context != NULL && other_context != NULL &&
                 JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0 &&
                 JS_SetErrorDialect(other_context, JS_ERROR_DIALECT_V8) == 0;
    if (ready && intl)
        ready = os64_js_install_intl(runtime, "en-US", &outcome) == OS64_JS_OK &&
                os64_js_realm_install_intl(other, "en-US", &outcome) == OS64_JS_OK;
    if (ready) {
        JSValue global = JS_GetGlobalObject(context);
        ready = JS_SetPropertyStr(context, global, "F", JS_GetGlobalObject(other_context)) >= 0;
        JS_FreeValue(context, global);
    }
    check(ready, intl ? "join: a runtime with a second realm in the v8 dialect, Intl in both"
                      : "join: a runtime with a second realm in the v8 dialect");
    if (!ready) {
        os64_js_destroy(runtime);
        return NULL;
    }
    return runtime;
}

/* `script`'s `said`, or NULL when the script did not end normally. */
static char *join_said(os64_js_runtime_t *runtime, const char *script)
{
    os64_js_outcome_t outcome;
    if (execute_fixture(runtime, script, &outcome) != OS64_JS_OK) return NULL;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue global = JS_GetGlobalObject(context);
    JSValue value = JS_GetPropertyStr(context, global, "said");
    const char *text = JS_ToCString(context, value);
    char *copy = text != NULL ? strdup(text) : NULL;
    JS_FreeCString(context, text);
    JS_FreeValue(context, value);
    JS_FreeValue(context, global);
    return copy;
}

/* `script`'s `said` against `chrome`, its differences printed whole. */
static void join_rows(os64_js_runtime_t *runtime, bool intl, const char *script, const char *chrome,
                      const char *what)
{
    char *said = join_said(runtime, script);
    check(said != NULL && strcmp(said, chrome) == 0, what);
    if (said == NULL || strcmp(said, chrome) != 0)
        fprintf(stderr, "join (%s) said:\n%s\n", intl ? "Intl installed" : "no Intl", said ? said : "(nothing)");
    free(said);
}

/* A join's way out takes its frame out, each proved by a join of the same
 * object that follows it at once from the same call depth: a frame left
 * behind still names the object there, so that join would answer "". Each
 * case has a runtime of its own, freed before anything else joins, since
 * what a frame left behind names is the dead stack's to keep or lose (the
 * engine asserts at the free that no frame is left). */
static const struct { const char *script, *said, *what; } kJoinWaysOut[] = {
    {"var a=[3,4];globalThis.said=a.join(a.join())", "33,44",
     "join: an Array's join that returns takes its frame out"},
    {"var t=new Uint8Array([1,2]);globalThis.said=t.join(t.join())", "11,22",
     "join: a typed array's join that returns takes its frame out"},
    {"var s=true,f=[1,{toString:function(){if(s){s=false;throw new Error('x')}return 'E'}}];"
     "try{f.join()}catch(e){}globalThis.said=f.join()", "1,E",
     "join: an Array's join that throws takes its frame out"},
    {"var u=true,g=new Uint8Array([5]),L=Number.prototype.toLocaleString;"
     "Number.prototype.toLocaleString=function(){if(u){u=false;throw new Error('y')}return 'G'};"
     "try{g.toLocaleString()}catch(e){}globalThis.said=g.toLocaleString();Number.prototype.toLocaleString=L", "G",
     "join: a typed array's join that throws takes its frame out"},
};

/* The cases, in realms with Intl installed or without it (`*intl`): the
 * same functions run in both, so the same rows hold. */
static void *join_cycle_thread(void *with_intl)
{
    const bool intl = *(const bool *)with_intl;
    os64_js_runtime_t *runtime;
    for (size_t i = 0; i < sizeof(kJoinWaysOut) / sizeof(kJoinWaysOut[0]); i++) {
        runtime = join_runtime(intl);
        if (!runtime) return NULL;
        char *said = join_said(runtime, kJoinWaysOut[i].script);
        check(said != NULL && strcmp(said, kJoinWaysOut[i].said) == 0, kJoinWaysOut[i].what);
        free(said);
        os64_js_destroy(runtime);
    }
    runtime = join_runtime(intl);
    if (!runtime) return NULL;
    join_rows(runtime, intl, kJoinProbe, kJoinChrome, "join: every row of the probe answers as Chrome 159's");
    os64_js_destroy(runtime);
    runtime = join_runtime(intl);
    if (!runtime) return NULL;
    join_rows(runtime, intl, kJoinLocaleProbe, kJoinLocaleChrome,
              "join: the toLocaleStrings hand each element the locales and the options, as Chrome 159's");
    if (intl)
        join_rows(runtime, intl, kJoinIntlProbe, kJoinIntlChrome,
                  "join: Intl formats an Array's elements and a typed array's with what they are handed");
    os64_js_destroy(runtime);
    char *said;

    /* What no script can catch takes the receiver out too. A native's
     * uncatchable throw from an element leaves the script, and the same
     * array joins whole in the next one; the interrupt and the memory limit
     * end the runtime, which is freed with no join left in its realm (the
     * engine asserts it at the free). */
    os64_js_outcome_t outcome;
    runtime = join_runtime(intl);
    if (!runtime) return NULL;
    check(install_native(runtime, "stop", console_stop) >= 0, "join: the stopping native");
    check(execute_fixture(runtime, "var s=true,a=[1,{toString:function(){if(s){s=false;stop()}return 'E'}}];a.push(a);"
                                   "try{a.join()}catch(e){globalThis.caught=1}", &outcome) == OS64_JS_EXCEPTION,
          "join: a native's uncatchable throw from an element leaves the script");
    said = join_said(runtime, "globalThis.said=[a.join(),String(a),globalThis.caught].join('|')");
    check(said != NULL && strcmp(said, "1,E,|1,E,|") == 0, "join: after an uncatchable throw the array joins whole");
    free(said);
    /* A typed array's join that throws takes its receiver out too (the
     * frames-f3 kit's chrome_f318_typedfail.txt). */
    said = join_said(runtime,
        "var ta=new Uint8Array([1,2]),s=Number.prototype.toLocaleString,first,after,cyc;"
        "Number.prototype.toLocaleString=function(){throw new Error('t')};"
        "try{ta.toLocaleString()}catch(e){first='!'+e.message}"
        "Number.prototype.toLocaleString=s;after=ta.toLocaleString();"
        "var n=0;Number.prototype.toLocaleString=function(){if(n++===0)throw new Error('u');return 'x'+ta.toLocaleString()};"
        "try{ta.toLocaleString()}catch(e){cyc='!'+e.message}cyc+='|'+ta.toLocaleString();Number.prototype.toLocaleString=s;"
        "globalThis.said=[first,after,cyc].join(' ; ')");
    check(said != NULL && strcmp(said, "!t ; 1,2 ; !u|x,x") == 0, "join: a typed array's join that throws leaves the set");
    free(said);
    os64_js_destroy(runtime);
    runtime = join_runtime(intl);
    if (!runtime) return NULL;
    clock_step = 1000;
    check(execute_fixture(runtime, "var a=[1,{toString:function(){for(;;){}}}];a.push(a);a.join()", &outcome) ==
              OS64_JS_LIMIT && outcome.limit == OS64_JS_LIMIT_EXECUTION,
          "join: the interrupt inside an element's toString ends the join");
    clock_step = 0;
    os64_js_destroy(runtime);
    runtime = join_runtime(intl);
    if (!runtime) return NULL;
    check(execute_fixture(runtime, "var a=[1,{toString:function(){var k=[];for(;;)k.push(new Array(4096).fill(1))}}];"
                                   "a.push(a);a.join()", &outcome) == OS64_JS_LIMIT &&
              outcome.limit == OS64_JS_LIMIT_MEMORY,
          "join: the memory limit inside an element's toString ends the join");
    os64_js_destroy(runtime);
    return NULL;
}

/* The cases on a thread whose stack holds the runtimes' budget and a
 * margin past it, so the 100,000-deep join meets the engine's own stack
 * check and never the thread's end: once in realms without Intl and once
 * with it installed. */
static void join_cycle_cases(void)
{
    static const bool kIntl[] = {false, true};
    for (size_t i = 0; i < sizeof(kIntl) / sizeof(kIntl[0]); i++) {
        pthread_attr_t attributes;
        pthread_t thread;
        bool ran = pthread_attr_init(&attributes) == 0 &&
                   pthread_attr_setstacksize(&attributes, JOIN_STACK_BYTES + (16u << 20)) == 0 &&
                   pthread_create(&thread, &attributes, join_cycle_thread, (void *)&kIntl[i]) == 0;
        if (ran) pthread_join(thread, NULL);
        pthread_attr_destroy(&attributes);
        check(ran, "join: the cases' thread runs");
    }
}

/* Math.hypot as V8 computes it (libjs patch 0060, CHROME_LIKE.md § 5
 * CL.13): the arguments' bits and the answer's, as Chrome 159 gave them
 * (the kit's chrome-like/d5/chrome_math.txt), and its special cases. */
static void math_hypot_cases(void)
{
    static const struct { const char *arguments, *answer; } kRows[] = {
        {"3ff0000000000000,4000000000000000", "4001e3779b97f4a8"},
        {"4008000000000000,4010000000000000", "4014000000000000"},
        {"3ff0000000000000,4000000000000000,4008000000000000", "400deeea11683f48"},
        {"3fb999999999999a,3fc999999999999a,3fd3333333333333", "3fd7f254dab9cc3b"},
        {"7e37e43c8800759c,7e37e43c8800759c", "7e40e4d50f99b211"},
        {"01a56e1fc2f8f359,01a56e1fc2f8f359,01a56e1fc2f8f359", "01b28f1f70999505"},
        {"4014000000000000,4028000000000000,4055000000000000", "4055400000000000"},
        {"3ff0000000000000,3ff0000000000000,3ff0000000000000,3ff0000000000000", "4000000000000000"},
        {"4000000000000000,4008000000000000,4018000000000000", "401c000000000000"},
        {"3ff8000000000000,4004000000000000,400c000000000000,4012000000000000", "40199ccc999fff01"},
        {"4202a05f20000000,3ff0000000000000,3ddb7cdfd9d7bdbb", "4202a05f20000000"},
        {"3fd3333333333333,3fd999999999999a", "3fe0000000000000"},
        {"401c000000000000,4038000000000000,0000000000000000", "4039000000000000"},
        {"3ff0000000000000,4000000000000000,4008000000000000,4010000000000000,4014000000000000", "401daa2fefaae1d8"},
        {"405edd2f1a9fbe77,4088a8189374bc6a", "4088f4e59fc8ba4f"},
    };
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++) {
        char source[800];
        snprintf(source, sizeof(source),
                 "var b=new Float64Array(1),u=new BigUint64Array(b.buffer);"
                 "var a='%s'.split(',').map(function(h){u[0]=BigInt('0x'+h);return b[0]});"
                 "b[0]=Math.hypot.apply(null,a);return u[0].toString(16).padStart(16,'0')", kRows[i].arguments);
        check(dialect_says(runtime, source, kRows[i].answer), "Math.hypot's last digit is V8's");
    }
    check(dialect_says(runtime,
                       "var n=0,e;try{Math.hypot(1,{valueOf(){n++;return 2}},{valueOf(){throw 7}},{valueOf(){n++}})}catch(x){e=x}"
                       "var many=[];for(var i=0;i<20;i++)many.push(NaN);many[19]=-Infinity;"
                       "return [Math.hypot(),Math.hypot(-3),Math.hypot(NaN,Infinity),Math.hypot(NaN,1),Math.hypot(-0,-0),"
                       "Math.hypot.apply(null,many),e,n].join()",
                       "0,3,Infinity,NaN,0,Infinity,7,1"),
          "Math.hypot converts in order, an infinity wins over a NaN, and more than eight arguments are taken");
    os64_js_destroy(runtime);
}

static void error_wording_cases(void)
{
    static const struct { const char *body, *quickjs, *v8; } kWords[] = {
        /* nullProp */ {"return null.x;",
         "TypeError: cannot read property 'x' of null",
         "TypeError: Cannot read properties of null (reading 'x')"},
        /* undefProp */ {"var u; return u.foo;",
         "TypeError: cannot read property 'foo' of undefined",
         "TypeError: Cannot read properties of undefined (reading 'foo')"},
        /* undefCall */ {"var o = {}; return o.nope();",
         "TypeError: 'nope' is not a function",
         "TypeError: nope is not a function"},
        /* notDefined */ {"return someNameThatIsNotDefinedAnywhere;",
         "ReferenceError: 'someNameThatIsNotDefinedAnywhere' is not defined",
         "ReferenceError: someNameThatIsNotDefinedAnywhere is not defined"},
        /* notCtor */ {"return new (function () {}.bind())().x.y;",
         "TypeError: cannot read property 'y' of undefined",
         "TypeError: Cannot read properties of undefined (reading 'y')"},
        /* badArray */ {"return new Array(-1);",
         "RangeError: invalid array length",
         "RangeError: Invalid array length"},
        /* json */ {"return JSON.parse('{');",
         "SyntaxError: expecting property name",
         "SyntaxError: Expected property name or '}' in JSON at position 1 (line 1 column 2)"},
        /* jsonTok */ {"return JSON.parse('{\"a\":x}');",
         "SyntaxError: unexpected token: 'x'",
         "SyntaxError: Unexpected token 'x', \"{\"a\":x}\" is not valid JSON"},
        /* toFixed */ {"return (1).toFixed(200);",
         "RangeError: invalid number of digits",
         "RangeError: toFixed() digits argument must be between 0 and 100"},
        /* recursion */ {"function r() { return r() + 1; } return r();",
         "RangeError: stack overflow",
         "RangeError: Maximum call stack size exceeded"},
        /* constAssign */ {"return (new Function('\"use strict\"; const a = 1; a = 2;'))();",
         "TypeError: 'a' is read-only",
         "TypeError: Assignment to constant variable."},
        /* symbolStr */ {"return '' + Symbol('s');",
         "TypeError: cannot convert symbol to string",
         "TypeError: Cannot convert a Symbol value to a string"},
        /* bigMix */ {"return (new Function('return 1n + 1'))();",
         "TypeError: cannot convert bigint to number",
         "TypeError: Cannot mix BigInt and other types, use explicit conversions"},
        /* inOp */ {"return 'a' in 1;",
         "TypeError: invalid 'in' operand",
         "TypeError: Cannot use 'in' operator to search for 'a' in 1"},
        /* iter */ {"return (new Function('var [x] = 5; return x;'))();",
         "TypeError: value is not iterable",
         "TypeError: 5 is not iterable"},
        /* regex */ {"return new RegExp('(');",
         "SyntaxError: expecting ')'",
         "SyntaxError: Invalid regular expression: /(/: Unterminated group"},
        /* proxyRevoked */ {"var r = Proxy.revocable({}, {}); r.revoke(); return r.proxy.x;",
         "TypeError: revoked proxy",
         "TypeError: Cannot perform 'get' on a proxy that has been revoked"},
        /* setterOnly */ {"return (new Function('\"use strict\"; var o = { get a() { return 1; } }; o.a = 2;'))();",
         "TypeError: no setter for property",
         "TypeError: Cannot set property a of #<Object> which has only a getter"},
        /* frozen */ {"return (new Function('\"use strict\"; var o = Object.freeze({a:1}); o.a = 2;'))();",
         "TypeError: 'a' is read-only",
         "TypeError: Cannot assign to read only property 'a' of object '#<Object>'"},
        /* deepClass */ {"return (new Function('class A { constructor() { this.x; } } class B extends A { constructor() { this.y = 1; super(); } } return new B();'))();",
         "ReferenceError: this is not initialized",
         "ReferenceError: Must call super constructor in derived class before accessing 'this' or returning from derived constructor"},
        /* tdz */ {"x; let x;",
         "ReferenceError: x is not initialized",
         "ReferenceError: Cannot access 'x' before initialization"},
        /* derivedReturn */ {"return (new Function('class A{} class B extends A{constructor(){super();return 1}} return new B()'))();",
         "TypeError: derived class constructor must return an object or undefined",
         "TypeError: Derived constructors may only return object or undefined"},
        /* newPrimitive */ {"return new 5;",
         "TypeError: not a function",
         "TypeError: 5 is not a constructor"},
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    for (int v8 = 0; v8 < 2; v8++) {
        if (v8) check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for its words");
        for (size_t i = 0; i < sizeof(kWords) / sizeof(kWords[0]); i++) {
            char source[512];
            snprintf(source, sizeof(source),
                     "try{(function(){%s})();return 'no error'}catch(e){return e.name+': '+e.message}",
                     kWords[i].body);
            check(dialect_says(runtime, source, v8 ? kWords[i].v8 : kWords[i].quickjs),
                  v8 ? "v8: V8's words" : "the default: QuickJS's words");
        }
        check(dialect_says(runtime, "return typeof InternalError", v8 ? "undefined" : "function"),
              v8 ? "v8: no global InternalError" : "the default: QuickJS's global InternalError");
    }
    check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_DEFAULT) == 0 &&
          dialect_says(runtime, "return typeof InternalError+'|'+Object.keys(globalThis).indexOf('InternalError')",
                       "function|-1"),
          "the default again: InternalError is back and not enumerable");
    os64_js_destroy(runtime);
}

/* Where a stack runs out, in each dialect, as Chrome 159 answers the same
 * source except where a row says so. */
static void stack_overflow_cases(void)
{
    enum { DEPTH = 100000 };
    static const struct { const char *name, *body; } kOverflows[] = {
        {"a call", "function r(){return r()+1}r()"},
        {"a getter", "var o={get a(){return this.a}};o.a"},
        {"toString", "var o={toString(){return ''+this}};''+o"},
        {"a proxy's trap", "var p=new Proxy({},{get(t,k){return p[k]}});p.x"},
        {"a prototype chain of proxies", "var o={},p=new Proxy(o,{});Object.setPrototypeOf(o,p);o.nope"},
        {"a nest joined", "var a=[];for(var i=0;i<N;i++)a=[a];a.join()"},
        {"a nest flattened", "var a=[];for(var i=0;i<N;i++)a=[a];a.flat(Infinity)"},
        {"JSON.parse with a reviver", "JSON.parse(R('[',N)+R(']',N),function(k,v){return v})"},
        {"eval, parentheses", "eval(R('(',N)+'1'+R(')',N))"},
        {"eval, arrays", "eval(R('[',N)+R(']',N))"},
        {"eval, objects", "eval('('+R('{a:',N)+'1'+R('}',N)+')')"},
        {"eval, blocks", "eval(R('{',N)+R('}',N))"},
        /* The parser's lookahead for an arrow meets the stack's end in the
         * next three before the parse itself does. */
        {"eval, functions", "eval(R('(function(){',N)+R('})',N))"},
        {"eval, a default value", "eval('(function(a='+R('(',N)+'1'+R(')',N)+'){})')"},
        {"eval, arrows", "eval(R('()=>',N)+'1')"},
        {"eval, unary", "eval(R('!',N)+'1')"},
        {"eval, assignments", "eval('var a;'+R('a=',N)+'1')"},
        {"eval, powers", "eval(R('1**',N)+'1')"},
        {"eval, else", "eval(R('if(0);else ',N)+';')"},
        {"a regular expression literal", "eval('/'+R('[',N)+R(']',N)+'/v')"},
        {"a literal in new Function", "new Function('/'+R('[',N)+R(']',N)+'/v')"},
        {"a literal met late", "var i=0;function r(){eval('/x'+i+++'/');return r()+1}r()"},
        /* The lookahead at a pattern's `[` runs out first, and the parse,
         * with no answer from it, finds the `[` no name to declare: what it
         * says of the source then is not what eval throws. */
        {"a pattern met late", "var s='(function(){var '+R('[',60)+R(']',60)+'=0})';function r(){eval(s);return r()+1}r()"},
        {"eval, templates", "eval(R('`${',N)+'1'+R('}`',N))"},
        {"new Function", "new Function(R('(',N)+'1'+R(')',N))"},
        {"a comparator", "function f(){[1,2].sort(f)}f()"},
        {"a replacer", "function f(){'a'.replace('a',f)}f()"},
        {"a generator", "function*g(){yield*g()}g().next()"},
        {"a constructor", "class A{constructor(){new A}}new A"},
        /* Chrome runs these at this depth (DEBTS.md). */
        {"JSON.parse, arrays", "JSON.parse(R('[',N)+R(']',N))"},
        {"JSON.parse, objects", "JSON.parse(R('{\"a\":',N)+'1'+R('}',N))"},
        {"JSON.stringify", "var a=[];for(var i=0;i<N;i++)a=[a];JSON.stringify(a)"},
        {"eval, conditionals", "eval(R('1?1:',N)+'1')"},
    };
    static const char *kMany[] = {
        "Math.max.apply(null,A)", "Math.max(...A)", "Reflect.apply(Math.max,null,A)",
        "Reflect.construct(Array,A)", "[].push(...A)", "String.fromCharCode.apply(null,A)",
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    config.limits.memory_bytes = 256u << 20;
    config.limits.execution_ms = 120000;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    for (int v8 = 0; v8 < 2; v8++) {
        const char *words = v8 ? "Maximum call stack size exceeded" : "stack overflow";
        char source[900], expected[200];
        if (v8) check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for a stack that runs out");
        /* A RangeError of the realm, and the runtime goes on. */
        snprintf(expected, sizeof(expected), "true RangeError: %s 42", words);
        for (size_t i = 0; i < sizeof(kOverflows) / sizeof(kOverflows[0]); i++) {
            snprintf(source, sizeof(source),
                     "var N=%d,R=function(s,n){return s.repeat(n)};"
                     "try{(function(){%s})();return 'no error'}"
                     "catch(e){return (e instanceof RangeError)+' '+e.name+': '+e.message+' '+eval('6*7')}",
                     DEPTH, kOverflows[i].body);
            bool said = dialect_says(runtime, source, expected);
            if (!said) fprintf(stderr, "stack overflow, %s dialect: %s\n", v8 ? "v8" : "default", kOverflows[i].name);
            check(said, "a stack that runs out is a RangeError in its dialect's words");
        }
        snprintf(expected, sizeof(expected), "true RangeError: %s",
                 v8 ? words : "too many arguments in function call (only 120000 allowed)");
        for (size_t i = 0; i < sizeof(kMany) / sizeof(kMany[0]); i++) {
            snprintf(source, sizeof(source),
                     "var A=new Array(200000).fill(65);try{%s;return 'no error'}"
                     "catch(e){return (e instanceof RangeError)+' '+e.name+': '+e.message}", kMany[i]);
            check(dialect_says(runtime, source, expected), "more arguments than a call takes is a RangeError");
        }
        /* RegExp, asked at run time, says a pattern it cannot compile. */
        static const char *kPatterns[] = {
            "new RegExp('['.repeat(N)+']'.repeat(N),'v')", "/a/.compile('['.repeat(N)+']'.repeat(N),'v')",
            "function r(){new RegExp('x'+i++);return r()+1}r()",
        };
        for (size_t i = 0; i < sizeof(kPatterns) / sizeof(kPatterns[0]); i++) {
            snprintf(source, sizeof(source),
                     "var N=%d,i=0;try{(function(){%s})();return 'no error'}"
                     "catch(e){return e.name}", DEPTH, kPatterns[i]);
            check(dialect_says(runtime, source, "SyntaxError"),
                  "a pattern RegExp's compile has no stack for is a SyntaxError");
        }
        check(dialect_says(runtime, "try{eval('/(/')}catch(e){return e.name}", "SyntaxError"),
              "and the next literal says what is wrong with it");
        /* What eval throws is of the frames running, with no place in the
         * text it was given. */
        snprintf(source, sizeof(source),
                 "function named(){eval('\\n\\n'+'('.repeat(%d))}try{named()}catch(e){"
                 "return e.stack.split('\\n').filter(l=>/ at /.test(l)).slice(0,%d).map(l=>/named/.test(l)).join()}",
                 DEPTH, 2);
        check(dialect_says(runtime, source, "true,false"),
              "a parse's overflow has the stack of the call that asked for it");
        check(dialect_says(runtime, "try{eval('(')}catch(e){return e.name}", "SyntaxError"),
              "and the next parse says what is wrong with its own source");
    }
    os64_js_destroy(runtime);
}

/* The engine's bytes charged against its limit, as a call sees them. */
static JSValue heap_during_call(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    (void)this_value; (void)argc; (void)argv;
    JSMemoryUsage usage;
    JS_ComputeMemoryUsage(JS_GetRuntime(ctx), &usage);
    return JS_NewInt64(ctx, usage.malloc_size);
}

/* What the argument lists of the calls under way hold together, asked of the
 * bound itself: four full lists fit when nothing else is held and one value
 * more does not, so a list a call kept, or took off twice, shows. */
static const char kHeld[] =
    "function L(n){return new Array(n).fill(65)}var A=L(120000);"
    "function hold(){'use strict';var i=0,lists=arguments;"
    "function go(){return i===lists.length?'held':go.apply(null,lists[i++])}return go()}"
    "function none(){try{hold(A,A,A,A)}catch(e){return false}"
    "try{hold(A,A,A,A,[1]);return false}catch(e){return e instanceof RangeError}}";

/* How many arguments a call takes, each way a page hands it a list. */
static void argument_limit_cases(void)
{
    enum { MOST = 120000 };
    /* Each answers how many of A's values its callee saw. A's last value is
     * its length, so Math.max says the list came whole. */
    static const char *const kForms[] = {
        "Math.max.apply(null,A)", "Math.max(...A)", "[].push(...A)", "[].concat(...A).length",
        "String.fromCharCode.apply(null,A).length",
        "String.fromCharCode.apply(null,new Uint8Array(A.length)).length",
        "(function(){return arguments.length}).apply(null,A)",
        "(function(a,b){return arguments.length}).apply(null,A)",
        "(function(...r){return r.length})(...A)",
        "(function(...r){return Math.max(...r)})(...A)",
        "(function*(){yield arguments.length})(...A).next().value",
        "(function(){return arguments.length-1}).bind(null,1).apply(null,A)",
        "(function(){return arguments.length-2}).bind(null,1).bind(null,2)(...A)",
        "Math.max.bind(null,1).apply(null,A)",
        "new (class{constructor(){this.n=arguments.length}})(...A).n",
        "new (class extends class{constructor(){this.n=arguments.length}}{})(...A).n",
        "new (function(){this.n=arguments.length-1}.bind(null,1))(...A).n",
        "new Array(...A).length",
        "Reflect.apply(Math.max,null,A)", "Reflect.construct(Array,A).length",
        "(new Proxy(function(){return arguments.length},{}))(...A)",
        "(new Proxy(function(){},{apply(t,s,a){return a.length}}))(...A)",
    };
    /* A bound function's joined list: every value, in its order, on both
     * sides of the count where the list leaves the stack. */
    static const struct { const char *name, *body, *expected; } kBound[] = {
        {"the joined list, about its edge",
         "return [1022,1023,1024,1025,5000].map(function(n){"
         "var f=function(){for(var i=0;i<arguments.length;i++)if(arguments[i]!==i)return 'wrong at '+i;return arguments.length};"
         "return f.bind.apply(f,[null].concat(I(0,400)))(...I(400,n))}).join()", "1022,1023,1024,1025,5000"},
        {"a constructor's new.target and this",
         "function X(){this.n=arguments.length;this.t=new.target===X}var B=X.bind(null,1),x=new B(...I(0,3000));"
         "return x.n+' '+x.t+' '+(x instanceof X)", "3001 true true"},
        {"its this value", "return function(){return this.a+arguments.length}.bind({a:1})(...I(0,3000))", "3001"},
        {"what it throws", "try{(function(){throw new TypeError('own '+arguments.length)}).bind(null,1)(...I(0,3000))}"
         "catch(e){return e.name+': '+e.message}", "TypeError: own 3001"},
    };
    /* A bound function reached again before it returns. A chain's names are
     * cleared, or each bind's copy of the last one fills the heap. The first
     * chain's outermost function holds the long list, so every one it calls
     * is handed it and joins it again. */
    static const char *const kDeep[] = {
        "var f=function(){},i;for(i=0;i<50000;i++){Object.defineProperty(f,'name',{value:''});"
        "f=i<49999?f.bind(null):f.bind.apply(f,[null].concat(I(0,1100)))}f()",
        "var f=function(){},i;for(i=0;i<50000;i++){Object.defineProperty(f,'name',{value:''});f=f.bind(null)}f()",
        "function r(){return b(...a)}var a=I(0,2000),b=r.bind(null,1);r()",
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    config.limits.memory_bytes = 256u << 20;
    config.limits.execution_ms = 120000;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    char source[900], expected[200];
    check(execute_fixture(runtime, "function L(n){var a=new Array(n).fill(65);a[n-1]=n;return a}"
                          "function I(from,to){var a=[];for(;from<to;from++)a.push(from);return a}", &outcome) == OS64_JS_OK,
          "the argument cases' lists");
    for (int v8 = 0; v8 < 2; v8++) {
        if (v8) check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for a call's arguments");
        for (size_t i = 0; i < sizeof(kForms) / sizeof(kForms[0]); i++) {
            snprintf(source, sizeof(source), "return [65535,65536,%d].map(function(n){var A=L(n);return n-(%s)}).join()",
                     MOST, kForms[i]);
            check(dialect_says(runtime, source, "0,0,0"), "a call takes a list as long as the limit");
            snprintf(expected, sizeof(expected), "true RangeError: %s", v8 ? "Maximum call stack size exceeded"
                     : "too many arguments in function call (only 120000 allowed)");
            snprintf(source, sizeof(source),
                     "return [%d,1000000].map(function(n){var A=L(n);try{return %s}"
                     "catch(e){return (e instanceof RangeError)+' '+e.name+': '+e.message}}).filter(function(w){return w!=='%s'}).join()",
                     MOST + 1, kForms[i], expected);
            check(dialect_says(runtime, source, ""), "a longer one is a RangeError");
        }
        for (size_t i = 0; i < sizeof(kBound) / sizeof(kBound[0]); i++) {
            bool said = dialect_says(runtime, kBound[i].body, kBound[i].expected);
            if (!said) fprintf(stderr, "a bound function's long list: %s\n", kBound[i].name);
            check(said, "a bound function's long list");
        }
        snprintf(expected, sizeof(expected), "RangeError: %s 42", v8 ? "Maximum call stack size exceeded" : "stack overflow");
        for (size_t i = 0; i < sizeof(kDeep) / sizeof(kDeep[0]); i++) {
            snprintf(source, sizeof(source), "try{(function(){%s})();return 'no error'}"
                     "catch(e){return e.name+': '+e.message+' '+eval('6*7')}", kDeep[i]);
            check(dialect_says(runtime, source, expected), "bound functions without end stop at the stack's end");
        }
    }
    os64_js_destroy(runtime);

    /* The lists are the script heap's: one block for the call's, and one
     * more for a bound function's. Each is measured against a list of one
     * value, whose block holds that one. */
    runtime = create_fixture(&config);
    if (!runtime) return;
    context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue global = JS_GetGlobalObject(context);
    check(JS_SetPropertyStr(context, global, "heap",
                            JS_NewCFunction(context, heap_during_call, "heap", 0)) == 1, "a call that reads the heap");
    JS_FreeValue(context, global);
    snprintf(source, sizeof(source),
             "var A=new Array(%d).fill(1),B=heap.bind(null),n=(A.length-1)*16,o=[1],"
             "warm=heap.apply(null,o)+B.apply(null,o),before=heap.apply(null,o),a=heap.apply(null,A)-heap.apply(null,o),b=B.apply(null,A)-B.apply(null,o);"
             "return [a>=n&&a<n+4096,b>=2*n&&b<2*n+8192,heap.apply(null,o)===before].join()", MOST);
    check(dialect_says(runtime, source, "true,true,true"), "a call's lists are counted against the script heap");
    os64_js_destroy(runtime);

    /* Each allocation of a call with a long list, refused in turn: the call
     * throws, the next one runs, and the teardown finds nothing left. */
    static const char *const kRefused[] = {
        "(function(A,f,B){return f.apply(null,A)})",
        "(function(A,f,B){return B.apply(null,A)})",
        "(function(A,f,B){return Reflect.construct(B,A).n})",
    };
    for (size_t i = 0; i < sizeof(kRefused) / sizeof(kRefused[0]); i++) {
        size_t count = 1;
        unsigned refused = 0;
        for (size_t cut = 0; cut <= count; cut++) {
            if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID,
                                             &runtime, &outcome) != OS64_JS_OK || runtime == NULL) {
                check(false, "refused list fixture constructed");
                return;
            }
            context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
            static const char kSet[] =
                "[new Array(120000).fill(1),function(){'use strict';if(this)this.n=arguments.length;return arguments.length}]";
            JSValue set = JS_Eval(context, kSet, sizeof(kSet) - 1, "set.js", JS_EVAL_TYPE_GLOBAL);
            static const char kBind[] = "(function(f){return f.bind(null,1)})";
            JSValue bind = JS_Eval(context, kBind, sizeof(kBind) - 1, "bind.js", JS_EVAL_TYPE_GLOBAL);
            JSValue call = JS_Eval(context, kRefused[i], strlen(kRefused[i]), "call.js", JS_EVAL_TYPE_GLOBAL);
            JSValue list = JS_GetPropertyUint32(context, set, 0), callee = JS_GetPropertyUint32(context, set, 1);
            JSValue bound = JS_Call(context, bind, JS_UNDEFINED, 1, (JSValueConst *)&callee);
            JSValueConst arguments[] = {list, callee, bound};
            int32_t want = MOST + (i != 0), got = 0;
            /* The first call makes what the engine leaves until it is asked
             * for (Function.prototype.apply is one); the lists are the
             * second's. */
            JSValue answer = JS_Call(context, call, JS_UNDEFINED, 3, arguments);
            check(JS_ToInt32(context, &got, answer) == 0 && got == want, "a call with a long list");
            JS_FreeValue(context, answer);
            got = 0;
            size_t start = attempts;
            if (cut != 0) cut_arm(&engine_cut, attempts + cut);
            answer = JS_Call(context, call, JS_UNDEFINED, 3, arguments);
            if (cut != 0) cut_disarm(&engine_cut);
            if (cut == 0) {
                count = attempts - start;
                check(count >= (i == 0 ? 1u : 2u), "a call with a long list asks for its blocks");
                check(!JS_IsException(answer), "an unrefused call with a long list runs");
            } else {
                check(JS_IsException(answer), "a refused list is an exception");
                if (JS_IsException(answer)) refused++;
                JSValue error = JS_GetException(context);
                const char *said = JS_ToCString(context, error);
                check(said != NULL && strcmp(said, "InternalError: out of memory") == 0,
                      "the engine's ordinary out of memory");
                JS_FreeCString(context, said);
                JS_FreeValue(context, error);
                answer = JS_Call(context, call, JS_UNDEFINED, 3, arguments);
            }
            bool ran = JS_ToInt32(context, &got, answer) == 0 && got == want;
            if (!ran) fprintf(stderr, "refused list %zu, cut %zu of %zu: then answered %d\n", i, cut, count, (int)got);
            check(ran, "and the same call runs after it");
            JS_FreeValue(context, answer);
            static const char kNone[] = "none()";
            JS_FreeValue(context, JS_Eval(context, kHeld, sizeof(kHeld) - 1, "held.js", JS_EVAL_TYPE_GLOBAL));
            answer = JS_Eval(context, kNone, sizeof(kNone) - 1, "none.js", JS_EVAL_TYPE_GLOBAL);
            check(JS_ToBool(context, answer) == 1, "and no list is held after it");
            JS_FreeValue(context, answer);
            JS_FreeValue(context, bound);
            JS_FreeValue(context, callee);
            JS_FreeValue(context, list);
            JS_FreeValue(context, call);
            JS_FreeValue(context, bind);
            JS_FreeValue(context, set);
            os64_js_teardown_report_t report;
            os64_js_destroy_report(runtime, &report);
            check(!report.leaked, "a call with a long list, refused or not, leaves nothing for teardown to find");
        }
        check(refused == count, "each of the call's allocations was refused once");
    }
}

/* A recursion passing ten values by apply, ten thousand calls deep, on a
 * stack that has room for it. yonder's own stack ends one near 930 calls
 * (measured on a host build), so there the bound is never what stops it. */
enum { WRAPPER_STACK_BYTES = 400 << 20 };
static void *wrapper_recursion_thread(void *unused)
{
    os64_js_config_t config = fixture_config();
    config.limits.stack_bytes = WRAPPER_STACK_BYTES;
    config.limits.memory_bytes = 256u << 20;
    config.limits.execution_ms = 120000;
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (runtime != NULL) {
        check(dialect_says(runtime, "function w(n){return n===0?arguments.length:w.apply(this,[n-1,1,2,3,4,5,6,7,8,9])}"
                           "return w(10000,1,2,3,4,5,6,7,8,9)", "10"),
              "ten thousand calls passing ten values by apply are under the bound");
        os64_js_destroy(runtime);
    }
    return unused;
}

static void held_argument_cases(void)
{
    static const struct { const char *name, *body, *expected; } kCases[] = {
        {"four full lists", "return hold(A,A,A,A)", "held"},
        {"a value short of them", "return hold(A,A,A,L(119999))", "held"},
        {"a call that throws", "try{(function(){throw 1}).apply(null,A)}catch(e){return e}", "1"},
        {"a generator left suspended", "globalThis.g=(function*(...r){yield r.length;yield 0})(...A);return g.next().value", "120000"},
        {"an async function left waiting", "var n=0;(async function(...r){n=r.length;await new Promise(function(){})})(...A);return n", "120000"},
        {"an async function that throws", "var n=0;(async function(...r){n=r.length;throw 1})(...A).catch(function(){});return n", "120000"},
        {"a constructor that throws", "try{new (class{constructor(){throw 2}})(...A)}catch(e){return e}", "2"},
        {"super, its parent throwing",
         "try{new (class extends class{constructor(){throw 3}}{constructor(...r){super(...r)}})(...A)}catch(e){return e}", "3"},
        {"Reflect.construct, throwing", "try{Reflect.construct(function(){throw 4},A)}catch(e){return e}", "4"},
        {"a list whose getter throws",
         "try{Math.max.apply(null,{length:5,0:1,1:1,get 2(){throw 5}})}catch(e){return e}", "5"},
        {"a list whose getter calls with a list",
         "return Math.max.apply(null,{length:2,get 0(){return Math.max.apply(null,A)},1:7})", "65"},
        {"a spread into eval", "return eval(...['6*7',A])", "42"},
        {"a spread into eval that throws", "try{eval(...['throw 6'])}catch(e){return e}", "6"},
        {"a proxy's trap that throws", "try{new Proxy(function(){},{apply(){throw 7}})(...A)}catch(e){return e}", "7"},
        {"a list past a call's limit", "try{Math.max(...L(120001))}catch(e){return e.name}", "RangeError"},
        {"a bound function's own values", "return (function(){return arguments.length}).bind(null,...L(5000))()", "5000"},
        {"a bound function that throws", "try{(function(){throw 8}).bind(null,...L(5000))(...A)}catch(e){return e}", "8"},
        {"a bound constructor that throws", "try{new (function(){throw 9}.bind(null,...L(5000)))}catch(e){return e}", "9"},
        {"twenty binds over a full list",
         "var c=function(){return arguments.length};for(var i=0;i<20;i++)c=c.bind(null,i);return c(...A)", "120020"},
    };
    /* Each is a recursion without end, refused in the words of a stack that
     * ran out. Those with a long list would end the heap first, and with it
     * the runtime. */
    static const char *const kEndless[] = {
        "function f(...a){return f(...a)}f(...L(1000))",
        "function f(...a){return f(...a)}f(...L(60000))",
        "function f(...a){return f(...a)}f(...L(100000))",
        "function f(){return f.apply(null,arguments)}f(...L(100000))",
        "function f(){return Reflect.apply(f,null,A)}f()",
        "function F(){return new F(...A)}new F",
        "function F(){return Reflect.construct(F,A)}new F",
        "class B{constructor(){new C}}class C extends B{constructor(){super(...A)}}new C",
        "var b=function(){return b()}.bind(null,...L(100000));b()",
    };
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    config.limits.memory_bytes = 512u << 20;
    config.limits.stack_bytes = 2u << 20;
    config.limits.execution_ms = 120000;
    char source[900], expected[200];
    for (int v8 = 0; v8 < 2; v8++) {
        for (size_t i = 0; i < sizeof(kEndless) / sizeof(kEndless[0]); i++) {
            os64_js_runtime_t *runtime = create_fixture(&config);
            if (!runtime) return;
            JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
            if (v8) check(JS_SetErrorDialect(context, JS_ERROR_DIALECT_V8) == 0, "the v8 dialect for held arguments");
            check(execute_fixture(runtime, kHeld, &outcome) == OS64_JS_OK, "the held arguments' lists");
            snprintf(source, sizeof(source), "try{%s}catch(e){return (e instanceof RangeError)+' '+e.name+': '+e.message}",
                     kEndless[i]);
            snprintf(expected, sizeof(expected), "true RangeError: %s", v8 ? "Maximum call stack size exceeded" : "stack overflow");
            bool said = dialect_says(runtime, source, expected);
            if (!said) fprintf(stderr, "held arguments, without end: %s\n", kEndless[i]);
            check(said, "a recursion without end that hands a list on is a stack that ran out");
            check(execute_fixture(runtime, "globalThis.later=6*7", &outcome) == OS64_JS_OK &&
                  dialect_says(runtime, "return later", "42"), "and later scripts run");
            check(dialect_says(runtime, "return none()", "true"), "and no list is held after it");
            os64_js_destroy(runtime);
        }
    }
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(execute_fixture(runtime, kHeld, &outcome) == OS64_JS_OK, "the held arguments' lists");
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        bool said = dialect_says(runtime, kCases[i].body, kCases[i].expected);
        bool none = dialect_says(runtime, "return none()", "true");
        if (!said || !none) fprintf(stderr, "held arguments: %s\n", kCases[i].name);
        check(said, "a call under the bound");
        check(none, "no list is held after it");
    }
    os64_js_destroy(runtime);

    pthread_attr_t attributes;
    pthread_t thread;
    bool ran = pthread_attr_init(&attributes) == 0 &&
               pthread_attr_setstacksize(&attributes, (size_t)WRAPPER_STACK_BYTES + (16u << 20)) == 0 &&
               pthread_create(&thread, &attributes, wrapper_recursion_thread, NULL) == 0;
    if (ran) pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    check(ran, "the wrapper recursion's thread runs");
}

static void output_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    reset_io(""); write_limit = 2;
    helper_cases(42);
    output_transaction_cases(42);
    const char expected[] = "hi 7 a\0b\nconverted\n";
    check(output_len == sizeof(expected)-1 && memcmp(output, expected, sizeof(expected)-1) == 0,
          "partial output writes preserve spacing, newline and embedded NUL");
    check(input_closes == 0, "output installer does not close borrowed handle");
    for (unsigned mode = 0; mode < 2; mode++) {
        reset_io("");
        os64_js_runtime_t *runtime = create_fixture(&config);
        if (!runtime) return;
        check(os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_PRINT, &outcome) == OS64_JS_OK,
              "output failure capability setup");
        if (mode == 0) { output_fail_at = 0; output_error = -23; }
        else write_limit = 0;
        check(execute_fixture(runtime, "try{print('failed')}catch(e){}", &outcome) == OS64_JS_HOST_FAILURE &&
              outcome.host_error == (mode == 0 ? -23 : 0), "caught write failure and zero progress retire runtime");
        os64_js_destroy(runtime);
    }
    reset_io("");
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    check(os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_PRINT, &outcome) == OS64_JS_OK,
          "conversion failure capability setup");
    check(execute_fixture(runtime, "print({toString(){throw Error('conversion')}})", &outcome) == OS64_JS_EXCEPTION &&
          strstr(outcome.message, "conversion") && output_len == 0, "output conversion exception remains a script result");
    check(execute_fixture(runtime, "print('after')", &outcome) == OS64_JS_OK && output_len == 6,
          "output usable after conversion exception");
    clock_step = 1000;
    check(execute_fixture(runtime, "print({toString(){for(;;){}}})", &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_EXECUTION, "output conversion obeys active deadline");
    clock_step = 0; os64_js_destroy(runtime);
    reset_io("");
}

static unsigned console_getters;
static JSValue console_getter(JSContext *context, JSValueConst self, int argc, JSValueConst *args)
{
    (void)self; (void)argc; (void)args;
    console_getters++;
    return JS_NewObject(context);
}

static void transaction_descriptor_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    size_t inventory = 0;
    for (size_t refused = 0; refused <= inventory; refused++) {
        os64_js_runtime_t *runtime = create_fixture(&config);
        if (!runtime) return;
        JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
        JSValue global = JS_GetGlobalObject(context), console = JS_NewObject(context);
        JSValue getter = JS_NewCFunction(context, console_getter, "old getter", 0);
        JSAtom print_name = JS_NewAtom(context, "print"), log_name = JS_NewAtom(context, "log");
        check(JS_DefinePropertyGetSet(context, global, print_name, JS_DupValue(context, getter),
              JS_UNDEFINED, JS_PROP_CONFIGURABLE) > 0 &&
              JS_DefinePropertyGetSet(context, console, log_name, JS_DupValue(context, getter),
              JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE) > 0 &&
              JS_SetPropertyStr(context, global, "console", JS_DupValue(context, console)) > 0,
              "transaction accessor descriptors prepared");
        size_t before = attempts;
        if (refused != 0) cut_arm(&engine_cut, attempts + refused);
        os64_js_status_t result = os64_js_install_output(runtime, 42,
            OS64_JS_OUTPUT_PRINT | OS64_JS_OUTPUT_CONSOLE, &outcome);
        cut_disarm(&engine_cut);
        if (refused == 0) {
            inventory = attempts - before;
            check(result == OS64_JS_OK, "accessor replacement allocation inventory succeeds");
        } else {
            check(result == OS64_JS_HOST_FAILURE, "accessor replacement allocation failure retires runtime");
            JSPropertyDescriptor print = {0}, log = {0};
            int print_present = JS_GetOwnProperty(context, &print, global, print_name);
            int log_present = JS_GetOwnProperty(context, &log, console, log_name);
            check(print_present == 1 && log_present == 1 &&
                  print.flags == (JS_PROP_CONFIGURABLE | JS_PROP_GETSET) &&
                  log.flags == (JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE | JS_PROP_GETSET) &&
                  JS_SameValue(context, print.getter, getter) && JS_SameValue(context, log.getter, getter),
                  "failed publication restores both original accessor identities and attributes");
            if (print_present > 0) {
                JS_FreeValue(context, print.value); JS_FreeValue(context, print.getter); JS_FreeValue(context, print.setter);
            }
            if (log_present > 0) {
                JS_FreeValue(context, log.value); JS_FreeValue(context, log.getter); JS_FreeValue(context, log.setter);
            }
        }
        JS_FreeAtom(context, print_name); JS_FreeAtom(context, log_name);
        JS_FreeValue(context, getter); JS_FreeValue(context, console); JS_FreeValue(context, global);
        os64_js_destroy(runtime);
        check(live == 0, "transaction descriptor sweep releases staged and original values");
    }
    check(console_getters == 0, "transaction descriptor sweep never invokes original getters");
}

static bool staged_output_blocked;
static int output_trap_define(JSContext *context, JSValueConst object, JSAtom name,
                              JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    (void)object; (void)name; (void)getter; (void)setter; (void)flags;
    JSValue argument = JS_NewString(context, "must not write");
    JSValue called = JS_Call(context, value, JS_UNDEFINED, 1, &argument);
    staged_output_blocked = JS_IsException(called);
    if (staged_output_blocked) { JSValue error = JS_GetException(context); JS_FreeValue(context, error); }
    JS_FreeValue(context, called); JS_FreeValue(context, argument);
    JS_ThrowTypeError(context, "host definition trap refused");
    return -1;
}
static int output_trap_delete(JSContext *context, JSValueConst object, JSAtom name)
{
    (void)object; (void)name;
    JS_ThrowTypeError(context, "host rollback trap refused");
    return -1;
}
static void transaction_trap_case(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    os64_js_outcome_t outcome;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    static JSClassID slot;
    JSClassID id = os64_js_class_id(&slot);
    JSClassExoticMethods exotic = {.define_own_property = output_trap_define,
                                   .delete_property = output_trap_delete};
    const JSClassDef definition = {.class_name = "OutputTrapFixture", .exotic = &exotic};
    check(JS_NewClass(JS_GetRuntime(context), id, &definition) == 0, "transaction host trap class registered");
    JSValue global = JS_GetGlobalObject(context);
    check(JS_SetPropertyStr(context, global, "console", JS_NewObjectClass(context, id)) > 0,
          "transaction host console trap installed");
    size_t before = output_len;
    check(os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_PRINT | OS64_JS_OUTPUT_CONSOLE,
          &outcome) == OS64_JS_HOST_FAILURE && staged_output_blocked && output_len == before,
          "rollback refusal retires runtime and staged callback cannot borrow output");
    check(os64_js_eval(runtime, "print('later')", 14, "after trap", &outcome) == OS64_JS_FAILED_RUNTIME,
          "rollback refusal does not expose a reusable partial capability");
    JS_FreeValue(context, global);
    os64_js_destroy(runtime);
}

static void setup_allocation_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    const char *args[] = {"filename", "caf\xc3\xa9", "copied"};
    for (unsigned mode = 0; mode < 2; mode++) {
        os64_js_runtime_t *runtime = create_fixture(&config);
        if (!runtime) return;
        size_t before = attempts;
        os64_js_status_t result = mode == 0 ? os64_js_install_args(runtime, 3, args, &outcome) :
            os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_PRINT | OS64_JS_OUTPUT_CONSOLE, &outcome);
        size_t inventory = attempts - before;
        check(result == OS64_JS_OK, "installer allocation inventory succeeds");
        os64_js_destroy(runtime);
        for (size_t i = 1; i <= inventory; i++) {
            runtime = create_fixture(&config);
            if (!runtime) return;
            JSContext *inspection = mode == 1 ? os64_js_context(runtime, OS64_JS_ABI_ID, &outcome) : NULL;
            JSValue global = inspection ? JS_GetGlobalObject(inspection) : JS_UNDEFINED;
            cut_arm(&engine_cut, attempts + i);
            result = mode == 0 ? os64_js_install_args(runtime, 3, args, &outcome) :
                os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_PRINT | OS64_JS_OUTPUT_CONSOLE, &outcome);
            cut_disarm(&engine_cut);
            check(result == OS64_JS_HOST_FAILURE, "installer allocation refusal is sticky host failure");
            if (mode == 1) {
                /* The context was borrowed before failure for native inspection;
                 * no script is executed through a retired wrapper. */
                JSValue print = JS_GetPropertyStr(inspection, global, "print");
                JSValue console = JS_GetPropertyStr(inspection, global, "console");
                check(JS_IsUndefined(print) && JS_IsUndefined(console),
                      "allocation refusal removes staged output capabilities");
                JS_FreeValue(inspection, print); JS_FreeValue(inspection, console);
                JS_FreeValue(inspection, global);
            }
            os64_js_destroy(runtime);
            check(live == 0, "partial installer failure releases owned values");
        }
    }
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (!runtime) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue global = JS_GetGlobalObject(context);
    check(JS_DefinePropertyValueStr(context, global, "scriptArgs", JS_NewInt32(context, 9), 0) >= 0,
          "nonconfigurable setup target created");
    JS_FreeValue(context, global);
    check(os64_js_install_args(runtime, 3, args, &outcome) == OS64_JS_EXCEPTION,
          "failed argument property installation is reported");
    os64_js_destroy(runtime);
    runtime = create_fixture(&config);
    if (!runtime) return;
    context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    global = JS_GetGlobalObject(context);
    check(JS_DefinePropertyValueStr(context, global, "print", JS_NewInt32(context, 9), 0) >= 0,
          "nonconfigurable output target created");
    JS_FreeValue(context, global);
    check(os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_PRINT, &outcome) == OS64_JS_EXCEPTION,
          "failed output property installation is reported");
    os64_js_destroy(runtime);
    runtime = create_fixture(&config);
    if (!runtime) return;
    context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    global = JS_GetGlobalObject(context);
    JSAtom name = JS_NewAtom(context, "console");
    check(JS_DefinePropertyGetSet(context, global, name, JS_NewCFunction(context, console_getter, "get console", 0),
          JS_UNDEFINED, JS_PROP_CONFIGURABLE) >= 0, "host console accessor created");
    JS_FreeAtom(context, name); JS_FreeValue(context, global);
    check(os64_js_install_output(runtime, 42, OS64_JS_OUTPUT_CONSOLE, &outcome) == OS64_JS_EXCEPTION &&
          console_getters == 0, "console setup rejects accessor without invoking its getter");
    os64_js_destroy(runtime);
    config.limits.memory_bytes = 1024*1024;
    runtime = create_fixture(&config);
    if (!runtime) return;
    char *large = malloc(2*1024*1024);
    check(large != NULL, "large argument fixture allocated");
    if (large) {
        memset(large, 'a', 2*1024*1024-1); large[2*1024*1024-1] = 0;
        const char *argument[] = {large};
        check(os64_js_install_args(runtime, 1, argument, &outcome) == OS64_JS_LIMIT &&
              outcome.limit == OS64_JS_LIMIT_MEMORY, "argument copy shares runtime memory budget");
        free(large);
    }
    os64_js_destroy(runtime);
}
/* ECMA-402 (INTL.md): the door installs a working Intl once, idle, before
 * the first evaluation; the global is a global property (writable,
 * configurable, not enumerable); the machine's zone follows TZ as Date's
 * local time does; and a refused allocation anywhere in the install leaves
 * no Intl and no allocation behind. The formats themselves are test262's
 * and the captured fixtures' to prove (INTL.md § 8). */
static bool intl_eval(os64_js_runtime_t *runtime, const char *source)
{
    os64_js_outcome_t outcome;
    os64_js_status_t result = os64_js_eval(runtime, source, strlen(source), "intl case", &outcome);
    if (result != OS64_JS_OK) printf("intl case: %s\n", outcome.message);
    return result == OS64_JS_OK;
}

static os64_js_runtime_t *intl_fixture(const os64_js_config_t *config, const char *tz)
{
    if (tz != NULL) setenv("TZ", tz, 1);
    else unsetenv("TZ");
    os64_js_runtime_t *runtime = create_fixture(config);
    os64_js_outcome_t outcome;
    if (runtime != NULL && os64_js_install_intl(runtime, "en-US", &outcome) != OS64_JS_OK) {
        printf("intl install: %s\n", outcome.message);
        os64_js_destroy(runtime);
        return NULL;
    }
    return runtime;
}

/* Each allocation of `first`'s call refused in turn, in a realm that ran
 * `setup` beforehand. The construction is compiled first and called as
 * a host task, so the sweep refuses Intl's allocations and none of the
 * test's own compile (DEBTS: a compile whose name atom is refused runs
 * nameless). */
static void intl_first_sweep(const os64_js_config_t *config, const char *setup, const char *first, const char *what)
{
    os64_js_outcome_t outcome;
    for (size_t i = 0, inventory = 0, swept = 0;; i += i < 64 ? 1 : inventory / 400 + 1) {
        if (i > 0 && i > inventory) {
            printf("libjs intl: %s makes %zu allocations, %zu refusals swept\n", what, inventory, swept);
            break;
        }
        os64_js_runtime_t *runtime = intl_fixture(config, NULL);
        if (runtime == NULL || !intl_eval(runtime, setup) || !intl_eval(runtime, first)) {
            check(false, "the first construction compiles");
            return;
        }
        JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
        JSValue global = JS_GetGlobalObject(context);
        JSValue function = JS_GetPropertyStr(context, global, "first");
        JS_FreeValue(context, global);
        check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "intl first", &outcome) == OS64_JS_OK, "the first construction's task opens");
        size_t before = attempts;
        if (i > 0) cut_arm(&engine_cut, attempts + i);
        os64_js_status_t result = os64_js_call(runtime, OS64_JS_ABI_ID, function, JS_UNDEFINED, 0, NULL, NULL, &outcome);
        cut_disarm(&engine_cut);
        if (i == 0) {
            inventory = attempts - before;
            check(result == OS64_JS_OK, "a realm's first construction loads the data");
        } else {
            check(result == OS64_JS_HOST_FAILURE, "a refused first construction is a sticky failure");
            swept++;
        }
        os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome);
        JS_FreeValue(context, function);
        os64_js_destroy(runtime);
        check(live == 0, "a refused first construction releases what it made");
    }
}

/* INTL'S OWN MATCHES ARE NOT THE PAGE'S (libjs patch 0058, INTL.md):
 * after a match of the page's, Intl operations that match with a regular
 * expression of intl.js's own, and a spread of the others, leave
 * RegExp.$1, lastMatch and input as the page's match left them; a match
 * the page makes in an argument's toString during one is recorded. Chrome
 * 159's answers are the kit's chrome-like/d5/chrome_r3_intl.txt. */
static void intl_statics_cases(const os64_js_config_t *config)
{
    static const struct { const char *body, *expected; } kCases[] = {
        {"return new Intl.NumberFormat('en-US').format('123.45')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.NumberFormat('en-US').formatToParts('123.45').length", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.NumberFormat('en-US').format('1.5e3')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.NumberFormat('en-US').format('0x10')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.DateTimeFormat('en-US',{timeZone:'+05:30'}).resolvedOptions().timeZone",
         "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.DateTimeFormat('en-US',{timeZone:'-0800',hour:'numeric'}).format(0)",
         "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.NumberFormat('en-US',{style:'currency',currency:'USD'}).format(1)",
         "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.NumberFormat('en-US',{style:'currency',currency:'EUR',currencyDisplay:'code'}).format(1)",
         "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.NumberFormat('en-US',{notation:'compact'}).format(12345)", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.PluralRules('en-US').select(1)", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.Collator('en').compare('a','b')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.ListFormat('en').format(['a','b'])", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.RelativeTimeFormat('en').format(-1,'day')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return [...new Intl.Segmenter('en',{granularity:'word'}).segment('a b')].length",
         "[\"keep\",\"keep\",\"keep me\"]"},
        {"return (1234.5).toLocaleString('en-US')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return (12345n).toLocaleString('en-US')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Date(0).toLocaleString('en-US',{timeZone:'UTC'})", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return 'a'.localeCompare('b')", "[\"keep\",\"keep\",\"keep me\"]"},
        {"return new Intl.NumberFormat('en-US').format({toString:function(){/(inner)/.exec('inner x');return '7'}})",
         "[\"inner\",\"inner\",\"inner x\"]"},
        {"return new Intl.DateTimeFormat('en-US',{timeZone:{toString:function(){/(zone)/.exec('zone y');"
         "return '+01:00'}}}).resolvedOptions().timeZone", "[\"zone\",\"zone\",\"zone y\"]"},
    };
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = intl_fixture(config, NULL);
    check(runtime != NULL, "Intl installs beside the statics");
    if (runtime == NULL) return;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(JS_InstallLegacyRegExpStatics(context) == 0, "the statics beside Intl");
    for (size_t c = 0; c < sizeof(kCases) / sizeof(kCases[0]); c++) {
        char source[512];
        snprintf(source, sizeof(source),
                 "/(keep)/.exec('keep me');(function(){%s})();"
                 "return JSON.stringify([RegExp.$1,RegExp.lastMatch,RegExp.input])", kCases[c].body);
        bool same = dialect_says(runtime, source, kCases[c].expected);
        if (!same) fprintf(stderr, "intl statics: %s\n", kCases[c].body);
        check(same, "Intl leaves the page's last match as Chrome's does");
    }
    os64_js_destroy(runtime);
}

static void intl_cases(void)
{
    os64_js_config_t config = fixture_config();
    config.limits.execution_ms = 10000;
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = intl_fixture(&config, "EST5EDT");
    check(runtime != NULL, "Intl installs");
    if (runtime == NULL) return;
    check(intl_eval(runtime,
        "const d = Object.getOwnPropertyDescriptor(globalThis, 'Intl');\n"
        "if (!d.writable || d.enumerable || !d.configurable) throw new Error('Intl attributes');\n"
        "const f = new Intl.DateTimeFormat('en-US', {timeZone: 'UTC'});\n"
        "if (f.format(0) !== '1/1/1970') throw new Error(f.format(0));\n"
        "const z = new Intl.DateTimeFormat(undefined, {timeStyle: 'long'});\n"
        "if (z.resolvedOptions().timeZone !== 'America/New_York') throw new Error(z.resolvedOptions().timeZone);\n"
        "if (z.format(Date.UTC(2026, 6, 4, 16)) !== '12:00:00 PM EDT') throw new Error(z.format(Date.UTC(2026, 6, 4, 16)));\n"
        "if (z.resolvedOptions().locale !== 'en-US') throw new Error('locale');\n"
        "if (new Intl.Locale('EN-latn-us').toString() !== 'en-Latn-US') throw new Error('Locale');\n"
        "if (new Intl.NumberFormat('en-US', {style: 'currency', currency: 'EUR'}).format(-1234.5) !== '-\u20ac1,234.50')\n"
        "    throw new Error('NumberFormat');\n"
        "if (new Intl.NumberFormat('en', {notation: 'compact'}).formatRange(3000, 5000) !== '3K \u2013 5K')\n"
        "    throw new Error('formatRange');\n"
        "if (new Intl.PluralRules('en-US', {type: 'ordinal'}).select(22) !== 'two') throw new Error('PluralRules');\n"
        "if (new Intl.RelativeTimeFormat('en-US', {numeric: 'auto'}).format(-1, 'days') !== 'yesterday')\n"
        "    throw new Error('RelativeTimeFormat');\n"
        "if (new Intl.ListFormat('en-US', {type: 'disjunction'}).format(['a', 'b', 'c']) !== 'a, b, or c')\n"
        "    throw new Error('ListFormat');\n"
        "if (['b', 'A', 'a', '_', '1'].sort(new Intl.Collator('en-US').compare).join() !== '_,1,a,A,b')\n"
        "    throw new Error('Collator');\n"
        "if ((1234.5).toLocaleString() !== '1,234.5' || 'a'.localeCompare('B') !== -1 ||\n"
        "    new Date(0).toLocaleDateString('en-US', {timeZone: 'UTC', month: 'long'}) !== 'January' ||\n"
        "    [1e6, 2].toLocaleString() !== '1,000,000,2' || Intl.getCanonicalLocales('EN-us')[0] !== 'en-US')\n"
        "    throw new Error('the redefined built-ins');\n"),
        "Intl formats in the host's zone, published as a global property");
    // SEGMENTER.md § 1: the corpus's calls, each shape against fixed text.
    check(intl_eval(runtime,
        "const eq = (a, b, what) => { if (JSON.stringify(a) !== JSON.stringify(b)) throw new Error(what + ': ' + JSON.stringify(a)); };\n"
        "if (typeof Intl.Segmenter !== 'function' || !('Segmenter' in Intl)) throw new Error('feature test');\n"
        // A social network's: graphemes, white space trimmed by walking containing() backwards.
        "const g = new Intl.Segmenter(void 0, {granularity: 'grapheme'});\n"
        "const ws = /^[\\p{White_Space}\\p{Default_Ignorable_Code_Point}]+$/u;\n"
        "const trimEnd = s => { const t = g.segment(s); let n = s.length;\n"
        "    for (; n > 0;) { const e = t.containing(n - 1); if (e === undefined || !ws.test(e.segment)) break; n = e.index; }\n"
        "    return s.slice(0, n); };\n"
        "eq(trimEnd('Hi \\u{1F44D}\\u{1F3FD} \\u200B  '), 'Hi \\u{1F44D}\\u{1F3FD}', 'grapheme trim');\n"
        // A design tool's: the default granularity, a combining mark and an emoji modifier kept whole.
        "eq(Array.from(new Intl.Segmenter().segment('e\\u0301\\u{1F44D}\\u{1F3FD}\\u{1F1FA}\\u{1F1F8}'), d => d.segment),\n"
        "   ['e\\u0301', '\\u{1F44D}\\u{1F3FD}', '\\u{1F1FA}\\u{1F1F8}'], 'graphemes');\n"
        // A search engine's: the word-like words.
        "const words = [...new Intl.Segmenter(void 0, {granularity: 'word'}).segment(\"Don't stop, 3.14 rocks!\")];\n"
        "eq(words.filter(d => d.isWordLike).map(d => d.segment), [\"Don't\", 'stop', '3.14', 'rocks'], 'word-like words');\n"
        "eq(words.map(d => d.index), [0, 5, 6, 10, 11, 12, 16, 17, 22], 'word indices');\n"
        "if (words[1].isWordLike !== false || words[0].input !== \"Don't stop, 3.14 rocks!\") throw new Error('word data');\n"
        // A news site's: sentences.
        "eq([...new Intl.Segmenter('en', {granularity: 'sentence'}).segment('Hi there. How are you? Fine.')].map(d => d.segment),\n"
        "   ['Hi there. ', 'How are you? ', 'Fine.'], 'sentences');\n"
        "const s = new Intl.Segmenter('en').segment('abc');\n"
        "if (s.containing(1).segment !== 'b' || s.containing(3) !== undefined || s.containing(-1) !== undefined ||\n"
        "    s.containing(1.9).index !== 1 || 'isWordLike' in s.containing(0)) throw new Error('containing');\n"
        "eq(new Intl.Segmenter('en-US', {granularity: 'word'}).resolvedOptions(), {locale: 'en-US', granularity: 'word'}, 'options');\n"
        "try { new Intl.Segmenter('en', {granularity: 'line'}); throw new Error('no RangeError'); }\n"
        "catch (e) { if (!(e instanceof RangeError)) throw e; }\n"
        "if (Object.prototype.toString.call(new Intl.Segmenter()) !== '[object Intl.Segmenter]' ||\n"
        "    Object.prototype.toString.call(s[Symbol.iterator]()) !== '[object Segmenter String Iterator]' ||\n"
        "    [...new Intl.Segmenter().segment('')].length !== 0) throw new Error('tags');\n"
        // The door's UTF-8 to UTF-16: a string held in Latin-1 (two-byte UTF-8) and lone surrogates (three).
        "const wordsOf = t => [...new Intl.Segmenter(void 0, {granularity: 'word'}).segment(t)].map(d => [d.segment, d.index]);\n"
        "eq(wordsOf('caf\\u00E9 x'), [['caf\\u00E9', 0], [' ', 4], ['x', 5]], 'a Latin-1 string');\n"
        "eq(new Intl.Segmenter().segment('caf\\u00E9 x').containing(4).index, 4, 'containing in a Latin-1 string');\n"
        "eq(Array.from(new Intl.Segmenter().segment('\\uD800x\\uDC00'), d => d.index), [0, 1, 2], 'lone surrogates');\n"
        // A page that replaces the typed arrays' length getter does not move containing().
        "const TA = Object.getPrototypeOf(Uint32Array.prototype), length = Object.getOwnPropertyDescriptor(TA, 'length');\n"
        "Object.defineProperty(TA, 'length', {get() { return 0; }, configurable: true});\n"
        "try { eq(new Intl.Segmenter().segment('ab cd').containing(3).index, 3, 'a replaced length getter'); }\n"
        "finally { Object.defineProperty(TA, 'length', length); }\n"),
        "Intl.Segmenter answers the corpus's calls: graphemes, word-like words, sentences, containing");
    check(os64_js_install_intl(runtime, "en-US", &outcome) == OS64_JS_BAD_ARGUMENT,
          "Intl installs once and only before evaluation");
    os64_js_destroy(runtime);
    runtime = create_fixture(&config);
    if (runtime == NULL) return;
    check(os64_js_install_intl(runtime, NULL, &outcome) == OS64_JS_BAD_ARGUMENT &&
          os64_js_install_intl(runtime, "", &outcome) == OS64_JS_BAD_ARGUMENT,
          "Intl requires a default locale");
    check(os64_js_install_intl(runtime, "en-US", &outcome) == OS64_JS_OK &&
          os64_js_install_intl(runtime, "en-US", &outcome) == OS64_JS_BAD_ARGUMENT,
          "a refused locale installs nothing; a second install is refused");
    os64_js_destroy(runtime);
    /* ECMA-402's default locale is one the data holds: another is refused
     * as a setup exception, with no Intl defined. */
    runtime = create_fixture(&config);
    if (runtime == NULL) return;
    check(os64_js_install_intl(runtime, "de-DE", &outcome) == OS64_JS_EXCEPTION &&
          intl_eval(runtime, "if (typeof Intl !== 'undefined') throw new Error('Intl defined');\n"
                             "if ((1234.5).toLocaleString() !== '1234.5') throw new Error('a built-in redefined');"),
          "a default locale the data does not hold is refused, and nothing is defined or redefined");
    os64_js_destroy(runtime);

    /* The machine's zone: a rule names the zone that keeps it, by its
     * text or by the same times; a rule no zone keeps, and the kernel's
     * offset with no TZ, are offset zones; no offset is UTC. Each is held
     * by its name and by what it formats (January 1970, standard time),
     * and by a Date's text in January 1970 and July 2023: Chrome 159's in
     * the zone the rule names (the kit's chrome-like/d5/
     * chrome_datezone.txt); an offset zone's name is its offset, in the
     * form Chrome gives a zone ICU has no name for. */
    static const struct { const char *tz, *zone, *offset, *january, *july; } zones[] = {
        {"EST5EDT,M3.2.0,M11.1.0", "America/New_York", "GMT-05:00",
         "Wed Dec 31 1969 19:00:00 GMT-0500 (Eastern Standard Time)",
         "Mon Jul 10 2023 10:40:00 GMT-0400 (Eastern Daylight Time)"},
        {"CET-1CEST,M3.5.0,M10.5.0/3", "Europe/Paris", "GMT+01:00",
         "Thu Jan 01 1970 01:00:00 GMT+0100 (Central European Standard Time)",
         "Mon Jul 10 2023 16:40:00 GMT+0200 (Central European Summer Time)"},
        {"PST8PDT", "America/Los_Angeles", "GMT-08:00",
         "Wed Dec 31 1969 16:00:00 GMT-0800 (Pacific Standard Time)",
         "Mon Jul 10 2023 07:40:00 GMT-0700 (Pacific Daylight Time)"},
        {"JST-9", "Asia/Tokyo", "GMT+09:00",
         "Thu Jan 01 1970 09:00:00 GMT+0900 (Japan Standard Time)",
         "Mon Jul 10 2023 23:40:00 GMT+0900 (Japan Standard Time)"},
        {"UTC0", "UTC", "GMT+00:00",
         "Thu Jan 01 1970 00:00:00 GMT+0000 (Coordinated Universal Time)",
         "Mon Jul 10 2023 14:40:00 GMT+0000 (Coordinated Universal Time)"},
        {"XST-4:15", "+04:15", "GMT+04:15",
         "Thu Jan 01 1970 04:15:00 GMT+0415 (GMT+04:15)", "Mon Jul 10 2023 18:55:00 GMT+0415 (GMT+04:15)"},
        {NULL, "+05:30", "GMT+05:30",
         "Thu Jan 01 1970 05:30:00 GMT+0530 (GMT+05:30)", "Mon Jul 10 2023 20:10:00 GMT+0530 (GMT+05:30)"},
    };
    for (size_t i = 0; i < sizeof(zones) / sizeof(zones[0]); i++) {
        runtime = intl_fixture(&config, zones[i].tz);
        if (runtime == NULL) { check(false, "Intl installs for a host zone"); continue; }
        char source[320];
        snprintf(source, sizeof(source),
                 "const tz = new Intl.DateTimeFormat().resolvedOptions().timeZone;"
                 "if (tz !== '%s') throw new Error(tz);"
                 "const f = new Intl.DateTimeFormat('en-US', {timeZoneName: 'longOffset'}).format(0);"
                 "if (!f.endsWith(' %s')) throw new Error(f);", zones[i].zone, zones[i].offset);
        check(intl_eval(runtime, source), "the host zone follows TZ as Date does");
        char text[1024];
        snprintf(text, sizeof(text),
                 "if (String(new Date(0)) !== '%s') throw new Error(String(new Date(0)));"
                 "if (new Date(1689000000000).toString() !== '%s') throw new Error(new Date(1689000000000).toString());"
                 "if (new Date(0).toTimeString() !== '%s') throw new Error(new Date(0).toTimeString());",
                 zones[i].january, zones[i].july, strchr(zones[i].january, ':') - 2);
        check(intl_eval(runtime, text), "a Date's text names the zone as Chrome does");
        os64_js_destroy(runtime);
    }
    /* A Date's text takes the zone's standard or daylight name, the names
     * of today whatever the year: Chrome 159 names Lisbon's January 1993,
     * when Lisbon kept Central European time, "Western European Standard
     * Time" (the kit's chrome-like/d5/chrome_datezone_history.txt). The
     * names are found again when TZ changes under a running realm, and a
     * text loads none of Intl's data, which a realm's first Intl
     * construction costs hundreds of KiB. */
    runtime = intl_fixture(&config, "EST5EDT,M3.2.0,M11.1.0");
    if (runtime != NULL) {
        size_t before = os64_js_heap_bytes(runtime);
        check(intl_eval(runtime, "globalThis.t = String(new Date(0));"
                                 "if (!t.endsWith(' (Eastern Standard Time)')) throw new Error(t);"),
              "a Date's text names the zone");
        check(os64_js_heap_bytes(runtime) - before < 64 * 1024, "a Date's text loads none of Intl's data");
        setenv("TZ", "WET0WEST,M3.5.0/1,M10.5.0", 1);
        check(intl_eval(runtime, "let s = new Date(727099200000).toString(), d = new Date(742737600000).toString();"
                                 "if (!s.endsWith(' (Western European Standard Time)')) throw new Error(s);"
                                 "if (!d.endsWith(' (Western European Summer Time)')) throw new Error(d);"),
              "a Date's text follows a change of zone, with today's names in any year");
        /* A rule no zone keeps has no name, and its GMT form is the offset
         * in force at the instant, the one the text shows; at no offset
         * with daylight time to leave for it is no UTC. */
        setenv("TZ", "XST5XDT,M3.3.0,M11.3.0", 1);
        check(intl_eval(runtime, "{ let w = new Date(0).toString(), u = new Date(1689000000000).toString();"
                                 "if (w !== 'Wed Dec 31 1969 19:00:00 GMT-0500 (GMT-05:00)') throw new Error(w);"
                                 "if (u !== 'Mon Jul 10 2023 10:40:00 GMT-0400 (GMT-04:00)') throw new Error(u); }"),
              "a rule no zone keeps names the offset in force, daylight or not");
        setenv("TZ", "XST0XDT,M3.3.0,M11.3.0", 1);
        check(intl_eval(runtime, "{ let w = new Date(0).toString(), u = new Date(1689000000000).toString();"
                                 "if (w !== 'Thu Jan 01 1970 00:00:00 GMT+0000 (GMT+00:00)') throw new Error(w);"
                                 "if (u !== 'Mon Jul 10 2023 15:40:00 GMT+0100 (GMT+01:00)') throw new Error(u); }"),
              "and one at no offset with daylight time is not UTC");
        os64_js_destroy(runtime);
    }
    unsetenv("TZ");

    /* Every allocation of an install refused in turn, on the path every
     * realm after the first takes (the process keeps the compiled scripts):
     * a sticky host failure, no Intl, nothing left allocated. A stride keeps
     * the sanitized sweep short; the first allocations are each refused. */
    runtime = create_fixture(&config);
    if (runtime == NULL) return;
    size_t before = attempts;
    check(os64_js_install_intl(runtime, "en-US", &outcome) == OS64_JS_OK, "Intl allocation inventory");
    size_t inventory = attempts - before;
    os64_js_destroy(runtime);
    size_t stride = inventory / 400 + 1, swept = 0;
    for (size_t i = 1; i <= inventory; i += i < 64 ? 1 : stride, swept++) {
        runtime = create_fixture(&config);
        if (runtime == NULL) return;
        JSContext *inspection = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
        JSValue global = JS_GetGlobalObject(inspection);
        cut_arm(&engine_cut, attempts + i);
        os64_js_status_t result = os64_js_install_intl(runtime, "en-US", &outcome);
        cut_disarm(&engine_cut);
        JSValue intl = JS_GetPropertyStr(inspection, global, "Intl");
        check(result == OS64_JS_HOST_FAILURE && JS_IsUndefined(intl),
              "an Intl install refused an allocation is a sticky failure and defines nothing");
        JS_FreeValue(inspection, intl);
        JS_FreeValue(inspection, global);
        os64_js_destroy(runtime);
        check(live == 0, "a refused Intl install releases what it made");
    }
    printf("libjs intl: an install reading kept bytecode makes %zu allocations, %zu refusals swept\n",
           inventory, swept);

    /* The CLDR data is evaluated by a realm's first construction, not by
     * the install, the number tables by its first NumberFormat, PluralRules
     * or RelativeTimeFormat, the collation by its first Collator: each
     * allocation of such a construction refused in turn is the runtime's
     * sticky failure, with nothing left behind. */
    intl_first_sweep(&config, "", "function first() { new Intl.DateTimeFormat('en-US', {timeZone: 'UTC'}).format(0) }",
                     "a first construction");
    intl_first_sweep(&config, "", "function first() { new Intl.NumberFormat('en-US', {style: 'currency', currency: 'USD'}).format(1) }",
                     "a first NumberFormat");
    intl_first_sweep(&config, "new Intl.DateTimeFormat('en-US', {timeZone: 'UTC'}).format(0);",
                     "function first() { new Intl.PluralRules('en-US').select(1) }",
                     "a first PluralRules after a date format");
    intl_first_sweep(&config, "", "function first() { new Intl.RelativeTimeFormat('en-US').format(3, 'days') }",
                     "a first RelativeTimeFormat");
    intl_first_sweep(&config, "", "function first() { new Intl.ListFormat('en-US').format(['a', 'b', 'c']) }",
                     "a first ListFormat");
    intl_first_sweep(&config, "", "function first() { new Intl.Collator('en-US', {numeric: true}).compare('a10', 'a9') }",
                     "a first Collator");
    intl_statics_cases(&config);
}

/* Host tasks (CONTRACT.md § Host tasks): a function value called under one
 * deadline and job cap that span every call and checkpoint of the task. */
/* Values are looked up and freed through a context borrowed while the runtime
 * was healthy: the accessor refuses a failed runtime, and these cases go on
 * calling into one to prove it answers FAILED_RUNTIME. */
static JSContext *task_context;
static JSValue task_global(os64_js_runtime_t *runtime, const char *name)
{
    (void)runtime;
    JSValue global = JS_GetGlobalObject(task_context);
    JSValue value = JS_GetPropertyStr(task_context, global, name);
    JS_FreeValue(task_context, global);
    return value;
}
static void task_free(os64_js_runtime_t *runtime, JSValue value)
{
    (void)runtime;
    JS_FreeValue(task_context, value);
}
static os64_js_status_t task_call(os64_js_runtime_t *runtime, const char *name, bool *returned_false,
                                  os64_js_outcome_t *outcome)
{
    JSValue function = task_global(runtime, name);
    os64_js_status_t result = os64_js_call(runtime, OS64_JS_ABI_ID, function, JS_UNDEFINED, 0, NULL,
                                           returned_false, outcome);
    check(result == outcome->status, "task call status matches outcome");
    task_free(runtime, function);
    return result;
}
static JSValue native_job_throws(JSContext *context, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    return JS_ThrowTypeError(context, "native job");
}
static JSValue native_enqueue_throw(JSContext *context, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    return JS_EnqueueJob(context, native_job_throws, 0, NULL) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}
static JSValue native_task_nested(JSContext *context, JSValueConst self, int argc, JSValueConst *argv);
static os64_js_runtime_t *task_fixture(const os64_js_config_t *config, const char *source)
{
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(config);
    if (!runtime) return NULL;
    fixture_runtime = runtime;
    task_context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    check(install_native(runtime, "nest", native_task_nested) >= 0 &&
          install_native(runtime, "enqueueThrow", native_enqueue_throw) >= 0 &&
          execute_fixture(runtime, source, &outcome) == OS64_JS_OK, "task fixture defined");
    return runtime;
}
static os64_js_status_t nested_call, nested_begin;
static bool nested_turn_open;
static JSValue native_task_nested(JSContext *context, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    os64_js_outcome_t outcome;
    nested_turn_open = os64_js_turn_open(fixture_runtime);
    nested_call = os64_js_call(fixture_runtime, OS64_JS_ABI_ID, argv[0], JS_UNDEFINED, 0, NULL, NULL, &outcome);
    nested_begin = os64_js_task_begin(fixture_runtime, OS64_JS_ABI_ID, "nested", &outcome);
    /* A binding's own dispatch nests with the raw call, inside the task. */
    return argc > 0 ? JS_Call(context, argv[0], JS_UNDEFINED, 0, NULL) : JS_UNDEFINED;
}
static void task_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = task_fixture(&config,
          "globalThis.log=[];globalThis.ok=()=>{log.push('ok')};globalThis.fails=()=>{throw Error('listener')};"
          "globalThis.no=()=>false;globalThis.zero=()=>0;"
          "globalThis.later=()=>{Promise.resolve().then(()=>log.push('job'))};"
          "globalThis.reject=()=>{Promise.reject(Error('lost'))};"
          "globalThis.jobs=()=>{for(let i=0;i<60;i++)Promise.resolve().then(()=>{})};"
          "globalThis.badJob=()=>{Promise.resolve().then(()=>{throw Error('job one')});"
          "Promise.resolve().then(()=>log.push('job two'))};"
          "globalThis.native=()=>{enqueueThrow();Promise.resolve().then(()=>log.push('native after'))};"
          "globalThis.spin=()=>{for(;;){}};globalThis.nested=()=>nest(spin);globalThis.reenter=()=>nest(ok);");
    if (!runtime) return;
    JSValue ok = task_global(runtime, "ok");
    check(os64_js_call(runtime, OS64_JS_ABI_ID, ok, JS_UNDEFINED, 0, NULL, NULL, &outcome) == OS64_JS_BAD_ARGUMENT,
          "call is refused outside a task");
    check(os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_BAD_ARGUMENT &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_BAD_ARGUMENT,
          "checkpoint and task end are refused outside a task");
    check(os64_js_task_begin(runtime, "other-abi", "abi", &outcome) == OS64_JS_ABI_MISMATCH,
          "task begin checks the caller's ABI");
    check(!os64_js_turn_open(runtime) && !os64_js_turn_open(NULL),
          "no turn is open between tasks: a job queued now would be drained by nobody");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "task.js", &outcome) == OS64_JS_OK, "task opens");
    check(os64_js_turn_open(runtime), "an open task is a turn its jobs are drained in");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "second", &outcome) == OS64_JS_BUSY &&
          os64_js_eval(runtime, "true", 4, "inside", &outcome) == OS64_JS_BUSY &&
          os64_js_drain_jobs(runtime, 1, &outcome) == OS64_JS_BUSY,
          "an open task refuses a second task, eval and manual draining");
    bool returned_false = true;
    check(task_call(runtime, "fails", &returned_false, &outcome) == OS64_JS_EXCEPTION &&
          strstr(outcome.message, "listener") && !returned_false &&
          !strcmp(outcome.source_name, "task.js"), "a throwing callback reports its exception under the task name");
    check(task_call(runtime, "ok", &returned_false, &outcome) == OS64_JS_OK && !returned_false,
          "the next call in the same task still runs");
    check(task_call(runtime, "no", &returned_false, &outcome) == OS64_JS_OK && returned_false,
          "a strict false return is reported");
    check(task_call(runtime, "zero", &returned_false, &outcome) == OS64_JS_OK && !returned_false,
          "a falsy non-boolean return is not false");
    check(task_call(runtime, "reject", NULL, &outcome) == OS64_JS_OK,
          "a rejection is not judged by the call that made it");
    check(task_call(runtime, "later", NULL, &outcome) == OS64_JS_OK && outcome.jobs_pending,
          "a call leaves its jobs for the checkpoint");
    check(os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_UNHANDLED_REJECTION &&
          strstr(outcome.message, "lost") && outcome.jobs_executed == 1 && !outcome.jobs_pending,
          "a checkpoint between calls runs the job and judges the rejection");
    check(os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK,
          "a judged rejection is not reported twice");
    check(task_call(runtime, "badJob", NULL, &outcome) == OS64_JS_OK, "throwing job queued");
    check(os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_UNHANDLED_REJECTION &&
          strstr(outcome.message, "job one") && !outcome.jobs_pending,
          "a Promise reaction that throws is a rejection, and the next job still runs");
    check(task_call(runtime, "native", NULL, &outcome) == OS64_JS_OK, "throwing native job queued");
    check(os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_EXCEPTION &&
          strstr(outcome.message, "native job") && !outcome.jobs_pending,
          "a checkpoint reports the first job exception and drains the rest");
    check(task_call(runtime, "reenter", NULL, &outcome) == OS64_JS_OK &&
          nested_call == OS64_JS_BUSY && nested_begin == OS64_JS_BUSY,
          "call and task begin are refused from inside a callback");
    check(task_call(runtime, "reject", NULL, &outcome) == OS64_JS_OK, "rejection left for the end");
    check(nested_turn_open, "a callback runs inside the turn");
    check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_UNHANDLED_REJECTION,
          "task end is a final checkpoint");
    check(!os64_js_turn_open(runtime), "a closed task's turn is over");
    check(execute_fixture(runtime, "if(log.join()!=='ok,job,job two,native after,ok')throw Error(log.join())", &outcome) == OS64_JS_OK,
          "a closed task accepts evaluation and every call ran once");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "jobs", &outcome) == OS64_JS_OK, "job cap task opens");
    check(task_call(runtime, "jobs", NULL, &outcome) == OS64_JS_OK &&
          os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK && outcome.jobs_executed == 60,
          "first checkpoint counts its jobs");
    check(task_call(runtime, "jobs", NULL, &outcome) == OS64_JS_OK &&
          os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_JOBS, "the job cap spans the task's checkpoints");
    check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_JOBS, "task end closes a failed task with its sticky status");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "after", &outcome) == OS64_JS_FAILED_RUNTIME &&
          os64_js_eval(runtime, "true", 4, "after", &outcome) == OS64_JS_FAILED_RUNTIME,
          "nothing runs after a sticky task failure");
    task_free(runtime, ok);
    os64_js_destroy(runtime);

    config.limits.execution_ms = 1000;
    const char *deadline_source = "globalThis.ok=()=>{};globalThis.spin=()=>{for(;;){}};"
                                  "globalThis.nested=()=>nest(spin)";
    runtime = task_fixture(&config, deadline_source);
    if (!runtime) return;
    check(os64_js_set_execution_ms(runtime, 0, &outcome) == OS64_JS_BAD_ARGUMENT &&
          os64_js_set_execution_ms(runtime, (uint64_t)INT64_MAX, &outcome) == OS64_JS_BAD_ARGUMENT,
          "an execution limit must be positive and representable");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "armed", &outcome) == OS64_JS_OK &&
          os64_js_set_execution_ms(runtime, 5, &outcome) == OS64_JS_OK, "limit changed inside an open task");
    monotonic += 100000;
    check(task_call(runtime, "ok", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK,
          "the open task keeps the deadline it was armed with");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "rearmed", &outcome) == OS64_JS_OK, "next task opens");
    monotonic += 100000;
    check(task_call(runtime, "ok", NULL, &outcome) == OS64_JS_LIMIT && outcome.limit == OS64_JS_LIMIT_EXECUTION,
          "the next task is armed with the new limit");
    check(os64_js_heap_peak(runtime) > 0 && os64_js_heap_peak(NULL) == 0,
          "a failed runtime still answers its heap peak, and NULL answers 0");
    os64_js_destroy(runtime);

    runtime = task_fixture(&config, "globalThis.grow=()=>{globalThis.big=new Array(1<<18).fill(1)}");
    if (!runtime) return;
    size_t peak_before = os64_js_heap_peak(runtime);
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "grow", &outcome) == OS64_JS_OK &&
          task_call(runtime, "grow", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK, "a task that grows the heap runs");
    size_t peak_grown = os64_js_heap_peak(runtime);
    check(peak_grown >= peak_before + ((size_t)4 << 20), "the heap peak rises with what the script made");
    check(execute_fixture(runtime, "big=null", &outcome) == OS64_JS_OK && os64_js_heap_peak(runtime) >= peak_grown,
          "and never falls once the script lets it go");
    os64_js_destroy(runtime);

    /* MEMORY_CENSUS.md § 5: the live charge follows what script holds, both
     * ways, and the census counts what was made. */
    runtime = task_fixture(&config, "globalThis.make=()=>{globalThis.many=[];"
                                    "for(var i=0;i<20000;i++)many.push({i:i,s:'x'+i})}");
    if (!runtime) return;
    size_t live_before = os64_js_heap_bytes(runtime);
    os64_js_heap_census_t census_before, census_after;
    check(os64_js_heap_census(runtime, &census_before) && census_before.charged_bytes == live_before,
          "a census reads the live charge");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "make", &outcome) == OS64_JS_OK &&
          task_call(runtime, "make", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK, "a task that makes objects runs");
    size_t live_grown = os64_js_heap_bytes(runtime);
    check(live_grown > live_before + ((size_t)1 << 20) && live_grown <= os64_js_heap_peak(runtime),
          "the live charge rises with what script made, and never past the peak");
    check(os64_js_heap_census(runtime, &census_after) &&
          census_after.objects >= census_before.objects + 20000 &&
          census_after.strings >= census_before.strings + 20000 && census_after.object_bytes > 0,
          "the census counts the objects and strings made");
    check(execute_fixture(runtime, "many=null", &outcome) == OS64_JS_OK, "script lets them go");
    JS_RunGC(JS_GetRuntime(os64_js_context(runtime, OS64_JS_ABI_ID, &outcome)));
    check(os64_js_heap_bytes(runtime) < live_grown - ((size_t)1 << 20), "the live charge falls when they are collected");
    os64_js_heap_census_t none;
    check(!os64_js_heap_census(NULL, &none) && none.objects == 0 && os64_js_heap_bytes(NULL) == 0,
          "NULL has no census and no charge");
    os64_js_destroy(runtime);

    /* libjs patch 0068: the bytes the engine's blocks hold, counted as they
     * go, agree with a walk of its arenas after churn and after a
     * collection, follow a large block both ways, and never pass the
     * charge; the limit is the engine's own. (Under ASan every block is
     * large and the walk reads 0 beside a count of 0.) The teardown's
     * remainder is the suite's OS64_JS_TEARDOWN_CHECK, at every destroy
     * whose leak report is clean. */
    runtime = task_fixture(&config, "globalThis.churn=()=>{var a=[];for(var i=0;i<30000;i++){"
                                    "a.push({i:i,s:'y'+i});if(i%3==0)a.pop()}globalThis.kept=a}");
    if (!runtime) return;
    JSRuntime *engine = JS_GetRuntime(os64_js_context(runtime, OS64_JS_ABI_ID, &outcome));
    size_t counted = 0, walked = 1;
    os64_js_collector_t collector;
    os64_js_collector(runtime, &collector);
    check(os64_js_heap_limit(runtime) > 0 && os64_js_heap_limit(runtime) == collector.limit,
          "the heap's limit is the engine's memory limit");
    size_t used_made = os64_js_heap_used(runtime);
    check(used_made > 0 && used_made <= os64_js_heap_bytes(runtime), "a new runtime's used bytes are at most its charge");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "churn", &outcome) == OS64_JS_OK &&
          task_call(runtime, "churn", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK, "a task that churns objects runs");
    JS_WalkMallocSmallUsed(engine, &counted, &walked);
    check(counted == walked, "after churn the small blocks' count is what a walk of the arenas finds");
    size_t used_churned = os64_js_heap_used(runtime);
    check(used_churned > used_made + ((size_t)1 << 20) && used_churned <= os64_js_heap_bytes(runtime),
          "used rises with what script holds, and stays at most the charge");
    check(execute_fixture(runtime, "globalThis.big=new ArrayBuffer(1<<22)", &outcome) == OS64_JS_OK &&
          os64_js_heap_used(runtime) >= used_churned + ((size_t)4 << 20) &&
          os64_js_heap_used(runtime) <= os64_js_heap_bytes(runtime), "a large block counts at its size");
    check(execute_fixture(runtime, "kept=null;big=null", &outcome) == OS64_JS_OK, "script lets them go");
    JS_RunGC(engine);
    JS_WalkMallocSmallUsed(engine, &counted, &walked);
    check(counted == walked, "after a collection the small blocks' count is what the walk finds");
    check(os64_js_heap_used(runtime) < used_churned - ((size_t)1 << 20), "used falls when they are collected");
    check(os64_js_heap_used(NULL) == 0 && os64_js_heap_limit(NULL) == 0, "NULL has no used bytes and no limit");
    os64_js_destroy(runtime);

    /* A peak only a resize reaches: one array grown by reallocation to
     * 4 MB and let go before anything else is allocated. */
    runtime = task_fixture(&config, "globalThis.burst=()=>{(function(){var a=[];"
                                    "for(var i=0;i<(1<<18);i++)a.push(1);})()}");
    if (!runtime) return;
    peak_before = os64_js_heap_peak(runtime);
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "burst", &outcome) == OS64_JS_OK &&
          task_call(runtime, "burst", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK, "a task that grows one array runs");
    check(os64_js_heap_peak(runtime) >= peak_before + ((size_t)2 << 20),
          "the heap peak follows a block that grows in place of another");
    os64_js_destroy(runtime);

    runtime = task_fixture(&config, deadline_source);
    if (!runtime) return;
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "overrun", &outcome) == OS64_JS_OK, "overrun task opens");
    clock_step = 1000;
    check(task_call(runtime, "nested", NULL, &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_EXECUTION, "a binding's nested raw call is bounded by the task");
    clock_step = 0;
    check(task_call(runtime, "ok", NULL, &outcome) == OS64_JS_FAILED_RUNTIME &&
          os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_FAILED_RUNTIME,
          "every later entry of the task answers failed");
    check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_LIMIT &&
          outcome.limit == OS64_JS_LIMIT_EXECUTION && !strcmp(outcome.source_name, "overrun"),
          "task end reports the overrun");
    check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_FAILED_RUNTIME,
          "a closed failed task is not closed twice");
    os64_js_destroy(runtime);
    fixture_runtime = NULL;
    task_context = NULL;
}
/* A script host (CONTRACT.md § A script host): every exception the wrapper
 * catches is handed to it, rejections wait for it to take them, and a
 * handler added to one it took is reported to it. */
static char host_heard[512];
static unsigned host_exceptions, host_handled;
static JSValue host_handled_promise;
static void host_note(JSContext *context, const char *what, JSValue value)
{
    const char *text = JS_ToCString(context, value);
    size_t at = strlen(host_heard);
    snprintf(host_heard + at, sizeof(host_heard) - at, "%s%s:%s", at ? "," : "", what, text ? text : "?");
    if (text) JS_FreeCString(context, text);
    else JS_FreeValue(context, JS_GetException(context));
}
static void host_exception(void *opaque, JSContext *context, JSValue error)
{
    check(opaque == &host_heard, "a script host hears its own opaque");
    host_exceptions++;
    host_note(context, "exception", error);
}
static void host_handled_hook(void *opaque, JSContext *context, JSValue promise)
{
    (void)opaque; (void)context;
    host_handled++;
    host_handled_promise = promise;
}
/* The script on the stack as a promise is rejected: 7 for the fixture's
 * own evaluation, which defines `reject`, else 1. */
static uint32_t host_rejected_hook(void *opaque, JSContext *context, JSValue promise)
{
    (void)opaque; (void)promise;
    uint32_t answer = 1;
    for (int n = 0; n < 8 && answer == 1; n++) {
        JSAtom name = JS_GetScriptOrModuleName(context, n);
        if (name == JS_ATOM_NULL) continue;
        const char *text = JS_AtomToCString(context, name);
        if (text != NULL && !strcmp(text, "runtime-fixture.js")) answer = 7;
        if (text != NULL) JS_FreeCString(context, text);
        JS_FreeAtom(context, name);
    }
    return answer;
}
static bool host_value_is(JSValue value, const char *want)
{
    const char *text = JS_ToCString(task_context, value);
    bool same = text != NULL && !strcmp(text, want);
    if (text) JS_FreeCString(task_context, text);
    return same;
}
static JSValue native_take(JSContext *context, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    JSValue promise, reason;
    bool taken = os64_js_take_rejection(fixture_runtime, OS64_JS_ABI_ID, &promise, &reason, NULL);
    return JS_NewBool(context, taken);
}
static void script_host_cases(void)
{
    os64_js_config_t config = fixture_config();
    config.limits.jobs_per_turn = 100000;   /* a catch is a job */
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = task_fixture(&config,
          "globalThis.rejected=[];globalThis.reject=n=>{for(let i=0;i<n;i++)rejected.push(Promise.reject('r'+i))};"
          "globalThis.handleAll=()=>{for(let i=rejected.length;i-->0;)rejected[i].catch(()=>{});rejected=[]};"
          "globalThis.fails=()=>{throw Error('called')};"
          "globalThis.jobThrows=()=>{queueJob()};"
          "globalThis.taken=null;globalThis.keep=()=>{taken=Promise.reject('kept')};"
          "globalThis.handleKept=()=>{taken.catch(()=>{})};");
    if (!runtime) return;
    check(install_native(runtime, "takeInside", native_take) >= 0 &&
          install_native(runtime, "queueJob", native_enqueue_throw) >= 0, "script host natives installed");
    JSValue promise, reason;
    check(!os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL) &&
          JS_IsUndefined(promise) && JS_IsUndefined(reason), "nothing is taken without a script host");
    const os64_js_script_host_t host = {&host_heard, host_exception, host_handled_hook, host_rejected_hook};
    check(os64_js_set_script_host(runtime, "other-abi", &host, &outcome) == OS64_JS_ABI_MISMATCH &&
          os64_js_set_script_host(runtime, OS64_JS_ABI_ID, &host, &outcome) == OS64_JS_OK, "a script host is set");
    check(execute_fixture(runtime, "throw Error('evaluated')", &outcome) == OS64_JS_EXCEPTION &&
          strstr(outcome.message, "evaluated") && !strcmp(host_heard, "exception:Error: evaluated"),
          "an evaluation's exception reaches the host and its outcome both");
    check(execute_fixture(runtime, "reject(3)", &outcome) == OS64_JS_OK,
          "with a script host a turn's rejections are not its outcome");
    uint32_t tag = 0;
    check(os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, &tag) &&
          JS_IsObject(promise) && host_value_is(reason, "r0"), "the oldest rejection is taken first");
    check(tag == 7, "with the host's answer, asked while the script that rejected was on the stack");
    task_free(runtime, promise);
    task_free(runtime, reason);
    check(execute_fixture(runtime, "handleAll()", &outcome) == OS64_JS_OK &&
          host_handled == 1 && !os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL),
          "rejections handled before they were taken are gone; a taken one's handler reaches the host");
    check(execute_fixture(runtime, "reject(5000);handleAll()", &outcome) == OS64_JS_OK &&
          !os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL),
          "five thousand rejections handled newest first leave nothing to take");
    check(execute_fixture(runtime, "reject(2);if(takeInside())throw Error('taken inside')", &outcome) == OS64_JS_OK,
          "nothing is taken from inside a call");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "hosted", &outcome) == OS64_JS_OK &&
          task_call(runtime, "jobThrows", NULL, &outcome) == OS64_JS_OK && outcome.jobs_pending &&
          !os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL),
          "nothing is taken while jobs are runnable");
    host_heard[0] = '\0';
    check(os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_EXCEPTION &&
          !strcmp(host_heard, "exception:TypeError: native job"), "a checkpoint's job exception reaches the host");
    check(task_call(runtime, "fails", NULL, &outcome) == OS64_JS_EXCEPTION &&
          !strcmp(host_heard, "exception:TypeError: native job,exception:Error: called"),
          "a call's exception reaches the host");
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, &host, &outcome) == OS64_JS_OK,
          "a script host may be set between a task's calls");
    for (int i = 0; i < 2; i++) {
        check(os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL) &&
              host_value_is(reason, i == 0 ? "r0" : "r1"), "the rest are taken in order after the checkpoint");
        task_free(runtime, promise);
        task_free(runtime, reason);
    }
    host_handled = 0;
    check(task_call(runtime, "keep", NULL, &outcome) == OS64_JS_OK &&
          os64_js_checkpoint(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK &&
          os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL),
          "a rejection is taken inside a task");
    check(task_call(runtime, "handleKept", NULL, &outcome) == OS64_JS_OK && host_handled == 1 &&
          JS_VALUE_GET_PTR(host_handled_promise) == JS_VALUE_GET_PTR(promise),
          "a handler added to it later names it to the host");
    task_free(runtime, promise);
    task_free(runtime, reason);
    check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK, "the hosted task closes clean");
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, NULL, &outcome) == OS64_JS_OK &&
          execute_fixture(runtime, "reject(1)", &outcome) == OS64_JS_UNHANDLED_REJECTION,
          "a cleared host gives the checkpoint its rejections back");
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, &host, &outcome) == OS64_JS_OK &&
          execute_fixture(runtime, "reject(1)", &outcome) == OS64_JS_OK, "left for a host at destruction");
    os64_js_destroy(runtime);
    runtime = task_fixture(&config, "globalThis.spin=()=>{for(;;){}};");
    if (!runtime) return;
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, &host, &outcome) == OS64_JS_OK, "second host set");
    host_heard[0] = '\0';
    host_exceptions = 0;
    clock_step = 1000000;
    check(execute_fixture(runtime, "spin()", &outcome) == OS64_JS_LIMIT && host_exceptions == 0,
          "an exception a sticky failure threw is not the host's");
    clock_step = 0;
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, NULL, &outcome) == OS64_JS_OK,
          "a host is cleared from a failed runtime");
    os64_js_destroy(runtime);
    fixture_runtime = NULL;
    task_context = NULL;
}
/* ES modules (CONTRACT.md § Modules): a graph compiled unresolved and run
 * once every module is compiled, the loader for what was not compiled, and
 * a module's failure as its own outcome, never an unhandled rejection. */
static const char *const module_store[][2] = {
    {"https://m.test/a.js", "import {b} from './b.js'; export const a = 'a' + b; globalThis.order += 'a';"},
    {"https://m.test/b.js", "export const b = 'b'; globalThis.order += 'b';"},
    {"https://m.test/c1.js", "import {c2} from './c2.js'; export const c1 = 'c1'; globalThis.order += 'c1' + c2;"},
    {"https://m.test/c2.js", "import {c1} from './c1.js'; export const c2 = 'c2'; globalThis.order += 'c2';"},
    {"https://m.test/lazy.js", "export default 'lazy';"},
    {"https://m.test/dyn.js", "export default 'dyn';"},
    {"https://m.test/bad.js", "export const x = ;"},
    /* The loader answers for every module it knows, as a host's map does:
     * a failed run unlists the modules no run resolved (CONTRACT.md). */
    {"https://m.test/shared.js", "import './b.js'; import {late} from './late.js'; globalThis.shared = late;"},
    {"https://m.test/first.js", "import './shared.js';"},
    {"https://m.test/second.js", "import './shared.js';"},
    /* Cycles whose entry's own import fails: every member points back at it. */
    {"https://m.test/cyc-e.js", "import './cyc-a.js'; import 'bare';"},
    {"https://m.test/cyc-a.js", "import './cyc-e.js';"},
    {"https://m.test/cyc-g.js", "import './cyc-a.js';"},
    {"https://m.test/dyn-x.js", "import './dyn-y.js'; import 'bare';"},
    {"https://m.test/dyn-y.js", "import './dyn-x.js';"},
};
static unsigned module_loads;
static char module_requests[256];
static const char *module_late;     /* late.js's source, once it is there */
static char *module_resolve(void *opaque, const char *base, const char *specifier)
{
    check(opaque == module_store, "the loader hears its own opaque");
    if (strncmp(specifier, "./", 2) != 0) return NULL;      /* a bare name names nothing here */
    const char *slash = strrchr(base, '/');
    size_t keep = slash != NULL ? (size_t)(slash - base + 1) : 0;
    char *name = os64_malloc(keep + strlen(specifier + 2) + 1);
    if (name == NULL) return NULL;
    memcpy(name, base, keep);
    strcpy(name + keep, specifier + 2);
    return name;
}
static const char *module_text(const char *name)
{
    if (!strcmp(name, "https://m.test/late.js")) return module_late;
    for (size_t i = 0; i < sizeof(module_store) / sizeof(module_store[0]); i++)
        if (!strcmp(name, module_store[i][0])) return module_store[i][1];
    return NULL;
}
static bool module_source(void *opaque, const char *name, const char **bytes, size_t *length)
{
    (void)opaque;
    module_loads++;
    *bytes = module_text(name);
    *length = *bytes != NULL ? strlen(*bytes) : 0;
    return *bytes != NULL;
}
static void module_request(void *opaque, const char *specifier)
{
    (void)opaque;
    size_t at = strlen(module_requests);
    snprintf(module_requests + at, sizeof(module_requests) - at, "%s%s", at ? "," : "", specifier);
}
static os64_js_module_t *module_compile(os64_js_runtime_t *runtime, const char *name, const char *source,
                                        os64_js_outcome_t *outcome)
{
    if (source == NULL) source = module_text(name);
    os64_js_module_t *module = NULL;
    os64_js_status_t result = os64_js_module_compile(runtime, OS64_JS_ABI_ID, source, strlen(source), name,
                                                     NULL, &module, outcome);
    check(result == outcome->status, "module compile status matches outcome");
    return module;
}
/* One task around a module's run, as a browser's script task is. */
static os64_js_status_t module_task(os64_js_runtime_t *runtime, os64_js_module_t *module, os64_js_outcome_t *outcome)
{
    os64_js_outcome_t closing;
    if (os64_js_task_begin(runtime, OS64_JS_ABI_ID, "module", outcome) != OS64_JS_OK) return outcome->status;
    os64_js_status_t result = os64_js_module_run(runtime, OS64_JS_ABI_ID, module, outcome);
    os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing);
    return result;
}
static void module_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = task_fixture(&config, "globalThis.order = '';");
    if (!runtime) return;
    const os64_js_module_loader_t loader = {(void *)module_store, module_resolve, module_source, NULL, NULL};
    check(os64_js_set_module_loader(runtime, "other-abi", &loader, &outcome) == OS64_JS_ABI_MISMATCH &&
          os64_js_set_module_loader(runtime, OS64_JS_ABI_ID, &loader, &outcome) == OS64_JS_OK, "a module loader is set");
    /* The runtime copies the struct whole, so its layout is the identifier's:
     * a host built when it had no `meta` is refused. */
    check(sizeof(loader) == 40 &&
          os64_js_set_module_loader(runtime, "os64-js/9;quickjs=2026-06-04;lp64;value=16;limb=64;atomics=0", &loader,
                                    &outcome) == OS64_JS_ABI_MISMATCH,
          "a loader of another layout is of another ABI identifier");
    JSValue raw = JS_Eval(task_context, "1", 1, "raw", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_NO_RESOLVE);
    check(JS_IsException(raw), "the engine refuses NO_RESOLVE outside a compiled-only module");
    JS_FreeValue(task_context, JS_GetException(task_context));

    // A graph: each module compiled as its source arrives, then run.
    os64_js_module_t *a = module_compile(runtime, "https://m.test/a.js", NULL, &outcome);
    check(a != NULL && outcome.status == OS64_JS_OK, "an entry compiles unresolved, its import not there yet");
    module_requests[0] = '\0';
    check(os64_js_module_requests(runtime, OS64_JS_ABI_ID, a, module_request, NULL, &outcome) == OS64_JS_OK &&
          !strcmp(module_requests, "./b.js"), "its request is named before it is resolved");
    os64_js_module_t *b = module_compile(runtime, "https://m.test/b.js", NULL, &outcome);
    check(os64_js_module_state(runtime, a, NULL) == OS64_JS_MODULE_UNRUN, "a compiled module is unrun");
    check(os64_js_module_run(runtime, OS64_JS_ABI_ID, a, &outcome) == OS64_JS_BAD_ARGUMENT,
          "a module runs only inside a task");
    module_loads = 0;
    check(module_task(runtime, a, &outcome) == OS64_JS_OK && os64_js_module_state(runtime, a, NULL) == OS64_JS_MODULE_FULFILLED,
          "the graph runs once every module is compiled");
    JSValue order = task_global(runtime, "order");
    check(host_value_is(order, "ba") && module_loads == 0, "its import first, found by name, no load asked");
    task_free(runtime, order);
    check(module_task(runtime, a, &outcome) == OS64_JS_BAD_ARGUMENT, "a module is run once");

    // An inline module: a name of its own, the document's URL for import.meta.
    const char *inline_source = "import {b} from './b.js'; globalThis.meta = import.meta.url; globalThis.inlineB = b;";
    os64_js_module_t *inline_module = NULL;
    check(os64_js_module_compile(runtime, OS64_JS_ABI_ID, inline_source, strlen(inline_source),
                                 "https://m.test/page#inline-1", "https://m.test/page", &inline_module, &outcome) == OS64_JS_OK &&
          module_task(runtime, inline_module, &outcome) == OS64_JS_OK, "an inline module runs");
    JSValue meta = task_global(runtime, "meta"), inline_b = task_global(runtime, "inlineB");
    order = task_global(runtime, "order");
    check(host_value_is(meta, "https://m.test/page") && host_value_is(inline_b, "b") && host_value_is(order, "ba"),
          "import.meta.url is the URL it was given, and b is not evaluated again");
    task_free(runtime, meta); task_free(runtime, inline_b); task_free(runtime, order);

    // A cycle links, each module once, the one first imported finishing first.
    os64_js_module_t *c1 = module_compile(runtime, "https://m.test/c1.js", NULL, &outcome);
    os64_js_module_t *c2 = module_compile(runtime, "https://m.test/c2.js", NULL, &outcome);
    check(module_task(runtime, c1, &outcome) == OS64_JS_OK && os64_js_module_state(runtime, c1, NULL) == OS64_JS_MODULE_FULFILLED,
          "a cycle links and runs");
    order = task_global(runtime, "order");
    check(host_value_is(order, "bac2c1c2"), "its modules once each, the imported one first");
    task_free(runtime, order);

    // What was not compiled is the loader's, and a dynamic import() too.
    os64_js_module_t *lazy = module_compile(runtime, "https://m.test/entry.js",
        "import lazy from './lazy.js'; globalThis.lazy = lazy; import('./dyn.js').then(m => globalThis.dyn = m.default);",
        &outcome);
    module_loads = 0;
    check(module_task(runtime, lazy, &outcome) == OS64_JS_OK && module_loads == 2 &&
          os64_js_module_state(runtime, lazy, NULL) == OS64_JS_MODULE_FULFILLED,
          "a module nobody compiled is loaded, and import() is answered inside the task");
    JSValue lazy_value = task_global(runtime, "lazy"), dyn_value = task_global(runtime, "dyn");
    check(host_value_is(lazy_value, "lazy") && host_value_is(dyn_value, "dyn"), "both are what the loader answered");
    task_free(runtime, lazy_value); task_free(runtime, dyn_value);

    // The request list, in source order, export-from included.
    os64_js_module_t *asks = module_compile(runtime, "https://m.test/asks.js",
        "import './b.js'; export * from './c2.js'; import {q} from './q.js';", &outcome);
    module_requests[0] = '\0';
    check(os64_js_module_requests(runtime, OS64_JS_ABI_ID, asks, module_request, NULL, &outcome) == OS64_JS_OK &&
          !strcmp(module_requests, "./b.js,./c2.js,./q.js"), "requests in source order, export-from among them");

    // Failures, each the module's own.
    const os64_js_script_host_t host = {&host_heard, host_exception, host_handled_hook, host_rejected_hook};
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, &host, &outcome) == OS64_JS_OK, "module script host set");
    host_heard[0] = '\0';
    check(module_compile(runtime, "https://m.test/bad.js", NULL, &outcome) == NULL && outcome.status == OS64_JS_EXCEPTION &&
          strstr(outcome.message, "SyntaxError") != NULL && host_heard[0] == '\0',
          "a syntax error is the compile's exception alone, never the script host's");
    check(module_task(runtime, asks, &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "q.js") != NULL &&
          os64_js_module_state(runtime, asks, NULL) == OS64_JS_MODULE_REJECTED, "an import nobody can load fails the run");
    os64_js_module_t *nope = module_compile(runtime, "https://m.test/nope.js", "import {nope} from './b.js';", &outcome);
    check(module_task(runtime, nope, &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "nope") != NULL,
          "an export that is not there fails the link");
    host_heard[0] = '\0';
    os64_js_module_t *boom = module_compile(runtime, "https://m.test/boom.js", "throw Error('boom');", &outcome);
    os64_js_outcome_t failure;
    JSValue promise, reason;
    check(module_task(runtime, boom, &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "boom") != NULL &&
          os64_js_module_state(runtime, boom, &failure) == OS64_JS_MODULE_REJECTED && strstr(failure.message, "boom") != NULL,
          "an evaluation that throws is the run's exception and the module's failure");
    check(!strcmp(host_heard, "exception:Error: boom") &&
          !os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL),
          "reported to the host once as an exception, never as an unhandled rejection");
    // A module that failed, run again: a second script element naming it.
    host_heard[0] = '\0';
    os64_js_module_t *again = module_compile(runtime, "https://m.test/again.js",
        "globalThis.runs = (globalThis.runs || 0) + 1; throw Error('again');", &outcome);
    check(module_task(runtime, again, &outcome) == OS64_JS_EXCEPTION && !strcmp(host_heard, "exception:Error: again"),
          "a module fails its first run");
    host_heard[0] = '\0';
    os64_js_status_t rerun = module_task(runtime, again, &outcome);
    JSValue runs = task_global(runtime, "runs");
    check(rerun == OS64_JS_EXCEPTION && strstr(outcome.message, "again") != NULL &&
          !strcmp(host_heard, "exception:Error: again") && host_value_is(runs, "1"),
          "run again it throws its failure again, its body not evaluated twice");
    task_free(runtime, runs);
    host_heard[0] = '\0';
    check(module_task(runtime, nope, &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "nope") != NULL &&
          os64_js_module_state(runtime, nope, NULL) == OS64_JS_MODULE_REJECTED && strstr(host_heard, "nope") != NULL,
          "one that never linked is tried again, and fails as it did");

    // A top-level await: pending across turns, settled when what it awaits is.
    os64_js_module_t *waits = module_compile(runtime, "https://m.test/waits.js",
        "await new Promise(r => globalThis.release = r); globalThis.after = 'after';", &outcome);
    check(module_task(runtime, waits, &outcome) == OS64_JS_OK && os64_js_module_state(runtime, waits, NULL) == OS64_JS_MODULE_PENDING,
          "an awaiting module is pending after its task, its jobs drained");
    os64_js_outcome_t closing;
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "release", &outcome) == OS64_JS_OK &&
          task_call(runtime, "release", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_OK &&
          os64_js_module_state(runtime, waits, NULL) == OS64_JS_MODULE_FULFILLED, "and fulfilled in a later task");
    os64_js_module_t *later = module_compile(runtime, "https://m.test/later.js",
        "await new Promise((_, j) => globalThis.failLater = () => j(Error('later')));", &outcome);
    host_heard[0] = '\0';
    check(module_task(runtime, later, &outcome) == OS64_JS_OK &&
          os64_js_task_begin(runtime, OS64_JS_ABI_ID, "fail", &outcome) == OS64_JS_OK &&
          task_call(runtime, "failLater", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_EXCEPTION &&
          strstr(closing.message, "later") != NULL && !strcmp(closing.source_name, "https://m.test/later.js") &&
          os64_js_module_state(runtime, later, &failure) == OS64_JS_MODULE_REJECTED && strstr(failure.message, "later") != NULL,
          "a rejection after a turn is the module's failure, and the outcome of the call that surfaced it, "
          "under the module's name");
    check(!strcmp(host_heard, "exception:Error: later") &&
          !os64_js_take_rejection(runtime, OS64_JS_ABI_ID, &promise, &reason, NULL),
          "heard as an exception, and not left as an unhandled rejection");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "next", &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_OK,
          "and reported once: the next call's outcome is its own");

    // A late failure while an import() of the module waits: the import's
    // handler on the evaluation means the tracker never hears it, and the
    // module's own watch does.
    os64_js_module_t *awaited = module_compile(runtime, "https://m.test/awaited.js",
        "await new Promise((_, j) => globalThis.failAwaited = () => j(Error('awaited')));", &outcome);
    os64_js_module_t *importer = module_compile(runtime, "https://m.test/importer.js",
        "import('./awaited.js').catch(e => globalThis.importSaw = String(e));", &outcome);
    host_heard[0] = '\0';
    check(module_task(runtime, awaited, &outcome) == OS64_JS_OK && module_task(runtime, importer, &outcome) == OS64_JS_OK &&
          os64_js_task_begin(runtime, OS64_JS_ABI_ID, "fail", &outcome) == OS64_JS_OK &&
          task_call(runtime, "failAwaited", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_EXCEPTION &&
          strstr(closing.message, "awaited") != NULL && !strcmp(closing.source_name, "https://m.test/awaited.js") &&
          !strcmp(host_heard, "exception:Error: awaited"),
          "a late failure an import() also waits on is the module's failure, reported once");
    JSValue saw = task_global(runtime, "importSaw");
    check(host_value_is(saw, "Error: awaited"), "and the import's own catch still hears it");
    task_free(runtime, saw);

    // Two late failures surfaced by one call: the first is that call's
    // outcome, the second the next call's.
    os64_js_module_t *one = module_compile(runtime, "https://m.test/one.js",
        "await new Promise((_, j) => globalThis.failOne = () => j(Error('one')));", &outcome);
    os64_js_module_t *two = module_compile(runtime, "https://m.test/two.js",
        "await new Promise((_, j) => globalThis.failTwo = () => j(Error('two')));", &outcome);
    check(module_task(runtime, one, &outcome) == OS64_JS_OK && module_task(runtime, two, &outcome) == OS64_JS_OK,
          "two awaiting modules run");
    const char *both = "globalThis.failBoth = () => { failOne(); failTwo(); };";
    check(os64_js_eval(runtime, both, strlen(both), "both", &outcome) == OS64_JS_OK, "a function failing both is made");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "both", &outcome) == OS64_JS_OK &&
          task_call(runtime, "failBoth", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_EXCEPTION &&
          !strcmp(closing.source_name, "https://m.test/one.js"),
          "the first late failure is the outcome of the call that surfaced both");
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "after", &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_EXCEPTION &&
          !strcmp(closing.source_name, "https://m.test/two.js"),
          "the second is the next call's, so neither is lost");

    // A module two graphs share, whose resolve fails partway in the first
    // (one import found, one not): marked unresolved again, so the second
    // graph resolves it afresh once the missing one is there, rather than
    // linking through the import it never found (patch 0012, found by WPT).
    // The shared module is acyclic; the cycles below are the cases where a
    // module whose own resolve SUCCEEDED points at the one that failed.
    module_late = NULL;
    os64_js_module_t *shared = module_compile(runtime, "https://m.test/shared.js", NULL, &outcome);
    os64_js_module_t *first = module_compile(runtime, "https://m.test/first.js", NULL, &outcome);
    os64_js_module_t *second = module_compile(runtime, "https://m.test/second.js", NULL, &outcome);
    check(module_task(runtime, first, &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "late.js") != NULL,
          "a shared module's missing import fails the first graph's run");
    module_late = "export const late = 'late';";
    check(module_task(runtime, second, &outcome) == OS64_JS_OK &&
          os64_js_module_state(runtime, second, NULL) == OS64_JS_MODULE_FULFILLED,
          "the second graph resolves the shared module afresh and runs");
    JSValue late = task_global(runtime, "shared");
    check(host_value_is(late, "late"), "with the import that arrived");
    task_free(runtime, late);
    (void)shared;

    // A cycle whose entry fails after its member resolved back to it: the
    // member is not left resolved through a module the failure unlisted
    // (or freed), so a later graph reaching the member resolves it again
    // and fails cleanly, rather than linking through the dead entry. Each
    // module's handle held, as a page's map holds them.
    os64_js_module_t *cyc_e = module_compile(runtime, "https://m.test/cyc-e.js", NULL, &outcome);
    os64_js_module_t *cyc_a = module_compile(runtime, "https://m.test/cyc-a.js", NULL, &outcome);
    os64_js_module_t *cyc_g = module_compile(runtime, "https://m.test/cyc-g.js", NULL, &outcome);
    check(module_task(runtime, cyc_e, &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "bare") != NULL,
          "a cycle's entry fails on its own import");
    check(module_task(runtime, cyc_g, &outcome) == OS64_JS_EXCEPTION && strstr(outcome.message, "bare") != NULL,
          "a later graph through the cycle's member fails the same way, linking nothing");
    (void)cyc_a;
    // The same cycle reached by import(), where the loader compiles both
    // and the failure frees the entry outright.
    os64_js_module_t *dyn = module_compile(runtime, "https://m.test/dyn-entry.js",
        "import('./dyn-x.js').catch(e => { globalThis.xerr = String(e); return import('./dyn-y.js'); })"
        ".catch(e => globalThis.yerr = String(e));", &outcome);
    check(module_task(runtime, dyn, &outcome) == OS64_JS_OK, "an entry importing a failing cycle runs");
    JSValue xerr = task_global(runtime, "xerr"), yerr = task_global(runtime, "yerr");
    check(JS_IsString(xerr) && JS_IsString(yerr), "both imports reject, the second through the freed entry's member");
    task_free(runtime, xerr); task_free(runtime, yerr);

    os64_js_module_release(runtime, b);
    os64_js_module_release(runtime, NULL);
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, NULL, &outcome) == OS64_JS_OK, "module script host cleared");
    (void)c2;
    os64_js_destroy(runtime);       /* the handles still held go with it */
    fixture_runtime = NULL;
    task_context = NULL;
}
/* The import() a loader is asked for (os64_js_realm_import_call; libjs patch
 * 0071) and the words its failures throw (runtime/words.inc). Each ask is
 * written down as the loader saw it: a specifier with `!` when it is the
 * call's own, a module's name with the call's number. */
static char import_asks[512];
static os64_js_realm_t *import_realm;
static uint64_t import_failed_at;       /* the calls made when gone.js was first refused */
static bool import_shared_late;         /* a call later than that found it refused */
static void import_ask(const char *mark, const char *what)
{
    size_t at = strlen(import_asks);
    snprintf(import_asks + at, sizeof(import_asks) - at, "%s%s%s", at ? "," : "", mark, what);
}
static char *import_call_resolve(void *opaque, const char *base, const char *specifier)
{
    (void)opaque;
    os64_js_import_call_t call;
    os64_js_realm_import_call(import_realm, &call);
    if (call.own) import_ask("!", specifier);
    return module_resolve((void *)module_store, base, specifier);
}
static bool import_call_source(void *opaque, const char *name, const char **bytes, size_t *length)
{
    (void)opaque;
    os64_js_import_call_t call;
    os64_js_realm_import_call(import_realm, &call);
    const char *leaf = strrchr(name, '/') + 1;
    char number[24];
    snprintf(number, sizeof(number), "%llu:", (unsigned long long)call.call);
    import_ask(number, leaf);
    *bytes = !strcmp(leaf, "one.js") ? "import './two.js'; import './b.js';"
           : !strcmp(leaf, "two.js") ? "import './gone.js';"
           : !strcmp(leaf, "bare.js") ? "import 'inner';"
           : !strcmp(leaf, "b.js") ? "export const b = 1;" : NULL;
    if (*bytes == NULL && !strcmp(leaf, "gone.js")) {
        if (import_failed_at == 0) import_failed_at = call.calls;
        else if (call.call > import_failed_at) import_shared_late = true;
    }
    *length = *bytes != NULL ? strlen(*bytes) : 0;
    return *bytes != NULL;
}
static bool import_call_baseless(void *opaque, const char *base)
{
    (void)opaque;
    return !strcmp(base, "https://m.test/far.js");
}
/* `source` run as the classic script `name`, its import()s settled. */
static bool import_calls_run(os64_js_runtime_t *runtime, const char *name, const char *source)
{
    os64_js_outcome_t outcome;
    import_asks[0] = '\0';
    return os64_js_run(runtime, source, strlen(source), name, &outcome) == OS64_JS_OK;
}
static bool import_calls_said(os64_js_runtime_t *runtime, const char *want)
{
    JSValue said = task_global(runtime, "said");
    bool is = host_value_is(said, want);
    if (!is) {
        const char *text = JS_ToCString(task_context, said);
        fprintf(stderr, "said %s, wanted %s\n", text != NULL ? text : "?", want);
        JS_FreeCString(task_context, text);
    }
    task_free(runtime, said);
    return is;
}
static void import_call_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = task_fixture(&config,
        "globalThis.said = ''; globalThis.hear = e => { said += e.name + ': ' + e.message + '|'; };");
    if (!runtime) return;
    const os64_js_module_loader_t loader = {NULL, import_call_resolve, import_call_source, import_call_baseless, NULL};
    import_realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &outcome);
    os64_js_import_call_t call;
    os64_js_realm_import_call(import_realm, &call);
    check(call.call == 0 && call.calls == 0 && !call.own, "no import() is being loaded, and none was called");
    check(os64_js_set_module_loader(runtime, OS64_JS_ABI_ID, &loader, &outcome) == OS64_JS_OK, "import call loader");

    check(import_calls_run(runtime, "https://m.test/s.js", "import('./one.js').catch(hear);") &&
          !strcmp(import_asks, "!./one.js,1:one.js,1:two.js,1:gone.js"),
          "the loader is told the call, and which ask is the call's own");
    check(import_calls_said(runtime, "TypeError: the module 'https://m.test/one.js' could not be loaded|"),
          "a module two imports down fails the import() with the address the call named");

    import_failed_at = 0;
    check(import_calls_run(runtime, "https://m.test/s.js",
                           "said = ''; for (let i = 0; i < 3; i++) import('./gone.js').catch(hear);") &&
          !strcmp(import_asks, "!./gone.js,2:gone.js,!./gone.js,3:gone.js,!./gone.js,4:gone.js") && import_failed_at == 4 && !import_shared_late,
          "calls made together are all numbered no later than the first one's failure");
    check(import_calls_run(runtime, "https://m.test/s.js", "import('./gone.js').catch(() => {});") &&
          !strcmp(import_asks, "!./gone.js,5:gone.js") && import_shared_late, "and a call made after it is later");
    os64_js_realm_import_call(import_realm, &call);
    check(call.call == 0 && call.calls == 5, "after them none is being loaded, and five were called");

    static const char specifiers[] =
        "said = ''; import('bare').catch(hear).then(() => import('./bare.js')).catch(hear);";
    check(import_calls_run(runtime, "https://m.test/s.js", specifiers) &&
          import_calls_said(runtime, "TypeError: cannot resolve module specifier 'bare'|"
                                     "TypeError: cannot resolve module specifier 'inner'|"),
          "a specifier that names nothing is a TypeError in our words");
    check(JS_SetErrorDialect(task_context, JS_ERROR_DIALECT_V8) == 0, "the V8 dialect");
    check(import_calls_run(runtime, "https://m.test/s.js", specifiers) &&
          import_calls_said(runtime, "TypeError: Failed to resolve module specifier 'bare'|"
                                     "TypeError: Failed to resolve module specifier \"inner\". Relative references "
                                     "must start with either \"/\", \"./\", or \"../\".|"),
          "and in Chrome's under its dialect, an import()'s and an import statement's apart");
    check(import_calls_run(runtime, "https://m.test/far.js", "said = ''; import('bare').catch(hear);") &&
          import_calls_said(runtime, "TypeError: Failed to resolve module specifier 'bare'. The base URL is "
                                     "about:blank because import() is called from a CORS-cross-origin script.|"),
          "a script with no address of its own is told so");
    check(import_calls_run(runtime, "https://m.test/s.js",
                           "said = ''; const long = './' + 'x'.repeat(400) + '.js';"
                           "import(long).catch(e => { said = String(e.message === "
                           "'Failed to fetch dynamically imported module: https://m.test/' + long.slice(2)); });") &&
          import_calls_said(runtime, "true"), "an address longer than the engine's own throw keeps is whole");
    os64_js_destroy(runtime);
    fixture_runtime = NULL;
    task_context = NULL;
    import_realm = NULL;
}
/* import.meta.resolve: the function's shape, and what the host's `meta` is
 * asked for each argument and says back. */
static char meta_asks[512];
static char *meta_answer(void *opaque, const char *base, const char *specifier, char **why)
{
    check(opaque == module_store, "import.meta.resolve asks with the loader's own opaque");
    size_t at = strlen(meta_asks);
    snprintf(meta_asks + at, sizeof(meta_asks) - at, "%s<%s>", strrchr(base, '/'), specifier);
    if (!strncmp(specifier, "why", 3)) {
        *why = os64_malloc(strlen(specifier) + 1);
        if (*why != NULL) strcpy(*why, specifier);
        return NULL;
    }
    return module_resolve(opaque, base, specifier);
}
static void module_meta_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = task_fixture(&config,
        "globalThis.said = ''; globalThis.metas = {};"
        "globalThis.tell = (m, ...a) => { try { said = 'answers ' + m(...a); } catch (e) { said = e.name + ': ' + e.message; } };");
    if (!runtime) return;
    os64_js_module_loader_t loader = {(void *)module_store, module_resolve, module_source, NULL, meta_answer};
    check(os64_js_set_module_loader(runtime, OS64_JS_ABI_ID, &loader, &outcome) == OS64_JS_OK, "a loader that answers meta");
    static const char source[] = "metas[import.meta.url] = import.meta;";
    os64_js_module_t *a = NULL, *b = NULL;
    check(os64_js_module_compile(runtime, OS64_JS_ABI_ID, source, strlen(source), "https://m.test/dir/a#1",
                                 "https://m.test/a", &a, &outcome) == OS64_JS_OK &&
          os64_js_module_compile(runtime, OS64_JS_ABI_ID, source, strlen(source), "https://m.test/b", NULL, &b,
                                 &outcome) == OS64_JS_OK &&
          module_task(runtime, a, &outcome) == OS64_JS_OK && module_task(runtime, b, &outcome) == OS64_JS_OK,
          "two modules hand out their import.meta");
    static const struct { const char *run, *said, *asked, *what; } rows[] = {
        {"const A = metas['https://m.test/a'], R = A.resolve, d = Object.getOwnPropertyDescriptor(A, 'resolve');"
         "globalThis.A = A; globalThis.R = R;"
         "said = [Object.getOwnPropertyNames(A), Object.getPrototypeOf(A), d.writable, d.enumerable, d.configurable, "
         "R.name, R.length, Object.getOwnPropertyNames(R), Object.getPrototypeOf(R) === Function.prototype, "
         "R === A.resolve, R === metas['https://m.test/b'].resolve, String(R).replace(/\\s+/g, ' ')].join('|')",
         "url,resolve||true|true|true|resolve|1|length,name|true|true|false|function resolve() { [native code] }", "",
         "import.meta holds url then resolve, a plain function of one argument, one a module"},
        {"said = [R, new Proxy(R, {construct: () => ({})})].map(f => { try { new f('./x'); return 'made'; } "
         "catch (e) { return e.name; } }).join()", "TypeError,TypeError", "", "it is no constructor"},
        {"tell(R, './x')", "answers https://m.test/dir/x", "/a#1<./x>",
         "it asks for the module by the name it was compiled under, not its import.meta.url"},
        {"A.url = 'https://m.test/z/'; tell(s => R.call(metas['https://m.test/b'], s, 'https://m.test/q/'), './x')",
         "answers https://m.test/dir/x", "/a#1<./x>", "its receiver, a second argument and a written url change nothing"},
        {"tell(metas['https://m.test/b'].resolve, './x')", "answers https://m.test/x", "/b<./x>", "another module's own"},
        {"tell(R)", "TypeError: cannot resolve module specifier 'undefined'", "/a#1<undefined>", "no argument is undefined"},
        {"tell(R, null)", "TypeError: cannot resolve module specifier 'null'", "/a#1<null>", "null is its text"},
        {"tell(R, {toString() { return './t'; }})", "answers https://m.test/dir/t", "/a#1<./t>", "an object is its toString"},
        {"tell(R, {toString() { throw RangeError('mine'); }})", "RangeError: mine", "", "a toString's throw is the call's"},
        {"tell(R, Symbol('./x'))", "TypeError: cannot convert symbol to string", "", "a Symbol is a TypeError"},
        {"tell(R, './a\\ud800b\\udc00\\ud83d\\ude00')", "answers https://m.test/dir/a\xEF\xBF\xBD" "b\xEF\xBF\xBD\xF0\x9F\x98\x80",
         "/a#1<./a\xEF\xBF\xBD" "b\xEF\xBF\xBD\xF0\x9F\x98\x80>", "a lone surrogate is U+FFFD and a pair is its character"},
        {"tell(R, './\\ud7ff\\ue000')", "answers https://m.test/dir/\xED\x9F\xBF\xEE\x80\x80",
         "/a#1<./\xED\x9F\xBF\xEE\x80\x80>", "the characters either side of the surrogates are themselves"},
        {"tell(R, './a\\0b\\0')", "answers https://m.test/dir/a\xEF\xBF\xBD" "b\xEF\xBF\xBD", "/a#1<./a\xC0\x80" "b\xC0\x80>",
         "a NUL is the host's to read, inside and at the end"},
        {"tell(R, 'why\\0\\0'); said = String(said === 'TypeError: why\\ufffd\\ufffd')", "true", "/a#1<why\xC0\x80\xC0\x80>",
         "and U+FFFD in the host's words"},
        {"tell(R, 'why not')", "TypeError: why not", "/a#1<why not>", "the host's words are the TypeError's"},
        {"const w = 'why ' + 'x'.repeat(400); tell(R, w); said = String(said === 'TypeError: ' + w); ", "true", NULL,
         "long ones whole"},
        {"delete A.resolve; said = String('resolve' in A)", "false", "", "it can be deleted"},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        meta_asks[0] = '\0';
        char script[1200];
        snprintf(script, sizeof(script), "{%s}", rows[i].run);
        check(os64_js_run(runtime, script, strlen(script), "https://m.test/s.js", &outcome) == OS64_JS_OK &&
              import_calls_said(runtime, rows[i].said) &&
              (rows[i].asked == NULL || !strcmp(meta_asks, rows[i].asked)), rows[i].what);
    }
    /* A host with no answer to give, and none set. */
    loader.meta = NULL;
    static const char ask[] = "tell(R, './x')";
    check(JS_SetErrorDialect(task_context, JS_ERROR_DIALECT_V8) == 0 &&
          os64_js_set_module_loader(runtime, OS64_JS_ABI_ID, &loader, &outcome) == OS64_JS_OK &&
          os64_js_run(runtime, ask, strlen(ask), "https://m.test/s.js", &outcome) == OS64_JS_OK &&
          import_calls_said(runtime, "TypeError: Failed to resolve module specifier ./x: Relative references must "
                                     "start with either \"/\", \"./\", or \"../\"."),
          "a loader with no meta answers no specifier");
    check(os64_js_set_module_loader(runtime, OS64_JS_ABI_ID, NULL, &outcome) == OS64_JS_OK &&
          os64_js_run(runtime, ask, strlen(ask), "https://m.test/s.js", &outcome) == OS64_JS_OK &&
          import_calls_said(runtime, "TypeError: Failed to resolve module specifier ./x: Relative references must "
                                     "start with either \"/\", \"./\", or \"../\"."),
          "nor does a function kept past its loader");
    os64_js_destroy(runtime);
    fixture_runtime = NULL;
    task_context = NULL;
}
/* A graph's every module compiled, uncut: a compile under memory pressure
 * is DEBTS' 0011b row (resolve_labels), which this sweep is not about, so
 * the dynamic import's target is compiled too and the run's loader never
 * compiles. */
static void module_scenario_compile(os64_js_runtime_t *runtime, os64_js_module_t **graph)
{
    os64_js_outcome_t outcome;
    const os64_js_module_loader_t loader = {(void *)module_store, module_resolve, module_source, NULL, NULL};
    os64_js_set_module_loader(runtime, OS64_JS_ABI_ID, &loader, &outcome);
    static const char *const names[] = {"https://m.test/a.js", "https://m.test/b.js", "https://m.test/lazy.js",
                                        "https://m.test/dyn.js", "https://m.test/entry.js"};
    const char *entry = "import lazy from './lazy.js'; import('./dyn.js').then(m => globalThis.dyn = m.default);";
    for (int i = 0; i < 5; i++) {
        const char *text = i == 4 ? entry : module_text(names[i]);
        os64_js_module_compile(runtime, OS64_JS_ABI_ID, text, strlen(text), names[i], NULL, &graph[i], &outcome);
    }
}
/* The rest of a graph's life, with whatever the runtime will still do after
 * a failure: its requests read, its entries run, its state asked, a handle
 * let go. */
static void module_scenario_run(os64_js_runtime_t *runtime, os64_js_module_t **graph)
{
    os64_js_outcome_t outcome, closing;
    os64_js_module_requests(runtime, OS64_JS_ABI_ID, graph[0], module_request, NULL, &outcome);
    if (os64_js_task_begin(runtime, OS64_JS_ABI_ID, "sweep", &outcome) == OS64_JS_OK) {
        os64_js_module_run(runtime, OS64_JS_ABI_ID, graph[0], &outcome);
        os64_js_module_run(runtime, OS64_JS_ABI_ID, graph[4], &outcome);
        os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing);
    }
    os64_js_module_state(runtime, graph[4], NULL);
    os64_js_module_release(runtime, graph[1]);
}
/* Every allocation of a graph's run failed in turn, under the reclaim
 * policy a browser runs with: nothing crashes, and destroy reclaims all. */
static void module_sweep_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = NULL;
    os64_js_module_t *graph[5];
    os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID, &runtime, &outcome);
    if (!runtime) { check(false, "sweep runtime"); return; }
    module_scenario_compile(runtime, graph);
    size_t start = attempts;
    module_scenario_run(runtime, graph);
    size_t inventory = attempts - start;
    os64_js_destroy(runtime);
    check(live == 0 && inventory > 0, "the module scenario's allocations are counted");
    size_t failed = 0;
    for (size_t cut = 1; cut <= inventory; cut++) {
        runtime = NULL;
        os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID, &runtime, &outcome);
        if (!runtime) { check(false, "sweep runtime"); return; }
        module_scenario_compile(runtime, graph);
        cut_arm(&engine_cut, attempts + cut);
        module_scenario_run(runtime, graph);
        cut_disarm(&engine_cut);
        os64_js_teardown_report_t report;
        os64_js_destroy_report(runtime, &report);
        failed += live != 0;
    }
    check(failed == 0, "every failed allocation of a module graph is reclaimed");
    printf("libjs modules: %zu allocations swept\n", inventory);
}

/* A page that replaced Promise's species with a getter that counts:
 * watching a module reads it no more than running it does (its
 * evaluation's promise has an own `constructor` of undefined), and the
 * late failure is reported all the same. */
static void module_species_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome, closing;
    os64_js_runtime_t *runtime = task_fixture(&config,
        "globalThis.reads = 0;"
        "Object.defineProperty(Promise, Symbol.species, {get() { reads++; return Promise; }});");
    if (!runtime) return;
    const os64_js_script_host_t host = {&host_heard, host_exception, host_handled_hook, host_rejected_hook};
    check(os64_js_set_script_host(runtime, OS64_JS_ABI_ID, &host, &outcome) == OS64_JS_OK, "species host set");
    os64_js_module_t *module = module_compile(runtime, "https://m.test/species.js",
        "await new Promise((_, j) => globalThis.failSpecies = () => j(Error('species')));", &outcome);
    host_heard[0] = '\0';
    check(module != NULL && module_task(runtime, module, &outcome) == OS64_JS_OK, "a watched module runs");
    JSValue reads = task_global(runtime, "reads");
    // The engine reads it once for the module's own await, watched or not
    // (the count with module_watch left out); the watch adds no read.
    check(JS_IsNumber(reads) && JS_VALUE_GET_INT(reads) == 1, "watching it asked the page's species nothing");
    task_free(runtime, reads);
    check(os64_js_task_begin(runtime, OS64_JS_ABI_ID, "fail", &outcome) == OS64_JS_OK &&
          task_call(runtime, "failSpecies", NULL, &outcome) == OS64_JS_OK &&
          os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_EXCEPTION &&
          !strcmp(closing.source_name, "https://m.test/species.js") && !strcmp(host_heard, "exception:Error: species"),
          "and its late failure is reported once");
    os64_js_destroy(runtime);
    fixture_runtime = NULL;
    task_context = NULL;
}

/* A watched module's life (module_watch): run while it awaits, then failed
 * from a later task. True when that task's outcome reported the failure
 * under the module's name. */
static bool module_watch_scenario(os64_js_runtime_t *runtime, os64_js_module_t *module)
{
    os64_js_outcome_t outcome, closing;
    if (os64_js_task_begin(runtime, OS64_JS_ABI_ID, "run", &outcome) != OS64_JS_OK) return false;
    os64_js_module_run(runtime, OS64_JS_ABI_ID, module, &outcome);
    os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing);
    if (os64_js_task_begin(runtime, OS64_JS_ABI_ID, "fail", &outcome) != OS64_JS_OK) return false;
    JSContext *context = os64_js_context(runtime, OS64_JS_ABI_ID, &outcome);
    JSValue global = context != NULL ? JS_GetGlobalObject(context) : JS_UNDEFINED;
    JSValue fail = context != NULL ? JS_GetPropertyStr(context, global, "failWatched") : JS_UNDEFINED;
    if (JS_IsFunction(context, fail))
        os64_js_call(runtime, OS64_JS_ABI_ID, fail, JS_UNDEFINED, 0, NULL, NULL, &outcome);
    if (context != NULL) {
        JS_FreeValue(context, fail);
        JS_FreeValue(context, global);
    }
    return os64_js_task_end(runtime, OS64_JS_ABI_ID, &closing) == OS64_JS_EXCEPTION &&
           strstr(closing.message, "watched") != NULL && !strcmp(closing.source_name, "https://m.test/watched.js");
}
/* Every allocation of that life refused in turn, under the reclaim policy:
 * the late failure is reported, or the refusal ended the runtime loudly;
 * either way destroy reclaims all. */
static void module_watch_sweep_cases(void)
{
    static const char source[] = "await new Promise((_, j) => globalThis.failWatched = () => j(Error('watched')));";
    os64_js_config_t config = fixture_config();
    size_t inventory = 0, failed = 0, silent = 0;
    for (size_t cut = 0; cut == 0 || cut <= inventory; cut++) {
        os64_js_outcome_t outcome;
        os64_js_runtime_t *runtime = NULL;
        os64_js_module_t *module = NULL;
        os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID, &runtime, &outcome);
        if (!runtime) { check(false, "watch sweep runtime"); return; }
        os64_js_module_compile(runtime, OS64_JS_ABI_ID, source, strlen(source), "https://m.test/watched.js", NULL,
                               &module, &outcome);
        size_t start = attempts;
        if (cut > 0) cut_arm(&engine_cut, attempts + cut);
        bool reported = module != NULL && module_watch_scenario(runtime, module);
        cut_disarm(&engine_cut);
        if (cut == 0) {
            inventory = attempts - start;
            check(reported, "uncut, a watched module's late failure is its failing task's outcome");
        }
        // Alive and unreported is the one wrong answer.
        silent += !reported && os64_js_eval(runtime, "0", 1, "alive", &outcome) == OS64_JS_OK;
        os64_js_teardown_report_t report;
        os64_js_destroy_report(runtime, &report);
        failed += live != 0;
    }
    check(inventory > 0 && failed == 0, "every refused allocation of a watched module's life is reclaimed");
    check(silent == 0, "and none leaves a live runtime that never reported the late failure");
    printf("libjs module watch: %zu allocations swept\n", inventory);
}

/* BYTECODE_CACHE.md § 4: a classic script's blob, kept and run from. */
static const char bytecode_source[] =
    "var answer = (function outer(n){ function inner(k){ return k * 6 } return inner(n) })(7);";

static bool bytecode_answer_is(os64_js_runtime_t *runtime, int want)
{
    char probe[96];
    os64_js_outcome_t outcome;
    snprintf(probe, sizeof(probe), "if (answer !== %d) throw new Error('answer is ' + answer)", want);
    return os64_js_eval(runtime, probe, strlen(probe), "probe.js", &outcome) == OS64_JS_OK;
}

/* A blob of `source` compiled under `name`, the caller's to free. */
static uint8_t *bytecode_blob(const char *source, const char *name, size_t *length)
{
    os64_js_config_t config = fixture_config();
    os64_js_runtime_t *runtime = create_fixture(&config);
    if (runtime == NULL) return NULL;
    os64_js_outcome_t outcome;
    os64_js_bytecode_t bc = {.keep = true};
    os64_js_run_bytecode(runtime, source, strlen(source), name, &bc, &outcome);
    os64_js_destroy(runtime);
    *length = bc.kept_length;
    return bc.kept;
}

/* A script of a few hundred names and functions whose answer is 42, with no
 * jump in it: a jump is compiled through a label, and a compile's failed
 * allocation in resolve_labels still crashes (DEBTS.md), which is the
 * parser's debt and not what these sweeps are after. */
static char *bytecode_large_source(void)
{
    size_t cap = 64 * 1024, at = 0;
    char *text = malloc(cap);
    if (text == NULL) return NULL;
    at += (size_t)snprintf(text + at, cap - at, "var answer = (function(){ var o = {");
    for (int i = 0; i < 300; i++) at += (size_t)snprintf(text + at, cap - at, "name%d: %d, ", i, i);
    at += (size_t)snprintf(text + at, cap - at, "}; var total = 0;");
    for (int i = 0; i < 60; i++)
        at += (size_t)snprintf(text + at, cap - at,
                               "function f%d(k){ var s%d = 'text %d'; return k + s%d.length - %zu }"
                               " total += f%d(o.name%d);",
                               i, i, i, i, strlen("text ") + (size_t)snprintf(NULL, 0, "%d", i), i, i);
    snprintf(text + at, cap - at, " return 42 + total - %d })();", 59 * 60 / 2);
    return text;
}

/* Each allocation of a keeping run of `source` failed in turn: one the
 * write makes is taken back and the script's run goes on, keeping nothing;
 * any other fails the runtime as it always has, with the blob kept when the
 * compile and the write were done before it (the blob is the source's,
 * whatever became of its run). Every blob kept reads back and runs to the
 * script's answer, and nothing leaks either way. */
static void bytecode_keep_sweep(const char *name, const char *source)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    size_t start = attempts;
    os64_js_bytecode_t bc = {.keep = true};
    bool whole = os64_js_run_bytecode(runtime, source, strlen(source), "sweep.js", &bc, &outcome) == OS64_JS_OK;
    size_t inventory = attempts - start;
    check(whole && bc.kept != NULL && bytecode_answer_is(runtime, 42), "a sweep's script runs whole and keeps its blob");
    os64_free(bc.kept);
    os64_js_destroy(runtime);
    // What the write alone allocates: the same run, keeping nothing.
    runtime = create_fixture(&config);
    start = attempts;
    bc = (os64_js_bytecode_t){0};
    os64_js_run_bytecode(runtime, source, strlen(source), "sweep.js", &bc, &outcome);
    size_t writes = inventory - (attempts - start);
    os64_js_destroy(runtime);
    size_t held = live, absorbed = 0, kept = 0, wrong = 0;
    for (size_t cut = 1; cut <= inventory; cut++) {
        runtime = create_fixture(&config);
        bc = (os64_js_bytecode_t){.keep = true};
        cut_arm(&engine_cut, attempts + cut);
        os64_js_status_t result = os64_js_run_bytecode(runtime, source, strlen(source), "sweep.js", &bc, &outcome);
        cut_disarm(&engine_cut);
        bool bad = false;
        if (result == OS64_JS_OK && bc.kept == NULL) {
            absorbed++;
            bad = !bytecode_answer_is(runtime, 42);
        } else if (result != OS64_JS_OK && result != OS64_JS_HOST_FAILURE) {
            bad = true;
        }
        os64_js_destroy(runtime);
        if (bc.kept != NULL) {
            kept++;
            runtime = create_fixture(&config);
            os64_js_bytecode_t again = {.blob = bc.kept, .blob_length = bc.kept_length};
            bad |= os64_js_run_bytecode(runtime, source, strlen(source), "again.js", &again, &outcome) != OS64_JS_OK ||
                   !again.from_blob || !bytecode_answer_is(runtime, 42);
            os64_js_destroy(runtime);
        }
        bool was_kept = bc.kept != NULL;
        os64_free(bc.kept);
        bad |= live != held;
        if (bad)
            fprintf(stderr, "libjs bytecode: %s keeping cut %zu answered %d, %s, %zu live\n", name, cut,
                    (int)result, was_kept ? "kept" : "not kept", live - held);
        wrong += bad;
    }
    printf("libjs bytecode: %s: keeping %zu allocations swept, %zu absorbed by the write of %zu, %zu blobs read back\n",
           name, inventory, absorbed, writes, kept);
    // Every allocation the write makes is the write's to absorb: a refusal
    // it did not take back would fail the runtime instead.
    check(absorbed > 0 && absorbed == writes && wrong == 0,
          "a keeping run's failed allocation is the write's to absorb or the runtime's, every blob kept "
          "reads back whole, and nothing leaks");
}

/* Each allocation of a run from `source`'s blob failed in turn: a failed
 * read is the runtime's failure, as a compile's would be, whatever the
 * reader answered, and nothing leaks. */
static void bytecode_read_sweep(const char *name, const char *source)
{
    size_t length = 0;
    uint8_t *blob = bytecode_blob(source, "kept.js", &length);
    if (blob == NULL) { check(false, "a read sweep's blob"); return; }
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    size_t start = attempts;
    os64_js_bytecode_t bc = {.blob = blob, .blob_length = length};
    bool whole = os64_js_run_bytecode(runtime, source, strlen(source), "read.js", &bc, &outcome) == OS64_JS_OK;
    size_t inventory = attempts - start;
    check(whole && bc.from_blob && bytecode_answer_is(runtime, 42), "a read sweep's script runs whole from its blob");
    os64_js_destroy(runtime);
    size_t held = live, wrong = 0;
    for (size_t cut = 1; cut <= inventory; cut++) {
        runtime = create_fixture(&config);
        bc = (os64_js_bytecode_t){.blob = blob, .blob_length = length};
        cut_arm(&engine_cut, attempts + cut);
        os64_js_status_t result = os64_js_run_bytecode(runtime, source, strlen(source), "read.js", &bc, &outcome);
        cut_disarm(&engine_cut);
        bool bad = result != OS64_JS_HOST_FAILURE;
        os64_js_destroy(runtime);
        bad |= live != held;
        if (bad)
            fprintf(stderr, "libjs bytecode: %s reading cut %zu answered %d, %zu live\n", name, cut, (int)result,
                    live - held);
        wrong += bad;
    }
    printf("libjs bytecode: %s: reading %zu allocations swept\n", name, inventory);
    check(wrong == 0, "a failed allocation reading a blob fails the runtime and leaks nothing");
    os64_free(blob);
}

// os64_js_realm_run_string: one run of `source` in a fresh runtime's
// primary realm, its result kept under `cap`.
static os64_js_status_t string_run(const char *source, size_t cap, os64_js_string_result_t *result)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &outcome);
    *result = (os64_js_string_result_t){.cap = cap};
    os64_js_status_t status = os64_js_realm_run_string(realm, source, strlen(source), "string.js", result, &outcome);
    os64_js_destroy(runtime);
    return status;
}

static bool string_given(const os64_js_string_result_t *r, const char *want, size_t length)
{
    return r->kind == OS64_JS_STRING_GIVEN && r->text != NULL && r->length == length &&
           memcmp(r->text, want, length) == 0 && r->text[length] == '\0';
}

// A javascript: address's result (HTML's "navigate to a javascript: URL"):
// the completion value when it is a string, as UTF-8 under a cap.
static void string_result_cases(void)
{
    os64_js_string_result_t r;
    check(string_run("'<p>hi</p>'", 64, &r) == OS64_JS_OK && string_given(&r, "<p>hi</p>", 9),
          "a run's string completion is handed back");
    os64_free(r.text);
    check(string_run("''", 64, &r) == OS64_JS_OK && string_given(&r, "", 0),
          "an empty string is a string handed back");
    os64_free(r.text);
    static const char *const others[] = {"5", "void 0", "({a:1})", "null", "new String('s')"};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        char name[80];
        snprintf(name, sizeof(name), "a completion that is no string is none: %s", others[i]);
        check(string_run(others[i], 64, &r) == OS64_JS_OK && r.kind == OS64_JS_STRING_NONE && r.text == NULL, name);
    }
    check(string_run("'x'; throw new Error('e')", 64, &r) == OS64_JS_EXCEPTION && r.kind == OS64_JS_STRING_NONE,
          "a run that throws hands back nothing");
    check(string_run("'\\u00e9\\u4e2d'", 64, &r) == OS64_JS_OK && string_given(&r, "\xc3\xa9\xe4\xb8\xad", 5),
          "a string is handed back as UTF-8");
    os64_free(r.text);
    check(string_run("'a\\ud800b\\udc00'", 64, &r) == OS64_JS_OK &&
              string_given(&r, "a\xef\xbf\xbd" "b\xef\xbf\xbd", 8),
          "each lone surrogate becomes U+FFFD");
    os64_free(r.text);
    check(string_run("'\\ud83d\\ude00'", 64, &r) == OS64_JS_OK && string_given(&r, "\xf0\x9f\x98\x80", 4),
          "a surrogate pair is its one character");
    os64_free(r.text);
    check(string_run("'abc'", 3, &r) == OS64_JS_OK && string_given(&r, "abc", 3),
          "a string of exactly the cap is handed back");
    os64_free(r.text);
    check(string_run("'abcd'", 3, &r) == OS64_JS_OK && r.kind == OS64_JS_STRING_TOO_LONG && r.text == NULL,
          "a string over the cap is too long, and nothing is handed back");
    check(string_run("var late = 'job'; Promise.resolve().then(function () { late = 'changed'; }); late", 64, &r) ==
              OS64_JS_OK && string_given(&r, "job", 3),
          "the value is read when the evaluation returns, before its jobs run");
    os64_free(r.text);
    // A rejection nobody handles is the page's error and not the runtime's
    // failure: the string stands.
    check(string_run("Promise.reject(1); 'kept'", 64, &r) == OS64_JS_UNHANDLED_REJECTION && string_given(&r, "kept", 4),
          "a run with an unhandled rejection still hands its string back");
    os64_free(r.text);

    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &outcome);
    check(os64_js_realm_run_string(realm, "'s'", 3, "none.js", NULL, &outcome) == OS64_JS_BAD_ARGUMENT,
          "running for a string with no result is refused");
    r = (os64_js_string_result_t){.cap = 64};
    check(os64_js_realm_run(realm, "'plain'", 7, "plain.js", &outcome) == OS64_JS_OK &&
              os64_js_realm_run_string(realm, "7", 1, "after.js", &r, &outcome) == OS64_JS_OK &&
              r.kind == OS64_JS_STRING_NONE,
          "a plain run keeps nothing, and the next string run reads its own value");
    os64_js_destroy(runtime);

    // Every allocation of a run refused in turn: the run fails as the
    // runtime's (HOST_FAILURE), or its string is handed back whole, or the
    // copy alone was refused (NO_MEMORY), which fails nothing: the runtime
    // runs on.
    static const char sweep_source[] = "var parts = []; for (var i = 0; i < 40; i++) parts.push('\\u4e2d' + i); "
                                       "parts.join('')";
    char want[512];
    size_t want_length = 0;
    for (int i = 0; i < 40; i++)
        want_length += (size_t)snprintf(want + want_length, sizeof(want) - want_length, "\xe4\xb8\xad%d", i);
    runtime = create_fixture(&config);
    realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &outcome);
    size_t start = attempts;
    r = (os64_js_string_result_t){.cap = 4096};
    bool whole = os64_js_realm_run_string(realm, sweep_source, strlen(sweep_source), "sweep.js", &r, &outcome) ==
                     OS64_JS_OK && string_given(&r, want, want_length);
    size_t inventory = attempts - start;
    os64_free(r.text);
    os64_js_destroy(runtime);
    check(whole && inventory > 0, "the string sweep's run is whole without a cut");
    size_t given = 0, refused = 0, failed = 0, wrong = 0, unmet = 0;
    for (size_t cut = 1; cut <= inventory; cut++) {
        runtime = create_fixture(&config);
        realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &outcome);
        r = (os64_js_string_result_t){.cap = 4096};
        cut_arm(&engine_cut, attempts + cut);
        os64_js_status_t result =
            os64_js_realm_run_string(realm, sweep_source, strlen(sweep_source), "sweep.js", &r, &outcome);
        bool met = cut_end(&engine_cut);
        if (!met) {
            unmet++;
        } else if (result == OS64_JS_OK && string_given(&r, want, want_length)) {
            given++;
        } else if (result == OS64_JS_OK && r.kind == OS64_JS_STRING_NO_MEMORY && r.text == NULL) {
            refused++;
            os64_js_string_result_t again = {.cap = 64};
            wrong += os64_js_realm_run_string(realm, "'on'", 4, "again.js", &again, &outcome) != OS64_JS_OK ||
                     !string_given(&again, "on", 2);
            os64_free(again.text);
        } else if (result != OS64_JS_OK && r.kind == OS64_JS_STRING_NONE && r.text == NULL) {
            failed++;
        } else {
            wrong++;
            printf("string sweep cut %zu: status %d kind %d\n", cut, (int)result, (int)r.kind);
        }
        os64_free(r.text);
        os64_js_destroy(runtime);
    }
    char name[200];
    snprintf(name, sizeof(name), "a string run with each of its %zu allocations refused: %zu whole, %zu copies refused "
             "(the runtime runs on), %zu failed, %zu unmet, none wrong", inventory, given, refused, failed, unmet);
    check(wrong == 0 && refused > 0 && given + refused + failed + unmet == inventory && unmet <= 1, name);
}

static void bytecode_cases(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    size_t length = 0;
    uint8_t *blob = bytecode_blob(bytecode_source, "first.js", &length);
    check(blob != NULL && length > 96, "a compile keeps its blob when asked");

    // The blob runs in another runtime, and what it ran is the script.
    os64_js_runtime_t *runtime = create_fixture(&config);
    os64_js_bytecode_t bc = {.blob = blob, .blob_length = length, .keep = true};
    check(os64_js_run_bytecode(runtime, bytecode_source, strlen(bytecode_source), "second.js", &bc,
                               &outcome) == OS64_JS_OK &&
          bc.from_blob && bc.kept == NULL && bytecode_answer_is(runtime, 42),
          "a blob runs as its script, and keeps nothing, there being no compile");
    os64_js_destroy(runtime);

    // The name a thrown error carries is the run's, never the compile's,
    // at every depth of the script's functions.
    const char *thrower = "function deep(){ throw new Error('boom') } (function(){ deep() })();";
    size_t thrown_length = 0;
    uint8_t *thrown = bytecode_blob(thrower, "os64-script:3", &thrown_length);
    runtime = create_fixture(&config);
    bc = (os64_js_bytecode_t){.blob = thrown, .blob_length = thrown_length};
    check(os64_js_run_bytecode(runtime, thrower, strlen(thrower), "os64-script:7", &bc, &outcome) ==
              OS64_JS_EXCEPTION && bc.from_blob &&
          strstr(outcome.stack_trace, "os64-script:7") != NULL &&
          strstr(outcome.stack_trace, "os64-script:3") == NULL,
          "a blob's functions throw under the name of the run that read it");
    os64_js_destroy(runtime);
    os64_free(thrown);

    // Every refusal is a miss: the source runs, and a fresh blob is kept.
    static const struct { const char *what; size_t at; uint8_t value; size_t cut; } refused[] = {
        {"its magic", 0, 'X', 0},
        {"another engine's identity", 12, 'z', 0},
        {"another kind", 76, 'm', 0},
        {"a payload byte", SIZE_MAX, 0x5a, 0},
        {"a length one short", 0, 0, 1},
        {"a head cut short", 0, 0, SIZE_MAX},
    };
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        uint8_t *copy = malloc(length);
        memcpy(copy, blob, length);
        size_t copy_length = length;
        if (refused[i].cut == SIZE_MAX) copy_length = 40;
        else if (refused[i].cut != 0) copy_length -= refused[i].cut;
        else {
            size_t at = refused[i].at == SIZE_MAX ? length - 1 : refused[i].at;
            copy[at] ^= refused[i].value;
        }
        runtime = create_fixture(&config);
        bc = (os64_js_bytecode_t){.blob = copy, .blob_length = copy_length, .keep = true};
        const char *other = "var answer = 7;";
        os64_js_status_t result = os64_js_run_bytecode(runtime, other, strlen(other), "refused.js", &bc, &outcome);
        char name[96];
        snprintf(name, sizeof(name), "a blob with %s is refused, its source run and kept", refused[i].what);
        check(result == OS64_JS_OK && !bc.from_blob && bc.kept != NULL && bytecode_answer_is(runtime, 7), name);
        os64_free(bc.kept);
        os64_js_destroy(runtime);
        free(copy);
    }

    // A compile that throws keeps nothing; a missing bytecode is refused.
    runtime = create_fixture(&config);
    bc = (os64_js_bytecode_t){.keep = true};
    check(os64_js_run_bytecode(runtime, "var = ;", 7, "syntax.js", &bc, &outcome) == OS64_JS_EXCEPTION &&
          bc.kept == NULL && !bc.from_blob && strcmp(outcome.message, "SyntaxError: variable name expected") == 0,
          "a compile that throws keeps no blob, and reports its own error");
    check(os64_js_run_bytecode(runtime, "1", 1, "none.js", NULL, &outcome) == OS64_JS_BAD_ARGUMENT,
          "running through no bytecode is refused");
    os64_js_destroy(runtime);

    bytecode_keep_sweep("small", bytecode_source);
    // Large enough that the writer's buffer and atom table grow as it
    // writes, which is where upstream's writer ignored a failure and handed
    // back a payload that read as a broken function.
    char *large = bytecode_large_source();
    if (large != NULL) bytecode_keep_sweep("large", large);
    bytecode_read_sweep("small", bytecode_source);
    if (large != NULL) bytecode_read_sweep("large", large);
    free(large);
    os64_free(blob);
}

/* BYTECODE_CACHE.md § 9: a module's blob, written under the module's name
 * and read only by a compile of that name. */
static os64_js_module_t *module_compile_through(os64_js_runtime_t *runtime, const char *name,
                                                os64_js_bytecode_t *bc, os64_js_outcome_t *outcome)
{
    const char *source = module_text(name);
    os64_js_module_t *module = NULL;
    os64_js_status_t result = os64_js_module_compile_bytecode(runtime, OS64_JS_ABI_ID, source, strlen(source), name,
                                                              NULL, bc, &module, outcome);
    check(result == outcome->status, "module bytecode compile status matches outcome");
    return module;
}
/* A fresh module runtime: the store's loader, and an empty order. */
static os64_js_runtime_t *module_bytecode_fixture(void)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = task_fixture(&config, "globalThis.order = '';");
    const os64_js_module_loader_t loader = {(void *)module_store, module_resolve, module_source, NULL, NULL};
    if (runtime != NULL) os64_js_set_module_loader(runtime, OS64_JS_ABI_ID, &loader, &outcome);
    return runtime;
}
static void module_bytecode_fixture_end(os64_js_runtime_t *runtime)
{
    os64_js_destroy(runtime);
    fixture_runtime = NULL;
    task_context = NULL;
}
static bool module_order_is(os64_js_runtime_t *runtime, const char *want)
{
    JSValue order = task_global(runtime, "order");
    bool is = host_value_is(order, want);
    task_free(runtime, order);
    return is;
}
/* A module compiled through `bytecode`, compile only: its handle is the
 * runtime's to let go at destroy. */
static os64_js_status_t module_bytecode_compile(os64_js_runtime_t *runtime, const char *source,
                                                os64_js_bytecode_t *bc, os64_js_outcome_t *outcome)
{
    os64_js_module_t *module = NULL;
    return os64_js_module_compile_bytecode(runtime, OS64_JS_ABI_ID, source, strlen(source), "https://m.test/sweep.js",
                                           NULL, bc, &module, outcome);
}
/* bytecode_keep_sweep's rules for a module's compile: a failed allocation
 * of the write is taken back and the compile stands, keeping nothing; any
 * other fails the runtime; every blob kept reads back as the module. A
 * module's compile under a failed allocation is DEBTS' 0011b row
 * (resolve_labels), so the sweep starts at the last allocation and stops at
 * the write's first: every cut it makes falls after the compile. */
static void module_bytecode_keep_sweep(const char *name, const char *source)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    size_t start = attempts;
    os64_js_bytecode_t bc = {.keep = true};
    bool whole = module_bytecode_compile(runtime, source, &bc, &outcome) == OS64_JS_OK;
    size_t inventory = attempts - start;
    check(whole && bc.kept != NULL, "a module sweep's compile is whole and keeps its blob");
    os64_free(bc.kept);
    os64_js_destroy(runtime);
    runtime = create_fixture(&config);
    start = attempts;
    bc = (os64_js_bytecode_t){0};
    module_bytecode_compile(runtime, source, &bc, &outcome);
    size_t writes = inventory - (attempts - start);
    os64_js_destroy(runtime);
    size_t held = live, absorbed = 0, kept = 0, wrong = 0, swept = 0;
    for (size_t cut = inventory; cut > 0 && absorbed < writes; cut--) {
        swept++;
        runtime = create_fixture(&config);
        bc = (os64_js_bytecode_t){.keep = true};
        cut_arm(&engine_cut, attempts + cut);
        os64_js_status_t result = module_bytecode_compile(runtime, source, &bc, &outcome);
        cut_disarm(&engine_cut);
        bool bad = result != OS64_JS_OK && result != OS64_JS_HOST_FAILURE;
        if (result == OS64_JS_OK && bc.kept == NULL) absorbed++;
        os64_js_destroy(runtime);
        if (bc.kept != NULL) {
            kept++;
            runtime = create_fixture(&config);
            os64_js_bytecode_t again = {.blob = bc.kept, .blob_length = bc.kept_length};
            bad |= module_bytecode_compile(runtime, source, &again, &outcome) != OS64_JS_OK || !again.from_blob;
            os64_js_destroy(runtime);
        }
        os64_free(bc.kept);
        bad |= live != held;
        if (bad)
            fprintf(stderr, "libjs module bytecode: %s keeping cut %zu answered %d, %zu live\n", name, cut,
                    (int)result, live - held);
        wrong += bad;
    }
    printf("libjs module bytecode: %s: keeping the last %zu of %zu allocations swept, %zu absorbed by the write "
           "of %zu, %zu blobs read back\n", name, swept, inventory, absorbed, writes, kept);
    check(absorbed > 0 && absorbed == writes && wrong == 0,
          "a keeping module compile's failed allocation is the write's to absorb or the runtime's, every blob "
          "kept reads back, and nothing leaks");
}
/* bytecode_read_sweep's rule for a module's: a failed allocation reading
 * the blob fails the runtime, and nothing leaks. */
static void module_bytecode_read_sweep(const char *name, const char *source)
{
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t outcome;
    os64_js_runtime_t *runtime = create_fixture(&config);
    os64_js_bytecode_t bc = {.keep = true};
    module_bytecode_compile(runtime, source, &bc, &outcome);
    os64_js_destroy(runtime);
    uint8_t *blob = bc.kept;
    size_t length = bc.kept_length;
    if (blob == NULL) { check(false, "a module read sweep's blob"); return; }
    runtime = create_fixture(&config);
    size_t start = attempts;
    bc = (os64_js_bytecode_t){.blob = blob, .blob_length = length};
    bool whole = module_bytecode_compile(runtime, source, &bc, &outcome) == OS64_JS_OK;
    size_t inventory = attempts - start;
    check(whole && bc.from_blob, "a module read sweep's compile is whole from its blob");
    os64_js_destroy(runtime);
    size_t held = live, wrong = 0;
    for (size_t cut = 1; cut <= inventory; cut++) {
        runtime = create_fixture(&config);
        bc = (os64_js_bytecode_t){.blob = blob, .blob_length = length};
        cut_arm(&engine_cut, attempts + cut);
        os64_js_status_t result = module_bytecode_compile(runtime, source, &bc, &outcome);
        cut_disarm(&engine_cut);
        bool bad = result != OS64_JS_HOST_FAILURE;
        os64_js_destroy(runtime);
        bad |= live != held;
        if (bad)
            fprintf(stderr, "libjs module bytecode: %s reading cut %zu answered %d, %zu live\n", name, cut,
                    (int)result, live - held);
        wrong += bad;
    }
    printf("libjs module bytecode: %s: reading %zu allocations swept\n", name, inventory);
    check(wrong == 0, "a failed allocation reading a module's blob fails the runtime and leaks nothing");
    os64_free(blob);
}
static void module_bytecode_cases(void)
{
    os64_js_outcome_t outcome;
    const char *a_name = "https://m.test/a.js", *b_name = "https://m.test/b.js";

    // A graph compiled keeping each module's blob, and run.
    os64_js_runtime_t *runtime = module_bytecode_fixture();
    if (runtime == NULL) return;
    os64_js_bytecode_t kept_a = {.keep = true}, kept_b = {.keep = true};
    os64_js_module_t *a = module_compile_through(runtime, a_name, &kept_a, &outcome);
    os64_js_module_t *b = module_compile_through(runtime, b_name, &kept_b, &outcome);
    check(a != NULL && b != NULL && kept_a.kept != NULL && kept_b.kept != NULL && !kept_a.from_blob &&
          !kept_b.from_blob, "a module's compile keeps its blob when asked");
    check(module_task(runtime, a, &outcome) == OS64_JS_OK && module_order_is(runtime, "ba"),
          "the graph whose blobs were kept runs");
    module_bytecode_fixture_end(runtime);

    // The blobs, in another runtime, are the graph: its requests named, its
    // imports found by name, import.meta.url the compile's own.
    runtime = module_bytecode_fixture();
    if (runtime == NULL) return;
    os64_js_bytecode_t read_a = {.blob = kept_a.kept, .blob_length = kept_a.kept_length, .keep = true};
    os64_js_bytecode_t read_b = {.blob = kept_b.kept, .blob_length = kept_b.kept_length, .keep = true};
    a = module_compile_through(runtime, a_name, &read_a, &outcome);
    module_requests[0] = '\0';
    check(a != NULL && read_a.from_blob && read_a.kept == NULL &&
          os64_js_module_requests(runtime, OS64_JS_ABI_ID, a, module_request, NULL, &outcome) == OS64_JS_OK &&
          !strcmp(module_requests, "./b.js"), "a module read from its blob names its requests, and keeps nothing");
    b = module_compile_through(runtime, b_name, &read_b, &outcome);
    module_loads = 0;
    check(b != NULL && read_b.from_blob && module_task(runtime, a, &outcome) == OS64_JS_OK &&
          os64_js_module_state(runtime, a, NULL) == OS64_JS_MODULE_FULFILLED && module_order_is(runtime, "ba") &&
          module_loads == 0, "a graph read from its blobs runs as compiled, each import found by name");
    const char *meta_source = "globalThis.meta = import.meta.url;";
    os64_js_bytecode_t meta_kept = {.keep = true};
    os64_js_module_t *meta = NULL;
    os64_js_module_compile_bytecode(runtime, OS64_JS_ABI_ID, meta_source, strlen(meta_source),
                                    "https://m.test/page#inline-1", "https://m.test/page", &meta_kept, &meta, &outcome);
    module_bytecode_fixture_end(runtime);
    runtime = module_bytecode_fixture();
    if (runtime == NULL) return;
    os64_js_bytecode_t meta_read = {.blob = meta_kept.kept, .blob_length = meta_kept.kept_length};
    check(os64_js_module_compile_bytecode(runtime, OS64_JS_ABI_ID, meta_source, strlen(meta_source),
                                          "https://m.test/page#inline-1", "https://m.test/other", &meta_read, &meta,
                                          &outcome) == OS64_JS_OK && meta_read.from_blob &&
          module_task(runtime, meta, &outcome) == OS64_JS_OK, "an inline module runs from its blob");
    JSValue url = task_global(runtime, "meta");
    check(host_value_is(url, "https://m.test/other"), "import.meta.url is the reading compile's, not the blob's");
    task_free(runtime, url);
    os64_free(meta_kept.kept);
    module_bytecode_fixture_end(runtime);

    // A blob written for another module, or for a classic script, or a
    // module's offered to a classic run, is a miss: the source is compiled.
    runtime = module_bytecode_fixture();
    if (runtime == NULL) return;
    os64_js_bytecode_t other = {.blob = kept_a.kept, .blob_length = kept_a.kept_length, .keep = true};
    b = module_compile_through(runtime, b_name, &other, &outcome);
    check(b != NULL && !other.from_blob && other.kept != NULL, "a blob written under another name is refused");
    os64_free(other.kept);
    size_t classic_length = 0;
    uint8_t *classic = bytecode_blob(bytecode_source, "https://m.test/a.js", &classic_length);
    os64_js_bytecode_t script = {.blob = classic, .blob_length = classic_length};
    a = module_compile_through(runtime, a_name, &script, &outcome);
    check(a != NULL && !script.from_blob, "a classic script's blob is refused by a module compile");
    check(module_task(runtime, a, &outcome) == OS64_JS_OK && module_order_is(runtime, "ba"),
          "the modules compiled after refusals run");
    os64_js_bytecode_t as_script = {.blob = kept_b.kept, .blob_length = kept_b.kept_length};
    check(os64_js_run_bytecode(runtime, bytecode_source, strlen(bytecode_source), "https://m.test/b.js", &as_script,
                               &outcome) == OS64_JS_OK && !as_script.from_blob && bytecode_answer_is(runtime, 42),
          "a module's blob is refused by a classic run");
    os64_free(classic);

    // A compile that throws keeps nothing; no bytecode is refused.
    os64_js_bytecode_t bad = {.keep = true};
    check(module_compile_through(runtime, "https://m.test/bad.js", &bad, &outcome) == NULL &&
          outcome.status == OS64_JS_EXCEPTION && bad.kept == NULL && !bad.from_blob &&
              strncmp(outcome.message, "SyntaxError", 11) == 0,
          "a module compile that throws keeps no blob, and reports its own error");
    os64_js_module_t *none = NULL;
    check(os64_js_module_compile_bytecode(runtime, OS64_JS_ABI_ID, "", 0, "https://m.test/none.js", NULL, NULL, &none,
                                          &outcome) == OS64_JS_BAD_ARGUMENT && none == NULL,
          "a module compile through no bytecode is refused");
    module_bytecode_fixture_end(runtime);
    os64_free(kept_a.kept);
    os64_free(kept_b.kept);

    const char *small = module_text("https://m.test/a.js");
    module_bytecode_keep_sweep("small", small);
    module_bytecode_read_sweep("small", small);
    char *large = bytecode_large_source();
    if (large != NULL) {
        module_bytecode_keep_sweep("large", large);
        module_bytecode_read_sweep("large", large);
    }
    free(large);
}

#include "../userland/libjs/tests/realms.h"
#include "test_js_realms_host.inc"
#include "test_js_promise_failures.inc"
#include "test_js_finalization_failures.inc"
#include "test_js_import_failures.inc"
#include "test_js_neutral_failures.inc"
#include "test_js_native_job_failures.inc"
#include "test_js_host_promise_failures.inc"
#include "test_js_execution_scopes.inc"
#include "test_js_ledger.inc"
#include "test_js_failed_code.inc"
#include "test_js_failure_records.inc"
#include "test_js_recovery_barrier.inc"
#include "test_js_child_recovery.inc"
#include "test_js_job_payloads.inc"

static void finalization_task_recovery_cases(void)
{
    for(unsigned policy=OS64_JS_TEARDOWN_FATAL;policy<=OS64_JS_TEARDOWN_RECLAIM;policy++) {
        size_t before=live; RecoveryHarness h;
        if(!recovery_fixture(&h,policy)) continue;
        JSRuntime *engine=JS_GetRuntime(h.ctx[2]);
        /* Exercise conservative accounting even for raw engine scheduling. */
        JS_SetFinalizationTaskQueue(engine,true);
        execution_eval(h.ctx[2],"globalThis.reg=new FinalizationRegistry(()=>{});let t={};t.self=t;reg.register(t,1);t=null");
        JS_RunGC(engine);JS_RunGC(engine);
        check(JS_IsFinalizationTaskPending(engine)&&!JS_IsJobPending(engine),
              "cleanup recovery: separate task queue is populated");
        (void)recovery_overrun(&h,1,true);
        os64_js_outcome_t out;os64_js_recovery_info_t info;os64_js_recovery_token_t token={0};
        check(os64_js_recovery_inspect(h.runtime,OS64_JS_ABI_ID,&info)==OS64_JS_OK&&info.jobs_pending,
              "cleanup recovery: pending task remains visible after overrun");
        check(os64_js_recovery_prepare(h.runtime,OS64_JS_ABI_ID,&token,&out)!=OS64_JS_OK &&
              !h.calls && os64_js_recovery_inspect(h.runtime,OS64_JS_ABI_ID,&info)==OS64_JS_OK &&
              info.state==OS64_JS_RECOVERY_GLOBAL,
              "cleanup recovery: deferred work prevents child-only recovery");
        recovery_destroy(&h,before);
    }
}

#include "test_js_retention.inc"
#include "../userland/libjs/tests/owner_runtime_cases.h"
#include "../userland/libjs/tests/owner_admission_cases.h"
#include "../userland/libjs/tests/owner_realm_cases.h"
#include "../userland/libjs/tests/owner_scope_cases.h"
#include "../userland/libjs/tests/owner_failure_cases.h"
#include "../userland/libjs/tests/owner_setup_cases.h"
#include "../userland/libjs/tests/owner_rejection_cases.h"
#include "../userland/libjs/tests/owner_task_cases.h"
#include "../userland/libjs/tests/owner_provider_cases.h"
#include "../userland/libjs/tests/owner_settings_cases.h"
#include "../userland/libjs/tests/owner_invocation_cases.h"
#include "../userland/libjs/tests/owner_callback_cases.h"

static void owner_runtime_assert(bool,const char *);
static size_t owner_failure_attempts(void) { return attempts; }
static os64_js_runtime_t *owner_failure_host_runtime;
static JSOwnerFailureSnapshot owner_failure_host_inside;
static JSValue owner_failure_host_budget(JSContext *context,JSValueConst self,int argc,JSValueConst *argv)
{
    (void)context;(void)self;(void)argc;(void)argv;monotonic+=10000;
    os64_js_outcome_t out;
    check(os64_js_check_budget(owner_failure_host_runtime,OS64_JS_ABI_ID,&out)==OS64_JS_LIMIT,
        "checked failures: native job callback observes execution timeout");
    size_t before=attempts;
    check(js_owner_runtime_observe_failure(owner_failure_host_runtime,OS64_JS_ABI_ID,&owner_failure_host_inside)==OS64_JS_OK && attempts==before,
        "checked failures: first in-job observation allocates nothing");
    return JS_UNDEFINED;
}
static JSValue owner_failure_host_job(JSContext *context,int argc,JSValueConst *argv)
{ return argc?JS_Call(context,argv[0],JS_UNDEFINED,0,NULL):JS_UNDEFINED; }
static void owner_failure_host_cases(void)
{
    owner_failure_cases(owner_runtime_assert,owner_failure_attempts);
    os64_js_config_t config=fixture_config();config.limits.execution_ms=5;
    for(unsigned policy=0;policy<2;policy++) {
        for(unsigned neutral=0;neutral<2;neutral++) {
            size_t baseline=live,bytes=live_bytes;os64_js_runtime_t *runtime=NULL;os64_js_outcome_t out;
            os64_js_realm_t *realm[3];JSContext *context[3];JSOwnerTicket ticket[3];
            check(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){3,4,2},&runtime,&out)==OS64_JS_OK,"checked failures: three-realm provenance fixture");
            realm[0]=os64_js_primary_realm(runtime,OS64_JS_ABI_ID,&out);
            for(unsigned i=1;i<3;i++)check(os64_js_realm_create(runtime,OS64_JS_ABI_ID,&realm[i],&out)==OS64_JS_OK,
                "checked failures: admit real provenance child");
            for(unsigned i=0;i<3;i++) {
                context[i]=os64_js_realm_context(realm[i],OS64_JS_ABI_ID,&out);
                check(context[i] && js_owner_runtime_realm_ticket(runtime,realm[i],&ticket[i])==JS_OWNER_OK,
                    "checked failures: provenance fixture associates actual stable owners");
            }
            JSValue global=JS_GetGlobalObject(context[1]);
            check(JS_SetPropertyStr(context[1],global,"nativeBudget",JS_NewCFunction(context[2],owner_failure_host_budget,"nativeBudget",0))==1,
                "checked failures: native definition in C is callable from B");JS_FreeValue(context[1],global);
            const char *code="(()=>{nativeBudget();return 0})";
            JSValue function=JS_Eval(context[1],code,strlen(code),"failure-code-B.js",JS_EVAL_TYPE_GLOBAL);
            check(JS_IsFunction(context[1],function),"checked failures: compile author callback in B");
            check(os64_js_realm_task_begin(realm[0],OS64_JS_ABI_ID,"task-A",&out)==OS64_JS_OK &&
                JS_EnqueueJobOwned(context[2],neutral?NULL:context[1],neutral?NULL:context[0],owner_failure_host_job,1,&function)==0,
                "checked failures: task A admits job execution C with separate callback/activity roles");
            owner_failure_host_runtime=runtime;
            check(os64_js_checkpoint(runtime,OS64_JS_ABI_ID,&out)==OS64_JS_LIMIT && out.limit==OS64_JS_LIMIT_EXECUTION,
                "checked failures: job interruption keeps terminal deadline policy");
            JSOwnerFailureSnapshot snapshot;
            check(js_owner_runtime_observe_failure(runtime,OS64_JS_ABI_ID,&snapshot)==OS64_JS_OK &&
                snapshot.task_owner.kind==JS_OWNER_FAILURE_ASSIGNED && owner_failure_id(snapshot.task_owner.owner,ticket[0].owner) &&
                snapshot.job_execution.kind==JS_OWNER_FAILURE_ASSIGNED && owner_failure_id(snapshot.job_execution.owner,ticket[2].owner) &&
                snapshot.job_callback.kind==(neutral?JS_OWNER_FAILURE_NONE:JS_OWNER_FAILURE_ASSIGNED) &&
                snapshot.job_activity.kind==(neutral?JS_OWNER_FAILURE_NONE:JS_OWNER_FAILURE_ASSIGNED) &&
                (neutral ? !snapshot.job_callback.owner.serial && !snapshot.job_activity.owner.serial :
                    owner_failure_id(snapshot.job_callback.owner,ticket[1].owner) && owner_failure_id(snapshot.job_activity.owner,ticket[0].owner)),
                "checked failures: immutable IDs preserve task execution callback and activity roles including neutral absence");
            check(snapshot.realm_count==1 && owner_failure_id(snapshot.realms[0].owner,ticket[1].owner) &&
                snapshot.realms[0].kind==JS_OWNER_FAILURE_ASSIGNED && snapshot.owners_mapped && !snapshot.scopes_classified &&
                (snapshot.scope_issues&OS64_JS_FAILURE_JOB_SCOPE),
                "checked failures: author-code B stays distinct from native definition C and incomplete job scopes");
            owner_failure_original_same(owner_runtime_assert,&owner_failure_host_inside,&snapshot);
            JSOwnerFailureSnapshot unchanged={.incarnation=91};int64_t saved_clock=monotonic;clock_error=-83;
            check(js_owner_runtime_observe_failure(runtime,"wrong ABI",&unchanged)==OS64_JS_ABI_MISMATCH &&
                unchanged.incarnation==91 && monotonic==saved_clock,"checked failures: invalid observation does not poll late health");
            check(js_owner_runtime_observe_failure(runtime,OS64_JS_ABI_ID,&snapshot)==OS64_JS_OK &&
                snapshot.global.status==OS64_JS_HOST_FAILURE && snapshot.global.host_error==-83,
                "checked failures: late clock failure remains global without replacing original timeout");clock_error=0;
            owner_failure_original_same(owner_runtime_assert,&owner_failure_host_inside,&snapshot);
            check(os64_js_task_end(runtime,OS64_JS_ABI_ID,&out)==OS64_JS_LIMIT,"checked failures: failed task closes without renewing deadline");
            JS_FreeValue(context[1],function);os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            check(!report.leaked && live==baseline && live_bytes==bytes,"checked failures: provenance and late-failure fixtures balance roots");
        }
        os64_js_runtime_t *runtime=NULL;os64_js_outcome_t out;JSOwnerTicket primary,child={{91,92},93};
        check(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&primary)==JS_OWNER_OK,
            "checked failures: no unreserved child slot identity fixture");clock_step=10000;
        check(js_owner_runtime_child(runtime,OS64_JS_ABI_ID,1,&child,&out)==OS64_JS_LIMIT && out.limit==OS64_JS_LIMIT_EXECUTION,
            "checked failures: full owner admission expires before any row is reserved");clock_step=0;
        JSOwnerFailureSnapshot snapshot;
        check(js_owner_runtime_observe_failure(runtime,OS64_JS_ABI_ID,&snapshot)==OS64_JS_OK &&
            snapshot.task_owner.kind==JS_OWNER_FAILURE_UNMAPPED && !snapshot.task_owner.owner.serial &&
            !snapshot.task_owner.owner.incarnation && !snapshot.owners_mapped && child.serial==93,
            "checked failures: unreserved setup slot stays explicitly unmapped without invented owner");
        check(js_owner_runtime_child(runtime,OS64_JS_ABI_ID,1,&child,&out)==OS64_JS_FAILED_RUNTIME && child.serial==93,
            "checked failures: terminal diagnostic runtime cannot later assign captured slot");os64_js_destroy(runtime);

        size_t baseline=live,bytes=live_bytes;
        check(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){3,3,1},&runtime,&out)==OS64_JS_OK,"checked failures: count child admission allocations");
        size_t before=attempts;
        check(js_owner_runtime_child(runtime,OS64_JS_ABI_ID,1,&child,&out)==OS64_JS_OK,"checked failures: successful child admission baseline");
        size_t cuts=attempts-before;os64_js_destroy(runtime);
        for(size_t cut=1;cut<=cuts;cut++) {
            check(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){3,3,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_primary_ticket(runtime,&primary)==JS_OWNER_OK,"checked failures: reserved child failure fixture");
            child=(JSOwnerTicket){{91,92},93};cut_arm(&engine_cut, attempts+cut);
            os64_js_status_t result=js_owner_runtime_child(runtime,OS64_JS_ABI_ID,1,&child,&out);cut_disarm(&engine_cut);
            check(js_owner_runtime_observe_failure(runtime,OS64_JS_ABI_ID,&snapshot)==OS64_JS_OK,
                "checked failures: allocation refusal still permits scalar diagnostics");
            if(result==OS64_JS_OK)check(snapshot.original.status==OS64_JS_OK,"checked failures: successful allocation cut invents no failure");
            else check(child.serial==93 && snapshot.original.status!=OS64_JS_OK &&
                snapshot.task_owner.kind==JS_OWNER_FAILURE_UNPUBLISHED && snapshot.task_owner.owner.incarnation==primary.owner.incarnation &&
                snapshot.task_owner.owner.serial!=primary.owner.serial && snapshot.task_owner.owner.serial && snapshot.owners_mapped,
                "checked failures: consumed failed row remains unpublished with stable diagnostic identity");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            check(!report.leaked && live==baseline && live_bytes==bytes,"checked failures: selected diagnostic child allocation cuts balance roots and metadata");
        }
        printf("checked failures: policy%u %zu child allocation cuts balanced\n",policy,cuts);
        for(size_t cut=1;cut<=3;cut++) {
            runtime=(void *)1;cut_arm(&engine_cut, attempts+cut);
            check(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){3,3,1},&runtime,&out)==OS64_JS_HOST_FAILURE && !runtime,
                "checked failures: wrapper metadata and engine construction refusal publish no runtime");cut_disarm(&engine_cut);
            check(live==baseline && live_bytes==bytes,"checked failures: explicit diagnostic construction refusal balances storage");
        }
    }
}

static bool owner_runtime_issuer_exhausted;
JSOwnerStatus js_owner_observed_incarnation_next(uint64_t *out)
{
    return owner_runtime_issuer_exhausted?JS_OWNER_EXHAUSTED:js_owner_incarnation_next(out);
}
static void owner_runtime_assert(bool ok, const char *what) { check(ok,what); }
static unsigned owner_realm_loan_fault;
static bool owner_invocation_observe;
static JSOwnerTickets *owner_invocation_table;
static unsigned owner_invocation_admissions;
JSOwnerStatus js_owner_observed_loan_begin(JSOwnerTickets *table,uint64_t incarnation,
    JSOwnerTicket ticket,JSOwnerLoan *out)
{
    if(owner_invocation_observe) {owner_invocation_table=table;owner_invocation_admissions++;}
    if(owner_realm_loan_fault==1) {
        JSOwnerLoan held;
        JSOwnerStatus first=js_owner_loan_begin(table,incarnation,ticket,&held);
        if(first!=JS_OWNER_OK)return first;
        JSOwnerStatus result=js_owner_loan_begin(table,incarnation,ticket,out);
        js_owner_loan_end(table,incarnation,held);
        return result;
    }
    if(owner_realm_loan_fault==2)table->_last_token=UINT64_MAX;
    return js_owner_loan_begin(table,incarnation,ticket,out);
}
/* Counterexamples stop at the first violated contract, before a missing
 * lifetime primitive can cascade into invalid fixture handles. */
static bool owner_task_controls;
static void owner_task_assert(bool ok,const char *message)
{
    check(ok,message);
    if(!ok && owner_task_controls)exit(1);
}
static bool owner_callback_reuse_enabled,owner_callback_reuse_busy;
static void *owner_callback_reuse_block;
static size_t owner_callback_reuse_size;
void *js_owner_observed_malloc(size_t size)
{
    if(owner_callback_reuse_enabled) {
        if(!owner_callback_reuse_block) {
            owner_callback_reuse_block=os64_malloc(size);owner_callback_reuse_size=size;
            owner_callback_reuse_busy=owner_callback_reuse_block!=NULL;return owner_callback_reuse_block;
        }
        if(size==owner_callback_reuse_size && !owner_callback_reuse_busy) {
            owner_callback_reuse_busy=true;return owner_callback_reuse_block;
        }
    }
    return os64_malloc(size);
}
void js_owner_observed_free(void *pointer)
{
    if(owner_callback_reuse_enabled && pointer && pointer==owner_callback_reuse_block) {
        check(owner_callback_reuse_busy,"checked callbacks: fixed runtime slab is consumed once before reuse");owner_callback_reuse_busy=false;return;
    }
    os64_free(pointer);
}
static bool owner_callback_exhaust_serial;
JSOwnerStatus js_owner_observed_callback_serial_next(uint64_t *issuer,uint64_t *out)
{
    if(owner_callback_exhaust_serial)*issuer=UINT64_MAX;
    return js_owner_callback_serial_next(issuer,out);
}
static bool owner_callback_controls;
static void owner_callback_assert(bool ok,const char *message)
{check(ok,message);if(!ok && owner_callback_controls)exit(1);}
static os64_js_runtime_t *owner_callback_teardown_runtime;
static void owner_callback_teardown_mark(os64_js_runtime_t *runtime)
{owner_callback_teardown_runtime=runtime;}
void js_owner_observed_context_free(JSContext *context)
{
    if(owner_callback_teardown_runtime) {
        JSOwnerCallbackSummary counts;
        owner_callback_assert(js_owner_callback_summary(owner_callback_teardown_runtime,&counts) &&
            !counts.live && !counts.closing && !counts.invocations,
            "checked callbacks: managed roots drain before any wrapper context release");
    }
    JS_FreeContext(context);
}
static void owner_callback_actual_loans(OwnerCallbackCase *s)
{
    JSOwnerCounts entry,incumbent;
    owner_callback_assert(owner_invocation_table &&
        js_owner_counts(owner_invocation_table,s->entry.owner.incarnation,s->entry.owner,&entry)==JS_OWNER_OK && entry.loans==1 &&
        js_owner_counts(owner_invocation_table,s->incumbent.owner.incarnation,s->incumbent.owner,&incumbent)==JS_OWNER_OK && incumbent.loans==1,
        "checked callbacks: actual entry and captured-incumbent rows each retain one independent loan");
}
typedef struct {
    os64_js_runtime_t *runtime;JSOwnerTicket ticket;JSOwnerCallbackKey key;
    unsigned mode,calls;bool allocating;
} OwnerCallbackHost;
static JSValue owner_callback_host_capture(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    OwnerCallbackHost *s=opaque;s->calls++;
    JSValue value=JS_NewObject(context);if(JS_IsException(value))return value;
    if(s->allocating) {
        char text[1024];memset(text,'q',sizeof text);JSValue payload=JS_NewStringLen(context,text,sizeof text);
        if(JS_IsException(payload)){JS_FreeValue(context,value);return payload;}
        if(JS_SetPropertyStr(context,value,"payload",payload)<0){JS_FreeValue(context,value);return JS_EXCEPTION;}
    }
    if(s->mode==3)owner_invocation_table->_last_token=UINT64_MAX;
    size_t initial=attempts;JSOwnerCallbackKey key={91,92};JSOwnerRuntimeMetadata before,after;
    owner_callback_assert(js_owner_runtime_metadata(s->runtime,&before),"checked callbacks: passive capture metadata baseline");
    if(!s->allocating){clock_error=-97;cut_arm(&engine_cut, attempts+1);}
    JSOwnerStatus result=js_owner_callback_capture(scope,OS64_JS_ABI_ID,value,&key);
    if(!s->allocating){clock_error=0;(void)cut_end(&engine_cut);}
    if(s->mode==2 || s->mode==3) {
        owner_callback_assert(result==JS_OWNER_EXHAUSTED && key.incarnation==91 && key.serial==92 &&
            js_owner_runtime_metadata(s->runtime,&after) && before.summary.tickets==after.summary.tickets && before.summary.unknown_escape==after.summary.unknown_escape,
            "checked callbacks: real record or holder issuer exhaustion publishes no partial capture");
    } else if(!s->allocating) {
        owner_callback_assert(result==JS_OWNER_OK && attempts==initial && js_owner_runtime_metadata(s->runtime,&after) &&
            after.summary.tickets==before.summary.tickets+1 && after.summary.unknown_escape==before.summary.unknown_escape,
            "checked callbacks: capture allocates no storage polls no clock and keeps compatibility state");s->key=key;
    } else if(result==JS_OWNER_OK)s->key=key;
    JS_FreeValue(context,value);return JS_UNDEFINED;
}
static JSValue owner_callback_host_allocate(JSOwnerRuntimeScope *scope,JSContext *context,JSValueConst callback,void *opaque)
{
    (void)scope;(void)callback;OwnerCallbackHost *s=opaque;s->calls++;
    JSValue value=JS_NewObject(context);if(JS_IsException(value))return value;
    char text[1024];memset(text,'x',sizeof text);JSValue payload=JS_NewStringLen(context,text,sizeof text);
    if(JS_IsException(payload)){JS_FreeValue(context,value);return payload;}
    if(JS_SetPropertyStr(context,value,"result",payload)<0){JS_FreeValue(context,value);return JS_EXCEPTION;}
    return value;
}
static void owner_callback_host_create(OwnerCallbackHost *s,const os64_js_config_t *config,unsigned policy,size_t capacity)
{
    os64_js_outcome_t out;
    owner_callback_assert(js_owner_runtime_create_with_callbacks(config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
        (JSOwnerLimits){1,4,2},capacity,&s->runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(s->runtime,&s->ticket)==JS_OWNER_OK &&
        os64_js_task_begin(s->runtime,OS64_JS_ABI_ID,"callback fault cohort",&out)==OS64_JS_OK,
        "checked callbacks: native fault fixture owns existing task");
}
static void owner_callback_host_cases(void)
{
    owner_callback_loan_probe=owner_callback_actual_loans;owner_callback_teardown_probe=owner_callback_teardown_mark;owner_invocation_observe=true;
    owner_callback_cases(owner_callback_assert);
    owner_callback_loan_probe=NULL;owner_callback_teardown_probe=NULL;owner_invocation_observe=false;owner_invocation_table=NULL;
    os64_js_config_t config={.limits=os64_js_default_limits()};config.limits.memory_bytes=8*1024*1024;config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        size_t baseline=live,bytes=live_bytes;os64_js_outcome_t out;JSOwnerCallbackSummary counts;
        OwnerCallbackHost quiet={0};owner_callback_host_create(&quiet,&config,policy,2);
        owner_callback_assert(js_owner_runtime_with_settings(quiet.runtime,OS64_JS_ABI_ID,quiet.ticket,&quiet.ticket,
            owner_callback_host_capture,&quiet,&out)==OS64_JS_OK && quiet.key.serial,
            "checked callbacks: passive capture leaves task healthy");
        owner_callback_assert(os64_js_context(quiet.runtime,OS64_JS_ABI_ID,&out)!=NULL,"checked callbacks: incidental legacy getter retains its raw compatibility veto");
        quiet.mode=2;owner_callback_exhaust_serial=true;
        owner_callback_assert(js_owner_runtime_with_settings(quiet.runtime,OS64_JS_ABI_ID,quiet.ticket,&quiet.ticket,
            owner_callback_host_capture,&quiet,&out)==OS64_JS_OK,"checked callbacks: exhausted callback issuer is local refusal");owner_callback_exhaust_serial=false;
        unsigned calls=0;
        owner_callback_assert(js_owner_callback_invoke(quiet.runtime,OS64_JS_ABI_ID,quiet.key,quiet.ticket,owner_callback_never,&calls,&out)==OS64_JS_OK && calls==1,
            "checked callbacks: earlier live record survives callback namespace exhaustion");
        size_t initial=attempts;clock_error=-97;cut_arm(&engine_cut, attempts+1);owner_realm_loan_fault=1;
        JSOwnerStatus closed=js_owner_callback_close(quiet.runtime,OS64_JS_ABI_ID,quiet.key);
        clock_error=0;(void)cut_end(&engine_cut);owner_realm_loan_fault=0;
        owner_callback_assert(closed==JS_OWNER_OK && attempts==initial && js_owner_callback_summary(quiet.runtime,&counts) && !counts.live && !counts.closing,
            "checked callbacks: idle close uses reserved storage and no clock allocation or extra loan");
        os64_js_teardown_report_t report;os64_js_destroy_report(quiet.runtime,&report);
        owner_callback_assert(!report.leaked && live==baseline && live_bytes==bytes,"checked callbacks: exhausted callback issuer root cleanup balances");
        quiet=(OwnerCallbackHost){0};owner_callback_host_create(&quiet,&config,policy,1);
        owner_invocation_observe=true;quiet.mode=3;
        owner_callback_assert(js_owner_runtime_with_settings(quiet.runtime,OS64_JS_ABI_ID,quiet.ticket,&quiet.ticket,
            owner_callback_host_capture,&quiet,&out)==OS64_JS_OK,"checked callbacks: actual owner issuer exhaustion unwinds admitted role loans");
        owner_invocation_observe=false;owner_invocation_table=NULL;
        os64_js_destroy_report(quiet.runtime,&report);
        owner_callback_assert(!report.leaked && live==baseline && live_bytes==bytes,"checked callbacks: passive and issuer-fault cohort balances all storage");
        for(unsigned fault=0;fault<4;fault++) {
            OwnerCallbackHost state={0};owner_callback_host_create(&state,&config,policy,1);
            owner_callback_assert(js_owner_runtime_with_settings(state.runtime,OS64_JS_ABI_ID,state.ticket,&state.ticket,
                owner_callback_host_capture,&state,&out)==OS64_JS_OK,"checked callbacks: capture precedes invocation fault injection");
            if(fault==0)clock_error=-41;
            else if(fault==1)owner_realm_loan_fault=1;
            else if(fault==2)os64_js_cancel(state.runtime);
            else monotonic+=1000001;
            calls=0;os64_js_status_t result=js_owner_callback_invoke(state.runtime,OS64_JS_ABI_ID,state.key,state.ticket,owner_callback_never,&calls,&out);
            clock_error=0;owner_realm_loan_fault=0;JSOwnerRuntimeMetadata m;
            owner_callback_assert(result==(fault==0?OS64_JS_HOST_FAILURE:fault==1?OS64_JS_ADMISSION_REFUSED:fault==2?OS64_JS_FAILED_RUNTIME:OS64_JS_LIMIT) &&
                !calls && js_owner_callback_summary(state.runtime,&counts) && counts.live==1 && !counts.invocations &&
                js_owner_runtime_metadata(state.runtime,&m) && !m.summary.loans,
                "checked callbacks: health and partial role-loan refusal preserve record and expose no body");
            owner_callback_assert(js_owner_callback_close(state.runtime,OS64_JS_ABI_ID,state.key)==JS_OWNER_OK,
                "checked callbacks: retained record closes after global or local admission refusal");
            os64_js_destroy_report(state.runtime,&report);
            owner_callback_assert(!report.leaked && live==baseline && live_bytes==bytes,"checked callbacks: faulted invocation and shutdown balance native and engine storage");
        }
        for(unsigned phase=0;phase<2;phase++) {
            OwnerCallbackHost count={0};owner_callback_host_create(&count,&config,policy,1);
            if(phase)owner_callback_assert(js_owner_runtime_with_settings(count.runtime,OS64_JS_ABI_ID,count.ticket,&count.ticket,
                owner_callback_host_capture,&count,&out)==OS64_JS_OK,"checked callbacks: existing record for invocation allocation inventory");
            count.allocating=true;initial=attempts;
            os64_js_status_t result=phase?js_owner_callback_invoke(count.runtime,OS64_JS_ABI_ID,count.key,count.ticket,owner_callback_host_allocate,&count,&out):
                js_owner_runtime_with_settings(count.runtime,OS64_JS_ABI_ID,count.ticket,&count.ticket,owner_callback_host_capture,&count,&out);
            owner_callback_assert(result==OS64_JS_OK,"checked callbacks: native allocating capture or invocation baseline");
            size_t cuts=attempts-initial;os64_js_destroy_report(count.runtime,&report);owner_callback_assert(!report.leaked,"checked callbacks: allocation inventory root cleanup");
            for(size_t cut=1;cut<=cuts;cut++) {
                OwnerCallbackHost state={0};owner_callback_host_create(&state,&config,policy,1);
                if(phase)owner_callback_assert(js_owner_runtime_with_settings(state.runtime,OS64_JS_ABI_ID,state.ticket,&state.ticket,
                    owner_callback_host_capture,&state,&out)==OS64_JS_OK,"checked callbacks: real capture before invocation allocation cut");
                state.allocating=true;cut_arm(&engine_cut, attempts+cut);
                result=phase?js_owner_callback_invoke(state.runtime,OS64_JS_ABI_ID,state.key,state.ticket,owner_callback_host_allocate,&state,&out):
                    js_owner_runtime_with_settings(state.runtime,OS64_JS_ABI_ID,state.ticket,&state.ticket,owner_callback_host_capture,&state,&out);cut_disarm(&engine_cut);
                JSOwnerRuntimeMetadata m;
                owner_callback_assert((result==OS64_JS_OK || result==OS64_JS_EXCEPTION || result==OS64_JS_LIMIT || result==OS64_JS_HOST_FAILURE) &&
                    js_owner_callback_summary(state.runtime,&counts) && !counts.closing && !counts.invocations &&
                    js_owner_runtime_metadata(state.runtime,&m) && !m.summary.loans && !m.summary.unknown_escape,
                    "checked callbacks: real native allocation cuts unwind temporary values and role loans without raw escape");
                os64_js_destroy_report(state.runtime,&report);
                owner_callback_assert(!report.leaked && live==baseline && live_bytes==bytes,"checked callbacks: capture and invocation allocation cuts leave no native or engine leak");
            }
            printf("checked callbacks: policy%u phase%u %zu allocation cuts balanced\n",policy,phase,cuts);
        }
        owner_callback_reuse_enabled=true;OwnerCallbackHost old={0};owner_callback_host_create(&old,&config,policy,1);
        owner_callback_assert(js_owner_runtime_with_settings(old.runtime,OS64_JS_ABI_ID,old.ticket,&old.ticket,owner_callback_host_capture,&old,&out)==OS64_JS_OK,
            "checked callbacks: record captured before forced runtime address reuse");
        void *old_address=old.runtime;JSOwnerCallbackKey old_key=old.key;os64_js_destroy_report(old.runtime,&report);
        owner_callback_assert(!report.leaked && !owner_callback_reuse_busy,"checked callbacks: original runtime ends before its slab is reused");
        OwnerCallbackHost fresh={0};owner_callback_host_create(&fresh,&config,policy,1);
        owner_callback_assert(fresh.runtime==old_address && js_owner_callback_close(fresh.runtime,OS64_JS_ABI_ID,old_key)==JS_OWNER_FOREIGN &&
            js_owner_callback_summary(fresh.runtime,&counts) && !counts.live,
            "checked callbacks: actual reused runtime address cannot rebind obsolete callback incarnation");
        os64_js_destroy_report(fresh.runtime,&report);owner_callback_reuse_enabled=false;os64_free(owner_callback_reuse_block);
        owner_callback_reuse_block=NULL;owner_callback_reuse_size=0;
        owner_callback_assert(!report.leaked && live==baseline && live_bytes==bytes,"checked callbacks: forced wrapper-slab cohort balances after both engine lifetimes");
        for(unsigned cut=1;cut<=3;cut++) {
            os64_js_runtime_t *runtime=(void *)1;cut_arm(&engine_cut, attempts+cut);
            os64_js_status_t result=js_owner_runtime_create_with_callbacks(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,2},64,&runtime,&out);cut_disarm(&engine_cut);
            owner_callback_assert(result==OS64_JS_HOST_FAILURE && !runtime && live==baseline && live_bytes==bytes,
                "checked callbacks: wrapper metadata and initial engine allocation refusals publish no runtime");
        }
    }
}

static int owner_callback_raw_leak_case(void)
{
    size_t baseline=live,bytes=live_bytes;os64_js_config_t config={.limits=os64_js_default_limits()};config.limits.memory_bytes=8*1024*1024;
    OwnerCallbackHost s={0};owner_callback_host_create(&s,&config,OS64_JS_TEARDOWN_RECLAIM,1);os64_js_outcome_t out;
    owner_callback_assert(js_owner_runtime_with_settings(s.runtime,OS64_JS_ABI_ID,s.ticket,&s.ticket,owner_callback_host_capture,&s,&out)==OS64_JS_OK,
        "checked callbacks: managed record present during deliberate unrelated raw-root leak fixture");
    JSContext *context=os64_js_context(s.runtime,OS64_JS_ABI_ID,&out);JSValue leaked=JS_NewObject(context);
    owner_callback_assert(!JS_IsException(leaked),"checked callbacks: deliberate unrelated raw-root fixture allocated");
    os64_js_teardown_report_t report;os64_js_destroy_report(s.runtime,&report);
    owner_callback_assert(report.leaked && report.reclaimed_blocks && live==baseline && live_bytes==bytes,
        "checked callbacks: managed-root drain still reports deliberate legacy external-root leak");
    puts("Deliberate legacy-root leak: detected (negative fixture, not positive teardown evidence)");return failures?1:0;
}

static bool owner_invocation_controls;
static void owner_invocation_assert(bool ok,const char *message)
{check(ok,message);if(!ok && owner_invocation_controls)exit(1);}
static JSValue owner_invocation_host_body(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    (void)context;OwnerInvocationCase *s=opaque;s->calls++;s->scope=scope;
    JSOwnerCounts a,b;
    owner_invocation_assert(owner_invocation_table &&
        js_owner_counts(owner_invocation_table,s->entry.owner.incarnation,s->entry.owner,&a)==JS_OWNER_OK && a.loans==1 &&
        js_owner_counts(owner_invocation_table,s->incumbent.owner.incarnation,s->incumbent.owner,&b)==JS_OWNER_OK && b.loans==1,
        "checked invocation: actual entry and incumbent metadata rows each retain one loan");
    return JS_UNDEFINED;
}
static JSValue owner_invocation_allocate(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    (void)scope;OwnerInvocationCase *s=opaque;s->calls++;
    JSValue value=JS_NewObject(context);if(JS_IsException(value))return value;
    char text[1024];memset(text,'x',sizeof text);
    if(JS_SetPropertyStr(context,value,"payload",JS_NewStringLen(context,text,sizeof text))<0) {
        JS_FreeValue(context,value);return JS_EXCEPTION;
    }
    return value;
}
static void owner_invocation_host_cases(void)
{
    owner_invocation_cases(owner_invocation_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};config.limits.memory_bytes=8*1024*1024;config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        os64_js_runtime_t *runtime;os64_js_outcome_t out;JSOwnerTicket a,b;size_t baseline=live,bytes=live_bytes;
        owner_invocation_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){2,2,2},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&a)==JS_OWNER_OK && js_owner_runtime_child(runtime,OS64_JS_ABI_ID,1,&b,&out)==OS64_JS_OK &&
            os64_js_task_begin(runtime,OS64_JS_ABI_ID,"actual role metadata",&out)==OS64_JS_OK,"checked invocation: per-owner loan fixture");
        OwnerInvocationCase s={.runtime=runtime,.entry=a,.incumbent=b};owner_invocation_observe=true;owner_invocation_admissions=0;
        size_t initial=attempts;cut_arm(&engine_cut, attempts+1);
        os64_js_status_t result=js_owner_runtime_with_settings(runtime,OS64_JS_ABI_ID,a,&b,owner_invocation_host_body,&s,&out);(void)cut_end(&engine_cut);
        owner_invocation_observe=false;owner_invocation_table=NULL;
        owner_invocation_assert(result==OS64_JS_OK && owner_invocation_admissions==2 && s.calls==1 && attempts==initial,
            "checked invocation: role admission and empty body allocate no hidden storage");
        owner_invocation_assert(os64_js_task_end(runtime,OS64_JS_ABI_ID,&out)==OS64_JS_OK,"checked invocation: status driver preserves task ownership");
        owner_invocation_destroy(runtime,owner_invocation_assert);
        for(unsigned fault=0;fault<4;fault++) {
            owner_invocation_assert(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){1,1,2},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&a)==JS_OWNER_OK &&
                os64_js_task_begin(runtime,OS64_JS_ABI_ID,"guard fault",&out)==OS64_JS_OK,"checked invocation: guarded admission failure fixture");
            unsigned calls=0;JSOwnerRuntimeMetadata m;
            if(fault==0)clock_error=-97;
            else if(fault==1)owner_realm_loan_fault=2;
            else if(fault==2)os64_js_cancel(runtime);
            else {monotonic+=1000001;}
            result=js_owner_runtime_with_settings(runtime,OS64_JS_ABI_ID,a,&a,owner_invocation_empty,&calls,&out);
            clock_error=0;owner_realm_loan_fault=0;
            owner_invocation_assert(!calls && js_owner_runtime_metadata(runtime,&m) && !m.summary.loans &&
                result==(fault==0?OS64_JS_HOST_FAILURE:fault==1?OS64_JS_ADMISSION_REFUSED:fault==2?OS64_JS_FAILED_RUNTIME:OS64_JS_LIMIT),
                "checked invocation: health or issuer refusal exposes no scope and leaves no role loan");
            owner_invocation_destroy(runtime,owner_invocation_assert);
        }
        owner_invocation_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,1,2},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&a)==JS_OWNER_OK && os64_js_task_begin(runtime,OS64_JS_ABI_ID,"allocation count",&out)==OS64_JS_OK,
            "checked invocation: native allocation inventory fixture");
        s=(OwnerInvocationCase){.runtime=runtime};initial=attempts;
        owner_invocation_assert(js_owner_runtime_with_settings(runtime,OS64_JS_ABI_ID,a,&a,owner_invocation_allocate,&s,&out)==OS64_JS_OK,
            "checked invocation: allocating body baseline succeeds");size_t cuts=attempts-initial;owner_invocation_destroy(runtime,owner_invocation_assert);
        for(size_t cut=1;cut<=cuts;cut++) {
            owner_invocation_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,1,2},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_primary_ticket(runtime,&a)==JS_OWNER_OK && os64_js_task_begin(runtime,OS64_JS_ABI_ID,"native allocation cut",&out)==OS64_JS_OK,
                "checked invocation: allocation cut fixture");s=(OwnerInvocationCase){.runtime=runtime};cut_arm(&engine_cut, attempts+cut);
            result=js_owner_runtime_with_settings(runtime,OS64_JS_ABI_ID,a,&a,owner_invocation_allocate,&s,&out);cut_disarm(&engine_cut);JSOwnerRuntimeMetadata m;
            owner_invocation_assert(s.calls==1 && (result==OS64_JS_OK || result==OS64_JS_EXCEPTION || result==OS64_JS_HOST_FAILURE || result==OS64_JS_LIMIT) &&
                js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape,
                "checked invocation: allocation faults clean temporary values and both role loans");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            owner_invocation_assert(!report.leaked && live==baseline && live_bytes==bytes,
                "checked invocation: native allocation cuts balance engine and metadata without root leaks");
        }
        printf("checked invocation: policy%u %zu allocation cuts balanced\n",policy,cuts);
    }
}

static bool owner_settings_controls;
static void owner_settings_assert(bool ok,const char *message)
{check(ok,message);if(!ok && owner_settings_controls)exit(1);}
static JSValue owner_settings_quiet(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    (void)context;OwnerSettingsCase *s=opaque;JSOwnerRuntimeMetadata before,after;JSOwnerSettingsSnapshot snapshot;
    owner_settings_assert(js_owner_runtime_metadata(s->runtime,&before),"checked settings: read metadata before passive observation");
    size_t initial=attempts;clock_error=-97;cut_arm(&engine_cut, attempts+1);owner_realm_loan_fault=1;
    JSOwnerStatus result=js_owner_scope_settings(scope,OS64_JS_SETTINGS_ENTRY,&snapshot);
    clock_error=0;(void)cut_end(&engine_cut);owner_realm_loan_fault=0;
    owner_settings_assert(result==JS_OWNER_OK && snapshot.kind==JS_OWNER_SETTINGS_MAPPED && snapshot.realm.primary &&
        owner_settings_id(snapshot.admitting_owner,s->ticket.owner) && owner_settings_id(snapshot.realm.owner,s->ticket.owner) &&
        attempts==initial && js_owner_runtime_metadata(s->runtime,&after) && before.summary.tickets==after.summary.tickets &&
        before.summary.loans==after.summary.loans && !after.summary.unknown_escape,
        "checked settings: observation allocates no memory polls no health and issues no holder or loan");return JS_UNDEFINED;
}
static void owner_settings_host_cases(void)
{
    owner_settings_cases(owner_settings_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};config.limits.memory_bytes=8*1024*1024;config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        size_t baseline=live,bytes=live_bytes;os64_js_runtime_t *runtime;os64_js_outcome_t out;JSOwnerTicket ticket;
        owner_settings_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK && os64_js_enable_host_settings(runtime,OS64_JS_ABI_ID,&out)==OS64_JS_OK,
            "checked settings: passive scalar operation fixture");
        OwnerSettingsCase s={.runtime=runtime,.ticket=ticket,.outer=&out,.check=owner_settings_assert};
        owner_settings_assert(js_owner_runtime_task_run(runtime,OS64_JS_ABI_ID,ticket,"passive settings",owner_settings_quiet,&s,&out)==OS64_JS_OK,
            "checked settings: passive observation leaves original task healthy");
        os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
        owner_settings_assert(!report.leaked && live==baseline && live_bytes==bytes,
            "checked settings: native engine and owner metadata balance after passive observation");
    }
}

static bool owner_provider_controls;
static void owner_provider_assert(bool ok,const char *message)
{check(ok,message);if(!ok && owner_provider_controls)exit(1);}
static void owner_provider_fail_next(void *opaque)
{OwnerProviderCase *s=opaque;JS_SetMemoryLimit(JS_GetRuntime(s->context),1);}
static void owner_provider_host_cases(void)
{
    owner_provider_cases(owner_provider_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};config.limits.memory_bytes=8*1024*1024;config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        os64_js_runtime_t *runtime;os64_js_outcome_t out;JSOwnerTicket ticket;
        owner_provider_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"checked providers: status-only registration fixture");
        OwnerProviderCase s=owner_provider_state(runtime,ticket,&out,owner_provider_assert);size_t before=attempts;
        clock_error=-97;owner_realm_loan_fault=1;owner_provider_register(&s);
        owner_provider_assert(attempts==before && !s.resolves && !s.loads && !s.bases,
            "checked providers: status-only registration allocates no storage acquires no loan and polls no clock");clock_error=0;owner_realm_loan_fault=0;
        os64_js_cancel(runtime);
        owner_provider_assert(owner_provider_invoke(&s)==OS64_JS_CANCELLED &&
            js_owner_runtime_set_module_loader(runtime,OS64_JS_ABI_ID,ticket,NULL,&out)==OS64_JS_OK &&
            js_owner_runtime_set_import_base(runtime,OS64_JS_ABI_ID,ticket,NULL,NULL,&out)==OS64_JS_OK,
            "checked providers: terminal cancellation preserves detached-host cleanup admission");os64_js_destroy(runtime);
        size_t baseline=live,bytes=live_bytes;
        owner_provider_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"checked providers: allocation-count fixture");
        s=owner_provider_state(runtime,ticket,&out,owner_provider_assert);owner_provider_register(&s);
        const char *cached="globalThis.providerImporter=()=>import('entry');providerImporter().then(ns=>{globalThis.observed=ns.answer})";
        s.command=cached;owner_provider_assert(owner_provider_invoke(&s)==OS64_JS_OK && s.loads==2,
            "checked providers: compile dependency graph before cached-call allocation sweep");s.mode=7;s.command=NULL;before=attempts;
        owner_provider_assert(owner_provider_invoke(&s)==OS64_JS_OK,"checked providers: successful cached graph provider allocation count");
        size_t cuts=attempts-before;os64_js_destroy(runtime);
        for(size_t cut=1;cut<=cuts;cut++) {
            owner_provider_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"checked providers: actual graph allocation failure fixture");
            s=owner_provider_state(runtime,ticket,&out,owner_provider_assert);owner_provider_register(&s);s.command=cached;
            owner_provider_assert(owner_provider_invoke(&s)==OS64_JS_OK && s.loads==2,
                "checked providers: graph compiles uncut before runtime provider fault");s.mode=7;s.command=NULL;
            cut_arm(&engine_cut, attempts+cut);os64_js_status_t result=owner_provider_invoke(&s);cut_disarm(&engine_cut);JSOwnerRuntimeMetadata m;
            owner_provider_assert((result==OS64_JS_OK || result==OS64_JS_EXCEPTION || result==OS64_JS_UNHANDLED_REJECTION || result==OS64_JS_HOST_FAILURE || result==OS64_JS_LIMIT) &&
                s.calls==2 && s.loads==2 && js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape,
                "checked providers: allocation faults preserve task cleanup and pure provider export boundary");
            owner_provider_assert(js_owner_runtime_set_module_loader(runtime,OS64_JS_ABI_ID,ticket,NULL,&out)==OS64_JS_OK &&
                js_owner_runtime_set_import_base(runtime,OS64_JS_ABI_ID,ticket,NULL,NULL,&out)==OS64_JS_OK,
                "checked providers: allocating graph failure permits native storage detach");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            owner_provider_assert(!report.leaked && live==baseline && live_bytes==bytes,
                "checked providers: native resolver strings engine graph and metadata return to baseline");
        }
        for(unsigned phase=0;phase<2;phase++) {
            owner_provider_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK && (phase?os64_js_enable_import_settings:os64_js_enable_host_settings)(runtime,OS64_JS_ABI_ID,&out)==OS64_JS_OK,
                "checked providers: source-copy and base-return allocation failure fixture");
            s=owner_provider_state(runtime,ticket,&out,owner_provider_assert);owner_provider_register(&s);
            if(phase){s.mode=3;s.before_base=owner_provider_fail_next;}else s.after_source=owner_provider_fail_next;
            os64_js_status_t result=owner_provider_invoke(&s);cut_disarm(&engine_cut);JSOwnerRuntimeMetadata m;
            owner_provider_assert(result==OS64_JS_LIMIT && (phase?s.bases==1:s.loads==1) &&
                js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && m.summary.unknown_escape==(phase!=0),
                "checked providers: native source-copy or raw base-return failure retains global verdict and export classification");
            owner_provider_assert(js_owner_runtime_set_module_loader(runtime,OS64_JS_ABI_ID,ticket,NULL,&out)==OS64_JS_OK &&
                js_owner_runtime_set_import_base(runtime,OS64_JS_ABI_ID,ticket,NULL,NULL,&out)==OS64_JS_OK,
                "checked providers: native allocation failure retains provider cleanup admission");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            owner_provider_assert(!report.leaked && live==baseline && live_bytes==bytes,
                "checked providers: source-copy and base-return failure release all roots");
        }
        printf("checked providers: policy%u %zu cached graph allocation cuts balanced\n",policy,cuts);
    }
}

static JSValue owner_task_export(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    JSContext **out=opaque;owner_task_assert(js_owner_scope_export(scope,out)==JS_OWNER_OK && *out==context,
        "checked tasks: explicit context for raw allocator failure fixture");return JS_UNDEFINED;
}
static JSValue owner_task_expire(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    JSValue value=owner_task_body(scope,context,opaque);monotonic+=1500;return value;
}
static void owner_task_host_cases(void)
{
    owner_task_cases(owner_task_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};config.limits.memory_bytes=8*1024*1024;config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        os64_js_runtime_t *runtime;os64_js_outcome_t out;JSOwnerTicket ticket;
        for(unsigned fault=1;fault<=7;fault++) {
            size_t baseline=live,bytes=live_bytes;
            owner_task_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,
                "checked tasks: admission fault fixture");
            OwnerTaskCase s=owner_task_state(runtime,ticket,&out,owner_task_assert);JSOwnerRuntimeMetadata m;
            if(fault<=2) {
                owner_realm_loan_fault=fault;
                owner_task_assert(owner_task_invoke(&s)==OS64_JS_ADMISSION_REFUSED && !s.calls &&
                    js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape,
                    "checked tasks: actual loan capacity or issuer exhaustion refuses before opening task");owner_realm_loan_fault=0;
                if(fault==1)owner_task_assert(owner_task_invoke(&s)==OS64_JS_OK && s.calls==1,
                    "checked tasks: loan capacity retry starts one independent task");
            } else if(fault==3) {
                clock_error=-91;
                owner_task_assert(owner_task_invoke(&s)==OS64_JS_HOST_FAILURE && !s.calls && js_owner_runtime_metadata(runtime,&m) && !m.summary.loans,
                    "checked tasks: failed preparation clock unwinds loan without calling body");clock_error=0;
            } else if(fault==4) {
                int64_t saved=monotonic;monotonic=INT64_MAX;
                owner_task_assert(owner_task_invoke(&s)==OS64_JS_BAD_ARGUMENT && !s.calls && js_owner_runtime_metadata(runtime,&m) && !m.summary.loans,
                    "checked tasks: unrepresentable deadline releases admitted loan and leaves task closed");monotonic=saved;
                owner_task_assert(owner_task_invoke(&s)==OS64_JS_OK && s.calls==1,"checked tasks: refused deadline does not strand task state");
            } else if(fault==5) {
                JSContext *context=NULL;
                owner_task_assert(js_owner_runtime_scoped_run(runtime,OS64_JS_ABI_ID,ticket,"export",owner_task_export,&context,&out)==OS64_JS_OK,
                    "checked tasks: prepare legacy allocator-failure fixture");
                cut_arm(&engine_cut, attempts+1);void *block=js_malloc(context,4096);cut_disarm(&engine_cut);
                owner_task_assert(!block,"checked tasks: raw allocator failure outside wrapper observation");if(block)js_free(context,block);
                JSValue error=JS_GetException(context);JS_FreeValue(context,error);owner_realm_loan_fault=1;
                owner_task_assert(owner_task_invoke(&s)==OS64_JS_HOST_FAILURE && !s.calls,
                    "checked tasks: known allocator failure wins over local loan-capacity refusal");owner_realm_loan_fault=0;
            } else if(fault==6) {
                os64_js_cancel(runtime);owner_task_assert(owner_task_invoke(&s)==OS64_JS_CANCELLED && !s.calls,
                    "checked tasks: cancellation before admission opens no task body");
            } else {
                const char *code="Promise.resolve().then(()=>{globalThis.oldTaskDrained=1})";
                owner_task_assert(os64_js_eval(runtime,code,strlen(code),"old turn",&out)==OS64_JS_OK && out.jobs_pending &&
                    owner_task_invoke(&s)==OS64_JS_BUSY && !s.calls,
                    "checked tasks: pending previous turn refuses new task and scope");
                owner_task_assert(os64_js_drain_jobs(runtime,UINT64_MAX,&out)==OS64_JS_OK && owner_task_invoke(&s)==OS64_JS_OK && s.calls==1,
                    "checked tasks: draining prior turn enables independent task without old budget reset");
            }
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            owner_task_assert(!report.leaked && live==baseline && live_bytes==bytes,"checked tasks: admission failures balance native engine and metadata");
        }
        config.limits.execution_ms=1;
        owner_task_assert(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,
            "checked tasks: deadline failure fixture");
        OwnerTaskCase timed=owner_task_state(runtime,ticket,&out,owner_task_assert);int64_t original=monotonic;
        owner_task_current=&timed;
        owner_task_assert(js_owner_runtime_task_run(runtime,OS64_JS_ABI_ID,ticket,"bounded native task",owner_task_expire,&timed,&out)==OS64_JS_LIMIT &&
            out.limit==OS64_JS_LIMIT_EXECUTION,"checked tasks: native callback time shares task deadline through final cleanup");
        timed.in_scope=false;timed.scope=NULL;owner_task_current=NULL;
        JSOwnerFailureSnapshot snapshot;
        owner_task_assert(js_owner_runtime_observe_failure(runtime,OS64_JS_ABI_ID,&snapshot)==OS64_JS_OK && snapshot.deadline==original+1000 &&
            snapshot.task_owner.owner.serial==ticket.owner.serial && os64_js_task_end(runtime,OS64_JS_ABI_ID,&out)==OS64_JS_FAILED_RUNTIME,
            "checked tasks: deadline verdict retains original task owner and leaves owned task closed");os64_js_destroy(runtime);
        config.limits.execution_ms=1000;
        size_t baseline=live,bytes=live_bytes;
        const char *code="globalThis.taskAlloc=Array.from({length:4},(_,i)=>({i}));Promise.resolve().then(()=>taskAlloc.push({done:true}))";
        owner_task_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"checked tasks: allocation-count fixture");
        OwnerTaskCase count=owner_task_state(runtime,ticket,&out,owner_task_assert);count.source=code;size_t start=attempts;
        owner_task_assert(owner_task_invoke(&count)==OS64_JS_OK,"checked tasks: successful allocating task and checkpoint");
        size_t cuts=attempts-start;os64_js_destroy(runtime);
        for(size_t cut=1;cut<=cuts;cut++) {
            owner_task_assert(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,(JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"checked tasks: allocating task failure fixture");
            OwnerTaskCase s=owner_task_state(runtime,ticket,&out,owner_task_assert);s.source=code;
            cut_arm(&engine_cut, attempts+cut);os64_js_status_t result=owner_task_invoke(&s);cut_disarm(&engine_cut);JSOwnerRuntimeMetadata m;
            owner_task_assert((result==OS64_JS_OK || result==OS64_JS_EXCEPTION || result==OS64_JS_HOST_FAILURE || result==OS64_JS_LIMIT) && s.calls==1 &&
                js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape &&
                os64_js_task_end(runtime,OS64_JS_ABI_ID,&out)!=OS64_JS_OK,
                "checked tasks: allocation failures unwind loan and owned task without raw export");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            owner_task_assert(!report.leaked && live==baseline && live_bytes==bytes,"checked tasks: task allocation cuts balance all native and engine storage");
        }
        printf("checked tasks: policy%u %zu allocation cuts balanced\n",policy,cuts);
    }
}

static JSValue owner_rejection_export(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    JSContext **out=opaque;
    check(js_owner_scope_export(scope,out)==JS_OWNER_OK && *out==context,
        "checked rejections: explicit compatibility view for raw allocator fixture");return JS_UNDEFINED;
}
static JSValue owner_rejection_advance(JSOwnerRuntimeScope *scope,JSContext *context,
    JSValueConst promise,JSValueConst reason,uint32_t tag,void *opaque)
{
    JSValue value=owner_rejection_body(scope,context,promise,reason,tag,opaque);
    monotonic+=750;return value;
}
static void owner_rejection_host_cases(void)
{
    owner_rejection_cases(owner_runtime_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};
    config.limits.memory_bytes=8*1024*1024;config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        os64_js_runtime_t *runtime=NULL;os64_js_outcome_t out;JSOwnerTicket ticket;
        os64_js_script_host_t host={0};JSOwnerRuntimeMetadata metadata;
        for(unsigned fault=1;fault<=6;fault++) {
            size_t baseline=live,bytes=live_bytes;
            check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK &&
                js_owner_runtime_set_script_host(runtime,OS64_JS_ABI_ID,ticket,&host,&out)==OS64_JS_OK,
                "checked rejections: admission fault fixture");
            OwnerRejectionCase s=owner_rejection_state(runtime,ticket,&out,owner_runtime_assert);owner_rejection_enqueue(&s);
            s.consumed=true;
            if(fault<3) {
                owner_realm_loan_fault=fault;
                check(owner_rejection_consume(&s)==OS64_JS_ADMISSION_REFUSED && s.consumed && !s.calls && !s.reason_freed &&
                    js_owner_runtime_metadata(runtime,&metadata) && !metadata.summary.loans && !metadata.summary.unknown_escape,
                    "checked rejections: actual loan capacity or issuer exhaustion preserves queue before claim");
                owner_realm_loan_fault=0;
                if(fault==1)check(owner_rejection_consume(&s)==OS64_JS_OK && s.consumed && s.reason_freed==1,
                    "checked rejections: capacity retry delivers preserved rejection");
            } else if(fault==3) {
                clock_error=-83;
                check(owner_rejection_consume(&s)==OS64_JS_HOST_FAILURE && s.consumed && !s.calls && !s.reason_freed,
                    "checked rejections: failed fresh clock preserves record and preclaim output");clock_error=0;
            } else if(fault==4) {
                int64_t saved=monotonic;monotonic=INT64_MAX-1;
                check(owner_rejection_consume(&s)==OS64_JS_BAD_ARGUMENT && s.consumed && !s.calls && !s.reason_freed &&
                    js_owner_runtime_metadata(runtime,&metadata) && !metadata.summary.loans,
                    "checked rejections: unrepresentable fresh deadline refuses before claim");monotonic=saved;
                check(owner_rejection_consume(&s)==OS64_JS_OK && s.reason_freed==1,
                    "checked rejections: deadline refusal keeps record retryable");
            } else if(fault==5) {
                JSContext *context=NULL;
                check(js_owner_runtime_scoped_run(runtime,OS64_JS_ABI_ID,ticket,"export",owner_rejection_export,&context,&out)==OS64_JS_OK,
                    "checked rejections: prepare raw allocator compatibility test");
                cut_arm(&engine_cut, attempts+1);void *block=js_malloc(context,4096);cut_disarm(&engine_cut);
                check(!block,"checked rejections: raw engine allocator failed outside wrapper observation");if(block)js_free(context,block);
                JSValue error=JS_GetException(context);JS_FreeValue(context,error);owner_realm_loan_fault=1;
                check(owner_rejection_consume(&s)==OS64_JS_HOST_FAILURE && s.consumed && !s.calls && !s.reason_freed,
                    "checked rejections: allocator failure outranks local loan capacity before claim");owner_realm_loan_fault=0;
            } else {
                os64_js_cancel(runtime);
                check(owner_rejection_consume(&s)==OS64_JS_CANCELLED && s.consumed && !s.calls && !s.reason_freed,
                    "checked rejections: cancellation before claim preserves record");
            }
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            check(s.reason_freed==1 && !report.leaked && live==baseline && live_bytes==bytes,
                "checked rejections: preclaim fault teardown releases preserved queue roots and metadata");
        }
        config.limits.execution_ms=1;
        check(js_owner_runtime_create_with_failure_records(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK &&
            js_owner_runtime_set_script_host(runtime,OS64_JS_ABI_ID,ticket,&host,&out)==OS64_JS_OK,
            "checked rejections: borrowed deadline fixture");
        OwnerRejectionCase deadline=owner_rejection_state(runtime,ticket,&out,owner_runtime_assert);owner_rejection_enqueue(&deadline);
        int64_t original=monotonic;
        check(os64_js_task_begin(runtime,OS64_JS_ABI_ID,"original deadline",&out)==OS64_JS_OK,
            "checked rejections: open deadline-sensitive explicit task");monotonic+=500;
        check(js_owner_runtime_consume_rejection(runtime,OS64_JS_ABI_ID,ticket,"renewal forbidden",owner_rejection_advance,
            &deadline,&deadline.consumed,&out)==OS64_JS_LIMIT && out.limit==OS64_JS_LIMIT_EXECUTION && deadline.consumed &&
            deadline.reason_freed==1 && !strcmp(out.source_name,"original deadline"),
            "checked rejections: callback cannot renew a half-spent explicit-task deadline");
        JSOwnerFailureSnapshot snapshot;
        check(js_owner_runtime_observe_failure(runtime,OS64_JS_ABI_ID,&snapshot)==OS64_JS_OK &&
            snapshot.deadline==original+1000 && snapshot.explicit_task,
            "checked rejections: terminal receipt preserves original task deadline");
        deadline.claimed=false;deadline.scope=NULL;deadline.context=NULL;os64_js_destroy(runtime);
        config.limits.execution_ms=1000;
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK &&
            js_owner_runtime_set_script_host(runtime,OS64_JS_ABI_ID,ticket,&host,&out)==OS64_JS_OK,
            "checked rejections: empty poll has no deadline or loan fixture");
        OwnerRejectionCase empty=owner_rejection_state(runtime,ticket,&out,owner_runtime_assert);
        size_t before_empty=attempts;clock_error=-31;owner_realm_loan_fault=2;empty.consumed=true;
        check(owner_rejection_consume(&empty)==OS64_JS_OK && !empty.consumed && !empty.calls && attempts==before_empty,
            "checked rejections: empty healthy poll creates no deadline allocation or loan");clock_error=0;owner_realm_loan_fault=0;
        owner_rejection_enqueue(&empty);
        JSValue promise,reason;uint32_t tag=91;
        check(os64_js_take_rejection(runtime,OS64_JS_ABI_ID,&promise,&reason,&tag) && tag==0 && !empty.reason_freed &&
            js_owner_runtime_metadata(runtime,&metadata) && metadata.summary.unknown_escape,
            "checked rejections: legacy raw take still transfers owned roots and records compatibility veto");
        JSContext *legacy=os64_js_context(runtime,OS64_JS_ABI_ID,&out);
        JS_FreeValue(legacy,promise);JS_FreeValue(legacy,reason);
        check(empty.reason_freed==1 && !os64_js_take_rejection(runtime,OS64_JS_ABI_ID,&promise,&reason,&tag) &&
            JS_IsUndefined(promise) && JS_IsUndefined(reason) && tag==0,
            "checked rejections: legacy caller releases roots and empty raw take keeps zero-output contract");os64_js_destroy(runtime);
        size_t baseline=live,bytes=live_bytes;
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK &&
            js_owner_runtime_set_script_host(runtime,OS64_JS_ABI_ID,ticket,&host,&out)==OS64_JS_OK,
            "checked rejections: allocation-count fixture");
        OwnerRejectionCase count=owner_rejection_state(runtime,ticket,&out,owner_runtime_assert);owner_rejection_enqueue(&count);count.mode=6;
        size_t start=attempts;
        check(owner_rejection_consume(&count)==OS64_JS_OK && count.reason_freed==1,"checked rejections: successful allocating consumer");
        size_t cuts=attempts-start;os64_js_destroy(runtime);
        for(size_t cut=1;cut<=cuts;cut++) {
            check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK && js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK &&
                js_owner_runtime_set_script_host(runtime,OS64_JS_ABI_ID,ticket,&host,&out)==OS64_JS_OK,
                "checked rejections: consumer allocation-cut fixture");
            OwnerRejectionCase s=owner_rejection_state(runtime,ticket,&out,owner_runtime_assert);owner_rejection_enqueue(&s);s.mode=6;
            cut_arm(&engine_cut, attempts+cut);os64_js_status_t result=owner_rejection_consume(&s);cut_disarm(&engine_cut);
            check((result==OS64_JS_OK || result==OS64_JS_EXCEPTION || result==OS64_JS_HOST_FAILURE || result==OS64_JS_LIMIT) &&
                s.consumed && s.calls==1 && s.reason_freed==1 && js_owner_runtime_metadata(runtime,&metadata) &&
                !metadata.summary.loans && !metadata.summary.unknown_escape,
                "checked rejections: admitted allocation fault consumes once and releases queue roots under loan");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            check(!report.leaked && live==baseline && live_bytes==bytes,
                "checked rejections: allocation cuts balance native engine and owner metadata");
        }
        printf("checked rejections: policy%u %zu consumer allocation cuts balanced\n",policy,cuts);
    }
}

static os64_js_status_t owner_setup_failure_body(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    OwnerSetupCase *s=opaque;s->calls++;s->scope=scope;s->context=context;
    owner_setup_loan(s,"checked setup: faulted installer retains its admitted owner loan");
    check(js_owner_runtime_close(s->runtime,s->ticket)==JS_OWNER_OK,"checked setup: faulted installer closes admitting holder");
    return owner_setup_eval(context,"globalThis.installValue={items:[1,2,3]};Promise.resolve().then(()=>installValue.items.push(4))");
}
static os64_js_status_t owner_setup_never_installer(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{ (void)scope;(void)context;OwnerSetupCase *s=opaque;s->calls++;return OS64_JS_OK; }
static JSValue owner_setup_raw_allocator(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    (void)scope;OwnerSetupCase *s=opaque;
    cut_arm(&engine_cut, attempts+1);void *block=js_malloc(context,4096);cut_disarm(&engine_cut);
    check(!block,"checked setup: raw allocator failure fixture");
    if(block)js_free(context,block);
    JSValue error=JS_GetException(context);JS_FreeValue(context,error);
    owner_realm_loan_fault=1;os64_js_outcome_t nested;
    check(js_owner_runtime_setup(s->runtime,OS64_JS_ABI_ID,s->ticket,owner_setup_never_installer,s,&nested)==OS64_JS_FAILED_RUNTIME && !s->calls,
        "checked setup: raw allocator failure takes precedence over metadata loan capacity");owner_realm_loan_fault=0;
    return JS_UNDEFINED;
}

static void owner_setup_failure_cases(void)
{
    owner_setup_cases(owner_runtime_assert);
    os64_js_config_t config=fixture_config();config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        size_t baseline=live,bytes=live_bytes;os64_js_runtime_t *runtime=NULL;os64_js_outcome_t out;
        JSOwnerTicket ticket,kept;JSOwnerRealmSnapshot state;JSOwnerRuntimeMetadata m;
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){2,3,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_stage(runtime,OS64_JS_ABI_ID,1,&ticket,&out)==OS64_JS_OK &&
            js_owner_runtime_duplicate(runtime,ticket,&kept)==JS_OWNER_OK,"checked setup: count installer allocations");
        OwnerSetupCase s={.runtime=runtime,.ticket=ticket,.outer=&out,.check=owner_runtime_assert,.loans=1};
        size_t before=attempts;
        check(js_owner_runtime_setup(runtime,OS64_JS_ABI_ID,ticket,owner_setup_failure_body,&s,&out)==OS64_JS_OK,
            "checked setup: successful allocation-count installation");size_t cuts=attempts-before;os64_js_destroy(runtime);
        for(size_t cut=1;cut<=cuts;cut++) {
            check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){2,3,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_stage(runtime,OS64_JS_ABI_ID,1,&ticket,&out)==OS64_JS_OK &&
                js_owner_runtime_duplicate(runtime,ticket,&kept)==JS_OWNER_OK,"checked setup: allocation-refusal fixture");
            s=(OwnerSetupCase){.runtime=runtime,.ticket=ticket,.outer=&out,.check=owner_runtime_assert,.loans=1};
            cut_arm(&engine_cut, attempts+cut);
            os64_js_status_t result=js_owner_runtime_setup(runtime,OS64_JS_ABI_ID,ticket,owner_setup_failure_body,&s,&out);cut_disarm(&engine_cut);
            check((result==OS64_JS_HOST_FAILURE || result==OS64_JS_LIMIT || result==OS64_JS_EXCEPTION) && s.calls==1 &&
                js_owner_runtime_owner(runtime,kept,&state)==JS_OWNER_OK && state.staged && state.retired &&
                js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape &&
                m.summary.tickets==1 && m.assigned_owners==2,
                "checked setup: installer allocation failure retires original candidate and unwinds closed-holder loan");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            check(!report.leaked && live==baseline && live_bytes==bytes,"checked setup: allocation cuts balance candidate roots and owner metadata");
        }
        printf("checked setup: policy%u %zu installer allocation cuts balanced\n",policy,cuts);
        for(unsigned fault=1;fault<=2;fault++) {
            check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){2,3,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_stage(runtime,OS64_JS_ABI_ID,1,&ticket,&out)==OS64_JS_OK,"checked setup: loan refusal fixture");
            s=(OwnerSetupCase){.runtime=runtime,.ticket=ticket,.outer=&out,.check=owner_runtime_assert,.loans=1};
            owner_realm_loan_fault=fault;int64_t original_clock=monotonic;clock_step=1000;
            check(js_owner_runtime_setup(runtime,OS64_JS_ABI_ID,ticket,owner_setup_failure_body,&s,&out)==OS64_JS_ADMISSION_REFUSED &&
                !s.calls && monotonic==original_clock && !os64_js_turn_open(runtime) &&
                js_owner_runtime_owner(runtime,ticket,&state)==JS_OWNER_OK && state.staged && !state.retired &&
                js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape,
                "checked setup: loan capacity or exhaustion refuses before preparation without retiring candidate or clock renewal");
            owner_realm_loan_fault=0;clock_step=0;
            if(fault==1)check(js_owner_runtime_setup(runtime,OS64_JS_ABI_ID,ticket,owner_setup_failure_body,&s,&out)==OS64_JS_OK && s.calls==1,
                "checked setup: capacity refusal leaves candidate retryable under a later admitted loan");
            else check(js_owner_runtime_close(runtime,ticket)==JS_OWNER_OK,"checked setup: exhausted issuer preserves existing holder cleanup");
            os64_js_destroy(runtime);
        }
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){2,3,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_stage(runtime,OS64_JS_ABI_ID,1,&ticket,&out)==OS64_JS_OK,"checked setup: preparation refusal fixture");
        s=(OwnerSetupCase){.runtime=runtime,.ticket=ticket,.outer=&out,.check=owner_runtime_assert,.loans=1};
        int64_t original_clock=monotonic;monotonic=INT64_MAX;
        check(js_owner_runtime_setup(runtime,OS64_JS_ABI_ID,ticket,owner_setup_failure_body,&s,&out)==OS64_JS_BAD_ARGUMENT &&
            !s.calls && js_owner_runtime_owner(runtime,ticket,&state)==JS_OWNER_OK && !state.retired &&
            js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape,
            "checked setup: unrepresentable deadline unwinds admitted loan without entering installer");monotonic=original_clock;
        clock_error=-77;
        check(js_owner_runtime_setup(runtime,OS64_JS_ABI_ID,ticket,owner_setup_failure_body,&s,&out)==OS64_JS_HOST_FAILURE &&
            !s.calls && js_owner_runtime_owner(runtime,ticket,&state)==JS_OWNER_OK && state.retired &&
            js_owner_runtime_metadata(runtime,&m) && !m.summary.loans,
            "checked setup: preparation clock failure preserves terminal policy and unwinds setup loan");clock_error=0;
        os64_js_destroy(runtime);
        check(live==baseline && live_bytes==bytes,"checked setup: refusal and preparation cases balance roots");
        JSOwnerTicket parent;
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){2,3,2},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&parent)==JS_OWNER_OK &&
            js_owner_runtime_stage(runtime,OS64_JS_ABI_ID,1,&ticket,&out)==OS64_JS_OK,"checked setup: raw allocation precedence fixture");
        s=(OwnerSetupCase){.runtime=runtime,.ticket=ticket};
        check(js_owner_runtime_scoped_run(runtime,OS64_JS_ABI_ID,parent,"raw allocator",owner_setup_raw_allocator,&s,&out)==OS64_JS_HOST_FAILURE,
            "checked setup: caught native allocation failure retains global terminal policy");
        os64_js_destroy(runtime);
        check(live==baseline && live_bytes==bytes,"checked setup: allocation precedence fixture balances roots");

    }
}

static JSValue owner_scope_failure_body(JSOwnerRuntimeScope *scope,JSContext *context,void *opaque)
{
    OwnerScopeCase *s=opaque;JSOwnerId id;s->calls++;
    check(js_owner_scope_owner(scope,&id)==JS_OWNER_OK && id.serial==s->owner.serial &&
        js_owner_runtime_close(s->runtime,s->ticket)==JS_OWNER_OK,
        "owner scopes: failure body closes holder while its real loan stays admitted");
    const char *code="({value:[1,2,3],label:'scoped allocation'})";
    return JS_Eval(context,code,strlen(code),"scope-alloc.js",JS_EVAL_TYPE_GLOBAL);
}
static void owner_scope_failure_cases(void)
{
    owner_scope_cases(owner_runtime_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};
    config.limits.memory_bytes=8*1024*1024;config.limits.execution_ms=1000;
    for(unsigned policy=0;policy<2;policy++) {
        os64_js_runtime_t *runtime=NULL;os64_js_outcome_t out;JSOwnerTicket ticket;
        size_t baseline=live,bytes=live_bytes;
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"owner scopes: allocation-count fixture");
        OwnerScopeCase state={.runtime=runtime,.ticket=ticket,.owner=ticket.owner};
        size_t before=attempts;
        check(js_owner_runtime_scoped_run(runtime,OS64_JS_ABI_ID,ticket,"scope-alloc.js",
            owner_scope_failure_body,&state,&out)==OS64_JS_OK,"owner scopes: successful allocation-count body");
        size_t cuts=attempts-before;os64_js_destroy(runtime);
        for(size_t cut=1;cut<=cuts;cut++) {
            runtime=NULL;
            check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
                js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"owner scopes: allocation-refusal fixture");
            state=(OwnerScopeCase){.runtime=runtime,.ticket=ticket,.owner=ticket.owner};
            cut_arm(&engine_cut, attempts+cut);
            os64_js_status_t result=js_owner_runtime_scoped_run(runtime,OS64_JS_ABI_ID,ticket,"scope-alloc.js",
                owner_scope_failure_body,&state,&out);cut_disarm(&engine_cut);
            JSOwnerRuntimeMetadata m;
            check(state.calls==1 && (result==OS64_JS_HOST_FAILURE || result==OS64_JS_LIMIT || result==OS64_JS_EXCEPTION) &&
                js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.tickets &&
                m.summary.owners==1 && m.assigned_owners==1 && !m.summary.unknown_escape,
                "owner scopes: callback allocation refusal retains owner and unwinds its closed-holder loan");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            check(!report.leaked && live==baseline && live_bytes==bytes,
                "owner scopes: allocation cuts balance returned roots and native metadata");
        }
        printf("owner scopes: policy%u %zu callback allocation cuts balanced\n",policy,cuts);
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"owner scopes: loan refusal fixture");
        state=(OwnerScopeCase){.runtime=runtime,.ticket=ticket,.owner=ticket.owner};
        for(unsigned fault=1;fault<=2;fault++) {
            owner_realm_loan_fault=fault;
            check(js_owner_runtime_scoped_run(runtime,OS64_JS_ABI_ID,ticket,"loan refusal",owner_scope_failure_body,&state,&out)==
                OS64_JS_ADMISSION_REFUSED && !state.calls,"owner scopes: actual loan capacity/issuer refusal exposes no context");
        }
        owner_realm_loan_fault=0;
        check(js_owner_runtime_close(runtime,ticket)==JS_OWNER_OK,"owner scopes: exhausted loan fixture closes existing holder");
        os64_js_destroy(runtime);
        JSOwnerRuntimeMetadata m;
        os64_js_config_t timed=config;timed.limits.execution_ms=5;
        check(js_owner_runtime_create(&timed,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"owner scopes: execution budget fixture");
        state=(OwnerScopeCase){.runtime=runtime,.ticket=ticket,.owner=ticket.owner,.outer=&out,
            .check=owner_runtime_assert,.source="for(;;){}"};clock_step=1000;
        check(owner_scope_invoke(&state)==OS64_JS_LIMIT && out.limit==OS64_JS_LIMIT_EXECUTION,
            "owner scopes: direct native evaluation borrows guarded execution deadline");clock_step=0;
        check(js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && !m.summary.unknown_escape,
            "owner scopes: interrupted native execution unwinds its loan without implicit export");
        check(js_owner_runtime_close(runtime,ticket)==JS_OWNER_OK,"owner scopes: failed runtime still closes metadata holder");
        os64_js_destroy(runtime);

    }
}

static void owner_realm_failure_cases(void)
{
    owner_realm_cases(owner_runtime_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};config.limits.memory_bytes=8*1024*1024;
    for(unsigned policy=0;policy<2;policy++) {
        size_t baseline=live,bytes=live_bytes;
        os64_js_runtime_t *runtime=NULL;os64_js_outcome_t out;JSOwnerTicket ticket;
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){3,2,1},&runtime,&out)==OS64_JS_OK,"realm owners: child sweep baseline runtime");
        size_t start=attempts;
        check(js_owner_runtime_child(runtime,OS64_JS_ABI_ID,1,&ticket,&out)==OS64_JS_OK,
            "realm owners: child sweep baseline admission");
        size_t cuts=attempts-start;
        js_owner_runtime_close(runtime,ticket);os64_js_destroy(runtime);
        for(size_t i=1;i<=cuts;i++) {
            runtime=NULL;
            check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
                (JSOwnerLimits){3,2,1},&runtime,&out)==OS64_JS_OK,"realm owners: fresh child allocation-cut runtime");
            JSOwnerTicket primary,sentinel={{81,82},83};ticket=sentinel;
            check(js_owner_runtime_primary_ticket(runtime,&primary)==JS_OWNER_OK,"realm owners: live sibling before failed admission");
            cut_arm(&engine_cut, attempts+i);
            os64_js_status_t status=js_owner_runtime_child(runtime,OS64_JS_ABI_ID,1,&ticket,&out);
            cut_disarm(&engine_cut);
            JSOwnerRuntimeMetadata m;JSOwnerRealmSnapshot view;
            check(js_owner_runtime_metadata(runtime,&m) && m.summary.owners==2 && !m.summary.loans &&
                js_owner_runtime_owner(runtime,primary,&view)==JS_OWNER_OK && owner_realm_id_equal(view.owner,primary.owner),
                "realm owners: failure cannot rebind original owner or erase consumed row");
            if(status==OS64_JS_OK) {
                check(m.assigned_owners==2 && !m.unpublished_owners && m.summary.tickets==2 &&
                    js_owner_runtime_close(runtime,ticket)==JS_OWNER_OK,"realm owners: healed refusal publishes one real child holder");
            } else check((status==OS64_JS_HOST_FAILURE || status==OS64_JS_LIMIT) && ticket.serial==83 &&
                m.assigned_owners==1 && m.unpublished_owners==1 && m.summary.tickets==1,
                "realm owners: failed child retains unpublished owner without usable ticket");
            check(js_owner_runtime_close(runtime,primary)==JS_OWNER_OK,"realm owners: failed runtime still permits holder cleanup");
            os64_js_teardown_report_t report;os64_js_destroy_report(runtime,&report);
            check(!report.leaked && live==baseline && live_bytes==bytes,"realm owners: child allocation cuts balance native map and engine");
        }
        printf("realm owners: policy%u %zu child allocation cuts balanced\n",policy,cuts);
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){1,2,1},&runtime,&out)==OS64_JS_OK &&
            js_owner_runtime_primary_ticket(runtime,&ticket)==JS_OWNER_OK,"realm owners: loan-capacity fixture");
        owner_realm_loan_fault=1;
        check(owner_realm_run(runtime,ticket,"globalThis.mustNotRun=1",&out)==OS64_JS_ADMISSION_REFUSED,
            "realm owners: full admitted loan pool refuses before source execution");
        owner_realm_loan_fault=0;
        JSOwnerRuntimeMetadata m;
        check(js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && m.summary.tickets==1 &&
            owner_realm_run(runtime,ticket,"if(typeof mustNotRun!=='undefined')throw Error('loan refusal')",&out)==OS64_JS_OK,
            "realm owners: loan-capacity refusal preserves owner and healthy execution");
        owner_realm_loan_fault=2;
        check(owner_realm_run(runtime,ticket,"throw Error('exhausted')",&out)==OS64_JS_ADMISSION_REFUSED,
            "realm owners: exhausted token issuer refuses execution without wrap");owner_realm_loan_fault=0;
        JSOwnerTicket untouched={{91,92},93};
        check(js_owner_runtime_duplicate(runtime,ticket,&untouched)==JS_OWNER_EXHAUSTED && untouched.serial==93 &&
            js_owner_runtime_metadata(runtime,&m) && !m.summary.loans && js_owner_runtime_close(runtime,ticket)==JS_OWNER_OK,
            "realm owners: exhaustion preserves diagnostics and explicit holder cleanup");
        os64_js_destroy(runtime);
        check(live==baseline && live_bytes==bytes,"realm owners: exhausted namespace root cleanup balances");
    }
}
static size_t owner_admission_baseline;
static void owner_admission_observe(os64_js_runtime_t *runtime,const JSOwnerRuntimeMetadata *m)
{
    if(!runtime) { owner_admission_baseline=live_bytes; return; }
    os64_js_retention_t engine=os64_js_retention_snapshot(runtime,OS64_JS_ABI_ID);
    check(live_bytes-owner_admission_baseline==m->wrapper_bytes+m->charged_bytes+engine.heap_bytes,
        "owner admission: actual native heap census matches wrapper plus metadata plus engine charges");
    check(m->charged_bytes>m->requested_bytes,"owner admission: fixture exercises rounded metadata charge");
}
static void owner_admission_failure_cases(void)
{
    owner_admission_cases(owner_runtime_assert,owner_admission_observe);
    os64_js_config_t config={.limits=os64_js_default_limits()};
    for(unsigned policy=0;policy<2;policy++) {
        size_t baseline=live,bytes=live_bytes,start=attempts;
        os64_js_runtime_t *runtime=NULL; os64_js_outcome_t out;
        check(js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,
            (JSOwnerLimits){3,5,2},&runtime,&out)==OS64_JS_OK,"owner admission: constructor sweep baseline");
        size_t cuts=attempts-start;
        os64_js_destroy(runtime);
        for(size_t i=1;i<=cuts;i++) {
            runtime=(void *)1; cut_arm(&engine_cut, attempts+i);
            os64_js_status_t status=js_owner_runtime_create(&config,(os64_js_teardown_policy_t)policy,
                OS64_JS_ABI_ID,(JSOwnerLimits){3,5,2},&runtime,&out);
            cut_disarm(&engine_cut);
            if(status==OS64_JS_OK) os64_js_destroy(runtime);
            else check(!runtime && (status==OS64_JS_HOST_FAILURE || status==OS64_JS_LIMIT),
                "owner admission: failed construction publishes no partial runtime");
            check(live==baseline && live_bytes==bytes,"owner admission: every allocation refusal balances arena and engine");
        }
        printf("owner admission: policy%u %zu allocation cuts balanced\n",policy,cuts);
    }
    size_t baseline=live,bytes=live_bytes;
    os64_js_runtime_t *runtime=NULL; os64_js_outcome_t out;
    check(js_owner_runtime_create(&config,OS64_JS_TEARDOWN_RECLAIM,OS64_JS_ABI_ID,
        (JSOwnerLimits){3,5,2},&runtime,&out)==OS64_JS_OK,"owner admission: construct tracked bailout fixture");
    JSContext *context=os64_js_context(runtime,OS64_JS_ABI_ID,&out);
    JSValue lost=JS_NewObject(context);
    check(!JS_IsException(lost),"owner admission: retain deliberate native object leak for reporting teardown");
    os64_js_teardown_report_t report;
    os64_js_destroy_report(runtime,&report);
    check(report.leaked && report.reclaimed_blocks && live==baseline && live_bytes==bytes,
        "owner admission: tracked engine bailout also frees independent metadata allocation");
}
static void owner_runtime_failure_cases(void)
{
    owner_runtime_cases(owner_runtime_assert);
    os64_js_config_t config={.limits=os64_js_default_limits()};
    for(unsigned policy=0;policy<2;policy++) {
        os64_js_runtime_t *refused=(void *)1; os64_js_outcome_t rejection;
        size_t allocs=attempts;
        owner_runtime_issuer_exhausted=true;
        check(os64_js_create_with_teardown(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,&refused,&rejection)==OS64_JS_ADMISSION_REFUSED && !refused && attempts==allocs,
            "runtime identity: exhausted issuer refuses before allocation or publication");
        owner_runtime_issuer_exhausted=false;
        uint64_t before,after;
        check(js_owner_incarnation_next(&before)==JS_OWNER_OK,"runtime identity: bracket failed admission");
        os64_js_runtime_t *runtime=(void *)1; os64_js_outcome_t out;
        size_t base=live,bytes=live_bytes;
        cut_arm(&engine_cut, attempts+1);
        check(os64_js_create_with_teardown(&config,(os64_js_teardown_policy_t)policy,OS64_JS_ABI_ID,&runtime,&out)==OS64_JS_HOST_FAILURE && !runtime,
            "runtime identity: failed allocation publishes no runtime");
        cut_disarm(&engine_cut);
        check(js_owner_incarnation_next(&after)==JS_OWNER_OK && after==before+2 && live==base && live_bytes==bytes,
            "runtime identity: failed admission burns ID without leaking wrapper");
    }
}


int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--owner-callback-raw-leak"))return owner_callback_raw_leak_case();
    if (argc == 2 && (!strcmp(argv[1], "--owner-callbacks") || !strcmp(argv[1], "--owner-callbacks-controls"))) {
        owner_callback_controls=!strcmp(argv[1], "--owner-callbacks-controls");owner_callback_host_cases();
        check(live==0,"checked callbacks: native engine and metadata allocations balance");
        printf("checked callbacks: %zu checks, %zu failures\n",checks,failures);return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--string-results")) {
        string_result_cases();
        check(live == 0, "string results: native and engine allocations balance");
        printf("string results: %zu checks, %zu failures\n", checks, failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "--owner-invocations") || !strcmp(argv[1], "--owner-invocations-controls"))) {
        owner_invocation_controls=!strcmp(argv[1], "--owner-invocations-controls");owner_invocation_host_cases();
        check(live==0,"checked invocation: native and engine allocations balance");
        printf("checked invocation: %zu checks, %zu failures\n",checks,failures);return failures?1:0;
    }
    if (argc == 2 && (!strcmp(argv[1], "--owner-settings") || !strcmp(argv[1], "--owner-settings-controls"))) {
        owner_settings_controls=!strcmp(argv[1], "--owner-settings-controls");owner_settings_host_cases();check(live==0,"checked settings: native and engine allocations balance");
        printf("checked settings: %u checks, %u failures\n",checks,failures);return failures?1:0;
    }
    if (argc == 2 && (!strcmp(argv[1], "--owner-providers") || !strcmp(argv[1], "--owner-provider-controls"))) {
        owner_provider_controls=!strcmp(argv[1], "--owner-provider-controls");owner_provider_host_cases();
        check(live==0,"checked providers: native and engine allocations balance");
        printf("checked providers: %u checks, %u failures\n",checks,failures);return failures?1:0;
    }
    if (argc == 2 && (!strcmp(argv[1], "--owner-tasks") || !strcmp(argv[1], "--owner-task-controls"))) {
        owner_task_controls=!strcmp(argv[1], "--owner-task-controls");
        owner_task_host_cases();
        check(live==0,"checked tasks: native and engine allocations balance");
        printf("checked tasks: %u checks, %u failures\n",checks,failures);return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--owner-rejections")) {
        owner_rejection_host_cases();
        check(live==0,"checked rejections: native and engine allocations balance");
        printf("checked rejections: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--owner-setup")) {
        owner_setup_failure_cases();
        check(live==0,"checked setup: native and engine allocations balance");
        printf("checked setup: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--owner-failures")) {
        owner_failure_host_cases();
        check(live==0,"checked failures: native and engine allocations balance");
        printf("checked failures: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--owner-scopes")) {
        owner_scope_failure_cases();
        check(live==0,"owner scopes: native and engine allocations balance");
        printf("owner scopes: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--owner-realms")) {
        owner_realm_failure_cases();
        printf("realm owners: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--owner-admission")) {
        owner_admission_failure_cases();
        printf("owner admission: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--owner-runtime")) {
        owner_runtime_failure_cases();
        printf("owner runtime: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if (argc == 2 && !strcmp(argv[1], "--console")) {
        diagnostic_cases(); output_cases(); console_cases(); console_lines_cases(); console_error_cases();
        console_quiet_cases(); console_argument_cases(); console_quiet_lines_cases();
        check(live == 0, "console: native and engine allocations balance");
        printf("libjs console: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--join")) {
        join_cycle_cases();
        check(live == 0, "join: native and engine allocations balance");
        printf("libjs join: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--overflow")) {
        stack_overflow_cases(); argument_limit_cases(); held_argument_cases();
        check(live == 0, "stack overflow: native and engine allocations balance");
        printf("libjs stack overflow: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--retention")) {
        retention_cases();
        printf("libjs retention: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--failed-code-only")) {
        failed_code_cases();
        printf("libjs failed code: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--ledger")) {
        ledger_cases();
        collector_cases();
        collector_limit_cases();
        printf("libjs ledger: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--execution-scopes-only")) {
        execution_scope_cases();
        printf("libjs execution scopes: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--child-recovery")) {
        child_recovery_cases();
        printf("libjs child recovery: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--recovery-barrier")) {
        recovery_barrier_cases();
        printf("libjs recovery barrier: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--failure-records")) {
        failure_record_cases();
        printf("libjs failure records: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--settings-bridge")) {
        settings_bridge_cases(); settings_bridge_host_cases();
        check(live == 0, "settings bridge releases allocations");
        printf("libjs settings bridge: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--job-payloads")) {
        job_payload_cases();
        check(live == 0, "job payloads release allocations");
        printf("libjs job payloads: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--callback-settings")) {
        callback_settings_cases();
        check(live == 0, "callback records release allocations");
        printf("libjs callback settings: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--browser-jobs")) {
        browser_job_reporting_cases(); browser_job_module_cases(); neutral_promise_settings_cases(); finalization_task_cases();
        check(live == 0, "browser jobs release allocations");
        printf("Browser jobs: %u checks, %u failures\n",checks,failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--neutral-promise-settings")) {
        neutral_promise_settings_cases(); neutral_promise_failure_cases();
        check(live == 0, "neutral Promise settings release allocations");
        printf("Neutral Promise settings: %u checks, %u failed\n",checks,failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--import-settings")) {
        import_settings_cases(); import_failure_cases();
        printf("Import settings: %u checks, %u failed\n",checks,failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--finalization-tasks")) {
        finalization_task_cases(); finalization_failure_cases(); finalization_task_recovery_cases();
        check(live == 0, "finalization tasks release allocations");
        printf("Finalization tasks: %u checks, %u failures\n", checks, failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--finalization-settings")) {
        finalization_settings_cases(); finalization_failure_cases();
        check(live == 0, "finalization settings release allocations");
        printf("libjs finalization settings: %u checks, %u failures\n", checks, failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--host-promise-capabilities")) {
        host_promise_capability_cases(); host_promise_forwarding_cases(); host_promise_failure_cases();
        printf("Host Promise capabilities: %u checks, %u failures\n", checks, failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--neutral-native-jobs")) {
        neutral_native_job_cases(); native_job_failure_cases();
        check(live == 0, "neutral native jobs release allocations");
        printf("Neutral native jobs: %u checks, %u failed\n", checks, failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--host-implementation")) {
        host_implementation_cases();
        check(live == 0, "host implementation releases allocations");
        printf("Host implementation: %u checks, %u failed\n", checks, failures);
        return failures ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--active-script")) {
        active_script_cases();
        check(live == 0, "active script records release allocations");
        printf("libjs active script: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--promise-settings")) {
        promise_settings_cases(); promise_failure_cases();
        check(live == 0, "promise settings release allocations");
        printf("libjs Promise settings: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--current-settings")) {
        current_settings_cases();
        check(live == 0, "current settings release allocations");
        printf("libjs current settings: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--settings-scopes")) {
        settings_scope_cases();
        check(live == 0, "settings scopes release allocations");
        printf("libjs settings scopes: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--native-call-contexts")) {
        native_call_context_cases();
        check(live == 0, "native context cases release allocations");
        printf("libjs native call contexts: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--global-receiver")) {
        global_receiver_cases();
        check(live == 0, "global receiver cases release allocations");
        printf("libjs global receiver: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--global-this")) {
        global_this_cases();
        check(live == 0, "global this cases release allocations");
        printf("libjs global this: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--quiescence")) {
        quiescence_cases();
        printf("libjs quiescence: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--realms-only")) {
        realm_cases(); finalization_task_recovery_cases(); realm_host_cases(); promise_failure_cases(); finalization_failure_cases(); import_failure_cases(); neutral_promise_failure_cases(); native_job_failure_cases();
        check(live == 0, "realm cases release every allocation");
        printf("libjs realms: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if ((argc == 2 && !strcmp(argv[1], "--compile-failure")) ||
        ((argc == 2 || argc == 3) && !strcmp(argv[1], "--compile-failure-pending"))) {
        if (!strcmp(argv[1], "--compile-failure")) compile_failure_cases();
        else compile_failure_pending(argc == 3 ? argv[2] : NULL);
        printf("libjs compile failure: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--intl")) {
        intl_cases();
        printf("libjs intl alone: %u checks, %u failures, %zu live allocations\n", checks, failures, live);
        return failures != 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "--raw-construction")) {
        cut_arm(&engine_cut, attempts + (argc == 3 ? strtoul(argv[2], NULL, 10) : 12));
        JSRuntime *engine = JS_NewRuntime();
        JSContext *context = JS_NewContext(engine);
        cut_disarm(&engine_cut);
        if (context) JS_FreeContext(context);
        JS_FreeRuntime(engine);
        check(context == NULL && live == 0, "raw engine reclaims context prototype allocation failure");
        return failures != 0;
    }
    if (argc == 2) {
        os64_js_config_t config = fixture_config();
        if (!strncmp(argv[1], "--reclaim-", 10)) {
            os64_js_outcome_t outcome;
            os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID,
                                         &fixture_runtime, &outcome);
        } else fixture_runtime = create_fixture(&config);
        if (!fixture_runtime) return 1;
        if (!strcmp(argv[1], "--leak")) {
            os64_js_outcome_t outcome;
            JSContext *context = os64_js_context(fixture_runtime, OS64_JS_ABI_ID, &outcome);
            (void)JS_NewObject(context);
            os64_js_destroy(fixture_runtime);
        } else if (!strcmp(argv[1], "--reclaim-raw-leak")) {
            os64_js_outcome_t outcome;
            JSContext *context = os64_js_context(fixture_runtime, OS64_JS_ABI_ID, &outcome);
            (void)JS_NewObject(context);
            JSRuntime *engine = JS_GetRuntime(context);
            JS_FreeContext(context);
            JS_FreeRuntime(engine);
        } else if (!strcmp(argv[1], "--reclaim-fatal")) {
            jsport_fatal("unrelated invariant fixture", __FILE__, __LINE__);
        } else if (!strcmp(argv[1], "--active-destroy") || !strcmp(argv[1], "--reclaim-active-destroy")) {
            os64_js_outcome_t outcome;
            install_native(fixture_runtime, "destroy", native_destroy);
            execute_fixture(fixture_runtime, "destroy()", &outcome);
        }
        return 1;
    }
    tracked_allocator_cases(); tracked_construction_cases(); set_prototype_refused_cases(); teardown_cases(); runtime_cases(); clock_cases(); diagnostic_cases(); regexp_unicode_sets_cases(); allocation_cases(); thread_cases();
    file_cases(); file_boundary_cases(); output_cases(); console_cases(); console_lines_cases(); console_error_cases(); console_quiet_cases(); console_argument_cases(); console_quiet_lines_cases(); join_cycle_cases(); transaction_descriptor_cases(); transaction_trap_case(); setup_allocation_cases();
    execution_scope_cases(); ledger_cases(); collector_cases(); collector_limit_cases(); failed_code_cases(); failure_record_cases(); recovery_barrier_cases(); child_recovery_cases(); retention_cases(); owner_runtime_failure_cases(); owner_admission_failure_cases(); owner_realm_failure_cases(); owner_scope_failure_cases(); owner_failure_host_cases(); owner_setup_failure_cases(); owner_rejection_host_cases(); owner_task_host_cases(); owner_provider_host_cases(); owner_settings_host_cases(); owner_invocation_host_cases(); owner_callback_host_cases();
    realm_cases(); finalization_task_recovery_cases(); realm_host_cases(); promise_failure_cases(); finalization_failure_cases(); import_failure_cases(); neutral_promise_failure_cases();
    job_payload_cases();

    task_cases();
    script_host_cases();
    module_cases();
    import_call_cases();
    module_meta_cases();
    module_sweep_cases();
    module_species_cases();
    module_watch_sweep_cases();
    string_result_cases();
    bytecode_cases();
    module_bytecode_cases();
    error_stack_cases();
    error_frameless_throw_cases();
    error_host_frame_cases();
    error_dialect_cases();
    host_autoinit_cases();
    eval_code_cases();
    can_compile_cases();
    numeric_name_cases();
    error_cost_cases();
    v8_edge_cases();
    capture_refusal_cases();
    rope_cases();
    nul_cases();
    address_escape_cases();
    error_wording_cases();
    stack_overflow_cases();
    argument_limit_cases();
    held_argument_cases();
    symbol_dispose_cases();
    legacy_caller_cases();
    regexp_legacy_cases();
    math_hypot_cases();
    intl_cases();
    native_job_failure_cases();
    host_promise_failure_cases();
    check(live == 0, "runtime suite releases every fixture allocation");
    printf("libjs runtime: %u checks, %u failures, %zu live allocations, %u native calls\n",
           checks, failures, live, native_calls);
    return failures != 0;
}
