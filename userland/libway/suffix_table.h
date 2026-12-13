#ifndef WAY_SUFFIX_TABLE_H
#define WAY_SUFFIX_TABLE_H

// suffix_table.h — the shape of the public-suffix table, between the
// generator that writes it (userland/tools/psl_table.py, at build time,
// from libway/psl/public_suffix_list.dat) and suffix.c, which reads it.
// PUBLIC_SUFFIX.md § The table is the design.
//
// ONE ROW PER NAME, NOT PER RULE. A row's name is a rule's text with its
// `*.` or `!` taken off, and its kinds say which rules the list writes on
// that name: `com` is a PLAIN row, `*.ck` a WILDCARD row named `ck`,
// `!www.ck` an EXCEPTION row named `www.ck`. A name two rules share is one
// row carrying both kinds, so a host's candidate suffix is looked up once.
// Rows are in strictly ascending byte order of their names, which is what
// the binary search needs and what tools/test_way_suffix_host.sh checks.
//
// A name is ASCII: lower-case letters, digits, '-' and the dots between
// labels, with every label the list writes in another script turned into
// its A-label (`xn--` and the label's punycode), the form a host has when
// os64's URL parser hands it over (its host alphabet is ASCII).

#include <stdint.h>

#define WAY_SUFFIX_PLAIN     1u   // the name is a rule
#define WAY_SUFFIX_WILDCARD  2u   // `*.name` is a rule: any one label more is a suffix
#define WAY_SUFFIX_EXCEPTION 4u   // `!name` is a rule: the name less its leftmost label is
#define WAY_SUFFIX_KIND_BITS 3

// A row packs the offset of its name in way_suffix_names (NUL-terminated
// there) above its kinds.
#define WAY_SUFFIX_ROW(at, kinds) (((uint32_t)(at) << WAY_SUFFIX_KIND_BITS) | (uint32_t)(kinds))

extern const char way_suffix_names[];
extern const uint32_t way_suffix_rows[];
extern const uint32_t way_suffix_row_count;

static inline const char *way_suffix_row_name(uint32_t row)
{
    return way_suffix_names + (row >> WAY_SUFFIX_KIND_BITS);
}

static inline uint32_t way_suffix_row_kinds(uint32_t row)
{
    return row & ((1u << WAY_SUFFIX_KIND_BITS) - 1u);
}

#endif
