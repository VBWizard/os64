#ifndef YONDER_FAVORITE_DIALOG_H
#define YONDER_FAVORITE_DIALOG_H
#include "favorites.h"
#include "os64/ui_dispatcher.h"

/* The snapshot outlives the dialog, including Cancel and a refused close.
 * A successful commit returns the fresh collection separately. icon is the
 * picture of the page being saved (favorites.h), or NULL: it is saved while
 * the address is still that page's. */
bool yonder_favorite_dialog_open(int64_t parent, os64_ui_dispatcher_t *dispatcher,
                                 const char *profile, yonder_favorites_t *snapshot,
                                 const yonder_favorite_t *original, const char *title, const char *url,
                                 const char *icon);
int64_t yonder_favorite_dialog_window(void);
yonder_favorites_t *yonder_favorite_dialog_result(void);
void yonder_favorite_dialog_close(void);
#endif
