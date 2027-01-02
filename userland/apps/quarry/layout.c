#include "layout.h"

static int larger(int a, int b) { return a > b ? a : b; }
static int smaller(int a, int b) { return a < b ? a : b; }

enum { inset = 8, gap = 6 };

static int needed(const q_metrics *m, const int *row, int n)
{
    int width = (n-1)*gap;
    for (int i = 0; i < n; ++i) width += m->button[row[i]];
    return width;
}

// Share spare room evenly. In a narrow window shorten captions proportionally
// so the controls stay separate and clickable even below their preferred size.
static void buttons(const q_metrics *m, os64_gui_rect_t *b, const int *row, int n,
                    int x, int y, int width, int bh)
{
    int left = width - (n-1)*gap, want = needed(m,row,n) - (n-1)*gap;
    for (int i = 0; i < n; ++i) {
        int natural = m->button[row[i]];
        int bw = left >= want ? natural + (left-want)/(n-i) : left*natural/want;
        b[row[i]] = (os64_gui_rect_t){x, y, bw, bh};
        left -= bw;
        want -= natural;
        x += bw + gap;
    }
}

// Keep the leading field flexible and the trailing buttons at natural width
// while there is room. Hidden actions stay laid out for the next state change.
static void strip(const q_metrics *m, os64_gui_rect_t *b, int field, const int *row, int n,
                  int x, int y, int width, int bh, int hidden)
{
    int space = smaller(width - gap - 48, needed(m,row,n));
    buttons(m,b,row,n,x+width-space,y,space,bh);
    int end = hidden == n ? x+width : b[row[hidden]].x-gap;
    b[field] = (os64_gui_rect_t){x, y, end-x, bh};
}

static const int toolbar[] = {OPEN_DB,RECENT_DBS,NEW_DB,DISCONNECT,OPEN_SQL,SAVE_SQL,BEGIN,COMMIT,ROLLBACK};
static const int actions[] = {PIN,REMOVE,NEWER,OLDER};
static const int history[] = {HISTORY_MENU,RECALL}, find[] = {FIND,CLEAR};
static const int run[] = {PAD,RUN,STOP}, choices[] = {DISCARD,KEEP};

static int sidebar(const q_metrics *m)
{
    return larger(244, larger(needed(m,actions,4), m->history+gap+needed(m,history,2)));
}

void q_minimum(const q_metrics *m, int *width, int *height)
{
    int tools = larger(needed(m,toolbar,5), needed(m,toolbar+5,4));
    int side = sidebar(m);
    int sql = needed(m,run,3)+gap+larger(48,m->sql);
    int content = larger(tools, larger((side*100+42)/43, side+gap+sql));
    *width = larger(760, content+2*inset);

    // At the narrowest size allow two toolbar rows, one item in each list,
    // one SQL line and a grid header plus one row, including both scrollbars.
    int lists = 8*m->control+9*gap+2*(m->line+12);
    int work = 6*m->control+7*gap+3*m->document+30+2*m->bar;
    *height = larger(430, larger(lists,work)+2*inset);
}

void q_arrange(const q_metrics *m, int w, int h, bool pad, bool confirm,
               os64_gui_rect_t b[PANE_COUNT])
{
    int width = w-2*inset;
    bool wrap = needed(m,toolbar,9) > width;
    int rows = wrap ? 8 : 7; // toolbar, banner, schema, two history strips, actions, status
    int list = m->line+12;
    int free_h = h-2*inset-(rows+1)*gap;
    int bh = smaller(m->control, larger(24,(free_h-2*list)/rows));
    int side = smaller(larger(w/4,sidebar(m)), width*43/100);
    int right = inset+side+gap, rw = width-side-gap;

    int y = inset;
    if (wrap) {
        buttons(m,b,toolbar,5,inset,y,width,bh);
        y += bh+gap;
        buttons(m,b,toolbar+5,4,inset,y,width,bh);
    } else buttons(m,b,toolbar,9,inset,y,width,bh);
    int top = y+bh+gap, head = top+bh+gap, body = head+bh+gap;
    int bottom = h-inset-bh, actions_y = bottom-bh-gap;
    b[CONNECTION] = (os64_gui_rect_t){0,top,w,bh};
    strip(m,b,STATUS,choices,2,inset,bottom,width,bh,confirm ? 0 : 2);
    strip(m,b,SCHEMA,(int[]){DESCRIBE},1,inset,head,side,bh,0);
    int lists = free_h-rows*bh;
    int objects = lists*42/100;
    if (objects < list) objects = smaller(list,lists/2);
    b[OBJECTS] = (os64_gui_rect_t){inset,body,side,objects};
    int lower = body+objects+gap, search_y = lower+bh+gap;
    strip(m,b,HISTORY,history,2,inset,lower,side,bh,0);
    strip(m,b,SEARCH,find,2,inset,search_y,side,bh,0);
    b[RECENT] = (os64_gui_rect_t){inset,search_y+bh+gap,side,lists-objects};
    buttons(m,b,actions,4,inset,actions_y,side,bh);

    strip(m,b,QUERY,run,3,right,head,rw,bh,pad ? 0 : 1);
    int bar = m->bar;
    int room = bottom-body-bh-3*gap-bar;
    // Reserve a grid header and a data row when the document face is large.
    int edit = smaller(room*43/100, room-2*m->document-22-bar);
    edit = larger(edit, smaller(m->document+8,room/3));
    int split = body+edit+bar+gap;
    b[EDITOR] = (os64_gui_rect_t){right,body,rw-bar,edit};
    b[VERTICAL] = (os64_gui_rect_t){right+rw-bar,body,bar,edit};
    b[HORIZONTAL] = (os64_gui_rect_t){right,body+edit,rw-bar,bar};
    strip(m,b,RESULTS,(int[]){EXPORT},1,right,split,rw,bh,0);
    b[TABLE] = (os64_gui_rect_t){right,split+bh+gap,rw,room-edit};
}
