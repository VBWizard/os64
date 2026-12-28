#ifndef WAY_PERMISSIONS_POLICY_H
#define WAY_PERMISSIONS_POLICY_H

// THE PERMISSIONS POLICY (the Permissions-Policy header, W3C Permissions
// Policy § 5.2), one feature of it: `unload`, which says whether a document
// may be told of its unloading by the event of that name. Under Chrome's
// name a page hears `unload` only where its response allows it, so a page
// written for that browser that did not ask must not hear it from yonder
// either. What the other features would say is read past: DEBTS.md.
//
// The header is a structured field's dictionary (RFC 9651 § 4.2.2) and is
// parsed as one: a capital in any key refuses the whole header, and a
// feature named twice keeps its last list. The older Feature-Policy header,
// which browsers still read, has a grammar of its own
// (`feature origin origin; feature ...`), keeps a feature's first list, and
// is heard where the newer one does not name the feature.
//
// PURE, as way/origin.h is: no I/O, no clock, no globals, no allocation.
// tools/test_permissions_policy_host.sh drives it, with one browser's
// captured answers as data.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "way/origin.h"

#pragma GCC visibility push(default)

// The origins one list may name, as text. A list that names more keeps the
// ones that fit: a name lost can only take permission away.
#define WAY_ALLOWLIST_MAX 256

// Who a feature is given to: everyone, the document's own origin, and the
// origins named.
typedef struct {
    bool said;                      // the header names the feature
    bool all;                       // `*`
    bool self;                      // `self`
    uint16_t len;
    char origins[WAY_ALLOWLIST_MAX];  // each named origin, then a space
} way_allowlist_t;

// One response's lines as they are heard. All zero is a response with none.
typedef struct {
    bool refused;                   // a Permissions-Policy line is no dictionary
    way_allowlist_t unload;         // Permissions-Policy's
    way_allowlist_t old_unload;     // Feature-Policy's
} way_permissions_t;

// Hears one header line. Lines with any other name are passed over, and a
// line too long to read (`value` NULL) refuses the header it belongs to:
// nothing it allowed is known.
void way_permissions_hear(way_permissions_t *heard, const char *name, size_t name_len, const char *value,
                          size_t value_len);

// Whether the response's lines give `unload` to `asker`, `self` being the
// origin of the response's own document (and the asker, when the document
// asks for itself). False with no line that names the feature: `unload` is
// the one feature Chrome gives to nobody by default.
bool way_permissions_unload(const way_permissions_t *heard, const way_origin_t *self, const way_origin_t *asker);

#pragma GCC visibility pop

#endif
