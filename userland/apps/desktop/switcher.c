#include "image/icon_theme.h"
#include "os64/decoration_prepare.h"
#include "os64/switcher_settings.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "switcher.h"

static os64_switcher_icons_t icons;

static void load_icons(void)
{
    icons.version=OS64_SWITCHER_VERSION;
    os64_icon_theme_t *theme=NULL;
    if (os64_icon_theme_create(&theme)!=OS64_UI_OK) return;
    const os64_ui_icon_provider_t *provider=os64_icon_theme_provider(theme);
    for (unsigned i=0;i<OS64_APP_ICON_COUNT;++i) {
        os64_ui_icon_lease_t lease;
        if (os64_ui_icon_acquire(provider,os64_app_icon_key(i),OS64_SWITCHER_ICON,&lease)!=OS64_UI_ICON_OK)
            continue;
        unsigned x=(OS64_SWITCHER_ICON-lease.width)/2,y=(OS64_SWITCHER_ICON-lease.height)/2;
        for (unsigned j=0;j<lease.height;++j)
            os64_memcpy(icons.pixels[i]+(y+j)*OS64_SWITCHER_ICON+x,
                        lease.pixels+j*lease.pitch,lease.width*sizeof(uint32_t));
        icons.available|=1u<<i;
        os64_ui_icon_release(provider,&lease);
    }
    (void)os64_icon_theme_destroy(theme);
}

// Keep font parsing and PNG decoding on the desktop side. The installed
// snapshot survives this publisher and requires no IPC on a keystroke.
int desktop_switcher_refresh(void)
{
    os64_switcher_status_t status;
    if (os64_switcher_read(&status)) return -1;
    if (!icons.version) load_icons();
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
        rc=os64_switcher_publish(&icons,bundle,length,status.assets_generation);
    os64_free(bundle);
    (void)os64_ui_font_release(&ui);
    return rc;
}
