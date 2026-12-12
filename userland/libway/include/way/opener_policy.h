#ifndef WAY_OPENER_POLICY_H
#define WAY_OPENER_POLICY_H

// THE OPENER POLICY (Cross-Origin-Opener-Policy, HTML § 7.1.3;
// WINDOW_OPEN.md § 6): what a top-level document's response says about
// the windows that opened it and that it opens, and whether a navigation
// cuts its window off from them. A face asks three questions:
//
//   at the final head      way_coop_of        the response's policy
//   at a window's open     way_coop_initial   the first, blank document's
//   at a commit            way_coop_switch    whether the window's links go
//
// libway's way_open asks the first for every load, through the heard
// lines (way_coop_hear), and puts the answer in way_head_t's
// opener_policy; a frame's is never used.
//
// PURE, as way/origin.h is: no I/O, no clock, no globals, no allocation.
// Every value is read in place. tools/test_opener_policy_host.sh drives each
// rule from a table beside HTML's steps, and the captured answers of two
// browsers as data.

#include <stdbool.h>
#include <stddef.h>

#include "way/origin.h"

#pragma GCC visibility push(default)

// The four values the header can set (HTML's "same-origin-plus-COEP" needs
// an embedder policy, which yonder does not read: WINDOW_OPEN.md § 9).
typedef enum {
    WAY_COOP_UNSAFE_NONE = 0,
    WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS,
    WAY_COOP_SAME_ORIGIN,
    WAY_COOP_NOOPENER_ALLOW_POPUPS,
    WAY_COOPS,
} way_coop_t;

// The header's spelling of `coop`; "?" past the four.
const char *way_coop_name(way_coop_t coop);

// A response's policy (HTML's "obtain a cross-origin opener policy"), from
// its Cross-Origin-Opener-Policy lines in `resp` (way_response_t's block
// and omitted names; its status is not read), for a response whose final
// address is `url`. UNSAFE_NONE when `url` is not potentially trustworthy
// (way_url_trustworthy), when there is no line, when a line was too long to
// read (named in `omitted`), and when the value is not one of the four as a
// structured field's token (RFC 9651 § 4.2: one item, a token, its
// parameters read and ignored, case significant). Two lines are one value
// joined by ", ", which is no item, so they are UNSAFE_NONE too.
way_coop_t way_coop_of(const way_response_t *resp, const char *url);

// ONE HEAD'S LINES AS THEY ARE HEARD, for a load that sees each header as
// it arrives and keeps no block: the last value whole, how many lines came,
// and whether one was too long to read. A value longer than
// WAY_COOP_VALUE_MAX counts as too long, and reads as unsafe-none, as an
// unread line does; the longest of the four is 24 bytes, so only a value
// with long parameters is affected.
#define WAY_COOP_VALUE_MAX 256
typedef struct {
    char value[WAY_COOP_VALUE_MAX];
    size_t len;
    uint32_t lines;
    bool unread;
} way_coop_heard_t;

// Hears one header line. Lines with any other name are passed over.
// `value` NULL means the line was too long to read.
void way_coop_hear(way_coop_heard_t *heard, const char *name, size_t name_len, const char *value,
                   size_t value_len);
// The policy of the lines heard, for a response whose final address is
// `url`: way_coop_of's judgement of the same lines.
way_coop_t way_coop_of_heard(const way_coop_heard_t *heard, const char *url);

// The policy a new window's first document, the initial about:blank one,
// starts from (HTML "creating a new browsing context and document" step
// 22.3): the creator's top-level document's policy `top`, when the creator
// document's origin is same origin with its top-level document's origin;
// UNSAFE_NONE otherwise (a cross-origin frame opened it). The document's
// origin is the creator's.
way_coop_t way_coop_initial(way_coop_t top, const way_origin_t *creator, const way_origin_t *top_origin);

// A top-level document as the check reads it: its policy, its origin, and
// whether it is still the initial about:blank a new window began with.
typedef struct {
    way_coop_t coop;
    way_origin_t origin;
    bool initial_blank;
} way_coop_doc_t;

// Whether a navigation of `doc`'s window to a response with policy
// `response` from `response_origin` puts the new document in a browsing
// context group of its own (HTML "check if COOP values require a browsing
// context group switch", and its popup variant while `doc` is the initial
// about:blank). True: the face cuts every link the window has.
bool way_coop_switch(const way_coop_doc_t *doc, way_coop_t response, const way_origin_t *response_origin);

#pragma GCC visibility pop

#endif
