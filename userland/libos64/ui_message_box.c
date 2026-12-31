#include "os64/ui_message_box.h"
#include "os64/ui_menu.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "ui_message.h"
#include "ui_modal.h"

enum { ROWS = 32, TEXT = 513, ICON = 34, MARGIN = 20, GAP = 10 };

typedef struct {
    char text[2 * TEXT + ROWS];
    size_t start[ROWS], used, count;
} lines;

struct os64_ui_message_box {
    os64_ui_t ui;
    os64_draw_ctx_t draw;
    os64_ui_dispatcher_t *dispatcher;
    ui_modal_link link;
    int64_t window;
    bool registered, opening, closing;
    os64_ui_reply_t result, cancel, reply[3];
    os64_ui_message_icon_t icon;
    size_t count, initial;
    char message[TEXT], detail[TEXT], caption[3][64];
    os64_ui_widget_t root, badge, row[ROWS], button[3];
    lines page[2];
    unsigned live;
};

typedef struct {
    const char *caption[3];
    os64_ui_reply_t reply[3], cancel;
} choices;

static const choices presets[] = {
    [OS64_UI_MESSAGE_OK] = {{"OK"}, {OS64_UI_REPLY_OK}, OS64_UI_REPLY_OK},
    [OS64_UI_MESSAGE_OK_CANCEL] = {{"OK","Cancel"},
        {OS64_UI_REPLY_OK,OS64_UI_REPLY_CANCEL}, OS64_UI_REPLY_CANCEL},
    [OS64_UI_MESSAGE_YES_NO] = {{"Yes","No"},
        {OS64_UI_REPLY_YES,OS64_UI_REPLY_NO}, OS64_UI_REPLY_NO},
    [OS64_UI_MESSAGE_YES_NO_CANCEL] = {{"Yes","No","Cancel"},
        {OS64_UI_REPLY_YES,OS64_UI_REPLY_NO,OS64_UI_REPLY_CANCEL}, OS64_UI_REPLY_CANCEL},
    [OS64_UI_MESSAGE_RETRY_CANCEL] = {{"Retry","Cancel"},
        {OS64_UI_REPLY_RETRY,OS64_UI_REPLY_CANCEL}, OS64_UI_REPLY_CANCEL},
    [OS64_UI_MESSAGE_CUSTOM] = {{NULL},
        {OS64_UI_REPLY_FIRST,OS64_UI_REPLY_SECOND,OS64_UI_REPLY_THIRD}, OS64_UI_REPLY_PENDING}
};

static os64_ui_status_code_t configure(os64_ui_message_box_t *b,const os64_ui_message_options_t *o)
{
    if((unsigned)o->buttons>OS64_UI_MESSAGE_CUSTOM || (unsigned)o->icon>OS64_UI_MESSAGE_ERROR)
        return OS64_UI_INVALID;
    size_t n;
    os64_ui_status_code_t rc=ui_message_length(o->title,OS64_GUI_TITLE_MAX,&n);
    if(rc || !n) return rc ? rc : OS64_UI_INVALID;
    rc=ui_message_length(o->message,TEXT,&n);
    if(rc || !n) return rc ? rc : OS64_UI_INVALID;
    os64_memcpy(b->message,o->message,n+1);
    if(o->detail) {
        rc=ui_message_length(o->detail,TEXT,&n);
        if(rc) return rc;
        os64_memcpy(b->detail,o->detail,n+1);
    }
    b->icon=o->icon;
    const choices *set=&presets[o->buttons];
    b->cancel=o->cancel ? o->cancel : set->cancel;
    os64_ui_reply_t initial=o->initial ? o->initial : b->cancel;
    bool has_cancel=false;
    b->initial=3;
    for(size_t i=0;i<3;i++) {
        const char *s=o->buttons==OS64_UI_MESSAGE_CUSTOM ? o->labels[i] : set->caption[i];
        if(!s) continue;
        rc=ui_message_length(s,sizeof(b->caption[i]),&n);
        if(rc || !n || b->count!=i) return rc ? rc : OS64_UI_INVALID;
        os64_memcpy(b->caption[i],s,n+1);
        b->reply[i]=set->reply[i];
        if(initial==b->reply[i]) b->initial=i;
        if(b->cancel==b->reply[i]) has_cancel=true;
        b->count++;
    }
    return has_cancel && b->initial<b->count ? OS64_UI_OK : OS64_UI_INVALID;
}

// Break at spaces where possible. Long paths can also break between
// clusters. Refuse a prompt that cannot show its complete text.
static os64_font_status_t wrap(os64_ui_t *ui,lines *p,const char *s,int width)
{
    size_t n=os64_strlen(s),at=0;
    // Measure prefixes at cluster boundaries. Each measurement can shape
    // a new run, so avoid measuring once per character in long filenames.
    uint16_t stop[TEXT];
    size_t count=0;
    for(size_t i=0;i<n;) {
        i=os64_w1_decode((const uint8_t *)s,n,i,false).end;
        stop[++count]=i;
    }
    stop[0]=0;
    size_t first=0;
    while(at<n) {
        if(p->count==ROWS) return OS64_FONT_LIMIT;
        size_t lo=first,hi=count+1;
        while(hi-lo>1) {
            size_t mid=lo+(hi-lo)/2;
            int32_t w;
            os64_font_status_t rc=os64_ui_text_measure(ui,OS64_FONT_ROLE_UI,s+at,stop[mid]-at,&w);
            if(rc) return rc;
            if(w>width) hi=mid;
            else lo=mid;
        }
        if(lo<count) {
            for(size_t word=lo;word>first;word--)
                if(s[stop[word]]==' ') { lo=word; break; }
        }
        size_t end=stop[lo];
        if(end==at || end-at+1>sizeof(p->text)-p->used) return OS64_FONT_LIMIT;
        p->start[p->count++]=p->used;
        os64_memcpy(p->text+p->used,s+at,end-at);
        p->used+=end-at;
        p->text[p->used++]=0;
        at=end;
        while(at<n && s[at]==' ') at++;
        first=lo;
        while(first<count && stop[first]<at) first++;
    }
    return OS64_FONT_OK;
}

static void place(os64_ui_widget_t *w,os64_gui_rect_t r,bool staged)
{
    if(staged) os64_ui_widget_stage_bounds(w,r);
    else w->bounds=r;
}

static void captions(os64_ui_message_box_t *b,unsigned index)
{
    lines *p=&b->page[index];
    for(size_t i=0;i<ROWS;i++) b->row[i].text=i<p->count ? p->text+p->start[i] : NULL;
}

static os64_font_status_t arrange(os64_ui_message_box_t *b,bool staged)
{
    os64_ui_t *ui=&b->ui;
    int w=(int)b->draw.surf.width,h=(int)b->draw.surf.height;
    int row=os64_ui_font_row_height(ui,OS64_FONT_ROLE_UI);
    int bh=os64_ui_control_min_height(ui),bw=88;
    for(size_t i=0;i<b->count;i++) {
        int32_t need;
        os64_font_status_t rc=os64_ui_button_width(ui,OS64_FONT_ROLE_UI,b->caption[i],
                                                    os64_strlen(b->caption[i]),&need);
        if(rc) return rc;
        if(need+12>bw) bw=need+12;
    }
    int left=MARGIN+(b->icon ? ICON+14 : 0);
    int buttons=(bw+GAP)*(int)b->count-GAP;
    int min_w=2*MARGIN+buttons;
    if(min_w<left+MARGIN+180) min_w=left+MARGIN+180;
    if(w<min_w) {
        if(!b->opening) return OS64_FONT_LIMIT;
        w=min_w;
    }
    unsigned next=b->live^1;
    lines *p=&b->page[next];
    p->count=p->used=0;
    os64_font_status_t rc=wrap(ui,p,b->message,w-left-MARGIN);
    if(rc) return rc;
    size_t split=p->count;
    rc=wrap(ui,p,b->detail,w-left-MARGIN);
    if(rc) return rc;
    int body=(int)p->count*row+(*b->detail ? GAP : 0);
    if(body<ICON) body=ICON;
    int min_h=body+3*MARGIN+bh;
    if(h<min_h || w!=(int)b->draw.surf.width) {
        // Raising the minimum grows in place. Request the measured size
        // first so the window manager shifts the decorated frame on screen.
        if(h<min_h) h=min_h;
        if(!b->opening || os64_gui_window_set_content_size(b->window,w,h) ||
           os64_draw_ctx_refresh(&b->draw)) return OS64_FONT_LIMIT;
        if((int)b->draw.surf.height!=h || (int)b->draw.surf.width!=w) return OS64_FONT_LIMIT;
    }
    int y=(h-bh-MARGIN-body)/2;
    place(&b->root,(os64_gui_rect_t){0,0,w,h},staged);
    place(&b->badge,(os64_gui_rect_t){MARGIN,y,ICON,ICON},staged);
    for(size_t i=0;i<ROWS;i++) {
        if(i==split) y+=GAP;
        os64_gui_rect_t r={left,y,w-left-MARGIN,row};
        place(&b->row[i],i<p->count ? r : (os64_gui_rect_t){0},staged);
        y+=row;
    }
    int x=w-MARGIN-buttons;
    for(size_t i=0;i<b->count;i++) {
        place(&b->button[i],(os64_gui_rect_t){x,h-MARGIN-bh,bw,bh},staged);
        x+=bw+GAP;
    }
    captions(b,next);
    if(!staged) b->live=next;
    return OS64_FONT_OK;
}

// Text runs are staged after the font planner. Point the labels at the
// candidate lines during that pass and restore the old page on refusal.
static os64_font_status_t plan(os64_ui_t *ui,void *user,void **out)
{
    (void)ui;
    *out=NULL;
    return arrange(user,true);
}

static void commit(os64_ui_t *ui,void *user,void *plan_data)
{
    (void)ui; (void)plan_data;
    os64_ui_message_box_t *b=user;
    b->live^=1;
}

static void discard(os64_ui_t *ui,void *user,void *plan_data)
{
    (void)ui; (void)plan_data;
    os64_ui_message_box_t *b=user;
    captions(b,b->live);
}

static void resize(os64_ui_t *ui)
{
    os64_ui_message_box_t *b=(os64_ui_message_box_t *)ui;
    if(arrange(b,false)) b->result=b->cancel;
}

static void badge(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const os64_ui_theme_t *t)
{
    os64_ui_message_box_t *b=(os64_ui_message_box_t *)w->ui;
    os64_gui_surface_t *s=&ctx->surf;
    int x=w->bounds.x+ICON/2,y=w->bounds.y;
    uint32_t ink=t->menu_hi_fg;
    if(b->icon==OS64_UI_MESSAGE_WARNING) {
        for(int i=0;i<31;i++) os64_draw_hline(s,x-i/2,y+i+1,1+2*(i/2),t->menu_hi_bg);
        os64_draw_fill_rect(s,(os64_gui_rect_t){x-1,y+11,3,11},ink);
        os64_draw_fill_rect(s,(os64_gui_rect_t){x-1,y+25,3,3},ink);
        return;
    }
    os64_draw_fill_round_rect(s,w->bounds,b->icon==OS64_UI_MESSAGE_ERROR ? 7 : ICON/2,t->menu_hi_bg);
    if(b->icon==OS64_UI_MESSAGE_ERROR) {
        for(int i=-7;i<=7;i++) {
            os64_draw_hline(s,x+i-1,y+17+i,3,ink);
            os64_draw_hline(s,x-i-1,y+17+i,3,ink);
        }
    } else if(b->icon==OS64_UI_MESSAGE_INFO) {
        os64_draw_fill_rect(s,(os64_gui_rect_t){x-2,y+7,4,4},ink);
        os64_draw_fill_rect(s,(os64_gui_rect_t){x-2,y+14,4,12},ink);
    } else {
        os64_draw_hline(s,x-4,y+7,9,ink);
        os64_draw_fill_rect(s,(os64_gui_rect_t){x-5,y+8,11,2},ink);
        os64_draw_fill_rect(s,(os64_gui_rect_t){x-7,y+10,3,4},ink);
        os64_draw_fill_rect(s,(os64_gui_rect_t){x+4,y+10,3,6},ink);
        for(int i=0;i<5;i++) os64_draw_hline(s,x+3-i,y+16+i,3,ink);
        os64_draw_fill_rect(s,(os64_gui_rect_t){x-1,y+23,3,3},ink);
    }
}
static const os64_ui_class_t badge_class={.name="message-icon",.paint=badge};

static void clicked(os64_ui_widget_t *w,void *user)
{
    os64_ui_message_box_t *b=user;
    b->result=b->reply[w-b->button];
}

static void event(void *user,const os64_gui_event_t *e)
{
    os64_ui_message_box_t *b=user;
    if(b->result || b->closing) return;
    if(e->type==OS64_GUI_EVENT_WINDOW_CLOSE ||
       (e->type==OS64_GUI_EVENT_KEY_DOWN && os64_ui_key_is_esc(e))) {
        b->result=b->cancel;
        return;
    }
    os64_ui_dispatch(&b->ui,e);
}

static os64_ui_status_code_t compose(os64_ui_message_box_t *b)
{
    os64_ui_t *ui=&b->ui;
    os64_ui_panel(&b->root);
    if(b->icon) {
        b->badge.cls=&badge_class;
        os64_ui_add_child(&b->root,&b->badge);
    }
    for(size_t i=0;i<ROWS;i++) {
        os64_ui_label(&b->row[i],NULL);
        os64_ui_widget_fixed_height(&b->row[i],0);
        os64_ui_add_child(&b->root,&b->row[i]);
    }
    for(size_t i=0;i<b->count;i++) {
        os64_ui_button(&b->button[i],b->caption[i],clicked,b);
        os64_ui_add_child(&b->root,&b->button[i]);
    }
    os64_ui_set_root(ui,&b->root);
    ui->on_resize=resize;
    if(os64_ui_font_planner(ui,plan,commit,discard,b)) return OS64_UI_ERROR;
    b->opening=true;
    if(arrange(b,false)) return OS64_UI_LIMIT;
    (void)os64_ui_font_follow(ui);
    b->opening=false;
    if(os64_gui_window_set_min_size(b->window,b->draw.surf.width,b->draw.surf.height))
        return OS64_UI_ERROR;
    os64_ui_set_focus(ui,&b->button[b->initial]);
    os64_ui_mark_dirty(ui,&b->root);
    return OS64_UI_OK;
}

os64_ui_status_code_t os64_ui_message_box_open(os64_ui_message_box_t **out,
    os64_ui_dispatcher_t *d,int64_t parent,const os64_ui_message_options_t *o)
{
    if(!out || !o) return OS64_UI_INVALID;
    if(*out) return OS64_UI_BUSY;
    os64_ui_status_code_t rc=ui_modal_check(d,parent);
    if(rc) return rc;
    os64_ui_t *owner=NULL;
    for(size_t i=0;i<OS64_UI_DISPATCH_WINDOWS;i++)
        if(d->entries[i].handle==parent) owner=d->entries[i].ui;
    if(owner && os64_ui_menu_active(owner->menu)) return OS64_UI_BUSY;
    os64_ui_message_box_t *b=os64_calloc(1,sizeof(*b));
    if(!b) return OS64_UI_NO_MEMORY;
    rc=configure(b,o);
    if(rc) { os64_free(b); return rc; }
    os64_gui_rect_t area;
    os64_gui_window_state_t state;
    if(os64_gui_window_get_content_rect(parent,&area) || os64_gui_window_get_state(parent,&state)) {
        os64_free(b);
        return OS64_UI_ERROR;
    }
    int width=520,height=*b->detail ? 188 : 156;
    b->dispatcher=d;
    b->link=(ui_modal_link){.parent=parent,.event=event,.user=b};
    b->window=os64_gui_window_create_content(o->title,area.x+(area.w-width)/2,
        area.y+(area.h-height)/2,width,height,
        OS64_GUI_CREATE_FIT_SCREEN | (state.flags & OS64_GUI_WINDOW_PINNED));
    if(b->window<=0) { os64_free(b); return OS64_UI_ERROR; }
    *out=b;
    if(os64_draw_ctx_init(&b->draw,b->window)) rc=OS64_UI_ERROR;
    else {
        os64_ui_init(&b->ui,&b->draw);
        rc=compose(b);
    }
    if(!rc) rc=ui_modal_add(d,b->window,&b->ui,&b->link);
    if(rc) {
        (void)os64_ui_message_box_close(out);
        return rc;
    }
    b->registered=true;
    if(owner) os64_ui_cancel_gestures(owner);
    os64_ui_paint(&b->ui);
    return OS64_UI_OK;
}

os64_ui_reply_t os64_ui_message_box_result(const os64_ui_message_box_t *b)
{
    return b ? b->result : OS64_UI_REPLY_PENDING;
}

os64_ui_status_code_t os64_ui_message_box_close(os64_ui_message_box_t **out)
{
    if(!out) return OS64_UI_INVALID;
    os64_ui_message_box_t *b=*out;
    if(!b) return OS64_UI_OK;
    if(b->dispatcher->dispatching) return OS64_UI_BUSY;
    b->closing=true;
    if(b->link.needs_drain) return OS64_UI_BUSY;
    int64_t rc=b->registered ? os64_ui_dispatcher_destroy(b->dispatcher,b->window) :
        os64_gui_window_destroy(b->window);
    if(rc<0) return OS64_UI_ERROR;
    // This private tree has no menu participant that can refuse font release.
    (void)os64_ui_font_release(&b->ui);
    os64_free(b);
    *out=NULL;
    return OS64_UI_OK;
}
