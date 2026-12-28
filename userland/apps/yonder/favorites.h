#ifndef YONDER_FAVORITES_H
#define YONDER_FAVORITES_H

#include <stddef.h>
#include <stdbool.h>

#define YONDER_FAVORITES_MAX (8u * 1024u * 1024u)

typedef struct yonder_favorite {
    char *title;
    char *url;  /* NULL for a folder. */
    char *icon; /* The ICON attribute: a data: address, or whatever a file imported said. */
    struct yonder_favorite *children, *next, *parent;
} yonder_favorite_t;

typedef struct {
    yonder_favorite_t *first, *bar, *last_folder;
    bool last_at_root;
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

/* A draft borrows its original entry and selected folder from its snapshot.
 * Root is NULL. new_folder, when nonempty, is created under that selection
 * as part of Save. icon, when there is one, is the picture of the page at
 * url, a data: address; without it an entry whose address stays the same
 * keeps the one it has. Changes are applied to a freshly read, disposable
 * tree. */
typedef struct {
    const yonder_favorites_t *snapshot;
    const yonder_favorite_t *original, *folder;
    const char *title, *url, *new_folder, *icon;
    bool remove;
} yonder_favorite_edit_t;

bool yonder_favorites_ensure_bar(yonder_favorites_t *tree);
yonder_favorite_t *yonder_favorite_by_url(yonder_favorite_t *first, const char *url);
const char *yonder_favorites_apply(yonder_favorites_t *tree, const yonder_favorite_edit_t *edit);
#endif
