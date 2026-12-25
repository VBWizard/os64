#ifndef WAY_SANDBOX_H
#define WAY_SANDBOX_H

// HTML § 7.1.5's sandboxing flag set as one word (IFRAME.md § Sandbox): a
// SET bit is a thing the document is refused. 0 is a document no sandbox
// touches. Every flag HTML names has a bit, the ones no door reads
// included, so a door built later has a word to read; two more are the
// tokens Chrome 159 knows beyond HTML's list.
//
// A document's word is its navigation's snapshot, the iframe's attribute
// parsed here OR the word of the document that holds the iframe, then OR
// what its response's Content-Security-Policy refuses
// (way_sandbox_document), so a sandbox never loses a bit going down a
// tree, and a top-level document can be sandboxed by its response alone.
//
// PURE, as way/origin.h is: no allocation, no state, no globals.
// tools/test_way_sandbox_host.sh drives every token and rule.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WAY_SANDBOX_NAVIGATION       (1u << 0)   // sandboxed navigation
#define WAY_SANDBOX_AUXILIARY        (1u << 1)   // ... auxiliary navigation (popups)
#define WAY_SANDBOX_TOP              (1u << 2)   // ... top-level navigation without user activation
#define WAY_SANDBOX_TOP_USER         (1u << 3)   // ... top-level navigation with user activation
#define WAY_SANDBOX_PLUGINS          (1u << 4)
#define WAY_SANDBOX_ORIGIN           (1u << 5)   // the document's origin is opaque
#define WAY_SANDBOX_FORMS            (1u << 6)
#define WAY_SANDBOX_POINTER_LOCK     (1u << 7)
#define WAY_SANDBOX_SCRIPTS          (1u << 8)
#define WAY_SANDBOX_AUTOMATIC        (1u << 9)   // automatic features
#define WAY_SANDBOX_DOMAIN           (1u << 10)  // document.domain's setter
#define WAY_SANDBOX_PROPAGATES       (1u << 11)  // the sandbox follows into a popup
#define WAY_SANDBOX_MODALS           (1u << 12)
#define WAY_SANDBOX_ORIENTATION      (1u << 13)
#define WAY_SANDBOX_PRESENTATION     (1u << 14)
#define WAY_SANDBOX_DOWNLOADS        (1u << 15)
#define WAY_SANDBOX_CUSTOM_PROTOCOLS (1u << 16)  // navigation to a custom protocol
#define WAY_SANDBOX_STORAGE_ACCESS   (1u << 17)  // the Storage Access API's request
#define WAY_SANDBOX_SAME_SITE_NONE   (1u << 18)  // SameSite=None cookies
#define WAY_SANDBOX_ALL              ((1u << 19) - 1)

#pragma GCC visibility push(default)

// The word an iframe's `sandbox` attribute gives: NULL (no attribute) is 0;
// any value, the empty one included, is WAY_SANDBOX_ALL less what its
// tokens lift. Tokens are split on ASCII whitespace and matched ASCII
// case-insensitively, whole; an unknown token lifts nothing; `length` is
// the value's, which is read no further.
uint32_t way_sandbox_parse(const char *value, size_t length);

// The bits one token lifts, 0 for a token it does not know: the list
// DOMTokenList.supports() answers for the attribute, which is Chrome 159's.
uint32_t way_sandbox_token(const char *token, size_t length);

// A RESPONSE'S SANDBOX (CSP3's `sandbox` directive): `word` with what one
// header line of a response refuses ORed in, for a caller that hears a
// head's lines one at a time starting from 0. A line counts only when its
// name is exactly Content-Security-Policy (ASCII case-insensitive); any
// other name, Report-Only's included, returns `word` unchanged. The value
// is split on commas into policies and each policy on semicolons into
// directives. A directive's name is its first run of non-whitespace,
// compared whole and case-insensitively, and only a policy's FIRST
// `sandbox` directive is read (CSP3 skips a repeated name). Its value
// goes to way_sandbox_parse, so the attribute and the header cannot read
// a token differently. A line the reader could not keep (`value` NULL:
// longer than the HTTP layer's line) gives WAY_SANDBOX_ALL. That is
// closed, since what the line would have allowed is unknown.
uint32_t way_csp_sandbox_hear(uint32_t word, const char *name, size_t name_len, const char *value,
                              size_t value_len);

#pragma GCC visibility pop

// A document's word: what its frame's attribute refuses OR what the
// document holding the frame is refused.
static inline uint32_t way_sandbox_union(uint32_t a, uint32_t b)
{
    return a | b;
}

// THE ONE PLACE A DOCUMENT'S WORD IS MADE: what the document holding its
// frame is refused (`holder`, 0 for a window's top), what the frame's
// attribute refuses (`attr` as way_sandbox_parse takes it; NULL for none
// and for a top), and what its response's head refuses (`response`,
// way_csp_sandbox_hear's; 0 for a document no response made). A union, so
// no part can grant what another refuses.
static inline uint32_t way_sandbox_document(uint32_t holder, const char *attr, size_t attr_len, uint32_t response)
{
    return way_sandbox_union(way_sandbox_union(holder, way_sandbox_parse(attr, attr_len)), response);
}

#endif
