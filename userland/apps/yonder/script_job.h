#ifndef YONDER_SCRIPT_JOB_H
#define YONDER_SCRIPT_JOB_H

// A `<script src>`'s job on the work pool (DOM_D7.md § The stream's turn),
// or a dedicated worker's script (worker.h): the source fetched, or read
// from a file, a blob or a data: address, and decoded to UTF-8 on a pool
// thread, so the window only ever holds text the engine can take.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bytecode.h"
#include "fetch/fetch.h"
#include "jobs.h"
#include "way/cache.h"
#include "way/origin.h"
#include "way/way.h"

// A job's peak: the body, and the decoded text (up to three bytes a byte
// for windows-1252), with a connection's worth of room beside them, and
// the compiled form read beside its entry.
#define SCRIPT_RESERVE (SCRIPT_SOURCE_MAX * 4 + ((size_t)4 << 20) + SCRIPT_BYTECODE_MAX)

typedef struct {
    uint32_t kind;                  // YONDER_JOB_SCRIPT
    uint64_t page;                  // the page it belongs to (the script host's serial)
    // Which of that page's scripts: the identity a kept page's index
    // records beside the address (diag.h). A worker's script carries its
    // worker's token here too.
    uint32_t token;
    // The worker whose script it is (worker.h's token), 0 for a page's
    // script: the answer goes to the window's workers.
    uint64_t worker;
    // A worker's importScripts (worker.h), and which of its requests:
    // a response from the network is taken only with a JavaScript MIME
    // type, as Chrome takes it (the kit's workers/capture11), and its
    // answer says whether it is muted.
    bool import;
    uint64_t relay;
    const char *agent;              // the browser's, read-only for the run
    char url[OS64_FETCH_URL_MAX];
    // A page's script at a data: address: that address whole, however long
    // (`url` has what fits of it, for the record). The job's own. NULL for
    // every other script, a worker's data: one among them.
    char *data;
    // What a source that names no encoding of its own is read in: the
    // element's charset attribute, else the document's (HTML's "fetch a
    // classic script").
    char fallback[32];
    way_hooks_t hooks;              // the page's cookies, its Referer, who asks, the cache
    // Its element has a crossorigin attribute: from the network it is a CORS
    // request, sent with `credentials`, which a server that does not let the
    // page's origin read it refuses. `prohibits_mixed` is way_request_t's.
    bool cors;
    way_credentials_t credentials;
    bool prohibits_mixed;
    // A blob: address's entry (BLOB_URLS.md), held: the source is read
    // from its bytes in place, and yonder_script_release lets it go.
    struct os64_dom_blob *blob;
    // What hears its requests for the record's messages (net_record.h),
    // the hooks' tap; NULL for nothing. The job's own hold, which
    // yonder_script_release lets go.
    struct yonder_net_tap *tap;
} yonder_script_job_t;

typedef struct {
    bool ok;
    char *source;                   // UTF-8, NUL-terminated
    size_t length;
    char url[OS64_FETCH_URL_MAX];   // after its redirects
    yonder_bytecode_t *bytecode;    // NULL when the cache does not hold the body
    // Its response's origin is not the asker's (hooks.metadata's): a
    // no-cors answer from another origin is opaque, and a script run from
    // it says nothing of its errors.
    bool muted;
    // A worker's own script's: its response's policies (way/csp.h), held;
    // NULL for none, and for every other script.
    way_csp_list_t *policies;
    // Its response's Referrer-Policy, which is a worker's own: UNSAID for
    // none, for a body no response brought, and for a CORS request's.
    way_policy_t policy;
    // Why a CORS request's answer was refused or did not come, for the
    // page's record (yonder_fetched_t.why); "" for anything else.
    char why[256];
} yonder_script_t;

// The address the job reads its source from, whole.
static inline const char *yonder_script_address(const yonder_script_job_t *job)
{
    return job->data != NULL ? job->data : job->url;
}

int64_t yonder_script_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out);
void yonder_script_release(void *job, void *product);
// Whether a script the job fetched from the network, its final address
// `url`, is muted (yonder_script_t's `muted`). A replay of a kept page
// asks it too.
bool yonder_script_muted(const yonder_script_job_t *job, const char *url);

// The decoding rule, pure for the host's tests. A UTF-8 byte order mark
// wins; then the response's label, else the fallback; with neither, text
// that is valid UTF-8 is read as UTF-8. UTF-8 has its invalid sequences
// replaced with U+FFFD; everything else is read as windows-1252, the only
// other encoding the old web's scripts are written in. NULL on no memory.
char *yonder_script_decode(const uint8_t *bytes, size_t length, const char *label,
                           const char *fallback, size_t *out_length);
// The same, labelled by the charset a MIME type names (a Blob's type, a
// data: address's): a script that carries its bytes, with no response.
char *yonder_script_decode_typed(const uint8_t *bytes, size_t length, const char *type,
                                 const char *fallback, size_t *out_length);

#endif
