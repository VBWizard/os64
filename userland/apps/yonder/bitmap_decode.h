#pragma once
// The decoders behind createImageBitmap(blob): a window's, whose threads its
// first Blob starts, and a web worker's, which needs none of the calls
// below (bitmap_decode.c).
#include <stdint.h>
#include "dom/canvas.h"

extern const os64_dom_bitmap_decode_t yonder_bitmap_decode_ops;
extern const os64_dom_bitmap_decode_t yonder_bitmap_decode_here_ops;
// The window whose doorbell `bit` says a decode has ended.
void yonder_bitmap_decode_init(int64_t window, uint32_t bit);
void yonder_bitmap_decode_shutdown(void);
