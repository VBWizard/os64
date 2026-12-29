#ifndef WAY_ORIGIN_H
#define WAY_ORIGIN_H

// Origins and the CORS protocol (MODERN_WEB.md § Slice 2, the origins and
// CORS part; the Fetch Standard, sections cited at each rule): what a page
// may ask of another origin, and what of the answer it may see; and what
// every request says about who is asking (Fetch Metadata, below).
//
// PURE. Nothing here dials, reads a clock or knows libfetch's types: a URL,
// a request's bookkeeping and a response's headers in, a verdict out, so
// tools/test_way_origin_host.sh drives every rule with no network. The fetch
// job (yonder/fetch_job.c) asks these questions hop by hop and does the I/O;
// libdom asks the header questions when a page builds a request; load.c
// asks who-is-asking's for a navigation and a face's own fetches. Each rule
// is ONE function, so a ruling changes one place.
//
// A HEADER BLOCK is "Name: value\r\n" lines, in order, NUL-free: the shape
// libfetch's extra_headers already takes. A name is a token and a value
// holds no CR, LF or NUL and does not begin or end with a space or tab
// (way_header_value_ok), so a line can only be read one way.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "os64/url.h"

#pragma GCC visibility push(default)

// ── Origins (HTML § origin; URL § origin) ──────────────────────────────

// "scheme://host:port" at its longest.
#define WAY_ORIGIN_TEXT_MAX (OS64_URL_SCHEME_MAX + OS64_URL_HOST_MAX + 16)

// A TUPLE (scheme, host, port) or OPAQUE. An opaque origin is the same
// origin as itself and nothing else, so it carries an identity: two opaque
// origins are the same when both have the same NON-ZERO `id`. Zero is an
// origin equal to nothing at all, the answer for a URL that is not a page's.
// `file` marks an opaque origin made from a file: URL, and an origin copied
// from one: other browsers give a file document's opaque origin storage
// that they refuse every other opaque origin, and an about:blank frame of a
// file document inherits the origin, so the mark travels with the value
// rather than with an address. It decides no comparison and no
// serialization: two opaque origins are still the same by `id` alone.
typedef struct {
    bool opaque;
    bool file;                              // opaque only: made from a file: URL
    uint64_t id;
    char scheme[OS64_URL_SCHEME_MAX];       // lowercased
    char host[OS64_URL_HOST_MAX];           // lowercased
    uint16_t port;                          // the effective port: the scheme's default filled in
} way_origin_t;

// The origin of `url`: a tuple for the special schemes but file (ftp, http,
// https, ws, wss), a blob: URL's inner http(s) origin, else opaque with
// identity `opaque_id` (0 for "equal to nothing"), marked `file` for a
// file: URL. Out of memory reads as opaque, the answer that grants nothing,
// and is the one false answer, for a caller that must tell it from an
// address that has no tuple origin.
bool way_origin_of(const char *url, uint64_t opaque_id, way_origin_t *out);
// The same, for an address already parsed (libfetch hands a hop's so).
void way_origin_of_url(const os64_url_t *url, uint64_t opaque_id, way_origin_t *out);
bool way_origin_same(const way_origin_t *a, const way_origin_t *b);
// HTML § same site, ports aside: two opaque origins when they are the same
// origin; two tuples when their schemes are the same and their hosts are
// the same or have the same registrable domain by the public-suffix list
// (way/suffix.h). So www.a.test and static.a.test are one site, and
// a.example.co.uk and b.example.co.uk are one, but example.co.uk and
// other.co.uk are two, as are two names under one hosting service's
// listed suffix. An IP literal, and a host that is itself a public
// suffix, are each a site alone.
bool way_origin_same_site(const way_origin_t *a, const way_origin_t *b);
// "null" for an opaque origin; "scheme://host" with ":port" only when it is
// not the scheme's default. False when it does not fit in `cap`.
bool way_origin_serialize(const way_origin_t *o, char *out, size_t cap);
// Whether `url` names a file on this machine that a document (or a worker)
// of origin `asker` may not reach: a file is for an asker whose origin is
// itself a file's (`file`), so a page from the network reaches none, nor
// does a sandboxed or a data: document, whoever made it, while an
// about:blank or srcdoc document has its creator's origin and its answer.
// This is what keeps a page from running, showing or measuring what is on
// the disk: whatever reads a file for a page asks it, of the address it is
// about to open. An unknown asker (NULL) is refused; an address of any
// other scheme is not this rule's to refuse.
bool way_file_refused(const way_origin_t *asker, const char *url);
// Whether anybody filled `o` in: way_origin_of leaves no origin all zeros,
// so one that is was forgotten by its maker. way_file_refused refuses it as
// it refuses a page from the network, which does not say that it was
// forgotten; this does.
bool way_origin_named(const way_origin_t *o);
// The default port of a special scheme with a host (ftp, http, https, ws,
// wss); 0 for any other scheme. A tuple origin's port equal to it is the
// port a URL leaves out.
uint16_t way_scheme_default_port(const char *scheme);
// Whether a host as os64's URL parser writes one is an IP address rather
// than a domain: dotted digits, or a colon (an IPv6 literal, brackets off).
bool way_host_is_ip(const char *host);

// Whether a page of this origin may not fetch plain http (Mixed Content
// § 4.3 "prohibits mixed security contexts"): its origin is https.
bool way_origin_prohibits_mixed(const way_origin_t *page);
// Whether `url` is potentially trustworthy (Secure Contexts' "Is url
// potentially trustworthy?"): about:blank and about:srcdoc, https, wss,
// data:, or an http host in 127.0.0.0/8 written as four decimal parts. The
// NAME localhost is not, since os64 cannot promise it resolves to
// loopback. The browser's one judgement of it: whatever asks whether an
// address is trustworthy asks here, and keeps no copy. (A fetch of
// about:blank is not mixed content, as Mixed Content says; the main fetch
// refuses it all the same, as it refuses every scheme but http(s) and
// data:.)
bool way_url_trustworthy(const char *url);
// The same judgement of a tuple origin (Secure Contexts' "Is origin
// potentially trustworthy?"): https, wss, or a loopback host written as
// way_url_trustworthy reads one. An opaque origin is not.
bool way_origin_trustworthy(const way_origin_t *o);
// Whether a fetch of `url` from `page` is blocked as mixed content: the page
// prohibits it and the URL is not potentially trustworthy.
bool way_mixed_blocked(const way_origin_t *page, const char *url);
// Fetch § 2.9: an http(s) URL on a port the standard blocks, or one whose
// port cannot be read at all.
bool way_port_bad(const char *url);

// ── Methods (Fetch § 2.2.1) ─────────────────────────────────────────────

#define WAY_METHOD_MAX 64

bool way_method_ok(const char *method, size_t len);         // a token
bool way_method_forbidden(const char *method, size_t len);  // CONNECT, TRACE, TRACK
bool way_method_safelisted(const char *method);             // GET, HEAD, POST, case-sensitive
// Upper-cases DELETE, GET, HEAD, OPTIONS, POST and PUT in place, matched
// without case; every other method keeps its spelling.
void way_method_normalize(char *method);

// ── Headers (Fetch § 2.2.2) ─────────────────────────────────────────────

bool way_header_name_ok(const char *name, size_t len);      // a token
// A header value: no NUL, CR or LF, no leading or trailing space or tab.
bool way_header_value_ok(const char *value, size_t len);
// The span of `value` with HTTP white space (space, tab, CR, LF) taken off
// both ends: § 2.2.2 "normalize".
void way_header_value_normalize(const char **value, size_t *len);

bool way_header_forbidden_request(const char *name, size_t nlen, const char *value, size_t vlen);
bool way_header_forbidden_response(const char *name, size_t nlen);
bool way_header_cors_safelisted(const char *name, size_t nlen, const char *value, size_t vlen);
bool way_header_no_cors_safelisted(const char *name, size_t nlen, const char *value, size_t vlen);
bool way_header_no_cors_safelisted_name(const char *name, size_t nlen);
bool way_header_privileged_no_cors(const char *name, size_t nlen);  // Range
bool way_header_request_body(const char *name, size_t nlen);        // Content-{Encoding,Language,Location,Type}
bool way_header_non_wildcard(const char *name, size_t nlen);        // Authorization

// One line of a header block, read in place.
typedef struct {
    const char *name, *value;
    size_t name_len, value_len;
} way_header_t;

// The line at `*at` of `block` (`len` bytes), and `*at` moved past it.
// False at the end, or at a line that is not "Name: value\r\n".
bool way_header_next(const char *block, size_t len, size_t *at, way_header_t *h);

// The CORS-unsafe request-header names of an author header block, lowercased,
// deduplicated, sorted bytewise and joined by "," (§ 4.8's spelling), into
// `out` (NULL counts them). The count of names; -1 when they do not fit in
// `cap`, or memory ran out, which a caller reads as "there are some".
int32_t way_cors_unsafe_names(const char *block, size_t len, char *out, size_t cap);

// The most elements a response's Access-Control-Allow-Methods, -Allow-
// Headers or -Expose-Headers is read for; a longer list is judged as one
// that does not parse (no grant, nothing exposed).
#define WAY_CORS_LIST_MAX 1024

// ── MIME types (MIME Sniffing § 4.4, the strict parser) ────────────────

#define WAY_MIME_ESSENCE_MAX 128
#define WAY_MIME_CHARSET_MAX 64

// `value` parsed as a MIME type: its essence ("type/subtype", lowercased)
// and its charset parameter (as written, "" when none or too long to keep).
// False when it is not a MIME type, or its essence does not fit.
bool way_mime_parse(const char *value, size_t len, char *essence, size_t ecap, char *charset,
                    size_t ccap);

// MIME Sniffing's "HTTP quoted-string token code point", as a byte: tab, the
// printable ASCII range, and the bytes a header's isomorphic decoding makes
// U+0080..FF. A parameter value is made of them, and every other byte of a
// MIME type this library serializes is printable ASCII.
bool way_mime_quoted_byte(unsigned char c);

// Fetch § 2.2.2 "extract a MIME type" over a Content-Type's combined value
// (its lines joined with ", "): split as "get, decode, and split" splits,
// so a comma in a quoted value is the value's; each part that parses and
// is not */* replaces the type, a new essence resetting the charset and
// the same essence keeping the earlier charset when it names none. The
// result's essence and charset ("" for none, as way_mime_parse gives it).
// False when no part is a MIME type.
bool way_mime_extract(const char *value, size_t len, char *essence, size_t ecap, char *charset, size_t ccap);
// way_mime_extract over a header block's Content-Type lines; both are "" for
// a block with none, or none that is a MIME type. False only when there was
// no memory to join them.
bool way_mime_of_headers(const char *headers, size_t len, char *essence, size_t ecap, char *charset, size_t ccap);
// The same algorithm's MIME type serialized whole (way_mime_serialize's
// rules), every parameter of the part it chose kept, a carried charset
// added: what blob() types a Blob and where formData() finds a boundary.
// False when no part is a MIME type or the result does not fit.
bool way_mime_extract_serialized(const char *value, size_t len, char *out, size_t cap);

// `value` parsed as a MIME type and serialized (MIME Sniffing § 4.6): the
// essence, then every parameter that parses, the first of each name, its
// name lowercased, its value quoted unless it is a token. False when it is
// not a MIME type, it is longer than WAY_MIME_SERIALIZE_IN_MAX, or the
// result does not fit `cap` (WAY_MIME_SERIALIZED_MAX always does).
#define WAY_MIME_SERIALIZE_IN_MAX 512
#define WAY_MIME_SERIALIZED_MAX (WAY_MIME_ESSENCE_MAX + 2 * WAY_MIME_SERIALIZE_IN_MAX + 16)
bool way_mime_serialize(const char *value, size_t len, char *out, size_t cap);
// The same, with the charset parameter's value replaced by `charset` where
// the type has one (XHR's send(): "set contentTypeRecord's
// parameters["charset"] to "UTF-8"", then serialize); a type without one is
// serialized as it is.
bool way_mime_serialize_charset(const char *value, size_t len, const char *charset, char *out, size_t cap);

// ── A request, hop by hop (Fetch § 4.1 main fetch) ─────────────────────

typedef enum { WAY_MODE_CORS = 0, WAY_MODE_SAME_ORIGIN, WAY_MODE_NO_CORS } way_mode_t;
typedef enum { WAY_CREDENTIALS_SAME_ORIGIN = 0, WAY_CREDENTIALS_OMIT, WAY_CREDENTIALS_INCLUDE } way_credentials_t;
typedef enum { WAY_REDIRECT_FOLLOW = 0, WAY_REDIRECT_ERROR, WAY_REDIRECT_MANUAL } way_redirect_t;
typedef enum { WAY_TAINT_BASIC = 0, WAY_TAINT_CORS, WAY_TAINT_OPAQUE } way_tainting_t;
typedef enum { WAY_RTAINT_SAME_ORIGIN = 0, WAY_RTAINT_SAME_SITE, WAY_RTAINT_CROSS_SITE } way_rtaint_t;
// Referrer Policy § 3; the default is strict-origin-when-cross-origin.
typedef enum {
    WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN = 0, WAY_POLICY_NO_REFERRER,
    WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE, WAY_POLICY_SAME_ORIGIN, WAY_POLICY_ORIGIN,
    WAY_POLICY_STRICT_ORIGIN, WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN, WAY_POLICY_UNSAFE_URL,
    // No word: an element, a call or an answer that names none, which leaves
    // the document's in force (way_policy_or). Not a policy, and not the
    // default one, which a page may write out under a stricter document. A
    // request that still holds it is sent under the default.
    WAY_POLICY_UNSAID,
} way_policy_t;

// The policy a request goes under: `word`, or `document`'s when `word` is
// unsaid or no policy at all; the default when neither is one.
way_policy_t way_policy_or(way_policy_t word, way_policy_t document);

// A request's facts and the fetch's bookkeeping about it. The caller fills
// the first group and calls way_request_start; the rest is this file's.
typedef struct {
    way_origin_t origin;                    // the page's, made once with the page
    way_mode_t mode;
    way_credentials_t credentials;
    way_redirect_t redirect;
    way_policy_t policy;
    bool preflight_flag;                    // use-CORS-preflight (an XHR upload listener)
    char method[WAY_METHOD_MAX];            // normalized
    char *headers;                          // the author headers, a block the redirect
    size_t headers_len;                     //   steps edit in place
    bool body;                              // there is a request body
    bool prohibits_mixed;                   // the page's context prohibits mixed
                                            //   content where `origin` cannot say
                                            //   so (Mixed Content § 4.3): a
                                            //   document holding the page's is
                                            //   https, or `origin` is an opaque
                                            //   one made for an https document,
                                            //   which the caller knows
    bool names_origin;                      // a cors GET to the page's own host carries
                                            //   Origin too: an element's, as the
                                            //   agent sends it (way_identity_t's
                                            //   element_origin)
    bool post_names_origin;                 // a POST outside cors mode names the page's
                                            //   origin whatever `policy` says, as the agent
                                            //   sends it (way_identity_t's post_origin)

    way_tainting_t tainting;
    way_rtaint_t rtaint;
    bool left;                              // a redirect went off the origin asked,
                                            //   whatever way the hops since have gone
    way_origin_t current;                   // the origin of the URL list's last URL
    uint32_t urls;                          // the URL list's length
} way_request_t;

// The URL list begins with `url`. Tainting basic, redirect-taint same-origin.
void way_request_start(way_request_t *r, const char *url);

typedef enum {
    WAY_HOP_REFUSED = 0,    // a network error; `why` says which rule
    WAY_HOP_BASIC,          // same origin: no CORS
    WAY_HOP_DATA,           // a data: URL, answered without the wire
    WAY_HOP_OPAQUE,         // no-cors to another origin
    WAY_HOP_CORS,           // the CORS protocol
} way_hop_t;

typedef enum {
    WAY_REFUSE_NONE = 0,
    WAY_REFUSE_PORT,        // § 2.9
    WAY_REFUSE_MIXED,       // mixed content
    WAY_REFUSE_SAME_ORIGIN, // mode same-origin met another origin
    WAY_REFUSE_NO_CORS,     // mode no-cors with a redirect mode but follow
    WAY_REFUSE_SCHEME,      // not http, https or data
    WAY_REFUSE_URL,         // http(s), but an address os64's URL grammar refuses
} way_refusal_t;

const char *way_refusal_name(way_refusal_t why);

// Whether main fetch refuses `url` for `r` as mixed content, by its
// origin's word or its page's (prohibits_mixed): what a caller that answers
// before the request runs asks first.
bool way_request_mixed(const way_request_t *r, const char *url);
// Main fetch for the URL list's last URL, `url`: the response tainting it
// sets, or the rule that refuses it.
way_hop_t way_main_fetch(way_request_t *r, const char *url, way_refusal_t *why);

// § 4.1's preflight branch: a CORS hop whose request is not simple (the
// use-CORS-preflight flag, a method that is not safelisted, or a CORS-unsafe
// header). Whether one is SENT is the cache's question (way_preflight_needed).
bool way_preflight_capable(const way_request_t *r);

// § 4.6: whether this hop sends cookies and hears Set-Cookie.
bool way_credentials_included(const way_request_t *r);

// § 2.2.5 "serializing a request origin": the page's origin, or "null" once
// the redirect-taint is not same-origin.
bool way_request_origin(const way_request_t *r, char *out, size_t cap);

// § 3.2: the Origin header's value for a hop to `url`. False when the hop
// sends none (or it does not fit). The standard sends none with a GET or a
// HEAD to the page's own host; `names_origin` is the agent that does.
// Outside cors mode it is judged by the policy (`post_names_origin` is the
// agent whose is not), and is `null` once a redirect has left the origin
// asked (`left`): Chrome's rule, which says less than the standard's
// redirect-taint does (DIVERGENCES.md).
bool way_origin_header(const way_request_t *r, const char *url, char *out, size_t cap);

// Referrer Policy § 8.3: the Referer a request to `to` carries from the page
// at `page` under `policy`: the page's address without its fragment, its
// origin as an address ("https://a.test/"), or false for none. A page that
// is not http(s) is never named.
//
// A DOWNGRADE is a request from https to http, a loopback host's http
// included: the standard asks whether the target is potentially
// trustworthy, which loopback is, and Chrome 159 asks the scheme. An opaque
// `to` (an about:srcdoc, about:blank or data: document's own address, whose
// `document.referrer` is judged here) is a downgrade the same way.
bool way_referrer_for(way_policy_t policy, const char *page, const way_origin_t *to, char *out, size_t cap);

// The longest address a Referer carries (Referrer Policy § 8.3, step 7),
// its NUL aside: a longer one goes as its origin.
#define WAY_REFERER_BYTES 4096

// ONE FETCH'S REFERER, hop by hop (Fetch § 4.1 main fetch). Each hop is cut
// from what the hop before SENT, so an address once cut to its origin, or to
// nothing, stays so on the way home; and a redirect whose answer says a
// Referrer-Policy changes the policy of the hops after it.
typedef struct {
    way_policy_t asked;     // the policy the fetch was asked for under
    way_policy_t policy;    // the hop's
    way_policy_t heard;     // the word of the head last heard, WAY_POLICY_UNSAID for
                            //   none: when the fetch is over, its answer's own
    char from[WAY_REFERER_BYTES + 1];   // what the last hop sent, "" for nothing
} way_referer_t;

// Before the first hop: `page` asks, under `policy`.
void way_referer_start(way_referer_t *r, const char *page, way_policy_t policy);
// The Referer of the hop to `to`, "" for none. Asked again for the same
// hop, the answer is the same.
const char *way_referer_hop(way_referer_t *r, const way_origin_t *to);
// A line of a head: `value` NULL for one too long to read, which names an
// unknown policy and is taken for the one that sends nothing.
void way_referer_hear(way_referer_t *r, const char *name, size_t name_len, const char *value, size_t value_len);
// `document.referrer` of the document the fetch's last hop, to `to`,
// brings: what was sent, cut again under the policy asked with, since a
// redirect that loosens the policy loosens the wire's line and not this.
bool way_referer_told(const way_referer_t *r, const way_origin_t *to, char *out, size_t cap);

// Referrer Policy § 8.1, "parse a referrer policy from a Referrer-Policy
// header", over a response's header block: the last policy its lines name,
// words it does not know passed over, into `*policy`. False, and `*policy`
// left alone, when they name none.
bool way_policy_of_headers(const char *block, size_t len, way_policy_t *policy);
// The policy a word names (Referrer Policy § 3), in any case; false for any
// other word, the empty one among them.
bool way_policy_named(const char *word, size_t len, way_policy_t *policy);

// Who wrote a word in a page: the words from before the standard's are read
// in a `<meta name=referrer>` (never, default, always, origin-when-crossorigin)
// and, `never` alone, in the `referrerpolicy` of an img or an iframe
// (Chrome 159's table).
typedef enum {
    WAY_POLICY_WRITER_PLAIN = 0,    // way_policy_named's words
    WAY_POLICY_WRITER_META,
    WAY_POLICY_WRITER_PICTURE,      // an img, an iframe
} way_policy_writer_t;

// The policy the whole of `word` names, written by `who`, or
// WAY_POLICY_UNSAID.
way_policy_t way_policy_written(way_policy_writer_t who, const char *word);
// The word way_policy_named reads as `policy`, "" for WAY_POLICY_UNSAID.
const char *way_policy_name(way_policy_t policy);

// ── Who is asking, and for what ─────────────────────────────────────────
//
// A browser's request says more than its User-Agent. Some lines describe
// the REQUEST, and every browser computes them the same way: Fetch
// Metadata (the W3C's Fetch Metadata Request Headers: Sec-Fetch-Site,
// -Mode, -Dest and -User) and, on a navigation, Upgrade-Insecure-Requests.
// Those are computed here from facts the request holds. Other lines
// describe the BROWSER, whatever the request is for: the client
// hints and the Accept-Language a face's agent preset carries
// (way_identity_t), and the Priority it gives each kind of request, which
// is the browser's habit about the request. One call writes all of them,
// per hop, because most depend on where the hop goes: Fetch Metadata goes
// only to a potentially trustworthy URL, and so do the client hints, which
// are a secure-context feature and are left off a preflight and a
// worker's requests besides (way_identity_t.hints);
// Upgrade-Insecure-Requests, Accept-Language and Priority go everywhere.

// Sec-Fetch-Dest: what the response will be used as.
typedef enum {
    WAY_DEST_EMPTY = 0,     // fetch(), XMLHttpRequest, and every preflight
    WAY_DEST_DOCUMENT,      // a page's navigation: its mode is navigate
    WAY_DEST_SCRIPT,
    WAY_DEST_STYLE,
    WAY_DEST_IMAGE,
    WAY_DEST_FONT,
    WAY_DEST_AUDIO,         // an <audio> element's resource
    WAY_DEST_VIDEO,         // a <video> element's, whatever it holds
    WAY_DEST_IFRAME,        // a frame's navigation: its mode is navigate, as a page's
    WAY_DEST_WORKER,        // a dedicated worker's script: its mode is same-origin
    WAY_DEST_BEACON,        // navigator.sendBeacon's: empty to the server, asked with a priority of its own
    WAY_DEST_ICON,          // a page's icon: an image to the server, asked with a priority of its own
} way_dest_t;
// How many destinations there are: what a table indexed by one holds.
#define WAY_DESTS (WAY_DEST_ICON + 1)
// Whether `dest` is a navigation's: a page's or a frame's. Each is mode
// navigate, written in the navigation's order, and asks for an upgrade
// (Upgrade-Insecure-Requests).
static inline bool way_dest_navigates(way_dest_t dest)
{
    return dest == WAY_DEST_DOCUMENT || dest == WAY_DEST_IFRAME;
}

// Sec-Fetch-Site: the request's origin against every URL of its URL list
// so far, the furthest of them; NONE for a navigation the browser's own
// controls started, which stays NONE through its redirects. The order is
// the URL list's: a later URL moves the answer only rightward.
typedef enum {
    WAY_SITE_SAME_ORIGIN = 0,
    WAY_SITE_SAME_SITE,
    WAY_SITE_CROSS_SITE,
    WAY_SITE_NONE,
} way_site_t;

// How `b` stands to `a`: SAME_ORIGIN, else SAME_SITE where
// way_origin_same_site says so, else CROSS_SITE.
way_site_t way_origin_site(const way_origin_t *a, const way_origin_t *b);

// Who started a navigation, which decides its Sec-Fetch-Site and whether
// it carries Sec-Fetch-User.
typedef enum {
    // The browser's own controls: an address typed or given to it. Site
    // NONE (Fetch Metadata § 2.3: "explicitly caused by a user's
    // interaction with the user agent"), and a person's. Back, Forward and
    // Reload replay the entry's own asking instead (way_crumb_t.asked), and
    // are this only for an entry that kept none.
    WAY_BY_BROWSER = 0,
    // A person, on the page: a link followed, a form sent, another window
    // sent somewhere by their act. The page's site, and a person's.
    WAY_BY_PERSON,
    // The page itself: a refresh, a script. The page's site, and nobody's
    // in yonder: HTML gives a script's navigation the person's activation
    // when it runs inside their gesture (transient activation), which
    // yonder does not ask here, so it under-claims (DIVERGENCES).
    WAY_BY_PAGE,
} way_initiator_t;

// One request's facts, carried across its hops. Made by one of the two
// calls below, then stepped by way_metadata_hop at every hop before its
// lines are written.
typedef struct {
    way_origin_t origin;    // the request's: the page it is made from
    way_site_t site;
    way_dest_t dest;
    way_mode_t mode;        // unread for a navigation (way_dest_navigates), whose mode is navigate
    bool activation;        // a person started it: Sec-Fetch-User, on a navigation
    bool preflight;         // a CORS preflight: no client hints go with it
    // A worker's script made it (its fetch, its XMLHttpRequest, its
    // importScripts): no client hints go with it. It is who asks and not
    // the destination, which a page's own fetch and a worker's share; its
    // maker sets it after way_metadata_request.
    bool from_worker;
    // The browser's Reload, and a navigation that began as a form's POST,
    // whatever method a redirect has left it (way_open says which): on
    // either the preset's fresh_cache_control goes.
    bool reload, posted;
    // On a form's POST, it starts a window that has no opener, which its
    // maker sets. The order of its lines follows it (WAY_ORDER_BROWSER).
    bool unopened;
    // The referrer policy a page's navigation was asked for under, kept for
    // the browser's Reload, whose Referer names nothing: a form it sends
    // again names its document's Origin as the first sending did.
    way_policy_t policy;
} way_metadata_t;

// A navigation, started by `by` from the page whose origin is `from`
// (unread for WAY_BY_BROWSER).
void way_metadata_navigation(way_metadata_t *m, way_initiator_t by, const way_origin_t *from);
// A frame's navigation, started by the document whose origin is
// `initiator`: the frame's parent for its `src`, the frame's own document
// for its `location`. Its site is against the initiator and moves
// rightward through the redirects as a page navigation's does
// (way_metadata_hop); it carries no person's activation, so no
// Sec-Fetch-User.
void way_metadata_frame(way_metadata_t *m, const way_origin_t *initiator);
// A page's own request: a picture, a sheet, a script, a font, or a script's
// fetch, made from a page of origin `page`; or, once its maker has set
// `from_worker`, a worker's, from the worker's origin.
void way_metadata_request(way_metadata_t *m, const way_origin_t *page, way_dest_t dest,
                          way_mode_t mode);
// The preflight for the request `m` describes, as it stands: mode cors,
// destination empty to the server, its site the request's. A beacon's stays
// a beacon's, for the priority: Chrome 159 sends its preflight with the
// request's own, Firefox 161 with the empty destination's
// (way_identity_lines).
way_metadata_t way_metadata_preflight(const way_metadata_t *m);
// `to` joins the URL list: the site only moves away from same-origin.
// Asking again for the same `to` changes nothing, so a hop that is
// composed twice is described once.
void way_metadata_hop(way_metadata_t *m, const way_origin_t *to);
// The `Origin` a navigation's POST carries to `to`: way_origin_header's
// answer for the document `m` says asked, under `policy`, the referrer policy
// the navigation was asked under: a redirect's own word changes the hops'
// Referer and not this. `left`: a redirect has gone off the origin of the
// address asked for, whatever way this hop goes, and from there on it is
// `null`. Both are Chrome's rules for a navigation; Fetch judges each hop by
// its own policy, and its redirect-taint, a script's cors request's, still
// names the page on the first hop away (ORIGIN.md § 11). False when no document
// asked (site NONE): there is no origin to name.
bool way_navigation_origin(const way_metadata_t *m, way_policy_t policy, bool left, const way_origin_t *to,
                           char *out, size_t cap);

// The kinds of request a browser writes its lines in a different order for
// (WIRE.md § 2, as built): Chrome orders a navigation's one way and every
// request a page makes another, its preflight a third and a worker's
// script a fourth; Firefox orders a navigation, a no-cors request, a cors
// one and a preflight each its own. A navigation Chrome's own process
// starts, and not a page's, has a fifth: its Reload's, and the first of a
// window with no opener.
typedef enum {
    WAY_ORDER_NAVIGATE = 0,     // a navigation: a page's or a frame's
    WAY_ORDER_BROWSER,          // a navigation the browser itself starts, as above
    WAY_ORDER_NO_CORS,          // a picture, a sheet, a script, a font, a no-cors fetch
    WAY_ORDER_CORS,             // a cors or same-origin fetch
    WAY_ORDER_PREFLIGHT,        // a CORS preflight
    WAY_ORDER_WORKER,           // a worker's script
    WAY_ORDERS
} way_order_t;

// Which kind `m` is.
way_order_t way_order_of(const way_metadata_t *m);

// What a face's agent preset says beside its User-Agent, verbatim as that
// browser sends it, each line on the requests its member names. Any may be
// NULL; a typed agent has none of it.
struct os64_fetch_h2;

typedef struct {
    // The client hints, as whole "Name: value\r\n" lines in the browser's
    // order, sent only to a potentially trustworthy URL and never with a
    // preflight, a worker's script or a request a worker makes, as Chrome
    // sends them (WORKERS.md § Fetch).
    const char *hints;
    const char *language;   // Accept-Language's value, on every request
    // Priority's value (RFC 9218) for a request of each destination, NULL
    // for none: Firefox sends one on every request, by what it is for;
    // Chrome sends none over HTTP/1.1. It says how urgent the request is,
    // not what the browser can do, so a preset may say it truthfully.
    const char *priority[WAY_DESTS];
    // Cache-Control's value on the browser's Reload and on every hop of a
    // navigation that began as a form's POST, NULL for none: Chrome asks
    // every cache on the way to revalidate (max-age=0), Firefox adds
    // nothing.
    const char *fresh_cache_control;
    // Accept for a request of each destination, NULL for the caller's own
    // list: the browser's, LESS every type yonder cannot decode, since a
    // type in an Accept invites a body in it. A page's own Accept on a
    // fetch stands instead.
    const char *accept[WAY_DESTS];
    // The order of the request's lines after Host for each kind of request
    // (way_order_of), as libfetch takes one (os64_fetch_options_t.order):
    // the browser's, as captured. NULL: libfetch's own order, except that a
    // worker's script with no row of its own takes the cors row.
    const char *order[WAY_ORDERS];
    // `Connection: keep-alive` on every request, as the browser says it.
    bool keep_alive;
    // HTTP/2, as the browser speaks it (fetch/fetch.h, os64_fetch_h2_t):
    // what its connection says first, NULL for libfetch's own; each
    // destination's priority weight, 1 to 256, where the greeting states
    // one; and a Priority value it sends over HTTP/2 and not over
    // HTTP/1.1, NULL for none. A destination with no weight or value of its
    // own takes WAY_DEST_EMPTY's: the browser was not captured asking for
    // one (DEBTS.md).
    const struct os64_fetch_h2 *h2;
    uint32_t h2_weight[WAY_DESTS];
    const char *h2_priority[WAY_DESTS];
    // The client never spoke HTTP/2: every request offers HTTP/1.1 alone.
    bool http1;
    // An element's CORS request (a script, a style sheet, a picture), and
    // what a module imports, name the page's origin to the page's own host
    // (way_request_t's names_origin), where the Fetch standard names it to
    // another host alone. A script's fetch() and a media element's do not.
    bool element_origin;
    // A video's poster is asked for as its `crossorigin` says, where HTML
    // asks for one with no CORS whatever the word.
    bool poster_cors;
    // A script's POST outside cors mode names the page's origin whatever
    // the referrer policy says (way_request_t's post_names_origin), where
    // the standard says `null` under one that hides it.
    bool post_origin;
    // A document hears `unload` only where its Permissions-Policy gives it
    // the event (way/permissions_policy.h), where the standard names no
    // such feature and every document hears it.
    bool unload_asks;
} way_identity_t;

// The preset's order for a request `m` describes, NULL for none (`id` may
// be NULL).
const char *way_identity_order(const way_identity_t *id, const way_metadata_t *m);
// The preset's Accept for a request of `dest`, NULL for none (`id` may be
// NULL).
const char *way_identity_accept(const way_identity_t *id, way_dest_t dest);
// Whether the preset's elements name their page's origin to its own host in a
// CORS request (false for a NULL `id`).
bool way_identity_element_origin(const way_identity_t *id);
// Whether the preset asks for a video's poster as its `crossorigin` says
// (false for a NULL `id`).
bool way_identity_poster_cors(const way_identity_t *id);
// Whether the preset's scripts name their page's origin in a POST outside
// cors mode whatever the referrer policy (false for a NULL `id`).
bool way_identity_post_origin(const way_identity_t *id);
// Whether the preset's documents hear `unload` only where their
// Permissions-Policy gives it to them (false for a NULL `id`).
bool way_identity_unload_asks(const way_identity_t *id);
// Whether the preset says `Connection: keep-alive` (false for a NULL `id`).
bool way_identity_keep_alive(const way_identity_t *id);
// The preset's HTTP/2 half for a request of `dest`: its greeting (NULL for
// none), the request's weight (0 for none) and its HTTP/2-only Priority
// (NULL for none), and whether it speaks HTTP/1.1 alone. Any out may be
// NULL; a NULL `id` gives none of it.
void way_identity_h2(const way_identity_t *id, way_dest_t dest, const struct os64_fetch_h2 **greeting,
                     uint32_t *weight, const char **priority, bool *http1);

// The most a hop's identity lines may take: Chrome's longest (its Reload
// of a clicked link) is about 320 bytes, and the rest is room for a brand
// list that grows. libfetch's per-hop cap
// (OS64_FETCH_HOP_FIELDS_MAX) holds this much on top of a hop's Origin,
// Cookie and Referer lines (WAY_ORIGIN_LINE_MAX, and way/jar.h's
// WAY_COOKIE_LINE_MAX and WAY_REFERER_LINE_MAX).
#define WAY_IDENTITY_MAX 512
// An `Origin` line whole, its name and CRLF and all.
#define WAY_ORIGIN_LINE_MAX (WAY_ORIGIN_TEXT_MAX + 10)

// A hop to `to`'s lines, in this order: on a Reload (`m->reload`) or a
// navigation that began as a POST (`m->posted`) the preset's
// Cache-Control, on every hop; the client hints,
// Upgrade-Insecure-Requests (a navigation's, on every hop), Sec-Fetch-Site,
// -Mode, -User and -Dest (a trustworthy `to` only), Accept-Language, and
// the preset's Priority for the request's destination, on every hop. A
// line the request already holds, because a page set it (`given`, the
// WAY_GIVEN_ bits), is not written again: Fetch appends the browser's
// Accept-Language only when there is none, and a second Priority would be
// a duplicate libfetch refuses. `id` may be NULL. False when they do not
// fit in `cap`, with `out` empty.
#define WAY_GIVEN_LANGUAGE 0x1u
#define WAY_GIVEN_PRIORITY 0x2u
bool way_identity_lines(const way_identity_t *id, const way_metadata_t *m, const way_origin_t *to,
                        unsigned given, char *out, size_t cap);

// ── The Chrome agent ────────────────────────────────────────────────────
//
// THE ONE QUESTION "is this the Chrome agent?" (CHROME_LIKE.md § 4): an
// agent is Chrome's when it holds `Chrome/` followed by a major version
// (one to five digits, not zero, ending at a dot, a space or the string's
// end), and that version is the answer, 0 for any other agent. The brands
// Chrome sends beside its User-Agent follow from this answer alone.
unsigned way_chrome_major(const char *agent);

// The brands Chrome names itself by at `major` (UA Client Hints' "create
// arbitrary brands"; the order and the GREASE brand as Chromium derives
// them from the major version): Chromium, Google Chrome, and a
// made-up brand at a low version, in an order that changes with `major`.
// Both Chrome's brands carry `major`.
#define WAY_CHROME_BRANDS 3
typedef struct {
    char brand[16];
    unsigned version;
} way_brand_t;
void way_chrome_brands(unsigned major, way_brand_t out[WAY_CHROME_BRANDS]);

// sec-ch-ua's value for `major` (`"Chromium";v="158", ...`, a Structured
// Field list), written NUL-terminated into `out`: its length, or 0 when it
// does not fit in `cap`, with `out` empty.
size_t way_chrome_brand_list(unsigned major, char *out, size_t cap);

// ── A response's headers, for the judgements ────────────────────────────

// What came back. `headers` is a header block in wire order. `omitted`
// names, one "name\r\n" line each, the header lines libfetch heard but could
// not read for their length: a CORS header with such a line is UNREADABLE,
// and judged the restrictive way.
typedef struct {
    int32_t status;
    const char *headers;
    size_t headers_len;
    const char *omitted;
    size_t omitted_len;
} way_response_t;

// § 4.10 CORS check.
bool way_cors_check(const way_request_t *r, const way_response_t *resp);

// ── The preflight (§ 4.8) ───────────────────────────────────────────────

// Access-Control-Request-Method and, when there are unsafe names,
// Access-Control-Request-Headers, as a header block. False when it does
// not fit.
bool way_preflight_lines(const way_request_t *r, char *out, size_t cap);

// The preflight's answer judged for the actual request. True when it may
// go; `*max_age` is then how many seconds the grants may be kept (§ 4.8:
// 5 when not said, at most WAY_PREFLIGHT_AGE_MAX, 0 when unreadable).
bool way_preflight_judge(const way_request_t *r, const way_response_t *resp, uint32_t *max_age);

// ── The partition ───────────────────────────────────────────────────────
//
// Fetch's network partition key: the top-level site of the page a request
// is made for. This is the site of `page` (HTML § obtain a site): its
// scheme and its host's registrable domain, or the host itself where it
// has none (way_origin_same_site's rule), as "<scheme> <site>"; so the
// pages of www.a.test and static.a.test share one partition. An opaque
// origin's is "opaque <id>", which names nothing outside this run. Both
// caches key by it — the preflight cache below, and the HTTP cache
// (SCRIPT_CACHE.md § 3), so that one site's page never learns what
// another's caused to be kept. Callers pass the origin of the document
// that asks, which for a frame's request is the frame's, not the top
// level's (DEBTS).
#define WAY_PARTITION_MAX (WAY_ORIGIN_TEXT_MAX + 24)
void way_partition_of(const way_origin_t *page, char *out, size_t cap);

// ── The preflight cache (§ 4.9) ─────────────────────────────────────────
//
// One per browser, beside the jar, shared by the fetch jobs on every thread.
// Keyed on the partition (the page's site), the serialized request origin,
// the URL, whether the request was credentialed, and a method or a header
// name. Times are the caller's monotonic milliseconds.

#define WAY_PREFLIGHT_AGE_MAX     7200   // seconds: Chrome's two hours
#define WAY_PREFLIGHT_ENTRIES_MAX 256

typedef struct way_preflight way_preflight_t;

way_preflight_t *way_preflight_new(void);   // NULL on no memory
void way_preflight_free(way_preflight_t *cache);

// § 4.4: whether a preflight must be SENT for this capable hop to `url` at
// `now_ms` (a NULL cache answers yes).
bool way_preflight_needed(way_preflight_t *cache, const way_request_t *r, const char *url,
                          uint64_t now_ms);
// § 4.8's last steps: the grants of a judged answer kept for `max_age`
// seconds. A grant that cannot be stored (no memory) is simply not kept.
void way_preflight_store(way_preflight_t *cache, const way_request_t *r, const char *url,
                         const way_response_t *resp, uint32_t max_age, uint64_t now_ms);
// § 4.1 "clear cache entries": every entry for this request's partition,
// origin and `url`.
void way_preflight_clear(way_preflight_t *cache, const way_request_t *r, const char *url);
// Entries held, the expired among them until next asked.
int32_t way_preflight_count(way_preflight_t *cache);

// ── Redirects (§ 4.5) ───────────────────────────────────────────────────

#define WAY_REDIRECTS_MAX 20

typedef enum {
    WAY_FOLLOW_GO = 0,      // the request is rewritten for the next hop
    WAY_FOLLOW_REFUSED,     // a network error
} way_follow_t;

// Whether a status is a redirect status (301, 302, 303, 307, 308).
bool way_redirect_status(int32_t status);

// The redirect from the URL list's last URL, `from`, to `to` (absolute), on
// `status`: the count, the scheme, the downgrade refusal, the method and
// body rewrite with the request-body headers, the Authorization strip, and
// `to` appended to the URL list. `*drop_body` says the body went.
way_follow_t way_redirect_follow(way_request_t *r, int32_t status, const char *from, const char *to,
                                 bool *drop_body);

// ── The response a page sees (§ 2.2.6, § 4.1) ───────────────────────────

typedef enum {
    WAY_TYPE_BASIC = 0, WAY_TYPE_CORS, WAY_TYPE_OPAQUE, WAY_TYPE_OPAQUEREDIRECT, WAY_TYPE_ERROR,
    WAY_TYPE_DEFAULT,       // made by a page's own `new Response`
} way_type_t;

const char *way_type_name(way_type_t type);

// The type the request's tainting gives a response that is not a redirect
// stopped by mode manual.
way_type_t way_response_type(const way_request_t *r);

// The response's header block as the page may see it: everything but
// Set-Cookie for basic, the safelisted and exposed names for cors, nothing
// for the rest. The length written; SIZE_MAX when it does not fit in `cap`.
size_t way_response_headers(const way_request_t *r, way_type_t type, const way_response_t *resp,
                            char *out, size_t cap);

// Whether the page's response has a body at all: not for opaque, opaque-
// redirect or error, not for a HEAD, not for a null body status.
bool way_response_has_body(const way_request_t *r, way_type_t type, int32_t status);

#pragma GCC visibility pop

#endif
