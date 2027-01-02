// ICO and CUR: one picture at several sizes in one file. A directory of
// 16-byte entries, then for each entry either a whole PNG or a BMP without
// its file header, whose height counts two rasters: the colours, then a
// one-bit mask whose set bits are the pixels that are not drawn.
//
// THE FILE IS NOT TRUSTED. Nothing is read before its place is checked
// against the file's length. The caps:
//
//   ICO_ENTRIES   256   A directory holds a size or a depth once each, a
//                       dozen at most in practice; choosing walks it once per
//                       picture tried.
//   ICO_TRIES     8     How many pictures are tried when the ones preferred
//                       do not decode. A refused picture can cost as much as
//                       one that decodes (a PNG wrong in its last byte, by a
//                       program's door), so a file made for it costs eight
//                       decodes, one after the other, with one picture's
//                       memory held at a time.
//   ICO_SIDE      1024  A side of a BMP picture. An entry can say at most
//                       256; what is inside may be larger. A one-bit raster
//                       grows 32 times when decoded, so the file's length
//                       alone is no bound on the pixels.
//   ICO_PIXELS    1024 x 1024, a PNG picture's cap, on the pixels alone: a
//                       long thin one may have a side over ICO_SIDE.
//
// So one picture's pixels are at most 4 MiB. A BMP picture's are its one
// allocation, made once its rows are known to be in the file; libpng makes a
// PNG's from what its header says, before it has read the rows.
#include "os64/os64.h"
#include "os64/mem.h"
#include "png/png.h"
#include "png_door.h"
#include "ico.h"

#define ICO_HEADER  6u
#define ICO_ENTRY   16u
#define ICO_ENTRIES 256u
#define ICO_TRIES   8
#define ICO_SIDE    1024u
#define ICO_PIXELS  (1024u * 1024u)

typedef struct {
    uint32_t w, h, bits;    // as the directory says; sides of at most 256
    size_t at, size;        // the picture's bytes, not yet checked
} Entry;

static uint32_t le16(const uint8_t *d) { return (uint32_t)d[0] | (uint32_t)d[1] << 8; }
static uint32_t le32(const uint8_t *d) { return le16(d) | le16(d + 2) << 16; }

bool image_is_ico(const uint8_t *d, size_t len)
{
    return len >= 4 && d[0] == 0 && d[1] == 0 && (d[2] == 1 || d[2] == 2) && d[3] == 0;
}

// Entry `i` of a directory known to be whole in the file.
static Entry entry_at(const uint8_t *d, uint32_t i)
{
    const uint8_t *e = d + ICO_HEADER + (size_t)i * ICO_ENTRY;
    Entry out = {.w = e[0] != 0 ? e[0] : 256, .h = e[1] != 0 ? e[1] : 256, .bits = le16(e + 6),
                 .at = le32(e + 12), .size = le32(e + 8)};
    // A cursor's entry has its hot spot there and says no depth. In an icon's
    // many writers leave it 0 and say the colours, 0 for 256 of them.
    if (d[2] == 2) {
        out.bits = 0;
    } else if (out.bits == 0) {
        uint32_t colours = e[2] != 0 ? e[2] : 256;
        while ((1u << out.bits) < colours)
            out.bits++;
    }
    return out;
}

// ── Which picture ───────────────────────────────────────────────────────
//
// For no size in particular: the largest area, then the most bits a pixel,
// then the first in the file, all as the directory says. That is the one
// Chrome 159 shows for an `img`, a cursor's depth being the same for all.
//
// For a size: that size, else the smallest that is larger, since reducing
// keeps the shape, else the largest there is; among equals as above. A
// picture's size here is its longer side, as the directory says it.
static bool better(const Entry *a, const Entry *b, uint32_t want)
{
    if (want != 0) {
        uint32_t as = a->w > a->h ? a->w : a->h, bs = b->w > b->h ? b->w : b->h;
        if (as != bs) {
            if ((as >= want) != (bs >= want))
                return as >= want;
            return as >= want ? as < bs : as > bs;
        }
    }
    uint32_t area = a->w * a->h, other = b->w * b->h;
    return area != other ? area > other : a->bits > b->bits;
}

// ── A picture without its file header ───────────────────────────────────

static bool mask_bit(const uint8_t *row, uint32_t x) { return (row[x >> 3] >> (7u - (x & 7u)) & 1u) != 0; }

// The BMP picture at `d`, `len` bytes from its header to the end of the
// FILE: a mask is read where it stands even when the entry's size leaves it
// out, as some writers' do.
static os64_image_status_t decode_dib(const uint8_t *d, size_t len, os64_image_t *out)
{
    if (len < 12)
        return OS64_IMAGE_MALFORMED;
    uint32_t head = le32(d), bpp;
    int64_t w, h;
    bool core = head == 12;         // OS/2's: 16-bit sizes and three-byte colours
    if (!core && head < 40)
        return OS64_IMAGE_UNSUPPORTED;
    if (head > len)
        return OS64_IMAGE_MALFORMED;
    if (core) {
        w = le16(d + 4);
        h = le16(d + 6);
        bpp = le16(d + 10);
    } else {
        w = (int32_t)le32(d + 4);
        h = (int32_t)le32(d + 8);
        bpp = le16(d + 14);
        if (le32(d + 16) != 0)
            return OS64_IMAGE_UNSUPPORTED;      // run lengths, or masks for the colours
    }
    bool top_down = h < 0;
    h = (top_down ? -h : h) / 2;                // the colours' half of the two rasters
    if (w <= 0 || h == 0)
        return OS64_IMAGE_MALFORMED;
    if (w > ICO_SIDE || h > ICO_SIDE)
        return OS64_IMAGE_LIMIT;
    if (bpp != 1 && bpp != 2 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
        return OS64_IMAGE_MALFORMED;

    uint32_t wide = (uint32_t)w, high = (uint32_t)h, colours = 0, colour_bytes = core ? 3 : 4;
    size_t left = len - head;
    const uint8_t *palette = d + head;
    if (bpp <= 8) {
        colours = core ? 0 : le32(d + 32);
        if (colours == 0 || colours > 1u << bpp)
            colours = 1u << bpp;
        if (left < (size_t)colours * colour_bytes)
            return OS64_IMAGE_MALFORMED;
        left -= (size_t)colours * colour_bytes;
    }
    const uint8_t *raster = palette + (size_t)colours * colour_bytes;
    size_t stride = ((size_t)wide * bpp + 31) / 32 * 4, mask_stride = ((size_t)wide + 31) / 32 * 4;
    if (left < stride * high)
        return OS64_IMAGE_MALFORMED;
    left -= stride * high;
    // Rows a short mask does not reach are drawn whole, as Chrome draws them.
    const uint8_t *mask = raster + stride * high;
    size_t mask_rows = left / mask_stride;

    uint32_t *pixels = os64_malloc((size_t)wide * high * sizeof(uint32_t));
    if (pixels == NULL)
        return OS64_IMAGE_NO_MEMORY;
    for (uint32_t y = 0; y < high; y++) {
        const uint8_t *row = raster + (size_t)y * stride;
        // The mask's rows go from the bottom up even where the colours' do not.
        uint32_t under = top_down ? high - 1 - y : y;
        const uint8_t *hidden = under < mask_rows ? mask + (size_t)under * mask_stride : NULL;
        uint32_t *to = pixels + (size_t)(high - 1 - under) * wide;
        for (uint32_t x = 0; x < wide; x++) {
            // A 32-bit picture's own alpha says what is drawn, even where
            // every one of them is 0, and its mask says nothing.
            if (bpp == 32) {
                to[x] = le32(row + (size_t)x * 4);
                continue;
            }
            if (hidden != NULL && mask_bit(hidden, x)) {
                to[x] = 0;
                continue;
            }
            uint32_t rgb = 0;
            if (bpp == 24) {
                const uint8_t *p = row + (size_t)x * 3;
                rgb = le16(p) | (uint32_t)p[2] << 16;
            } else if (bpp == 16) {
                uint32_t v = le16(row + (size_t)x * 2), r = v >> 10 & 31, g = v >> 5 & 31, b = v & 31;
                rgb = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
            } else {
                size_t bit = (size_t)x * bpp;
                uint32_t index = row[bit >> 3] >> (8u - bpp - (bit & 7u)) & ((1u << bpp) - 1u);
                if (index < colours) {          // past the palette is black
                    const uint8_t *p = palette + (size_t)index * colour_bytes;
                    rgb = le16(p) | (uint32_t)p[2] << 16;
                }
            }
            to[x] = 0xff000000u | rgb;
        }
    }
    *out = (os64_image_t){wide, high, pixels};
    return OS64_IMAGE_OK;
}

static os64_image_status_t decode_entry(const uint8_t *d, size_t len, const Entry *e, os64_image_t *out,
                                        os64_image_told_t *told)
{
    if (told != NULL)
        *told = (os64_image_told_t){0};
    if (e->at > len || e->size > len - e->at)
        return OS64_IMAGE_MALFORMED;
    const uint8_t *p = d + e->at;
    size_t left = len - e->at;
    if (left < 8 || le32(p) != 0x474e5089u || le32(p + 4) != 0x0a1a0a0du)
        return decode_dib(p, left, out);
    return image_decode_png(p, left, ICO_PIXELS, out, told);
}

// Which picture is the answer, and so its size, is known when one decodes.
// Each is one picture's memory in its turn, and a BMP's, its pixels alone,
// is less than a PNG's may be.
size_t image_ico_memory(void)
{
    return os64_png_told_memory_most(ICO_PIXELS);
}

// The pictures are tried from the best on, and the first refusal is the
// answer when none decodes. With `told` a PNG whose pixels break off is one
// that decodes, so nothing after it is tried. The picture's own size is the
// image's: a directory that says another is wrong about it.
os64_image_status_t image_decode_ico(const uint8_t *d, size_t len, uint32_t want, os64_image_t *out,
                                     os64_image_told_t *told)
{
    if (len < ICO_HEADER)
        return OS64_IMAGE_MALFORMED;
    uint32_t count = le16(d + 4);
    if (count == 0 || (len - ICO_HEADER) / ICO_ENTRY < count)
        return OS64_IMAGE_MALFORMED;
    if (count > ICO_ENTRIES)
        return OS64_IMAGE_LIMIT;
    uint64_t tried[ICO_ENTRIES / 64] = {0};
    os64_image_status_t first = OS64_IMAGE_OK;
    os64_image_told_t first_told = {0};
    for (int n = 0; n < ICO_TRIES; n++) {
        Entry best = {0};
        uint32_t chosen = count;
        for (uint32_t i = 0; i < count; i++) {
            if ((tried[i / 64] >> (i % 64) & 1u) != 0)
                continue;
            Entry e = entry_at(d, i);
            if (chosen == count || better(&e, &best, want)) {
                best = e;
                chosen = i;
            }
        }
        if (chosen == count)
            break;
        tried[chosen / 64] |= (uint64_t)1 << (chosen % 64);
        os64_image_status_t status = decode_entry(d, len, &best, out, told);
        if (status == OS64_IMAGE_OK || status == OS64_IMAGE_NO_MEMORY)
            return status;
        if (first == OS64_IMAGE_OK) {
            first = status;
            if (told != NULL)
                first_told = *told;
        }
    }
    if (told != NULL)
        *told = first_told;
    return first;
}
