#ifndef OS64_IMAGE_PNG_DOOR_H
#define OS64_IMAGE_PNG_DOOR_H
#include "image/image.h"

// Private to libimage: one PNG's bytes, a file of its own or one inside an
// ICO, through whichever of libpng's two doors the caller's picture is for.
// `told` not NULL is a web page's picture (os64_image_decode_told), and is
// filled; NULL refuses what is not whole. pixel_cap 0 is libpng's default.
// Failure leaves out empty.
os64_image_status_t image_decode_png(const uint8_t *data, size_t len, uint64_t pixel_cap,
                                     os64_image_t *out, os64_image_told_t *told);
#endif
