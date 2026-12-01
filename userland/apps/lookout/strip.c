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

static void icon(os64_gui_surface_t *surface,os64_gui_rect_t box,char key,
                 const status_t *s,const os64_ui_theme_t *theme)
{
    const stroke_t *shape = tower;
    size_t count = sizeof(tower)/sizeof(*tower);
    int size = box.h-10;
    int x = box.x+(box.h-size)/2, y = box.y+(box.h-size)/2;
    uint32_t ink = theme->label_fg;
    if (key=='E') { shape=jack; count=sizeof(jack)/sizeof(*jack); if (!s->link) ink=theme->disabled_fg; }
    if (key=='W') { shape=radio; count=sizeof(radio)/sizeof(*radio); ink=theme->disabled_fg; }
    if (key=='A') { shape=speaker; count=s->volume<=0 ? 6 : s->volume<55 ? 9 : 12; }
    for (size_t i=0;i<count;++i) {
        stroke_t p=shape[i];
        line(surface,x+p.x1*size/17,y+p.y1*size/21,x+p.x2*size/17,y+p.y2*size/21,ink);
    }
    if ((key=='A' && s->volume==0) || key=='W' || (key=='E' && !s->link))
        line(surface,x,y+size,x+size,y,ink);
    if (key=='T' && s->pending)
        os64_draw_fill_rect(surface,(os64_gui_rect_t){x+4*size/17,y+6*size/21,
                            bigger(2,8*size/17),bigger(2,5*size/21)},critical_ink);
}

void strip_paint(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const layout_t *cfg,
                 const status_t *s,int selected,bool tower_only)
{
    os64_ui_t *ui=w->ui;
    os64_ui_theme_t *t=&ui->theme;
    os64_gui_rect_t r=w->bounds;
    os64_draw_fill_round_rect(&ctx->surf,r,t->control_radius,t->panel_bg);
    os64_draw_round_rect(&ctx->surf,r,t->control_radius,t->panel_border,t->panel_border);
    int x=r.x+4, y=r.y+(r.h-os64_ui_font_row_height(ui,OS64_FONT_ROLE_UI))/2;
    const char *order=tower_only ? "T" : cfg->order;
    for (int i=0; order[i]; ++i) {
        char key=order[i];
        int width=slot_width(ui,key,s->pending);
        os64_gui_rect_t box={x,r.y,width,r.h};
        if (key=='|') os64_draw_vline(&ctx->surf,x+width/2,r.y+5,r.h-10,t->menu_sep);
        else if (key=='C') {
            int advance=digit_width(ui);
            for (int j=0; s->clock[j]; ++j)
                os64_ui_draw_text(ui,NULL,OS64_FONT_ROLE_UI,&ctx->surf,box,x+6+j*advance,y,
                                  s->clock+j,1,t->label_fg,t->panel_bg);
        } else {
            icon(&ctx->surf,box,key,s,t);
            if (key=='T' && s->pending) {
                char badge[12];
                if (s->pending>99) os64_strcopy(badge,sizeof(badge),"!99+");
                else os64_snprintf(badge,sizeof(badge),"!%u",(unsigned)s->pending);
                os64_gui_rect_t marker = {x+r.h-2, r.y+4, width-r.h, r.h-8};
                os64_draw_round_rect(&ctx->surf,marker,t->control_radius,critical_ink,critical_ink);
                os64_ui_draw_text(ui,NULL,OS64_FONT_ROLE_UI,&ctx->surf,box,x+r.h+1,y,
                                  badge,os64_strlen(badge),t->label_fg,t->panel_bg);
            }
        }
        if (i==selected) os64_draw_rect(&ctx->surf,box,t->focus_ring);
        x+=width;
    }
}
