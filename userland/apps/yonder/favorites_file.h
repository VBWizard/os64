#ifndef YONDER_FAVORITES_FILE_H
#define YONDER_FAVORITES_FILE_H

#include "favorites.h"

/* Replace the caller's tree only after a successful read or publication.
 * A missing profile file at startup leaves the initial view empty. */
const char *yonder_favorites_load(const char *profile, yonder_favorites_t **view);
const char *yonder_favorites_import(const char *profile, const char *source, yonder_favorites_t **view);

const char *yonder_favorites_save(const char *profile, const yonder_favorite_edit_t *edit,
                                  yonder_favorites_t **view);
#endif
