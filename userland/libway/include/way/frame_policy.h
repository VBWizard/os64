#ifndef WAY_FRAME_POLICY_H
#define WAY_FRAME_POLICY_H

// Whether a frame may load, and whether what arrived for it may be framed
// (IFRAME.md § The Page tree, Load). Three questions, asked by the browser
// at three moments of a frame's navigation:
//
//   before it starts      way_frame_bounds    is there room in the tree?
//   before each hop       way_frame_mixed     Mixed Content § 4.4
//   at the final head     way_frame_framing   HTML § 7.7 X-Frame-Options and
//                                             CSP § 6.4.2 frame-ancestors
//
// PURE, as way/origin.h is: no I/O, no clock, no globals.
// way_frame_bounds and way_frame_framing read their inputs in place and
// allocate nothing; way_frame_mixed asks way_url_trustworthy, which parses
// the address once.
//
// THE ANCESTOR CHAIN is an array of origins, NEAREST FIRST: the origin of
// the document holding the frame's element, then that document's own
// container document's, and so on; the top-level page's is last. A frame
// directly in a page has a chain of one. Each is the document's committed
// origin (IFRAME.md § Origin is document state), opaque ones included. A
// chain of length 0 is no frame at all: way_frame_mixed and
// way_frame_framing, the judgements that take a chain, answer ALLOWED for
// it, as HTML's and CSP's checks do for a navigable that is not a child.
//
// tools/test_frame_policy_host.sh drives every rule from a table of cases
// beside the specifications' sections.

#include <stddef.h>

#include "way/origin.h"

#pragma GCC visibility push(default)

// ── The answer ──────────────────────────────────────────────────────────

// ALLOWED, or the rule that refuses. The record's FAILED lines are the
// caller's: the server's refusals (the XFO, ANCESTORS and UNREADABLE
// reasons) and the bounds' are different lines there.
typedef enum {
    WAY_FRAME_ALLOWED = 0,
    WAY_FRAME_TOO_DEEP,         // the chain is longer than WAY_FRAME_DEPTH_MAX
    WAY_FRAME_TOO_MANY,         // the tree holds WAY_FRAME_TREE_MAX frames already
    WAY_FRAME_MIXED,            // an address not potentially trustworthy under an https document
    WAY_FRAME_XFO_DENY,         // X-Frame-Options: DENY
    WAY_FRAME_XFO_SAMEORIGIN,   // SAMEORIGIN, and a document of the chain is of another origin
    WAY_FRAME_XFO_CONFLICT,     // values that differ, one of them DENY, SAMEORIGIN or ALLOWALL
    WAY_FRAME_ANCESTORS,        // an enforced policy's frame-ancestors matched not every document of the chain
    WAY_FRAME_UNREADABLE,       // a framing line too long to read, or a block not walkable to its end
} way_frame_verdict_t;

// The verdict's name, lowercase words joined by '-' ("too-many",
// "x-frame-options-deny", "frame-ancestors"...), for a record line or a
// log; "unknown" for a value that is no verdict.
const char *way_frame_verdict_name(way_frame_verdict_t verdict);

// ── The bounds ──────────────────────────────────────────────────────────

// A page that frames itself would recurse without end, and a page of
// frames makes a document each; these bound both, beside the allocation
// budgets (IFRAME.md § Risks named, the bound).
#define WAY_FRAME_DEPTH_MAX 8       // the longest ancestor chain a frame may have
#define WAY_FRAME_TREE_MAX  64      // the most frames one top-level page's tree holds

// Whether a frame whose ancestor chain is `depth` long may be one more
// frame in a tree that holds `frames` now, the frame judged not counted.
// The caller counts the frames that have a Page in the top-level page's
// tree at this moment: initial about:blank, loading and loaded ones, and a
// departing one until its cleanup has run. A frame that departed and was
// cleaned up is not counted; what its retained memory costs is bounded
// elsewhere. TOO_DEEP when the depth is over, else TOO_MANY when the tree
// is full.
way_frame_verdict_t way_frame_bounds(size_t depth, size_t frames);

// ── Mixed content ───────────────────────────────────────────────────────

// Mixed Content § 4.4 for a hop of a frame's navigation to `url`, the first
// request and each redirect's target alike: MIXED when `url` is not
// potentially trustworthy (way_url_trustworthy) and a document of the
// chain prohibits mixed content (§ 4.3: the embedding document or any of
// its ancestors). A frame is blockable content (§ 3.2), so the answer is a
// refusal, never an upgrade. An address that cannot be parsed, or whose
// parse runs out of memory, is not trustworthy.
//
// Which document prohibits is way_origin_prohibits_mixed's answer, the
// one a sub-resource gets too: an https document. § 4.3 also counts any
// potentially trustworthy origin, a loopback http page among them; libway
// does not, for frames and sub-resources alike.
way_frame_verdict_t way_frame_mixed(const char *url, const way_origin_t *ancestors, size_t n);

// ── May it be framed ────────────────────────────────────────────────────

// HTML § 7.7's "check a navigation response's adherence to X-Frame-Options"
// and CSP § 6.4.2.1's frame-ancestors navigation response check, for the
// final response to a frame's http(s) navigation. (A local URL, about:,
// blob: or data:, has no response to judge: CSP § 6.4.2.1 allows it before
// reading anything, and the browser does not ask.)
//
// `resp` is the response's header block in wire order and the names of
// lines too long to read (way_response_t; its status is unread). `frame` is
// the origin of the response's URL: 'self' for its policies (CSP § 2.2.2's
// self-origin) and the destination origin SAMEORIGIN compares (HTML).
//
// The ENFORCED policies are every Content-Security-Policy line, each split
// at its commas into policies; Content-Security-Policy-Report-Only enforces
// nothing and is not read. Every enforced policy holding a frame-ancestors
// directive must match every document of the chain, or ANCESTORS. When one
// holds it, X-Frame-Options is not read at all (CSP § 6.4.2.2, HTML's step
// 2). Otherwise X-Frame-Options decides: DENY, SAMEORIGIN against every
// document of the chain, a conflict of values, or nothing.
//
// EACH POLICY IS PARSED ALONE, and a malformed directive costs only
// itself, as Chromium parses. The specification's "extract header list
// values" (Fetch § 2.2.2) instead fails the whole extraction when any line
// breaks the header's grammar, and CSP § 2.2.2 then reads no policy at
// all: one stray byte in a script-src would drop every frame-ancestors and
// allow the framing. That reading is not taken.
//
// A source with a path matches only when the path is empty or "/": the
// URL CSP § 6.4.2.1 matches is made from the ancestor's origin, so its
// path is "/". An opaque ancestor matches nothing, `*` and 'self'
// included: its serialization, "null", is no URL. An ancestor whose host
// is an IP address is matched as Chromium matches it (§ 6.7.2.10 matches
// only a domain): by a host source naming that address, or by `*` as the
// whole host, under the scheme and port rules of any host source; `*.x`
// never matches an address.
//
// What the block does not let it read refuses with UNREADABLE, since the
// unread text may forbid the framing, and it is said per header:
//   - an unread Content-Security-Policy line (named in `resp->omitted`),
//     or a block whose lines cannot be walked to `headers_len` (a line
//     not `Name: value` and CRLF stops the walk, and what follows is
//     unread): UNREADABLE unless a frame-ancestors already read refuses.
//     An unread policy may hold frame-ancestors, which would leave
//     X-Frame-Options unread too, so a readable X-Frame-Options refusal
//     does not stand against it.
//   - an unread X-Frame-Options line, when X-Frame-Options is read at all:
//     UNREADABLE unless the X-Frame-Options lines that were read refuse.
// An unread report-only line is ignored.
//
// A policy delivered in a <meta> element is never an input here: the block
// is the response's, and CSP § 6.4.2 ignores frame-ancestors in a meta
// policy.
way_frame_verdict_t way_frame_framing(const way_response_t *resp, const way_origin_t *frame,
                                      const way_origin_t *ancestors, size_t n);

#pragma GCC visibility pop

#endif
