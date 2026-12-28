// icon_job.c: a page's icon fetched, marked and drawn small on a worker
// (icon_job.h).

#include "icon_job.h"

#include "fetch_job.h"
#include "icon.h"
#include "os64/fmt.h"
#include "os64/geometry_backend.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "png/png.h"
#include "scale.h"

// What drawing one SVG icon may hold at a time beside its document: a
// picture's admission (PICTURE_RESERVE) covers it.
#define ICON_SVG_MEMORY ((size_t)64u << 20)

typedef struct {
    size_t bytes;
} Ledger;

static os64_geometry_status_t ledger_alloc(void *ctx, size_t bytes, void **out)
{
    Ledger *l = ctx;
    *out = NULL;
    if (bytes > ICON_SVG_MEMORY - l->bytes)
        return OS64_GEOMETRY_LIMIT;
    *out = os64_malloc(bytes);
    if (*out == NULL)
        return OS64_GEOMETRY_NO_MEMORY;
    l->bytes += bytes;
    return OS64_GEOMETRY_OK;
}

static void ledger_free(void *ctx, void *p, size_t bytes)
{
    os64_free(p);
    ((Ledger *)ctx)->bytes -= bytes;
}

// The size a `w` x `h` picture is drawn at in a `side` square: its longer
// side made `side` when it is more, its shape kept, no side under a pixel.
static void fit(uint32_t w, uint32_t h, uint32_t side, uint32_t *fw, uint32_t *fh)
{
    uint32_t longer = w > h ? w : h;
    *fw = w;
    *fh = h;
    if (longer > side) {
        *fw = (uint32_t)(((uint64_t)w * side + longer / 2) / longer);
        *fh = (uint32_t)(((uint64_t)h * side + longer / 2) / longer);
    }
    if (*fw == 0)
        *fw = 1;
    if (*fh == 0)
        *fh = 1;
}

// `pixels` (`w` x `h`, neither over `side`) put in the middle of the square.
static void centre(const uint32_t *pixels, uint32_t w, uint32_t h, uint32_t *square, uint32_t side)
{
    uint32_t left = (side - w) / 2, top = (side - h) / 2;
    for (uint32_t y = 0; y < h; y++)
        os64_memcpy(square + (size_t)(top + y) * side + left, pixels + (size_t)y * w, (size_t)w * sizeof(*pixels));
}

static bool draw_raster(const uint32_t *pixels, uint32_t w, uint32_t h, uint32_t *square, uint32_t side)
{
    uint32_t small[YONDER_ICON_LARGE * YONDER_ICON_LARGE], fw, fh;
    if (w == 0 || h == 0)
        return false;
    fit(w, h, side, &fw, &fh);
    if (fw == w && fh == h) {
        centre(pixels, w, h, square, side);
        return true;
    }
    if (!yonder_reduce_picture(pixels, w, h, small, fw, fh))
        return false;
    centre(small, fw, fh, square, side);
    return true;
}

static bool is_ico(const uint8_t *bytes, size_t len)
{
    return len >= 4 && bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 1 && bytes[3] == 0;
}

// An ICO holds several sizes: each square is drawn from the smallest that
// fills it, else the largest there is (os64_image_decode_near), and the mark
// is of the two that rule gives for what Chrome wants, 16 and 32.
static bool draw_ico(const uint8_t *bytes, size_t len, yonder_icon_t *icon)
{
    static const uint32_t kWanted[2] = {16, 32};
    yonder_icon_size_t sizes[2];
    for (int i = 0; i < 2; i++) {
        os64_image_t image = {0};
        if (os64_image_decode_near(bytes, len, kWanted[i], &image) != OS64_IMAGE_OK)
            return false;
        sizes[i] = (yonder_icon_size_t){image.width, image.height};
        bool drawn = i != 0 || draw_raster(image.pixels, image.width, image.height, icon->pixels.small,
                                           YONDER_ICON_SMALL);
        os64_image_free(&image);
        if (!drawn)
            return false;
    }
    os64_image_t image = {0};
    if (os64_image_decode_near(bytes, len, YONDER_ICON_LARGE, &image) != OS64_IMAGE_OK)
        return false;
    bool drawn = draw_raster(image.pixels, image.width, image.height, icon->pixels.large, YONDER_ICON_LARGE);
    os64_image_free(&image);
    icon->width = sizes[1].w;
    icon->height = sizes[1].h;
    icon->mark = yonder_icon_mark(sizes, 2);
    return drawn;
}

// An SVG is drawn at each size rather than scaled. Its text is left out: the
// fonts are the window thread's (DEBTS.md).
static bool draw_svg(const yonder_picture_t *p, const yonder_picture_job_t *job, bool (*cancelled)(void *),
                     void *ctx, uint32_t *square, uint32_t side)
{
    if (p->width == 0 || p->height == 0)
        return false;
    // Drawn from the size it says, up as well as down: it has no pixels to
    // blur.
    uint32_t longer = p->width > p->height ? p->width : p->height, w, h;
    w = (uint32_t)(((uint64_t)p->width * side + longer / 2) / longer);
    h = (uint32_t)(((uint64_t)p->height * side + longer / 2) / longer);
    Ledger ledger = {0};
    const os64_geometry_memory_t memory = {&ledger, ledger_alloc, ledger_free};
    const yonder_svg_image_view_t view = {
        .width = p->width, .height = p->height, .pixel_width = w ? w : 1, .pixel_height = h ? h : 1,
        .dark = job->dark, .reduced_motion = job->reduced_motion, .cancel_context = ctx, .cancelled = cancelled};
    yonder_svg_pixels_t drawn = {0};
    if (yonder_svg_document_render(p->svg, &view, &memory, os64_freetype_geometry_v1(), &drawn) != SVG_OK)
        return false;
    // A drawing with nothing in it may come without pixels: an empty square.
    if (drawn.pixels != NULL)
        centre(drawn.pixels, view.pixel_width, view.pixel_height, square, side);
    yonder_svg_pixels_free(&memory, &drawn);
    return true;
}

static bool draw_picture(const yonder_picture_t *p, const yonder_icon_job_t *job, bool (*cancelled)(void *),
                         void *ctx, yonder_icon_t *icon)
{
    icon->width = p->width;
    icon->height = p->height;
    if (p->kind == YONDER_PICTURE_SVG) {
        icon->mark = yonder_icon_svg_mark();
        return draw_svg(p, &job->picture, cancelled, ctx, icon->pixels.small, YONDER_ICON_SMALL) &&
               draw_svg(p, &job->picture, cancelled, ctx, icon->pixels.large, YONDER_ICON_LARGE);
    }
    const yonder_icon_size_t size = {p->width, p->height};
    icon->mark = yonder_icon_mark(&size, 1);
    if (p->kind == YONDER_PICTURE_SEQUENCE) {
        // An icon does not move: its first frame.
        const os64_image_frame_t *f = os64_image_sequence_frame(p->sequence);
        return draw_raster(f->pixels, f->width, f->height, icon->pixels.small, YONDER_ICON_SMALL) &&
               draw_raster(f->pixels, f->width, f->height, icon->pixels.large, YONDER_ICON_LARGE);
    }
    if (p->encoded != NULL && is_ico(p->encoded->bytes, p->encoded->length))
        return draw_ico(p->encoded->bytes, p->encoded->length, icon);
    // A data: address's bytes are not kept with the picture: read again.
    if (job->picture.data_url != NULL) {
        uint8_t *bytes = NULL;
        size_t len = 0;
        char type[WAY_MIME_SERIALIZED_MAX];
        if (yonder_fetch_data_url(job->picture.data_url, OS64_IMAGE_CAP_DEFAULT, &bytes, &len, type, sizeof(type))) {
            bool ico = is_ico(bytes, len), drawn = ico && draw_ico(bytes, len, icon);
            os64_free(bytes);
            if (ico)
                return drawn;
        }
    }
    return draw_raster(p->image.pixels, p->image.width, p->image.height, icon->pixels.small, YONDER_ICON_SMALL) &&
           draw_raster(p->image.pixels, p->image.width, p->image.height, icon->pixels.large, YONDER_ICON_LARGE);
}

int64_t yonder_icon_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    yonder_icon_job_t *j = job;
    yonder_icon_t *icon = os64_calloc(1, sizeof(*icon));
    if (icon == NULL)
        return -1;
    *out = icon;
    void *product = NULL;
    j->picture.recoverable = true;      // an ICO is decoded again at each size
    yonder_picture_run(&j->picture, cancelled, ctx, &product);
    yonder_picture_t *p = product;
    if (p == NULL) {
        os64_strcopy(icon->why, sizeof(icon->why), "no memory");
        return 0;
    }
    icon->fetched = p->fetched;
    icon->served = p->served;
    icon->body_bytes = p->body_bytes;
    icon->gone = p->http_status == 404;
    if (p->status == OS64_IMAGE_OK) {
        icon->ok = draw_picture(p, j, cancelled, ctx, icon);
        if (!icon->ok)
            os64_strcopy(icon->why, sizeof(icon->why), "could not be drawn");
    } else if (p->http_status != 0 && (p->http_status < 200 || p->http_status >= 300)) {
        os64_snprintf(icon->why, sizeof(icon->why), "HTTP %d", (int)p->http_status);
    } else if (p->why[0] != '\0') {
        os64_strcopy(icon->why, sizeof(icon->why), p->why);
    } else {
        os64_strcopy(icon->why, sizeof(icon->why), "in a format yonder does not decode");
    }
    yonder_picture_release(NULL, p);
    return icon->ok ? 1 : 0;
}

#define ICON_TEXT "data:image/png;base64,"
#define ICON_TEXT_MAX ((size_t)64 << 10)
#define ICON_SIDE_MAX 128u

char *yonder_icon_text(const yonder_icon_pixels_t *icon)
{
    static const char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t png[2048];
    size_t len = 0;
    if (os64_png_encode(icon->small, YONDER_ICON_SMALL, YONDER_ICON_SMALL, YONDER_ICON_SMALL * sizeof(uint32_t),
                        sizeof(icon->small), false, png, sizeof(png), &len) != OS64_PNG_OK)
        return NULL;
    char *text = os64_malloc(sizeof(ICON_TEXT) + (len + 2) / 3 * 4);
    if (text == NULL)
        return NULL;
    os64_memcpy(text, ICON_TEXT, sizeof(ICON_TEXT) - 1);
    char *to = text + sizeof(ICON_TEXT) - 1;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t three = (uint32_t)png[i] << 16 | (i + 1 < len ? (uint32_t)png[i + 1] << 8 : 0) |
                         (i + 2 < len ? png[i + 2] : 0);
        *to++ = kDigits[three >> 18];
        *to++ = kDigits[three >> 12 & 63];
        *to++ = i + 1 < len ? kDigits[three >> 6 & 63] : '=';
        *to++ = i + 2 < len ? kDigits[three & 63] : '=';
    }
    *to = '\0';
    return text;
}

bool yonder_icon_read(const char *text, yonder_icon_pixels_t *icon)
{
    uint8_t *bytes = NULL;
    size_t len = 0;
    char type[WAY_MIME_SERIALIZED_MAX];
    os64_png_image_t image = {0};
    os64_memset(icon, 0, sizeof(*icon));
    if (os64_strlen(text) > ICON_TEXT_MAX || !yonder_fetch_data_url(text, ICON_TEXT_MAX, &bytes, &len, type, sizeof(type)))
        return false;
    bool read = os64_png_decode(bytes, len, ICON_SIDE_MAX * ICON_SIDE_MAX, &image) == OS64_PNG_OK &&
                image.width <= ICON_SIDE_MAX && image.height <= ICON_SIDE_MAX &&
                draw_raster(image.pixels, image.width, image.height, icon->small, YONDER_ICON_SMALL) &&
                draw_raster(image.pixels, image.width, image.height, icon->large, YONDER_ICON_LARGE);
    os64_png_free(&image);
    os64_free(bytes);
    return read;
}

void yonder_icon_release(void *job, void *product)
{
    os64_free(product);
    // The picture's job is this one's first member, so this frees the whole.
    yonder_picture_release(job, NULL);
}
