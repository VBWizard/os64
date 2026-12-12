/* WINDOWS A SCRIPT OPENS, end to end (WINDOW_OPEN.md § WO.3b, as built;
 * yonder.c § WINDOWS A SCRIPT OPENS). The window a page opens is a forked
 * copy of this process (test_yonder_windows_os.inc): the child drops the
 * opener's page, reads its start from the link as yonder's main does, and
 * runs its own pages, so both ends of each link are yonder.c and libdom
 * over links.c on real pipes. The child checks what it sees and exits 1 on
 * a failure, which the opener's reap counts. Every page is landed here by
 * hand, its trip read first for the Referer and the initiator.
 *
 * The opener is fixture.test's (WINDOWS_OPENER_ADDRESS); the window opened
 * is b.test's. */

/* The opened window's page: it says its name and whether it has an
 * opener, says hello, and acts on what its opener sends. */
#define WINDOWS_CHILD_ONE "<p id=out>-</p><script>var got=[];" \
    "function say(s){got.push(s);document.getElementById('out').textContent=got.join(',')}" \
    "say('name '+(typeof name=='string'?name:'-'));say(opener?'opener':'none');" \
    "onmessage=function(e){say((e.source===opener?'o ':'? ')+e.data+' '+e.origin);" \
    "if(e.data=='back')e.source.postMessage('heard back','*');" \
    "if(e.data=='disown'){var o=opener;opener=null;o.postMessage('disowned','*')}" \
    "if(e.data=='go')opener.location.href='http://fixture.test/elsewhere'};" \
    "opener.postMessage('hello','http://fixture.test')</script>"
/* Its second document: the name the birth call gave it, the opener it
 * disowned, and it closes itself. */
#define WINDOWS_CHILD_TWO "<p id=out>-</p><script>" \
    "document.getElementById('out').textContent='name '+(typeof name=='string'?name:'-')+' opener '+" \
    "(opener===null?'null':typeof opener);" \
    "close()</script>"
#define WINDOWS_OPENER "<p id=out>-</p><p id=cl>-</p><script>var w,got=[];" \
    "function say(s){got.push(s);document.getElementById('out').textContent=got.join(',')}" \
    "onmessage=function(e){say((e.source===w?'w ':'? ')+e.data+' '+e.origin);" \
    "if(e.data=='hello')w.postMessage('back','http://b.test')}</script>"

/* The opener's address: the fixture's final address (stream_head). */
#define WINDOWS_OPENER_ADDRESS "http://fixture.test/final"
enum { WINDOWS_EXCHANGE, WINDOWS_OPENER_GOES, WINDOWS_SEVERED };
static int s_window_case;

/* The child's record of each page it landed: the trip's address, Referer
 * and initiator, and the page's `out` as it was when the next trip came. */
typedef struct { char url[128], referrer[128], initiator[64], said[256]; } WindowsLanded;
static WindowsLanded s_landed[4];
static int s_nlanded;
static const void *s_landed_trip;

static const char *windows_body(const char *url) {
    if (os64_streq(url,"http://b.test/child.html")) return WINDOWS_CHILD_ONE;
    if (os64_streq(url,"http://b.test/two.html")) return WINDOWS_CHILD_TWO;
    return "<p id=out>unknown</p>";
}
/* The window's own trip, landed once with the page its address names. */
static bool opened_land(void) {
    yonder_trip_t *t=fnav_trip();
    if (t==NULL || t==s_landed_trip) return false;
    s_landed_trip=t;
    if (s_nlanded>0) snprintf(s_landed[s_nlanded-1].said,sizeof(s_landed[0].said),"%s",load_log());
    if (s_nlanded<4) {
        WindowsLanded *l=&s_landed[s_nlanded++];
        os64_strcopy(l->url,sizeof(l->url),t->url);
        os64_strcopy(l->referrer,sizeof(l->referrer),t->referrer);
        os64_strcopy(l->initiator,sizeof(l->initiator),t->metadata.origin.host);
    }
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),t->url);
    yonder_mail_post_head(g.stream.mail,&h);
    const char *body=windows_body(t->url);
    stream_post_body((const uint8_t *)body,strlen(body),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    return true;
}
/* One pass of the window's loop, as main runs it: the links' turn, the
 * reaping, the page's stream and every realm's tasks. */
static void windows_pass(void) {
    windows_turn();
    children_turn();
    (void)loop_settle();
    frames_scripts_settle();
}
static uint64_t windows_wall_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint64_t)ts.tv_sec*1000u+(uint64_t)ts.tv_nsec/1000000u;
}
/* The parent link's mirror says closed: the opener is gone or the link
 * was severed. */
static bool opened_orphaned(void) {
    links_mirror_t m;
    links_state(s_links,links_parent(s_links),&m);
    return s_links==NULL || m.closed;
}

/* THE OPENED WINDOW (the child of the fork): yonder's opened role from the
 * start records on, until it leaves, then its checks and its exit. */
static void opened_main(int32_t in, int32_t out, int32_t copy) {
    for (int32_t fd=3;fd<LINK_FDS;fd++)
        if (fd!=in && fd!=out && fd!=copy && link_fd(fd)) link_close(fd);
    memset(s_link_threads,0,sizeof(s_link_threads)); pthread_mutex_init(&s_link_threads_lock,NULL);
    memset(s_link_bells,0,sizeof(s_link_bells)); pthread_mutex_init(&s_link_bells_lock,NULL);
    /* The opener's table and page are the opener's: this window starts
     * with neither, as a new process does. */
    s_links=NULL; memset(s_mirrors,0,sizeof(s_mirrors)); s_document_sent[0]='\0'; s_document_serial=0;
    load_drop();
    checks=failures=0;
    s_opened=true; s_popups=true; s_leaving=NULL;
    stream_window(); g.scripts_on=true; g.script_ms=5000; g.modern=true; g.running=true;
    links_start_read(in,&s_start);
    check(s_start.ok,"opened window: its start reads whole off its slot 0");
    windows_start(in,out,copy);
    check(s_links!=NULL && links_parent(s_links)!=LINKS_NO_TOKEN,"opened window: its parent link is made");
    fprintf(stderr,"DEBUG child: nav len %zu active %d job %p kind %u/%u trip %p running %d\n",
            s_start.navigate.address.length,g.stream.active,pool_work.job,pool_work.job?*(uint32_t*)pool_work.job:0,
            (unsigned)YONDER_JOB_TRIP,(void*)fnav_trip(),g.running);
    uint64_t until=windows_wall_ms()+10000;
    while (g.running && windows_wall_ms()<until) {
        bool landed=opened_land();
        windows_pass();
        if (s_window_case==WINDOWS_SEVERED && opened_orphaned()) break;
        if (!landed) link_nap();
    }
    if (s_nlanded>0) snprintf(s_landed[s_nlanded-1].said,sizeof(s_landed[0].said),"%s",load_log());
    for (int i=0;i<s_nlanded;i++)
        fprintf(stderr,"DEBUG landed %d: %s ref '%s' init '%s' said '%s' running %d leaving '%s' status '%s'\n",i,
                s_landed[i].url,s_landed[i].referrer,s_landed[i].initiator,s_landed[i].said,g.running,
                s_leaving?s_leaving:"",g.status_text);
    const char *kind=s_window_case==WINDOWS_EXCHANGE ? "exchange" : s_window_case==WINDOWS_OPENER_GOES ? "opener goes"
                                                                                                     : "severed";
    char name[200];
    snprintf(name,sizeof(name),"opened window (%s): its first page is its opener's navigation, from the opener's "
             "address and origin",kind);
    check(s_nlanded>=1 && os64_streq(s_landed[0].url,"http://b.test/child.html") &&
          os64_streq(s_landed[0].referrer,WINDOWS_OPENER_ADDRESS) && os64_streq(s_landed[0].initiator,"fixture.test"),
          name);
    if (s_window_case==WINDOWS_EXCHANGE) {
        /* A name is a context's, and only a page with frames on has a root
         * context (scripts.c frames_root). */
        const char *named=s_frames_switch ? "name kid" : "name -";
        char want[160];
        snprintf(want,sizeof(want),"%s,opener,o back http://fixture.test,o disown http://fixture.test",named);
        check(os64_streq(s_landed[0].said,want),
              "opened window (exchange): its name and opener at birth, and its opener's posts arrive from it");
        check(s_nlanded==2 && os64_streq(s_landed[1].url,"http://b.test/two.html") &&
              os64_streq(s_landed[1].referrer,WINDOWS_OPENER_ADDRESS) && os64_streq(s_landed[1].initiator,"fixture.test"),
              "opened window (exchange): w.location navigates it, from the opener's address and origin");
        snprintf(want,sizeof(want),"%s opener null",named);
        check(s_nlanded==2 && os64_streq(s_landed[1].said,want),
              "opened window (exchange): its second document is born with its name, and disowned");
        check(!g.running && s_leaving!=NULL && strstr(s_leaving,"window.close")!=NULL,
              "opened window (exchange): window.close() ends its loop");
    } else if (s_window_case==WINDOWS_OPENER_GOES) {
        check(!g.running && s_leaving!=NULL && strstr(s_leaving,"(CLOSE)")!=NULL,
              "opened window (opener goes): its opener's w.close() ends its loop");
    } else {
        check(opened_orphaned(),"opened window (severed): its opener's frame ending severs its link");
    }
    /* The leaving, as main's: the page goes, then the links. */
    load_drop();
    windows_leave();
    s_sleep_real=true;
    windows_flushed();
    check(links_flushed(s_links),"opened window: its writer finishes before it exits");
    fprintf(stderr,"opened window (%s): %u checks, %u failures\n",kind,checks,failures);
    fflush(NULL);
    _exit(failures ? 1 : 0);
}

/* The opener's loop until `done` says so, or ten seconds. */
static bool windows_until(bool (*done)(void)) {
    uint64_t until=windows_wall_ms()+10000;
    while (windows_wall_ms()<until) {
        windows_pass();
        if (done()) return true;
        link_nap();
    }
    return false;
}
static bool windows_heard_back(void) { return strstr(load_log(),"w heard back http://b.test")!=NULL; }
static bool windows_disowned(void) { return strstr(load_log(),"w disowned http://b.test")!=NULL; }
static bool windows_hello(void) { return strstr(load_log(),"w hello http://b.test")!=NULL; }
static bool windows_closed_seen(void) {
    (void)frames_js("document.getElementById('cl').textContent=String(w.closed)");
    return os64_streq(frames_text_in(load_root(),"cl"),"true");
}
static unsigned s_reaped_before;
static bool windows_reaped(void) { return s_reaped>s_reaped_before; }
static bool windows_link_open(void) {
    links_info_t info;
    links_info(s_links,1,&info);
    return info.state==LINKS_OPEN;
}
static bool windows_opener_trip(void) {
    yonder_trip_t *t=fnav_trip();
    return t!=NULL && os64_streq(t->url,"http://fixture.test/elsewhere");
}
/* Every link ended and every window reaped. */
static bool windows_all_free(void) {
    for (uint32_t i=0;i<LINKS_SLOTS;i++) {
        links_info_t info; links_info(s_links,i,&info);
        if (info.state!=LINKS_FREE) return false;
    }
    links_counts_t c; links_counts(s_links,&c);
    return c.live==0;
}
/* The table goes as a window's leaving takes it: an end to every link,
 * the windows reaped, then freed (links_free wants every thread joined). */
static void windows_table_free(void) {
    if (s_links!=NULL) {
        links_leave(s_links);
        uint64_t until=windows_wall_ms()+10000;
        while (!windows_all_free() && windows_wall_ms()<until) {
            links_turn(s_links,yonder_now_us());
            children_turn();
            link_nap();
        }
        check(windows_all_free(),"windows: every link ends and every window is reaped before the table goes");
    }
    links_free(s_links);
    s_links=NULL;
    memset(s_mirrors,0,sizeof(s_mirrors));
    s_document_sent[0]='\0'; s_document_serial=0;
}

/* The opener's page, its clock moved to the links' (os64_micros, which a
 * link's reader stamps an arrival with), so what arrives is due. */
static void windows_load(const char *html) {
    load_open(html);
    now_ms=(uint64_t)clock_us/1000+1000;
    fload_settle();
}

static void windows_cases(void) {
    const char *mode=s_frames_switch ? "frames on" : "frames off";
    char name[240];
    /* A page with no open call makes no table, and its record has no
     * windows block. */
    load_open("<p id=out>plain</p><script>document.getElementById('out').textContent='ran'</script>");
    fload_settle();
    static char record[65536];
    diag_observe(load_root(),"when asked");
    yonder_diag_render(load_root()->diag,record,sizeof(record));
    snprintf(name,sizeof(name),"windows (%s): a page that opens nothing makes no link table, and its record says "
             "nothing of windows",mode);
    check(s_links==NULL && strstr(record,"\nwindows")==NULL,name);
    load_drop();

    /* POPUPS OFF: open answers null, counted, and the status line names
     * the setting. */
    s_popups=false;
    load_open(WINDOWS_OPENER);
    fload_settle();
    check(frames_js("say(String(open('http://b.test/child.html','kid')))"),"windows: the page asks for a window");
    links_counts_t c; links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): with popups = off, open answers null, the refusal is counted and the "
             "status line names popups = allow",mode);
    check(os64_streq(load_log(),"null") && c.refused_popups==1 && c.opened==0 && s_spawned==0 &&
          strstr(g.status_text,"popups = allow")!=NULL,name);
    load_drop();
    windows_table_free();

    /* THE EXCHANGE: open gives a handle; a post each way, each with
     * event.source the other's WindowProxy; the window disowns its opener;
     * w.location navigates it; it closes itself, and w.closed says so. */
    s_popups=true;
    s_window_case=WINDOWS_EXCHANGE;
    s_nlanded=0; s_landed_trip=NULL;
    s_reaped_before=s_reaped;
    windows_load(WINDOWS_OPENER);
    check(frames_js("w=open('http://b.test/child.html','kid','width=320,height=240');say(w?'handle':'null');"
                    "say('closed '+w.closed)"),"windows: the page opens a window");
    snprintf(name,sizeof(name),"windows (%s): open answers a handle, not yet closed",mode);
    check(strncmp(load_log(),"handle,closed false",19)==0,name);
    bool heard=windows_until(windows_heard_back);
    {
        links_info_t info; links_info(s_links,1,&info);
        links_message_t m; bool peek=links_message_peek(s_links,1,&m);
        fprintf(stderr,"DEBUG parent: log '%s' state %d in %lu out %lu msg arrivals %lu nodoc %lu unheard %lu peek %d "
                "at %llu now %llu\n",load_log(),(int)info.state,(unsigned long)info.in_records,(unsigned long)info.out_records,
                (unsigned long)info.arrivals[LINKS_ARRIVAL_MESSAGE],(unsigned long)info.arrivals[LINKS_ARRIVAL_NO_DOCUMENT],
                (unsigned long)info.arrivals[LINKS_ARRIVAL_UNHEARD],peek,
                peek?(unsigned long long)m.queued_us:0ull,(unsigned long long)now_ms);
    }
    snprintf(name,sizeof(name),"windows (%s): the window says hello and hears back, each post's source the "
             "other's window",mode);
    check(heard && strstr(load_log(),"w hello http://b.test,w heard back http://b.test")!=NULL,name);
    check(frames_js("w.postMessage('disown','*')") && windows_until(windows_disowned),
          "windows: the window disowns its opener, and says so first");
    check(frames_js("w.location.href='http://b.test/two.html'"),"windows: the opener sends the window elsewhere");
    snprintf(name,sizeof(name),"windows (%s): the window closes itself, and w.closed says so",mode);
    check(windows_until(windows_closed_seen),name);
    snprintf(name,sizeof(name),"windows (%s): its process is reaped, its checks passed",mode);
    check(windows_until(windows_reaped) && s_reaped_failed==0,name);
    snprintf(name,sizeof(name),"windows (%s): the record's windows block counts the window by origin",mode);
    diag_observe(load_root(),"when asked");
    yonder_diag_render(load_root()->diag,record,sizeof(record));
    check(strstr(record,"windows: an opener, popups allow")!=NULL && strstr(record,"opened 1")!=NULL &&
          strstr(record,"mirror http://b.test")!=NULL && strstr(record,"two.html")==NULL,name);
    load_drop();
    windows_table_free();

    /* THE OPENER GOES: the window's opener.location navigates the opener,
     * from the window's address and origin; then w.close() ends it. */
    s_window_case=WINDOWS_OPENER_GOES;
    s_reaped_before=s_reaped;
    windows_load(WINDOWS_OPENER);
    check(frames_js("w=open('http://b.test/child.html','kid');say(w?'handle':'null')") && windows_until(windows_hello),
          "windows: a second window says hello");
    check(frames_js("w.postMessage('go','*')"),"windows: the opener asks the window to send it elsewhere");
    bool went=windows_until(windows_opener_trip);
    yonder_trip_t *t=fnav_trip();
    snprintf(name,sizeof(name),"windows (%s): opener.location navigates the opener, from the window's address and "
             "origin, cross-site",mode);
    check(went && t!=NULL && os64_streq(t->referrer,"http://b.test/child.html") &&
          os64_streq(t->metadata.origin.host,"b.test") && t->metadata.site==WAY_SITE_CROSS_SITE,name);
    fnav_trip_drop();
    check(frames_js("w.close()") && windows_until(windows_closed_seen),"windows: w.close() closes it, and w.closed says so");
    snprintf(name,sizeof(name),"windows (%s): the closed window's process is reaped, its checks passed",mode);
    check(windows_until(windows_reaped) && s_reaped_failed==0,name);
    load_drop();
    windows_table_free();

    if (!s_frames_switch) return;
    /* A FRAME'S LINK: filed under the frame's context, severed when the
     * frame goes; and when the page goes, its cluster retired whole. */
    const char *html_type="Content-Type: text/html\r\n";
    fake_answer(NULL,"http://fixture.test/f.html",200,html_type,
                "<script>var w;function op(){w=open('http://b.test/child.html','fk');return !!w}</script>");
    s_window_case=WINDOWS_SEVERED;
    for (int retire=0;retire<2;retire++) {
        s_reaped_before=s_reaped;
        windows_load("<p id=out>-</p><iframe id=f src=f.html></iframe>");
        check(frames_js("document.getElementById('out').textContent=String(frames[0].op())") &&
              os64_streq(load_log(),"true"),"windows: a frame opens a window");
        check(windows_until(windows_link_open),"windows: the frame's link opens");
        links_info_t info; links_info(s_links,1,&info);
        check(info.context!=NULL,"windows: the frame's link is filed under its context");
        if (!retire) {
            check(frames_js("document.getElementById('f').remove()"),"windows: the frame is removed");
            links_info(s_links,1,&info);
            bool ended=info.state!=LINKS_OPEN || links_last(s_links,1,&info);
            check(ended && info.state!=LINKS_OPEN,"windows: the frame's context ending severs its link at once");
            load_drop();
        } else {
            load_drop();
            links_info(s_links,1,&info);
            bool ended=info.state!=LINKS_OPEN || links_last(s_links,1,&info);
            check(ended && info.state!=LINKS_OPEN,"windows: the page's cluster retired severs the frame's link");
        }
        snprintf(name,sizeof(name),"windows: the severed window sees its opener closed, and exits clean (%s)",
                 retire ? "retired" : "context ended");
        check(windows_until(windows_reaped) && s_reaped_failed==0,name);
        windows_table_free();
    }
    fake_fetch_reset();
}
