// cache.c — the browser's cache (way/cache.h, CACHE.md): RFC 9111's rules
// as pure functions, and the store, a directory of one file per reply.

#include "internal.h"
#include "way/cache.h"
#include "way/jar.h"
#include "os64/date.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/lock.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"

// ── Reading what a reply said ───────────────────────────────────────────

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
}

static bool same_nocase(const char *a, size_t n, const char *b)
{
    size_t m = os64_strlen(b);
    if (n != m)
        return false;
    for (size_t i = 0; i < n; i++)
        if (lower(a[i]) != b[i])
            return false;
    return true;
}

static bool space(char c)
{
    return c == ' ' || c == '\t';
}

// The next comma-separated member of a list field, trimmed: its name up to
// an `=`, and its value after one (quotes taken off). False at the end.
typedef struct {
    const char *s;
    size_t at, len;
} Members;

static bool member(Members *m, const char **name, size_t *nlen, const char **value, size_t *vlen)
{
    while (m->at < m->len && (space(m->s[m->at]) || m->s[m->at] == ','))
        m->at++;
    if (m->at >= m->len)
        return false;
    size_t start = m->at;
    bool quoted = false;
    while (m->at < m->len && (quoted || m->s[m->at] != ',')) {
        // A quoted-pair inside a quoted string (RFC 9110 § 5.6.4) is one
        // character, whatever it is: an escaped quote ends nothing.
        if (quoted && m->s[m->at] == '\\' && m->at + 1 < m->len)
            m->at++;
        else if (m->s[m->at] == '"')
            quoted = !quoted;
        m->at++;
    }
    size_t end = m->at;
    while (end > start && space(m->s[end - 1]))
        end--;
    const char *p = m->s + start;
    size_t n = end - start, eq = 0;
    while (eq < n && p[eq] != '=')
        eq++;
    size_t name_end = eq;
    while (name_end > 0 && space(p[name_end - 1]))
        name_end--;
    *name = p;
    *nlen = name_end;
    *value = "";
    *vlen = 0;
    if (eq < n) {
        size_t v = eq + 1;
        while (v < n && space(p[v]))
            v++;
        const char *vp = p + v;
        size_t vn = n - v;
        if (vn >= 2 && vp[0] == '"' && vp[vn - 1] == '"') {
            vp++;
            vn -= 2;
        }
        *value = vp;
        *vlen = vn;
    }
    return true;
}

// A delta-seconds value (§ 1.2.2): digits only, held rather than wrapped.
// -1 for anything else.
static int64_t delta_seconds(const char *s, size_t n)
{
    if (n == 0)
        return -1;
    int64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v > INT32_MAX ? v : v * 10 + (s[i] - '0');
    }
    return v > INT32_MAX ? INT32_MAX : v;
}

static int64_t http_date(const char *text)
{
    int64_t when;
    size_t n = os64_strlen(text);
    return n != 0 && way_cookie_date(text, n, &when) ? when : -1;
}

static bool keep_read(const os64_fetch_keep_t *f, int64_t now, way_keep_t *out, bool varied);

bool way_keep_read(const os64_fetch_keep_t *f, int64_t now, way_keep_t *out)
{
    return keep_read(f, now, out, false);
}

bool way_keep_read_varied(const os64_fetch_keep_t *f, int64_t now, way_keep_t *out)
{
    return keep_read(f, now, out, true);
}

// `varied`: a Vary on any header but `*` is the caller's to record.
static bool keep_read(const os64_fetch_keep_t *f, int64_t now, way_keep_t *out, bool varied)
{
    os64_memset(out, 0, sizeof(*out));
    out->stored = now;
    out->max_age = -1;
    if (f->unreadable)
        return false;
    bool no_store = false;
    Members m = {f->cache_control, 0, os64_strlen(f->cache_control)};
    const char *name, *value;
    size_t nlen, vlen;
    while (member(&m, &name, &nlen, &value, &vlen)) {
        if (same_nocase(name, nlen, "no-store")) {
            no_store = true;
        } else if (same_nocase(name, nlen, "no-cache")) {
            out->no_cache = true;
        } else if (same_nocase(name, nlen, "must-revalidate")) {
            out->must_revalidate = true;
        } else if (same_nocase(name, nlen, "max-age")) {
            // A max-age that does not read is stale at once (§ 4.2.1), and
            // of two, the shorter.
            int64_t v = delta_seconds(value, vlen);
            v = v < 0 ? 0 : v;
            out->max_age = out->max_age < 0 || v < out->max_age ? v : out->max_age;
        }
    }
    if (f->cache_control[0] == '\0') {
        Members p = {f->pragma, 0, os64_strlen(f->pragma)};
        while (member(&p, &name, &nlen, &value, &vlen))
            if (same_nocase(name, nlen, "no-cache"))
                out->no_cache = true;
    }
    // A reply that varies by what the request said is kept only when what
    // it varies by is the encoding, which makes no difference here (a body
    // is kept decoded) — or, `varied`, by headers the caller records; never by
    // `*`, which no request's lines can stand for.
    Members v = {f->vary, 0, os64_strlen(f->vary)};
    while (member(&v, &name, &nlen, &value, &vlen))
        if (varied ? same_nocase(name, nlen, "*") : !same_nocase(name, nlen, "accept-encoding"))
            return false;
    out->date = http_date(f->date);
    // An Expires that is not a date is a time already past (§ 5.3).
    out->expires = f->expires[0] == '\0' ? -1 : http_date(f->expires);
    if (f->expires[0] != '\0' && out->expires < 0)
        out->expires = 0;
    out->last_modified = http_date(f->last_modified);
    int64_t age = delta_seconds(f->age, os64_strlen(f->age));
    out->age = age < 0 ? 0 : age;
    os64_strcopy(out->etag, sizeof(out->etag), f->etag);
    os64_strcopy(out->last_modified_text, sizeof(out->last_modified_text), f->last_modified);
    return !no_store;
}

int64_t way_keep_lifetime(const way_keep_t *k)
{
    if (k->max_age >= 0)
        return k->max_age;
    // Expires is measured from the reply's own Date, which a clock here
    // cannot skew; with no Date, from when it arrived.
    int64_t from = k->date >= 0 ? k->date : k->stored;
    if (k->expires >= 0)
        return k->expires > from ? k->expires - from : 0;
    if (k->last_modified >= 0 && from > k->last_modified) {
        int64_t tenth = (from - k->last_modified) / 10;
        return tenth > WAY_KEEP_HEURISTIC_MAX ? WAY_KEEP_HEURISTIC_MAX : tenth;
    }
    return 0;
}

int64_t way_keep_age(const way_keep_t *k, int64_t now)
{
    // How old it was when it arrived — what its Age says, or how late its
    // Date was against this clock, the larger — and how long it has been
    // kept since. A clock that went back keeps nothing younger.
    int64_t apparent = k->date >= 0 && k->stored > k->date ? k->stored - k->date : 0;
    int64_t initial = apparent > k->age ? apparent : k->age;
    int64_t resident = now > k->stored ? now - k->stored : 0;
    return initial + resident;
}

bool way_keep_fresh(const way_keep_t *k, int64_t now)
{
    return !k->no_cache && way_keep_lifetime(k) > way_keep_age(k, now);
}

size_t way_keep_conditions(const way_keep_t *k, char *out, size_t cap)
{
    int n = 0;
    if (k->etag[0] != '\0')
        n = os64_snprintf(out, cap, "If-None-Match: %s\r\n", k->etag);
    else if (k->last_modified_text[0] != '\0')
        n = os64_snprintf(out, cap, "If-Modified-Since: %s\r\n", k->last_modified_text);
    if (n <= 0 || (size_t)n >= cap) {
        if (cap > 0)
            out[0] = '\0';
        return 0;
    }
    return (size_t)n;
}

static bool keep_confirm(way_keep_t *k, const os64_fetch_keep_t *fields, int64_t now, bool varied);

bool way_keep_confirm(way_keep_t *k, const os64_fetch_keep_t *fields, int64_t now)
{
    return keep_confirm(k, fields, now, false);
}

bool way_keep_confirm_varied(way_keep_t *k, const os64_fetch_keep_t *fields, int64_t now)
{
    return keep_confirm(k, fields, now, true);
}

static bool keep_confirm(way_keep_t *k, const os64_fetch_keep_t *fields, int64_t now, bool varied)
{
    way_keep_t fresh;
    if (!keep_read(fields, now, &fresh, varied))
        return false;
    // A validator the 304 did not repeat is still the one it confirmed.
    if (fresh.etag[0] == '\0')
        os64_strcopy(fresh.etag, sizeof(fresh.etag), k->etag);
    if (fresh.last_modified_text[0] == '\0') {
        os64_strcopy(fresh.last_modified_text, sizeof(fresh.last_modified_text),
                     k->last_modified_text);
        fresh.last_modified = k->last_modified;
    }
    // Neither does a 304 that says nothing about freshness take away what
    // the stored reply said (§ 3.2: it updates the fields it sends).
    if (fields->cache_control[0] == '\0' && fields->pragma[0] == '\0') {
        fresh.max_age = k->max_age;
        fresh.no_cache = k->no_cache;
        fresh.must_revalidate = k->must_revalidate;
    }
    if (fields->expires[0] == '\0')
        fresh.expires = k->expires;
    *k = fresh;
    return true;
}

bool way_keep_stale_ok(const way_keep_t *k)
{
    return !k->no_cache && !k->must_revalidate;
}

void way_chain_start(way_chain_t *chain)
{
    os64_memset(chain, 0, sizeof(*chain));
    chain->until = -1;
}

void way_chain_hop(way_chain_t *chain, const os64_fetch_keep_t *fields, int64_t now)
{
    way_keep_t k;
    if (!way_keep_read(fields, now, &k)) {
        chain->no_store = true;
        return;
    }
    chain->no_cache |= k.no_cache;
    chain->must_revalidate |= k.must_revalidate;
    if (k.max_age < 0 && k.expires < 0)
        return;
    int64_t left = way_keep_lifetime(&k) - way_keep_age(&k, now);
    int64_t until = now + (left < 0 ? 0 : left);
    chain->until = chain->until < 0 || until < chain->until ? until : chain->until;
}

bool way_chain_apply(const way_chain_t *chain, way_keep_t *k, int64_t now)
{
    if (chain->no_store)
        return false;
    k->no_cache |= chain->no_cache;
    k->must_revalidate |= chain->must_revalidate;
    // Fresh no longer than the chain is: a max-age that ends when the
    // shortest-lived redirect did, on the reply's own clock — time spent
    // on the hops after it, and on the body, already counted against it.
    if (chain->until >= 0) {
        int64_t end = way_keep_age(k, now) + (chain->until - now);
        end = end < 0 ? 0 : end;
        if (end < way_keep_lifetime(k))
            k->max_age = end;
    }
    return true;
}

// ── What a script's request reads of a kept reply ───────────────────────

// Appends `n` bytes to `out` at `*at`, within `cap`. False when they do
// not fit.
static bool put_bytes(char *out, size_t cap, size_t *at, const char *s, size_t n)
{
    if (n > cap || *at > cap - n)
        return false;
    os64_memcpy(out + *at, s, n);
    *at += n;
    return true;
}

static bool put_line(char *out, size_t cap, size_t *at, const char *name, size_t nlen, const char *value,
                     size_t vlen)
{
    return put_bytes(out, cap, at, name, nlen) && put_bytes(out, cap, at, ": ", 2) &&
           put_bytes(out, cap, at, value, vlen) && put_bytes(out, cap, at, "\r\n", 2);
}

// What a request said of header `name`, as a recorded line's value holds
// it: "=" and the value for one sent, "-" for none. False when the caller
// cannot say or it does not fit.
static bool said_as_recorded(way_request_value_t value_of, void *ctx, const char *name, size_t nlen, char *out,
                             size_t cap)
{
    way_said_t said = value_of(ctx, name, nlen, out + 1, cap - 1);
    if (said == WAY_SAID_VALUE) {
        out[0] = '=';
        return true;
    }
    if (said != WAY_SAID_NONE)
        return false;
    out[0] = '-';
    out[1] = '\0';
    return true;
}

size_t way_vary_lines(const char *vary, way_request_value_t value_of, void *ctx, char *out, size_t cap)
{
    Members m = {vary, 0, os64_strlen(vary)};
    const char *name, *value;
    size_t nlen, vlen, at = 0;
    char said[WAY_VARY_VALUE_MAX + 1];
    while (member(&m, &name, &nlen, &value, &vlen)) {
        if (same_nocase(name, nlen, "accept-encoding"))
            continue;
        if (same_nocase(name, nlen, "*") || !said_as_recorded(value_of, ctx, name, nlen, said, sizeof(said)) ||
            !put_line(out, cap, &at, name, nlen, said, os64_strlen(said)))
            return SIZE_MAX;
    }
    return at;
}

bool way_vary_matches(const char *lines, size_t len, way_request_value_t value_of, void *ctx)
{
    size_t at = 0;
    way_header_t h;
    char now[WAY_VARY_VALUE_MAX + 1];
    while (way_header_next(lines, len, &at, &h))
        if (!said_as_recorded(value_of, ctx, h.name, h.name_len, now, sizeof(now)) || os64_strlen(now) != h.value_len ||
            os64_memcmp(now, h.value, h.value_len) != 0)
            return false;
    return at == len;
}

static bool is_set_cookie(const way_header_t *h)
{
    return same_nocase(h->name, h->name_len, "set-cookie") || same_nocase(h->name, h->name_len, "set-cookie2");
}

size_t way_headers_storable(const char *block, size_t len, char *out, size_t cap)
{
    size_t at = 0, written = 0;
    way_header_t h;
    while (way_header_next(block, len, &at, &h))
        if (!is_set_cookie(&h) && !put_line(out, cap, &written, h.name, h.name_len, h.value, h.value_len))
            return SIZE_MAX;
    return written;
}

// Whether `block` has a line named `name` (`nlen` bytes, any case).
static bool block_names(const char *block, size_t len, const char *name, size_t nlen)
{
    size_t at = 0;
    way_header_t h;
    while (way_header_next(block, len, &at, &h))
        if (h.name_len == nlen) {
            size_t i = 0;
            while (i < nlen && lower(h.name[i]) == lower(name[i]))
                i++;
            if (i == nlen)
                return true;
        }
    return false;
}

static bool frames_the_body(const way_header_t *h)
{
    return same_nocase(h->name, h->name_len, "content-length") ||
           same_nocase(h->name, h->name_len, "content-encoding") ||
           same_nocase(h->name, h->name_len, "transfer-encoding");
}

size_t way_headers_update(const char *kept, size_t klen, const char *update, size_t ulen, char *out,
                          size_t cap)
{
    size_t at = 0, written = 0;
    way_header_t h;
    // The kept lines the 304 does not replace...
    while (way_header_next(kept, klen, &at, &h)) {
        bool replaced = !frames_the_body(&h) && block_names(update, ulen, h.name, h.name_len);
        if (!replaced && !is_set_cookie(&h) &&
            !put_line(out, cap, &written, h.name, h.name_len, h.value, h.value_len))
            return SIZE_MAX;
    }
    // ...then the 304's own, but those that frame its own (empty) body.
    at = 0;
    while (way_header_next(update, ulen, &at, &h))
        if (!frames_the_body(&h) && !is_set_cookie(&h) &&
            !put_line(out, cap, &written, h.name, h.name_len, h.value, h.value_len))
            return SIZE_MAX;
    return written;
}

// ── An entry on disk ────────────────────────────────────────────────────
//
// A text head, `key value` a line, then a blank line, the body, and the
// blocks (way_blocks_t) one after another, each of the length the head
// says. Every head value is one line: addresses and the fields are HTTP's,
// which carry no line breaks, and a head that does not read whole is a
// miss. The body comes first so that one allocation is the body to free.
// Version 1 had no key parts and no blocks, and reads as a miss.

#define ENTRY_MAGIC "os64-cache 2"
#define ENTRY_HEAD_MAX (4 * OS64_FETCH_URL_MAX + WAY_PARTITION_MAX + 8 * OS64_FETCH_KEEP_FIELD)
// The blocks together: a response's head, which libfetch holds to far less.
#define ENTRY_BLOCKS_MAX ((uint64_t)256 << 10)
// A temp file older than this was left by a writer that died: removed when
// the directory is next swept.
#define TEMP_ABANDONED (60 * 60)

static const way_blocks_t kNoBlocks;

static size_t entry_head(const way_entry_t *e, const way_blocks_t *b, size_t len, char *out, size_t cap)
{
    const way_keep_t *k = &e->keep;
    int n = os64_snprintf(out, cap,
                          ENTRY_MAGIC "\npartition %s\ncredentials %d\nurl %s\nfrom %s\nstatus %d\n"
                          "type %s\ncharset %s\nno-policy %d\nreferrer-policy %s\n"
                          "stored %ld\ndate %ld\nexpires %ld\nmodified %ld\nage %ld\n"
                          "max-age %ld\nno-cache %d\nmust-revalidate %d\netag %s\n"
                          "last-modified %s\nheaders %lu\nomitted %lu\nvary %lu\nlength %lu\n\n",
                          e->partition, e->credentials ? 1 : 0, e->url, e->final, (int)e->status,
                          e->content_type, e->charset, e->no_policy ? 1 : 0,
                          way_policy_name(e->referrer_policy),
                          (long)k->stored, (long)k->date, (long)k->expires,
                          (long)k->last_modified, (long)k->age, (long)k->max_age,
                          k->no_cache ? 1 : 0, k->must_revalidate ? 1 : 0, k->etag,
                          k->last_modified_text, (unsigned long)b->headers_len,
                          (unsigned long)b->omitted_len, (unsigned long)b->vary_len, (unsigned long)len);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static char *find_char(char *s, char c)
{
    for (; *s != '\0'; s++)
        if (*s == c)
            return s;
    return NULL;
}

static bool number(const char *v, int64_t *out)
{
    bool neg = v[0] == '-';
    uint64_t u;
    if (!os64_parse_u64(v + (neg ? 1 : 0), &u) || u > INT64_MAX)
        return false;
    *out = neg ? -(int64_t)u : (int64_t)u;
    return true;
}

// The lengths a head gives what follows it: the body, then the blocks.
typedef struct {
    uint64_t body, headers, omitted, vary;
} Lengths;

// Reads a head (NUL-terminated, the blank line gone) into `e`, and the
// lengths of what follows it into `*len`. False for anything that is not a
// whole head, or whose blocks pass what a response's head can be.
static bool entry_parse(char *head, way_entry_t *e, Lengths *len)
{
    os64_memset(e, 0, sizeof(*e));
    os64_memset(len, 0, sizeof(*len));
    e->referrer_policy = WAY_POLICY_UNSAID;
    char *line = head;
    char *nl = find_char(line, '\n');
    if (nl == NULL)
        return false;
    *nl = '\0';
    if (!os64_streq(line, ENTRY_MAGIC))
        return false;
    int have = 0;
    for (line = nl + 1; *line != '\0'; line = nl + 1) {
        nl = find_char(line, '\n');
        if (nl == NULL)
            return false;
        *nl = '\0';
        char *sp = find_char(line, ' ');
        const char *v = sp != NULL ? sp + 1 : "";
        if (sp != NULL)
            *sp = '\0';
        way_keep_t *k = &e->keep;
        int64_t x = 0;
        bool is_num = number(v, &x);
        if (os64_streq(line, "partition")) {
            have |= os64_strcopy(e->partition, sizeof(e->partition), v) < sizeof(e->partition) ? 32 : 0;
        } else if (os64_streq(line, "credentials") && is_num) {
            e->credentials = x != 0;
            have |= 64;
        } else if (os64_streq(line, "headers") && is_num && x >= 0) {
            len->headers = (uint64_t)x;
        } else if (os64_streq(line, "omitted") && is_num && x >= 0) {
            len->omitted = (uint64_t)x;
        } else if (os64_streq(line, "vary") && is_num && x >= 0) {
            len->vary = (uint64_t)x;
        } else if (os64_streq(line, "url")) {
            have |= os64_strcopy(e->url, sizeof(e->url), v) < sizeof(e->url) ? 1 : 0;
        } else if (os64_streq(line, "from")) {
            have |= os64_strcopy(e->final, sizeof(e->final), v) < sizeof(e->final) ? 2 : 0;
        } else if (os64_streq(line, "status") && is_num) {
            e->status = (int32_t)x;
            have |= 4;
        } else if (os64_streq(line, "type")) {
            os64_strcopy(e->content_type, sizeof(e->content_type), v);
        } else if (os64_streq(line, "charset")) {
            os64_strcopy(e->charset, sizeof(e->charset), v);
        } else if (os64_streq(line, "no-policy")) {
            e->no_policy = x != 0;
        } else if (os64_streq(line, "referrer-policy")) {
            e->referrer_policy = way_policy_written(WAY_POLICY_WRITER_PLAIN, v);
        } else if (os64_streq(line, "stored") && is_num) {
            k->stored = x;
            have |= 8;
        } else if (os64_streq(line, "date") && is_num) {
            k->date = x;
        } else if (os64_streq(line, "expires") && is_num) {
            k->expires = x;
        } else if (os64_streq(line, "modified") && is_num) {
            k->last_modified = x;
        } else if (os64_streq(line, "age") && is_num) {
            k->age = x;
        } else if (os64_streq(line, "max-age") && is_num) {
            k->max_age = x;
        } else if (os64_streq(line, "no-cache")) {
            k->no_cache = x != 0;
        } else if (os64_streq(line, "must-revalidate")) {
            k->must_revalidate = x != 0;
        } else if (os64_streq(line, "etag")) {
            os64_strcopy(k->etag, sizeof(k->etag), v);
        } else if (os64_streq(line, "last-modified")) {
            os64_strcopy(k->last_modified_text, sizeof(k->last_modified_text), v);
        } else if (os64_streq(line, "length") && is_num && x >= 0) {
            len->body = (uint64_t)x;
            have |= 16;
        }
    }
    return have == 127 && len->headers <= ENTRY_BLOCKS_MAX && len->omitted <= ENTRY_BLOCKS_MAX &&
           len->vary <= ENTRY_BLOCKS_MAX && len->headers + len->omitted + len->vary <= ENTRY_BLOCKS_MAX;
}

// ── The store ───────────────────────────────────────────────────────────

struct way_cache {
    char dir[OS64_PATH_MAX];
    uint64_t cap;               // way_cache_set_cap may change it under a fetch: cap_of reads it
    bool usable, enabled;
    os64_lock_t lock;
    // Bytes the directory holds, as last counted and since added here.
    // Other browsers share the directory and add to it unseen, so it is
    // counted again whenever this one has written a sixteenth of the cap
    // since (`since`); what this one adds while a sweep counts is added
    // after it (`during`).
    uint64_t total, since, during;
    uint64_t hits, confirmed, stale, stored;
    bool evicting;              // one thread sweeps at a time, outside the lock
    uint32_t seq;               // this browser's temp names
};

// FNV-1a, continued over `s`.
static uint64_t hash(uint64_t h, const char *s)
{
    for (; *s != '\0'; s++) {
        h ^= (uint8_t)*s;
        h *= 0x100000001b3ull;
    }
    return h;
}

// A name for a key: its parts hashed one after another, a line break
// between, and checked against the parts inside, so a collision is a miss.
static uint64_t key_hash(const way_cache_key_t *key)
{
    uint64_t h = hash(0xcbf29ce484222325ull, key->partition);
    h = hash(h, key->credentials ? "\n1\n" : "\n0\n");
    return hash(h, key->url);
}

// A key the store may name: a partition that names something outside this
// run (an opaque origin's names nothing, and one not given is a caller that
// did not say whose page it fetched for), and an address.
static bool key_usable(const way_cache_key_t *key)
{
    static const char kOpaque[] = "opaque ";
    return key != NULL && key->partition != NULL && key->partition[0] != '\0' && key->url != NULL &&
           os64_memcmp(key->partition, kOpaque, sizeof(kOpaque) - 1) != 0;
}

// The key's parts as an entry holds them.
static bool key_is(const way_cache_key_t *key, const char *partition, bool credentials, const char *url)
{
    return os64_streq(key->partition, partition) && key->credentials == credentials && os64_streq(key->url, url);
}

static uint64_t cap_of(way_cache_t *c)
{
    return __atomic_load_n(&c->cap, __ATOMIC_RELAXED);
}

// A file the store keeps is named for its key and its kind: the reply's
// ENTRY, or the COMPANION a face derived from its body. It lives in the
// BUCKET its hash's top byte names (`<dir>/3f/3f...e`), because a
// directory is a list a name is looked up in from the start (ext2 keeps no
// index): one directory of every file made each open, create and rename
// cost as much as the cache was large.
#define KIND_ENTRY 'e'
#define KIND_COMPANION 'b'
#define BUCKETS 256

static bool path_of(const way_cache_t *c, const way_cache_key_t *key, char kind, char *out, size_t cap)
{
    if (!key_usable(key))
        return false;
    uint64_t h = key_hash(key);
    int n = os64_snprintf(out, cap, "%s/%02lx/%016lx.%c", c->dir, (unsigned long)(h >> 56), (unsigned long)h,
                          kind);
    return n > 0 && (size_t)n < cap;
}

static bool is_kind(const char *name, char kind)
{
    size_t n = os64_strlen(name);
    return n == 18 && name[16] == '.' && name[17] == kind;
}

// Everything the cap counts and the sweep may remove: entries and their
// companions alike.
static bool is_kept(const char *name)
{
    return is_kind(name, KIND_ENTRY) || is_kind(name, KIND_COMPANION);
}

static bool is_temp(const char *name)
{
    size_t n = os64_strlen(name);
    return n > 20 && name[16] == '.' && os64_streq(name + n - 4, ".new");
}

static int64_t clock_now(void)
{
    os64_time_t t;
    return os64_time(&t) == 0 ? t.epoch : 0;
}

// Every directory on the way to `dir`, made where missing.
static void make_dirs(const char *dir)
{
    char path[OS64_PATH_MAX];
    size_t n = os64_strcopy(path, sizeof(path), dir);
    if (n >= sizeof(path))
        return;
    for (size_t i = 1; i <= n; i++)
        if (path[i] == '/' || path[i] == '\0') {
            char c = path[i];
            path[i] = '\0';
            (void)os64_mkdir(path);
            path[i] = c;
        }
}

static bool is_bucket(const os64_dirent_t *e)
{
    const char *n = e->name;
    return (e->flags & OS64_DE_DIR) != 0 && os64_strlen(n) == 2 &&
           ((n[0] >= '0' && n[0] <= '9') || (n[0] >= 'a' && n[0] <= 'f')) &&
           ((n[1] >= '0' && n[1] <= '9') || (n[1] >= 'a' && n[1] <= 'f'));
}

// A file of the store's as a walk meets it: the directory it is in, the
// name it has there from the store's own directory (`3f/3f...e`, or the
// bare name of one in the store's directory itself), and its listing.
// False ends the walk.
typedef bool (*Visit)(void *ctx, const char *dir, const char *name, const os64_dirent_t *e);

// Every file in the store's directory and in each of its buckets, to
// `visit`. A file in the store's directory itself was kept before there
// were buckets: no key finds it, and it is counted and swept until it
// ages out. The buckets are listed first and walked after, one directory
// open at a time.
static void walk(way_cache_t *c, Visit visit, void *ctx)
{
    int64_t d = os64_opendir(c->dir);
    if (d < 0)
        return;
    char (*buckets)[3] = os64_malloc(BUCKETS * sizeof(*buckets));
    size_t nb = 0;
    bool go = true;
    os64_dirent_t e;
    while (go && os64_readdir((int32_t)d, &e) == 1) {
        if (is_bucket(&e)) {
            if (buckets != NULL && nb < BUCKETS)
                os64_strcopy(buckets[nb++], sizeof(buckets[0]), e.name);
        } else {
            go = visit(ctx, c->dir, e.name, &e);
        }
    }
    os64_close((int32_t)d);
    char dir[OS64_PATH_MAX], name[24];
    for (size_t i = 0; go && i < nb; i++) {
        if (os64_snprintf(dir, sizeof(dir), "%s/%s", c->dir, buckets[i]) <= 0 ||
            (d = os64_opendir(dir)) < 0)
            continue;
        while (go && os64_readdir((int32_t)d, &e) == 1)
            if (os64_snprintf(name, sizeof(name), "%s/%s", buckets[i], e.name) > 0)
                go = visit(ctx, dir, name, &e);
        os64_close((int32_t)d);
    }
    os64_free(buckets);
}

typedef struct {
    way_cache_t *c;
    int32_t entries;
    uint64_t bytes;
    int64_t now;
} Survey;

static bool survey_one(void *ctx, const char *dir, const char *name, const os64_dirent_t *e)
{
    Survey *s = ctx;
    char path[OS64_PATH_MAX];
    (void)name;
    if (is_kept(e->name)) {
        s->entries += is_kind(e->name, KIND_ENTRY);
        s->bytes += e->size;
    } else if (is_temp(e->name) && e->mtime != 0 && (int64_t)e->mtime + TEMP_ABANDONED < s->now &&
               os64_snprintf(path, sizeof(path), "%s/%s", dir, e->name) > 0) {
        (void)os64_unlink(path);
    }
    return true;
}

// What the store holds: its entries' count, and the bytes of the entries
// and their companions. Temp files a dead writer left are removed on the
// way.
static void survey(way_cache_t *c, int32_t *entries, uint64_t *bytes)
{
    Survey s = {c, 0, 0, clock_now()};
    walk(c, survey_one, &s);
    *entries = s.entries;
    *bytes = s.bytes;
}

way_cache_t *way_cache_open(const char *dir, uint64_t cap)
{
    way_cache_t *c = os64_calloc(1, sizeof(*c));
    if (c == NULL)
        return NULL;
    c->cap = cap;
    c->enabled = true;
    if (os64_strcopy(c->dir, sizeof(c->dir), dir) >= sizeof(c->dir))
        return c;
    make_dirs(c->dir);
    os64_dirent_t e;
    c->usable = os64_stat(c->dir, &e) >= 0 && (e.flags & OS64_DE_DIR) != 0;
    if (c->usable) {
        int32_t entries;
        survey(c, &entries, &c->total);
    }
    return c;
}

void way_cache_close(way_cache_t *c)
{
    os64_free(c);
}

void way_cache_enable(way_cache_t *c, bool on)
{
    __atomic_store_n(&c->enabled, on, __ATOMIC_RELAXED);
}

bool way_cache_enabled(way_cache_t *c)
{
    return c != NULL && c->usable && __atomic_load_n(&c->enabled, __ATOMIC_RELAXED);
}

const char *way_cache_dir(way_cache_t *c)
{
    return c->dir;
}

static void sweep_if_due(way_cache_t *c);

void way_cache_served(way_cache_t *c, uint64_t *hits, uint64_t *confirmed, uint64_t *stale)
{
    os64_lock_acquire(&c->lock);
    if (hits != NULL)
        *hits = c->hits;
    if (confirmed != NULL)
        *confirmed = c->confirmed;
    if (stale != NULL)
        *stale = c->stale;
    os64_lock_release(&c->lock);
}

void way_cache_stats(way_cache_t *c, way_cache_stats_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    out->usable = c->usable;
    out->enabled = way_cache_enabled(c);
    out->cap = cap_of(c);
    if (c->usable)
        survey(c, &out->entries, &out->bytes);
    os64_lock_acquire(&c->lock);
    out->hits = c->hits;
    out->confirmed = c->confirmed;
    out->stale = c->stale;
    out->stored = c->stored;
    c->total = out->bytes;
    os64_lock_release(&c->lock);
    // What other browsers wrote may have put it over: counted, it is swept.
    if (c->usable)
        sweep_if_due(c);
}

void way_cache_count(way_cache_t *c, way_served_t how)
{
    os64_lock_acquire(&c->lock);
    if (how == WAY_SERVED_KEPT)
        c->hits++;
    else if (how == WAY_SERVED_CONFIRMED)
        c->confirmed++;
    else if (how == WAY_SERVED_STALE)
        c->stale++;
    os64_lock_release(&c->lock);
}

static bool clear_one(void *ctx, const char *dir, const char *name, const os64_dirent_t *e)
{
    int32_t *gone = ctx;
    char path[OS64_PATH_MAX];
    (void)name;
    if (is_kept(e->name) && os64_snprintf(path, sizeof(path), "%s/%s", dir, e->name) > 0 && os64_unlink(path) == 0)
        *gone += is_kind(e->name, KIND_ENTRY);
    return true;
}

int32_t way_cache_clear(way_cache_t *c)
{
    int32_t gone = 0;
    if (!c->usable)
        return 0;
    walk(c, clear_one, &gone);
    os64_lock_acquire(&c->lock);
    c->total = 0;
    os64_lock_release(&c->lock);
    return gone;
}

// The entry goes, and its companion with it: what was derived from a body
// the cache no longer holds is not the cache's to offer.
void way_cache_drop(way_cache_t *c, const way_cache_key_t *key)
{
    char path[OS64_PATH_MAX];
    if (c == NULL || !c->usable)
        return;
    if (path_of(c, key, KIND_ENTRY, path, sizeof(path)))
        (void)os64_unlink(path);
    if (path_of(c, key, KIND_COMPANION, path, sizeof(path)))
        (void)os64_unlink(path);
}

// Reads exactly `len` bytes, or fails.
static bool read_exactly(int32_t h, void *buf, size_t len)
{
    size_t at = 0;
    while (at < len) {
        int64_t n = os64_read(h, (uint8_t *)buf + at, len - at);
        if (n <= 0)
            return false;
        at += (size_t)n;
    }
    return true;
}

static bool write_all(int32_t h, const void *buf, size_t len)
{
    size_t at = 0;
    while (at < len) {
        int64_t n = os64_write(h, (const uint8_t *)buf + at, len - at);
        if (n <= 0)
            return false;
        at += (size_t)n;
    }
    return true;
}

// A kept file read whole: its text head, which `parse` reads (NUL-ended,
// the blank line gone) and answers the body's length from, and the body,
// of exactly that length and at most `cap`. False for anything else.
static bool read_headed(const char *path, size_t head_max,
                        bool (*parse)(char *head, void *ctx, uint64_t *want), void *ctx,
                        uint8_t **body, size_t *len, size_t cap)
{
    *body = NULL;
    *len = 0;
    int64_t h = os64_open(path, "r");
    if (h < 0)
        return false;
    // The head is read a piece at a time up to its blank line; what came
    // with it is the body's first bytes.
    char *head = os64_malloc(head_max + 1);
    bool ok = head != NULL;
    size_t have = 0, end = 0;
    while (ok && end == 0) {
        int64_t n = have < head_max ? os64_read((int32_t)h, head + have, head_max - have) : 0;
        if (n <= 0) {
            ok = false;
            break;
        }
        size_t from = have > 0 ? have - 1 : 0;
        have += (size_t)n;
        for (size_t i = from; i + 1 < have; i++)
            if (head[i] == '\n' && head[i + 1] == '\n') {
                end = i + 2;
                break;
            }
    }
    uint64_t want = 0;
    if (ok) {
        head[end - 1] = '\0';
        ok = parse(head, ctx, &want) && want <= cap;
    }
    uint8_t *bytes = ok ? os64_malloc(want > 0 ? (size_t)want : 1) : NULL;
    ok = bytes != NULL;
    if (ok) {
        size_t early = have - end;
        if (early > want) {
            ok = false;                 // longer than it says: not what was written
        } else {
            os64_memcpy(bytes, head + end, early);
            ok = read_exactly((int32_t)h, bytes + early, (size_t)want - early);
            uint8_t extra;
            ok = ok && os64_read((int32_t)h, &extra, 1) == 0;
        }
    }
    os64_free(head);
    os64_close((int32_t)h);
    if (!ok) {
        os64_free(bytes);
        return false;
    }
    *body = bytes;
    *len = (size_t)want;
    return true;
}

typedef struct {
    way_entry_t *e;
    const way_cache_key_t *key;
    Lengths len;
    size_t cap;
} FindEntry;

// An entry's head, and the key's parts in it the ones asked for: the file's
// name is a hash, so a collision is a miss. What follows the head is the
// body, of at most the caller's cap, and the blocks.
static bool parse_entry(char *head, void *ctx, uint64_t *want)
{
    FindEntry *f = ctx;
    if (!entry_parse(head, f->e, &f->len) || !key_is(f->key, f->e->partition, f->e->credentials, f->e->url) ||
        f->len.body > f->cap)
        return false;
    *want = f->len.body + f->len.headers + f->len.omitted + f->len.vary;
    return true;
}

bool way_cache_find(way_cache_t *c, const way_cache_key_t *key, way_entry_t *e, uint8_t **body,
                    size_t *len, way_blocks_t *blocks, size_t cap)
{
    *body = NULL;
    *len = 0;
    if (blocks != NULL)
        *blocks = kNoBlocks;
    char path[OS64_PATH_MAX];
    if (!way_cache_enabled(c) || !path_of(c, key, KIND_ENTRY, path, sizeof(path)))
        return false;
    FindEntry f = {e, key, {0, 0, 0, 0}, cap};
    size_t whole = 0;
    size_t limit = cap <= SIZE_MAX - ENTRY_BLOCKS_MAX ? cap + (size_t)ENTRY_BLOCKS_MAX : SIZE_MAX;
    if (!read_headed(path, ENTRY_HEAD_MAX, parse_entry, &f, body, &whole, limit))
        return false;
    *len = (size_t)f.len.body;
    if (blocks != NULL) {
        const char *at = (const char *)*body + f.len.body;
        blocks->headers = at;
        blocks->headers_len = (size_t)f.len.headers;
        blocks->omitted = at + f.len.headers;
        blocks->omitted_len = (size_t)f.len.omitted;
        blocks->vary = at + f.len.headers + f.len.omitted;
        blocks->vary_len = (size_t)f.len.vary;
    }
    return true;
}

// ── Companions (BYTECODE_CACHE.md § 5) ──────────────────────────────────
//
// A head of its own — the magic, the key of the entry it belongs to, the
// face's tag, the length — a blank line, and the bytes as the face gave
// them. Version 1 named its entry by address alone, and reads as a miss.

#define COMPANION_MAGIC "os64-cache-companion 2"
#define COMPANION_HEAD_MAX (WAY_PARTITION_MAX + OS64_FETCH_URL_MAX + WAY_COMPANION_TAG_MAX + 128)

typedef struct {
    const way_cache_key_t *key;
    const char *tag;
} FindCompanion;

static bool parse_companion(char *head, void *ctx, uint64_t *want)
{
    FindCompanion *f = ctx;
    int have = 0;
    for (char *line = head, *nl; *line != '\0'; line = nl + 1) {
        nl = find_char(line, '\n');
        if (nl == NULL)
            return false;
        *nl = '\0';
        if (line == head) {
            if (!os64_streq(line, COMPANION_MAGIC))
                return false;
            continue;
        }
        char *sp = find_char(line, ' ');
        if (sp == NULL)
            return false;
        *sp = '\0';
        const char *v = sp + 1;
        int64_t x = 0;
        if (os64_streq(line, "partition") && os64_streq(v, f->key->partition))
            have |= 1;
        else if (os64_streq(line, "credentials") && os64_streq(v, f->key->credentials ? "1" : "0"))
            have |= 2;
        else if (os64_streq(line, "url") && os64_streq(v, f->key->url))
            have |= 4;
        else if (os64_streq(line, "tag") && os64_streq(v, f->tag))
            have |= 8;
        else if (os64_streq(line, "length") && number(v, &x) && x >= 0) {
            *want = (uint64_t)x;
            have |= 16;
        } else
            return false;
    }
    return have == 31;
}

bool way_cache_companion_get(way_cache_t *c, const way_cache_key_t *key, const char *tag,
                             uint8_t **bytes, size_t *len, size_t cap)
{
    *bytes = NULL;
    *len = 0;
    char path[OS64_PATH_MAX];
    if (!way_cache_enabled(c) || !path_of(c, key, KIND_COMPANION, path, sizeof(path)))
        return false;
    FindCompanion f = {key, tag};
    return read_headed(path, COMPANION_HEAD_MAX, parse_companion, &f, bytes, len, cap);
}

// ── Keeping the cache under its cap ─────────────────────────────────────

typedef struct {
    char name[24];                  // from the store's directory (walk's `name`)
    uint64_t size, mtime;
} Kept;

static void sort_by_time(Kept *v, Kept *tmp, size_t n)
{
    if (n < 2)
        return;
    size_t h = n / 2;
    sort_by_time(v, tmp, h);
    sort_by_time(v + h, tmp, n - h);
    size_t i = 0, j = h, k = 0;
    while (i < h && j < n)
        tmp[k++] = v[j].mtime < v[i].mtime ? v[j++] : v[i++];
    while (i < h)
        tmp[k++] = v[i++];
    while (j < n)
        tmp[k++] = v[j++];
    os64_memcpy(v, tmp, n * sizeof(*v));
}

// One pass: the directory counted, and when it is over the cap, the oldest
// entries go, by their files' times, until what is left is under
// nine-tenths of it. Disk work, so it runs outside the lock, by the one
// thread that set `evicting`. True when what was written while it ran
// calls for another pass, which the same thread makes before it lets the
// sweep go: those writers saw a sweep running and left it to this one.
typedef struct {
    Kept *v;
    size_t n, cap;
    uint64_t total;
} Listing;

static bool list_one(void *ctx, const char *dir, const char *name, const os64_dirent_t *e)
{
    Listing *l = ctx;
    (void)dir;
    if (!is_kept(e->name))
        return true;
    if (l->n == l->cap) {
        Kept *grown = os64_realloc(l->v, l->cap * 2 * sizeof(*l->v));
        if (grown == NULL)
            return false;
        l->v = grown;
        l->cap *= 2;
    }
    os64_strcopy(l->v[l->n].name, sizeof(l->v[l->n].name), name);
    l->v[l->n].size = e->size;
    l->v[l->n].mtime = e->mtime;
    l->total += e->size;
    l->n++;
    return true;
}

static bool evict_pass(way_cache_t *c)
{
    Listing l = {os64_malloc(256 * sizeof(Kept)), 0, 256, 0};
    if (l.v != NULL)
        walk(c, list_one, &l);
    Kept *v = l.v;
    size_t n = l.n;
    uint64_t total = l.total;
    Kept *tmp = v != NULL ? os64_malloc(n * sizeof(*tmp) + 1) : NULL;
    if (tmp != NULL) {
        sort_by_time(v, tmp, n);
        char path[OS64_PATH_MAX];
        uint64_t keep = total > cap_of(c) ? cap_of(c) / 10 * 9 : total;
        for (size_t i = 0; i < n && total > keep; i++)
            if (os64_snprintf(path, sizeof(path), "%s/%s", c->dir, v[i].name) > 0 &&
                os64_unlink(path) == 0)
                total -= v[i].size;
    }
    os64_free(tmp);
    os64_free(v);
    os64_lock_acquire(&c->lock);
    uint64_t cap = cap_of(c);
    c->total = total + c->during;
    bool again = c->during != 0 && (c->total > cap || c->since >= cap / 16);
    c->during = 0;
    if (again)
        c->since = 0;
    else
        c->evicting = false;
    os64_lock_release(&c->lock);
    return again;
}

static void evict(way_cache_t *c)
{
    while (evict_pass(c)) {
    }
}

// Past the cap, or due a count, one thread sweeps: the first to see it,
// while no other is. A browser over the cap by what others wrote finds out
// within a sixteenth of the cap of its own writing.
static void sweep_if_due(way_cache_t *c)
{
    os64_lock_acquire(&c->lock);
    uint64_t cap = cap_of(c);
    bool sweep = (c->total > cap || c->since >= cap / 16) && !c->evicting;
    if (sweep) {
        c->evicting = true;
        c->since = 0;
        c->during = 0;
    }
    os64_lock_release(&c->lock);
    if (sweep)
        evict(c);
}

// One piece of a file being published.
typedef struct {
    const void *bytes;
    size_t len;
} Piece;

// A head and the pieces after it, published at `path`: written under a
// name no other writer has and renamed over its place, so a reader sees the
// old file or the new one whole. Counted against the cap. False when
// nothing was published.
static bool publish(way_cache_t *c, const char *path, const char *head, size_t hlen,
                    const Piece *pieces, int32_t npieces)
{
    char temp[OS64_PATH_MAX];
    uint32_t seq = __atomic_add_fetch(&c->seq, 1, __ATOMIC_RELAXED);
    int n = os64_snprintf(temp, sizeof(temp), "%s.%lu.%lu.new", path,
                          (unsigned long)os64_taskid(), (unsigned long)seq);
    int64_t h = hlen != 0 && n > 0 && (size_t)n < sizeof(temp) ? os64_open(temp, "x") : -1;
    // A bucket is made by the first file that goes into it.
    char *slash = h < 0 && hlen != 0 && n > 0 && (size_t)n < sizeof(temp) ? os64_strrchr(temp, '/') : NULL;
    if (slash != NULL) {
        *slash = '\0';
        (void)os64_mkdir(temp);
        *slash = '/';
        h = os64_open(temp, "x");
    }
    bool ok = h >= 0 && write_all((int32_t)h, head, hlen);
    size_t written = hlen;
    for (int32_t i = 0; ok && i < npieces; i++) {
        ok = write_all((int32_t)h, pieces[i].bytes, pieces[i].len);
        written += pieces[i].len;
    }
    if (h >= 0)
        ok = os64_close((int32_t)h) == 0 && ok;
    ok = ok && os64_rename(temp, path) == 0;
    if (!ok && h >= 0)
        (void)os64_unlink(temp);
    if (!ok)
        return false;
    os64_lock_acquire(&c->lock);
    c->total += written;
    c->since += written;
    if (c->evicting)
        c->during += written;
    os64_lock_release(&c->lock);
    sweep_if_due(c);
    return true;
}

bool way_cache_put(way_cache_t *c, const way_entry_t *e, const way_blocks_t *blocks,
                   const uint8_t *body, size_t len)
{
    char path[OS64_PATH_MAX];
    const way_blocks_t *b = blocks != NULL ? blocks : &kNoBlocks;
    const way_cache_key_t key = {e->partition, e->credentials, e->url};
    if (!way_cache_enabled(c) || len > cap_of(c) / 8 ||
        (uint64_t)b->headers_len + b->omitted_len + b->vary_len > ENTRY_BLOCKS_MAX ||
        !path_of(c, &key, KIND_ENTRY, path, sizeof(path)))
        return false;
    char *head = os64_malloc(ENTRY_HEAD_MAX);
    size_t hlen = head != NULL ? entry_head(e, b, len, head, ENTRY_HEAD_MAX) : 0;
    const Piece pieces[] = {{body, len}, {b->headers, b->headers_len}, {b->omitted, b->omitted_len},
                            {b->vary, b->vary_len}};
    bool ok = publish(c, path, head, hlen, pieces, 4);
    os64_free(head);
    if (ok) {
        os64_lock_acquire(&c->lock);
        c->stored++;
        os64_lock_release(&c->lock);
    }
    return ok;
}

// A tag, a partition or an address is one line of the head: any of them
// holding a line break would make a head that reads as something else.
static bool one_line(const char *s, size_t max)
{
    size_t n = 0;
    for (; s[n] != '\0'; n++)
        if (s[n] == '\n' || s[n] == '\r' || n == max)
            return false;
    return n > 0;
}

bool way_cache_companion_put(way_cache_t *c, const way_cache_key_t *key, const char *tag,
                             const uint8_t *bytes, size_t len)
{
    char path[OS64_PATH_MAX];
    if (!way_cache_enabled(c) || len > cap_of(c) / 8 || !key_usable(key) ||
        !one_line(key->partition, WAY_PARTITION_MAX - 1) || !one_line(key->url, OS64_FETCH_URL_MAX - 1) ||
        !one_line(tag, WAY_COMPANION_TAG_MAX - 1) ||
        !path_of(c, key, KIND_COMPANION, path, sizeof(path)))
        return false;
    char *head = os64_malloc(COMPANION_HEAD_MAX);
    int n = head != NULL ? os64_snprintf(head, COMPANION_HEAD_MAX,
                                         COMPANION_MAGIC "\npartition %s\ncredentials %d\nurl %s\ntag %s\n"
                                         "length %lu\n\n",
                                         key->partition, key->credentials ? 1 : 0, key->url, tag,
                                         (unsigned long)len)
                         : 0;
    size_t hlen = n > 0 && (size_t)n < COMPANION_HEAD_MAX ? (size_t)n : 0;
    const Piece piece = {bytes, len};
    bool ok = publish(c, path, head, hlen, &piece, 1);
    os64_free(head);
    return ok;
}

void way_cache_set_cap(way_cache_t *c, uint64_t cap)
{
    __atomic_store_n(&c->cap, cap, __ATOMIC_RELAXED);
    if (c->usable)
        sweep_if_due(c);
}
