// test_libpage_host.c — markup in, the REQUEST out, checked on the host.
//
// THIS FILE IS THE DURABLE ARTEFACT. The first draft of this work stored its
// specification reading inside a renderer marked throwaway, and sixty-two
// review findings' worth of it would have gone with the file. A case here
// outlives every front end written over the library: the same markup must
// produce the same bytes whether a page is drawn in cells or in pixels.
//
// Cases name the local inventory of specification steps. The printed ratio
// measures that inventory's test references, not conformance or branch
// completeness; independent regressions also check state and failure rules.

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "html/html.h"
#include "page/page.h"
#include "os64/url.h"   // OS64_URL_REF_MAX: the long-address cases are sized from it

// libos64's formatter is linked for the URL resolver's sake and reaches for
// the write syscall on printing paths nothing here calls. Answering "all of
// it went out" keeps the link honest without inventing an output.
int64_t os64_write(int32_t handle, const void *buf, size_t len)
{
    (void)handle;
    (void)buf;
    return (int64_t)len;
}

// ── Allocation, and failing it on purpose ───────────────────────────────

static size_t allocations, fail_at, live;
static bool fail_single;

// Library lifetime faults end the program. The badge distinguishes the
// intentional fatal probe from an unrelated exit in the ordinary suite.
void os64_exit(int32_t code)
{
    fprintf(stderr, "libpage host fatal exit: 0x%08x\n", (unsigned)code);
    exit(3);
}
void *os64_malloc(size_t size)
{
    allocations++;
    if (fail_at != 0 && (fail_single ? allocations == fail_at : allocations >= fail_at))
        return NULL;
    void *at = malloc(size != 0 ? size : 1);
    if (at != NULL)
        live++;
    return at;
}

void *os64_calloc(size_t count, size_t size)
{
    void *at = os64_malloc(count * size);
    if (at != NULL)
        memset(at, 0, count * size);
    return at;
}

void *os64_realloc(void *ptr, size_t size)
{
    allocations++;
    if (fail_at != 0 && (fail_single ? allocations == fail_at : allocations >= fail_at))
        return NULL;
    void *at = realloc(ptr, size != 0 ? size : 1);
    if (at != NULL && ptr == NULL)
        live++;
    return at;
}

void os64_free(void *ptr)
{
    if (ptr != NULL)
        live--;
    free(ptr);
}

// ── The steps, per family ───────────────────────────────────────────────
//
// Each is one rule of the standard that libpage decides. A case names the
// ones it exercises; anything with no case is what the coverage number is
// counting, so a step added here without a case LOWERS it on purpose.

typedef struct {
    const char *id;
    const char *rule;
    bool covered;
} PStep;

static PStep steps[] = {
    // A. The base and reference resolution (§4.2.3, URL §5)
    {"A1", "the first base with an href wins", false},
    {"A2", "an empty base href is the document's own address", false},
    {"A3", "a base in the body counts, wherever libhtml kept it", false},
    {"A4", "a relative reference resolves against the base", false},
    {"A5", "an empty reference names the document itself", false},
    {"A6", "a scheme-default port is never spelled into a link", false},
    {"A7", "a reference that does not resolve is a refusal", false},
    {"A8", "a reference longer than an address may be is a refusal", false},
    {"A9", "an absolute reference ignores the base", false},
    {"A10", "a scheme-relative reference takes the base's scheme", false},
    {"A11", "a query-only reference keeps the base's path", false},
    {"A12", "dot segments are resolved away", false},
    {"A13", "a fragment is carried beside the address, never in it", false},
    {"A14", "the fragment is matched decoded", false},
    {"A15", "a base that will not resolve leaves the document's own", false},
    {"A16", "an opaque URL normalizes its scheme and preserves its payload", false},

    // B. Form owner (§4.10.17.3)
    {"B1", "the nearest form ancestor owns a control", false},
    {"B2", "form= names a form by id anywhere in the document", false},
    {"B3", "a form= naming nothing leaves the control in no form", false},
    {"B4", "form= outranks the nearest ancestor", false},
    {"B5", "an id that names a non-form leaves the control in no form", false},
    {"B6", "a control outside every form belongs to none", false},
    {"B7", "a parser-inserted owner can be outside the ancestor chain", false},

    // C. The submitter (§4.10.21.2, §4.10.21.3)
    {"C1", "input type=submit is a submitter", false},
    {"C2", "a button element with no type is a submitter", false},
    {"C3", "input type=image is a submitter", false},
    {"C4", "a button with type=button submits nothing", false},
    {"C5", "a button with type=reset clears the form", false},
    {"C6", "implicit submission fires the form's default button", false},
    {"C7", "the default button is the first in tree order", false},
    {"C8", "a default button inside a hidden subtree still applies", false},
    {"C9", "a default button bound by form= from document scope applies", false},
    {"C10", "a disabled default button does nothing", false},
    {"C11", "no submit button and two blocking fields does nothing", false},
    {"C12", "no submit button and one blocking field submits the form", false},
    {"C13", "readonly does not exempt a field from blocking", false},
    {"C14", "a disabled control activated does nothing", false},
    {"C15", "formaction overrules the form's action", false},
    {"C16", "formaction=\"\" is the page's own address", false},
    {"C17", "formmethod overrules the form's method", false},
    {"C18", "formenctype overrules the form's enctype", false},
    {"C19", "formnovalidate overrules the form's validation", false},

    // D. Constructing the entry list (§4.10.21.4)
    {"D1", "entries go out in tree order", false},
    {"D2", "a hidden input is in the same list as a visible one", false},
    {"D3", "a control under a hidden attribute is still submitted", false},
    {"D4", "a control with a datalist ancestor is skipped", false},
    {"D5", "a disabled control is skipped", false},
    {"D6", "a disabled fieldset ancestor disables its controls", false},
    {"D7", "the first legend of a disabled fieldset is exempt", false},
    {"D8", "a submit control that is not the submitter is skipped", false},
    {"D9", "an unchecked checkbox or radio is skipped", false},
    {"D10", "a control with no name is skipped", false},
    {"D11", "a select sends every selected option", false},
    {"D12", "a disabled option is never sent", false},
    {"D13", "a disabled optgroup disables its options", false},
    {"D14", "an option with no value sends its text", false},
    {"D15", "a tick with no value attribute sends on", false},
    {"D16", "a tick with value=\"\" sends the empty string", false},
    {"D17", "a radio group is one name under one owner", false},
    {"D18", "an image button sends name.x and name.y", false},
    {"D19", "a nameless image button sends x and y", false},
    {"D20", "a file input sends its filename", false},
    {"D21", "_charset_ sends the selected encoding", false},
    {"D22", "dirname sends the field's direction", false},
    {"D23", "dir=auto reads the value's first strong character", false},
    {"D24", "a readonly control is sent", false},
    {"D25", "line breaks are normalised to CRLF", false},

    // E. The encoding (§4.10.21.7-9)
    {"E1", "accept-charset picks the first label we support", false},
    {"E2", "an unsupported label is passed over", false},
    {"E3", "the document's encoding is the fallback", false},
    {"E4", "urlencoded's safe set is alphanumerics and *-._", false},
    {"E5", "urlencoded sends a space as +", false},
    {"E6", "an unencodable code point becomes a numeric reference", false},
    {"E7", "a numeric reference is then percent-encoded", false},
    {"E8", "multipart writes one part per entry", false},
    {"E9", "a multipart file part carries a filename", false},
    {"E10", "text/plain writes name=value lines", false},
    {"E11", "an invalid enctype is urlencoded", false},
    {"E12", "a UTF-16 selection becomes UTF-8 before anything is sent", false},

    // F. Method, action, and where the data goes (§4.10.21.3)
    {"F1", "an absent or invalid method is get", false},
    {"F2", "a dialog method sends nothing", false},
    {"F3", "a formmethod=dialog sends nothing", false},
    {"F4", "an absent action means the document's own address", false},
    {"F5", "http GET replaces the action's query", false},
    {"F6", "the action's fragment is kept", false},
    {"F7", "http POST carries the body and its content type", false},
    {"F8", "a data: GET mutates the query", false},
    {"F9", "a data: POST navigates with no data", false},
    {"F10", "ftp navigates with no data, whatever the method", false},
    {"F11", "javascript navigates with no data", false},
    {"F12", "mailto GET puts the list in the headers, + as %20", false},
    {"F13", "mailto POST puts the list in a body header", false},
    {"F14", "any other scheme is a refusal by name", false},
    {"F15", "a query longer than an address may be is a refusal", false},

    // G. Links and fragment navigation (§4.6, §7.4.2.2)
    {"G1", "a link to another address is a fetch", false},
    {"G2", "a link into this document is a move", false},
    {"G3", "# is the top of the document", false},
    {"G4", "#top is the top when nothing claims the name", false},
    {"G5", "an id claims a fragment before an a-name does", false},
    {"G6", "an old-style a-name claims a fragment", false},
    {"G7", "an unclaimed fragment moves nowhere", false},
    {"G8", "an area with an href is a link", false},

    // H. Value sanitization (§4.10.5.1)
    {"H1", "a single-line field has its line breaks removed", false},
    {"H2", "url and email strip surrounding whitespace too", false},
    {"H3", "a multiple email strips each address", false},
    {"H4", "hidden is verbatim", false},
    {"H5", "a textarea's value is its child text", false},
    {"H6", "a number that does not parse holds nothing", false},
    {"H7", "a date that does not parse holds nothing", false},
    {"H8", "a valid date is kept", false},
    {"H9", "a week is checked against the year's week count", false},
    {"H10", "a range with no value holds the middle of its span", false},
    {"H11", "a colour that is not one becomes black", false},
    {"H12", "an unknown type is text", false},
    {"H13", "a select holds its first selected option", false},
    {"H14", "an edit replaces the page's own value", false},

    // I. Constraint validation (§4.10.20)
    {"I1", "a required empty field blocks submission", false},
    {"I2", "novalidate skips validation", false},
    {"I3", "a required radio group needs one ticked", false},
    {"I4", "a required select needs a real option", false},
    {"I5", "readonly bars a control from validation", false},
    {"I9", "readonly bars an input of any type, applying or not", false},
    {"I6", "disabled bars a control from validation", false},
    {"I7", "maxlength applies to what a person typed", false},
    {"I8", "validation runs before the method is looked at", false},

    // J. Facts, not questions
    {"J1", "an https page submitting to http is a downgrade", false},
    {"J2", "an https page submitting to https is not", false},
    {"J3", "http and https leave the machine", false},
    {"J4", "mailto and data do not", false},
    {"J5", "the scheme is spelled for the face", false},

    // K. The navigation a document declares (§7.11.3)
    {"K1", "a meta refresh with a time and an address declares one", false},
    {"K2", "the first VALID refresh in tree order wins", false},
    {"K3", "an invalid pragma leaves a later one free to win", false},
    {"K4", "a time with no address names this document", false},
    {"K5", "no digits and no full stop declares nothing", false},
    {"K6", "a leading full stop is a time of zero", false},
    {"K7", "digits and stops past the integer are ignored", false},
    {"K8", "a separator that is not ';' ',' or space declares nothing", false},
    {"K9", "the url keyword is optional", false},
    {"K10", "a partial url keyword becomes part of the address", false},
    {"K11", "a quoted address has its quotes stripped", false},
    {"K12", "an address that will not resolve declares nothing", false},
    {"K13", "the address resolves against the base", false},
    {"K14", "a refresh naming this document is marked as one", false},
    {"K15", "a refresh inside noscript counts", false},
    {"K16", "following a refresh carries the same facts a link does", false},
    {"K17", "a page that declares none has none to follow", false},
    {"K18", "http-equiv is matched without regard to case", false},
};

static PStep *step_named(const char *id)
{
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
        if (strcmp(steps[i].id, id) == 0)
            return &steps[i];
    fprintf(stderr, "FATAL: case names step %s, which is not in the list\n", id);
    exit(2);
}

static void cover(const char *ids)
{
    // A case may name several, comma separated.
    char copy[128];
    snprintf(copy, sizeof(copy), "%s", ids);
    for (char *at = copy; *at != '\0';) {
        char *end = strchr(at, ',');
        if (end != NULL)
            *end = '\0';
        step_named(at)->covered = true;
        if (end == NULL)
            break;
        at = end + 1;
    }
}

// ── Running one case ────────────────────────────────────────────────────

static int checks, failures;
static const char *kPage = "http://host/dir/page.html?old=1";

static void fail(const char *name, const char *fmt, ...)
{
    failures++;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "FAIL %s: ", name);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static os64_html_document_t *parse(const char *html, const char *charset)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = charset;
    os64_html_parser_t *p = os64_html_parser_new(&opt);
    if (p == NULL)
        return NULL;
    if (os64_html_parser_feed(p, html, strlen(html)) != 0) {
        os64_html_parser_destroy(p);
        return NULL;
    }
    return os64_html_parser_finish(p);
}

typedef void (*PSetup)(os64_page_t *page);

typedef struct {
    const char *steps, *name, *html, *charset, *document;
    // WHAT WAS ACTIVATED, spelled so that leaving it out means pressing a
    // control: the enum's own zero is a link, and a case that forgot to say
    // would have quietly asked a different question.
    bool link, implicit, refresh;
    // A script's form.submit(): `index` names the FORM (OS64_PAGE_ACTIVATE_FORM).
    bool form;
    // The markup in this file is UTF-8 and is labelled so unless a case is
    // about the encoding ladder itself, which `sniff` hands to libhtml.
    bool sniff;
    // An index counting back from the end when negative; see `run`.
    int32_t index, x, y;
    PSetup setup;
    // What is expected. A NULL string is not checked.
    os64_page_verdict_t verdict;
    const char *url, *fragment, *body, *type;
    os64_page_reason_t reason;
    bool check_reason, want_anchor, check_anchor;
    // The text of the anchor's first child, when it matters which one.
    const char *anchor_text;
    // Family J's two facts, checked together when asked for, because a case
    // that cares about one of them cares about both.
    bool check_facts, downgrade, leaves;
} PCase;

static const char *verdict_name(os64_page_verdict_t v)
{
    return v == OS64_PAGE_NAVIGATE   ? "NAVIGATE"
           : v == OS64_PAGE_FRAGMENT ? "FRAGMENT"
           : v == OS64_PAGE_NOTHING  ? "NOTHING"
                                     : "REFUSED";
}

static bool text_same(const char *a, const char *b)
{
    return a == NULL || b == NULL ? a == b : strcmp(a, b) == 0;
}

static void run(PCase c)
{
    checks++;
    cover(c.steps);
    os64_html_document_t *doc =
        parse(c.html, c.sniff ? c.charset : c.charset != NULL ? c.charset : "utf-8");
    if (doc == NULL) {
        fail(c.name, "the markup would not parse");
        return;
    }
    os64_page_t *page = os64_page_build(doc, c.document != NULL ? c.document : kPage, NULL, NULL);
    if (page == NULL) {
        fail(c.name, "no page");
        os64_html_document_free(doc);
        return;
    }
    if (os64_page_incomplete(page))
        fail(c.name, "the model came out incomplete");
    if (c.setup != NULL)
        c.setup(page);
    os64_page_activation_t how = c.link      ? OS64_PAGE_ACTIVATE_LINK
                                 : c.implicit ? OS64_PAGE_ACTIVATE_IMPLICIT
                                 : c.refresh  ? OS64_PAGE_ACTIVATE_REFRESH
                                 : c.form     ? OS64_PAGE_ACTIVATE_FORM
                                              : OS64_PAGE_ACTIVATE_CONTROL;
    // A NEGATIVE index counts back from the end, so a case whose markup is
    // generated can name its submit button without counting the fields.
    int32_t index = c.index;
    if (index < 0)
        index += how == OS64_PAGE_ACTIVATE_LINK ? os64_page_nlinks(page)
                                                : os64_page_ncontrols(page);
    os64_page_what_t what = {how, index, c.x, c.y};
    os64_page_request_t request;
    os64_page_verdict_t got = os64_page_activate(page, what, &request);
    if (got != c.verdict)
        fail(c.name, "%s, want %s (reason: %s)", verdict_name(got), verdict_name(c.verdict),
             os64_page_reason_name(request.reason));
    else if (c.check_reason && request.reason != c.reason)
        fail(c.name, "reason |%s|, want |%s|", os64_page_reason_name(request.reason),
             os64_page_reason_name(c.reason));
    if (c.url != NULL && (request.url == NULL || strcmp(request.url, c.url) != 0))
        fail(c.name, "url |%s|, want |%s|", request.url != NULL ? request.url : "(none)", c.url);
    if (c.fragment != NULL &&
        (request.fragment == NULL || strcmp(request.fragment, c.fragment) != 0))
        fail(c.name, "fragment |%s|, want |%s|",
             request.fragment != NULL ? request.fragment : "(none)", c.fragment);
    if (c.body != NULL &&
        (request.body == NULL || request.body_len != strlen(c.body) ||
         memcmp(request.body, c.body, request.body_len) != 0))
        fail(c.name, "body |%.*s|, want |%s|", (int)request.body_len,
             request.body != NULL ? (const char *)request.body : "", c.body);
    if (c.type != NULL && (request.content_type == NULL || strcmp(request.content_type, c.type) != 0))
        fail(c.name, "content type |%s|, want |%s|",
             request.content_type != NULL ? request.content_type : "(none)", c.type);
    if (c.check_anchor && (request.anchor != NULL) != c.want_anchor)
        fail(c.name, "anchor %s", request.anchor != NULL ? "found" : "not found");
    if (c.anchor_text != NULL &&
        (request.anchor == NULL || request.anchor->first_child == NULL ||
         request.anchor->first_child->text == NULL || strcmp(request.anchor->first_child->text, c.anchor_text) != 0))
        fail(c.name, "anchor is not the one reading |%s|", c.anchor_text);
    if (c.check_facts && request.downgrade != c.downgrade)
        fail(c.name, "downgrade %d, want %d", (int)request.downgrade, (int)c.downgrade);
    if (c.check_facts && request.leaves_machine != c.leaves)
        fail(c.name, "leaves_machine %d, want %d", (int)request.leaves_machine, (int)c.leaves);
    // A link read at its click answers what the model's row does.
    const os64_page_link_t *row = c.link ? os64_page_link(page, index) : NULL;
    if (row != NULL) {
        const char *address = c.document != NULL ? c.document : kPage;
        os64_page_link_ask_t *ask = os64_page_link_ask(doc, address, address, row->node);
        os64_page_request_t read;
        os64_page_verdict_t same = os64_page_activate_link_ask(page, ask, &read);
        os64_page_link_ask_free(ask);
        if (same != got || read.reason != request.reason || !text_same(read.url, request.url) ||
            !text_same(read.fragment, request.fragment) || read.anchor != request.anchor ||
            read.downgrade != request.downgrade || read.leaves_machine != request.leaves_machine)
            fail(c.name, "read at its click: %s |%s| %s", verdict_name(same),
                 read.url != NULL ? read.url : "(none)", os64_page_reason_name(read.reason));
        os64_page_request_free(&read);
    }
    // And a form read at its submission what the model's activation does.
    // (A multipart body's boundary is new each time: its length is not.)
    if (!c.link && !c.refresh) {
        const char *address = c.document != NULL ? c.document : kPage;
        os64_page_form_ask_t *ask = os64_page_form_read(page, what, false, address);
        const os64_page_control_t *failed = os64_page_control(page, request.control);
        if (ask == NULL)
            fail(c.name, "not read at its submission");
        else if (ask->verdict != got || ask->request.reason != request.reason ||
                 !text_same(ask->request.url, request.url) || !text_same(ask->request.fragment, request.fragment) ||
                 ask->request.method != request.method || ask->request.enctype != request.enctype ||
                 ask->request.body_len != request.body_len || ask->request.downgrade != request.downgrade ||
                 (ask->request.body == NULL) != (request.body == NULL) ||
                 (request.body != NULL && request.enctype != OS64_PAGE_ENCTYPE_MULTIPART &&
                  memcmp(ask->request.body, request.body, request.body_len) != 0) ||
                 ask->request.leaves_machine != request.leaves_machine || ask->request.control != -1 ||
                 ask->invalid != (failed != NULL ? failed->node : NULL))
            fail(c.name, "read at its submission: %s |%s| %s", verdict_name(ask->verdict),
                 ask->request.url != NULL ? ask->request.url : "(none)", os64_page_reason_name(ask->request.reason));
        os64_page_form_ask_free(ask);
    }
    os64_page_request_free(&request);
    os64_page_free(page);
    os64_html_document_free(doc);
}

// A model case: what the page MEANS, asked without activating anything.
static void model(const char *step_ids, const char *name, const char *html,
                  void (*check)(const char *name, const os64_page_t *page))
{
    checks++;
    cover(step_ids);
    os64_html_document_t *doc = parse(html, "utf-8");
    if (doc == NULL) {
        fail(name, "the markup would not parse");
        return;
    }
    os64_page_t *page = os64_page_build(doc, kPage, NULL, NULL);
    if (page == NULL) {
        fail(name, "no page");
        os64_html_document_free(doc);
        return;
    }
    check(name, page);
    os64_page_free(page);
    os64_html_document_free(doc);
}

#include "test_libpage_cases.inc"
#include "test_libpage_state.inc"
#include "test_libpage_rebuild.inc"
#include "test_libpage_attrs.inc"
#include "test_libpage_tree.inc"
#include "test_libpage_ownership.inc"
#include "../userland/libpage/tests/retention_cases.h"
static void retention_require(bool pass, const char *what) { rebuild_expect(what, pass); }
static size_t retention_allocations, retention_live;
static void retention_purity(bool begin)
{
    if (begin) {
        retention_allocations = allocations; retention_live = live; fail_at = allocations + 1;
    } else {
        fail_at = 0;
        rebuild_expect("native retention: queries allocate/free nothing", allocations == retention_allocations && live == retention_live);
    }
}
#include "test_libpage_number.inc"
#include "test_libpage_boundaries.inc"
#include "test_libpage_navigation.inc"
#include "test_libpage_review3.inc"
#include "test_libpage_shadow.inc"

// A script sending a form itself (HTML's "submitted from submit() method"):
// no submitter, so no button's name and value in the data and no button's
// overrides, and no constraint validation.
static void script_submit_cases(void)
{
    run((PCase){.steps = "F1",
                .name = "S: form.submit() carries no submitter",
                .html = "<form action=/go><input name=q value=x><button name=b value=v>send</button></form>",
                .form = true,
                .index = 0,
                .verdict = OS64_PAGE_NAVIGATE,
                .url = "http://host/go?q=x"});
    run((PCase){.steps = "F1",
                .name = "S: form.submit() takes no button's formaction",
                .html = "<form action=/go><input name=q value=x>"
                        "<button formaction=/other name=b>send</button></form>",
                .form = true,
                .index = 0,
                .verdict = OS64_PAGE_NAVIGATE,
                .url = "http://host/go?q=x"});
    run((PCase){.steps = "F1",
                .name = "S: form.submit() is not validated",
                .html = "<form action=/go><input name=q required></form>",
                .form = true,
                .index = 0,
                .verdict = OS64_PAGE_NAVIGATE,
                .url = "http://host/go?q="});
    run((PCase){.steps = "F1",
                .name = "S: a form that is not there sends nothing",
                .html = "<form action=/go><input name=q></form>",
                .form = true,
                .index = 3,
                .verdict = OS64_PAGE_NOTHING,
                .check_reason = true,
                .reason = OS64_PAGE_REASON_NO_FORM});
}

// os64_page_sheets_in against its oracle, the model: built on the same tree
// at the same moment, the two lists must be the same sheets, in the same
// order, with the same addresses.
typedef struct {
    const os64_page_t *model;
    int32_t at;
    bool same;
    int32_t stop_after;
} SheetsWalk;

static bool same_text(const char *a, const char *b)
{
    return (a == NULL && b == NULL) || (a != NULL && b != NULL && strcmp(a, b) == 0);
}

static bool sheets_walk_one(void *ctx, const os64_page_sheet_t *sheet)
{
    SheetsWalk *w = ctx;
    const os64_page_sheet_t *want = os64_page_sheet(w->model, w->at++);
    if (want == NULL || want->node != sheet->node || want->linked != sheet->linked ||
        want->media != sheet->media || !same_text(want->href.url, sheet->href.url) ||
        want->href.refused != sheet->href.refused || want->href.spelled != sheet->href.spelled)
        w->same = false;
    return w->stop_after == 0 || w->at < w->stop_after;
}

static void sheets_walk_case(const char *name, os64_html_document_t *doc, const char *url)
{
    checks++;
    os64_page_t *model = doc != NULL ? os64_page_build(doc, url, NULL, NULL) : NULL;
    if (model == NULL) {
        fail(name, "no model to compare the walk with");
        os64_html_document_free(doc);
        return;
    }
    SheetsWalk w = {model, 0, true, 0};
    int32_t n = os64_page_sheets_in(doc, url, sheets_walk_one, &w);
    if (n != os64_page_nsheets(model) || !w.same)
        fail(name, "the walk listed %d sheets, the model %d%s", n, os64_page_nsheets(model),
             w.same ? "" : ", and they differ");
    // The base the walk's pages resolve against is the model's.
    checks++;
    char base[2048];
    if (!os64_page_base_in(doc, url, base, sizeof(base)) || strcmp(base, os64_page_base(model)) != 0)
        fail(name, "os64_page_base_in differs from the model's base");
    checks++;
    if (os64_page_base_in(doc, url, base, 4))
        fail(name, "os64_page_base_in fit a base into four bytes");
    // `each` answering false stops the walk at once.
    if (os64_page_nsheets(model) > 1) {
        checks++;
        SheetsWalk stop = {model, 0, true, 1};
        if (os64_page_sheets_in(doc, url, sheets_walk_one, &stop) != 1 || !stop.same)
            fail(name, "a walk told to stop after one went on");
    }
    os64_page_free(model);
    os64_html_document_free(doc);
}

static void sheets_walk_cases(void)
{
    static const char *const pages[] = {
        "<link rel=stylesheet href=a.css><style>p{}</style><link rel='alternate stylesheet' href=b.css>",
        "<link rel=STYLESHEET href=a.css><link rel=stylesheet href='  '><link rel=stylesheet>",
        "<link rel=stylesheet href=a.css disabled><link rel=stylesheet type=text/less href=b.css>"
        "<style type=TEXT/CSS>p{}</style><style type=text/plain>p{}</style>",
        "<base href=http://elsewhere/dir/><link rel=stylesheet href=a.css media=print>",
        "<svg><style>circle{}</style><foreignObject><style>p{}</style></foreignObject></svg>",
        "<template><style>p{}</style><link rel=stylesheet href=t.css></template><style>q{}</style>",
        "<fieldset disabled><style>p{}</style></fieldset><noscript><link rel=stylesheet href=n.css></noscript>",
        "<link rel=stylesheet href='http://[bad'><link rel=stylesheet href=javascript:x>",
        "<base href=../up/><base href=http://ignored/><style>@import 'i.css';</style>",
        "<base href='http://[bad'><link rel=stylesheet href=a.css>",
        "<p>no sheets at all</p>",
    };
    for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
        char name[64];
        snprintf(name, sizeof(name), "sheets walk: case %zu", i);
        sheets_walk_case(name, parse(pages[i], "utf-8"), kPage);
    }
    // The corpus: real pages, Wikipedia's among them, named by the harness
    // in LIBPAGE_CORPUS, one path a line.
    const char *corpus = getenv("LIBPAGE_CORPUS");
    FILE *list = corpus != NULL ? fopen(corpus, "r") : NULL;
    char path[512];
    while (list != NULL && fgets(path, sizeof(path), list) != NULL) {
        path[strcspn(path, "\n")] = '\0';
        FILE *f = fopen(path, "rb");
        if (f == NULL)
            continue;
        static char bytes[4 << 20];
        size_t len = fread(bytes, 1, sizeof(bytes) - 1, f);
        fclose(f);
        bytes[len] = '\0';
        char name[600];
        snprintf(name, sizeof(name), "sheets walk: %s", path);
        sheets_walk_case(name, parse(bytes, NULL), "https://corpus.test/dir/page.html");
    }
    checks++;
    if (list == NULL)
        fail("sheets walk", "no corpus list in LIBPAGE_CORPUS");
    else
        fclose(list);
}

// HTML's document base URL (os64_page_base_url_in): the base resolution
// uses, with the fragment it never reads.
static void base_url_cases(void)
{
    static const struct { const char *html, *url, *want; } kCases[] = {
        {"<p>x</p>", "https://a.test/dir/page#top", "https://a.test/dir/page#top"},
        {"<p>x</p>", "https://a.test/dir/page", "https://a.test/dir/page"},
        {"<base href=/other/x#anchor>", "https://a.test/dir/page#top", "https://a.test/other/x#anchor"},
        {"<base href=/other/x>", "https://a.test/dir/page#top", "https://a.test/other/x"},
        {"<base href=''>", "https://a.test/dir/page#top", "https://a.test/dir/page"},
        {"<base href='#mine'>", "https://a.test/dir/page#top", "https://a.test/dir/page#mine"},
        {"<base href='http://[bad'>", "https://a.test/dir/page#top", "https://a.test/dir/page#top"},
    };
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        checks++;
        os64_html_document_t *doc = parse(kCases[i].html, "utf-8");
        char base[256];
        if (doc == NULL || !os64_page_base_url_in(doc, NULL, kCases[i].url, base, sizeof(base)) ||
            strcmp(base, kCases[i].want) != 0)
            fail("base url", "case %zu: %s, not %s", i, doc != NULL ? base : "(no document)", kCases[i].want);
        checks++;
        if (doc != NULL && os64_page_base_url_in(doc, NULL, kCases[i].url, base, 4))
            fail("base url", "case %zu fit into four bytes", i);
        os64_html_document_free(doc);
    }
}

// What an element is aimed at (os64_page_target), and a link's record of it.
static void target_cases(void)
{
    static const struct { const char *own, *base, *want; } kCases[] = {
        {NULL, NULL, NULL},       {"t", NULL, "t"},        {"t", "v", "t"},           {NULL, "v", "v"},
        {"", NULL, ""},           {"", "v", "v"},          {"", "", ""},              {NULL, "", ""},
        {"_self", "v", "_self"},  {" ", "v", " "},         {"a\nb", NULL, "a\nb"},    {"a<b", NULL, "a<b"},
        {"a\n<b", NULL, "_blank"}, {"<\t", "v", "_blank"}, {"<\r", NULL, "_blank"},   {"", "<\n", "_blank"},
        {"a\f<b", NULL, "a\f<b"},
    };
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        checks++;
        const char *got = os64_page_target(kCases[i].own, kCases[i].base);
        if (!text_same(got, kCases[i].want))
            fail("target", "case %zu: |%s|", i, got != NULL ? got : "(none)");
    }
    static const char *const kAt = "https://a.test/dir/page";
    static const struct { const char *html, *want; } kLinks[] = {
        {"<a id=l href=to>x</a>", NULL},
        {"<a id=l href=to target=t>x</a>", "t"},
        {"<base target=v><a id=l href=to>x</a>", "v"},
        {"<base target=v><a id=l href=to target=''>x</a>", "v"},
        {"<base target=v><base target=w><a id=l href=to target=t>x</a>", "t"},
        {"<a id=l href=to target='a\n<b'>x</a>", "_blank"},
    };
    for (size_t i = 0; i < sizeof(kLinks) / sizeof(kLinks[0]); i++) {
        checks++;
        os64_html_document_t *doc = parse(kLinks[i].html, "utf-8");
        const os64_html_node_t *link = doc != NULL ? rebuild_id(doc, "l") : NULL;
        os64_page_link_ask_t *ask = link != NULL ? os64_page_link_ask(doc, kAt, kAt, link) : NULL;
        if (ask == NULL || !text_same(ask->target, kLinks[i].want))
            fail("target", "link %zu: |%s|", i, ask != NULL && ask->target != NULL ? ask->target : "(none)");
        os64_page_link_ask_free(ask);
        os64_html_document_free(doc);
    }
}

// A link's `referrerpolicy` is read as written, NULL without one: what it
// means is the reader's (way_policy_written).
static void link_policy_word_cases(void)
{
    static const char *const kAt = "https://a.test/dir/page";
    static const struct { const char *html, *want; } kLinks[] = {
        {"<a id=l href=to>x</a>", NULL},
        {"<a id=l href=to referrerpolicy=origin>x</a>", "origin"},
        {"<a id=l href=to referrerpolicy=' Origin'>x</a>", " Origin"},
        {"<a id=l href=to referrerpolicy>x</a>", ""},
        {"<map><area id=l href=to referrerpolicy=no-referrer></map>", "no-referrer"},
    };
    for (size_t i = 0; i < sizeof(kLinks) / sizeof(kLinks[0]); i++) {
        checks++;
        os64_html_document_t *doc = parse(kLinks[i].html, "utf-8");
        const os64_html_node_t *link = doc != NULL ? rebuild_id(doc, "l") : NULL;
        os64_page_link_ask_t *ask = link != NULL ? os64_page_link_ask(doc, kAt, kAt, link) : NULL;
        if (ask == NULL || !text_same(ask->referrerpolicy, kLinks[i].want))
            fail("referrerpolicy", "link %zu: |%s|", i,
                 ask != NULL && ask->referrerpolicy != NULL ? ask->referrerpolicy : "(none)");
        os64_page_link_ask_free(ask);
        os64_html_document_free(doc);
    }
}

// A link read at its click (os64_page_link_ask) and followed after the page
// has moved on: the place it names is looked for in the page as it then is.
static void link_ask_cases(void)
{
    static const char *const kAt = "https://a.test/dir/page";
    static const struct { const char *name; bool gone; const char *then; } kCases[] = {
        {"its place there", false, "https://a.test/dir/page"},
        {"its place taken out", true, "https://a.test/dir/page"},
        {"the page's address changed", false, "https://a.test/other"}};
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        checks++;
        os64_html_document_t *doc = parse("<a id=l href=#here>x</a><p id=here>y</p>", "utf-8");
        os64_page_t *page = doc != NULL ? os64_page_build(doc, kAt, NULL, NULL) : NULL;
        if (page == NULL) {
            fail("link ask", "no page");
            os64_html_document_free(doc);
            return;
        }
        // About a blank document, whose references another address resolves.
        os64_page_link_ask_t *ask = os64_page_link_ask(doc, kAt, "about:blank", os64_page_link(page, 0)->node);
        if (ask == NULL || ask->same_document || !text_same(ask->href.url, kAt))
            fail("link ask", "a place in the page a blank one takes its base from is not in the blank one");
        os64_page_link_ask_free(ask);
        ask = os64_page_link_ask(doc, kAt, kAt, os64_page_link(page, 0)->node);
        os64_html_node_t *link = (os64_html_node_t *)os64_page_link(page, 0)->node;
        os64_html_node_t *place = link->next;
        os64_html_remove(doc, link);
        if (kCases[i].gone)
            os64_html_remove(doc, place);
        os64_page_request_t request;
        checks++;
        if (os64_page_activate_link_ask(page, ask, &request) != OS64_PAGE_REFUSED ||
            request.reason != OS64_PAGE_REASON_STALE)
            fail("link ask", "a model behind its tree followed one");
        os64_page_request_free(&request);
        os64_page_free(page);
        page = os64_page_build(doc, kCases[i].then, NULL, NULL);
        os64_page_verdict_t got = os64_page_activate_link_ask(page, ask, &request);
        bool right = kCases[i].gone ? got == OS64_PAGE_NOTHING && request.reason == OS64_PAGE_REASON_NO_ANCHOR &&
                                          request.anchor == NULL
                                    : got == OS64_PAGE_FRAGMENT && request.anchor == place;
        if (!right || !text_same(request.fragment, "here"))
            fail("link ask", "%s: %s, anchor %p", kCases[i].name, verdict_name(got), (const void *)request.anchor);
        os64_page_request_free(&request);
        checks++;
        if (os64_page_activate_link_ask(page, NULL, &request) != OS64_PAGE_REFUSED ||
            request.reason != OS64_PAGE_REASON_NO_MEMORY)
            fail("link ask", "one that could not be read is not said to be out of memory");
        os64_page_request_free(&request);
        os64_page_link_ask_free(ask);
        os64_page_free(page);
        os64_html_document_free(doc);
    }
}

// A form read at its submission (os64_page_form_ask) over the document's
// live state, and what the record is aimed with.
static void form_ask_cases(void)
{
    static const char *const kAt = "https://a.test/dir/page";
#define FORM_HTML(formtarget, target, base) base "<form id=f " target " rel='x noopener' action=to method=post>" \
        "<input name=q value=one><button name=b value=1 " formtarget ">go</button></form>"
    static const struct { const char *name, *html; bool button; const char *target; } kAim[] = {
        {"the button's formtarget", FORM_HTML("formtarget=u", "target=t", "<base target=v>"), true, "u"},
        {"an empty formtarget takes the base's", FORM_HTML("formtarget=''", "target=t", "<base target=v>"), true, "v"},
        {"an empty formtarget and no base", FORM_HTML("formtarget=''", "target=t", ""), true, ""},
        {"no button's, sending itself", FORM_HTML("formtarget=u", "target=t", "<base target=v>"), false, "t"},
        {"the form's", FORM_HTML("", "target=t", "<base target=v>"), true, "t"},
        {"an empty target takes the base's", FORM_HTML("", "target=''", "<base target=v>"), true, "v"},
        {"an unclosed attribute's", FORM_HTML("", "target='a\n<b'", ""), true, "_blank"},
        {"the base's", FORM_HTML("", "", "<base target=v>"), true, "v"},
        {"none", FORM_HTML("", "", ""), true, NULL}};
#undef FORM_HTML
    for (size_t i = 0; i < sizeof(kAim) / sizeof(kAim[0]); i++) {
        checks++;
        os64_html_document_t *doc = parse(kAim[i].html, "utf-8");
        os64_page_state_t *state = doc != NULL ? os64_page_state_create(doc, 0) : NULL;
        const os64_html_node_t *form = doc != NULL ? rebuild_id(doc, "f") : NULL;
        if (state == NULL || form == NULL) {
            fail("form ask", "%s: no page", kAim[i].name);
            continue;
        }
        const os64_html_node_t *field = form->first_child, *button = field->next;
        os64_page_node_set_value(state, field, "typed", 5);
        os64_page_form_ask_t *ask = os64_page_form_ask(doc, kAt, kAt, state, form, kAim[i].button ? button : NULL, false);
        // What the page does to the form next moves nothing in the record.
        os64_page_node_set_value(state, field, "later", 5);
        os64_html_remove(doc, (os64_html_node_t *)form);
        const char *body = kAim[i].button ? "q=typed&b=1" : "q=typed";
        if (ask == NULL || ask->verdict != OS64_PAGE_NAVIGATE || !text_same(ask->target, kAim[i].target) ||
            !text_same(ask->rel, "x noopener") || !text_same(ask->request.url, "https://a.test/dir/to") ||
            ask->request.method != OS64_PAGE_METHOD_POST || ask->request.body_len != strlen(body) ||
            memcmp(ask->request.body, body, strlen(body)) != 0 || ask->invalid != NULL)
            fail("form ask", "%s: target |%s|, body |%.*s|", kAim[i].name,
                 ask != NULL && ask->target != NULL ? ask->target : "(none)",
                 ask != NULL ? (int)ask->request.body_len : 0, ask != NULL ? (const char *)ask->request.body : "");
        os64_page_form_ask_free(ask);
        os64_page_state_free(state);
        os64_html_document_free(doc);
    }
    // A submit listener's hand on the button: Chrome 159's rows (kit
    // frames-f3/named/chrome_nt_sub.txt).
    static const struct { const char *name, *attr, *value; bool remove, move; const char *url; } kLater[] = {
        {"plain", NULL, NULL, false, false, "https://a.test/t2?q=one&b=1"},
        {"disabled", "disabled", "", false, false, "https://a.test/t2?q=one"},
        {"removed", NULL, NULL, true, false, "https://a.test/t2?q=one"},
        {"moved to another form", NULL, NULL, false, true, "https://a.test/t2?q=one"},
        {"made a plain button", "type", "button", false, false, "https://a.test/t2?q=one"},
        {"its formaction changed", "formaction", "/t3", false, false, "https://a.test/t3?q=one&b=1"},
        {"renamed", "name", "c", false, false, "https://a.test/t2?q=one&c=1"}};
    for (size_t i = 0; i < sizeof(kLater) / sizeof(kLater[0]); i++) {
        checks++;
        os64_html_document_t *doc = parse("<form id=f action=/t><input name=q value=one>"
            "<button id=b name=b value=1 formaction=/t2 formtarget=U>go</button></form>"
            "<form id=g action=/tg><input name=z value=2></form>", "utf-8");
        os64_html_node_t *form = rebuild_id(doc, "f"), *button = rebuild_id(doc, "b");
        os64_html_hold(doc, button);
        if (kLater[i].attr != NULL)
            os64_html_set_attr(doc, button, kLater[i].attr, kLater[i].value, strlen(kLater[i].value));
        if (kLater[i].remove || kLater[i].move)
            os64_html_remove(doc, button);
        if (kLater[i].move)
            os64_html_insert(doc, rebuild_id(doc, "g"), button, NULL);
        os64_page_form_ask_t *ask = os64_page_form_ask(doc, kAt, kAt, NULL, form, button, true);
        if (ask == NULL || ask->verdict != OS64_PAGE_NAVIGATE || !text_same(ask->request.url, kLater[i].url) ||
            !text_same(ask->target, "U"))
            fail("form ask", "the button %s: |%s|", kLater[i].name,
                 ask != NULL && ask->request.url != NULL ? ask->request.url : "(none)");
        os64_page_form_ask_free(ask);
        os64_html_release(doc, button);
        os64_html_document_free(doc);
    }
    // A document that inherits its base: a form with no action, or an empty
    // one, is sent to the document's own address, one with an action against
    // the base it inherited; and leaving that base's encrypted page counts.
    static const struct { const char *name, *action, *address, *url; os64_page_reason_t reason; bool downgrade; } kOwn[] = {
        {"no action, about:srcdoc", "", "about:srcdoc", NULL, OS64_PAGE_REASON_SCHEME, false},
        {"an empty action, about:blank", "action=''", "about:blank", NULL, OS64_PAGE_REASON_SCHEME, false},
        {"no action, an address of its own", "", "https://own.test/x#p", "https://own.test/x?q=one", 0, false},
        {"an action, about:srcdoc", "action=to", "about:srcdoc", "https://a.test/dir/to?q=one", 0, false},
        {"in the clear, about:srcdoc", "action=http://b.test/", "about:srcdoc", "http://b.test/?q=one", 0, true}};
    for (size_t i = 0; i < sizeof(kOwn) / sizeof(kOwn[0]); i++) {
        checks++;
        char html[128];
        snprintf(html, sizeof(html), "<form id=f %s><input name=q value=one></form>", kOwn[i].action);
        os64_html_document_t *doc = parse(html, "utf-8");
        os64_page_form_ask_t *ask = doc != NULL ? os64_page_form_ask(doc, kAt, kOwn[i].address, NULL,
                                                                     rebuild_id(doc, "f"), NULL, false) : NULL;
        if (ask == NULL || ask->verdict != (kOwn[i].url != NULL ? OS64_PAGE_NAVIGATE : OS64_PAGE_REFUSED) ||
            ask->request.reason != kOwn[i].reason || !text_same(ask->request.url, kOwn[i].url) ||
            ask->request.downgrade != kOwn[i].downgrade)
            fail("form ask", "%s: |%s|", kOwn[i].name,
                 ask != NULL && ask->request.url != NULL ? ask->request.url : "(none)");
        os64_page_form_ask_free(ask);
        os64_html_document_free(doc);
    }
    // The control that failed, unless the page's scripts judged it already;
    // a form the document does not hold.
    checks++;
    os64_html_document_t *doc = parse("<form id=f><input><input id=r required name=r><button id=b></button></form>", "utf-8");
    const os64_html_node_t *form = rebuild_id(doc, "f"), *button = rebuild_id(doc, "b");
    os64_page_form_ask_t *ask = os64_page_form_ask(doc, kAt, kAt, NULL, form, button, false);
    if (ask == NULL || ask->verdict != OS64_PAGE_NOTHING || ask->request.reason != OS64_PAGE_REASON_INVALID ||
        ask->invalid != rebuild_id(doc, "r"))
        fail("form ask", "the control that failed is not named");
    os64_page_form_ask_free(ask);
    ask = os64_page_form_ask(doc, kAt, kAt, NULL, form, button, true);
    if (ask == NULL || ask->verdict != OS64_PAGE_NAVIGATE)
        fail("form ask", "a submission the scripts validated was judged again");
    os64_page_form_ask_free(ask);
    ask = os64_page_form_ask(doc, kAt, kAt, NULL, button, NULL, false);
    if (ask == NULL || ask->verdict != OS64_PAGE_NOTHING || ask->request.reason != OS64_PAGE_REASON_NO_FORM ||
        ask->target != NULL || ask->rel != NULL)
        fail("form ask", "a node that is no form was sent");
    os64_page_form_ask_free(ask);
    os64_page_form_ask_free(NULL);
    os64_html_document_free(doc);
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--rebuild-live-state-free") == 0) {
        rebuild_live_state_free();
        return 1;
    }
    bool sweep = argc > 1 && strcmp(argv[1], "--sweep") == 0;
    bool numeric_boundary = argc > 1 && strcmp(argv[1], "--numeric-boundary") == 0;
    bool rebuild_only = argc > 1 && strcmp(argv[1], "--rebuild") == 0;
    bool attrs_only = argc > 1 && strcmp(argv[1], "--attrs-only") == 0;
    bool tree_only = argc > 1 && strcmp(argv[1], "--tree-only") == 0;
    if (argc > 1 && strcmp(argv[1], "--retention") == 0) {
        native_retention_cases(retention_require, retention_purity);
    } else if (argc > 1 && strcmp(argv[1], "--ownership") == 0) {
        test_libpage_ownership();
    } else if (numeric_boundary) {
        // Focused range regressions; the default suite also checks the
        // independent decimal oracle and conversion boundaries.
        value_case("H10", "numeric boundary: default step rounds midpoint upward",
                   "<input type=range min=1 max=10>", 0, "6");
        value_case("H10", "numeric boundary: clamp to maximum",
                   "<input type=range min=0 max=10 value=100>", 0, "10");
        value_case("H10", "numeric boundary: fractional step with minimum base",
                   "<input type=range min=0.1 max=0.9 step=0.2 value=0.4>", 0, "0.5");
        value_case("H10", "numeric boundary: disparate decimal scales",
                   "<input type=range min=1e-20 max=1 step=any>", 0, "0.5");
    } else if (tree_only) {
        test_libpage_tree();
    } else if (attrs_only) {
        test_libpage_attrs();
    } else if (rebuild_only) {
        rebuild_contract();
    } else {
        cases();
        state_cases();
        rebuild_contract();
        test_libpage_attrs();
        test_libpage_tree();
        test_libpage_ownership();
        native_retention_cases(retention_require, retention_purity);
        number_cases();
        boundary_cases();
        navigation_cases();
        review3_cases();
        script_submit_cases();
        shadow_cases();
        sheets_walk_cases();
        base_url_cases();
        target_cases();
        link_policy_word_cases();
        link_ask_cases();
        form_ask_cases();
    }
    if (sweep)
        allocation_sweep();
    // Coverage, per family, from the step list above.
    printf("libpage: %d checks, %d failed%s\n", checks, failures,
           live != 0 ? " (AND LEAKED)" : "");
    char family = 0;
    int32_t listed = 0, covered = 0;
    char report[512];
    size_t at = 0;
    for (size_t i = 0; i <= sizeof(steps) / sizeof(steps[0]); i++) {
        char next = i < sizeof(steps) / sizeof(steps[0]) ? steps[i].id[0] : 0;
        if (next != family && listed != 0) {
            at += (size_t)snprintf(report + at, sizeof(report) - at, " %c %d/%d", family, covered,
                                   listed);
            listed = covered = 0;
        }
        family = next;
        if (next == 0)
            break;
        listed++;
        if (steps[i].covered)
            covered++;
    }
    printf("libpage step inventory (not conformance):%s\n", report);
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
        if (!steps[i].covered)
            printf("  %s has no case: %s\n", steps[i].id, steps[i].rule);
    if (live != 0)
        fprintf(stderr, "libpage: %zu allocations never freed\n", live);
    return failures != 0 || live != 0 ? 1 : 0;
}
