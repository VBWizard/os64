#ifndef YONDER_ICON_JOB_H
#define YONDER_ICON_JOB_H

// icon_job.h: one step of a page's icon on the work pool (PAGE_ICON.md): the
// address asked for as a picture is, decoded, marked by its real sizes, and
// drawn at the two sizes yonder shows an icon at. The window is handed those
// small pictures and nothing that has to be decoded, scaled or drawn as SVG.
// And an icon as a Favorite keeps it, written and read back.

#include <stdbool.h>
#include <stdint.h>

#include "picture.h"

#define YONDER_ICON_SMALL 16u
#define YONDER_ICON_LARGE 24u

// An icon's pictures: straight 0xAARRGGBB, each a square with the icon in
// its middle, transparent where the icon does not reach.
typedef struct {
    uint32_t small[YONDER_ICON_SMALL * YONDER_ICON_SMALL];
    uint32_t large[YONDER_ICON_LARGE * YONDER_ICON_LARGE];
} yonder_icon_pixels_t;

typedef struct {
    // The request and the decode, as any picture's (picture.h), its kind
    // YONDER_JOB_ICON and its hooks' destination WAY_DEST_ICON.
    yonder_picture_job_t picture;
    uint64_t walk;                  // the walk of the page's links that asked
} yonder_icon_job_t;

typedef struct {
    bool ok;                        // `pixels` and `mark` hold the icon
    // A server said there is no such icon (404): the one failure worth
    // remembering, since the others may be over by the next page.
    bool gone;
    uint32_t mark;                  // yonder_icon_mark of the sizes that came
    // For the page's record: the picture's own size, of an ICO's several
    // the one nearest 32, of an SVG its natural one.
    uint32_t width, height;
    yonder_icon_pixels_t pixels;
    bool fetched;                   // a server or the cache answered, as `served` says
    way_served_t served;
    size_t body_bytes;
    char why[64];                   // why there is no icon, in picture.h's words
} yonder_icon_t;

int64_t yonder_icon_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out);
// An icon as a Favorite keeps it: its small picture as a data: address of a
// PNG, os64_malloc'd, what other browsers write in a bookmark file's ICON.
// NULL without memory.
char *yonder_icon_text(const yonder_icon_pixels_t *icon);
// Reads one back, or another browser's. The file is a person's to edit or
// import and this runs on the window's thread, so it takes a PNG no wider
// or higher than 128 in 64 KB of text and says false to the rest.
bool yonder_icon_read(const char *text, yonder_icon_pixels_t *icon);
// Frees the job and the product (either may be NULL).
void yonder_icon_release(void *job, void *product);

#endif
