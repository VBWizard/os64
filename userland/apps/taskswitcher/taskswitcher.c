#include "os64/ui_settings.h"
#include "os64/switcher_settings.h"
#include "os64/str.h"
#include "image/icon_theme.h"
#include "os64/app_icon.h"
#include "os64/io.h"

static os64_ui_settings_t dialog;
static os64_app_icons_t app_icons;
static os64_switcher_status_t live;
static os64_ui_checkbox_t gallery, icons;
static os64_ui_widget_t heading, sample[3];
static os64_ui_icon_lease_t images[3];

static void place(os64_ui_widget_t *w,os64_gui_rect_t bounds,bool staged)
{
    if (staged) os64_ui_widget_stage_bounds(w,bounds);
    else w->bounds=bounds;
}

static bool arrange(os64_ui_settings_t *d,os64_gui_rect_t b,int32_t row,bool staged)
{
    (void)d;
    place(&gallery.w,(os64_gui_rect_t){b.x,b.y,b.w,row},staged);
    place(&icons.w,(os64_gui_rect_t){b.x,b.y+row,b.w,row},staged);
    place(&heading,(os64_gui_rect_t){b.x,b.y+3*row,b.w,row},staged);
    for (int i=0;i<3;++i) {
        int width=(b.w-16)/3;
        os64_gui_rect_t card=gallery.checked ?
            (os64_gui_rect_t){b.x+i*(width+8),b.y+4*row,width,6*row} :
            (os64_gui_rect_t){b.x,b.y+(4+i*2)*row,b.w,2*row-3};
        place(&sample[i],card,staged);
    }
    return true;
}

static void changed(os64_ui_checkbox_t *box,void *user)
{
    (void)box; (void)user;
    heading.text=gallery.checked?"Gallery preview":"Classic list preview";
    (void)arrange(&dialog,dialog.body.bounds,os64_ui_control_min_height(&dialog.ui),false);
    os64_ui_mark_dirty(&dialog.ui,&dialog.root);
    os64_ui_settings_report(&dialog,"Apply to try it, or save for future sessions.");
}

// Stylized samples let the user try both layouts without exposing other
// applications' pixels to a settings process.
static void preview(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const os64_ui_theme_t *t)
{
    int i=(int)(w-sample);
    os64_gui_rect_t r=w->bounds;
    uint32_t bg=i==1?t->menu_hi_bg:t->menu_bg, fg=i==1?t->menu_hi_fg:t->menu_fg;
    os64_draw_fill_rect(&ctx->surf,r,bg);
    os64_draw_rect(&ctx->surf,r,i==1?fg:t->menu_sep);
    int h=gallery.checked?r.h/4:r.h, x=r.x+16;
    if (i==1) os64_draw_fill_rect(&ctx->surf,(os64_gui_rect_t){r.x+5,r.y+6,4,h-12},fg);
    if (icons.checked && images[i].pixels) {
        os64_ui_icon_draw(&ctx->surf,(os64_gui_rect_t){x,r.y,24,h},&images[i],false);
        x+=34;
    }
    int line=os64_ui_font_row_height(&dialog.ui,OS64_FONT_ROLE_UI);
    os64_ui_draw_text(&dialog.ui,&w->run,OS64_FONT_ROLE_UI,&ctx->surf,
        (os64_gui_rect_t){x,r.y,r.x+r.w-x-8,h},x,r.y+(h-line)/2,
        w->text,os64_strlen(w->text),fg,bg);
    if (!gallery.checked) return;
    os64_gui_rect_t area={r.x+6,r.y+h,r.w-12,r.h-h-6};
    os64_draw_fill_rect(&ctx->surf,area,i==1?0xff192733:0xfff7f6f2);
    if (!i) os64_draw_fill_rect(&ctx->surf,(os64_gui_rect_t){area.x,area.y,area.w,area.h/3},0xff537baf);
    int gap=area.h/10;
    for (int j=i?1:4;j<9;++j) {
        int width=(area.w-24)*(4+(j*7)%6)/10;
        os64_draw_fill_rect(&ctx->surf,(os64_gui_rect_t){area.x+12,area.y+j*gap,width,3},
                            i==1?(j%3?0xffd8e3eb:0xff6bccae):0xff8494a1);
    }
}

static const os64_ui_class_t preview_class={
    .name="switcher_preview",.paint=preview,.prepare=os64_ui_stage_caption,
    .commit=os64_ui_commit_caption,.discard=os64_ui_discard_caption
};

static void apply(os64_ui_settings_t *d,bool save)
{
    os64_switcher_status_t next=live;
    next.flags=(gallery.checked?OS64_SWITCHER_GALLERY:0) | (icons.checked?OS64_SWITCHER_ICONS:0);
    if (os64_switcher_apply(&next)) {
        os64_ui_settings_report(d,"Could not apply. Reopen to refresh settings.");
        return;
    }
    live=next;
    ++live.settings_generation;
    if (save && os64_switcher_save(live.flags))
        os64_ui_settings_report(d,"Applied, but could not save the default.");
    else os64_ui_settings_report(d,save?"Applied and saved.":"Applied for this session.");
}

int main(int argc,char **argv)
{
    (void)argc; (void)argv;
    if (os64_switcher_read(&live) ||
        !os64_ui_settings_open(&dialog,0,"Task Switcher",10,arrange,apply,NULL)) return 1;
    os64_ui_checkbox(&gallery,"Use Gallery view",
                     live.flags&OS64_SWITCHER_GALLERY,changed,NULL);
    os64_ui_checkbox(&icons,"Show application icons",live.flags&OS64_SWITCHER_ICONS,changed,NULL);
    os64_ui_label(&heading,gallery.checked?"Gallery preview":"Classic list preview");
    os64_ui_add_child(&dialog.body,&gallery.w);
    os64_ui_add_child(&dialog.body,&icons.w);
    os64_ui_add_child(&dialog.body,&heading);
    if (!os64_app_icons_load(&app_icons))
        os64_complain("taskswitcher: invalid appicon.conf, using generic icons\n");
    os64_icon_theme_t *theme=NULL;
    (void)os64_icon_theme_create(&theme);
    const os64_ui_icon_provider_t *provider=theme?os64_icon_theme_provider(theme):NULL;
    const char *names[]={"Yonder","GTerm","Scribe"};
    const char *programs[]={"yonder","gterm","scribe"};
    for (int i=0;i<3;++i) {
        sample[i]=(os64_ui_widget_t){.cls=&preview_class,.text=names[i]};
        (void)os64_ui_icon_acquire(provider,os64_app_icon_key(&app_icons,programs[i]),24,&images[i]);
        os64_ui_add_child(&dialog.body,&sample[i]);
    }
    os64_ui_settings_ready(&dialog);
    os64_ui_settings_report(&dialog,"Fonts and menu colors follow Appearance Workshop.");
    os64_ui_set_focus(&dialog.ui,&gallery.w);
    while (!dialog.ui.quit) {
        os64_ui_paint(&dialog.ui);
        os64_gui_event_t event;
        if (os64_gui_event_wait(dialog.window,&event)!=1) break;
        os64_ui_settings_event(&dialog,&event);
    }
    os64_ui_settings_close(&dialog);
    for (int i=0;i<3;++i) os64_ui_icon_release(provider,&images[i]);
    if (theme) (void)os64_icon_theme_destroy(theme);
    return 0;
}
