// jar.c — the cookie jar and the Referer policy (way/jar.h).
//
// RFC 6265's sections are cited where their rule is applied; where the
// 6265bis draft differs, the browsers ship the draft, and so does this.

#include "way/jar.h"
#include "way/suffix.h"
#include "os64/fmt.h"
#include "os64/lock.h"
#include "os64/mem.h"
#include "os64/str.h"

typedef enum { SAMESITE_DEFAULT, SAMESITE_NONE, SAMESITE_LAX, SAMESITE_STRICT } SameSite;

typedef struct {
    char *name, *value, *domain, *path;     // one allocation, `name` its start
    int64_t expiry;                         // INT64_MAX: until the browser closes
    int64_t created;                        // seconds, and `order` within one
    uint64_t order;
    // §5.3 step 12's last-access time, as the jar's own count: stamped as
    // the cookie is stored and each time it is sent, so eviction takes the
    // one used longest ago — never the login every page carries.
    uint64_t used;
    bool host_only, secure, http_only;
    SameSite same_site;
    // Scratch under the jar's lock, for one sending (cookies(): whether
    // this cookie matches the request, and whether it is to be sent), one
    // following of a file (read_text: whether a line has named it yet) or
    // one writing of it (way_jar_text: whether it is written).
    uint8_t pick;
    // The number of the change that made this cookie what it is, while a
    // file of the jar has still to hear it (§ Kept across restarts); 0 once
    // it has, and for a cookie read from one.
    uint64_t changed;
    // The link stamp of the change that made it what it is (§ Linked
    // windows), 0 for none, and the link that change came from (0: this
    // jar's own).
    uint64_t told;
    uint8_t from;
} Cookie;

// A cookie a file of the jar may hold that this jar let go: its name,
// domain and path (one allocation, `name` its start), host-only or not,
// and the number of the change that let it go.
typedef struct {
    char *name, *domain, *path;
    bool host_only;
    uint64_t changed;
} Gone;

// A cookie this jar let go that its links have still to hear of (§ Linked
// windows): its name, domain and path (one allocation, `name` its start),
// host-only or not, its stamp, and the link the removal came from.
typedef struct {
    char *name, *domain, *path;
    bool host_only;
    uint64_t told;
    uint8_t from;
} Told;

// One change way_jar_tell writes: a cookie, or a removal (`gone`), by its
// index, with its stamp to sort by.
typedef struct {
    uint64_t told;
    int32_t index;
    bool gone;
} Telling;

struct way_jar {
    os64_lock_t lock;
    Cookie *cookies;
    int32_t n, cap;
    uint64_t next_order, next_use;
    // What a file of the jar has still to hear (§ Kept across restarts):
    // the number of the latest change, and the cookies let go since.
    uint64_t changes;
    Gone *gone;
    int32_t ngone, gonecap;
    // `cookies = off`: nothing is heard and nothing is sent.
    bool refusing;
    // A window's links (§ Linked windows), while `watching`: the latest
    // stamp, which way_jar_tells reads without the lock; the stamp every
    // live link has heard through (way_jar_told's `oldest`, 0 until it is
    // first given, so until then no change counts as heard); the removals
    // the links have still to hear; the page's ring, owed by a change made
    // since the last tell (`rung`) and called once the lock is let go
    // (`ring_owed`, jar_unlock); and way_jar_tell's scratch. `forgotten`
    // counts the removals let go untold (link_gone), for the record.
    bool watching;
    uint64_t tells, heard, forgotten;
    Told *told_gone;
    int32_t ntold, toldcap;
    void (*ring)(void *);
    void *ring_ctx;
    bool rung, ring_owed;
    Telling *tellings;
    int32_t tellcap;
};

way_jar_t *way_jar_new(void)
{
    return os64_calloc(1, sizeof(way_jar_t));
}

static void gone_clear(way_jar_t *jar)
{
    for (int32_t i = 0; i < jar->ngone; i++)
        os64_free(jar->gone[i].name);
    jar->ngone = 0;
}

static void told_clear(way_jar_t *jar)
{
    for (int32_t i = 0; i < jar->ntold; i++)
        os64_free(jar->told_gone[i].name);
    jar->ntold = 0;
}

void way_jar_free(way_jar_t *jar)
{
    if (jar == NULL)
        return;
    for (int32_t i = 0; i < jar->n; i++)
        os64_free(jar->cookies[i].name);
    os64_free(jar->cookies);
    gone_clear(jar);
    os64_free(jar->gone);
    told_clear(jar);
    os64_free(jar->told_gone);
    os64_free(jar->tellings);
    os64_free(jar);
}

// THE RING IS DELIVERED AT EVERY RELEASE. A stamp owes the page its ring
// (next_stamp), and a stamp can come from paths that look like reads (an
// expiry purged as a request's cookies are chosen, a limit held while the
// file is followed), so the jar's lock is let go through jar_unlock
// everywhere, or, under two jars' locks, through ring_take before the
// releases and ring_call after: the ring is never called under a lock,
// since it may take locks of the face's own.
typedef struct {
    void (*ring)(void *);
    void *ctx;
} Ring;

static Ring ring_take(way_jar_t *jar)
{
    Ring r = {NULL, NULL};
    if (jar->ring_owed) {
        jar->ring_owed = false;
        r = (Ring){jar->ring, jar->ring_ctx};
    }
    return r;
}

static void ring_call(Ring r)
{
    if (r.ring != NULL)
        r.ring(r.ctx);
}

static void jar_unlock(way_jar_t *jar)
{
    Ring r = ring_take(jar);
    os64_lock_release(&jar->lock);
    ring_call(r);
}

// ── Text ────────────────────────────────────────────────────────────────

static bool wsp(char c)
{
    return c == ' ' || c == '\t';
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool same_nocase(const char *a, size_t alen, const char *b)
{
    size_t blen = os64_strlen(b);
    if (alen != blen)
        return false;
    for (size_t i = 0; i < alen; i++)
        if (lower(a[i]) != lower(b[i]))
            return false;
    return true;
}

static bool starts_nocase(const char *a, size_t alen, const char *prefix)
{
    size_t n = os64_strlen(prefix);
    return alen >= n && same_nocase(a, n, prefix);
}

// [*from, *to) with the white space at both ends taken off.
static void trim(const char **from, const char **to)
{
    while (*from < *to && wsp(**from))
        (*from)++;
    while (*to > *from && wsp((*to)[-1]))
        (*to)--;
}

// White space at either end of [s, s + n), which trim() would take off.
static bool padded(const char *s, size_t n)
{
    return n > 0 && (wsp(s[0]) || wsp(s[n - 1]));
}

// 6265bis: a name or value holding a control byte other than a tab is
// refused whole, since it would be sent back as something else.
static bool clean(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c < 0x20 && c != '\t') || c == 0x7f)
            return false;
    }
    return true;
}

// ── §5.1.1 Dates ────────────────────────────────────────────────────────

static bool delimiter(unsigned char c)
{
    return c == 0x09 || (c >= 0x20 && c <= 0x2f) || (c >= 0x3b && c <= 0x40) ||
           (c >= 0x5b && c <= 0x60) || (c >= 0x7b && c <= 0x7e);
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

// 1*`max` digits at `t`, then anything but a digit (or the end): the value
// and how many digits, or 0 digits when not.
static int32_t digits(const char *t, size_t n, size_t max, size_t *used)
{
    size_t i = 0;
    int32_t v = 0;
    while (i < n && digit(t[i]) && i < max) {
        v = v * 10 + (t[i] - '0');
        i++;
    }
    if (i == 0 || (i < n && digit(t[i])))
        i = 0;
    *used = i;
    return v;
}

static bool leap(int64_t y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

// Days from 1970-01-01 to y-m-d (proleptic Gregorian).
static int64_t days_from_civil(int64_t y, int64_t m, int64_t d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

bool way_cookie_date(const char *text, size_t len, int64_t *epoch)
{
    static const char *const kMonths[12] = {"jan", "feb", "mar", "apr", "may", "jun",
                                            "jul", "aug", "sep", "oct", "nov", "dec"};
    bool have_time = false, have_day = false, have_month = false, have_year = false;
    int32_t hour = 0, minute = 0, second = 0, day = 0, month = 0, year = 0;
    size_t i = 0;
    while (i < len) {
        while (i < len && delimiter((unsigned char)text[i]))
            i++;
        size_t start = i;
        while (i < len && !delimiter((unsigned char)text[i]))
            i++;
        const char *tok = text + start;
        size_t n = i - start;
        if (n == 0)
            continue;
        size_t used = 0, at = 0;
        if (!have_time) {
            // hms-time: 1*2DIGIT ":" 1*2DIGIT ":" 1*2DIGIT ( non-digit *OCTET )
            int32_t h = digits(tok, n, 2, &used);
            if (used > 0 && used < n && tok[used] == ':') {
                at = used + 1;
                int32_t m = digits(tok + at, n - at, 2, &used);
                if (used > 0 && at + used < n && tok[at + used] == ':') {
                    at += used + 1;
                    int32_t s = digits(tok + at, n - at, 2, &used);
                    if (used > 0) {
                        have_time = true;
                        hour = h;
                        minute = m;
                        second = s;
                        continue;
                    }
                }
            }
        }
        if (!have_day) {
            int32_t d = digits(tok, n, 2, &used);
            if (used > 0) {
                have_day = true;
                day = d;
                continue;
            }
        }
        if (!have_month && n >= 3) {
            int32_t found = -1;
            for (int32_t k = 0; k < 12 && found < 0; k++)
                if (same_nocase(tok, 3, kMonths[k]))
                    found = k;
            if (found >= 0) {
                have_month = true;
                month = found + 1;
                continue;
            }
        }
        if (!have_year) {
            int32_t y = digits(tok, n, 4, &used);
            if (used >= 2) {
                have_year = true;
                year = y;
                continue;
            }
        }
    }
    if (have_year && year >= 70 && year <= 99)
        year += 1900;
    else if (have_year && year >= 0 && year <= 69)
        year += 2000;
    if (!have_time || !have_day || !have_month || !have_year || day < 1 || day > 31 ||
        year < 1601 || hour > 23 || minute > 59 || second > 59)
        return false;
    static const int32_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int32_t last = kDays[month - 1] + (month == 2 && leap(year));
    if (day > last)
        return false;
    *epoch = days_from_civil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
    return true;
}

// ── Addresses ───────────────────────────────────────────────────────────

// An address spelled as an IPv4 literal: a Domain attribute is no use to
// one, since no name sits under it.
static bool ip_literal(const char *host)
{
    if (*host == '\0')
        return false;
    for (const char *p = host; *p != '\0'; p++)
        if (!digit(*p) && *p != '.')
            return false;
    return true;
}

// §5.1.3: `host` is `domain`, or a name under it.
static bool domain_match(const char *host, const char *domain)
{
    size_t h = os64_strlen(host), d = os64_strlen(domain);
    if (h == d)
        return os64_streq(host, domain);
    return h > d && host[h - d - 1] == '.' && os64_streq(host + h - d, domain) &&
           !ip_literal(host);
}

// §5.3 step 5's question: `domain` is a public suffix (way/suffix.h), one
// under which names are registered by different people, so a cookie for
// it would reach every site there. An IP literal has no suffix, so it is
// never one.
static bool public_suffix(const char *domain)
{
    return way_suffix_of(domain) == domain;
}

// The path of an address, without its query.
static size_t path_length(const char *path)
{
    size_t n = 0;
    while (path[n] != '\0' && path[n] != '?')
        n++;
    return n;
}

// §5.1.4: a request's path is in a cookie's path.
static bool path_match(const char *req, size_t rn, const char *cpath)
{
    size_t cn = os64_strlen(cpath);
    if (cn > rn || os64_memcmp(req, cpath, cn) != 0)
        return false;
    return cn == rn || cpath[cn - 1] == '/' || req[cn] == '/';
}

// §5.1.4: the directory of the address that set a cookie.
static void default_path(const char *path, char *out, size_t cap)
{
    size_t n = path_length(path);
    size_t last = 0;
    for (size_t i = 0; i < n; i++)
        if (path[i] == '/')
            last = i;
    if (n == 0 || path[0] != '/' || last == 0) {
        os64_strcopy(out, cap, "/");
        return;
    }
    if (last >= cap)
        last = cap - 1;
    os64_memcpy(out, path, last);
    out[last] = '\0';
}

// ── Storing ─────────────────────────────────────────────────────────────

static void drop(way_jar_t *jar, int32_t i)
{
    os64_free(jar->cookies[i].name);
    jar->cookies[i] = jar->cookies[--jar->n];
}

static bool older(const Cookie *a, const Cookie *b)
{
    return a->created < b->created || (a->created == b->created && a->order < b->order);
}

// §5.3 step 12: past a limit, the cookie used longest ago goes (expired
// ones are purged before this is asked).
static bool staler(const Cookie *a, const Cookie *b)
{
    return a->used < b->used;
}

static void gone_note(way_jar_t *jar, const Cookie *c);
static void link_gone(way_jar_t *jar, const char *name, size_t nlen, const char *domain, const char *path,
                      bool host_only, uint8_t from);

// Cookie `i` let go by the jar's own rules (past its expiry, or past a
// limit), not by a site. A file may still hold a line in its place: the
// cookie itself when it is kept, or, for a change the file has not heard,
// the value that change replaced. Either way the file is told it is gone
// (gone_note), or the next save keeps that line and a following brings it
// back. An unchanged kept cookie past its expiry needs no telling: its line
// expires with it. A cookie let go past a limit is told to the links too
// (link_gone): the other jar, counting its own uses, would let go of
// another. One past its expiry is told only when a link may not have heard
// this version of it (stamped after `heard`): that link holds the version
// before, which its own clock does not let go with this one. A version
// every link has heard each jar purges by the same clock, untold.
static void let_go(way_jar_t *jar, int32_t i, bool expired)
{
    const Cookie *c = &jar->cookies[i];
    if (c->changed != 0 || (!expired && c->expiry != INT64_MAX))
        gone_note(jar, c);
    if (!expired)
        link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, 0);
    else if (c->told > jar->heard)
        link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, c->from);
    drop(jar, i);
}

static void purge_expired(way_jar_t *jar, int64_t now)
{
    for (int32_t i = 0; i < jar->n;)
        if (jar->cookies[i].expiry <= now)
            let_go(jar, i, true);
        else
            i++;
}

// Past a limit, the cookie used longest ago goes: in the domain for the
// domain's limit, in the jar for the jar's. `domain` must outlive every
// drop here: the string of the cookie just heard (the one used MOST
// recently, so never the one dropped; a drop moves Cookie records, not the
// blocks their strings live in), or a copy. True when one went.
static bool enforce_limits(way_jar_t *jar, const char *domain)
{
    bool dropped = false;
    for (;;) {
        int32_t count = 0, stalest = -1;
        for (int32_t i = 0; i < jar->n; i++) {
            if (!os64_streq(jar->cookies[i].domain, domain))
                continue;
            count++;
            if (stalest < 0 || staler(&jar->cookies[i], &jar->cookies[stalest]))
                stalest = i;
        }
        if (count <= WAY_COOKIES_PER_DOMAIN)
            break;
        let_go(jar, stalest, false);
        dropped = true;
    }
    while (jar->n > WAY_COOKIES_MAX) {
        int32_t stalest = 0;
        for (int32_t i = 1; i < jar->n; i++)
            if (staler(&jar->cookies[i], &jar->cookies[stalest]))
                stalest = i;
        let_go(jar, stalest, false);
        dropped = true;
    }
    return dropped;
}

// The cookie whose strings live in `block` (its name's), wherever a drop
// has moved its record; NULL when it is gone.
static Cookie *cookie_of(way_jar_t *jar, const char *block)
{
    for (int32_t i = 0; i < jar->n; i++)
        if (jar->cookies[i].name == block)
            return &jar->cookies[i];
    return NULL;
}

// Every domain held to its limit, and the jar to its own, after a batch of
// put_in: a cookie a file names must not be let go for a stale one the
// batch is about to drop (a following lets go what no line named only
// after every line is in).
static void enforce_every(way_jar_t *jar)
{
    for (bool dropped = true; dropped;) {
        dropped = false;
        for (int32_t i = 0; i < jar->n; i++) {
            bool first = true;
            for (int32_t j = 0; j < i && first; j++)
                first = !os64_streq(jar->cookies[j].domain, jar->cookies[i].domain);
            if (!first)
                continue;
            char domain[OS64_URL_HOST_MAX];
            os64_strcopy(domain, sizeof(domain), jar->cookies[i].domain);
            if (enforce_limits(jar, domain)) {
                dropped = true;
                break;
            }
        }
    }
}

// A cookie into the jar with its four strings copied into one block, its
// other fields zero. NULL on no memory, the jar as it was.
static Cookie *insert(way_jar_t *jar, const char *name, size_t nlen, const char *value, size_t vlen,
                      const char *domain, const char *path)
{
    size_t dlen = os64_strlen(domain), plen = os64_strlen(path);
    char *block = os64_malloc(nlen + vlen + dlen + plen + 4);
    if (block == NULL)
        return NULL;
    if (jar->n == jar->cap) {
        int32_t cap = jar->cap > 0 ? jar->cap * 2 : 16;
        Cookie *grown = os64_realloc(jar->cookies, (size_t)cap * sizeof(Cookie));
        if (grown == NULL) {
            os64_free(block);
            return NULL;
        }
        jar->cookies = grown;
        jar->cap = cap;
    }
    Cookie *c = &jar->cookies[jar->n++];
    os64_memset(c, 0, sizeof(*c));
    c->name = block;
    os64_memcpy(c->name, name, nlen);
    c->name[nlen] = '\0';
    c->value = c->name + nlen + 1;
    os64_memcpy(c->value, value, vlen);
    c->value[vlen] = '\0';
    c->domain = c->value + vlen + 1;
    os64_memcpy(c->domain, domain, dlen + 1);
    c->path = c->domain + dlen + 1;
    os64_memcpy(c->path, path, plen + 1);
    return c;
}

// The same cookie, as RFC 6265 § 5.3 step 11 says: name, domain and path,
// and here host-only or not too, since the jar keeps one of each.
static bool same_cookie(const char *name, const char *domain, const char *path, bool host_only,
                        const char *name2, const char *domain2, const char *path2, bool host_only2)
{
    return host_only == host_only2 && os64_streq(name, name2) && os64_streq(domain, domain2) &&
           os64_streq(path, path2);
}

static int32_t gone_find(const way_jar_t *jar, const Cookie *c)
{
    for (int32_t i = 0; i < jar->ngone; i++) {
        const Gone *g = &jar->gone[i];
        if (same_cookie(g->name, g->domain, g->path, g->host_only, c->name, c->domain, c->path, c->host_only))
            return i;
    }
    return -1;
}

static void gone_drop(way_jar_t *jar, int32_t i)
{
    os64_free(jar->gone[i].name);
    jar->gone[i] = jar->gone[--jar->ngone];
}

// `c`, a cookie a file keeps, is let go before the file has heard: it is
// remembered until the file has (way_jar_saved). At WAY_COOKIES_MAX
// remembered the one let go longest ago is forgotten, and with no memory
// to remember this one, it is not: either way that cookie's line stays in
// the file, until it expires there.
static void gone_note(way_jar_t *jar, const Cookie *c)
{
    int32_t at = gone_find(jar, c);
    if (at >= 0) {
        jar->gone[at].changed = ++jar->changes;
        return;
    }
    if (jar->ngone == WAY_COOKIES_MAX) {
        int32_t oldest = 0;
        for (int32_t i = 1; i < jar->ngone; i++)
            if (jar->gone[i].changed < jar->gone[oldest].changed)
                oldest = i;
        gone_drop(jar, oldest);
    }
    if (jar->ngone == jar->gonecap) {
        int32_t cap = jar->gonecap > 0 ? jar->gonecap * 2 : 8;
        Gone *grown = os64_realloc(jar->gone, (size_t)cap * sizeof(Gone));
        if (grown == NULL)
            return;
        jar->gone = grown;
        jar->gonecap = cap;
    }
    size_t nlen = os64_strlen(c->name), dlen = os64_strlen(c->domain), plen = os64_strlen(c->path);
    char *block = os64_malloc(nlen + dlen + plen + 3);
    if (block == NULL)
        return;
    Gone *g = &jar->gone[jar->ngone++];
    g->name = block;
    os64_memcpy(g->name, c->name, nlen + 1);
    g->domain = g->name + nlen + 1;
    os64_memcpy(g->domain, c->domain, dlen + 1);
    g->path = g->domain + dlen + 1;
    os64_memcpy(g->path, c->path, plen + 1);
    g->host_only = c->host_only;
    g->changed = ++jar->changes;
}

// `c` is set again: whatever it replaces in a file is its to say now.
static void gone_forget(way_jar_t *jar, const Cookie *c)
{
    int32_t at = gone_find(jar, c);
    if (at >= 0)
        gone_drop(jar, at);
}

// ── Stamps for the links (§ Linked windows) ─────────────────────────────
//
// A cookie and a removal of the same cookie are never both waiting to be
// told: a cookie set forgets the removal (link_set), and a removal goes
// with the cookie's record. So a tell's order is the stamps' alone, and a
// removal a limit made for a set is stamped ahead of that set (stored).

// The next stamp, under the lock, and the ring owed when it is the first
// since the last tell.
static uint64_t next_stamp(way_jar_t *jar)
{
    uint64_t stamp = jar->tells + 1;
    __atomic_store_n(&jar->tells, stamp, __ATOMIC_RELEASE);
    if (!jar->rung) {
        jar->rung = true;
        jar->ring_owed = jar->ring != NULL;
    }
    return stamp;
}

static int32_t told_find(const way_jar_t *jar, const char *name, size_t nlen, const char *domain,
                         const char *path, bool host_only)
{
    for (int32_t i = 0; i < jar->ntold; i++) {
        const Told *t = &jar->told_gone[i];
        if (t->host_only == host_only && os64_strlen(t->name) == nlen && os64_memcmp(t->name, name, nlen) == 0 &&
            os64_streq(t->domain, domain) && os64_streq(t->path, path))
            return i;
    }
    return -1;
}

static void told_drop(way_jar_t *jar, int32_t i)
{
    os64_free(jar->told_gone[i].name);
    jar->told_gone[i] = jar->told_gone[--jar->ntold];
}

// A cookie of this name, domain and path is in the jar again: a removal
// of it waiting to be told is no longer what it is.
static void told_forget(way_jar_t *jar, const Cookie *c)
{
    int32_t at = told_find(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only);
    if (at >= 0)
        told_drop(jar, at);
}

// `c` is what this cookie is now, by this jar's own change (`from` 0) or
// one link `from` told: stamped for every other link.
static void link_set(way_jar_t *jar, Cookie *c, uint8_t from)
{
    if (!jar->watching)
        return;
    c->told = next_stamp(jar);
    c->from = from;
    told_forget(jar, c);
}

// Cookie `c`, just stored by this jar (`from` 0) or from link `from`, held
// to the limits and then stamped for the links: what a limit lets go for
// it is stamped first, so a tell, cut anywhere, never carries the set
// without the removal ahead of it, and the other jar lets go of the same
// cookie rather than one of its own choosing. The cookie just stored is
// the one used last, which a limit never lets go; its record may move.
// Answers how many cookies the limits let go.
static int32_t stored(way_jar_t *jar, Cookie *c, uint8_t from)
{
    const char *block = c->name;
    int32_t before = jar->n;
    enforce_limits(jar, c->domain);
    int32_t evicted = before - jar->n;
    c = cookie_of(jar, block);
    if (c != NULL)
        link_set(jar, c, from);
    return evicted;
}

// A cookie let go, by this jar or by link `from`, kept to be told. At
// WAY_COOKIES_MAX kept the one stamped longest ago is forgotten, and with
// no memory to keep this one it is not kept: either way the other window
// keeps that cookie until its own rules let it go or the file does, and
// `forgotten` counts it.
static void link_gone(way_jar_t *jar, const char *name, size_t nlen, const char *domain, const char *path,
                      bool host_only, uint8_t from)
{
    if (!jar->watching)
        return;
    int32_t at = told_find(jar, name, nlen, domain, path, host_only);
    if (at >= 0) {
        jar->told_gone[at].told = next_stamp(jar);
        jar->told_gone[at].from = from;
        return;
    }
    if (jar->ntold == WAY_COOKIES_MAX) {
        int32_t oldest = 0;
        for (int32_t i = 1; i < jar->ntold; i++)
            if (jar->told_gone[i].told < jar->told_gone[oldest].told)
                oldest = i;
        told_drop(jar, oldest);
        jar->forgotten++;
    }
    if (jar->ntold == jar->toldcap) {
        int32_t cap = jar->toldcap > 0 ? jar->toldcap * 2 : 8;
        Told *grown = os64_realloc(jar->told_gone, (size_t)cap * sizeof(Told));
        if (grown == NULL) {
            jar->forgotten++;
            return;
        }
        jar->told_gone = grown;
        jar->toldcap = cap;
    }
    size_t dlen = os64_strlen(domain), plen = os64_strlen(path);
    char *block = os64_malloc(nlen + dlen + plen + 3);
    if (block == NULL) {
        jar->forgotten++;
        return;
    }
    Told *t = &jar->told_gone[jar->ntold++];
    t->name = block;
    os64_memcpy(t->name, name, nlen);
    t->name[nlen] = '\0';
    t->domain = t->name + nlen + 1;
    os64_memcpy(t->domain, domain, dlen + 1);
    t->path = t->domain + dlen + 1;
    os64_memcpy(t->path, path, plen + 1);
    t->host_only = host_only;
    t->told = next_stamp(jar);
    t->from = from;
}

typedef struct {
    const char *name, *value;
    size_t nlen, vlen;
    bool have_max_age, have_expires;
    int64_t max_age_expiry, expires;
    char domain[OS64_URL_HOST_MAX];
    bool have_domain;
    char path[OS64_URL_PATH_MAX];
    bool have_path;
    bool secure, http_only;
    SameSite same_site;
} Heard;

// §5.2: the attributes after the name and value, the last of a kind winning.
static void attributes(Heard *h, const char *p, const char *end, int64_t now)
{
    while (p < end) {
        const char *semi = p;
        while (semi < end && *semi != ';')
            semi++;
        const char *an = p, *ae = semi, *eq = p;
        while (eq < semi && *eq != '=')
            eq++;
        const char *vn = eq < semi ? eq + 1 : semi, *ve = semi;
        ae = eq;
        trim(&an, &ae);
        trim(&vn, &ve);
        size_t alen = (size_t)(ae - an), vlen = (size_t)(ve - vn);
        p = semi < end ? semi + 1 : end;
        if (vlen > 1024)
            continue;                   // 6265bis: an attribute that long is ignored
        if (same_nocase(an, alen, "expires")) {
            int64_t when;
            if (way_cookie_date(vn, vlen, &when)) {
                h->have_expires = true;
                h->expires = when;
            }
        } else if (same_nocase(an, alen, "max-age")) {
            size_t i = vlen > 0 && vn[0] == '-' ? 1 : 0;
            bool ok = i < vlen;
            int64_t delta = 0;
            for (; ok && i < vlen; i++) {
                if (!digit(vn[i]))
                    ok = false;
                else if (delta < INT64_MAX / 20)
                    delta = delta * 10 + (vn[i] - '0');
            }
            if (!ok)
                continue;
            h->have_max_age = true;
            h->max_age_expiry = vn[0] == '-' || delta == 0 ? INT64_MIN
                                : delta > INT64_MAX - now ? INT64_MAX - 1 : now + delta;
        } else if (same_nocase(an, alen, "domain")) {
            if (vlen == 0)
                continue;
            if (vn[0] == '.') {
                vn++;
                vlen--;
            }
            if (vlen == 0 || vlen >= sizeof(h->domain))
                continue;
            for (size_t i = 0; i < vlen; i++)
                h->domain[i] = lower(vn[i]);
            h->domain[vlen] = '\0';
            h->have_domain = true;
        } else if (same_nocase(an, alen, "path")) {
            h->have_path = vlen > 0 && vn[0] == '/' && vlen < sizeof(h->path);
            if (h->have_path) {
                os64_memcpy(h->path, vn, vlen);
                h->path[vlen] = '\0';
            }
        } else if (same_nocase(an, alen, "secure")) {
            h->secure = true;
        } else if (same_nocase(an, alen, "httponly")) {
            h->http_only = true;
        } else if (same_nocase(an, alen, "samesite")) {
            h->same_site = same_nocase(vn, vlen, "strict") ? SAMESITE_STRICT
                           : same_nocase(vn, vlen, "lax") ? SAMESITE_LAX
                           : same_nocase(vn, vlen, "none") ? SAMESITE_NONE
                           : SAMESITE_DEFAULT;
        }
    }
}

// THE RULES A COOKIE IS HELD TO, wherever it came from: `h` as heard or as
// a file spelled it, set by `from_host` (whose page was at `from_path`)
// over a connection that was `encrypted` or not. False for one refused.
static bool judged(Heard *h, const char *from_host, const char *from_path, bool encrypted)
{
    // 6265bis: a name and value of at most WAY_COOKIE_BYTES_MAX, neither
    // holding a control byte but a tab.
    if (h->nlen + h->vlen == 0 || h->nlen + h->vlen > WAY_COOKIE_BYTES_MAX ||
        !clean(h->name, h->nlen) || !clean(h->value, h->vlen))
        return false;
    // Whether a Domain attribute was given: a __Host- cookie has none
    // (6265bis §4.1.3.2), not even one step 5 makes host-only.
    bool domain_given = h->have_domain;
    // §5.3 step 5: a Domain that is a public suffix is refused, unless it
    // is the setting host itself, whose cookie it then is alone: kept
    // host-only, as if no Domain had been given.
    if (h->have_domain && public_suffix(h->domain)) {
        if (!os64_streq(from_host, h->domain))
            return false;
        h->have_domain = false;
    }
    // §5.3 step 6: a Domain the setting host is not in is refused.
    if (h->have_domain && (ip_literal(from_host) ? !os64_streq(from_host, h->domain)
                                                 : !domain_match(from_host, h->domain)))
        return false;
    if (!h->have_path)
        default_path(from_path, h->path, sizeof(h->path));
    // A secure cookie comes only over an encrypted connection, and the
    // prefixes promise what their names say (6265bis §4.1.3).
    if (h->secure && !encrypted)
        return false;
    if (h->nlen >= 9 && starts_nocase(h->name, h->nlen, "__secure-") && !(h->secure && encrypted))
        return false;
    if (h->nlen >= 7 && starts_nocase(h->name, h->nlen, "__host-") &&
        !(h->secure && encrypted && !domain_given && os64_streq(h->path, "/")))
        return false;
    return true;
}

// The cookie a Set-Cookie value describes, or false for one refused.
static bool heard(Heard *h, const os64_url_t *from, bool encrypted, const char *value,
                  size_t len, int64_t now)
{
    os64_memset(h, 0, sizeof(*h));
    const char *end = value + len, *semi = value;
    while (semi < end && *semi != ';')
        semi++;
    const char *eq = value;
    while (eq < semi && *eq != '=')
        eq++;
    const char *nb = value, *ne = eq < semi ? eq : value;
    const char *vb = eq < semi ? eq + 1 : value, *ve = semi;
    trim(&nb, &ne);
    trim(&vb, &ve);
    h->name = nb;
    h->nlen = (size_t)(ne - nb);
    h->value = vb;
    h->vlen = (size_t)(ve - vb);
    if (h->nlen + h->vlen == 0 || h->nlen + h->vlen > WAY_COOKIE_BYTES_MAX)
        return false;
    attributes(h, semi < end ? semi + 1 : end, end, now);
    return judged(h, from->host, from->path, encrypted);
}

// `script`: heard from a page's script (document.cookie), RFC 6265's
// "non-HTTP API", which may neither set an HttpOnly cookie nor set one where
// an HttpOnly cookie of the same name, domain and path is.
static void hear(way_jar_t *jar, const os64_url_t *from, bool encrypted, const char *value,
                 size_t len, int64_t now, bool script)
{
    if (jar == NULL || from == NULL || value == NULL)
        return;
    Heard h;
    if (!heard(&h, from, encrypted, value, len, now) || (script && h.http_only))
        return;
    const char *domain = h.have_domain ? h.domain : from->host;
    int64_t expiry = h.have_max_age ? h.max_age_expiry : h.have_expires ? h.expires : INT64_MAX;

    os64_lock_acquire(&jar->lock);
    if (jar->refusing) {
        jar_unlock(jar);
        return;
    }
    // §5.3 step 12 takes the expired first, so they go before any limit is
    // counted — and before anything below holds an index into the jar.
    purge_expired(jar, now);
    // 6265bis §5.7 step 12: over a connection that is not encrypted, a
    // cookie may not shadow a secure one of the same name.
    int32_t same = -1;
    for (int32_t i = 0; i < jar->n; i++) {
        Cookie *c = &jar->cookies[i];
        bool named = os64_strlen(c->name) == h.nlen && os64_memcmp(c->name, h.name, h.nlen) == 0;
        if (!named)
            continue;
        if (!encrypted && c->secure &&
            (domain_match(c->domain, domain) || domain_match(domain, c->domain)) &&
            path_match(h.path, os64_strlen(h.path), c->path)) {
            jar_unlock(jar);
            return;
        }
        bool identity = os64_streq(c->domain, domain) && os64_streq(c->path, h.path);
        // RFC 6265 § 5.3 step 11.2: a script may not touch an HttpOnly
        // cookie of its name, domain and path, whichever host-only flag
        // either has: one set beside it would ride the same requests.
        if (identity && script && c->http_only) {
            jar_unlock(jar);
            return;
        }
        if (identity && c->host_only == !h.have_domain)
            same = i;
    }
    // §5.3 step 11: a cookie replaces its namesake, keeping its age; one
    // already expired deletes it and is not kept.
    int64_t created = now;
    uint64_t order = jar->next_order++;
    // The namesake was one a file keeps, or a session cookie set in such a
    // one's place that the file has still to hear of: either way the file
    // holds a line in this place, and this cookie is what it says now.
    bool was_kept = false;
    if (same >= 0) {
        created = jar->cookies[same].created;
        order = jar->cookies[same].order;
        was_kept = jar->cookies[same].expiry != INT64_MAX || jar->cookies[same].changed != 0;
        if (was_kept && expiry <= now)
            gone_note(jar, &jar->cookies[same]);
        drop(jar, same);
    }
    // A cookie set already expired is a site's removal, which the links
    // hear of; so is a replacement there was no memory to store, since the
    // namesake is gone all the same.
    Cookie *c = expiry > now ? insert(jar, h.name, h.nlen, h.value, h.vlen, domain, h.path) : NULL;
    if (c == NULL) {
        if (same >= 0)
            link_gone(jar, h.name, h.nlen, domain, h.path, !h.have_domain, 0);
        jar_unlock(jar);
        return;
    }
    c->expiry = expiry;
    c->created = created;
    c->order = order;
    c->used = jar->next_use++;
    c->host_only = !h.have_domain;
    c->secure = h.secure;
    c->http_only = h.http_only;
    c->same_site = h.same_site;
    // A cookie a file keeps, or one in the place of one, is a change the
    // file has still to hear; a session cookie beside nothing kept is not.
    if (expiry != INT64_MAX || was_kept) {
        c->changed = ++jar->changes;
        gone_forget(jar, c);
    }
    // Every stored set is told, a replacement by the same value too: the
    // sender's change is cheap to tell, and the receiver lets one that
    // changes nothing go by (way_jar_apply).
    stored(jar, c, 0);
    jar_unlock(jar);
}

void way_jar_hear(way_jar_t *jar, const os64_url_t *from, bool encrypted, const char *value,
                  size_t len, int64_t now)
{
    hear(jar, from, encrypted, value, len, now, false);
}

// ── Sending ─────────────────────────────────────────────────────────────

// §5.4 step 2: the longer path first, then the older.
static bool before(const Cookie *a, const Cookie *b)
{
    size_t la = os64_strlen(a->path), lb = os64_strlen(b->path);
    return la != lb ? la > lb : older(a, b);
}

// A cookie's bytes in a Cookie header, without the "; " before it.
static size_t spelled(const Cookie *c)
{
    size_t nlen = os64_strlen(c->name);
    return nlen + (nlen > 0 ? 1 : 0) + os64_strlen(c->value);
}

enum { PICK_NO = 0, PICK_MATCHES, PICK_SENT };

// Which of two cookies is kept first when not all fit (pick_to_send): an
// HttpOnly one before one that is not, and then the newer.
static bool kept_before(const Cookie *a, const Cookie *b)
{
    return a->http_only != b->http_only ? a->http_only : older(b, a);
}

// WHICH COOKIES GO WHEN NOT ALL FIT: the HttpOnly ones first and then the
// rest, the newest first within each, as many as fit, each taken whole (a
// smaller one may still fit after a larger one did not). RFC 6265 § 5.4
// orders the header and says nothing of which to leave out, and its order
// — the oldest first — would cut exactly the cookies a site set last,
// which after a login are the login: a session cookie is created when the
// person signs in, after everything the site set on the visits before. And
// a session is the server's own memory, which it sets HttpOnly so no
// script reads it, where the cookies a page's scripts set (analytics,
// consent, a test's bucket) can never be HttpOnly: so those are what is cut
// first, however new. The ones chosen are still written in the RFC's order
// (cookies()). Answers how many matching cookies were left out.
static int32_t pick_to_send(way_jar_t *jar, size_t room)
{
    size_t used = 0;
    int32_t taken = 0, left = 0;
    for (;;) {
        Cookie *first = NULL;
        for (int32_t i = 0; i < jar->n; i++) {
            Cookie *c = &jar->cookies[i];
            if (c->pick == PICK_MATCHES && (first == NULL || kept_before(c, first)))
                first = c;
        }
        if (first == NULL)
            return left;
        size_t need = (taken > 0 ? 2 : 0) + spelled(first);
        if (used + need <= room) {
            first->pick = PICK_SENT;
            used += need;
            taken++;
        } else {
            first->pick = PICK_NO;
            left++;
        }
    }
}

// `script`: the cookies a page's script reads (document.cookie), which
// leaves out the HttpOnly ones (RFC 6265 § 5.4 step 1).
static size_t cookies(way_jar_t *jar, const os64_url_t *to, bool encrypted, int64_t now,
                      char *out, size_t cap, int32_t *left_out, bool script)
{
    if (left_out != NULL)
        *left_out = 0;
    if (cap > 0)
        out[0] = '\0';
    // No room is still asked: every cookie that matches is counted in
    // `left_out`, which is how a caller learns it needs room at all.
    if (jar == NULL || to == NULL)
        return 0;
    size_t rn = path_length(to->path);
    size_t used = 0;
    os64_lock_acquire(&jar->lock);
    if (jar->refusing) {
        jar_unlock(jar);
        return 0;
    }
    purge_expired(jar, now);
    // Which match, and the room they take together: all of them go when
    // they fit, and those pick_to_send keeps first when they do not.
    size_t all = 0;
    int32_t matching = 0;
    for (int32_t i = 0; i < jar->n; i++) {
        Cookie *c = &jar->cookies[i];
        bool host = c->host_only ? os64_streq(to->host, c->domain) : domain_match(to->host, c->domain);
        bool match = host && path_match(to->path, rn, c->path) && !(c->secure && !encrypted) &&
                     !(script && c->http_only);
        c->pick = match ? PICK_SENT : PICK_NO;
        if (match)
            all += (matching++ > 0 ? 2 : 0) + spelled(c);
    }
    size_t room = cap > 0 ? cap - 1 : 0;        // the NUL's byte
    if (all > room) {
        for (int32_t i = 0; i < jar->n; i++)
            if (jar->cookies[i].pick == PICK_SENT)
                jar->cookies[i].pick = PICK_MATCHES;
        int32_t left = pick_to_send(jar, room);
        if (left_out != NULL)
            *left_out = left;
    }
    // Sent in order without sorting the jar: each pass takes the first
    // chosen cookie after the last one taken. The jar is small, and a
    // request asks once.
    const Cookie *last = NULL;
    for (;;) {
        Cookie *next = NULL;
        for (int32_t i = 0; i < jar->n; i++) {
            Cookie *c = &jar->cookies[i];
            if (c->pick != PICK_SENT)
                continue;
            if (last != NULL && !before(last, c))
                continue;
            if (next == NULL || before(c, next))
                next = c;
        }
        if (next == NULL)
            break;
        last = next;
        size_t nlen = os64_strlen(next->name), vlen = os64_strlen(next->value);
        // The room was counted with spelled() above, so this does not
        // stop a cookie that was chosen; it guards `out` should the two
        // counts ever disagree.
        if (used + (used > 0 ? 2 : 0) + spelled(next) >= cap)
            break;
        if (used > 0) {
            out[used++] = ';';
            out[used++] = ' ';
        }
        os64_memcpy(out + used, next->name, nlen);
        used += nlen;
        if (nlen > 0)
            out[used++] = '=';
        os64_memcpy(out + used, next->value, vlen);
        used += vlen;
        out[used] = '\0';
        next->used = jar->next_use++;       // §5.4 step 3: sent is used
    }
    jar_unlock(jar);
    return used;
}

size_t way_jar_cookies(way_jar_t *jar, const os64_url_t *to, bool encrypted, int64_t now,
                       char *out, size_t cap, int32_t *left_out)
{
    return cookies(jar, to, encrypted, now, out, cap, left_out, false);
}

void way_jar_script_hear(way_jar_t *jar, const os64_url_t *from, bool encrypted, const char *value,
                         size_t len, int64_t now)
{
    hear(jar, from, encrypted, value, len, now, true);
}

size_t way_jar_script_cookies(way_jar_t *jar, const os64_url_t *to, bool encrypted, int64_t now,
                              char *out, size_t cap, int32_t *left_out)
{
    return cookies(jar, to, encrypted, now, out, cap, left_out, true);
}

int32_t way_jar_count(way_jar_t *jar)
{
    if (jar == NULL)
        return 0;
    os64_lock_acquire(&jar->lock);
    int32_t n = jar->n;
    jar_unlock(jar);
    return n;
}

// ── Kept across restarts ────────────────────────────────────────────────
//
// THE FILE IS NETSCAPE'S cookies.txt (1994), as curl and wget write it: a
// line a cookie, seven fields between tabs — the domain, whether it
// includes the names under it (TRUE, with the domain spelled with a leading
// dot) or is the host's alone (FALSE), the path, whether it is Secure, its
// expiry in seconds since 1970, its name, its value — and the domain
// prefixed `#HttpOnly_` for an HttpOnly cookie. SameSite has no field: a
// cookie read from the file has none, which the jar does not judge by yet.
// A session cookie is never written, and an expired one never written nor
// read; curl's session lines (expiry 0) are read as what they say, a
// session that has ended.

static const char kFileHead[] =
    "# Netscape HTTP Cookie File\n"
    "# yonder's cookies: the sites you are signed in to. Whoever can read this file\n"
    "# can sign in as you. Clear cookies, in yonder's Settings, empties it.\n";

// The latest expiry a line holds: eighteen digits, all the reader takes
// (line_expiry). A cookie set to last longer — a Max-Age past any calendar
// — is written as lasting this long, some thirty billion years.
#define FILE_EXPIRY_MAX 999999999999999999LL

// Whether a field may go into a line: nothing that would end a field or
// the line, nor any other control byte.
static bool field_ok(const char *s)
{
    for (; *s != '\0'; s++)
        if ((unsigned char)*s < 0x20 || *s == 0x7f)
            return false;
    return true;
}

// Indices of cookies, oldest first by older(): a merge sort from the
// bottom up, `tmp` as long as `idx`.
static void by_age(const Cookie *cookies, int32_t *idx, int32_t *tmp, int32_t n)
{
    for (int32_t width = 1; width < n; width *= 2) {
        for (int32_t lo = 0; lo < n; lo += 2 * width) {
            int32_t mid = lo + width < n ? lo + width : n;
            int32_t hi = lo + 2 * width < n ? lo + 2 * width : n;
            int32_t a = lo, b = mid, k = lo;
            while (a < mid && b < hi)
                tmp[k++] = older(&cookies[idx[b]], &cookies[idx[a]]) ? idx[b++] : idx[a++];
            while (a < mid)
                tmp[k++] = idx[a++];
            while (b < hi)
                tmp[k++] = idx[b++];
        }
        os64_memcpy(idx, tmp, (size_t)n * sizeof(*idx));
    }
}

_Static_assert(sizeof(kFileHead) <= WAY_JAR_TEXT_MAX - (size_t)WAY_COOKIES_MAX * WAY_JAR_LINE_MAX,
               "WAY_JAR_TEXT_MAX leaves the file's head too little room");

// `c`'s line, its newline included, into `out`: the length, or 0 when it
// does not fit in `cap` with a NUL.
static size_t spell_line(const Cookie *c, char *out, size_t cap)
{
    int w = os64_snprintf(out, cap, "%s%s%s\t%s\t%s\t%s\t%ld\t%s\t%s\n", c->http_only ? "#HttpOnly_" : "",
                          c->host_only ? "" : ".", c->domain, c->host_only ? "FALSE" : "TRUE", c->path,
                          c->secure ? "TRUE" : "FALSE",
                          (long)(c->expiry < FILE_EXPIRY_MAX ? c->expiry : FILE_EXPIRY_MAX), c->name, c->value);
    return w > 0 && (size_t)w < cap ? (size_t)w : 0;
}

static bool round_trips(const Cookie *c, int64_t now, char *scratch);

char *way_jar_text(way_jar_t *jar, int64_t now, size_t *len)
{
    *len = 0;
    if (jar == NULL)
        return NULL;
    char *scratch = os64_malloc(WAY_JAR_LINE_MAX);
    if (scratch == NULL)
        return NULL;
    os64_lock_acquire(&jar->lock);
    int32_t n = 0;
    size_t need = sizeof(kFileHead);
    for (int32_t i = 0; i < jar->n; i++) {
        Cookie *c = &jar->cookies[i];
        c->pick = round_trips(c, now, scratch) ? PICK_MATCHES : PICK_NO;
        if (c->pick == PICK_NO)
            continue;
        n++;
        // "#HttpOnly_" "." domain, two flags, the path, an expiry of at
        // most twenty digits, the name, the value, six tabs and a newline.
        need += 10 + 1 + os64_strlen(c->domain) + 5 + os64_strlen(c->path) + 5 + 20 +
                os64_strlen(c->name) + os64_strlen(c->value) + 7;
    }
    int32_t *idx = os64_malloc((size_t)(n > 0 ? n : 1) * 2 * sizeof(int32_t));
    char *text = os64_malloc(need);
    if (idx == NULL || text == NULL) {
        jar_unlock(jar);
        os64_free(scratch);
        os64_free(idx);
        os64_free(text);
        return NULL;
    }
    int32_t k = 0;
    for (int32_t i = 0; i < jar->n; i++)
        if (jar->cookies[i].pick == PICK_MATCHES)
            idx[k++] = i;
    by_age(jar->cookies, idx, idx + n, n);
    size_t at = sizeof(kFileHead) - 1;
    os64_memcpy(text, kFileHead, at);
    for (int32_t i = 0; i < n; i++)
        at += spell_line(&jar->cookies[idx[i]], text + at, need - at);
    jar_unlock(jar);
    os64_free(scratch);
    os64_free(idx);
    text[at] = '\0';
    *len = at;
    return text;
}

// One line's cookie: the jar's own rules over what the line says, as if
// the cookie were set by its domain over a connection as safe as it
// claims. A domain cookie on a public suffix is refused: no Set-Cookie
// makes one, since §5.3 step 5 keeps such a Domain host-only from the
// suffix itself and refuses it from anywhere else.
typedef struct {
    Heard h;
    int64_t expiry;
    bool host_only;
} Line;

static int64_t line_expiry(const char *s)
{
    int64_t v = 0;
    size_t n = 0;
    // Eighteen digits at most (FILE_EXPIRY_MAX), which no sum below can
    // carry past INT64_MAX.
    for (; s[n] != '\0'; n++) {
        if (!digit(s[n]) || n == 18)
            return -1;
        v = v * 10 + (s[n] - '0');
    }
    return n == 0 ? -1 : v;
}

enum { LINE_COOKIE, LINE_NONE, LINE_REFUSED };

// `line` (NUL-terminated, the caller's to cut up) as a cookie line. NONE
// for a comment, a blank line, a session line and an expired one.
static int line_read(char *line, int64_t now, Line *out)
{
    os64_memset(out, 0, sizeof(*out));
    bool http_only = false;
    if (starts_nocase(line, os64_strlen(line), "#HttpOnly_")) {
        http_only = true;
        line += 10;
    } else if (line[0] == '#' || line[0] == '\0') {
        return LINE_NONE;
    }
    char *field[7];
    int32_t fields = 0;
    for (char *p = line;;) {
        if (fields == 7)
            return LINE_REFUSED;
        field[fields++] = p;
        while (*p != '\0' && *p != '\t')
            p++;
        if (*p == '\0')
            break;
        *p++ = '\0';
    }
    if (fields != 7)
        return LINE_REFUSED;
    int64_t expiry = line_expiry(field[4]);
    if (expiry < 0)
        return LINE_REFUSED;
    if (expiry == 0 || expiry <= now)
        return LINE_NONE;
    bool sub = os64_streq(field[1], "TRUE"), secure = os64_streq(field[3], "TRUE");
    if ((!sub && !os64_streq(field[1], "FALSE")) || (!secure && !os64_streq(field[3], "FALSE")))
        return LINE_REFUSED;
    const char *domain = field[0][0] == '.' ? field[0] + 1 : field[0];
    size_t dlen = os64_strlen(domain), plen = os64_strlen(field[2]);
    Heard *h = &out->h;
    if (dlen == 0 || dlen >= sizeof(h->domain) || plen == 0 || plen >= sizeof(h->path) || field[2][0] != '/' ||
        !field_ok(domain) || !field_ok(field[2]))
        return LINE_REFUSED;
    for (size_t i = 0; i < dlen; i++) {
        if (domain[i] == ' ' || domain[i] == '/' || (domain[i] == '.' && (i == 0 || domain[i - 1] == '.')))
            return LINE_REFUSED;
        h->domain[i] = lower(domain[i]);
    }
    h->domain[dlen] = '\0';
    h->have_domain = sub;
    os64_memcpy(h->path, field[2], plen + 1);
    h->have_path = true;
    h->name = field[5];
    h->nlen = os64_strlen(field[5]);
    h->value = field[6];
    h->vlen = os64_strlen(field[6]);
    // What no Set-Cookie could have made: a name holding '=' or ';', a value
    // holding ';', each a byte where the header's parse splits, and white
    // space at either end of either, which heard() takes off.
    if (os64_strchr(field[5], '=') != NULL || os64_strchr(field[5], ';') != NULL ||
        os64_strchr(field[6], ';') != NULL || padded(h->name, h->nlen) || padded(h->value, h->vlen))
        return LINE_REFUSED;
    h->secure = secure;
    h->http_only = http_only;
    // judged() takes a public suffix's Domain as host-only, which is how
    // it says a domain line names one.
    if (!judged(h, h->domain, h->path, secure) || h->have_domain != sub)
        return LINE_REFUSED;
    out->expiry = expiry;
    out->host_only = !sub;
    return LINE_COOKIE;
}

// WHETHER A FILE KEEPS `c`: one with an expiry not yet passed at `now`
// whose line the reader takes back as the same cookie. The writer and a
// following ask this one question, so a cookie no line can hold (one with
// a byte that would break its line) is never written, and is the jar's
// alone, as a session cookie is: no following lets it go for want of a
// line. An expired one is no line the reader takes either. `scratch` is
// WAY_JAR_LINE_MAX bytes.
static bool round_trips(const Cookie *c, int64_t now, char *scratch)
{
    if (c->expiry == INT64_MAX)
        return false;
    size_t n = spell_line(c, scratch, WAY_JAR_LINE_MAX);
    if (n == 0)
        return false;
    scratch[n - 1] = '\0';                  // the newline
    Line l;
    return line_read(scratch, now, &l) == LINE_COOKIE && l.host_only == c->host_only &&
           l.h.secure == c->secure && l.h.http_only == c->http_only && os64_streq(l.h.name, c->name) &&
           os64_streq(l.h.value, c->value) && os64_streq(l.h.domain, c->domain) &&
           os64_streq(l.h.path, c->path);
}

// A cookie this jar has a change to of its own that a file has not heard
// — set, or let go — which outranks whatever a file says of it.
static bool changed_here(const way_jar_t *jar, const Cookie *probe)
{
    for (int32_t i = 0; i < jar->n; i++) {
        const Cookie *c = &jar->cookies[i];
        if (c->changed != 0 &&
            same_cookie(c->name, c->domain, c->path, c->host_only, probe->name, probe->domain, probe->path,
                        probe->host_only))
            return true;
    }
    return gone_find(jar, probe) >= 0;
}

// `c` (from another jar, or a line) into this one in place of its
// namesake, which keeps its age and its last use; a new one is the jar's
// newest, made at `now`, and its least used. Newest, not `c`'s own age: a
// file holds no age, so the cookies a jar read from one were made when it
// was read, and an older `c` would sort before every one of them — a new
// login the oldest cookie in the file, the first the budget cuts. The
// limits are the caller's to hold once its whole batch is in
// (enforce_every). Under the lock. False on no memory, the namesake left
// as it was.
static bool put_in(way_jar_t *jar, const Cookie *c, int64_t now)
{
    int64_t created = now;
    uint64_t order = jar->next_order++, used = 0;
    int32_t same = -1;
    for (int32_t i = 0; i < jar->n && same < 0; i++) {
        const Cookie *o = &jar->cookies[i];
        if (same_cookie(o->name, o->domain, o->path, o->host_only, c->name, c->domain, c->path, c->host_only)) {
            created = o->created;
            order = o->order;
            used = o->used;
            same = i;
        }
    }
    if (insert(jar, c->name, os64_strlen(c->name), c->value, os64_strlen(c->value), c->domain, c->path) == NULL)
        return false;
    // The namesake goes now the new cookie is in; drop() moves the last
    // record, the new one, into its place.
    Cookie *n = &jar->cookies[jar->n - 1];
    if (same >= 0) {
        drop(jar, same);
        n = &jar->cookies[same];
    }
    n->expiry = c->expiry;
    n->created = created;
    n->order = order;
    n->used = used;
    n->host_only = c->host_only;
    n->secure = c->secure;
    n->http_only = c->http_only;
    n->same_site = c->same_site;
    return true;
}

// A file's text into the jar (way_jar_read), and when `follow`, every
// cookie a file keeps that the jar has no change to of its own and the
// text does not hold let go after (way_jar_follow) — but only when the
// whole text was read: a cookie a read short of memory did not reach is
// not one the file let go. The limits are held last (enforce_every).
static void read_text(way_jar_t *jar, const char *text, size_t len, int64_t now, way_jar_read_t *report,
                      bool follow)
{
    way_jar_read_t mine;
    if (report == NULL)
        report = &mine;
    os64_memset(report, 0, sizeof(*report));
    if (jar == NULL || (text == NULL && len > 0))
        return;
    char *line = os64_malloc(WAY_JAR_LINE_MAX);
    if (line == NULL) {
        report->short_of_memory = true;
        return;
    }
    os64_lock_acquire(&jar->lock);
    // Marked: the cookies a file keeps (round_trips) with no change of the
    // jar's own, which a line must name for them to stay. A replaced one
    // goes with its mark, and its replacement has none. `line` is free
    // until the first line is read.
    for (int32_t i = 0; i < jar->n; i++) {
        Cookie *c = &jar->cookies[i];
        c->pick = follow && c->changed == 0 && round_trips(c, now, line) ? PICK_MATCHES : PICK_NO;
    }
    for (size_t at = 0; at < len && !jar->refusing && !report->short_of_memory;) {
        size_t end = at;
        while (end < len && text[end] != '\n')
            end++;
        size_t n = end - at;
        if (n > 0 && text[end - 1] == '\r')
            n--;
        bool whole = n < WAY_JAR_LINE_MAX && os64_memchr(text + at, '\0', n) == NULL;
        if (whole) {
            os64_memcpy(line, text + at, n);
            line[n] = '\0';
        }
        at = end + 1;
        Line l;
        int kind = whole ? line_read(line, now, &l) : LINE_REFUSED;
        if (kind == LINE_NONE)
            continue;
        if (kind == LINE_REFUSED) {
            report->refused++;
            continue;
        }
        // The line as a cookie: its name and value are fields of `line`,
        // each ended by the NUL line_read put in its tab's place, until
        // put_in copies them.
        Cookie c = {.name = (char *)l.h.name, .value = (char *)l.h.value, .domain = l.h.domain,
                    .path = l.h.path, .expiry = l.expiry, .host_only = l.host_only,
                    .secure = l.h.secure, .http_only = l.h.http_only};
        bool mine = changed_here(jar, &c);
        bool read = mine || put_in(jar, &c, now);
        report->read += read;
        report->short_of_memory |= !read;
        // A line the jar took is another window's cookie, newer than a
        // removal of it waiting to be told, which would take it from the
        // linked windows too. What a line says is not told: every window
        // follows the file itself.
        if (read && !mine)
            told_forget(jar, &c);
    }
    if (follow && !jar->refusing && !report->short_of_memory) {
        for (int32_t i = 0; i < jar->n;) {
            if (jar->cookies[i].pick == PICK_MATCHES)
                drop(jar, i);
            else
                i++;
        }
    }
    enforce_every(jar);
    jar_unlock(jar);
    os64_free(line);
}

void way_jar_read(way_jar_t *jar, const char *text, size_t len, int64_t now, way_jar_read_t *report)
{
    read_text(jar, text, len, now, report, false);
}

void way_jar_follow(way_jar_t *jar, const char *text, size_t len, int64_t now, way_jar_read_t *report)
{
    read_text(jar, text, len, now, report, true);
}

bool way_jar_overlay(way_jar_t *to, way_jar_t *from, uint64_t through, int64_t now)
{
    if (to == NULL || from == NULL || to == from)
        return false;
    bool whole = true;
    os64_lock_acquire(&from->lock);
    os64_lock_acquire(&to->lock);
    for (int32_t i = 0; i < from->ngone; i++) {
        const Gone *g = &from->gone[i];
        if (g->changed > through)
            continue;
        for (int32_t k = 0; k < to->n; k++) {
            const Cookie *c = &to->cookies[k];
            if (same_cookie(c->name, c->domain, c->path, c->host_only, g->name, g->domain, g->path, g->host_only)) {
                drop(to, k);
                break;
            }
        }
    }
    // The changes oldest first (by_age): a cookie new to `to` is its newest
    // as it goes in (put_in), so the order they go in is the order the file
    // keeps their ages in, and where `from` happens to hold them (a drop
    // moves its last record) must not decide which a restart calls newest.
    int32_t *idx = os64_malloc((size_t)(from->n > 0 ? from->n : 1) * 2 * sizeof(int32_t));
    int32_t n = 0;
    whole = idx != NULL;
    for (int32_t i = 0; i < from->n && whole; i++)
        if (from->cookies[i].changed != 0 && from->cookies[i].changed <= through)
            idx[n++] = i;
    if (whole)
        by_age(from->cookies, idx, idx + n, n);
    for (int32_t i = 0; i < n && whole; i++) {
        const Cookie *c = &from->cookies[idx[i]];
        if (c->expiry != INT64_MAX && c->expiry > now) {
            whole = put_in(to, c, now);
            continue;
        }
        // A session cookie in a kept one's place: the kept one goes.
        for (int32_t k = 0; k < to->n; k++) {
            const Cookie *o = &to->cookies[k];
            if (same_cookie(o->name, o->domain, o->path, o->host_only, c->name, c->domain, c->path, c->host_only)) {
                drop(to, k);
                break;
            }
        }
    }
    enforce_every(to);
    Ring ring_to = ring_take(to), ring_from = ring_take(from);
    os64_lock_release(&to->lock);
    os64_lock_release(&from->lock);
    ring_call(ring_to);
    ring_call(ring_from);
    os64_free(idx);
    return whole;
}

uint64_t way_jar_changes(way_jar_t *jar)
{
    if (jar == NULL)
        return 0;
    os64_lock_acquire(&jar->lock);
    uint64_t n = jar->changes;
    jar_unlock(jar);
    return n;
}

void way_jar_saved(way_jar_t *jar, uint64_t through)
{
    if (jar == NULL)
        return;
    os64_lock_acquire(&jar->lock);
    for (int32_t i = 0; i < jar->n; i++)
        if (jar->cookies[i].changed <= through)
            jar->cookies[i].changed = 0;
    for (int32_t i = 0; i < jar->ngone;)
        if (jar->gone[i].changed <= through)
            gone_drop(jar, i);
        else
            i++;
    jar_unlock(jar);
}

void way_jar_clear(way_jar_t *jar)
{
    if (jar == NULL)
        return;
    os64_lock_acquire(&jar->lock);
    for (int32_t i = 0; i < jar->n; i++) {
        const Cookie *c = &jar->cookies[i];
        link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, 0);
        os64_free(c->name);
    }
    jar->n = 0;
    gone_clear(jar);
    jar_unlock(jar);
}

void way_jar_refuse(way_jar_t *jar, bool refuse)
{
    if (jar == NULL)
        return;
    os64_lock_acquire(&jar->lock);
    jar->refusing = refuse;
    jar_unlock(jar);
}

bool way_jar_refusing(way_jar_t *jar)
{
    if (jar == NULL)
        return true;
    os64_lock_acquire(&jar->lock);
    bool refusing = jar->refusing;
    jar_unlock(jar);
    return refusing;
}

// ── Linked windows ──────────────────────────────────────────────────────
//
// A CHANGE ON A LINK is an entry of bytes (jar.h has the order and why):
//
//   op          u8      0 a cookie set, 1 a cookie let go
//   name        u16 + bytes    (with the value, 1 to WAY_COOKIE_BYTES_MAX
//   value       u16 + bytes     together; a removal has no value)
//   domain      u16 + bytes    1 to OS64_URL_HOST_MAX - 1, no control byte
//   path        u16 + bytes    1 to OS64_URL_PATH_MAX - 1, from '/', no NUL
//   flags       u8      1 host-only, 2 Secure, 4 HttpOnly (a removal: 1 only)
//   same_site   u8      a set's, below SAMESITE_STRICT + 1
//   expiry      i64     a set's, INT64_MAX for a session cookie
//   created     i64     a set's
//
// numbers little-endian. The bounds are what a jar can hold, so a peer
// that writes past one is a broken build, and the whole record is refused.

enum { CHANGE_SET = 0, CHANGE_GONE = 1 };
enum { FLAG_HOST_ONLY = 1, FLAG_SECURE = 2, FLAG_HTTP_ONLY = 4 };

_Static_assert(OS64_URL_PATH_MAX <= 65536 && OS64_URL_HOST_MAX <= 65536 && WAY_COOKIE_BYTES_MAX < 65536,
               "a change's lengths are sixteen bits");
_Static_assert(WAY_JAR_CHANGE_MAX >= 1 + 2 + 2 + WAY_COOKIE_BYTES_MAX + 2 + (OS64_URL_HOST_MAX - 1) + 2 +
                                         (OS64_URL_PATH_MAX - 1) + 1 + 1 + 8 + 8,
               "WAY_JAR_CHANGE_MAX holds the longest change");

static size_t set_size(const Cookie *c)
{
    return 1 + 2 + os64_strlen(c->name) + 2 + os64_strlen(c->value) + 2 + os64_strlen(c->domain) + 2 +
           os64_strlen(c->path) + 1 + 1 + 8 + 8;
}

static size_t gone_size(const Told *t)
{
    return 1 + 2 + os64_strlen(t->name) + 2 + os64_strlen(t->domain) + 2 + os64_strlen(t->path) + 1;
}

static uint8_t *put_u16(uint8_t *at, size_t v)
{
    at[0] = (uint8_t)v;
    at[1] = (uint8_t)(v >> 8);
    return at + 2;
}

static uint8_t *put_i64(uint8_t *at, int64_t v)
{
    for (int i = 0; i < 8; i++)
        at[i] = (uint8_t)((uint64_t)v >> (8 * i));
    return at + 8;
}

static uint8_t *put_text(uint8_t *at, const char *s)
{
    size_t n = os64_strlen(s);
    at = put_u16(at, n);
    os64_memcpy(at, s, n);
    return at + n;
}

static uint8_t *write_set(uint8_t *at, const Cookie *c)
{
    *at++ = CHANGE_SET;
    at = put_text(at, c->name);
    at = put_text(at, c->value);
    at = put_text(at, c->domain);
    at = put_text(at, c->path);
    *at++ = (uint8_t)((c->host_only ? FLAG_HOST_ONLY : 0) | (c->secure ? FLAG_SECURE : 0) |
                      (c->http_only ? FLAG_HTTP_ONLY : 0));
    *at++ = (uint8_t)c->same_site;
    at = put_i64(at, c->expiry);
    return put_i64(at, c->created);
}

static uint8_t *write_gone(uint8_t *at, const Told *t)
{
    *at++ = CHANGE_GONE;
    at = put_text(at, t->name);
    at = put_text(at, t->domain);
    at = put_text(at, t->path);
    *at++ = t->host_only ? FLAG_HOST_ONLY : 0;
    return at;
}

// Tellings in stamp order: a merge sort from the bottom up, `tmp` as long
// as `t`.
static void by_stamp(Telling *t, Telling *tmp, int32_t n)
{
    for (int32_t width = 1; width < n; width *= 2) {
        for (int32_t lo = 0; lo < n; lo += 2 * width) {
            int32_t mid = lo + width < n ? lo + width : n;
            int32_t hi = lo + 2 * width < n ? lo + 2 * width : n;
            int32_t a = lo, b = mid, k = lo;
            while (a < mid && b < hi)
                tmp[k++] = t[b].told < t[a].told ? t[b++] : t[a++];
            while (a < mid)
                tmp[k++] = t[a++];
            while (b < hi)
                tmp[k++] = t[b++];
        }
        os64_memcpy(t, tmp, (size_t)n * sizeof(*t));
    }
}

static void unwatch(way_jar_t *jar)
{
    for (int32_t i = 0; i < jar->n; i++) {
        jar->cookies[i].told = 0;
        jar->cookies[i].from = 0;
    }
    told_clear(jar);
    jar->heard = 0;
    jar->watching = false;
    jar->ring = NULL;
    jar->ring_ctx = NULL;
    jar->rung = jar->ring_owed = false;
}

bool way_jar_watch(way_jar_t *jar, bool whole, int64_t now, void (*ring)(void *), void *ctx)
{
    if (jar == NULL)
        return false;
    char *line = os64_malloc(WAY_JAR_LINE_MAX);
    if (line == NULL)
        return false;
    os64_lock_acquire(&jar->lock);
    if (!jar->watching) {
        jar->watching = true;
        jar->ring = NULL;
        // The cookies the other window cannot read from the file, then
        // the removals the file has not heard of.
        for (int32_t i = 0; i < jar->n; i++) {
            Cookie *c = &jar->cookies[i];
            if (whole || c->changed != 0 || !round_trips(c, now, line))
                link_set(jar, c, 0);
        }
        int32_t kept = 0;
        for (int32_t i = 0; i < jar->ngone; i++) {
            const Gone *g = &jar->gone[i];
            link_gone(jar, g->name, os64_strlen(g->name), g->domain, g->path, g->host_only, 0);
            kept += told_find(jar, g->name, os64_strlen(g->name), g->domain, g->path, g->host_only) >= 0;
        }
        if (kept < jar->ngone) {
            unwatch(jar);
            jar_unlock(jar);
            os64_free(line);
            return false;
        }
        // The stamps just given owe no ring: the face tells a new link
        // from stamp 0 at its next turn.
        jar->rung = jar->ring_owed = false;
    }
    jar->ring = ring;
    jar->ring_ctx = ctx;
    jar_unlock(jar);
    os64_free(line);
    return true;
}

void way_jar_unwatch(way_jar_t *jar)
{
    if (jar == NULL)
        return;
    os64_lock_acquire(&jar->lock);
    unwatch(jar);
    os64_free(jar->tellings);
    jar->tellings = NULL;
    jar->tellcap = 0;
    jar_unlock(jar);
}

uint64_t way_jar_tells(const way_jar_t *jar)
{
    return jar != NULL ? __atomic_load_n(&jar->tells, __ATOMIC_ACQUIRE) : 0;
}

uint64_t way_jar_forgotten(way_jar_t *jar)
{
    if (jar == NULL)
        return 0;
    os64_lock_acquire(&jar->lock);
    uint64_t n = jar->forgotten;
    jar_unlock(jar);
    return n;
}

size_t way_jar_tell(way_jar_t *jar, uint64_t after, uint8_t skip, uint8_t *out, size_t cap, uint64_t *through)
{
    *through = after;
    if (jar == NULL)
        return 0;
    os64_lock_acquire(&jar->lock);
    jar->rung = false;
    if (!jar->watching || jar->refusing) {
        if (jar->watching)
            *through = jar->tells;
        jar_unlock(jar);
        return 0;
    }
    // Everything stamped after `after`, in stamp order, twice over: the
    // second half is the sort's.
    int32_t n = 0, most = jar->n + jar->ntold;
    if (most * 2 > jar->tellcap) {
        int32_t want = most * 2 > 32 ? most * 2 : 32;
        Telling *grown = os64_realloc(jar->tellings, (size_t)want * sizeof(Telling));
        if (grown == NULL) {
            jar_unlock(jar);
            return 0;
        }
        jar->tellings = grown;
        jar->tellcap = want;
    }
    Telling *t = jar->tellings;
    for (int32_t i = 0; i < jar->n; i++)
        if (jar->cookies[i].told > after)
            t[n++] = (Telling){jar->cookies[i].told, i, false};
    for (int32_t i = 0; i < jar->ntold; i++)
        if (jar->told_gone[i].told > after)
            t[n++] = (Telling){jar->told_gone[i].told, i, true};
    by_stamp(t, t + n, n);
    // The longest run from the oldest that fits: what it covers is told
    // through its last stamp, and a change from `skip` costs nothing.
    size_t used = 0;
    int32_t take = 0;
    uint64_t upto = after;
    for (; take < n; take++) {
        uint8_t from = t[take].gone ? jar->told_gone[t[take].index].from : jar->cookies[t[take].index].from;
        size_t size = skip != 0 && from == skip ? 0
                      : t[take].gone            ? gone_size(&jar->told_gone[t[take].index])
                                                : set_size(&jar->cookies[t[take].index]);
        if (used + size > cap)
            break;
        used += size;
        upto = t[take].told;
    }
    // Every change taken: the bytes cover through the latest stamp, past
    // the stamps of changes since overwritten or forgotten.
    *through = take == n ? jar->tells : upto;
    uint8_t *at = out;
    for (int32_t i = 0; i < take; i++) {
        if (t[i].gone) {
            const Told *g = &jar->told_gone[t[i].index];
            if (skip == 0 || g->from != skip)
                at = write_gone(at, g);
        } else {
            const Cookie *c = &jar->cookies[t[i].index];
            if (skip == 0 || c->from != skip)
                at = write_set(at, c);
        }
    }
    jar_unlock(jar);
    return (size_t)(at - out);
}

// One entry read, as spans of the record's bytes.
typedef struct {
    uint8_t op, flags, same_site;
    const char *name, *value, *domain, *path;
    size_t nlen, vlen, dlen, plen;
    int64_t expiry, created;
} Change;

static bool get_u8(const uint8_t *b, size_t len, size_t *at, uint8_t *v)
{
    if (len - *at < 1)
        return false;
    *v = b[(*at)++];
    return true;
}

static bool get_text(const uint8_t *b, size_t len, size_t *at, const char **s, size_t *n)
{
    if (len - *at < 2)
        return false;
    *n = (size_t)b[*at] | (size_t)b[*at + 1] << 8;
    *at += 2;
    if (len - *at < *n)
        return false;
    *s = (const char *)b + *at;
    *at += *n;
    return true;
}

static bool get_i64(const uint8_t *b, size_t len, size_t *at, int64_t *v)
{
    if (len - *at < 8)
        return false;
    uint64_t u = 0;
    for (int i = 0; i < 8; i++)
        u |= (uint64_t)b[*at + i] << (8 * i);
    *v = (int64_t)u;
    *at += 8;
    return true;
}

// A domain no jar holds: a control byte, which no host has.
static bool domain_ok(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f)
            return false;
    return true;
}

// The entry at `*at`, held to the bounds of jar.h's format. False for one
// that breaks them.
static bool change_read(const uint8_t *b, size_t len, size_t *at, Change *e)
{
    os64_memset(e, 0, sizeof(*e));
    if (!get_u8(b, len, at, &e->op) || (e->op != CHANGE_SET && e->op != CHANGE_GONE))
        return false;
    if (!get_text(b, len, at, &e->name, &e->nlen))
        return false;
    if (e->op == CHANGE_SET && !get_text(b, len, at, &e->value, &e->vlen))
        return false;
    if (!get_text(b, len, at, &e->domain, &e->dlen) || !get_text(b, len, at, &e->path, &e->plen) ||
        !get_u8(b, len, at, &e->flags))
        return false;
    if (e->op == CHANGE_SET && (!get_u8(b, len, at, &e->same_site) || !get_i64(b, len, at, &e->expiry) ||
                                !get_i64(b, len, at, &e->created)))
        return false;
    size_t bytes = e->nlen + e->vlen;
    if ((e->op == CHANGE_SET && bytes == 0) || bytes > WAY_COOKIE_BYTES_MAX || !clean(e->name, e->nlen) ||
        !clean(e->value, e->vlen))
        return false;
    if (e->dlen == 0 || e->dlen >= OS64_URL_HOST_MAX || !domain_ok(e->domain, e->dlen))
        return false;
    if (e->plen == 0 || e->plen >= OS64_URL_PATH_MAX || e->path[0] != '/' ||
        os64_memchr(e->path, '\0', e->plen) != NULL)
        return false;
    uint8_t flags = e->op == CHANGE_SET ? (FLAG_HOST_ONLY | FLAG_SECURE | FLAG_HTTP_ONLY) : FLAG_HOST_ONLY;
    return (e->flags & ~flags) == 0 && e->same_site <= SAMESITE_STRICT;
}

// The cookie an entry names, or -1. Under the lock.
static int32_t change_find(const way_jar_t *jar, const Change *e, const char *domain, const char *path)
{
    bool host_only = (e->flags & FLAG_HOST_ONLY) != 0;
    for (int32_t i = 0; i < jar->n; i++) {
        const Cookie *c = &jar->cookies[i];
        if (c->host_only == host_only && os64_strlen(c->name) == e->nlen &&
            os64_memcmp(c->name, e->name, e->nlen) == 0 && os64_streq(c->domain, domain) &&
            os64_streq(c->path, path))
            return i;
    }
    return -1;
}

// Cookie `i` removed by link `from`, under the lock: noted for the file,
// and told to the other links.
static void removed(way_jar_t *jar, int32_t i, uint8_t from, way_jar_applied_t *counts)
{
    const Cookie *c = &jar->cookies[i];
    if (c->expiry != INT64_MAX || c->changed != 0)
        gone_note(jar, c);
    link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, from);
    drop(jar, i);
    counts->removed++;
}

// A set from link `from`, under the lock. The name and value are spans
// of the record; the domain and path, NUL-ended copies.
static void apply_set(way_jar_t *jar, const Change *e, const char *domain, const char *path, uint8_t from,
                      int64_t now, way_jar_applied_t *counts)
{
    int32_t same = change_find(jar, e, domain, path);
    // Past its expiry on the way: the sender's newer version is gone, so
    // the one this jar holds goes too, a removal from that link, which this
    // jar's other links hear. Their own clocks would not let go of the
    // version they hold.
    if (e->expiry <= now) {
        if (same >= 0)
            removed(jar, same, from, counts);
        else
            counts->dropped++;
        return;
    }
    bool secure = (e->flags & FLAG_SECURE) != 0, http_only = (e->flags & FLAG_HTTP_ONLY) != 0;
    bool was_kept = false;
    int64_t created = e->created;
    uint64_t order = 0;
    if (same >= 0) {
        const Cookie *o = &jar->cookies[same];
        // The same cookie as this jar holds: nothing changes, nothing is
        // stamped, nobody is rung.
        if (os64_strlen(o->value) == e->vlen && os64_memcmp(o->value, e->value, e->vlen) == 0 &&
            o->expiry == e->expiry && o->secure == secure && o->http_only == http_only &&
            o->same_site == (SameSite)e->same_site) {
            counts->same++;
            return;
        }
        created = o->created;
        order = o->order;
        was_kept = o->expiry != INT64_MAX || o->changed != 0;
    }
    Cookie *n = insert(jar, e->name, e->nlen, e->value, e->vlen, domain, path);
    if (n == NULL) {
        counts->dropped++;
        counts->short_of_memory = true;
        return;
    }
    if (same >= 0) {
        drop(jar, same);                // moves the new record, the last, into its place
        n = &jar->cookies[same];
    } else {
        order = jar->next_order++;
    }
    n->expiry = e->expiry;
    n->created = created;
    n->order = order;
    n->used = jar->next_use++;
    n->host_only = (e->flags & FLAG_HOST_ONLY) != 0;
    n->secure = secure;
    n->http_only = http_only;
    n->same_site = (SameSite)e->same_site;
    // A change the file keeps, numbered as hear numbers one: newer than
    // whatever the file holds of it until this window's own save.
    if (n->expiry != INT64_MAX || was_kept) {
        n->changed = ++jar->changes;
        gone_forget(jar, n);
    }
    counts->set++;
    counts->evicted += stored(jar, n, from);
}

// A removal from link `from`, under the lock.
static void apply_gone(way_jar_t *jar, const Change *e, const char *domain, const char *path, uint8_t from,
                       way_jar_applied_t *counts)
{
    int32_t same = change_find(jar, e, domain, path);
    if (same < 0) {
        counts->same++;
        return;
    }
    removed(jar, same, from, counts);
}

int32_t way_jar_tell_changes(const uint8_t *bytes, size_t length)
{
    if (bytes == NULL && length > 0)
        return -1;
    Change e;
    int32_t n = 0;
    for (size_t at = 0; at < length; n++)
        if (!change_read(bytes, length, &at, &e))
            return -1;
    return n;
}

bool way_jar_apply(way_jar_t *jar, const uint8_t *bytes, size_t length, uint8_t from, int64_t now,
                   way_jar_applied_t *counts)
{
    way_jar_applied_t mine;
    if (counts == NULL)
        counts = &mine;
    os64_memset(counts, 0, sizeof(*counts));
    if (jar == NULL || from == 0 || (bytes == NULL && length > 0))
        return false;
    // The whole record is read first: one entry that breaks the format
    // refuses all of it, with nothing changed.
    Change e;
    for (size_t at = 0; at < length;)
        if (!change_read(bytes, length, &at, &e))
            return false;
    char domain[OS64_URL_HOST_MAX], path[OS64_URL_PATH_MAX];
    os64_lock_acquire(&jar->lock);
    // The expired go before a limit is counted, as hear has them go.
    if (!jar->refusing)
        purge_expired(jar, now);
    for (size_t at = 0; at < length;) {
        change_read(bytes, length, &at, &e);
        if (jar->refusing) {
            counts->dropped++;
            continue;
        }
        os64_memcpy(domain, e.domain, e.dlen);
        domain[e.dlen] = '\0';
        os64_memcpy(path, e.path, e.plen);
        path[e.plen] = '\0';
        if (e.op == CHANGE_SET)
            apply_set(jar, &e, domain, path, from, now, counts);
        else
            apply_gone(jar, &e, domain, path, from, counts);
    }
    jar_unlock(jar);
    return true;
}

void way_jar_told(way_jar_t *jar, uint64_t oldest)
{
    if (jar == NULL)
        return;
    os64_lock_acquire(&jar->lock);
    jar->heard = oldest;
    for (int32_t i = 0; i < jar->ntold;)
        if (jar->told_gone[i].told <= oldest)
            told_drop(jar, i);
        else
            i++;
    jar_unlock(jar);
}

// ── A hop's lines ───────────────────────────────────────────────────────

int32_t way_hop_headers(way_jar_t *jar, const char *referrer, const os64_url_t *to,
                        bool encrypted, int64_t now, char *out, size_t cap)
{
    static const char kCookie[] = "Cookie: ", kReferer[] = "Referer: ";
    int32_t left = 0;
    size_t used = 0;
    if (cap == 0)
        return 0;
    out[0] = '\0';
    // "Cookie: " + the value + "\r\n" + the NUL, within WAY_COOKIE_LINE_MAX
    // whatever room the caller has: the rest is the Referer's.
    size_t line_cap = cap < WAY_COOKIE_LINE_MAX ? cap : WAY_COOKIE_LINE_MAX;
    if (line_cap > sizeof(kCookie) + 2) {
        size_t room = line_cap - (sizeof(kCookie) - 1) - 2;
        size_t n = way_jar_cookies(jar, to, encrypted, now, out + sizeof(kCookie) - 1, room, &left);
        if (n > 0) {
            os64_memcpy(out, kCookie, sizeof(kCookie) - 1);
            used = sizeof(kCookie) - 1 + n;
            out[used++] = '\r';
            out[used++] = '\n';
        }
        out[used] = '\0';
    }
    char ref[OS64_URL_REF_MAX];
    if (referrer != NULL && referrer[0] != '\0' && way_referrer(referrer, to, ref, sizeof(ref))) {
        size_t rn = os64_strlen(ref);
        if (used + sizeof(kReferer) - 1 + rn + 2 < cap) {
            os64_memcpy(out + used, kReferer, sizeof(kReferer) - 1);
            used += sizeof(kReferer) - 1;
            os64_memcpy(out + used, ref, rn);
            used += rn;
            out[used++] = '\r';
            out[used++] = '\n';
            out[used] = '\0';
        }
    }
    return left;
}

void way_cookies_short_note(way_cookies_short_t *s, const os64_url_t *to, int32_t left)
{
    if (s == NULL || to == NULL || left <= s->left)
        return;
    s->left = left;
    os64_strcopy(s->host, sizeof(s->host), to->host);
}

// ── Referer ─────────────────────────────────────────────────────────────

static uint16_t port_of(const os64_url_t *u)
{
    return u->port != 0 ? u->port : os64_streq(u->scheme, "https") ? 443 : 80;
}

bool way_referrer(const char *from, const os64_url_t *to, char *out, size_t cap)
{
    os64_url_t page;
    if (from == NULL || to == NULL || os64_url_parse(from, &page) != OS64_URL_OK)
        return false;
    bool web = os64_streq(page.scheme, "http") || os64_streq(page.scheme, "https");
    if (!web || (os64_streq(page.scheme, "https") && !os64_streq(to->scheme, "https")))
        return false;
    if (os64_streq(page.scheme, to->scheme) && os64_streq(page.host, to->host) &&
        port_of(&page) == port_of(to))
        return os64_url_spell(&page, out, cap);
    os64_strcopy(page.path, sizeof(page.path), "/");
    return os64_url_spell(&page, out, cap);
}
