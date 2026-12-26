#ifndef WAY_FRAME_POLICY_H
#define WAY_FRAME_POLICY_H

// Whether a frame may load, and whether what arrived for it may be framed
// (IFRAME.md § The Page tree, Load). Four questions, asked by the browser
// at three moments of a frame's navigation:
//
//   before it starts      way_frame_bounds    is there room in the tree?
//                         way_frame_address   what the address is: no
//                                             fetch, a fetch, or refused
//   before each hop       way_frame_mixed     Mixed Content § 4.4
//   at the final head     way_frame_framing   HTML § 7.7 X-Frame-Options and
//                                             CSP § 6.4.2 frame-ancestors
//
// libway's way_open asks the last two itself for a leg that carries a
// frame (way/way.h, way_frame_load_t), on the thread that runs the load.
//
// PURE, as way/origin.h is: no I/O, no clock, no globals.
// None allocates. way_frame_bounds and way_frame_framing read their inputs
// in place; way_frame_mixed asks way_url_trustworthy, which parses the
// address once; way_frame_address parses addresses onto the stack (two
// os64_url_t, about 17 KB).
//
// THE ANCESTOR CHAIN is an array of origins, NEAREST FIRST: the origin of
// the document holding the frame's element, then that document's own
// container document's, and so on; the top-level page's is last. A frame
// directly in a page has a chain of one. Each is the document's committed
// origin (IFRAME.md § Origin is document state), opaque ones included. A
// chain of length 0 is no frame at all: way_frame_mixed and
// way_frame_framing, the judgements that take a chain, answer ALLOWED for
// it, as HTML's and CSP's checks do for a navigable that is not a child.
// way_frame_address also takes the chain's addresses, in the same order.
//
// tools/test_frame_policy_host.sh drives every rule from a table of cases
// beside the specifications' sections.

#include <stddef.h>

#include "way/origin.h"

#pragma GCC visibility push(default)

// ── The answer ──────────────────────────────────────────────────────────

// ALLOWED; one of way_frame_address's answers that load without a fetch
// (BLANK, SRCDOC, LOCAL, DATA, BLOB) or load nothing (JAVASCRIPT); or the
// rule that refuses.
// The record's lines are the caller's: the server's refusals (the XFO,
// ANCESTORS and UNREADABLE reasons), the address's and the bounds' are
// different lines there.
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
    WAY_FRAME_BLANK,            // no fetch: the frame's document is about:blank
    WAY_FRAME_SRCDOC,           // no fetch: an about:srcdoc address, a srcdoc document of no bytes
    WAY_FRAME_JAVASCRIPT,       // a javascript: address: no fetch; the code is the frame's document's to run
    WAY_FRAME_LOCAL,            // a file: address no web page frames: the local reader's, no fetch
    WAY_FRAME_LOCAL_REFUSED,    // a file: address under a web page (an http or https document of the chain)
    WAY_FRAME_RECURSION,        // the address, fragment apart, is that of a document of the chain
    WAY_FRAME_UNSUPPORTED,      // no scheme, a scheme no navigation takes, or about: but about:blank and about:srcdoc
    WAY_FRAME_DATA,             // no fetch: a data: address, its bytes read from the address itself
    WAY_FRAME_BLOB,             // no fetch: a blob: address, its bytes a blob URL entry's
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

// ── The address ─────────────────────────────────────────────────────────

// What a frame's address asks for, before anything is fetched: HTML's
// "shared attribute processing steps for iframe and frame elements", and
// this browser's own list of the schemes a frame may name, which is the
// list its page navigations take (libway's way_judge, and yonder's local
// reader for a file following a file).
//
// `url` is the frame's `src` resolved against its document's base URL, or
// NULL or "" when there is nothing to resolve: no `src`, an empty one, or
// one that does not parse, each of which HTML takes as about:blank.
// `urls` and `ancestors` are the chain's addresses and origins, nearest
// first, `n` of each; a NULL address, or a NULL `urls`, is compared with
// nothing and is no local page's.
//
// In this order:
//   - nothing to resolve, or an address that matches about:blank (scheme
//     about, path "blank", any query or fragment): BLANK, no fetch.
//   - an address that matches about:srcdoc (scheme about, path "srcdoc",
//     any query or fragment): SRCDOC, no fetch. A frame's own `srcdoc` is
//     the browser's to read before it asks here; an address that names
//     about:srcdoc is what other browsers show as an empty srcdoc
//     document, its creator's origin and base. Asked before the recursion
//     test, since a frame in a srcdoc document has about:srcdoc in its
//     chain.
//   - an address equal to one of the chain's, each without its fragment
//     (HTML's recursion check: `src="#"` resolves to the page itself, and
//     the depth bound alone would fetch the page once a level): RECURSION,
//     no navigation at all. Two addresses os64_url_parse takes (each a
//     scheme://host one) are compared as parsed: scheme, host in any case,
//     the port each reaches (a default port spelled or not), and the path
//     with its query, byte for byte; `src="?"` is another address, its
//     query empty where the page's is absent. Any other pair is compared
//     as spelled. It is asked after BLANK, where HTML asks it before: an
//     about:blank frame fetches nothing, so it cannot recurse, and other
//     browsers nest about:blank frames.
//   - javascript: JAVASCRIPT. HTML would run the script in the frame;
//     this browser runs none from an address and fetches nothing, and the
//     frame keeps the document it has.
//   - data: DATA, and blob: BLOB, under any chain (a web page's, a
//     file's, an opaque or a sandboxed document's): each is read from
//     memory with no request, the data: address's own bytes or the blob
//     URL entry its address names, so mixed content has nothing to judge,
//     and both schemes are potentially trustworthy. A top-level page's
//     navigation to either is way_judge's, not this.
//   - file: LOCAL when every document of the chain is positively local,
//     its address given and a file's and its origin no web page's (http
//     or https): a local page may frame a local file, as it may follow a
//     link to one, and with no chain (`n` 0) there is no web page above
//     it. Any other chain is LOCAL_REFUSED: a NULL address or a NULL
//     `urls` among them, and an about:blank document whatever its origin.
//   - http and https: ALLOWED, a fetch, which way_frame_mixed and
//     way_frame_framing judge on its way.
//   - anything else, about: but about:blank and about:srcdoc among it:
//     UNSUPPORTED, the frame failing as a page navigation to the address
//     fails.
way_frame_verdict_t way_frame_address(const char *url, const char *const *urls,
                                      const way_origin_t *ancestors, size_t n);

// ── Mixed content ───────────────────────────────────────────────────────

// Mixed Content § 4.4 for a hop of a frame's navigation to `url`, the first
// request and each redirect's target alike: MIXED when `url` is not
// potentially trustworthy (way_url_trustworthy) and a document of the
// chain prohibits mixed content (§ 4.3: the embedding document or any of
// its ancestors), or `prohibited` says one does that its origin in the
// chain cannot: an opaque origin made for an https document, which the
// caller knows. A frame is blockable content (§ 3.2), so the answer is a
// refusal, never an upgrade. An address that cannot be parsed, or whose
// parse runs out of memory, is not trustworthy.
//
// Which document prohibits is way_origin_prohibits_mixed's answer, the
// one a sub-resource gets too: an https document. § 4.3 also counts any
// potentially trustworthy origin, a loopback http page among them; libway
// does not, for frames and sub-resources alike.
way_frame_verdict_t way_frame_mixed(const char *url, const way_origin_t *ancestors, size_t n, bool prohibited);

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
