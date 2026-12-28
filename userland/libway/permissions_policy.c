// permissions_policy.c — the permissions policy (way/permissions_policy.h).

#include "way/permissions_policy.h"
#include "os64/str.h"

#include "structured.inc"

// ── A list ──────────────────────────────────────────────────────────────

// No origin holds a space, which is what ends one here.
static void name_origin(way_allowlist_t *list, const char *s, size_t len)
{
    if (len == 0 || len >= sizeof(list->origins) - list->len)
        return;
    for (size_t i = 0; i < len; i++)
        if (s[i] == ' ')
            return;
    os64_memcpy(list->origins + list->len, s, len);
    list->len = (uint16_t)(list->len + len);
    list->origins[list->len++] = ' ';
}

// Whether `text`, one named origin, is `asker`'s: scheme, host and port, a
// path after them dropped, and `*.` for the host's first label standing for
// any label or labels in its place, never for none.
static bool origin_named(const char *text, size_t len, const way_origin_t *asker)
{
    char url[WAY_ALLOWLIST_MAX + 1];
    if (asker->opaque || len >= sizeof(url))
        return false;
    size_t host = 0;
    while (host < len && text[host] != ':')
        host++;
    if (len - host < 4 || text[host + 1] != '/' || text[host + 2] != '/')
        return false;
    host += 3;
    bool wild = len - host > 2 && text[host] == '*' && text[host + 1] == '.';
    size_t skip = wild ? 2 : 0;
    os64_memcpy(url, text, host);
    os64_memcpy(url + host, text + host + skip, len - host - skip);
    url[len - skip] = '\0';
    way_origin_t named;
    way_origin_of(url, 0, &named);
    if (named.opaque || !wild)
        return way_origin_same(&named, asker);
    size_t n = os64_strlen(named.host), whole = os64_strlen(asker->host);
    return whole > n + 1 && !way_host_is_ip(named.host) && named.port == asker->port &&
           os64_streq(named.scheme, asker->scheme) && asker->host[whole - n - 1] == '.' &&
           os64_streq(asker->host + whole - n, named.host);
}

static bool list_gives(const way_allowlist_t *list, const way_origin_t *self, const way_origin_t *asker)
{
    if (list->all || (list->self && way_origin_same(self, asker)))
        return true;
    for (size_t at = 0; at < list->len;) {
        size_t end = at;
        while (list->origins[end] != ' ')
            end++;
        if (origin_named(list->origins + at, end - at, asker))
            return true;
        at = end + 1;
    }
    return false;
}

// ── Permissions-Policy: a dictionary (RFC 9651 § 4.2.2) ─────────────────

// One item of a feature's list, its parameters read and dropped: `*` as a
// token or a string, `self` as a token, or an origin as a string. Any other
// gives the feature to nobody by itself. `list` NULL reads past it.
static bool parse_listed(Input *in, way_allowlist_t *list)
{
    size_t start = in->at;
    const char *token;
    size_t len;
    if (!parse_bare(in, &token, &len))
        return false;
    size_t end = in->at;
    if (!parse_parameters(in))
        return false;
    if (list == NULL)
        return true;
    bool string = in->s[start] == '"';
    if (string) {
        token = in->s + start + 1;
        len = end - start - 2;
    }
    if (token == NULL)
        return true;
    if (len == 1 && token[0] == '*')
        list->all = true;
    else if (!string && len == 4 && os64_memcmp(token, "self", 4) == 0)
        list->self = true;
    else if (string)
        name_origin(list, token, len);
    return true;
}

// § 4.2.1.2: an inner list.
static bool parse_inner(Input *in, way_allowlist_t *list)
{
    in->at++;                                   // the opening parenthesis
    while (more(in)) {
        skip_sp(in);
        if (more(in) && peek(in) == ')') {
            in->at++;
            return parse_parameters(in);
        }
        if (!parse_listed(in, list) || !more(in) || (peek(in) != ' ' && peek(in) != ')'))
            return false;
    }
    return false;                               // no closing parenthesis
}

static void skip_ows(Input *in)
{
    while (more(in) && (peek(in) == ' ' || peek(in) == '\t'))
        in->at++;
}

// One line's members. A header's lines are one value joined by commas, and
// a member never crosses a comma, so each line is parsed as it comes.
static bool parse_dictionary(Input *in, way_allowlist_t *unload)
{
    skip_sp(in);
    while (more(in)) {
        size_t start = in->at;
        if (!parse_key(in))
            return false;
        way_allowlist_t *list = NULL;
        if (in->at - start == 6 && os64_memcmp(in->s + start, "unload", 6) == 0) {
            list = unload;
            os64_memset(list, 0, sizeof(*list));
            list->said = true;
        }
        bool valued = more(in) && peek(in) == '=';
        if (valued)
            in->at++;
        // A key alone is the Boolean true, which names nobody.
        bool read = !valued                          ? parse_parameters(in)
                    : more(in) && peek(in) == '('    ? parse_inner(in, list)
                                                     : parse_listed(in, list);
        if (!read)
            return false;
        skip_ows(in);
        if (!more(in))
            return true;
        if (peek(in) != ',')
            return false;
        in->at++;
        skip_ows(in);
        if (!more(in))
            return false;                       // a comma with nothing after it
    }
    return true;
}

// ── Feature-Policy: the older header ────────────────────────────────────

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

// `feature origin origin; feature ...`, a comma between lines or policies.
// A feature with no origins is given to the document's own; `'none'` and
// any word that is no origin name nobody. A feature named twice keeps its
// FIRST list, where the newer header's keeps its last, and a second line of
// the header is more of the same list.
static void parse_old(const char *s, size_t len, way_allowlist_t *unload)
{
    for (size_t at = 0; at < len; at++) {
        bool first = true, ours = false, bare = true;
        while (at < len && s[at] != ';' && s[at] != ',') {
            size_t start = at;
            while (at < len && !is_space(s[at]) && s[at] != ';' && s[at] != ',')
                at++;
            const char *word = s + start;
            size_t n = at - start;
            if (n == 0) {
                at++;
                continue;
            }
            if (first) {
                first = false;
                ours = !unload->said && span_is_nocase(word, n, "unload");
                if (ours)
                    unload->said = true;
                continue;
            }
            if (!ours)
                continue;
            bare = false;
            if (n == 1 && word[0] == '*')
                unload->all = true;
            else if (span_is_nocase(word, n, "'self'"))
                unload->self = true;
            else
                name_origin(unload, word, n);
        }
        if (ours && bare)
            unload->self = true;
    }
}

// ── The questions ───────────────────────────────────────────────────────

void way_permissions_hear(way_permissions_t *heard, const char *name, size_t name_len, const char *value,
                          size_t value_len)
{
    if (heard == NULL || name == NULL)
        return;
    if (span_is_nocase(name, name_len, "permissions-policy")) {
        Input in = {value, value_len, 0};
        if (value == NULL || !parse_dictionary(&in, &heard->unload))
            heard->refused = true;
    } else if (span_is_nocase(name, name_len, "feature-policy")) {
        // Said, and to nobody: a later line, which could only add to what is
        // lost here, gives nothing.
        if (value == NULL)
            heard->old_unload = (way_allowlist_t){.said = true};
        else
            parse_old(value, value_len, &heard->old_unload);
    }
}

bool way_permissions_unload(const way_permissions_t *heard, const way_origin_t *self, const way_origin_t *asker)
{
    if (heard == NULL || self == NULL || asker == NULL)
        return false;
    bool newer = !heard->refused && heard->unload.said;
    return list_gives(newer ? &heard->unload : &heard->old_unload, self, asker);
}
