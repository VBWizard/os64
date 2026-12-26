// frame_policy.c — may a frame load, and may it be framed (way/frame_policy.h).
//
// The specifications' sections are cited where their rule is applied. Every
// header value is read in place, as spans of the response's block: reading
// one allocates nothing and reads nothing past a span's length.

#include "way/frame_policy.h"
#include "os64/str.h"

// ── Text ────────────────────────────────────────────────────────────────

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

// Infra's ASCII whitespace, which CSP splits and strips by (CSP § 2.1).
static bool ascii_whitespace(char c)
{
    return c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' ';
}

// A span equal to `word` without regard to ASCII case. `word` is lowercase.
static bool span_is(const char *s, size_t len, const char *word)
{
    size_t n = os64_strlen(word);
    if (len != n)
        return false;
    for (size_t i = 0; i < n; i++)
        if (lower(s[i]) != word[i])
            return false;
    return true;
}

// A span's ASCII whitespace taken off both ends.
static void trim(const char **s, size_t *len)
{
    while (*len > 0 && ascii_whitespace(**s)) {
        (*s)++;
        (*len)--;
    }
    while (*len > 0 && ascii_whitespace((*s)[*len - 1]))
        (*len)--;
}

// The next span of `s` (`len` bytes) between `sep` bytes, from `*at`, and
// `*at` moved past it and its separator: "strictly split" (Infra), so empty
// pieces are pieces. False once the last piece has been given.
static bool next_piece(const char *s, size_t len, char sep, size_t *at, bool *done,
                       const char **piece, size_t *plen)
{
    if (*done)
        return false;
    size_t start = *at, i = start;
    while (i < len && s[i] != sep)
        i++;
    *piece = s + start;
    *plen = i - start;
    if (i >= len)
        *done = true;
    else
        *at = i + 1;
    return true;
}

// The next run of non-whitespace in `s` from `*at`: "split on ASCII
// whitespace" (Infra), which gives no empty tokens.
static bool next_token(const char *s, size_t len, size_t *at, const char **tok, size_t *tlen)
{
    size_t i = *at;
    while (i < len && ascii_whitespace(s[i]))
        i++;
    if (i >= len) {
        *at = len;
        return false;
    }
    size_t start = i;
    while (i < len && !ascii_whitespace(s[i]))
        i++;
    *tok = s + start;
    *tlen = i - start;
    *at = i;
    return true;
}

// ── The answer ──────────────────────────────────────────────────────────

const char *way_frame_verdict_name(way_frame_verdict_t verdict)
{
    switch (verdict) {
    case WAY_FRAME_ALLOWED:         return "allowed";
    case WAY_FRAME_TOO_DEEP:        return "too-deep";
    case WAY_FRAME_TOO_MANY:        return "too-many";
    case WAY_FRAME_MIXED:           return "mixed-content";
    case WAY_FRAME_XFO_DENY:        return "x-frame-options-deny";
    case WAY_FRAME_XFO_SAMEORIGIN:  return "x-frame-options-sameorigin";
    case WAY_FRAME_XFO_CONFLICT:    return "x-frame-options-conflict";
    case WAY_FRAME_ANCESTORS:       return "frame-ancestors";
    case WAY_FRAME_UNREADABLE:      return "policy-unreadable";
    case WAY_FRAME_BLANK:           return "about-blank";
    case WAY_FRAME_SRCDOC:          return "about-srcdoc";
    case WAY_FRAME_JAVASCRIPT:      return "javascript-address";
    case WAY_FRAME_LOCAL:           return "local-file";
    case WAY_FRAME_LOCAL_REFUSED:   return "local-file-under-web-page";
    case WAY_FRAME_RECURSION:       return "recursion";
    case WAY_FRAME_UNSUPPORTED:     return "unsupported-scheme";
    case WAY_FRAME_DATA:            return "data-address";
    case WAY_FRAME_BLOB:            return "blob-address";
    }
    return "unknown";
}

// ── The bounds (IFRAME.md § The Page tree, Load) ────────────────────────

way_frame_verdict_t way_frame_bounds(size_t depth, size_t frames)
{
    if (depth > WAY_FRAME_DEPTH_MAX)
        return WAY_FRAME_TOO_DEEP;
    if (frames >= WAY_FRAME_TREE_MAX)
        return WAY_FRAME_TOO_MANY;
    return WAY_FRAME_ALLOWED;
}

// ── The address (HTML § 4.8.5's shared attribute processing steps) ──────

// The length of `url` without its fragment: a '#' in a serialized URL is
// only ever the fragment's delimiter (the path and query percent-encode
// one).
static size_t before_fragment(const char *url)
{
    size_t n = 0;
    while (url[n] != '\0' && url[n] != '#')
        n++;
    return n;
}

// URL's "equals" with exclude fragments, on two serializations.
static bool same_but_fragment(const char *a, const char *b)
{
    size_t na = before_fragment(a), nb = before_fragment(b);
    if (na != nb)
        return false;
    for (size_t i = 0; i < na; i++)
        if (a[i] != b[i])
            return false;
    return true;
}

// The port `u` reaches: the one it names, else its scheme's.
static uint16_t effective_port(const os64_url_t *u)
{
    return u->port != 0 ? u->port : way_scheme_default_port(u->scheme);
}

// Whether `b` is the address `a` (parsed into `pa` when `a_parsed`), the
// fragment apart. Two addresses the parser takes are compared as parsed:
// scheme, host (folded), the port each reaches, and the path with its
// query, byte for byte, since the frame's address and its ancestors' come
// from different serializers, which may spell a default port or a host's
// case differently. Any other pair is compared as spelled. `pb` is scratch.
static bool same_address(const char *a, const os64_url_t *pa, bool a_parsed, const char *b, os64_url_t *pb)
{
    if (!a_parsed || os64_url_parse(b, pb) != OS64_URL_OK)
        return same_but_fragment(a, b);
    return os64_streq(pa->scheme, pb->scheme) && os64_streq(pa->host, pb->host) &&
           effective_port(pa) == effective_port(pb) && os64_streq(pa->path, pb->path);
}

// Whether `url`, an address of a document of the chain, is positively a
// local file's.
static bool local_address(const char *url)
{
    char scheme[OS64_URL_SCHEME_MAX];
    return url != NULL && os64_url_scheme_of(url, scheme, sizeof(scheme)) && os64_streq(scheme, "file");
}

// Whether `rest`, what follows "about:", is the path `path` exactly,
// whatever query or fragment follows: HTML's "matches about:blank" and
// "matches about:srcdoc".
static bool about_path(const char *rest, const char *path)
{
    size_t i = 0;
    for (; path[i] != '\0'; i++)
        if (rest[i] != path[i])
            return false;
    return rest[i] == '\0' || rest[i] == '?' || rest[i] == '#';
}

static bool web_scheme(const char *scheme)
{
    return os64_streq(scheme, "http") || os64_streq(scheme, "https");
}

way_frame_verdict_t way_frame_address(const char *url, const char *const *urls,
                                      const way_origin_t *ancestors, size_t n)
{
    if (url == NULL || url[0] == '\0')
        return WAY_FRAME_BLANK;
    char scheme[OS64_URL_SCHEME_MAX];
    if (!os64_url_scheme_of(url, scheme, sizeof(scheme)))
        return WAY_FRAME_UNSUPPORTED;
    // os64_url_scheme_of lowercases what it hands back; the colon follows
    // the scheme's own bytes in `url`, whatever their case.
    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "blank"))
        return WAY_FRAME_BLANK;
    // Before the recursion test: a frame in a srcdoc document has
    // about:srcdoc in its chain, and an about:srcdoc frame fetches nothing.
    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "srcdoc"))
        return WAY_FRAME_SRCDOC;
    // The frame's address, parsed once; each ancestor's in turn into one
    // scratch record.
    os64_url_t mine, theirs;
    bool parsed = os64_url_parse(url, &mine) == OS64_URL_OK;
    for (size_t i = 0; i < n; i++)
        if (urls != NULL && urls[i] != NULL && same_address(url, &mine, parsed, urls[i], &theirs))
            return WAY_FRAME_RECURSION;
    if (os64_streq(scheme, "javascript"))
        return WAY_FRAME_JAVASCRIPT;
    if (os64_streq(scheme, "data"))
        return WAY_FRAME_DATA;
    if (os64_streq(scheme, "blob"))
        return WAY_FRAME_BLOB;
    // A file is LOCAL only under documents that are each positively local,
    // their address present and a file's, and whose origin is no web
    // page's; anything the caller did not say counts against it.
    if (os64_streq(scheme, "file")) {
        for (size_t i = 0; i < n; i++) {
            bool web_origin = !ancestors[i].opaque && web_scheme(ancestors[i].scheme);
            if (urls == NULL || !local_address(urls[i]) || web_origin)
                return WAY_FRAME_LOCAL_REFUSED;
        }
        return WAY_FRAME_LOCAL;
    }
    if (web_scheme(scheme))
        return WAY_FRAME_ALLOWED;
    return WAY_FRAME_UNSUPPORTED;
}

// ── Mixed content (Mixed Content § 4.3, § 4.4) ──────────────────────────

way_frame_verdict_t way_frame_mixed(const char *url, const way_origin_t *ancestors, size_t n, bool prohibited)
{
    prohibited = prohibited && n > 0;       // no chain is no frame
    for (size_t i = 0; i < n && !prohibited; i++)
        prohibited = way_origin_prohibits_mixed(&ancestors[i]);
    if (!prohibited || way_url_trustworthy(url))
        return WAY_FRAME_ALLOWED;
    return WAY_FRAME_MIXED;
}

// ── Source lists (CSP § 6.7.2.7 to § 6.7.2.12) ──────────────────────────
//
// Each document of the chain is matched as "the URL parser on the ASCII
// serialization of document's origin" (§ 6.4.2.1): for a tuple, a URL with
// the origin's scheme and host, the path "/", and a port that is null when
// it is the scheme's default. An opaque origin serializes as "null", which
// is no URL, so it matches nothing: source_list_matches says so before it
// reads the list.

// § 6.7.2.9 scheme-part matching: `a` from a policy, any case; `b` an
// origin's, lowercase.
static bool scheme_part_match(const char *a, size_t alen, const char *b)
{
    char folded[OS64_URL_SCHEME_MAX];
    if (alen >= sizeof(folded))
        return false;
    for (size_t i = 0; i < alen; i++)
        folded[i] = lower(a[i]);
    folded[alen] = '\0';
    if (os64_streq(folded, b))
        return true;
    if (os64_streq(folded, "http"))
        return os64_streq(b, "https");
    if (os64_streq(folded, "ws"))
        return os64_streq(b, "wss") || os64_streq(b, "http") || os64_streq(b, "https");
    if (os64_streq(folded, "wss"))
        return os64_streq(b, "https");
    return false;
}

// RFC 3986's scheme, which CSP's scheme-part is: a letter, then letters,
// digits, "+", "-" and ".".
static bool is_scheme(const char *s, size_t len)
{
    if (len == 0 || !is_alpha(s[0]))
        return false;
    for (size_t i = 1; i < len; i++)
        if (!is_alpha(s[i]) && !is_digit(s[i]) && s[i] != '+' && s[i] != '-' && s[i] != '.')
            return false;
    return true;
}

static bool is_host_char(char c)
{
    return is_alpha(c) || is_digit(c) || c == '-';
}

// § 2.3.1's host-part: "*" / [ "*." ] 1*host-char *( "." 1*host-char ) [ "." ].
static bool is_host_part(const char *s, size_t len)
{
    if (len == 1 && s[0] == '*')
        return true;
    if (len >= 2 && s[0] == '*' && s[1] == '.') {
        s += 2;
        len -= 2;
    }
    if (len > 0 && s[len - 1] == '.')
        len--;
    if (len == 0)
        return false;
    size_t label = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '.') {
            if (label == 0)
                return false;
            label = 0;
        } else if (is_host_char(s[i])) {
            label++;
        } else {
            return false;
        }
    }
    return label > 0;
}

// The URL's port as a URL keeps it: 0 for null, the scheme's default.
static uint32_t url_port(const way_origin_t *o)
{
    return o->port == way_scheme_default_port(o->scheme) ? 0 : o->port;
}

// § 6.7.2.10 host-part matching of `pattern` against `url`'s host, and the
// IP-address rule the header names.
static bool host_part_match(const char *pattern, size_t plen, const way_origin_t *url)
{
    if (way_host_is_ip(url->host))
        return (plen == 1 && pattern[0] == '*') || (pattern[0] != '*' && span_is(pattern, plen, url->host));
    if (plen == 1 && pattern[0] == '*')
        return true;
    if (plen >= 2 && pattern[0] == '*' && pattern[1] == '.') {
        // "remaining" is the pattern without its "*", so it keeps its dot.
        size_t rlen = plen - 1, hlen = os64_strlen(url->host);
        return hlen >= rlen && span_is(pattern + 1, rlen, url->host + hlen - rlen);
    }
    return span_is(pattern, plen, url->host);
}

// § 6.7.2.11 port-part matching: `port` NULL for none.
static bool port_part_match(const char *port, size_t len, const way_origin_t *url)
{
    if (port == NULL)
        return url_port(url) == 0;
    if (len == 1 && port[0] == '*')
        return true;
    uint32_t value = 0;
    for (size_t i = 0; i < len; i++) {
        value = value * 10 + (uint32_t)(port[i] - '0');
        if (value > 65535)
            return false;                       // equal to no port
    }
    return value == url->port;
}

// § 6.7.2.8 for a host-source expression, `tok`. False when it is not one.
static bool host_source_matches(const char *tok, size_t len, const way_origin_t *self,
                                const way_origin_t *url)
{
    size_t at = 0;
    const char *scheme = NULL;
    size_t slen = 0;
    while (at < len && (is_alpha(tok[at]) || is_digit(tok[at]) || tok[at] == '+' ||
                        tok[at] == '-' || tok[at] == '.'))
        at++;
    if (at + 3 <= len && tok[at] == ':' && tok[at + 1] == '/' && tok[at + 2] == '/') {
        if (!is_scheme(tok, at))
            return false;
        scheme = tok;
        slen = at;
        at += 3;
    } else {
        at = 0;
    }
    size_t host = at;
    while (at < len && tok[at] != ':' && tok[at] != '/')
        at++;
    size_t hlen = at - host;
    if (!is_host_part(tok + host, hlen))
        return false;
    const char *port = NULL;
    size_t plen = 0;
    if (at < len && tok[at] == ':') {
        port = tok + ++at;
        while (at < len && tok[at] != '/')
            at++;
        plen = (size_t)(tok + at - port);
        bool digits = plen > 0;
        for (size_t i = 0; i < plen; i++)
            digits = digits && is_digit(port[i]);
        if (!digits && !(plen == 1 && port[0] == '*'))
            return false;
    }
    // A path matches the "/" of a URL made from an origin only when it is
    // empty or "/" (§ 6.7.2.12 with redirect count 0).
    if (at < len && !(len - at == 1 && tok[at] == '/'))
        return false;

    if (scheme != NULL && !scheme_part_match(scheme, slen, url->scheme))
        return false;
    if (scheme == NULL &&
        (self->opaque || !scheme_part_match(self->scheme, os64_strlen(self->scheme), url->scheme)))
        return false;
    return host_part_match(tok + host, hlen, url) && port_part_match(port, plen, url);
}

// § 6.7.2.8 "'self'": the same origin, or the same host on the same or both
// default ports with a secure or same-kind scheme.
static bool self_matches(const way_origin_t *self, const way_origin_t *url)
{
    if (way_origin_same(self, url))
        return true;
    if (self->opaque || !os64_streq(self->host, url->host) || url_port(self) != url_port(url))
        return false;
    return os64_streq(url->scheme, "https") || os64_streq(url->scheme, "wss") ||
           (os64_streq(self->scheme, "http") &&
            (os64_streq(url->scheme, "http") || os64_streq(url->scheme, "ws")));
}

// § 6.7.2.8 for one expression against a tuple origin's URL.
static bool expression_matches(const char *tok, size_t len, const way_origin_t *self,
                               const way_origin_t *url)
{
    if (len == 1 && tok[0] == '*')
        return os64_streq(url->scheme, "http") || os64_streq(url->scheme, "https") ||
               (!self->opaque && os64_streq(self->scheme, url->scheme));
    if (span_is(tok, len, "'self'"))
        return self_matches(self, url);
    if (len >= 2 && tok[len - 1] == ':' && is_scheme(tok, len - 1))
        return scheme_part_match(tok, len - 1, url->scheme);
    return host_source_matches(tok, len, self, url);
}

// § 6.7.2.7: whether `url` matches the source list `value`, some expression
// of it matching. § 6.7.2.7's rule for an empty list and for 'none' alone
// needs no code of its own: 'none' matches nothing as an expression, so
// either list matches nothing, and 'none' beside others has no effect.
static bool source_list_matches(const char *value, size_t len, const way_origin_t *self,
                                const way_origin_t *url)
{
    if (url->opaque)
        return false;
    const char *tok;
    size_t tlen, at = 0;
    while (next_token(value, len, &at, &tok, &tlen))
        if (expression_matches(tok, tlen, self, url))
            return true;
    return false;
}

// ── Policies (CSP § 2.2.1, § 2.2.2, § 6.4.2.1) ──────────────────────────

// § 2.2.1 over one serialized policy: the value of its first
// frame-ancestors directive. False when it holds none.
static bool policy_frame_ancestors(const char *policy, size_t len, const char **value, size_t *vlen)
{
    size_t at = 0;
    bool done = false;
    const char *token;
    size_t tlen;
    while (next_piece(policy, len, ';', &at, &done, &token, &tlen)) {
        trim(&token, &tlen);
        if (tlen == 0)
            continue;
        bool ascii = true;
        for (size_t i = 0; i < tlen; i++)
            ascii = ascii && (unsigned char)token[i] < 0x80;
        if (!ascii)
            continue;                               // skipped before the duplicate test
        size_t name = 0;
        while (name < tlen && !ascii_whitespace(token[name]))
            name++;
        if (!span_is(token, name, "frame-ancestors"))
            continue;
        // The first one is the directive; § 2.2.1 ignores a later one of
        // the same name.
        *value = token + name;
        *vlen = tlen - name;
        return true;
    }
    return false;
}

// § 6.4.2.1 for one policy's source list: every document of the chain.
static bool ancestors_match(const char *value, size_t len, const way_origin_t *frame,
                            const way_origin_t *ancestors, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!source_list_matches(value, len, frame, &ancestors[i]))
            return false;
    return true;
}

// ── X-Frame-Options (HTML § 7.7; Fetch § 2.2.2) ─────────────────────────
//
// Fetch's "get" joins every X-Frame-Options line's value with ", ", in
// order, and "get, decode, and split" then splits that one string: a quote
// opened on one line runs into the next. The join is read in place: a
// cursor over the lines that hands the ", " between two of them as if it
// were there.

typedef struct {
    const char *block;
    size_t len, at;             // way_header_next's cursor, past the line in hand
    const char *v;              // the line in hand's value
    size_t vlen, i;
    uint8_t sep;                // bytes of ", " still to hand before v[0]
} joined_t;

static bool is_xfo(const way_header_t *h)
{
    return span_is(h->name, h->name_len, "x-frame-options");
}

// The next X-Frame-Options line into the cursor.
static bool joined_load(joined_t *j)
{
    way_header_t h;
    while (way_header_next(j->block, j->len, &j->at, &h))
        if (is_xfo(&h)) {
            j->v = h.value;
            j->vlen = h.value_len;
            j->i = 0;
            return true;
        }
    return false;
}

// The byte in hand, or -1 at the end of the joined value.
static int32_t joined_peek(joined_t *j)
{
    for (;;) {
        if (j->sep == 2)
            return ',';
        if (j->sep == 1)
            return ' ';
        if (j->i < j->vlen)
            return (unsigned char)j->v[j->i];
        if (!joined_load(j))
            return -1;
        j->sep = 2;
    }
}

static void joined_advance(joined_t *j)
{
    if (j->sep != 0)
        j->sep--;
    else
        j->i++;
}

// What one value is: its HTTP tab or space taken off both ends, then
// compared without ASCII case, which is HTML's lowercasing. Only the three
// keywords matter, and none holds a space, a quote or a comma, so a value
// is read into a short buffer and anything longer, or with a space inside,
// is another value.
enum { XFO_DENY = 1, XFO_SAMEORIGIN = 2, XFO_ALLOWALL = 4, XFO_OTHER = 8 };

typedef struct {
    char text[16];
    size_t len;
    uint32_t pending;           // HTTP tab or space after the text so far
    bool other;
} value_t;

static void value_add(value_t *v, int32_t c)
{
    if (c == ' ' || c == '\t') {
        if (v->len > 0)
            v->pending++;
        return;
    }
    if (v->pending != 0 || v->len + 1 >= sizeof(v->text))
        v->other = true;
    else
        v->text[v->len++] = (char)c;
}

static uint32_t value_kind(const value_t *v)
{
    if (v->other)
        return XFO_OTHER;
    if (span_is(v->text, v->len, "deny"))
        return XFO_DENY;
    if (span_is(v->text, v->len, "sameorigin"))
        return XFO_SAMEORIGIN;
    if (span_is(v->text, v->len, "allowall"))
        return XFO_ALLOWALL;
    return XFO_OTHER;
}

// Fetch's "get, decode, and split" over the joined lines, as the kinds of
// value present: the set HTML builds, by what each member means. 0 when
// the response has no X-Frame-Options line.
static uint32_t xfo_kinds(const way_response_t *resp)
{
    joined_t j = {.block = resp->headers, .len = resp->headers_len};
    if (!joined_load(&j))
        return 0;
    uint32_t kinds = 0;
    value_t v = {{0}, 0, 0, false};
    for (;;) {
        int32_t c = joined_peek(&j);
        while (c >= 0 && c != '"' && c != ',') {
            value_add(&v, c);
            joined_advance(&j);
            c = joined_peek(&j);
        }
        if (c == '"') {
            // "collecting an HTTP quoted string" with the quotes kept: to
            // the closing quote, a backslash taking the byte after it.
            value_add(&v, c);
            joined_advance(&j);
            for (;;) {
                c = joined_peek(&j);
                if (c < 0)
                    break;
                value_add(&v, c);
                joined_advance(&j);
                if (c == '"')
                    break;
                if (c == '\\') {
                    c = joined_peek(&j);
                    if (c < 0)
                        break;
                    value_add(&v, c);
                    joined_advance(&j);
                }
            }
            if (joined_peek(&j) >= 0)
                continue;
        }
        kinds |= value_kind(&v);
        v = (value_t){{0}, 0, 0, false};
        if (joined_peek(&j) < 0)
            return kinds;
        joined_advance(&j);                     // the comma
    }
}

// HTML's steps 3 to 7 over the lines that were read. No line at all is no
// kind, and allowed. Every invalid value is the one kind XFO_OTHER, so
// several kinds always hold a keyword, which is HTML's conflict; several
// invalid values are one kind, allowed as a lone one is, which is HTML's
// answer for both.
static way_frame_verdict_t xfo_verdict(const way_response_t *resp, const way_origin_t *frame,
                                       const way_origin_t *ancestors, size_t n)
{
    uint32_t kinds = xfo_kinds(resp);
    if ((kinds & (kinds - 1)) != 0)
        return WAY_FRAME_XFO_CONFLICT;
    if (kinds == XFO_DENY)
        return WAY_FRAME_XFO_DENY;
    if (kinds == XFO_SAMEORIGIN) {
        for (size_t i = 0; i < n; i++)
            if (!way_origin_same(&ancestors[i], frame))
                return WAY_FRAME_XFO_SAMEORIGIN;
        return WAY_FRAME_ALLOWED;
    }
    return WAY_FRAME_ALLOWED;                   // a lone invalid value, ALLOWALL and ALLOW-FROM among them
}

// ── May it be framed ────────────────────────────────────────────────────

// Whether `resp->omitted` (one "name\r\n" line each) names `word`.
static bool omitted_names(const way_response_t *resp, const char *word)
{
    const char *s = resp->omitted;
    size_t len = s != NULL ? resp->omitted_len : 0, at = 0;
    while (at < len) {
        size_t start = at;
        while (at < len && s[at] != '\r' && s[at] != '\n')
            at++;
        if (span_is(s + start, at - start, word))
            return true;
        while (at < len && (s[at] == '\r' || s[at] == '\n'))
            at++;
    }
    return false;
}

way_frame_verdict_t way_frame_framing(const way_response_t *resp, const way_origin_t *frame,
                                      const way_origin_t *ancestors, size_t n)
{
    if (n == 0)
        return WAY_FRAME_ALLOWED;

    // Every enforced policy, each line split at its commas (CSP § 3.1's
    // 1#serialized-policy; each policy parsed alone, as the header says).
    bool has_frame_ancestors = false;
    size_t line_at = 0;
    way_header_t h;
    while (way_header_next(resp->headers, resp->headers_len, &line_at, &h)) {
        if (!span_is(h.name, h.name_len, "content-security-policy"))
            continue;
        size_t at = 0;
        bool done = false;
        const char *policy;
        size_t plen;
        while (next_piece(h.value, h.value_len, ',', &at, &done, &policy, &plen)) {
            const char *value;
            size_t vlen;
            if (!policy_frame_ancestors(policy, plen, &value, &vlen))
                continue;
            has_frame_ancestors = true;
            if (!ancestors_match(value, vlen, frame, ancestors, n))
                return WAY_FRAME_ANCESTORS;     // known whatever an unread line says
        }
    }
    // An unread Content-Security-Policy line may hold frame-ancestors, which
    // would also leave X-Frame-Options unread, so no verdict can be named
    // past it. A block the walk stopped in before its end holds lines
    // nobody read, which is that case exactly.
    if (line_at < resp->headers_len || omitted_names(resp, "content-security-policy"))
        return WAY_FRAME_UNREADABLE;
    if (has_frame_ancestors)
        return WAY_FRAME_ALLOWED;               // HTML's step 2: X-Frame-Options is not read

    // An unread X-Frame-Options line: the lines that were read are judged
    // as if it were absent, and a refusal there stands, since another
    // value beside DENY, a failing SAMEORIGIN or a conflict refuses too.
    // (An unread line that opens a quote could swallow the values after
    // it; only a malformed header does that, and it is still refused.)
    way_frame_verdict_t xfo = xfo_verdict(resp, frame, ancestors, n);
    if (xfo == WAY_FRAME_ALLOWED && omitted_names(resp, "x-frame-options"))
        return WAY_FRAME_UNREADABLE;
    return xfo;
}
