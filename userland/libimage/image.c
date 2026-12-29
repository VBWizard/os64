// BMP/PPM decoding and format dispatch; every other format has its own parser.
#include "os64/os64.h"
#include "image/image.h"
#include "os64/slurp.h"
#include "os64/mem.h"
#include "png/png.h"
#include "jpeg/jpeg.h"
#include "webp/webp.h"
#include "gif.h"
#include "ico.h"
#include "png_door.h"

const char *os64_image_status_name(os64_image_status_t status)
{
    switch (status) {
        case OS64_IMAGE_OK:             return "ok";
        case OS64_IMAGE_NO_FILE:        return "could not open";   // NOT "no such file": open cannot yet tell absent from unopenable (slurp.h, Codex #30 rd10)
        case OS64_IMAGE_TOO_BIG:        return "file too large";
        case OS64_IMAGE_IO_ERROR:       return "read error";
        case OS64_IMAGE_NO_MEMORY:      return "out of memory";
        case OS64_IMAGE_UNKNOWN_FORMAT: return "not an image we recognize";
        case OS64_IMAGE_MALFORMED:      return "malformed image";
        case OS64_IMAGE_UNSUPPORTED:    return "unsupported variant";
        case OS64_IMAGE_LIMIT:          return "image resource limit";
        case OS64_IMAGE_END:            return "end of image sequence";
    }
    return "unknown";
}

void os64_image_free(os64_image_t *img)
{
    if (img == NULL)
        return;
    os64_free(img->pixels);
    img->pixels = NULL;
    img->width = 0;
    img->height = 0;
}

// ── shared helpers ──────────────────────────────────────────────────────────

// Allocate the pixel plane for w x h, with the overflow argument made once
// here instead of at each decoder. OS64_IMAGE_DIM_MAX bounds each axis at
// 16384, so w*h is at most 2^28 and w*h*4 at most 2^30 — both comfortably
// inside size_t on x86-64, which is what makes the multiplication below safe
// rather than merely lucky.
static os64_image_status_t alloc_pixels(uint32_t w, uint32_t h,
                                        os64_image_t *out)
{
    if (w == 0 || h == 0 || w > OS64_IMAGE_DIM_MAX || h > OS64_IMAGE_DIM_MAX)
        return OS64_IMAGE_MALFORMED;

    size_t count = (size_t)w * (size_t)h;
    uint32_t *px = (uint32_t *)os64_malloc(count * sizeof(uint32_t));
    if (px == NULL)
        return OS64_IMAGE_NO_MEMORY;

    out->width = w;
    out->height = h;
    out->pixels = px;
    return OS64_IMAGE_OK;
}

// ── PPM (P6) ────────────────────────────────────────────────────────────────
//
// Netpbm's binary portable pixmap: "P6", whitespace-and-#-comment separated
// width, height and maxval, then exactly one whitespace byte, then raw RGB
// triples. Jef Poskanzer's 1988 format, and still the easiest way to get a
// picture out of a program that has no libraries.

// WHAT COUNTS AS WHITESPACE, ANSWERED ONCE (Codex #30 rd5). Three sites
// used to spell it by hand as the four bytes everybody remembers — space,
// tab, CR, LF — and all three forgot the two nobody does: vertical tab and
// form feed. Netpbm's own reader (libnetpbm's pm_getc/pm_getuint) accepts
// them via isspace(), so a file that separates its header with '\f' is a
// legal picture that os64 was refusing while claiming to parse "whitespace-
// separated" input. One predicate, so the next reviewer who finds a seventh
// byte fixes it in one place rather than in the two they happened to spot.
static bool ppm_is_ws(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
           c == '\v' || c == '\f';
}

static bool ppm_skip_ws(const uint8_t *d, size_t len, size_t *i)
{
    for (;;) {
        while (*i < len && ppm_is_ws(d[*i]))
            (*i)++;
        // A '#' runs to end of line and may appear anywhere whitespace may —
        // including between the width and the height, which is why this is a
        // loop and not two straight-line skips.
        if (*i < len && d[*i] == '#') {
            while (*i < len && d[*i] != '\n')
                (*i)++;
            continue;
        }
        return *i < len;
    }
}

static bool ppm_read_uint(const uint8_t *d, size_t len, size_t *i,
                          uint32_t *out)
{
    if (!ppm_skip_ws(d, len, i))
        return false;
    uint32_t v = 0;
    int digits = 0;
    while (*i < len && d[*i] >= '0' && d[*i] <= '9') {
        // Refuse before the overflow, not after: a header of forty nines
        // must not wrap into a plausible-looking small number.
        if (v > (OS64_IMAGE_DIM_MAX * 10u))
            return false;
        v = v * 10u + (uint32_t)(d[*i] - '0');
        (*i)++;
        digits++;
    }
    if (digits == 0)
        return false;
    *out = v;
    return true;
}

typedef struct {
    uint32_t w, h, maxval;
    size_t at;          // the first sample; the whole raster is in the file
} ppm_t;

static os64_image_status_t ppm_header(const uint8_t *d, size_t len, ppm_t *out)
{
    size_t i = 2;   // past "P6"
    uint32_t w, h, maxval;

    // WHITESPACE MUST FOLLOW THE MAGIC (Codex #30 rd2) — the unclosed edge of
    // rd1's separator fix, found in the same file one round later. Parsing
    // began at byte 2 and ppm_read_uint never required that it skipped
    // anything, so `P61 1 255\n...` read the '1' of "P61" as the width and
    // decoded a 1x1 image out of a magic number that is not P6 at all. The
    // format is whitespace-separated from end to end; every place that is
    // true has to ask, not just the one a review pointed at.
    if (i >= len || !ppm_is_ws(d[i]))
        return OS64_IMAGE_MALFORMED;

    if (!ppm_read_uint(d, len, &i, &w) ||
        !ppm_read_uint(d, len, &i, &h) ||
        !ppm_read_uint(d, len, &i, &maxval))
        return OS64_IMAGE_MALFORMED;

    // ANY maxval UNDER 256 IS ONE BYTE PER SAMPLE (Codex #30 rd6) — the
    // spec's rule, and not the one this decoder used to apply. It refused
    // everything but 255 as UNSUPPORTED, so `P6 1 1 100` — a legal file
    // whose samples run 0..100 — was turned away while the comment beside
    // the check claimed "255 means one byte", which was the wrong half of
    // the truth. Samples are SCALED to 0..255 below; a maxval of 255 scales
    // by exactly one. A 16-bit PPM (maxval 256..65535, two bytes a sample)
    // is a legal file we simply do not decode — UNSUPPORTED, not MALFORMED,
    // because there is nothing wrong with it.
    if (maxval == 0 || maxval > 65535)
        return OS64_IMAGE_MALFORMED;
    if (maxval > 255)
        return OS64_IMAGE_UNSUPPORTED;

    // Exactly ONE whitespace byte separates the header from the data, by the
    // spec — and it matters, because the first pixel byte may itself be a
    // space or a newline and skipping "whitespace" here would eat it.
    //
    // CHECK IT, do not merely step over it (Codex #30 rd1): stepping over
    // whatever happens to be there accepts `P6 1 1 255X...` as an image and
    // shifts the whole raster by a byte — a malformed header decoding to a
    // picture that is subtly wrong rather than to a refusal. The comment
    // above already said the separator was whitespace; the code had not been
    // asking.
    if (i >= len || !ppm_is_ws(d[i]))
        return OS64_IMAGE_MALFORMED;
    i++;

    // LENGTH BEFORE ALLOCATION (Codex #30 rd1). A twenty-byte file whose
    // header claims 16384x16384 would otherwise allocate a 1 GiB pixel plane
    // and only then discover it is truncated — which defeats the whole point
    // of the cap, since the memory a hostile file costs us is decided by its
    // HEADER rather than its size. The BMP path already checked first; this
    // one did not, so the guard existed on one door of two.
    // Dimensions first, so the multiplication below is bounded BEFORE it is
    // performed rather than justified afterwards. (alloc_pixels checks these
    // too; that is its job, not a reason for this arithmetic to run on
    // numbers nobody has looked at.)
    if (w == 0 || h == 0 || w > OS64_IMAGE_DIM_MAX || h > OS64_IMAGE_DIM_MAX)
        return OS64_IMAGE_MALFORMED;
    size_t need = (size_t)w * (size_t)h * 3u;
    if (len - i < need)
        return OS64_IMAGE_MALFORMED;            // the header promised more than
                                                // the file contains
    *out = (ppm_t){w, h, maxval, i};
    return OS64_IMAGE_OK;
}

static os64_image_status_t decode_ppm(const uint8_t *d, size_t len,
                                      os64_image_t *out)
{
    ppm_t head;
    os64_image_status_t st = ppm_header(d, len, &head);
    if (st == OS64_IMAGE_OK)
        st = alloc_pixels(head.w, head.h, out);
    if (st != OS64_IMAGE_OK)
        return st;

    uint32_t w = head.w, h = head.h, maxval = head.maxval;
    const uint8_t *p = d + head.at;
    uint32_t *px = out->pixels;
    size_t count = (size_t)w * (size_t)h;
    if (maxval == 255) {
        // The overwhelmingly common case, kept as a straight copy.
        for (size_t n = 0; n < count; n++) {
            px[n] = 0xff000000u | ((uint32_t)p[0] << 16) |
                                  ((uint32_t)p[1] << 8)  | (uint32_t)p[2];
            p += 3;
        }
        return OS64_IMAGE_OK;
    }
    // Scale 0..maxval onto 0..255, rounding to nearest. A sample ABOVE
    // maxval is a malformed file by the spec; it is clamped rather than
    // refused, because by this point the plane is allocated and the rest of
    // the picture is fine — one hot pixel is not a reason to show nothing.
    for (size_t n = 0; n < count; n++) {
        uint32_t c[3];
        for (int k = 0; k < 3; k++) {
            uint32_t s = p[k] > maxval ? maxval : p[k];
            c[k] = (s * 255u + maxval / 2u) / maxval;
        }
        px[n] = 0xff000000u | (c[0] << 16) | (c[1] << 8) | c[2];
        p += 3;
    }
    return OS64_IMAGE_OK;
}

// ── BMP ─────────────────────────────────────────────────────────────────────
//
// 14-byte file header, then a DIB header whose first field is its own size.
// We decode BITMAPINFOHEADER (40) and the larger V4/V5 headers, since those
// are supersets and everything we read lives in the first 40 bytes.
//
// The two traps, both of which have bitten every BMP reader ever written:
// rows are padded to a 4-BYTE BOUNDARY, and a POSITIVE height means the
// image is stored BOTTOM-UP (row 0 of the file is the bottom row of the
// picture). A negative height means top-down. Both appear in the wild.
//
// AND ONE FIELD IGNORED ON PURPOSE: bfSize (bytes 2..5), the file's own
// declared length. It is the least reliable number in the format — real
// writers put 0 there, or the size of some earlier save — and every decoder
// that has survived the wild (stb_image, Windows' own loader) reads past it
// without a glance. Refusing on it would turn away legal-in-practice files
// to protect nothing: the guard against reading beyond the data is the
// ACTUAL buffer length, checked by division below before a byte of the
// raster is touched. So "a header that disagrees with the file is refused"
// (the doctrine at the top of this file) means the dimensions and offsets
// the decode DEPENDS on, not a field it never uses. Declined as Codex #30
// rd7; DEBTS.md's NOT-debts list carries the ruling.

static uint16_t rd16(const uint8_t *d) { return (uint16_t)(d[0] | (d[1] << 8)); }
static uint32_t rd32(const uint8_t *d)
{
    return (uint32_t)d[0] | ((uint32_t)d[1] << 8) |
           ((uint32_t)d[2] << 16) | ((uint32_t)d[3] << 24);
}

#define BMP_FILE_HEADER  14u
#define BMP_INFO_MIN     40u

typedef struct {
    uint32_t w, h, bytes_pp;
    size_t stride;
    bool bottom_up;
    const uint8_t *base;    // its first row; every row is in the file
} bmp_t;

static os64_image_status_t bmp_header(const uint8_t *d, size_t len, bmp_t *out)
{
    // Enough bytes to READ the DIB size field — and no more than that, yet
    // (Codex #30 rd11). This used to demand a full BITMAPINFOHEADER before
    // looking at the size, so a 30-byte OS/2 core BMP (14 + 12 + one padded
    // row) was called MALFORMED by the length check before the branch below
    // could call it UNSUPPORTED, which is what it is: a legal file we do not
    // decode. The classification has to run on the field, not on a length
    // that presumes the answer.
    if (len < BMP_FILE_HEADER + 4u)
        return OS64_IMAGE_MALFORMED;

    uint32_t data_off = rd32(d + 10);
    uint32_t dib_size = rd32(d + 14);
    // TWO DIFFERENT COMPLAINTS, AND THEY HAD BEEN SHARING AN ANSWER (Codex
    // #30 rd4). A DIB header SMALLER than BITMAPINFOHEADER is a variant we do
    // not decode — the OS/2 core header — and that is UNSUPPORTED. A header
    // whose declared size runs past the end of the file is a BROKEN FILE, and
    // this header's own contract says that is MALFORMED. Answering
    // UNSUPPORTED for the second told the user their perfectly ordinary
    // 40-byte BITMAPINFOHEADER was a format we lack support for, when what we
    // actually lacked was the rest of their file.
    if (dib_size < BMP_INFO_MIN)
        return OS64_IMAGE_UNSUPPORTED;
    if (dib_size > len - BMP_FILE_HEADER)
        return OS64_IMAGE_MALFORMED;

    int32_t  bw     = (int32_t)rd32(d + 18);
    int32_t  bh     = (int32_t)rd32(d + 22);
    uint16_t planes = rd16(d + 26);
    uint16_t bpp    = rd16(d + 28);
    uint32_t comp   = rd32(d + 30);

    if (planes != 1)
        return OS64_IMAGE_MALFORMED;
    if (comp != 0)
        return OS64_IMAGE_UNSUPPORTED;   // RLE4/8, BITFIELDS, JPEG, PNG-in-BMP
    if (bpp != 24 && bpp != 32)
        return OS64_IMAGE_UNSUPPORTED;   // palettes and 16-bit: not yet

    // A negative height is top-down. INT32_MIN has no positive counterpart,
    // so it is refused here rather than negated into itself — the one input
    // that turns a tidy sign flip into a wrong answer.
    bool bottom_up = true;
    if (bh < 0) {
        if (bh == (int32_t)0x80000000)
            return OS64_IMAGE_MALFORMED;
        bottom_up = false;
        bh = -bh;
    }
    if (bw <= 0 || bh <= 0)
        return OS64_IMAGE_MALFORMED;

    uint32_t w = (uint32_t)bw;
    uint32_t h = (uint32_t)bh;
    if (w > OS64_IMAGE_DIM_MAX || h > OS64_IMAGE_DIM_MAX)
        return OS64_IMAGE_MALFORMED;

    // Row stride: bytes of pixel, rounded up to a multiple of 4. Bounded
    // above by 16384 * 4 + 3, so no overflow is possible here.
    uint32_t bytes_pp = bpp / 8u;
    size_t   stride   = (((size_t)w * bytes_pp) + 3u) & ~(size_t)3u;

    // The raster cannot begin INSIDE the headers (Codex #30 rd2). Only the
    // upper bound was checked, so a file claiming data_off 0 passed and the
    // decoder read its own file header back as pixel rows — returning OK
    // with a picture that was never in the file. A bound is two-sided or it
    // is half a bound.
    if (data_off < BMP_FILE_HEADER + dib_size || data_off > len)
        return OS64_IMAGE_MALFORMED;
    size_t avail = len - data_off;
    if (stride != 0 && h > avail / stride)
        return OS64_IMAGE_MALFORMED;   // truncated — checked by DIVISION so
                                       // the multiplication never happens
    *out = (bmp_t){w, h, bytes_pp, stride, bottom_up, d + data_off};
    return OS64_IMAGE_OK;
}

static os64_image_status_t decode_bmp(const uint8_t *d, size_t len,
                                      os64_image_t *out)
{
    bmp_t head;
    os64_image_status_t st = bmp_header(d, len, &head);
    if (st == OS64_IMAGE_OK)
        st = alloc_pixels(head.w, head.h, out);
    if (st != OS64_IMAGE_OK)
        return st;

    uint32_t w = head.w, h = head.h, bytes_pp = head.bytes_pp;
    size_t stride = head.stride;
    bool bottom_up = head.bottom_up;
    const uint8_t *base = head.base;
    for (uint32_t y = 0; y < h; y++) {
        // Destination row: y counts down the picture. A bottom-up file's
        // first stored row is the picture's LAST row.
        uint32_t dst_y = bottom_up ? (h - 1u - y) : y;
        const uint8_t *row = base + (size_t)y * stride;
        uint32_t *px = out->pixels + (size_t)dst_y * w;

        for (uint32_t x = 0; x < w; x++) {
            const uint8_t *s = row + (size_t)x * bytes_pp;
            // BMP stores BGR(A). The alpha byte of a BI_RGB 32-bit bitmap is
            // documented as reserved and is ZERO in most files that carry
            // it — so it is NOT trusted as transparency here. Taking it
            // literally would make every 32-bit BMP decode to a fully
            // transparent image, which is the classic way this goes wrong.
            // Real BMP alpha arrives via BI_BITFIELDS with an alpha mask,
            // which is on the UNSUPPORTED list above until something needs it.
            px[x] = 0xff000000u | ((uint32_t)s[2] << 16) |
                                  ((uint32_t)s[1] << 8)  | (uint32_t)s[0];
        }
    }
    return OS64_IMAGE_OK;
}

// ── the front door ──────────────────────────────────────────────────────────

static const char *png_colour(uint8_t color_type)
{
    switch (color_type) {
        case 0: return "gray";
        case 2: return "RGB";
        case 3: return "palette";
        case 4: return "gray with alpha";
        case 6: return "RGBA";
    }
    return "no colour type PNG has";
}

static os64_image_status_t png_status(os64_png_status_t status)
{
    switch (status) {
        case OS64_PNG_OK:          return OS64_IMAGE_OK;
        case OS64_PNG_UNSUPPORTED: return OS64_IMAGE_UNSUPPORTED;
        case OS64_PNG_LIMIT:       return OS64_IMAGE_LIMIT;
        case OS64_PNG_NO_MEMORY:   return OS64_IMAGE_NO_MEMORY;
        default:                   return OS64_IMAGE_MALFORMED;
    }
}

os64_image_status_t image_decode_png(const uint8_t *data, size_t len, uint64_t pixel_cap,
                                     os64_image_t *out, os64_image_told_t *told)
{
    os64_png_image_t image;
    os64_png_status_t status;
    if (told != NULL) {
        os64_png_told_t t;
        status = os64_png_decode_told(data, len, pixel_cap, &image, &t);
        *told = (os64_image_told_t){.why = t.why, .colour = t.header ? png_colour(t.color_type) : NULL,
                                    .width = t.width, .height = t.height, .bit_depth = t.bit_depth,
                                    .interlaced = t.interlaced, .rows_shown = t.rows_shown, .rows = t.rows};
    } else {
        status = os64_png_decode(data, len, pixel_cap, &image);
    }
    if (status == OS64_PNG_OK) {
        *out = (os64_image_t){image.width, image.height, image.pixels};
        return OS64_IMAGE_OK;
    }
    return png_status(status);
}

static os64_image_status_t jpeg_status(os64_jpeg_status_t status)
{
    switch (status) {
        case OS64_JPEG_OK:          return OS64_IMAGE_OK;
        case OS64_JPEG_UNSUPPORTED: return OS64_IMAGE_UNSUPPORTED;
        case OS64_JPEG_LIMIT:       return OS64_IMAGE_LIMIT;
        case OS64_JPEG_NO_MEMORY:   return OS64_IMAGE_NO_MEMORY;
        default:                    return OS64_IMAGE_MALFORMED;
    }
}

static os64_image_status_t webp_status(os64_webp_status_t status)
{
    switch (status) {
        case OS64_WEBP_OK:          return OS64_IMAGE_OK;
        case OS64_WEBP_UNSUPPORTED: return OS64_IMAGE_UNSUPPORTED;
        case OS64_WEBP_LIMIT:       return OS64_IMAGE_LIMIT;
        case OS64_WEBP_NO_MEMORY:   return OS64_IMAGE_NO_MEMORY;
        default:                    return OS64_IMAGE_MALFORMED;
    }
}

typedef enum { KIND_NONE, KIND_PNG, KIND_JPEG, KIND_WEBP, KIND_GIF, KIND_PPM, KIND_BMP, KIND_ICO } kind_t;

// By the file's signature, regardless of any name.
static kind_t kind_of(const uint8_t *data, size_t len)
{
    static const uint8_t png_magic[] = {137,80,78,71,13,10,26,10};
    if (data == NULL || len < 2)
        return KIND_NONE;
    if (len >= sizeof(png_magic) && os64_memcmp(data, png_magic, sizeof(png_magic)) == 0)
        return KIND_PNG;
    if (data[0] == 255 && data[1] == 216)
        return KIND_JPEG;
    if (len >= 12 && os64_memcmp(data, "RIFF", 4) == 0 && os64_memcmp(data + 8, "WEBP", 4) == 0)
        return KIND_WEBP;
    if (len >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' &&
        data[3] == '8' && (data[4] == '7' || data[4] == '9') && data[5] == 'a')
        return KIND_GIF;
    if (data[0] == 'P' && data[1] == '6')
        return KIND_PPM;
    if (data[0] == 'B' && data[1] == 'M')
        return KIND_BMP;
    return image_is_ico(data, len) ? KIND_ICO : KIND_NONE;
}

// `told` not NULL is a web page's picture (os64_image_decode_told). `memory`
// is for the decoders that count what they allocate, 0 for their own limit.
static os64_image_status_t decode_any(const uint8_t *data, size_t len, uint32_t want, size_t memory,
                                      os64_image_t *out, os64_image_told_t *told)
{
    if (out == NULL)
        return OS64_IMAGE_MALFORMED;
    out->width = 0;
    out->height = 0;
    out->pixels = NULL;

    switch (kind_of(data, len)) {
        case KIND_PNG:
            return image_decode_png(data, len, 0, out, told);
        case KIND_JPEG: {
            os64_jpeg_image_t image;
            os64_image_status_t status = jpeg_status(os64_jpeg_decode(data, len, 0, memory, &image));
            if (status == OS64_IMAGE_OK)
                *out = (os64_image_t){image.width, image.height, image.pixels};
            return status;
        }
        case KIND_WEBP: {
            os64_webp_image_t image;
            os64_image_status_t status = webp_status(os64_webp_decode(data, len, 0, memory, &image));
            if (status == OS64_IMAGE_OK)
                *out = (os64_image_t){image.width, image.height, image.pixels};
            return status;
        }
        case KIND_GIF:
            return image_decode_gif(data, len, out);
        case KIND_PPM:
            return decode_ppm(data, len, out);
        case KIND_BMP:
            return decode_bmp(data, len, out);
        case KIND_ICO:
            return image_decode_ico(data, len, want, out, told);
        case KIND_NONE:
            break;
    }
    return OS64_IMAGE_UNKNOWN_FORMAT;
}

// Each arm asks the parser its decoder allocates by, so the two cannot
// differ about a size.
os64_image_status_t os64_image_decode_memory(const uint8_t *data, size_t len, size_t *bytes)
{
    *bytes = 0;
    switch (kind_of(data, len)) {
        case KIND_PNG:
            return png_status(os64_png_told_memory(data, len, 0, bytes));
        case KIND_JPEG:
            return jpeg_status(os64_jpeg_memory(data, len, 0, bytes));
        case KIND_WEBP:
            return webp_status(os64_webp_memory(data, len, 0, bytes));
        case KIND_GIF:
            return image_gif_memory(data, len, bytes);
        case KIND_PPM: {
            ppm_t head;
            os64_image_status_t status = ppm_header(data, len, &head);
            if (status == OS64_IMAGE_OK)
                *bytes = (size_t)head.w * head.h * sizeof(uint32_t);
            return status;
        }
        case KIND_BMP: {
            bmp_t head;
            os64_image_status_t status = bmp_header(data, len, &head);
            if (status == OS64_IMAGE_OK)
                *bytes = (size_t)head.w * head.h * sizeof(uint32_t);
            return status;
        }
        case KIND_ICO:
            *bytes = image_ico_memory();
            return OS64_IMAGE_OK;
        case KIND_NONE:
            break;
    }
    return OS64_IMAGE_UNKNOWN_FORMAT;
}

os64_image_status_t os64_image_decode_near(const uint8_t *data, size_t len, uint32_t want,
                                           os64_image_t *out)
{
    return decode_any(data, len, want, 0, out, NULL);
}

os64_image_status_t os64_image_decode_within(const uint8_t *data, size_t len, size_t memory,
                                             os64_image_t *out, os64_image_told_t *told)
{
    os64_image_told_t unread;
    if (told == NULL)
        told = &unread;
    *told = (os64_image_told_t){0};
    if (out != NULL)
        *out = (os64_image_t){0};
    size_t most;
    os64_image_status_t status = os64_image_decode_memory(data, len, &most);
    if (status != OS64_IMAGE_OK)
        return status;
    // `most` is not zero, which the decoders would take for their own limit.
    return most > memory ? OS64_IMAGE_LIMIT : decode_any(data, len, 0, most, out, told);
}

os64_image_status_t os64_image_decode_told(const uint8_t *data, size_t len, uint32_t want,
                                           os64_image_t *out, os64_image_told_t *told)
{
    os64_image_told_t unread;
    if (told == NULL)
        told = &unread;
    *told = (os64_image_told_t){0};
    return decode_any(data, len, want, 0, out, told);
}

os64_image_status_t os64_image_decode(const uint8_t *data, size_t len, os64_image_t *out)
{
    return os64_image_decode_near(data, len, 0, out);
}

os64_image_status_t os64_image_load(const char *path, size_t cap,
                                    os64_image_t *out)
{
    if (out == NULL)
        return OS64_IMAGE_MALFORMED;
    out->width = 0;
    out->height = 0;
    out->pixels = NULL;

    if (cap == 0)
        cap = OS64_IMAGE_CAP_DEFAULT;

    uint8_t *buf = NULL;
    size_t   len = 0;
    // Bound the file read before handing bytes to the format decoder.
    os64_slurp_status_t sst = os64_slurp(path, cap, &buf, &len);
    switch (sst) {
        case OS64_SLURP_OK:        break;
        case OS64_SLURP_NO_FILE:   return OS64_IMAGE_NO_FILE;
        case OS64_SLURP_TOO_BIG:   return OS64_IMAGE_TOO_BIG;
        case OS64_SLURP_IO_ERROR:  return OS64_IMAGE_IO_ERROR;
        case OS64_SLURP_NO_MEMORY: return OS64_IMAGE_NO_MEMORY;
    }

    os64_image_status_t st = os64_image_decode(buf, len, out);
    os64_free(buf);   // the pixels are a fresh allocation; the file bytes go
    return st;
}
