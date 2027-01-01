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

/* THE JAR ACROSS THE LINK (WINDOW_OPEN.md § WO.4b, as built): the window
 * opened on the opener's own site reads, at its first script, the cookie
 * its opener held before the open (its first load waits for it), sets one
 * and posts; the opener's handler reads it at once. */
#define WINDOWS_CHILD_JAR "<p id=out>-</p><script>" \
    "document.getElementById('out').textContent='first '+document.cookie;" \
    "document.cookie='js=1';opener.postMessage('set','http://fixture.test')</script>"
#define WINDOWS_OPENER_JAR "<p id=out>-</p><p id=cl>-</p><script>var w,got=[];" \
    "function say(s){got.push(s);document.getElementById('out').textContent=got.join(',')}" \
    "onmessage=function(e){say(e.data+' '+document.cookie)}</script>"

/* The opener's address: the fixture's final address (stream_head). */
#define WINDOWS_OPENER_ADDRESS "http://fixture.test/final"
enum { WINDOWS_EXCHANGE, WINDOWS_OPENER_GOES, WINDOWS_SEVERED, WINDOWS_JAR, WINDOWS_SUPERSEDE, WINDOWS_LOCAL,
       WINDOWS_SANDBOX, WINDOWS_POST };
static int s_window_case;
/* WINDOWS_POST: what the window is to send for the form aimed at it
 * (windows_post_case), set by the opener before the window is forked. A
 * multipart form's boundary is drawn as it is sent, so its body is known
 * by a piece of it. */
typedef struct {
    const char *name, *type, *body;
    size_t length;               /* 0: `body` is a piece of it */
    const char *referrer, *initiator;
    int at;                      /* which of the window's pages, from 0 */
    bool asks, drives;           /* the question first; Reload and Back after */
    bool unlinked;               /* a window with no opener */
    bool nameless;               /* its Origin is null */
    way_policy_t policy;         /* what it is asked for under */
} WindowsPost;
static WindowsPost s_window_post;
/* A form's body is not in the page's record or on the status line: the
 * cases that look for one there send this. */
#define WINDOWS_POST_PRIVATE "kept-to-itself"
/* WINDOWS_SANDBOX, the sandbox's cases and the named windows': how many
 * pages the window lands, the first of them, and the words its leaving
 * says, set by the opener before the window is forked. */
static int s_sandbox_landed;
static const char *s_sandbox_first="http://b.test/child.html";
static const char *s_sandbox_leaving;
/* The document that opens the window, and its origin's host. */
static const char *s_window_referrer=WINDOWS_OPENER_ADDRESS, *s_window_initiator="fixture.test";

/* The policies its first pages are asked for under, WAY_POLICY_UNSAID for
 * one not looked at. */
static way_policy_t s_window_words[2]={WAY_POLICY_UNSAID,WAY_POLICY_UNSAID};

/* The child's record of each page it landed: the trip's address, Referer,
 * policy and initiator, and the page's `out` as it was when the next trip
 * came. */
typedef struct {
    char url[128], referrer[128], initiator[64], said[256];
    way_policy_t policy;
    char origin[64];             /* what its Origin line would say, "" for none */
    bool posted, matches;        /* a POST; the one s_window_post says */
    way_order_t order;           /* whose order its lines go in */
} WindowsLanded;
static WindowsLanded s_landed[4];
/* What the Origin line of a trip's POST says, sent straight to `t->url`. */
static const char *trip_origin(const yonder_trip_t *t, char *out, size_t cap) {
    way_origin_t to; way_origin_of(t->url,0,&to);
    if (!way_navigation_origin(&t->metadata,t->policy,false,&to,out,cap)) out[0]='\0';
    return out;
}
/* And its Referer line, "" for none. */
static const char *trip_referer(const yonder_trip_t *t, char *out, size_t cap) {
    way_origin_t to; way_origin_of(t->url,0,&to);
    if (!way_referrer_for(t->policy,t->referrer,&to,out,cap)) out[0]='\0';
    return out;
}
static bool body_holds(const void *body, size_t length, const char *piece) {
    size_t n=strlen(piece);
    for (size_t at=0;at+n<=length;at++)
        if (memcmp((const char *)body+at,piece,n)==0) return true;
    return false;
}
/* Whether the trip sends s_window_post's type and body. */
static bool opened_post_matches(const yonder_trip_t *t) {
    const WindowsPost *want=&s_window_post;
    const os64_page_request_t *r=&t->request;
    if (!t->has_request || r->method!=OS64_PAGE_METHOD_POST || r->content_type==NULL || want->type==NULL) return false;
    if (want->length!=0)
        return os64_streq(r->content_type,want->type) && r->body_len==want->length &&
               memcmp(r->body,want->body,strlen(want->body))==0;
    if (want->body[0]=='\0') return os64_streq(r->content_type,want->type) && r->body_len==0;
    return strncmp(r->content_type,want->type,strlen(want->type))==0 &&
           r->content_type[strlen(want->type)]!='\0' && body_holds(r->body,r->body_len,want->body) &&
           body_holds(r->body,r->body_len,r->content_type+strlen(want->type));
}
static int s_nlanded;
static const void *s_landed_trip;

static const char *windows_body(const char *url) {
    if (os64_streq(url,"http://b.test/child.html")) return WINDOWS_CHILD_ONE;
    /* A form with nothing to send ends the address with a '?'. */
    if (os64_streq(url,"http://b.test/two.html") || os64_streq(url,"http://b.test/two.html?")) return WINDOWS_CHILD_TWO;
    if (os64_streq(url,"http://fixture.test/jar.html")) return WINDOWS_CHILD_JAR;
    return "<p id=out>unknown</p>";
}
/* The window's own trip, landed once with the page its address names. */
static bool opened_land(void) {
    yonder_trip_t *t=fnav_trip();
    if (t==NULL || t==s_landed_trip) return false;
    s_landed_trip=t;
    /* The page on screen's, not the stream's: the new one is coming. */
    if (s_nlanded>0) os64_strcopy(s_landed[s_nlanded-1].said,sizeof(s_landed[0].said),frames_text_in(&g.page,"out"));
    if (s_nlanded<4) {
        WindowsLanded *l=&s_landed[s_nlanded++];
        os64_strcopy(l->url,sizeof(l->url),t->url);
        os64_strcopy(l->referrer,sizeof(l->referrer),t->referrer);
        l->policy=t->policy;
        os64_strcopy(l->initiator,sizeof(l->initiator),t->metadata.origin.host);
        l->posted=t->has_request && t->request.method==OS64_PAGE_METHOD_POST;
        l->matches=opened_post_matches(t);
        if (l->posted) (void)trip_origin(t,l->origin,sizeof(l->origin));
        l->order=way_order_of(&t->metadata);
    }
    way_head_t h=stream_head("text/html","",t->has_request && t->request.method==OS64_PAGE_METHOD_POST);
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

/* The parent link's counts (slot 0). */
static links_info_t info_of_parent(void) {
    links_info_t info; links_info(s_links,0,&info);
    return info;
}

/* The window a form's POST goes to, a turn of its driving: the question its
 * document's downgrade puts is said Yes to; once its page has landed the
 * window goes, or, where the case drives it, is reloaded, sent on, and
 * taken back first. */
static char s_opened_question[WAY_SENTENCE_MAX];
static int s_opened_driven;
static void opened_post_drive(void) {
    static bool again;
    if (g.asker==ASK_REQUEST) {
        if (s_opened_driven==1) again=strstr(g.qtext,"Send the form again?")!=NULL;
        else os64_strcopy(s_opened_question,sizeof(s_opened_question),g.qtext);
        bar_answered(true);
        return;
    }
    if (g.stream.active || s_nlanded!=s_window_post.at+1+s_opened_driven) return;
    if (!s_window_post.drives || s_opened_driven==3) {
        static char record[65536];
        diag_observe(&g.page,"when asked");
        yonder_diag_render(g.page.diag,record,sizeof(record));
        check(strstr(record,WINDOWS_POST_PRIVATE)==NULL && strstr(g.status_rest,WINDOWS_POST_PRIVATE)==NULL,
              "opened window (post): its record and its status line hold nothing of the body");
        check(!s_window_post.drives || again,"opened window (post): a Reload asked before it sent the form again");
        g.running=false; s_leaving="posted";
        return;
    }
    s_opened_driven++;
    if (s_opened_driven==1) click_reload(NULL,NULL);
    else if (s_opened_driven==2) open_address("http://b.test/next.html",NAV_GO,NULL,NULL);
    else session_go(-1,WAY_BY_BROWSER,NULL);
}
static void opened_post_checks(void) {
    const WindowsPost *want=&s_window_post;
    const WindowsLanded *l=&s_landed[want->at];
    char name[240];
    snprintf(name,sizeof(name),"opened window (post, %s): it sends the form, its type and body whole, from the form's "
             "document",want->name);
    bool sent=s_nlanded>want->at && l->posted && l->matches && os64_streq(l->url,"http://b.test/post.html") &&
              os64_streq(l->referrer,want->referrer) && os64_streq(l->initiator,want->initiator) &&
              l->policy==want->policy;
    check(sent,name);
    if (!sent) fprintf(stderr,"%s: %d landed; %s posted %d matches %d from [%s] of [%s] under %d\n",name,s_nlanded,
                       l->url,l->posted,l->matches,l->referrer,l->initiator,(int)l->policy);
    const char *origin=want->nameless ? "null" : "http://fixture.test";
    snprintf(name,sizeof(name),"opened window (post, %s): its Origin is %s",want->name,origin);
    check(os64_streq(l->origin,origin),name);
    if (!os64_streq(l->origin,origin)) fprintf(stderr,"%s: [%s]\n",name,l->origin);
    snprintf(name,sizeof(name),"opened window (post, %s): its lines go in %s order",want->name,
             want->unlinked ? "the browser's" : "a page's");
    check(l->order==(want->unlinked ? WAY_ORDER_BROWSER : WAY_ORDER_NAVIGATE),name);
    snprintf(name,sizeof(name),"opened window (post, %s): %s",want->name,
             want->asks ? "asked first, the form going unencrypted from an encrypted page" : "nothing is asked");
    check((strstr(s_opened_question,"b.test would get this unencrypted - send it?")!=NULL)==want->asks &&
          (want->asks || s_opened_question[0]=='\0'),name);
    if (!want->drives) return;
    check(s_nlanded==4 && s_landed[1].posted && s_landed[1].matches && os64_streq(s_landed[1].url,l->url) &&
          os64_streq(s_landed[1].origin,origin) && s_landed[1].order==WAY_ORDER_BROWSER,
          "opened window (post): a Reload sends the same form, named or not as it was, in the browser's order");
    check(s_nlanded==4 && !s_landed[2].posted && os64_streq(s_landed[2].url,"http://b.test/next.html") &&
          !s_landed[3].posted && os64_streq(s_landed[3].url,l->url),
          "opened window (post): Back to it asks for its address alone, as Back to a form's reply does anywhere");
}

/* THE OPENED WINDOW (the child of the fork): yonder's opened role from the
 * start records on, until it leaves, then its checks and its exit. */
static void opened_main(int32_t in, int32_t out, int32_t copy) {
    /* A window that outlives its opener's run is ended by the clock. */
    alarm(30);
    for (int32_t fd=3;fd<LINK_FDS;fd++)
        if (fd!=in && fd!=out && fd!=copy && link_fd(fd)) link_close(fd);
    memset(s_link_threads,0,sizeof(s_link_threads)); pthread_mutex_init(&s_link_threads_lock,NULL);
    memset(s_link_bells,0,sizeof(s_link_bells)); pthread_mutex_init(&s_link_bells_lock,NULL);
    /* The opener's table and page are the opener's: this window starts
     * with neither, as a new process does. */
    s_links=NULL; memset(s_mirrors,0,sizeof(s_mirrors)); s_document_sent[0]='\0'; s_document_serial=0;
    load_drop();
    checks=failures=0;
    s_opened=true; s_popups=LINKS_POPUPS_ALLOW; s_leaving=NULL;
    /* Its jar is its own, empty, with no file (the copy forked is the
     * opener's), and its clock is the links' (os64_micros), so the hold's
     * deadline is ahead of it. */
    s_cookies=NULL;
    stream_window(); g.scripts_on=true; g.script_ms=5000; g.modern=true; g.running=true;
    bool jarred=s_window_case==WINDOWS_JAR || s_window_case==WINDOWS_SUPERSEDE || s_window_case==WINDOWS_LOCAL;
    if (jarred) { g.way.jar=way_jar_new(); now_ms=(uint64_t)clock_us/1000; }
    links_start_read(in,&s_start);
    check(s_start.ok,"opened window: its start reads whole off its slot 0");
    windows_start(in,out,copy);
    const bool unlinked=s_window_case==WINDOWS_POST && s_window_post.unlinked;
    if (unlinked) check(s_links==NULL,"opened window: one with no opener has no link");
    else check(s_links!=NULL && links_parent(s_links)!=LINKS_NO_TOKEN,"opened window: its parent link is made");
    if (jarred)
        check(s_start_held && fnav_trip()==NULL,
              "opened window (jar): HELLO says its opener's cookies follow, and its first load waits for them");
    /* The opener's END and its NAVIGATE (w.location, once the link is
     * open) both reach the reader before the first turn, which takes them
     * together. */
    if (s_window_case==WINDOWS_SUPERSEDE) nanosleep(&(struct timespec){1,0},NULL);
    /* The person types an address while the first load waits. */
    if (s_window_case==WINDOWS_LOCAL) open_address("http://b.test/two.html",NAV_GO,NULL,NULL);
    uint64_t until=windows_wall_ms()+10000;
    while (g.running && windows_wall_ms()<until) {
        bool landed=opened_land();
        windows_pass();
        if (s_window_case==WINDOWS_SEVERED && opened_orphaned()) break;
        if (s_window_case==WINDOWS_POST) opened_post_drive();
        if (!landed) link_nap();
    }
    if (s_nlanded>0) snprintf(s_landed[s_nlanded-1].said,sizeof(s_landed[0].said),"%s",load_log());
    const char *kind=s_window_case==WINDOWS_EXCHANGE ? "exchange" : s_window_case==WINDOWS_OPENER_GOES ? "opener goes"
                     : s_window_case==WINDOWS_JAR ? "jar" : s_window_case==WINDOWS_SUPERSEDE ? "superseded"
                     : s_window_case==WINDOWS_LOCAL ? "typed" : s_window_case==WINDOWS_SANDBOX ? "sandbox"
                     : s_window_case==WINDOWS_POST ? "post" : "severed";
    char name[200];
    if (s_window_case==WINDOWS_POST) {
        opened_post_checks();
    } else if (s_window_case==WINDOWS_SANDBOX) {
        snprintf(name,sizeof(name),"opened window (sandbox): it lands %d page%s, %s first, and its loop ends "
                 "by %s",s_sandbox_landed,s_sandbox_landed==1 ? "" : "s",s_sandbox_first+14,s_sandbox_leaving);
        check(s_nlanded==s_sandbox_landed && os64_streq(s_landed[0].url,s_sandbox_first) && !g.running &&
              s_leaving!=NULL && strstr(s_leaving,s_sandbox_leaving)!=NULL,name);
        if (s_nlanded!=s_sandbox_landed || s_leaving==NULL || strstr(s_leaving,s_sandbox_leaving)==NULL)
            fprintf(stderr,"opened window (sandbox): landed %d, leaving %s\n",s_nlanded,s_leaving ? s_leaving : "-");
        for (int i=0;i<2;i++) {
            if (s_window_words[i]==WAY_POLICY_UNSAID) continue;
            const char *got=way_policy_name(s_landed[i].policy), *want=way_policy_name(s_window_words[i]);
            snprintf(name,sizeof(name),"opened window: its page %d names its opener under %s (got %s)",i+1,want,got);
            bool named=s_nlanded>i && s_landed[i].policy==s_window_words[i] &&
                       os64_streq(s_landed[i].referrer,WINDOWS_OPENER_ADDRESS);
            check(named,name);
            if (!named) fprintf(stderr,"%s\n",name);
        }
    } else if (s_window_case==WINDOWS_LOCAL) {
        check(s_nlanded==1 && os64_streq(s_landed[0].url,"http://b.test/two.html") &&
              os64_streq(s_landed[0].referrer,""),
              "opened window (typed): its first page is the address typed while it waited, with no Referer");
    } else {
        snprintf(name,sizeof(name),"opened window (%s): its first page is its opener's navigation, from the "
                 "opener's address and origin",kind);
        const char *first=s_window_case==WINDOWS_JAR ? "http://fixture.test/jar.html"
                          : s_window_case==WINDOWS_SUPERSEDE ? "http://b.test/two.html" : "http://b.test/child.html";
        check(s_nlanded>=1 && os64_streq(s_landed[0].url,first) &&
              os64_streq(s_landed[0].referrer,s_window_referrer) &&
              os64_streq(s_landed[0].initiator,s_window_initiator),
              name);
        if (failures) fprintf(stderr,"opened window: %s from %s of %s\n",s_landed[0].url,s_landed[0].referrer,
                              s_landed[0].initiator);
    }
    if (s_window_case==WINDOWS_JAR) {
        check(s_nlanded>=1 && os64_streq(s_landed[0].said,"first sid=1"),
              "opened window (jar): its first script reads the cookie its opener held before the open");
        links_counts_t c; links_counts(s_links,&c);
        links_info_t up=info_of_parent();
        check(c.hold_end==1 && c.hold_ended==0 && c.hold_late==0 && up.jar_heard_records>=1 && up.jar_told_records>=1 &&
              up.jar_refused==0,
              "opened window (jar): the wait ended at the opener's END, counted; it heard its opener and told it");
        check(!g.running && s_leaving!=NULL && strstr(s_leaving,"(CLOSE)")!=NULL,
              "opened window (jar): its opener's w.close() ends its loop");
    } else if (s_window_case==WINDOWS_LOCAL) {
        links_counts_t c; links_counts(s_links,&c);
        check(c.hold_superseded==1 && c.hold_end==0 && c.hold_ended==0 && c.hold_late==0,
              "opened window (typed): the held start is dropped for the address typed, counted");
        check(!g.running && s_leaving!=NULL && strstr(s_leaving,"window.close")!=NULL,
              "opened window (typed): the page it landed closes it");
    } else if (s_window_case==WINDOWS_SUPERSEDE) {
        links_counts_t c; links_counts(s_links,&c);
        check(c.hold_superseded==1 && c.hold_end==0 && c.hold_ended==0 && c.hold_late==0 && s_nlanded==1,
              "opened window (superseded): the held start is dropped for its opener's w.location, counted");
        check(!g.running && s_leaving!=NULL && strstr(s_leaving,"window.close")!=NULL,
              "opened window (superseded): the page it landed closes it");
    } else if (s_window_case==WINDOWS_EXCHANGE) {
        /* The window's name is carried to each of its documents, frames on
         * or off (yonder.c § The window's name). */
        const char *named="name kid";
        char want[160];
        snprintf(want,sizeof(want),"%s,opener,o back http://fixture.test,o back http://fixture.test,"
                 "o back http://fixture.test,o disown http://fixture.test",named);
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
    } else if (s_window_case==WINDOWS_SEVERED) {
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
static bool windows_t1_said(void) { return strstr(load_log(),"t1")!=NULL; }
static bool windows_heard_twice(void) {
    const char *first=strstr(load_log(),"w heard back");
    return first!=NULL && strstr(first+1,"w heard back")!=NULL && strstr(load_log(),"t2")!=NULL;
}
/* `code` run in the page on screen, and no turn taken. */
static bool windows_js(const char *code) {
    char address[512];
    snprintf(address,sizeof(address),"javascript:void(function(){%s}())",code);
    os64_js_outcome_t out;
    return yonder_scripts_address(page_scripts(&g.page),address,NULL) && yonder_scripts_step(page_scripts(&g.page),&out);
}
/* The window's next message is at its reader, and no turn taken. */
static bool windows_message_waits(void) {
    for (uint64_t until=windows_wall_ms()+10000;windows_wall_ms()<until;link_nap()) {
        windows_turn();
        if (windows_message_at(NULL,NULL)!=YONDER_NEVER) return true;
    }
    return false;
}
static bool windows_disowned(void) { return strstr(load_log(),"w disowned http://b.test")!=NULL; }
static bool windows_hello(void) { return strstr(load_log(),"w hello http://b.test")!=NULL; }
static bool windows_closed_seen(void) {
    (void)frames_js("document.getElementById('cl').textContent=String(w.closed)");
    return os64_streq(frames_text_in(load_root(),"cl"),"true");
}
/* The reaps and the failed ones before a case's window starts. */
static unsigned s_reaped_before, s_failed_before;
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
        bool free=windows_all_free();
        check(free,"windows: every link ends and every window is reaped before the table goes");
        /* A thread still running would read the table freed under it. */
        if (!free) { s_links=NULL; return; }
    }
    links_free(s_links);
    s_links=NULL;
    memset(s_mirrors,0,sizeof(s_mirrors));
    s_document_sent[0]='\0'; s_document_serial=0;
}

/* The opener's page, its clock moved to the links' (os64_micros, which a
 * link's reader stamps an arrival with), so what arrives is due, and the
 * person's press on it given, so `popups = allow` opens unasked. */
static void windows_load(const char *html) {
    load_open(html);
    now_ms=(uint64_t)clock_us/1000+1000;
    fload_settle();
    yonder_scripts_activate(page_host(&g.page));
}

/* The opener's jar case (WINDOWS_CHILD_JAR): a real jar and cookie file
 * for this window, document.cookie reading and setting them. */
static void windows_jar_hear(const char *line) {
    os64_url_t u;
    if (os64_url_parse("http://fixture.test/",&u)==OS64_URL_OK)
        way_jar_hear(g.way.jar,&u,false,line,strlen(line),js_test_clock.epoch);
}
static bool windows_jar_heard(void) { return strstr(load_log(),"set ")!=NULL; }
static void windows_jar_case(const char *mode) {
    char name[240];
    static char record[65536];
    s_window_case=WINDOWS_JAR;
    s_nlanded=0; s_landed_trip=NULL;
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    windows_load(WINDOWS_OPENER_JAR);
    int dirs=nfake_dirs;
    snprintf(fake_dirs[nfake_dirs++],256,"/tmp/profile");
    fake_cookie_real=true;
    g.way.jar=way_jar_new();
    s_cookies=yonder_cookies_new(g.way.jar,"/tmp/profile",YONDER_COOKIES_ON);
    windows_jar_hear("sid=1");
    check(frames_js("w=open('http://fixture.test/jar.html','j');say(w?'handle':'null')") && s_links!=NULL,
          "windows (jar): the page opens a window on its own site, holding a session cookie");
    snprintf(name,sizeof(name),"windows (%s, jar): the window's cookie, set just before it posted, is the opener's "
             "when its handler runs",mode);
    check(windows_until(windows_jar_heard) && strstr(load_log(),"set ")!=NULL && strstr(load_log(),"js=1")!=NULL,name);

    /* THE ORDER AROUND A SAVE, through yonder's own turns: a change the
     * pace holds back is told by the cookie file's turn before it writes. */
    links_info_t before,paced,held,saved;
    links_info(s_links,1,&before);
    now_ms+=1000;
    windows_jar_hear("c4=a; Max-Age=100000");
    windows_turn();
    links_info(s_links,1,&paced);
    windows_jar_hear("c4=b; Max-Age=100000");
    windows_turn();
    links_info(s_links,1,&held);
    int writes=fake_writes;
    cookies_turn();
    links_info(s_links,1,&saved);
    snprintf(name,sizeof(name),"windows (%s, jar): a change the pace holds back is told before the cookie file is "
             "written, in the same turn",mode);
    check(paced.jar_told_records==before.jar_told_records+1 && held.jar_told_records==paced.jar_told_records &&
          saved.jar_told_records==held.jar_told_records+1 && fake_writes>writes &&
          strstr(fake_text("/tmp/profile/cookies"),"\tc4\tb")!=NULL,name);

    /* The record counts the jar's changes, and names no cookie. */
    diag_observe(load_root(),"when asked");
    yonder_diag_render(load_root()->diag,record,sizeof(record));
    snprintf(name,sizeof(name),"windows (%s, jar): the record counts what the jar told and heard, and names no "
             "cookie",mode);
    check(strstr(record,"jar told ")!=NULL && strstr(record,"heard 1/1")!=NULL &&
          strstr(record,"first load held:")!=NULL && strstr(record,"sid=")==NULL && strstr(record,"js=")==NULL &&
          strstr(record,"c4=")==NULL,name);

    check(frames_js("w.close()") && windows_until(windows_closed_seen),"windows (jar): w.close() closes it");
    snprintf(name,sizeof(name),"windows (%s, jar): its process is reaped, its checks passed",mode);
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);
    load_drop();
    windows_table_free();
    yonder_cookies_free(s_cookies);
    s_cookies=NULL;
    way_jar_free(g.way.jar);
    g.way.jar=NULL;
    fake_cookie_real=false;
    nfake_dirs=dirs;
}

/* A WINDOW SENT ELSEWHERE while its first load is held (the sign-in shape:
 * a window opened inside the click, w.location when a fetch answers). The
 * opener's jar is empty, and HELLO still says a tell follows, so the
 * window holds its start; the opener's NAVIGATE, applied in the turn that
 * applies END, replaces it (links_hold's SUPERSEDED). With `typed`, the
 * opener sends nothing more and the window's own navigation, an address
 * typed while it waits, replaces it instead (links_hold_supersede). The
 * start's address is a page and not about:blank: a blank start made after
 * the trip would leave the trip running, and a page's would replace it. */
static void windows_supersede_case(const char *mode, bool typed) {
    char name[240];
    const char *kind=typed ? "typed" : "superseded";
    s_popups=LINKS_POPUPS_ALLOW;
    s_window_case=typed ? WINDOWS_LOCAL : WINDOWS_SUPERSEDE;
    s_nlanded=0; s_landed_trip=NULL;
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    windows_load(WINDOWS_OPENER);
    g.way.jar=way_jar_new();
    check(frames_js("w=open('http://b.test/child.html','sup');say(w?'handle':'null')") && s_links!=NULL,
          "windows (superseded): the page opens a window, holding an empty jar");
    check(windows_until(windows_link_open),"windows (superseded): its link opens");
    if (!typed)
        check(frames_js("w.location.href='http://b.test/two.html'"),
              "windows (superseded): the opener sends it elsewhere");
    snprintf(name,sizeof(name),"windows (%s, %s): the window lands the second address, not its held start, and "
             "closes itself; its process is reaped, its checks passed",mode,kind);
    check(windows_until(windows_closed_seen) && windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);
    load_drop();
    windows_table_free();
    way_jar_free(g.way.jar);
    g.way.jar=NULL;
}

/* THE OPENER POLICY AT A HEAD (yonder.c coop_commit): the opener's own
 * navigation meets a head whose policy switches. The cut is made as the
 * head is taken; the window's policy moves, and the switch clears the
 * window's name, only when the page on screen departs for the new one, and
 * a load that ends with no page, or that a second navigation replaces,
 * leaves them as they were. */
static void windows_policy_head(const char *url, const char *type, way_coop_t coop) {
    way_head_t h=stream_head(type,"",false);
    os64_strcopy(h.url,sizeof(h.url),url);
    h.opener_policy=coop;
    yonder_mail_post_head(g.stream.mail,&h);
    (void)stream_turn();
}
static void windows_policy_case(const char *mode) {
    char name[240];
    s_window_case=WINDOWS_SEVERED;
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    windows_load(WINDOWS_OPENER);
    way_coop_doc_t was=s_coop;
    check(was.coop==WAY_COOP_UNSAFE_NONE && !was.initial_blank,"policy: the page landed is unsafe-none, its own");
    check(frames_js("w=open('http://b.test/child.html','kid');say(w?'handle':'null')") && windows_until(windows_link_open),
          "policy: the page opens a window, linked");

    /* A text body's head: the old page is still on screen when it is taken. */
    check(frames_js("name='named';location.href='http://fixture.test/coop'") && fnav_until_trip()!=NULL,
          "policy: the opener names its window and leaves");
    uint64_t switches=s_coop_switches;
    windows_policy_head("http://fixture.test/coop","text/plain",WAY_COOP_SAME_ORIGIN);
    links_info_t info; links_info(s_links,1,&info);
    links_counts_t c; links_counts(s_links,&c);
    size_t held_length=0;
    const char *held=yonder_scripts_window_name(g.page.scripts,&held_length);
    snprintf(name,sizeof(name),"policy (%s): a head that switches cuts every link as it is taken and is counted, and "
             "the page on screen keeps the window's name",mode);
    check(info.state==LINKS_SEVERED && c.severed_by_policy==1 && s_coop_switches==switches+1 && held &&
          held_length==5 && !memcmp(held,"named",5) && s_window_name==NULL,
          name);
    windows_turn();
    /* The old page is still g.page while the new one streams. */
    check(frames_js("document.getElementById('cl').textContent=String(w.closed)") &&
          os64_streq(frames_text_in(&g.page,"cl"),"true"),
          "policy: the old page's w.closed reads true at the window's next turn");
    check(g.stream.coop_owed && s_coop.coop==was.coop && way_origin_same(&s_coop.origin,&was.origin),
          "policy: the window's policy waits for the page on screen to depart");
    fnav_trip_drop();
    held=yonder_scripts_window_name(g.page.scripts,&held_length);
    check(s_coop.coop==was.coop && way_origin_same(&s_coop.origin,&was.origin) && !g.stream.coop_owed &&
          held && held_length==5 && !memcmp(held,"named",5),
          "policy: a load that ends with no page leaves the window's policy and its name as they were");
    snprintf(name,sizeof(name),"policy (%s): the severed window sees its opener closed, and exits clean",mode);
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);

    /* An HTML head: its page departs the old one at once, and the policy
     * moves with it. */
    check(frames_js("location.href='http://fixture.test/so'") && fnav_until_trip()!=NULL,"policy: the opener leaves again");
    windows_policy_head("http://fixture.test/so","text/html",WAY_COOP_SAME_ORIGIN);
    way_origin_t fixture; way_origin_of("http://fixture.test/",0,&fixture);
    check(s_coop.coop==WAY_COOP_SAME_ORIGIN && way_origin_same(&s_coop.origin,&fixture) && !g.stream.coop_owed,
          "policy: a page that departs the old one takes its head's policy");
    snprintf(name,sizeof(name),"policy (%s): the switch clears the window's name as the page departs for it",mode);
    check(s_window_name==NULL && s_window_name_length==0,name);
    stream_post_body((const uint8_t *)"<p id=out>so</p>",16,YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    (void)loop_settle();

    /* A pending policy goes with its trip: a second navigation started
     * before the first's page departs replaces it. */
    check(frames_js("location.href='http://fixture.test/first'") && fnav_until_trip()!=NULL,"policy: a first trip");
    windows_policy_head("http://fixture.test/first","text/plain",WAY_COOP_UNSAFE_NONE);
    check(g.stream.coop_owed && g.stream.coop.coop==WAY_COOP_UNSAFE_NONE && s_coop.coop==WAY_COOP_SAME_ORIGIN,
          "policy: the first head's policy is pending");
    fnav_trip_drop();
    check(frames_js("location.href='http://fixture.test/second'") && fnav_until_trip()!=NULL && !g.stream.coop_owed,
          "policy: a second trip starts with nothing pending");
    windows_policy_head("http://fixture.test/second","text/html",WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS);
    check(s_coop.coop==WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS,"policy: the second head's page takes its own policy");
    stream_post_body((const uint8_t *)"<p id=out>2</p>",15,YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    (void)loop_settle();
    load_drop();
    windows_table_free();
    s_coop=(way_coop_doc_t){WAY_COOP_UNSAFE_NONE,{.opaque=true},true};
    window_name_keep(NULL,0);
}

/* THE QUESTION (WINDOW_OPEN.md § WO.5, as built): under ask, open answers
 * a handle at once and the bar asks; nothing starts before Yes, and a
 * second ask while it is up is refused. A No closes the handle and marks
 * the page, whose next ask with no press is refused; a press asks again,
 * and the page going withdraws that question. Under allow, a page nobody
 * has used is asked. */
static void windows_question_case(const char *mode) {
    char name[240];
    static char record[65536];
    links_counts_t c;
    s_popups=LINKS_POPUPS_ASK;
    s_window_case=WINDOWS_OPENER_GOES;
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    unsigned spawned=s_spawned;
    windows_load(WINDOWS_OPENER);
    check(frames_js("w=open('http://b.test/child.html','kid');say(w?'handle':'null');say('closed '+w.closed)"),
          "windows: a page asks under ask");
    for (int i=0;i<3;i++) windows_pass();
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): under ask, open answers a handle at once, not closed; the bar asks "
             "in the opener's words and nothing starts",mode);
    check(strncmp(load_log(),"handle,closed false",19)==0 && g.asker==ASK_WINDOW && c.asked==1 &&
          s_spawned==spawned && strstr(g.qtext,"http://fixture.test wants to open a window at b.test")!=NULL,name);
    check(frames_js("say(String(open('http://b.test/child.html','other')))"),"windows: a second ask while one is up");
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): a second ask while the bar is up answers null, counted",mode);
    check(strstr(load_log(),",null")!=NULL && c.refused_busy==1 && c.asked==1 && g.asker==ASK_WINDOW,name);
    bar_answered(true);
    snprintf(name,sizeof(name),"windows (%s): Yes starts the window, which says hello",mode);
    check(windows_until(windows_hello) && s_spawned==spawned+1,name);
    check(frames_js("w.close()") && windows_until(windows_closed_seen),"windows: the window asked for closes");
    snprintf(name,sizeof(name),"windows (%s): the window Yes started is reaped, its checks passed",mode);
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);
    links_counts(s_links,&c);
    check(c.answered_yes==1 && c.answered_no==0,"windows: the Yes is counted");
    load_drop();
    windows_table_free();

    /* No, then the after-No rule, then a press asking again. */
    spawned=s_spawned;
    windows_load(WINDOWS_OPENER);
    check(frames_js("w=open('http://b.test/child.html','kid');say(w?'handle':'null')") && g.asker==ASK_WINDOW,
          "windows: the page asks again");
    bar_answered(false);
    windows_pass();
    check(frames_js("say('closed '+w.closed);say(String(open('http://b.test/child.html','again')))"),
          "windows: after the No, the page reads its handle and asks with no press");
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): No closes the handle; the page's next ask with no press answers null, "
             "counted, and the status line says a press asks again",mode);
    check(os64_streq(load_log(),"handle,closed true,null") && c.answered_no==1 && c.refused_after_no==1 &&
          c.asked==1 && g.asker==ASK_NONE && s_spawned==spawned && strstr(g.status_text,"after a No")!=NULL,name);
    yonder_scripts_activate(page_host(&g.page));
    check(frames_js("say(String(!!open('http://b.test/child.html','pressed')))"),"windows: the page asks at a press");
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): after a No, a press asks again",mode);
    check(strstr(load_log(),",true")!=NULL && c.asked==2 && g.asker==ASK_WINDOW,name);
    diag_observe(load_root(),"when asked");
    yonder_diag_render(load_root()->diag,record,sizeof(record));
    snprintf(name,sizeof(name),"windows (%s): the record's questions line counts the asks and the answers",mode);
    check(strstr(record,"questions: asked 2: yes 0, no 1, withdrawn 0; refused: off 0, a question up 0, after a No 1")
          !=NULL,name);
    load_drop();
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): the page going withdraws its question, and nothing starts",mode);
    check(c.withdrawn==1 && g.asker==ASK_NONE && g.window_token==LINKS_NO_TOKEN && s_spawned==spawned,name);
    windows_table_free();

    /* Allow, a page nobody has used: asked, and Esc's No answers it. */
    s_popups=LINKS_POPUPS_ALLOW;
    load_open(WINDOWS_OPENER);
    now_ms=(uint64_t)clock_us/1000+1000;
    fload_settle();
    check(frames_js("w=open('http://b.test/child.html','kid');say(w?'handle':'null')"),
          "windows: an untouched page asks under allow");
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): under allow, a page nobody has used is asked",mode);
    check(os64_streq(load_log(),"handle") && c.asked==1 && g.asker==ASK_WINDOW && s_spawned==spawned,name);
    bar_answered(false);
    links_counts(s_links,&c);
    check(c.answered_no==1 && g.asker==ASK_NONE && s_spawned==spawned,"windows: its No starts nothing");
    load_drop();
    windows_table_free();
}

/* A LINK AIMED AT _blank (WINDOW_OPEN.md § 4): a script's click() is asked
 * about under ask; the person's own press is not, and starts an unlinked
 * window (refused at its spawn here, so no copy of this process runs a
 * window with no link). */
static void windows_link_door_case(const char *mode) {
    char name[240];
    links_counts_t c;
    s_popups=LINKS_POPUPS_ASK;
    unsigned spawned=s_spawned;
    load_open("<p id=out>-</p><p><a id=c href=http://b.test/alone.html target=_blank>a window</a></p>");
    now_ms=(uint64_t)clock_us/1000+1000;
    fload_settle();
    check(frames_js("document.getElementById('c').click()"),"windows: a script clicks a link aimed at _blank");
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): under ask, a script's click() on a _blank link is asked about, and "
             "the page stays",mode);
    check(s_links!=NULL && c.asked==1 && g.asker==ASK_WINDOW && s_spawned==spawned &&
          fnav_trip()==NULL,name);
    bar_answered(false);
    s_spawn_refuse=1;
    input_click_at("c");
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): the person's own press on it is not asked about: its unlinked window "
             "is started, and the page stays",mode);
    check(c.asked==1 && c.spawn_failed==1 && g.asker==ASK_NONE && s_spawn_refuse==0 &&
          fnav_trip()==NULL,name);
    load_drop();
    windows_table_free();
    /* A frame offered as a link to its document, under a base target. */
    load_open("<base target=_blank><p id=out>-</p><iframe src=http://b.test/alone.html></iframe>");
    fload_settle();
    s_spawn_refuse=1;
    follow_link(0);
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): a frame's own row, pressed under a _blank base target, starts a window "
             "and the page stays",mode);
    check(s_links!=NULL && c.spawn_failed==1 && fnav_trip()==NULL,name);
    s_spawn_refuse=0;
    load_drop();
    windows_table_free();
    s_popups=LINKS_POPUPS_ALLOW;
}

/* A LINK OR A FORM AIMED AT A WINDOW BY ITS NAME (yonder.c windows_aimed,
 * links.c find_named): the first opens one, linked, and what names it after
 * goes there. The window's own checks are WINDOWS_SANDBOX's: how many pages
 * it landed, and why it left. `c` is the page's link, `m` its form. */
#define WINDOWS_NAMED WINDOWS_OPENER "<style>a,button{display:block;width:100px;height:20px}</style>" \
    "<a id=c href=http://b.test/child.html target=kid>a link</a><form id=m action=http://b.test/two.html target=kid>" \
    "<button id=b>a form</button></form><script>var c=document.getElementById('c'),m=document.getElementById('m')</script>"
static links_info_t windows_info(uint32_t slot) {
    links_info_t info;
    memset(&info,0,sizeof(info));
    if (s_links!=NULL) links_info(s_links,slot,&info);
    return info;
}
static links_counts_t windows_counts(void) {
    links_counts_t c;
    memset(&c,0,sizeof(c));
    if (s_links!=NULL) links_counts(s_links,&c);
    return c;
}
/* The records written to the first window, waited for. */
static uint64_t s_windows_sent;
static bool windows_sent(void) { return windows_info(1).out_records>=s_windows_sent; }
/* The first window landed again: child.html says hello from its script and
 * its document is told after, two records a landing. An address sent to a
 * window whose last has not landed takes its place. */
static uint64_t s_windows_heard;
static bool windows_landed(void) { return windows_info(1).in_records>=s_windows_heard+2; }
static bool windows_said_hello(void) { return strstr(load_log(),"hello http://b.test")!=NULL; }
static void windows_named_open(const char *html, int landed, const char *leaving) {
    s_window_case=WINDOWS_SANDBOX;
    s_sandbox_landed=landed; s_sandbox_leaving=leaving;
    s_sandbox_first="http://b.test/child.html";
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    s_spawn_refuse=0;
    s_popups=LINKS_POPUPS_ALLOW;
    windows_load(html);
}
static void windows_named_over(const char *name) {
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);
    load_drop();
    windows_table_free();
}

static void windows_named_case(const char *mode) {
    char name[240];
    links_counts_t c;

    /* The page's link opens it, linked; its form of that name goes there,
     * and so does a script's open; a later link opens another. */
    windows_named_open(WINDOWS_NAMED,2,"window.close");
    check(frames_js("c.click()"),"named windows: a script clicks a link aimed at a name");
    c=windows_counts();
    snprintf(name,sizeof(name),"named windows (%s): a link to a name nobody has opens a window, and the page stays",mode);
    check(c.opened==1 && c.unlinked==0 && c.asked==0 && fnav_trip()==NULL && windows_info(1).context==NULL,name);
    snprintf(name,sizeof(name),"named windows (%s): it has the page for its opener, whose messages reach the page",mode);
    check(windows_until(windows_said_hello),name);
    check(frames_js("w=open('','kid');say(w?'found':'null')"),"named windows: the page opens the name");
    snprintf(name,sizeof(name),"named windows (%s): window.open of the name finds the window a link opened",mode);
    check(windows_counts().found==1 && windows_counts().opened==1 && strstr(load_log(),",found")!=NULL,name);
    check(frames_js("m.submit()"),"named windows: the page's form of that name is sent");
    snprintf(name,sizeof(name),"named windows (%s): a GET form of the name goes to that window",mode);
    check(windows_counts().found==2 && windows_counts().opened==1 && fnav_trip()==NULL,name);
    check(windows_until(windows_closed_seen),"named windows: the page the form sent it to closes it");
    s_spawn_refuse=1;
    check(frames_js("c.click()"),"named windows: the link again");
    snprintf(name,sizeof(name),"named windows (%s): once it is closed, the name opens another",mode);
    check(windows_counts().found==2 && windows_counts().opened==2,name);
    windows_pass();
    snprintf(name,sizeof(name),"named windows (%s): the window landed the link's page and the form's, and closed itself",mode);
    windows_named_over(name);

    /* Two in one task are one window, at the second's address. */
    windows_named_open(WINDOWS_NAMED,1,"window.close");
    s_sandbox_first="http://b.test/two.html";
    check(frames_js("c.click();c.href='http://b.test/two.html';c.click()"),"named windows: two clicks in one task");
    snprintf(name,sizeof(name),"named windows (%s): two links to a name in one task are one window",mode);
    check(windows_counts().opened==1 && windows_counts().found==1,name);
    snprintf(name,sizeof(name),"named windows (%s): at the second's address alone",mode);
    windows_named_over(name);

    /* A person's press that finds it raises it, and a script's does not. */
    windows_named_open(WINDOWS_NAMED,3,"(CLOSE)");
    input_click_at("c");
    check(windows_counts().opened==1 && windows_until(windows_said_hello),"named windows: a press opens a window");
    /* The page answers no message from here, so what it writes to the
     * window is what the links send. */
    check(frames_js("onmessage=null"),"named windows: the page answers no more");
    for (int i=0;i<20;i++) { windows_pass(); link_nap(); }
    s_windows_sent=windows_info(1).out_records+1;
    uint64_t base=windows_info(1).out_records;
    s_windows_heard=windows_info(1).in_records;
    check(frames_js("c.click()") && windows_until(windows_sent),"named windows: a script's click finds it");
    check(windows_until(windows_landed),"named windows: the window lands the script's address");
    for (int i=0;i<20;i++) { windows_pass(); link_nap(); }
    uint64_t scripted=windows_info(1).out_records-base;
    base=windows_info(1).out_records;
    s_windows_sent=base+2;
    s_windows_heard=windows_info(1).in_records;
    input_click_at("c");
    snprintf(name,sizeof(name),"named windows (%s): a script's link sends the window an address, a press an address and "
             "the focus",mode);
    check(scripted==1 && windows_until(windows_sent) && windows_info(1).out_records==base+2 &&
          windows_counts().found==2 && windows_counts().opened==1,name);
    check(windows_until(windows_landed),"named windows: and the press's");
    check(frames_js("w=open('','kid');w.close()"),"named windows: the page closes it");
    windows_named_over("named windows: the window landed three times, and its opener closed it");

    /* rel: a window with no opener is not one the name finds. */
    windows_named_open(WINDOWS_NAMED,0,"-");
    for (int i=0;i<2;i++) {
        s_spawn_refuse=1;
        check(frames_js("c.rel='noopener';c.click()"),"named windows: a noopener link to a name");
    }
    snprintf(name,sizeof(name),"named windows (%s): rel=noopener opens another each time, unlinked",mode);
    check(windows_counts().spawn_failed==2 && windows_counts().found==0 && windows_counts().opened==0,name);
    load_drop(); windows_table_free();
    s_spawn_refuse=0;

    /* _blank with rel=opener, from a page with a frame: filed as the
     * page's own, so the window's messages and its opener.location reach
     * it. */
    fake_answer(NULL,"http://fixture.test/f.html",200,"Content-Type: text/html\r\n","<p id=x>-</p>");
    windows_named_open(WINDOWS_OPENER "<a id=c href=http://b.test/child.html target=_blank rel=opener>l</a>"
                       "<iframe id=f src=f.html></iframe>",1,"(CLOSE)");
    check(frames_js("try{frames[0].name}catch(e){}document.getElementById('c').click()"),
          "named windows: a rel=opener link on a page with a frame");
    snprintf(name,sizeof(name),"named windows (%s): a rel=opener window's messages reach a page that has a frame",mode);
    check(windows_info(1).context==NULL && windows_until(windows_said_hello),name);
    check(links_close(s_links,windows_info(1).token,yonder_now_us())==LINKS_OK,"named windows: it is closed");
    windows_named_over("named windows: the rel=opener window landed one page and ended");

    /* THE QUESTION names where the window goes: a second link of the name
     * while it is up moves the window asked for, and the bar says so. */
    s_popups=LINKS_POPUPS_ASK;
    s_spawn_refuse=0;
    windows_load(WINDOWS_NAMED);
    s_popups=LINKS_POPUPS_ASK;
    check(frames_js("c.click()") && g.asker==ASK_WINDOW,"named windows: a script's link asks under ask");
    /* Seen, and so ready for a Yes: other words have to be seen too before
     * the bar takes one. */
    yonder_bar_settled(&g.bar);
    bool first=g.bar.armed && strstr(g.qtext,"open a window at b.test.")!=NULL;
    check(frames_js("c.href='http://c.test/x';c.click()"),"named windows: the link again, to another host");
    snprintf(name,sizeof(name),"named windows (%s): the question names the host the window will go to, the last asked",mode);
    check(first && g.asker==ASK_WINDOW && strstr(g.qtext,"open a window at c.test.")!=NULL && windows_counts().asked==1 &&
          windows_counts().found==1 && !g.bar.armed,name);
    check(frames_js("w=open('','kid');w.location.href='http://d.test/y'"),"named windows: and its location set");
    snprintf(name,sizeof(name),"named windows (%s): and the host its location is set to",mode);
    check(g.asker==ASK_WINDOW && strstr(g.qtext,"open a window at d.test.")!=NULL,name);
    bar_answered(false);
    check(frames_js("c.click()"),"named windows: the link after a No");
    snprintf(name,sizeof(name),"named windows (%s): after a No the link opens nothing and the page stays",mode);
    check(g.asker==ASK_NONE && windows_counts().refused_after_no==1 && fnav_trip()==NULL,name);
    load_drop(); windows_table_free();

    /* A PERSON'S PRESS on the link while that question is up, or owed to a
     * page not yet shown, is its Yes. */
    for (int owed=0;owed<2;owed++) {
        windows_load(WINDOWS_NAMED);
        s_popups=LINKS_POPUPS_ASK;
        check(frames_js("c.click()") && g.asker==ASK_WINDOW,"named windows: a script's link asks again");
        if (owed) {
            links_token_t token=g.window_token; yonder_scripts_t *host=g.window_host;
            g.asker=ASK_NONE; yonder_bar_lower(&g.bar); bar_show(false);
            window_question_ask(token,host,false,"owed");
            check(frames_js("c.href='http://c.test/x';c.click()"),"named windows: a script's link while it is owed");
            snprintf(name,sizeof(name),"named windows (%s): an owed question names the last host asked",mode);
            check(g.window_owed && g.asker==ASK_NONE && strstr(g.window_text,"open a window at c.test.")!=NULL,name);
        }
        s_spawn_refuse=1;
        input_click_at("c");
        snprintf(name,sizeof(name),"named windows (%s): a press while the question is %s starts the window, nothing left asked",
                 mode,owed ? "owed" : "up");
        check(g.asker==ASK_NONE && !g.window_owed && g.window_token==LINKS_NO_TOKEN && windows_counts().asked==1 &&
              windows_counts().answered_yes==1 && windows_counts().withdrawn==0,name);
        windows_pass();
        check(windows_counts().spawn_failed==1,"named windows: which is then started");
        s_spawn_refuse=0;
        load_drop(); windows_table_free();
    }

    /* A noreferrer link that finds the window sends no Referer with its
     * address, the one the window starts at here. */
    windows_named_open(WINDOWS_NAMED,1,"window.close");
    s_sandbox_first="http://b.test/two.html"; s_window_referrer="";
    check(frames_js("c.click();c.rel='noreferrer';c.href='http://b.test/two.html';c.click()"),
          "named windows: a noreferrer link to a name that is open");
    snprintf(name,sizeof(name),"named windows (%s): a noreferrer link finds the window and names no Referer",mode);
    check(windows_counts().opened==1 && windows_counts().found==1,name);
    windows_named_over(name);
    s_window_referrer=WINDOWS_OPENER_ADDRESS;

    /* THE POLICY GOES WITH THE ADDRESS (WINDOW_OPEN.md): the page's own for
     * the window its link opens, and a link's own word over it for one that
     * finds the window. */
    s_window_words[0]=WAY_POLICY_UNSAFE_URL; s_window_words[1]=WAY_POLICY_ORIGIN;
    windows_named_open("<meta name=referrer content=unsafe-url>" WINDOWS_NAMED,2,"window.close");
    check(frames_js("c.click()") && windows_until(windows_said_hello),"named windows: a page that says unsafe-url opens one");
    check(frames_js("c.referrerPolicy='origin';c.href='http://b.test/two.html';c.click()"),
          "named windows: a link that says origin, to the same name");
    snprintf(name,sizeof(name),"named windows (%s): the window goes under its page's policy, then under the link's",mode);
    check(windows_counts().opened==1 && windows_counts().found==1,name);
    windows_named_over(name);
    s_window_words[0]=s_window_words[1]=WAY_POLICY_UNSAID;

    /* An address no window loads is the document's own to refuse. */
    windows_named_open(WINDOWS_NAMED,0,"-");
    check(frames_js("c.href='mailto:someone@fixture.test';c.click();c.target='_blank';c.click()"),
          "named windows: a mailto: link to a window");
    snprintf(name,sizeof(name),"named windows (%s): a mailto: link starts no window, and the page says it is not fetched",mode);
    check(windows_counts().opened==0 && windows_counts().unlinked==0 && windows_counts().spawn_failed==0 &&
          fnav_trip()==NULL && strstr(g.status_text,"mailto: address")!=NULL,name);
    load_drop(); windows_table_free();

    /* A NAME LONGER THAN A WINDOW'S MAY BE opens none, and the page is not
     * taken for it (DIVERGENCES.md). */
    windows_named_open(WINDOWS_NAMED,0,"-");
    s_spawn_refuse=1;
    check(frames_js("c.target='k'.repeat(256);c.click()"),"named windows: a name of 256 bytes");
    snprintf(name,sizeof(name),"named windows (%s): a name over 255 bytes is refused, said, and the page stays",mode);
    check(windows_counts().refused_name==1 && windows_counts().opened==0 && fnav_trip()==NULL &&
          s_pages_followed==0 && strstr(g.status_rest,"over 255 bytes")!=NULL,name);
    check(frames_js("c.target='k'.repeat(255);c.click()") && windows_counts().opened==1,
          "named windows: one of 255 is asked for");
    windows_pass();
    s_spawn_refuse=0;
    load_drop(); windows_table_free();

    /* NO WINDOWS ALLOWED: one that is open is still found; a name nobody
     * has is followed in place. */
    windows_named_open(WINDOWS_NAMED,2,"window.close");
    check(frames_js("c.click()") && windows_until(windows_said_hello),"named windows: a window opened while allowed");
    s_popups=LINKS_POPUPS_OFF;
    uint64_t in_place=s_aimed_in_place;
    check(frames_js("m.submit()"),"named windows: the name again with popups off");
    snprintf(name,sizeof(name),"named windows (%s): with popups off the window open by the name is found",mode);
    check(windows_counts().found==1 && s_aimed_in_place==in_place && fnav_trip()==NULL,name);
    windows_named_over("named windows: the window landed both, and closed itself");
    s_popups=LINKS_POPUPS_ALLOW;

    /* WITH NO SCRIPTS the person's presses open and find it all the same. */
    loop_scripts_off=true;
    windows_named_open("<style>a{display:block;width:100px;height:20px}</style><p id=out>-</p>"
                       "<a id=c href=http://b.test/child.html target=kid>a</a>"
                       "<a id=d href=http://b.test/two.html target=kid>b</a>",2,"window.close");
    loop_scripts_off=false;
    input_click_at("c");
    check(windows_counts().opened==1 && windows_until(windows_link_open),"named windows: a press with scripts off opens one");
    input_click_at("d");
    snprintf(name,sizeof(name),"named windows (%s): with scripts off the second press finds the first one's window",mode);
    check(windows_counts().opened==1 && windows_counts().found==1,name);
    windows_named_over("named windows: the scripts-off page's window landed both");
    fake_fetch_reset();
}

/* The same, from a frame of the page: whose window it is, who else finds
 * it, and what the frame's going does. */
#define WINDOWS_NAMED_FRAME "<a id=c href=http://b.test/child.html target=kid>l</a><p id=x>-</p><script>" \
    "var c=document.getElementById('c');onmessage=function(e){document.getElementById('x').textContent=e.data;" \
    "if(e.source===parent)(0,eval)(e.data)}</script>"
static bool windows_frame_hello(void) {
    Page *f=frames_of(&g.page,"f");
    return f!=NULL && strstr(frames_text_in(f,"x"),"hello")!=NULL;
}
static void windows_frame_told(const char *code) {
    char said[512];
    snprintf(said,sizeof(said),"frames[0].postMessage(\"%s\",'*')",code);
    (void)frames_js(said);
    frames_scripts_settle();
}
static void windows_named_frame_case(void) {
    static const struct { const char *attrs, *name; bool apart; } rows[]={
        {"","a frame's",false},
        {" sandbox='allow-scripts allow-same-origin allow-popups allow-popups-to-escape-sandbox'","a sandboxed frame's",true},
        {" sandbox='allow-scripts allow-popups allow-popups-to-escape-sandbox'","an opaque frame's",true},
    };
    char name[240], html[4096];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        /* The frame's link opens it, filed under the frame, whose window
         * hears it. */
        fake_answer(NULL,"http://fixture.test/f.html",200,"Content-Type: text/html\r\n",WINDOWS_NAMED_FRAME);
        snprintf(html,sizeof(html),WINDOWS_NAMED "<iframe id=f%s src=f.html></iframe>",rows[i].attrs);
        windows_named_open(html,1,"-");
        s_window_case=WINDOWS_SEVERED;
        /* A document of an opaque origin sends no Referer. */
        s_window_referrer=i==2 ? "" : "http://fixture.test/f.html"; s_window_initiator=i==2 ? "" : "fixture.test";
        windows_frame_told("c.click()");
        snprintf(name,sizeof(name),"named windows: %s link opens a window, filed under its context",rows[i].name);
        check(windows_counts().opened==1 && windows_info(1).context!=NULL,name);
        if (!rows[i].apart || i==1) {
            snprintf(name,sizeof(name),"named windows: %s window has the frame for its opener",rows[i].name);
            check(windows_until(windows_frame_hello),name);
        } else {
            check(windows_until(windows_link_open),"named windows: an opaque frame's window opens");
        }
        windows_frame_told("c.click()");
        snprintf(name,sizeof(name),"named windows: %s link finds the window it opened",rows[i].name);
        check(windows_counts().opened==1 && windows_counts().found==1,name);
        /* The page's link of the name: the same window where their origins
         * are one, and the page is sandboxed from none. */
        s_popups=LINKS_POPUPS_ASK;
        check(frames_js("c.href='';c.href='http://b.test/child.html';c.click()"),"named windows: the page's link of the name");
        const bool opaque=i==2;
        snprintf(name,sizeof(name),"named windows: the page's link %s %s window by its name",opaque ? "does not find" : "finds",
                 rows[i].name);
        check(windows_counts().found==(opaque ? 1u : 2u) && windows_counts().asked==(opaque ? 1u : 0u),name);
        if (g.asker==ASK_WINDOW) bar_answered(false);
        if (i==0) {
            /* A script's handle is on a window its own context opened. */
            check(frames_js("w=open('http://b.test/child.html','kid')"),"named windows: the page's window.open of the name");
            check(windows_counts().found==2 && windows_counts().asked==1,
                  "named windows: window.open does not take a window another context opened");
            if (g.asker==ASK_WINDOW) bar_answered(false);
        }
        /* The frame goes, and its window is severed. */
        check(frames_js("document.getElementById('f').remove()"),"named windows: the frame is removed");
        links_info_t info=windows_info(1);
        bool ended=info.state!=LINKS_OPEN || links_last(s_links,1,&info);
        snprintf(name,sizeof(name),"named windows: %s window is severed as the frame goes",rows[i].name);
        check(ended && info.state!=LINKS_OPEN,name);
        windows_named_over("named windows: the severed window sees its opener closed, and exits clean");
        s_window_referrer=WINDOWS_OPENER_ADDRESS; s_window_initiator="fixture.test";

        /* The page's link opens it, and the frame's of the name goes there
         * unless its sandbox or its origin keeps it out. */
        fake_answer(NULL,"http://fixture.test/f.html",200,"Content-Type: text/html\r\n",WINDOWS_NAMED_FRAME);
        windows_named_open(html,rows[i].apart ? 1 : 2,"(CLOSE)");
        check(frames_js("c.click()") && windows_until(windows_said_hello),"named windows: the page's link opens a window");
        s_popups=LINKS_POPUPS_ASK;
        s_windows_heard=windows_info(1).in_records;
        windows_frame_told("c.click()");
        snprintf(name,sizeof(name),"named windows: %s link %s the page's window by its name",rows[i].name,
                 rows[i].apart ? "asks for one of its own and does not take" : "finds");
        check(windows_counts().found==(rows[i].apart ? 0u : 1u) && windows_counts().asked==(rows[i].apart ? 1u : 0u),name);
        if (g.asker==ASK_WINDOW) bar_answered(false);
        if (rows[i].apart) {
            /* With no windows allowed, what it may not find is not open to
             * it, and the frame goes there itself. */
            s_popups=LINKS_POPUPS_OFF;
            uint64_t in_place=s_aimed_in_place;
            windows_frame_told("c.click()");
            snprintf(name,sizeof(name),"named windows: with popups off %s link goes in the frame, not in the page's window",
                     rows[i].name);
            check(s_aimed_in_place==in_place+1 && windows_counts().found==0,name);
        }
        s_popups=LINKS_POPUPS_ALLOW;
        for (int n=0;n<20;n++) { windows_pass(); link_nap(); }
        check(rows[i].apart || windows_until(windows_landed),"named windows: the page's window lands the frame's address");
        check(links_close(s_links,windows_info(1).token,yonder_now_us())==LINKS_OK,"named windows: the page's window is closed");
        windows_named_over("named windows: the page's window landed what was sent to it");
    }
    /* On a page with its scripts off a frame can have no context, so its
     * window has no opener and the name does not find it (DEBTS.md). */
    fake_answer(NULL,"http://fixture.test/f.html",200,"Content-Type: text/html\r\n",
                "<style>html,body{margin:0}a{display:block;width:100px;height:20px}</style>"
                "<a href=http://b.test/child.html target=kid>l</a>");
    s_popups=LINKS_POPUPS_ALLOW;
    frames_load_page(FI_PARENT "<iframe id=a src=/f.html></iframe>","http://fixture.test/page",false);
    fi_settle();
    fi_settle();
    for (int i=0;i<2;i++) {
        s_spawn_refuse=1;
        fi_ui_click(110,60);
        windows_pass();
    }
    check(windows_counts().spawn_failed==2 && windows_counts().opened==0 && windows_counts().found==0,
          "named windows: with scripts off a frame's link opens a window with no opener, another each press");
    s_spawn_refuse=0;
    frames_load_drop(); windows_table_free();
    fake_fetch_reset();
}

/* THE SANDBOX AND ANOTHER WINDOW (yonder.c windows_sandbox_lets, scripts.c
 * yonder_sandbox_lets_navigate; Chrome 159, chrome_f33b_cold_ow.txt): a
 * sandboxed frame may not navigate or close a window its context did not
 * open, here the page's own (ow_s, and HTML's close() asks the same rule),
 * each a SecurityError or nothing and a line on the record, the window
 * untouched until the page closes it; one it opened itself (with
 * allow-popups-to-escape-sandbox) it may navigate and close (pp_e). */
#define WINDOWS_SANDBOX_FRAME "<p id=x>-</p><script>var w;function h(){return w||parent.w}" \
    "onmessage=function(e){var r='ok';try{" \
    "if(e.data=='open')r=String(!!(w=open('http://b.test/child.html','fk')));" \
    "else if(e.data=='nav')h().location.href='http://b.test/two.html';" \
    "else if(e.data=='close'){h().close();r='closed '+h().closed}" \
    "}catch(x){r=x.name}document.getElementById('x').textContent=r}</script>"
/* The sandboxed frame `f`, its own script entered by a message, asked to
 * do `what`: what it says. */
static const char *windows_frame_does(const char *what) {
    char code[128];
    snprintf(code,sizeof(code),"frames[0].postMessage('%s','*')",what);
    (void)frames_js(code);
    frames_scripts_settle();
    Page *f=frames_of(&g.page,"f");
    return f!=NULL ? frames_text_in(f,"x") : "(no frame)";
}
static void windows_sandbox_case(void) {
    const char *html_type="Content-Type: text/html\r\n";
    /* A PAGE its response sandboxes navigates the window it opened, held
     * here for the answer: the question's address moves. */
    windows_load(WINDOWS_OPENER);
    s_popups=LINKS_POPUPS_ASK;
    check(frames_js("w=open('http://b.test/child.html','kid')") && g.asker==ASK_WINDOW,
          "windows sandbox: a page asks for a window");
    g.page.sandbox|=WAY_SANDBOX_NAVIGATION;
    check(frames_js("try{w.location.href='http://d.test/y';say('sent')}catch(e){say(e.name)}") &&
          os64_streq(load_log(),"sent") && strstr(g.qtext,"open a window at d.test.")!=NULL,
          "windows sandbox: a sandboxed page navigates the window it opened");
    g.page.sandbox&=~WAY_SANDBOX_NAVIGATION;
    load_drop();
    windows_table_free();
    s_popups=LINKS_POPUPS_ALLOW;
    s_window_case=WINDOWS_SANDBOX;
    /* The page's window. */
    s_sandbox_landed=1; s_sandbox_leaving="(CLOSE)";
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    fake_answer(NULL,"http://fixture.test/f.html",200,html_type,WINDOWS_SANDBOX_FRAME);
    windows_load(WINDOWS_OPENER "<iframe id=f sandbox='allow-scripts allow-same-origin' src=f.html></iframe>");
    check(frames_js("w=open('http://b.test/child.html','kid');say(w?'handle':'null')") && windows_until(windows_link_open),
          "windows sandbox: the page opens a window");
    unsigned long navs=frames_record_times(SANDBOX_WINDOW_NAV_REFUSED);
    unsigned long closes=frames_record_times(SANDBOX_WINDOW_CLOSE_REFUSED);
    check(os64_streq(windows_frame_does("nav"),"SecurityError") &&
          frames_record_times(SANDBOX_WINDOW_NAV_REFUSED)==navs+1,
          "windows sandbox: a sandboxed frame navigating the page's window throws SecurityError, a line on the record");
    check(os64_streq(windows_frame_does("close"),"closed false") &&
          frames_record_times(SANDBOX_WINDOW_CLOSE_REFUSED)==closes+1,
          "windows sandbox: its close of the page's window does nothing, a line on the record");
    windows_pass();
    check(frames_js("w.close()") && windows_until(windows_closed_seen),"windows sandbox: the page closes its window");
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,
          "windows sandbox: the page's window landed one page and ended by the page's close");
    load_drop();
    windows_table_free();

    /* The frame's own window: closed by the frame, then navigated by it. */
    for (int go=0;go<2;go++) {
        s_sandbox_landed=go ? 2 : 1; s_sandbox_leaving=go ? "window.close" : "(CLOSE)";
        s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
        fake_answer(NULL,"http://fixture.test/f.html",200,html_type,WINDOWS_SANDBOX_FRAME);
        windows_load("<p id=out>-</p><iframe id=f sandbox='allow-scripts allow-popups allow-popups-to-escape-sandbox' "
                     "src=f.html></iframe>");
        unsigned long navs=frames_record_times(SANDBOX_WINDOW_NAV_REFUSED);
        unsigned long closes=frames_record_times(SANDBOX_WINDOW_CLOSE_REFUSED);
        check(os64_streq(windows_frame_does("open"),"true") && windows_until(windows_link_open),
              "windows sandbox: a frame with allow-popups-to-escape-sandbox opens a window");
        const char *said=windows_frame_does(go ? "nav" : "close");
        if (!os64_streq(said,go ? "ok" : "closed true")) printf("windows sandbox: the frame said [%s]\n",said);
        check(os64_streq(said,go ? "ok" : "closed true") &&
              frames_record_times(SANDBOX_WINDOW_NAV_REFUSED)==navs &&
              frames_record_times(SANDBOX_WINDOW_CLOSE_REFUSED)==closes,
              go ? "windows sandbox: the frame navigates the window it opened"
                 : "windows sandbox: the frame closes the window it opened");
        check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,
              go ? "windows sandbox: the frame's window landed its second page, which closed it"
                 : "windows sandbox: the frame's window landed one page and ended by the frame's close");
        load_drop();
        windows_table_free();
    }
    fake_fetch_reset();
}

/* A FORM'S POST AIMED AT A WINDOW (yonder.c windows_aimed,
 * windows_request; WINDOW_OPEN.md § WO.5, as built, A form's POST): the
 * window sends it, with the form's type and body, as the form's document
 * would. `p` is the form. */
#define WINDOWS_POST_FORM "<form id=p method=post action=http://b.test/post.html target=kid>" \
    "<textarea id=t name=q></textarea></form><script>var p=document.getElementById('p');" \
    "document.getElementById('t').value='" WINDOWS_POST_PRIVATE "'</script>"
#define WINDOWS_POST_FRAME WINDOWS_POST_FORM "<p id=x>-</p><script>onmessage=function(e){" \
    "if(e.source===parent)(0,eval)(e.data)}</script>"
#define WINDOWS_POST_URLENCODED "application/x-www-form-urlencoded"
/* What a textarea holds so that the body `q=` and it are of `n` bytes. */
#define WINDOWS_POST_FILL(n) "document.getElementById('t').value='a'.repeat(" #n "-2);"

/* The page a case starts from, plain or encrypted, with `more` in it. */
static void windows_post_open(const char *more, bool encrypted) {
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    s_spawn_refuse=0;
    s_popups=LINKS_POPUPS_ALLOW;
    if (encrypted) { loop_asked="https://fixture.test/p"; loop_final="https://fixture.test/final"; loop_encrypted=true; }
    char html[4096];
    snprintf(html,sizeof(html),"<p id=out>-</p><script>function say(s){document.getElementById('out').textContent=s}"
             "</script>%s",more);
    windows_load(html);
    loop_asked=loop_final=NULL; loop_encrypted=false;
}
/* No link tells the table that a window with no opener has exited, so it is
 * collected here, as the table does at its limit (links.c reap_now). */
static bool windows_unlinked_reaped(void) {
    int64_t pid=os64_reap(NULL);
    if (pid>0) (void)links_reaped(s_links,pid);
    return windows_reaped();
}
static void windows_post_window_cases(void) {
    /* `more`: a frame's attributes, or what a page has before its form. */
    static const struct { WindowsPost want; const char *act; bool frame, encrypted; const char *more; } rows[]={
        {{"a name",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,WINDOWS_OPENER_ADDRESS,"fixture.test",.drives=true},
         "p.submit()",false,false,NULL},
        {{"_blank, multipart","multipart/form-data; boundary=","name=\"q\"\r\n\r\n" WINDOWS_POST_PRIVATE "\r\n",0,
          WINDOWS_OPENER_ADDRESS,.initiator="fixture.test"},
         "p.enctype='multipart/form-data';p.target='_blank';p.rel='opener';p.submit()",false,false,NULL},
        {{"plain text","text/plain","q=" WINDOWS_POST_PRIVATE "\r\n",18,WINDOWS_OPENER_ADDRESS,.initiator="fixture.test"},
         "p.enctype='text/plain';p.submit()",false,false,NULL},
        {{"the largest",WINDOWS_POST_URLENCODED,"q=aaaa",32768,WINDOWS_OPENER_ADDRESS,.initiator="fixture.test"},
         WINDOWS_POST_FILL(32768) "p.submit()",false,false,NULL},
        {{"nothing to send",WINDOWS_POST_URLENCODED,"",0,WINDOWS_OPENER_ADDRESS,.initiator="fixture.test"},
         "document.getElementById('t').remove();p.submit()",false,false,NULL},
        {{"a second form in one task",WINDOWS_POST_URLENCODED,"q=two",5,WINDOWS_OPENER_ADDRESS,.initiator="fixture.test"},
         "p.submit();document.getElementById('t').value='two';p.submit()",false,false,NULL},
        {{"a frame",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,"http://fixture.test/f.html",
          .initiator="fixture.test"},"p.submit()",true,false,""},
        {{"a frame, _blank",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,"http://fixture.test/f.html",
          .initiator="fixture.test"},"p.target='_blank';p.rel='opener';p.submit()",true,false,""},
        {{"a sandboxed frame",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,"",.initiator="",.nameless=true},
         "p.submit()",true,false,
         " sandbox='allow-scripts allow-forms allow-popups allow-popups-to-escape-sandbox'"},
        /* A window with no opener is started where it is let open, so these
         * wait for a Yes: the copy of this process that runs one is then
         * made outside the page's script. */
        {{"_blank, with no opener",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,WINDOWS_OPENER_ADDRESS,"fixture.test",
          .unlinked=true},"p.target='_blank';p.submit()",false,false,NULL},
        {{"noreferrer",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,"","fixture.test",.drives=true,.unlinked=true,
          .nameless=true,.policy=WAY_POLICY_NO_REFERRER},"p.rel='noreferrer';p.submit()",false,false,NULL},
        {{"noreferrer, encrypted",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,"","fixture.test",.asks=true,
          .unlinked=true,.nameless=true,.policy=WAY_POLICY_NO_REFERRER},"p.rel='noreferrer';p.submit()",false,true,NULL},
        {{"a sandboxed frame, encrypted",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,"","",.asks=true,
          .nameless=true},"p.submit()",true,true,
         " sandbox='allow-scripts allow-forms allow-popups allow-popups-to-escape-sandbox'"},
        {{"encrypted",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,"https://fixture.test/final","fixture.test",
          .asks=true,.nameless=true},"p.submit()",false,true,NULL},
        /* A page's own policy goes with its form. */
        {{"a page that says no-referrer, encrypted",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,
          "https://fixture.test/final","fixture.test",.asks=true,.nameless=true,.policy=WAY_POLICY_NO_REFERRER},
         "p.submit()",false,true,"<meta name=referrer content=no-referrer>"},
        {{"a page that says unsafe-url",WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,WINDOWS_OPENER_ADDRESS,
          "fixture.test",.policy=WAY_POLICY_UNSAFE_URL},
         "p.submit()",false,false,"<meta name=referrer content=unsafe-url>"},
    };
    char name[240], html[4096];
    static char record[65536];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        s_window_case=WINDOWS_POST;
        s_window_post=rows[i].want;
        if (rows[i].frame) {
            fake_answer(NULL,rows[i].encrypted ? "https://fixture.test/f.html" : "http://fixture.test/f.html",200,
                        "Content-Type: text/html\r\n",WINDOWS_POST_FRAME);
            snprintf(html,sizeof(html),"<iframe id=f%s src=f.html></iframe>",rows[i].more);
        } else snprintf(html,sizeof(html),"%s%s",rows[i].more!=NULL ? rows[i].more : "",WINDOWS_POST_FORM);
        windows_post_open(html,rows[i].encrypted);
        uint64_t in_place=s_aimed_in_place;
        if (rows[i].want.unlinked) s_popups=LINKS_POPUPS_ASK;
        if (rows[i].frame) windows_frame_told(rows[i].act);
        else check(frames_js(rows[i].act),"windows post: the form is sent");
        if (rows[i].want.unlinked) {
            check(g.asker==ASK_WINDOW,"windows post: under ask a window with no opener is asked about");
            bar_answered(true);
        }
        snprintf(name,sizeof(name),"windows post (%s): a window opens for it, and the document it is in stays",
                 rows[i].want.name);
        check(windows_counts().opened==(rows[i].want.unlinked ? 0u : 1u) &&
              windows_counts().unlinked==(rows[i].want.unlinked ? 1u : 0u) && fnav_trip()==NULL && nframe_jobs==0 &&
              s_aimed_in_place==in_place,name);
        snprintf(name,sizeof(name),"windows post (%s): the window sent it",rows[i].want.name);
        check(windows_until(rows[i].want.unlinked ? windows_unlinked_reaped : windows_reaped) &&
              s_reaped_failed==s_failed_before,name);
        diag_observe(&g.page,"when asked");
        yonder_diag_render(g.page.diag,record,sizeof(record));
        snprintf(name,sizeof(name),"windows post (%s): the page's record holds nothing of the body",rows[i].want.name);
        check(strstr(record,"\nwindows")!=NULL && strstr(record,WINDOWS_POST_PRIVATE)==NULL,name);
        load_drop(); windows_table_free();
    }
}
/* A window that is open by the name takes it as its next page, and one that
 * hides its page is hidden there too. */
static void windows_post_found_case(bool hides) {
    s_window_case=WINDOWS_POST;
    s_window_post=(WindowsPost){hides ? "a window already open, noreferrer" : "a window already open",
                                WINDOWS_POST_URLENCODED,"q=" WINDOWS_POST_PRIVATE,16,
                                hides ? "" : WINDOWS_OPENER_ADDRESS,"fixture.test",.at=1,.nameless=hides,
                                .policy=hides ? WAY_POLICY_NO_REFERRER : WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN};
    windows_post_open(WINDOWS_POST_FORM "<a id=c href=http://b.test/child.html target=kid>l</a>",false);
    check(frames_js("onmessage=null;document.getElementById('c').click()"),"windows post: a link opens the window");
    s_windows_heard=windows_info(1).in_records;
    check(windows_until(windows_landed),"windows post: which lands the link's page");
    check(frames_js(hides ? "p.rel='noreferrer';p.submit()" : "p.submit()") && windows_counts().found==1 &&
          windows_counts().opened==1 && fnav_trip()==NULL,"windows post: the form of the name finds the window");
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,"windows post: which sends it as its next page");
    load_drop(); windows_table_free();
}
/* A window the person says No to sends nothing, and neither does its form's
 * document; one with no opener is started all the same. */
static void windows_post_refused_cases(void) {
    windows_post_open(WINDOWS_POST_FORM,false);
    s_popups=LINKS_POPUPS_ASK;
    check(frames_js("p.submit()") && g.asker==ASK_WINDOW && strstr(g.qtext,"open a window at b.test")!=NULL,
          "windows post: under ask a script's form is asked about");
    unsigned spawned=s_spawned;
    bar_answered(false);
    windows_pass();
    check(s_spawned==spawned && windows_counts().answered_no==1 && fnav_trip()==NULL,
          "windows post: a No sends the form nowhere");
    load_drop(); windows_table_free();
    windows_post_open(WINDOWS_POST_FORM,false);
    s_spawn_refuse=1;
    check(frames_js("p.target='_blank';p.submit()") && windows_counts().spawn_failed==1 && fnav_trip()==NULL,
          "windows post: a _blank form's window is started with no opener");
    s_spawn_refuse=0;
    load_drop(); windows_table_free();

    /* The sandbox: with neither word a frame sends nothing, with
     * allow-forms alone nothing, and nothing in its own place, whatever
     * the form's size. */
    static const struct { const char *words, *act, *name, *line; } rows[]={
        {"allow-popups allow-popups-to-escape-sandbox","p.submit()","without allow-forms",NULL},
        {"allow-forms","p.submit()","without allow-popups",
         "refused: a sandboxed document without allow-popups asked to open a window"},
        {"allow-forms",WINDOWS_POST_FILL(32769) "p.submit()","without allow-popups, too large for a window",
         "refused: a sandboxed document without allow-popups asked to open a window"},
        {"allow-forms allow-popups","p.submit()","whose window would carry the sandbox",
         "refused: a sandboxed document asked to open a window its sandbox would follow into"},
    };
    char name[240], html[512];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        fake_answer(NULL,"http://fixture.test/f.html",200,"Content-Type: text/html\r\n",WINDOWS_POST_FRAME);
        snprintf(html,sizeof(html),"<iframe id=f sandbox='allow-scripts %s' src=f.html></iframe>",rows[i].words);
        windows_post_open(html,false);
        uint64_t in_place=s_aimed_in_place;
        int asked=nfake_requests;
        windows_frame_told(rows[i].act);
        snprintf(name,sizeof(name),"windows post: a sandboxed frame %s opens no window and sends nothing",rows[i].name);
        check(windows_counts().opened==0 && windows_counts().unlinked==0 && fnav_trip()==NULL && nframe_jobs==0 &&
              nfake_requests==asked && s_aimed_in_place==in_place &&
              (rows[i].line==NULL || frames_record_times(rows[i].line)==1),name);
        load_drop();
        if (s_links!=NULL) windows_table_free();
    }
}
/* A FORM TOO LARGE for the record to a window goes in the document it is
 * in, and says so: as it goes, and, for the page's own, on the line of the
 * page that answers. One that hid its page from the window hides it there.
 * With no window to go to it is `popups = off`'s, which says nothing, and
 * is a form sent in place, whose `rel` counts for nothing. */
static void windows_post_large_cases(void) {
    static const struct { const char *act, *name; bool frame, off, open, said, hides; } rows[]={
        {"p.submit()","a page's, of a name nobody has",false,false,false,true,false},
        {"p.target='_blank';p.submit()","a page's, _blank",false,false,false,true,false},
        {"p.submit()","a page's, of a window that is open, with no more allowed",false,true,true,true,false},
        {"p.submit()","a page's, with no window allowed",false,true,false,false,false},
        {"p.submit()","a frame's",true,false,false,true,false},
        {"p.rel='noreferrer';p.submit()","a page's, noreferrer",false,false,false,true,true},
        {"p.rel='noreferrer';p.submit()","a page's, noreferrer, with no window allowed",false,true,false,false,false},
        {"p.rel='noreferrer';p.submit()","a frame's, noreferrer",true,false,false,true,true},
    };
    char name[240], act[256];
    static char record[65536];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        fake_answer(NULL,"http://fixture.test/f.html",200,"Content-Type: text/html\r\n",WINDOWS_POST_FRAME);
        s_window_case=WINDOWS_SANDBOX; s_sandbox_first="http://b.test/child.html"; s_sandbox_landed=1;
        s_sandbox_leaving="(CLOSE)";
        windows_post_open(rows[i].frame ? "<iframe id=f src=f.html></iframe>"
                                        : WINDOWS_POST_FORM "<a id=c href=http://b.test/child.html target=kid>l</a>",false);
        if (rows[i].open) {
            check(frames_js("onmessage=null;document.getElementById('c').click()"),"windows post: a link opens a window");
            s_windows_heard=windows_info(1).in_records;
            check(windows_until(windows_landed),"windows post: which lands");
        }
        if (rows[i].off) s_popups=LINKS_POPUPS_OFF;
        uint64_t in_place=s_aimed_in_place;
        links_counts_t before=windows_counts();
        int asked=nfake_requests;
        snprintf(act,sizeof(act),WINDOWS_POST_FILL(32769) "%s",rows[i].act);
        if (rows[i].frame) windows_frame_told(act);
        else check(frames_js(act),"windows post: a form of 32769 bytes is sent");
        links_counts_t after=windows_counts();
        const yonder_trip_t *t=fnav_trip();
        bool went=rows[i].frame ? nfake_requests==asked+1 && os64_streq(fake_requests[asked].method,"POST") &&
                                      fake_requests[asked].body_len==32769
                                : t!=NULL && t->has_request && t->request.method==OS64_PAGE_METHOD_POST &&
                                      t->request.body_len==32769;
        snprintf(name,sizeof(name),"windows post: a form too large for a window, %s, goes in its own place, counted",
                 rows[i].name);
        check(went && after.opened==before.opened && after.found==before.found && after.unlinked==before.unlinked &&
              after.asked==before.asked && s_aimed_in_place==in_place+1,name);
        char origin[64], from[128];
        if (rows[i].frame) {
            fake_field(asked,"Origin",origin,sizeof(origin));
            fake_field(asked,"Referer",from,sizeof(from));
        } else {
            origin[0]=from[0]='\0';
            if (t!=NULL) { (void)trip_origin(t,origin,sizeof(origin)); (void)trip_referer(t,from,sizeof(from)); }
        }
        snprintf(name,sizeof(name),"windows post: a form too large for a window, %s, %s",rows[i].name,
                 rows[i].hides ? "hides its page" : "names its page");
        bool hidden=os64_streq(origin,"null") && from[0]=='\0';
        check(rows[i].hides ? hidden : os64_streq(origin,"http://fixture.test") && from[0]!='\0',name);
        if (rows[i].hides!=hidden) fprintf(stderr,"%s: Origin [%s] Referer [%s]\n",name,origin,from);
        snprintf(name,sizeof(name),"windows post: a form too large for a window, %s, %s",rows[i].name,
                 rows[i].said ? "says so" : "has no window to say it of");
        /* The page's own start of a load writes its line over it, and the
         * page that answers says it. */
        if (!rows[i].frame) {
            way_head_t h=stream_head("text/html","",true);
            yonder_mail_post_head(g.stream.mail,&h);
            stream_post_body((const uint8_t *)"<p id=out>answered</p>",22,YONDER_STREAM_CHUNK);
            stream_post_verdict(true,OS64_FETCH_OK,"");
            fload_settle();
        }
        bool said=strncmp(g.status_rest,FORM_TOO_LARGE_FOR_WINDOW,strlen(FORM_TOO_LARGE_FOR_WINDOW))==0;
        check(said==rows[i].said,name);
        if (said!=rows[i].said) fprintf(stderr,"%s: [%s]\n",name,g.status_rest);
        diag_observe(&g.page,"when asked");
        yonder_diag_render(g.page.diag,record,sizeof(record));
        check(strstr(record,"aaaaaaaa")==NULL && strstr(g.status_text,"aaaaaaaa")==NULL,
              "windows post: a record of a form sent in place holds nothing of its body");
        if (rows[i].open) {
            check(links_close(s_links,windows_info(1).token,yonder_now_us())==LINKS_OK && windows_until(windows_reaped) &&
                  s_reaped_failed==s_failed_before,"windows post: the window that was open landed its own page alone");
        }
        load_drop();
        if (s_links!=NULL) windows_table_free();
    }
    s_popups=LINKS_POPUPS_ALLOW;
}
/* THE QUESTION AT THE WINDOW: a POST from an encrypted document to an
 * address that is not is asked about if the asker's bit says so or the
 * address its Referer is made of shows it, whether or not the policy lets a
 * Referer go. A record is the other window's word, so one that says
 * nothing silences nothing. And who the request names: the initiator,
 * whether or not a Referer came with it, unless its policy hides it. */
static void windows_post_record_cases(void) {
    static const struct { const char *from, *address; uint8_t bits; way_policy_t policy; bool asks;
                          const char *origin, *referer, *name; } rows[]={
        {"https://a.test/f","http://b.test/s",OWL_NAVIGATE_POST,0,true,"null","","the address alone"},
        {"https://a.test/f","http://b.test/s",OWL_NAVIGATE_POST,WAY_POLICY_NO_REFERRER,true,"null","",
         "the address of a page whose policy hides it"},
        {"https://a.test/f","http://b.test/s",OWL_NAVIGATE_POST,WAY_POLICY_UNSAFE_URL,true,"https://a.test","https://a.test/f",
         "the address of a page whose policy shows it whole"},
        {"","http://b.test/s",OWL_NAVIGATE_POST|OWL_NAVIGATE_DOWNGRADE,0,true,"null","","the bit alone"},
        {"https://a.test/f","http://b.test/s",OWL_NAVIGATE_POST|OWL_NAVIGATE_DOWNGRADE,0,true,"null","","both"},
        {"http://a.test/f","http://b.test/s",OWL_NAVIGATE_POST,0,false,"null","http://a.test/","neither"},
        {"https://a.test/f","https://b.test/s#x",OWL_NAVIGATE_POST,0,false,"https://a.test","https://a.test/",
         "an encrypted address"},
        {"","https://b.test/s",OWL_NAVIGATE_POST,0,false,"https://a.test","","a document with no address to name"},
        {"","https://b.test/s",OWL_NAVIGATE_POST,WAY_POLICY_NO_REFERRER,false,"null","","a hidden page"},
        {"https://a.test/f","https://b.test/s",OWL_NAVIGATE_POST,WAY_POLICY_NO_REFERRER,false,"null","",
         "a hidden page whose address came all the same"},
    };
    char name[200];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        windows_load("<p id=out>-</p>");
        owl_navigate_t n={.bits=rows[i].bits,.referrer_policy=(uint8_t)rows[i].policy,
                          .address={(const uint8_t *)rows[i].address,(uint32_t)strlen(rows[i].address)},
                          .from={(const uint8_t *)rows[i].from,(uint32_t)strlen(rows[i].from)},
                          .initiator={(const uint8_t *)"https://a.test",14},
                          .type={(const uint8_t *)"text/plain",10},.body={(const uint8_t *)"q=1",3}};
        windows_navigate(NULL,LINKS_NO_TOKEN,NULL,&n);
        bool asked=g.asker==ASK_REQUEST && strstr(g.qtext,"b.test would get this unencrypted - send it?")!=NULL;
        snprintf(name,sizeof(name),"windows post: the window %s by %s",rows[i].asks ? "asks" : "does not ask",rows[i].name);
        check(asked==rows[i].asks && (g.asker==ASK_NONE)==!rows[i].asks && (fnav_trip()==NULL)==rows[i].asks,name);
        if (asked) bar_answered(true);
        const yonder_trip_t *t=fnav_trip();
        snprintf(name,sizeof(name),"windows post: asked or not, it is sent, by %s",rows[i].name);
        check(t!=NULL && t->has_request && t->request.method==OS64_PAGE_METHOD_POST && t->request.body_len==3 &&
              memcmp(t->request.body,"q=1",3)==0 && os64_streq(t->request.content_type,"text/plain") &&
              strncmp(t->url,rows[i].address,strcspn(rows[i].address,"#"))==0 &&
              g.stream.has_fragment==(strchr(rows[i].address,'#')!=NULL),name);
        char origin[64]="", referer[64]="";
        snprintf(name,sizeof(name),"windows post: by %s, its Origin is %s and its Referer [%s]",rows[i].name,
                 rows[i].origin,rows[i].referer);
        check(t!=NULL && os64_streq(trip_origin(t,origin,sizeof(origin)),rows[i].origin) &&
              os64_streq(trip_referer(t,referer,sizeof(referer)),rows[i].referer),name);
        fnav_trip_drop();
        load_drop();
    }
}
/* WHOSE ACT A NAVIGATE IS, which Sec-Fetch-User says: the asker's activation
 * as it asked, but for a form that starts a window with an opener. */
static void windows_navigate_act_cases(void) {
    static const struct { uint8_t bits; bool starts, alone, act; const char *name; } rows[]={
        {OWL_NAVIGATE_POST|OWL_NAVIGATE_ACTIVATION,true,true,true,"a pressed form that starts a window with no opener"},
        {OWL_NAVIGATE_POST|OWL_NAVIGATE_ACTIVATION,true,false,false,"a pressed form that starts a window with one"},
        {OWL_NAVIGATE_POST|OWL_NAVIGATE_ACTIVATION,false,false,true,"a pressed form to an open window"},
        {OWL_NAVIGATE_POST,true,true,false,"a script's form that starts a window with no opener"},
        {OWL_NAVIGATE_POST,false,false,false,"a script's form to an open window"},
        {OWL_NAVIGATE_ACTIVATION,true,false,true,"a pressed link that starts a window"},
        {OWL_NAVIGATE_ACTIVATION,false,false,true,"a pressed link to an open window"},
        {0,true,false,false,"a script's address that starts a window"},
        {0,false,false,false,"a script's address to an open window"},
    };
    char name[200];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        windows_load("<p id=out>-</p>");
        const bool posts=(rows[i].bits&OWL_NAVIGATE_POST)!=0;
        owl_navigate_t n={.bits=rows[i].bits,.address={(const uint8_t *)"http://b.test/s",15},
                          .from={(const uint8_t *)"http://a.test/f",15},.initiator={(const uint8_t *)"http://a.test",13}};
        if (posts) { n.type=(owl_span_t){(const uint8_t *)"text/plain",10}; n.body=(owl_span_t){(const uint8_t *)"q=1",3}; }
        s_start.hello.bits=rows[i].alone ? OWL_HELLO_NOOPENER : 0;
        windows_navigate(NULL,rows[i].starts ? LINKS_NO_TOKEN : LINKS_NO_TOKEN+1,NULL,&n);
        s_start.hello.bits=0;
        const yonder_trip_t *t=fnav_trip();
        snprintf(name,sizeof(name),"windows: %s is %s",rows[i].name,rows[i].act ? "a person's act" : "nobody's");
        check(t!=NULL && (t->has_request && t->request.method==OS64_PAGE_METHOD_POST)==posts &&
              t->metadata.activation==rows[i].act,name);
        fnav_trip_drop();
        load_drop();
    }
}
/* A POST whose request cannot be kept is not sent, and leaves nothing. */
static void windows_post_short_cases(void) {
    static const owl_navigate_t n={.bits=OWL_NAVIGATE_POST,.address={(const uint8_t *)"http://b.test/s#x",17},
                                   .from={(const uint8_t *)"http://a.test/f",15},
                                   .initiator={(const uint8_t *)"http://a.test",13},
                                   .type={(const uint8_t *)"text/plain",10},.body={(const uint8_t *)"q=1",3}};
    size_t refused=0;
    bool reached=true;
    for (size_t cut=1;reached && cut<64;cut++) {
        char address[]="http://b.test/s#x";
        os64_page_request_t request={0};
        size_t before=live;
        cut_arm(&engine_cut,attempts+cut);
        bool made=windows_request(&n,address,"http://a.test/f",&request);
        reached=cut_end(&engine_cut);
        if (reached) refused++;
        check(made!=reached && os64_streq(address,"http://b.test/s#x"),"windows post: a request short of memory is refused");
        if (made) os64_page_request_free(&request);
        check(live==before,"windows post: and leaves nothing");
    }
    check(refused>=4 && !reached,"windows post: each piece of the request is refused once");
    /* Through the door: the allocations before the request's own are the
     * asker's origin's, which the form can go without. */
    bool said=false;
    for (size_t cut=1;!said && cut<=8;cut++) {
        windows_load("<p id=out>-</p>");
        cut_arm(&engine_cut,attempts+cut);
        windows_navigate(NULL,LINKS_NO_TOKEN,NULL,&n);
        cut_disarm(&engine_cut);
        said=fnav_trip()==NULL && g.asker==ASK_NONE &&
             strstr(g.status_rest,os64_page_reason_name(OS64_PAGE_REASON_NO_MEMORY))!=NULL;
        fnav_trip_drop();
        load_drop();
    }
    check(said,"windows post: a form with no memory for it goes nowhere, and the status line says why");
}
static void windows_post_case(void) {
    windows_post_record_cases();
    windows_navigate_act_cases();
    windows_post_short_cases();
    windows_post_window_cases();
    windows_post_found_case(false);
    windows_post_found_case(true);
    windows_post_refused_cases();
    windows_post_large_cases();
    fake_fetch_reset();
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

    /* POPUPS OFF: open answers null, counted, nothing is asked, and the
     * status line names the setting. */
    s_popups=LINKS_POPUPS_OFF;
    windows_load(WINDOWS_OPENER);
    check(frames_js("say(String(open('http://b.test/child.html','kid')))"),"windows: the page asks for a window");
    links_counts_t c; links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): with popups = off, open answers null, the refusal is counted, nothing "
             "is asked and the status line names the setting",mode);
    check(os64_streq(load_log(),"null") && c.refused_popups==1 && c.opened==0 && c.asked==0 && s_spawned==0 &&
          g.asker==ASK_NONE && strstr(g.status_text,"Settings has windows off")!=NULL,name);
    load_drop();
    windows_table_free();

    /* THE EXCHANGE: open gives a handle; a post each way, each with
     * event.source the other's WindowProxy; the window disowns its opener;
     * w.location navigates it; it closes itself, and w.closed says so.
     * Under allow, on a page the person has used, nothing is asked. */
    s_popups=LINKS_POPUPS_ALLOW;
    s_window_case=WINDOWS_EXCHANGE;
    s_nlanded=0; s_landed_trip=NULL;
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    windows_load(WINDOWS_OPENER);
    check(frames_js("w=open('http://b.test/child.html','kid','width=320,height=240');say(w?'handle':'null');"
                    "say('closed '+w.closed)"),"windows: the page opens a window");
    snprintf(name,sizeof(name),"windows (%s): open answers a handle, not yet closed",mode);
    check(strncmp(load_log(),"handle,closed false",19)==0,name);
    bool heard=windows_until(windows_heard_back);
    snprintf(name,sizeof(name),"windows (%s): the window says hello and hears back, each post's source the "
             "other's window",mode);
    check(heard && strstr(load_log(),"w hello http://b.test,w heard back http://b.test")!=NULL,name);
    /* Its answer and a zero timer of the page's, in the order queued: the
     * answer's reader has it before the timer is set, and then the timer
     * is set before the answer is asked for. */
    check(windows_js("got.length=0;w.postMessage('back','http://b.test')") && windows_message_waits() &&
          windows_js("setTimeout(function(){say('t1')},0)"),"windows: an answer is there, then a timer is set");
    snprintf(name,sizeof(name),"windows (%s): a window's message queued before a zero timer runs before it",mode);
    check(windows_until(windows_t1_said) && strcmp(load_log(),"w heard back http://b.test,t1")==0,name);
    check(windows_js("setTimeout(function(){say('t2')},0);w.postMessage('back','http://b.test')") &&
          windows_message_waits(),"windows: a timer is set, then an answer is there");
    snprintf(name,sizeof(name),"windows (%s): and one queued after it runs after it",mode);
    check(windows_until(windows_heard_twice) &&
          strcmp(load_log(),"w heard back http://b.test,t1,t2,w heard back http://b.test")==0,name);
    links_counts(s_links,&c);
    snprintf(name,sizeof(name),"windows (%s): under allow a page the person used is not asked",mode);
    check(c.asked==0 && g.asker==ASK_NONE,name);
    check(frames_js("w.postMessage('disown','*')") && windows_until(windows_disowned),
          "windows: the window disowns its opener, and says so first");
    check(frames_js("w.location.href='http://b.test/two.html'"),"windows: the opener sends the window elsewhere");
    snprintf(name,sizeof(name),"windows (%s): the window closes itself, and w.closed says so",mode);
    check(windows_until(windows_closed_seen),name);
    snprintf(name,sizeof(name),"windows (%s): its process is reaped, its checks passed",mode);
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);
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
    s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
    windows_load(WINDOWS_OPENER);
    check(frames_js("w=open('http://b.test/child.html','kid');say(w?'handle':'null')") && windows_until(windows_hello),
          "windows: a second window says hello");
    check(frames_js("w.postMessage('go','*')"),"windows: the opener asks the window to send it elsewhere");
    bool went=windows_until(windows_opener_trip);
    yonder_trip_t *t=fnav_trip();
    /* The site is the fetch's to judge, at each hop: the trip carries the
     * initiator it is judged from. */
    snprintf(name,sizeof(name),"windows (%s): opener.location navigates the opener, from the window's address and "
             "origin",mode);
    check(went && t!=NULL && os64_streq(t->referrer,"http://b.test/child.html") &&
          os64_streq(t->metadata.origin.host,"b.test"),name);
    fnav_trip_drop();
    check(frames_js("w.close()") && windows_until(windows_closed_seen),"windows: w.close() closes it, and w.closed says so");
    snprintf(name,sizeof(name),"windows (%s): the closed window's process is reaped, its checks passed",mode);
    check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);
    load_drop();
    windows_table_free();

    windows_jar_case(mode);
    windows_supersede_case(mode,false);
    windows_supersede_case(mode,true);
    windows_policy_case(mode);
    windows_question_case(mode);
    windows_link_door_case(mode);

    if (!s_frames_switch) return;
    windows_named_case(mode);
    windows_named_frame_case();
    windows_post_case();
    windows_sandbox_case();
    /* A FRAME'S LINK: filed under the frame's context, severed when the
     * frame goes; and when the page goes, its cluster retired whole. */
    const char *html_type="Content-Type: text/html\r\n";
    s_window_case=WINDOWS_SEVERED;
    for (int retire=0;retire<2;retire++) {
        fake_answer(NULL,"http://fixture.test/f.html",200,html_type,
                    "<script>var w;function op(){w=open('http://b.test/child.html','fk');return !!w}</script>");
        s_reaped_before=s_reaped; s_failed_before=s_reaped_failed;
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
        check(windows_until(windows_reaped) && s_reaped_failed==s_failed_before,name);
        windows_table_free();
    }
    /* A FRAME'S QUESTION: filed under the frame's context, so the frame
     * going withdraws it, the bar comes down and nothing starts. */
    s_popups=LINKS_POPUPS_ASK;
    fake_answer(NULL,"http://fixture.test/f.html",200,html_type,
                "<script>var w;function op(){w=open('http://b.test/child.html','fk');return !!w}</script>");
    unsigned spawned=s_spawned;
    windows_load("<p id=out>-</p><iframe id=f src=f.html></iframe>");
    check(frames_js("document.getElementById('out').textContent=String(frames[0].op())") &&
          os64_streq(load_log(),"true") && g.asker==ASK_WINDOW,"windows: a frame's window is asked about under ask");
    check(frames_js("document.getElementById('f').remove()"),"windows: the asking frame is removed");
    windows_pass();
    links_counts_t fc; links_counts(s_links,&fc);
    check(g.asker==ASK_NONE && g.window_token==LINKS_NO_TOKEN && fc.withdrawn==1 && fc.answered_no==0 &&
          s_spawned==spawned,"windows: the asking frame going withdraws its question, and nothing starts");
    load_drop();
    windows_table_free();
    s_popups=LINKS_POPUPS_ALLOW;
    fake_fetch_reset();
}
