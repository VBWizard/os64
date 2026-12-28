#ifndef OS64_SWITCHER_H
#define OS64_SWITCHER_H
#include "os64/decoration.h"

#define OS64_SWITCHER_PATH "/sys/switcher"
#define OS64_SWITCHER_VERSION 0x3257534fu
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

/* BEGIN/DATA/COMMIT stages a counted icon table and then a validated
 * decoration bundle. count includes slot zero, the unnamed fallback.
 * A zero count omits icons. Other slots have NUL-terminated executable
 * basenames, matched exactly in table order. Pixels use straight alpha.
 * The font bundle carries selection/normal menu colours in active/inactive
 * face and text, and the separator in inactive_border. */
#define OS64_SWITCHER_ICON 24
#define OS64_SWITCHER_NAME 128
#define OS64_SWITCHER_ICONS_MAX 129u
typedef struct {
    char name[OS64_SWITCHER_NAME];
    uint32_t pixels[OS64_SWITCHER_ICON * OS64_SWITCHER_ICON];
} os64_switcher_icon_t;

typedef struct {
    uint32_t version, count;
    os64_switcher_icon_t entries[];
} os64_switcher_icons_t;

static inline size_t os64_switcher_icon_bytes(uint32_t count)
{
    return count<=OS64_SWITCHER_ICONS_MAX ?
        sizeof(os64_switcher_icons_t)+(size_t)count*sizeof(os64_switcher_icon_t) : 0;
}
_Static_assert(sizeof(os64_switcher_icons_t)==8 && sizeof(os64_switcher_icon_t)==2432,
    "switcher v2 table layout");
_Static_assert(OS64_SWITCHER_ICONS_MAX-1<=UINT8_MAX,"snapshot icon index");
#endif
