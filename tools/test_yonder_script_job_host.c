/* test_yonder_script_job_host.c — a `src` script's worker (script_job.c) on
 * the host, under the sanitizers, against a fake fetch and a fake cache:
 * the scripted-page suites stand a fake in for this worker, so its own
 * rules are held here (BYTECODE_CACHE.md § 5, § 6). A body the cache holds
 * has its compiled form looked for under the address asked for and the
 * source's tag, beside the entry the fetch kept it under (the page's
 * partition, credentialed, the address), and gets a record a compile's
 * form is kept under; one it
 * does not hold gets neither. A blob: or data: script is its own body. A
 * file: one is read for the documents that may (file_askers.h). */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "file_askers.h"
#include "script_job.h"
#include "dom/dom.h"
#include "fetch_job.h"
#include "os64/slurp.h"
#include "os64/str.h"

static int checks, failures;
static size_t live;

static void expect(const char *name, bool ok)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

void *os64_malloc(size_t size)
{
    void *at = malloc(size != 0 ? size : 1);
    live += at != NULL;
    return at;
}
void *os64_calloc(size_t count, size_t size)
{
    void *at = os64_malloc(count * size);
    if (at != NULL)
        memset(at, 0, count * size);
    return at;
}
void *os64_realloc(void *ptr, size_t size)
{
    void *at = realloc(ptr, size != 0 ? size : 1);
    live += at != NULL && ptr == NULL;
    return at;
}
void os64_free(void *ptr)
{
    live -= ptr != NULL;
    free(ptr);
}

/* The one file of this machine there is, and how many were asked for. */
static const char kFileScript[] = "local = 1;";
static int s_opened;
os64_slurp_status_t os64_slurp(const char *path, size_t max, uint8_t **out, size_t *len)
{
    s_opened++;
    *out = NULL;
    *len = 0;
    size_t n = strlen(kFileScript);
    if (strcmp(path, "/pages/app.js") != 0)
        return OS64_SLURP_NO_FILE;
    if (n > max)
        return OS64_SLURP_TOO_BIG;
    *out = os64_malloc(n);
    memcpy(*out, kFileScript, n);
    *len = n;
    return OS64_SLURP_OK;
}

/* Decoding is not what is held here (script_decode.c is the window's suites'
 * too): every label is UTF-8's, and nothing is printed. */
/* The Encoding Standard's names, lower case as libhtml answers them, for
 * the labels these cases use. */
const char *os64_html_encoding_for_label(const char *label, size_t len)
{
    if ((len == 5 && strncasecmp(label, "utf-8", 5) == 0) || (len == 4 && strncasecmp(label, "utf8", 4) == 0))
        return "utf-8";
    if ((len == 12 && strncasecmp(label, "windows-1252", 12) == 0) || (len == 6 && strncasecmp(label, "latin1", 6) == 0))
        return "windows-1252";
    return NULL;
}
int64_t os64_write(int32_t handle, const void *buf, size_t len)
{
    (void)handle; (void)buf;
    return (int64_t)len;
}
/* libway's origin code is linked for the partition (way_partition_of); its
 * preflight cache's lock, which this test never takes, wants a yield. */
void os64_yield(void)
{
}

/* libdom's judgement of a type, for an imported script, which no job here
 * is: libdom's tests hold it. */
bool os64_dom_javascript_mime(const char *value, size_t length)
{
    (void)value; (void)length;
    return true;
}

/* The fetch: this body, the cache holding it or not, its response's
 * policies and its status. */
static const char *s_body;
static bool s_kept;
static way_csp_list_t *s_policies;
static int32_t s_status = 200;
bool way_fetch_whole(way_hooks_t *hooks, const char *url, os64_fetch_options_t *opt, size_t cap,
                     way_whole_t *out)
{
    (void)hooks; (void)opt; (void)cap;
    memset(out, 0, sizeof(*out));
    size_t n = strlen(s_body);
    out->bytes = os64_malloc(n);
    memcpy(out->bytes, s_body, n);
    out->len = n;
    out->status = s_status;
    out->policies = way_csp_hold(s_policies);
    snprintf(out->url, sizeof(out->url), "%s", url);
    snprintf(out->charset, sizeof(out->charset), "utf-8");
    out->kept = s_kept;
    return true;
}

/* The CORS request: what the job it was asked with said, and the answer. */
static int s_cors_runs;
static yonder_fetch_job_t s_cors;
static char s_cors_url[OS64_FETCH_URL_MAX];
static const char *s_cors_headers = "Content-Type: text/javascript\r\n", *s_cors_final = "https://x.test/app.js";
static bool s_cors_refused;
int64_t yonder_fetch_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    (void)cancelled; (void)ctx;
    s_cors_runs++;
    s_cors = *(yonder_fetch_job_t *)job;
    snprintf(s_cors_url, sizeof(s_cors_url), "%s", s_cors.url);
    yonder_fetched_t *got = os64_calloc(1, sizeof(*got));
    *out = got;
    got->cookies_short.left = 3;
    // A refusal's product says why, and here holds the whole answer beside
    // it: `ok` alone says that it is nobody's to read.
    got->ok = !s_cors_refused;
    if (s_cors_refused)
        snprintf(got->why, sizeof(got->why), "CORS: not this page's");
    got->status = s_status;
    got->url = os64_malloc(strlen(s_cors_final) + 1);
    strcpy(got->url, s_cors_final);
    got->headers_len = strlen(s_cors_headers);
    got->headers = os64_malloc(got->headers_len + 1);
    strcpy(got->headers, s_cors_headers);
    got->body_len = strlen(s_body);
    got->has_body = got->body_len != 0;
    if (got->has_body) {
        got->body = os64_malloc(got->body_len);
        memcpy(got->body, s_body, got->body_len);
    }
    if (s_kept) {
        got->bytecode = os64_calloc(1, sizeof(*got->bytecode));
        strcpy(got->bytecode->partition, "https page.test");
        strcpy(got->bytecode->url, s_cors.url);
        got->bytecode->credentials = s_cors.request.credentials == WAY_CREDENTIALS_INCLUDE;
    }
    return 1;
}
void yonder_fetched_free(yonder_fetched_t *got)
{
    if (got == NULL)
        return;
    os64_free(got->url);
    os64_free(got->headers);
    os64_free(got->body);
    yonder_bytecode_free(got->bytecode);
    os64_free(got);
}

/* The cache's companions: what was asked for, and what is there. */
static int s_gets;
static char s_got_partition[WAY_PARTITION_MAX], s_got_url[OS64_FETCH_URL_MAX], s_got_tag[WAY_COMPANION_TAG_MAX];
static bool s_got_credentials;
static const char *s_companion;
bool way_cache_companion_get(way_cache_t *cache, const way_cache_key_t *key, const char *tag, uint8_t **bytes,
                             size_t *len, size_t cap)
{
    (void)cache;
    s_gets++;
    snprintf(s_got_partition, sizeof(s_got_partition), "%s", key->partition);
    s_got_credentials = key->credentials;
    snprintf(s_got_url, sizeof(s_got_url), "%s", key->url);
    snprintf(s_got_tag, sizeof(s_got_tag), "%s", tag);
    *bytes = NULL;
    *len = 0;
    if (s_companion == NULL || strlen(s_companion) > cap)
        return false;
    *len = strlen(s_companion);
    *bytes = os64_malloc(*len);
    memcpy(*bytes, s_companion, *len);
    return true;
}
static int s_puts;
bool way_cache_companion_put(way_cache_t *cache, const way_cache_key_t *key, const char *tag, const uint8_t *bytes,
                             size_t len)
{
    (void)cache; (void)key; (void)tag; (void)bytes; (void)len;
    s_puts++;
    return true;
}

os64_dom_blob_t *host_blob_new(const void *bytes, size_t length, const char *type);

static bool never(void *ctx)
{
    (void)ctx;
    return false;
}

// A job without a jar sends no cookies: a worker's script whose
// credentials are omitted. The jar is never opened here (way_fetch_whole
// is this file's), so any address stands for one.
static bool s_no_jar;

static yonder_script_t *run(const char *url)
{
    yonder_script_job_t *job = os64_calloc(1, sizeof(*job));
    job->kind = YONDER_JOB_SCRIPT;
    snprintf(job->url, sizeof(job->url), "%s", url);
    job->hooks.cache = (way_cache_t *)&s_gets;
    job->hooks.jar = s_no_jar ? NULL : (way_jar_t *)&s_puts;
    // Fetched for a page of https://page.test.
    os64_strcopy(job->hooks.metadata.origin.scheme, sizeof(job->hooks.metadata.origin.scheme), "https");
    os64_strcopy(job->hooks.metadata.origin.host, sizeof(job->hooks.metadata.origin.host), "page.test");
    job->hooks.metadata.origin.port = 443;
    void *out = NULL;
    yonder_script_run(job, never, NULL, &out);
    os64_free(job);
    return out;
}

static void release(yonder_script_t *got)
{
    yonder_script_release(os64_calloc(1, sizeof(yonder_script_job_t)), got);
}

static yonder_script_job_t *cors_job(const char *url, way_credentials_t credentials)
{
    yonder_script_job_t *job = os64_calloc(1, sizeof(*job));
    job->kind = YONDER_JOB_SCRIPT;
    job->agent = "an agent";
    snprintf(job->url, sizeof(job->url), "%s", url);
    snprintf(job->hooks.referrer, sizeof(job->hooks.referrer), "https://page.test/p");
    job->hooks.policy = WAY_POLICY_ORIGIN;
    job->hooks.cache = (way_cache_t *)&s_gets;
    job->hooks.jar = (way_jar_t *)&s_puts;
    way_origin_of("https://page.test/", 0, &job->hooks.metadata.origin);
    job->cors = true;
    job->credentials = credentials;
    return job;
}

// A crossorigin script's network fetch is the fetch job's, a CORS request:
// what it says, whose agent names its own host's origin, and what is made
// of each answer.
static void cors_cases(void)
{
    static const way_identity_t names = {.element_origin = true};
    s_body = "throw 1;";
    s_kept = true;
    s_companion = "a blob";
    int gets = s_gets;
    yonder_script_job_t *job = cors_job("https://x.test/app.js", WAY_CREDENTIALS_INCLUDE);
    job->hooks.identity = &names;
    job->prohibits_mixed = true;
    void *out = NULL;
    expect("cors: the script came", yonder_script_run(job, never, NULL, &out) == 1);
    yonder_script_t *got = out;
    expect("cors: by one CORS request of a script's, to its address", s_cors_runs == 1 &&
           strcmp(s_cors_url, "https://x.test/app.js") == 0 && s_cors.request.mode == WAY_MODE_CORS &&
           s_cors.script && s_cors.classic && !s_cors.module && strcmp(s_cors.request.method, "GET") == 0 &&
           s_cors.request.redirect == WAY_REDIRECT_FOLLOW && strcmp(s_cors.default_accept, "*/*") == 0 &&
           s_cors.max_body == SCRIPT_SOURCE_MAX);
    expect("cors: which says what the job was told", s_cors.request.credentials == WAY_CREDENTIALS_INCLUDE &&
           s_cors.request.policy == WAY_POLICY_ORIGIN && s_cors.request.prohibits_mixed &&
           strcmp(s_cors.referrer, "https://page.test/p") == 0 &&
           way_origin_same(&s_cors.request.origin, &job->hooks.metadata.origin) && s_cors.jar == job->hooks.jar &&
           s_cors.cache == job->hooks.cache && strcmp(s_cors.agent, "an agent") == 0 && s_cors.identity == &names);
    expect("cors: and names its origin to its own host, its agent doing so", s_cors.request.names_origin);
    char tag[WAY_COMPANION_TAG_MAX];
    yonder_script_bytecode_tag(s_body, strlen(s_body), tag, sizeof(tag));
    expect("cors: its text, and not muted, another site's though it is",
           got != NULL && got->ok && strcmp(got->source, s_body) == 0 && !got->muted &&
               strcmp(got->url, "https://x.test/app.js") == 0);
    expect("cors: the cookies it left out are the job's to report", job->hooks.cookies_short.left == 3);
    job->cors = false;
    expect("cors: the same answer to a plain request is muted", yonder_script_muted(job, "https://x.test/app.js") &&
           !yonder_script_muted(job, "https://page.test/app.js"));
    job->cors = true;
    expect("cors: and to a CORS one is not", !yonder_script_muted(job, "https://x.test/app.js"));
    expect("cors: its compiled form is read beside its entry, under its text's tag",
           s_gets == gets + 1 && got != NULL && got->bytecode != NULL && got->bytecode->length == 6 &&
               strcmp(got->bytecode->tag, tag) == 0 && strcmp(s_got_tag, tag) == 0 && s_got_credentials &&
               strcmp(s_got_partition, "https page.test") == 0 && strcmp(s_got_url, "https://x.test/app.js") == 0);
    yonder_script_release(job, got);

    // An agent with nothing to add, an answer the cache does not hold,
    // that came through a redirect, and that names a charset.
    s_kept = false;
    s_cors_headers = "Content-Type: text/plain\r\ncontent-type: text/javascript;charset=windows-1252\r\n";
    s_cors_final = "https://y.test/moved.js";
    s_body = "v='\xe9';";
    job = cors_job("https://x.test/app.js", WAY_CREDENTIALS_SAME_ORIGIN);
    snprintf(job->fallback, sizeof(job->fallback), "utf-8");
    out = NULL;
    yonder_script_run(job, never, NULL, &out);
    got = out;
    expect("cors: no origin past the standard's, and the job's credentials",
           !s_cors.request.names_origin && s_cors.request.credentials == WAY_CREDENTIALS_SAME_ORIGIN);
    expect("cors: read by its answer's charset, from where it ended",
           got != NULL && got->ok && strcmp(got->source, "v='\xc3\xa9';") == 0 &&
               strcmp(got->url, "https://y.test/moved.js") == 0 && got->bytecode == NULL && s_gets == gets + 1);
    yonder_script_release(job, got);

    // No text at all is a script.
    s_cors_headers = "";
    s_body = "";
    job = cors_job("https://x.test/app.js", WAY_CREDENTIALS_SAME_ORIGIN);
    out = NULL;
    yonder_script_run(job, never, NULL, &out);
    got = out;
    expect("cors: an answer with no body is an empty script", got != NULL && got->ok && got->length == 0);
    yonder_script_release(job, got);

    // Refused, or not a success: no script.
    s_body = "nobody runs this";
    static const int32_t kStatus[] = {404, 500, 304, 199, 300, 299};
    for (size_t i = 0; i <= sizeof(kStatus) / sizeof(kStatus[0]); i++) {
        s_cors_refused = i == sizeof(kStatus) / sizeof(kStatus[0]);
        s_status = s_cors_refused ? 200 : kStatus[i];
        bool want = s_status == 299;
        job = cors_job("https://x.test/app.js", WAY_CREDENTIALS_SAME_ORIGIN);
        out = NULL;
        int64_t verdict = yonder_script_run(job, never, NULL, &out);
        got = out;
        expect("cors: a refusal or a failure's status is no script",
               got != NULL && got->ok == want && verdict == (want ? 1 : 0) && (want || got->source == NULL));
        expect("cors: and a refusal says why, for the record",
               got != NULL && strcmp(got->why, s_cors_refused ? "CORS: not this page's" : "") == 0);
        yonder_script_release(job, got);
    }
    s_status = 200;
    s_cors_refused = false;

    // A blob: or data: one is its own body, and a plain one no CORS request.
    int runs = s_cors_runs;
    job = cors_job("data:text/javascript,1", WAY_CREDENTIALS_SAME_ORIGIN);
    out = NULL;
    expect("cors: a data: script's body is its own", yonder_script_run(job, never, NULL, &out) == 1);
    yonder_script_release(job, out);
    release(run("https://x.test/app.js"));
    expect("cors: neither it nor a plain script asks so", s_cors_runs == runs);
}

int main(void)
{
    // The tag names the text: the same text one tag, another text or
    // another length another.
    char a[WAY_COMPANION_TAG_MAX], b[WAY_COMPANION_TAG_MAX], c[WAY_COMPANION_TAG_MAX];
    yonder_script_bytecode_tag("var a = 1;", 10, a, sizeof(a));
    yonder_script_bytecode_tag("var a = 1;", 10, b, sizeof(b));
    yonder_script_bytecode_tag("var a = 2;", 10, c, sizeof(c));
    expect("tag: the same text has one tag", strcmp(a, b) == 0);
    expect("tag: another text another", strcmp(a, c) != 0);
    yonder_script_bytecode_tag("var a = 1;", 9, c, sizeof(c));
    expect("tag: another length another", strcmp(a, c) != 0 && strncmp(a, "classic ", 8) == 0);

    // A body the cache holds: its companion looked for under the address
    // asked for, for the page's partition and credentialed (the job has a
    // jar), as way_fetch_whole kept it, and the decoded text's tag; and found.
    s_body = "document.title = 'x';";
    s_kept = true;
    s_companion = "a blob";
    yonder_script_t *got = run("http://x.test/app.js");
    char tag[WAY_COMPANION_TAG_MAX];
    yonder_script_bytecode_tag(s_body, strlen(s_body), tag, sizeof(tag));
    expect("kept: the script came", got != NULL && got->ok && strcmp(got->source, s_body) == 0);
    expect("kept: its companion was looked for beside the fetch's entry, under the text's tag",
           s_gets == 1 && strcmp(s_got_partition, "https page.test") == 0 && s_got_credentials &&
               strcmp(s_got_url, "http://x.test/app.js") == 0 && strcmp(s_got_tag, tag) == 0);
    expect("kept: and carried, with where a compile's is kept",
           got != NULL && got->bytecode != NULL && got->bytecode->length == 6 &&
               memcmp(got->bytecode->blob, "a blob", 6) == 0 &&
               strcmp(got->bytecode->partition, "https page.test") == 0 &&
               strcmp(got->bytecode->url, "http://x.test/app.js") == 0 && strcmp(got->bytecode->tag, tag) == 0);
    release(got);

    // None beside it: the record is made all the same, for the compile's.
    s_companion = NULL;
    got = run("http://x.test/app.js");
    expect("kept, none beside it: a record with no blob",
           got != NULL && got->bytecode != NULL && got->bytecode->blob == NULL && s_gets == 2);
    release(got);

    // A body the cache does not hold: nothing looked for, nothing carried.
    s_kept = false;
    s_companion = "a blob";
    got = run("http://x.test/app.js");
    expect("not kept: no companion is looked for, and no record is made",
           got != NULL && got->ok && got->bytecode == NULL && s_gets == 2);
    release(got);

    // A kept body for a job with no jar: its companion looked for under
    // the anonymous key, where way_fetch_whole kept the body.
    s_kept = true;
    s_no_jar = true;
    int asked = s_gets;
    got = run("http://x.test/app.js");
    expect("kept, no jar: its companion was looked for under the anonymous key",
           s_gets == asked + 1 && !s_got_credentials && got != NULL && got->bytecode != NULL &&
               !got->bytecode->credentials);
    release(got);
    s_no_jar = false;
    s_kept = false;

    // A response's policies (a worker's script has them) go with the script,
    // and its release lets them go, whether the body was usable or not.
    s_policies = way_csp_hear(NULL, "content-security-policy", 23, "require-trusted-types-for 'script'", 34);
    got = run("http://x.test/w.js");
    expect("policies: carried with the script", got != NULL && got->ok && got->policies == s_policies &&
                                                    way_csp_requires(got->policies));
    release(got);
    s_status = 404;
    got = run("http://x.test/w.js");
    expect("policies: a script refused by its status leaks none", got != NULL && !got->ok);
    release(got);
    s_status = 200;
    way_csp_release(s_policies);
    s_policies = NULL;

    cors_cases();

    // The write job writes what it holds, and its release frees it.
    yonder_bytecode_job_t *job = os64_calloc(1, sizeof(*job));
    job->kind = YONDER_JOB_BYTECODE;
    job->blob = os64_malloc(4);
    job->length = 4;
    void *none = NULL;
    expect("write: the job keeps its blob", yonder_bytecode_keep_run(job, never, NULL, &none) == 1 && s_puts == 1);
    yonder_bytecode_keep_release(job, NULL);

    // A blob: script is its entry's bytes, labelled by the Blob type's
    // charset as a response is by its Content-Type, and released with the
    // job; with no charset, the fallback.
    static const uint8_t latin1[] = {'v', '=', '\'', 0xe9, '\'', ';'};
    yonder_script_job_t *bj = os64_calloc(1, sizeof(*bj));
    bj->kind = YONDER_JOB_SCRIPT;
    snprintf(bj->url, sizeof(bj->url), "blob:https://page.test/1");
    snprintf(bj->fallback, sizeof(bj->fallback), "utf-8");     // which the charset outranks
    bj->blob = host_blob_new(latin1, sizeof(latin1), "text/javascript;charset=windows-1252");
    void *bout = NULL;
    expect("blob: the script is its entry's", yonder_script_run(bj, never, NULL, &bout) == 1);
    got = bout;
    expect("blob: decoded by the Blob type's charset",
           got != NULL && got->ok && strcmp(got->source, "v='\xc3\xa9';") == 0 && got->bytecode == NULL);
    yonder_script_release(bj, got);
    bj = os64_calloc(1, sizeof(*bj));
    bj->kind = YONDER_JOB_SCRIPT;
    snprintf(bj->url, sizeof(bj->url), "blob:https://page.test/2");
    snprintf(bj->fallback, sizeof(bj->fallback), "utf-8");
    bj->blob = host_blob_new("v='\xc3\xa9';", 7, "text/javascript");
    bout = NULL;
    yonder_script_run(bj, never, NULL, &bout);
    got = bout;
    expect("blob: with no charset, the fallback", got != NULL && got->ok && strcmp(got->source, "v='\xc3\xa9';") == 0);
    yonder_script_release(bj, got);

    // A data: script (a worker's may be one) is its own body: percent- or
    // base64-decoded, labelled by its type's charset, else the fallback
    // (a worker's: UTF-8); never fetched, never kept. One with no type is
    // text/plain;charset=US-ASCII, which is windows-1252, as Chrome reads
    // it (the kit's workers/capture4).
    static const struct { const char *url, *source; } kData[] = {
        {"data:text/javascript,postMessage(1)%3B", "postMessage(1);"},
        {"data:text/javascript;base64,cG9zdE1lc3NhZ2UoMSk7", "postMessage(1);"},
        {"data:text/javascript;charset=windows-1252,v='%E9';", "v='\xc3\xa9';"},
        {"data:text/javascript,v='%E9';", "v='\xef\xbf\xbd';"},
        {"data:,v='%C3%A9';", "v='\xc3\x83\xc2\xa9';"},
    };
    int gets = s_gets;
    s_body = "the network's";
    for (size_t i = 0; i < sizeof(kData) / sizeof(kData[0]); i++) {
        yonder_script_job_t *dj = os64_calloc(1, sizeof(*dj));
        dj->kind = YONDER_JOB_SCRIPT;
        snprintf(dj->url, sizeof(dj->url), "%s", kData[i].url);
        snprintf(dj->fallback, sizeof(dj->fallback), "utf-8");
        void *dout = NULL;
        bool ran = yonder_script_run(dj, never, NULL, &dout) == 1;
        got = dout;
        char name[96];
        snprintf(name, sizeof(name), "data: %s", kData[i].url);
        expect(name, ran && got != NULL && got->ok && strcmp(got->source, kData[i].source) == 0 &&
                         got->bytecode == NULL);
        yonder_script_release(dj, got);
    }
    yonder_script_job_t *dj = os64_calloc(1, sizeof(*dj));
    dj->kind = YONDER_JOB_SCRIPT;
    snprintf(dj->url, sizeof(dj->url), "data:text/javascript;base64,%%%%%%");
    void *dout = NULL;
    expect("data: base64 that is not fails", yonder_script_run(dj, never, NULL, &dout) == 0);
    yonder_script_release(dj, dout);
    expect("data: no cache was asked", s_gets == gets);

    // A file: script, a page's, one that says `crossorigin` and one a worker
    // imports, is read for a document that may read files and opened for no
    // other: a page that may not is told the same of a file that is there
    // and of one that is not, and nobody is asked for either.
    static const char *const kScripts[] = {"a script", "a crossorigin script", "an imported script"};
    for (size_t i = 0; i < 3 * FILE_ASKERS; i++) {
        const file_asker_t *asker = &kFileAskers[i / 3];
        for (int there = 0; there < 2; there++) {
            yonder_script_job_t *fj = os64_calloc(1, sizeof(*fj));
            fj->kind = YONDER_JOB_SCRIPT;
            fj->cors = i % 3 == 1;
            fj->import = i % 3 == 2;
            int asked = s_cors_runs;
            snprintf(fj->url, sizeof(fj->url), there ? "file:///pages/app.js" : "file:///pages/none.js");
            way_origin_of(asker->url, 1, &fj->hooks.metadata.origin);
            int before = s_opened;
            void *fout = NULL;
            bool ran = yonder_script_run(fj, never, NULL, &fout) == 1;
            got = fout;
            char name[160];
            snprintf(name, sizeof(name), "file: %s %s, asked for by %s", kScripts[i % 3],
                     there ? "that is there" : "that is not", asker->who);
            bool came = asker->may && there;
            expect(name, ran == came && got != NULL && got->ok == came &&
                             (came ? strcmp(got->source, kFileScript) == 0 : got->source == NULL) &&
                             s_opened == before + (asker->may ? 1 : 0) && s_cors_runs == asked);
            yonder_script_release(fj, got);
        }
    }

    expect("everything let go", live == 0);
    printf("yonder script job: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
