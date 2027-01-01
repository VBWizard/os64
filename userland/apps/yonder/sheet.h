#ifndef YONDER_SHEET_H
#define YONDER_SHEET_H

// A style sheet's job on the work pool (GARB.md, G4): a `<link>`ed sheet or
// an `@import` fetched or read from a file and parsed, or a fetch-only
// style preload retained until a stylesheet consumes it.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fetch/fetch.h"
#include "garb/garb.h"
#include "jobs.h"
#include "way/way.h"

// What one sheet job may cost at its peak, declared to the pool (GARB.md
// § The cost, measured): outside the parse's arena, the body, the
// tokenizer's code points (4 bytes a byte) and the decoded text (up to 3),
// eight bytes a byte of GARB_SHEET_MAX in all; inside it, at most
// GARB_ARENA_MAX, which Bootstrap-shaped CSS reaches at about 6 MiB. 160 MiB, so
// four sheets and a page's fetch fit the pool's budget at once.
#define SHEET_RESERVE ((size_t)GARB_ARENA_MAX + 8 * (size_t)GARB_SHEET_MAX)

// The longest reason a sheet's job gives (yonder_fetched_t.why's length).
#define SHEET_WHY_MAX 256

typedef struct {
    uint32_t kind;                  // YONDER_JOB_SHEET
    // A preload's alone (`preload`): its map's stable account ID, and its
    // entry there. A sheet table's entry knows its job by the job's work ID
    // instead (sheet_of_work): a table that replaces another takes over the
    // jobs still out, and a job belongs to the pool until it is reaped, so
    // the window writes nothing in it.
    uint64_t page;
    int32_t index;
    const char *agent;              // the browser's, read-only for the run
    char url[OS64_FETCH_URL_MAX];
    // The document's encoding: what a sheet that names none of its own is
    // read in (CSS Syntax 3 § 3.2).
    char environment[32];
    // Quirks mode permits another MIME type only for a same-origin final
    // response. A redirect does not inherit the initial URL's exemption.
    bool quirks;
    way_request_t request;          // link origin, CORS, credentials and referrer policy
    // Fetch-only preloads retain their outcome without parsing or applying it.
    bool preload;
    // An activated preload supplies its retained response to this parse job.
    // The job owns this copy; input_present also represents an empty body.
    bool input_present, input_fetched, input_usable;
    uint8_t *input;
    size_t input_len;
    char input_label[HTTP_CHARSET_MAX];
    char input_why[SHEET_WHY_MAX];  // the preload's own `why`
    way_hooks_t hooks;              // the page's cookies, its Referer, who asks, the cache
    // The window keeps the page (keep_pages, diag.h): the product carries
    // what the sheet was parsed from.
    bool keep;
    // A blob: address's entry (BLOB_URLS.md), held: the fetch answers from
    // it, and yonder_sheet_release lets it go. NULL for any other address.
    struct os64_dom_blob *blob;
    // What hears its requests for the record's messages (net_record.h);
    // NULL for nothing. The job's own hold, which yonder_sheet_release lets
    // go; the fetch the run makes borrows it.
    struct yonder_net_tap *tap;
} yonder_sheet_job_t;

typedef struct {
    bool ok;                       // parsed CSS, or a completed fetch for a preload
    bool fetched, usable;          // fetch success, then status/MIME eligibility
    garb_parsed_t parsed;
    // Where the sheet came from after its redirects: its @imports are
    // resolved against it.
    char url[OS64_FETCH_URL_MAX];
    // With `keep` after parsing, or for a preload, the response bytes and the
    // charset its response labelled them with ("" for none), so a consumer
    // uses the response encoding when parsing. os64_malloc'd; NULL otherwise.
    uint8_t *kept;
    size_t kept_len;
    char label[HTTP_CHARSET_MAX];
    // Why there is no CSS, for the page's record: "HTTP 404", "text/html,
    // not CSS", "refused: ..." and the fetch's own reasons, "no such file,
    // or it could not be read", what the parser could not do. A completed
    // preload whose response is not usable has one too. "" otherwise.
    char why[SHEET_WHY_MAX];
} yonder_sheet_t;

int64_t yonder_sheet_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out);
void yonder_sheet_release(void *job, void *product);

#endif
