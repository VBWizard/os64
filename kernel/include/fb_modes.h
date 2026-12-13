#ifndef FB_MODES_H
#define FB_MODES_H

// fb_modes.h: the video modes the firmware offered the bootloader, kept from
// boot so the log can say which were on the list when the display came up
// at a mode nobody asked for.

#include "limine.h"

#define FB_MODES_KEPT 64    // modes copied; a longer list's count is kept whole

// At the entry point, while the bootloader's response is still mapped: copy
// the first framebuffer's mode and its list of modes. NULL or no
// framebuffer records that there is none.
void fb_modes_take(const struct limine_framebuffer_response *response);

// Once logging's queues exist: the mode in use and how many were offered
// under DEBUG_BOOT, and the list itself under DEBUG_GUI.
void fb_modes_report(void);

#endif
