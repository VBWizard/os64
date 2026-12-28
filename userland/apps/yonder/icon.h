#ifndef YONDER_ICON_H
#define YONDER_ICON_H

// icon.h: which of a page's icons to ask for, and which to show
// (PAGE_ICON.md). Pure, so the host drives it against the rows captured
// from Chrome 159 (tools/test_icon_host.sh); yonder.c reads the page's
// links, asks and shows.
//
// Chrome wants a picture for 16 pixels and one for 32, and gives each link a
// MARK, the mean of how well its best size serves the two. Links are tried
// from the highest mark down, the last in the document first among equals.
// What arrives is marked again by its real sizes, the best is kept, and the
// walk ends when no link left has a mark above it: so a page that says its
// sizes is asked for one picture, and one that says none may be asked for
// several.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define YONDER_ICON_MARK_FULL 1000000u  // a size that is both 16 and 32, and a link that says none

typedef struct { uint32_t w, h; } yonder_icon_size_t;

// Whether a `rel` holds the word `icon`, in any case (`shortcut icon` does;
// `apple-touch-icon` and `mask-icon` are other words). NULL holds none.
bool yonder_icon_rel(const char *rel);
// A `sizes` attribute's mark. One that names no size (absent, empty, `any`,
// or nothing of the form 32x32) has the full mark: only its picture tells.
uint32_t yonder_icon_sizes_mark(const char *sizes);
// The mark of a picture that came, by the sizes it holds (an ICO holds
// several). 0 for none.
uint32_t yonder_icon_mark(const yonder_icon_size_t *sizes, size_t n);
// The mark of an SVG that came, which has no size of its own.
uint32_t yonder_icon_svg_mark(void);

typedef struct {
    const char *url;    // the caller's, resolved
    uint32_t mark;
    bool tried;
} yonder_icon_link_t;

typedef struct {
    yonder_icon_link_t *links;  // the caller's, in document order
    size_t n;
    uint32_t best;              // the mark of the picture shown, 0 for none
} yonder_icon_walk_t;

// A walk over `links`. `shown` is the address of the picture on the glass
// and `mark` its mark, when the page's links have changed under it: if a
// link still names it the others must beat it, and if none does the walk
// starts from nothing (the picture itself stays until another comes).
void yonder_icon_walk_begin(yonder_icon_walk_t *w, yonder_icon_link_t *links, size_t n,
                            const char *shown, uint32_t mark);
// The next link to ask for, or NULL when the walk is over. An address two
// links name is given once.
const yonder_icon_link_t *yonder_icon_walk_next(yonder_icon_walk_t *w);
// The picture of the link given last came with `mark`: true when it is the
// one to show now. A tie keeps the one shown. One that failed is not told.
bool yonder_icon_walk_came(yonder_icon_walk_t *w, uint32_t mark);

#endif
