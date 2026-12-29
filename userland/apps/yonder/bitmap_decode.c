// createImageBitmap(blob)'s pictures (dom/canvas.h, os64_dom_bitmap_decode_t),
// decoded on two threads of their own so a page's picture never waits for
// them. A worker owns the bytes and the pixels until the window reaps its
// result; cancellation hands their disposal to the pool.
#include "bitmap_decode.h"
#include <image/image.h>
#include <os64/os64.h>
#include <os64/work.h>

enum {
    WORKERS = 2,
    BUDGET = 256u << 20,        // the most the decodes under way hold together
    MAX_JOBS = 32,              // over every page of the window
};
// A job is charged what it holds at its peak: its bytes, the picture and all
// the decoder's working memory (os64_image_decode_memory, from the file's own
// header). The decode is run within that charge, so a header that lies about
// the picture costs the picture and not the budget. The pool admits a job
// when its charge fits beside those already running, from a worker's taking
// it to its reaping; one over BUDGET by itself is no picture.
//
// Outside the budget are the bytes of jobs that wait, which s_decoder.inputs
// counts with the running ones' and holds under BUDGET as well, and the
// pixels of those reaped and not yet released. A finished job is left with
// the pool, its charge standing, until the window asks for one that is
// finished too, so what is reaped together was all inside the budget.

typedef struct {
    // Two, the window until it releases the job and the pool until it is
    // reaped or disposed of, so that `finished` can be read whatever a pool
    // that failed has done with the rest.
    int holders;
    bool finished;          // the worker's last word, read by the window
    // The pool's until reaped, and then the window's.
    uint8_t *input;         // NULL for a file refused by its header
    os64_image_t image;
    // Set before the pool has it.
    size_t length, memory;
    // The window's alone.
    os64_work_id_t id;
    bool reaped, ok;
} Decode;

static struct {
    os64_work_pool_t *pool;
    int64_t window;
    uint32_t bit;
    uint64_t last_owner;
    unsigned jobs;          // not yet released
    size_t inputs;          // their files' bytes together
} s_decoder;

// A picture damaged past its first rows is shown in an img and is no bitmap:
// `why` is what was missing.
static int64_t run(void *opaque, bool (*cancelled)(void *), void *ctx, void **out)
{
    (void)out;
    Decode *d = opaque;
    int64_t verdict = -1;
    if (d->input != NULL && !cancelled(ctx)) {
        os64_image_told_t told;
        os64_image_status_t status = os64_image_decode_within(d->input, d->length, d->memory, &d->image, &told);
        os64_free(d->input);
        d->input = NULL;
        if (status == OS64_IMAGE_OK && told.why == NULL) verdict = 0;
    }
    __atomic_store_n(&d->finished, true, __ATOMIC_RELEASE);
    return verdict;
}

static void let_go(Decode *d)
{
    if (__atomic_sub_fetch(&d->holders, 1, __ATOMIC_ACQ_REL) == 0) os64_free(d);
}

// The pool's hold, ended by the pool or, for a job reaped, by the window.
static void discard(void *opaque, void *product)
{
    (void)product;
    Decode *d = opaque;
    os64_image_free(&d->image);
    os64_free(d->input);
    let_go(d);
}

// A file whose header says there is no picture here is still a job, of no
// bytes, so its answer comes as every other's does; NULL is for one that may
// be taken later.
static void *submit(uint64_t *owner, const uint8_t *bytes, size_t length)
{
    size_t memory;
    if (os64_image_decode_memory(bytes, length, &memory) != OS64_IMAGE_OK ||
        length > BUDGET - sizeof(Decode) || memory > BUDGET - sizeof(Decode) - length)
        length = memory = 0;
    if (s_decoder.jobs == MAX_JOBS || length > BUDGET - s_decoder.inputs) return NULL;
    if (s_decoder.pool == NULL)
        s_decoder.pool = os64_work_pool_create_named(WORKERS, BUDGET, s_decoder.window, s_decoder.bit, "bitmap-decode");
    if (s_decoder.pool == NULL || os64_work_pool_error(s_decoder.pool)) return NULL;
    if (*owner == 0) *owner = ++s_decoder.last_owner;
    Decode *d = os64_calloc(1, sizeof(*d));
    uint8_t *input = length != 0 ? os64_malloc(length) : NULL;
    if (d != NULL && (input != NULL || length == 0)) {
        if (length != 0) os64_memcpy(input, bytes, length);
        *d = (Decode){.holders = 2, .input = input, .length = length, .memory = memory};
        os64_work_t work = {.run = run, .release = discard, .job = d, .reserve = sizeof(*d) + length + memory};
        d->id = os64_work_submit(s_decoder.pool, &work);
        if (d->id != 0) {
            s_decoder.jobs++;
            s_decoder.inputs += length;
            return d;
        }
    }
    os64_free(input);
    os64_free(d);
    return NULL;
}

static int poll(void *handle, draw2d_surface_t *pixels)
{
    Decode *asked = handle;
    os64_work_id_t id;
    int64_t verdict;
    void *job, *product;
    if (!asked->reaped && __atomic_load_n(&asked->finished, __ATOMIC_ACQUIRE)) {
        while (os64_work_reap(s_decoder.pool, &id, &verdict, &job, &product)) {
            Decode *d = job;
            d->reaped = true;
            d->ok = verdict == 0;
        }
    }
    // One finished and not yet to be reaped: the pool rings when it is.
    if (!asked->reaped) return os64_work_pool_error(s_decoder.pool) ? -1 : 0;
    if (!asked->ok) return -1;
    const os64_image_t *image = &asked->image;
    *pixels = (draw2d_surface_t){image->pixels, image->width, image->height, (size_t)image->width * 4,
                                 (size_t)image->width * image->height * 4, DRAW2D_ARGB8_STRAIGHT};
    return 1;
}

static void release(void *handle)
{
    Decode *d = handle;
    s_decoder.jobs--;
    s_decoder.inputs -= d->length;
    if (d->reaped) discard(d, NULL);
    else os64_work_cancel(s_decoder.pool, d->id);
    let_go(d);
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
