#ifndef LIBDOM_BROWSING_CONTEXT_H
#define LIBDOM_BROWSING_CONTEXT_H

#include <dom/dom.h>
#include <dom/frames.h>

/* The record is the exported os64_dom_context_t (dom/frames.h); libdom's own
 * code spells it DBrowsingContext. */
typedef struct os64_dom_context DBrowsingContext;

/* Private owner-thread context registry. Records, their names and tombstones
 * live until cluster teardown; a name is replaced by a rename, and charged
 * to the cluster at its length. Binding admission and context publication are
 * separate: prepare an origin-bearing child, then publish it. Refusal does not
 * consume that candidate; the host may retry or depart it. This interface
 * supplies native identity alone; the window identity is a separate seam
 * (d_window_identity_prepare). The exported door (dom/frames.h, the door
 * section of browsing_context.inc) makes both in one call and adds the frame
 * element. A ROOT needs full quiescence; a CHILD needs only what
 * d_context_creatable checks, so script may be on the stack. */
__attribute__((visibility("hidden")))
DBrowsingContext *d_browsing_context_create(os64_dom_cluster_t *, DBrowsingContext *parent,
    os64_dom_t *initial, const char *name, os64_js_outcome_t *);
/* Expected generation prevents a stale native request from switching a newer
 * document. Replacement discards descendant contexts owned by the old document.
 * Success retires old realms and commits native identity without host callbacks.
 * The host must finish departure before releasing old provider storage. */
__attribute__((visibility("hidden")))
os64_js_status_t d_browsing_context_replace(DBrowsingContext *, uint64_t expected,
    os64_dom_t *candidate, os64_js_outcome_t *);
/* The frame's element left its document: os64_dom_context_discard with
 * `removed` true. */
__attribute__((visibility("hidden")))
os64_js_status_t d_browsing_context_discard(DBrowsingContext *, uint64_t expected,
    os64_js_outcome_t *);
/* A generation-qualified target is usable only while its binding is active.
 * A returned pointer is borrowed, not a lease across native/engine reentry. */
__attribute__((visibility("hidden")))
os64_dom_t *d_browsing_context_target(const DBrowsingContext *, uint64_t expected);
__attribute__((visibility("hidden")))
uint64_t d_browsing_context_generation(const DBrowsingContext *);
__attribute__((visibility("hidden")))
DBrowsingContext *d_browsing_context_parent(const DBrowsingContext *);
__attribute__((visibility("hidden")))
DBrowsingContext *d_browsing_context_top(const DBrowsingContext *);
__attribute__((visibility("hidden")))
DBrowsingContext *d_browsing_context_child(const DBrowsingContext *, size_t index);
/* Borrowed bytes until the next rename (which frees them) or teardown. Use the length:
 * a script-supplied DOMString can contain embedded NULs. */
__attribute__((visibility("hidden")))
const char *d_browsing_context_name(const DBrowsingContext *);
__attribute__((visibility("hidden")))
size_t d_browsing_context_name_length(const DBrowsingContext *);

#endif
