#include "lookout.h"

typedef struct { int8_t x1, y1, x2, y2; } stroke_t;
static const stroke_t tower[] = {
    {1,6,8,1},{8,1,15,6},{2,6,14,6},{4,6,4,11},{8,6,8,11},{12,6,12,11},
    {2,11,14,11},{5,11,2,20},{11,11,14,20},{4,14,13,18},{12,14,3,18}
};
static const stroke_t jack[] = {
    {1,5,15,5},{15,5,15,14},{15,14,11,14},{11,14,11,17},{11,17,5,17},
    {5,17,5,14},{5,14,1,14},{1,14,1,5},{5,5,5,8},{8,5,8,8},{11,5,11,8}
};
static const stroke_t radio[] = {
    {0,8,4,5},{4,5,12,5},{12,5,16,8},{3,11,6,9},{6,9,10,9},
    {10,9,13,11},{6,14,8,13},{8,13,10,14},{8,16,8,17}
};
static const stroke_t speaker[] = {
    {1,9,4,9},{4,9,9,5},{9,5,9,17},{9,17,4,13},{4,13,1,13},{1,13,1,9},
    {11,8,13,10},{13,10,13,12},{13,12,11,14},{13,5,16,9},{16,9,16,13},{16,13,13,17}
};

static int bigger(int a,int b) { return a > b ? a : b; }

int strip_height(os64_ui_t *ui)
{
    return bigger(32,os64_ui_font_row_height(ui,OS64_FONT_ROLE_UI)+12);
}

static int digit_width(os64_ui_t *ui)
{
    int widest = 1;
    for (char c = '0'; c <= '9'; ++c) {
        int32_t width = 0;
        os64_ui_text_measure(ui,OS64_FONT_ROLE_UI,&c,1,&width);
        widest = bigger(widest,width);
    }
    return widest;
}

static int slot_width(os64_ui_t *ui, char key, uint64_t pending)
{
    int h = strip_height(ui);
    if (key == '|') return bigger(6,h/5);
    if (key == 'C') return 5*digit_width(ui)+12;
    if (key == 'T' && pending) return h + (pending > 99 ? 4 : pending > 9 ? 3 : 2)*digit_width(ui) + 8;
    return h;
}

int strip_width(os64_ui_t *ui, const layout_t *cfg, uint64_t pending, bool tower_only)
{
    int width = 8;
    const char *order = tower_only ? "T" : cfg->order;
    for (; *order; ++order) width += slot_width(ui,*order,pending);
    return width;
}

int strip_slot_at(os64_ui_t *ui,const layout_t *cfg,int x,uint64_t pending)
{
    x -= 4;
    if (x < 0) return -1;
    for (int i = 0; cfg->order[i]; ++i) {
        x -= slot_width(ui,cfg->order[i],pending);
        if (x < 0) return i;
    }
    return -1;
}

static void line(os64_gui_surface_t *surface,int x,int y,int end_x,int end_y,uint32_t ink)
{
    int dx = end_x>x ? end_x-x : x-end_x, sx = x<end_x ? 1 : -1;
    int dy = end_y>y ? y-end_y : end_y-y, sy = y<end_y ? 1 : -1;
    int error = dx+dy;
    for (;;) {
        os64_draw_fill_rect(surface,(os64_gui_rect_t){x,y,1,1},ink);
        if (x==end_x && y==end_y) break;
        int twice = 2*error;
        if (twice>=dy) { error+=dy; x+=sx; }
        if (twice<=dx) { error+=dx; y+=sy; }
    }
}

static void glyph(os64_gui_surface_t *surface,os64_gui_rect_t box,const stroke_t *shape,
                  size_t count,uint32_t ink,bool slash)
{
    int size=box.h-10;
    int x=box.x+(box.h-size)/2, y=box.y+(box.h-size)/2;
    for (size_t i=0;i<count;++i) {
        stroke_t p=shape[i];
        line(surface,x+p.x1*size/17,y+p.y1*size/21,x+p.x2*size/17,y+p.y2*size/21,ink);
    }
    if (slash) line(surface,x,y+size,x+size,y,ink);
}

void wired_slot(os64_ui_t *ui,os64_gui_surface_t *surface,os64_gui_rect_t box,const status_t *s)
{
    glyph(surface,box,jack,sizeof(jack)/sizeof(*jack),s->link?ui->theme.label_fg:ui->theme.disabled_fg,!s->link);
}

void wifi_slot(os64_ui_t *ui,os64_gui_surface_t *surface,os64_gui_rect_t box,const status_t *s)
{
    (void)s;
    glyph(surface,box,radio,sizeof(radio)/sizeof(*radio),ui->theme.disabled_fg,true);
}

void audio_slot(os64_ui_t *ui,os64_gui_surface_t *surface,os64_gui_rect_t box,const status_t *s)
{
    size_t strokes=s->volume<=0 ? 6 : s->volume<55 ? 9 : sizeof(speaker)/sizeof(*speaker);
    glyph(surface,box,speaker,strokes,ui->theme.label_fg,s->volume==0);
}

void clock_slot(os64_ui_t *ui,os64_gui_surface_t *surface,os64_gui_rect_t box,const status_t *s)
{
    int y=box.y+(box.h-os64_ui_font_row_height(ui,OS64_FONT_ROLE_UI))/2;
    int advance=digit_width(ui);
    for (int j=0;s->clock[j];++j)
        os64_ui_draw_text(ui,NULL,OS64_FONT_ROLE_UI,surface,box,box.x+6+j*advance,y,
                          s->clock+j,1,ui->theme.label_fg,ui->theme.panel_bg);
}

void tower_slot(os64_ui_t *ui,os64_gui_surface_t *surface,os64_gui_rect_t box,const status_t *s)
{
    glyph(surface,box,tower,sizeof(tower)/sizeof(*tower),ui->theme.label_fg,false);
    if (!s->pending) return;
    int size=box.h-10, x=box.x+5, y=box.y+5;
    os64_draw_fill_rect(surface,(os64_gui_rect_t){x+4*size/17,y+6*size/21,
                        bigger(2,8*size/17),bigger(2,5*size/21)},critical_ink);
    char badge[12];
    if (s->pending>99) os64_strcopy(badge,sizeof(badge),"!99+");
    else os64_snprintf(badge,sizeof(badge),"!%u",(unsigned)s->pending);
    os64_gui_rect_t marker={box.x+box.h-2,box.y+4,box.w-box.h,box.h-8};
    os64_draw_round_rect(surface,marker,ui->theme.control_radius,critical_ink,critical_ink);
    int row_height=os64_ui_font_row_height(ui,OS64_FONT_ROLE_UI);
    // A bounded attention window may be smaller than the user's selected face.
    // Keep the alert count legible using the embedded 8x16 face in that case.
    if (row_height+12>box.h || slot_width(ui,'T',s->pending)>box.w) {
        os64_draw_text_clipped(surface,box,box.x+box.h+1,box.y+(box.h-16)/2,
                               badge,os64_strlen(badge),ui->theme.label_fg,critical_ink);
        return;
    }
    int top=box.y+(box.h-row_height)/2;
    os64_ui_draw_text(ui,NULL,OS64_FONT_ROLE_UI,surface,box,box.x+box.h+1,top,
                      badge,os64_strlen(badge),ui->theme.label_fg,ui->theme.panel_bg);
}

void strip_paint(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const layout_t *cfg,
                 const status_t *s,int selected,bool tower_only)
{
    os64_ui_t *ui=w->ui;
    os64_ui_theme_t *t=&ui->theme;
    os64_gui_rect_t r=w->bounds;
    os64_draw_fill_round_rect(&ctx->surf,r,t->control_radius,t->panel_bg);
    os64_draw_round_rect(&ctx->surf,r,t->control_radius,t->panel_border,t->panel_border);
    int x=r.x+4;
    const char *order=tower_only ? "T" : cfg->order;
    for (int i=0; order[i]; ++i) {
        char key=order[i];
        int width=slot_width(ui,key,s->pending);
        if (tower_only && width>r.w-8) width=r.w-8;
        os64_gui_rect_t box={x,r.y,width,r.h};
        if (key=='|') os64_draw_vline(&ctx->surf,x+width/2,r.y+5,r.h-10,t->menu_sep);
        else {
            int mod=module_from_key(key);
            if (mod>=0 && mod<MODULE_COUNT && modules[mod].compact)
                modules[mod].compact(ui,&ctx->surf,box,s);
        }
        if (i==selected) os64_draw_rect(&ctx->surf,box,t->focus_ring);
        x+=width;
    }
}
