#ifndef DECORATIONS_H
#define DECORATIONS_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
typedef struct decoration_pending decoration_pending_t;
decoration_pending_t *decorations_begin(bool switcher);
void decorations_discard(decoration_pending_t *);
int decorations_write(decoration_pending_t *, const void *, size_t);
int decorations_status(char *, size_t, bool switcher);
#endif
