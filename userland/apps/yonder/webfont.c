// webfont.c — a page's font file fetched and made a plain SFNT on a worker
// (webfont.h).

#include "webfont.h"
#include "dom/dom.h"
#include "local_read.h"
#include "net_record.h"
#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/str.h"

// The containers read, then anything: a font is often served as
// application/octet-stream, and the bytes are judged by their signature.
#define WEBFONT_ACCEPT "font/ttf, font/otf, font/woff, font/woff2, */*;q=0.5"
_Static_assert(sizeof(WEBFONT_ACCEPT) <= OS64_FETCH_ACCEPT_MAX,
               "libfetch refuses an Accept longer than OS64_FETCH_ACCEPT_MAX");
_Static_assert(YONDER_FONT_SFNT_MAX == OS64_FONT_FILE_MAX,
               "an unwrapped font is no larger than a text context opens");

static void *font_alloc(void *context, size_t size)
{
    (void)context;
    return os64_malloc(size);
}

static void font_free(void *context, void *bytes, size_t size)
{
    (void)context;
    (void)size;
    os64_free(bytes);
}

// The worker borrows the operation table, never the page's engine. The
// returned copy outlives this scratch engine and follows the WOFF release path.
static os64_font_status_t unwrap_woff2(const uint8_t *bytes, size_t len, yonder_webfont_t *f)
{
    const os64_font_backend_t *backend = os64_freetype_backend_v1();
    if (!backend || backend->revision != OS64_FONT_BACKEND_REVISION ||
        backend->struct_size < offsetof(os64_font_backend_t, unwrap_woff2) + sizeof(backend->unwrap_woff2) ||
        !backend->unwrap_woff2)
        return OS64_FONT_UNSUPPORTED;

    os64_font_engine_options_t options = {
        .memory = {NULL, font_alloc, font_free},
        .memory_cap = OS64_FONT_MEMORY_MAX,
    };
    os64_font_engine_t *engine = NULL;
    os64_font_status_t status = backend->engine_create(&options, &engine);
    if (status == OS64_FONT_OK) {
        status = backend->unwrap_woff2(engine, bytes, len, &f->sfnt, &f->len);
        backend->engine_destroy(engine);
    }
    return status;
}

// The bytes as an SFNT, by their signature: kept as they are, unwrapped,
// or refused with the reason. The caller keeps `bytes`.
static void make_sfnt(const uint8_t *bytes, size_t len, yonder_webfont_t *f)
{
    f->fetched = true;
    f->got = len;
    f->container = yonder_font_sniff(bytes, len);
    if (f->container == YONDER_FONT_SFNT) {
        f->sfnt = os64_malloc(len);
        if (f->sfnt == NULL) {
            os64_strcopy(f->why, sizeof(f->why), "no memory to keep it");
            return;
        }
        os64_memcpy(f->sfnt, bytes, len);
        f->len = len;
        f->ok = true;
    } else if (f->container == YONDER_FONT_WOFF) {
        yonder_font_status_t st = yonder_font_unwrap_woff(bytes, len, &f->sfnt, &f->len);
        if (st == YONDER_FONT_OK)
            f->ok = true;
        else
            os64_snprintf(f->why, sizeof(f->why), "a broken WOFF (%s)", yonder_font_status_name(st));
    } else if (f->container == YONDER_FONT_WOFF2) {
        os64_font_status_t st = unwrap_woff2(bytes, len, f);
        if (st == OS64_FONT_OK)
            f->ok = true;
        else
            os64_strcopy(f->why, sizeof(f->why),
                         st == OS64_FONT_NO_MEMORY ? "no memory for WOFF2" :
                         st == OS64_FONT_LIMIT ? "past the WOFF2 size limit" :
                         st == OS64_FONT_UNSUPPORTED ? "unsupported WOFF2" : "a broken WOFF2");
    } else {
        os64_strcopy(f->why, sizeof(f->why), "not a font");
    }
}

int64_t yonder_webfont_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    yonder_webfont_job_t *j = job;
    yonder_webfont_t *f = os64_calloc(1, sizeof(*f));
    if (f == NULL)
        return -1;
    *out = f;
    f->container = YONDER_FONT_UNKNOWN;
    // A blob: address's font is its entry's bytes, read in place
    // (BLOB_URLS.md); make_sfnt keeps its own copy of a face it takes.
    if (j->blob != NULL) {
        size_t len = os64_dom_blob_length(j->blob);
        if (len > 0 && len <= OS64_FONT_FILE_MAX)
            make_sfnt(os64_dom_blob_bytes(j->blob), len, f);
        else
            os64_strcopy(f->why, sizeof(f->why), len == 0 ? "its blob: entry is empty" : "past the font file cap");
        return f->ok ? 1 : 0;
    }
    // A font on a page read from disk is a file beside it.
    uint8_t *file = NULL;
    size_t file_len = 0;
    yonder_local_t local = yonder_local_read(&j->hooks, j->url, OS64_FONT_FILE_MAX, &file, &file_len);
    if (local != YONDER_LOCAL_NONE) {
        if (local == YONDER_LOCAL_REFUSED)
            os64_strcopy(f->why, sizeof(f->why), YONDER_LOCAL_REFUSED_WHY);
        else if (local != YONDER_LOCAL_READ || file_len == 0)
            os64_strcopy(f->why, sizeof(f->why), "could not be read");
        else
            make_sfnt(file, file_len, f);
        os64_free(file);
        return f->ok ? 1 : 0;
    }
    os64_fetch_options_t opt = {0};
    opt.user_agent = j->agent;
    opt.accept = WEBFONT_ACCEPT;
    j->hooks.cancelled = cancelled;
    j->hooks.cancel_ctx = ctx;
    way_whole_t body;
    if (!way_fetch_whole(&j->hooks, j->url, &opt, OS64_FONT_FILE_MAX, &body)) {
        os64_snprintf(f->why, sizeof(f->why), "did not fetch (%s)", os64_fetch_status_name(body.fetch));
        return 0;
    }
    // An error's body is the server's page about the error, not the font.
    if (cancelled(ctx))
        os64_strcopy(f->why, sizeof(f->why), "cancelled");
    else if (body.status != 0 && (body.status < 200 || body.status >= 300))
        os64_snprintf(f->why, sizeof(f->why), "HTTP %d", (int)body.status);
    else if (body.len == 0)
        os64_strcopy(f->why, sizeof(f->why), "an empty reply");
    else
        make_sfnt(body.bytes, body.len, f);
    os64_free(body.bytes);
    return f->ok ? 1 : 0;
}

void yonder_webfont_release(void *job, void *product)
{
    yonder_webfont_t *f = product;
    if (f != NULL) {
        os64_free(f->sfnt);
        os64_free(f);
    }
    if (job != NULL) {
        os64_dom_blob_release(((yonder_webfont_job_t *)job)->blob);
        yonder_net_tap_done(((yonder_webfont_job_t *)job)->tap);
    }
    os64_free(job);
}
