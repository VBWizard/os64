#ifndef OS64_SWITCHER_SETTINGS_H
#define OS64_SWITCHER_SETTINGS_H
#include "os64/switcher.h"

int os64_switcher_read(os64_switcher_status_t *);
int os64_switcher_apply(const os64_switcher_status_t *);
int os64_switcher_save(uint32_t flags);
int os64_switcher_startup(void);
/* icon_capacity covers the header and its variable-length entry array. */
int os64_switcher_publish(const os64_switcher_icons_t *, size_t icon_capacity,
                          const void *bundle, size_t length,
                          uint64_t expected);
#endif
