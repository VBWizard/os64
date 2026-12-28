#include "os64/app_icon.h"
#include "os64/io.h"
#include "image/icon_theme.h"
#include "os64/decoration_prepare.h"
#include "os64/switcher_settings.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "switcher.h"

static os64_app_icons_t map;

// Build a fresh table for each publication. Slot zero stays unnamed and
// supplies the fallback for unlisted programs and missing artwork.
static os64_switcher_icons_t *load_icons(void)
{
    if (!os64_app_icons_load(&map))
        os64_complain("desktop: invalid appicon.conf, using generic icons\n");
    os64_switcher_icons_t *icons=os64_calloc(1,os64_switcher_icon_bytes(map.count));
    if (!icons) return NULL;
    icons->version=OS64_SWITCHER_VERSION;
    os64_icon_theme_t *theme=NULL;
    if (os64_icon_theme_create(&theme)!=OS64_UI_OK) return icons;
    const os64_ui_icon_provider_t *provider=os64_icon_theme_provider(theme);
    for (uint32_t i=0;i<map.count;++i) {
        os64_ui_icon_lease_t lease;
        if (os64_ui_icon_acquire(provider,map.rules[i].key,OS64_SWITCHER_ICON,&lease)!=OS64_UI_ICON_OK) {
            if (i || os64_ui_icon_acquire(provider,"app",OS64_SWITCHER_ICON,&lease)!=OS64_UI_ICON_OK)
                continue;
        }
        if (!icons->count && i) icons->count=1;
        os64_switcher_icon_t *entry=&icons->entries[icons->count++];
        os64_strcopy(entry->name,sizeof(entry->name),map.rules[i].name);
        unsigned x=(OS64_SWITCHER_ICON-lease.width)/2,y=(OS64_SWITCHER_ICON-lease.height)/2;
        for (unsigned j=0;j<lease.height;++j)
            os64_memcpy(entry->pixels+(y+j)*OS64_SWITCHER_ICON+x,
                        lease.pixels+j*lease.pitch,lease.width*sizeof(uint32_t));
        os64_ui_icon_release(provider,&lease);
    }
    (void)os64_icon_theme_destroy(theme);
    return icons;
}

// Keep font parsing and PNG decoding on the desktop side. The installed
// snapshot survives this publisher and requires no IPC on a keystroke.
int desktop_switcher_refresh(void)
{
    os64_switcher_status_t status;
    if (os64_switcher_read(&status)) return -1;
    os64_switcher_icons_t *icons=load_icons();
    if (!icons) return -1;
    os64_ui_t ui={0};
    os64_ui_init(&ui,NULL);
    os64_decor_header_t style;
    os64_decor_defaults(&style);
    style.active_face=ui.theme.menu_hi_bg;
    style.active_text=ui.theme.menu_hi_fg;
    style.inactive_face=ui.theme.menu_bg;
    style.inactive_text=ui.theme.menu_fg;
    style.inactive_border=ui.theme.menu_sep;
    void *bundle=NULL;
    size_t length=0;
    os64_font_role_view_t role;
    int rc=-1;
    if (!os64_ui_font_follow(&ui) &&
        os64_font_set_view(os64_ui_font_set(&ui),OS64_FONT_ROLE_UI,&role)==OS64_FONT_OK &&
        os64_decor_prepare(&role,&style,&bundle,&length)==OS64_FONT_OK)
        rc=os64_switcher_publish(icons,os64_switcher_icon_bytes(map.count),
                                  bundle,length,status.assets_generation);
    os64_free(icons);
    os64_free(bundle);
    (void)os64_ui_font_release(&ui);
    return rc;
}
