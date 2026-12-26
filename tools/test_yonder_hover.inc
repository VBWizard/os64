/* THE POINTER'S TWO STATES IN THE WINDOW (docs/design/pending/HOVER.md
 * §§ 2 and 3): `:hover` and `:active` driven by the window's own events
 * through window_event, over the page and over a frame of it, whichever
 * way each document is told of the pointer: the Modern Web's input, the
 * classic input, and a document with no binding (hover_input.inc). What
 * they are asked for is Chrome's, captured on pages of our own (kit
 * frames-f3/click, h1a and h1f). */

static void hv_event(uint8_t type, int32_t x, int32_t y, unsigned buttons) {
    fi_view();
    os64_gui_event_t ev={.type=type};
    if (type==OS64_GUI_EVENT_POINTER_STATE) {
        ev.pointer.inside=x>=0; ev.pointer.x=x; ev.pointer.y=y;
    } else if (type!=OS64_GUI_EVENT_WINDOW_FOCUS) {
        ev.mouse.x=x; ev.mouse.y=y; ev.mouse.buttons=buttons;
        ev.mouse.button=OS64_GUI_MOUSE_LEFT;
    }
    window_event(NULL,&ev);
}
static void hv_move(int32_t x, int32_t y, unsigned held) { hv_event(OS64_GUI_EVENT_MOUSE_MOVE,x,y,held); }
static void hv_down(int32_t x, int32_t y) { hv_event(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,x,y,1); }
static void hv_up(int32_t x, int32_t y) { hv_event(OS64_GUI_EVENT_MOUSE_BUTTON_UP,x,y,0); }

static void hv_walk(const os64_html_node_t *n, uint8_t bit, char *out, size_t cap) {
    for (;n!=NULL;n=n->next) {
        if (n->kind==OS64_HTML_ELEMENT && (n->state&bit)) {
            const os64_html_attr_t *id=os64_html_attr(n,"id");
            size_t at=strlen(out);
            snprintf(out+at,cap-at,"%s%s",at?" ":"",id!=NULL ? id->value : n->name);
        }
        hv_walk(n->first_child,bit,out,cap);
    }
}
/* The elements of `p`'s document that hold the hover bit, then a bar, then
 * those that hold the active bit, in tree order. */
static const char *hv_states(const Page *p) {
    static char out[4][512];
    static int turn;
    char hover[250]="", active[250]="";
    if (p!=NULL && page_doc(p)!=NULL) {
        hv_walk(page_doc(p)->document,OS64_HTML_STATE_HOVER,hover,sizeof(hover));
        hv_walk(page_doc(p)->document,OS64_HTML_STATE_ACTIVE,active,sizeof(active));
    }
    char *o=out[turn++&3];
    snprintf(o,sizeof(out[0]),"%s|%s",hover,active);
    return o;
}
/* Both documents' states at once; `frame` NULL asks nothing of the frame. */
static void hv_check(const char *mode, const char *what, const Page *a, const char *page, const char *frame) {
    char name[300];
    const char *p=hv_states(&g.page), *f=hv_states(a);
    bool ok=os64_streq(p,page) && (frame==NULL || os64_streq(f,frame));
    if (!ok) fprintf(stderr,"hover (%s) %s: page [%s] frame [%s]\n",mode,what,p,f);
    snprintf(name,sizeof(name),"hover (%s): %s",mode,what);
    check(ok,name);
}

/* How the documents of a case are told of the pointer. */
enum { HV_MODERN, HV_CLASSIC, HV_OFF, HV_WAYS };
static const char *const kHvWays[]={"modern","classic","scripts off"};
/* FI_PARENT with its frame `a` at `url` answered `child`. */
static Page *hv_page(const char *body, const char *url, const char *child, int way) {
    static char html[4096];
    fake_answer(NULL,url,200,FI_HTML_TYPE,child);
    snprintf(html,sizeof(html),FI_PARENT "<iframe id=a src=%s></iframe>%s",url,body);
    probe_modern_off=way==HV_CLASSIC;
    frames_load_page(html,"https://fixture.test/page",way!=HV_OFF);
    probe_modern_off=false;
    fi_settle();
    fi_settle();
    return frames_of(&g.page,"a");
}

/* The page alone: a move, a press held off its element and back, the
 * release, the pointer leaving, and the window losing the keyboard, which
 * moves neither state. */
static void hover_page_case(int way) {
    const char *mode=kHvWays[way];
    probe_modern_off=way==HV_CLASSIC;
    probe_page("<style>body{margin:0}div{position:absolute;left:0;width:200px;height:50px}</style>"
        "<div id=x style=top:0><p id=in style=margin:0;height:20px>in</p></div><div id=y style=top:100px>y</div>",way!=HV_OFF);
    probe_modern_off=false;
    script_turn();
    script_rebuild();
    hv_move(5,5,0);
    hv_check(mode,"a move matches the element and its ancestors",NULL,"html body x in|",NULL);
    hv_down(5,5);
    hv_check(mode,"a press matches :active on the same chain",NULL,"html body x in|html body x in",NULL);
    hv_move(5,105,1);
    hv_check(mode,"held and moved off, :hover follows and :active stays",NULL,"html body y|html body x in",NULL);
    hv_up(5,105);
    hv_check(mode,"the release ends :active",NULL,"html body y|",NULL);
    hv_event(OS64_GUI_EVENT_WINDOW_FOCUS,0,0,0);
    hv_check(mode,"the window's loss of the keyboard leaves :hover",NULL,"html body y|",NULL);
    hv_move(5,5,0);
    hv_down(5,5);
    hv_move(5,6,0);
    hv_check(mode,"a move with no button down ends a press whose release was lost",NULL,"html body x in|",NULL);
    hv_event(OS64_GUI_EVENT_POINTER_STATE,-1,-1,0);
    hv_check(mode,"the pointer gone from the window matches nothing",NULL,"|",NULL);
    hv_event(OS64_GUI_EVENT_POINTER_STATE,5,105,0);
    hv_check(mode,"the pointer back in the window matches with no move",NULL,"html body y|",NULL);
    static const os64_ui_class_t kOwn={.name="the window's own"};
    os64_ui_widget_t own={.cls=&kOwn},*root=g.ui.root;
    g.ui.root=g.ui.grab=&own;                               /* libui drops a grab from outside its tree */
    hv_move(5,5,1);
    hv_check(mode,"a drag one of the window's own controls holds is not the page's",NULL,"html body y|",NULL);
    check(g.ui.grab==&own,"hover: the drag was held throughout");
    g.ui.root=root; g.ui.grab=g.ui.hover=NULL;
    hv_move(5,5,0);
    hv_check(mode,"and the page has the pointer when it ends",NULL,"html body x in|",NULL);
    probe_drop();
}

/* What a move costs a page. With no rule reading either state the shown
 * tree is the same one and nothing is laid out, on a quirks-mode page too,
 * whose tree no restyle is kept in; a move inside one element logs no
 * change; a rule on the element itself is restyled into the shown tree
 * within the event, as :focus is. */
static void hover_cost_case(int way) {
    const char *mode=kHvWays[way];
    char name[200];
    for (int page=0;page<3;page++) {
        bool rule=page==1;
        const char *tail=rule ? ", with a rule" : page==2 ? ", in quirks mode" : "";
        char html[512];
        snprintf(html,sizeof(html),"%s<style>body{margin:0}div{height:50px}%s</style><div id=x>x</div><div id=y>y</div>",
                 page==2 ? "" : "<!doctype html>",rule ? "#y:hover{color:rgb(255,0,0)}#y:active{color:rgb(0,0,255)}" : "");
        probe_modern_off=way==HV_CLASSIC;
        probe_page(html,way!=HV_OFF);
        probe_modern_off=false;
        script_turn();
        script_rebuild();
        hv_move(5,5,0);
        hv_move(5,6,0);
        uint64_t version=os64_html_version(g.page.way.doc), beyond=os64_html_version_beyond_state(g.page.way.doc);
        const flow_tree_t *tree=g.page.tree;
        hv_move(6,7,0);
        hv_move(7,8,0);
        snprintf(name,sizeof(name),"hover (%s): moves inside one element log no change%s",mode,tail);
        check(os64_html_version(g.page.way.doc)==version,name);
        uint32_t was=flow_style_for(g.page.tree,probe_id("y"))->color;
        hv_move(5,55,0);
        uint32_t over=flow_style_for(g.page.tree,probe_id("y"))->color;
        snprintf(name,sizeof(name),"hover (%s): a move onto another element keeps the shown tree%s",mode,tail);
        check(g.page.tree==tree && os64_html_version(g.page.way.doc)!=version &&
              os64_html_version_beyond_state(g.page.way.doc)==beyond && !page_rebuild_owed(&g.page),name);
        hv_down(5,55);
        uint32_t down=flow_style_for(g.page.tree,probe_id("y"))->color;
        hv_up(5,55);
        uint32_t up=flow_style_for(g.page.tree,probe_id("y"))->color;
        hv_move(5,5,0);
        uint32_t off=flow_style_for(g.page.tree,probe_id("y"))->color;
        if (rule) {
            snprintf(name,sizeof(name),"hover (%s): the rules' colours come and go with the events",mode);
            check(over!=was && down!=over && down!=was && up==over && off==was,name);
        } else {
            garb_update_marks_t marks=garb_cascade_update_marks(g.page.cascade);
            snprintf(name,sizeof(name),"hover (%s): with no rule nothing is marked and nothing restyled%s",mode,tail);
            check(over==was && down==was && marks.marked==0,name);
        }
        snprintf(name,sizeof(name),"hover (%s): the press and the release are kept in the shown tree too%s",mode,tail);
        check(g.page.tree==tree && !page_rebuild_owed(&g.page),name);
        probe_drop();
    }
}

/* The `d` reading's line, and no clock read for it with the layout
 * profile off. */
static int hv_reads;
static void hv_read_seen(void) { hv_reads++; }
static void hover_reading_case(void) {
    probe_page("<!doctype html><style>body{margin:0}div{height:50px}#y:hover{color:red}</style><div id=x>x</div><div id=y>y</div>",false);
    g.page.diag=diag_new_claimed("https://fixture.test/hover-reading",1);
    script_rebuild();
    hv_move(5,5,0);
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_MOUSE_MOVE};
    micros_hook=hv_read_seen;
    hv_reads=0;
    moves_begin(&ev);
    moves_rebuilt(&s_moves.kept);
    moves_end(g.page_serial);
    micros_hook=NULL;
    check(hv_reads==0 && s_moves.events==0,"hover reading: with the profile off nothing is counted and no clock is read");
    s_layout_profile=true;
    cost_reset();
    hv_move(5,6,0);
    hv_move(5,55,0);
    hv_move(5,5,0);
    check(s_moves.events==3 && s_moves.moved==2 && s_moves.changes==4 && s_moves.marked>=1 &&
          s_moves.kept+s_moves.advanced+s_moves.laid==2 && s_moves.laid==0,
          "hover reading: three moves, two of them onto another element, four changes, none laid out");
    if (s_moves.events!=3 || s_moves.changes!=4)
        fprintf(stderr,"hover reading: events %u moved %u changes %lu marked %lu kept %u advanced %u laid %u\n",
                s_moves.events,s_moves.moved,(unsigned long)s_moves.changes,(unsigned long)s_moves.marked,
                s_moves.kept,s_moves.advanced,s_moves.laid);
    char line[640];
    check(moves_line(line,sizeof(line)) && strstr(line,"3 events, 2 of them moved a state bit (4 changes logged)")!=NULL &&
          s_moves.events==0 && !moves_line(line,sizeof(line)),"hover reading: the line, and the counts start again");
    s_layout_profile=false;
    probe_drop();
}

/* A page and its frame, each document told its own way. */
static void hover_frame_case(int way, bool cross, bool scripted) {
    char mode[96];
    snprintf(mode,sizeof(mode),"%s, a %s frame %s",kHvWays[way],cross?"cross-origin":"same-origin",
             scripted?"with a script":"with none");
    const char *url=cross ? "https://other.test/f.html" : "https://fixture.test/f.html";
    Page *a=hv_page("",url,scripted ? FI_CHILD_HEAD
                    : "<style>html,body{margin:0}#t{height:100px}</style><div id=t>t</div>",way);
    check(a!=NULL && (a->frame_host!=NULL)==(scripted && way!=HV_OFF),"hover frames: the frame has a binding, or none");
    hv_move(50,20,0);
    hv_check(mode,"over the page",a,"html body bg|","|");
    hv_move(150,80,0);
    hv_check(mode,"over the frame: its element in the page, what is under it in the frame",a,"html body a|","html body t|");
    hv_down(150,80);
    hv_check(mode,"pressed in the frame: :active at the frame's element too",a,"html body a|html body a",
             "html body t|html body t");
    hv_move(500,400,1);
    hv_check(mode,"held and dragged out: the page stays, the frame matches its root",a,"html body a|html body a",
             "html|html body t");
    hv_up(500,400);
    hv_move(500,401,0);
    hv_check(mode,"released outside: the page has the pointer",a,"html body bg|","|");
    hv_down(500,400);
    hv_move(150,80,1);
    hv_check(mode,"pressed in the page and dragged in: the frame is not entered",a,"html body a|html body bg","|");
    hv_up(150,80);
    hv_move(150,81,0);
    hv_check(mode,"released over the frame",a,"html body a|","html body t|");
    hv_event(OS64_GUI_EVENT_POINTER_STATE,-1,-1,0);
    hv_check(mode,"gone from the window",a,"|","|");
    frames_load_drop();

    /* The frame's document gone under a held press: by a navigation, and
     * with its element. The page keeps :active until the release. */
    for (int removed=0;removed<2;removed++) {
        a=hv_page("",url,scripted ? FI_CHILD_HEAD
                  : "<style>html,body{margin:0}#t{height:100px}</style><div id=t>t</div>",way);
        hv_move(150,80,0);
        hv_down(150,80);
        if (removed) {
            if (way==HV_OFF) { frames_load_drop(); break; }
            check(frames_js("document.getElementById('a').remove()"),"hover frames: the element removed");
            fi_settle();
            const char *now=strchr(hv_states(&g.page),'|');
            check(os64_streq(now,"|html body"),"hover frames: the frame's element removed while pressed, its ancestors keep :active");
        } else {
            fake_answer(NULL,"https://fixture.test/n.html",200,FI_HTML_TYPE,"<style>html,body{margin:0}#n{height:100px}</style><div id=n>n</div>");
            if (way==HV_OFF) { frames_load_drop(); continue; }
            check(frames_js("document.getElementById('a').setAttribute('src','https://fixture.test/n.html')"),"hover frames: navigated");
            fi_settle();
            fi_settle();
            a=frames_of(&g.page,"a");
            const char *now=hv_states(&g.page);
            check(strstr(now,"|html body a")!=NULL,"hover frames: a frame navigated under a press leaves the page's :active");
        }
        hv_up(150,80);
        hv_move(500,400,0);
        hv_check(mode,removed?"the release after it clears the page":"the release after a navigation clears the page",
                 NULL,"html body bg|",NULL);
        if (!removed) {
            hv_move(150,80,0);
            hv_check(mode,"the frame's new document matches from the next move",a,"html body a|","html body n|");
        }
        frames_load_drop();
    }
}

/* What the bits do in a frame, each document told its own way: the rules'
 * colours come and go in its shown tree, at one layout of the frame a move
 * that turns them and from the sheets it has; with no rule nothing is laid
 * out; and the frame follows its box still. */
static void hover_frame_style_case(int way, bool scripted, bool rule) {
    char child[600], name[300], tail[80];
    snprintf(tail,sizeof(tail),"%s, a frame %s, %s",kHvWays[way],scripted?"with a script":"with none",rule?"a rule":"no rule");
    snprintf(child,sizeof(child),"<!doctype html><style>html,body{margin:0}#t{height:100px;color:rgb(0,0,1)}%s</style><div id=t>t</div>%s",
             rule ? "#t:hover{color:rgb(255,0,0)}#t:active{color:rgb(0,0,255)}" : "",scripted ? "<script>var x=1</script>" : "");
    Page *a=hv_page("","https://fixture.test/f.html",child,way);
    hv_move(500,400,0);
    fi_settle();
    if (a==NULL || a->tree==NULL) { check(false,"hover frame styles: the frame is laid out"); frames_load_drop(); return; }
    const os64_html_node_t *t=probe_id_in(page_doc(a),"t");
    const uint32_t off=0xff000001u, over=rule ? 0xffff0000u : off, down=rule ? 0xff0000ffu : off;
    uint64_t laid=s_frames_laid, tables=g.pages_made;
    const flow_tree_t *tree=a->tree;
    struct { const char *what; uint32_t want; } step[4]={{"over it",over},{"pressed",down},{"released",over},{"off it",off}};
    for (int i=0;i<4;i++) {
        if (i==0) hv_move(150,80,0);
        else if (i==1) hv_down(150,80);
        else if (i==2) hv_up(150,80);
        else hv_move(500,400,0);
        fi_settle();
        uint32_t is=flow_style_for(a->tree,t)->color;
        snprintf(name,sizeof(name),"hover (%s): %s, the frame shows it",tail,step[i].what);
        check((is&0xffffff)==(step[i].want&0xffffff) && a->frame_gathered_at==os64_html_version(page_doc(a)) &&
              a->frame_laid_at==a->frame_gathered_at,name);
        if ((is&0xffffff)!=(step[i].want&0xffffff)) fprintf(stderr,"%s: colour %06x\n",name,is&0xffffff);
    }
    snprintf(name,sizeof(name),"hover (%s): %s",tail,rule ? "a layout a move, from the sheets it has" : "nothing is laid out");
    check(g.pages_made==tables && s_frames_laid-laid==(rule ? 4 : 0) && (rule || a->tree==tree),name);
    if (g.pages_made!=tables || s_frames_laid-laid!=(rule ? 4 : 0))
        fprintf(stderr,"%s: %llu layouts, %llu tables\n",name,(unsigned long long)(s_frames_laid-laid),(unsigned long long)(g.pages_made-tables));
    hv_move(150,80,0);
    int32_t wide=a->laid_width;
    os64_html_set_attr(g.page.way.doc,probe_id("a"),"style","width:90px",10);
    script_rebuild();
    fi_settle();
    snprintf(name,sizeof(name),"hover (%s): its box resized after a move, it follows",tail);
    check(wide!=90 && a->laid_width==90,name);
    frames_load_drop();
}

/* The status line shows the address of the link under the pointer, and
 * stops when the pointer leaves it, whatever the move onto the link or a
 * script made of the page in between. */
static void hover_link_case(int way) {
    char name[200];
    probe_modern_off=way==HV_CLASSIC;
    probe_page("<!doctype html><style>body{margin:0}a,p{display:block;margin:0;height:50px}a:hover{color:red}</style>"
        "<a id=l href=https://fixture.test/there>l</a><p id=p>p</p>",way!=HV_OFF);
    probe_modern_off=false;
    script_turn();
    script_rebuild();
    for (int changed=0;changed<2;changed++) {
        hv_move(5,75,0);
        char rest[sizeof(g.status_text)];
        os64_strcopy(rest,sizeof(rest),g.status_text);
        hv_move(5,5,0);
        snprintf(name,sizeof(name),"hover link (%s): its address on the status line",kHvWays[way]);
        check(strstr(g.status_text,"https://fixture.test/there")!=NULL && !page_rebuild_owed(&g.page),name);
        if (changed) {
            os64_html_set_attr(g.page.way.doc,probe_id("p"),"title","t",1);
            script_rebuild();
        }
        hv_move(5,76,0);
        snprintf(name,sizeof(name),"hover link (%s): gone when the pointer leaves it%s",kHvWays[way],changed ? ", the page changed" : "");
        check(os64_streq(g.status_text,rest),name);
    }
    probe_drop();
}

/* A page a navigation leaves is on screen until the next one is laid out,
 * and keeps what the pointer is over. */
static void hover_depart_case(int way) {
    char name[200];
    probe_modern_off=way==HV_CLASSIC;
    probe_page("<!doctype html><style>body{margin:0}div{height:50px}#x:hover{color:rgb(255,0,0)}</style><div id=x>x</div><div id=y>y</div>",way!=HV_OFF);
    probe_modern_off=false;
    script_turn();
    script_rebuild();
    hv_move(5,5,0);
    uint32_t over=flow_style_for(g.page.tree,probe_id("x"))->color;
    page_departs();
    script_turn();
    snprintf(name,sizeof(name),"departed (%s)",kHvWays[way]);
    hv_check(name,"the page left still matches :hover",NULL,"html body x|",NULL);
    check(!page_rebuild_owed(&g.page) && flow_style_for(g.page.tree,probe_id("x"))->color==over && (over&0xffffff)==0xff0000,
          "hover departed: and shows it");
    hv_move(5,55,0);
    hv_check(name,"and follows the pointer",NULL,"html body y|",NULL);
    probe_drop();
}

/* A frame's binding born while a press in it is held: the host's record
 * has the states until the release, and the binding's own from the next
 * sample on. */
static void hover_birth_case(void) {
    const char *mode="modern, a binding born mid-press";
    Page *a=hv_page("","https://fixture.test/f.html","<style>html,body{margin:0}#t{height:100px}</style><div id=t>t</div>",HV_MODERN);
    hv_move(150,80,0);
    hv_down(150,80);
    check(a!=NULL && a->frame_host==NULL && a->pointer_bare!=NULL,"hover birth: pressed with no binding, a record");
    check(a!=NULL && frames_js("document.getElementById('a').contentDocument.body") && a->frame_host!=NULL,
          "hover birth: the parent's touch makes the frame a binding");
    hv_check(mode,"the birth moves nothing",a,"html body a|html body a","html body t|html body t");
    hv_move(150,81,1);
    hv_check(mode,"held on",a,"html body a|html body a","html body t|html body t");
    hv_up(150,81);
    hv_move(150,82,0);
    hv_check(mode,"released, and moved",a,"html body a|","html body t|");
    check(a!=NULL && a->pointer_bare==NULL,"hover birth: the record is gone once the binding is told");
    hv_down(150,82);
    hv_check(mode,"pressed again, by its binding",a,"html body a|html body a","html body t|html body t");
    hv_up(150,82);
    hv_check(mode,"released again",a,"html body a|","html body t|");
    frames_load_drop();
}

static void hover_cases(void) {
    for (int way=0;way<HV_WAYS;way++) {
        hover_page_case(way);
        hover_cost_case(way);
        hover_link_case(way);
        hover_depart_case(way);
    }
    hover_reading_case();
    if (!s_frames_switch) return;
    frames_budget(false);
    for (int way=0;way<HV_WAYS;way++)
        for (int cross=0;cross<2;cross++)
            for (int scripted=0;scripted<2;scripted++)
                hover_frame_case(way,cross!=0,scripted!=0);
    for (int way=0;way<HV_WAYS;way++)
        for (int scripted=0;scripted<2;scripted++)
            for (int rule=0;rule<2;rule++)
                hover_frame_style_case(way,scripted!=0,rule!=0);
    hover_birth_case();
}
