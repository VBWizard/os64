// The compositor owns the hold. Model the lock, heap, window lookups and
// damage queue here, and exercise the actual snapshot and paint operations.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "BasicRenderer.h"
#include "../kernel/src/gui/switcher.c"

BasicRenderer kRenderer;
static window_t windows[ALTTAB_RING_MAX];
static uint32_t ids[ALTTAB_RING_MAX];
static bool locked=true, refuse, gone;
static unsigned allocations;
static rect_t damaged;

uint64_t gui_lock(gui_lock_site_t site)
{
    assert(!locked && (site==GUI_LOCK_COMPOSITE || site==GUI_LOCK_OTHER));
    locked=true;
    return 42;
}
void gui_unlock(uint64_t flags) { assert(locked && flags==42); locked=false; }
void gui_damage_add_locked(rect_t r) { assert(locked); damaged=r; }
window_t *wm_window_by_id(uint32_t id)
{
    assert(locked && id>0 && id<=ALTTAB_RING_MAX);
    return gone?NULL:&windows[id-1];
}
void *kmalloc_try(uint64_t bytes)
{
    assert(!locked && bytes && bytes<=ALTTAB_RING_MAX*320*180*4);
    ++allocations;
    return refuse?NULL:malloc(bytes);
}
void kfree(void *ptr) { assert(!locked); free(ptr); }

static void prepare(void)
{
    assert(switcher_prepare_locked(42)==42 && locked);
}
static void close_hold(void)
{
    switcher_close_locked();
    prepare();
    assert(!count && !scratch && !retired);
}

static void walk(int w,int h,unsigned flags)
{
    switcher_options_locked(flags);
    switcher_open_locked(ids,ALTTAB_RING_MAX,w,h);
    prepare();
    assert(gallery==!!(flags&OS64_SWITCHER_GALLERY));
    assert(panel.x>=0 && panel.y>=0 && panel.x+panel.w<=w && panel.y+panel.h<=h);
    for (int i=0;i<2*count;++i) {
        int step=i<count?i:2*count-i-1;
        switcher_damage_locked(step);
        assert(selected==step && step/columns>=first && step/columns<first+rows);
        assert(!memcmp(&panel,&damaged,sizeof(panel)));
    }
    close_hold();
}

static void split_damage(void)
{
    enum { W=640,H=480,PITCH=651 };
    static uint32_t whole[H*PITCH], split[H*PITCH], before[H*PITCH];
    surface_t a={whole,W,H,PITCH}, b={split,W,H,PITCH};
    switcher_damage_locked(1);
    switcher_paint_locked(&a,(rect_t){0,0,W,H});
    for (int y=0;y<H;y+=17) for (int x=0;x<W;x+=31) {
        int w=smaller(W-x,31),h=smaller(H-y,17);
        switcher_paint_locked(&b,(rect_t){x,y,w,h});
        for (int j=0;j<h;++j) memcpy(before+(y+j)*PITCH+x,whole+(y+j)*PITCH+x,w*4);
        assert(!memcmp(before,split,sizeof(before)));
    }
    assert(!memcmp(whole,split,sizeof(whole)));
    switcher_damage_locked(0);
    switcher_paint_locked(&a,(rect_t){0,0,W,H});
    assert(memcmp(whole,split,sizeof(whole)));
    memset(whole,0,sizeof(whole));memset(split,0,sizeof(split));memset(before,0,sizeof(before));
}

// Start with the boot font and no writes to /sys/switcher, as on a
// desktop that predates the publisher. A one-bit glyph makes the rendered
// pixel size observable without borrowing the real boot image.
static void standalone_classic(void)
{
    static uint8_t glyphs[256][16];
    glyphs['x'][0]=0x80;
    struct PSF1_HEADER header={.charsize=16};
    struct PSF1_FONT font={&header,glyphs};
    kRenderer.psf1_font=&font;
    for (int size=1;size<=2;++size) {
        switcher_open_locked(ids,2,1024,size==1?768:1440);
        switcher_damage_locked(1);
        prepare();
        assert(!gallery && !icons && !scratch && !held.font.header && !allocations);
        assert(scale==size && selected==1);
        static uint32_t pixels[1440][1024];
        surface_t screen={&pixels[0][0],1024,1440,1024};
        // Clip to the start of the first character on the selected row.
        rect_t clip={panel.x+PAD+16,panel.y+PAD+cell_h+GAP+8,3,3};
        switcher_paint_locked(&screen,clip);
        uint32_t fg=pixels[clip.y][clip.x], bg=pixels[clip.y+2][clip.x+2];
        assert(fg && bg && fg!=bg);
        for (int y=0;y<3;++y) for (int x=0;x<3;++x)
            assert(pixels[clip.y+y][clip.x+x]==(x<size && y<size ? fg : bg));
        close_hold();
    }
    kRenderer.psf1_font=NULL;
}

// Exercise the sysfs handler with real wire records. Replace the privileged
// irqsave primitive for the pending descriptor's private lock on the host.
static uint64_t take_pending(spinlock_t *lock)
{
    assert(!*lock && !locked);
    *lock=1;
    return 1;
}
static void drop_pending(spinlock_t *lock,uint64_t flags)
{
    assert(*lock && flags==1);
    *lock=0;
}
#define spinlock_acquire_irqsave take_pending
#define spinlock_release_irqrestore drop_pending
#include "../kernel/src/decorations.c"
#undef spinlock_acquire_irqsave
#undef spinlock_release_irqrestore

bool wm_set_decoration(const os64_decor_view_t *v,void **old)
{
    (void)v; (void)old;
    assert(0 && "switcher write reached the window frame");
    return false;
}

static os64_switcher_status_t status(void)
{
    char bytes[OS64_DECOR_STATUS_MAX];
    os64_switcher_status_t s;
    assert(decorations_status(bytes,sizeof(bytes),true)==sizeof(s));
    memcpy(&s,bytes,sizeof(s));
    assert(s.version==OS64_SWITCHER_VERSION);
    return s;
}

static int publish(const void *data,size_t n,uint64_t expected)
{
    decoration_pending_t *p=decorations_begin(true);
    assert(p);
    struct { os64_decor_command_t cmd; uint8_t bytes[OS64_DECOR_DATA_MAX]; } packet={
        .cmd={.command=OS64_DECOR_BEGIN,.total_bytes=n,.expected_generation=expected}
    };
    os64_decor_command_t *cmd=&packet.cmd;
    assert(decorations_write(p,cmd,sizeof(*cmd))==sizeof(*cmd));
    os64_switcher_status_t live=status();
    assert(decorations_write(p,&live,sizeof(live))<0);
    cmd->command=OS64_DECOR_DATA;
    while (cmd->offset<n) {
        size_t len=smaller(n-cmd->offset,sizeof(packet.bytes));
        cmd->data_bytes=len;
        memcpy(packet.bytes,(const char *)data+cmd->offset,len);
        assert(decorations_write(p,&packet,sizeof(*cmd)+len)==(int)(sizeof(*cmd)+len));
        cmd->offset+=len;
    }
    cmd->command=OS64_DECOR_COMMIT;
    cmd->data_bytes=0;
    int result=decorations_write(p,cmd,sizeof(*cmd));
    decorations_discard(p);
    return result;
}

static void protocol(void)
{
    gui_unlock(42);
    os64_switcher_status_t s=status();
    assert(!s.settings_generation && !s.assets_generation);
    decoration_pending_t *p=decorations_begin(true);
    s.flags=OS64_SWITCHER_FLAGS+1;
    assert(decorations_write(p,&s,sizeof(s))<0);
    s.flags=OS64_SWITCHER_ICONS;
    assert(decorations_write(p,&s,sizeof(s))==sizeof(s));
    s.flags=OS64_SWITCHER_GALLERY;
    assert(decorations_write(p,&s,sizeof(s))<0);
    decorations_discard(p);
    s=status();
    assert(s.settings_generation==1 && s.flags==OS64_SWITCHER_ICONS && !s.assets_generation);

    // A single marker glyph with empty ink is a complete valid atlas.
    size_t prefix=os64_switcher_icon_bytes(2);
    size_t tile=sizeof(os64_decor_header_t)+sizeof(os64_decor_glyph_t);
    size_t n=prefix+tile+OS64_DECOR_TILE_BYTES;
    os64_switcher_icons_t *table=calloc(1,n);
    assert(table);
    table->count=2;
    table->version=OS64_SWITCHER_VERSION;
    strcpy(table->entries[1].name,"sample");
    os64_decor_header_t *h=(void *)((char *)table+prefix);
    *h=(os64_decor_header_t){.magic=OS64_DECOR_MAGIC,.version=OS64_DECOR_VERSION,
        .bytes=n-prefix,.glyph_count=1,.glyph_offset=sizeof(*h),.pair_offset=tile,
        .mask_offset=tile,.line_height=16,.baseline=12,.border=1,.button_size=16,
        .tile_offset=tile,.tile_bytes=OS64_DECOR_TILE_BYTES,.scale=1};
    os64_decor_glyph_t *g=(void *)(h+1);
    *g=(os64_decor_glyph_t){.scalar=UINT32_MAX,.advance=512};
    memset(g+1,255,OS64_DECOR_TILE_BYTES);
    assert(publish(table,n,0)>0);
    os64_switcher_icons_t *original=installed.icons;
    assert(original && !memcmp(original,table,n));
    table->version--;
    assert(publish(table,n,1)<0);
    table->version++;
    table->count=UINT32_MAX;
    assert(publish(table,n,1)<0);
    table->count=OS64_SWITCHER_ICONS_MAX;
    assert(publish(table,n,1)<0);
    table->count=2;
    memset(table->entries[1].name,'a',OS64_SWITCHER_NAME);
    assert(publish(table,n,1)<0);
    strcpy(table->entries[1].name,"bad/path");
    assert(publish(table,n,1)<0);
    strcpy(table->entries[1].name,"other");
    assert(publish(table,n,0)<0);
    assert(status().assets_generation==1 && installed.icons==original);
    assert(!strcmp(original->entries[1].name,"sample"));
    strcpy(windows[0].executable,"sample");
    strcpy(windows[1].executable,"sample2");
    gui_lock(GUI_LOCK_COMPOSITE);
    switcher_open_locked(ids,2,640,480);
    assert(entries[0].icon==1 && entries[1].icon==0);
    gui_unlock(42);
    assert(publish(table,n,1)>0);
    assert(status().settings_generation==1 && status().assets_generation==2);
    gui_lock(GUI_LOCK_COMPOSITE);
    assert(held.icons==original && entries[0].icon==1);
    close_hold();
    switcher_open_locked(ids,2,640,480);
    assert(!entries[0].icon);
    close_hold();
    free(switcher_install_locked(NULL,&(os64_decor_view_t){0}));
    free(table);
}

int main(void)
{
    static uint32_t src[16*25], video[16*24];
    for (int i=0;i<ALTTAB_RING_MAX;++i) {
        ids[i]=i+1;
        windows[i].content=(surface_t){src,20,16,25};
        memset(windows[i].title,'x',sizeof(windows[i].title));
    }
    for (int y=0;y<16;++y) for (int x=0;x<20;++x) {
        src[y*25+x]=0xff804020;
        video[y*24+x]=0xff405060;
    }
    standalone_classic();
    windows[1].flags=GUI_WINDOW_MINIMIZED;
    windows[2].blank_until_publish=true;
    windows[3].planes[0]=(gui_plane_t){.state=GUI_PLANE_PLACED,.front=video,.cap_w=24,
        .pic_w=20,.pic_h=16,.place={.clip={0,0,20,16},.overlay={{0,0,1,1}},.noverlays=1}};
    switcher_options_locked(OS64_SWITCHER_GALLERY);
    switcher_open_locked(ids,4,640,480);
    close_hold();
    assert(!allocations);
    switcher_open_locked(ids,4,640,480);
    prepare();
    assert(allocations==1 && scratch);
    assert(entries[0].preview.pixels[0]==0xff804020);
    assert(entries[1].preview.pixels[0]==0xff532914);
    assert(!entries[2].preview.pixels);
    assert(entries[3].preview.pixels[0]==0xff804020);
    assert(entries[3].preview.pixels[entries[3].preview.width-1]==0xff405060);
    gone=true;
    src[0]=0;
    prepare();
    assert(allocations==1 && entries[0].preview.pixels[0]==0xff804020);
    split_damage();
    close_hold();
    gone=false;
    refuse=true;
    switcher_open_locked(ids,16,640,480);
    switcher_damage_locked(15);
    prepare();
    assert(!scratch && !gallery && first+rows==16);
    close_hold();
    refuse=false;

    // Even matching foreground, background and selection colours must leave
    // a visible moving marker. The borrowed atlas survives two replacements.
    os64_decor_header_t h={.line_height=16,.baseline=12,.glyph_count=1,
        .active_face=0xffeeeeee,.inactive_face=0xffeeeeee,.inactive_text=0xffeeeeee,.active_text=0xffeeeeee};
    os64_decor_glyph_t glyph={.scalar=UINT32_MAX,.advance=8*64,.width=1,.height=1};
    uint8_t mask=255;
    os64_decor_view_t font={.header=&h,.glyphs=&glyph,.masks=&mask};
    os64_switcher_icons_t *one=calloc(1,os64_switcher_icon_bytes(1)), *two=calloc(1,sizeof(*two));
    one->count=1;
    assert(!switcher_install_locked(one,&font));
    switcher_options_locked(OS64_SWITCHER_ICONS);
    switcher_open_locked(ids,4,640,480);
    prepare();
    assert(!switcher_install_locked(two,&font));
    assert(switcher_install_locked(NULL,&(os64_decor_view_t){0})==two);
    free(two);
    assert(held.icons==one);
    split_damage();
    close_hold();
    for (int flags=0;flags<=3;++flags) {
        walk(640,480,flags);
        walk(1024,768,flags);
        walk(2560,1440,flags);
    }
    protocol();
    puts("PASS switcher: staged publication and refusals, icon matching, standalone Classic at 1x/2x, 16-window scrolling, split damage, equal colours, frozen and dimmed previews, video overlays, allocation refusal, asset retirement");
}
