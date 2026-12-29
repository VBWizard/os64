#ifndef OS64_LIBPNG_PNG_H
#define OS64_LIBPNG_PNG_H

// PNG decoding and bounded RGBA8 encoding. This library owns the PNG and zlib
// layers; raw DEFLATE remains libgzip's job, and drawing remains libdraw's.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    OS64_PNG_OK = 0,
    OS64_PNG_NOT_PNG,
    OS64_PNG_MALFORMED,
    OS64_PNG_UNSUPPORTED,
    OS64_PNG_CHECKSUM,
    OS64_PNG_NO_MEMORY,
    OS64_PNG_LIMIT,
    OS64_PNG_BAD_ARGUMENT
} os64_png_status_t;

typedef struct os64_png_image {
    uint32_t width;
    uint32_t height;
    uint32_t *pixels;  // 0xAARRGGBB, top row first, tightly packed.
                       // os64_malloc'd; release with os64_png_free().
} os64_png_image_t;

// The default bound is on decoded pixels, not compressed bytes. PNG can make
// a tiny file claim a huge raster, so a file-size cap is not a memory cap.
#define OS64_PNG_PIXEL_CAP_DEFAULT (16u * 1024u * 1024u)
#define OS64_PNG_DIM_MAX 16384u

// Decode one complete PNG held in memory, refusing one that is not whole or
// not as the format says. pixel_cap 0 selects the default.
// On success, out owns its pixel plane. On every failure, out is zeroed and
// owns nothing. Both sequential and Adam7 rasters use bounded scanline storage.
os64_png_status_t os64_png_decode(const uint8_t *data, size_t length,
                                  uint64_t pixel_cap,
                                  os64_png_image_t *out);

// What a told decode says beside its picture, for a page's record.
typedef struct {
    // A word or two for why there is no picture, or, with one, for what
    // ended its pixels early; NULL for a whole picture. The text is static.
    const char *why;
    bool header;               // IHDR was read, and says these five.
    uint32_t width, height;
    uint8_t bit_depth, color_type;
    bool interlaced;
    // The rows that are the file's own, of every row it has; an interlaced
    // picture's are counted through all its passes.
    uint32_t rows_shown, rows;
} os64_png_told_t;

// The longest side of a told picture, which is the one Chrome shows. The
// pixel cap bounds the picture; this bounds the two rows held beside it, and
// leaves layout and paint room in 32-bit units.
#define OS64_PNG_TOLD_DIM_MAX 1000000u

// Decode a web page's picture by the other browsers' rule: up to the first
// IDAT the file must hold, and from there on a fault ends the pixels and not
// the picture. OK is then a picture of IHDR's size whose rows after the fault
// are clear, and told->why says what the fault was. Bytes after those of the
// last row are not looked at. told may be NULL.
//
// This is for a page's pictures and nothing else: a page is told that such a
// picture loaded, and a person sees the part that came. A program's own icon,
// or a file a person gives another program, is better refused than shown in
// part unremarked, which is os64_png_decode's answer.
os64_png_status_t os64_png_decode_told(const uint8_t *data, size_t length,
                                       uint64_t pixel_cap,
                                       os64_png_image_t *out,
                                       os64_png_told_t *told);

// The most bytes a told decode of this file has allocated at once, its
// picture among them, from the header alone and with nothing allocated here.
// A header the decode refuses is refused with the same status, and then
// *bytes is zero. The rest of the file is not looked at.
os64_png_status_t os64_png_told_memory(const uint8_t *data, size_t length,
                                       uint64_t pixel_cap, size_t *bytes);
// The most that is for any file under this pixel cap, not zero.
size_t os64_png_told_memory_most(uint64_t pixel_cap);

/* Exact output size for the stored-DEFLATE RGBA8 writer. Nonzero dimensions
 * obey the decoder's default pixel/dimension caps. Output is sRGB, 96 dpi.
 * Caller storage is borrowed and disjoint. No allocations or partial writes
 * on refusal; written is zero on failure and must not alias either buffer. */
os64_png_status_t os64_png_encode_size(uint32_t width,uint32_t height,size_t *size);
os64_png_status_t os64_png_encode(const uint32_t *pixels,uint32_t width,uint32_t height,
    size_t stride,size_t capacity,bool premultiplied,uint8_t *out,size_t out_capacity,size_t *written);

void os64_png_free(os64_png_image_t *image);
const char *os64_png_status_name(os64_png_status_t status);

#endif // OS64_LIBPNG_PNG_H
