#ifndef OS64_UI_MODAL_H
#define OS64_UI_MODAL_H
#include "os64/ui_dispatcher.h"

// A modal window registers its link as its event target. Its dispatcher
// entry owns the lifetime of the gate, including a refused destruction.
typedef struct {
    int64_t parent, child;
    bool needs_drain;
    void (*event)(void *, const os64_gui_event_t *);
    void *user;
} ui_modal_link;

os64_ui_status_code_t ui_modal_check(os64_ui_dispatcher_t *, int64_t parent);
os64_ui_status_code_t ui_modal_add(os64_ui_dispatcher_t *, int64_t window,
    os64_ui_t *, ui_modal_link *);
#endif
