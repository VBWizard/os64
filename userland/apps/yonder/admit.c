// What a link or a form asks of the window, and the question's words
// (admit.h).

#include "admit.h"

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

// `a` (`n` bytes) is `keyword` (lowercase), ASCII case ignored.
static bool same_nocase(const char *a, size_t n, const char *keyword)
{
    size_t i = 0;
    for (; i < n && keyword[i] != '\0'; i++)
        if (lower(a[i]) != keyword[i])
            return false;
    return i == n && keyword[i] == '\0';
}

static bool space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

// `rel`'s tokens, split on ASCII whitespace, hold `keyword`.
static bool rel_has(const char *rel, const char *keyword)
{
    if (rel == NULL)
        return false;
    const char *p = rel;
    while (*p != '\0') {
        while (space(*p))
            p++;
        const char *start = p;
        while (*p != '\0' && !space(*p))
            p++;
        if (p > start && same_nocase(start, (size_t)(p - start), keyword))
            return true;
    }
    return false;
}

static size_t length(const char *s)
{
    size_t n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

admit_t admit_door(const char *formtarget, const char *target, const char *base_target, const char *rel)
{
    // HTML's "get an element's target": the first of them that is present,
    // even when it is empty.
    const char *t = formtarget != NULL ? formtarget : target != NULL ? target : base_target;
    admit_t a = {ADMIT_IN_PLACE, rel_has(rel, "noreferrer")};
    if (t == NULL)
        return a;
    size_t n = length(t);
    if (n == 0 || same_nocase(t, n, "_self"))
        return a;
    if (same_nocase(t, n, "_parent") || same_nocase(t, n, "_top")) {
        a.door = same_nocase(t, n, "_top") ? ADMIT_TOP : ADMIT_PARENT;
        return a;
    }
    if (!same_nocase(t, n, "_blank")) {
        a.door = ADMIT_NAMED;
        return a;
    }
    // A new window has no opener unless the element asks for one, and
    // noopener and noreferrer each win over opener.
    bool linked = rel_has(rel, "opener") && !rel_has(rel, "noopener") && !a.noreferrer;
    a.door = linked ? ADMIT_BLANK_LINKED : ADMIT_BLANK_UNLINKED;
    return a;
}

// ── The words ──────────────────────────────────────────────────────────

typedef struct {
    char *at, *end;   // `end` keeps a byte for the terminator
} Out;

static void put_byte(Out *o, char c)
{
    if (o->at < o->end)
        *o->at++ = c >= 0x20 && c < 0x7F ? c : '?';
}

static void put(Out *o, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        put_byte(o, s[i]);
}

static void put_text(Out *o, const char *s)
{
    put(o, s, length(s));
}

// A host held to ADMIT_HOST_SHOWN: a longer one keeps its right end behind
// "...", from a label's start when that still leaves two whole labels
// (the registrable end), else cut inside the label where the budget ends.
static void put_host(Out *o, const char *host, size_t n)
{
    if (n <= ADMIT_HOST_SHOWN) {
        put(o, host, n);
        return;
    }
    size_t keep = ADMIT_HOST_SHOWN - 3;
    const char *tail = host + n - keep;
    // Where the whole labels in the tail start.
    size_t from = 0;
    if (tail[-1] != '.')
        while (from < keep && tail[from++] != '.')
            ;
    bool two = false;
    for (size_t j = from; j < keep && !two; j++)
        two = tail[j] == '.';
    if (two) {
        tail += from;
        keep -= from;
    }
    put_text(o, "...");
    put(o, tail, keep);
}

// The host of an absolute address: where it starts and its length, 0 when
// it has none (no "//" after the scheme, or an empty authority).
static size_t host_of(const char *address, const char **host)
{
    const char *p = address;
    while (*p != '\0' && *p != ':' && *p != '/' && *p != '?' && *p != '#')
        p++;
    if (*p != ':' || p == address || p[1] != '/' || p[2] != '/')
        return 0;
    const char *a = p + 3, *end = a;
    while (*end != '\0' && *end != '/' && *end != '?' && *end != '#' && *end != '\\')
        end++;
    for (const char *q = a; q < end; q++)
        if (*q == '@')
            a = q + 1;
    const char *h_end = a;
    if (*a == '[') {
        while (h_end < end && *h_end != ']')
            h_end++;
        if (h_end < end)
            h_end++;
    } else {
        while (h_end < end && *h_end != ':')
            h_end++;
    }
    *host = a;
    return (size_t)(h_end - a);
}

void admit_words(char *out, size_t cap, const char *origin, const char *address)
{
    Out o = {out, out + cap - 1};
    const char *host;
    size_t n;
    if (origin == NULL || origin[0] == '\0' || same_nocase(origin, length(origin), "null")) {
        put_text(&o, "A page");
    } else if ((n = host_of(origin, &host)) > 0) {
        // The origin as serialized, its host held to the same budget.
        put(&o, origin, (size_t)(host - origin));
        put_host(&o, host, n);
        put_text(&o, host + n);
    } else {
        put_text(&o, origin);
    }
    put_text(&o, " wants to open a window");
    if (address != NULL && (n = host_of(address, &host)) > 0) {
        put_text(&o, " at ");
        put_host(&o, host, n);
    }
    put_text(&o, ". Open it?");
    *o.at = '\0';
}
