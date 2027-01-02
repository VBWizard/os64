/* A REFUSED THREAD START IN YONDER'S MEDIA HOST (apps/yonder/media.c),
 * on the host: the session's own code, with the threads, the player, the
 * fetch and libos64 beneath it stubbed, so a start can be refused at will.
 *
 * A refused start makes no thread (the kernel reserves a thread's handle
 * before it makes the thread), so each one is undone at once and the
 * session is freed by the reap that follows its close, never held until
 * yonder's end:
 *   1. the player's own threads refused (os64_media_player_create fails):
 *      the open answers NULL and the next reap frees the session;
 *   2. the loader refused (a network source's prepare): the session fails
 *      at once with a network error, its loader slot is given back, and the
 *      reap after its close frees it;
 *   3. the plane's helper refused: the ask answers false, and the reap
 *      after the close frees the session; and, for contrast, a helper that
 *      started and has not said it is done keeps its session until it does.
 *
 * And a session's fetch asks as the origin its request gave it, carries the
 * request's mixed-content prohibition, and names a Referer only when the
 * request gave it an address to name: a document whose sandbox refuses it
 * an origin asks as an opaque one, whatever its address, with the
 * prohibition the request carries, and names none.
 *
 * And the picture a session lends a canvas: whether the page may read it
 * back, by what answered its fetches, and the converter kept between asks.
 *
 * The live renderer is also stepped directly to check disconnect, drain and
 * reconnect with a bounded PCM queue.
 *
 *   tools/test_yonder_media_threads_host.sh */

#include <os64/media_param.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../userland/apps/yonder/media.c"
#include "../userland/apps/yonder/live_audio.c"

static int checks, failures;
static void check(bool ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

/* ── libos64, beneath ─────────────────────────────────────────────────── */

void *os64_malloc(size_t n) { return malloc(n); }
void *os64_calloc(size_t n, size_t size) { return calloc(n, size); }
void *os64_realloc(void *p, size_t n) { return realloc(p, n); }
void os64_free(void *p) { free(p); }
void *os64_memset(void *d, int c, size_t n) { return memset(d, c, n); }
void *os64_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
void *os64_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }
int os64_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
size_t os64_strlen(const char *s) { return strlen(s); }
bool os64_streq(const char *a, const char *b) { return strcmp(a, b) == 0; }
size_t os64_strcopy(char *d, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (cap > 0) {
        size_t k = n < cap - 1 ? n : cap - 1;
        memcpy(d, s, k);
        d[k] = '\0';
    }
    return n;
}
int os64_snprintf(char *out, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}
int32_t os64_vsnprintf(char *out, size_t cap, const char *fmt, va_list args) { return vsnprintf(out, cap, fmt, args); }
static int64_t tick_us = 1000;
int64_t os64_micros(void) { static int64_t now = 1000; return now += tick_us; }
int64_t os64_sleep(uint64_t ms) { (void)ms; return 0; }
void os64_yield(void) {}
int64_t os64_open(const char *path, const char *mode) { (void)path; (void)mode; return -1; }
int64_t os64_close(int32_t handle) { (void)handle; return 0; }
int64_t os64_bell_make(os64_bell_t *bell) { bell->handle = 7; return 0; }
void os64_bell_close(os64_bell_t *bell) { bell->handle = -1; }
int64_t os64_bell_ring(os64_bell_t *bell) { (void)bell; return 0; }
int64_t os64_bell_wait(os64_bell_t *bell, uint64_t ms) { (void)bell; (void)ms; return 0; }

/* The thread start: refused, or "started" (the function is kept, not run,
 * so the test says when it has run). */
static bool s_refuse_threads;
static int s_started;
static int64_t (*s_kept_fn)(void *);
static void *s_kept_arg;
int64_t os64_thread_named(int64_t (*fn)(void *), void *arg, const char *name)
{
    (void)name;
    if (s_refuse_threads)
        return -1;
    s_started++;
    s_kept_fn = fn;
    s_kept_arg = arg;
    return 100 + s_started;
}

/* ── the player and the output ────────────────────────────────────────── */

yonder_net_tap_t *yonder_net_tap_like(const yonder_net_tap_t *tap) { (void)tap; return NULL; }
void yonder_net_tap_done(yonder_net_tap_t *tap) { (void)tap; }

static bool s_refuse_player;
static os64_media_player_config_t s_cfg;
static int s_players;
static int s_dummy_output, s_dummy_player;
int os64_media_output_add(os64_media_output_t *o, os64_media_output_voice_t *v) { (void)o; (void)v; return 0; }
void os64_media_output_ring(os64_media_output_t *o) { (void)o; }
int64_t os64_thread_join(int32_t handle, int64_t *retval) { (void)handle; (void)retval; return 0; }
int os64_media_output_create(os64_media_output_t **out) { *out = (os64_media_output_t *)&s_dummy_output; return 0; }
int os64_media_output_destroy(os64_media_output_t *o) { (void)o; return 0; }
int os64_media_player_create(const os64_media_player_config_t *cfg, os64_media_player_t **out)
{
    if (s_refuse_player)
        return OS64_MEDIA_NO_MEMORY;
    s_cfg = *cfg;
    s_players++;
    *out = (os64_media_player_t *)&s_dummy_player;
    return 0;
}
/* No case opens a fed session (a MediaSource's): its fed media is refused,
   and a close of one never comes. */
int os64_media_fed_create(os64_media_fed_t **out) { *out = NULL; return OS64_MEDIA_NO_MEMORY; }
void os64_media_fed_close(os64_media_fed_t *fed) { (void)fed; }
void os64_media_fed_quota(os64_media_fed_t *fed, uint64_t picture_bytes, uint64_t sound_bytes)
{ (void)fed; (void)picture_bytes; (void)sound_bytes; }
void os64_media_fed_counts(os64_media_fed_t *fed, os64_media_fed_counts_t *out) { (void)fed; memset(out, 0, sizeof(*out)); }
bool os64_media_fed_buffer_counts(os64_media_fed_t *fed, uint32_t index, os64_media_fed_buffer_counts_t *out)
{ (void)fed; (void)index; memset(out, 0, sizeof(*out)); return false; }
size_t yonder_census_size(uint64_t bytes, char *out, size_t cap)
{ return (size_t)snprintf(out, cap, "%lu", (unsigned long)bytes); }
/* A close the player carries out at once: it will never read again. */
void os64_media_player_close(os64_media_player_t *p)
{
    (void)p;
    s_players--;
    if (s_cfg.finished != NULL)
        s_cfg.finished(s_cfg.ctx);
}
void os64_media_player_facts(os64_media_player_t *p, os64_media_player_facts_t *out) { (void)p; memset(out, 0, sizeof(*out)); }
bool os64_media_player_frame(os64_media_player_t *p, int64_t blank, int64_t period, os64_media_player_frame_t *out)
{ (void)p; (void)blank; (void)period; memset(out, 0, sizeof(*out)); return false; }
void os64_media_player_gain(os64_media_player_t *p, double gain) { (void)p; (void)gain; }
void os64_media_player_loaded(os64_media_player_t *p, bool loaded) { (void)p; (void)loaded; }
void os64_media_player_loop(os64_media_player_t *p, bool loop) { (void)p; (void)loop; }
void os64_media_player_mute(os64_media_player_t *p, bool muted) { (void)p; (void)muted; }
void os64_media_player_pause(os64_media_player_t *p) { (void)p; }
void os64_media_player_play(os64_media_player_t *p) { (void)p; }
int os64_media_player_plane(os64_media_player_t *p, int64_t win) { (void)p; (void)win; return 0; }
int64_t os64_media_player_plane_gap_take(os64_media_player_t *p) { (void)p; return 0; }
void os64_media_player_plane_want(os64_media_player_t *p, bool want) { (void)p; (void)want; }
uint32_t os64_media_player_seek(os64_media_player_t *p, int64_t frame) { (void)p; (void)frame; return 0; }
/* What the player answers of the picture it shows, and how many of its
 * views and scalers are out. */
static int s_shown_answer = OS64_MEDIA_NO_PICTURE, s_still_answer = OS64_MEDIA_NO_PICTURE;
static int s_views, s_scalers;
static int s_dummy_scaler;
static uint32_t *s_still_pixels;
int os64_media_player_shown(os64_media_player_t *p, os64_media_player_view_t *out)
{
    (void)p;
    memset(out, 0, sizeof(*out));
    if (s_shown_answer == 0)
        s_views++;
    return s_shown_answer;
}
void os64_media_player_shown_done(os64_media_player_t *p, os64_media_player_view_t *view) { (void)p; (void)view; s_views--; }
int os64_media_player_still(os64_media_player_t *p, os64_media_still_t *s)
{
    (void)p;
    s_still_pixels = s->pixels;
    if (s_still_answer == OS64_MEDIA_NO_PICTURE)
        return s_still_answer;
    if (s->scaler == NULL) {
        s_scalers++;
        s->scaler = (os64_media_scaler_t *)&s_dummy_scaler;
    }
    s->number = s_still_answer == 0 ? s->number + s->width : 0;
    return s_still_answer;
}
void os64_media_scaler_destroy(os64_media_scaler_t *s) { (void)s; s_scalers--; }
void os64_media_player_size(os64_media_player_t *p, uint32_t w, uint32_t h) { (void)p; (void)w; (void)h; }
void os64_media_file_source(int32_t file, os64_media_source_t *out) { (void)file; memset(out, 0, sizeof(*out)); }
const char *os64_media_strerror(int code) { (void)code; return "stub"; }
size_t os64_media_type_list(char *out, size_t cap) { if (cap > 0) out[0] = '\0'; return 0; }
int os64_media_type_supported(const char *type) { (void)type; return 0; }

/* ── the fetch, the blob and the address ──────────────────────────────── */

/* A new pipe has two holders, the job and the session's reader
 * (fetch_pipe.h): `s_pipes` counts the holds not yet let go. */
static int s_pipes, s_jobs_released;
/* What the last job let go asked as, whether mixed content was prohibited
 * to it, and the address its Referer is made from ("" for none), with the
 * policy it is made under. */
static way_origin_t s_released_origin;
static bool s_released_prohibits;
static way_policy_t s_released_policy;
static char s_referrer_asked[128];
/* Its own lines, and what it says of itself (fetch_job.h). */
static char s_released_lines[64];
static bool s_released_video, s_released_whole;
static int s_dummy_pipe;
yonder_fetch_pipe_t *yonder_fetch_pipe_new(void (*ring)(void *), void *ctx)
{ (void)ring; (void)ctx; s_pipes += 2; return (yonder_fetch_pipe_t *)&s_dummy_pipe; }
void yonder_fetch_pipe_release(yonder_fetch_pipe_t *p) { (void)p; s_pipes--; }
void yonder_fetch_release(void *raw, void *product)
{
    yonder_fetch_job_t *job = raw;
    (void)product;
    if (job == NULL)
        return;
    s_jobs_released++;
    s_released_origin = job->request.origin;
    s_released_prohibits = job->request.prohibits_mixed;
    s_released_policy = job->request.policy;
    snprintf(s_referrer_asked, sizeof(s_referrer_asked), "%.127s", job->referrer);
    snprintf(s_released_lines, sizeof(s_released_lines), "%s", job->headers != NULL ? job->headers : "");
    s_released_video = job->video;
    s_released_whole = job->range_whole;
    if (job->pipe != NULL)
        yonder_fetch_pipe_release(job->pipe);
    free(job->url);
    free(job->headers);
    free(job);
}
/* What the pipe says it holds: nothing, except in part_end_case. */
static yonder_fetch_pipe_state_t s_pipe_state;
void yonder_fetch_pipe_look(yonder_fetch_pipe_t *pipe, yonder_fetch_pipe_state_t *out) { (void)pipe; *out = s_pipe_state; }
const yonder_fetched_t *yonder_fetch_pipe_headed(yonder_fetch_pipe_t *pipe) { (void)pipe; return NULL; }
void yonder_fetch_pipe_ask(yonder_fetch_pipe_t *pipe) { (void)pipe; }
const uint8_t *yonder_fetch_pipe_borrow(yonder_fetch_pipe_t *pipe, size_t max, size_t *length)
{ (void)pipe; (void)max; *length = 0; return NULL; }
void yonder_fetch_pipe_give_back(yonder_fetch_pipe_t *pipe, size_t length) { (void)pipe; (void)length; }
int64_t yonder_fetch_media_run(void *job, bool (*cancelled)(void *), void *ctx, void **out)
{ (void)job; (void)cancelled; (void)ctx; *out = NULL; return 0; }
os64_dom_blob_t *os64_dom_blob_hold(os64_dom_blob_t *blob) { return blob; }
void os64_dom_blob_release(os64_dom_blob_t *blob) { (void)blob; }

/* ── the cases ────────────────────────────────────────────────────────── */

static int session_count(void)
{
    int n = 0;
    for (yonder_media_t *m = s_audio.sessions; m != NULL; m = m->next)
        n++;
    return n;
}

static yonder_media_request_t request(const char *url, bool picture)
{
    yonder_media_request_t r;
    memset(&r, 0, sizeof(r));
    r.url = url;
    r.origin = (way_origin_t){.scheme = "http", .host = "page.test", .port = 80};
    r.referrer = "http://page.test/";
    r.page = 1;
    r.picture = picture;
    return r;
}

static void refused_player(void)
{
    yonder_media_request_t r = request("http://media.test/a.mp4", true);
    s_refuse_player = true;
    yonder_media_t *m = yonder_media_open(&r);
    s_refuse_player = false;
    check(m == NULL && session_count() == 1, "player refused: the open answers NULL, the session left for the reap");
    yonder_media_reap();
    check(session_count() == 0, "player refused: the next reap frees the session");
}

static void refused_loader(void)
{
    yonder_media_request_t r = request("http://media.test/a.mp4", true);
    yonder_media_t *m = yonder_media_open(&r);
    check(m != NULL && s_players == 1, "loader refused: the session opens with its player");
    if (m == NULL)
        return;
    s_refuse_threads = true;
    os64_media_source_t source;
    bool go = s_cfg.prepare(s_cfg.ctx, &source);
    s_refuse_threads = false;
    check(!go && m->facts.error == OS64_DOM_MEDIA_ERR_NETWORK, "loader refused: the prepare fails, a network error");
    check(!m->loader_started && m->job == NULL && s_audio.loaders == 0,
          "loader refused: nothing waits for it, and its slot is given back");
    check(s_jobs_released == 1 && s_pipes == 1, "loader refused: the job and its hold on the pipe are let go at once");
    yonder_media_close(m);
    yonder_media_reap();
    check(session_count() == 0, "loader refused: the reap after the close frees the session");
    check(s_pipes == 0, "loader refused: and the session's hold on the pipe with it");
}

static void refused_helper(void)
{
    yonder_media_request_t r = request("file:///tests/pages/a.mp4", true);
    yonder_media_t *m = yonder_media_open(&r);
    check(m != NULL, "helper refused: the session opens");
    if (m == NULL)
        return;
    s_refuse_threads = true;
    bool asked = yonder_media_plane_ask(m, 5);
    s_refuse_threads = false;
    check(!asked && m->plane_helper_done, "helper refused: the ask answers false, and is over");
    yonder_media_close(m);
    yonder_media_reap();
    check(session_count() == 0, "helper refused: the reap after the close frees the session");

    // For contrast: a helper that started keeps its session until it says
    // it is done.
    m = yonder_media_open(&r);
    check(m != NULL, "helper started: the session opens");
    if (m == NULL)
        return;
    int before = s_started;
    check(yonder_media_plane_ask(m, 5) && s_started == before + 1 && s_kept_fn == plane_helper,
          "helper started: the ask starts it");
    yonder_media_close(m);
    yonder_media_reap();
    check(session_count() == 1, "helper started: the reap keeps the session while the helper may touch it");
    s_kept_fn(s_kept_arg);      // the helper runs, and says it is done
    yonder_media_reap();
    check(session_count() == 0, "helper started: once it is done, the reap frees the session");
}

// The loader's job asks as the request said: its tuple and its Referer's
// address for an ordinary page; an opaque origin and no Referer for one
// whose sandbox refuses it an origin (a response's `Content-Security-Policy:
// sandbox`), though its address is the same, and with the mixed-content
// prohibition the request carries (yonder's media_prohibits_mixed). The loader is refused, so the
// job is let go at once, and what it carried is read there.
static void request_origin_case(bool sandboxed)
{
    const char *which = sandboxed ? "sandboxed" : "ordinary";
    char what[160];
    yonder_media_request_t r = request("http://page.test/a.mp3", false);
    if (sandboxed) {
        r.origin = (way_origin_t){.opaque = true, .id = 7};
        r.prohibits_mixed = true;
        r.referrer = NULL;
    }
    r.policy = WAY_POLICY_ORIGIN;
    s_referrer_asked[0] = '\0';
    memset(&s_released_origin, 0, sizeof(s_released_origin));
    s_released_prohibits = !sandboxed;
    yonder_media_t *m = yonder_media_open(&r);
    snprintf(what, sizeof(what), "origin (%s): the session opens", which);
    check(m != NULL, what);
    if (m == NULL)
        return;
    s_refuse_threads = true;
    os64_media_source_t source;
    (void)s_cfg.prepare(s_cfg.ctx, &source);
    s_refuse_threads = false;
    if (sandboxed) {
        snprintf(what, sizeof(what), "origin (%s): its fetch asks as the opaque origin it was given, prohibited mixed "
                 "content", which);
        check(s_released_origin.opaque && s_released_origin.id == 7 && s_released_prohibits, what);
        snprintf(what, sizeof(what), "origin (%s): and names no Referer", which);
        check(s_referrer_asked[0] == '\0', what);
    } else {
        snprintf(what, sizeof(what), "origin (%s): its fetch asks as the page's tuple", which);
        check(!s_released_origin.opaque && strcmp(s_released_origin.host, "page.test") == 0 && !s_released_prohibits,
              what);
        snprintf(what, sizeof(what), "origin (%s): and its Referer is made from the page's address", which);
        check(strcmp(s_referrer_asked, "http://page.test/") == 0, what);
        snprintf(what, sizeof(what), "origin (%s): under the document's own policy", which);
        check(s_released_policy == WAY_POLICY_ORIGIN, what);
    }
    yonder_media_close(m);
    yonder_media_reap();
    snprintf(what, sizeof(what), "origin (%s): the reap after the close frees the session", which);
    check(session_count() == 0, what);
}

// The Range line of a media element's request, and the destination: a
// network address is asked for `bytes=0-` first and `bytes=N-` for a seek,
// and only the first may use the cache; a data: address has no line, for
// nobody hears it. The loader is refused, so the job is let go at once.
static void request_range_case(void)
{
    static const struct { const char *url; bool video; uint64_t from; const char *lines; bool whole; } rows[] = {
        {"http://media.test/a.mp3", false, 0, "Range: bytes=0-\r\n", true},
        {"https://media.test/a.mp4", true, 0, "Range: bytes=0-\r\n", true},
        {"HTTPS://media.test/a.mp4", true, 0, "Range: bytes=0-\r\n", true},
        {"https://media.test/a.mp4", true, 6127616, "Range: bytes=6127616-\r\n", false},
        {"data:audio/wav;base64,AAAA", false, 0, "", false},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        char what[160];
        yonder_media_request_t r = request(rows[i].url, rows[i].video);
        yonder_media_t *m = yonder_media_open(&r);
        snprintf(what, sizeof(what), "range %zu: the session opens", i);
        check(m != NULL, what);
        if (m == NULL)
            continue;
        snprintf(s_released_lines, sizeof(s_released_lines), "unset");
        s_released_video = !rows[i].video;
        s_released_whole = !rows[i].whole;
        s_refuse_threads = true;
        check(!loader_start(m, rows[i].from), "range: the refused loader says so");
        s_refuse_threads = false;
        snprintf(what, sizeof(what), "range %zu: its lines (%s)", i, s_released_lines);
        check(strcmp(s_released_lines, rows[i].lines) == 0, what);
        snprintf(what, sizeof(what), "range %zu: whether the cache may answer it", i);
        check(s_released_whole == rows[i].whole, what);
        snprintf(what, sizeof(what), "range %zu: whose destination it is", i);
        check(s_released_video == rows[i].video, what);
        yonder_media_close(m);
        yonder_media_reap();
        check(session_count() == 0, "range: the reap after the close frees the session");
    }
}

// The heads a server may answer `bytes=0-` with, and what the session knows
// after each; then a later part of the resource, which must be the same.
static bool head_says(yonder_media_t *m, uint64_t asked, int32_t status, const char *headers)
{
    yonder_fetched_t head = {.ok = true, .status = status, .headers = (char *)headers,
                             .headers_len = strlen(headers)};
    m->asked_from = asked;
    return head_taken(m, &head);
}

static void first_head_case(void)
{
    static const struct { const char *name; int32_t status; const char *headers; bool taken, ranges; int64_t size; } rows[] = {
        {"200", 200, "content-length: 1000\r\n", true, false, 1000},
        {"200 with Accept-Ranges", 200, "content-length: 1000\r\naccept-ranges: bytes\r\n", true, true, 1000},
        {"206 for all of it", 206, "content-length: 1000\r\ncontent-range: bytes 0-999/1000\r\n", true, true, 1000},
        {"206 of a length not said", 206, "content-range: bytes 0-999/*\r\n", true, true, -1},
        {"206 for a part", 206, "content-length: 100\r\ncontent-range: bytes 0-99/1000\r\n", true, true, 1000},
        {"206 for other bytes", 206, "content-range: bytes 5-999/1000\r\n", false, false, -1},
        {"206 that names none", 206, "content-length: 1000\r\n", false, false, -1},
        {"416", 416, "content-range: bytes */1000\r\n", false, false, -1},
        {"404", 404, "", false, false, -1},
    };
    char what[160];
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        yonder_media_t m = {.size = -1};
        bool taken = head_says(&m, 0, rows[i].status, rows[i].headers);
        snprintf(what, sizeof(what), "first head, %s: %s", rows[i].name, rows[i].taken ? "taken" : "fails the load");
        check(taken == rows[i].taken, what);
        snprintf(what, sizeof(what), "first head, %s: its ranges and its length", rows[i].name);
        check(m.ranges == rows[i].ranges && m.size == rows[i].size, what);
    }
    // A 206 that is the first answer names the resource the parts after it
    // must be of, by version and by length.
    static const char first[] = "content-range: bytes 0-99/1000\r\netag: \"one\"\r\n";
    yonder_media_t m = {.size = -1};
    check(head_says(&m, 0, 206, first) && head_says(&m, 100, 206, "content-range: bytes 100-999/1000\r\netag: \"one\"\r\n"),
          "later head: the same version is taken");
    check(!head_says(&m, 100, 206, "content-range: bytes 100-999/1000\r\netag: \"two\"\r\n"),
          "later head: another version fails the load");
    check(!head_says(&m, 100, 206, "content-range: bytes 100-999/2000\r\netag: \"one\"\r\n"),
          "later head: another length fails it too");
    check(!head_says(&m, 0, 206, "content-range: bytes 0-999/1000\r\netag: \"two\"\r\n"),
          "later head: another version from the start again as well");
    check(head_says(&m, 100, 200, "content-length: 1000\r\n") && !m.ranges,
          "later head: a part answered whole is a server with no ranges");
}

// Whether a page may read back a picture of the session's video: a network's
// answer says (an opaque one, without CORS from elsewhere, taints, and goes
// on tainting whatever a later part's answer is), a file is readable only
// from a file's page, and blob: and data: are the page's own. Chrome 159's
// rows: another origin is tainted with or without the server's leave, and
// readable once crossorigin asked and was answered.
static bool picture_reads(yonder_media_t *m)
{
    uint32_t pixels[4];
    os64_dom_media_still_t still = {pixels, 2, 2, 0, false};
    s_still_answer = 0;
    bool had = yonder_media_still(m, &still) == OS64_DOM_MEDIA_STILL_READY;
    s_still_answer = OS64_MEDIA_NO_PICTURE;
    return had && still.origin_clean;
}
static void answered(yonder_media_t *m, way_type_t type)
{
    static char headers[] = "content-length: 1000\r\naccept-ranges: bytes\r\n";
    yonder_fetched_t head = {.ok = true, .status = 200, .headers = headers, .headers_len = sizeof(headers) - 1, .type = type};
    m->asked_from = 0;
    check(head_taken(m, &head), "picture origin: the head is taken");
}
static void picture_origin_case(void)
{
    static const struct { const char *url, *referrer; bool reads; } opened[] = {
        {"http://media.test/a.mp4", "http://page.test/", true},
        {"file:///tests/pages/a.mp4", "http://page.test/", false},
        {"file:///tests/pages/a.mp4", NULL, false},
        {"FILE:///tests/pages/a.mp4", NULL, false},
        {"file:///tests/pages/a.mp4", "file:///tests/pages/video.html", true},
        {"data:video/mp4;base64,AAAA", "http://page.test/", true},
    };
    for (size_t i = 0; i < sizeof(opened) / sizeof(opened[0]); i++) {
        yonder_media_request_t r = request(opened[i].url, true);
        r.referrer = opened[i].referrer;
        yonder_media_t *m = yonder_media_open(&r);
        char what[160];
        snprintf(what, sizeof(what), "picture origin: %s for %s", opened[i].url, opened[i].referrer ? opened[i].referrer : "no address");
        check(m != NULL && picture_reads(m) == opened[i].reads, what);
        if (m != NULL)
            yonder_media_close(m);
        yonder_media_reap();
    }
    yonder_media_request_t r = request("http://media.test/a.mp4", true);
    yonder_media_t *m = yonder_media_open(&r);
    check(m != NULL, "picture origin: a network's video");
    if (m == NULL)
        return;
    answered(m, WAY_TYPE_BASIC);
    check(picture_reads(m), "picture origin: the page's own origin reads");
    answered(m, WAY_TYPE_CORS);
    check(picture_reads(m), "picture origin: another, asked with CORS and allowed, reads");
    answered(m, WAY_TYPE_OPAQUE);
    check(!picture_reads(m), "picture origin: another without CORS does not");
    answered(m, WAY_TYPE_BASIC);
    check(!picture_reads(m), "picture origin: nor after a later part from the page's own");

    // What the player answers, and what the session holds for the next ask.
    uint32_t pixels[4];
    os64_dom_media_still_t look = {NULL, 2, 2, 0, false}, still = {pixels, 2, 2, 7, false};
    check(yonder_media_still(m, &look) == OS64_DOM_MEDIA_STILL_NONE, "still: none shown, none there");
    s_shown_answer = OS64_MEDIA_BUSY;
    check(yonder_media_still(m, &look) == OS64_DOM_MEDIA_STILL_READY, "still: one whose views are all out is there");
    s_shown_answer = 0;
    check(yonder_media_still(m, &look) == OS64_DOM_MEDIA_STILL_READY && s_views == 0, "still: one is there, its view given back");
    s_shown_answer = OS64_MEDIA_NO_PICTURE;
    check(yonder_media_still(m, &still) == OS64_DOM_MEDIA_STILL_NONE && still.number == 7, "still: none to convert, `number` as it was");
    s_still_answer = 0;
    check(yonder_media_still(m, &still) == OS64_DOM_MEDIA_STILL_READY && still.number == 9 && s_still_pixels == pixels &&
          m->still.pixels == NULL, "still: converted into the caller's pixels, which are not kept");
    s_still_answer = OS64_MEDIA_NO_MEMORY;
    check(yonder_media_still(m, &still) == OS64_DOM_MEDIA_STILL_REFUSED && still.number == 0, "still: refused, its pixels none");
    s_still_answer = OS64_MEDIA_NO_PICTURE;
    check(s_scalers == 1, "still: one converter, kept");
    yonder_media_still_rest(m);
    yonder_media_still_rest(m);
    check(s_scalers == 0, "still: let go at rest, once");
    check(!picture_reads(m) && s_scalers == 1, "still: the next ask makes one");
    yonder_media_close(m);
    yonder_media_reap();
    check(session_count() == 0 && s_scalers == 0, "still: which goes with the session");

    r = request("http://media.test/a.mp3", false);
    m = yonder_media_open(&r);
    s_shown_answer = s_still_answer = 0;
    check(m != NULL && yonder_media_still(m, &look) == OS64_DOM_MEDIA_STILL_NONE &&
          yonder_media_still(m, &still) == OS64_DOM_MEDIA_STILL_NONE, "still: a sound's session has none");
    s_shown_answer = s_still_answer = OS64_MEDIA_NO_PICTURE;
    if (m != NULL)
        yonder_media_close(m);
    yonder_media_reap();
}

// The end of an answer that brought bytes 0 to 99: whether it was all of the
// resource, a part whose rest is asked for when the reader gets there
// (`held`), or a failure.
static void part_end_case(void)
{
    static const struct { const char *name, *headers; int32_t status; bool ok; uint64_t have; bool arrived, held, failed; } rows[] = {
        {"all of it, in one part", "content-range: bytes 0-99/100\r\n", 206, true, 100, true, false, false},
        {"a part of it", "content-range: bytes 0-99/1000\r\n", 206, true, 100, false, true, false},
        {"a part cut short", "content-range: bytes 0-999/1000\r\n", 206, false, 100, false, true, false},
        {"a part that brought nothing", "content-range: bytes 0-99/1000\r\n", 206, true, 0, false, false, true},
        {"a whole answer", "content-length: 100\r\n", 200, true, 100, true, false, false},
        {"a whole answer cut short, no ranges", "content-length: 1000\r\n", 200, false, 100, false, false, true},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        yonder_media_t m = {.size = -1, .file = -1, .pipe = (yonder_fetch_pipe_t *)&s_dummy_pipe};
        char what[160];
        snprintf(what, sizeof(what), "part's end, %s: its head is taken", rows[i].name);
        check(head_says(&m, 0, rows[i].status, rows[i].headers), what);
        m.headed = true;
        m.window.have = rows[i].have;
        s_pipe_state = (yonder_fetch_pipe_state_t){.headed = true, .ended = true, .ok = rows[i].ok};
        check(pump(&m), "part's end: the end is news");
        s_pipe_state = (yonder_fetch_pipe_state_t){0};
        snprintf(what, sizeof(what), "part's end, %s", rows[i].name);
        check(m.arrived == rows[i].arrived && m.held == rows[i].held && m.failed == rows[i].failed, what);
    }
}

// A zero-rate source stays scheduled across disconnect. The mixer reports
// heard_all once the PCM submitted before disconnect has reached the ear.
static void disconnected_source(void)
{
    Context c = {.rate=48000, .channels=2, .admitted=true};
    c.graph = os64_media_graph_new(48000, 2, calloc, free);
    float samples[QUANTUM] = {0.5f};
    const float *planes[] = {samples};
    bool ring = false;
    os64_media_queue_init(&c.queue, c.storage, QUANTUM);
    // Hold the synthetic clock on the boundary so the first block fills
    // the queue and the disconnected visit has no room for a partial block.
    tick_us = 0;
    context_run(&c, true);
#define CHANGE(...) check(!edit(&c, &(os64_media_graph_change_t){__VA_ARGS__}), #__VA_ARGS__)
    for (unsigned id = 1; id <= 2; ++id) {
        CHANGE(.op=OS64_GRAPH_CREATE, .node=id, .target=OS64_GRAPH_BUFFER);
        CHANGE(.op=OS64_GRAPH_CONNECT, .node=id);
        CHANGE(.op=OS64_GRAPH_AUTOMATE, .node=id, .param=1);
        CHANGE(.op=OS64_GRAPH_START, .node=id, .c=-1, .planes=planes, .channels=1, .length=QUANTUM, .rate=48000);
        c.admitting = true;
        uint64_t cursor = c.cursor;
        check(service(&c, &ring) == OS64_WAIT_FOREVER && c.cursor == cursor, "admission preserves first block");
        c.admitting = false;
        service(&c, &ring);
        check(c.voice.wants && !os64_media_queue_ended(&c.queue) &&
              os64_media_queue_count(&c.queue) == QUANTUM, "connected source keeps the mixer active");
        CHANGE(.op=OS64_GRAPH_DISCONNECT, .node=id);
    }
    uint64_t before = c.cursor;
    ring = false;
    service(&c, &ring);
    check(os64_media_queue_ended(&c.queue) && c.voice.wants && ring, "disconnect announces the queued tail");
    check(c.cursor > before, "disconnected graph advances with a full queue");
    os64_media_queue_take(&c.queue, NULL, QUANTUM, NULL);
    c.voice.heard_all = true;
    ring = false;
    service(&c, &ring);
    check(!c.voice.wants && ring, "heard tail releases output while source remains active");
    CHANGE(.op=OS64_GRAPH_CONNECT, .node=1);
    service(&c, &ring);
    check(c.voice.wants && !c.voice.heard_all && os64_media_queue_count(&c.queue) == QUANTUM,
          "reconnecting resumes output");
    CHANGE(.op=OS64_GRAPH_AUTOMATE, .node=1, .param=1, .a=1);
    CHANGE(.op=OS64_GRAPH_DISCONNECT, .node=1);
    c.voice.refused_device = true;
    service(&c, &ring);
    check(!c.voice.wants && !os64_media_queue_count(&c.queue), "disconnect drops the tail on device refusal");
    os64_media_graph_change_t done = {.op=OS64_GRAPH_ENDED, .node=1};
    check(!os64_media_graph_edit(c.graph, &done, 1) && done.result, "disconnected source reaches its natural end");
    tick_us = 1000;
    os64_media_graph_free(c.graph);
#undef CHANGE
}

// Drive an admitted voice one quantum at a time. Stop the synthetic clock
// between visits so command dispatch does not introduce artificial skips.
static void repeated_notes(void)
{
    int before = s_started;
    Context c = {.rate=48000, .channels=2, .admitted=true};
    c.graph = os64_media_graph_new(48000, 2, calloc, free);
    os64_media_queue_init(&c.queue, c.storage, QUANTUM);
    os64_media_graph_sweep_t sweep = {0};
    os64_media_graph_init_t gain = {.slot=1, .channels=2};
    float impulse = .5f;
    const float *inputs[] = {&impulse};
    unsigned heard = 0;
    for (unsigned i=0; i<4096; ++i) {
        unsigned src = 2*i+1, fx = src+1;
        uint64_t first = (uint64_t)i*QUANTUM;
        c.elapsed_us = first*1000/48;
#define SEND(...) edit(&c, &(os64_media_graph_change_t){__VA_ARGS__})
        if (SEND(.op=OS64_GRAPH_CREATE, .node=src, .target=OS64_GRAPH_BUFFER) ||
            SEND(.op=OS64_GRAPH_CREATE, .node=fx, .target=OS64_GRAPH_GAIN, .init=&gain) ||
            SEND(.op=OS64_GRAPH_CONNECT, .node=src, .target=fx) ||
            SEND(.op=OS64_GRAPH_CONNECT, .node=fx) ||
            SEND(.op=OS64_GRAPH_START, .node=src, .a=(first+.75)/48000, .c=-1,
                 .planes=inputs, .channels=1, .length=1, .rate=48000)) break;
        c.running = true;
        c.resumed_us = os64_micros()+1000;
        bool ring = false;
        service(&c, &ring);
        c.running = false;
        if (SEND(.op=OS64_GRAPH_RELEASE, .node=src) || SEND(.op=OS64_GRAPH_SWEEP, .sweep=&sweep) ||
            !sweep.retired[1]) break;
#undef SEND
        int16_t pcm[2*QUANTUM];
        int64_t at;
        if (!ring || os64_media_queue_take(&c.queue, pcm, QUANTUM, &at)!=QUANTUM ||
            at!=(int64_t)first || pcm[0] || pcm[1] || pcm[2]<=0 || pcm[2]!=pcm[3] || pcm[4] || pcm[5]) break;
        ++heard;
    }
    check(heard==4096, "queued stereo survives branch retirement for 4096 successive notes");
    check(s_started==before, "notes on an admitted voice do not start threads");
    os64_media_graph_free(c.graph);
}

static void oscillator_wake(bool late, int16_t *pcm)
{
    Context c = {.rate=48000, .channels=2, .admitted=true};
    c.graph = os64_media_graph_new(48000, 2, calloc, free);
    os64_media_queue_init(&c.queue, c.storage, QUANTUM);
#define CHANGE(...) check(!edit(&c, &(os64_media_graph_change_t){__VA_ARGS__}), #__VA_ARGS__)
    CHANGE(.op=OS64_GRAPH_CREATE, .node=1, .target=OS64_GRAPH_OSCILLATOR);
    CHANGE(.op=OS64_GRAPH_WAVE, .node=1);
    CHANGE(.op=OS64_GRAPH_AUTOMATE, .node=1, .param=1, .target=OS64_PARAM_LINEAR, .a=880, .b=.01);
    CHANGE(.op=OS64_GRAPH_CONNECT, .node=1);
    CHANGE(.op=OS64_GRAPH_START, .node=1);
#undef CHANGE
    c.running = true;
    for (unsigned frame = 0; frame <= 384; frame += QUANTUM) {
        if (late && (frame == 128 || frame == 256)) continue;
        c.elapsed_us = (frame * 1000 + 47) / 48;
        bool ring = false;
        if (late && frame == 384) {
            c.resumed_us = os64_micros() + 1000;
            check(!service(&c, &ring) && !ring && !os64_media_queue_count(&c.queue),
                  "catch-up yields without submitting stale oscillator samples");
        }
        c.resumed_us = os64_micros() + 1000;
        service(&c, &ring);
        int64_t at;
        check(ring && os64_media_queue_take(&c.queue, pcm, QUANTUM, &at) == QUANTUM && at == frame,
              "live oscillator queues the requested context frame");
    }
    os64_media_graph_free(c.graph);
}

// The clock can resume anywhere inside a k-rate quantum. Compare each
// retained stereo frame and the first complete block after each late wake.
static void buffer_wakes(bool late, int16_t *reference)
{
    Context c = {.rate=48000, .channels=2, .admitted=true};
    c.graph = os64_media_graph_new(48000, 2, calloc, free);
    os64_media_queue_init(&c.queue, c.storage, QUANTUM);
    float data[2048];
    for (unsigned i = 0; i < 2048; ++i) data[i] = i / 2048.f;
    const float *planes[] = {data};
#define CHANGE(...) check(!edit(&c, &(os64_media_graph_change_t){__VA_ARGS__}), #__VA_ARGS__)
    CHANGE(.op=OS64_GRAPH_CREATE, .node=1, .target=OS64_GRAPH_BUFFER);
    CHANGE(.op=OS64_GRAPH_CONNECT, .node=1);
    CHANGE(.op=OS64_GRAPH_AUTOMATE, .node=1, .param=1, .target=OS64_PARAM_SET, .a=2, .b=270./48000);
    CHANGE(.op=OS64_GRAPH_AUTOMATE, .node=1, .param=2, .target=OS64_PARAM_SET, .a=-1200, .b=512./48000);
    CHANGE(.op=OS64_GRAPH_START, .node=1, .c=-1, .planes=planes, .channels=1, .length=2048, .rate=48000);
#undef CHANGE
    c.running = true;
    for (unsigned q = 0; q < 8; ++q) {
        if (late && (q == 1 || q == 4 || q == 5)) continue;
        unsigned first = q*QUANTUM;
        if (late && q == 2) first += 37;
        if (late && q == 6) first += QUANTUM-1;
        c.elapsed_us = (first * 1000 + 47) / 48;
        bool ring = false;
        for (unsigned i = 0; i <= q && !ring; ++i) {
            c.resumed_us = os64_micros() + 1000;
            service(&c, &ring);
        }
        int16_t pcm[2*QUANTUM];
        int64_t at;
        unsigned frames = os64_media_queue_take(&c.queue, pcm, QUANTUM, &at);
        check(ring && frames == (q+1)*QUANTUM-first && at == first && c.cursor == (q+1)*QUANTUM,
              "late wake queues the current quantum from the requested frame");
        if (!late) memcpy(reference+first*2, pcm, frames*2*sizeof(*pcm));
        else check(!memcmp(reference+first*2, pcm, frames*2*sizeof(*pcm)),
                   "late buffer pitch matches uninterrupted stereo PCM");
    }
    os64_media_graph_free(c.graph);
}

static void audio_notify(void) {}

static yonder_slow_render_t selected;
static unsigned audio_trace;
static void record_transition(yonder_slow_audio_t event, const yonder_slow_render_t *render)
{
    if (event == SLOW_AUDIO_RENDER) selected = *render;
    else audio_trace = audio_trace * 10 + event;
}

static void offline_driver(void)
{
    int before = s_started;
    yonder_audio_graph_init(audio_notify);
    yonder_audio_graph_trace(record_transition);
    Context *c = context_open(44100, 1, 257);
    Context *idle = context_open(48000, 2, 0);
    check(c && idle && before == s_started && !live.output, "construction needs no renderer or mixer");
    Context *others[14];
    for (unsigned i=0; i<14; ++i) others[i]=context_open(44100,1,128);
    check(contexts==16 && !context_open(48000,2,0), "sixteen live and offline contexts share program admission");
    context_close(idle);
    idle=context_open(48000,2,0);
    check(idle && contexts==16 && s_started==before, "retirement returns admission without starting a worker");
    if (idle) context_close(idle);
    for (unsigned i=0; i<14; ++i) if (others[i]) context_close(others[i]);
    float samples[258] = {0}, *out[] = {samples};
    samples[257] = 22;
    check(pause_at(c, 1./44100) && !pause_at(c, 2./44100), "one pause per quantum");
    s_refuse_threads = true;
    check(!submit_render(c, out) && !c->segment && !c->measuring, "worker admission failure permits retry");
    s_refuse_threads = false;
    check(submit_render(c, out) && s_started == before + 1 && !live.output, "bounded offline worker");
    bool ring = false;
    render_offline(c, &ring);
    check(!ring && c->cursor == 128, "first quantum");
    render_offline(c, &ring);
    check(ring && transition(c) == 2 && !transition(c) && !c->running, "pause relinquishes worker");
    yonder_audio_graph_selected(c, 2);
    check(selected.segment == 1 && selected.elapsed_us == tick_us && selected.status == 2,
          "the pause reports one segment with no per-quantum clock reads");
    for (int i = 0; i < 30; ++i) (void)os64_micros();
    check(!pause_at(c, 1./44100) && !pause_at(c, 127.75/44100),
          "past times cannot round up to the current pause boundary");
    context_run(c, true);
    ring = false;
    render_offline(c, &ring);
    render_offline(c, &ring);
    check(ring && transition(c) == 1 && c->cursor == 384 && samples[257] == 22,
        "complete clock rounds up while the last output copy stops at length");
    Context *second = context_open(48000, 1, 1);
    float tiny[1], *one[] = {tiny};
    check(second && submit_render(second, one), "two renders share the offline thread");
    render_offline(second, &ring);
    check(transition(second) == 1, "the second transition can be polled before either delivery");
    yonder_audio_graph_selected(c, 1);
    check(selected.segment == 2 && selected.elapsed_us == tick_us && selected.rate == 44100 &&
          selected.frames == 257, "resumption excludes the pause and retains the correct graph");
    audio_trace = 0;
    context_close(c);
    check(audio_trace == 14, "closing the first of two graphs does not join");
    yonder_audio_graph_selected(second, 1);
    check(selected.segment == 1 && selected.rate == 48000 && selected.frames == 1,
          "the second graph retained its own segment");
    audio_trace = 0;
    context_close(second);
    check(audio_trace == 1234, "the final close brackets its join");
    yonder_audio_graph_trace(NULL);
    check(!contexts && !offline.contexts && offline.thread < 0, "offline renderer teardown");
}

int main(void)
{
    yonder_media_env_t env;
    memset(&env, 0, sizeof(env));
    yonder_media_start(&env);
    refused_player();
    refused_loader();
    refused_helper();
    request_origin_case(false);
    request_origin_case(true);
    request_range_case();
    first_head_case();
    picture_origin_case();
    part_end_case();
    disconnected_source();
    repeated_notes();
    int16_t steady[QUANTUM*2], late[QUANTUM*2];
    oscillator_wake(false, steady);
    oscillator_wake(true, late);
    check(!memcmp(steady, late, sizeof(steady)), "late oscillator matches uninterrupted stereo PCM");
    int16_t reference[8*QUANTUM*2] = {0};
    buffer_wakes(false, reference);
    buffer_wakes(true, reference);
    offline_driver();
    printf("yonder media threads host: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
