#ifndef OS64_SWITCHER_H
#define OS64_SWITCHER_H
#include "os64/app_icon.h"
#include "os64/decoration.h"

#define OS64_SWITCHER_PATH "/sys/switcher"
#define OS64_SWITCHER_VERSION 0x3157534fu
#define OS64_SWITCHER_GALLERY 1u
#define OS64_SWITCHER_ICONS 2u
#define OS64_SWITCHER_FLAGS (OS64_SWITCHER_GALLERY | OS64_SWITCHER_ICONS)

/* Read the live preferences and two independent generations. To change
 * preferences write this record back with updated flags and the expected
 * settings generation. A Workshop refresh cannot overwrite that choice. */
typedef struct {
    uint32_t version, flags;
    uint64_t settings_generation, assets_generation;
} os64_switcher_status_t;
_Static_assert(sizeof(os64_switcher_status_t)==sizeof(os64_decor_command_t),
    "switcher preferences must fit one command header");

/* Assets use decoration BEGIN/DATA/COMMIT and the assets generation.
 * A fixed table of straight-alpha icons precedes one validated decoration
 * bundle. The active/inactive face and text pairs carry selection/normal
 * menu colours, inactive_border the menu separator. */
#define OS64_SWITCHER_ICON 24
typedef struct {
    uint32_t version, available;
    uint32_t pixels[OS64_APP_ICON_COUNT][OS64_SWITCHER_ICON * OS64_SWITCHER_ICON];
} os64_switcher_icons_t;
_Static_assert(OS64_APP_ICON_COUNT<=32, "available mask covers the icon table");
_Static_assert(sizeof(os64_switcher_icons_t)%_Alignof(os64_decor_header_t)==0,
    "decoration header follows the icon table");
#endif
