// load.c — the I/O half of a browsing session: an address in, a page out,
// through libfetch. Everything a face sees of it arrives as a sentence in
// the leg's status or a question through the leg's face.

#include <stdarg.h>

#include "internal.h"
#include "way/sandbox.h"
#include "os64/date.h"
#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/str.h"

// A load's sentences are its leg's, never the session's: the leg may be on
// another thread than the session (way.h § THREADS).
__attribute__((format(printf, 2, 3))) static void leg_say(way_leg_t *s, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    os64_vsnprintf(s->status, sizeof(s->status), fmt, args);
    va_end(args);
}

// ── What libfetch asks us ───────────────────────────────────────────────

static bool fetch_cancelled(void *ctx)
{
    way_leg_t *s = ctx;
    return s->face.cancelled != NULL && s->face.cancelled(s->face.ctx);
}

// The wall clock a cookie's expiry is judged by, in UTC seconds.
static int64_t now_utc(void)
{
    os64_time_t t;
    return os64_time(&t) == 0 ? t.epoch : 0;
}

_Static_assert(OS64_FETCH_HOP_FIELDS_MAX >=
                   WAY_IDENTITY_MAX + WAY_ORIGIN_LINE_MAX + WAY_COOKIE_LINE_MAX + WAY_REFERER_LINE_MAX,
               "a hop's Origin, Cookie and Referer lines keep their room beside who is asking");

// A hop's lines that say who is asking (way_identity_lines), with `m`
// stepped to the hop first, within WAY_IDENTITY_MAX of `cap`: the rest is
// the Origin's, the cookies' and the Referer's. The length written: 0 when
// they do not fit, which sends the hop without them rather than refusing it.
static size_t hop_identity(const way_identity_t *id, way_metadata_t *m, const os64_url_t *hop,
                           char *out, size_t cap)
{
    way_origin_t to;
    way_origin_of_url(hop, 0, &to);
    way_metadata_hop(m, &to);
    if (!way_identity_lines(id, m, &to, 0, out, cap < WAY_IDENTITY_MAX ? cap : WAY_IDENTITY_MAX))
        return 0;
    return os64_strlen(out);
}

// A hop's Referer, "" for none.
static const char *hop_referer(way_referer_t *r, const os64_url_t *hop)
{
    way_origin_t to;
    way_origin_of_url(hop, 0, &to);
    return way_referer_hop(r, &to);
}

// A hop that sends the form's body names the document that asked
// (way_navigation_origin). The length written, 0 for a hop that names none.
static size_t leg_origin(const way_leg_t *s, const os64_url_t *hop, char *out, size_t cap)
{
    char origin[WAY_ORIGIN_TEXT_MAX];
    way_origin_t to;
    way_origin_of_url(hop, 0, &to);
    if (!s->posting ||
        !way_navigation_origin(&s->metadata, s->policy, s->left_at != 0, &to, origin, sizeof(origin)))
        return 0;
    size_t n = os64_snprintf(out, cap, "Origin: %s\r\n", origin);
    return n < cap ? n : 0;
}

// Each hop's lines: who is asking, a POST's Origin, then its Cookie and
// Referer, from the browser's jar and the page the load was asked for from.
static bool leg_headers(void *ctx, const os64_url_t *hop, bool encrypted, char *out, size_t cap)
{
    way_leg_t *s = ctx;
    size_t used = hop_identity(s->identity, &s->metadata, hop, out, cap);
    used += leg_origin(s, hop, out + used, cap - used);
    int32_t left = way_hop_headers(s->session->jar, hop_referer(&s->referer, hop), hop, encrypted, now_utc(),
                                   out + used, cap - used);
    way_cookies_short_note(&s->cookies_short, hop, left);
    return true;
}

static void leg_cookie(void *ctx, const os64_url_t *from, bool encrypted, const char *value,
                       size_t len)
{
    way_leg_t *s = ctx;
    way_jar_hear(s->session->jar, from, encrypted, value, len, now_utc());
}

// Whether the `len` bytes at `name` spell `want` (lowercase), in any case.
static bool name_is(const char *name, size_t len, const char *want)
{
    size_t n = os64_strlen(want);
    if (len != n)
        return false;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c != want[i])
            return false;
    }
    return true;
}

// `name` among a frame's lines not read, once.
static void frame_omit(way_frame_load_t *f, const char *name)
{
    size_t n = os64_strlen(name);
    for (size_t at = 0; at + n + 2 <= f->omitted_len; at++)
        if (os64_memcmp(f->omitted + at, name, n) == 0 && f->omitted[at + n] == '\r')
            return;
    if (f->omitted_len + n + 2 > sizeof(f->omitted))
        return;     // never: the buffer holds both names
    os64_memcpy(f->omitted + f->omitted_len, name, n);
    os64_memcpy(f->omitted + f->omitted_len + n, "\r\n", 2);
    f->omitted_len += n + 2;
}

// A frame's framing line, kept for way_frame_framing (way_frame_load_t):
// whole, or by name when it was too long to read or does not fit.
static void frame_line(way_frame_load_t *f, const char *canonical, const char *name, size_t name_len,
                       const char *value, size_t value_len)
{
    size_t need = name_len + 2 + value_len + 2;
    if (value == NULL || f->lines_len + need > sizeof(f->lines)) {
        frame_omit(f, canonical);
        return;
    }
    char *at = f->lines + f->lines_len;
    os64_memcpy(at, name, name_len);
    os64_memcpy(at + name_len, ": ", 2);
    os64_memcpy(at + name_len + 2, value, value_len);
    os64_memcpy(at + name_len + 2 + value_len, "\r\n", 2);
    f->lines_len += need;
}

// Each head's Content-Disposition, for way_leg_t.offer, its opener policy
// lines, its sandbox and policies, its permissions policy, its
// Referrer-Policy and a frame's framing lines: a redirect's are heard too,
// and the hop that follows it empties them (hop_ask, and way_referer_hop its
// own), so what is left when the last head is in is the final head's.
static void leg_header(void *ctx, const char *name, size_t name_len, const char *value, size_t value_len)
{
    way_leg_t *s = ctx;
    way_referer_hear(&s->referer, name, name_len, value, value_len);
    way_coop_hear(&s->coop, name, name_len, value, value_len);
    s->sandbox = way_csp_sandbox_hear(s->sandbox, name, name_len, value, value_len);
    s->csp = way_csp_hear(s->csp, name, name_len, value, value_len);
    way_permissions_hear(&s->permissions, name, name_len, value, value_len);
    if (s->frame != NULL) {
        if (name_is(name, name_len, "content-security-policy"))
            frame_line(s->frame, "Content-Security-Policy", name, name_len, value, value_len);
        else if (name_is(name, name_len, "x-frame-options"))
            frame_line(s->frame, "X-Frame-Options", name, name_len, value, value_len);
    }
    if (value == NULL || !name_is(name, name_len, "content-disposition"))
        return;
    s->offer.attachment = way_disposition_saves(value, value_len);
    if (value_len >= sizeof(s->offer.disposition)) {
        s->offer.disposition[0] = '\0';
        return;
    }
    os64_memcpy(s->offer.disposition, value, value_len);
    s->offer.disposition[value_len] = '\0';
}

// The same two for a fetch a face makes itself, whose cancellation rides
// in the hooks because libfetch has one context for all of them.
static bool hooks_cancelled(void *ctx)
{
    way_hooks_t *h = ctx;
    return h->cancelled != NULL && h->cancelled(h->cancel_ctx);
}

static bool hooks_headers(void *ctx, const os64_url_t *hop, bool encrypted, char *out, size_t cap)
{
    way_hooks_t *h = ctx;
    size_t used = hop_identity(h->identity, &h->metadata, hop, out, cap);
    int32_t left = way_hop_headers(h->jar, hop_referer(&h->referer, hop), hop, encrypted, now_utc(), out + used,
                                   cap - used);
    way_cookies_short_note(&h->cookies_short, hop, left);
    return true;
}

static void hooks_cookie(void *ctx, const os64_url_t *from, bool encrypted, const char *value,
                         size_t len)
{
    way_hooks_t *h = ctx;
    way_jar_hear(h->jar, from, encrypted, value, len, now_utc());
}

// Each head's Referrer-Policy, which a redirect's changes the next hop's
// Referer by, and its policies (way_hooks_t.policies).
static void hooks_header(void *ctx, const char *name, size_t name_len, const char *value, size_t value_len)
{
    way_hooks_t *h = ctx;
    way_referer_hear(&h->referer, name, name_len, value, value_len);
    if (h->hears_policies)
        h->policies = way_csp_hear(h->policies, name, name_len, value, value_len);
}

void way_fetch_hooks(way_hooks_t *hooks, os64_fetch_options_t *opt)
{
    way_referer_start(&hooks->referer, hooks->referrer, hooks->policy);
    hooks->hears_policies = false;
    opt->headers_for = hooks_headers;
    opt->on_header = hooks_header;
    opt->on_set_cookie = hooks_cookie;
    opt->cancelled = hooks_cancelled;
    opt->ctx = hooks;
    opt->tap = hooks->tap;
    opt->order = way_identity_order(hooks->identity, &hooks->metadata);
    opt->keep_alive = way_identity_keep_alive(hooks->identity);
    way_identity_h2(hooks->identity, hooks->metadata.dest, &opt->h2, &opt->h2_weight, &opt->h2_priority, &opt->http1);
    const char *accept = way_identity_accept(hooks->identity, hooks->metadata.dest);
    if (accept != NULL)
        opt->accept = accept;
}

// ── A body read whole, through the cache ────────────────────────────────

// Every hop takes the library's own verdict but one: a same-origin
// request (a worker's script) stops at a redirect off the origin that
// asked, Fetch's main fetch refusing it (§ 4.1), and the 3xx is its answer.
// What is noted is whether a hop was a redirect the server does not
// promise to repeat, and what a permanent one said about keeping it.
static os64_fetch_verdict_t hooks_hop(void *ctx, const os64_fetch_hop_t *hop)
{
    way_hooks_t *h = ctx;
    way_csp_release(h->policies);
    h->policies = NULL;
    if (!way_dest_navigates(h->metadata.dest) && h->metadata.mode == WAY_MODE_SAME_ORIGIN) {
        way_origin_t to;
        way_origin_of(hop->whole, 0, &to);
        if (hop->kind != OS64_FETCH_HOP_WHOLE || !way_origin_same(&to, &h->metadata.origin))
            return OS64_FETCH_HOP_STOP;
    }
    if (hop->status != 301 && hop->status != 308)
        h->passing_hop = true;
    way_chain_hop(&h->chain, &hop->keep, now_utc());
    return OS64_FETCH_HOP_DEFAULT;
}

// The body, whole, up to `cap` bytes. NULL on no memory, when the fetch
// did not deliver all of it, or when there is more than `cap`.
static uint8_t *read_whole(os64_fetch_t *f, size_t cap, size_t *len)
{
    size_t at = 0, size = 16u * 1024u < cap ? 16u * 1024u : cap;
    uint8_t *buf = os64_malloc(size > 0 ? size : 1);
    if (buf == NULL)
        return NULL;
    for (;;) {
        if (at == size) {
            if (size >= cap) {
                // ASK FOR THE BYTE THAT WOULD CROSS THE CAP: libfetch refuses
                // a body at max_body on the read that would pass it, not
                // before, and a buffer that stopped at exactly the cap would
                // take the first `cap` bytes of something longer for all of it.
                uint8_t probe;
                (void)os64_fetch_read(f, &probe, 1);
                break;
            }
            size_t want = size * 2 > cap ? cap : size * 2;
            uint8_t *grown = os64_realloc(buf, want);
            if (grown == NULL) {
                os64_free(buf);
                return NULL;
            }
            buf = grown;
            size = want;
        }
        int64_t n = os64_fetch_read(f, buf + at, size - at);
        if (n <= 0)
            break;
        at += (size_t)n;
    }
    if (os64_fetch_status(f) != OS64_FETCH_OK) {
        os64_free(buf);
        return NULL;
    }
    *len = at;
    return buf;
}

// Whether a kept entry may answer: a same-origin request (a worker's
// script) takes none that a redirect took off the origin that asked. A
// kept entry passes no hop again, so this is hooks_hop's rule for it, and
// the network, asked instead, stops at that redirect. And a worker's own
// script takes none whose response may have named a policy, which the
// worker would be held to and the entry does not hold.
static bool kept_admitted(const way_metadata_t *asked, const way_entry_t *e)
{
    if (asked->dest == WAY_DEST_WORKER && !e->no_policy)
        return false;
    if (way_dest_navigates(asked->dest) || asked->mode != WAY_MODE_SAME_ORIGIN)
        return true;
    way_origin_t to;
    way_origin_of(e->final, 0, &to);
    return way_origin_same(&to, &asked->origin);
}

// A kept entry as the answer.
static bool serve(way_whole_t *out, const way_entry_t *e, uint8_t *body, size_t len,
                  way_served_t how)
{
    out->bytes = body;
    out->len = len;
    out->status = e->status;
    os64_strcopy(out->content_type, sizeof(out->content_type), e->content_type);
    os64_strcopy(out->charset, sizeof(out->charset), e->charset);
    os64_strcopy(out->url, sizeof(out->url), e->final);
    out->referrer_policy = e->referrer_policy;
    out->served = how;
    out->fetch = OS64_FETCH_OK;
    return true;
}

bool way_fetch_whole(way_hooks_t *hooks, const char *url, os64_fetch_options_t *opt,
                     size_t cap, way_whole_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    out->referrer_policy = WAY_POLICY_UNSAID;
    way_fetch_hooks(hooks, opt);
    opt->on_hop = hooks_hop;
    opt->max_body = cap;
    hooks->passing_hop = false;
    hooks->hears_policies = true;
    hooks->policies = NULL;
    way_chain_start(&hooks->chain);
    // The request as the caller described it, before any hop: a request
    // asked again starts its URL list again.
    const way_metadata_t asked_for = hooks->metadata;
    // Only a plain GET is the same request every time: a caller's own
    // headers could change what comes back.
    way_cache_t *cache = hooks->cache;
    bool plain = opt->method == OS64_FETCH_METHOD_GET && opt->body == NULL &&
                 (opt->extra_headers == NULL || opt->extra_headers[0] == '\0');
    bool caching = plain && way_cache_enabled(cache);
    // Kept under the page's site (SCRIPT_CACHE.md § 3) and by whether the
    // request sends cookies, which it does when it has a jar: a picture, a
    // sheet and a classic script go with the page's cookies
    // (way_hop_headers); a worker's script with its credentials omitted has
    // no jar, and its anonymous reply is another key's.
    char partition[WAY_PARTITION_MAX];
    way_partition_of(&asked_for.origin, partition, sizeof(partition));
    const bool credentialed = hooks->jar != NULL;
    const way_cache_key_t key = {partition, credentialed, url};
    way_entry_t *e = caching ? os64_malloc(sizeof(*e)) : NULL;
    uint8_t *kept = NULL;
    size_t kept_len = 0;
    // A reply a script's request kept may vary on what it sent (its
    // recorded Vary values, SCRIPT_CACHE.md § 4), which these requests do
    // not say: such an entry is another request's, and a miss here.
    way_blocks_t blocks;
    bool have = e != NULL && way_cache_find(cache, &key, e, &kept, &kept_len, &blocks, cap) && blocks.vary_len == 0 &&
                kept_admitted(&asked_for, e);
    int64_t now = now_utc();
    if (have && way_keep_fresh(&e->keep, now)) {
        serve(out, e, kept, kept_len, WAY_SERVED_KEPT);
        out->kept = true;
        way_cache_count(cache, WAY_SERVED_KEPT);
        os64_free(e);
        return true;
    }
    // The question that asks whether it changed goes out on a copy: the
    // caller's options outlive this frame, and its conditions do not. A
    // validator is the kept RESOURCE's, and two resources may share one
    // (RFC 9110 § 8.8.1): it is asked only when the entry came from the
    // address asked for, since libfetch sends a request's headers on every
    // hop. One reached through redirects is fetched whole when stale.
    char conditions[OS64_FETCH_EXTRA_MAX];
    os64_fetch_options_t ask = *opt;
    bool asked = have && os64_streq(e->final, url) &&
                 way_keep_conditions(&e->keep, conditions, sizeof(conditions)) > 0;
    if (asked)
        ask.extra_headers = conditions;

    os64_fetch_t *f = os64_fetch_open(url, &ask);
    const os64_fetch_head_t *head = f != NULL ? os64_fetch_head(f) : NULL;
    // A 304 from another resource — the address redirects now — validates
    // nothing kept here: asked again, without the condition.
    if (asked && head != NULL && head->status == 304 && !os64_streq(head->url_text, e->final)) {
        os64_fetch_close(f);
        hooks->passing_hop = false;
        way_csp_release(hooks->policies);
        hooks->policies = NULL;
        way_chain_start(&hooks->chain);
        hooks->metadata = asked_for;
        way_referer_start(&hooks->referer, hooks->referrer, hooks->policy);
        ask.extra_headers = opt->extra_headers;
        asked = false;
        f = os64_fetch_open(url, &ask);
        head = f != NULL ? os64_fetch_head(f) : NULL;
    }
    out->fetch = f != NULL ? os64_fetch_status(f) : OS64_FETCH_NO_MEMORY;
    bool served = false;
    if (head == NULL) {
        // The server could not be reached at all: a stale entry that may be
        // used so is better than no picture (CACHE.md, decision 3). A TLS
        // failure is not this: somebody may be in the way.
        bool unreachable = out->fetch == OS64_FETCH_DIAL_FAILED || out->fetch == OS64_FETCH_SILENT;
        if (have && unreachable && way_keep_stale_ok(&e->keep)) {
            served = serve(out, e, kept, kept_len, WAY_SERVED_STALE);
            out->kept = true;
            way_cache_count(cache, WAY_SERVED_STALE);
            kept = NULL;
        }
    } else if (asked && head->status == 304) {
        // Not modified: the kept body — the 304 is the kept resource's,
        // since it came from the address the entry came from — with what
        // the 304 and any redirects on the way said laid over what was
        // kept, which starts its freshness again. When they forbid keeping
        // it any longer, it goes; this once, it is still the answer.
        bool keep = !hooks->passing_hop && way_keep_confirm(&e->keep, &head->keep, now_utc()) &&
                    way_chain_apply(&hooks->chain, &e->keep, now_utc());
        // A 304's own policies are the reply's from now on.
        e->no_policy = e->no_policy && hooks->policies == NULL;
        e->referrer_policy = hooks->referer.heard != WAY_POLICY_UNSAID ? hooks->referer.heard : e->referrer_policy;
        if (keep)
            (void)way_cache_put(cache, e, NULL, kept, kept_len);
        else
            way_cache_drop(cache, &key);
        served = serve(out, e, kept, kept_len, WAY_SERVED_CONFIRMED);
        // Held either way while it is kept: a rewrite that failed leaves
        // the entry it would have replaced, which holds this same body.
        out->kept = keep;
        way_cache_count(cache, WAY_SERVED_CONFIRMED);
        kept = NULL;
    } else {
        size_t len = 0;
        uint8_t *bytes = read_whole(f, cap, &len);
        out->fetch = os64_fetch_status(f);
        // The fetch was fine and the buffer could not be had: its own
        // status says OK, which is no reason for a body that is not here.
        if (bytes == NULL && out->fetch == OS64_FETCH_OK)
            out->fetch = OS64_FETCH_NO_MEMORY;
        if (bytes != NULL) {
            out->bytes = bytes;
            out->len = len;
            out->status = head->status;
            os64_strcopy(out->content_type, sizeof(out->content_type), head->content_type);
            os64_strcopy(out->charset, sizeof(out->charset), head->charset);
            os64_strcopy(out->url, sizeof(out->url), head->url_text);
            out->referrer_policy = hooks->referer.heard;
            served = true;
            // Kept when it is a whole 200 reached directly or by permanent
            // redirects, and it and they say it may be (way_keep_read,
            // way_chain_apply).
            if (e != NULL && head->status == 200 && !hooks->passing_hop &&
                way_keep_read(&head->keep, now_utc(), &e->keep) &&
                way_chain_apply(&hooks->chain, &e->keep, now_utc())) {
                os64_strcopy(e->partition, sizeof(e->partition), partition);
                e->credentials = credentialed;
                os64_strcopy(e->url, sizeof(e->url), url);
                os64_strcopy(e->final, sizeof(e->final), head->url_text);
                e->status = head->status;
                os64_strcopy(e->content_type, sizeof(e->content_type), head->content_type);
                os64_strcopy(e->charset, sizeof(e->charset), head->charset);
                e->no_policy = hooks->policies == NULL;
                e->referrer_policy = hooks->referer.heard;
                out->kept = way_cache_put(cache, e, NULL, bytes, len);
            } else if (have) {
                // A new answer that is not kept is still newer than the
                // kept one, which must not come back as stale.
                way_cache_drop(cache, &key);
            }
        }
    }
    if (f != NULL)
        os64_fetch_close(f);
    if (served && asked_for.dest == WAY_DEST_WORKER)
        out->policies = hooks->policies;
    else
        way_csp_release(hooks->policies);
    hooks->policies = NULL;
    os64_free(kept);
    os64_free(e);
    return served;
}

// The heard head's policies set aside, as its sandbox is, over those of the
// hop before.
static void policies_aside(way_leg_t *s)
{
    way_csp_release(s->csp_hop);
    s->csp_hop = s->csp;
    s->csp = NULL;
}

// A DOWNGRADE IS A PERSON'S DECISION, which is the whole reason libfetch
// takes a callback: a script may not follow https into http, and somebody at
// a keyboard may. A frame's load asks nobody, so it declines one. A frame's
// hop to an address its chain may not load is mixed content, stopped before
// it is asked for (Mixed Content § 4.4). Every other hop takes the library's
// own verdict. Every hop is also where the load learns whether it left the
// asked origin.
static os64_fetch_verdict_t hop_ask(void *ctx, const os64_fetch_hop_t *hop)
{
    way_leg_t *s = ctx;
    // A hop that names nowhere is never followed. Without a Location field
    // at all it is no redirect to Fetch but the final response, which a
    // frame is judged by and shows (way_open), so what was heard of its
    // head stays: its framing lines and its disposition. The load ends
    // stopped, and way_open takes a stopped load's opener policy, sandbox
    // and permissions from the pairs set aside, so this head's are copied
    // there.
    if (s->frame != NULL && hop->kind == OS64_FETCH_HOP_NONE) {
        s->coop_hop = s->coop;
        s->sandbox_hop = s->sandbox;
        s->permissions_hop = s->permissions;
        policies_aside(s);
        return OS64_FETCH_HOP_STOP;
    }
    s->posting = hop->to_method == OS64_FETCH_METHOD_POST;
    // The redirect's own, heard before this: an attachment is a final
    // head's to say, which one with no Location is for a page's load too.
    if (hop->kind != OS64_FETCH_HOP_NONE) {
        s->offer.disposition[0] = '\0';
        s->offer.attachment = false;
    }
    // The redirect's opener policy lines, sandbox and permissions are kept
    // aside, not emptied: a page's load that stops here shows this head
    // (way_open).
    s->coop_hop = s->coop;
    os64_memset(&s->coop, 0, sizeof(s->coop));
    s->sandbox_hop = s->sandbox;
    s->sandbox = 0;
    s->permissions_hop = s->permissions;
    os64_memset(&s->permissions, 0, sizeof(s->permissions));
    policies_aside(s);
    if (s->frame != NULL)
        s->frame->lines_len = s->frame->omitted_len = 0;
    // The first hop whose target is off the asked origin, or has no parsed
    // target to compare, is noted by its number: the load's redirectCount
    // is 0 when that hop was one of those followed (way_head_t.redirects).
    // A hop that is not followed (none named, refused, declined, past the
    // limit) asks here all the same, and its number is past the followed.
    bool parsed = hop->kind == OS64_FETCH_HOP_WHOLE || hop->kind == OS64_FETCH_HOP_DOWNGRADE ||
                  hop->kind == OS64_FETCH_HOP_SELF;
    if (s->left_at == 0) {
        way_origin_t target;
        if (parsed)
            way_origin_of(hop->whole, 0, &target);
        if (!parsed || !way_origin_same(&s->asked_origin, &target))
            s->left_at = hop->number;
    }
    if (s->frame != NULL && parsed &&
        way_frame_mixed(hop->whole, s->frame->chain, s->frame->n, s->frame->prohibits_mixed) != WAY_FRAME_ALLOWED) {
        s->frame->verdict = WAY_FRAME_MIXED;
        os64_strcopy(s->frame->at, sizeof(s->frame->at), hop->whole);
        leg_say(s, " a frame on an encrypted page may not follow a hop to unencrypted %s", hop->target.host);
        return OS64_FETCH_HOP_STOP;
    }
    if (hop->kind != OS64_FETCH_HOP_DOWNGRADE)
        return OS64_FETCH_HOP_DEFAULT;
    if (s->frame != NULL) {
        leg_say(s, " a frame does not follow a hop to unencrypted %s", hop->target.host);
        return OS64_FETCH_HOP_STOP;
    }
    char question[WAY_SENTENCE_MAX];
    // A POST that the hop would REPLAY says so: what goes out in clear is
    // what somebody typed, not just an address.
    os64_snprintf(question, sizeof(question),
                  hop->to_method == OS64_FETCH_METHOD_POST
                      ? " Resend form data unencrypted to %s?"
                      : " %s sends you to unencrypted http - follow?",
                  hop->target.host);
    bool yes = s->face.confirm != NULL &&
               s->face.confirm(s->face.ctx, question, true, " stopped at the unencrypted hop");
    if (yes)
        leg_say(s, " following an unencrypted hop");
    return yes ? OS64_FETCH_HOP_FOLLOW : OS64_FETCH_HOP_STOP;
}

// Says something and has the face show it now.
static void show(way_leg_t *s)
{
    if (s->face.progress != NULL)
        s->face.progress(s->face.ctx, s->status);
}

// ── Judging a head ──────────────────────────────────────────────────────

// The head, copied out of the fetch (way.h: the fetch's own storage dies
// with it).
static void head_copy(way_head_t *out, const os64_fetch_head_t *head, way_body_t body)
{
    os64_memset(out, 0, sizeof(*out));
    out->status = head->status;
    os64_strcopy(out->reason, sizeof(out->reason), head->reason);
    os64_strcopy(out->content_type, sizeof(out->content_type), head->content_type);
    os64_strcopy(out->charset, sizeof(out->charset), head->charset);
    os64_strcopy(out->url, sizeof(out->url), head->url_text);
    out->posted = head->method == OS64_FETCH_METHOD_POST;
    out->encrypted = head->encrypted;
    out->body = body;
    os64_strcopy(out->last_modified, sizeof(out->last_modified), head->keep.last_modified);
}

static bool open_page(way_leg_t *s, const char *url, const os64_page_request_t *request,
                      way_opening_t *out, os64_fetch_status_t *why)
{
    os64_memset(out, 0, sizeof(*out));
    if (why)
        *why = OS64_FETCH_OK;
    leg_say(s, " fetching %s", url);
    show(s);
    way_origin_of(url, 0, &s->asked_origin);
    way_referer_start(&s->referer, s->referrer, s->policy);
    s->left_at = 0;
    os64_memset(&s->coop, 0, sizeof(s->coop));
    os64_memset(&s->coop_hop, 0, sizeof(s->coop_hop));
    s->sandbox = s->sandbox_hop = 0;
    os64_memset(&s->permissions, 0, sizeof(s->permissions));
    os64_memset(&s->permissions_hop, 0, sizeof(s->permissions_hop));
    s->offer.url[0] = s->offer.type[0] = s->offer.disposition[0] = '\0';
    s->offer.file = s->offer.attachment = false;
    s->offer.length = -1;
    s->no_content = 0;
    way_frame_load_t *frame = s->frame;
    if (frame != NULL) {
        frame->verdict = WAY_FRAME_ALLOWED;
        frame->at[0] = '\0';
        frame->lines_len = frame->omitted_len = 0;
        // A chain the judgements cannot index, or none, which they would
        // answer ALLOWED, and a request that is not a frame's (a page's
        // metadata would send Sec-Fetch-Dest: document and a person's
        // Sec-Fetch-User) are a caller's mistake, and load nothing.
        if (frame->n < 1 || frame->n > WAY_FRAME_DEPTH_MAX || s->metadata.dest != WAY_DEST_IFRAME) {
            if (why)
                *why = OS64_FETCH_REQUEST_FAILED;
            leg_say(s, " nothing fetched: a frame's load needs 1 to %d documents above it and a frame's metadata"
                       " (it had %zu, and %s metadata)", WAY_FRAME_DEPTH_MAX, frame->n,
                    s->metadata.dest == WAY_DEST_IFRAME ? "a frame's" : "another request's");
            return false;
        }
        // The first request is a hop as each redirect is (hop_ask).
        if (way_frame_mixed(url, frame->chain, frame->n, frame->prohibits_mixed) != WAY_FRAME_ALLOWED) {
            frame->verdict = WAY_FRAME_MIXED;
            os64_strcopy(frame->at, sizeof(frame->at), url);
            leg_say(s, " a frame on an encrypted page may not load %s unencrypted", url);
            return false;
        }
    }

    os64_html_options_t limits = os64_html_options_default();
    os64_fetch_options_t opt = {0};
    opt.user_agent = s->agent;
    // Pictures are asked for only on a GET: a POST's reply is never shown as
    // a picture (below), so advertising one would invite a reply refused. A
    // POST a redirect turns into a GET asks for them from there on.
    bool posting = request != NULL && request->method == OS64_PAGE_METHOD_POST;
    // A page list too long to compose is sent as it is, and libfetch refuses
    // it: an Accept is never cut short.
    char accept[OS64_FETCH_ACCEPT_MAX], accept_get[OS64_FETCH_ACCEPT_MAX];
    const char *with_pictures = way_accept_compose(s->session->accept, s->pictures, accept_get,
                                                   sizeof(accept_get));
    const char *pages = way_accept_compose(s->session->accept, NULL, accept, sizeof(accept));
    if (with_pictures == NULL || pages == NULL)
        with_pictures = pages = s->session->accept;
    opt.accept = posting ? pages : with_pictures;
    opt.accept_get = with_pictures;
    // A preset that names a navigation list of its own asks with it, on a
    // form's POST as on any navigation, a frame's by the frame's row, as a
    // browser does.
    const char *preset = way_identity_accept(s->identity, s->metadata.dest);
    if (preset != NULL) {
        opt.accept = preset;
        opt.accept_get = NULL;
    }
    opt.order = way_identity_order(s->identity, &s->metadata);
    opt.keep_alive = way_identity_keep_alive(s->identity);
    way_identity_h2(s->identity, s->metadata.dest, &opt.h2, &opt.h2_weight, &opt.h2_priority, &opt.http1);
    opt.max_body = limits.max_bytes;     // the same page, the same cap
    opt.cancelled = fetch_cancelled;
    opt.on_hop = hop_ask;
    opt.headers_for = leg_headers;
    opt.on_set_cookie = leg_cookie;
    opt.on_header = leg_header;
    opt.ctx = s;
    opt.tap = s->tap;
    s->posting = s->metadata.posted = posting;
    if (posting) {
        opt.method = OS64_FETCH_METHOD_POST;
        opt.body = request->body;
        opt.body_len = request->body_len;
        opt.content_type = request->content_type;
    }

    os64_fetch_t *f = os64_fetch_open(url, &opt);
    if (!f) {
        leg_say(s, " out of memory fetching %s", url);
        return false;
    }
    const os64_fetch_head_t *head = os64_fetch_head(f);
    // A FRAME SHOWS ONLY A FINAL RESPONSE, where a page shows a redirect's
    // own body: a redirect that was not followed, or one past the limit, is
    // a failure. hop_ask has said why for mixed content and a declined
    // downgrade; every other stop says libfetch's reason. A redirect status
    // with no Location at all is the final response (Fetch's), and is
    // judged and shown as one.
    os64_fetch_status_t ended = os64_fetch_status(f);
    const os64_fetch_hop_t *stop = &os64_fetch_detail(f)->hop;
    bool final_redirect = ended == OS64_FETCH_REDIRECT_STOPPED && stop->kind == OS64_FETCH_HOP_NONE &&
                          head != NULL && !head->has_location;
    if (frame != NULL && (frame->verdict != WAY_FRAME_ALLOWED ||
                          (ended == OS64_FETCH_REDIRECT_STOPPED && !final_redirect) ||
                          ended == OS64_FETCH_TOO_MANY_HOPS)) {
        if (why)
            *why = ended;
        bool said = frame->verdict != WAY_FRAME_ALLOWED ||
                    (ended == OS64_FETCH_REDIRECT_STOPPED && stop->kind == OS64_FETCH_HOP_DOWNGRADE);
        if (!said)
            leg_say(s, " %s", os64_fetch_reason(f));
        os64_fetch_close(f);
        return false;
    }
    // A reply that is no page is a file, and so is one of any type its
    // server sent as an attachment, whatever its status but a 204's or
    // 205's, which are no reply to show or to save. A POST's attachment is
    // judged by its type alone: a file is saved by asking for it again,
    // which a POST's cannot be, so one that can be shown is shown rather
    // than lost (DEBTS.md, a POST's file).
    way_body_t body = WAY_BODY_HTML;
    bool posted = head != NULL && head->method == OS64_FETCH_METHOD_POST;
    bool sent = head != NULL && s->offer.attachment && !posted;
    bool file = head != NULL && head->status != 204 && head->status != 205 &&
                (sent || !way_body_of_type(head->content_type, s->pictures, s->sounds, posted, &body));
    // THE FRAMING IS JUDGED BEFORE A BYTE OF BODY IS READ: a server that
    // refuses to be framed has said so in its head (way_frame_framing). A
    // file is never shown in the frame, so no framing line refuses it, as
    // in Chrome 159.
    if (frame != NULL && head != NULL && !file) {
        way_origin_t from;
        way_origin_of(head->url_text, 0, &from);
        way_response_t resp = {head->status, frame->lines, frame->lines_len,
                               frame->omitted_len != 0 ? frame->omitted : NULL, frame->omitted_len};
        frame->verdict = way_frame_framing(&resp, &from, frame->chain, frame->n);
        if (frame->verdict != WAY_FRAME_ALLOWED) {
            os64_strcopy(frame->at, sizeof(frame->at), head->url_text);
            leg_say(s, " %s may not be shown in a frame here (%s)", from.opaque ? head->url_text : from.host,
                    way_frame_verdict_name(frame->verdict));
            os64_fetch_close(f);
            return false;
        }
    }
    if (!head) {
        if (why)
            *why = os64_fetch_status(f);
        leg_say(s, " %s", os64_fetch_reason(f));
        os64_fetch_close(f);
        return false;
    }
    // A 204 OR 205 IS NO DOCUMENT AT ALL: HTML's navigation makes none for
    // either, so the one shown stays. Judged at the final head, after the
    // framing a frame is refused by, which HTML judges first; a body a
    // server sent after it anyway is never read.
    if (head->status == 204 || head->status == 205) {
        s->no_content = head->status;
        leg_say(s, " %d %s - the answer has no content to show", head->status,
                head->reason[0] != '\0' ? head->reason : head->status == 204 ? "No Content" : "Reset Content");
        os64_fetch_close(f);
        return false;
    }

    // A 404 IS A PAGE AND IS SHOWN AS ONE. The status goes in the note, not
    // in a refusal: servers say a great deal in the body of a reply a
    // downloader would throw away.
    const char *type = head->content_type;
    if (file) {
        // Not to be shown. Say what it is and how to keep it — unless the
        // reply was to a POST, which a new GET of the address cannot fetch
        // again. The FINAL method decides: a redirect may have turned it.
        // A GET's is offered too (way_leg_t.offer), for a face that saves
        // it itself; the sentence is for one that does not.
        // An attachment may be of a type that is a page, or of none, so it is
        // called what its server called it.
        s->offer.file = true;
        os64_strcopy(s->offer.type, sizeof(s->offer.type), type);
        if (head->has_length && head->encoding[0] == '\0' && head->length <= INT64_MAX)
            s->offer.length = (int64_t)head->length;
        if (type[0] == '\0')
            type = "a file";
        const char *what = sent ? "sent as an attachment" : "not a page";
        if (posted) {
            leg_say(s, " that is %s - %s cannot display or save this POST response",
                    type, s->session->name);
        } else {
            os64_strcopy(s->offer.url, sizeof(s->offer.url), head->url_text);
            if (way_shell_quotable(head->url_text))
                leg_say(s, " that is %s, %s - save it with:  os64get '%s'",
                        type, what, head->url_text);
            else
                leg_say(s, " that is %s, %s - and its address holds a quote,"
                           " so save it by hand", type, what);
        }
        os64_fetch_close(f);
        return false;
    }
    out->fetch = f;
    head_copy(&out->head, head, body);
    out->head.crossed = s->left_at != 0 && s->left_at <= head->hops;
    out->head.redirects = out->head.crossed ? 0 : head->hops;
    // A load stopped at a hop shows that redirect's head, whose lines
    // hop_ask set aside; every other load's final head is the last heard.
    bool stopped = ended == OS64_FETCH_REDIRECT_STOPPED || ended == OS64_FETCH_TOO_MANY_HOPS;
    out->head.opener_policy = way_coop_of_heard(stopped ? &s->coop_hop : &s->coop, head->url_text);
    out->head.sandbox = stopped ? s->sandbox_hop : s->sandbox;
    out->head.permissions = stopped ? s->permissions_hop : s->permissions;
    way_csp_list_t **csp = stopped ? &s->csp_hop : &s->csp;
    out->head.csp = *csp;
    *csp = NULL;
    // No hop follows a stopped load's last head either, so the word heard is
    // the shown head's whichever it was.
    out->head.referrer_policy = s->referer.heard;
    way_origin_t from;
    way_origin_of(head->url_text, 0, &from);
    if (!way_referer_told(&s->referer, &from, out->head.referrer, sizeof(out->head.referrer)))
        out->head.referrer[0] = '\0';
    const os64_fetch_detail_t *detail = os64_fetch_detail(f);
    out->head.tls_version = detail->tls_version;
    out->head.tls_fallback = detail->tls_fallback;
    out->head.tls_resumed = detail->tls_resumed;
    out->head.http2 = head->http2;
    out->head.h2_stream = head->http2 ? detail->h2_stream : 0;
    os64_strcopy(out->asked, sizeof(out->asked), url);
    return true;
}

bool way_open(way_leg_t *s, const char *url, const os64_page_request_t *request,
              way_opening_t *out, os64_fetch_status_t *why)
{
    s->csp = s->csp_hop = NULL;
    bool opened = open_page(s, url, request, out, why);
    way_csp_release(s->csp);
    way_csp_release(s->csp_hop);
    s->csp = s->csp_hop = NULL;
    return opened;
}

// ── Reading a body ──────────────────────────────────────────────────────

int64_t way_read(way_leg_t *s, way_opening_t *o, void *buf, size_t cap)
{
    int64_t n = os64_fetch_read(o->fetch, buf, cap);
    if (n <= 0)
        return n;
    // A fetch takes as long as the network takes, and a person deserves
    // to see how far it has got. The count is the fetch's own, so a body
    // read in pieces of any size says the same things at the same places.
    const os64_fetch_progress_t *progress = os64_fetch_progress(o->fetch);
    if (progress->produced >= o->shown + 64u * 1024u) {
        o->shown = progress->produced;
        leg_say(s, " reading %lu KB of %s", (unsigned long)(o->shown / 1024), o->asked);
        show(s);
    }
    return n;
}

// Read the body into the tree. Feeding stops at the parser's first refusal —
// which still leaves a document, because a page that was too large or too
// deep is a page you can read the beginning of.
static os64_html_document_t *parse_body(way_leg_t *s, way_opening_t *o)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = o->head.charset[0] ? o->head.charset : NULL;
    opt.scripting = s->scripting;
    os64_html_parser_t *p = os64_html_parser_new(&opt);
    if (!p)
        return NULL;
    char buf[8192];
    for (;;) {
        int64_t n = way_read(s, o, buf, sizeof(buf));
        if (n <= 0)
            break;
        int64_t parsed = os64_html_parser_feed(p, buf, (size_t)n);
        while (parsed == OS64_HTML_SCRIPT)
            parsed = os64_html_parser_resume(p);
        if (parsed != OS64_HTML_OK)
            break;
    }
    return os64_html_parser_finish(p);
}

// Read the body as bytes. The cap is the parser's, because a page is a page
// whichever way it is written.
static char *read_body(way_leg_t *s, way_opening_t *o, size_t cap, size_t *len, bool *whole)
{
    size_t at = 0, size = 16u * 1024u;
    *len = 0;
    *whole = true;
    char *text = os64_malloc(size);
    if (!text)
        return NULL;
    for (;;) {
        if (at == size) {
            if (size >= cap) {
                // ASK FOR THE BYTE THAT WOULD CROSS THE CAP. libfetch refuses
                // a body at `max_body` on the read that would pass it, not
                // before, so stopping at a full buffer leaves the fetch
                // reporting OK and this page claiming to be whole when it is
                // the first 8 MB of something longer.
                char probe;
                (void)way_read(s, o, &probe, 1);
                break;
            }
            size_t want = size * 2 > cap ? cap : size * 2;
            char *grown = os64_realloc(text, want);
            if (!grown) {
                // OUR failure, not the server's: libfetch will report OK
                // because no read of ours ever failed, so the truncation has
                // to be carried out of here by hand.
                *whole = false;
                break;
            }
            text = grown;
            size = want;
        }
        int64_t n = way_read(s, o, text + at, size - at);
        if (n <= 0)
            break;
        at += (size_t)n;
    }
    *len = at;
    return text;
}

// ── A page's script ─────────────────────────────────────────────────────

// The page's address as the jar keeps cookies for it: an http or https
// page only (any other has none). Encrypted only when it is https AND it
// arrived so (`arrived`): the scheme alone would hand Secure cookies to a
// script a plain proxy could have written.
static bool script_page(const char *page_url, bool arrived, os64_url_t *url, bool *encrypted)
{
    if (page_url == NULL || os64_url_parse(page_url, url) != OS64_URL_OK)
        return false;
    bool https = os64_streq(url->scheme, "https");
    *encrypted = https && arrived;
    return https || os64_streq(url->scheme, "http");
}

size_t way_script_cookies(way_jar_t *jar, const char *page_url, bool arrived, char *out,
                          size_t cap, bool *whole)
{
    os64_url_t url;
    bool encrypted;
    *whole = true;
    if (cap > 0)
        out[0] = '\0';
    if (!script_page(page_url, arrived, &url, &encrypted))
        return 0;
    int32_t left = 0;
    size_t n = way_jar_script_cookies(jar, &url, encrypted, now_utc(), out, cap, &left);
    *whole = left == 0;
    return n;
}

void way_script_cookie(way_jar_t *jar, const char *page_url, bool arrived, const char *text,
                       size_t len)
{
    os64_url_t url;
    bool encrypted;
    if (script_page(page_url, arrived, &url, &encrypted))
        way_jar_script_hear(jar, &url, encrypted, text, len, now_utc());
}

// ── Loading ─────────────────────────────────────────────────────────────

bool way_load(way_leg_t *s, const char *url, const os64_page_request_t *request,
              way_page_t *out, os64_fetch_status_t *why)
{
    // The whole-page load reads every body it opens, and a picture's or a
    // sound's is the face's to fetch itself (WAY_BODY_IMAGE, _MEDIA): this
    // path has nowhere to hand one over, so neither is a page here,
    // whatever the leg shows or plays.
    way_opening_t o;
    const char *pictures = s->pictures, *sounds = s->sounds;
    s->pictures = NULL;
    s->sounds = NULL;
    bool opened = way_open(s, url, request, &o, why);
    s->pictures = pictures;
    s->sounds = sounds;
    if (!opened)
        return false;
    // This path's page runs no script, so nothing asks its policies.
    way_csp_release(o.head.csp);
    o.head.csp = NULL;
    bool short_of_memory = false;        // a truncation of OURS, not the wire's
    os64_html_options_t limits = os64_html_options_default();

    if (o.head.body == WAY_BODY_HTML) {
        out->doc = parse_body(s, &o);
        if (!out->doc) {
            leg_say(s, " out of memory reading %s", url);
            os64_fetch_close(o.fetch);
            return false;
        }
        // WHAT THE PAGE MEANS, from the tree and the address it came from —
        // `<base href>` included, which libpage reads. A page it cannot build
        // a model of is still a page worth reading, so this is not a failure
        // to return: what it costs is the links and boxes, and the face says
        // so.
        out->model = os64_page_build(out->doc, o.head.url, NULL, NULL);
    } else {
        bool whole = true;
        out->text = read_body(s, &o, limits.max_bytes, &out->textlen, &whole);
        if (!whole)
            short_of_memory = true;
        if (!out->text) {
            leg_say(s, " out of memory reading %s", url);
            os64_fetch_close(o.fetch);
            return false;
        }
        out->text_utf8 = way_text_utf8(&o.head, out->text, out->textlen);
    }

    // Only now is there a page: a false return leaves `out` empty.
    os64_fetch_status_t st = os64_fetch_status(o.fetch);
    if (why)
        *why = st;
    way_note(out, &o.head, short_of_memory, st, os64_fetch_reason(o.fetch));
    os64_fetch_close(o.fetch);
    return true;
}
