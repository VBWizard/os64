/* A PAGE BEING LEFT (yonder.c § Leaving a page): when the top document hears
 * `pagehide`, `visibilitychange` and `unload`, in which order and how often,
 * who may hear `unload`, how long they may take together, what a script asks
 * the network for from inside them, what the next page is told of them, and
 * `pageshow`, their pair, after `load`. What a listener can and cannot do is
 * libdom's (test_dom_leaving.inc). Each order and each answer is Chrome
 * 159's for a page of ours (the frames-f3 kit's workerscope/leave). Included
 * after the outliving cases, whose lane and whose fake wire it uses. */

#define LV_TO "http://fixture.test/b"

/* Under an agent that gives a page `unload` where its response says so. */
static const way_identity_t s_leave_asking={.hints="sec-ch-ua: \"Window\";v=\"1\"\r\n",.language="en",.unload_asks=true};

/* Every event of a page's life noted in `said`, and sent as it stands when
 * `last` is heard. */
#define LV_NOTE(last) \
    "<script>var said=[];function note(e){said.push(e.type+(document.hidden?'/hidden':''));" \
    "if(e.type=='" last "')navigator.sendBeacon('/b',said.join())}" \
    "['load','pageshow','pagehide','unload'].forEach(function(t){addEventListener(t,note)});" \
    "document.addEventListener('visibilitychange',note)</script>"

/* The next page of the trip in flight, at `url`, with one header line of its
 * response heard as libway hears it. */
static void lv_arrive(const char *rest, const char *url, const char *header, const char *value, bool crossed) {
    char *html=pad_page(rest);
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),url);
    h.crossed=crossed;
    if (header!=NULL) way_permissions_hear(&h.permissions,header,strlen(header),value,strlen(value));
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    free(html);
}
/* A window whose agent is `who`, its first page arrived and settled. */
static void lv_page(const char *rest, const way_identity_t *who, const char *header, const char *value) {
    ol_open();
    fake_answer(NULL,LV_TO,200,"","");
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100;
    g.way.identity=who;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    lv_arrive(rest,"http://fixture.test/p",header,value,false);
    check(loop_settle() && view_turns() && g.page.tree!=NULL,"leaving: the page arrives");
}
/* The page on screen left for another, which arrives. */
static void lv_go(const char *rest, const char *url, bool crossed) {
    start_trip(url,NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    now_ms+=50;
    lv_arrive(rest,url,NULL,NULL,crossed);
    check(loop_settle() && view_turns() && !g.stream.active && os64_streq(g.page.way.url,url),"leaving: the next page arrives");
}
static void lv_close(void) {
    loop_drop();
    ol_land();
    fake_fetch_reset();
    ol_close();
}
static void lv_is(const char *got, const char *want, const char *rule) {
    char name[700];
    snprintf(name,sizeof(name),"leaving: %s (wanted \"%s\", got \"%s\")",rule,want,got);
    check(os64_streq(got,want),name);
}
/* What the beacons sent so far say, in the order of their text: each has a
 * thread of the lane's to itself, so which reaches the wire first is no
 * rule. A case about order sends one beacon that says it. */
static const char *lv_sent(void) {
    static char all[2048];
    const char *said[FAKE_REQUESTS];
    int n=0;
    all[0]='\0';
    ol_land();
    for (int i=0;i<nfake_requests && i<FAKE_REQUESTS;i++) {
        if (!os64_streq(fake_requests[i].method,"POST")) continue;
        int k=n++;
        for (;k>0 && strcmp(said[k-1],fake_requests[i].body)>0;k--) said[k]=said[k-1];
        said[k]=fake_requests[i].body;
    }
    for (int i=0;i<n;i++)
        snprintf(all+strlen(all),sizeof(all)-strlen(all),"%s%s",i ? "|" : "",said[i]);
    return all;
}

/* THE ORDER, and each once: a navigation's, and the window's close, where
 * the page is hidden before it is left. */
static void lv_order_case(void) {
    lv_page(LV_NOTE("unload") "<p>one</p>",&s_window_identity,NULL,NULL);
    lv_go("<p>two</p>","http://fixture.test/two",false);
    lv_is(lv_sent(),"load,pageshow,pagehide,visibilitychange/hidden,unload/hidden","a navigation's events, in order");
    lv_go("<p>three</p>","http://fixture.test/three",false);
    lv_is(lv_sent(),"load,pageshow,pagehide,visibilitychange/hidden,unload/hidden","and no page after it says them again");
    lv_close();

    lv_page(LV_NOTE("unload") "<p>one</p>",&s_window_identity,NULL,NULL);
    page_told_left(&g.page,true,leaving_deadline());
    const char *closed="load,pageshow,visibilitychange/hidden,pagehide/hidden,unload/hidden";
    lv_is(lv_sent(),closed,"the window's close hides the page first");
    check(strstr(request_record_text(),"leaving: 3 of its listeners ran, in ")!=NULL,"leaving: the page's record says so");
    page_told_left(&g.page,false,leaving_deadline());
    lv_is(lv_sent(),closed,"and a page told once is told no more");
    lv_close();
}

/* WHO HEARS: handler attributes in a page with no other script, and nobody
 * in a page with none, for which no task runs. */
static void lv_heard_case(void) {
    lv_page("<body onpagehide=\"navigator.sendBeacon('/b','hide')\" onunload=\"navigator.sendBeacon('/b','unload')\">x",
            &s_window_identity,NULL,NULL);
    lv_go("<p>two</p>","http://fixture.test/two",false);
    lv_is(lv_sent(),"hide|unload","a body's own handlers, in a page with no script");
    lv_close();
    lv_page("<body onpageshow=\"navigator.sendBeacon('/b',event.type+event.persisted+(event.target==document))\">x",
            &s_window_identity,NULL,NULL);
    lv_is(lv_sent(),"pageshowfalsetrue","a body's pageshow, never from a cache");
    lv_close();
    lv_page("<p id=out>-</p><script>out.textContent='ran'</script>",&s_window_identity,NULL,NULL);
    uint64_t tasks=yonder_scripts_tasks(g.page.scripts);
    page_told_left(&g.page,false,leaving_deadline());
    check(yonder_scripts_tasks(g.page.scripts)==tasks && strstr(request_record_text(),"leaving:")==NULL,
          "leaving: a page that listens for none of them runs no task and has no line");
    lv_close();
    lv_page("<p>one</p>",&s_window_identity,NULL,NULL);
    page_told_left(&g.page,false,leaving_deadline());
    check(yonder_scripts_binding(g.page.scripts)==NULL,"leaving: a page with no script and no handler is given no runtime to leave with");
    lv_close();
    loop_scripts_off=true;
    loop_page("<body onpagehide=\"x()\">x");
    loop_scripts_off=false;
    check(loop_settle(),"leaving: a page with scripts off");
    page_told_left(&g.page,false,leaving_deadline());
    check(strstr(request_record_text(),"leaving:")==NULL,"leaving: scripts off, nothing hears");
    loop_drop();
}

/* `unload` UNDER AN AGENT THAT ASKS: given by the response's
 * Permissions-Policy, refused with a line without it, and the other two
 * always heard. */
static void lv_permission_case(void) {
    static const struct { const char *header, *value; bool given; } kRows[]={
        {NULL,NULL,false},
        {"Permissions-Policy","unload=*",true},
        {"Permissions-Policy","unload=(self)",true},
        {"Permissions-Policy","unload=()",false},
        {"Permissions-Policy","unload=(\"http://other.test\")",false},
        {"Permissions-Policy","Unload=*",false},
        {"Feature-Policy","unload *",true},
    };
    static const char kSaid[]="Permissions policy violation: unload is not allowed in this document.";
    for (size_t r=0;r<sizeof(kRows)/sizeof(kRows[0]);r++) {
        char rule[200];
        lv_page("<script>onpagehide=onunload=function(e){navigator.sendBeacon('/b',e.type)}</script>",&s_leave_asking,
                kRows[r].header,kRows[r].value);
        snprintf(rule,sizeof(rule),"leaving: %s: the refusal is said where there is one",kRows[r].value ? kRows[r].value : "no header");
        check((strstr(request_record_text(),kSaid)!=NULL)==!kRows[r].given,rule);
        if (r==5)
            check(strstr(request_record_text(),"Parse of permissions policy failed")!=NULL,"leaving: a header that does not parse is said");
        lv_go("<p>two</p>","http://fixture.test/two",false);
        snprintf(rule,sizeof(rule),"%s",kRows[r].value ? kRows[r].value : "no header");
        lv_is(lv_sent(),kRows[r].given ? "pagehide|unload" : "pagehide",rule);
        lv_close();
    }
    /* A body's onunload is a handler only where the event is given. */
    for (int given=0;given<2;given++) {
        lv_page("<body onunload=\"navigator.sendBeacon('/b','attr')\">x",&s_leave_asking,
                given ? "Permissions-Policy" : NULL,"unload=*");
        page_told_left(&g.page,false,leaving_deadline());
        lv_is(lv_sent(),given ? "attr" : "",given ? "a body's onunload, allowed" : "a body's onunload, not allowed");
        check((strstr(request_record_text(),kSaid)!=NULL)==!given,"leaving: and is said where it is not");
        lv_close();
    }
}

/* THE TIME they have together. One that never ends is ended by the page's
 * own limit cut to what is left of it, and none after it is raised. */
static void lv_time_case(void) {
    lv_page("<script>onpagehide=function(){navigator.sendBeacon('/b','first');for(;;);};"
            "onunload=function(){navigator.sendBeacon('/b','late')}</script>",&s_window_identity,NULL,NULL);
    int64_t began=clock_us;
    clock_step=1000;
    start_trip("http://fixture.test/two",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    lv_arrive("<p id=out>two</p>","http://fixture.test/two",NULL,NULL,false);
    check(loop_settle(),"leaving: past a listener that never ends the next page arrives");
    clock_step=0;
    int64_t took=clock_us-began;
    check(took>=(int64_t)LEAVING_MS*1000 && took<(int64_t)g.script_ms*1000,"leaving: in the time a leaving has and not a script's own");
    check(view_turns() && probe_text_is("out","two"),"leaving: and is whole");
    lv_is(lv_sent(),"first","what it sent before that is on its way, and the next event never came");
    lv_close();
    /* The runtime that ends with a later listener takes no earlier one's
     * picture. */
    lv_page("<script>onpagehide=function(){new Image().src='/i.gif'};onunload=function(){for(;;);}</script>",&s_window_identity,NULL,NULL);
    fake_answer(NULL,"http://fixture.test/i.gif",200,"Content-Type: image/gif\r\n","GIF89a");
    clock_step=1000;
    page_told_left(&g.page,false,leaving_deadline());
    clock_step=0;
    check(!yonder_scripts_alive(g.page.scripts),"leaving: a listener past the time ends its page's scripts");
    (void)lv_sent();
    check(ol_sent("GET","http://fixture.test/i.gif",NULL)==1,"leaving: and the picture asked for before it is fetched");
    lv_close();
    /* The person's own limit where that is the shorter. */
    lv_page("<script>onpagehide=function(){for(;;);}</script>",&s_window_identity,NULL,NULL);
    yonder_scripts_set_execution_ms(g.page.scripts,300);
    clock_step=1000; began=clock_us;
    page_told_left(&g.page,false,leaving_deadline());
    clock_step=0;
    check(clock_us-began<1000000,"leaving: a shorter limit of the person's holds");
    lv_close();
    /* No time left: nothing is raised, and the record says why. */
    lv_page("<script>onpagehide=function(){navigator.sendBeacon('/b','x')}</script>",&s_window_identity,NULL,NULL);
    page_told_left(&g.page,false,os64_micros());
    check(strstr(request_record_text(),"its listeners took all the time a page being left is given")!=NULL,
          "leaving: with no time left the record says so");
    lv_is(lv_sent(),"","and nothing was heard");
    lv_close();
}

/* A REQUEST MADE IN A HANDLER outlives the page whatever its kind: a
 * beacon, an ordinary fetch and a picture nobody holds. One made before is
 * the page's own and goes with it. */
static void lv_requests_case(void) {
    int at;
    lv_page("<script>fetch('/before');onpagehide=function(){fetch('/f');new Image().src='/i.gif?gone';"
            "var i=new Image();i.src='/j.gif';var x=new XMLHttpRequest;x.open('GET','/x');x.send();"
            "navigator.sendBeacon('/b','b')}</script>",&s_window_identity,NULL,NULL);
    fake_answer(NULL,"http://fixture.test/x",200,"","");
    fake_answer(NULL,"http://fixture.test/f",200,"","");
    fake_answer(NULL,"http://fixture.test/i.gif?gone",200,"Content-Type: image/gif\r\n","GIF89a");
    fake_answer(NULL,"http://fixture.test/j.gif",200,"Content-Type: image/gif\r\n","GIF89a");
    check(nrequest_jobs==1,"leaving: the fetch before is the pool's");
    lv_go("<p>two</p>","http://fixture.test/two",false);
    check(nrequest_jobs==0,"leaving: and went with its page");
    (void)lv_sent();
    check(ol_sent("GET","http://fixture.test/f",NULL)==1,"leaving: a handler's ordinary fetch reached the wire");
    check(ol_sent("GET","http://fixture.test/x",NULL)==1,"leaving: and its XMLHttpRequest");
    check(ol_sent("GET","http://fixture.test/i.gif?gone",&at)==1 && ol_sent("GET","http://fixture.test/j.gif",NULL)==1,
          "leaving: and its pictures did");
    char field[600];
    if (at>=0) {
        check(strncmp(fake_requests[at].accept,"image/",6)==0,"leaving: a picture's request asks for a picture");
        lv_is(fake_field(at,"Referer",field,sizeof(field)),"http://fixture.test/p","and names the page that was left");
    }
    check(ol_sent("GET","http://fixture.test/before",NULL)==0 && ol_sent("POST",LV_TO,NULL)==1,"leaving: with the beacon, and not the one before");
    lv_close();
}

/* EVERY KIND OF LAST WORD BY EVERY WAY OF LEAVING: each request below is
 * made in one `pagehide` listener and reaches the wire once, whether the
 * page was on screen, still arriving, given up as its parse ended or
 * waiting for its sheet, and whether another page, a reload or the window's
 * close ends it. A picture whose address is an error, made last and so read
 * first, hides none of those before it. A picture asked for before the page
 * was left is no last word: a page never shown lets it go with itself,
 * unless the listener asks for the same one. */
#define LV_WORDS_BODY \
    "<img id=pic><iframe id=fr srcdoc='<p>f</p>'></iframe><script>onpagehide=function(){" \
    "navigator.sendBeacon('/b','beacon');fetch('/w-fetch');" \
    "var x=new XMLHttpRequest;x.open('GET','/w-xhr');x.send();" \
    "new Image().src='/w-image.gif';pic.src='/w-element.gif';" \
    "var s=new Image();s.srcset='/w-set.gif 1x';" \
    "var w=window.frames[0];if(w&&w.Image){w.navigator.sendBeacon('/b','child beacon');w.fetch('/w-child-fetch');" \
    "new w.Image().src='/w-child-image.gif';var c=new w.Image();c.srcset='/w-child-set.gif 1x';" \
    "var n=document.createElement('iframe');document.body.appendChild(n);" \
    "new n.contentWindow.Image().src='/w-born-image.gif'}" \
    "new Image().src='file:///nowhere.gif'}</script>"
#define LV_WORDS_UNSHOWN LV_WORDS_BODY \
    "<script>new Image().src='/w-before.gif';new Image().src='/w-again.gif';" \
    "addEventListener('pagehide',function(){new Image().src='/w-again.gif'})</script>"
enum { LV_BY_NEXT, LV_BY_RELOAD, LV_BY_CLOSE, LV_ARRIVING_NEXT, LV_ARRIVING_CLOSE, LV_PARSE_END, LV_SHEET_DROP,
       LV_SHEET_CLOSE, LV_WAYS };
static const char *const kLvWays[LV_WAYS]={"the page on screen, for another","the page on screen, reloaded",
    "the page on screen, its window closed","a page arriving, for another","a page arriving, its window closed",
    "a page given up as its parse ended","a page waiting for its sheet, let go",
    "a page waiting for its sheet, its window closed"};
static const struct { const char *url, *what; bool child; } kLvWords[]={
    {"http://fixture.test/w-fetch","an ordinary fetch",false}, {"http://fixture.test/w-xhr","an XMLHttpRequest",false},
    {"http://fixture.test/w-image.gif","a new Image",false},
    {"http://fixture.test/w-element.gif","an image of the page given an address",false},
    {"http://fixture.test/w-set.gif","an image given a srcset",false},
    {"http://fixture.test/w-child-fetch","a fetch through a frame's window",true},
    {"http://fixture.test/w-child-image.gif","a new Image of a frame's window",true},
    {"http://fixture.test/w-child-set.gif","a srcset of a frame's window",true},
    {"http://fixture.test/w-born-image.gif","a new Image of a frame the listener made",true},
};
#define LV_WORDS (sizeof(kLvWords)/sizeof(kLvWords[0]))
static void lv_words_answers(void) {
    fake_answer(NULL,"http://fixture.test/w-before.gif",200,"Content-Type: image/gif\r\n","GIF89a");
    fake_answer(NULL,"http://fixture.test/w-again.gif",200,"Content-Type: image/gif\r\n","GIF89a");
    for (size_t i=0;i<LV_WORDS;i++)
        fake_answer(NULL,kLvWords[i].url,200,strstr(kLvWords[i].url,".gif") ? "Content-Type: image/gif\r\n" : "","GIF89a");
}
static void lv_words_leave(int way) {
    if (way<=LV_BY_CLOSE) {
        lv_page(LV_WORDS_BODY "<p>one</p>",&s_window_identity,NULL,NULL);
        lv_words_answers();
        if (s_frames_switch) frames_scripts_settle();
        if (way==LV_BY_CLOSE) page_told_left(&g.page,true,leaving_deadline());
        else if (way==LV_BY_NEXT) lv_go("<p>two</p>","http://fixture.test/two",false);
        else {
            start_trip("http://fixture.test/p",NULL,NULL,NAV_RELOAD,WAY_BY_BROWSER,NULL);
            lv_arrive("<p>again</p>","http://fixture.test/p",NULL,NULL,false);
            check(loop_settle() && view_turns(),"leaving: the page comes again");
        }
        return;
    }
    ol_open();
    fake_answer(NULL,LV_TO,200,"","");
    lv_words_answers();
    if (way>=LV_PARSE_END) {
        loop_page(way==LV_PARSE_END ? LV_WORDS_UNSHOWN "<script>document.addEventListener('DOMContentLoaded',"
                                      "function(){location.replace('/elsewhere')})</script><p>one</p>"
                                    : LV_WORDS_UNSHOWN "<link rel=stylesheet href=wait.css><p>x</p>");
        check(loop_settle() && (way==LV_PARSE_END ? g.stream.active : g.coming.active),"leaving: a page not shown is at its place");
        if (way==LV_SHEET_DROP) coming_drop();
        else if (way==LV_SHEET_CLOSE) page_told_left(&g.coming.page,true,leaving_deadline());
        return;
    }
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char *html=pad_page(LV_WORDS_UNSHOWN "<p>more</p>");
    way_head_t h=stream_head("text/html","",false);
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    free(html);
    for (int i=0;i<50 && stream_turn();i++) {}
    check(yonder_scripts_alive(g.stream.scripts),"leaving: a page still arriving has its listener");
    if (way==LV_ARRIVING_NEXT) lv_go("<p>two</p>","http://fixture.test/two",false);
    else page_told_left(&g.stream.page,true,leaving_deadline());
}
static void lv_words_case(void) {
    for (int way=0;way<LV_WAYS;way++) {
        char rule[300];
        lv_words_leave(way);
        const char *said=lv_sent();
        snprintf(rule,sizeof(rule),"%s: its beacons",kLvWays[way]);
        lv_is(said,s_frames_switch ? "beacon|child beacon" : "beacon",rule);
        for (size_t i=0;i<LV_WORDS;i++) {
            int sent=ol_sent("GET",kLvWords[i].url,NULL), want=kLvWords[i].child && !s_frames_switch ? 0 : 1;
            snprintf(rule,sizeof(rule),"leaving: %s: %s, sent %d times of %d",kLvWays[way],kLvWords[i].what,sent,want);
            check(sent==want,rule);
        }
        if (way>LV_BY_CLOSE) {
            snprintf(rule,sizeof(rule),"leaving: %s: a picture asked for before is not sent",kLvWays[way]);
            check(ol_sent("GET","http://fixture.test/w-before.gif",NULL)==0,rule);
            snprintf(rule,sizeof(rule),"leaving: %s: and one asked for before and again is, once",kLvWays[way]);
            check(ol_sent("GET","http://fixture.test/w-again.gif",NULL)==1,rule);
        }
        lv_close();
    }
}

/* WHAT A HANDLER ASKS OF THE WINDOW: a navigation is nobody's, and what it
 * stores the next page reads. */
static void lv_doors_case(void) {
    fake_reset();
    s_storage=yonder_storage_new("/tmp/profile");
    lv_page("<script>onpagehide=function(){location.href='/elsewhere';sessionStorage.setItem('k','hide')};"
            "onunload=function(){location.reload();localStorage.setItem('k','unload')}</script>",&s_window_identity,NULL,NULL);
    const os64_work_id_t asked=pool_ids;
    lv_go("<p id=out>-</p><script>out.textContent=sessionStorage.getItem('k')+' '+localStorage.getItem('k')</script>",
          "http://fixture.test/two",false);
    check(probe_text_is("out","hide unload"),"leaving: what they stored is the next page's to read");
    check(!g.stream.active && pool_ids==asked+1 && g.way.depth==1,"leaving: and where they asked to go nobody went");
    lv_close();
    yonder_storage_free(s_storage);
    s_storage=NULL;
}

/* WHAT A HANDLER ASKS OF THE PAGE'S WIDGETS is done to none of them, and
 * holds nothing of a document that is freed next: on screen, as the window
 * closes, while the page arrives, and while it waits to be shown. */
#define LV_WIDGETS \
    "<form id=f action=/form><input id=i required name=q></form><a id=l href=/link>l</a>" \
    "<script>onpagehide=onunload=function(e){i.focus();i.blur();i.focus();f.reset();f.reportValidity();l.click();f.submit();" \
    "f.requestSubmit();navigator.sendBeacon('/b',e.type)}</script>"
static void lv_widgets_case(void) {
    /* A field focused as the page arrives is what `change` is judged by; the
     * page given up before it is shown lets it go. */
    for (int waits=0;waits<2;waits++) {
        loop_page(waits ? "<input id=i><script>i.focus()</script><link rel=stylesheet href=wait.css><p>x</p>"
                        : "<input id=i><script>i.focus();document.addEventListener('DOMContentLoaded',"
                          "function(){location.replace('/elsewhere')})</script>");
        check(loop_settle() && (waits ? g.coming.active : g.stream.active),"leaving: a page that focused a field has not been shown");
        if (waits) coming_drop();
        check(g.commit_node==NULL,"leaving: and is gone with nothing of it held");
        loop_drop();
    }
    lv_page(LV_WIDGETS,&s_window_identity,NULL,NULL);
    const os64_work_id_t asked=pool_ids;
    lv_go("<p>two</p>","http://fixture.test/two",false);
    lv_is(lv_sent(),"pagehide|unload","a page whose listeners move the focus and reset a form");
    check(g.nasks==0 && pool_ids==asked+1 && !g.stream.active,"leaving: and of what they asked nothing is left or done");
    lv_close();

    lv_page(LV_WIDGETS,&s_window_identity,NULL,NULL);
    page_told_left(&g.page,true,leaving_deadline());
    check(g.nasks==0,"leaving: nor as the window closes");
    lv_is(lv_sent(),"pagehide|unload","where they are heard too");
    lv_close();

    for (int waits=0;waits<2;waits++) {
        ol_open();
        fake_answer(NULL,LV_TO,200,"","");
        if (waits) {
            loop_page(LV_WIDGETS "<link rel=stylesheet href=wait.css><p>x</p>");
            check(loop_settle() && g.coming.active,"leaving: a page with widgets waits for its sheet");
            coming_drop();
        } else {
            stream_window();
            g.scripts_on=true; g.script_ms=5000; now_ms=100;
            start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
            char *html=pad_page(LV_WIDGETS "<p>more</p>");
            way_head_t h=stream_head("text/html","",false);
            yonder_mail_post_head(g.stream.mail,&h);
            stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
            free(html);
            for (int i=0;i<50 && stream_turn();i++) {}
            check(yonder_scripts_alive(g.stream.scripts),"leaving: a page with widgets has run its script as it arrives");
            stream_drop();
        }
        check(g.nasks==0,waits ? "leaving: nor of one that waited" : "leaving: nor of one that arrived");
        lv_is(lv_sent(),"pagehide|unload","heard before it was shown");
        lv_close();
    }
}

/* THROUGH A FRAME'S WINDOW a handler finds the same doors shut, a frame it
 * makes there included, and what it sends goes out: a frame with a script of
 * its own, whose window is there before the page is left, and one with none,
 * whose window the handler is the first to ask for. A picture it puts in a
 * frame goes out although the handler then has the frame laid out, which
 * gathers the frame's pictures again. */
static void lv_through_frame_case(void) {
    if (!s_frames_switch) return;
    static const char *const kFrames[]={"<iframe id=a srcdoc='<p>f</p>'></iframe>",
                                        "<iframe id=a srcdoc='<script>var own=1</script><p>f</p>'></iframe>"};
    for (int i=0;i<2;i++) {
        char page[1400], rule[200];
        snprintf(page,sizeof(page),"%s<script>"
            "function tried(w){var x=new w.XMLHttpRequest;x.open('GET','/sync',false);var said;"
            "try{x.send();said='sent'}catch(e){said=e.name}return String(w.open('/popped'))+' '+said}"
            "onpagehide=function(){var w=frames[0],said=tried(w);w.fetch('/ff');"
            "var p=w.document.createElement('img');p.src='/laid.gif';w.document.body.appendChild(p);"
            "var wide=w.document.body.offsetWidth>0;"
            "var n=document.createElement('iframe');document.body.appendChild(n);"
            "navigator.sendBeacon('/b',said+'|'+tried(n.contentWindow)+'|'+wide)}</script>",kFrames[i]);
        lv_page(page,&s_window_identity,NULL,NULL);
        frames_scripts_settle();
        fake_answer(NULL,"http://fixture.test/ff",200,"","");
        fake_answer(NULL,"http://fixture.test/laid.gif",200,"Content-Type: image/gif\r\n","GIF89a");
        lv_go("<p>two</p>","http://fixture.test/two",false);
        const char *who=i==0 ? "a frame with no script" : "a frame with a script";
        snprintf(rule,sizeof(rule),"%s: its own open and synchronous request",who);
        lv_is(lv_sent(),"null NetworkError|null NetworkError|true",rule);
        snprintf(rule,sizeof(rule),"leaving: %s: its fetch outlives them both",who);
        check(ol_sent("GET","http://fixture.test/ff",NULL)==1 && ol_sent("GET","http://fixture.test/sync",NULL)==0,rule);
        snprintf(rule,sizeof(rule),"leaving: %s: a picture put in it and laid out, sent %d times of 1",who,
                 ol_sent("GET","http://fixture.test/laid.gif",NULL));
        check(ol_sent("GET","http://fixture.test/laid.gif",NULL)==1,rule);
        lv_close();
    }
}

/* A PAGE NEVER SHOWN hears them when its scripts ran: one still arriving
 * when another navigation takes its place, one that navigated from its
 * DOMContentLoaded, and one arrived that waits for its sheet. */
static void lv_unshown_case(void) {
    ol_open();
    fake_answer(NULL,LV_TO,200,"","");
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char *html=pad_page("<script>onpagehide=function(e){navigator.sendBeacon('/b',e.type+document.readyState)}</script><p>more</p>");
    way_head_t h=stream_head("text/html","",false);
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    free(html);
    for (int i=0;i<50 && stream_turn();i++) {}
    check(g.stream.active && yonder_scripts_alive(g.stream.scripts),"leaving: a page still arriving has run its script");
    lv_go("<p>two</p>","http://fixture.test/two",false);
    lv_is(lv_sent(),"pagehideloading","one superseded while it arrived");
    lv_close();

    ol_open();
    fake_answer(NULL,LV_TO,200,"","");
    loop_page("<script>onpagehide=function(e){navigator.sendBeacon('/b',e.type+document.readyState)};"
              "document.addEventListener('DOMContentLoaded',function(){location.replace('/elsewhere')})</script><p>one</p>");
    check(loop_settle() && g.stream.active,"leaving: a page that navigates as its parse ends is on its way elsewhere");
    lv_is(lv_sent(),"pagehideinteractive","one that navigated from DOMContentLoaded");
    lv_close();

    ol_open();
    fake_answer(NULL,LV_TO,200,"","");
    loop_page("<script>onpagehide=function(e){navigator.sendBeacon('/b',e.type)}</script><link rel=stylesheet href=wait.css><p>x</p>");
    check(loop_settle() && g.coming.active,"leaving: an arrived page waits for its sheet");
    coming_drop();
    lv_is(lv_sent(),"pagehide","one that was never shown");
    lv_close();
}

/* WHAT THE NEXT PAGE IS TOLD: when `unload` ran, on its own clock, where
 * the page before was of its origin with a listener for it and no redirect
 * came through another; 0 otherwise. */
static void lv_timing_case(void) {
    static const char kRead[]="<p id=out>-</p><script>var t=performance.timing,n=performance.getEntriesByType('navigation')[0];"
        "out.textContent=[t.unloadEventStart>0,t.unloadEventEnd>=t.unloadEventStart&&t.unloadEventEnd>0,n.unloadEventStart>0,"
        "n.unloadEventEnd>=n.unloadEventStart&&n.unloadEventEnd>0].join()</script>";
    static const struct { const char *type, *url, *want, *rule; bool crossed; } kRows[]={
        {"unload","http://fixture.test/two","true,true,true,true","after an unload listener of its own origin",false},
        {"pagehide","http://fixture.test/two","false,false,false,false","after a page with no unload listener",false},
        {"unload","http://other.test/two","false,false,false,false","after a page of another origin",false},
        {"unload","http://fixture.test/two","false,false,false,false","through a redirect of another origin",true},
    };
    for (size_t r=0;r<sizeof(kRows)/sizeof(kRows[0]);r++) {
        char html[200];
        snprintf(html,sizeof(html),"<script>addEventListener('%s',function(){})</script>",kRows[r].type);
        lv_page(html,&s_window_identity,NULL,NULL);
        lv_go(kRead,kRows[r].url,kRows[r].crossed);
        lv_is(probe_text_of("out"),kRows[r].want,kRows[r].rule);
        lv_close();
    }
}

static void leaving_cases(void) {
    size_t before=0;
    for (int pass=0;pass<2;pass++) {
        if (pass==1) before=live;
        lv_order_case();
        lv_heard_case();
        lv_permission_case();
        lv_time_case();
        lv_requests_case();
        lv_words_case();
        lv_doors_case();
        lv_widgets_case();
        lv_through_frame_case();
        lv_unshown_case();
        lv_timing_case();
    }
    check(live==before,"leaving: nothing is kept of any of it");
}
