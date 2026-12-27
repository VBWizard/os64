/* A PAGE TOO SLOW TO ANIMATE SHOWS ITS STYLE (TRANSITIONS.md § 10, When the
 * cost rule has stopped it): a transition on a page or a frame whose motion
 * the cost rule (MOTION_COST_MS) has stopped is over at once, its end
 * value shown and its events sent, whether it would have started after the
 * stop, was waiting for its frame, was in its delay, or was running. Each
 * case is run in the page on screen and in a frame of it, a document told
 * of the pointer by the Modern Web's input, the classic one and none. A
 * pass is the window loop's (frames_tr_pass). */

#define ST_OVER_MS (MOTION_COST_MS+50)
#define ST_RED 0xc80000u
#define ST_BLUE 0x0000c8u

/* `#x` moves by ticks, `#w` by layouts, `#m` by layouts with a longhand of
 * the tick set beside one that is not; `on` is each's change. */
#define ST_STYLE "<!doctype html><style>html,body,p{margin:0}div{height:40px}" \
    "#x{background-color:rgb(0,0,200);transition:background-color 300ms linear}" \
    "#x:hover,#x.on{background-color:rgb(200,0,0)}#x.late{transition-delay:500ms}" \
    "#w{width:50px;transition:width 300ms linear}#w.on{width:90px}" \
    "#m{width:50px;opacity:1;transition:width 300ms linear,opacity 300ms linear}#m.on{width:90px;opacity:0}" \
    "@keyframes go{from{margin-left:0}to{margin-left:100px}}#k{width:9px;animation:go 2s linear infinite}" \
    "@keyframes hue{to{background-color:rgb(0,200,0)}}#k.hue{animation:hue 2s linear infinite}" \
    "#k.still{animation:none}</style>"
#define ST_BODY(k) "<div id=x>x</div><div id=w></div><div id=m></div><div id=k class=" k "></div><p id=log></p>"
#define ST_SCRIPT "<script>var L=document.getElementById('log');for(const t of ['run','start','end','cancel'])" \
    "for(const id of ['x','w'])document.getElementById(id).addEventListener('transition'+t," \
    "e=>{L.textContent+=id+t+':'+e.elapsedTime+'|'});</script>"

typedef struct { int way; bool framed; Page *p; uint64_t at; char where[64]; } StPage;

/* How long each layout of a page being opened takes, at a rate of the
 * counter's pinned (motion_rate_pin); 0 for no time at all. */
static int st_load_ms;

static void st_open(StPage *t, int way, bool framed, const char *body) {
    char html[2400];
    snprintf(html,sizeof(html),"%s%s%s",ST_STYLE,body,way==HV_MODERN ? ST_SCRIPT : "");
    *t=(StPage){.way=way,.framed=framed};
    snprintf(t->where,sizeof(t->where),"%s, %s",kHvWays[way],framed ? "a frame" : "the page");
    now_ms=20000; clock_step=0;
    geometry_layout_delay=st_load_ms*1000;
    layout_delay_counted=st_load_ms!=0;
    if (framed) {
        t->p=hv_page("","https://fixture.test/f.html",html,way);
    } else {
        probe_modern_off=way==HV_CLASSIC;
        frames_load_page(html,"https://fixture.test/page",way!=HV_OFF);
        probe_modern_off=false;
        fi_settle();
        t->p=&g.page;
    }
    fi_view();
    hv_move(500,400,0);
    t->at=now_ms;
    /* The host's own cycles are no measure of its load. */
    if (st_load_ms==0) {
        if (t->p!=NULL) t->p->least_ticks=1;
        g.page.least_ticks=1;
    }
    frames_tr_pass(t->at+=16);
    geometry_layout_delay=0;
    layout_delay_counted=false;
}
static void st_close(void) { frames_load_drop(); }
static void st_check(const StPage *t, bool ok, const char *what) {
    char name[300];
    snprintf(name,sizeof(name),"stopped (%s): %s",t->where,what);
    check(ok,name);
}
static const flow_style_t *st_style(const StPage *t, const char *id) {
    return t->p!=NULL && t->p->tree!=NULL ? flow_style_for(t->p->tree,probe_id_in(page_doc(t->p),id)) : NULL;
}
static uint32_t st_back(const StPage *t) {
    const flow_style_t *s=st_style(t,"x");
    return s!=NULL ? s->background&0xffffffu : 0x1000000u;
}
static int32_t st_wide(const StPage *t, const char *id) {
    const flow_box_t *b=t->p!=NULL && t->p->tree!=NULL ? flow_box_for(t->p->tree,probe_id_in(page_doc(t->p),id)) : NULL;
    return b!=NULL ? b->rect.w : -1;
}
/* What `#log` holds since it was last asked, in a document whose events are
 * heard. */
static const char *st_log(const StPage *t) {
    return t->way!=HV_MODERN ? "" : t->framed ? frames_text_in(t->p,"log") : probe_text_of("log");
}
static void st_heard(const StPage *t, const char *want, const char *what) {
    const char *got=st_log(t);
    bool ok=t->way!=HV_MODERN || os64_streq(got,want);
    if (!ok) fprintf(stderr,"stopped (%s) %s: heard [%s] want [%s]\n",t->where,what,got,want);
    st_check(t,ok,what);
}
/* A pass, a display frame on from the last, and what the page then says of
 * its pause. */
static void st_pass(StPage *t) {
    frames_tr_pass(t->at+=16);
    (void)motion_pause_said();
}
/* The change a script's write makes, laid out: the page on screen's by the
 * layout alone, a frame's by the pass that lays it out. A frame without
 * scripts is laid out by something of its own arriving (frame_owes), since
 * nothing else writes its document. */
static void st_attr(StPage *t, const char *id, const char *name, const char *value) {
    (void)os64_html_set_attr(t->p->way.doc,probe_id_in(t->p->way.doc,id),name,value,strlen(value));
    if (!t->framed) (void)script_rebuild();
    else {
        if (t->way==HV_OFF) frame_owes(t->p);
        st_pass(t);
    }
}
static void st_class(StPage *t, const char *id, const char *cls) { st_attr(t,id,"class",cls); }
/* The rule's stop, as the quickest of its layouts leaves it (before a
 * motion frame) or as its last motion frame does: of the layouts, or of the
 * ticks. */
enum { ST_BY_LAYOUT, ST_BY_FRAME, ST_BY_TICK };
static void st_stop(StPage *t, int by) {
    MotionFrame over={.had=true,.began=t->at,.ended=t->at,.us=ST_OVER_MS*1000ull,.own=1};
    if (by==ST_BY_TICK) t->p->motion.tick=over;
    else if (by==ST_BY_FRAME) t->p->motion.layout=over;
    else {
        (void)counter_per_ms();
        least_layout_set(t->p,ST_OVER_MS);
    }
}
static void st_over(const StPage *t) { if (t->framed) hv_move(150,70,0); else hv_move(5,5,0); }
static const char *st_said(const StPage *t) { return t->framed ? t->p->motion_pause : g.motion_pause; }
/* What the page says: `row`, the status row's words, which a frame leaves
 * alone; and `fact`, its line on the record. NULL for a fact not asked. */
static void st_says(const StPage *t, const char *row, const char *fact, const char *what) {
    static char record[16384];
    char line[200]="";
    if (fact!=NULL) snprintf(line,sizeof(line),"animations%s: %s\n",
                             t->framed ? " in frame https://fixture.test/f.html" : "",fact);
    yonder_diag_render(g.page.diag,record,sizeof(record));
    if (t->framed) row="";
    bool ok=os64_streq(g.motion_pause,row) && strncmp(g.status_text,row,strlen(row))==0 && strstr(record,line)!=NULL;
    if (!ok) fprintf(stderr,"stopped (%s) %s: the row says [%s] for [%s], the record [%s] for [%s]\n",t->where,what,
                     g.motion_pause,row,strstr(record,"animations")!=NULL ? strstr(record,"animations") : "(nothing)",line);
    st_check(t,ok,what);
}
/* The rule's words for the stop `by`, all of the page's motion stopped or
 * `some` of it. */
static void st_says_slow(const StPage *t, int by, bool some, const char *what) {
    char row[120], fact[120], why[80];
    snprintf(why,sizeof(why),"%s took %d ms, over %d",by==ST_BY_TICK ? "a tick's frame" :
             by==ST_BY_FRAME ? "a layout's frame" : "the layout",ST_OVER_MS,MOTION_COST_MS);
    snprintf(row,sizeof(row),"%s: %s | ",some ? "TOO SLOW FOR SOME ANIMATIONS" : "TOO SLOW TO ANIMATE",why);
    snprintf(fact,sizeof(fact),"%stoo slow: %s",some ? "some " : "",why);
    st_says(t,row,fact,what);
}
/* What the page says is brought to now, as the window loop's look does, or
 * for a frame with nothing moving, its layout. */
static void st_look(StPage *t) {
    (void)motion_pause_said();
    if (t->framed) frame_pause_said(t->p);
}

/* The change made on a stopped page: hovered in and out, and a class. */
static void stopped_before_case(int way, bool framed, int by) {
    StPage t;
    st_open(&t,way,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,by);
    st_check(&t,st_back(&t)==ST_BLUE,"at rest");
    st_over(&t);
    st_pass(&t);
    st_check(&t,st_back(&t)==ST_RED,"hovered, the hover's colour is shown");
    st_pass(&t);
    st_heard(&t,"xrun:0|xstart:0|xend:0.3|","hovered, it ran, started and ended");
    if (by==ST_BY_LAYOUT) st_stop(&t,by);
    hv_move(500,400,0);
    st_pass(&t);
    st_check(&t,st_back(&t)==ST_BLUE,"left, its own colour is shown");
    st_pass(&t);
    st_heard(&t,"xrun:0|xstart:0|xend:0.3|xrun:0|xstart:0|xend:0.3|","left, it ran, started and ended");
    if (by==ST_BY_LAYOUT) st_stop(&t,by);
    st_class(&t,"x","on");
    st_check(&t,st_back(&t)==ST_RED,"a class's change is shown by the layout that made it");
    if (by==ST_BY_LAYOUT) st_stop(&t,by);
    st_class(&t,"w","on");
    if (by!=ST_BY_TICK) {
        st_check(&t,st_wide(&t,"w")==90,"and one of the layouts' half");
    } else {
        st_check(&t,st_wide(&t,"w")==50,"one of the layouts' half starts where it was");
        for (int i=0;i<10;i++) st_pass(&t);
        int32_t w=st_wide(&t,"w");
        st_check(&t,w>50 && w<90,"and moves, the ticks alone stopped");
        for (int i=0;i<20;i++) st_pass(&t);
        st_check(&t,st_wide(&t,"w")==90,"to its end");
    }
    /* The quickest of its layouts is its cost before its first motion
     * frame, whatever that was for, so the class's has let it go. */
    if (by==ST_BY_LAYOUT) {
        st_look(&t);
        st_check(&t,st_said(&t)[0]=='\0',"let go by a quick layout, nothing is said");
        st_stop(&t,by);
    }
    st_look(&t);
    st_says_slow(&t,by,by==ST_BY_TICK,"it is said to be too slow to animate");
    if (by==ST_BY_LAYOUT) {
        st_attr(&t,"log","style","width:10px");
        st_look(&t);
        st_check(&t,st_said(&t)[0]=='\0',"let go, it says nothing");
        st_attr(&t,"log","style","color:rgb(1,2,3)");
        st_stop(&t,by);
        st_look(&t);
        st_check(&t,st_said(&t)[0]=='\0',"stopped again after it was let go, nothing is said until one is ended");
    }
    st_close();
}

/* The words by what the page holds and has ended, its layouts or its ticks
 * stopped by a motion frame. */
static void stopped_said_case(int way, bool framed, int by) {
    StPage t;
    st_open(&t,way,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,by);
    st_pass(&t);
    st_attr(&t,"log","style","color:rgb(1,2,3)");
    st_look(&t);
    st_check(&t,st_said(&t)[0]=='\0',"stopped, with no transition ended, it says nothing");
    st_over(&t);
    st_pass(&t); st_pass(&t);
    st_says_slow(&t,by,by==ST_BY_TICK,"a transition born at its end is said");
    for (int i=0;i<4;i++) st_pass(&t);
    st_attr(&t,"log","style","color:rgb(3,2,1)");
    st_look(&t);
    st_says_slow(&t,by,by==ST_BY_TICK,"and stays said, however quick its later layouts");
    /* One the stopped half holds still beside it, then gone. */
    st_class(&t,"k",by==ST_BY_TICK ? "hue" : "");
    st_look(&t);
    st_says(&t,by==ST_BY_TICK ? "ANIMATIONS PAUSED: a tick's frame took 250 ms, over 200 | "
                              : "ANIMATIONS PAUSED: a layout's frame took 250 ms, over 200 | ",
            by==ST_BY_TICK ? "paused: a tick's frame took 250 ms, over 200"
                           : "paused: a layout's frame took 250 ms, over 200",
            "a CSS animation held still is what is said while there is one");
    st_class(&t,"k","still");
    st_look(&t);
    st_says_slow(&t,by,by==ST_BY_TICK,"and gone, the page is too slow again");
    /* The other half's, which moves on. */
    st_class(&t,"k",by==ST_BY_TICK ? "" : "hue");
    st_look(&t);
    st_says_slow(&t,by,true,"beside a CSS animation that moves, some is what it is too slow for");
    st_class(&t,"k","still");
    s_animations=false;
    st_attr(&t,"log","style","color:rgb(1,1,1)");
    st_look(&t);
    st_says(&t,"","off","with animations off it says nothing");
    s_animations=true;
    st_attr(&t,"log","style","color:rgb(2,2,2)");
    st_look(&t);
    st_says_slow(&t,by,by==ST_BY_TICK,"and says it again once they are on");
    st_close();
}

/* A page that says it is too slow, both its halves stopped and both having
 * ended a transition, left for another, reloaded, or gone back from: the
 * new one says nothing, stopped by none of the old one's cost, and nothing
 * of the old one's endings once its own cost stops both. */
static void stopped_left_case(NavKind kind, const char *where) {
    static const char kBody[]=ST_STYLE ST_BODY("still");
    StPage t={.way=HV_MODERN,.p=&g.page,.at=20000};
    snprintf(t.where,sizeof(t.where),"%s",where);
    loop_page(kBody);
    now_ms=20000;
    st_check(&t,loop_settle() && g.page.tree!=NULL,"the first page arrives");
    st_stop(&t,ST_BY_FRAME);
    st_stop(&t,ST_BY_TICK);
    st_class(&t,"x","on");
    st_pass(&t); st_look(&t);
    st_says_slow(&t,ST_BY_FRAME,false,"the first page is too slow");
    storage_page_as(kind==NAV_RELOAD ? "http://fixture.test/p" : "http://fixture.test/second",kBody,kind);
    st_check(&t,loop_settle() && g.page.tree!=NULL,"the second page arrives");
    g.page.least_ticks=1;
    st_look(&t);
    st_says(&t,"",NULL,"the second says nothing");
    st_check(&t,motion_stopped(&g.page)==0,"and is not stopped");
    st_stop(&t,ST_BY_FRAME);
    st_stop(&t,ST_BY_TICK);
    st_look(&t);
    st_says(&t,"",NULL,"nor once its own cost stops it, with none of its transitions ended");
    loop_drop();
}
/* A frame the same, its next document in its place. */
static void stopped_frame_left_case(void) {
    static const char kNext[]=ST_STYLE ST_BODY("still");
    StPage t;
    st_open(&t,HV_MODERN,true,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,ST_BY_FRAME);
    st_stop(&t,ST_BY_TICK);
    st_class(&t,"x","on");
    st_pass(&t); st_look(&t);
    st_says_slow(&t,ST_BY_FRAME,false,"left for another document, the first is too slow");
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,kNext);
    st_check(&t,frames_js("document.querySelector('iframe').src='g.html';"),"its src is written");
    fi_settle(); fi_settle();
    t.p=frames_of(&g.page,"a");
    st_check(&t,t.p!=NULL && t.p->tree!=NULL && st_back(&t)==ST_BLUE,"its next document arrives");
    if (t.p!=NULL) {
        st_stop(&t,ST_BY_FRAME);
        st_stop(&t,ST_BY_TICK);
        st_look(&t);
        st_check(&t,st_said(&t)[0]=='\0',"stopped, with none of its own ended, the next says nothing");
    }
    st_close();
}

/* The half stopped by a frame that failed, not by what one cost: it took
 * no time to name, so the row is silent, and the record says why nothing
 * fades. */
static void stopped_failed_case(int way, bool framed, int by) {
    StPage t;
    st_open(&t,way,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,by);
    (by==ST_BY_TICK ? &t.p->motion.tick : &t.p->motion.layout)->us=UINT64_MAX;
    st_over(&t);
    st_pass(&t); st_pass(&t);
    st_check(&t,st_back(&t)==ST_RED,"stopped by a frame that failed, the end is shown");
    st_says(&t,"",by==ST_BY_TICK ? "some stopped: a frame failed" : "stopped: a frame failed",
            "and the record alone says a frame failed");
    st_close();
}

/* Both halves stopped, the layouts by a frame that failed and the ticks by
 * what one cost: the ticks' is a time to name, so it is what is said. And
 * the ticks alone still stopped once the layouts are let go, a page that
 * ended nothing for them says nothing. */
static void stopped_both_case(bool framed) {
    StPage t;
    st_open(&t,HV_MODERN,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,ST_BY_FRAME);
    st_stop(&t,ST_BY_TICK);
    t.p->motion.layout.us=UINT64_MAX;
    st_class(&t,"x","on");
    st_pass(&t); st_look(&t);
    st_says_slow(&t,ST_BY_TICK,false,"of a failed frame and a costly one, the costly one is named");
    st_close();
    st_open(&t,HV_MODERN,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,ST_BY_FRAME);
    st_class(&t,"w","on");
    st_pass(&t); st_look(&t);
    st_says_slow(&t,ST_BY_FRAME,false,"a width the layouts ended is said");
    t.p->motion.layout=(MotionFrame){0};
    st_stop(&t,ST_BY_TICK);
    st_look(&t);
    st_check(&t,st_said(&t)[0]=='\0',"the ticks stopped in their place ended none, and nothing is said");
    st_close();
}

/* § 10's table of which half a transition's ending is of: `id` is `#x`, of
 * a longhand that ticks, `#w`, of one that is laid out, or `#m`, of one of
 * each, which is laid out as a whole; `halves` the ones stopped; `born` at
 * its end rather than under way when the stop comes; `ended` the halves it
 * is an ending of, none for one that goes on. Then each half is let
 * go by itself: the page says what the other ended, or nothing. */
static void stopped_half_case(bool framed, const char *id, uint32_t halves, bool born, uint32_t ended) {
    StPage t;
    const int by=ST_BY_FRAME;
    st_open(&t,HV_OFF,framed,ST_BODY("still"));
    snprintf(t.where,sizeof(t.where),"%s, #%s, %s, %s",framed ? "a frame" : "the page",id,
             halves==STOPPED_LAYOUTS ? "layouts" : halves==STOPPED_TICKS ? "ticks" : "both",born ? "born" : "running");
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    if (!born) {
        st_class(&t,id,"on");
        for (int i=0;i<8;i++) st_pass(&t);
        st_check(&t,flow_transitions_shown(t.p->tree,false),"it is on its way");
        t.p->motion.layout=t.p->motion.tick=(MotionFrame){0};
    }
    if ((halves&STOPPED_LAYOUTS)!=0) st_stop(&t,by);
    if ((halves&STOPPED_TICKS)!=0) st_stop(&t,ST_BY_TICK);
    if (born) st_class(&t,id,"on");
    st_pass(&t); st_pass(&t); st_look(&t);
    st_check(&t,flow_transitions_shown(t.p->tree,false)==(ended==0),ended!=0 ? "it is at its end" : "it goes on");
    st_check(&t,t.p->motion.ended_by==ended,"its ending is of the halves that would have ended it");
    if (ended==0) st_says(&t,"",NULL,"and nothing is said");
    else if ((ended&STOPPED_LAYOUTS)!=0) st_says_slow(&t,by,false,"and the layouts are named");
    else st_says_slow(&t,ST_BY_TICK,true,"and the ticks are named");
    if (halves==(STOPPED_LAYOUTS|STOPPED_TICKS)) {
        /* The layouts let go by a quick layout: a resize's, or a frame's
         * own, before a first animation frame. */
        t.p->motion.layout=(MotionFrame){0};
        st_stop(&t,ST_BY_LAYOUT);
        if (framed) st_attr(&t,"log","style","color:rgb(1,1,1)");
        else relayout(true);
        for (int later=0;later<2;later++) {
            st_look(&t);
            st_check(&t,motion_stopped(t.p)==STOPPED_TICKS,"a quick layout lets the layouts go");
            if ((ended&STOPPED_TICKS)!=0) st_says_slow(&t,ST_BY_TICK,true,"and what the ticks ended is said");
            else st_check(&t,st_said(&t)[0]=='\0',"and of the ticks, which ended none, nothing is");
            st_attr(&t,"log","style",later==0 ? "color:rgb(1,2,3)" : "color:rgb(3,2,1)");
        }
        st_stop(&t,by);
        st_look(&t);
        if ((ended&STOPPED_TICKS)!=0) st_says_slow(&t,ST_BY_TICK,false,"stopped again, the layouts ended none, the ticks did");
        else st_check(&t,st_said(&t)[0]=='\0',"stopped again, neither has ended any");
    } else if (ended==STOPPED_TICKS) {
        /* No tick runs in a stopped half to let it go; were its cost
         * within the rule again, what it ended would go with it. */
        for (int i=0;i<4;i++) st_pass(&t);
        st_check(&t,t.p->motion.tick.us==ST_OVER_MS*1000ull,"the stopped ticks make no frame");
        t.p->motion.tick.us=1000;
        st_look(&t);
        st_check(&t,st_said(&t)[0]=='\0',"a quick tick would say nothing");
        st_attr(&t,"log","style","color:rgb(1,2,3)");
        st_stop(&t,ST_BY_TICK);
        st_look(&t);
        st_check(&t,st_said(&t)[0]=='\0',"nor once stopped again");
    }
    st_close();
}

/* The layouts' half let go while animations are off, by a quick layout, and
 * stopped again once they are on: what it ended before is forgotten all
 * the same, and what the ticks' half ended, stopped throughout, is not. */
static void stopped_off_case(bool framed, const char *id, bool ticks_too) {
    StPage t;
    st_open(&t,HV_OFF,framed,ST_BODY("still"));
    snprintf(t.where,sizeof(t.where),"%s, #%s, animations off",framed ? "a frame" : "the page",id);
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    const int by=ST_BY_FRAME;
    st_stop(&t,by);
    st_stop(&t,ST_BY_TICK);
    st_class(&t,id,"on");
    st_pass(&t); st_look(&t);
    st_says_slow(&t,by,false,"what the layouts ended is said");
    s_animations=false;
    t.p->motion.layout=(MotionFrame){0};
    for (int i=0;i<2;i++) {
        if (framed) st_attr(&t,"log","style",i==0 ? "color:rgb(1,1,1)" : "color:rgb(2,2,2)");
        else relayout(true);
    }
    st_look(&t);
    s_animations=true;
    st_stop(&t,by);
    st_look(&t);
    if (ticks_too) st_says_slow(&t,ST_BY_TICK,false,"let go meanwhile and stopped again, the ticks' is what is said");
    else st_check(&t,st_said(&t)[0]=='\0',"let go meanwhile and stopped again, it says nothing");
    st_close();
}

/* A change of zoom ends what runs on any page (§ 6), so a page whose ticks
 * alone have stopped is not said to have ended a width by it. */
static void stopped_zoom_case(bool framed) {
    StPage t;
    st_open(&t,HV_MODERN,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,ST_BY_TICK);
    st_class(&t,"w","on");
    for (int i=0;i<8;i++) st_pass(&t);
    int32_t w=st_wide(&t,"w");
    st_check(&t,w>50 && w<90,"a width is on its way, the ticks alone stopped");
    uint32_t was=g.zoom;
    g.zoom=1100;
    relayout(true);
    for (int i=0;i<4;i++) st_pass(&t);
    st_look(&t);
    st_check(&t,!flow_transitions_shown(t.p->tree,false),"a zoom ends it");
    st_check(&t,st_said(&t)[0]=='\0',"and nothing is said of the rule");
    g.zoom=was;
    st_close();
}

/* A half stopped with transitions under way, and the zoom changed before
 * the layout that would finish them: the zoom's finishes them, and is not
 * said to be the rule's. */
static void stopped_zoom_owed_case(bool framed, int by) {
    StPage t;
    st_open(&t,HV_MODERN,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_class(&t,"x","on");
    if (by==ST_BY_FRAME) st_class(&t,"w","on");
    for (int i=0;i<8;i++) st_pass(&t);
    st_check(&t,st_back(&t)!=ST_BLUE && st_back(&t)!=ST_RED,"under way");
    st_stop(&t,by);
    uint32_t was=g.zoom;
    g.zoom=1100;
    relayout(true);
    for (int i=0;i<4;i++) st_pass(&t);
    st_look(&t);
    st_check(&t,st_back(&t)==ST_RED && !flow_transitions_shown(t.p->tree,false) && motion_stopped(t.p)!=0,
             "stopped, and a zoom ends them first");
    st_check(&t,st_said(&t)[0]=='\0',"which is not said to be the rule's");
    g.zoom=was;
    st_close();
}

/* A transition ended by animations being off, both halves stopped
 * throughout: once they are on, the rule is not said to have ended it. */
static void stopped_while_off_case(bool framed) {
    StPage t;
    st_open(&t,HV_OFF,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    s_animations=false;
    st_stop(&t,ST_BY_FRAME);
    st_stop(&t,ST_BY_TICK);
    st_class(&t,"x","on");
    st_pass(&t); st_look(&t);
    st_check(&t,st_back(&t)==ST_RED,"animations off, a change is at its end");
    s_animations=true;
    st_look(&t);
    st_check(&t,motion_stopped(t.p)==(STOPPED_LAYOUTS|STOPPED_TICKS) && st_said(&t)[0]=='\0',
             "on again and stopped, nothing is said of what was changed while they were off");
    st_close();
}

/* The rule stopping a half while transitions run, a CSS animation beside
 * them. */
static void stopped_running_case(int way, bool framed, int by) {
    StPage t;
    st_open(&t,way,framed,ST_BODY("go"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_class(&t,"x","on"); st_class(&t,"w","on"); st_class(&t,"m","on");
    for (int i=0;i<8;i++) st_pass(&t);
    int32_t w=st_wide(&t,"w"), m=st_wide(&t,"m");
    uint32_t x=st_back(&t);
    st_check(&t,x!=ST_BLUE && x!=ST_RED && w>50 && w<90 && m>50 && m<90,"each is on its way");
    st_stop(&t,by);
    st_check(&t,frame_work_due()==0,"stopped, a frame is asked for at once");
    st_pass(&t);
    const flow_style_t *ms=st_style(&t,"m");
    st_check(&t,st_back(&t)==ST_RED,"stopped, the one that ticks is at its end");
    if (by==ST_BY_TICK) {
        w=st_wide(&t,"w"); m=st_wide(&t,"m");
        st_check(&t,w>50 && w<90 && m>50 && m<90 && ms!=NULL && ms->opacity>0,
                 "those the layouts move are on their way still, one with a longhand of each half among them");
    } else {
        st_check(&t,st_wide(&t,"w")==90 && st_wide(&t,"m")==90 && ms!=NULL && ms->opacity==0,
                 "and those the layouts moved");
        st_check(&t,t.p->motion.layout.us==ST_OVER_MS*1000ull && !flow_transitions_shown(t.p->tree,false),
                 "by a layout that is no frame of the rule's");
    }
    /* Any layout brings a paused animation to its time, and what the events'
     * listener writes makes some: past those it stands still. */
    for (int i=0;i<4;i++) st_pass(&t);
    const flow_box_t *k=flow_box_for(t.p->tree,probe_id_in(page_doc(t.p),"k"));
    int32_t kx=k!=NULL ? k->rect.x : -1;
    for (int i=0;i<12;i++) st_pass(&t);
    k=flow_box_for(t.p->tree,probe_id_in(page_doc(t.p),"k"));
    st_check(&t,k!=NULL && (k->rect.x==kx)==(by!=ST_BY_TICK),
             by==ST_BY_TICK ? "the CSS animation of the layouts' half goes on" : "the CSS animation stays where it stood");
    if (by==ST_BY_TICK) st_says_slow(&t,by,true,"with nothing held still, it is said to be too slow for some");
    else st_says(&t,"ANIMATIONS PAUSED: a layout's frame took 250 ms, over 200 | ",
                 "paused: a layout's frame took 250 ms, over 200","what is held still is said, not what ended");
    st_heard(&t,"xrun:0|xstart:0|wrun:0|wstart:0|xend:0.3|wend:0.3|","each ended once");
    st_close();
}

/* The rule stopping the layouts while a transition waits in its delay, and
 * while one waits for the frame that starts it. */
static void stopped_waiting_case(int way, bool framed, bool delayed) {
    StPage t;
    st_open(&t,way,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_class(&t,"x",delayed ? "late on" : "on");
    for (int i=0;delayed && i<6;i++) st_pass(&t);
    st_check(&t,st_back(&t)==ST_BLUE,delayed ? "in its delay" : "not yet started");
    st_stop(&t,ST_BY_FRAME);
    /* A script's layout is painted before a layout for an animation. */
    st_pass(&t); st_pass(&t);
    st_check(&t,st_back(&t)==ST_RED,delayed ? "stopped in its delay, its end is shown"
                                            : "stopped before its start, its end is shown");
    st_pass(&t); st_pass(&t);
    st_heard(&t,"xrun:0|xstart:0|xend:0.3|",delayed ? "stopped in its delay, it started and ended"
                                                    : "stopped before its start, it ran, started and ended");
    st_says_slow(&t,ST_BY_FRAME,false,"it is said to be too slow to animate");
    st_close();
}

/* A page whose layouts, or ticks, come to cost too much: its first frame
 * for the transition is its last, and the display's next frame shows the
 * end, with no word of a pause between. */
static void stopped_by_cost_case(int way, bool framed, bool ticks) {
    StPage t;
    st_open(&t,way,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_class(&t,ticks ? "x" : "w","on");
    motion_rate_pin();
    if (ticks) cost_every_tick=true;
    else cost_doc=page_doc(t.p);
    cost_us=ST_OVER_MS*1000;
    bool said=false;
    int frames=0;
    while (frames<6 && motion_stopped(t.p)==0) { st_pass(&t); said|=st_said(&t)[0]!='\0'; frames++; }
    const MotionFrame *half=ticks ? &t.p->motion.tick : &t.p->motion.layout;
    uint64_t cost=half->us;
    st_check(&t,motion_stopped(t.p)==(ticks ? STOPPED_TICKS : STOPPED_LAYOUTS) && cost>=ST_OVER_MS*1000ull &&
                (ticks ? st_back(&t)!=ST_RED : st_wide(&t,"w")<90),
             ticks ? "its tick's frame cost too much" : "its layout's frame cost too much");
    st_check(&t,!said,"and until it is at its end, nothing is said");
    st_pass(&t);
    st_check(&t,(ticks ? st_back(&t)==ST_RED : st_wide(&t,"w")==90) && half->us==cost,
             ticks ? "the display's next frame shows the ticks' end" : "the display's next frame shows the end");
    char want[96];
    snprintf(want,sizeof(want),t.framed ? "%stoo slow: %s's frame took " : "TOO SLOW %s: %s's frame took ",
             t.framed ? (ticks ? "some " : "") : (ticks ? "FOR SOME ANIMATIONS" : "TO ANIMATE"),
             ticks ? "a tick" : "a layout");
    st_check(&t,strncmp(st_said(&t),want,strlen(want))==0,"and says what made the page too slow");
    st_pass(&t); st_pass(&t);    /* and what its events' listener wrote is laid out */
    uint64_t trees=t.p->tree_given;
    st_pass(&t); st_pass(&t);
    st_check(&t,t.p->tree_given==trees && strncmp(st_said(&t),want,strlen(want))==0,
             "and no more is laid out for it, and it says the same");
    motion_rate_unpin();
    st_close();
}

/* A script's read after its write, in one task: the end on a stopped page,
 * the start on one that is not. */
static void stopped_read_case(bool framed, bool stopped) {
    StPage t;
    st_open(&t,HV_MODERN,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    if (stopped) st_stop(&t,ST_BY_FRAME);
    char code[400];
    snprintf(code,sizeof(code),"var d=%s;d.getElementById('x').className='on';"
             "d.getElementById('log').title=d.defaultView.getComputedStyle(d.getElementById('x')).backgroundColor;",
             framed ? "document.querySelector('iframe').contentWindow.document" : "document");
    bool ran=frames_js(code);
    const os64_html_node_t *log=probe_id_in(page_doc(t.p),"log");
    const os64_html_attr_t *got=log!=NULL ? os64_html_attr(log,"title") : NULL;
    st_check(&t,ran && got!=NULL && os64_streq(got->value,stopped ? "rgb(200, 0, 0)" : "rgb(0, 0, 200)"),
             stopped ? "stopped, a read after the write answers the end" : "running, it answers the start");
    st_close();
}

/* A listener that starts the next transition at each end goes round for as
 * long as the page is open, and is held to the display: each frame sends
 * one round's events and makes one layout for it, and a turn between two
 * frames makes none. */
static void stopped_chain_case(bool framed) {
    StPage t;
    st_open(&t,HV_MODERN,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,ST_BY_FRAME);
    char code[300];
    snprintf(code,sizeof(code),"var d=%s,x=d.getElementById('x');"
             "x.addEventListener('transitionend',()=>x.classList.toggle('on'));x.className='on';",
             framed ? "document.querySelector('iframe').contentWindow.document" : "document");
    bool ran=frames_js(code), one=true, none=true;
    for (int i=0;i<4;i++) st_pass(&t);
    for (int i=0;i<12;i++) {
        uint64_t laid=geometry_layout_total;
        uint32_t was=st_back(&t);
        st_pass(&t);
        one=one && geometry_layout_total==laid+1 && st_back(&t)==(was==ST_RED ? ST_BLUE : ST_RED);
        laid=geometry_layout_total;
        now_ms+=8;
        (void)turns_pass();
        frames_resources();
        (void)frames_lay_all();
        none=none && geometry_layout_total==laid;
    }
    st_check(&t,ran && one,"a chain of ends makes one layout a display frame");
    st_check(&t,none,"and none between two of them");
    st_close();
}

/* The layout that finishes them refused: it is asked for once, and the
 * page keeps what it shows until its next layout, which finishes them. And
 * a covered window waits until it can be seen. */
static void stopped_refused_case(int way) {
    StPage t;
    st_open(&t,way,false,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_class(&t,"w","on");
    for (int i=0;i<8;i++) st_pass(&t);
    int32_t w=st_wide(&t,"w");
    st_stop(&t,ST_BY_FRAME);
    g.covered=true;
    st_check(&t,!motion_finish_due(t.p),"covered, it waits");
    st_look(&t);
    st_check(&t,st_said(&t)[0]=='\0',"and is not called paused meanwhile");
    g.covered=false;
    st_check(&t,motion_finish_due(t.p) && frame_work_due()==0,"seen, it is due at once");
    geometry_refuse_layout=true;
    st_pass(&t);
    geometry_refuse_layout=false;
    st_check(&t,st_wide(&t,"w")==w && !motion_finish_due(t.p),"refused, it is not asked for again");
    uint64_t trees=t.p->tree_given;
    st_pass(&t);
    st_check(&t,st_wide(&t,"w")==w && t.p->tree_given==trees,"and nothing is laid out for it");
    st_says(&t,"ANIMATIONS PAUSED: a layout's frame took 250 ms, over 200 | ",
            "paused: a layout's frame took 250 ms, over 200","a transition held part of the way is a pause");
    st_class(&t,"x","on");
    st_check(&t,st_wide(&t,"w")==90 && st_back(&t)==ST_RED,"the page's next layout finishes it");
    st_look(&t);
    st_says_slow(&t,ST_BY_FRAME,false,"and the page is too slow");
    st_close();
}

/* LET GO BY A QUICK LAYOUT (Page.least_ticks): a page slow only to load is
 * stopped until a change of it is laid out quickly, whatever for, and from
 * then on only a measured frame stops it. The least never rises. */
static uint64_t st_least_ms(const StPage *t) { return counter_us(t->p->least_ticks)/1000; }
/* A layout of the document that takes `ms`, for `style` written on `#log`. */
static void st_layout(StPage *t, int ms, const char *style) {
    geometry_layout_delay=ms*1000;
    layout_delay_counted=true;
    st_attr(t,"log","style",style);
    geometry_layout_delay=0;
    layout_delay_counted=false;
}

/* The three turns of a page that loads slowly and changes quickly: the
 * first hover's end shown at once, by the layout that lets the page go;
 * a slow layout after that stopping nothing; and the next hover fading. */
static void let_go_case(int way, bool framed) {
    StPage t;
    motion_rate_pin();
    st_load_ms=300;
    st_open(&t,way,framed,ST_BODY("still"));
    st_load_ms=0;
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); motion_rate_unpin(); return; }
    st_check(&t,motion_stopped(t.p)==STOPPED_LAYOUTS && st_least_ms(&t)==300,"loaded in 300 ms, it is stopped");
    st_layout(&t,260,"width:11px");
    st_check(&t,motion_stopped(t.p)==STOPPED_LAYOUTS && st_least_ms(&t)==260,
             "and by a change of it that took 260, the quicker, which is its cost now");
    st_layout(&t,280,"width:12px");
    st_check(&t,motion_stopped(t.p)==STOPPED_LAYOUTS && st_least_ms(&t)==260,"a slower one after is not");
    st_look(&t);
    st_check(&t,st_said(&t)[0]=='\0',"it says nothing, having ended nothing");
    st_over(&t);
    st_pass(&t);
    st_check(&t,st_back(&t)==ST_RED && motion_stopped(t.p)==0 && !t.p->motion.layout.had,
             "its first hover's end is shown at once, by the quick layout that lets it go");
    st_pass(&t); st_look(&t);
    st_says(&t,"",NULL,"and nothing is said");
    st_heard(&t,"xrun:0|xstart:0|xend:0.3|","that transition ran, started and ended");
    st_layout(&t,300,"width:13px");
    st_check(&t,motion_stopped(t.p)==0 && st_least_ms(&t)<=MOTION_COST_MS,"a slow layout after does not stop it again");
    hv_move(500,400,0);
    for (int i=0;i<8;i++) st_pass(&t);
    st_check(&t,st_back(&t)!=ST_RED && st_back(&t)!=ST_BLUE,"the next change fades");
    for (int i=0;i<20;i++) st_pass(&t);
    st_check(&t,st_back(&t)==ST_BLUE,"to its end");
    /* An animation frame of the layouts' half that is slow has the last word. */
    st_class(&t,"w","on");
    cost_doc=page_doc(t.p);
    cost_us=ST_OVER_MS*1000;
    for (int i=0;i<6 && motion_stopped(t.p)==0;i++) st_pass(&t);
    cost_doc=NULL;
    st_check(&t,motion_stopped(t.p)==STOPPED_LAYOUTS && t.p->motion.layout.had,"a frame that is slow stops it");
    st_layout(&t,0,"width:14px");
    for (int i=0;i<3;i++) st_pass(&t);
    st_check(&t,motion_stopped(t.p)==STOPPED_LAYOUTS && st_wide(&t,"w")==90,"and no quick layout lets it go from that");
    st_close();
    motion_rate_unpin();
}

/* A CSS animation held since a slow load, under way from the quick layout
 * on, whose own whole-page kind lets it go as well (`resized`). */
static void let_go_held_case(bool framed, bool resized) {
    StPage t;
    motion_rate_pin();
    st_load_ms=300;
    st_open(&t,HV_MODERN,framed,ST_BODY("go"));
    st_load_ms=0;
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); motion_rate_unpin(); return; }
    st_look(&t);
    /* 300, or 301 where the host's own work comes to a microsecond: the words
     * round the cost up. */
    char why[60], row[100], fact[100];
    snprintf(why,sizeof(why),"the layout took %d ms, over 200",counter_us(t.p->least_ticks)>300000 ? 301 : 300);
    snprintf(row,sizeof(row),"ANIMATIONS PAUSED: %s | ",why);
    snprintf(fact,sizeof(fact),"paused: %s",why);
    st_says(&t,row,fact,"an animation held since the load is said to be paused");
    if (resized && !framed) relayout(true);
    else st_layout(&t,0,"width:11px");
    st_look(&t);
    st_says(&t,"","running",resized ? "a quick layout of the whole page lets it go" : "a quick change lets it go");
    const flow_box_t *k=flow_box_for(t.p->tree,probe_id_in(page_doc(t.p),"k"));
    int32_t x=k!=NULL ? k->rect.x : -1;
    for (int i=0;i<8;i++) st_pass(&t);
    k=flow_box_for(t.p->tree,probe_id_in(page_doc(t.p),"k"));
    st_check(&t,k!=NULL && k->rect.x!=x,"and it moves");
    st_close();
    motion_rate_unpin();
}

/* What is no measure of a layout for an animation: one refused or stopped
 * partway, styles written into the shown tree, one made on a copy for a
 * script's read, and a layout of another document. */
static void let_go_not_case(bool framed) {
    StPage t;
    st_open(&t,HV_MODERN,framed,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    st_stop(&t,ST_BY_LAYOUT);
    uint64_t least=t.p->least_ticks;
    geometry_refuse_layout=true;
    st_attr(&t,"log","style","width:11px");
    geometry_refuse_layout=false;
    st_check(&t,t.p->least_ticks==least,"a refused layout is no measure");
    st_attr(&t,"log","style","width:11px;height:9px");
    st_check(&t,t.p->least_ticks<least,"the one that then goes through is");
    if (!framed) {
        st_stop(&t,ST_BY_LAYOUT);
        least=t.p->least_ticks;
        const flow_tree_t *was=t.p->tree;
        st_attr(&t,"log","style","width:11px;height:9px;color:rgb(9,9,9)");
        st_check(&t,t.p->tree==was && t.p->least_ticks==least,"a colour written into the shown tree is none");
    }
    st_stop(&t,ST_BY_LAYOUT);
    least=t.p->least_ticks;
    uint64_t laid=geometry_layout_total;
    st_check(&t,measured_layout(t.p,t.p->state,"https://fixture.test/f.html",123,45) && geometry_layout_total==laid+1 &&
                t.p->least_ticks==least,"nor is one made on a copy for a read");
    measured_forget(page_doc(t.p));
    s_env.max_arena_bytes=4096;
    st_attr(&t,"log","style","width:12px");
    s_env.max_arena_bytes=0;
    st_check(&t,t.p->tree!=NULL && flow_incomplete(t.p->tree) && t.p->least_ticks==least,"nor one stopped partway");
    st_attr(&t,"log","style","width:13px");
    st_check(&t,!flow_incomplete(t.p->tree) && t.p->least_ticks<least,"the whole one after it is");
    if (framed) {
        /* The page and its frame, each let go by its own. */
        st_stop(&t,ST_BY_LAYOUT);
        least_layout_set(&g.page,ST_OVER_MS);
        relayout(true);
        st_check(&t,motion_stopped(&g.page)==0 && motion_stopped(t.p)==STOPPED_LAYOUTS,
                 "the page's quick layout lets the page go and not its frame");
        least_layout_set(&g.page,ST_OVER_MS);
        st_attr(&t,"log","style","width:14px");
        st_check(&t,motion_stopped(&g.page)==STOPPED_LAYOUTS && motion_stopped(t.p)==0,
                 "the frame's its frame and not the page");
    }
    st_close();
}

/* A document in the place of one that was quick is judged by its own
 * layouts: slow to arrive, it is stopped. */
static void let_go_next_case(bool framed) {
    static const char kBody[]=ST_STYLE ST_BODY("still");
    StPage t={.way=HV_MODERN,.framed=framed,.p=&g.page};
    motion_rate_pin();
    if (framed) st_open(&t,HV_MODERN,true,ST_BODY("still"));
    else {
        loop_page(kBody);
        now_ms=20000;
        (void)loop_settle();
    }
    snprintf(t.where,sizeof(t.where),"%s, the next document",framed ? "a frame" : "the page");
    st_check(&t,t.p!=NULL && t.p->tree!=NULL && motion_stopped(t.p)==0,"after one that was quick");
    geometry_layout_delay=300000;
    layout_delay_counted=true;
    if (framed) {
        fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,kBody);
        (void)frames_js("document.querySelector('iframe').src='g.html';");
        fi_settle(); fi_settle();
        t.p=frames_of(&g.page,"a");
    } else {
        storage_page_as("http://fixture.test/second",kBody,NAV_GO);
        (void)loop_settle();
    }
    geometry_layout_delay=0;
    layout_delay_counted=false;
    st_check(&t,t.p!=NULL && t.p->tree!=NULL && motion_stopped(t.p)==STOPPED_LAYOUTS && st_least_ms(&t)==300,
             "slow to arrive, it is stopped by its own load");
    if (framed) st_close(); else loop_drop();
    motion_rate_unpin();
}

/* The counter's rate found by nothing yet, as on a program's first page
 * with no record kept: a slow layout finds it, and stops the page. */
static void let_go_rate_case(void) {
    StPage t;
    st_open(&t,HV_OFF,false,ST_BODY("still"));
    if (t.p==NULL || t.p->tree==NULL) { st_check(&t,false,"laid out"); st_close(); return; }
    motion_rate_pin();
    t.p->least_ticks=0;
    s_counter_per_ms=0;
    cost_doc=page_doc(t.p);
    cost_us=ST_OVER_MS*1000;
    st_attr(&t,"log","style","width:11px");
    st_check(&t,motion_stopped(t.p)==STOPPED_LAYOUTS && st_least_ms(&t)==ST_OVER_MS,
             "slow before the counter's rate was known, it is stopped");
    st_close();
    motion_rate_unpin();
}

/* A frame shown at no size: laid out in that for a read, it is no measure,
 * and its first layout with room is. */
static void let_go_unseen_case(void) {
    StPage t={.way=HV_MODERN,.framed=true};
    snprintf(t.where,sizeof(t.where),"a frame of no size");
    now_ms=20000; clock_step=0;
    t.p=hv_page("<style>#a{width:0;height:0;border:0}</style>","https://fixture.test/f.html",
                ST_STYLE ST_BODY("still"),HV_MODERN);
    bool ran=frames_js("document.querySelector('iframe').contentWindow.document.getElementById('log').offsetWidth");
    st_check(&t,ran && t.p!=NULL && t.p->tree!=NULL && t.p->laid_width==0 && t.p->least_ticks==0,
             "laid out for a read, and no measure is taken of it");
    if (t.p!=NULL) {
        (void)os64_html_set_attr(g.page.way.doc,probe_id("a"),"style","width:300px;height:200px",24);
        (void)script_rebuild();
        fi_settle();
        t.p=frames_of(&g.page,"a");
        st_check(&t,t.p!=NULL && t.p->laid_width==300 && t.p->least_ticks!=0,"given its room, its layout is one");
    }
    st_close();
}

static void stopped_cases(void) {
    bool was_animations=s_animations, was_diag=s_diag.on;
    s_animations=true;
    s_diag.on=false;    /* on, "SCRIPTS ON" stands before what st_says looks for */
    frames_budget(false);
    for (int way=0;way<HV_WAYS;way++)
        for (int framed=0;framed<(s_frames_switch ? 2 : 1);framed++) {
            for (int by=ST_BY_LAYOUT;by<=ST_BY_TICK;by++)
                stopped_before_case(way,framed!=0,by);
            stopped_running_case(way,framed!=0,ST_BY_FRAME);
            stopped_running_case(way,framed!=0,ST_BY_TICK);
            stopped_waiting_case(way,framed!=0,true);
            stopped_waiting_case(way,framed!=0,false);
            stopped_by_cost_case(way,framed!=0,false);
            stopped_by_cost_case(way,framed!=0,true);
            stopped_said_case(way,framed!=0,ST_BY_FRAME);
            stopped_said_case(way,framed!=0,ST_BY_TICK);
            stopped_failed_case(way,framed!=0,ST_BY_FRAME);
            stopped_failed_case(way,framed!=0,ST_BY_TICK);
            if (!framed) stopped_refused_case(way);
            let_go_case(way,framed!=0);
        }
    for (int framed=0;framed<(s_frames_switch ? 2 : 1);framed++) {
        stopped_read_case(framed!=0,true);
        stopped_read_case(framed!=0,false);
        stopped_chain_case(framed!=0);
        stopped_zoom_case(framed!=0);
        stopped_zoom_owed_case(framed!=0,ST_BY_FRAME);
        stopped_zoom_owed_case(framed!=0,ST_BY_TICK);
        stopped_while_off_case(framed!=0);
        stopped_both_case(framed!=0);
        for (int born=0;born<2;born++) {
            const uint32_t both=STOPPED_LAYOUTS|STOPPED_TICKS;
            stopped_half_case(framed!=0,"x",STOPPED_LAYOUTS,born!=0,STOPPED_LAYOUTS);
            stopped_half_case(framed!=0,"x",STOPPED_TICKS,born!=0,STOPPED_TICKS);
            stopped_half_case(framed!=0,"x",both,born!=0,both);
            stopped_half_case(framed!=0,"w",STOPPED_LAYOUTS,born!=0,STOPPED_LAYOUTS);
            stopped_half_case(framed!=0,"w",STOPPED_TICKS,born!=0,0);
            stopped_half_case(framed!=0,"w",both,born!=0,STOPPED_LAYOUTS);
            stopped_half_case(framed!=0,"m",STOPPED_LAYOUTS,born!=0,STOPPED_LAYOUTS);
            stopped_half_case(framed!=0,"m",STOPPED_TICKS,born!=0,0);
            stopped_half_case(framed!=0,"m",both,born!=0,STOPPED_LAYOUTS);
        }
        stopped_off_case(framed!=0,"x",true);
        stopped_off_case(framed!=0,"w",false);
        let_go_held_case(framed!=0,false);
        let_go_not_case(framed!=0);
        let_go_next_case(framed!=0);
    }
    let_go_held_case(false,true);
    let_go_rate_case();
    if (s_frames_switch) let_go_unseen_case();
    stopped_left_case(NAV_GO,"left for another page");
    stopped_left_case(NAV_RELOAD,"reloaded");
    stopped_left_case(NAV_BACK,"gone back from");
    if (s_frames_switch) stopped_frame_left_case();
    s_animations=was_animations;
    s_diag.on=was_diag;
}
