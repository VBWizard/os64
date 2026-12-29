// createImageBitmap(blob)'s pictures (dom/canvas.h, os64_dom_bitmap_decode_t).
//
// A window's are decoded on two threads of their own so a page's picture
// never waits for them. The thread owns the bytes and the pixels until the
// window reaps its result; cancellation hands their disposal to the pool,
// and the thread never touches a ticket, which is the window's.
//
// A web worker's are decoded on the worker's own thread, which no picture
// waits for, when it asks how one is getting on: the pool above is one
// thread's to reap. The worker's next task waits for the decode.
#include "bitmap_decode.h"
#include <image/image.h>
#include <os64/fmt.h>
#include <os64/os64.h>
#include <os64/work.h>

enum {
    WORKERS = 2,
    BUDGET = 256u << 20,        // what the decodes running at once are charged
    RESERVE = 96u << 20,        // the charge of one, and the most bytes one takes
    MAX_JOBS = 32,              // over every page of the window
};
// The pool's budget covers a decode from a worker's taking it to its reaping.
// The bytes of one that waits, and the pixels of one reaped and not yet
// released, are outside it: MAX_JOBS and libdom's own count of the jobs a
// window has out bound those.

typedef struct Decode Decode;
typedef struct {
    os64_work_id_t id;
    Decode *result;
} Ticket;

struct Decode {
    Ticket *ticket;             // the window's; NULL for a worker's
    uint8_t *input;             // NULL once decoded
    size_t length;
    os64_image_t image;
    bool ok;
};

static struct {
    os64_work_pool_t *pool;
    int64_t window;
    uint32_t bit;
    uint64_t last_owner;
    unsigned tickets;
} s_decoder;

// A picture damaged past its first rows is shown in an img and is no bitmap:
// `why` is what was missing.
static void decode(Decode *d)
{
    os64_image_told_t told = {0};
    os64_image_status_t status = os64_image_decode_told(d->input, d->length, 0, &d->image, &told);
    os64_free(d->input);
    d->input = NULL;
    d->ok = status == OS64_IMAGE_OK && told.why == NULL;
}

static int decoded(const Decode *d, draw2d_surface_t *pixels)
{
    if (!d->ok) return -1;
    const os64_image_t *image = &d->image;
    *pixels = (draw2d_surface_t){image->pixels, image->width, image->height, (size_t)image->width * 4,
                                 (size_t)image->width * image->height * 4, DRAW2D_ARGB8_STRAIGHT};
    return 1;
}

static int64_t run(void *opaque, bool (*cancelled)(void *), void *ctx, void **out)
{
    (void)out;
    if (!cancelled(ctx)) decode(opaque);
    return 0;
}

static void discard(void *opaque, void *product)
{
    (void)product;
    Decode *d = opaque;
    os64_image_free(&d->image);
    os64_free(d->input);
    os64_free(d);
}

static void *submit(uint64_t *owner, const uint8_t *bytes, size_t length)
{
    if (length == 0 || length > RESERVE || s_decoder.tickets == MAX_JOBS) return NULL;
    if (s_decoder.pool == NULL)
        s_decoder.pool = os64_work_pool_create_named(WORKERS, BUDGET, s_decoder.window, s_decoder.bit, "bitmap-decode");
    if (s_decoder.pool == NULL || os64_work_pool_error(s_decoder.pool)) return NULL;
    if (*owner == 0) *owner = ++s_decoder.last_owner;
    Decode *d = os64_calloc(1, sizeof(*d));
    Ticket *ticket = os64_calloc(1, sizeof(*ticket));
    uint8_t *input = os64_malloc(length);
    if (d != NULL && ticket != NULL && input != NULL) {
        os64_memcpy(input, bytes, length);
        *d = (Decode){.ticket = ticket, .input = input, .length = length};
        os64_work_t work = {.run = run, .release = discard, .job = d, .reserve = RESERVE};
        ticket->id = os64_work_submit(s_decoder.pool, &work);
        if (ticket->id != 0) {
            s_decoder.tickets++;
            return ticket;
        }
    }
    os64_free(input);
    os64_free(ticket);
    os64_free(d);
    return NULL;
}

static int poll(void *handle, draw2d_surface_t *pixels)
{
    Ticket *t = handle;
    os64_work_id_t id;
    int64_t verdict;
    void *job, *product;
    while (os64_work_reap(s_decoder.pool, &id, &verdict, &job, &product)) {
        Decode *d = job;
        d->ticket->result = d;
    }
    if (t->result == NULL) return os64_work_pool_error(s_decoder.pool) ? -1 : 0;
    return decoded(t->result, pixels);
}

static void release(void *handle)
{
    Ticket *t = handle;
    if (t->result != NULL) discard(t->result, NULL);
    else os64_work_cancel(s_decoder.pool, t->id);
    s_decoder.tickets--;
    os64_free(t);
}

void yonder_bitmap_decode_init(int64_t window, uint32_t bit)
{
    s_decoder.window = window;
    s_decoder.bit = bit;
}

void yonder_bitmap_decode_shutdown(void)
{
    os64_work_pool_destroy(s_decoder.pool);
    s_decoder.pool = NULL;
}

const os64_dom_bitmap_decode_t yonder_bitmap_decode_ops = {submit, poll, release};

void yonder_bitmap_refusal(char *out, size_t cap, uint32_t width, uint32_t height, const char *why)
{
    if (width || height) os64_snprintf(out, cap, "%ux%u: %s", width, height, why);
    else os64_snprintf(out, cap, "%s", why);
}

static void *here_submit(uint64_t *owner, const uint8_t *bytes, size_t length)
{
    (void)owner;
    if (length == 0 || length > RESERVE) return NULL;
    Decode *d = os64_calloc(1, sizeof(*d));
    uint8_t *input = d != NULL ? os64_malloc(length) : NULL;
    if (input == NULL) {
        os64_free(d);
        return NULL;
    }
    os64_memcpy(input, bytes, length);
    *d = (Decode){.input = input, .length = length};
    return d;
}

static int here_poll(void *handle, draw2d_surface_t *pixels)
{
    Decode *d = handle;
    if (d->input != NULL) decode(d);
    return decoded(d, pixels);
}

static void here_release(void *handle)
{
    discard(handle, NULL);
}

const os64_dom_bitmap_decode_t yonder_bitmap_decode_here_ops = {here_submit, here_poll, here_release};
