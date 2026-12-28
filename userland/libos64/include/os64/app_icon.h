#ifndef OS64_APP_ICON_H
#define OS64_APP_ICON_H
#include "os64/switcher.h"

/* Caller-owned storage, including the strings borrowed by menu actions.
 * Slot zero holds the wildcard. Keep this table off small thread stacks. */
typedef struct {
    char name[OS64_SWITCHER_NAME], key[48];
} os64_app_icon_rule_t;
typedef struct {
    uint32_t count;
    os64_app_icon_rule_t rules[OS64_SWITCHER_ICONS_MAX];
} os64_app_icons_t;

/* Missing configuration uses the generic icon. Invalid or oversized
 * configuration also falls back to that icon and returns false. */
bool os64_app_icons_load(os64_app_icons_t *);
const char *os64_app_icon_key(const os64_app_icons_t *, const char *path);
#endif
