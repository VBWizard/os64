#ifndef GUI_SWITCHER_H
#define GUI_SWITCHER_H
#include "os64/switcher.h"
#include "gui/gui_types.h"

/* GUI lock held. A hold borrows its assets until dismissal. Installation
 * returns unreferenced storage for reclamation outside the lock. */
void *switcher_install_locked(os64_switcher_icons_t *, const os64_decor_view_t *);
void switcher_options_locked(uint32_t flags);
void switcher_open_locked(const uint32_t *ids, size_t count, int32_t width, int32_t height);
void switcher_damage_locked(size_t step);
void switcher_close_locked(void);
void switcher_paint_locked(surface_t *back, rect_t damage);
/* Compositor thread after draining input. May drop and regain the GUI lock
 * for scratch allocation and reclamation. */
uint64_t switcher_prepare_locked(uint64_t irqflags);
#endif
