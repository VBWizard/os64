/* A job payload's callback and the budget (CONTRACT.md § Fast queries): the
 * payload's first callback stands on the observation that admitted its job,
 * any other callback observes in full, and the observation after the job
 * notices a deadline the callback spent. The payloads are made the way a
 * binding makes them: captured through a pass, enqueued with
 * JS_EnqueueJobPayload, finalized once by the engine. */
enum { PAYLOAD_CALL, PAYLOAD_TWICE, PAYLOAD_SILENT };

typedef struct {
    os64_js_runtime_t *runtime;
    os64_js_realm_t *realm;
    os64_js_query_t query;
    unsigned runs, finalized, called;
    int64_t reads[2][2];
} PayloadFixture;

typedef struct {
    PayloadFixture *fixture;
    os64_js_callback_t record;
    unsigned kind;
} PayloadJob;

static PayloadFixture *payload_fixture;
static int64_t payload_body_reads;

static JSValue payload_body(JSContext *ctx, JSValueConst callback, void *opaque)
{
    (void)opaque;
    payload_fixture->called++;
    payload_body_reads = clock_reads;
    return JS_Call(ctx, callback, JS_UNDEFINED, 0, NULL);
}

/* A callback's clock reads: those before its body, and all of them. */
static JSValue payload_callback(PayloadJob *job, unsigned which)
{
    PayloadFixture *f = job->fixture;
    int64_t start = clock_reads;
    payload_body_reads = -1;
    JSValue value = JS_UNDEFINED;
    const char *why = NULL;
    os64_js_status_t status = os64_js_query_job_callback(&f->query, f->realm, &job->record,
        payload_body, NULL, &value, &why);
    f->reads[which][0] = payload_body_reads < 0 ? -1 : payload_body_reads - start;
    f->reads[which][1] = clock_reads - start;
    return status == OS64_JS_OK || status == OS64_JS_EXCEPTION ? value : JS_EXCEPTION;
}

static JSValue payload_run(JSContext *ctx, void *payload)
{
    (void)ctx;
    PayloadJob *job = payload;
    job->fixture->runs++;
    if (job->kind == PAYLOAD_SILENT) return JS_UNDEFINED;
    JSValue value = payload_callback(job, 0);
    if (job->kind != PAYLOAD_TWICE || JS_IsException(value)) return value;
    JS_FreeValue(ctx, value);
    return payload_callback(job, 1);
}

static void payload_finalize(JSRuntime *rt, void *payload)
{
    PayloadJob *job = payload;
    job->fixture->finalized++;
    os64_js_callback_release(rt, &job->record);
}

static const JSJobPayloadClass payload_class = {payload_run, payload_finalize};

/* enqueue(callback, kind) */
static JSValue payload_enqueue(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc;
    PayloadFixture *f = payload_fixture;
    PayloadJob job = {f, OS64_JS_CALLBACK_INIT, 0};
    if (JS_ToUint32(ctx, &job.kind, argv[1]) < 0) return JS_EXCEPTION;
    if (os64_js_query_callback_capture(&f->query, argv[0], &job.record) != OS64_JS_OK)
        return JS_ThrowInternalError(ctx, "payload capture refused");
    if (JS_EnqueueJobPayload(ctx, ctx, ctx, &payload_class, &job, sizeof(job)) < 0) {
        os64_js_callback_release(JS_GetRuntime(ctx), &job.record);
        return JS_EXCEPTION;
    }
    return JS_UNDEFINED;
}

/* direct(callback): the job form reached outside any job. */
static JSValue payload_direct(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc;
    PayloadFixture *f = payload_fixture;
    PayloadJob job = {f, OS64_JS_CALLBACK_INIT, PAYLOAD_CALL};
    if (os64_js_query_callback_capture(&f->query, argv[0], &job.record) != OS64_JS_OK)
        return JS_ThrowInternalError(ctx, "direct capture refused");
    JSValue value = payload_callback(&job, 0);
    os64_js_callback_release(JS_GetRuntime(ctx), &job.record);
    return value;
}

/* spend(): the deadline gone in one native call, far fewer than the
 * interrupt handler's 10000 polls. */
static JSValue payload_spend(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)ctx; (void)self; (void)argc; (void)argv;
    monotonic += 5000000;
    return JS_UNDEFINED;
}

static bool payload_open(PayloadFixture *f, int policy)
{
    *f = (PayloadFixture){0};
    payload_fixture = f;
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t out;
    check(os64_js_create_with_teardown(&config, policy, OS64_JS_ABI_ID, &f->runtime, &out) == OS64_JS_OK,
          "job payloads: runtime created");
    if (!f->runtime) return false;
    check(os64_js_enable_browser_jobs(f->runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK &&
          os64_js_query_open(f->runtime, OS64_JS_ABI_ID, &f->query, &out) == OS64_JS_OK,
          "job payloads: browser jobs and a pass");
    f->realm = os64_js_primary_realm(f->runtime, OS64_JS_ABI_ID, &out);
    JSContext *ctx = os64_js_realm_context(f->realm, OS64_JS_ABI_ID, &out);
    if (!ctx) return false;
    JSValue global = JS_GetGlobalObject(ctx);
    check(JS_SetPropertyStr(ctx, global, "enqueue", JS_NewCFunction(ctx, payload_enqueue, "enqueue", 2)) == 1 &&
          JS_SetPropertyStr(ctx, global, "direct", JS_NewCFunction(ctx, payload_direct, "direct", 1)) == 1 &&
          JS_SetPropertyStr(ctx, global, "spend", JS_NewCFunction(ctx, payload_spend, "spend", 0)) == 1,
          "job payloads: natives installed");
    JS_FreeValue(ctx, global);
    return true;
}

static void job_payload_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        PayloadFixture f;
        os64_js_outcome_t out;
        if (payload_open(&f, policy)) {
            check(realm_execute(f.realm, "globalThis.ran=0;enqueue(()=>{ran++},0);", &out) == OS64_JS_OK &&
                  f.runs == 1 && f.called == 1 && f.finalized == 1,
                  "job payloads: a payload runs once and is finalized once");
            check(f.reads[0][0] == 0 && f.reads[0][1] == 0,
                  "job payloads: the first callback stands on the job's observation, before and after");
            check(realm_execute(f.realm, "enqueue(()=>{ran++},1);", &out) == OS64_JS_OK &&
                  f.runs == 2 && f.called == 3 && f.finalized == 2 && f.reads[0][1] == 0,
                  "job payloads: a job calling back twice runs both");
            check(f.reads[1][0] == 1 && f.reads[1][1] == 2,
                  "job payloads: the second callback in a job observes in full");
            check(realm_execute(f.realm, "enqueue(()=>{ran++},2);", &out) == OS64_JS_OK &&
                  f.runs == 3 && f.called == 3 && f.finalized == 3,
                  "job payloads: a silent payload is finalized without a callback");
            check(realm_execute(f.realm, "direct(()=>{ran++});", &out) == OS64_JS_OK &&
                  f.called == 4 && f.reads[0][0] == 1 && f.reads[0][1] == 2,
                  "job payloads: a job that never called back leaves no observation for a later callback");
            os64_js_destroy(f.runtime);
        }
        if (payload_open(&f, policy)) {
            os64_js_status_t status = realm_execute(f.realm,
                "globalThis.second=false;enqueue(()=>spend(),0);enqueue(()=>{second=true},0);", &out);
            check(status == OS64_JS_LIMIT && out.limit == OS64_JS_LIMIT_EXECUTION && f.runs == 1 && f.called == 1,
                  "job payloads: a deadline spent in a payload's callback stops the next job");
            check(f.finalized == 1, "job payloads: the job that did not run is still queued");
            os64_js_destroy(f.runtime);
            check(f.finalized == 2, "job payloads: teardown finalizes a queued payload once");
        }
        if (payload_open(&f, policy)) {
            os64_js_status_t status = realm_execute(f.realm, "enqueue(()=>spend(),0);", &out);
            check(status == OS64_JS_LIMIT && out.limit == OS64_JS_LIMIT_EXECUTION && f.runs == 1 && f.finalized == 1,
                  "job payloads: a deadline spent by the last job is noticed as the call leaves");
            os64_js_destroy(f.runtime);
        }
    }
    payload_fixture = NULL;
}
