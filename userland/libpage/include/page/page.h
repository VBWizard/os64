#ifndef OS64_PAGE_H
#define OS64_PAGE_H

// page.h — a parsed page in, WHAT IT MEANS out. LIBPAGE.md is the design
// record; this file is the seam it describes.
//
// Above this line a face does everything with its own hands: draw the page
// in cells or in pixels, take keystrokes, keep a history, ask a person a
// question. Below it, this library answers from the tree — which form a
// control belongs to, what its value is, and exactly what bytes leave the
// machine when somebody presses Enter. A face never decides any of that. It
// asks, because a form is submitted identically whether it was drawn in
// cells or in pixels, and the alternative is the same rule written twice.
//
// Nothing here does I/O, blocks, keeps a terminal, or asks a person
// anything. It STATES FACTS — "this request leaves an encrypted page for a
// plain one" — and the face decides what to do with them.
//
// The document outlives its models and control state. Models pin its tree;
// control values may also borrow state storage. Free models, then state,
// then the document, on the document's owning thread.

#include "html/html.h"
#include "os64/url.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#pragma GCC visibility push(default)

// A model snapshots one document version; control properties share node state.
// libpage reads no element state bit, so its versions are the document's
// beyond those bits (os64_html_version_beyond_state): a focus's or a
// pointer's move leaves a model current and its state's records where they were.
typedef struct os64_page os64_page_t;
typedef struct os64_page_state os64_page_state_t;

#define OS64_PAGE_STATE_DEFAULT_MAX_BYTES ((size_t)16 * 1024 * 1024)
#define OS64_PAGE_FATAL_EXIT 0x50414745

/* A state group owns its admitted states until group teardown, before the
 * corresponding HTML group is freed. States must share an HTML lifetime
 * group; any of them may be admitted with models borrowing it, but not a
 * state a model owns privately. The cap includes states,
 * records, scratch transactions and retained cross-document value bytes. */
typedef struct os64_page_state_group os64_page_state_group_t;
os64_page_state_group_t *os64_page_state_group_create(size_t max_bytes);
/* Ledger/borrower preflight, before joining the corresponding HTML arena.
 * Does not check HTML membership: group_add checks that after HTML admission.
 * Valid until state, borrowers or group membership change. */
bool os64_page_state_group_check(os64_page_state_group_t *group, os64_page_state_t *state);
bool os64_page_state_group_add(os64_page_state_group_t *group, os64_page_state_t *state);
void os64_page_state_group_free(os64_page_state_group_t *group);
size_t os64_page_state_group_bytes(const os64_page_state_group_t *group);
size_t os64_page_state_group_peak(const os64_page_state_group_t *group);

// State belongs to one document, including nodes not connected to its tree.
// The cap includes its header, records, cached values and operation scratch.
// Builds retain sparse normalized defaults where they differ from markup;
// script assignments can spend the cap on records for their whole group.
// Zero selects the default cap. NULL means no memory (or no document).
// Grouped records may migrate logically while their allocations stay charged
// to the original state. Shared value bytes retire until group models leave.
// Freeing grouped state individually, or state with models borrowing it, ends the program
// with OS64_PAGE_FATAL_EXIT. State holds its persistent and reserved node keys;
// it does not pin snapshot strings in the document.
os64_page_state_t *os64_page_state_create(os64_html_document_t *doc, size_t max_bytes);
// Borrowed document; NULL state answers NULL. The caller keeps it alive.
os64_html_document_t *os64_page_state_document(const os64_page_state_t *state);
void os64_page_state_free(os64_page_state_t *state);
size_t os64_page_state_bytes(const os64_page_state_t *state);
// Nonzero revision of effective control state, including edit origin.
// Failed operations and getter-only cache fills leave it alone.
// HTML mutations have their own document version.
uint64_t os64_page_state_version(const os64_page_state_t *state);
// How many times any state of this program has been made or has moved its
// version: one compare tells a reader holding many states that none of
// them has a version it has not seen.
uint64_t os64_page_state_epoch(void);

// ── What a rule can say no with ─────────────────────────────────────────
//
// ONE VALUE PER RULE THAT CAN REFUSE, because a face renders these and must
// never have to invent one. A refusal is a VERDICT and not a fallback: an
// action too long to resolve was once sent to the page's own host instead,
// which is a different host to be wrong about.
typedef enum {
    OS64_PAGE_REASON_OK = 0,
    // The standard says a browser does nothing.
    OS64_PAGE_REASON_DIALOG,                   // the form closes a dialog; no server hears
    OS64_PAGE_REASON_DEFAULT_BUTTON_DISABLED,  // Enter, and the button it would press is off
    OS64_PAGE_REASON_IMPLICIT_BLOCKED,         // Enter, no submit button, and more than one field
    OS64_PAGE_REASON_DISABLED,                 // the page took this control away
    OS64_PAGE_REASON_NO_FORM,                  // this control belongs to no form
    OS64_PAGE_REASON_INVALID,                  // constraint validation; see the request's control
    OS64_PAGE_REASON_NO_SUBMISSION,            // pressing this control submits nothing
    OS64_PAGE_REASON_RESET,                    // it is a reset button; see os64_page_reset
    OS64_PAGE_REASON_NO_ANCHOR,                // nothing in the page claims that `#name`
    OS64_PAGE_REASON_NO_REFRESH,               // this page declares no refresh to follow
    // The page named something that cannot be done.
    OS64_PAGE_REASON_BAD_ACTION,               // the destination does not resolve
    OS64_PAGE_REASON_TOO_LONG,                 // longer than an address may be
    OS64_PAGE_REASON_SCHEME,                   // a scheme no browser navigates
    OS64_PAGE_REASON_BODY_TOO_LONG,            // more than the caller's stated max_body
    OS64_PAGE_REASON_NO_MEMORY,
    // The face asked about something that is not there. These come back from
    // the edit verbs rather than from the door.
    OS64_PAGE_REASON_NO_CONTROL,               // that index names no control
    OS64_PAGE_REASON_WRONG_KIND,               // that control holds no such value
    OS64_PAGE_REASON_READONLY,                 // the page keeps that value as it is
    OS64_PAGE_REASON_STALE,                    // the document changed since this model
} os64_page_reason_t;

// The refusal in words, for a status row. Never NULL.
const char *os64_page_reason_name(os64_page_reason_t reason);

// ── How a form insists on being sent ────────────────────────────────────

typedef enum {
    OS64_PAGE_METHOD_GET = 0,   // and what an absent or invalid method means
    OS64_PAGE_METHOD_POST,
    OS64_PAGE_METHOD_DIALOG,
} os64_page_method_t;

typedef enum {
    OS64_PAGE_ENCTYPE_URLENCODED = 0,   // and what an invalid enctype means
    OS64_PAGE_ENCTYPE_MULTIPART,
    OS64_PAGE_ENCTYPE_TEXT_PLAIN,
} os64_page_enctype_t;

// ── A reference the page wrote down ─────────────────────────────────────
//
// A RESOLVED ADDRESS AND THE THREE THINGS THE TEXT ALONE CANNOT SAY.
// `spelled` because `formaction=""` is the page's own address, and reading
// that as "no action given" sends the form to the form's destination instead
// of to the page it is on. `has_fragment` because the fragment text cannot
// tell `href="#"` from `href=""`, and one of those is a move to the top
// while the other is a reload. `refused` because a destination that will not
// resolve must not quietly become the page's own.
typedef struct {
    bool spelled;                  // the attribute was there, empty included
    const char *url;               // canonical, no scheme-default port; NULL if refused
    const char *fragment;          // as the address spells it, no '#'
    bool has_fragment;
    os64_page_reason_t refused;    // OK when `url` is good
} os64_page_ref_t;

// ── The model ───────────────────────────────────────────────────────────

typedef struct {
    const os64_html_node_t *node;   // the `a`, `area`, `frame` or `iframe` it came from
    os64_page_ref_t href;
    // It names THIS document, so following it is a MOVE and not a fetch —
    // compared without the fragment, which is the whole of a table of
    // contents on a long article.
    bool same_document;
} os64_page_link_t;

typedef struct {
    const os64_html_node_t *node;
    const char *id;                 // NULL when the form has none
    os64_page_ref_t action;
    os64_page_method_t method;
    os64_page_enctype_t enctype;
    const char *accept_charset;     // as the page wrote it; NULL when absent
    bool novalidate;
} os64_page_form_t;

// WHICH ELEMENT A CONTROL IS. A `button` defaults to type submit, which is
// why it is a submitter through the same code an `input type=submit` is —
// that rule finished for one element type and not the other is what crashed
// on Wikipedia's search box.
typedef enum {
    OS64_PAGE_EL_INPUT = 0,
    OS64_PAGE_EL_BUTTON,
    OS64_PAGE_EL_SELECT,
    OS64_PAGE_EL_TEXTAREA,
} os64_page_element_t;

// The standard's input types. An unknown `type` is Text, which is the
// standard's own fallback and not a guess.
typedef enum {
    OS64_PAGE_INPUT_TEXT = 0,
    OS64_PAGE_INPUT_SEARCH,
    OS64_PAGE_INPUT_TEL,
    OS64_PAGE_INPUT_URL,
    OS64_PAGE_INPUT_EMAIL,
    OS64_PAGE_INPUT_PASSWORD,
    OS64_PAGE_INPUT_DATE,
    OS64_PAGE_INPUT_MONTH,
    OS64_PAGE_INPUT_WEEK,
    OS64_PAGE_INPUT_TIME,
    OS64_PAGE_INPUT_DATETIME_LOCAL,
    OS64_PAGE_INPUT_NUMBER,
    OS64_PAGE_INPUT_RANGE,
    OS64_PAGE_INPUT_COLOR,
    OS64_PAGE_INPUT_CHECKBOX,
    OS64_PAGE_INPUT_RADIO,
    OS64_PAGE_INPUT_FILE,
    OS64_PAGE_INPUT_SUBMIT,
    OS64_PAGE_INPUT_IMAGE,
    OS64_PAGE_INPUT_RESET,
    OS64_PAGE_INPUT_BUTTON,
    OS64_PAGE_INPUT_HIDDEN,
    OS64_PAGE_INPUT_NONE,   // the element is not an input at all
} os64_page_input_t;

// ONE ENTRY OF A LIST. A DISABLED option is still SHOWN when the page marks
// it — that is what a "choose one" placeholder is — but never sent, because
// disabled means the page took it away. `selected` is the option's OWN
// answer, which one index could not hold: a list marked `multiple` may have
// several, and collapsing them to the last one sends one choice where the
// page made three.
typedef struct {
    const os64_html_node_t *node;
    const char *label;      // display label: nonempty `label`, else gathered option text
    const char *value;      // submitted value: `value`, else gathered option text
    bool disabled;          // its own attribute, or its `optgroup`'s
    bool selected;          // now, a person's choice included
} os64_page_option_t;

// What a submit control overrules about its form. The standard lets a button
// carry its own destination and method, and the method is what decides
// whether the values go in an address or in a body: a GET form with a
// `formmethod=post` button is a POST, and sending it as a GET puts whatever
// was typed into somebody's server log.
typedef struct {
    os64_page_ref_t action;
    bool has_method;
    os64_page_method_t method;
    bool has_enctype;
    os64_page_enctype_t enctype;
    bool novalidate;
} os64_page_overrides_t;

typedef struct {
    const os64_html_node_t *node;
    os64_page_element_t element;
    os64_page_input_t input;
    // THE FORM THIS CONTROL BELONGS TO, settled once for every control
    // before anything asks, so a question during rendering is answerable.
    // -1 is no form at all, which is what a `form=` naming nothing leaves
    // behind — not the nearest ancestor.
    int32_t form;
    const char *name;       // NULL when the page gave none
    // ITS VALUE AS THE STANDARD DEFINES IT, sanitized for its type, with a
    // person's edit in place of the page's own bytes when there is one.
    // `value_len` is authoritative; the bytes are NUL-terminated as well.
    const char *value;
    size_t value_len;
    bool disabled;          // its own attribute, or a disabled `fieldset`
    bool readonly;          // effective readonly; false where the attribute does not apply
    bool required;
    bool multiple;          // SELECT, and `multiple` on a file input
    bool checked;           // CHECKBOX / RADIO, now, a person's tick included
    // Its indeterminate flag (os64_page_node_set_indeterminate), any input's;
    // HTML shows only a checkbox's.
    bool indeterminate;
    // The page spelled a `value` attribute at all. A tick with none sends
    // `on`, the standard's default, but one that says `value=""` asked for
    // an empty answer, and sending `on` for it picks a different branch on
    // the far side.
    bool has_value_attribute;
    // It sits inside a subtree the page marked `hidden`, or outside the
    // flat tree (under a host's child no slot takes, or a slot's own child
    // while nodes are assigned to it), so it is drawn nowhere and
    // is still submitted — and is still its form's default button when it
    // comes first, which no cursor can reach.
    bool hidden_subtree;
    bool has_datalist_ancestor;   // an autocomplete suggestion; never sent
    // The standard's "field that blocks implicit submission". `readonly`
    // does not exempt one: the rule is about the TYPE.
    bool blocks_implicit;
    // WHAT PRESSING IT DOES, which is not the same question as which element
    // it is: a `button` with no type submits, and an `input` has to say so.
    // Neither true means pressing it does nothing at all.
    bool submits;
    bool resets;
    // It is barred from constraint validation, so `required` and the length
    // limits say nothing about it — `readonly`, `disabled`, a `datalist`
    // ancestor, and the types that hold no answer a person gave.
    bool barred_from_validation;
    const char *dirname;    // the name its text direction is sent under
    os64_page_overrides_t overrides;   // meaningful for a submitter
    const os64_page_option_t *options;  // SELECT
    int32_t noptions;
} os64_page_control_t;

// ── The pictures a page names ───────────────────────────────────────────
//
// WHERE A PICTURE COMES FROM IS A FACT ABOUT THE PAGE, NOT ABOUT PIXELS, so
// it is resolved here for the reason every reference is: two resolvers
// disagree about a `<base>`. How big it is and where it goes are geometry,
// and belong to whoever lays the page out — its `width` and `height` stay
// attributes on the node.
//
// Images whose src names something, and img elements with srcset candidates
// of their own or from preceding picture sources. Selection belongs to the
// browser's environment; src here remains the resolved fallback. An
// empty or blank `src` names nothing: such an image is shown broken rather
// than fetching the page it sits on as a picture — the standard's rule for
// the empty string, and browsers' for white space — so it is not
// listed unless responsive candidates are present.
typedef struct {
    const os64_html_node_t *node;   // the `img` or `input type=image`
    os64_page_ref_t src;            // resolved against the base; refused says why. A data:
                                    // address is kept at any length (it IS the picture)
    // As written, or NULL when the page wrote none: an ABSENT alt and an
    // EMPTY one differ, because `alt=""` says the picture is decoration and
    // its absence says nothing at all.
    const char *alt;
} os64_page_image_t;

// ── What the page asks for on its own ───────────────────────────────────
//
// A DECLARATIVE REFRESH is a navigation the DOCUMENT asks for, with nobody
// pressing anything: `<meta http-equiv="refresh" content="0;URL=...">`. It
// is the only way a page can send a reader somewhere with no server redirect
// and no script, which is why a search engine's click logger falls back to
// it and why every "this page has moved" placeholder is one.
//
// libpage says a refresh is DECLARED and where to. Whether to follow it,
// and whether to wait, is the face's: a delay is a person's patience, and a
// same-document refresh without a fragment is a reload the face may cap.
// Follow it through the door, with OS64_PAGE_ACTIVATE_REFRESH, so the
// request carries the same facts a link's does.
typedef struct {
    const os64_html_node_t *node;   // the `meta` that asked
    uint32_t seconds;               // 0 is now; a page may ask for a long wait
    // Check refused before reading url: retaining the winning candidate
    // can fail with NO_MEMORY and a NULL URL. On success, url is resolved;
    // spelled distinguishes an explicit address from a bare-delay reload
    // of this document.
    os64_page_ref_t url;
    // The target URL names this document. A fragment-bearing target goes
    // through fragment navigation; without one, following it re-fetches.
    bool names_this_document;
} os64_page_refresh_t;

// The refresh this page declares, or NULL for a page that declares none.
// The FIRST valid one in tree order wins; an invalid pragma declares nothing
// and leaves a later one free to. Allocation failure retains the candidate
// with url.refused == NO_MEMORY, preventing a later pragma from replacing it.
const os64_page_refresh_t *os64_page_refresh(const os64_page_t *page);

// ── Building one ────────────────────────────────────────────────────────

typedef struct {
    // A body larger than this is OS64_PAGE_REASON_BODY_TOO_LONG rather than
    // an allocation nobody asked for. Zero means the built-in ceiling.
    size_t max_body;
} os64_page_options_t;

os64_page_options_t os64_page_options_default(void);

// `document_url` is where the page CAME FROM — libfetch's final address
// after redirects. It is what decides whether a request is a downgrade, and
// it is NOT the base URL: a page can move its base to `http://` with `<base
// href>` while the page that collected the values stays encrypted. Two
// addresses, two jobs, never conflated.
//
// A scheme-default port is dropped from it here, so a caller holding a
// filled-in default need not remember to; `<base href>` is normalised the
// same way, since a page that spells `:443` must not put it in every link.
//
// A REFUSED document still has a tree, and a page is built from what there
// is; NULL comes back only when nothing at all could be. `opt` NULL selects
// the defaults.
// A supplied state must belong to doc and outlive the model. NULL makes
// private shared state, released with its last model, including rebuilds.
// Each model holds its node references and takes one document pin for
// snapshot strings; pin exhaustion returns NULL.
os64_page_t *os64_page_build(const os64_html_document_t *doc, const char *document_url,
                             const os64_page_options_t *opt, os64_page_state_t *state);
// Build beside old at the document's current version, sharing control state.
// Any incomplete candidate returns NULL, preserving old and shared state.
// Either model may be freed first. Successful normalization publishes to
// the other live models before replacing state storage.
os64_page_t *os64_page_rebuild(const os64_page_t *old);
// Borrowed state, including private state created by build; valid while a
// model reference remains alive. The borrower must not free private state. NULL answers NULL.
os64_page_state_t *os64_page_shared_state(const os64_page_t *page);
// Owner-thread reference for a consumer keeping snapshot indices/strings.
// False for NULL or count exhaustion. Free releases one reference; the last
// releases the model, its document pin and its shared-state membership.
bool os64_page_retain(const os64_page_t *page);
void os64_page_free(os64_page_t *page);

// The walk ran short of memory partway. What is in the model is real and
// worth using — half a page says more than none — so this is a fact about
// the model rather than a failure to return one.
bool os64_page_incomplete(const os64_page_t *page);

// The address every reference resolved against: `<base href>` when the page
// carries one, else where the page came from. Never NULL.
const char *os64_page_base(const os64_page_t *page);
// The base a model built on `doc` now would have (os64_page_base), without
// building one: what a `style` element's @import resolves against while
// the page is still being parsed. False when it will not fit in `cap`, or
// there was no memory to look.
bool os64_page_base_in(const os64_html_document_t *doc, const char *document_url, char *out,
                       size_t cap);
// HTML's document base URL, which a script reads as `baseURI`: that base
// with a fragment, as resolution never has one. The document's own when
// there is no `<base href>`, or it will not resolve; else the base's, as
// the page wrote it, after the document's address for `<base href="#x">`.
// `root` is the document whose base it is, when that is not `doc`'s own
// but another libhtml keeps beside it (one a script made), at
// `document_url`; NULL for `doc`'s own.
bool os64_page_base_url_in(const os64_html_document_t *doc, const os64_html_node_t *root,
                           const char *document_url, char *out, size_t cap);
// `reference` resolved against `base` by the rule the page resolves its own
// by, canonical — for an address a page's resources name in turn, as a
// style sheet's @import does against the sheet's own address. An opaque
// reference (`blob:`, `data:`) is its own answer, its scheme lower case;
// the caller decides whether it fetches that scheme. An absolute
// reference resolves against an opaque base (a blob: sheet's); a relative
// one does not. False when it will not resolve (a relative reference
// against an opaque base, a hierarchical address with no host) or the
// answer will not fit in `cap`.
bool os64_page_url_absolute(const char *base, const char *reference, char *out, size_t cap);
// `reference` resolved exactly as a link in `doc` would be, without
// building a model: the same input cleaning, the first `<base href>` as the
// tree stands now, the same fallbacks, the same canonical spelling. A
// fragment is kept as written. False when the reference will not resolve
// or the answer will not fit in `cap`. For an address a script names. A
// NULL `doc` is an address with no document around it (a script's `new
// URL`): no `<base href>`, and a query in UTF-8.
bool os64_page_resolve_in(const os64_html_document_t *doc, const char *document_url,
                          const char *reference, char *out, size_t cap);
// os64_page_resolve_in's answer in memory of its own (os64_malloc'd), and
// an opaque data: URL (one whose scheme is not followed by `/`) at any
// length: a data: URL carries its document in itself, so it may be longer
// than an address is held to, and it needs no base. It is spelled by the
// same rule. NULL when the reference will not resolve, when an address
// other than a data: URL is longer than OS64_URL_REF_MAX, or on no memory.
char *os64_page_resolve_in_alloc(const os64_html_document_t *doc, const char *document_url,
                                 const char *reference);

// A LINK AS IT WAS CLICKED: what following an `a` or an `area` uses, or a
// frame offered as a link to its document (its `src`), read in one go, so
// what the page does to the link after its click (takes it out, changes its
// href) moves nothing. Every text is a whole copy, however long, in one
// allocation with the record itself: no node is held, and one
// os64_page_link_ask_free gives it all back.
typedef struct {
    os64_page_ref_t href;    // the reference as a model's row resolves it, a refusal included
    bool same_document;      // it named this document then (os64_page_link_t's)
    const char *target;      // what it is aimed at (os64_page_target); NULL for nothing
    const char *rel;         // NULL without one
    const char *download;    // the attribute's value, "" when it is bare; NULL without one
} os64_page_link_ask_t;
// `link` read against `doc`'s base, `fallback` standing for a document with
// none (os64_page_resolve_in's rule); `address` is the document's own, which
// an about:blank one's fallback is not. NULL when there is no memory.
os64_page_link_ask_t *os64_page_link_ask(const os64_html_document_t *doc, const char *fallback, const char *address,
                                         const os64_html_node_t *link);
void os64_page_link_ask_free(os64_page_link_ask_t *ask);
// Where the page came from, canonical. Never NULL.
const char *os64_page_document_url(const os64_page_t *page);

// ── Reading it ──────────────────────────────────────────────────────────
//
// In tree order, by index. Every item names its node — AND THE NODE NAMES
// ITS ITEM. A face draws by walking the tree and has to ask "which control
// is this node?"; a face keeping its own counter instead would be a second
// walk skipping different subtrees, which is one rule with two
// implementations wearing a hat.
int32_t os64_page_nlinks(const os64_page_t *page);
const os64_page_link_t *os64_page_link(const os64_page_t *page, int32_t i);
int32_t os64_page_link_for(const os64_page_t *page, const os64_html_node_t *node);
// The first `<base target>`'s value as the model was built, "" when it is
// empty, NULL when no `base` has a target (os64_page_target's `base`).
const char *os64_page_base_target(const os64_page_t *page);
// WHAT AN ELEMENT IS AIMED AT (HTML's "get an element's target"): `own`,
// its own target (a submitter's `formtarget` before its form's), else
// `base`, the document's `<base target>`; NULL for neither. An empty `own`
// takes `base` when there is one, as Chrome 159 has it, where HTML's words
// let the empty one stand (DIVERGENCES.md). A target holding a tab or a line
// break and a `<`, an unclosed attribute's, is "_blank". The answer is one of
// the two texts, or that literal.
const char *os64_page_target(const char *own, const char *base);

int32_t os64_page_nforms(const os64_page_t *page);
const os64_page_form_t *os64_page_form(const os64_page_t *page, int32_t i);
int32_t os64_page_form_for(const os64_page_t *page, const os64_html_node_t *node);

// HTML's "constructing the entry list" for the form element `form`, as a
// script's `new FormData(form)` asks it: the entries a form.submit() would
// send (no submitter), in order, each handed to `each` (name and value
// UTF-8, borrowed for the call; a file control's value is its file's name,
// "" while nothing can choose one). Builds a model of `doc` over `state`
// for the asking and frees it. A form the document does not hold answers
// no entries. -1 when memory ran out, possibly after some entries.
int64_t os64_page_form_entries(const os64_html_document_t *doc, const char *document_url, os64_page_state_t *state,
                               const os64_html_node_t *form,
                               void (*each)(void *opaque, const char *name, size_t name_len, const char *value,
                                            size_t value_len, bool is_file),
                               void *opaque);

int32_t os64_page_ncontrols(const os64_page_t *page);
const os64_page_control_t *os64_page_control(const os64_page_t *page, int32_t i);
int32_t os64_page_control_for(const os64_page_t *page, const os64_html_node_t *node);

int32_t os64_page_nimages(const os64_page_t *page);
const os64_page_image_t *os64_page_image(const os64_page_t *page, int32_t i);
int32_t os64_page_image_for(const os64_page_t *page, const os64_html_node_t *node);

// ── The pictures a page puts behind things ──────────────────────────────
//
// The `background` attribute of `body`, `table`, `thead`, `tbody`, `tfoot`,
// `tr`, `td` and `th` — the Rendering chapter's `background-image` for the
// old web. Resolved here for the same reason a picture's `src` is. An empty
// attribute names nothing and is not listed, as an empty `src` is not.
typedef struct {
    const os64_html_node_t *node;   // the element the picture is behind
    os64_page_ref_t src;            // resolved as an image's `src` is, a data: address whole
} os64_page_background_t;

int32_t os64_page_nbackgrounds(const os64_page_t *page);
const os64_page_background_t *os64_page_background(const os64_page_t *page, int32_t i);
int32_t os64_page_background_for(const os64_page_t *page, const os64_html_node_t *node);

// ── The page's style sheets ─────────────────────────────────────────────
//
// Every sheet the page names, in its shadow trees too, in SHADOW-INCLUDING
// ORDER — the document's order, a host's shadow tree before its children —
// which within any one tree is the order the cascade ranks them in (GARB.md;
// SHADOW_DOM.md § 6): a `style` element, whose text is its
// children as libhtml keeps them, and a `link` whose `rel` holds the token
// `stylesheet` and not `alternate` (an alternate sheet is off until a
// person picks it), with an `href` that is not empty or white space,
// resolved against the base for the reason every reference is. A `type`
// that is neither empty nor `text/css` names a language this browser does
// not read, and a `disabled` link is off: neither is listed. `media` is as
// written, NULL when absent — judging it is the cascade's, since a resize
// changes the answer. SVG `style` elements participate in the same document order.
typedef struct {
    const os64_html_node_t *node;   // the `style` or the `link`
    bool linked;                    // a `link`: its sheet is at `href`
    os64_page_ref_t href;           // a `link`'s, resolved; refused says why
    const char *media;
    // The root of the tree the element is in — the document node, or a
    // shadow root — whose elements the sheet styles (garb_scope_in_t).
    const os64_html_node_t *scope;
} os64_page_sheet_t;

// Whether `node` names a sheet by the rule above, as its tree stands now,
// its `href` left unresolved: what a script's document.styleSheets lists.
bool os64_page_names_sheet(const os64_html_node_t *node);
int32_t os64_page_nsheets(const os64_page_t *page);
const os64_page_sheet_t *os64_page_sheet(const os64_page_t *page, int32_t i);
// The sheets `doc` names as its tree stands now, by the rule above and in
// the order a model built now would list them, without building one: for a
// page still being parsed, whose sheets are sent for as the parse reveals
// them. `document_url` is os64_page_build's. Each is handed to `each`, its
// `href` valid only during the call; `each` answers false to stop. The
// count handed over, or -1 when there was no memory to look.
int32_t os64_page_sheets_in(const os64_html_document_t *doc, const char *document_url,
                            bool (*each)(void *ctx, const os64_page_sheet_t *sheet), void *ctx);

// The element `name` names exactly, as it is: IDs take precedence over legacy
// <a name> matches; first in tree order wins within each group. NULL means
// absent or incomplete. Use os64_page_resolve_fragment for an address's
// fragment, which decodes and has the empty and "top" fallbacks.
const os64_html_node_t *os64_page_anchor(const os64_page_t *page, const char *name);

// HTML's indicated part of the document for `fragment`, as the address
// spells it, without its '#': the element it names as spelled, else the one
// its percent-decoding names. OK with *node == NULL means the document top
// (an empty fragment, or one decoding to "top" in any case); OK with a node
// means that exact target. NO_ANCHOR leaves the reader in place. Nonempty
// lookups on an absent/incomplete model return NO_MEMORY, even if a partial
// index has a match, and so does a decoding there was no memory for. The
// destination document owns the node.
os64_page_reason_t os64_page_resolve_fragment(const os64_page_t *page,
                                             const char *fragment,
                                             const os64_html_node_t **node);

// ── Filling it in ───────────────────────────────────────────────────────
//
// A PERSON'S EDIT IS KEPT APART FROM THE MODEL, keyed by the node it belongs
// to and never by an index, so the model can be rebuilt from the tree
// without losing its value. Initial and edited text use the same type
// sanitizer. Front ends needing intermediate invalid input retain their
// editing buffer separately from this normalized value. The input length
// includes embedded U+0000 bytes; they survive text sanitization but make
// numeric, date/time and color strings invalid for their scalar grammars.
//
// A resize does not require a model rebuild; a document change does.
//
// THESE ARE A PERSON'S EDITS, so they refuse what a person cannot do in a
// browser: text goes only into a control a person types into (a textarea,
// or an input whose type takes typed text, a range or a colour) and never
// into a tick's, a button's or a hidden field's value; a `disabled` control
// takes no edit at all, and a `readonly` one takes no text; a disabled option
// cannot be chosen. The rule lives here and not in each face because a rule
// every face must remember is a rule some face forgets. A tick of a
// checkbox also clears its indeterminate flag, as a person's click does.
//
// Clearing a one-line single-choice list's choice hands the answer to its
// first enabled option, which is the selection rule the standard applies
// when the page itself leaves one unmarked.
//
// Each returns 0, or a negative OS64_PAGE_REASON_*: NO_CONTROL for an index
// that names no control, WRONG_KIND for a control or option of the wrong
// kind, DISABLED or READONLY for one the page took away, NO_MEMORY for
// memory it could not get, STALE when the tree changed. Failure preserves published values and
// selections. Incomplete models reject edits and form submission with
// NO_MEMORY. File selection has no text setter.
int64_t os64_page_set_text(os64_page_t *page, int32_t control, const char *utf8, size_t len);
int64_t os64_page_set_checked(os64_page_t *page, int32_t control, bool on);
int64_t os64_page_set_chosen(os64_page_t *page, int32_t control, int32_t option, bool on);

// Put a form back the way the page wrote it, which is what a reset button
// does. The door never does this itself — activating a reset button is
// answered with OS64_PAGE_NOTHING and OS64_PAGE_REASON_RESET, because
// libpage states facts and a face decides — so a face that draws the button
// calls this. `form` -1 resets the controls that belong to no form.
// Normalized defaults are retained at build time; reset allocates nothing.
// An incomplete model is refused without discarding edits.
int64_t os64_page_reset(os64_page_t *page, int32_t form);

// An attribute mutation observes control transitions at this call, including
// transitions made between property reads. Input modes, constraints, radio
// groups and select choices are staged with the attributes. Returns HTML
// status codes; state-cap exhaustion is OS64_HTML_NO_MEMORY. Failure preserves
// attributes, both revisions, dirty state and published borrowed values.
// Ordinary owned elements accept attributes too; remove ignores value/len.
int64_t os64_page_node_set_attr(os64_page_state_t *state, const os64_html_node_t *node,
                                const char *name, const char *value, size_t len, bool remove);
// The same by namespace (NULL for none) and the local part of `name`, as
// setAttributeNS and removeAttributeNS address an attribute: a new one
// takes `name` and `ns`, an existing one keeps its own qualified name. One
// in no namespace is staged as os64_page_node_set_attr stages a change; one
// in a namespace changes no control's state (libpage's controls read the
// attributes in no namespace) and goes straight to the tree.
int64_t os64_page_node_set_attr_ns(os64_page_state_t *state, const os64_html_node_t *node, const char *ns,
                                   const char *name, const char *value, size_t len, bool remove);

/* State-aware tree verbs retain libhtml's placement rules/status codes and
 * normalize the radio/select effects of each move without changing dirty
 * flags. Reservations precede tree mutation; refusal preserves both tree
 * and control state. State allocation refusals answer OS64_HTML_NO_MEMORY.
 * Calls are serialized with the group's other operations. Cross-document
 * insertion/adoption requires source and destination states in the same
 * state group and migrates dirty records before publishing to model readers.
 * replace_children accepts an ELEMENT or FRAGMENT parent and a detached,
 * freshly prepared replacement node/fragment (NULL: empty). It reserves
 * once, inserts before the original children, then removes those children;
 * the successful tree commit cannot be followed by a state allocation
 * refusal. Detached preparation belongs to the caller's document budget. */
/* Explicit adoption uses the same state transaction as insertion. */
int64_t os64_page_node_adopt(os64_page_state_t *state, os64_html_node_t *document,
                             os64_html_node_t *node);
int64_t os64_page_node_insert(os64_page_state_t *state, os64_html_node_t *parent,
                              os64_html_node_t *node, os64_html_node_t *before);
int64_t os64_page_node_replace(os64_page_state_t *state, os64_html_node_t *parent,
                               os64_html_node_t *node, os64_html_node_t *old);
int64_t os64_page_node_remove(os64_page_state_t *state, os64_html_node_t *node);
int64_t os64_page_node_replace_children(os64_page_state_t *state, os64_html_node_t *parent,
                                        os64_html_node_t *replacement);

// Clone an owned non-DOCUMENT node into the same document, or import from an
// explicit source state into the destination. The detached result has INPUT current
// value/checkedness and their dirty flags, and TEXTAREA current value/dirty
// flag. Other control state starts from cloned markup. Deep cloning includes
// descendant and template-content controls. Status uses HTML codes; a state
// allocation refusal is OS64_HTML_NO_MEMORY. Refusal preserves source state,
// published values and both revisions; detached HTML preparation may remain
// charged to the document. Cloning does not change either revision. Status
// may be NULL; a failed call returns NULL.
os64_html_node_t *os64_page_node_import(os64_page_state_t *destination,
                                        const os64_page_state_t *source,
                                        const os64_html_node_t *node, bool deep, int64_t *status);
os64_html_node_t *os64_page_node_clone(os64_page_state_t *state,
                                       const os64_html_node_t *node, bool deep,
                                       int64_t *status);

// State-aware CharacterData mutation, with libhtml's text contract/statuses.
// Clean textarea clones keep a current value independently of their markup.
// These text and tree entrances observe each real direct child mutation before
// another read, including changes restored between reads. Direct libhtml
// calls can reconcile the observed text but cannot reconstruct that history.
// Failure preserves text, control state, published values and both revisions.
int64_t os64_page_node_set_text(os64_page_state_t *state, os64_html_node_t *node,
                                const char *utf8, size_t len);
// libhtml's replace data, split and normalize (os64_html_replace_data,
// os64_html_split_text, os64_html_normalize: UTF-16 offsets, the live range
// steps). replace_data keeps set_text's state contract for the text a
// parent holds. Splitting a Text node and normalizing keep every parent's
// text as it was, so they change no control's value or default and plan
// nothing: a failed split changes nothing, and a normalize that fails has
// merged the runs before the one it failed on and left that one whole.
int64_t os64_page_node_replace_data(os64_page_state_t *state, os64_html_node_t *node, uint32_t offset,
                                    uint32_t count, const char *utf8, size_t len);
int64_t os64_page_node_split_text(os64_page_state_t *state, os64_html_node_t *node, uint32_t offset,
                                  os64_html_node_t **out);
int64_t os64_page_node_normalize(os64_page_state_t *state, os64_html_node_t *node);
// A script assigns by node, including detached and never-inserted controls.
// Disabled, readonly and hidden controls accept these assignments. Value
// mode decides storage: text/textarea use dirty state; hidden/button/tick
// values write the HTML value attribute; a file accepts only empty. Select
// value chooses the first matching option, or clears its selection.
// Checkedness is every input's (HTML § 4.10.5), though only a checkbox's
// and a radio's is shown, sent or grouped: a script may set a text input's,
// and it is the input's still when its type becomes checkbox. selectedIndex
// is for select, with an out-of-range index clearing it (including -1).
// Options are keyed by node.
// WRONG_KIND refuses foreign nodes, unsupported kinds and invalid arguments;
// NO_MEMORY includes state cap and HTML budget exhaustion. Failure changes
// neither state, published views nor the HTML version.
int64_t os64_page_node_set_value(os64_page_state_t *state, const os64_html_node_t *node,
                                 const char *utf8, size_t len);
int64_t os64_page_node_set_checked(os64_page_state_t *state, const os64_html_node_t *node,
                                   bool on);
int64_t os64_page_node_set_selected_index(os64_page_state_t *state,
                                          const os64_html_node_t *node, int32_t index);
// Current dirty getters allocate nothing. After an HTML change, reading a
// dirty value re-sanitizes it for its current type and constraints, with all
// replacements staged before publication; file observation clears its value.
// Reading an untouched default value may cache sanitized bytes within the
// cap; failure preserves outputs and cache.
// The returned bytes last until the node's value is successfully changed,
// its default cache is refreshed after an HTML mutation, or state is freed.
// Getter cache refresh alone does not advance the control-state revision;
// effective dirty-value re-sanitization does. An unchanged assignment retains
// the published bytes. Person/script origin is retained separately because
// length validation applies only after a person edit. These verbs observe
// the current tree: transitions
// between input value modes that happen entirely between observations need
// os64_page_node_set_attr at each attribute mutation.
int64_t os64_page_node_value(os64_page_state_t *state, const os64_html_node_t *node,
                             const char **value, size_t *len);
int64_t os64_page_node_checked(os64_page_state_t *state, const os64_html_node_t *node,
                               bool *on);
int64_t os64_page_node_selected_index(os64_page_state_t *state,
                                      const os64_html_node_t *node, int32_t *index);
// An input's indeterminate flag (HTML § 4.10.5): false until a script sets
// it; no attribute stands for it, and a clone copies it. A person's
// tick of a checkbox (os64_page_set_checked) clears it. Setting it changes
// the control-state revision when it changes. WRONG_KIND for a node that
// is not an input; NO_MEMORY when its record cannot be kept, and then
// nothing changes.
int64_t os64_page_node_indeterminate(os64_page_state_t *state, const os64_html_node_t *node, bool *on);
int64_t os64_page_node_set_indeterminate(os64_page_state_t *state, const os64_html_node_t *node, bool on);
// An input's value as a number (HTML § 4.10.5.4), by node: valueAsNumber,
// valueAsDate, stepUp and stepDown, over the conversions an input's min,
// max and step are read by. `applies` says whether the member applies to
// the input's type, which the binding answers with NaN, null or an
// InvalidStateError when it does not; nothing changes then. WRONG_KIND for
// a node that is not an input, or a foreign one; NO_MEMORY as
// os64_page_node_value and os64_page_node_set_value.
typedef enum { OS64_PAGE_AS_NUMBER, OS64_PAGE_AS_DATE } os64_page_as_t;
// The value's number, NaN when it does not convert: valueAsNumber's (a
// month a count of months since January 1970), or the time value of
// valueAsDate's Date (a month its first midnight, UTC). valueAsNumber
// applies to number, range and the date and time types, valueAsDate to
// date, month, week and time.
int64_t os64_page_node_value_as(os64_page_state_t *state, const os64_html_node_t *node, os64_page_as_t as,
                                double *number, bool *applies);
// Setting it: the type's string for `number`, through
// os64_page_node_set_value; the empty string for NaN, and for a number
// the type cannot spell (a date before year 1 or after 275760, the years
// the value's number is read through; Blink's last is 275760-09-13). An
// infinite number is the caller's TypeError, and WRONG_KIND here.
int64_t os64_page_node_set_value_as(os64_page_state_t *state, const os64_html_node_t *node, os64_page_as_t as,
                                    double number, bool *applies);
// stepUp(n), or stepDown(n) when `down`. They apply to valueAsNumber's
// types, and not to an input whose step is `any`, which has no allowed
// value step (the same InvalidStateError). A step past the min or the max
// stops at the grid point inside it; one with no grid point between them,
// one that would move a number the wrong way, or one past the largest
// double changes nothing.
int64_t os64_page_node_step(os64_page_state_t *state, const os64_html_node_t *node, int32_t n, bool down,
                            bool *applies);
// Constraint validation (HTML § 4.10.20), by node, judged from the node and
// the live state, so a control no model holds (one a script made and never
// attached) is judged too. One judge answers these verbs and a submission's
// validation (os64_page_activate), which asks it control by control.
//
// The flags, one per ValidityState member that is not `valid`.
enum {
    OS64_PAGE_VALIDITY_MISSING = 1u << 0,
    OS64_PAGE_VALIDITY_TYPE = 1u << 1,
    OS64_PAGE_VALIDITY_PATTERN = 1u << 2,
    OS64_PAGE_VALIDITY_TOO_LONG = 1u << 3,
    OS64_PAGE_VALIDITY_TOO_SHORT = 1u << 4,
    OS64_PAGE_VALIDITY_UNDERFLOW = 1u << 5,
    OS64_PAGE_VALIDITY_OVERFLOW = 1u << 6,
    OS64_PAGE_VALIDITY_STEP = 1u << 7,
    OS64_PAGE_VALIDITY_BAD_INPUT = 1u << 8,
    OS64_PAGE_VALIDITY_CUSTOM = 1u << 9,
};
// HTML's pattern is a regular expression of the script engine's (§
// 4.10.5.3.6), so the caller matches it: 1 when `value` (UTF-8, `len`
// bytes) matches the whole of `pattern`, 0 when it does not, -1 when the
// pattern does not compile, which HTML judges as no constraint. A NULL
// matcher judges no pattern, as the model's own validation of a
// submission does (os64_page_activate).
typedef int (*os64_page_pattern_t)(void *opaque, const char *pattern, const char *value, size_t len);
// willValidate: whether the node is a candidate for constraint validation —
// an input, textarea, select or button not barred (a type that is not a
// field, a button that does not submit, disabled, an input or textarea
// with `readonly` whatever the input's type, in a datalist). False for a
// fieldset or an output, which have
// only a custom validity. WRONG_KIND for any other node or a foreign one.
int64_t os64_page_node_will_validate(os64_page_state_t *state, const os64_html_node_t *node, bool *will);
// The node's flags. A barred control has its flags still (a disabled
// control keeps its custom error), but for valueMissing, which a field a
// person cannot type into does not suffer; willValidate decides whether
// they count.
// May read the value, so NO_MEMORY as os64_page_node_value; WRONG_KIND as
// will_validate.
int64_t os64_page_node_validity(os64_page_state_t *state, const os64_html_node_t *node, os64_page_pattern_t matcher,
                                void *opaque, uint32_t *flags);
// The sentence for `flags`' first flag in ValidityState's order, or the
// custom message when CUSTOM is among them, into `out` (cut to `cap`
// between characters, terminated); "" for no flags. Plain ASCII apart from
// a custom message, which is the page's own UTF-8 and may hold a NUL that
// ends it here: os64_page_node_custom_validity has its whole bytes.
int64_t os64_page_node_validation_message(os64_page_state_t *state, const os64_html_node_t *node, uint32_t flags,
                                          char *out, size_t cap);
// setCustomValidity: the node's custom message, "" for none, kept until
// set again (a reset keeps it; a clone does not copy it). Input, textarea,
// select, button, fieldset and output; WRONG_KIND for any other node;
// NO_MEMORY when it cannot be kept, and then the old one stays.
int64_t os64_page_node_set_custom_validity(os64_page_state_t *state, const os64_html_node_t *node,
                                           const char *utf8, size_t len);
// The custom message as it was set, all `len` bytes ("" and 0 for none),
// borrowed until it is set again or the state is freed. WRONG_KIND as
// will_validate.
int64_t os64_page_node_custom_validity(os64_page_state_t *state, const os64_html_node_t *node, const char **message,
                                       size_t *len);
// A text control's selection (HTML § 4.10.6), by node, in UTF-16 code
// units of its value: collapsed at 0 until something moves it; at the
// value's end once a value that differs is set; else where a script, or
// the host for the field a person moved its caret in, last set it. A read
// clamps it to the value as it stands, and keeps the clamp. Setting it is
// HTML's "set the selection range": the end clamped to the value, a start
// past the end made the end. It is the record a field's caret is synced
// with, by the host (yonder's forms), and moves no widget itself; it
// changes no control-state revision. WRONG_KIND for
// a node that is not a textarea or an input of type text, search, tel, url
// or password; NO_MEMORY when the value cannot be read (or, setting, the
// record kept), and then nothing changes.
typedef enum {
    OS64_PAGE_DIRECTION_NONE = 0, OS64_PAGE_DIRECTION_FORWARD, OS64_PAGE_DIRECTION_BACKWARD
} os64_page_direction_t;
int64_t os64_page_node_selection(os64_page_state_t *state, const os64_html_node_t *node, uint32_t *start,
                                 uint32_t *end, os64_page_direction_t *direction);
int64_t os64_page_node_set_selection(os64_page_state_t *state, const os64_html_node_t *node, uint32_t start,
                                     uint32_t end, os64_page_direction_t direction);
// How many times the selection has been set or moved by a value: a host
// that keeps a caret in step with it tells a set that wrote the numbers the
// record already held (setSelectionRange(0, 0) on a control at 0) from no
// set at all. 0 for a control never set or moved, or a node without one.
uint32_t os64_page_node_selection_writes(os64_page_state_t *state, const os64_html_node_t *node);
// An option's selectedness (HTML § 4.10.10), by node. Read: in a select
// without `multiple`, whether it is the option selectedIndex names (a
// one-line select's first enabled option when nothing is selected); else
// its own. Set (the `selected` setter): its selectedness and dirtiness,
// then its select asks for a reset; in a select without `multiple` that is
// selectedIndex set to it when on, and when off, the option deselected and
// the select's fallback to its first enabled option restored. WRONG_KIND
// for a node that is not an option of this state's document.
int64_t os64_page_node_option_selected(os64_page_state_t *state, const os64_html_node_t *option, bool *on);
int64_t os64_page_node_set_option_selected(os64_page_state_t *state, const os64_html_node_t *option, bool on);
// The Option factory's selectedness (HTML § 4.10.10, `new Option(...)`):
// set, and the option left clean, so a `selected` attribute added or
// removed later is followed as for a parsed option. WRONG_KIND for a node
// that is not an option of this state's document, or one a select holds.
int64_t os64_page_node_init_option_selected(os64_page_state_t *state, const os64_html_node_t *option, bool on);
// A select's list of options (HTML § 4.10.7) in tree order, skipping the
// subtrees the list-of-options algorithm skips: NULL starts the walk and
// ends it, and a node that is not a select has none. The select whose list
// holds `option`, NULL when none does.
const os64_html_node_t *os64_page_option_next(const os64_html_node_t *select, const os64_html_node_t *previous);
const os64_html_node_t *os64_page_option_select(const os64_html_node_t *option);

// ── The door ────────────────────────────────────────────────────────────

typedef enum {
    OS64_PAGE_ACTIVATE_LINK = 0,   // follow link `index`
    OS64_PAGE_ACTIVATE_CONTROL,    // press control `index`
    OS64_PAGE_ACTIVATE_IMPLICIT,   // Enter while in control `index`
    // Follow the refresh this page declares; `index` is not read. NOTHING
    // with OS64_PAGE_REASON_NO_REFRESH for a page that declares none.
    OS64_PAGE_ACTIVATE_REFRESH,
    // Send form `index` itself, as a script's form.submit() does: no
    // submitter, so no button's overrides and no button's name in the data,
    // and no constraint validation (HTML's "submitted from submit() method").
    OS64_PAGE_ACTIVATE_FORM,
} os64_page_activation_t;

typedef struct {
    os64_page_activation_t how;
    int32_t index;
    // Where an image button was clicked, which is what it sends instead of
    // a value. A keyboard's answer to that question is the origin.
    int32_t x, y;
} os64_page_what_t;

typedef enum {
    OS64_PAGE_NAVIGATE = 0,   // go somewhere, possibly carrying a body
    OS64_PAGE_FRAGMENT,       // move inside this document; no fetch
    OS64_PAGE_NOTHING,        // the standard says a browser does nothing
    OS64_PAGE_REFUSED,        // the page named something that cannot be done
} os64_page_verdict_t;

typedef struct {
    const char *url;             // NAVIGATE: where to; owned by the request
    const char *fragment;        // the `#name` as the address spells it, no '#'; `url` has none
    bool has_fragment;
    os64_page_method_t method;
    os64_page_enctype_t enctype;
    const char *content_type;    // what the enctype implies, boundary included
    const void *body;            // POST: the bytes, owned by the request
    size_t body_len;
    // THE SCHEME, spelled, so a face never has to pick an address apart to
    // learn whether it is one its fetch library can carry.
    char scheme[OS64_URL_SCHEME_MAX];
    // THE FACTS A FACE MUST KNOW BEFORE IT SENDS. `downgrade`: the page was
    // reached over https and this request is not, so whatever was typed goes
    // out in the clear. `leaves_machine`: performing this puts bytes on a
    // network, which a `mailto:`, a `data:` and a `javascript:` do not.
    // libpage never asks a person anything; the confirm is the face's.
    bool downgrade;
    bool leaves_machine;
    // FRAGMENT: document-owned node to move to, or NULL for the top.
    const os64_html_node_t *anchor;
    // NOTHING and REFUSED: which rule said no, and for INVALID the control
    // that failed so a face can put the cursor on it. -1 when none.
    os64_page_reason_t reason;
    int32_t control;
    // THE FACE'S WORD, false from libpage: the form was aimed at another
    // window, which could not take it, and its answer comes in its own
    // place. It goes with the request so that the page the answer makes can
    // say so, however long the request waits.
    bool in_place;
    // THE FACE'S WORD too, false from libpage: whoever answers is not told
    // which page the form was on, in `Referer` or in `Origin`.
    bool no_referrer;
    // THE FACE'S WORD too, false from libpage: the form starts a window
    // that has no opener.
    bool unopened;
} os64_page_request_t;

// EVERYTHING IN LIBPAGE'S RULES RUNS HERE AND NOWHERE ELSE: form ownership,
// the submitter and its overrides, validation, the entry list, the encoding,
// and the standard's table of what each scheme and method does with the
// data. The wire never sees anything this did not produce.
//
// `out` is filled in whatever the verdict, and owns whatever it points at:
// free it with os64_page_request_free when done, including after NOTHING and
// REFUSED.
os64_page_verdict_t os64_page_activate(const os64_page_t *page, os64_page_what_t what,
                                       os64_page_request_t *out);
// The same for a submission the page's scripts validated before its submit
// event (os64_dom_form_validate, or the binding's own submit): HTML
// validates once, there, so what a submit listener changes after it cannot
// refuse the submission, and the model does not validate it again.
os64_page_verdict_t os64_page_activate_validated(const os64_page_t *page, os64_page_what_t what,
                                                 os64_page_request_t *out);
// The same for a link read at its click: what LINK answers for the model's
// row of that link, whether or not the model still has one. Which node a
// `#name` is, is asked of the page as it is now. NULL, a read that had no
// memory, is refused with NO_MEMORY.
os64_page_verdict_t os64_page_activate_link_ask(const os64_page_t *page, const os64_page_link_ask_t *ask,
                                                os64_page_request_t *out);
void os64_page_request_free(os64_page_request_t *request);
// A FORM AS IT WAS SENT, read whole at its submission as HTML reads it: its
// entry list, address, method and encoding (`request`, with `verdict`), and
// what a host aims it with. The page may change or remove any of it before
// the host acts, and none of that moves this. It holds no node: `request`
// names no anchor and no control, and `invalid`, the control that failed
// (reason INVALID), is borrowed from the document.
typedef struct {
    os64_page_verdict_t verdict;     // NAVIGATE, NOTHING or REFUSED
    os64_page_request_t request;
    const char *target;              // what it is aimed at (os64_page_target)
    const char *rel;                 // the form's; NULL without one, as `target` is
    const os64_html_node_t *invalid; // NULL when none failed
} os64_page_form_ask_t;
// `what`, a CONTROL, IMPLICIT or FORM ask, read from a model the host
// keeps: os64_page_activate's answer, or os64_page_activate_validated's.
// `address` is the document's own (os64_page_link_ask's), which a form with
// no action is sent to. NULL when there was no memory to keep it.
os64_page_form_ask_t *os64_page_form_read(const os64_page_t *page, os64_page_what_t what, bool validated,
                                          const char *address);
// A submission already decided: `form` sent by `submitter`, or by itself
// with NULL, which nothing validates. HTML asks whether the button may
// submit before the page's submit event and not again, so what a listener
// then does to the button stops nothing: its attributes still say how the
// form goes, and its entry goes with the form while it is that form's submit
// button and not disabled (Chrome 159's answers, kit
// frames-f3/named/chrome_nt_sub.txt). `validated` says its constraints were
// judged before that event; false judges a submitter's here. A model is
// built of `doc` over `state` for the read, against `fallback` as
// os64_page_link_ask reads.
os64_page_form_ask_t *os64_page_form_ask(const os64_html_document_t *doc, const char *fallback, const char *address,
                                         os64_page_state_t *state, const os64_html_node_t *form,
                                         const os64_html_node_t *submitter, bool validated);
void os64_page_form_ask_free(os64_page_form_ask_t *ask);
// The submitter os64_page_activate would take for a button pressed or Enter
// in a field (its own first question, asked alone): the control's index, -1
// when the form submits itself. False when the ask would submit nothing,
// and for any ask but those two (a form submitting itself has no
// submitter; a link or a refresh is no submission). A host that
// validates a person's submission before its submit event asks it, so the
// validation knows the submission is happening and whose it is.
bool os64_page_submitter(const os64_page_t *page, os64_page_what_t what, int32_t *submitter);

#pragma GCC visibility pop

#endif // OS64_PAGE_H
