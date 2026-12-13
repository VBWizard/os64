// fb_modes.c: the video modes the firmware offered the bootloader (fb_modes.h).

#include <stdbool.h>
#include <stdint.h>

#include "CONFIG.h"
#include "fb_modes.h"
#include "printd.h"
#include "strings/sprintf.h"

typedef struct {
    uint32_t width, height;
    uint16_t bpp;
} fb_mode_t;

static bool s_framebuffer;          // a framebuffer was handed over
static fb_mode_t s_in_use;
static bool s_listed;               // the response carries a mode list (revision 1 and up)
static uint64_t s_offered;          // the list's true length
static fb_mode_t s_modes[FB_MODES_KEPT];

void fb_modes_take(const struct limine_framebuffer_response *response)
{
    if (response == NULL || response->framebuffer_count == 0)
        return;
    const struct limine_framebuffer *fb = response->framebuffers[0];
    s_framebuffer = true;
    s_in_use = (fb_mode_t){(uint32_t)fb->width, (uint32_t)fb->height, fb->bpp};
    if (response->revision < 1)
        return;
    // Copied, not pointed at: the list is the bootloader's memory, read here
    // under its page tables, and once the kernel's own are in place the HHDM
    // maps only what the allocator owns.
    s_listed = true;
    s_offered = fb->mode_count;
    for (uint64_t i = 0; i < fb->mode_count && i < FB_MODES_KEPT; i++) {
        const struct limine_video_mode *m = fb->modes[i];
        s_modes[i] = (fb_mode_t){(uint32_t)m->width, (uint32_t)m->height, m->bpp};
    }
}

void fb_modes_report(void)
{
    if (!s_framebuffer) {
        printd(DEBUG_BOOT, "framebuffer: none from the bootloader\n");
        return;
    }
    if (!s_listed) {
        printd(DEBUG_BOOT, "framebuffer: %ux%ux%u, no mode list from the bootloader\n", s_in_use.width,
               s_in_use.height, (unsigned)s_in_use.bpp);
        return;
    }
    printd(DEBUG_BOOT, "framebuffer: %ux%ux%u, one of %lu modes the firmware offered\n", s_in_use.width,
           s_in_use.height, (unsigned)s_in_use.bpp, (unsigned long)s_offered);
    uint64_t kept = s_offered < FB_MODES_KEPT ? s_offered : FB_MODES_KEPT;
    for (uint64_t i = 0; i < kept; i += 6) {
        char line[160];
        uint64_t at = 0;
        line[0] = '\0';
        for (uint64_t j = i; j < kept && j < i + 6 && at < sizeof(line); j++) {
            const fb_mode_t *m = &s_modes[j];
            int n = snprintf(line + at, sizeof(line) - at, "%ux%ux%u ", m->width, m->height, (unsigned)m->bpp);
            if (n < 0)
                break;
            at += (uint64_t)n;
        }
        if (at > sizeof(line) - 1)
            at = sizeof(line) - 1;
        if (at > 0 && line[at - 1] == ' ')
            line[at - 1] = '\0';
        printd(DEBUG_GUI, "framebuffer modes %lu-%lu: %s\n", (unsigned long)(i + 1),
               (unsigned long)(i + 6 < kept ? i + 6 : kept), line);
    }
    if (s_offered > FB_MODES_KEPT)
        printd(DEBUG_GUI, "framebuffer modes: %lu more not kept\n", (unsigned long)(s_offered - FB_MODES_KEPT));
}
