#ifndef WAY_SANDBOX_H
#define WAY_SANDBOX_H

// HTML § 7.1.5's sandboxing flag set as one word (IFRAME.md § Sandbox): a
// SET bit is a thing the document is refused. 0 is a document no sandbox
// touches. Every flag HTML names has a bit, the ones no door reads
// included, so a door built later has a word to read; two more are the
// tokens Chrome 159 knows beyond HTML's list.
//
// A document's word is its navigation's snapshot: the iframe's attribute
// parsed here, OR the word of the document that holds the iframe
// (way_sandbox_union), so a sandbox never loses a bit going down a tree.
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

#pragma GCC visibility pop

// A document's word: what its frame's attribute refuses OR what the
// document holding the frame is refused.
static inline uint32_t way_sandbox_union(uint32_t a, uint32_t b)
{
    return a | b;
}

#endif
