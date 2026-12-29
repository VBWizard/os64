#ifndef OS64_IMAGE_H
#define OS64_IMAGE_H
// libimage: file bytes to owned top-first 0xAARRGGBB pixels. Format detection
// uses signatures. BMP/PPM/GIF/ICO live here; libpng/libjpeg/libwebp own their codecs. JPEG
// applies EXIF orientation. GIF returns its first raster on a transparent
// logical-screen-sized canvas. WebP supports stills with straight alpha;
// animated WebP is unsupported. An ICO (or CUR) holds one picture at several
// sizes and gives its largest, or the one nearest a size asked for. Drawing
// and surfaces belong to libdraw.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    OS64_IMAGE_OK = 0,
    OS64_IMAGE_NO_FILE,          // could not open it
    OS64_IMAGE_TOO_BIG,          // file exceeds the cap — nothing decoded
    OS64_IMAGE_IO_ERROR,         // a read failed partway through
    OS64_IMAGE_NO_MEMORY,        // could not allocate
    OS64_IMAGE_UNKNOWN_FORMAT,   // magic bytes match nothing we decode
    OS64_IMAGE_MALFORMED,        // right format, wrong contents (truncated,
                                 // impossible dimensions, bad header)
    OS64_IMAGE_UNSUPPORTED,      // right format, a variant we do not decode
                                 // (compressed BMP, 16-bit PPM samples)
    OS64_IMAGE_LIMIT,            // decoder dimensions, pixel or working-memory cap
    OS64_IMAGE_END               // sequence exhausted; not a decode failure
} os64_image_status_t;

typedef struct os64_image {
    uint32_t  width;
    uint32_t  height;
    uint32_t *pixels;   // 0xAARRGGBB, width*height, tightly packed.
                        // os64_malloc'd — release with os64_image_free.
} os64_image_t;

// Media types suitable for HTTP negotiation. A format with animation joins
// this list when its animated profile is supported too, so WebP stills decode
// by signature without inviting animated variants. test_image_host.c checks
// that advertised signatures enter a decoder.
#define OS64_IMAGE_ACCEPT                                                        \
    "image/png, image/jpeg, image/pjpeg, image/gif, image/bmp, image/x-ms-bmp, " \
    "image/x-icon, image/vnd.microsoft.icon, image/x-portable-pixmap"

// Default bound on encoded file bytes for os64_image_load.
#define OS64_IMAGE_CAP_DEFAULT (20u * 1024u * 1024u)

// The longest side of a picture whose format is decoded here. libpng, libjpeg
// and libwebp have bounds of their own, and a page's PNG may be longer
// (png.h, OS64_PNG_TOLD_DIM_MAX): the pixel caps bound its raster.
#define OS64_IMAGE_DIM_MAX 16384u

// Load and decode a file. `cap` 0 means OS64_IMAGE_CAP_DEFAULT.
// On OS64_IMAGE_OK, *out owns pixels the caller frees with os64_image_free.
// On anything else *out is zeroed and owns nothing.
os64_image_status_t os64_image_load(const char *path, size_t cap,
                                    os64_image_t *out);

// Decode bytes already in memory. Same contract, no file involved — this is
// the half that is testable without a filesystem, and the half a future
// network or clipboard source would call.
os64_image_status_t os64_image_decode(const uint8_t *data, size_t len,
                                      os64_image_t *out);

// The same for a picture whose longer side will be shown about `want` pixels
// long, 0 for no size in particular. A file holding several sizes gives the
// smallest that is at least that, or its largest, by the sizes its directory
// says; every other file gives the one picture it has. The result is not
// scaled, and its size is the picture's own.
os64_image_status_t os64_image_decode_near(const uint8_t *data, size_t len, uint32_t want,
                                           os64_image_t *out);

// What a decoder says of a page's picture, for the page's record. A format
// whose decoder has nothing to say leaves it all zero.
typedef struct {
    // A word or two: why there is no picture, or, with one, what ended its
    // pixels before the last row. NULL for a whole picture. Static text.
    const char *why;
    // The picture's own header, when it was read: `colour` is NULL when not.
    const char *colour;         // "RGB", "palette"
    uint32_t width, height;
    uint8_t bit_depth;
    bool interlaced;
    uint32_t rows_shown, rows;  // an interlaced picture's through every pass
} os64_image_told_t;

// os64_image_decode_near for a web page's picture, which is shown for what
// came of it where the other browsers show it (png.h, os64_png_decode_told):
// OK is then a picture some of whose rows may be clear, and told->why says
// so. A program's own pictures, and a file a person gives a program that is
// not a browser, go through the doors above, which refuse a picture that is
// not whole. told may be NULL.
os64_image_status_t os64_image_decode_told(const uint8_t *data, size_t len, uint32_t want,
                                           os64_image_t *out, os64_image_told_t *told);

// For a caller that accounts for a decode's memory before it is done.
// *bytes is what os64_image_decode_within is to be given for this file: all a
// decode of it may hold at once besides `data` itself, the picture among it.
// It is read from the file's headers and no picture is made. OK says nothing
// of the rest of the file; any other status is why the file has no picture,
// and *bytes is then zero.
os64_image_status_t os64_image_decode_memory(const uint8_t *data, size_t len, size_t *bytes);

// os64_image_decode_told, holding at most `memory` bytes at once besides
// `data`. A file whose os64_image_decode_memory is more is OS64_IMAGE_LIMIT
// before anything of its size is allocated. Where the header alone does not
// settle what a decode takes (JPEG and WebP) the decoder counts its own
// allocations and gives the same answer when the next would go over.
os64_image_status_t os64_image_decode_within(const uint8_t *data, size_t len, size_t memory,
                                             os64_image_t *out, os64_image_told_t *told);

// Release an image's pixels and zero it. NULL is a no-op; calling it twice
// is safe (the zeroing is what makes that true).
void os64_image_free(os64_image_t *img);

// The status as a phrase, for messages. Never NULL.
const char *os64_image_status_name(os64_image_status_t status);

#endif // OS64_IMAGE_H
