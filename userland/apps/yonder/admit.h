#ifndef YONDER_ADMIT_H
#define YONDER_ADMIT_H

// What a link or a form asks of the window, and the words the question bar
// puts to the person (WINDOW_OPEN.md § 4 and § 9). Pure: no state, no
// allocation; tools/test_yonder_admit_host.sh drives it on the host.

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    ADMIT_IN_PLACE,        // no target, "" or _self: the document's own window or frame
    ADMIT_PARENT,          // _parent: the window or frame holding the document's, itself at the top
    ADMIT_TOP,             // _top: the window the document is in, whatever frames it is under
    ADMIT_BLANK,           // _blank: a new window
    ADMIT_NAMED,           // any other name: the frame or the window of that name, else a new window
} admit_door_t;

typedef struct {
    admit_door_t door;
    bool linked;           // a new window's opener is this page: _blank's with rel=opener, a name's
                           // without rel=noopener or noreferrer; false at any other door
    bool noreferrer;       // rel=noreferrer: what goes to a window, a form too large to go to one, or a
                           // link followed here, sends no Referer
    const char *name;      // NAMED alone: the target itself, borrowed from the caller; else NULL
} admit_t;

// The door a follow or a submit takes. `target` is what the element is
// aimed at (libpage's os64_page_target), NULL for nothing, and `rel` the
// element's rel attribute, NULL when absent.
admit_t admit_door(const char *target, const char *rel);

// The longest host the question shows whole; a longer one loses its left.
#define ADMIT_HOST_SHOWN 48

// The question for a window `origin` asks for at `address`: "<origin>
// wants to open a window at <host>. Open it?", or with no host to name
// (no address, about:blank, file:, data:) "<origin> wants to open a
// window. Open it?". An opaque origin ("null") reads "A page". Every byte
// outside printable ASCII is written as '?', so the words are Latin-1.
// Cut to `cap` - 1 bytes and terminated; `cap` must be at least 1.
void admit_words(char *out, size_t cap, const char *origin, const char *address);

#endif
