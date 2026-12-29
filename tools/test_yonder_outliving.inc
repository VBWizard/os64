/* REQUESTS THAT OUTLIVE THEIR PAGE (ORIGIN.md § 13a, outlive.h), yonder's
 * half: navigator.sendBeacon's and a fetch() that asked for `keepalive`,
 * from a page's script to the wire. Whose lane they take, the lines each
 * goes out with by its body and its page, the budget and whose it is, and
 * what becomes of one whose page has gone. The lane is the real one with
 * the real fetch job (test_yonder_scripts_host.c, `ol_begin`), held at its
 * start until a case lets it go; the call's own rules are
 * libdom's (test_dom_fetch.inc) and the lane's are test_outlive_host.c's.
 * Each expected line is Chrome 159's, read off a server's log for a page of
 * ours (the frames-f3 kit's workerscope/beacon). Included by
 * test_yonder_scripts_host.c after the frames cases, whose helpers it uses. */

#define OL_PAGE "https://fixture.test/dir/p?q=1"
#define OL_TO "https://fixture.test/b"
#define OL_FAR "https://b.test/b"

static void ol_open(void) {
    ol_begin();
    check(s_outlive!=NULL,"outliving: the lane is made");
}
static void ol_land(void) {
    (void)ol_turn();
    check(yonder_outlive_out(s_outlive)==0,"outliving: every request out ended");
}
static void ol_close(void) {
    __atomic_store_n(&s_ol_held,false,__ATOMIC_RELEASE);
    yonder_outlive_finish(s_outlive,os64_micros()+5000000);
    s_outlive=NULL;
}

/* The page at OL_PAGE in a window whose agent is `who`, its scripts run. */
static void ol_page(const char *html, const way_identity_t *who) {
    frames_load_page(html,OL_PAGE,true);
    g.way.identity=who;
    frames_scripts_settle();
}

static void ol_is(const char *got, const char *want, const char *rule) {
    char name[700];
    snprintf(name,sizeof(name),"outliving: %s (wanted \"%s\", got \"%s\")",rule,want,got);
    check(os64_streq(got,want),name);
}
/* What the page's element `out` reads. */
static void ol_out(const char *want, const char *rule) {
    const char *got=frames_text_in(&g.page,"out");
    ol_is(got!=NULL ? got : "(none)",want,rule);
}
/* How many requests of `method` went to `url`, the last one's index in
 * *last. */
static int ol_sent(const char *method, const char *url, int *last) {
    int n=0;
    if (last!=NULL) *last=-1;
    for (int i=0;i<nfake_requests && i<FAKE_REQUESTS;i++)
        if (os64_streq(fake_requests[i].url,url) && os64_streq(fake_requests[i].method,method)) {
            n++;
            if (last!=NULL) *last=i;
        }
    return n;
}
/* Request `i`'s lines a case asks about: mode|type|Origin|Referer|length,
 * "-" for a field not sent. */
static const char *ol_line(int i) {
    static char line[1200];
    char mode[64], origin[300], referer[300], type[200];
    if (i<0) return "not sent";
    const char *said[4]={fake_field(i,"Sec-Fetch-Mode",mode,sizeof(mode)),fake_field(i,"Content-Type",type,sizeof(type)),
                         fake_field(i,"Origin",origin,sizeof(origin)),fake_field(i,"Referer",referer,sizeof(referer))};
    if (said[1][0]=='\0') said[1]=fake_requests[i].content_type;
    snprintf(line,sizeof(line),"%s|%s|%s|%s|%zu",said[0][0] ? said[0] : "-",said[1][0] ? said[1] : "-",
             said[2][0] ? said[2] : "-",said[3][0] ? said[3] : "-",fake_requests[i].body_len);
    return line;
}

/* THE LINES, by what the call was given, to the page's own host and to
 * another: a type outside the safelist (a JSON Blob) is `cors`, asked first
 * where the host is another's. */
static void ol_lines_case(void) {
    static const struct { const char *name, *body, *mode, *type; int length; } kBodies[]={
        {"no body","","no-cors","-",0},
        {"null",",null","no-cors","-",0},
        {"an empty string",",''","no-cors","text/plain;charset=UTF-8",0},
        {"a string",",'words'","no-cors","text/plain;charset=UTF-8",5},
        {"a Blob with no type",",new Blob(['x'])","no-cors","-",1},
        {"a text Blob",",new Blob(['x'],{type:'text/plain'})","no-cors","text/plain",1},
        {"a JSON Blob",",new Blob(['{}'],{type:'application/json'})","cors","application/json",2},
        {"URLSearchParams",",new URLSearchParams('a=1&b=2')","no-cors","application/x-www-form-urlencoded;charset=UTF-8",7},
        {"a buffer",",new ArrayBuffer(4)","no-cors","-",4},
        {"a number",",5","no-cors","text/plain;charset=UTF-8",1},
    };
    for (size_t b=0;b<sizeof(kBodies)/sizeof(kBodies[0]);b++)
        for (int far=0;far<2;far++) {
            const char *to=far ? OL_FAR : OL_TO;
            char html[400], want[300], rule[200];
            ol_open();
            fake_answer("OPTIONS",OL_FAR,204,"Access-Control-Allow-Origin: https://fixture.test\r\n"
                        "Access-Control-Allow-Credentials: true\r\nAccess-Control-Allow-Headers: content-type\r\n",NULL);
            fake_answer("POST",to,200,"Access-Control-Allow-Origin: https://fixture.test\r\n"
                        "Access-Control-Allow-Credentials: true\r\n","ok");
            snprintf(html,sizeof(html),"<p id=out>-</p><script>out.textContent=navigator.sendBeacon('%s'%s)</script>",
                     to,kBodies[b].body);
            ol_page(html,&s_window_identity);
            snprintf(rule,sizeof(rule),"a beacon of %s to %s is taken",kBodies[b].name,far ? "another host" : "its own");
            ol_out("true",rule);
            check(nrequest_jobs==0 && yonder_outlive_out(s_outlive)==1,"outliving: a beacon is the lane's and not the pool's");
            ol_land();
            int at;
            bool asked=far && os64_streq(kBodies[b].mode,"cors");
            snprintf(want,sizeof(want),"%s|%s|https://fixture.test|%s|%d",kBodies[b].mode,kBodies[b].type,
                     far ? "https://fixture.test/" : OL_PAGE,kBodies[b].length);
            snprintf(rule,sizeof(rule),"a beacon of %s to %s",kBodies[b].name,far ? "another host" : "its own");
            check(ol_sent("POST",to,&at)==1 && ol_sent("OPTIONS",to,NULL)==(asked ? 1 : 0),rule);
            ol_is(ol_line(at),want,rule);
            char line[200];
            snprintf(line,sizeof(line),"request POST %s (beacon): 200 ",to);
            check(strstr(request_record_text(),line)!=NULL,"outliving: the page's record has the beacon's line, marked");
            frames_load_drop();
            ol_close();
        }
}

/* What WPT's beacon/ asks its own server about beyond the lines above: a
 * FormData's type names the boundary its body uses, an address is spelled
 * in UTF-8 whatever its page's encoding, and a preflight refused sends
 * nothing. */
static void ol_server_case(void) {
    int at;
    char type[200];
    ol_open();
    fake_answer("POST",OL_TO,200,"","");
    ol_page("<p id=out>-</p><script>var f=new FormData;f.append('a','1');navigator.sendBeacon('" OL_TO "',f)</script>",
            &s_window_identity);
    ol_land();
    check(ol_sent("POST",OL_TO,&at)==1,"outliving: a FormData beacon went out");
    if (at>=0) {
        const char *said=fake_field(at,"Content-Type",type,sizeof(type));
        if (said[0]=='\0') said=fake_requests[at].content_type;
        const char *mark=strstr(said,"boundary=");
        check(strncmp(said,"multipart/form-data;",20)==0 && mark!=NULL && mark[9]!='\0' &&
              fake_requests[at].body_len>strlen(mark+9)*2,"outliving: its type names a boundary");
    }
    frames_load_drop();
    ol_close();
    ol_open();
    fake_answer("POST",OL_TO "?icon=%EC%95%84%EC%9D%B4",200,"","");
    ol_page("<meta charset=euc-kr><p id=out>-</p><script>navigator.sendBeacon('/b?icon=\\uc544\\uc774','x')</script>",
            &s_window_identity);
    ol_land();
    check(ol_sent("POST",OL_TO "?icon=%EC%95%84%EC%9D%B4",NULL)==1,"outliving: a beacon's address is spelled in UTF-8");
    frames_load_drop();
    ol_close();
    ol_open();
    fake_answer("OPTIONS",OL_FAR,204,"",NULL);
    ol_page("<p id=out>-</p><script>out.textContent=navigator.sendBeacon('" OL_FAR
            "',new Blob(['{}'],{type:'application/json'}))</script>",&s_window_identity);
    ol_out("true","a beacon that must be asked about first is taken");
    ol_land();
    check(ol_sent("OPTIONS",OL_FAR,NULL)==1 && ol_sent("POST",OL_FAR,NULL)==0,
          "outliving: and not sent when the other host does not allow it");
    frames_load_drop();
    ol_close();
}

/* Under `no-referrer` and off its host by a 307 or a 308, its body and type
 * with it: the no-cors POST's `Origin` rule holds for a beacon. */
static void ol_origin_case(void) {
    int at;
    for (int status=307;status<=308;status++) {
        ol_open();
        fake_answer("POST",OL_TO,status,"Location: " OL_FAR "\r\n","");
        fake_answer("POST",OL_FAR,200,"","");
        ol_page("<p id=out>-</p><script>navigator.sendBeacon('" OL_TO "','words')</script>",&s_window_identity);
        ol_land();
        (void)ol_sent("POST",OL_FAR,&at);
        ol_is(ol_line(at),"no-cors|text/plain;charset=UTF-8|null|https://fixture.test/|5","a beacon sent on to another host");
        frames_load_drop();
        ol_close();
    }
    for (int naming=0;naming<2;naming++) {
        ol_open();
        fake_answer("POST",OL_TO,200,"","");
        ol_page("<meta name=referrer content=no-referrer><p id=out>-</p><script>navigator.sendBeacon('" OL_TO "','x')"
                "</script>",naming ? &s_naming_identity : &s_window_identity);
        ol_land();
        (void)ol_sent("POST",OL_TO,&at);
        ol_is(ol_line(at),naming ? "no-cors|text/plain;charset=UTF-8|https://fixture.test|-|1"
                                 : "no-cors|text/plain;charset=UTF-8|null|-|1","a beacon of a page that names nobody");
        frames_load_drop();
        ol_close();
    }
    if (!s_frames_switch) return;
    ol_open();
    fake_answer("POST",OL_TO,200,"","");
    ol_page("<p id=out>-</p><iframe id=a sandbox=allow-scripts srcdoc=\"<script>navigator.sendBeacon('" OL_TO
                     "','x')</script>\"></iframe>",&s_window_identity);
    frames_scripts_settle();
    ol_land();
    (void)ol_sent("POST",OL_TO,&at);
    char origin[300];
    ol_is(fake_field(at,"Origin",origin,sizeof(origin)),"null","a sandboxed frame's beacon names an opaque origin");
    frames_load_drop();
    ol_close();
}

/* THE BUDGET: 64 KiB of bodies out at a time, a beacon's and a keepalive
 * fetch's together, given back as each ends; a frame's document has one of
 * its own. An empty body always goes. */
static void ol_budget_case(void) {
    ol_open();
    fake_answer(NULL,OL_TO,200,"","ok");
    ol_page("<p id=out>-</p>",&s_window_identity);
    (void)frames_js("var s=n=>'x'.repeat(n),b=n=>navigator.sendBeacon('" OL_TO "',s(n));"
                    "window.b=b;window.s=s;out.textContent=[b(65537),b(65536),b(1),b(0)].join()");
    ol_out("false,true,false,true","a body past the budget is refused, one that fills it goes, and an empty one still");
    ol_land();
    (void)frames_js("window.said='';out.textContent=[b(40000),b(40000)].join();"
                    "fetch('" OL_TO "',{method:'POST',keepalive:true,body:s(40000)}).catch(function(e){said+=e.name});"
                    "fetch('" OL_TO "',{method:'POST',keepalive:true,body:s(20000)}).then(function(r){said+=r.status})");
    ol_out("true,false","what ended gave its bytes back, and two are counted together");
    check(yonder_outlive_out(s_outlive)==2 && nrequest_jobs==0,"outliving: a keepalive fetch is the lane's, one past the budget nobody's");
    ol_land();
    frames_answers_settle();
    (void)frames_js("out.textContent=said");
    ol_out("TypeError200","the fetch past the budget fails and the other is answered as any fetch is");
    frames_load_drop();
    ol_close();
    if (!s_frames_switch) return;
    ol_open();
    fake_answer(NULL,OL_TO,200,"","ok");
    ol_page("<p id=out>-</p><iframe id=a srcdoc='<p>f</p>'></iframe>",&s_window_identity);
    frames_scripts_settle();
    (void)frames_js("var s='x'.repeat(40000),w=document.getElementById('a').contentWindow;"
                    "out.textContent=[navigator.sendBeacon('" OL_TO "',s),w.navigator.sendBeacon('" OL_TO "',s),"
                    "navigator.sendBeacon('" OL_TO "',s),w.navigator.sendBeacon('" OL_TO "',s)].join()");
    ol_out("true,true,false,false","a frame's document has a budget of its own beside its page's");
    ol_land();
    frames_load_drop();
    ol_close();
}

/* THE PAGE GOES with all three out: the beacon and the keepalive fetch
 * reach the wire after it, the ordinary fetch was cancelled with it, and
 * the heap is what it was. */
static void ol_departed_case(void) {
    for (int pass=0;pass<2;pass++) {
        size_t before=live;
        ol_open();
        fake_answer("POST",OL_TO,200,"","ok");
        fake_answer("PUT",OL_TO,200,"","kept");
        ol_page("<p id=out>-</p><script>navigator.sendBeacon('" OL_TO "','x');"
                         "fetch('" OL_TO "',{method:'PUT',keepalive:true,body:'y'});fetch('" OL_TO "')</script>",&s_window_identity);
        check(yonder_outlive_out(s_outlive)==2 && nrequest_jobs==1,"outliving: two are the lane's and the third the pool's");
        unsigned cancels=request_cancels;
        probe_drop();
        check(nrequest_jobs==0 && request_cancels==cancels+1 && s_streamed==NULL && yonder_outlive_out(s_outlive)==2,
              "outliving: the page went, and only the ordinary fetch with it");
        ol_land();
        check(ol_sent("POST",OL_TO,NULL)==1 && ol_sent("PUT",OL_TO,NULL)==1 && ol_sent("GET",OL_TO,NULL)==0,
              "outliving: both went out after their page, whose answers are nobody's");
        pool_open=false; g.pool=NULL;
        fake_fetch_reset();
        ol_close();
        if (pass==1) check(live==before,"outliving: and nothing is kept of them");
    }
}

/* What is never taken: a beacon with no lane, one its page's mixed-content
 * rule blocks, and a keepalive fetch the page aborts. */
static void ol_refused_case(void) {
    fake_fetch_reset();
    ol_page("<p id=out>-</p><script>var said='';out.textContent=navigator.sendBeacon('" OL_TO "','x');"
                     "fetch('" OL_TO "',{keepalive:true}).catch(function(e){said=e.name})</script>",&s_window_identity);
    ol_out("false","a beacon with no lane is refused");
    frames_answers_settle();
    (void)frames_js("out.textContent=said");
    ol_out("TypeError","and a keepalive fetch fails");
    frames_load_drop();
    ol_open();
    fake_answer(NULL,OL_TO,200,"","ok");
    ol_page("<p id=out>-</p><script>out.textContent=navigator.sendBeacon('http://fixture.test/b','x')</script>",
            &s_window_identity);
    ol_out("false","a secure page's beacon to an address that is not is refused at the call");
    check(yonder_outlive_out(s_outlive)==0,"outliving: and nothing is out for it");
    (void)frames_js("var c=new AbortController;window.said='';"
                    "fetch('" OL_TO "',{keepalive:true,signal:c.signal}).catch(function(e){said=e.name});c.abort()");
    check(yonder_outlive_out(s_outlive)==0 && s_streamed==NULL,"outliving: an aborted keepalive fetch is given up");
    frames_answers_settle();
    (void)frames_js("out.textContent=said");
    ol_out("AbortError","and its page hears so");
    frames_load_drop();
    ol_close();
    check(ol_sent("GET",OL_TO,NULL)==0,"outliving: it never reached the wire");
}

/* THE POOL BREAKS, its workers gone: a keepalive fetch, whose threads are
 * the lane's, is still answered to the page that made it. */
static void ol_pool_case(void) {
    ol_open();
    fake_answer("PUT",OL_TO,200,"","kept");
    ol_page("<p id=out>-</p><script>var said='';fetch('" OL_TO "',{method:'PUT',keepalive:true,body:'y'})"
            ".then(function(r){return r.text()}).then(function(t){said+=t},function(e){said+=e.name})</script>",
            &s_window_identity);
    check(yonder_outlive_out(s_outlive)==1 && g.pool!=NULL,"outliving: the keepalive fetch is out and the pool is whole");
    int64_t was=pool_error;
    pool_error=-1;
    on_doorbell(&g.ui,&(os64_gui_event_t){.type=OS64_GUI_EVENT_DOORBELL,.doorbell.mask=BELL_WORK});
    pool_error=was;
    check(g.pool==NULL && s_streamed!=NULL,"outliving: the pool is gone and the page's hold on the answer is not");
    ol_land();
    frames_answers_settle();
    (void)frames_js("out.textContent=said");
    ol_out("kept","a keepalive fetch is answered after the pool broke");
    frames_load_drop();
    ol_close();
}

/* A WINDOW KEPT for its next document: a keepalive fetch of the first
 * document ends unheard in the second, whose own is answered, and whose
 * budget is its own: the two bodies would not fit in one. */
static void ol_kept_case(void) {
    if (!s_frames_switch) return;
    ol_open();
    fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
                "<script>fetch('" OL_TO "',{method:'PUT',keepalive:true,body:'2'.repeat(40000)}).then(r=>r.text()).then(t=>parent.log.push(t))</script>");
    fake_answer("POST",OL_TO,200,"","first");
    fake_answer("PUT",OL_TO,200,"","second");
    Page *a=keep_page("<iframe id=a src=f.html></iframe>",
                      "window.log=[];w.fetch('" OL_TO "',{method:'POST',keepalive:true,body:'1'.repeat(40000)})"
                      ".then(function(r){return r.text()}).then(function(t){log.push(t)},function(e){log.push(e.name)});");
    check(a!=NULL && yonder_outlive_out(s_outlive)==1,"outliving: the born document's keepalive fetch is out");
    frames_scripts_settle();
    check(yonder_outlive_out(s_outlive)==2,"outliving: and goes on beside the next document's");
    ol_land();
    frames_answers_settle();
    (void)frames_js("out.textContent=log.join()");
    check(ol_sent("POST",OL_TO,NULL)==1 && ol_sent("PUT",OL_TO,NULL)==1,"outliving: both went out");
    ol_out("TypeError,second","the first document's was cut from its page and the second's answered");
    /* Unheard means unwritten too: a record's line for an answer is written
     * by the document that hears it. */
    const char *record=request_record_text();
    check(strstr(record,"request PUT " OL_TO ": 200 ")!=NULL && strstr(record,"request POST " OL_TO)==NULL &&
          strstr(record,"request: POST " OL_TO)==NULL,
          "outliving: the record has the second document's answer and not the first's");
    frames_load_drop();
    ol_close();
}

static void outliving_cases(void) {
    ol_lines_case();
    ol_server_case();
    ol_origin_case();
    ol_budget_case();
    ol_departed_case();
    ol_refused_case();
    ol_pool_case();
    ol_kept_case();
}
