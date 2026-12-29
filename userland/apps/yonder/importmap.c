// importmap.c — the window's import map (importmap.h).

#include "importmap.h"

#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "os64/url.h"
#include "page/page.h"

// A rule: a normalized key and the address it maps to, NULL for a null
// rule. Every list of them is kept in DESCENDING code-unit order of key,
// which is the order HTML's resolution reads them: "a/b/" before "a/", so
// the longest prefix that matches comes first. `dropped` marks a rule a
// merge is taking out (compact).
typedef struct {
    char *key;
    char *url;
    bool dropped;
} Rule;

typedef struct {
    Rule *rules;
    uint32_t count, cap;
} Rules;

typedef struct {
    char *prefix;               // serialized
    Rules rules;
} Scope;

// A specifier resolution record (HTML § 8.1.5.3): the serialized base URL
// it was resolved against, the normalized specifier, and whether a prefix
// rule could have matched it (HTML's "specifier as a URL is null or is
// special"), which is all the merge asks of the URL.
typedef struct {
    char *base;
    char *specifier;
    bool prefixable;
} Record;

struct yonder_import_map {
    Rules imports;
    Scope *scopes;              // descending order of prefix
    uint32_t nscopes, scopecap;
    uint32_t rules;             // the imports' and every scope's together
    Record *records;
    uint32_t nrecords, reccap;
    // The records by (base, specifier), so a resolution made again is not
    // recorded again: open addressing, a record's index + 1, 0 empty.
    uint32_t *slots;
    uint32_t slotcap;
};

static char *copy(const char *text)
{
    size_t n = os64_strlen(text) + 1;
    char *c = os64_malloc(n);
    if (c != NULL)
        os64_memcpy(c, text, n);
    return c;
}

static bool starts_with(const char *text, const char *prefix)
{
    while (*prefix != '\0')
        if (*text++ != *prefix++)
            return false;
    return true;
}

static bool ends_with_slash(const char *text)
{
    size_t n = os64_strlen(text);
    return n != 0 && text[n - 1] == '/';
}

// Whether `at` begins a specifier's NUL (os64_js_module_loader_t's meta).
static bool nul_at(const char *at)
{
    return (unsigned char)at[0] == 0xC0 && (unsigned char)at[1] == 0x80;
}

// `input` as a URL's parse reads the NULs in it, in memory of its own: one
// among the controls and spaces at either end goes with them, and one
// inside is `%00`. NULL on no memory.
static char *nuls_read(const char *input)
{
    while (*input != '\0' && ((unsigned char)*input <= 0x20 || nul_at(input)))
        input += nul_at(input) ? 2 : 1;
    size_t end = os64_strlen(input), at = 0;
    while (end > 0 && ((unsigned char)input[end - 1] <= 0x20 || (end > 1 && nul_at(input + end - 2))))
        end -= (unsigned char)input[end - 1] <= 0x20 ? 1 : 2;
    char *out = os64_malloc(end * 3 / 2 + 1);
    for (size_t i = 0; out != NULL && i < end; i++) {
        if (nul_at(input + i)) {
            os64_memcpy(out + at, "%00", 3);
            at += 3;
            i++;
        } else {
            out[at++] = input[i];
        }
    }
    if (out != NULL)
        out[at] = '\0';
    return out;
}

// The URL Standard's parse of `input` against `base` (NULL: none),
// serialized by the page's rule, in memory of its own; NULL when it is no
// URL (an address with no scheme included), when it is longer than an
// address is held to, or on no memory. An opaque data: URL is spelled at
// whatever length (os64_page_resolve_in_alloc): it carries its module in
// itself.
static char *url_parse(const char *input, const char *base)
{
    const char *nul = input;
    while (*nul != '\0' && !nul_at(nul))
        nul++;
    char *read = *nul != '\0' ? nuls_read(input) : NULL;
    if (*nul != '\0' && read == NULL)
        return NULL;
    char *out = os64_page_resolve_in_alloc(NULL, base, read != NULL ? read : input);
    os64_free(read);
    char scheme[OS64_URL_SCHEME_MAX];
    if (out != NULL && !os64_url_scheme_of(out, scheme, sizeof(scheme))) {
        os64_free(out);
        out = NULL;
    }
    return out;
}

// The URL Standard's special schemes, whose paths a prefix rule may extend.
static bool special(const char *url)
{
    static const char *const kSpecial[] = {"ftp:", "file:", "http:", "https:", "ws:", "wss:"};
    for (size_t i = 0; i < sizeof(kSpecial) / sizeof(kSpecial[0]); i++)
        if (starts_with(url, kSpecial[i]))
            return true;
    return false;
}

// HTML's "resolve a URL-like module specifier": a specifier that begins
// "/", "./" or "../" parsed against `base`, any other parsed alone, in
// memory of its own (url_parse). NULL when it is not URL-like: a bare name,
// or one that will not parse; `*too_long` (when asked) says it would have
// been a URL but for its length, which is no bare name either.
static char *url_like(const char *specifier, const char *base, bool *too_long)
{
    bool relative = starts_with(specifier, "/") || starts_with(specifier, "./") || starts_with(specifier, "../");
    char *url = url_parse(specifier, relative ? base : NULL);
    if (too_long != NULL) {
        char scheme[OS64_URL_SCHEME_MAX];
        *too_long = url == NULL && os64_strlen(specifier) >= OS64_URL_REF_MAX &&
                    (relative || os64_url_scheme_of(specifier, scheme, sizeof(scheme)));
    }
    return url;
}

// ── Rules ──────────────────────────────────────────────────────────────

// `key` against the first `n` bytes of `text`, in os64_strcmp's order (by
// unsigned byte, a shorter string first), so a prefix of a string can be
// looked up without copying it.
static int order_n(const char *key, const char *text, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (key[i] != text[i])
            return (int)(unsigned char)key[i] - (int)(unsigned char)text[i];
    return key[n] != '\0' ? 1 : 0;
}

// Where the first `n` bytes of `key` are, or would go, in `list`'s
// descending order; *found when they are there.
static uint32_t rule_place(const Rules *list, const char *key, size_t n, bool *found)
{
    uint32_t low = 0, high = list->count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        int order = order_n(list->rules[mid].key, key, n);
        if (order == 0) {
            *found = true;
            return mid;
        }
        if (order > 0)
            low = mid + 1;
        else
            high = mid;
    }
    *found = false;
    return low;
}

static void rule_free(Rule *rule)
{
    os64_free(rule->key);
    os64_free(rule->url);
}

static void rules_free(Rules *list)
{
    for (uint32_t i = 0; i < list->count; i++)
        rule_free(&list->rules[i]);
    os64_free(list->rules);
    *list = (Rules){0};
}

// `key` mapped to `url` (NULL: a null rule) in `list`: the earlier rule for
// the key replaced when `replace`, else kept and the new one dropped. Both
// strings are copied. False on no memory or past the map's bound.
static bool rule_put(yonder_import_map_t *map, Rules *list, const char *key, const char *url, bool replace)
{
    bool found;
    uint32_t at = rule_place(list, key, os64_strlen(key), &found);
    if (found && !replace)
        return true;
    char *kept = url != NULL ? copy(url) : NULL;
    if (url != NULL && kept == NULL)
        return false;
    if (found) {
        os64_free(list->rules[at].url);
        list->rules[at].url = kept;
        return true;
    }
    char *name = map->rules < YONDER_IMPORT_MAP_RULES_MAX ? copy(key) : NULL;
    if (name == NULL) {
        os64_free(kept);
        return false;
    }
    if (list->count == list->cap) {
        uint32_t cap = list->cap != 0 ? list->cap * 2 : 8;
        Rule *rules = os64_realloc(list->rules, cap * sizeof(*rules));
        if (rules == NULL) {
            os64_free(name);
            os64_free(kept);
            return false;
        }
        list->rules = rules;
        list->cap = cap;
    }
    os64_memmove(&list->rules[at + 1], &list->rules[at], (list->count - at) * sizeof(Rule));
    list->rules[at] = (Rule){name, kept, false};
    list->count++;
    map->rules++;
    return true;
}

// The scope the first `n` bytes of `prefix` name, made empty when `make`
// and absent; NULL when absent and not made, or on no memory.
static Scope *scope_of(yonder_import_map_t *map, const char *prefix, size_t n, bool make)
{
    uint32_t low = 0, high = map->nscopes;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        int order = order_n(map->scopes[mid].prefix, prefix, n);
        if (order == 0)
            return &map->scopes[mid];
        if (order > 0)
            low = mid + 1;
        else
            high = mid;
    }
    if (!make)
        return NULL;
    char *name = os64_malloc(n + 1);
    if (name != NULL) {
        os64_memcpy(name, prefix, n);
        name[n] = '\0';
    }
    if (name == NULL)
        return NULL;
    if (map->nscopes == map->scopecap) {
        uint32_t cap = map->scopecap != 0 ? map->scopecap * 2 : 4;
        Scope *scopes = os64_realloc(map->scopes, cap * sizeof(*scopes));
        if (scopes == NULL) {
            os64_free(name);
            return NULL;
        }
        map->scopes = scopes;
        map->scopecap = cap;
    }
    os64_memmove(&map->scopes[low + 1], &map->scopes[low], (map->nscopes - low) * sizeof(Scope));
    map->scopes[low] = (Scope){name, {0}};
    map->nscopes++;
    return &map->scopes[low];
}

yonder_import_map_t *yonder_import_map_new(void)
{
    return os64_calloc(1, sizeof(yonder_import_map_t));
}

void yonder_import_map_free(yonder_import_map_t *map)
{
    if (map == NULL)
        return;
    rules_free(&map->imports);
    for (uint32_t i = 0; i < map->nscopes; i++) {
        os64_free(map->scopes[i].prefix);
        rules_free(&map->scopes[i].rules);
    }
    os64_free(map->scopes);
    for (uint32_t i = 0; i < map->nrecords; i++) {
        os64_free(map->records[i].base);
        os64_free(map->records[i].specifier);
    }
    os64_free(map->records);
    os64_free(map->slots);
    os64_free(map);
}

// ── Parsing ────────────────────────────────────────────────────────────

bool yonder_import_map_add(yonder_import_map_t *map, const char *base, const char *scope, const char *key,
                           const char *value)
{
    if (map == NULL || base == NULL || key == NULL)
        return false;
    // "normalize a specifier key": an empty key is no key, and a URL-like
    // one is its URL, serialized.
    if (key[0] == '\0')
        return true;
    bool too_long;
    char *normalized = url_like(key, base, &too_long);
    if (normalized == NULL && too_long)
        return true;                    // a key no specifier yonder resolves can name
    if (normalized == NULL && (normalized = copy(key)) == NULL)
        return false;
    // The address: a URL-like specifier, ending in a slash when its key
    // does; anything else is a null rule.
    char *address = value != NULL ? url_like(value, base, NULL) : NULL;
    bool valid = address != NULL && (!ends_with_slash(key) || ends_with_slash(address));
    Rules *list = &map->imports;
    bool ok = true;
    if (scope != NULL) {
        // "sort and normalize scopes": a prefix that is no URL is skipped.
        char *prefix = url_parse(scope, base);
        Scope *s = prefix != NULL ? scope_of(map, prefix, os64_strlen(prefix), true) : NULL;
        ok = prefix == NULL || s != NULL;
        list = s != NULL ? &s->rules : NULL;
        os64_free(prefix);
    }
    if (list != NULL)
        ok = rule_put(map, list, normalized, valid ? address : NULL, true);
    os64_free(normalized);
    os64_free(address);
    return ok;
}

// ── Merging ────────────────────────────────────────────────────────────

// THE MERGE AND THE RESOLUTION LOOK UP; NEITHER SCANS. A merge runs after
// the parse's task has closed, where no budget can stop it, and HTML's
// merge compares every resolution the window made with every rule a map
// brings: as pairs, a page's maps and imports would make that billions of
// comparisons. Every rule that could decide a resolution has a key that is
// the specifier or a prefix of it ending in a slash, and every scope that
// could apply has a prefix that is the base URL or such a prefix of it, so
// each is found by a lookup in a sorted list; and every key that begins
// with a specifier sorts just before it. A rule a merge drops is marked
// and the lists compacted once, after.

// The rule for the first `n` bytes of `text` in `list`, marked dropped.
static void drop_rule(Rules *list, const char *text, size_t n)
{
    bool found;
    uint32_t at = rule_place(list, text, n, &found);
    if (found)
        list->rules[at].dropped = true;
}

// HTML's merge, the scope half, for one resolution in a scope that applies
// to it: the rule for its own specifier is dropped, and, when a prefix rule
// could have matched it, each rule whose key is a prefix of it ending in a
// slash.
static void drop_deciders(Rules *list, const Record *record)
{
    const char *s = record->specifier;
    size_t len = os64_strlen(s);
    drop_rule(list, s, len);
    for (size_t n = len - 1; record->prefixable && n > 0; n--)
        if (s[n - 1] == '/')
            drop_rule(list, s, n);
}

// HTML's merge, the imports half: each rule whose key begins with
// `specifier` is dropped. In the descending order those keys are the run
// that ends where `specifier` is, or would be (a key that begins with it
// sorts above it, and below every key above it that does not).
static void drop_extensions(Rules *list, const char *specifier)
{
    bool found;
    uint32_t at = rule_place(list, specifier, os64_strlen(specifier), &found);
    if (found)
        list->rules[at].dropped = true;
    while (at > 0 && starts_with(list->rules[at - 1].key, specifier))
        list->rules[--at].dropped = true;
}

// `list` without its dropped rules, in its order.
static void compact(yonder_import_map_t *map, Rules *list)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->rules[i].dropped) {
            rule_free(&list->rules[i]);
            map->rules--;
        } else {
            list->rules[kept++] = list->rules[i];
        }
    }
    list->count = kept;
}

// HTML's "merge module specifier maps": `incoming`'s rules added to `into`,
// a rule `into` already has for the same key winning.
static bool merge_rules(yonder_import_map_t *map, Rules *into, const Rules *incoming)
{
    for (uint32_t i = 0; i < incoming->count; i++)
        if (!rule_put(map, into, incoming->rules[i].key, incoming->rules[i].url, false))
            return false;
    return true;
}

bool yonder_import_map_merge(yonder_import_map_t *window, yonder_import_map_t *incoming)
{
    if (window == NULL || incoming == NULL) {
        yonder_import_map_free(incoming);
        return false;
    }
    // A scoped rule that would decide a resolution the window already made,
    // in a scope that applies to the script that made it (its base URL, or
    // a prefix of it ending in a slash), is dropped.
    for (uint32_t r = 0; incoming->nscopes != 0 && r < window->nrecords; r++) {
        const Record *record = &window->records[r];
        size_t len = os64_strlen(record->base);
        for (size_t n = len; n > 0; n--) {
            if (n != len && record->base[n - 1] != '/')
                continue;
            Scope *scope = scope_of(incoming, record->base, n, false);
            if (scope != NULL)
                drop_deciders(&scope->rules, record);
        }
    }
    // A top-level rule whose key begins with a specifier the window already
    // resolved is dropped, whatever base resolved it (HTML's merge, the
    // imports half, which asks only that).
    for (uint32_t r = 0; r < window->nrecords; r++)
        drop_extensions(&incoming->imports, window->records[r].specifier);
    bool ok = true;
    for (uint32_t s = 0; ok && s < incoming->nscopes; s++) {
        Scope *scope = &incoming->scopes[s];
        compact(incoming, &scope->rules);
        Scope *into = scope_of(window, scope->prefix, os64_strlen(scope->prefix), true);
        ok = into != NULL && merge_rules(window, &into->rules, &scope->rules);
    }
    compact(incoming, &incoming->imports);
    ok = ok && merge_rules(window, &window->imports, &incoming->imports);
    yonder_import_map_free(incoming);
    return ok;
}

// ── Resolving ──────────────────────────────────────────────────────────

static uint32_t record_hash(const char *base, const char *specifier)
{
    uint32_t h = 2166136261u;
    for (const char *p = base; *p != '\0'; p++)
        h = (h ^ (uint8_t)*p) * 16777619u;
    h = (h ^ 0xff) * 16777619u;         // between the two, so ("ab","c") is not ("a","bc")
    for (const char *p = specifier; *p != '\0'; p++)
        h = (h ^ (uint8_t)*p) * 16777619u;
    return h;
}

// The slot (base, specifier) is in, or the empty one it would take.
static uint32_t *record_slot(yonder_import_map_t *map, const char *base, const char *specifier)
{
    uint32_t mask = map->slotcap - 1;
    for (uint32_t i = record_hash(base, specifier) & mask;; i = (i + 1) & mask) {
        uint32_t *slot = &map->slots[i];
        if (*slot == 0)
            return slot;
        const Record *r = &map->records[*slot - 1];
        if (os64_streq(r->base, base) && os64_streq(r->specifier, specifier))
            return slot;
    }
}

// HTML's "add module to resolved module set". A record the set has already
// is not added twice, which changes no merge; past the set's bound, or on
// no memory, nothing is added.
static void record_add(yonder_import_map_t *map, const char *base, const char *specifier, bool prefixable)
{
    if (map->nrecords == YONDER_IMPORT_MAP_RECORDS_MAX)
        return;
    // The table stays at most half full, so a probe always ends.
    if ((map->nrecords + 1) * 2 > map->slotcap) {
        uint32_t cap = map->slotcap != 0 ? map->slotcap * 2 : 64;
        uint32_t *slots = os64_calloc(cap, sizeof(*slots));
        if (slots == NULL)
            return;
        os64_free(map->slots);
        map->slots = slots;
        map->slotcap = cap;
        for (uint32_t i = 0; i < map->nrecords; i++)
            *record_slot(map, map->records[i].base, map->records[i].specifier) = i + 1;
    }
    uint32_t *slot = record_slot(map, base, specifier);
    if (*slot != 0)
        return;
    if (map->nrecords == map->reccap) {
        uint32_t cap = map->reccap != 0 ? map->reccap * 2 : 64;
        Record *records = os64_realloc(map->records, cap * sizeof(*records));
        if (records == NULL)
            return;
        map->records = records;
        map->reccap = cap;
    }
    char *b = copy(base), *s = copy(specifier);
    if (b == NULL || s == NULL) {
        os64_free(b);
        os64_free(s);
        return;
    }
    map->records[map->nrecords++] = (Record){b, s, prefixable};
    *slot = map->nrecords;
}

typedef enum { MATCH_NONE, MATCH_FOUND, MATCH_BLOCKED, MATCH_FAILED } Match;

// HTML's "resolve an imports match": the first of `list`'s rules, in its
// descending order, whose key is `normalized` or a prefix of it ending in a
// slash that a prefix rule may extend (`as_url` NULL for a bare
// specifier). Every such key is a prefix of `normalized`, and of two
// prefixes of one string the longer sorts first, so the first is the
// longest that is there: looked up, longest first. FOUND with the answer
// in `*out`, in memory of its own. `*by` is the rule that decided, left as
// it was when none did.
static Match imports_match(const Rules *list, const char *normalized, const char *as_url, char **out,
                           const Rule **by)
{
    size_t len = os64_strlen(normalized);
    bool prefixes = as_url == NULL || special(as_url);
    for (size_t n = len; n > 0; n--) {
        if (n != len && (!prefixes || normalized[n - 1] != '/'))
            continue;
        bool found;
        uint32_t at = rule_place(list, normalized, n, &found);
        if (!found)
            continue;
        const Rule *rule = &list->rules[at];
        *by = rule;
        if (rule->url == NULL)
            return MATCH_BLOCKED;
        if (n == len)
            return (*out = copy(rule->url)) != NULL ? MATCH_FOUND : MATCH_FAILED;
        // What follows the prefix, parsed against the rule's address, which
        // must stay beneath it.
        const char *after = normalized + n;
        char *joined = url_parse(after, rule->url);
        if (joined == NULL)
            return os64_strlen(after) + os64_strlen(rule->url) >= OS64_URL_REF_MAX ? MATCH_FAILED : MATCH_BLOCKED;
        if (!starts_with(joined, rule->url)) {
            os64_free(joined);
            return MATCH_BLOCKED;
        }
        *out = joined;
        return MATCH_FOUND;
    }
    return MATCH_NONE;
}

yonder_specifier_t yonder_import_map_resolve(yonder_import_map_t *window, const char *base, const char *specifier,
                                             char **out)
{
    return yonder_import_map_resolve_by(window, base, specifier, out, NULL);
}

yonder_specifier_t yonder_import_map_resolve_by(yonder_import_map_t *window, const char *base, const char *specifier,
                                                char **out, yonder_specifier_block_t *block)
{
    if (block != NULL)
        *block = (yonder_specifier_block_t){0};
    if (out == NULL)
        return YONDER_SPECIFIER_FAILED;
    *out = NULL;
    if (base == NULL || specifier == NULL)
        return YONDER_SPECIFIER_FAILED;
    // The base URL serialized, as the map's prefixes are.
    char *serialized = url_parse(base, NULL);
    if (serialized == NULL)
        return YONDER_SPECIFIER_FAILED;
    bool too_long;
    char *as_url = url_like(specifier, serialized, &too_long);
    bool url = as_url != NULL;
    const char *normalized = url ? as_url : specifier;
    Match match = too_long ? MATCH_FAILED : MATCH_NONE;
    const Rule *by = NULL;
    if (window != NULL) {
        // The scopes that apply, most specific first: the base URL itself,
        // then each prefix of it ending in a slash, longest first, which is
        // their descending order.
        size_t len = os64_strlen(serialized);
        for (size_t n = len; match == MATCH_NONE && n > 0; n--) {
            if (n != len && serialized[n - 1] != '/')
                continue;
            const Scope *scope = scope_of(window, serialized, n, false);
            if (scope != NULL)
                match = imports_match(&scope->rules, normalized, as_url, out, &by);
        }
        if (match == MATCH_NONE)
            match = imports_match(&window->imports, normalized, as_url, out, &by);
    }
    yonder_specifier_t result = match == MATCH_BLOCKED ? YONDER_SPECIFIER_BLOCKED
                              : match == MATCH_FAILED ? YONDER_SPECIFIER_FAILED
                              : match == MATCH_FOUND || url ? YONDER_SPECIFIER_OK : YONDER_SPECIFIER_BARE;
    if (result == YONDER_SPECIFIER_BLOCKED && block != NULL)
        *block = (yonder_specifier_block_t){copy(normalized), by->key, by->url == NULL};
    if (result == YONDER_SPECIFIER_OK && window != NULL)
        record_add(window, serialized, normalized, !url || special(as_url));
    if (result == YONDER_SPECIFIER_OK && match == MATCH_NONE) {
        // No rule: the specifier's own URL is the answer.
        *out = as_url;
        as_url = NULL;
    }
    os64_free(as_url);
    os64_free(serialized);
    return result;
}

// ── For the tests ──────────────────────────────────────────────────────

typedef struct {
    char *out;
    size_t cap, used;
} Dump;

static void dump_put(Dump *d, const char *a, const char *b, const char *c, const char *e)
{
    char line[4 * OS64_URL_REF_MAX];
    int n = c != NULL ? os64_snprintf(line, sizeof(line), "%s\t%s\t%s\t%s\n", a, b, c, e)
                      : os64_snprintf(line, sizeof(line), "%s\t%s\t%s\n", a, b, e);
    if (n < 0)
        return;
    if (d->used < d->cap)
        os64_strcopy(d->out + d->used, d->cap - d->used, line);
    d->used += (size_t)n;
}

size_t yonder_import_map_dump(const yonder_import_map_t *map, char *out, size_t cap)
{
    Dump d = {out, cap, 0};
    if (cap != 0)
        out[0] = '\0';
    if (map == NULL)
        return 0;
    for (uint32_t i = 0; i < map->imports.count; i++) {
        const Rule *r = &map->imports.rules[i];
        dump_put(&d, "imports", r->key, NULL, r->url != NULL ? r->url : "null");
    }
    for (uint32_t s = 0; s < map->nscopes; s++)
        for (uint32_t i = 0; i < map->scopes[s].rules.count; i++) {
            const Rule *r = &map->scopes[s].rules.rules[i];
            dump_put(&d, "scope", map->scopes[s].prefix, r->key, r->url != NULL ? r->url : "null");
        }
    return d.used;
}
