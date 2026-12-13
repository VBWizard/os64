#include "lookout.h"
#include "os64/thread.h"

typedef struct {
    int64_t win;
    os64_ui_t ui;
    os64_draw_ctx_t ctx;
    os64_ui_widget_t root;
} view_t;

enum page { CLOSED, PANEL, ARRANGE, POWER_MENU, CONFIRM_OFF, CONFIRM_REBOOT };
enum control {
    HEADING, SUMMARY, DETAIL, MOUNTS, AUDIO_LEVEL, ETHERNET, WIRELESS, DATE, NOTICE,
    ACK, PREVIOUS, NEXT, MORE, MUTE, ARRANGE_BTN, POWER_BTN, CANCEL, OFF, REBOOT, CONFIRM,
    PICK, LEFT, RIGHT, ADD, PANEL_ONLY, REMOVE, SEPARATOR, SAVE, SAMPLE, PREVIEW,
    CHECK_PIN, CHECK_SWITCH, CHECK_SOUND, VOLUME, CONTROL_COUNT
};

uint32_t critical_ink;
static view_t corner, sheet;
static os64_ui_widget_t items[CONTROL_COUNT];
static os64_ui_checkbox_t checks[3];
static os64_ui_slider_t slider;
static os64_ui_listbox_t catalog;
static os64_ui_class_t corner_class, preview_class, summary_class, detail_class;
static enum page page, requested;
static layout_t draft;
static status_t sample;
static os64_alert_ack_t displayed, pressed_ack;
static bool highlighted;
static int selection, anchor, chosen, event_index, scroll_y;
static int drag_slot = -1;
static bool preview_power, show_detail, sample_alert, pin_edited, running = true, tower_only, alarm_band;
static uint32_t screen_w, screen_h;
static int strip_right=8, strip_top=8;
static bool corner_policy_available, at_alert_corner;
static uint64_t next_sound;
static char summary[256], detail[256], audio_text[64], wired_text[300], wifi_text[128];
static char feedback[128], event_time[64];


static int min(int a,int b) { return a<b?a:b; }
static int max(int a,int b) { return a>b?a:b; }

static os64_ui_widget_t *control(int id)
{
    if (id>=CHECK_PIN && id<=CHECK_SOUND) return &checks[id-CHECK_PIN].w;
    if (id==PICK) return &catalog.w;
    if (id==VOLUME) return &slider.w;
    return &items[id];
}

static void note(const char *text)
{
    os64_strcopy(feedback,sizeof(feedback),text);
}

static bool new_window(view_t *v,const char *title,int w,int h,int x,int y,uint64_t flags)
{
    os64_memset(v,0,sizeof(*v));
    v->win=os64_gui_window_create_content(title,x,y,w,h,flags | OS64_GUI_CREATE_FIT_SCREEN);
    if (v->win<=0) return false;
    if (os64_draw_ctx_init(&v->ctx,v->win)<0) {
        os64_gui_window_destroy(v->win);
        v->win=0;
        return false;
    }
    os64_ui_init(&v->ui,&v->ctx);
    os64_ui_panel(&v->root);
    os64_ui_set_root(&v->ui,&v->root);
    v->root.bounds=(os64_gui_rect_t){0,0,v->ctx.surf.width,v->ctx.surf.height};
    return true;
}

static void destroy(view_t *v)
{
    if (v->win<=0) return;
    os64_ui_font_release(&v->ui);
    os64_gui_window_destroy(v->win);
    v->win=0;
}

static void paint_corner(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const os64_ui_theme_t *theme)
{
    (void)theme;
    strip_paint(w,ctx,&layout,&status,-1,tower_only);
}

static void paint_preview(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const os64_ui_theme_t *theme)
{
    (void)theme;
    strip_paint(w,ctx,&draft,&sample,selection,false);
}

// Use the live frame, including the editor's decorations. A panel near the
// bottom opens above the tower, with both axes constrained to the desktop.
static void sheet_position(int width,int height,int *x,int *y)
{
    os64_gui_window_state_t tower;
    if (os64_gui_window_get_state(corner.win,&tower)<0) {
        *x=max(0,(int)screen_w-width-8);
        *y=strip_height(&corner.ui)+10;
        return;
    }
    int below=tower.y+(int)tower.height+2;
    int above=tower.y-height-2;
    bool prefer_above=below+height>(int)screen_h && tower.y>(int)screen_h-below;
    *x=max(0,min(tower.x+(int)tower.width-width,(int)screen_w-width));
    *y=max(0,min(prefer_above?above:below,(int)screen_h-height));
}

static void place_sheet(void)
{
    os64_gui_window_state_t st;
    if (sheet.win<=0 || os64_gui_window_get_state(sheet.win,&st)<0) return;
    int x,y;
    sheet_position(st.width,st.height,&x,&y);
    int right=max(0,(int)screen_w-x-(int)st.width);
    os64_gui_corner_place(sheet.win,OS64_GUI_CORNER_SKIP_SWITCHER,right,y);
}

static void refresh_corner(void)
{
    unsigned flags=layout.switcher ? 0 : OS64_GUI_CORNER_SKIP_SWITCHER;
    if (alarm_band) flags |= OS64_GUI_CORNER_ATTENTION;
    os64_gui_window_state_t st;
    if (os64_gui_window_get_state(corner.win,&st)<0) return;
    int right=max(0,min((int)screen_w,(int)screen_w-st.x-(int)st.width));
    int top=max(0,min((int)screen_h,st.y));
    if (!at_alert_corner) {
        strip_right=right;
        strip_top=top;
    }
    // The WM grants the attention band at the top right. Keep the user's
    // normal placement for the strip and panel when the alarm is opened.
    at_alert_corner=alarm_band;
    int width=strip_width(&corner.ui,&layout,status.pending,false);
    int height=strip_height(&corner.ui);
    tower_only=alarm_band && (os64_gui_corner_place(corner.win,flags,8,8)==1 ||
               width>OS64_GUI_ATTENTION_MAX_WIDTH || height>OS64_GUI_ATTENTION_MAX_HEIGHT);
    if (tower_only) {
        width=min(strip_width(&corner.ui,&layout,status.pending,true),OS64_GUI_ATTENTION_MAX_WIDTH);
        height=min(height,OS64_GUI_ATTENTION_MAX_HEIGHT);
    }
    width=min(width,(int)screen_w);
    height=min(height,(int)screen_h);
    if ((int)corner.ctx.surf.width!=width || (int)corner.ctx.surf.height!=height) {
        if (os64_gui_window_set_content_size(corner.win,width,height)==0)
            os64_draw_ctx_refresh(&corner.ctx);
    }
    corner.root.bounds=(os64_gui_rect_t){0,0,corner.ctx.surf.width,corner.ctx.surf.height};
    int placed_top=at_alert_corner?8:min(strip_top,max(0,(int)screen_h-height));
    corner_policy_available=os64_gui_corner_place(corner.win,flags,at_alert_corner?8:strip_right,placed_top)>=0;
    os64_ui_mark_dirty(&corner.ui,&corner.root);
}

static void remove_slot(int pos)
{
    size_t n=os64_strlen(draft.order);
    if (pos<0 || (size_t)pos>=n) return;
    os64_memmove(draft.order+pos,draft.order+pos+1,n-(size_t)pos);
}

static bool insert_slot(int pos,char key)
{
    int n=(int)os64_strlen(draft.order);
    if (n==LOOKOUT_SLOTS) { note("Corner is full"); return false; }
    pos=max(0,min(pos,n));
    char *tower=os64_strchr(draft.order,'T');
    if (key!='|' && key!='T' && tower && pos<=tower-draft.order)
        pos=(int)(tower-draft.order)+1;
    os64_memmove(draft.order+pos+1,draft.order+pos,(size_t)(n-pos+1));
    draft.order[pos]=key;
    selection=pos;
    anchor=pos;
    chosen=module_from_key(key);
    return true;
}

static void move_slot(int from,int to)
{
    if (from<0 || to<0 || to>=(int)os64_strlen(draft.order)) return;
    char key=draft.order[from];
    char *tower=os64_strchr(draft.order,'T');
    // The tower is the first status module. Dividers can flank either end.
    if (key=='T') {
        for (int i=min(from,to); i<=max(from,to); ++i)
            if (i!=from && draft.order[i]!='|') return;
    } else if (key!='|' && tower && to<=tower-draft.order) return;
    remove_slot(from);
    insert_slot(to,key);
}

static void set_enabled(int mod,bool enabled)
{
    char key=modules[mod].key;
    char *p=os64_strchr(draft.enabled,key);
    if (enabled && !p) {
        size_t n=os64_strlen(draft.enabled);
        draft.enabled[n]=key; draft.enabled[n+1]=0;
    } else if (!enabled && p) os64_memmove(p,p+1,os64_strlen(p));
}

static const char *catalog_label(size_t index,void *user)
{
    (void)user;
    static char names[MODULE_COUNT][48];
    if (index==DIVIDER) return "Separator";
    const module_info_t *mod=&modules[index];
    const char *state=!module_enabled(&draft,index) ? " (available)" :
                      !os64_strchr(draft.order,mod->key) ? " (panel)" : "";
    os64_snprintf(names[index],sizeof(names[index]),"%s%s",mod->name,state);
    return names[index];
}

static void pick_module(os64_ui_listbox_t *list,void *user)
{
    (void)user;
    if (list->selected<0) return;
    chosen=list->selected;
    char *slot=os64_strchr(draft.order,chosen==DIVIDER?'|':modules[chosen].key);
    selection=slot ? (int)(slot-draft.order) : -1;
}

static int insertion(void)
{
    if (anchor>=0) return anchor+1;
    char *clock=os64_strchr(draft.order,'C');
    return clock?(int)(clock-draft.order):(int)os64_strlen(draft.order);
}

static void checkbox(os64_ui_checkbox_t *box,void *user)
{
    int id=(int)(intptr_t)user;
    if (id==CHECK_PIN) { draft.pinned=box->checked; pin_edited=true; }
    if (id==CHECK_SWITCH) draft.switcher=box->checked;
    if (id==CHECK_SOUND) draft.sounds=box->checked;
}

static void volume(os64_ui_slider_t *s,void *user)
{
    (void)user;
    if (page==ARRANGE) { sample.volume=s->value; return; }
    char value[12];
    int len=os64_snprintf(value,sizeof(value),"%d",s->value);
    if (lookout_write("/dev/volume",value,len)) status.volume=s->value;
    else note("Could not change volume");
}

static void acknowledge(void)
{
    if (!displayed.id || pressed_ack.id!=displayed.id || pressed_ack.expired!=displayed.expired) return;
    if (!lookout_write("/dev/alertack",&displayed,sizeof(displayed))) note("Alert changed; review again");
    lookout_refresh(page==PANEL);
    if (!status.pending) next_sound=0;
    event_index=0;
    show_detail=false;
}

static void button(os64_ui_widget_t *w,void *user)
{
    (void)w;
    int id=(int)(intptr_t)user;
    switch (id) {
    case ACK:
        if (page==PANEL) acknowledge();
        if (page==ARRANGE) { sample.pending=0; sample_alert=false; }
        break;
    case PREVIOUS: if (event_index>0) --event_index; show_detail=false; break;
    case NEXT: ++event_index; show_detail=false; break;
    case MORE: show_detail=!show_detail; break;
    case MUTE:
        if (page==ARRANGE) { sample.volume=sample.volume ? 0 : 40; break; }
        if (!lookout_write("/dev/volume",status.volume ? "mute" : "unmute",status.volume ? 4 : 6))
            note("Could not change mute");
        lookout_refresh(page==PANEL);
        break;
    case ARRANGE_BTN: requested=ARRANGE; break;
    case POWER_BTN:
        if (page==ARRANGE) preview_power=!preview_power;
        else requested=POWER_MENU;
        break;
    case OFF: if (page==ARRANGE) preview_power=false; else requested=CONFIRM_OFF; break;
    case REBOOT: if (page==ARRANGE) preview_power=false; else requested=CONFIRM_REBOOT; break;
    case CONFIRM:
        if (page==CONFIRM_OFF || page==CONFIRM_REBOOT)
            os64_shutdown(page==CONFIRM_OFF ? OS64_SHUTDOWN_POWEROFF : OS64_SHUTDOWN_REBOOT);
        break;
    case CANCEL: requested=page==PANEL ? CLOSED : PANEL; break;

    case LEFT: move_slot(selection,selection-1); break;
    case RIGHT: move_slot(selection,selection+1); break;
    case SEPARATOR: insert_slot(insertion(),'|'); break;
    case ADD:
        if (chosen==DIVIDER) { insert_slot(insertion(),'|'); break; }
        if (modules[chosen].compact && !os64_strchr(draft.order,modules[chosen].key))
            if (!insert_slot(insertion(),modules[chosen].key)) break;
        set_enabled(chosen,true);
        break;
    case PANEL_ONLY:
    case REMOVE:
        if (chosen==TOWER && id==PANEL_ONLY) break;
        if (chosen!=DIVIDER) set_enabled(chosen,id==PANEL_ONLY);
        if (selection>=0 && chosen!=TOWER) remove_slot(selection);
        anchor=selection=-1;
        break;
    case SAMPLE: sample_alert=!sample_alert; sample.pending=sample_alert; break;
    case SAVE: {
        os64_gui_window_state_t st;
        if (os64_gui_window_get_state(corner.win,&st)<0) { note("Could not read window pin"); break; }
        bool old_pin=(st.flags & OS64_GUI_WINDOW_PINNED)!=0;
        if (!pin_edited) draft.pinned=old_pin;
        if (draft.pinned!=old_pin && os64_gui_window_set_pinned(corner.win,draft.pinned)<0) {
            note("Window manager refused the pin"); break;
        }
        if (!lookout_save(&draft)) {
            if (draft.pinned!=old_pin) os64_gui_window_set_pinned(corner.win,old_pin);
            note("Could not save lookout.conf"); break;
        }
        layout=draft; lookout_refresh(page==PANEL); requested=PANEL;
        break;
    }
    }
}

static const char *const captions[CONTROL_COUNT] = {
    [ACK]="Acknowledge", [PREVIOUS]="Previous", [NEXT]="Next", [MORE]="Details",
    [MUTE]="Mute", [ARRANGE_BTN]="Arrange Lookout...", [POWER_BTN]="Power...",
    [CANCEL]="Cancel", [OFF]="Shut down...", [REBOOT]="Restart...", [CONFIRM]="Confirm",
    [PICK]="Choose module", [LEFT]="Move left", [RIGHT]="Move right",
    [ADD]="Add", [PANEL_ONLY]="Panel only", [REMOVE]="Remove", [SEPARATOR]="Add separator",
    [SAVE]="Save layout", [SAMPLE]="Critical alert", [CHECK_PIN]="Stay on top",
    [CHECK_SWITCH]="Show in Alt+Tab", [CHECK_SOUND]="Alert sounds"
};

// Lay out the diagnostic by word, retaining UTF-8 code points when a long
// mount name must break within a word. Paint and measurement share each cut.
static int wrapped_lines(os64_ui_widget_t *w, os64_draw_ctx_t *ctx,int width,int inset,int top)
{
    const char *start=w->text;
    int height=os64_ui_font_row_height(&sheet.ui,OS64_FONT_ROLE_UI), lines=0;
    while (start && *start) {
        const char *end=start, *word=NULL;
        while (*end) {
            const char *next=end+1;
            while (((unsigned char)*next & 0xc0)==0x80) ++next;
            int32_t pixels=0;
            os64_ui_text_measure(&sheet.ui,OS64_FONT_ROLE_UI,start,next-start,&pixels);
            if (pixels>width && end!=start) {
                if (word && word>start) end=word;
                break;
            }
            if (*end==' ') word=end;
            end=next;
        }
        if (ctx)
            os64_ui_draw_text(&sheet.ui,NULL,OS64_FONT_ROLE_UI,&ctx->surf,w->bounds,
                              w->bounds.x+inset,w->bounds.y+top+lines*height,start,end-start,
                              sheet.ui.theme.label_fg,sheet.ui.theme.panel_bg);
        ++lines;
        start=end;
        while (*start==' ') ++start;
    }
    return lines*height;
}

static void paint_detail(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const os64_ui_theme_t *t)
{
    os64_draw_fill_rect(&ctx->surf,w->bounds,t->panel_bg);
    wrapped_lines(w,ctx,w->bounds.w,0,0);
}

static void paint_summary(os64_ui_widget_t *w,os64_draw_ctx_t *ctx,const os64_ui_theme_t *t)
{
    os64_draw_fill_rect(&ctx->surf,w->bounds,t->panel_bg);
    if (highlighted)
        os64_draw_round_rect(&ctx->surf,w->bounds,t->control_radius,critical_ink,critical_ink);
    wrapped_lines(w,ctx,max(1,w->bounds.w-12),6,4);
}

static void build_controls(void)
{
    os64_memset(items,0,sizeof(items));
    for (int i=0;i<CONTROL_COUNT;++i) {
        os64_ui_widget_t *w=control(i);
        if (i==PREVIEW) {
            os64_ui_panel(w); preview_class=*w->cls; preview_class.paint=paint_preview;
            w->cls=&preview_class;
        } else if (i==PICK) {
            os64_ui_listbox(&catalog,MODULE_COUNT+1,catalog_label,pick_module,NULL);
        } else if (i==VOLUME) {
            os64_ui_slider(&slider,0,100,1,40,volume,NULL);
        } else if (i>=CHECK_PIN && i<=CHECK_SOUND) {
            os64_ui_checkbox(&checks[i-CHECK_PIN],captions[i],false,checkbox,(void *)(intptr_t)i);
        } else if (i<ACK) {
            os64_ui_label(w,"");
            if (i==DETAIL) { detail_class=*w->cls; detail_class.paint=paint_detail; w->cls=&detail_class; }
            if (i==SUMMARY) { summary_class=*w->cls; summary_class.paint=paint_summary; w->cls=&summary_class; }
        }
        else os64_ui_button(w,captions[i],button,(void *)(intptr_t)i);
        w->hidden=true;
        os64_ui_add_child(&sheet.root,w);
    }
}

static int row, pad, sheet_bottom;
static bool visible[CONTROL_COUNT];

static void place(int id,int x,int y,int width,int height,const char *text)
{
    os64_ui_widget_t *w=control(id);
    visible[id]=true;
    w->bounds=(os64_gui_rect_t){x,y-scroll_y,max(1,width),height};
    if (text) w->text=text;
    sheet_bottom=max(sheet_bottom,y+height+pad);
}

static void full(int id,int *y,int x,int width,const char *text)
{
    int height=row;
    if (id==SUMMARY && text) {
        control(id)->text=text;
        height=max(row,wrapped_lines(control(id),NULL,max(1,width-12),6,4)+8);
    }
    place(id,x,*y,width,height,text);
    *y+=height+pad;
}

static void pair(int first,int second,int *y,int x,int width)
{
    int half=(width-pad)/2;
    place(first,x,*y,half,row,NULL);
    place(second,x+half+pad,*y,width-half-pad,row,NULL);
    *y+=row+pad;
}

static void event_card(int *y,int x,int width,bool preview)
{
    highlighted=preview;
    displayed=(os64_alert_ack_t){0};
    size_t count=status.history.count;
    bool expired=status.history.expired_through!=0;
    int entries=(int)count+(expired?1:0);
    if (preview) {
        full(SUMMARY,y,x,width,"Root filesystem became read-only");
        full(DETAIL,y,x,width,"07:52   ext2 on /");
        full(ACK,y,x,width,"Acknowledge");
        return;
    }
    if (!status.alerts_available && !entries) {
        full(SUMMARY,y,x,width,corner_policy_available ? "Alert history unavailable" :
             "Boot the Lookout kernel to enable alerts, Mute and the Alt+Tab setting.");
        return;
    }
    if (!status.alerts_available) full(NOTICE,y,x,width,"Alert history unavailable");
    if (!entries) { full(SUMMARY,y,x,width,"No recent errors"); return; }
    event_index=min(max(0,event_index),entries-1);
    // Outstanding entries lead the list, preserving recency within each group.
    int order[OS64_ALERT_CAPACITY+1], used=0;
    for (int read=0;read<2;++read) {
        for (size_t i=0;i<count;++i)
            if ((int)status.history.entries[i].acknowledged==read) order[used++]=(int)i;
        if (expired && (status.history.expired_pending==0)==(bool)read) order[used++]=-1;
    }
    int pos=order[event_index];
    if (pos<0) {
        full(SUMMARY,y,x,width,"Earlier errors expired");
        if (status.history.expired_pending)
            displayed=(os64_alert_ack_t){status.history.expired_through,1};
    } else {
        os64_storage_alert_t *e=&status.history.entries[pos];
        os64_date_t date;
        if (e->epoch && os64_localtime(e->epoch,&date)==0)
            os64_snprintf(event_time,sizeof(event_time),"%02d:%02d   Storage",date.hour,date.minute);
        else os64_snprintf(event_time,sizeof(event_time),"+%lu s   Storage",e->uptime_seconds);
        full(HEADING,y,x,width,event_time);
        os64_snprintf(summary,sizeof(summary),"%s became read-only",
                      os64_streq(e->mount,"/")?"Root filesystem":e->mount);
        full(SUMMARY,y,x,width,summary);
        if (show_detail) {
            os64_strcopy(detail,sizeof(detail),e->detail);
            for (char *p=detail;*p;++p) if ((unsigned char)*p<32) *p=' ';
            control(DETAIL)->text=detail;
            int h=wrapped_lines(control(DETAIL),NULL,width,0,0);
            place(DETAIL,x,*y,width,h,detail);
            *y+=h+pad;
        }
        full(MORE,y,x,width,show_detail?"Hide details":"Details");
        if (!e->acknowledged) displayed=(os64_alert_ack_t){e->id,0};
    }
    highlighted=displayed.id!=0;
    if (displayed.id) full(ACK,y,x,width,"Acknowledge");
    if (entries>1) pair(PREVIOUS,NEXT,y,x,width);
}

void alerts_section(int *y,int x,int width,const status_t *s)
{
    if (page==ARRANGE && !sample_alert) return;
    event_card(y,x,width,page==ARRANGE);
    if (s->readonly[0]) full(MOUNTS,y,x,width,s->readonly);
}

void audio_section(int *y,int x,int width,const status_t *s)
{
    if (s->volume<0) { full(AUDIO_LEVEL,y,x,width,"Audio unavailable"); return; }
    os64_snprintf(audio_text,sizeof(audio_text),"Audio   %d%%",s->volume);
    full(AUDIO_LEVEL,y,x,width,audio_text);
    slider.value=s->volume;
    control(MUTE)->text=s->volume?"Mute":"Unmute";
    int bw=min(width/2,max(row*3,80));
    place(VOLUME,x,*y,width-bw-pad,row,NULL);
    place(MUTE,x+width-bw,*y,bw,row,NULL);
    *y+=row+pad;
}

void wired_section(int *y,int x,int width,const status_t *s)
{
    os64_snprintf(wired_text,sizeof(wired_text),"Ethernet   %s",s->ethernet);
    full(ETHERNET,y,x,width,wired_text);
}

void wifi_section(int *y,int x,int width,const status_t *s)
{
    os64_snprintf(wifi_text,sizeof(wifi_text),"Wi-Fi   %s",s->wifi);
    full(WIRELESS,y,x,width,wifi_text);
}

void clock_section(int *y,int x,int width,const status_t *s)
{
    full(DATE,y,x,width,s->date);
}

void power_section(int *y,int x,int width,const status_t *s)
{
    (void)s;
    if (page==ARRANGE) {
        full(POWER_BTN,y,x,width,preview_power?"Close power preview":"Power...");
        if (preview_power) pair(REBOOT,OFF,y,x,width);
    } else pair(ARRANGE_BTN,POWER_BTN,y,x,width);
}

static void module_rows(int *y,int x,int width,const layout_t *cfg,const status_t *s)
{
    // Errors lead, volume stays within reach, and power shares the footer.
    if (module_enabled(cfg,TOWER)) modules[TOWER].section(y,x,width,s);
    if (module_enabled(cfg,AUDIO)) modules[AUDIO].section(y,x,width,s);
    for (int i=0;i<MODULE_COUNT;++i)
        if (i!=TOWER && i!=AUDIO && i!=POWER && module_enabled(cfg,i))
            modules[i].section(y,x,width,s);
    if (module_enabled(cfg,POWER)) modules[POWER].section(y,x,width,s);
    else if (page==PANEL) full(ARRANGE_BTN,y,x,width,NULL);
}

static void editor(int width)
{
    sample.pending=sample_alert && module_enabled(&draft,TOWER);
    int left=min(width/2-2*pad,max(170,row*8));
    int right=left+2*pad, rw=width-right-pad, y=pad;
    int list_h=(os64_ui_font_row_height(&sheet.ui,OS64_FONT_ROLE_UI)+8)*(MODULE_COUNT+1)+4;
    place(PICK,pad,y,left,list_h,NULL);
    if (catalog.selected!=chosen) os64_ui_listbox_set(&sheet.ui,&catalog,MODULE_COUNT+1,chosen);
    y+=list_h+pad;
    pair(LEFT,RIGHT,&y,pad,left);
    pair(ADD,REMOVE,&y,pad,left);
    full(PANEL_ONLY,&y,pad,left,"Panel only");
    full(SEPARATOR,&y,pad,left,"Add separator");
    full(CHECK_PIN,&y,pad,left,NULL);
    full(CHECK_SWITCH,&y,pad,left,NULL);
    full(CHECK_SOUND,&y,pad,left,NULL);
    checks[0].checked=draft.pinned; checks[1].checked=draft.switcher; checks[2].checked=draft.sounds;
    int ry=pad;
    full(SAMPLE,&ry,right,rw,sample_alert?"Preview: critical alert":"Preview: quiet");
    int sw=min(rw,strip_width(&sheet.ui,&draft,sample.pending,false));
    int sh=strip_height(&sheet.ui);
    place(PREVIEW,right+rw-sw,ry,sw,sh,NULL);
    ry+=sh+pad;
    module_rows(&ry,right,rw,&draft,&sample);
    y=max(y,ry)+pad;
    if (feedback[0]) full(NOTICE,&y,pad,width-2*pad,feedback);
    pair(CANCEL,SAVE,&y,pad,width-2*pad);
}

static void sheet_layout(void)
{
    if (!sheet.win) return;
    int width=(int)sheet.ctx.surf.width, height=(int)sheet.ctx.surf.height;
    sheet.root.bounds=(os64_gui_rect_t){0,0,width,height};
    os64_memset(visible,0,sizeof(visible));
    row=max(24,os64_ui_font_row_height(&sheet.ui,OS64_FONT_ROLE_UI)+8);
    pad=max(4,sheet.ui.theme.pad);
    sheet_bottom=0;
    int y=pad, inner=width-2*pad;
    if (page==ARRANGE) editor(width);
    else if (page==PANEL) {
        module_rows(&y,pad,inner,&layout,&status);
        if (feedback[0]) full(NOTICE,&y,pad,inner,feedback);
    } else if (page==POWER_MENU) {
        full(HEADING,&y,pad,inner,"Power");
        pair(REBOOT,OFF,&y,pad,inner);
        full(CANCEL,&y,pad,inner,"Cancel");
    } else {
        bool reboot=page==CONFIRM_REBOOT;
        full(HEADING,&y,pad,inner,reboot?"Restart Os64?":"Shut down Os64?");
        control(CONFIRM)->text=reboot?"Restart":"Shut down";
        pair(CANCEL,CONFIRM,&y,pad,inner);
    }
    if (page!=ARRANGE) {
        int max_height=(int)screen_h-strip_height(&corner.ui)-24;
        int wanted=min(max_height,sheet_bottom);
        if (height!=wanted && wanted>0 && os64_gui_window_set_content_size(sheet.win,width,wanted)==0) {
            os64_draw_ctx_refresh(&sheet.ctx);
            height=sheet.ctx.surf.height;
            sheet.root.bounds.h=height;
            place_sheet();
        }
    }
    int limit=max(0,sheet_bottom-height);
    if (scroll_y>limit) { scroll_y=limit; sheet_layout(); return; }
    for (int i=0;i<CONTROL_COUNT;++i) {
        os64_ui_widget_t *w=control(i);
        if (w->hidden==visible[i]) os64_ui_set_hidden(&sheet.ui,w,!visible[i]);
    }
    os64_ui_mark_dirty(&sheet.ui,&sheet.root);
}

typedef struct { int width, height; } sheet_size_t;

// The editor grows its rows and scrolls when the screen is shorter than the
// layout. Stage the catalog viewport so libui prepares its candidate row runs.
static os64_font_status_t plan_sheet_font(os64_ui_t *ui,void *user,void **out)
{
    sheet_size_t *size=user;
    int scale=strip_height(ui);
    int width=page==ARRANGE ? max(590,scale*16) : max(330,scale*10);
    int height=page==ARRANGE ? max(510,scale*16) : (int)sheet.ctx.surf.height;
    size->width=min(width,(int)screen_w-8);
    size->height=min(height,(int)screen_h-scale-24);
    if (size->height<scale || size->width<scale) return OS64_FONT_LIMIT;
    os64_ui_widget_stage_bounds(&sheet.root,(os64_gui_rect_t){0,0,size->width,size->height});
    if (page==ARRANGE) {
        os64_gui_rect_t box=catalog.w.bounds;
        box.h=(os64_ui_font_row_height(ui,OS64_FONT_ROLE_UI)+8)*(MODULE_COUNT+1)+4;
        os64_ui_widget_stage_bounds(&catalog.w,box);
    }
    *out=size;
    return OS64_FONT_OK;
}

static void apply_sheet_font(os64_ui_t *ui,void *user,void *plan)
{
    (void)ui; (void)user;
    sheet_size_t *size=plan;
    if (os64_gui_window_set_content_size(sheet.win,size->width,size->height)==0)
        os64_draw_ctx_refresh(&sheet.ctx);
    place_sheet();
    sheet_layout();
}

static void discard_sheet_font(os64_ui_t *ui,void *user,void *plan)
{
    (void)ui; (void)user; (void)plan;
}

static void open_page(enum page target)
{
    if (target==CLOSED && sheet.win>0)
        os64_gui_corner_place(sheet.win,OS64_GUI_CORNER_RETURN_FOCUS,0,0);
    destroy(&sheet);
    page=requested=target;
    feedback[0]=0; scroll_y=0; drag_slot=-1;
    if (page==CLOSED) return;
    if (page==PANEL) lookout_refresh(true);
    int scale=strip_height(&corner.ui);
    int width=page==ARRANGE?max(590,scale*16):max(330,scale*10);
    int height=page==ARRANGE?max(510,scale*16):page==PANEL?max(320,scale*11):scale*4;
    width=min(width,(int)screen_w-8);
    height=min(height,(int)screen_h-scale-24);
    int x,y;
    sheet_position(width,height,&x,&y);
    bool framed=page==ARRANGE;
    uint64_t flags=framed?0:OS64_GUI_WINDOW_NO_DECORATIONS;
    if (!new_window(&sheet,framed?"Arrange Lookout":"Lookout",width,height,
                    x,y,flags)) {
        page=requested=CLOSED;
        os64_complain("lookout: could not open panel");
        return;
    }
    if (framed) {
        draft=layout; chosen=AUDIO; selection=-1;
        char *audio=os64_strchr(draft.order,'A');
        if (audio) selection=(int)(audio-draft.order);
        anchor=selection;
        pin_edited=false; sample_alert=false; preview_power=false;
        sample=(status_t){.clock="07:52",.date="December 1",.ethernet="Link up",
                          .wifi="Disconnected",.volume=40,.link=true};
    }
    build_controls();
    static sheet_size_t font_size;
    os64_ui_font_planner(&sheet.ui,plan_sheet_font,apply_sheet_font,discard_sheet_font,&font_size);
    os64_ui_font_follow(&sheet.ui);
    place_sheet();
    sheet_layout();
    if (page==CONFIRM_OFF || page==CONFIRM_REBOOT)
        os64_ui_set_focus(&sheet.ui,control(CANCEL));
}

static void tick(void)
{
    static bool painted;
    static status_t previous;
    previous=status;
    uint64_t old=status.pending;
    lookout_refresh(page==PANEL);
    uint64_t now=os64_micros();
    if (!status.pending) next_sound=0;
    else if (!old || !next_sound || now>=next_sound) {
        if (layout.sounds) lookout_write("/dev/audioctl","chime",5);
        next_sound=now+60000000;
    }
    alarm_band=status.pending && page==CLOSED;
    bool changed=os64_memcmp(&previous,&status,sizeof(status))!=0;
    if (!painted || changed || alarm_band) refresh_corner();
    painted=true;
    if (changed && sheet.win && page==PANEL) sheet_layout();
}

static int64_t ticker(void *arg)
{
    int64_t handle=(intptr_t)arg;
    for (;;) {
        os64_sleep(2000);
        if (os64_gui_event_ring(handle,1)<0) return 0;
    }
}

static bool enter_key(const os64_gui_event_t *ev)
{
    return ev->type==OS64_GUI_EVENT_KEY_DOWN && (ev->key.ascii=='\r' || ev->key.ascii=='\n');
}

static void corner_event(const os64_gui_event_t *ev)
{
    if (ev->type==OS64_GUI_EVENT_WINDOW_CLOSE) running=false;
    else if (ev->type==OS64_GUI_EVENT_DOORBELL) tick();
    else if (ev->type==OS64_GUI_EVENT_ACTIVATE) {
        if (sheet.win) os64_gui_window_focus(sheet.win);
        else requested=PANEL;
    } else if (enter_key(ev) || (ev->type==OS64_GUI_EVENT_MOUSE_BUTTON_DOWN &&
                                 ev->mouse.button==OS64_GUI_MOUSE_LEFT)) {
        requested=page==CLOSED?PANEL:CLOSED;
    } else if (ev->type==OS64_GUI_EVENT_WINDOW_PLACEMENT) {
        place_sheet();
    } else if (ev->type==OS64_GUI_EVENT_WINDOW_PIN_CHANGED) {
        os64_gui_window_state_t st;
        if (os64_gui_window_get_state(corner.win,&st)==0) {
            layout.pinned=(st.flags & OS64_GUI_WINDOW_PINNED)!=0;
            if (!pin_edited) draft.pinned=layout.pinned;
        }
        if (page==ARRANGE) sheet_layout();
    } else {
        os64_ui_dispatch(&corner.ui,ev);
        if (ev->type==OS64_GUI_EVENT_APPEARANCE) critical_ink=os64_ui_alert_color();
        if (ev->type==OS64_GUI_EVENT_APPEARANCE || ev->type==OS64_GUI_EVENT_WINDOW_RESIZE) {
            refresh_corner();
            place_sheet();
        }
    }
}

static void sheet_event(const os64_gui_event_t *ev)
{
    if (ev->type==OS64_GUI_EVENT_WINDOW_CLOSE ||
        (ev->type==OS64_GUI_EVENT_KEY_DOWN && ev->key.ascii==27)) {
        requested=page==PANEL?CLOSED:PANEL;
        return;
    }
    if (page!=ARRANGE && ev->type==OS64_GUI_EVENT_WINDOW_FOCUS && !ev->focus.gained &&
        ev->focus.other_handle!=corner.win) { requested=CLOSED; return; }
    if (ev->type==OS64_GUI_EVENT_MOUSE_WHEEL) {
        scroll_y=max(0,min(max(0,sheet_bottom-(int)sheet.ctx.surf.height),scroll_y-ev->mouse.dy*row));
        sheet_layout();
        return;
    }
    if (page==ARRANGE && (ev->type==OS64_GUI_EVENT_MOUSE_BUTTON_DOWN ||
                          ev->type==OS64_GUI_EVENT_MOUSE_BUTTON_UP) && ev->mouse.button==OS64_GUI_MOUSE_LEFT) {
        os64_gui_rect_t r=control(PREVIEW)->bounds;
        int pos=-1;
        if (ev->mouse.y>=r.y && ev->mouse.y<r.y+r.h)
            pos=strip_slot_at(&sheet.ui,&draft,ev->mouse.x-r.x,sample.pending);
        if (ev->type==OS64_GUI_EVENT_MOUSE_BUTTON_DOWN && pos>=0) {
            drag_slot=anchor=selection=pos; chosen=module_from_key(draft.order[pos]);
            sheet_layout(); return;
        }
        if (ev->type==OS64_GUI_EVENT_MOUSE_BUTTON_UP && drag_slot>=0) {
            if (pos>=0 && pos!=drag_slot) move_slot(drag_slot,pos);
            drag_slot=-1; sheet_layout(); return;
        }
    }
    if (ev->type==OS64_GUI_EVENT_MOUSE_BUTTON_DOWN || ev->type==OS64_GUI_EVENT_KEY_DOWN)
        pressed_ack=displayed;
    os64_ui_dispatch(&sheet.ui,ev);
    if (ev->type==OS64_GUI_EVENT_WINDOW_RESIZE) os64_draw_ctx_refresh(&sheet.ctx);
    if (ev->type==OS64_GUI_EVENT_KEY_DOWN && sheet.ui.focus) {
        os64_gui_rect_t r=sheet.ui.focus->bounds;
        if (r.y<0) scroll_y=max(0,scroll_y+r.y-pad);
        else if (r.y+r.h>(int)sheet.ctx.surf.height)
            scroll_y+=r.y+r.h-(int)sheet.ctx.surf.height+pad;
    }
    if (ev->type!=OS64_GUI_EVENT_MOUSE_MOVE || sheet.ui.grab) sheet_layout();
}

int main(void)
{
    lookout_load();
    critical_ink=os64_ui_alert_color();
    if (os64_gui_screen_info(&screen_w,&screen_h)<0) return 1;
    if (!new_window(&corner,"Lookout",180,32,(int)screen_w-188,8,
        OS64_GUI_WINDOW_NO_DECORATIONS|OS64_GUI_WINDOW_START_UNFOCUSED|OS64_GUI_CREATE_PRIMARY)) {
        if (corner.win==OS64_GUI_ERR_BUSY) return 0;
        os64_complain("lookout: could not create corner"); return 1;
    }
    corner_class=*corner.root.cls; corner_class.paint=paint_corner; corner.root.cls=&corner_class;
    os64_ui_font_follow(&corner.ui);
    os64_gui_window_set_pinned(corner.win,layout.pinned);
    tick();
    if (os64_thread_named(ticker,(void *)(intptr_t)corner.win,"lookout-clock")<0) {
        os64_complain("lookout: could not start status updates"); destroy(&corner); return 1;
    }
    while (running) {
        os64_ui_paint(&corner.ui);
        if (sheet.win) os64_ui_paint(&sheet.ui);
        int64_t handle=0;
        if (os64_gui_event_wait_any(&handle)<0) break;
        os64_gui_event_t ev;
        if (os64_gui_event_poll(handle,&ev)!=1) continue;
        if (handle==corner.win) corner_event(&ev);
        else if (handle==sheet.win) sheet_event(&ev);
        if (requested!=page) {
            open_page(requested);
            alarm_band=status.pending && page==CLOSED; refresh_corner();
            place_sheet();
        }
    }
    destroy(&sheet);
    destroy(&corner);
    return 0;
}
