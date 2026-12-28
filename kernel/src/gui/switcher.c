#include "gui/switcher.h"
#include "gui/gui_internal.h"
#include "gui/surface.h"
#include "gui/window.h"
#include "memory/kmalloc.h"

typedef struct {
    os64_switcher_icons_t *icons;
    os64_decor_view_t font;
} assets_t;

typedef struct {
    uint32_t id;
    char title[GUI_WINDOW_TITLE_MAX];
    uint8_t length, icon;
    bool legacy, minimized;
    surface_t preview;
} entry_t;

enum { PAD=10, GAP=8, INSET=6, MAX_WIDTH=320 };
static assets_t installed, held;
static uint32_t options=OS64_SWITCHER_ICONS;
static entry_t entries[ALTTAB_RING_MAX];
static int count, selected, first, columns, rows, cell_w, cell_h, caption, scale;
static int screen_w, screen_h, longest;
static rect_t panel;
static bool gallery, icons, capture;
static void *retired;
static uint32_t *scratch;

static int smaller(int a,int b) { return a<b?a:b; }
static int larger(int a,int b) { return a>b?a:b; }

void *switcher_install_locked(os64_switcher_icons_t *table, const os64_decor_view_t *font)
{
    void *old=installed.icons;
    installed=(assets_t){table,*font};
    return old==held.icons ? NULL : old;
}

void switcher_options_locked(uint32_t flags)
{
    options=flags;
}

static int title_width(const entry_t *e)
{
    if (!held.font.header) return 8*scale*e->length;
    return os64_decor_label(&held.font,NULL,(os64_decor_rect_t){0},
                            e->title,e->length,e->legacy,0,scale);
}

static void layout(bool want_gallery)
{
    int width=screen_w, height=screen_h;
    int space_w=larger(1,width-2*PAD-32), space_h=larger(1,height-2*PAD-32);
    gallery=want_gallery && space_w>=192 && space_h>=caption+102;
    if (gallery) {
        int ideal=smaller(MAX_WIDTH,larger(216,width/7))+2*INSET;
        columns=smaller(count,larger(1,(space_w+GAP)/(ideal+GAP)));
        int needed=(count+columns-1)/columns;
        // Balance short final rows without forcing the cards to shrink.
        columns=(count+needed-1)/needed;
        cell_w=smaller(ideal,space_w);
        int preview_h=(cell_w-2*INSET)*9/16;
        rows=smaller(needed,larger(1,(space_h+GAP)/(caption+96+INSET+GAP)));
        cell_h=smaller(caption+preview_h+INSET,(space_h+GAP)/rows-GAP);
    } else {
        columns=1;
        cell_w=smaller(space_w,larger(7*caption,longest+62+(icons?34:0)));
        cell_h=caption;
        rows=smaller(count,larger(1,(space_h+GAP)/(cell_h+GAP)));
    }
    int w=columns*(cell_w+GAP)-GAP+2*PAD, h=rows*(cell_h+GAP)-GAP+2*PAD;
    panel=(rect_t){(width-w)/2,(height-h)/2,w,h};
}

// Resolve against the same immutable table used for painting. A new
// publication can change icons for windows that are already open.
static uint8_t icon_for(const char *name)
{
    if (!icons) return 0;
    for (uint32_t i=1;i<held.icons->count;++i) {
        const char *key=held.icons->entries[i].name;
        size_t j=0;
        while (key[j] && name[j]==key[j]) ++j;
        if (key[j]==name[j]) return (uint8_t)i;
    }
    return 0;
}

void switcher_open_locked(const uint32_t *ids, size_t n, int32_t width, int32_t height)
{
    if (n<2 || n>ALTTAB_RING_MAX) return;
    held=installed;
    count=(int)n;
    first=selected=0;
    icons=(options&OS64_SWITCHER_ICONS) && held.icons && held.icons->count;
    int line=held.font.header ? (int)held.font.header->line_height : 16;
    scale=height>=1200 && line<=18 ? 2 : 1;
    longest=0;
    for (int i=0;i<count;++i) {
        entry_t *e=&entries[i];
        *e=(entry_t){.id=ids[i]};
        window_t *w=wm_window_by_id(ids[i]);
        if (!w) continue;
        e->minimized=wm_is_hidden(w);
        e->legacy=!(w->flags&GUI_WINDOW_TITLE_UTF8);
        e->icon=icon_for(w->executable);
        while (e->length<sizeof(e->title) && w->title[e->length]) {
            e->title[e->length]=w->title[e->length];
            ++e->length;
        }
        if (!e->length) {
            const char label[]="Untitled";
            for (size_t j=0;j<sizeof(label)-1;++j) e->title[e->length++]=label[j];
        }
        longest=larger(longest,title_width(e));
    }
    screen_w=width;
    screen_h=height;
    caption=larger(line*scale,icons?OS64_SWITCHER_ICON:16)+16;
    layout(options&OS64_SWITCHER_GALLERY);
    capture=gallery;
}

void switcher_damage_locked(size_t step)
{
    if (step>=(size_t)count) return;
    selected=(int)step;
    int row=selected/columns;
    if (row<first) first=row;
    if (row>=first+rows) first=row-rows+1;
    gui_damage_add_locked(panel);
}

void switcher_close_locked(void)
{
    if (!count) return;
    gui_damage_add_locked(panel);
    // A publisher can replace the table during a hold. In one locked input
    // drain, subsequent holds borrow the installed table, so at most one
    // retired generation awaits the next unlocked reclamation.
    if (held.icons!=installed.icons) retired=held.icons;
    held=(assets_t){0};
    count=0;
    capture=false;
}

static uint32_t dim(uint32_t c)
{
    return 0xff000000 | ((((c&0xff00ff)*166)>>8)&0xff00ff) | ((((c&0xff00)*166)>>8)&0xff00);
}

static bool contains(pc_rect_t r,int x,int y)
{
    return x>=r.x && y>=r.y && x<r.x+r.w && y<r.y+r.h;
}

// A placed plane can replace the front buffer inside its clip. Walk the
// slots in reverse paint order and blend the overlay once, as in plane.c.
static uint32_t sample(const window_t *window,int x,int y)
{
    uint32_t c=window->content.pixels[(size_t)y*window->content.pitch_px+x];
    for (int i=GUI_WINDOW_PLANES-1;i>=0;--i) {
        const gui_plane_t *p=&window->planes[i];
        if (p->state!=GUI_PLANE_PLACED || !contains(p->place.clip,x,y)) continue;
        int64_t sx=(int64_t)x-p->place.origin.x, sy=(int64_t)y-p->place.origin.y;
        if (sx<0 || sy<0 || sx>=p->pic_w || sy>=p->pic_h) return c;
        uint32_t pixel=p->front[(size_t)sy*p->cap_w+sx];
        for (unsigned j=0;j<p->place.noverlays;++j)
            if (contains(p->place.overlay[j],x,y)) return plane_blend(c,pixel);
        return pixel;
    }
    return c;
}

// Average four quarter-cell samples, bounding work by thumbnail size. Pack
// alternate channels into separate lanes so their sums cannot carry across.
static uint32_t average(uint32_t a,uint32_t b,uint32_t c,uint32_t d)
{
    const uint32_t rb=0xff00ff, g=0xff00;
    return 0xff000000 | ((((a&rb)+(b&rb)+(c&rb)+(d&rb))>>2)&rb)
                      | ((((a&g)+(b&g)+(c&g)+(d&g))>>2)&g);
}

static void snapshot(entry_t *e,uint32_t *pixels,int w,int h)
{
    window_t *window=wm_window_by_id(e->id);
    if (!window || window->blank_until_publish) return;
    const surface_t *src=&window->content;
    if (!src->pixels || !src->width || !src->height) return;
    if ((int64_t)src->width*h>(int64_t)src->height*w)
        h=larger(1,(int64_t)src->height*w/src->width);
    else
        w=larger(1,(int64_t)src->width*h/src->height);
    e->preview=(surface_t){pixels,w,h,w};
    bool planes=false;
    for (unsigned i=0;i<GUI_WINDOW_PLANES;++i)
        if (window->planes[i].state==GUI_PLANE_PLACED) planes=true;
    uint32_t left[MAX_WIDTH], right[MAX_WIDTH];
    for (int x=0;x<w;++x) {
        left[x]=(uint64_t)(4*x+1)*src->width/(4*w);
        right[x]=(uint64_t)(4*x+3)*src->width/(4*w);
    }
    for (int y=0;y<h;++y) {
        size_t top=(uint64_t)(4*y+1)*src->height/(4*h);
        size_t bottom=(uint64_t)(4*y+3)*src->height/(4*h);
        const uint32_t *a=src->pixels+top*src->pitch_px, *b=src->pixels+bottom*src->pitch_px;
        for (int x=0;x<w;++x) {
            unsigned l=left[x], r=right[x];
            uint32_t c=planes ? average(sample(window,l,top),sample(window,r,top),
                                        sample(window,l,bottom),sample(window,r,bottom))
                              : average(a[l],a[r],b[l],b[r]);
            *pixels++=e->minimized ? dim(c) : c;
        }
    }
}

uint64_t switcher_prepare_locked(uint64_t irqflags)
{
    bool reclaim=scratch && (!count || !gallery);
    if (!capture && !retired && !reclaim) return irqflags;
    // No heap operations under the GUI lock. The compositor thread owns the
    // hold, and reaches this point after draining input, so a quick tap or
    // a cancelled gesture in the same batch needs no thumbnail storage.
    void *old=retired;
    retired=NULL;
    int w=cell_w-2*INSET, h=cell_h-caption-INSET;
    size_t stride=capture ? (size_t)w*h : 0;
    gui_unlock(irqflags);
    if (old) kfree(old);
    if (capture || reclaim) {
        kfree(scratch);
        scratch=capture ? kmalloc_try(count*stride*sizeof(uint32_t)) : NULL;
    }
    irqflags=gui_lock(GUI_LOCK_COMPOSITE);
    if (capture && !scratch) {
        // The first damage still covers the failed gallery. Recompute the
        // visible rows and damage the list as well, retaining the same ids.
        layout(false);
        switcher_damage_locked(selected);
    } else if (capture) {
        for (int i=0;i<count;++i) {
            if (i) {
                gui_unlock(irqflags);
                // Give a spinning publisher time to observe the release.
                // The test-and-set lock does not guarantee a handoff.
                for (int pause=0;pause<8;++pause) __builtin_ia32_pause();
                irqflags=gui_lock(GUI_LOCK_COMPOSITE);
            }
            snapshot(&entries[i],scratch+i*stride,w,h);
        }
    }
    capture=false;
    return irqflags;
}

static int brightness(uint32_t c)
{
    return (54*((c>>16)&255)+183*((c>>8)&255)+19*(c&255))/256;
}

static uint32_t ink(uint32_t fg,uint32_t bg)
{
    int light=brightness(bg), d=brightness(fg)-light;
    return d>=80 || d<=-80 ? fg : light>=128 ? 0xff000000 : 0xffffffff;
}

static void draw_icon(surface_t *view,int x,int y,unsigned icon)
{
    const uint32_t *pixels=held.icons->entries[icon].pixels;
    for (int j=0;j<OS64_SWITCHER_ICON;++j) {
        if ((uint32_t)(y+j)>=view->height) continue;
        for (int i=0;i<OS64_SWITCHER_ICON;++i) {
            if ((uint32_t)(x+i)>=view->width) continue;
            uint32_t *p=view->pixels+(size_t)(y+j)*view->pitch_px+(x+i);
            uint32_t c=pixels[j*OS64_SWITCHER_ICON+i], a=c>>24, result=0xff000000;
            for (unsigned k=0;k<24;k+=8)
                result|=((a*((c>>k)&255)+(255-a)*((*p>>k)&255)+127)/255)<<k;
            *p=result;
        }
    }
}

static void label(surface_t *view,rect_t r,const entry_t *e,uint32_t fg,uint32_t bg)
{
    if (r.w<=0) return;
    if (held.font.header) {
        os64_decor_surface_t dst={view->pixels,view->width,view->height,view->pitch_px};
        os64_decor_label(&held.font,&dst,(os64_decor_rect_t){r.x,r.y,r.w,r.h},
                         e->title,e->length,e->legacy,fg,scale);
    } else {
        // Keep Alt+Tab readable on a large display even without a desktop.
        int n=smaller(e->length,r.w/(8*scale));
        int y=r.y+(r.h-16*scale)/2;
        if (scale==1) surface_draw_text(view,r.x,y,e->title,n,fg,bg);
        else for (int k=0;k<n;++k) {
            uint32_t pixels[8*16]={0};
            surface_t glyph={pixels,8,16,8};
            surface_draw_text(&glyph,0,0,e->title+k,1,fg,bg);
            for (int j=0;j<16;++j) for (int i=0;i<8;++i)
                if (pixels[j*8+i]==fg)
                    surface_fill_rect(view,(rect_t){r.x+k*16+i*2,y+j*2,2,2},fg);
        }
    }
}

void switcher_paint_locked(surface_t *back,rect_t damage)
{
    rect_t clip;
    if (!count || !rect_intersect(panel,damage,&clip)) return;
    surface_t view=surface_view(back,clip);
    rect_t frame={panel.x-clip.x,panel.y-clip.y,panel.w,panel.h};
    const os64_decor_header_t *h=held.font.header;
    uint32_t base=h?h->inactive_face:0xff202932, text=h?h->inactive_text:0xffe6edf3;
    uint32_t active=h?h->active_face:0xff245dab, highlight=h?h->active_text:0xffffffff;
    uint32_t edge=h?h->inactive_border:0xff617085;
    surface_fill_rect(&view,frame,base);
    surface_draw_rect(&view,frame,edge);
    for (int i=first*columns;i<count && i<(first+rows)*columns;++i) {
        entry_t *e=&entries[i];
        int col=i%columns, row=i/columns-first;
        int cells=smaller(columns,count-i+col);
        rect_t r={frame.x+PAD+col*(cell_w+GAP)+(columns-cells)*(cell_w+GAP)/2,
                  frame.y+PAD+row*(cell_h+GAP),cell_w,cell_h};
        bool chosen=i==selected;
        uint32_t bg=chosen?active:base, fg=ink(chosen?highlight:text,bg);
        if (!gallery && row)
            surface_draw_hline(&view,r.x+10,r.y-GAP/2,r.w-20,edge);
        rect_t visible;
        if (!rect_intersect(r,(rect_t){0,0,(int)view.width,(int)view.height},&visible)) continue;
        surface_fill_rect(&view,r,bg);
        if (gallery) {
            surface_draw_rect(&view,r,chosen?fg:edge);
            rect_t area={r.x+INSET,r.y+caption,r.w-2*INSET,r.h-caption-INSET};
            surface_fill_rect(&view,area,e->minimized?0xff121519:0xff22272d);
            if (e->preview.pixels)
                surface_blit(&view,area.x+(area.w-(int)e->preview.width)/2,
                    area.y+(area.h-(int)e->preview.height)/2,&e->preview,
                    (rect_t){0,0,e->preview.width,e->preview.height});
        }
        // A geometric cue survives identical selection and menu colours.
        if (chosen)
            surface_fill_rect(&view,(rect_t){r.x+5,r.y+7,4,caption-14},fg);
        int x=r.x+16;
        if (icons && cell_w>=100) {
            draw_icon(&view,x,r.y+(caption-OS64_SWITCHER_ICON)/2,e->icon);
            x+=OS64_SWITCHER_ICON+10;
        }
        if (e->minimized)
            surface_fill_rect(&view,(rect_t){r.x+r.w-25,r.y+caption/2+4,14,3},fg);
        if (e->minimized && !gallery && !chosen)
            fg=ink(0xff000000|(((fg&0xfcfcfc)>>2)*3+((bg&0xfcfcfc)>>2)),bg);
        label(&view,(rect_t){x,r.y,r.x+r.w-x-32,caption},e,fg,bg);
    }
    if (first) surface_draw_hline(&view,frame.x+frame.w/2-12,frame.y+4,24,ink(text,base));
    if ((first+rows)*columns<count)
        surface_draw_hline(&view,frame.x+frame.w/2-12,frame.y+frame.h-5,24,ink(text,base));
}
