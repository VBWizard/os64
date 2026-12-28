// test_way_fetch_host.c — way_fetch_whole end to end on the host: the real
// libfetch and the real cache (CACHE.md) against scripted peers and a real
// temporary directory, under the sanitizers. Where test_way_cache.inc proves
// the rules and the store one at a time, this proves how load.c wires them
// to the wire: a 304 through a redirect, a 304 that ends an entry, what a
// redirect says about keeping it, a field too long to read, the caller's
// options left as they were, and the lines that say who is asking, hop by
// hop.
//
// The seam is libos64's calls, as in test_fetch_host.c: a dial reaches a
// peer by host, and each dial of a host takes its next scripted reply; a
// handle below FILE_BASE is a connection, at or above it a file.

#define _DEFAULT_SOURCE

#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fetch/fetch.h"
#include "fetch/transport.h"
#include "internal.h"
#include "pool.h"
#include "os64/date.h"
#include "os64/io.h"
#include "os64/os64.h"
#include "way/cache.h"
#include "way/sandbox.h"
#include "way/way.h"

// ── The heap ────────────────────────────────────────────────────────────

// libhtml ends the program when a pinned document is freed. A harness that
// reached this has found that, so it fails.
void os64_exit(int32_t code)
{
    (void)code;
    exit(3);
}
static size_t s_fail_malloc_of;        // an allocation of exactly this size fails; 0 for none
void *os64_malloc(size_t size) { return size != 0 && size == s_fail_malloc_of ? NULL : malloc(size != 0 ? size : 1); }
void *os64_calloc(size_t n, size_t size) { return calloc(n != 0 ? n : 1, size != 0 ? size : 1); }
void *os64_realloc(void *p, size_t size) { return realloc(p, size != 0 ? size : 1); }
void os64_free(void *p) { free(p); }
void os64_yield(void) {}
uint64_t os64_taskid(void) { return (uint64_t)getpid(); }
const char *os64_getenv(const char *key) { (void)key; return NULL; }

// ── The clocks ──────────────────────────────────────────────────────────

#define D 1790758509                     // Wed, 30 Sep 2026 08:55:09 GMT
static int64_t s_clock = D;
static uint64_t s_ms;
int64_t os64_time(os64_time_t *t)
{
    memset(t, 0, sizeof(*t));
    t->epoch = s_clock;
    return 0;
}
int64_t os64_ticks(os64_ticks_t *t)
{
    *t = (os64_ticks_t){.ticks = s_ms, .per_second = 1000};
    return 0;
}

// ── The peers ───────────────────────────────────────────────────────────

#define REPLIES_MAX 8
typedef struct {
    const char *host;
    const char *replies[REPLIES_MAX];   // NULL: the dial is refused
    int64_t waits[REPLIES_MAX];         // seconds the clock moves when it is dialed
    int n, next;
} peer_t;
static peer_t s_peers[8];
static int s_npeers, s_dials;

static peer_t *peer(const char *host)
{
    for (int i = 0; i < s_npeers; i++)
        if (strcmp(s_peers[i].host, host) == 0)
            return &s_peers[i];
    peer_t *p = &s_peers[s_npeers++];
    memset(p, 0, sizeof(*p));
    p->host = host;
    return p;
}

// The next dial of `host` gets `reply`, `wait` seconds later on the
// clock; NULL refuses it.
static void script_wait(const char *host, const char *reply, int64_t wait)
{
    peer_t *p = peer(host);
    assert(p->n < REPLIES_MAX);
    p->waits[p->n] = wait;
    p->replies[p->n++] = reply;
}
static void script(const char *host, const char *reply)
{
    script_wait(host, reply, 0);
}

typedef struct {
    bool open;
    const char *reply;
    size_t len;                 // the reply's length, read at the dial
    size_t served;
    char request[32768];        // a request with an 8 KB Cookie line fits
    size_t reqlen;
    int dial;                   // which of the case's dials made it, from 1
} conn_t;
static conn_t s_conns[8];
static char s_last_request[8][32768];  // per host index: what it was last asked
static char s_dial_request[8][4096];   // per dial of a case, the first eight: how its request begins
static int s_conn_peer[8];

int64_t os64_dial(const char *dialstring)
{
    char host[256];
    unsigned port;
    if (sscanf(dialstring, "tcp!%255[^!]!%u", host, &port) != 2)
        return -1;
    s_dials++;
    for (int i = 0; i < s_npeers; i++) {
        peer_t *p = &s_peers[i];
        if (strcmp(p->host, host) != 0)
            continue;
        if (p->next >= p->n || p->replies[p->next] == NULL) {
            p->next++;
            return -3;                  // refused
        }
        s_clock += p->waits[p->next];
        for (int h = 0; h < 8; h++)
            if (!s_conns[h].open) {
                memset(&s_conns[h], 0, sizeof(s_conns[h]));
                s_conns[h].open = true;
                s_conns[h].reply = p->replies[p->next++];
                s_conns[h].len = strlen(s_conns[h].reply);
                s_conns[h].dial = s_dials;
                s_conn_peer[h] = i;
                return 100 + h;
            }
        abort();
    }
    return -2;
}
const char *os64_dial_reason(int64_t err) { return err == -3 ? "connection refused" : "no such host"; }

int64_t os64_read_for(int32_t h, void *buf, size_t cap, uint64_t ms)
{
    // A look that does not wait finds nothing while the peer has its reply
    // to give: it answers a request once it has been sent, as
    // test_fetch_host.c's peers do. Once the reply is given, a peer here
    // has closed (one reply a dial), and the look finds the close: a
    // connection libfetch kept is found closed when it is next taken.
    conn_t *c = &s_conns[h - 100];
    if (ms == 0)
        return c->served == c->len && c->len > 0 ? 0 : OS64_ERR_TIMEOUT;
    size_t left = c->len - c->served;
    size_t n = cap < left ? cap : left;
    memcpy(buf, c->reply + c->served, n);
    c->served += n;
    return (int64_t)n;
}
int64_t os64_write_for(int32_t h, const void *buf, size_t n, uint64_t ms)
{
    (void)ms;
    conn_t *c = &s_conns[h - 100];
    assert(c->reqlen + n < sizeof(c->request));
    memcpy(c->request + c->reqlen, buf, n);
    c->reqlen += n;
    c->request[c->reqlen] = '\0';
    // What the host was last asked, as it is asked: a connection libfetch
    // keeps is not closed when its fetch is.
    memcpy(s_last_request[s_conn_peer[h - 100]], c->request, sizeof(c->request));
    if (c->dial >= 1 && c->dial <= 8)
        snprintf(s_dial_request[c->dial - 1], sizeof(s_dial_request[0]), "%s", c->request);
    return (int64_t)n;
}

// TLS is never reached: every address here is http.
os64_tls_status_t os64_tls_transport_create(const os64_tls_config_t *c, int32_t h,
                                            const os64_tls_transport_limits_t *l,
                                            os64_tls_transport **out)
{ (void)c; (void)h; (void)l; (void)out; abort(); }
os64_tls_state_t os64_tls_transport_state(os64_tls_transport *t) { (void)t; abort(); }
os64_tls_status_t os64_tls_transport_step(os64_tls_transport *t, uint64_t ms) { (void)t; (void)ms; abort(); }
os64_tls_transfer_t os64_tls_transport_write(os64_tls_transport *t, const void *p, size_t n) { (void)t; (void)p; (void)n; abort(); }
os64_tls_transfer_t os64_tls_transport_read(os64_tls_transport *t, void *p, size_t n) { (void)t; (void)p; (void)n; abort(); }
os64_tls_status_t os64_tls_transport_flush(os64_tls_transport *t) { (void)t; abort(); }
os64_tls_status_t os64_tls_transport_begin_close(os64_tls_transport *t) { (void)t; abort(); }
os64_tls_status_t os64_tls_transport_abort(os64_tls_transport *t, os64_tls_status_t s) { (void)t; (void)s; abort(); }
void os64_tls_transport_free(os64_tls_transport *t) { (void)t; abort(); }
os64_tls_store_status_t os64_tls_trust_reload(os64_tls_trust **c, os64_tls_store_report_t *r) { (void)c; (void)r; abort(); }
void os64_tls_trust_free(os64_tls_trust *s) { (void)s; }
const char *os64_tls_status_name(os64_tls_status_t s) { (void)s; return "tls"; }
const char *os64_tls_error_description(os64_tls_status_t s, os64_tls_policy_reason_t p, int e) { (void)s; (void)p; (void)e; return "tls"; }
const char *os64_tls_store_status_name(os64_tls_store_status_t s) { (void)s; return "store"; }

// ── The files ───────────────────────────────────────────────────────────

#define FILE_BASE 1000
static DIR *s_dirs[4];
static char s_dir_paths[4][512];

int64_t os64_open(const char *path, const char *mode)
{
    int flags = mode == NULL || mode[0] == 'r' ? O_RDONLY
              : mode[0] == 'x'                 ? O_WRONLY | O_CREAT | O_EXCL
                                               : O_WRONLY | O_CREAT | O_TRUNC;
    int fd = open(path, flags, 0644);
    return fd < 0 ? -1 : fd + FILE_BASE;
}
int64_t os64_read(int32_t h, void *buf, size_t len)
{
    return h >= FILE_BASE ? read(h - FILE_BASE, buf, len) : -1;
}
int64_t os64_write(int32_t h, const void *buf, size_t len)
{
    return h >= FILE_BASE ? write(h - FILE_BASE, buf, len) : (int64_t)len;
}
int64_t os64_close(int32_t h)
{
    if (h >= 100 && h < 108) {
        s_conns[h - 100].open = false;
        return 0;
    }
    if (h >= FILE_BASE + 4096) {
        closedir(s_dirs[h - FILE_BASE - 4096]);
        s_dirs[h - FILE_BASE - 4096] = NULL;
        return 0;
    }
    return close(h - FILE_BASE);
}
int64_t os64_unlink(const char *path) { return unlink(path) == 0 ? 0 : -1; }
int64_t os64_rename(const char *from, const char *to) { return rename(from, to) == 0 ? 0 : -1; }
int64_t os64_mkdir(const char *path) { return mkdir(path, 0755) == 0 ? 0 : -1; }

static void dirent_of(const struct stat *st, const char *name, os64_dirent_t *e)
{
    memset(e, 0, sizeof(*e));
    e->size = S_ISDIR(st->st_mode) ? 0 : (uint64_t)st->st_size;
    e->flags = S_ISDIR(st->st_mode) ? OS64_DE_DIR : 0;
    e->mtime = (uint64_t)st->st_mtime;
    snprintf(e->name, sizeof(e->name), "%s", name);
}
int64_t os64_stat(const char *path, os64_dirent_t *e)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return -1;
    const char *slash = strrchr(path, '/');
    dirent_of(&st, slash != NULL ? slash + 1 : path, e);
    return 0;
}
int64_t os64_opendir(const char *path)
{
    for (int i = 0; i < 4; i++)
        if (s_dirs[i] == NULL) {
            if ((s_dirs[i] = opendir(path)) == NULL)
                return -1;
            snprintf(s_dir_paths[i], sizeof(s_dir_paths[i]), "%s", path);
            return FILE_BASE + 4096 + i;
        }
    return -1;
}
int64_t os64_readdir(int32_t h, os64_dirent_t *e)
{
    int i = h - FILE_BASE - 4096;
    struct dirent *d;
    while ((d = readdir(s_dirs[i])) != NULL) {
        if (d->d_name[0] == '.')
            continue;
        char path[1024];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", s_dir_paths[i], d->d_name);
        if (stat(path, &st) == 0) {
            dirent_of(&st, d->d_name, e);
            return 1;
        }
    }
    return 0;
}

// ── The cases ───────────────────────────────────────────────────────────

static int checks, failures;
static void expect(const char *name, bool ok, const char *detail)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL %s%s%s\n", name, detail ? ": " : "", detail ? detail : "");
    }
}

static char s_dir[600];
static way_cache_t *s_cache;
static way_jar_t *s_jar;

/* Every recursive remove in this file goes through here. The path must be
 * the mkdtemp root (or something beneath it) and nothing else: on 2026-10-04
 * an edit left s_dir empty, fresh() ran rm -rf on the root with a glob, and it took the home
 * directory and three mounted drives with it before an I/O error stopped it. */
static const char SCRATCH_PREFIX[] = "/tmp/way_fetch";

static void remove_tree(const char *path, int contents_only)
{
    if (path == NULL || strncmp(path, SCRATCH_PREFIX, sizeof(SCRATCH_PREFIX) - 1) != 0 ||
        strstr(path, "..") != NULL || strchr(path, '\'') != NULL ||
        strlen(path) <= sizeof(SCRATCH_PREFIX) - 1) {
        fprintf(stderr, "refusing to remove '%s': not under %s\n", path ? path : "(null)", SCRATCH_PREFIX);
        abort();
    }
    char cmd[800];
    snprintf(cmd, sizeof(cmd), "rm -rf -- '%s'%s", path, contents_only ? "/*" : "");
    if (system(cmd) != 0)
        abort();
}

static void fresh(void)
{
    // An earlier case's kept connections close before its peers are gone.
    fetch_pool_drain();
    remove_tree(s_dir, 1);
    s_npeers = 0;
    s_dials = 0;
    memset(s_last_request, 0, sizeof(s_last_request));
    memset(s_dial_request, 0, sizeof(s_dial_request));
    s_clock = D;
}

// A GET of `url` through the cache, with options a caller would make.
static bool whole(const char *url, way_whole_t *out, os64_fetch_options_t *opt)
{
    os64_fetch_options_t local;
    if (opt == NULL) {
        memset(&local, 0, sizeof(local));
        local.method = OS64_FETCH_METHOD_GET;
        opt = &local;
    }
    way_hooks_t hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    hooks.cache = s_cache;
    // Fetched for one page throughout, as the cache keeps a reply under the
    // page's site (SCRIPT_CACHE.md § 3).
    way_origin_t page;
    way_origin_of("https://page.test/", 0, &page);
    way_metadata_request(&hooks.metadata, &page, WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    return way_fetch_whole(&hooks, url, opt, 1 << 20, out);
}

static bool body_is(const way_whole_t *w, const char *text)
{
    return w->len == strlen(text) && memcmp(w->bytes, text, w->len) == 0;
}

static const char *kOld = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=0\r\n"
                          "ETag: \"v1\"\r\n\r\nOLD";

// A body whose buffer cannot be had did not arrive for want of memory,
// whatever the fetch, which went fine, says of itself.
static void whole_without_memory(void)
{
    fresh();
    script("mem.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc");
    way_whole_t w;
    memset(&w, 0, sizeof(w));
    s_fail_malloc_of = 16u * 1024u;     // read_whole's first buffer
    bool got = whole("http://mem.test/", &w, NULL);
    s_fail_malloc_of = 0;
    expect("whole: no buffer is no memory, never OK", !got && w.fetch == OS64_FETCH_NO_MEMORY, NULL);
    free(w.bytes);
}

static void options_left_alone(void)
{
    fresh();
    script("a.test", kOld);
    script("a.test", "HTTP/1.1 304 Not Modified\r\nCache-Control: max-age=0\r\n\r\n");
    os64_fetch_options_t opt;
    memset(&opt, 0, sizeof(opt));
    opt.method = OS64_FETCH_METHOD_GET;
    way_whole_t w;
    expect("options: a first load", whole("http://a.test/x", &w, &opt) && body_is(&w, "OLD"), NULL);
    free(w.bytes);
    expect("options: a conditional load", whole("http://a.test/x", &w, &opt) &&
           w.served == WAY_SERVED_CONFIRMED, NULL);
    free(w.bytes);
    // The question that asked whether it changed was the fetch's, not the
    // caller's: its options do not point into a frame that has returned.
    expect("options: the caller's extra headers are as they were", opt.extra_headers == NULL,
           NULL);
}

// A validator is the kept resource's: asked only of the address the
// entry came from, and a 304 from anywhere else validates nothing (RFC 9110
// § 8.8.1: two resources may share one).
static void validator_identity(void)
{
    // Reached through a redirect: stale, it is fetched whole, and the
    // validator of the end of the chain goes nowhere.
    fresh();
    const char *moved = "HTTP/1.1 301 Moved Permanently\r\nLocation: http://b.test/y\r\n"
                        "Content-Length: 0\r\n\r\n";
    script("a.test", moved);
    script("b.test", kOld);
    script("a.test", moved);
    script("b.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nNEW");
    way_whole_t w;
    expect("validator: a first load through a redirect",
           whole("http://a.test/x", &w, NULL) && body_is(&w, "OLD"), NULL);
    free(w.bytes);
    expect("validator: stale through a redirect, fetched whole",
           whole("http://a.test/x", &w, NULL) && w.served == WAY_SERVED_NETWORK &&
           body_is(&w, "NEW"), NULL);
    free(w.bytes);
    expect("validator: the end of the chain was not asked with it",
           strstr(s_last_request[1], "If-None-Match") == NULL, s_last_request[1]);
    expect("validator: nor the address that redirected",
           strstr(s_last_request[0], "If-None-Match") == NULL, s_last_request[0]);

    // The address that redirected stops redirecting: its own answer, never
    // the end of the old chain's body.
    fresh();
    script("a.test", moved);
    script("b.test", kOld);
    script("a.test", "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nETag: \"v1\"\r\n\r\nMINE");
    (void)whole("http://a.test/x", &w, NULL);
    free(w.bytes);
    expect("validator: a former redirect's own answer",
           whole("http://a.test/x", &w, NULL) && body_is(&w, "MINE") &&
           strstr(s_last_request[0], "If-None-Match") == NULL, s_last_request[0]);
    free(w.bytes);

    // Kept directly, then the address redirects: the other resource's 304
    // validates nothing, and the question is asked again without it.
    fresh();
    script("a.test", kOld);
    script("a.test", moved);
    script("b.test", "HTTP/1.1 304 Not Modified\r\n\r\n");
    script("a.test", moved);
    script("b.test", "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nTHEM");
    (void)whole("http://a.test/x", &w, NULL);
    free(w.bytes);
    bool ok = whole("http://a.test/x", &w, NULL);
    expect("validator: another resource's 304 is asked again, whole",
           ok && w.status == 200 && body_is(&w, "THEM") && w.served == WAY_SERVED_NETWORK, NULL);
    free(w.bytes);

    // Kept directly and still there: its 304 is its own.
    fresh();
    script("a.test", kOld);
    script("a.test", "HTTP/1.1 304 Not Modified\r\n\r\n");
    (void)whole("http://a.test/x", &w, NULL);
    free(w.bytes);
    ok = whole("http://a.test/x", &w, NULL);
    expect("validator: its own 304 confirms it",
           ok && w.served == WAY_SERVED_CONFIRMED && body_is(&w, "OLD") &&
           strstr(s_last_request[0], "If-None-Match: \"v1\"") != NULL, s_last_request[0]);
    free(w.bytes);
}

static void restrictive_304(void)
{
    fresh();
    script("c.test", kOld);
    script("c.test", "HTTP/1.1 304 Not Modified\r\nCache-Control: no-store\r\n\r\n");
    script("c.test", NULL);
    way_whole_t w;
    (void)whole("http://c.test/x", &w, NULL);
    free(w.bytes);
    expect("304 no-store: this once, the kept body",
           whole("http://c.test/x", &w, NULL) && w.served == WAY_SERVED_CONFIRMED &&
           body_is(&w, "OLD"), NULL);
    free(w.bytes);
    bool ok = whole("http://c.test/x", &w, NULL);
    expect("304 no-store: after it, nothing to serve stale", !ok && w.bytes == NULL, NULL);
    free(w.bytes);
}

// Whether the cache holds the body it answered with, which is what a face
// asks before it reads a companion (BYTECODE_CACHE.md § 5).
static void kept_bodies(void)
{
    const char *fresh600 = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=600\r\n\r\nNEW";
    fresh();
    script("q.test", fresh600);
    way_whole_t w;
    expect("kept: a body stored by its fetch is held",
           whole("http://q.test/", &w, NULL) && w.served == WAY_SERVED_NETWORK && w.kept, NULL);
    free(w.bytes);
    expect("kept: and served from the cache, still held",
           whole("http://q.test/", &w, NULL) && w.served == WAY_SERVED_KEPT && w.kept, NULL);
    free(w.bytes);

    fresh();
    script("r.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: no-store\r\n\r\nNOT");
    expect("kept: a no-store body is not held", whole("http://r.test/", &w, NULL) && !w.kept, NULL);
    free(w.bytes);

    fresh();
    script("s.test", kOld);
    script("s.test", "HTTP/1.1 304 Not Modified\r\n\r\n");
    script("s.test", "HTTP/1.1 304 Not Modified\r\nCache-Control: no-store\r\n\r\n");
    (void)whole("http://s.test/", &w, NULL);
    free(w.bytes);
    expect("kept: a body its 304 confirms is held",
           whole("http://s.test/", &w, NULL) && w.served == WAY_SERVED_CONFIRMED && w.kept, NULL);
    free(w.bytes);
    expect("kept: one a 304 forbids keeping is not",
           whole("http://s.test/", &w, NULL) && w.served == WAY_SERVED_CONFIRMED && !w.kept, NULL);
    free(w.bytes);

    fresh();
    script("t.test", kOld);
    script("t.test", NULL);
    (void)whole("http://t.test/", &w, NULL);
    free(w.bytes);
    expect("kept: a stale body served for want of the server is held",
           whole("http://t.test/", &w, NULL) && w.served == WAY_SERVED_STALE && w.kept, NULL);
    free(w.bytes);
}

static bool whole_picture(const char *page, const char *url, way_whole_t *out);

// The cache is partitioned by the page's site (SCRIPT_CACHE.md § 3): one
// site's page is served what it caused to be kept, another's asks the
// network for the same address.
static void partitioned(void)
{
    const char *year = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=31536000\r\n\r\nPIC";
    fresh();
    script("u.test", year);
    script("u.test", year);
    way_whole_t w;
    expect("partition: one site's page keeps the picture",
           whole_picture("https://one.test/", "http://u.test/p.png", &w) && w.kept, NULL);
    free(w.bytes);
    int before = s_dials;
    expect("partition: and is served it again without asking",
           whole_picture("https://one.test/", "http://u.test/p.png", &w) && w.served == WAY_SERVED_KEPT &&
               s_dials == before, NULL);
    free(w.bytes);
    expect("partition: another site's page asks the network for it",
           whole_picture("https://two.test/", "http://u.test/p.png", &w) && w.served == WAY_SERVED_NETWORK &&
               s_dials > before, NULL);
    free(w.bytes);
}

// A request with no jar sends no cookies, so its reply is an anonymous
// request's (a worker's script with its credentials omitted, here a
// script's request, which a kept entry from another origin may answer): it is not
// served what a credentialed request kept, and what it keeps answers no
// credentialed request.
static void credentials_keyed(void)
{
    const char *year = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=31536000\r\n\r\n";
    char with[160], without[160];
    snprintf(with, sizeof(with), "%sYES", year);
    snprintf(without, sizeof(without), "%sNOP", year);
    fresh();
    script("u.test", with);
    script("u.test", without);
    way_origin_t page;
    way_origin_of("https://page.test/", 0, &page);
    way_whole_t w;
    expect("credentials: a credentialed request keeps its reply",
           whole("http://u.test/w.js", &w, NULL) && w.kept && body_is(&w, "YES"), NULL);
    free(w.bytes);
    os64_fetch_options_t opt;
    way_hooks_t hooks;
    for (int pass = 0; pass < 2; pass++) {
        memset(&opt, 0, sizeof(opt));
        opt.method = OS64_FETCH_METHOD_GET;
        memset(&hooks, 0, sizeof(hooks));
        hooks.cache = s_cache;
        way_metadata_request(&hooks.metadata, &page, WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
        int before = s_dials;
        bool got = way_fetch_whole(&hooks, "http://u.test/w.js", &opt, 1 << 20, &w);
        if (pass == 0)
            expect("credentials: an anonymous request is not served it, and keeps its own",
                   got && w.served == WAY_SERVED_NETWORK && s_dials == before + 1 && body_is(&w, "NOP") && w.kept,
                   NULL);
        else
            expect("credentials: and is served its own again without asking",
                   got && w.served == WAY_SERVED_KEPT && s_dials == before && body_is(&w, "NOP"), NULL);
        free(w.bytes);
    }
    int before = s_dials;
    expect("credentials: the credentialed request is still served its own",
           whole("http://u.test/w.js", &w, NULL) && w.served == WAY_SERVED_KEPT && s_dials == before &&
               body_is(&w, "YES"), NULL);
    free(w.bytes);
}

// An entry a script's request kept, varying on what that request sent,
// is not this path's to serve: these requests do not say what they sent
// (Codex #425 rd1).
static void varied_entries(void)
{
    const char *year = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=31536000\r\n\r\nPIC";
    fresh();
    script("u.test", year);
    script("u.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=31536000\r\n\r\nNEW");
    way_whole_t w;
    expect("varied: a picture is kept", whole_picture("https://one.test/", "http://u.test/v.png", &w) && w.kept,
           NULL);
    free(w.bytes);
    // Kept again as a script's request would keep it: with its head and
    // the Accept it varied on.
    const way_cache_key_t key = {"https one.test", true, "http://u.test/v.png"};
    way_entry_t e;
    uint8_t *body = NULL;
    size_t len = 0;
    bool found = way_cache_find(s_cache, &key, &e, &body, &len, NULL, 1 << 20);
    const char head[] = "Content-Type: application/json\r\n", vary[] = "accept: application/json\r\n";
    const way_blocks_t blocks = {head, sizeof(head) - 1, "", 0, vary, sizeof(vary) - 1};
    expect("varied: kept again with the Accept a script's request varied on",
           found && way_cache_put(s_cache, &e, &blocks, body, len), NULL);
    free(body);
    int before = s_dials;
    expect("varied: a picture's request is not served it, and asks the network",
           whole_picture("https://one.test/", "http://u.test/v.png", &w) && w.served == WAY_SERVED_NETWORK &&
               s_dials > before && w.len == 3 && memcmp(w.bytes, "NEW", 3) == 0, NULL);
    free(w.bytes);
}

// A same-origin request (a worker's script) follows a redirect within the
// origin that asked and stops at one that leaves it: the 3xx is its
// answer, and the other origin is never asked (Fetch § 4.1).
static void same_origin_redirects(void)
{
    fresh();
    script("page.test", "HTTP/1.1 302 Found\r\nLocation: http://page.test/b.js\r\nContent-Length: 0\r\n\r\n");
    script("page.test", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
    os64_fetch_options_t opt;
    memset(&opt, 0, sizeof(opt));
    opt.method = OS64_FETCH_METHOD_GET;
    way_hooks_t hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    way_origin_t page;
    way_origin_of("http://page.test/", 0, &page);
    way_metadata_request(&hooks.metadata, &page, WAY_DEST_WORKER, WAY_MODE_SAME_ORIGIN);
    way_whole_t w;
    expect("same-origin: a redirect within the origin is followed",
           way_fetch_whole(&hooks, "http://page.test/a.js", &opt, 1 << 20, &w) && w.status == 200 &&
               body_is(&w, "ok"), NULL);
    free(w.bytes);

    fresh();
    script("page.test", "HTTP/1.1 302 Found\r\nLocation: http://other.test/w.js\r\nContent-Length: 0\r\n\r\n");
    script("other.test", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nno");
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    way_metadata_request(&hooks.metadata, &page, WAY_DEST_WORKER, WAY_MODE_SAME_ORIGIN);
    memset(&opt, 0, sizeof(opt));
    opt.method = OS64_FETCH_METHOD_GET;
    (void)way_fetch_whole(&hooks, "http://page.test/a.js", &opt, 1 << 20, &w);
    expect("same-origin: a redirect off the origin is the answer", w.status == 302, NULL);
    expect("same-origin: ...and the other origin is never asked", s_dials == 1, NULL);
    free(w.bytes);

    // A kept entry a permanent redirect took off the origin, kept for a
    // page's classic script, is no same-origin request's answer: the
    // network is asked, and its redirect is the answer.
    fresh();
    script("page.test", "HTTP/1.1 301 Moved\r\nLocation: http://other.test/w.js\r\nContent-Length: 0\r\n\r\n");
    script("other.test", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nCache-Control: max-age=600\r\n\r\nno");
    script("page.test", "HTTP/1.1 301 Moved\r\nLocation: http://other.test/w.js\r\nContent-Length: 0\r\n\r\n");
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    hooks.cache = s_cache;
    way_metadata_request(&hooks.metadata, &page, WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    memset(&opt, 0, sizeof(opt));
    opt.method = OS64_FETCH_METHOD_GET;
    expect("same-origin kept: a classic script's request keeps the other origin's answer",
           way_fetch_whole(&hooks, "http://page.test/w.js", &opt, 1 << 20, &w) && w.kept && body_is(&w, "no"), NULL);
    free(w.bytes);
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    hooks.cache = s_cache;
    way_metadata_request(&hooks.metadata, &page, WAY_DEST_WORKER, WAY_MODE_SAME_ORIGIN);
    memset(&opt, 0, sizeof(opt));
    opt.method = OS64_FETCH_METHOD_GET;
    int before = s_dials;
    (void)way_fetch_whole(&hooks, "http://page.test/w.js", &opt, 1 << 20, &w);
    expect("same-origin kept: a worker's request is not served it, and its redirect is the answer",
           w.served == WAY_SERVED_NETWORK && w.status == 301 && s_dials == before + 1, NULL);
    free(w.bytes);
}

// A request for a script, a worker's own (WAY_DEST_WORKER) or a page's.
static bool script_asked(const char *url, bool worker, way_whole_t *w)
{
    way_hooks_t hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    hooks.cache = s_cache;
    way_origin_t page;
    way_origin_of("http://page.test/", 0, &page);
    way_metadata_request(&hooks.metadata, &page, worker ? WAY_DEST_WORKER : WAY_DEST_SCRIPT,
                         worker ? WAY_MODE_SAME_ORIGIN : WAY_MODE_NO_CORS);
    os64_fetch_options_t opt;
    memset(&opt, 0, sizeof(opt));
    opt.method = OS64_FETCH_METHOD_GET;
    return way_fetch_whole(&hooks, url, &opt, 1 << 20, w);
}

// A worker is held to what its own response asks for (TRUSTED_TYPES.md
// § 5.3), so its script's request answers the final response's policies,
// and is served from the cache only a reply known to have named none.
static void worker_policies(void)
{
#define REQUIRES "Content-Security-Policy: require-trusted-types-for 'script'\r\n"
#define KEPT_OK "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nCache-Control: max-age=600\r\n"
    way_whole_t w;
    fresh();
    script("page.test", KEPT_OK REQUIRES "\r\nok");
    script("page.test", KEPT_OK REQUIRES "\r\nre");
    expect("policies: a page's script answers none", script_asked("http://page.test/w.js", false, &w) && w.kept &&
                                                         w.policies == NULL, NULL);
    free(w.bytes);
    int before = s_dials;
    expect("policies: a worker's is not served the kept reply that named one, and answers the network's",
           script_asked("http://page.test/w.js", true, &w) && w.served == WAY_SERVED_NETWORK &&
               s_dials == before + 1 && body_is(&w, "re") && way_csp_requires(w.policies), NULL);
    way_csp_release(w.policies);
    free(w.bytes);
    before = s_dials;
    expect("policies: a page's script still is", script_asked("http://page.test/w.js", false, &w) &&
                                                     w.served == WAY_SERVED_KEPT && s_dials == before, NULL);
    free(w.bytes);

    fresh();
    script("page.test", KEPT_OK "\r\nok");
    expect("no policy: a worker's script is kept", script_asked("http://page.test/w.js", true, &w) && w.kept &&
                                                       w.policies == NULL, NULL);
    free(w.bytes);
    before = s_dials;
    expect("no policy: and served to the next", script_asked("http://page.test/w.js", true, &w) &&
                                                    w.served == WAY_SERVED_KEPT && s_dials == before &&
                                                    w.policies == NULL, NULL);
    free(w.bytes);

    // Kept by a request that did not listen: what it named is not known.
    fresh();
    script("page.test", KEPT_OK "\r\nok");
    script("page.test", KEPT_OK "\r\nre");
    (void)script_asked("http://page.test/w.js", true, &w);
    free(w.bytes);
    const way_cache_key_t key = {"http page.test", true, "http://page.test/w.js"};
    way_entry_t e;
    uint8_t *body = NULL;
    size_t len = 0;
    bool found = way_cache_find(s_cache, &key, &e, &body, &len, NULL, 1 << 20);
    expect("unheard: the entry says its response was heard, and is kept again saying it was not",
           found && e.no_policy && (e.no_policy = false, way_cache_put(s_cache, &e, NULL, body, len)), NULL);
    free(body);
    before = s_dials;
    expect("unheard: a worker's request asks the network", script_asked("http://page.test/w.js", true, &w) &&
                                                               w.served == WAY_SERVED_NETWORK && s_dials == before + 1,
           NULL);
    free(w.bytes);

    // A redirect's policies are not the script's, and a 304's are.
    fresh();
    script("page.test", "HTTP/1.1 302 Found\r\nLocation: http://page.test/b.js\r\n" REQUIRES
                        "Content-Length: 0\r\n\r\n");
    script("page.test", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
    expect("policies: a redirect's are let go", script_asked("http://page.test/a.js", true, &w) &&
                                                    body_is(&w, "ok") && w.policies == NULL, NULL);
    free(w.bytes);
    fresh();
    script("page.test", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nETag: \"1\"\r\nCache-Control: no-cache\r\n\r\nok");
    script("page.test", "HTTP/1.1 304 Not Modified\r\nETag: \"1\"\r\n" REQUIRES "\r\n");
    script("page.test", KEPT_OK "\r\nre");
    (void)script_asked("http://page.test/w.js", true, &w);
    free(w.bytes);
    expect("policies: a 304's are the answer's", script_asked("http://page.test/w.js", true, &w) &&
                                                     w.served == WAY_SERVED_CONFIRMED && way_csp_requires(w.policies),
           NULL);
    way_csp_release(w.policies);
    free(w.bytes);
    before = s_dials;
    expect("policies: and the entry is a worker's no more", script_asked("http://page.test/w.js", true, &w) &&
                                                                w.served == WAY_SERVED_NETWORK && w.policies == NULL,
           NULL);
    free(w.bytes);
#undef REQUIRES
#undef KEPT_OK
}

static void redirect_restrictions(void)
{
    fresh();
    const char *fresh600 = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=600\r\n\r\nOLD";
    // A redirect that asks to be checked every time: the chain is.
    script("d.test", "HTTP/1.1 301 Moved\r\nLocation: http://e.test/\r\nCache-Control: no-cache\r\n"
                     "Content-Length: 0\r\n\r\n");
    script("e.test", fresh600);
    script("d.test", "HTTP/1.1 301 Moved\r\nLocation: http://f.test/\r\nContent-Length: 0\r\n\r\n");
    script("f.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nNEW");
    way_whole_t w;
    (void)whole("http://d.test/", &w, NULL);
    free(w.bytes);
    int before = s_dials;
    expect("redirect no-cache: asked again, and the new answer taken",
           whole("http://d.test/", &w, NULL) && body_is(&w, "NEW") && s_dials > before, NULL);
    free(w.bytes);

    // A redirect that forbids keeping: nothing is.
    fresh();
    script("g.test", "HTTP/1.1 301 Moved\r\nLocation: http://h.test/\r\nCache-Control: no-store\r\n"
                     "Content-Length: 0\r\n\r\n");
    script("h.test", fresh600);
    script("g.test", NULL);
    (void)whole("http://g.test/", &w, NULL);
    free(w.bytes);
    expect("redirect no-store: nothing kept", !whole("http://g.test/", &w, NULL), NULL);
    free(w.bytes);

    // A redirect fresh for a minute: the chain is, though its end says ten.
    fresh();
    script("i.test", "HTTP/1.1 301 Moved\r\nLocation: http://j.test/\r\nCache-Control: max-age=60\r\n"
                     "Content-Length: 0\r\n\r\n");
    script("j.test", fresh600);
    script("i.test", "HTTP/1.1 301 Moved\r\nLocation: http://j.test/\r\nContent-Length: 0\r\n\r\n");
    script("j.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=600\r\n\r\nNEW");
    (void)whole("http://i.test/", &w, NULL);
    free(w.bytes);
    s_clock = D + 30;
    before = s_dials;
    expect("redirect max-age: fresh within the redirect's minute",
           whole("http://i.test/", &w, NULL) && w.served == WAY_SERVED_KEPT && s_dials == before,
           NULL);
    free(w.bytes);
    s_clock = D + 90;
    expect("redirect max-age: asked again past it",
           whole("http://i.test/", &w, NULL) && body_is(&w, "NEW") && s_dials > before, NULL);
    free(w.bytes);

    // The redirect's minute counts from when it came, not from when the
    // body did: a second-long redirect, then two seconds for the body, and
    // the entry is stale when stored.
    fresh();
    script("n.test", "HTTP/1.1 301 Moved\r\nLocation: http://o.test/\r\nCache-Control: max-age=1\r\n"
                     "Date: Wed, 30 Sep 2026 08:55:09 GMT\r\nContent-Length: 0\r\n\r\n");
    script_wait("o.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nCache-Control: max-age=600\r\n"
                          "Date: Wed, 30 Sep 2026 08:55:09 GMT\r\n\r\nOLD", 2);
    script("n.test", "HTTP/1.1 301 Moved\r\nLocation: http://p.test/\r\nContent-Length: 0\r\n\r\n");
    script("p.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nNEW");
    (void)whole("http://n.test/", &w, NULL);
    free(w.bytes);
    before = s_dials;
    expect("redirect max-age: its time counts from its own arrival",
           whole("http://n.test/", &w, NULL) && body_is(&w, "NEW") && s_dials > before, NULL);
    free(w.bytes);

    // A permanent redirect that says nothing is kept by heuristic, as before.
    fresh();
    script("k.test", "HTTP/1.1 308 Permanent\r\nLocation: http://l.test/\r\nContent-Length: 0\r\n\r\n");
    script("l.test", fresh600);
    (void)whole("http://k.test/", &w, NULL);
    free(w.bytes);
    before = s_dials;
    expect("redirect silent: the chain kept for its end's ten minutes",
           whole("http://k.test/", &w, NULL) && w.served == WAY_SERVED_KEPT && s_dials == before,
           NULL);
    free(w.bytes);
}

static void field_too_long(void)
{
    fresh();
    static char reply[4096];
    char pad[2600];
    memset(pad, 'p', sizeof(pad) - 1);
    pad[sizeof(pad) - 1] = '\0';
    snprintf(reply, sizeof(reply),
             "HTTP/1.1 200 OK\r\nContent-Length: 6\r\nCache-Control: no-store, x=\"%s\"\r\n"
             "Last-Modified: Wed, 23 Sep 2026 20:36:58 GMT\r\nDate: Wed, 30 Sep 2026 08:55:09 GMT\r\n"
             "\r\nSECRET",
             pad);
    script("m.test", reply);
    script("m.test", NULL);
    way_whole_t w;
    expect("long field: read", whole("http://m.test/", &w, NULL) && body_is(&w, "SECRET"), NULL);
    free(w.bytes);
    expect("long field: a Cache-Control too long to read is no permission to keep",
           !whole("http://m.test/", &w, NULL), NULL);
    free(w.bytes);

    // An escaped quote in an extension's value does not hide a no-store.
    fresh();
    script("q.test", "HTTP/1.1 200 OK\r\nContent-Length: 6\r\nCache-Control: x=\"a\\\"b\", no-store\r\n"
                     "Last-Modified: Wed, 23 Sep 2026 20:36:58 GMT\r\nDate: Wed, 30 Sep 2026 08:55:09 GMT\r\n"
                     "\r\nSECRET");
    script("q.test", NULL);
    (void)whole("http://q.test/", &w, NULL);
    free(w.bytes);
    expect("escaped quote: the no-store after it is read", !whole("http://q.test/", &w, NULL),
           NULL);
    free(w.bytes);
}

// The finished-document loader must resume script stops before reading the
// next wire chunk. Neither parser mode grants execution in libway.
static void scripted_document_load(void)
{
    for (int enabled = 0; enabled < 2; enabled++) {
        fresh();
        char *reply = malloc(24000);
        char *body = reply + 512;
        const char *first = "<!doctype html><noscript><input id=fallback></noscript>"
                            "<script>var first=1;</script><p>";
        size_t length = strlen(first);
        memcpy(body, first, length);
        memset(body + length, 'x', 18000);
        length += 18000;
        const char *last = "</p><script>var second=2;</script><a href=/tail id=tail>tail</a>";
        memcpy(body + length, last, strlen(last) + 1);
        length += strlen(last);
        int header = snprintf(reply, 512, "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
                              "Content-Length: %zu\r\n\r\n", length);
        memmove(reply + header, body, length + 1);
        script("script.test", reply);
        way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
        way_leg_t leg = way_leg(&session);
        expect("load scripting: leg defaults off", !leg.scripting, NULL);
        leg.scripting = enabled != 0;
        way_page_t page = {0};
        os64_fetch_status_t why;
        bool loaded = way_load(&leg, "http://script.test/page", NULL, &page, &why);
        expect("load scripting: entire multi-chunk document arrives", loaded && page.model &&
               os64_page_nlinks(page.model) == 1 && why == OS64_FETCH_OK, NULL);
        expect("load scripting: noscript follows captured parser mode", loaded &&
               os64_page_ncontrols(page.model) == (enabled ? 0 : 1), NULL);
        way_page_clear(&page);
        free(reply);
    }
}

// The pieces way_load is made of, driven by hand the way yonder's worker
// and window drive them (DOM_D4.md), must make the page way_load makes
// from the same bytes: the same tree, the same note, the same text, the
// same sentence when there is no page. The body is read in 1,000-byte
// pieces here where way_load reads 8 KiB, since the parser's contract is
// that the cut does not show.
static size_t spelled(const os64_html_document_t *doc, char *out, size_t cap)
{
    return doc != NULL ? os64_html_serialize(doc->document, true, false, out, cap) : 0;
}

static bool by_hand(const char *url, bool scripting, way_page_t *page, os64_fetch_status_t *why,
                    char *status, size_t status_cap)
{
    way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
    way_leg_t leg = way_leg(&session);
    leg.scripting = scripting;
    way_opening_t o;
    bool opened = way_open(&leg, url, NULL, &o, why);
    snprintf(status, status_cap, "%s", leg.status);
    if (!opened)
        return false;
    char buf[1000];
    if (o.head.body == WAY_BODY_HTML) {
        os64_html_options_t opt = os64_html_options_default();
        opt.charset = o.head.charset[0] ? o.head.charset : NULL;
        opt.scripting = scripting;
        os64_html_parser_t *parser = os64_html_parser_new(&opt);
        for (;;) {
            int64_t n = way_read(&leg, &o, buf, sizeof(buf));
            if (n <= 0)
                break;
            int64_t r = os64_html_parser_feed(parser, buf, (size_t)n);
            while (r == OS64_HTML_SCRIPT)
                r = os64_html_parser_resume(parser);
            if (r != OS64_HTML_OK)
                break;
        }
        page->doc = os64_html_parser_finish(parser);
        page->model = os64_page_build(page->doc, o.head.url, NULL, NULL);
    } else {
        size_t cap = 1 << 20;
        page->text = malloc(cap);
        for (;;) {
            int64_t n = way_read(&leg, &o, page->text + page->textlen, cap - page->textlen);
            if (n <= 0)
                break;
            page->textlen += (size_t)n;
        }
        page->text_utf8 = way_text_utf8(&o.head, page->text, page->textlen);
    }
    *why = os64_fetch_status(o.fetch);
    way_note(page, &o.head, false, *why, os64_fetch_reason(o.fetch));
    os64_fetch_close(o.fetch);
    snprintf(status, status_cap, "%s", leg.status);
    return true;
}

// A sound asked for by itself is a page for a face that plays sounds, its
// body left unread for the face, as a picture's is (below); for one that
// does not, or as the reply to a POST, it is a file to save. Unlike
// pictures, the sounds are not asked for in Accept.
static void sounds_are_pages_for_a_face_that_plays_them(void)
{
    static const char kMp3[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: 3\r\n\r\nID3";
    for (int sounds = 0; sounds < 2; sounds++) {
        fresh();
        script("snd.test", kMp3);
        way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
        way_leg_t leg = way_leg(&session);
        leg.pictures = "image/png";
        leg.sounds = sounds != 0 ? "audio/mpeg, audio/wav" : NULL;
        way_opening_t o;
        os64_fetch_status_t why;
        bool opened = way_open(&leg, "http://snd.test/song.mp3", NULL, &o, &why);
        if (sounds) {
            expect("sounds: a sound is a page for a face that plays them",
                   opened && o.head.body == WAY_BODY_MEDIA, leg.status);
            bool accept_pages = false;
            for (int k = 0; k < 8; k++)
                accept_pages |= strstr(s_last_request[k], "Accept: text/html, image/png;q=0.5\r\n") != NULL;
            expect("sounds: a navigation does not ask for sounds in Accept", accept_pages, NULL);
            if (opened)
                os64_fetch_close(o.fetch);
        } else {
            expect("sounds: a sound is not a page for a face that plays none",
                   !opened && strstr(leg.status, "that is audio/mpeg, not a page") != NULL, leg.status);
        }
    }
    fresh();
    script("snd.test", kMp3);
    static way_session_t post_session = {.name="fixture", .agent="fixture", .accept="text/html"};
    way_leg_t leg = way_leg(&post_session);
    leg.sounds = "audio/mpeg";
    os64_page_request_t request = {.method = OS64_PAGE_METHOD_POST, .body = "a=1", .body_len = 3,
                                   .content_type = "application/x-www-form-urlencoded"};
    way_opening_t o;
    os64_fetch_status_t why;
    bool opened = way_open(&leg, "http://snd.test/form", &request, &o, &why);
    expect("sounds: the reply to a POST is never a sound's page", !opened, leg.status);
    if (opened)
        os64_fetch_close(o.fetch);
}

// THE HEAD'S OPENER POLICY is the final response's (way_head_t), or the
// redirect's own when the load stops there and shows it; a redirect
// followed is not read, and a response on an address that is not
// potentially trustworthy has none. Loopback addresses are trustworthy
// over http, which is what lets the scripted peers carry it.
static way_coop_t opened_policy(const char *url, bool *opened)
{
    way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
    way_leg_t leg = way_leg(&session);
    way_opening_t o;
    os64_fetch_status_t why;
    *opened = way_open(&leg, url, NULL, &o, &why);
    if (!*opened)
        return WAY_COOPS;
    way_coop_t coop = o.head.opener_policy;
    os64_fetch_close(o.fetch);
    return coop;
}

static void opener_policy_heads(void)
{
    static const char kSo[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
                              "Cross-Origin-Opener-Policy: same-origin\r\nContent-Length: 2\r\n\r\nhi";
    static const char kNone[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi";
    bool opened;

    fresh();
    script("127.0.0.1", kSo);
    expect("opener policy: the final head's", opened_policy("http://127.0.0.1/", &opened) == WAY_COOP_SAME_ORIGIN,
           NULL);
    fresh();
    script("coop.test", kSo);
    expect("opener policy: none on an address not trustworthy",
           opened_policy("http://coop.test/", &opened) == WAY_COOP_UNSAFE_NONE && opened, NULL);

    // A redirect's lines are not the page's, either way round.
    fresh();
    script("127.0.0.1", "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.2/\r\n"
                        "Cross-Origin-Opener-Policy: same-origin\r\nContent-Length: 0\r\n\r\n");
    script("127.0.0.2", kNone);
    expect("opener policy: a redirect followed is not read",
           opened_policy("http://127.0.0.1/", &opened) == WAY_COOP_UNSAFE_NONE && opened, NULL);
    fresh();
    script("127.0.0.1", "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.2/\r\nContent-Length: 0\r\n\r\n");
    script("127.0.0.2", kSo);
    expect("opener policy: the head after a redirect",
           opened_policy("http://127.0.0.1/", &opened) == WAY_COOP_SAME_ORIGIN, NULL);
    fresh();
    script("127.0.0.1", "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.2/\r\n"
                        "Cross-Origin-Opener-Policy: same-origin-allow-popups\r\nContent-Length: 0\r\n\r\n");
    script("127.0.0.2", kSo);
    expect("opener policy: the redirect's lines emptied, the final's taken",
           opened_policy("http://127.0.0.1/", &opened) == WAY_COOP_SAME_ORIGIN, NULL);

    // A redirect with no Location is the page shown, and its lines are.
    fresh();
    script("127.0.0.1", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\n"
                        "Cross-Origin-Opener-Policy: same-origin-allow-popups\r\nContent-Length: 2\r\n\r\nhi");
    expect("opener policy: a redirect shown is read",
           opened_policy("http://127.0.0.1/", &opened) == WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS, NULL);

    // Two lines are one list, which is no policy.
    fresh();
    script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
                        "Cross-Origin-Opener-Policy: same-origin\r\nCross-Origin-Opener-Policy: same-origin\r\n"
                        "Content-Length: 2\r\n\r\nhi");
    expect("opener policy: two lines", opened_policy("http://127.0.0.1/", &opened) == WAY_COOP_UNSAFE_NONE && opened,
           NULL);
}

// A picture asked for by itself is a page for a face that shows pictures,
// its body left unread for the face; for one that does not, it is not a
// page and the sentence says how to keep it.
static void pictures_are_pages_for_a_face_that_shows_them(void)
{
    static const char kPng[] = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 3\r\n\r\nPNG";
    for (int pictures = 0; pictures < 2; pictures++) {
        fresh();
        script("pic.test", kPng);
        way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
        way_leg_t leg = way_leg(&session);
        leg.pictures = pictures != 0 ? "image/png, image/gif" : NULL;
        way_opening_t o;
        os64_fetch_status_t why;
        bool opened = way_open(&leg, "http://pic.test/dwm.png", NULL, &o, &why);
        if (pictures) {
            expect("pictures: a picture is a page for a face that shows them",
                   opened && o.head.body == WAY_BODY_IMAGE, leg.status);
            if (opened)
                os64_fetch_close(o.fetch);
        } else {
            expect("pictures: a picture is not a page for a face that shows none",
                   !opened && strstr(leg.status, "that is image/png, not a page") != NULL, leg.status);
        }
    }
    // A kind the face does not name is a file to save even for a face that
    // shows pictures: a page of it would be a broken picture.
    fresh();
    script("pic.test", "HTTP/1.1 200 OK\r\nContent-Type: image/webp\r\nContent-Length: 3\r\n\r\nWEB");
    static way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
    way_leg_t leg = way_leg(&session);
    leg.pictures = "image/png, image/gif";
    way_opening_t o;
    os64_fetch_status_t why;
    bool opened = way_open(&leg, "http://pic.test/a.webp", NULL, &o, &why);
    static const char kList[] = "image/png, image/x-portable-pixmap;q=0.5,image/gif";
    expect("pictures: a type is the face's when its list names it whole, parameters aside",
           way_accept_names(kList, "image/png") && way_accept_names(kList, "image/x-portable-pixmap") &&
               way_accept_names(kList, "image/gif") && !way_accept_names(kList, "image/webp") &&
               !way_accept_names(kList, "image/pn") && !way_accept_names(kList, "q=0.5") &&
               !way_accept_names(kList, "") && !way_accept_names(NULL, "image/png"),
           NULL);
    // A GET asks for the leg's pictures after its pages, at half the weight;
    // a POST does not, since its reply is never shown as a picture.
    for (int post = 0; post < 2; post++) {
        fresh();
        script("pic.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nok");
        static way_session_t ask_session = {.name="fixture", .agent="fixture", .accept="text/html"};
        way_leg_t ask_leg = way_leg(&ask_session);
        ask_leg.pictures = "image/png, image/gif";
        os64_page_request_t request = {.method = OS64_PAGE_METHOD_POST, .body = "a=1", .body_len = 3,
                                       .content_type = "application/x-www-form-urlencoded"};
        way_opening_t ao;
        os64_fetch_status_t awhy;
        bool aopened = way_open(&ask_leg, "http://pic.test/form", post ? &request : NULL, &ao, &awhy);
        if (aopened) {
            expect("head: a page over plain http did not arrive encrypted", !ao.head.encrypted, NULL);
            os64_fetch_close(ao.fetch);
        }
        bool asked = false, pages_only = false;
        for (int k = 0; k < 8; k++) {
            asked |= strstr(s_last_request[k], "Accept: text/html, image/png;q=0.5, image/gif;q=0.5\r\n") != NULL;
            pages_only |= strstr(s_last_request[k], "Accept: text/html\r\n") != NULL;
        }
        expect(post ? "pictures: a POST asks for pages only" : "pictures: a GET asks for the pictures after the pages",
               aopened && (post ? pages_only && !asked : asked && !pages_only), ask_leg.status);
    }
    {
        // A page's script reads and sets Secure cookies only when its page
        // ARRIVED encrypted: an https address through a plain proxy did not.
        fresh();
        way_jar_t *jar = way_jar_new();
        os64_url_t site;
        os64_url_parse("https://s.test/", &site);
        way_jar_hear(jar, &site, true, "token=secret; Secure", 20, 100);
        char got[64];
        bool whole;
        way_script_cookies(jar, "https://s.test/", false, got, sizeof(got), &whole);
        bool hidden = strcmp(got, "") == 0;
        way_script_cookies(jar, "https://s.test/", true, got, sizeof(got), &whole);
        bool seen = strcmp(got, "token=secret") == 0;
        way_script_cookie(jar, "https://s.test/", false, "forged=1; Secure", 16);
        way_script_cookies(jar, "https://s.test/", true, got, sizeof(got), &whole);
        expect("cookies: a page's script sees and sets Secure cookies only over its own encrypted arrival",
               hidden && seen && strcmp(got, "token=secret") == 0, got);
        // A document at an address of no web scheme (a blob: one of the
        // site's origin, Chrome 159's row C1 in the frames-f3 kit's
        // chrome_f316b.txt) reads none and its write reaches no jar.
        way_jar_hear(jar, &site, true, "plain=1", 7, 100);
        way_script_cookies(jar, "blob:https://s.test/0b", true, got, sizeof(got), &whole);
        bool none = strcmp(got, "") == 0;
        way_script_cookie(jar, "blob:https://s.test/0b", true, "w=blob", 6);
        way_script_cookies(jar, "https://s.test/", true, got, sizeof(got), &whole);
        expect("cookies: a blob: document's script reads none and sets none",
               none && strstr(got, "w=blob") == NULL && strstr(got, "plain=1") != NULL, got);
        way_jar_free(jar);
    }
    {
        // A POST a 303 turns into a GET asks for the pictures from there on.
        fresh();
        script("pic.test", "HTTP/1.1 303 See Other\r\nLocation: /done\r\nContent-Length: 0\r\n\r\n");
        script("pic.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nok");
        static way_session_t hop_session = {.name="fixture", .agent="fixture", .accept="text/html"};
        way_leg_t hop_leg = way_leg(&hop_session);
        hop_leg.pictures = "image/png, image/gif";
        os64_page_request_t request = {.method = OS64_PAGE_METHOD_POST, .body = "a=1", .body_len = 3,
                                       .content_type = "application/x-www-form-urlencoded"};
        way_opening_t ho;
        os64_fetch_status_t hwhy;
        bool hopened = way_open(&hop_leg, "http://pic.test/form", &request, &ho, &hwhy);
        if (hopened)
            os64_fetch_close(ho.fetch);
        bool asked = false;
        for (int k = 0; k < 8; k++)
            asked |= strstr(s_last_request[k], "GET /done") != NULL &&
                     strstr(s_last_request[k], "Accept: text/html, image/png;q=0.5, image/gif;q=0.5\r\n") != NULL;
        expect("pictures: a POST redirected to a GET asks for them on the GET", hopened && asked, hop_leg.status);
    }
    {
        // Navigation Timing's redirectCount: the redirects followed while
        // every one stayed on the asked origin; 0 when none, or one left it.
        static way_session_t r_session = {.name="fixture", .agent="fixture", .accept="text/html"};
        static const char kOk[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nok";
        uint32_t counts[4];
        bool crossed[4];
        for (int c = 0; c < 4; c++) {
            fresh();
            if (c == 0) {
                script("r.test", "HTTP/1.1 302 Found\r\nLocation: /two\r\nContent-Length: 0\r\n\r\n");
                script("r.test", "HTTP/1.1 301 Moved\r\nLocation: http://r.test:80/three\r\nContent-Length: 0\r\n\r\n");
                script("r.test", kOk);
            } else if (c == 1) {
                script("r.test", "HTTP/1.1 302 Found\r\nLocation: http://other.test/x\r\nContent-Length: 0\r\n\r\n");
                script("other.test", "HTTP/1.1 302 Found\r\nLocation: http://r.test/back\r\nContent-Length: 0\r\n\r\n");
                script("r.test", kOk);
            } else if (c == 2) {
                script("r.test", kOk);
            } else {
                // The last 302 names nowhere, so it is not followed: it is
                // the page, and the one redirect before it still counts.
                script("r.test", "HTTP/1.1 302 Found\r\nLocation: /two\r\nContent-Length: 0\r\n\r\n");
                script("r.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nno");
            }
            way_leg_t r_leg = way_leg(&r_session);
            way_opening_t ro;
            os64_fetch_status_t rwhy;
            bool ropened = way_open(&r_leg, "http://r.test/one", NULL, &ro, &rwhy);
            counts[c] = ropened ? ro.head.redirects : 99;
            crossed[c] = ropened && ro.head.crossed;
            if (ropened)
                os64_fetch_close(ro.fetch);
        }
        expect("redirectCount: two redirects on the asked origin, a port spelled out included, count",
               counts[0] == 2, NULL);
        expect("redirectCount: a chain that left the origin, even to come back, counts 0", counts[1] == 0, NULL);
        expect("redirectCount: no redirect counts 0", counts[2] == 0, NULL);
        expect("crossed: only the chain that left the origin did", !crossed[0] && crossed[1] && !crossed[2] && !crossed[3],
               NULL);
        expect("redirectCount: a last redirect that was not followed leaves the count of those that were",
               counts[3] == 1, NULL);
    }
    {
        char out[40];
        expect("accept: a picture type that would not fit is left off whole",
               strcmp(way_accept_compose("text/html", "image/png, image/x-portable-pixmap", out, sizeof(out)),
                      "text/html, image/png;q=0.5") == 0, out);
        static char long_pages[600];
        memset(long_pages, 'a', sizeof(long_pages) - 1);
        expect("accept: a page list that does not fit is never cut",
               way_accept_compose(long_pages, "image/png", out, sizeof(out)) == NULL, NULL);
        fresh();
        script("pic.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nok");
        static way_session_t long_session = {.name="fixture", .agent="fixture"};
        long_session.accept = long_pages;
        way_leg_t long_leg = way_leg(&long_session);
        long_leg.pictures = "image/png";
        way_opening_t lo;
        os64_fetch_status_t lwhy;
        bool lopened = way_open(&long_leg, "http://pic.test/", NULL, &lo, &lwhy);
        if (lopened)
            os64_fetch_close(lo.fetch);
        expect("accept: a page list longer than libfetch sends is refused, not cut",
               !lopened && strstr(long_leg.status, "longer than this will send") != NULL, long_leg.status);
        expect("accept: a picture's own parameters give way to the half weight",
               strcmp(way_accept_compose(NULL, "image/png;q=0.9", out, sizeof(out)), "image/png;q=0.5") == 0, out);
    }
    {
        fresh();
        script("pic.test", "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 3\r\n\r\nPNG");
        static way_session_t whole_session = {.name="fixture", .agent="fixture", .accept="text/html"};
        way_leg_t whole_leg = way_leg(&whole_session);
        whole_leg.pictures = "image/png";
        way_page_t page = {0};
        os64_fetch_status_t whole_why;
        bool loaded = way_load(&whole_leg, "http://pic.test/dwm.png", NULL, &page, &whole_why);
        expect("pictures: the whole-page load never reads a picture as a page",
               !loaded && page.text == NULL && strstr(whole_leg.status, "that is image/png, not a page") != NULL &&
                   whole_leg.pictures != NULL,
               whole_leg.status);
        if (loaded)
            way_page_clear(&page);
    }
    expect("pictures: one the face does not name is still a file to save",
           !opened && strstr(leg.status, "that is image/webp, not a page") != NULL, leg.status);
    if (opened)
        os64_fetch_close(o.fetch);
}

static void pieces_make_the_same_page(void)
{
    static const char *const replies[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 114\r\n\r\n"
        "<!doctype html><title>t</title><noscript><input id=f></noscript>"
        "<script>var a=1;</script><p>one<a href=/x>x</a> two</p>",
        "HTTP/1.1 404 Nope\r\nContent-Type: text/plain\r\nContent-Length: 11\r\n\r\n"
        "\xEF\xBB\xBF" "found not",
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 7\r\n\r\n"
        "{\"a\":1}",
        "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 3\r\n\r\nPNG",
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 500\r\n\r\n<p>cut",
        NULL,                           // a body past 64 KB, made below
    };
    static char big[70000 + 128];
    {
        int header = snprintf(big, sizeof(big), "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
                              "Content-Length: 70000\r\n\r\n<p>");
        memset(big + header, 'y', 70000 - 3);
        big[header + 70000 - 3] = '\0';
    }
    for (size_t r = 0; r < sizeof(replies) / sizeof(replies[0]); r++) {
        const char *reply = replies[r] != NULL ? replies[r] : big;
        for (int scripting = 0; scripting < 2; scripting++) {
            fresh();
            script("pieces.test", reply);
            script("pieces.test", reply);
            way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
            way_leg_t leg = way_leg(&session);
            leg.scripting = scripting != 0;
            way_page_t whole = {0}, hand = {0};
            os64_fetch_status_t why_whole, why_hand;
            char status[WAY_SENTENCE_MAX];
            bool loaded = way_load(&leg, "http://pieces.test/p", NULL, &whole, &why_whole);
            bool loaded_hand = by_hand("http://pieces.test/p", scripting != 0, &hand, &why_hand,
                                       status, sizeof(status));
            char name[96];
            snprintf(name, sizeof(name), "pieces: reply %zu, scripting %d", r, scripting);
            expect(name, loaded == loaded_hand && why_whole == why_hand, "loaded or why differ");
            // Both paths share the judgement, so the harness also says what
            // the judgement must be: text and JSON are pages, a PNG is not,
            // and a page's address is the one the head named.
            expect(name, loaded == (r != 3), "page or not a page");
            if (loaded)
                expect(name, strcmp(hand.url, "http://pieces.test/p") == 0, hand.url);
            if (replies[r] != NULL) {
                expect(name, strcmp(leg.status, status) == 0, status);
            } else {
                // Past 64 KB both say how far they have got; the count is the
                // fetch's at the read that crossed, which depends on how the
                // transport cut the body, so only the sentence is held.
                expect(name, strncmp(leg.status, " reading 6", 10) == 0 &&
                       strstr(leg.status, " KB of http://pieces.test/p") != NULL, leg.status);
                expect(name, strncmp(status, " reading 6", 10) == 0, status);
            }
            if (loaded && loaded_hand) {
                char a[4096], b[4096];
                size_t na = spelled(whole.doc, a, sizeof(a)), nb = spelled(hand.doc, b, sizeof(b));
                expect(name, na == nb && (na == 0 || strcmp(a, b) == 0), "trees differ");
                expect(name, strcmp(whole.note, hand.note) == 0, hand.note);
                expect(name, strcmp(whole.url, hand.url) == 0 && whole.posted == hand.posted,
                       "address or method differ");
                expect(name, whole.textlen == hand.textlen && whole.text_utf8 == hand.text_utf8 &&
                       (whole.textlen == 0 || memcmp(whole.text, hand.text, whole.textlen) == 0),
                       "text differs");
                expect(name, (whole.model == NULL) == (hand.model == NULL) &&
                       (whole.model == NULL || os64_page_nlinks(whole.model) == os64_page_nlinks(hand.model)),
                       "models differ");
            }
            way_page_clear(&whole);
            way_page_clear(&hand);
        }
    }
    // A head that never comes: the same why and the same sentence.
    fresh();
    script("pieces.test", NULL);
    script("pieces.test", NULL);
    way_session_t session = {.name="fixture", .agent="fixture", .accept="text/html"};
    way_leg_t leg = way_leg(&session);
    way_page_t whole = {0}, hand = {0};
    os64_fetch_status_t why_whole, why_hand;
    char status[WAY_SENTENCE_MAX];
    bool loaded = way_load(&leg, "http://pieces.test/p", NULL, &whole, &why_whole);
    bool loaded_hand = by_hand("http://pieces.test/p", false, &hand, &why_hand, status, sizeof(status));
    expect("pieces: a refused dial", !loaded && !loaded_hand && why_whole == why_hand &&
           why_whole == OS64_FETCH_DIAL_FAILED && strcmp(leg.status, status) == 0, status);
}

// ── Who is asking, on the wire ──────────────────────────────────────────

static const way_identity_t kWho = {.hints = "sec-ch-ua: \"Fixture\";v=\"1\"\r\n", .language = "en-US,en;q=0.9"};

// A whole body through hooks that describe the script at `url`, asked for
// by a page's script element or by a worker's importScripts.
static bool whole_script(const char *url, bool from_worker, way_whole_t *out)
{
    way_hooks_t hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    hooks.cache = s_cache;
    hooks.identity = &kWho;
    way_origin_t o;
    way_origin_of("http://127.0.0.1/w.js", 0, &o);
    way_metadata_request(&hooks.metadata, &o, WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    hooks.metadata.from_worker = from_worker;
    os64_fetch_options_t opt;
    memset(&opt, 0, sizeof(opt));
    return way_fetch_whole(&hooks, url, &opt, 1 << 20, out);
}

// A whole body through hooks that describe a picture asked for by the page
// at `page`.
static bool whole_picture(const char *page, const char *url, way_whole_t *out)
{
    way_hooks_t hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    hooks.cache = s_cache;
    hooks.identity = &kWho;
    way_origin_t o;
    way_origin_of(page, 0, &o);
    way_metadata_request(&hooks.metadata, &o, WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    os64_fetch_options_t opt;
    memset(&opt, 0, sizeof(opt));
    return way_fetch_whole(&hooks, url, &opt, 1 << 20, out);
}

static bool has(const char *request, const char *line)
{
    return strstr(request, line) != NULL;
}

static void who_is_asking(void)
{
    // An address given to the browser, http and then https by redirect:
    // the plain-http hop hears only what goes anywhere, the trustworthy hop
    // all of it, still the browser's own (none) and a person's.
    fresh();
    script("a.test", "HTTP/1.1 301 Moved Permanently\r\nLocation: http://127.0.0.1/\r\nContent-Length: 0\r\n\r\n");
    script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi");
    way_session_t session = {.name = "fixture", .agent = "fixture", .identity = &kWho, .accept = "text/html"};
    way_leg_t leg = way_leg(&session);
    way_page_t page = {0};
    os64_fetch_status_t why;
    expect("who: the load", way_load(&leg, "http://a.test/", NULL, &page, &why), leg.status);
    way_page_clear(&page);
    const char *plain = s_last_request[0], *trusted = s_last_request[1];
    expect("who: plain http hears the navigation's upgrade and the language",
           has(plain, "Upgrade-Insecure-Requests: 1\r\n") && has(plain, "Accept-Language: en-US,en;q=0.9\r\n"), plain);
    expect("who: plain http hears no Fetch Metadata and no hints",
           !has(plain, "Sec-Fetch-") && !has(plain, "sec-ch-ua"), plain);
    expect("who: the trustworthy hop hears all of it",
           has(trusted, "sec-ch-ua: \"Fixture\";v=\"1\"\r\nUpgrade-Insecure-Requests: 1\r\nSec-Fetch-Site: none\r\n"
                        "Sec-Fetch-Mode: navigate\r\nSec-Fetch-User: ?1\r\nSec-Fetch-Dest: document\r\n"
                        "Accept-Language: en-US,en;q=0.9\r\n"), trusted);

    // A page's own navigation: its site, and nobody's.
    fresh();
    script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi");
    leg = way_leg(&session);
    way_origin_t from;
    way_origin_of("http://127.0.0.1/page", 0, &from);
    way_metadata_navigation(&leg.metadata, WAY_BY_PAGE, &from);
    expect("who: a page's load", way_load(&leg, "http://127.0.0.1/next", NULL, &page, &why), leg.status);
    way_page_clear(&page);
    expect("who: a page's navigation is same-origin and nobody's",
           has(s_last_request[0], "Sec-Fetch-Site: same-origin\r\n") && !has(s_last_request[0], "Sec-Fetch-User"),
           s_last_request[0]);

    // A face's own fetch: what the hooks describe, no upgrade.
    fresh();
    script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nPNG");
    way_whole_t w;
    expect("who: a picture", whole_picture("http://127.0.0.1/page", "http://127.0.0.1/i.png", &w), NULL);
    free(w.bytes);
    expect("who: a picture's lines",
           has(s_last_request[0], "sec-ch-ua: \"Fixture\";v=\"1\"\r\nSec-Fetch-Site: same-origin\r\n"
                                  "Sec-Fetch-Mode: no-cors\r\nSec-Fetch-Dest: image\r\nAccept-Language: en-US,en;q=0.9\r\n") &&
           !has(s_last_request[0], "Upgrade-Insecure-Requests"), s_last_request[0]);

    // THE COOKIES KEEP THEIR ROOM. A cookie of most of a kilobyte goes
    // whole beside the identity lines, and an identity past
    // WAY_IDENTITY_MAX goes without its lines rather than crowd the
    // cookies out or refuse the hop.
    {
        char cookie[1001];
        memset(cookie, 'c', sizeof(cookie) - 1);
        memcpy(cookie, "big=", 4);
        cookie[sizeof(cookie) - 1] = '\0';
        os64_url_t site;
        os64_url_parse("http://127.0.0.1/", &site);
        way_jar_hear(s_jar, &site, false, cookie, strlen(cookie), s_clock);
        static char huge_hints[WAY_IDENTITY_MAX + 64];
        memset(huge_hints, 0, sizeof(huge_hints));
        strcpy(huge_hints, "sec-ch-ua: \"");
        memset(huge_hints + strlen(huge_hints), 'x', WAY_IDENTITY_MAX);
        strcat(huge_hints, "\"\r\n");
        const way_identity_t huge = {.hints = huge_hints, .language = "en"};
        for (int i = 0; i < 2; i++) {
            fresh();
            script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nPNG");
            way_hooks_t hooks;
            memset(&hooks, 0, sizeof(hooks));
            hooks.jar = s_jar;
            hooks.identity = i == 0 ? &kWho : &huge;
            way_origin_t o;
            way_origin_of("http://127.0.0.1/page", 0, &o);
            way_metadata_request(&hooks.metadata, &o, WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
            os64_fetch_options_t opt;
            memset(&opt, 0, sizeof(opt));
            way_whole_t got;
            bool ok = way_fetch_whole(&hooks, "http://127.0.0.1/i.png", &opt, 1 << 20, &got);
            free(got.bytes);
            expect(i == 0 ? "who: a kilobyte's cookie goes whole beside the identity lines"
                          : "who: an identity past its room goes without its lines, the cookie whole",
                   ok && has(s_last_request[0], cookie) &&
                       (i == 0 ? has(s_last_request[0], "Sec-Fetch-Dest: image\r\n")
                               : !has(s_last_request[0], "sec-ch-ua") && !has(s_last_request[0], "Sec-Fetch-")),
                   s_last_request[0]);
        }
        way_jar_free(s_jar);
        s_jar = way_jar_new();
    }

    // Asked again after another resource's 304: the URL list starts again,
    // so the hop that went elsewhere does not make the new ask cross-site.
    fresh();
    script("127.0.0.1", kOld);
    script("127.0.0.1", "HTTP/1.1 301 Moved Permanently\r\nLocation: http://127.0.0.2/y\r\nContent-Length: 0\r\n\r\n");
    script("127.0.0.2", "HTTP/1.1 304 Not Modified\r\n\r\n");
    script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nTHEM");
    (void)whole_picture("http://127.0.0.1/page", "http://127.0.0.1/x", &w);
    free(w.bytes);
    expect("who: the other resource's 304 asked again",
           whole_picture("http://127.0.0.1/page", "http://127.0.0.1/x", &w) && body_is(&w, "THEM"), NULL);
    free(w.bytes);
    expect("who: the redirect's hop was cross-site", has(s_last_request[1], "Sec-Fetch-Site: cross-site\r\n"),
           s_last_request[1]);
    expect("who: asked again, same-origin again", has(s_last_request[0], "Sec-Fetch-Site: same-origin\r\n"),
           s_last_request[0]);

    // A worker's import sends no client hints on the hop a redirect takes
    // to another host, nor when it is asked again after that host's 304;
    // the same script asked for by a page sends them on both. Each address
    // is a loopback one, so trustworthy: what leaves them off is who asks.
    for (int worker = 0; worker < 2; worker++) {
        fresh();
        script("127.0.0.1", kOld);
        script("127.0.0.1",
               "HTTP/1.1 301 Moved Permanently\r\nLocation: http://127.0.0.2/y\r\nContent-Length: 0\r\n\r\n");
        script("127.0.0.2", "HTTP/1.1 304 Not Modified\r\n\r\n");
        script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nTHEM");
        expect("who: a script", whole_script("http://127.0.0.1/x.js", worker != 0, &w), NULL);
        free(w.bytes);
        expect(worker ? "who: a worker's import has no hints" : "who: a page's script has the hints",
               has(s_last_request[0], "Sec-Fetch-Dest: script\r\n") && has(s_last_request[0], "sec-ch-ua") == !worker,
               s_last_request[0]);
        expect("who: the script asked again", whole_script("http://127.0.0.1/x.js", worker != 0, &w) &&
               body_is(&w, "THEM"), NULL);
        free(w.bytes);
        expect(worker ? "who: a worker's import has none on the hop that leaves"
                      : "who: a page's script has them on the hop that leaves",
               has(s_last_request[1], "Sec-Fetch-Site: cross-site\r\n") && has(s_last_request[1], "sec-ch-ua") == !worker,
               s_last_request[1]);
        expect(worker ? "who: nor asked again after the 304" : "who: and asked again after the 304",
               has(s_last_request[0], "Sec-Fetch-Site: same-origin\r\n") &&
                   has(s_last_request[0], "sec-ch-ua") == !worker, s_last_request[0]);
    }
}

// ── How it asks: the preset's Accept, order and Connection line ─────────

static const way_identity_t kAsks = {
    .language = "en", .keep_alive = true,
    .accept = {[WAY_DEST_DOCUMENT] = "text/html,*/*;q=0.8", [WAY_DEST_IMAGE] = "image/png,*/*;q=0.5"},
    .order = {[WAY_ORDER_NAVIGATE] = "Connection, Accept, User-Agent",
              [WAY_ORDER_NO_CORS] = "Accept-Language, Accept, Connection"},
};

static void how_it_asks(void)
{
    // A navigation: the preset's list in place of the face's, its pictures
    // included, on a GET and on a form's POST; its order; its Connection.
    for (int post = 0; post < 2; post++) {
        fresh();
        script("a.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi");
        way_session_t session = {.name = "fixture", .agent = "fixture", .identity = &kAsks, .accept = "text/html"};
        way_leg_t leg = way_leg(&session);
        leg.pictures = "image/png, image/gif";
        os64_page_request_t form = {.method = OS64_PAGE_METHOD_POST, .body = "a=1",
                                    .body_len = 3, .content_type = "application/x-www-form-urlencoded"};
        way_page_t page = {0};
        os64_fetch_status_t why;
        expect("asks: the load", way_load(&leg, "http://a.test/", post ? &form : NULL, &page, &why), leg.status);
        way_page_clear(&page);
        const char *r = s_last_request[0];
        expect(post ? "asks: a form's POST, in the preset's order and with its list"
                    : "asks: a navigation, in the preset's order and with its list",
               strstr(r, post ? "POST / HTTP/1.1\r\nHost: a.test\r\n" : "GET / HTTP/1.1\r\nHost: a.test\r\n") == r &&
                   has(r, "\r\nHost: a.test\r\nConnection: keep-alive\r\nAccept: text/html,*/*;q=0.8\r\n"
                          "User-Agent: fixture\r\nAccept-Encoding: gzip, identity\r\n") &&
                   !has(r, "image/png"), r);
    }
    // A face's own fetch: the preset's list for its destination, over the
    // caller's, and the order for a no-cors request.
    fresh();
    script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nPNG");
    way_hooks_t hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.identity = &kAsks;
    way_origin_t o;
    way_origin_of("http://127.0.0.1/page", 0, &o);
    way_metadata_request(&hooks.metadata, &o, WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    os64_fetch_options_t opt;
    memset(&opt, 0, sizeof(opt));
    opt.accept = "image/gif";
    way_whole_t w;
    expect("asks: a picture", way_fetch_whole(&hooks, "http://127.0.0.1/i.png", &opt, 1 << 20, &w), NULL);
    free(w.bytes);
    expect("asks: a picture, in the preset's order and with its list",
           has(s_last_request[0], "\r\nHost: 127.0.0.1\r\nAccept-Language: en\r\nAccept: image/png,*/*;q=0.5\r\n"
                                  "Connection: keep-alive\r\nAccept-Encoding: gzip, identity\r\n"), s_last_request[0]);
    // ...and one the preset names no list for keeps the caller's.
    fresh();
    script("127.0.0.1", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nCSS");
    way_metadata_request(&hooks.metadata, &o, WAY_DEST_STYLE, WAY_MODE_NO_CORS);
    memset(&opt, 0, sizeof(opt));
    opt.accept = "text/css";
    expect("asks: a sheet", way_fetch_whole(&hooks, "http://127.0.0.1/s.css", &opt, 1 << 20, &w), NULL);
    free(w.bytes);
    expect("asks: a sheet with no preset list keeps the caller's", has(s_last_request[0], "Accept: text/css\r\n"),
           s_last_request[0]);
    // No preset: the face's list, libfetch's order, no Connection line.
    fresh();
    script("a.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi");
    way_session_t plain = {.name = "fixture", .agent = "fixture", .accept = "text/html"};
    way_leg_t leg = way_leg(&plain);
    way_page_t page = {0};
    os64_fetch_status_t why;
    expect("asks: a costume's load", way_load(&leg, "http://a.test/", NULL, &page, &why), leg.status);
    way_page_clear(&page);
    expect("asks: a costume says what libfetch says, in its order",
           has(s_last_request[0], "\r\nHost: a.test\r\nUser-Agent: fixture\r\nAccept: text/html\r\n") &&
               !has(s_last_request[0], "Connection"), s_last_request[0]);
}

static way_leg_t frame_leg(way_session_t *session, const char *parent);

// What a case's hops asked, one after another: "METHOD host Origin", "-"
// for none, " fresh" for the preset's Cache-Control.
static const char *hops_asked(void)
{
    static char out[1024];
    size_t n = 0;
    out[0] = '\0';
    for (int i = 0; i < s_dials && i < 8; i++) {
        const char *r = s_dial_request[i], *host = strstr(r, "\r\nHost: "), *origin = strstr(r, "\r\nOrigin: ");
        host = host != NULL ? host + 8 : "?";
        n += (size_t)snprintf(out + n, sizeof(out) - n, "%s%.*s %.*s ", n ? ", " : "", (int)strcspn(r, " "), r,
                              (int)strcspn(host, "\r"), host);
        n += (size_t)snprintf(out + n, sizeof(out) - n, "%.*s%s", origin != NULL ? (int)strcspn(origin + 10, "\r") : 1,
                              origin != NULL ? origin + 10 : "-",
                              strstr(r, "\r\nCache-Control: max-age=0\r\n") != NULL ? " fresh" : "");
    }
    return out;
}

#define SENDS_ON(code, where) "HTTP/1.1 " code " On\r\nLocation: " where "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"
#define LANDS "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\nContent-Length: 2\r\n\r\nhi"

// THE Origin A FORM'S POST CARRIES, hop by hop (ORIGIN.md § 11): the
// document's while the load stays on the origin asked for, `null` from the
// first hop off it, and none on a GET, the one a 301, 302 or 303 makes of
// the POST too. The rows are Chrome 159's (the kit's origin_c1). The
// preset's Cache-Control goes on every hop of what began as a POST.
static void a_posts_origin(void)
{
#define NEAR "http://near.test"
#define FAR  "http://far.test"
    static const way_identity_t chromish = {.language = "en", .fresh_cache_control = "max-age=0"};
    static const struct { const char *name, *url; struct { const char *host, *reply; } hops[4]; const char *want; } rows[] = {
        {"to its own host", NEAR "/s", {{"near.test", LANDS}}, "POST near.test " NEAR " fresh"},
        {"to another site", FAR "/s", {{"far.test", LANDS}}, "POST far.test " NEAR " fresh"},
        {"to a sibling", "http://www.near.test/s", {{"www.near.test", LANDS}}, "POST www.near.test " NEAR " fresh"},
#define MADE_A_GET(code) \
        {code " to its own host", NEAR "/s", {{"near.test", SENDS_ON(code, "/t")}, {"near.test", LANDS}}, \
         "POST near.test " NEAR " fresh, GET near.test - fresh"}, \
        {code " to another site", NEAR "/s", {{"near.test", SENDS_ON(code, FAR "/t")}, {"far.test", LANDS}}, \
         "POST near.test " NEAR " fresh, GET far.test - fresh"}, \
        {code " from another site and back", FAR "/s", {{"far.test", SENDS_ON(code, NEAR "/t")}, {"near.test", LANDS}}, \
         "POST far.test " NEAR " fresh, GET near.test - fresh"}
        MADE_A_GET("301"), MADE_A_GET("302"), MADE_A_GET("303"),
#define STAYS_A_POST(code) \
        {code " to its own host", NEAR "/s", {{"near.test", SENDS_ON(code, "/t")}, {"near.test", LANDS}}, \
         "POST near.test " NEAR " fresh, POST near.test " NEAR " fresh"}, \
        {code " to another site", NEAR "/s", {{"near.test", SENDS_ON(code, FAR "/t")}, {"far.test", LANDS}}, \
         "POST near.test " NEAR " fresh, POST far.test null fresh"}, \
        {code " to a sibling", NEAR "/s", \
         {{"near.test", SENDS_ON(code, "http://www.near.test/t")}, {"www.near.test", LANDS}}, \
         "POST near.test " NEAR " fresh, POST www.near.test null fresh"}, \
        {code " from a sibling to its own host", "http://www.near.test/s", \
         {{"www.near.test", SENDS_ON(code, NEAR "/t")}, {"near.test", LANDS}}, \
         "POST www.near.test " NEAR " fresh, POST near.test null fresh"}, \
        {code " at another site, staying there", FAR "/s", {{"far.test", SENDS_ON(code, "/t")}, {"far.test", LANDS}}, \
         "POST far.test " NEAR " fresh, POST far.test " NEAR " fresh"}, \
        {code " from another site and back", FAR "/s", {{"far.test", SENDS_ON(code, NEAR "/t")}, {"near.test", LANDS}}, \
         "POST far.test " NEAR " fresh, POST near.test null fresh"}, \
        {code " away and back to where it was asked", NEAR "/s", \
         {{"near.test", SENDS_ON(code, FAR "/t")}, {"far.test", SENDS_ON(code, NEAR "/u")}, {"near.test", LANDS}}, \
         "POST near.test " NEAR " fresh, POST far.test null fresh, POST near.test null fresh"}, \
        {code " away, then a 303 back", NEAR "/s", \
         {{"near.test", SENDS_ON(code, FAR "/t")}, {"far.test", SENDS_ON("303", NEAR "/u")}, {"near.test", LANDS}}, \
         "POST near.test " NEAR " fresh, POST far.test null fresh, GET near.test - fresh"}
        STAYS_A_POST("307"), STAYS_A_POST("308"),
    };
    static way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html"};
    way_origin_t near, sandboxed;
    way_origin_of(NEAR "/form", 0, &near);
    way_origin_of("data:text/html,", 7, &sandboxed);
    os64_page_request_t form = {.method = OS64_PAGE_METHOD_POST, .body = "a=1", .body_len = 3,
                                .content_type = "application/x-www-form-urlencoded"};
    way_page_t page = {0};
    os64_fetch_status_t why;
    char name[160];
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
        for (int frame = 0; frame < 2; frame++) {
            fresh();
            for (size_t h = 0; h < 4 && rows[i].hops[h].host != NULL; h++)
                script(rows[i].hops[h].host, rows[i].hops[h].reply);
            way_leg_t leg = frame ? frame_leg(&session, NEAR "/form") : way_leg(&session);
            leg.identity = &chromish;
            if (!frame)
                way_metadata_navigation(&leg.metadata, WAY_BY_PAGE, &near);
            bool loaded = way_load(&leg, rows[i].url, &form, &page, &why);
            way_page_clear(&page);
            snprintf(name, sizeof(name), "origin: a %s's POST, %s", frame ? "frame" : "page", rows[i].name);
            const char *asked = loaded ? hops_asked() : leg.status;
            expect(name, strcmp(asked, rows[i].want) == 0, asked);
        }
    // Who asked, on one hop.
    static const struct { const char *name; int by; bool get, plain; const char *want; } askers[] = {
        {"a person's press", 0, false, false, "POST near.test " NEAR " fresh"},
        {"an opaque document", 1, false, false, "POST near.test null fresh"},
        {"nobody's document", 2, false, false, "POST near.test - fresh"},
        {"a GET form", 0, true, false, "GET near.test -"},
        {"a preset with no line of its own", 0, false, true, "POST near.test " NEAR},
    };
    for (size_t i = 0; i < sizeof(askers) / sizeof(askers[0]); i++) {
        fresh();
        script("near.test", LANDS);
        way_leg_t leg = way_leg(&session);
        leg.identity = askers[i].plain ? NULL : &chromish;
        if (askers[i].by != 2)
            way_metadata_navigation(&leg.metadata, WAY_BY_PERSON, askers[i].by ? &sandboxed : &near);
        // What an earlier load of the leg left does not reach this one.
        leg.metadata.posted = askers[i].get;
        os64_page_request_t get = {.method = OS64_PAGE_METHOD_GET};
        bool loaded = way_load(&leg, NEAR "/s", askers[i].get ? &get : &form, &page, &why);
        way_page_clear(&page);
        snprintf(name, sizeof(name), "origin: %s", askers[i].name);
        const char *asked = loaded ? hops_asked() : leg.status;
        expect(name, strcmp(asked, askers[i].want) == 0, asked);
    }
    // Under what policy: the asker's, whatever word a redirect says (Chrome
    // 159, the kit's rs307).
    static const struct { const char *name; way_policy_t policy; const char *url;
                          struct { const char *host, *reply; } hops[3]; const char *want; } hides[] = {
        {"no-referrer, to its own host", WAY_POLICY_NO_REFERRER, NEAR "/s", {{"near.test", LANDS}},
         "POST near.test null fresh"},
        {"no-referrer, to another site", WAY_POLICY_NO_REFERRER, FAR "/s", {{"far.test", LANDS}},
         "POST far.test null fresh"},
        {"same-origin, to its own host", WAY_POLICY_SAME_ORIGIN, NEAR "/s", {{"near.test", LANDS}},
         "POST near.test " NEAR " fresh"},
        {"same-origin, to another site", WAY_POLICY_SAME_ORIGIN, FAR "/s", {{"far.test", LANDS}},
         "POST far.test null fresh"},
        {"unsafe-url, to another site", WAY_POLICY_UNSAFE_URL, FAR "/s", {{"far.test", LANDS}},
         "POST far.test " NEAR " fresh"},
        {"a 307 says no-referrer", WAY_POLICY_UNSAFE_URL, NEAR "/s",
         {{"near.test", "HTTP/1.1 307 On\r\nLocation: /t\r\nReferrer-Policy: no-referrer\r\n"
                        "Connection: close\r\nContent-Length: 0\r\n\r\n"}, {"near.test", LANDS}},
         "POST near.test " NEAR " fresh, POST near.test " NEAR " fresh"},
        {"a 307 says unsafe-url after no-referrer", WAY_POLICY_NO_REFERRER, NEAR "/s",
         {{"near.test", "HTTP/1.1 307 On\r\nLocation: /t\r\nReferrer-Policy: unsafe-url\r\n"
                        "Connection: close\r\nContent-Length: 0\r\n\r\n"}, {"near.test", LANDS}},
         "POST near.test null fresh, POST near.test null fresh"},
    };
    for (size_t i = 0; i < sizeof(hides) / sizeof(hides[0]); i++) {
        fresh();
        for (size_t h = 0; h < 3 && hides[i].hops[h].host != NULL; h++)
            script(hides[i].hops[h].host, hides[i].hops[h].reply);
        way_leg_t leg = way_leg(&session);
        leg.identity = &chromish;
        leg.policy = hides[i].policy;
        way_metadata_navigation(&leg.metadata, WAY_BY_PAGE, &near);
        bool loaded = way_load(&leg, hides[i].url, &form, &page, &why);
        way_page_clear(&page);
        snprintf(name, sizeof(name), "origin: under %s", hides[i].name);
        const char *asked = loaded ? hops_asked() : leg.status;
        expect(name, strcmp(asked, hides[i].want) == 0, asked);
    }
#undef NEAR
#undef FAR
#undef MADE_A_GET
#undef STAYS_A_POST
#undef SENDS_ON
#undef LANDS
}

// THE COOKIES A LOAD LEFT OUT, noted where a face reads them: a page's
// leg (way_open) and a fetch's hooks (way_fetch_whole). A jar of a site's
// 3 KB sends it whole and notes nothing; one of 10 KB sends the newest
// that fit WAY_COOKIE_LINE_MAX, the login among them, and notes how many
// went without, and to which host.
static void cookies_left_out(void)
{
    char value[241], cookie[300];
    memset(value, 'v', sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
    os64_url_t site;
    os64_url_parse("http://crumbs.test/", &site);
    for (int many = 0; many < 2; many++) {
        way_jar_t *jar = way_jar_new();
        for (int i = 0; i < (many ? 40 : 12); i++) {
            snprintf(cookie, sizeof(cookie), "pre%02d=%s; Path=/", i, value);
            way_jar_hear(jar, &site, false, cookie, strlen(cookie), s_clock);
        }
        way_jar_hear(jar, &site, false, "user_session=S; Path=/", 22, s_clock);
        fresh();
        script("crumbs.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 4\r\n\r\n<p>x");
        way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html", .jar = jar};
        way_leg_t leg = way_leg(&session);
        way_opening_t o;
        os64_fetch_status_t why;
        bool opened = way_open(&leg, "http://crumbs.test/", NULL, &o, &why);
        if (opened)
            os64_fetch_close(o.fetch);
        expect(many ? "left out: a page's leg notes what its hop left out, and for whom"
                    : "left out: a page's 3 KB go whole, and its leg notes nothing",
               opened && has(s_last_request[0], "user_session=S") &&
                   leg.cookies_short.left == (many ? 8 : 0) &&
                   strcmp(leg.cookies_short.host, many ? "crumbs.test" : "") == 0,
               leg.cookies_short.host);
        fresh();
        script("crumbs.test", "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nPNG");
        way_hooks_t hooks;
        memset(&hooks, 0, sizeof(hooks));
        hooks.jar = jar;
        os64_fetch_options_t opt;
        memset(&opt, 0, sizeof(opt));
        way_whole_t got;
        bool ok = way_fetch_whole(&hooks, "http://crumbs.test/i.png", &opt, 1 << 20, &got);
        free(got.bytes);
        expect(many ? "left out: a fetch's hooks note it the same" : "left out: and its hooks nothing",
               ok && hooks.cookies_short.left == (many ? 8 : 0), NULL);
        way_jar_free(jar);
    }
}

// A FRAME'S LOAD (way_leg_t.frame): mixed content stopped at the first
// request and at a redirect before it is dialled, the final head's framing
// judged before its body is handed over (a redirect's own lines not
// counted), lines too long or too many read as unread, a file offered to
// save as a page's is, whatever its framing lines say, and the frame's own
// Accept and Fetch Metadata. A page's leg reads no framing.
static way_frame_load_t s_frame;

static way_leg_t frame_leg(way_session_t *session, const char *parent)
{
    memset(&s_frame, 0xA5, sizeof(s_frame));    // way_open sets what it answers
    way_origin_of(parent, 0, &s_frame.chain[0]);
    s_frame.n = 1;
    s_frame.prohibits_mixed = false;
    way_leg_t leg = way_leg(session);
    leg.frame = &s_frame;
    way_metadata_frame(&leg.metadata, &s_frame.chain[0]);
    return leg;
}

// way_open on a frame's leg; a fetch it opens is closed.
static bool frame_open(way_leg_t *leg, const char *url)
{
    way_opening_t o;
    os64_fetch_status_t why;
    bool opened = way_open(leg, url, NULL, &o, &why);
    if (opened)
        os64_fetch_close(o.fetch);
    return opened;
}

#define PAGE_REPLY(lines) "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n" lines "Content-Length: 2\r\n\r\nhi"

static void frames_judged(void)
{
    way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html"};

    // Mixed content at the first request: nothing is dialled.
    fresh();
    way_leg_t leg = frame_leg(&session, "https://a.test/p");
    int dials = s_dials;
    expect("frame: an http frame under https is mixed at once",
           !frame_open(&leg, "http://b.test/f") && s_frame.verdict == WAY_FRAME_MIXED &&
               strcmp(s_frame.at, "http://b.test/f") == 0 && s_dials == dials, leg.status);
    // ...and at a redirect, which is never followed.
    fresh();
    script("127.0.0.1", "HTTP/1.1 302 Found\r\nLocation: http://b.test/f\r\nContent-Length: 0\r\n\r\n");
    script("b.test", PAGE_REPLY(""));
    leg = frame_leg(&session, "https://a.test/p");
    expect("frame: a hop to http under https is mixed, and not followed",
           !frame_open(&leg, "http://127.0.0.1/f") && s_frame.verdict == WAY_FRAME_MIXED &&
               strcmp(s_frame.at, "http://b.test/f") == 0 && peer("b.test")->next == 0 &&
               strstr(leg.status, "encrypted page") != NULL, leg.status);

    // An opaque parent made for an https page (a page its response
    // sandboxes): the chain cannot say it prohibits, the caller does, at the
    // first request and at a redirect; unsaid, the frame goes.
    fresh();
    leg = frame_leg(&session, "data:text/html,x");
    s_frame.prohibits_mixed = true;
    dials = s_dials;
    expect("frame: an http frame under an opaque parent said to prohibit is mixed at once",
           s_frame.chain[0].opaque && !frame_open(&leg, "http://b.test/f") && s_frame.verdict == WAY_FRAME_MIXED &&
               s_dials == dials, leg.status);
    fresh();
    script("127.0.0.1", "HTTP/1.1 302 Found\r\nLocation: http://b.test/f\r\nContent-Length: 0\r\n\r\n");
    script("b.test", PAGE_REPLY(""));
    leg = frame_leg(&session, "data:text/html,x");
    s_frame.prohibits_mixed = true;
    expect("frame: and its hop to http is mixed, and not followed",
           !frame_open(&leg, "http://127.0.0.1/f") && s_frame.verdict == WAY_FRAME_MIXED &&
               peer("b.test")->next == 0, leg.status);
    fresh();
    script("b.test", PAGE_REPLY(""));
    leg = frame_leg(&session, "data:text/html,x");
    expect("frame: unsaid, an opaque parent prohibits nothing",
           frame_open(&leg, "http://b.test/f") && s_frame.verdict == WAY_FRAME_ALLOWED, leg.status);

    // The final head's framing.
    static const struct {
        const char *name, *reply;
        way_frame_verdict_t want;
    } kHeads[] = {
        {"no line: allowed", PAGE_REPLY(""), WAY_FRAME_ALLOWED},
        {"X-Frame-Options: DENY", PAGE_REPLY("X-Frame-Options: DENY\r\n"), WAY_FRAME_XFO_DENY},
        {"SAMEORIGIN across origins", PAGE_REPLY("x-frame-options: sameorigin\r\n"), WAY_FRAME_XFO_SAMEORIGIN},
        {"frame-ancestors 'self' across origins", PAGE_REPLY("Content-Security-Policy: frame-ancestors 'self'\r\n"),
         WAY_FRAME_ANCESTORS},
        {"frame-ancestors naming the parent", PAGE_REPLY("Content-Security-Policy: frame-ancestors http://a.test\r\n"
                                                         "X-Frame-Options: DENY\r\n"), WAY_FRAME_ALLOWED},
        {"a report-only policy is not read", PAGE_REPLY("Content-Security-Policy-Report-Only: frame-ancestors 'none'\r\n"),
         WAY_FRAME_ALLOWED},
        {"policies on two lines", PAGE_REPLY("Content-Security-Policy: default-src *\r\n"
                                             "Content-Security-Policy: frame-ancestors 'none'\r\n"), WAY_FRAME_ANCESTORS},
    };
    for (size_t i = 0; i < sizeof(kHeads) / sizeof(kHeads[0]); i++) {
        fresh();
        script("b.test", kHeads[i].reply);
        leg = frame_leg(&session, "http://a.test/p");
        bool opened = frame_open(&leg, "http://b.test/f");
        char name[160];
        snprintf(name, sizeof(name), "frame: %s", kHeads[i].name);
        bool want_open = kHeads[i].want == WAY_FRAME_ALLOWED;
        expect(name, opened == want_open && s_frame.verdict == kHeads[i].want &&
                         (want_open ? s_frame.at[0] == '\0' : strcmp(s_frame.at, "http://b.test/f") == 0) &&
                         (want_open || strstr(leg.status, way_frame_verdict_name(kHeads[i].want)) != NULL),
               leg.status);
    }
    // A redirect's own lines are not the final head's, either way.
    fresh();
    script("b.test", "HTTP/1.1 302 Found\r\nX-Frame-Options: DENY\r\nLocation: http://c.test/f\r\n"
                     "Content-Length: 0\r\n\r\n");
    script("c.test", PAGE_REPLY(""));
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: a redirect's DENY does not refuse the final page", frame_open(&leg, "http://b.test/f") &&
           s_frame.verdict == WAY_FRAME_ALLOWED && s_frame.lines_len == 0, leg.status);
    fresh();
    script("b.test", "HTTP/1.1 302 Found\r\nLocation: http://c.test/f\r\nContent-Length: 0\r\n\r\n");
    script("c.test", PAGE_REPLY("X-Frame-Options: DENY\r\n"));
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: the final page's DENY refuses it, at its own address",
           !frame_open(&leg, "http://b.test/f") && s_frame.verdict == WAY_FRAME_XFO_DENY &&
               strcmp(s_frame.at, "http://c.test/f") == 0, leg.status);

    // A policy line too long to read, and lines past what the leg keeps.
    static char long_reply[12000], many_reply[40000];
    static char value[9000];
    memset(value, 'x', sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
    snprintf(long_reply, sizeof(long_reply), PAGE_REPLY("Content-Security-Policy: frame-ancestors * %s\r\n"), value);
    fresh();
    script("b.test", long_reply);
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: a policy too long to read is unreadable", !frame_open(&leg, "http://b.test/f") &&
           s_frame.verdict == WAY_FRAME_UNREADABLE, leg.status);
    static char piece[6000];
    memset(piece, 'y', sizeof(piece) - 1);
    piece[sizeof(piece) - 1] = '\0';
    snprintf(many_reply, sizeof(many_reply),
             PAGE_REPLY("Content-Security-Policy: frame-ancestors * %s\r\nContent-Security-Policy: frame-ancestors * %s\r\n"
                        "Content-Security-Policy: frame-ancestors * %s\r\n"), piece, piece, piece);
    fresh();
    script("b.test", many_reply);
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: policy lines past what the leg keeps are unread", !frame_open(&leg, "http://b.test/f") &&
           s_frame.verdict == WAY_FRAME_UNREADABLE && s_frame.lines_len <= sizeof(s_frame.lines) &&
           s_frame.omitted_len == strlen("Content-Security-Policy\r\n"), leg.status);

    // Not a page: a save is offered, and framing is a document's rule, not a
    // file's.
#define FILE_REPLY(lines) "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\n" lines "Content-Length: 2\r\n\r\nPK"
    static const struct { const char *name, *reply; } files[] = {
        {"frame: a reply that is no page offers its save", FILE_REPLY("")},
        {"frame: and does so past X-Frame-Options", FILE_REPLY("X-Frame-Options: DENY\r\n")},
        {"frame: and past frame-ancestors", FILE_REPLY("Content-Security-Policy: frame-ancestors 'none'\r\n")},
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        fresh();
        script("b.test", files[i].reply);
        leg = frame_leg(&session, "http://a.test/p");
        expect(files[i].name, !frame_open(&leg, "http://b.test/f") && s_frame.verdict == WAY_FRAME_ALLOWED &&
               strcmp(leg.offer.url, "http://b.test/f") == 0 && strcmp(leg.offer.type, "application/zip") == 0 &&
               strstr(leg.status, "that is application/zip, not a page") != NULL, leg.status);
    }
    // A 204 or 205 is no file, whatever type it names: a frame may be refused
    // by its framing lines, and with none of those there is nothing to save.
    static const struct { const char *name, *reply; int32_t status; } empties[] = {
        {"a 204", "HTTP/1.1 204 No Content\r\nContent-Type: application/zip\r\n\r\n", 204},
        {"a 205", "HTTP/1.1 205 Reset Content\r\nContent-Type: application/zip\r\nContent-Length: 0\r\n\r\n", 205},
        {"a 204 that forbids framing",
         "HTTP/1.1 204 No Content\r\nContent-Type: application/zip\r\nX-Frame-Options: DENY\r\n\r\n", 0},
        {"a 205 that forbids framing", "HTTP/1.1 205 Reset Content\r\nContent-Type: application/zip\r\n"
         "X-Frame-Options: DENY\r\nContent-Length: 0\r\n\r\n", 0},
    };
    for (size_t i = 0; i < sizeof(empties) / sizeof(empties[0]); i++) {
        fresh();
        script("b.test", empties[i].reply);
        leg = frame_leg(&session, "http://a.test/p");
        char name[120];
        snprintf(name, sizeof(name), "frame: %s of a file's type is no file", empties[i].name);
        expect(name, !frame_open(&leg, "http://b.test/f") && leg.no_content == empties[i].status &&
               leg.offer.url[0] == '\0' && leg.offer.type[0] == '\0' &&
               s_frame.verdict == (empties[i].status != 0 ? WAY_FRAME_ALLOWED : WAY_FRAME_XFO_DENY), leg.status);
    }
    // The offer's size is the file's own, as the final head gives it: not
    // that of a body sent under a coding, nor one made up when none is said.
    static const struct { const char *name, *reply; int64_t length; } sizes[] = {
        {"frame: a file's offer says its size", FILE_REPLY(""), 2},
        {"frame: a body sent under a coding is not the file's size", FILE_REPLY("Content-Encoding: gzip\r\n"), -1},
        {"frame: a head with no length gives no size",
         "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nConnection: close\r\n\r\nPK", -1},
        {"frame: an empty file's size is said",
         "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Length: 0\r\n\r\n", 0},
        {"frame: a page has no offer, and no size of one", PAGE_REPLY(""), -1},
    };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        fresh();
        script("b.test", sizes[i].reply);
        leg = frame_leg(&session, "http://a.test/p");
        leg.offer.length = 77;
        (void)frame_open(&leg, "http://b.test/f");
        expect(sizes[i].name, leg.offer.length == sizes[i].length, leg.status);
    }
    // After a redirect the offer is the address that answered.
    fresh();
    script("a.test", "HTTP/1.1 302 Found\r\nLocation: http://b.test/f\r\nContent-Length: 0\r\n\r\n");
    script("b.test", FILE_REPLY(""));
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: a file after a redirect is offered at the address that answered", !frame_open(&leg, "http://a.test/go") &&
           strcmp(leg.offer.url, "http://b.test/f") == 0, leg.status);
    fresh();
    script("a.test", "HTTP/1.1 302 Found\r\nLocation: http://b.test/f\r\n"
                     "Content-Disposition: attachment; filename=go.txt\r\nContent-Length: 0\r\n\r\n");
    script("b.test", FILE_REPLY(""));
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: and by no name the redirect's own head gave", !frame_open(&leg, "http://a.test/go") &&
           leg.offer.file && leg.offer.disposition[0] == '\0', leg.status);
    // A POST's file has no address to save from: its type alone says so.
    os64_page_request_t sent = {.method = OS64_PAGE_METHOD_POST, .body = "a=1", .body_len = 3,
                                .content_type = "application/x-www-form-urlencoded"};
    way_opening_t post_opening;
    os64_fetch_status_t post_why;
    fresh();
    script("b.test", FILE_REPLY(""));
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: a POST's file is offered at no address, its type said",
           !way_open(&leg, "http://b.test/f", &sent, &post_opening, &post_why) && leg.offer.url[0] == '\0' &&
           strcmp(leg.offer.type, "application/zip") == 0, leg.status);

    // SENT AS AN ATTACHMENT: of a type that is a page, a file all the same,
    // in a frame and in a page's own load, judged before the framing rule.
    // The final head says it, never a redirect's.
#define SENT_REPLY(type, lines) "HTTP/1.1 200 OK\r\n" type lines "Content-Length: 2\r\n\r\nhi"
#define SENT_HTML "Content-Type: text/html\r\n"
#define SENT_GO(lines) "HTTP/1.1 302 Found\r\nLocation: http://b.test/f\r\n" lines "Content-Length: 0\r\n\r\n"
    static char sent_long[WAY_DISPOSITION_MAX + 200];
    int sent_at = snprintf(sent_long, sizeof(sent_long),
                           "HTTP/1.1 200 OK\r\n" SENT_HTML "Content-Disposition: attachment; filename=");
    memset(sent_long + sent_at, 'n', WAY_DISPOSITION_MAX);
    strcpy(sent_long + sent_at + WAY_DISPOSITION_MAX, "\r\nContent-Length: 2\r\n\r\nhi");
    static const struct { const char *name, *go, *reply; bool file; const char *type, *line, *says; } sents[] = {
        {"HTML", NULL, SENT_REPLY(SENT_HTML, "Content-Disposition: attachment; filename=a.html\r\n"), true, "text/html",
         "attachment; filename=a.html", "that is text/html, sent as an attachment"},
        {"HTML, forbidding framing", NULL,
         SENT_REPLY(SENT_HTML, "X-Frame-Options: DENY\r\nContent-Disposition: attachment\r\n"), true, "text/html",
         "attachment", "that is text/html, sent as an attachment"},
        {"text", NULL, SENT_REPLY("Content-Type: text/plain\r\n", "Content-Disposition: attachment\r\n"), true,
         "text/plain", "attachment", "that is text/plain, sent as an attachment"},
        {"a reply of no type", NULL, SENT_REPLY("", "Content-Disposition: attachment\r\n"), true, "", "attachment",
         "that is a file, sent as an attachment"},
        {"by a line too long to keep", NULL, sent_long, true, "text/html", "",
         "that is text/html, sent as an attachment"},
        {"HTML, after a redirect", SENT_GO(""), SENT_REPLY(SENT_HTML, "Content-Disposition: attachment\r\n"), true,
         "text/html", "attachment", "that is text/html, sent as an attachment"},
        {"inline", NULL, SENT_REPLY(SENT_HTML, "Content-Disposition: inline; filename=a.html\r\n"), false, "", NULL, NULL},
        {"HTML after a redirect that said attachment", SENT_GO("Content-Disposition: attachment\r\n"),
         SENT_REPLY(SENT_HTML, ""), false, "", NULL, NULL},
        {"HTML with a redirect's status and no Location", NULL,
         "HTTP/1.1 302 Found\r\n" SENT_HTML "Content-Disposition: attachment\r\nContent-Length: 2\r\n\r\nhi", true,
         "text/html", "attachment", "that is text/html, sent as an attachment"},
    };
    for (size_t i = 0; i < sizeof(sents) / sizeof(sents[0]); i++) {
        for (int framed_leg = 0; framed_leg < 2; framed_leg++) {
            fresh();
            if (sents[i].go != NULL)
                script("a.test", sents[i].go);
            script("b.test", sents[i].reply);
            leg = framed_leg ? frame_leg(&session, "http://a.test/p") : way_leg(&session);
            way_opening_t o;
            os64_fetch_status_t sent_why;
            bool opened = way_open(&leg, sents[i].go != NULL ? "http://a.test/go" : "http://b.test/f", NULL, &o, &sent_why);
            char name[200];
            snprintf(name, sizeof(name), "attachment: %s, in %s", sents[i].name, framed_leg ? "a frame" : "a page's load");
            expect(name, opened == !sents[i].file && leg.offer.file == sents[i].file &&
                   leg.offer.attachment == sents[i].file &&
                   strcmp(leg.offer.url, sents[i].file ? "http://b.test/f" : "") == 0 &&
                   strcmp(leg.offer.type, sents[i].type) == 0 &&
                   (!sents[i].file || (strcmp(leg.offer.disposition, sents[i].line) == 0 &&
                                       strstr(leg.status, sents[i].says) != NULL)), leg.status);
            if (opened)
                os64_fetch_close(o.fetch);
        }
    }
    fresh();
    script("b.test", SENT_REPLY(SENT_HTML, "Content-Disposition: attachment\r\n"));
    leg = way_leg(&session);
    {
        bool shown = way_open(&leg, "http://b.test/f", &sent, &post_opening, &post_why);
        expect("attachment: a POST's, which cannot be asked for again, is shown", shown && !leg.offer.file, leg.status);
        if (shown)
            os64_fetch_close(post_opening.fetch);
    }
    fresh();
    script("b.test", "HTTP/1.1 204 No Content\r\nContent-Disposition: attachment\r\n\r\n");
    leg = way_leg(&session);
    expect("attachment: a 204 has nothing to save",
           !way_open(&leg, "http://b.test/f", NULL, &post_opening, &post_why) && !leg.offer.file &&
           leg.no_content == 204, leg.status);
    // A leg used again: nothing of the file it met is the next load's.
    fresh();
    script("b.test", SENT_REPLY(SENT_HTML, "Content-Disposition: attachment\r\n"));
    script("b.test", SENT_REPLY(SENT_HTML, ""));
    leg = way_leg(&session);
    {
        bool first = way_open(&leg, "http://b.test/f", NULL, &post_opening, &post_why), was = leg.offer.file;
        bool second = way_open(&leg, "http://b.test/f", NULL, &post_opening, &post_why);
        expect("attachment: the leg's next load is judged by its own head",
               !first && was && second && !leg.offer.file && !leg.offer.attachment, leg.status);
        if (second)
            os64_fetch_close(post_opening.fetch);
    }

    // The frame's own Accept, and its Fetch Metadata to a trustworthy host.
    static const way_identity_t framed = {
        .accept = {[WAY_DEST_DOCUMENT] = "text/html;page", [WAY_DEST_IFRAME] = "text/html;frame"}};
    way_session_t asking = {.name = "fixture", .agent = "fixture", .identity = &framed, .accept = "text/html"};
    fresh();
    script("127.0.0.1", PAGE_REPLY(""));
    leg = frame_leg(&asking, "https://a.test/p");
    bool opened = frame_open(&leg, "http://127.0.0.1/f");
    const char *r = s_last_request[0];
    expect("frame: asks with its own Accept, as an iframe, navigating, with no person's activation",
           opened && has(r, "Accept: text/html;frame\r\n") && has(r, "Sec-Fetch-Dest: iframe\r\n") &&
               has(r, "Sec-Fetch-Mode: navigate\r\n") && has(r, "Sec-Fetch-Site: cross-site\r\n") &&
               has(r, "Upgrade-Insecure-Requests: 1\r\n") && !has(r, "Sec-Fetch-User"), r);

    // A page's leg judges none of it.
    fresh();
    script("b.test", PAGE_REPLY("X-Frame-Options: DENY\r\n"));
    leg = way_leg(&session);
    expect("frame: a page's own load is no frame's", frame_open(&leg, "http://b.test/f"), leg.status);
}

// way_open on a frame's leg, its `why` kept; a fetch it opens is closed.
static bool frame_open_why(way_leg_t *leg, const char *url, os64_fetch_status_t *why)
{
    way_opening_t o;
    bool opened = way_open(leg, url, NULL, &o, why);
    if (opened)
        os64_fetch_close(o.fetch);
    return opened;
}

#define REDIRECT(where) "HTTP/1.1 302 Found\r\nLocation: " where "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"

// A frame's redirects that end it, each saying why; a redirect status with
// no Location, which is the final response; a leg that is no frame's load
// as way_open checks it; and an X-Frame-Options line too long to read.
static void frames_redirects_and_guards(void)
{
    way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html"};
    static const struct {
        const char *name, *reply;
        os64_fetch_status_t want;
        const char *says;
    } kStops[] = {
        {"a Location of another scheme", REDIRECT("gopher://b.test/1"), OS64_FETCH_REDIRECT_STOPPED, "it points at"},
        {"an unusable Location", REDIRECT("http://b.test:99999/"), OS64_FETCH_REDIRECT_STOPPED, "not a usable address"},
        {"a Location that is the frame's own address", REDIRECT("http://b.test/f"), OS64_FETCH_REDIRECT_STOPPED, NULL},
        {"an empty Location", "HTTP/1.1 302 Found\r\nLocation: \r\nConnection: close\r\nContent-Length: 0\r\n\r\n",
         OS64_FETCH_REDIRECT_STOPPED, "does not say where to"},
    };
    for (size_t i = 0; i < sizeof(kStops) / sizeof(kStops[0]); i++) {
        fresh();
        script("b.test", kStops[i].reply);
        way_leg_t leg = frame_leg(&session, "http://a.test/p");
        os64_fetch_status_t why = OS64_FETCH_OK;
        bool opened = frame_open_why(&leg, "http://b.test/f", &why);
        char name[160];
        snprintf(name, sizeof(name), "frame: %s fails it and says why", kStops[i].name);
        expect(name, !opened && why == kStops[i].want && s_frame.verdict == WAY_FRAME_ALLOWED &&
                         strstr(leg.status, "fetching") == NULL && leg.status[0] != '\0' &&
                         (kStops[i].says == NULL || strstr(leg.status, kStops[i].says) != NULL),
               leg.status);
    }
    // Past the limit (libfetch's five hops): each hop a new address.
    fresh();
    script("b.test", REDIRECT("http://b.test/1"));
    script("b.test", REDIRECT("http://b.test/2"));
    script("b.test", REDIRECT("http://b.test/3"));
    script("b.test", REDIRECT("http://b.test/4"));
    script("b.test", REDIRECT("http://b.test/5"));
    script("b.test", REDIRECT("http://b.test/6"));
    script("b.test", PAGE_REPLY(""));
    way_leg_t leg = frame_leg(&session, "http://a.test/p");
    os64_fetch_status_t why = OS64_FETCH_OK;
    expect("frame: past the hop limit fails it and says why",
           !frame_open_why(&leg, "http://b.test/f", &why) && why == OS64_FETCH_TOO_MANY_HOPS &&
               strstr(leg.status, "fetching") == NULL && leg.status[0] != '\0', leg.status);

    // A redirect status with no Location is the final response: judged,
    // and opened when it may be framed.
    fresh();
    script("b.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi");
    leg = frame_leg(&session, "http://a.test/p");
    why = OS64_FETCH_OK;
    expect("frame: a 302 with no Location is the frame's final response",
           frame_open_why(&leg, "http://b.test/f", &why) && s_frame.verdict == WAY_FRAME_ALLOWED, leg.status);
    fresh();
    script("b.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\nX-Frame-Options: DENY\r\n"
                     "Content-Length: 2\r\n\r\nhi");
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: a 302 with no Location is judged by its own lines",
           !frame_open_why(&leg, "http://b.test/f", &why) && s_frame.verdict == WAY_FRAME_XFO_DENY &&
               strcmp(s_frame.at, "http://b.test/f") == 0, leg.status);

    // A leg that is no frame's load fails before any dial.
    static const struct {
        const char *name;
        size_t n;
        bool page_metadata;
    } kGuards[] = {
        {"no chain", 0, false},
        {"a chain past the depth bound", WAY_FRAME_DEPTH_MAX + 1, false},
        {"a page's metadata", 1, true},
    };
    for (size_t i = 0; i < sizeof(kGuards) / sizeof(kGuards[0]); i++) {
        fresh();
        script("b.test", PAGE_REPLY(""));
        leg = frame_leg(&session, "http://a.test/p");
        s_frame.n = kGuards[i].n;
        if (kGuards[i].page_metadata)
            way_metadata_navigation(&leg.metadata, WAY_BY_PAGE, &s_frame.chain[0]);
        int dials = s_dials;
        why = OS64_FETCH_OK;
        char name[160];
        snprintf(name, sizeof(name), "frame: %s loads nothing", kGuards[i].name);
        expect(name, !frame_open_why(&leg, "http://b.test/f", &why) && why == OS64_FETCH_REQUEST_FAILED &&
                         s_dials == dials && strstr(leg.status, "nothing fetched") != NULL, leg.status);
    }

    // An X-Frame-Options line too long to read is unread.
    static char long_xfo[12000], xfo[9000];
    memset(xfo, 'x', sizeof(xfo) - 1);
    xfo[sizeof(xfo) - 1] = '\0';
    snprintf(long_xfo, sizeof(long_xfo), PAGE_REPLY("X-Frame-Options: %s\r\n"), xfo);
    fresh();
    script("b.test", long_xfo);
    leg = frame_leg(&session, "http://a.test/p");
    expect("frame: an X-Frame-Options line too long to read is unreadable",
           !frame_open_why(&leg, "http://b.test/f", &why) && s_frame.verdict == WAY_FRAME_UNREADABLE &&
               s_frame.omitted_len == strlen("X-Frame-Options\r\n"), leg.status);
}

// THE HEAD'S SANDBOX (way_head_t.sandbox): what the final response's
// Content-Security-Policy lines refuse, or the redirect's own when the load
// stops there and shows it, and never a followed redirect's. A line too
// long to read is the whole word. A frame's leg reads it as a page's does,
// a redirect it shows included.
// A DOCUMENT IS NEVER MADE FROM THE CACHE: an entry the cache holds for
// the page's address neither stops way_open from asking the network nor
// lends it the stored head, and way_open asks with no validator, so a 304
// stands in for no stored document: one a server sends anyway is shown as
// itself (F3.19's design, Amendment 1 A).
static uint32_t opened_sandbox(way_leg_t *leg, const char *url, bool *opened)
{
    way_opening_t o;
    os64_fetch_status_t why;
    *opened = way_open(leg, url, NULL, &o, &why);
    if (!*opened)
        return 0xffffffffu;
    uint32_t word = o.head.sandbox;
    way_csp_release(o.head.csp);
    os64_fetch_close(o.fetch);
    return word;
}

// THE HEAD'S POLICIES (way_head_t.csp): the ones Trusted Types reads, from
// the same head as the sandbox word, in the order of its lines. Written
// here as one string: "e" or "r" for the disposition, the text, "|".
static const char *opened_policies(way_leg_t *leg, const char *url)
{
    static char out[512];
    way_opening_t o;
    os64_fetch_status_t why;
    snprintf(out, sizeof(out), "not opened");
    if (!way_open(leg, url, NULL, &o, &why))
        return out;
    out[0] = '\0';
    way_csp_policy_t p;
    for (size_t i = 0; way_csp_at(o.head.csp, i, &p); i++) {
        size_t at = strlen(out);
        snprintf(out + at, sizeof(out) - at, "%c %.*s|", p.enforce ? 'e' : 'r', (int)p.text_len,
                 p.text != NULL ? p.text : "");
    }
    way_csp_release(o.head.csp);
    os64_fetch_close(o.fetch);
    return out;
}

static void policy_heads(void)
{
    way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html"};
    way_leg_t leg;
#define TT "require-trusted-types-for 'script'"
#define POLICIES(what, want)                                                                         \
    do {                                                                                             \
        const char *got = opened_policies(&leg, "http://tt.test/");                                  \
        expect("policies: " what, strcmp(got, want) == 0, got);                                      \
    } while (0)
    fresh();
    script("tt.test", PAGE_REPLY("Content-Security-Policy: img-src *\r\n"));
    leg = way_leg(&session);
    POLICIES("a head naming neither directive has none", "");
    // Chrome 159 hears a response's enforced policies before its report-only
    // ones, whatever order the lines were sent in: chrome_hand_policies.txt,
    // "a report-only require sent before an enforced one" 3 and 4 (the
    // enforced one's event is the first of the two), and "report-only and
    // enforced lines in turn" 3 to 14.
    fresh();
    script("tt.test", PAGE_REPLY("Content-Security-Policy: " TT "\r\n"
                                 "Content-Security-Policy-Report-Only: trusted-types a\r\n"
                                 "Content-Security-Policy: img-src *, trusted-types b\r\n"));
    leg = way_leg(&session);
    POLICIES("every line, both names, the enforced ones first", "e " TT "|e trusted-types b|r trusted-types a|");

    // A followed redirect's are not the page's; a redirect shown lends its own.
    fresh();
    script("tt.test", "HTTP/1.1 302 Found\r\nLocation: http://tt2.test/\r\n"
                      "Content-Security-Policy: " TT "\r\nContent-Length: 0\r\n\r\n");
    script("tt2.test", PAGE_REPLY(""));
    leg = way_leg(&session);
    POLICIES("a redirect followed is not read", "");
    fresh();
    script("tt.test", "HTTP/1.1 302 Found\r\nLocation: http://tt2.test/\r\n"
                      "Content-Security-Policy: trusted-types a\r\nContent-Length: 0\r\n\r\n");
    script("tt2.test", "HTTP/1.1 302 Found\r\nLocation: http://tt3.test/\r\n"
                       "Content-Security-Policy: trusted-types b\r\nContent-Length: 0\r\n\r\n");
    script("tt3.test", PAGE_REPLY("Content-Security-Policy: trusted-types c\r\n"));
    leg = way_leg(&session);
    POLICIES("the final head's alone after two hops", "e trusted-types c|");
    fresh();
    script("tt.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\n"
                      "Content-Security-Policy: " TT "\r\nContent-Length: 2\r\n\r\nhi");
    leg = way_leg(&session);
    POLICIES("a redirect shown is read", "e " TT "|");
    fresh();
    script("tt.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\n"
                      "Content-Security-Policy: " TT "\r\nContent-Length: 2\r\n\r\nhi");
    leg = frame_leg(&session, "http://a.test/p");
    POLICIES("a frame's redirect shown is read", "e " TT "|");

    // Every way a load ends without a page lets its lists go (the sanitizer
    // is the check), and the leg's next load starts with none.
    fresh();
    script("tt.test", "HTTP/1.1 204 No Content\r\nContent-Security-Policy: " TT "\r\n\r\n");
    script("tt.test", "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\n"
                      "Content-Security-Policy: " TT "\r\nContent-Length: 2\r\n\r\nhi");
    script("tt.test", PAGE_REPLY(""));
    leg = way_leg(&session);
    POLICIES("no content is no page", "not opened");
    POLICIES("a file to save is no page", "not opened");
    POLICIES("the leg's next load starts with none", "");

    // The whole-page load, whose page asks no policy.
    fresh();
    script("tt.test", PAGE_REPLY("Content-Security-Policy: " TT "\r\n"));
    leg = way_leg(&session);
    way_page_t page;
    memset(&page, 0, sizeof(page));
    os64_fetch_status_t why;
    expect("policies: the whole-page load reads the page and keeps no list",
           way_load(&leg, "http://tt.test/", NULL, &page, &why) && page.doc != NULL, leg.status);
    way_page_clear(&page);

    // A line too long to read closes the list: one more enforced policy.
    static char long_line[12000], value[9000];
    memset(value, 'x', sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
    snprintf(long_line, sizeof(long_line), PAGE_REPLY("Content-Security-Policy: %s\r\n"), value);
    fresh();
    script("tt.test", long_line);
    leg = way_leg(&session);
    POLICIES("a line too long to read closes the list", "e |");
#undef POLICIES
#undef TT
}

// THE HEAD'S PERMISSIONS (way_head_t.permissions): the head the page is made
// from alone says whether its document hears `unload`.
static void permission_heads(void)
{
    static const char kGiven[] = "Permissions-Policy: unload=(self)\r\n";
    static const char kTaken[] = "Permissions-Policy: unload=()\r\n";
    way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html"};
    // `first` answers pp.test: a redirect (`to` true) with `lines`, or a
    // page. `last` is the lines of the page the redirect leads to. A
    // redirect with no Location is itself the page.
    static const struct {
        const char *name, *first, *last;
        int kind;                   // 0 a page, 1 a redirect followed, 2 one shown
        bool given;
    } kRows[] = {
        {"none", "", NULL, 0, false},
        {"the page's own", kGiven, NULL, 0, true},
        {"a redirect's are not the page's", kGiven, "", 1, false},
        {"nor do they take the page's", kTaken, kGiven, 1, true},
        {"a redirect shown is the page", kGiven, NULL, 2, true},
    };
    way_origin_t self;
    way_origin_of("http://pp.test/", 0, &self);
    for (size_t i = 0; i < 2 * sizeof(kRows) / sizeof(kRows[0]); i++) {
        bool frame = i % 2 != 0;
        const char *lines = kRows[i / 2].first, *last = kRows[i / 2].last;
        char first[512], second[512], name[128];
        if (kRows[i / 2].kind == 0)
            snprintf(first, sizeof(first), PAGE_REPLY("%s"), lines);
        else
            snprintf(first, sizeof(first),
                     "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\n%s%sContent-Length: 2\r\n\r\nhi", lines,
                     kRows[i / 2].kind == 1 ? "Location: http://pp.test/next\r\n" : "");
        fresh();
        script("pp.test", first);
        if (last != NULL) {
            snprintf(second, sizeof(second), PAGE_REPLY("%s"), last);
            script("pp.test", second);
        }
        way_leg_t leg = frame ? frame_leg(&session, "http://a.test/p") : way_leg(&session);
        way_opening_t o;
        os64_fetch_status_t why;
        // The second load of a leg starts with nothing heard: the words of
        // the load before are put there by hand.
        leg.permissions.unload.said = leg.permissions.unload.all = true;
        leg.permissions_hop = leg.permissions;
        bool opened = way_open(&leg, "http://pp.test/", NULL, &o, &why);
        snprintf(name, sizeof(name), "permissions: %s, %s", kRows[i / 2].name, frame ? "a frame" : "a page");
        expect(name, opened && way_permissions_unload(&o.head.permissions, &self, &self) == kRows[i / 2].given,
               leg.status);
        if (opened) {
            way_csp_release(o.head.csp);
            os64_fetch_close(o.fetch);
        }
    }
}

static void sandbox_heads(void)
{
    const uint32_t sa = WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC);
    const uint32_t sas = sa & ~WAY_SANDBOX_ORIGIN;
    way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html"};
    way_leg_t leg;
    bool opened;

    fresh();
    script("sb.test", PAGE_REPLY(""));
    leg = way_leg(&session);
    expect("sandbox: none without the header", opened_sandbox(&leg, "http://sb.test/", &opened) == 0 && opened,
           leg.status);
    fresh();
    script("sb.test", PAGE_REPLY("Content-Security-Policy: sandbox allow-scripts\r\n"));
    leg = way_leg(&session);
    expect("sandbox: the final head's", opened_sandbox(&leg, "http://sb.test/", &opened) == sa, leg.status);
    fresh();
    script("sb.test", PAGE_REPLY("Content-Security-Policy: sandbox allow-scripts allow-same-origin\r\n"
                                 "Content-Security-Policy-Report-Only: sandbox\r\n"
                                 "Content-Security-Policy: img-src *; sandbox allow-scripts\r\n"));
    leg = way_leg(&session);
    expect("sandbox: every enforced line, Report-Only not", opened_sandbox(&leg, "http://sb.test/", &opened) == sa,
           leg.status);

    // A redirect's lines are not the page's, either way round.
    fresh();
    script("sb.test", "HTTP/1.1 302 Found\r\nLocation: http://sb2.test/\r\n"
                      "Content-Security-Policy: sandbox\r\nContent-Length: 0\r\n\r\n");
    script("sb2.test", PAGE_REPLY(""));
    leg = way_leg(&session);
    expect("sandbox: a redirect followed is not read", opened_sandbox(&leg, "http://sb.test/", &opened) == 0 && opened,
           leg.status);
    fresh();
    script("sb.test", "HTTP/1.1 302 Found\r\nLocation: http://sb2.test/\r\nContent-Length: 0\r\n\r\n");
    script("sb2.test", PAGE_REPLY("Content-Security-Policy: sandbox allow-scripts\r\n"));
    leg = way_leg(&session);
    expect("sandbox: the head after a redirect", opened_sandbox(&leg, "http://sb.test/", &opened) == sa, leg.status);
    fresh();
    script("sb.test", "HTTP/1.1 302 Found\r\nLocation: http://sb2.test/\r\n"
                      "Content-Security-Policy: sandbox\r\nContent-Length: 0\r\n\r\n");
    script("sb2.test", PAGE_REPLY("Content-Security-Policy: sandbox allow-scripts allow-same-origin\r\n"));
    leg = way_leg(&session);
    expect("sandbox: the redirect's word emptied, the final's taken",
           opened_sandbox(&leg, "http://sb.test/", &opened) == sas, leg.status);

    // A redirect with no Location is the page shown, and its lines are.
    fresh();
    script("sb.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\n"
                      "Content-Security-Policy: sandbox allow-scripts\r\nContent-Length: 2\r\n\r\nhi");
    leg = way_leg(&session);
    expect("sandbox: a redirect shown is read", opened_sandbox(&leg, "http://sb.test/", &opened) == sa, leg.status);

    // The next load on the same leg starts empty.
    fresh();
    script("sb.test", PAGE_REPLY("Content-Security-Policy: sandbox\r\n"));
    script("sb.test", PAGE_REPLY(""));
    leg = way_leg(&session);
    (void)opened_sandbox(&leg, "http://sb.test/a", &opened);
    expect("sandbox: the leg's next load starts with none",
           opened_sandbox(&leg, "http://sb.test/b", &opened) == 0 && opened, leg.status);

    // A line too long to read is the whole word.
    static char long_csp[12000], value[9000];
    memset(value, 'x', sizeof(value) - 1);
    memcpy(value, "sandbox allow-scripts allow-same-origin ", 40);
    value[sizeof(value) - 1] = '\0';
    snprintf(long_csp, sizeof(long_csp), PAGE_REPLY("Content-Security-Policy: %s\r\n"), value);
    fresh();
    script("sb.test", long_csp);
    leg = way_leg(&session);
    expect("sandbox: a line too long to read is the whole word",
           opened_sandbox(&leg, "http://sb.test/", &opened) == WAY_SANDBOX_ALL, leg.status);

    // A frame's leg.
    fresh();
    script("b.test", PAGE_REPLY("Content-Security-Policy: sandbox allow-scripts\r\n"));
    leg = frame_leg(&session, "http://a.test/p");
    expect("sandbox: a frame's head carries it", opened_sandbox(&leg, "http://b.test/f", &opened) == sa, leg.status);
    // A frame shows a redirect with no Location as its final response, so
    // that head's word is the frame's, and a followed redirect's is not.
    fresh();
    script("b.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\n"
                     "Content-Security-Policy: sandbox allow-scripts\r\nContent-Length: 2\r\n\r\nhi");
    leg = frame_leg(&session, "http://a.test/p");
    expect("sandbox: a frame's redirect shown is read", opened_sandbox(&leg, "http://b.test/f", &opened) == sa,
           leg.status);
    fresh();
    script("b.test", "HTTP/1.1 302 Found\r\nLocation: http://b2.test/f\r\n"
                     "Content-Security-Policy: sandbox\r\nContent-Length: 0\r\n\r\n");
    script("b2.test", "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi");
    leg = frame_leg(&session, "http://a.test/p");
    expect("sandbox: a frame's redirect followed lends the one it shows nothing",
           opened_sandbox(&leg, "http://b.test/f", &opened) == 0 && opened, leg.status);

    // The cache holds the page's address, stored with no policy: the page is
    // asked for again and the network's word is the head's.
    fresh();
    script("doc.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nCache-Control: max-age=3600\r\n"
                       "ETag: \"d1\"\r\nLast-Modified: Wed, 23 Sep 2026 20:36:58 GMT\r\nContent-Length: 2\r\n\r\nhi");
    script("doc.test", PAGE_REPLY("Content-Security-Policy: sandbox allow-scripts\r\n"));
    way_whole_t w;
    bool kept = whole("http://doc.test/", &w, NULL);
    free(w.bytes);
    int dials = s_dials;
    leg = way_leg(&session);
    expect("sandbox: a page the cache holds is asked for again, the network's word taken",
           kept && opened_sandbox(&leg, "http://doc.test/", &opened) == sa && s_dials == dials + 1, leg.status);
    expect("sandbox: and asked with no validator, so no 304 stands in for its head",
           strstr(s_last_request[0], "If-None-Match") == NULL &&
               strstr(s_last_request[0], "If-Modified-Since") == NULL,
           s_last_request[0]);
    // A 304 the server sends anyway stands in for nothing stored: what is
    // shown is that reply itself, its own head's word with it.
    fresh();
    script("doc.test", "HTTP/1.1 304 Not Modified\r\nContent-Security-Policy: sandbox allow-scripts\r\n\r\n");
    leg = way_leg(&session);
    expect("sandbox: a 304 to a page's load is shown as itself, its own word with it",
           opened_sandbox(&leg, "http://doc.test/", &opened) == sa && opened, leg.status);
}

// A REPLY WITH NO CONTENT (way_leg_t.no_content): a final 204 or 205 is no
// page, for a page's leg and a frame's, reached directly or by a redirect,
// its body never handed over, even one a server sends after it; no save is
// offered, `why` is OK, and the cookie it sets is kept. A frame's framing
// is judged first, as HTML judges it. The next load of the same leg starts
// with no mark, and way_load, a whole page's load (wend's), has nothing to
// show and says why. A 200 after it is a page again.
static size_t s_no_content_pieces;
static void no_content_piece(void *ctx, const void *bytes, size_t n)
{
    (void)ctx;
    (void)bytes;
    s_no_content_pieces += n;
}

static void no_content_heads(void)
{
    static const os64_fetch_tap_t tap = {.piece = no_content_piece};
    static const struct {
        const char *name, *reply;
        int32_t want;
    } kHeads[] = {
        {"a 204", "HTTP/1.1 204 No Content\r\n\r\n", 204},
        {"a 205", "HTTP/1.1 205 Reset Content\r\nContent-Length: 0\r\n\r\n", 205},
        {"a 204 with a type and a body after it",
         "HTTP/1.0 204 No Content\r\nContent-Type: text/html\r\n\r\n<p>a body after a 204</p>", 204},
        {"a 204 that sets a cookie", "HTTP/1.1 204 No Content\r\nSet-Cookie: nc=kept; Path=/\r\n\r\n", 204},
    };
    way_jar_t *jar = way_jar_new();
    way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html", .jar = jar};
    for (size_t i = 0; i < sizeof(kHeads) / sizeof(kHeads[0]); i++) {
        fresh();
        script("nc.test", kHeads[i].reply);
        way_leg_t leg = way_leg(&session);
        leg.tap = &tap;
        s_no_content_pieces = 0;
        way_opening_t o;
        os64_fetch_status_t why = OS64_FETCH_DIAL_FAILED;
        bool opened = way_open(&leg, "http://nc.test/n", NULL, &o, &why);
        if (opened)
            os64_fetch_close(o.fetch);
        char name[160];
        snprintf(name, sizeof(name), "no content: %s is no page, its body unread, nothing offered", kHeads[i].name);
        expect(name, !opened && leg.no_content == kHeads[i].want && why == OS64_FETCH_OK &&
                         s_no_content_pieces == 0 && leg.offer.url[0] == '\0' &&
                         strstr(leg.status, "no content") != NULL, leg.status);
    }
    char got[256];
    bool whole;
    way_script_cookies(jar, "http://nc.test/", false, got, sizeof(got), &whole);
    expect("no content: the cookie a 204 sets is kept", strcmp(got, "nc=kept") == 0, got);

    // A redirect to a 204, and the next load on the same leg.
    fresh();
    script("nc.test", "HTTP/1.1 302 Found\r\nLocation: http://nc.test/n\r\nContent-Length: 0\r\n\r\n");
    script("nc.test", "HTTP/1.1 204 No Content\r\n\r\n");
    script("nc.test", "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 2\r\n\r\nhi");
    way_leg_t leg = way_leg(&session);
    way_opening_t o;
    os64_fetch_status_t why;
    bool opened = way_open(&leg, "http://nc.test/r", NULL, &o, &why);
    expect("no content: a redirect to a 204 ends at the 204", !opened && leg.no_content == 204 && why == OS64_FETCH_OK,
           leg.status);
    opened = way_open(&leg, "http://nc.test/p", NULL, &o, &why);
    expect("no content: the leg's next load starts with no mark", opened && leg.no_content == 0 &&
           o.head.status == 200, leg.status);
    if (opened)
        os64_fetch_close(o.fetch);

    // A POST answered 204 is the same.
    fresh();
    script("nc.test", "HTTP/1.1 204 No Content\r\n\r\n");
    leg = way_leg(&session);
    os64_page_request_t request = {.method = OS64_PAGE_METHOD_POST, .body = "a=1", .body_len = 3,
                                   .content_type = "application/x-www-form-urlencoded"};
    opened = way_open(&leg, "http://nc.test/form", &request, &o, &why);
    expect("no content: a POST's 204 too, with no word of saving", !opened && leg.no_content == 204 &&
           strstr(leg.status, "POST") == NULL && leg.offer.url[0] == '\0', leg.status);

    // A frame's: the 204, and a 204 refusing to be framed, which is the
    // refusal.
    fresh();
    script("b.test", "HTTP/1.1 204 No Content\r\n\r\n");
    leg = frame_leg(&session, "http://a.test/p");
    expect("no content: a frame's 204 is allowed and no page", !frame_open(&leg, "http://b.test/f") &&
           leg.no_content == 204 && s_frame.verdict == WAY_FRAME_ALLOWED, leg.status);
    fresh();
    script("b.test", "HTTP/1.1 204 No Content\r\nX-Frame-Options: DENY\r\n\r\n");
    leg = frame_leg(&session, "http://a.test/p");
    expect("no content: a frame's 204 that refuses framing is refused first", !frame_open(&leg, "http://b.test/f") &&
           leg.no_content == 0 && s_frame.verdict == WAY_FRAME_XFO_DENY, leg.status);

    // A whole page's load has nothing to show.
    fresh();
    script("nc.test", "HTTP/1.1 204 No Content\r\n\r\n");
    leg = way_leg(&session);
    way_page_t page;
    memset(&page, 0, sizeof(page));
    bool loaded = way_load(&leg, "http://nc.test/n", NULL, &page, &why);
    expect("no content: way_load has nothing to show and says so", !loaded && page.doc == NULL &&
           leg.no_content == 204 && strstr(leg.status, "204 No Content") != NULL, leg.status);
    way_page_clear(&page);
    way_jar_free(jar);
}

// THE REFERER ON THE WIRE, HOP BY HOP, and the words a load answers with:
// a whole body's (way_whole_t.referrer_policy), kept beside its cache entry,
// and a document's (way_head_t.referrer_policy, .referrer). The rules are
// origin.c's own tests; this is that each fetch asks them.
#define HOP302(to, lines) "HTTP/1.1 302 Found\r\nLocation: " to "\r\n" lines "Content-Length: 0\r\n\r\n"
#define KEPT_FOR(lines) "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nCache-Control: max-age=600\r\n" lines "\r\nok"
#define NO_WORD WAY_POLICY_UNSAID

static bool referred(const char *url, way_policy_t policy, way_whole_t *w)
{
    way_hooks_t hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.jar = s_jar;
    hooks.cache = s_cache;
    snprintf(hooks.referrer, sizeof(hooks.referrer), "http://page.test/p?q#f");
    hooks.policy = policy;
    way_origin_t page;
    way_origin_of("http://page.test/", 0, &page);
    way_metadata_request(&hooks.metadata, &page, WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    os64_fetch_options_t opt;
    memset(&opt, 0, sizeof(opt));
    opt.method = OS64_FETCH_METHOD_GET;
    bool got = way_fetch_whole(&hooks, url, &opt, 1 << 20, w);
    free(w->bytes);
    w->bytes = NULL;
    return got;
}

static void referrers_on_the_wire(void)
{
    way_whole_t w;
    fresh();
    script("a.test", HOP302("http://page.test/x.js", ""));
    script("page.test", KEPT_FOR(""));
    expect("referrer: a page's request", referred("http://a.test/x.js", 0, &w) &&
               has(s_last_request[0], "\r\nReferer: http://page.test/\r\n"), s_last_request[0]);
    expect("referrer: home again under what the far hop was sent",
           has(s_last_request[1], "\r\nReferer: http://page.test/\r\n"), s_last_request[1]);
    expect("referrer: a reply with no word says none", w.referrer_policy == NO_WORD, NULL);

    fresh();
    script("page.test", HOP302("http://a.test/x.js", "Referrer-Policy: unsafe-url\r\n"));
    script("a.test", HOP302("http://b.test/x.js", "Referrer-Policy: no-referrer\r\n"));
    script("b.test", KEPT_FOR("Referrer-Policy: origin\r\n"));
    expect("referrer: a redirect's word is the next hop's", referred("http://page.test/x.js", 0, &w) &&
               has(s_last_request[1], "\r\nReferer: http://page.test/p?q\r\n"), s_last_request[1]);
    expect("referrer: and the next redirect's the one after", !has(s_last_request[2], "Referer:"), s_last_request[2]);
    expect("referrer: the reply's own word is the last head's", w.referrer_policy == WAY_POLICY_ORIGIN, NULL);

    fresh();
    script("a.test", KEPT_FOR(""));
    expect("referrer: the request's own policy", referred("http://a.test/x.js", WAY_POLICY_NO_REFERRER, &w) &&
               !has(s_last_request[0], "Referer:"), s_last_request[0]);

    // Kept with the entry, and a 304's word is the entry's from then on.
    fresh();
    script("a.test", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nETag: \"1\"\r\nCache-Control: no-cache\r\n"
                     "Referrer-Policy: origin\r\n\r\nok");
    script("a.test", "HTTP/1.1 304 Not Modified\r\nETag: \"1\"\r\nCache-Control: no-cache\r\n\r\n");
    script("a.test", "HTTP/1.1 304 Not Modified\r\nETag: \"1\"\r\nCache-Control: max-age=600\r\n"
                     "Referrer-Policy: same-origin\r\n\r\n");
    expect("referrer: a kept reply's word", referred("http://a.test/x.js", 0, &w) && w.kept, NULL);
    expect("referrer: a 304 with none leaves it", referred("http://a.test/x.js", 0, &w) &&
               w.served == WAY_SERVED_CONFIRMED && w.referrer_policy == WAY_POLICY_ORIGIN, NULL);
    expect("referrer: a 304's word replaces it", referred("http://a.test/x.js", 0, &w) &&
               w.served == WAY_SERVED_CONFIRMED && w.referrer_policy == WAY_POLICY_SAME_ORIGIN, NULL);
    expect("referrer: and is served from disk", referred("http://a.test/x.js", 0, &w) &&
               w.served == WAY_SERVED_KEPT && w.referrer_policy == WAY_POLICY_SAME_ORIGIN, NULL);

    // A document's: its own policy, and what its script reads as the page
    // that sent the person here.
    static const struct { const char *name, *line, *referrer; way_policy_t policy, word; } kPages[] = {
        {"no line", "", "http://a.test/", 0, NO_WORD},
        {"a line", "Referrer-Policy: no-referrer\r\n", "http://a.test/", 0, WAY_POLICY_NO_REFERRER},
        {"two lines", "Referrer-Policy: origin\r\nReferrer-Policy: unsafe-url, what\r\n", "http://a.test/p", WAY_POLICY_UNSAFE_URL,
         WAY_POLICY_UNSAFE_URL},
        {"asked under no-referrer", "", "", WAY_POLICY_NO_REFERRER, NO_WORD},
    };
    way_session_t session = {.name = "fixture", .agent = "fixture", .accept = "text/html"};
    for (size_t i = 0; i < sizeof(kPages) / sizeof(kPages[0]); i++) {
        static char reply[512];
        snprintf(reply, sizeof(reply), PAGE_REPLY("%s"), kPages[i].line);
        fresh();
        script("rp.test", reply);
        way_leg_t leg = way_leg(&session);
        snprintf(leg.referrer, sizeof(leg.referrer), "http://a.test/p");
        leg.policy = kPages[i].policy;
        way_opening_t o;
        os64_fetch_status_t why;
        bool opened = way_open(&leg, "http://rp.test/", NULL, &o, &why);
        expect(kPages[i].name, opened && o.head.referrer_policy == kPages[i].word &&
                                   strcmp(o.head.referrer, kPages[i].referrer) == 0, opened ? o.head.referrer : leg.status);
        if (opened) {
            way_csp_release(o.head.csp);
            os64_fetch_close(o.fetch);
        }
    }
    // A redirect that loosens the policy goes on the wire and not to script.
    fresh();
    script("a.test", HOP302("http://rp.test/", "Referrer-Policy: unsafe-url\r\n"));
    script("rp.test", PAGE_REPLY(""));
    way_leg_t leg = way_leg(&session);
    snprintf(leg.referrer, sizeof(leg.referrer), "http://a.test/p");
    way_opening_t o;
    os64_fetch_status_t why;
    bool opened = way_open(&leg, "http://a.test/", NULL, &o, &why);
    expect("referrer: a loosened word on the wire alone", opened && o.head.referrer_policy == NO_WORD &&
               has(s_last_request[1], "\r\nReferer: http://a.test/p\r\n") && strcmp(o.head.referrer, "http://a.test/") == 0,
           s_last_request[1]);
    if (opened) {
        way_csp_release(o.head.csp);
        os64_fetch_close(o.fetch);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    char root[] = "/tmp/way_fetchXXXXXX";
    if (mkdtemp(root) == NULL)
        return 1;
    snprintf(s_dir, sizeof(s_dir), "%s/cache", root);
    s_cache = way_cache_open(s_dir, 1 << 24);
    s_jar = way_jar_new();
    scripted_document_load();
    pieces_make_the_same_page();
    pictures_are_pages_for_a_face_that_shows_them();
    sounds_are_pages_for_a_face_that_plays_them();
    opener_policy_heads();
    whole_without_memory();
    options_left_alone();
    validator_identity();
    restrictive_304();
    kept_bodies();
    partitioned();
    credentials_keyed();
    varied_entries();
    redirect_restrictions();
    same_origin_redirects();
    worker_policies();
    field_too_long();
    who_is_asking();
    how_it_asks();
    a_posts_origin();
    cookies_left_out();
    frames_judged();
    frames_redirects_and_guards();
    no_content_heads();
    sandbox_heads();
    policy_heads();
    permission_heads();
    referrers_on_the_wire();
    fetch_pool_drain();
    way_cache_close(s_cache);
    way_jar_free(s_jar);
    remove_tree(root, 0);
    printf("way_fetch_whole: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
