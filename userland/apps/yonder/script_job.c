// script_job.c — a script's source fetched and decoded on a worker
// (script_job.h).

#include "script_job.h"
#include "dom/dom.h"
#include "fetch_job.h"
#include "net_record.h"
#include "os64/mem.h"
#include "os64/slurp.h"
#include "os64/str.h"
#include "way/origin.h"

#define SCRIPT_ACCEPT "*/*"

// The compiled form kept for the script's text, read into its record, whose
// entry (partition, credentials, address) is filled: BYTECODE_CACHE.md § 5.
static void bytecode_read(const yonder_script_job_t *j, yonder_script_t *s)
{
    yonder_bytecode_t *bc = s->bytecode;
    yonder_script_bytecode_tag(s->source, s->length, bc->tag, sizeof(bc->tag));
    const way_cache_key_t key = {bc->partition, bc->credentials, bc->url};
    (void)way_cache_companion_get(j->hooks.cache, &key, bc->tag, &bc->blob, &bc->length, SCRIPT_BYTECODE_MAX);
}

// A crossorigin script from the network: HTML's CORS request, made by the
// fetch job whose hops and checks a page's own requests have. A server that
// does not let the page read it is no source, as a failed fetch is.
static int64_t cors_run(yonder_script_job_t *j, yonder_script_t *s, bool (*cancelled)(void *ctx), void *ctx)
{
    yonder_fetch_job_t *fetch = os64_calloc(1, sizeof(*fetch));
    if (fetch == NULL)
        return 0;
    // It borrows what the script's job owns, and is freed without
    // yonder_fetch_release, which would let that go.
    fetch->url = j->url;
    fetch->agent = j->agent;
    fetch->identity = j->hooks.identity;
    fetch->request.origin = j->hooks.metadata.origin;
    fetch->request.prohibits_mixed = j->prohibits_mixed;
    fetch->request.mode = WAY_MODE_CORS;
    fetch->request.credentials = j->credentials;
    fetch->request.redirect = WAY_REDIRECT_FOLLOW;
    fetch->request.policy = j->hooks.policy;
    fetch->request.names_origin = way_identity_element_origin(j->hooks.identity);
    os64_strcopy(fetch->request.method, sizeof(fetch->request.method), "GET");
    os64_strcopy(fetch->referrer, sizeof(fetch->referrer), j->hooks.referrer);
    fetch->jar = j->hooks.jar;
    fetch->cache = j->hooks.cache;
    fetch->tap = j->tap;
    fetch->max_body = SCRIPT_SOURCE_MAX;
    fetch->default_accept = SCRIPT_ACCEPT;
    fetch->script = fetch->classic = true;
    void *product = NULL;
    yonder_fetch_run(fetch, cancelled, ctx, &product);
    os64_free(fetch);
    yonder_fetched_t *got = product;
    if (got == NULL)
        return 0;
    j->hooks.cookies_short = got->cookies_short;
    if (!got->ok)
        os64_strcopy(s->why, sizeof(s->why), got->why);
    char essence[WAY_MIME_ESSENCE_MAX], charset[HTTP_CHARSET_MAX];
    if (got->ok && got->status >= 200 && got->status < 300 && !cancelled(ctx) &&
        way_mime_of_headers(got->headers, got->headers_len, essence, sizeof(essence), charset, sizeof(charset))) {
        os64_strcopy(s->url, sizeof(s->url), got->url);
        s->source = yonder_script_decode(got->body != NULL ? got->body : (const uint8_t *)"", got->body_len, charset,
                                         j->fallback, &s->length);
        s->ok = s->source != NULL;
        if (s->ok && got->bytecode != NULL) {
            s->bytecode = got->bytecode;
            got->bytecode = NULL;
            bytecode_read(j, s);
        }
    }
    yonder_fetched_free(got);
    return s->ok ? 1 : 0;
}

int64_t yonder_script_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    yonder_script_job_t *j = job;
    yonder_script_t *s = os64_calloc(1, sizeof(*s));
    if (s == NULL)
        return -1;
    *out = s;
    s->policy = WAY_POLICY_UNSAID;
    os64_strcopy(s->url, sizeof(s->url), j->url);
    // A blob: address's script is its entry's bytes, read in place, its
    // label the Blob type's charset as a response's is its Content-Type's,
    // and no compiled form kept (it has no cache entry to keep one beside).
    if (j->blob != NULL) {
        size_t len = os64_dom_blob_length(j->blob);
        if (len > SCRIPT_SOURCE_MAX)
            return 0;
        s->source = yonder_script_decode_typed(os64_dom_blob_bytes(j->blob), len, os64_dom_blob_type(j->blob),
                                               j->fallback, &s->length);
        s->ok = s->source != NULL;
        return s->ok ? 1 : 0;
    }
    // A data: address is its own body, its label the charset its type
    // names. Any type is a script's, as any response's is.
    const char *data = yonder_script_address(j);
    if (os64_strlen(data) > 5 && os64_memcmp(data, "data:", 5) == 0) {
        uint8_t *bytes = NULL;
        size_t len = 0;
        char type[WAY_MIME_SERIALIZED_MAX];
        if (!yonder_fetch_data_url(data, SCRIPT_SOURCE_MAX, &bytes, &len, type, sizeof(type)))
            return 0;
        s->source = yonder_script_decode_typed(bytes, len, type, j->fallback, &s->length);
        os64_free(bytes);
        s->ok = s->source != NULL;
        return s->ok ? 1 : 0;
    }
    // A script beside a page read from disk is a file, with no label but
    // the fallback.
    if (os64_strlen(j->url) > 7 && os64_memcmp(j->url, "file://", 7) == 0) {
        uint8_t *bytes = NULL;
        size_t len = 0;
        if (os64_slurp(j->url + 7, SCRIPT_SOURCE_MAX, &bytes, &len) != OS64_SLURP_OK)
            return 0;
        s->source = yonder_script_decode(bytes, len, NULL, j->fallback, &s->length);
        os64_free(bytes);
        s->ok = s->source != NULL;
        return s->ok ? 1 : 0;
    }
    if (j->cors)
        return cors_run(j, s, cancelled, ctx);
    os64_fetch_options_t opt = {0};
    opt.user_agent = j->agent;
    opt.accept = SCRIPT_ACCEPT;
    j->hooks.cancelled = cancelled;
    j->hooks.cancel_ctx = ctx;
    way_whole_t body;
    if (!way_fetch_whole(&j->hooks, j->url, &opt, SCRIPT_SOURCE_MAX, &body))
        return 0;
    // A script is any 2xx body: the old web serves scripts as text/html,
    // text/plain and worse, and browsers run them all. An imported one is
    // judged by its type, as HTML's worker-imported script is.
    bool usable = body.status >= 200 && body.status < 300 &&
                  (!j->import || os64_dom_javascript_mime(body.content_type, os64_strlen(body.content_type)));
    s->policies = body.policies;
    s->policy = body.referrer_policy;
    if (!usable || cancelled(ctx)) {
        os64_free(body.bytes);
        return 0;
    }
    os64_strcopy(s->url, sizeof(s->url), body.url);
    s->muted = yonder_script_muted(j, body.url);
    s->source = yonder_script_decode(body.bytes, body.len, body.charset, j->fallback, &s->length);
    os64_free(body.bytes);
    s->ok = s->source != NULL;
    // A body the cache holds may have its compiled form beside it, and a
    // compile of it is kept there (BYTECODE_CACHE.md § 5); one it does not
    // hold has neither. Without memory for the record, it runs as source.
    // Its entry is way_fetch_whole's: the page's partition, whether the
    // request sent cookies (it has a jar), the address asked for.
    if (s->ok && body.kept && !cancelled(ctx) && (s->bytecode = os64_calloc(1, sizeof(*s->bytecode))) != NULL) {
        yonder_bytecode_t *bc = s->bytecode;
        way_partition_of(&j->hooks.metadata.origin, bc->partition, sizeof(bc->partition));
        bc->credentials = j->hooks.jar != NULL;
        os64_strcopy(bc->url, sizeof(bc->url), j->url);
        bytecode_read(j, s);
    }
    return s->ok ? 1 : 0;
}

void yonder_script_release(void *job, void *product)
{
    yonder_script_t *s = product;
    if (s != NULL) {
        os64_free(s->source);
        way_csp_release(s->policies);
        yonder_bytecode_free(s->bytecode);
        os64_free(s);
    }
    if (job != NULL) {
        os64_dom_blob_release(((yonder_script_job_t *)job)->blob);
        os64_free(((yonder_script_job_t *)job)->data);
        yonder_net_tap_done(((yonder_script_job_t *)job)->tap);
    }
    os64_free(job);
}
