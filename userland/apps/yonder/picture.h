#ifndef YONDER_PICTURE_H
#define YONDER_PICTURE_H

// A picture's job on the work pool (YONDER.md § Y5): its bytes fetched, or
// read from a file, and decoded on a worker.

#include <stddef.h>
#include <stdint.h>

#include "fetch/fetch.h"
#include "image/image.h"
#include "image/sequence.h"
#include "webp/webp.h"
#include "jobs.h"
#include "svg_document.h"
#include "way/way.h"

// Admission covers the encoded body, XML/tree/sheet parsing, bounded SVG
// measurement cascade (including retained attribute parses and scratch), or
// libimage's largest codec budget — and, for a data: picture, the job's
// copy of its address, which the page catalog's budget for addresses
// bounds. Retained products move to the page account.
#define PICTURE_RESERVE ((size_t)512u << 20)
_Static_assert(PICTURE_RESERVE >= (size_t)OS64_IMAGE_CAP_DEFAULT + OS64_WEBP_MEMORY_DEFAULT,
               "picture admission must cover the raster codec budget");
typedef enum { YONDER_PICTURE_RASTER, YONDER_PICTURE_SEQUENCE, YONDER_PICTURE_SVG } yonder_picture_kind_t;

// Immutable reconstruction storage shared by the catalog, resample jobs and
// Canvas loans. An owner holds response/URL bytes or a full raster. Reference
// changes may cross worker/window threads; contents do not change after publish.
typedef struct yonder_picture_backing {
    unsigned refs;
    uint8_t *bytes;
    size_t length;
    os64_image_t image;
} yonder_picture_backing_t;
yonder_picture_backing_t *yonder_picture_backing_new(void);
yonder_picture_backing_t *yonder_picture_backing_hold(yonder_picture_backing_t *);
void yonder_picture_backing_free(yonder_picture_backing_t *);

typedef struct {
    uint32_t kind;                  // YONDER_JOB_PICTURE, or YONDER_JOB_ICON at an icon job's head
    int32_t index;                  // which of the page's pictures
    uint64_t generation;            // the page it belongs to (Page.identity)
    const char *agent;              // the browser's, read-only for the run
    char url[OS64_FETCH_URL_MAX];
    // A data: picture's address, the job's own copy (os64_malloc'd), or
    // NULL for one at `url`. A data: address carries the picture itself, so
    // `url` may not hold one whole, and the page's catalog may be gone before
    // the worker is: yonder_picture_release frees it, product or none.
    char *data_url;
    // A blob: address's entry (BLOB_URLS.md), taken when the picture is
    // submitted and held: the picture is decoded from it, and
    // yonder_picture_release lets it go. NULL for any other address.
    struct os64_dom_blob *blob;
    unsigned canvas_request;        // 0 display; 1 no-cors; 2 anonymous; 3 use-credentials
    unsigned display_cors;          // 0 ordinary display; 2 anonymous; 3 use-credentials
    // A request of the fetch's (a recoverable, canvas or CORS one) is
    // prohibited mixed content where the document's origin cannot say so
    // (way_request_t's prohibits_mixed).
    bool prohibits_mixed;
    // The browser's cookies and the page's address for the Referer: a
    // picture is fetched as the page is (YONDER.md § Y3b); the agent's
    // preset lines and the picture's Fetch Metadata, whose origin, the
    // document's, is the request's; and the browser's cache, which may
    // answer instead (CACHE.md).
    way_hooks_t hooks;
    bool svg_enabled, dark, reduced_motion;
    // The rectangle, in device pixels, the picture must cover where it is
    // drawn, or 0 x 0 for none known: a still raster bigger than that is
    // kept at yonder_picture_kept_size's answer (a resample's rectangle, a
    // kept size already, as it is), reduced here, and the full
    // decode never leaves the worker (PICTURE_SIZES.md). Canvas requests keep
    // full-resolution default-frame pixels regardless of cover size. `resample` marks a
    // picture the page already has (shown, or past the memory kept) asked
    // for again at a new size, which replaces its pixels on arrival instead
    // of arriving as new.
    uint32_t cover_w, cover_h;
    // The document that asked as it was being left, for a request the
    // outliving lane carries (outlive.h), and 0 for any other. Nobody is
    // given its picture, so little of the answer is read and none decoded.
    uint64_t outlives;
    bool resample;
    bool recoverable;              // preserve non-data raster bytes through admission/layout
    yonder_picture_backing_t *source; // owned immutable input for a resample
    bool source_clean;
    // What hears its requests for the record's messages (net_record.h),
    // the hooks' tap; NULL for nothing. The job's own hold, which
    // yonder_picture_release lets go; a canvas request's fetch borrows it.
    struct yonder_net_tap *tap;
} yonder_picture_job_t;

// The most of a picture's media type its page's record says.
#define YONDER_PICTURE_TYPE_SAID 48
// Room for what a decoder says of a picture, its fault, size and colours.
#define YONDER_PICTURE_TOLD 128

// A tagged product: raster pixels, a moving GIF sequence, or an independently
// owned SVG document. `cost` charges retained storage to the page account;
// temporary SVG rasterization has a separate serialized working allowance.
typedef struct {
    yonder_picture_kind_t kind;
    bool origin_clean;             // recorded response taint, including redirect hops
    yonder_svg_document_t *svg;      // when kind is YONDER_PICTURE_SVG
    // Source raster dimensions, or an SVG's default object size,
    // which layout reads; a raster's `image` may be smaller (cover_w/h).
    uint32_t width, height;
    os64_image_status_t status;     // OK, or why there is no picture
    os64_image_t image;             // when kind is YONDER_PICTURE_RASTER: the pixels kept
    os64_image_sequence_t *sequence;
    size_t cost;                    // decoded product, excluding encoded backing below
    yonder_picture_backing_t *encoded; // worker retains bytes until catalog admission
    // Observations of this worker, not retained allocation charges. Body
    // bytes are the fetched entity length, not compressed wire traffic.
    size_t body_bytes;
    // The answer's HTTP status, whatever it was; 0 for no answer.
    int32_t http_status;
    bool fetched, decoded, reduced, decode_timed;
    way_served_t served;
    uint64_t decode_us;             // includes reduction and codec/parser work
    // The format yonder does not decode that the bytes are in
    // (yonder_diag_image_format), "unknown" for none it knows, for the
    // page's record. NULL otherwise, and for text that is no picture.
    const char *format;
    // Otherwise, why there is no picture, for the page's record: "HTTP
    // 404" (an error's body is not read as a picture), "did not fetch
    // (tls-failed)", "an empty reply", "could not be read", "would not
    // decode (malformed image: crc, 16 x 16, 8-bit RGB)", the words after
    // the colon being the decoder's own where it has some. Empty when
    // there is a picture, and when `format` says why.
    char why[64 + YONDER_PICTURE_TOLD];
    // With a picture, what ended its pixels before its last row, whose
    // rows from there on are clear: "truncated after 7 of 16 rows, 16 x
    // 16, 8-bit RGB interlaced". Empty for a whole one, and with none.
    char not_whole[YONDER_PICTURE_TOLD];
    // What came when bytes came and are no picture yonder shows: "type
    // image/png, 5120 bytes, begins as webp". Empty otherwise.
    char seen[YONDER_PICTURE_TYPE_SAID + 64];
} yonder_picture_t;

int64_t yonder_picture_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out);
void yonder_picture_release(void *job, void *product);

#endif
