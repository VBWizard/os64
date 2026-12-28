// opener_policy.c — the opener policy (way/opener_policy.h).
//
// HTML § 7.1.3's steps are cited where they are applied. Every value is
// read in place, as a span of the response's block.

#include "way/opener_policy.h"
#include "os64/str.h"

static const char *const kNames[WAY_COOPS] = {
    "unsafe-none", "same-origin-allow-popups", "same-origin", "noopener-allow-popups",
};

const char *way_coop_name(way_coop_t coop)
{
    return (unsigned)coop < WAY_COOPS ? kNames[coop] : "?";
}

#include "structured.inc"

// § 4.2 with an Item as the field's type: the item's token when the whole
// value is one token item, parameters and all. False for anything else.
static bool item_token(const char *value, size_t len, const char **token, size_t *tlen)
{
    Input in = {value, len, 0};
    skip_sp(&in);
    if (!parse_bare(&in, token, tlen) || *token == NULL)
        return false;
    if (!parse_parameters(&in))
        return false;
    skip_sp(&in);
    return !more(&in);
}

// ── The response's policy ───────────────────────────────────────────────

// Whether `resp->omitted` (one "name\r\n" line each) names the header.
static bool omitted_coop(const way_response_t *resp)
{
    const char *s = resp->omitted;
    size_t len = s != NULL ? resp->omitted_len : 0, at = 0;
    while (at < len) {
        size_t start = at;
        while (at < len && s[at] != '\r' && s[at] != '\n')
            at++;
        if (span_is_nocase(s + start, at - start, "cross-origin-opener-policy"))
            return true;
        while (at < len && (s[at] == '\r' || s[at] == '\n'))
            at++;
    }
    return false;
}

way_coop_t way_coop_of(const way_response_t *resp, const char *url)
{
    // HTML's "obtain a cross-origin opener policy", step 2: a response for
    // an environment that is not a secure context keeps the default.
    if (resp == NULL || url == NULL || !way_url_trustworthy(url) || omitted_coop(resp))
        return WAY_COOP_UNSAFE_NONE;
    const char *value = NULL;
    size_t vlen = 0, lines = 0, at = 0;
    way_header_t h;
    while (way_header_next(resp->headers, resp->headers_len, &at, &h)) {
        if (!span_is_nocase(h.name, h.name_len, "cross-origin-opener-policy"))
            continue;
        lines++;
        value = h.value;
        vlen = h.value_len;
    }
    // A block not walkable to its end may hold a line nobody read; two
    // lines are one value joined by a comma, which is no item.
    if (at < resp->headers_len || lines != 1)
        return WAY_COOP_UNSAFE_NONE;
    const char *token;
    size_t tlen;
    if (!item_token(value, vlen, &token, &tlen))
        return WAY_COOP_UNSAFE_NONE;
    for (int i = WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS; i < WAY_COOPS; i++)
        if (os64_strlen(kNames[i]) == tlen && os64_memcmp(kNames[i], token, tlen) == 0)
            return (way_coop_t)i;
    return WAY_COOP_UNSAFE_NONE;
}

void way_coop_hear(way_coop_heard_t *heard, const char *name, size_t name_len, const char *value,
                   size_t value_len)
{
    if (heard == NULL || name == NULL || !span_is_nocase(name, name_len, "cross-origin-opener-policy"))
        return;
    heard->lines++;
    if (value == NULL || value_len > sizeof(heard->value)) {
        heard->unread = true;
        return;
    }
    os64_memcpy(heard->value, value, value_len);
    heard->len = value_len;
}

way_coop_t way_coop_of_heard(const way_coop_heard_t *heard, const char *url)
{
    // way_coop_of reads the lines as a block of their own, so the two
    // cannot judge one value differently.
    static const char kName[] = "Cross-Origin-Opener-Policy: ";
    char block[sizeof(kName) - 1 + WAY_COOP_VALUE_MAX + 2];
    if (heard == NULL || heard->unread || heard->lines != 1)
        return WAY_COOP_UNSAFE_NONE;
    size_t n = sizeof(kName) - 1;
    os64_memcpy(block, kName, n);
    os64_memcpy(block + n, heard->value, heard->len);
    os64_memcpy(block + n + heard->len, "\r\n", 2);
    way_response_t resp = {0, block, n + heard->len + 2, NULL, 0};
    return way_coop_of(&resp, url);
}

// ── A new window's first document ───────────────────────────────────────

way_coop_t way_coop_initial(way_coop_t top, const way_origin_t *creator, const way_origin_t *top_origin)
{
    if (creator == NULL || top_origin == NULL || (unsigned)top >= WAY_COOPS)
        return WAY_COOP_UNSAFE_NONE;
    return way_origin_same(creator, top_origin) ? top : WAY_COOP_UNSAFE_NONE;
}

// ── The check ───────────────────────────────────────────────────────────

// HTML § 7.1.3: "matching COOP values".
static bool coop_match(way_coop_t a, const way_origin_t *a_origin, way_coop_t b, const way_origin_t *b_origin)
{
    if (a == WAY_COOP_UNSAFE_NONE && b == WAY_COOP_UNSAFE_NONE)
        return true;
    if (a == WAY_COOP_UNSAFE_NONE || b == WAY_COOP_UNSAFE_NONE)
        return false;
    return a == b && way_origin_same(a_origin, b_origin);
}

bool way_coop_switch(const way_coop_doc_t *doc, way_coop_t response, const way_origin_t *response_origin)
{
    if (doc == NULL || response_origin == NULL)
        return false;
    if (doc->initial_blank) {
        // "Check if popup COOP values require a browsing context group
        // switch".
        if (response == WAY_COOP_NOOPENER_ALLOW_POPUPS)
            return true;
        if ((doc->coop == WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS || doc->coop == WAY_COOP_NOOPENER_ALLOW_POPUPS) &&
            response == WAY_COOP_UNSAFE_NONE)
            return false;
    }
    return !coop_match(doc->coop, &doc->origin, response, response_origin);
}
