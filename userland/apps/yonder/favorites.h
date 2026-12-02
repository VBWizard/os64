#ifndef YONDER_FAVORITES_H
#define YONDER_FAVORITES_H

#include <stddef.h>

#define YONDER_FAVORITES_MAX (8u * 1024u * 1024u)

typedef struct yonder_favorite {
    char *title;
    char *url;  /* NULL for a folder. */
    char *icon; /* Imported ICON attribute, if present. */
    struct yonder_favorite *children, *next;
} yonder_favorite_t;

typedef struct {
    yonder_favorite_t *first, *bar;
} yonder_favorites_t;

/* Read a complete Netscape bookmark HTML export into an independent tree.
 * The caller owns the result. NULL means the file could not be imported.
 * bar points into the tree when a top-level toolbar folder was marked. */
yonder_favorites_t *yonder_favorites_read(const void *bytes, size_t length);
void yonder_favorites_free(yonder_favorites_t *favorites);

/* Append incoming roots and join marked toolbar contents in order. The
 * incoming tree is empty on return and can be freed. */
void yonder_favorites_merge(yonder_favorites_t *saved, yonder_favorites_t *incoming);
char *yonder_favorites_write(const yonder_favorites_t *tree, size_t *length);

#endif
