// csp.c — the policies Trusted Types asks about (way/csp.h).
//
// CSP3 § 2.2: a header's value is split at commas into policies, a policy at
// semicolons into directives, a directive at ASCII whitespace into a name and
// tokens. A directive with a byte that is not ASCII is skipped, and a
// directive's second appearance in one policy is ignored.

#include "way/csp.h"

#include "os64/mem.h"
#include "os64/str.h"

// A list is one block: this, its entries, then their texts one after another.
typedef struct {
    size_t text, text_len;   // offset into the texts
    size_t names, names_len; // offset into the texts, when it limits
    bool enforce, requires, limits;
} Entry;

struct way_csp_list {
    size_t holds, count, text_len, meta_len;
    bool closed;
    Entry entries[];
};

// The answer when there is no memory for a list: closed, with nothing in it.
// It is every thread's, so nothing writes to it.
static const way_csp_list_t kClosed = {.closed = true};

static bool fixed(const way_csp_list_t *list)
{
    return list == NULL || list == &kClosed;
}

static way_csp_list_t *closed(void)
{
    return (way_csp_list_t *)&kClosed;
}

static const char *texts(const way_csp_list_t *list)
{
    return (const char *)(list->entries + list->count);
}

static bool space(char c)
{
    return c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' ';
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

typedef struct {
    const char *at;
    size_t length;
} Span;

// `word` is lowercase.
static bool is(Span s, const char *word)
{
    size_t n = 0;
    while (n < s.length && word[n] != '\0' && lower(s.at[n]) == word[n]) n++;
    return n == s.length && word[n] == '\0';
}

static Span trim(Span s)
{
    while (s.length != 0 && space(s.at[0])) s.at++, s.length--;
    while (s.length != 0 && space(s.at[s.length - 1])) s.length--;
    return s;
}

// The part of `rest` before the next `stop`; `rest` is what follows it.
// False when `rest` is used up. A `stop` at the end leaves an empty part,
// which every caller skips.
static bool part(Span *rest, char stop, Span *out)
{
    if (rest->at == NULL) return false;
    size_t n = 0;
    while (n < rest->length && rest->at[n] != stop) n++;
    *out = (Span){rest->at, n};
    *rest = n == rest->length ? (Span){NULL, 0} : (Span){rest->at + n + 1, rest->length - n - 1};
    return true;
}

// The next run of bytes that are not whitespace.
static bool token(Span *rest, Span *out)
{
    *rest = trim(*rest);
    if (rest->length == 0) return false;
    size_t n = 0;
    while (n < rest->length && !space(rest->at[n])) n++;
    *out = (Span){rest->at, n};
    *rest = (Span){rest->at + n, rest->length - n};
    return true;
}

static bool ascii(Span s)
{
    for (size_t i = 0; i < s.length; i++)
        if ((unsigned char)s.at[i] > 0x7F) return false;
    return true;
}

// Trusted Types' tt-policy-name.
static bool in_grammar(Span s)
{
    for (size_t i = 0; i < s.length; i++) {
        char c = lower(s.at[i]);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) continue;
        if (c == '-' || c == '#' || c == '=' || c == '_' || c == '/' || c == '@' || c == '.' || c == '%') continue;
        return false;
    }
    return true;
}

// Reads one policy into `out`, its offsets counted from the policy's own
// first byte. False when it names neither directive.
static bool policy_read(Span policy, Entry *out)
{
    *out = (Entry){.text_len = policy.length};
    bool requires_seen = false;
    Span rest = policy, directive, name, word;
    while (part(&rest, ';', &directive)) {
        if (!ascii(directive) || !token(&directive, &name)) continue;
        if (!requires_seen && is(name, "require-trusted-types-for")) {
            requires_seen = true;
            while (token(&directive, &word))
                if (word.length == 8 && os64_memcmp(word.at, "'script'", 8) == 0) out->requires = true;
        } else if (!out->limits && is(name, "trusted-types")) {
            Span value = trim(directive);
            out->limits = true;
            out->names = (size_t)(value.at - policy.at);
            out->names_len = value.length;
        }
    }
    return requires_seen || out->limits;
}

// The next policy of `rest` that is kept.
static bool policy_next(Span *rest, Span *policy, Entry *entry)
{
    while (part(rest, ',', policy)) {
        *policy = trim(*policy);
        if (policy->length != 0 && policy_read(*policy, entry)) return true;
    }
    return false;
}

static size_t block_size(size_t count, size_t text)
{
    size_t entries;
    if (__builtin_mul_overflow(count, sizeof(Entry), &entries) || __builtin_add_overflow(entries, text, &text) ||
        __builtin_add_overflow(text, sizeof(way_csp_list_t), &text))
        return SIZE_MAX;
    return text;
}

// `list` with `count` more entries' room and `text` more bytes of it; its own
// entries and texts are in place. NULL for no memory.
static way_csp_list_t *grown(const way_csp_list_t *list, size_t count, size_t text)
{
    size_t had = list != NULL ? list->count : 0, had_text = list != NULL ? list->text_len : 0;
    size_t size = block_size(had + count, had_text + text);
    way_csp_list_t *next = size != SIZE_MAX ? os64_malloc(size) : NULL;
    if (next == NULL) return NULL;
    *next = (way_csp_list_t){.holds = 1, .count = had + count, .text_len = had_text + text};
    if (list != NULL) {
        next->meta_len = list->meta_len;
        next->closed = list->closed;
        os64_memcpy(next->entries, list->entries, had * sizeof(Entry));
        os64_memcpy((char *)texts(next), texts(list), had_text);
    }
    return next;
}

// `value`'s policies added. `list`'s hold is consumed.
static way_csp_list_t *add(way_csp_list_t *list, Span value, bool enforce, bool meta)
{
    if (list != NULL && list->closed) return list;
    Span rest = value, policy;
    Entry entry;
    size_t count = 0, text = 0;
    while (policy_next(&rest, &policy, &entry)) count++, text += policy.length;
    if (count == 0) return list;
    bool full = meta && text > WAY_CSP_META_MAX - (list != NULL ? list->meta_len : 0);
    way_csp_list_t *next = full ? grown(list, 0, 0) : grown(list, count, text);
    if (next == NULL) {
        way_csp_release(list);
        return closed();
    }
    if (full) {
        next->closed = true;
    } else {
        size_t at = next->text_len - text, had = next->count - count, index = had;
        if (meta) next->meta_len += text;
        // A response's enforced lines come before its report-only ones,
        // whichever were sent first.
        if (enforce && !meta) {
            for (index = 0; index < had && next->entries[index].enforce;) index++;
            os64_memmove(&next->entries[index + count], &next->entries[index], (had - index) * sizeof(Entry));
        }
        rest = value;
        while (policy_next(&rest, &policy, &entry)) {
            entry.enforce = enforce;
            entry.text = at;
            entry.names += at;
            next->entries[index++] = entry;
            os64_memcpy((char *)texts(next) + at, policy.at, policy.length);
            at += policy.length;
        }
    }
    way_csp_release(list);
    return next;
}

way_csp_list_t *way_csp_hear(way_csp_list_t *list, const char *name, size_t name_len, const char *value,
                             size_t value_len)
{
    if (name == NULL) return list;
    Span line = {name, name_len};
    bool enforce = is(line, "content-security-policy");
    if (!enforce && !is(line, "content-security-policy-report-only")) return list;
    if (value != NULL) return add(list, (Span){value, value_len}, enforce, false);
    if (!enforce || (list != NULL && list->closed)) return list;
    way_csp_list_t *next = grown(list, 0, 0);
    if (next != NULL) next->closed = true;
    way_csp_release(list);
    return next != NULL ? next : closed();
}

way_csp_list_t *way_csp_meta(way_csp_list_t *list, const char *content, size_t length)
{
    return content != NULL ? add(list, (Span){content, length}, true, true) : list;
}

way_csp_list_t *way_csp_hold(way_csp_list_t *list)
{
    if (!fixed(list)) list->holds++;
    return list;
}

void way_csp_release(way_csp_list_t *list)
{
    if (!fixed(list) && --list->holds == 0) os64_free(list);
}

bool way_csp_copy(const way_csp_list_t *list, way_csp_list_t **out)
{
    *out = (way_csp_list_t *)list;
    if (fixed(list)) return true;
    *out = grown(list, 0, 0);
    return *out != NULL;
}

bool way_csp_at(const way_csp_list_t *list, size_t index, way_csp_policy_t *out)
{
    if (list == NULL || index >= list->count + (list->closed ? 1 : 0)) return false;
    if (index == list->count) {
        *out = (way_csp_policy_t){.text = "", .enforce = true, .requires = true, .limits = true, .names = ""};
        return true;
    }
    const Entry *e = &list->entries[index];
    *out = (way_csp_policy_t){.text = texts(list) + e->text, .text_len = e->text_len, .enforce = e->enforce,
                              .requires = e->requires, .limits = e->limits,
                              .names = e->limits ? texts(list) + e->names : "", .names_len = e->names_len};
    return true;
}

bool way_csp_closed(const way_csp_list_t *list)
{
    return list != NULL && list->closed;
}

bool way_csp_requires(const way_csp_list_t *list)
{
    if (list == NULL) return false;
    if (list->closed) return true;
    for (size_t i = 0; i < list->count; i++)
        if (list->entries[i].requires) return true;
    return false;
}

bool way_csp_name(const way_csp_policy_t *policy, const char *name, size_t length, bool taken)
{
    if (!policy->limits) return true;
    Span made = {name, length}, rest = {policy->names, policy->names_len}, word;
    bool good = in_grammar(made), admitted = false, again = false;
    while (token(&rest, &word)) {
        if (is(word, "'allow-duplicates'")) again = true;
        else if (word.length == 1 && word.at[0] == '*') admitted = admitted || good;
        else if (good && word.length == length && os64_memcmp(word.at, name, length) == 0) admitted = true;
    }
    return admitted && (again || !taken);
}
