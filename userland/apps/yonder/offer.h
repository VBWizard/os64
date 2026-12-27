#ifndef YONDER_OFFER_H
#define YONDER_OFFER_H

// offer.h: the line a frame shows for a file nobody pressed for (IFRAME.md
// § A file nobody pressed for): one widget laid over the frame's box, as a
// form control's is over its own, saying the file's name, its kind, its
// size and, for a file of another site than the page's, that site's host,
// with a Save button. It is yonder's own and no element's: the page and the
// frame hear nothing of it. What Save does is the window's (yonder.c).
//
// The name, the type and the host are a server's words. They are drawn
// inside the widget's bounds, cut to fit, and never decide its shape.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "os64/ui.h"

#define YONDER_OFFER_NAME_MAX 160
#define YONDER_OFFER_ABOUT_MAX 160
#define YONDER_OFFER_HOST_MAX 264

// What the line says: `name` as the Save question would offer it; `about`,
// the kind and the size, or why it cannot be saved; `host`, "" for a file
// of the page's own site; `saves`, whether it has a Save button.
typedef struct {
    char name[YONDER_OFFER_NAME_MAX];
    char about[YONDER_OFFER_ABOUT_MAX];
    char host[YONDER_OFFER_HOST_MAX];
    bool saves;
} yonder_offer_says_t;

// How much of it a box has room for: every line, one line, Save alone, or
// nothing. A file of another site has no Save-alone form, and none without
// room to read its host: a button that does not say whose file it saves
// would pass for the page's own.
typedef enum { YONDER_OFFER_NONE, YONDER_OFFER_BUTTON, YONDER_OFFER_LINE, YONDER_OFFER_PANEL } yonder_offer_form_t;

// Where each part goes; a part with no room has width 0. In LINE `name`
// holds the name and what `about` says with it.
typedef struct {
    yonder_offer_form_t form;
    os64_gui_rect_t name, about, host, save;
} yonder_offer_parts_t;

typedef struct yonder_offer yonder_offer_t;
struct yonder_offer {
    os64_ui_widget_t w;             // first: the widget libui knows
    yonder_offer_says_t says;
    void (*save)(yonder_offer_t *o, void *user);
    // A wheel is the page's, as over the players.
    bool (*pass)(const os64_gui_event_t *ev, void *user);
    void *user;
    // The button pressed on Save, until its release, and whether the pointer
    // is over it still.
    bool held, over;
    // The texts as they were last cut to fit, for a box of `fit_w` by
    // `fit_h` in rows of `fit_row` (0: not cut), with their retained runs.
    int32_t fit_w, fit_h, fit_row, save_w, host_w;
    char name_fit[YONDER_OFFER_NAME_MAX + YONDER_OFFER_ABOUT_MAX + 8];
    char about_fit[YONDER_OFFER_ABOUT_MAX + 8];
    char host_fit[YONDER_OFFER_HOST_MAX + 16];
    void *name_run, *about_run, *host_run, *save_run;
};

extern const os64_ui_class_t yonder_offer_class;

void yonder_offer(yonder_offer_t *o, void (*save)(yonder_offer_t *o, void *user),
                  bool (*pass)(const os64_gui_event_t *ev, void *user), void *user);
// Says `says` from now on, repainted; a press under way ends.
void yonder_offer_say(os64_ui_t *ui, yonder_offer_t *o, const yonder_offer_says_t *says);
void yonder_offer_release(yonder_offer_t *o);
// The parts of its box as it stands, its texts cut to them.
void yonder_offer_fit(yonder_offer_t *o, yonder_offer_parts_t *parts);
// The form a box of `w` by `h` gives it in the window's face.
yonder_offer_form_t yonder_offer_form(os64_ui_t *ui, const yonder_offer_says_t *says, int32_t w, int32_t h);

// The arithmetic, pure. The parts of a box in rows of `row` with a Save
// button `save_w` wide (0: no button) and a host that takes `host_w` to
// read (0: it names none): no form gives the host less.
void yonder_offer_parts(os64_gui_rect_t bounds, int32_t row, int32_t save_w, int32_t host_w, yonder_offer_parts_t *out);
// A media type's kind in a person's words: "PDF document", or "File
// (application/x)" for a type it has no words for, "File" for none.
void yonder_offer_kind(const char *type, char *out, size_t cap);
// `text` cut to `room` by `wide` (a text's width; a negative answer is no
// answer, and leaves nothing): whole when it fits, else with "..." in place
// of what was cut, the last `keep` bytes and as much of the start as fits
// kept (the start alone where those bytes leave no room), or, for `keep` YONDER_OFFER_CUT_START, as much of the end as fits;
// "" when not even that fits.
#define YONDER_OFFER_CUT_START ((size_t)-1)
void yonder_offer_cut(const char *text, size_t keep, int32_t room, int32_t (*wide)(void *ctx, const char *s, size_t len),
                      void *ctx, char *out, size_t cap);

#endif
