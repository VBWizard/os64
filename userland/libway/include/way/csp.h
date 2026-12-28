#ifndef WAY_CSP_H
#define WAY_CSP_H

// A document's Content-Security-Policy list, as far as Trusted Types reads
// one (TRUSTED_TYPES.md § 5.2): the policies that name `trusted-types` or
// `require-trusted-types-for`, each with its disposition. A policy naming
// neither is not kept, since no reader of the list has a question it answers.
// The words are Chrome 159's, tools/tt_captures/chrome_hand_policies.txt.
// CSP's other directives have readers of their own beside this one: way/sandbox.h
// for `sandbox`, way/frame_policy.h for `frame-ancestors`.
//
// A LIST IS IMMUTABLE AND COUNTED. Hearing a policy answers another list, so
// a list one document handed to another stays what it was. NULL is the list
// of a document with no policy kept, and every call here takes it. The count
// is a plain number: a list belongs to one thread, and another thread is
// given a copy (way_csp_copy).
//
// A list that could not be kept whole is CLOSED: it answers as if one more
// enforced policy, last, required 'script' and admitted no name, with an
// empty text. Hearing more adds nothing to it. A page that asked for a
// policy that cannot be kept is refused, never let through in silence.
//
// PURE but for os64_malloc and os64_free: no document, no globals that
// change. tools/test_way_csp_host.sh drives it beside Chrome's answers.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct way_csp_list way_csp_list_t;

// One policy of a list, as way_csp_at answers it. The spans are the list's
// and last as long as a hold on it.
typedef struct {
    const char *text; // as it was sent, trimmed (an event's originalPolicy)
    size_t text_len;
    bool enforce;     // false: report-only
    bool requires;    // its require-trusted-types-for holds 'script'
    bool limits;      // it has a trusted-types directive, whose value is:
    const char *names;
    size_t names_len;
} way_csp_policy_t;

// The text a document's <meta> policies may hold together, counting those
// that are kept. The policy that passes it closes the list.
#define WAY_CSP_META_MAX (64u * 1024)

#pragma GCC visibility push(default)

// Each call that answers a list for one it was given CONSUMES the caller's
// hold on the first and gives a hold on the answer, which may be the same.

// One header line of a response, heard from a head's lines one at a time
// starting from NULL. A name that is not exactly Content-Security-Policy or
// Content-Security-Policy-Report-Only (ASCII case-insensitive) changes
// nothing. `value` NULL is a line the HTTP layer could not keep: an enforced
// one closes the list, since what it asked for is unknown, and a report-only
// one is ignored.
way_csp_list_t *way_csp_hear(way_csp_list_t *list, const char *name, size_t name_len, const char *value,
                             size_t value_len);

// A <meta http-equiv="Content-Security-Policy">'s content, read as an
// enforced header line.
way_csp_list_t *way_csp_meta(way_csp_list_t *list, const char *content, size_t length);

way_csp_list_t *way_csp_hold(way_csp_list_t *list);
void way_csp_release(way_csp_list_t *list);

// A list equal to `list` and sharing nothing with it that is written, for
// another thread. False, with *out NULL, when there is no memory for it.
bool way_csp_copy(const way_csp_list_t *list, way_csp_list_t **out);

// The policies in the order Chrome keeps them, which is the order a refusal
// tells of them: a response's enforced ones, its report-only ones, then each
// <meta>'s, in the order heard within each. False at `index` past the last.
bool way_csp_at(const way_csp_list_t *list, size_t index, way_csp_policy_t *out);

// Whether the list is CLOSED: something it was asked to keep is not known.
bool way_csp_closed(const way_csp_list_t *list);

// Whether any policy, of either disposition, requires 'script'.
bool way_csp_requires(const way_csp_list_t *list);

// Whether `policy` admits a Trusted Types policy called `name`, where `taken`
// says one was already made with that name. A policy with no trusted-types
// directive admits every name.
bool way_csp_name(const way_csp_policy_t *policy, const char *name, size_t length, bool taken);

#pragma GCC visibility pop

#endif
