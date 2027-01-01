// suffix.c — the public suffix of a host, and its registrable domain
// (way/suffix.h; PUBLIC_SUFFIX.md is the design).
//
// A host has few labels, so each of its candidate suffixes (the last
// label, the last two, ... the whole host) is looked up by binary search
// in the generated table, one row per name (suffix_table.h). Walking them
// from the shortest, each match is longer than the one before it, so the
// last match is the longest; an exception ends the walk, since it
// prevails over any rule.

#include "way/suffix.h"
#include "way/origin.h"

#include <stddef.h>
#include <stdint.h>

#include "suffix_table.h"

// The candidate host[0..length) against a row's NUL-terminated name, in the
// byte order the generator sorted by. Host bytes before `length` are never
// NUL, so a name that ends first compares below the candidate at its NUL.
static int32_t compare(const char *candidate, size_t length, const char *name)
{
    for (size_t i = 0; i < length; i++) {
        uint8_t a = (uint8_t)candidate[i], b = (uint8_t)name[i];
        if (a != b)
            return a < b ? -1 : 1;
    }
    return name[length] == '\0' ? 0 : -1;
}

// The kinds of rule the list writes on the name `candidate[0..length)`;
// 0 when it writes none.
static uint32_t kinds_of(const char *candidate, size_t length)
{
    uint32_t lo = 0, hi = way_suffix_row_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int32_t order = compare(candidate, length, way_suffix_row_name(way_suffix_rows[mid]));
        if (order == 0)
            return way_suffix_row_kinds(way_suffix_rows[mid]);
        if (order < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return 0;
}

// The start of the label holding host[at].
static size_t label_start(const char *host, size_t at)
{
    while (at > 0 && host[at - 1] != '.')
        at--;
    return at;
}

// Where the host's labels end, one trailing dot (the root's) left out, or
// 0 when the host has no answer: NULL, empty, an IP literal, or an empty
// label anywhere else.
static size_t labels_end(const char *host)
{
    if (host == NULL || host[0] == '\0' || way_host_is_ip(host))
        return 0;
    size_t length = 0;
    while (host[length] != '\0')
        length++;
    size_t end = host[length - 1] == '.' ? length - 1 : length;
    for (size_t i = 0; i < end; i++)
        if (host[i] == '.' && (i == 0 || host[i - 1] == '.'))
            return 0;
    // A host that is one dot has `end` 0: tested first, so host[end - 1] is
    // never read from before the string.
    if (end == 0 || host[end - 1] == '.')
        return 0;
    return end;
}

// The start of the public suffix of host[0..end), which labels_end vouched
// for.
static size_t suffix_start(const char *host, size_t end)
{
    size_t last = label_start(host, end - 1);
    size_t best = last;             // `*`: an unlisted ending is a suffix of one label
    size_t shorter = end;           // the candidate one label shorter than `at`
    for (size_t at = last;; shorter = at, at = label_start(host, at - 2)) {
        uint32_t kinds = kinds_of(host + at, end - at);
        if (kinds & WAY_SUFFIX_EXCEPTION)
            return shorter;         // the exception's name less its leftmost label
        if (kinds & WAY_SUFFIX_PLAIN)
            best = at;
        if ((kinds & WAY_SUFFIX_WILDCARD) && at > 0)
            best = label_start(host, at - 2);
        if (at == 0)
            return best;
    }
}

const char *way_suffix_of(const char *host)
{
    size_t end = labels_end(host);
    return end == 0 ? NULL : host + suffix_start(host, end);
}

const char *way_suffix_site(const char *host)
{
    size_t end = labels_end(host);
    if (end == 0)
        return NULL;
    size_t suffix = suffix_start(host, end);
    return suffix == 0 ? NULL : host + label_start(host, suffix - 2);
}
