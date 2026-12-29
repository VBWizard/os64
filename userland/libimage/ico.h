#ifndef OS64_IMAGE_ICO_H
#define OS64_IMAGE_ICO_H
#include <stdbool.h>
#include "image/image.h"

// Private libimage entry points; the dispatcher has cleared out. Failure
// leaves out empty.

// Whether the bytes begin as an ICO or a CUR file does.
bool image_is_ico(const uint8_t *data, size_t len);
// The file's best picture, or with `want` not 0 the one best shown with
// `want` pixels on its longer side (ico.c § Which picture). `told` is
// image_decode_png's, for the picture the answer is about.
os64_image_status_t image_decode_ico(const uint8_t *data, size_t len, uint32_t want, os64_image_t *out,
                                     os64_image_told_t *told);
// The most that decode holds with `told`, whatever the file.
size_t image_ico_memory(void);
#endif
