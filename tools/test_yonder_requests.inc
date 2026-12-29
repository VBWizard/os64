/* A SCRIPT'S REQUESTS, END TO END (MODERN_WEB.md § Slice 2): a page's
 * fetch() and XMLHttpRequest through yonder's window, the real fetch job
 * (userland/apps/yonder/fetch_job.c) run against the fake libfetch
 * (test_fetch_fake.inc) when a case lands it, its answer the page's task.
 * What reaches the wire (method, Origin, cookies, the preflight), what the
 * page sees, what the page's record says, and what a departure cancels. */

/* The worker's part for the request whose address ends with `tail`: the
 * fetch job run for real, then reaped as the pool would. False when no such
 * request is out. */
static bool request_land(const char *tail) {
    for(int i=0;i<nrequest_jobs;i++) {
        const char *url=request_jobs[i].job->url;
        size_t n=strlen(url), t=strlen(tail);
        if(n<t || strcmp(url+n-t,tail)!=0) continue;
        os64_work_id_t id=request_jobs[i].id; yonder_fetch_job_t *job=request_jobs[i].job;
        request_jobs[i]=request_jobs[--nrequest_jobs];
        void *got=NULL;
        (void)yonder_fetch_run(job,NULL,NULL,&got);
        reaped(id,job,got);
        return true;
    }
    return false;
}

/* The page's record, rendered, into a static buffer. */
static const char *request_record_text(void) {
    static char text[16384];
    text[0]='\0';
    if(g.page.diag!=NULL) yonder_diag_render(g.page.diag,text,sizeof(text));
    return text;
}

static void request_drop(void) {
    while(nrequest_jobs>0) { nrequest_jobs--; yonder_fetch_release(request_jobs[nrequest_jobs].job,NULL); }
    loop_drop();
    fake_fetch_reset();
}

/* Same origin: a JSON answer reaches the page as a task, and the record
 * has its line. */
static void request_same_origin_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/data.json",200,"Content-Type: application/json\r\n","{\"v\":\"got\"}");
    loop_page("<p id=out>x</p><script>fetch('/data.json').then(r=>r.json()).then(j=>{"
        "document.getElementById('out').textContent=j.v});</script>");
    check(loop_settle() && g.page.tree!=NULL && nrequest_jobs==1,"requests: a page's fetch is a job on the pool");
    check(request_land("/data.json") && loop_settle(),"requests: the job runs and is reaped");
    check(script_rebuild() && probe_text_is("out","got"),"requests: the answer reaches the page as its task");
    char origin[64];
    check(nfake_requests==1 && !strcmp(fake_requests[0].method,"GET") &&
          fake_field(0,"Origin",origin,sizeof(origin))[0]=='\0',
          "requests: a same-origin GET carries no Origin");
    check(strstr(request_record_text(),"request GET http://fixture.test/data.json: 200 basic, 0 hops, 11 bytes in 0 ms\n")!=NULL,
          "requests: the page's record has the request's line, with its hops, its bytes and its time");
    request_drop();
}

/* With the clock moving, a request's line says how long it waited for a
 * worker and how long its answer waited for the window. */
static void request_waits_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/w.json",200,"Content-Type: application/json\r\n","{}");
    loop_page("<script>fetch('/w.json')</script>");
    check(loop_settle() && nrequest_jobs==1,"requests: the fetch is out");
    clock_step=1000;
    bool landed=request_land("/w.json");
    clock_step=0;
    const char *text=request_record_text();
    const char *line=strstr(text,"request GET http://fixture.test/w.json: ");
    check(landed && line!=NULL && strstr(line,", queued ")!=NULL && strstr(line," ms later")!=NULL &&
          strstr(line,", queued ")<strchr(line,'\n') && strstr(line," ms later")<strchr(line,'\n'),
          "requests: the line says the wait for a worker and the wait to be heard");
    request_drop();
}

/* A request's cache mode (SCRIPT_CACHE.md § 5) reaches its job, and one
 * that names none is the default; a module's fetch is said to be one. */
static void request_cache_mode_case(void) {
    fake_fetch_reset();
    loop_page("<script>fetch('/a',{cache:'no-store'});fetch('/b',{cache:'force-cache'});fetch('/c');</script>");
    check(loop_settle() && nrequest_jobs==3,"requests: three fetches are out");
    way_cache_mode_t a=WAY_CACHE_DEFAULT, b=WAY_CACHE_DEFAULT, c=WAY_CACHE_NO_STORE;
    bool module=false;
    for(int i=0;i<nrequest_jobs;i++) {
        const char *url=request_jobs[i].job->url;
        size_t n=strlen(url);
        if(url[n-1]=='a') a=request_jobs[i].job->cache_mode;
        if(url[n-1]=='b') b=request_jobs[i].job->cache_mode;
        if(url[n-1]=='c') c=request_jobs[i].job->cache_mode;
        module|=request_jobs[i].job->module;
    }
    check(a==WAY_CACHE_NO_STORE && b==WAY_CACHE_FORCE_CACHE && c==WAY_CACHE_DEFAULT && !module,
          "requests: each fetch's job carries its cache mode, and none is a module's");
    request_drop();
    fake_fetch_reset();
    loop_page("<script type=module src=/m.js></script>");
    check(loop_settle() && nrequest_jobs==1 && request_jobs[0].job->module &&
          request_jobs[0].job->cache_mode==WAY_CACHE_DEFAULT,
          "requests: a module's fetch is a module's, in the default mode");
    request_drop();
}

/* Cross origin: a CORS answer the page may read, one it may not, and a
 * preflight before a PUT. */
static void request_cors_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://other.test/open",200,"Access-Control-Allow-Origin: *\r\nX-Secret: s\r\n","open");
    fake_answer("GET","http://other.test/shut",200,"","shut");
    fake_answer("OPTIONS","http://other.test/put",204,
                "Access-Control-Allow-Origin: http://fixture.test\r\nAccess-Control-Allow-Methods: PUT\r\n",NULL);
    fake_answer("PUT","http://other.test/put",200,"Access-Control-Allow-Origin: http://fixture.test\r\n","put");
    loop_page("<p id=a>x</p><p id=b>x</p><p id=c>x</p><script>"
        "function say(id,t){document.getElementById(id).textContent=t}"
        "fetch('http://other.test/open').then(r=>r.text().then(t=>say('a',r.type+' '+t+' '+r.headers.get('x-secret'))));"
        "fetch('http://other.test/shut').then(()=>say('b','read'),e=>say('b',e.name));"
        "fetch('http://other.test/put',{method:'PUT',body:'p'}).then(r=>r.text()).then(t=>say('c',t));</script>");
    check(loop_settle() && nrequest_jobs==3,"requests: three cross-origin fetches out");
    check(request_land("/open") && request_land("/shut") && request_land("/put") && loop_settle() && script_rebuild(),
          "requests: each answered");
    check(probe_text_is("a","cors open null"),"requests: a CORS answer is read, its unexposed header hidden");
    check(probe_text_is("b","TypeError"),"requests: an answer that does not allow the origin is a TypeError");
    check(probe_text_is("c","put"),"requests: a PUT across origins is preflighted and sent");
    char origin[64];
    bool preflighted=false;
    for(int i=0;i+1<nfake_requests;i++)
        if(!strcmp(fake_requests[i].method,"OPTIONS") && !strcmp(fake_requests[i+1].method,"PUT") &&
           !strcmp(fake_field(i+1,"Origin",origin,sizeof(origin)),"http://fixture.test"))
            preflighted=true;
    check(preflighted,"requests: the preflight goes first, and the PUT names the page's origin");
    const char *record=request_record_text();
    check(strstr(record,"FAILED request: GET http://other.test/shut: ")!=NULL,
          "requests: a CORS failure is a FAILED line in the page's record");
    request_drop();
}

/* XMLHttpRequest, asynchronous and synchronous, through the same job. */
static void request_xhr_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/a.txt",200,"Content-Type: text/plain\r\n","async");
    fake_answer("GET","http://fixture.test/s.txt",200,"Content-Type: text/plain\r\n","sync");
    loop_page("<p id=a>x</p><p id=s>x</p><script>"
        "var x=new XMLHttpRequest();x.open('GET','/a.txt');var seen=[];"
        "x.onreadystatechange=()=>seen.push(x.readyState);"
        "x.onload=()=>{document.getElementById('a').textContent=seen.join('')+' '+x.responseText};x.send();"
        "var y=new XMLHttpRequest();y.open('GET','/s.txt',false);y.send();"
        "document.getElementById('s').textContent=y.status+' '+y.responseText;</script>");
    check(loop_settle() && script_rebuild() && probe_text_is("s","200 sync"),
          "requests: a synchronous XMLHttpRequest runs the job on the window thread");
    check(request_land("/a.txt") && loop_settle() && script_rebuild() && probe_text_is("a","234 async"),
          "requests: an asynchronous one fires its events as its answer's task");
    const char *record=request_record_text();
    check(strstr(record,"request GET http://fixture.test/s.txt: 200 basic, 0 hops, 4 bytes in 0 ms, synchronous")!=NULL,
          "requests: the record says a synchronous request stopped the page");
    request_drop();
}

/* Aborting cancels the job; the page departing cancels what is out. */
static void request_cancel_case(void) {
    fake_fetch_reset();
    unsigned cancels=request_cancels;
    loop_page("<p id=out>x</p><script>var c=new AbortController();"
        "fetch('/slow',{signal:c.signal}).catch(e=>{document.getElementById('out').textContent=e.name});"
        "fetch('/left');setTimeout(()=>c.abort(),10);</script>");
    check(loop_settle() && nrequest_jobs==2,"requests: two out");
    now_ms+=20;
    check(script_turn() && script_rebuild() && probe_text_is("out","AbortError") && request_cancels==cancels+1,
          "requests: an abort rejects the fetch and cancels its job");
    page_departs();
    check(request_cancels==cancels+2 && nrequest_jobs==0,"requests: the page departing cancels what is out");
    request_drop();
}

/* The fake's request for the address ending with `tail`, -1 for none. */
static int request_sent(const char *tail) {
    for(int i=0;i<nfake_requests;i++) {
        size_t n=strlen(fake_requests[i].url), t=strlen(tail);
        if(n>=t && !strcmp(fake_requests[i].url+n-t,tail)) return i;
    }
    return -1;
}

/* A REQUEST'S ORIGIN IS ITS OWN PAGE'S, at every moment of the page's
 * life, and never the page on screen's (here, none). A page asked for as
 * http:// that a redirect sent to https:// asks for its own files by
 * relative address: at parse, at DOMContentLoaded (while stream_finish
 * holds the page, as g.finishing, between the stream and the screen), at
 * load, and from a timer. Each is same-origin, so basic, with no Origin
 * and the page's own address as its Referer; a <script src> its
 * DOMContentLoaded adds names the same page, and so does a synchronous
 * XMLHttpRequest. */
static void request_redirected_page_case(void) {
    fake_fetch_reset();
    static const char *const kMoments[]={"parse","ready","load","timer","sync"};
    for(size_t i=0;i<sizeof(kMoments)/sizeof(kMoments[0]);i++) {
        static char urls[5][64];
        snprintf(urls[i],sizeof(urls[i]),"https://fixture.test/%s.json",kMoments[i]);
        fake_answer("GET",urls[i],200,"Content-Type: application/json\r\n","{}");
    }
    loop_asked="http://fixture.test"; loop_final="https://fixture.test/"; loop_encrypted=true;
    loop_page("<p id=out>x</p><script>var seen=[];"
        "function say(){seen.sort();document.getElementById('out').textContent=seen.join(' ')}"
        "function get(n){fetch('/'+n+'.json',{cache:'no-store'}).then(r=>{seen.push(n+'='+r.type);say()},"
        "e=>{seen.push(n+'='+e.name);say()})}"
        "get('parse');"
        "document.addEventListener('DOMContentLoaded',()=>{get('ready');"
        "var s=document.createElement('script');s.src='/late.js';document.head.appendChild(s);"
        "var x=new XMLHttpRequest();x.open('GET','/sync.json',false);"
        "try{x.send();seen.push('sync='+x.status)}catch(e){seen.push('sync='+e.name)}});"
        "window.addEventListener('load',()=>get('load'));"
        "setTimeout(()=>get('timer'),10);</script>");
    loop_asked=loop_final=NULL; loop_encrypted=false;
    check(loop_settle() && g.page.tree!=NULL && os64_streq(g.page.way.url,"https://fixture.test/") &&
          nrequest_jobs==2,"requests: a redirected page's fetches at parse and DOMContentLoaded are out");
    bool late=false;
    for(int i=0;i<nscript_jobs;i++) {
        const yonder_script_job_t *job=script_jobs[i].job;
        if(os64_streq(job->url,"https://fixture.test/late.js"))
            late=os64_streq(job->hooks.referrer,"https://fixture.test/");
    }
    check(late,"requests: a script its DOMContentLoaded adds is fetched with the page's own address as Referer");
    /* The script it added holds the page's load. */
    check(script_land("/late.js","") && loop_load() && nrequest_jobs==3,"requests: and its load's");
    now_ms+=20;
    check(script_turn() && nrequest_jobs==4,"requests: and its timer's");
    for(int i=0;i<nrequest_jobs;i++) {
        char origin[WAY_ORIGIN_TEXT_MAX];
        way_origin_serialize(&request_jobs[i].job->request.origin,origin,sizeof(origin));
        char what[160];
        snprintf(what,sizeof(what),"requests: %s's origin is the page's own, after its redirect",
                 request_jobs[i].job->url);
        check(os64_streq(origin,"https://fixture.test"),what);
    }
    check(request_land("/parse.json") && request_land("/ready.json") && request_land("/load.json") &&
          request_land("/timer.json") && loop_settle() && script_rebuild(),"requests: each is answered");
    check(probe_text_is("out","load=basic parse=basic ready=basic sync=200 timer=basic"),
          "requests: every one is same-origin, read as basic");
    for(size_t m=0;m<sizeof(kMoments)/sizeof(kMoments[0]);m++) {
        char tail[32], origin[64], referer[96], what[160];
        snprintf(tail,sizeof(tail),"/%s.json",kMoments[m]);
        int i=request_sent(tail);
        fake_field(i,"Origin",origin,sizeof(origin));
        fake_field(i,"Referer",referer,sizeof(referer));
        snprintf(what,sizeof(what),"requests: the %s fetch carries no Origin and the page's address as Referer",
                 kMoments[m]);
        check(i>=0 && origin[0]=='\0' && os64_streq(referer,"https://fixture.test/"),what);
    }
    const char *record=request_record_text();
    check(strstr(record,"request GET https://fixture.test/ready.json: 200 basic, 0 hops, 2 bytes in 0 ms\n")!=NULL &&
          strstr(record,"request GET https://fixture.test/sync.json: 200 basic, 0 hops, 2 bytes in 0 ms, synchronous")!=NULL &&
          strstr(record,"FAILED request")==NULL,
          "requests: the page's record has them as basic, the synchronous one included");
    /* A serial no page has is a page gone: what it asks for is refused,
     * never sent as the page on screen's. */
    uint64_t gone=g.page.serial+1000;
    os64_dom_request_t q={.url="https://fixture.test/gone.json",.method="GET",.headers=""};
    os64_dom_response_t answer;
    int jobs=nrequest_jobs, scripts=nscript_jobs, sent=nfake_requests;
    check(script_request(NULL,gone,1,&q)==0 && !script_run(NULL,gone,&q,NULL,NULL,&answer) &&
          script_fetch(NULL,gone,1,"https://fixture.test/gone.js","",&OS64_DOM_SCRIPT_SAYS_NOTHING)==0 &&
          nrequest_jobs==jobs && nscript_jobs==scripts && nfake_requests==sent,
          "requests: a page that is gone has its requests refused");
    request_drop();
}

/* A PAGE'S NAVIGATION IS ITS OWN too: the page that asks is named in its
 * Referer, judged for a downgrade, and given the line a refusal writes,
 * wherever that page is in its arrival — never the page on screen, which
 * here is an http:// page A while the asking page B is https://. */

/* Page A on screen, then B arriving with `rest`, its body whole when
 * `done`. */
static void nav_from_b(const char *rest, bool done) {
    loop_final="http://fixture.test/a";
    loop_page("<p>A</p>");
    loop_final=NULL;
    check(loop_settle() && view_turns() && os64_streq(g.page.way.url,"http://fixture.test/a"),"navigations: A on screen");
    start_trip("https://fixture.test/b",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char *html=pad_page(rest);
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),"https://fixture.test/b");
    h.encrypted=true;
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    if(done) stream_post_verdict(true,OS64_FETCH_OK,"");
    free(html);
}

/* The navigation the window sent last: its address and its Referer. */
static bool nav_sent(const char *url, const char *referrer) {
    const yonder_trip_t *trip=pool_work.job;
    return trip!=NULL && trip->kind==YONDER_JOB_TRIP && os64_streq(trip->url,url) &&
           os64_streq(trip->referrer,referrer);
}

static void nav_referrer_case(const char *when, const char *rest, bool waits) {
    char what[160];
    nav_from_b(rest,true);
    loop_settle();
    if(waits) {
        check(g.coming.active,"navigations: B waits for its sheet");
        now_ms+=50;
        loop_settle();
    }
    snprintf(what,sizeof(what),"navigations: location.href %s names B as its Referer, not the page on screen",when);
    check(nav_sent("https://fixture.test/next","https://fixture.test/b"),what);
    loop_drop();
}

static void nav_refused_case(const char *when, const char *rest) {
    char what[160];
    nav_from_b(rest,true);
    snprintf(what,sizeof(what),"navigations: a refused location.href %s is a line in B's record",when);
    check(loop_settle() && view_turns() && os64_streq(g.page.way.url,"https://fixture.test/b") &&
          strstr(request_record_text(),"FAILED link refused: ")!=NULL,what);
    loop_drop();
}

static void navigation_cases(void) {
    nav_referrer_case("from the parse","<script>location.href='/next'</script><p>tail</p>",false);
    nav_referrer_case("at DOMContentLoaded",
        "<script>document.addEventListener('DOMContentLoaded',()=>{location.href='/next'})</script>",false);
    nav_referrer_case("while B waits for its sheets",
        "<script>setTimeout(()=>{location.href='/next'},10)</script><link rel=stylesheet href=wait.css>",true);
    nav_refused_case("from the parse","<script>location.href='ftp://fixture.test/f'</script><p>tail</p>");
    nav_refused_case("at DOMContentLoaded",
        "<script>document.addEventListener('DOMContentLoaded',()=>{location.href='ftp://fixture.test/f'})</script>");
    /* B, encrypted, sends the person to an address in the clear while it
     * is still arriving: that is a downgrade from B, whatever A is, so it
     * is asked first, and a yes sends it with B's Referer. */
    nav_from_b("<script>location.href='http://fixture.test/plain'</script><p>tail</p>",false);
    check(loop_settle() && g.stream.active && g.asker==ASK_REQUEST && g.pending.downgrade,
          "navigations: B's location.href to http:// is a downgrade from B, and asked about");
    bar_answered(true);
    check(nav_sent("http://fixture.test/plain","https://fixture.test/b"),
          "navigations: the yes sends it with B's Referer");
    loop_drop();
    /* A person's click on B once it is shown names B, as it always has. */
    nav_from_b("<a id=l href=/next>go</a>",true);
    check(loop_settle() && view_turns() && os64_streq(g.page.way.url,"https://fixture.test/b"),"navigations: B shown");
    input_click_at("l");
    check(nav_sent("https://fixture.test/next","https://fixture.test/b"),"navigations: a click on B names B");
    loop_drop();
}

/* A page at an address longer than its scripts' host keeps
 * (OS64_DOM_URL_MAX) holds only its start there, and a cut address names a
 * page that is not this one: what its script fetch and its fetch() name is
 * the page's whole address. Past WAY_REFERER_BYTES either goes as the
 * page's origin, on its own site too. */
static void request_long_address_case(void) {
    static char address[OS64_DOM_URL_MAX+1024];
    int n=snprintf(address,sizeof(address),"https://fixture.test/long?q=");
    memset(address+n,'a',sizeof(address)-1-n);
    address[sizeof(address)-1]='\0';
    check(sizeof(((way_head_t *)0)->url)>sizeof(address),"long address: the head holds it whole");
    fake_fetch_reset();
    fake_answer("GET","https://fixture.test/f.json",200,"Content-Type: application/json\r\n","{}");
    loop_asked=address; loop_final=address; loop_encrypted=true;
    loop_page("<script>document.addEventListener('DOMContentLoaded',()=>{"
        "var s=document.createElement('script');s.src='/s.js';document.head.appendChild(s);"
        "fetch('/f.json')});setTimeout(()=>{location.href='/next'},10)</script>");
    loop_asked=loop_final=NULL; loop_encrypted=false;
    check(loop_settle() && os64_streq(g.page.way.url,address) && nrequest_jobs==1,
          "long address: the page arrives, and its fetch is out");
    bool script=false;
    for(int i=0;i<nscript_jobs;i++) {
        const yonder_script_job_t *job=script_jobs[i].job;
        if(os64_streq(job->url,"https://fixture.test/s.js")) script=os64_streq(job->hooks.referrer,address) &&
            os64_streq(referer_line(job->url,job->hooks.referrer,job->hooks.policy),"https://fixture.test/");
    }
    check(script,"long address: its script's fetch names the page, whose origin goes");
    char origin[WAY_ORIGIN_TEXT_MAX];
    way_origin_serialize(&request_jobs[0].job->request.origin,origin,sizeof(origin));
    check(os64_streq(request_jobs[0].job->referrer,address) && os64_streq(origin,"https://fixture.test"),
          "long address: its fetch() names the page, and is still the page's own origin");
    check(request_land("/f.json") && loop_settle(),"long address: the fetch is answered");
    char referer[64]="x";
    fake_field(request_sent("/f.json"),"Referer",referer,sizeof(referer));
    check(os64_streq(referer,"https://fixture.test/"),"long address: the page's origin reaches the wire");
    now_ms+=20;
    /* libdom's own copy of the address, which a navigation is asked with, is
     * the cut one: its origin is the page's all the same. */
    check(script_turn(),"long address: its script navigates");
    const yonder_trip_t *next=pool_work.job;
    check(next!=NULL && next->kind==YONDER_JOB_TRIP && os64_streq(next->url,"https://fixture.test/next") &&
          os64_streq(trip_line(next),"https://fixture.test/"),
          "long address: its navigation sends the page's origin");
    request_drop();
    /* The page's address moves the same way: a binding refuses to push an
     * address past its own limit, so a page gets back to its long address
     * by traversing to the entry it arrived at, and away from it by
     * traversing to the one it pushed. Each move is kept or cut as the
     * arrival was, and either entry names the page at its whole address. */
    loop_asked=address; loop_final=address; loop_encrypted=true;
    loop_page("<script>onload=()=>history.pushState(null,'','/short');"
        "onpopstate=()=>{var s=document.createElement('script');"
        "s.src=location.pathname=='/short'?'/whole.js':'/cut.js';document.head.appendChild(s)}</script>");
    loop_asked=loop_final=NULL; loop_encrypted=false;
    check(loop_settle() && view_turns() && os64_streq(g.page.way.url,"https://fixture.test/short"),
          "long address: the page pushes a short address");
    session_go(-1,WAY_BY_BROWSER,NULL);
    check(loop_settle() && view_turns() && os64_streq(g.page.way.url,address),"long address: Back to the long one");
    session_go(1,WAY_BY_BROWSER,NULL);
    check(loop_settle() && view_turns() && os64_streq(g.page.way.url,"https://fixture.test/short"),
          "long address: Forward to the short one");
    bool cut=false, whole=false;
    for(int i=0;i<nscript_jobs;i++) {
        const yonder_script_job_t *job=script_jobs[i].job;
        if(os64_streq(job->url,"https://fixture.test/cut.js")) cut=os64_streq(job->hooks.referrer,address);
        if(os64_streq(job->url,"https://fixture.test/whole.js"))
            whole=os64_streq(job->hooks.referrer,"https://fixture.test/short");
    }
    check(cut && whole,"long address: a move to the long address names it whole, and back from it the short one");
    request_drop();
}

/* A BODY THAT STREAMS (STREAMS.md § 5, S3): the job writes the body down
 * its pipe a piece at a time, and the window hands the page each piece it
 * asks for while the job is still reading. The fake's read hook is where
 * the window turns, as it would while a worker waits on the wire; each
 * turn notes what the page had then. What the page never asked for is
 * handed over when the job is reaped, and so is the end. */
static char stream_seen[512];
static uint64_t stream_step_ms;
static void stream_hook(size_t at) {
    (void)at;
    now_ms+=stream_step_ms;
    bodies_turn();
    script_rebuild();
    size_t n=strlen(stream_seen);
    snprintf(stream_seen+n,sizeof(stream_seen)-n,"%s%s",n?"|":"",probe_text_of("out"));
}

static void request_stream_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/s",200,"Content-Type: text/plain\r\n","aaaabbbbcccc")->piece=4;
    loop_page("<p id=out>-</p><script>var log=[];function say(){document.getElementById('out').textContent=log.join(',')}"
        "fetch('/s').then(r=>{log.push('head');say();const rd=r.body.getReader();"
        "const go=()=>rd.read().then(c=>{if(c.done){log.push('done');say();return}"
        "log.push(new TextDecoder().decode(c.value));say();go()});go()});</script>");
    check(loop_settle() && nrequest_jobs==1,"stream: the fetch is out");
    stream_seen[0]='\0';
    stream_step_ms=0;
    fake_read_hook=stream_hook;
    bool landed=request_land("/s");
    fake_read_hook=NULL;
    check(landed && !strcmp(stream_seen,"head|head,aaaa|head,aaaa,bbbb"),
          "stream: the head, then each piece, reach the page while the job reads");
    if(strcmp(stream_seen,"head|head,aaaa|head,aaaa,bbbb")) fprintf(stderr,"stream: seen %s\n",stream_seen);
    check(loop_settle() && script_rebuild() && probe_text_is("out","head,aaaa,bbbb,cccc,done"),
          "stream: the last piece and the end come with the job's reap");
    check(strstr(request_record_text(),"request GET http://fixture.test/s: 200 basic, 0 hops, 12 bytes")!=NULL,
          "stream: the record counts the bytes that streamed");
    check(s_streamed==NULL,"stream: the window holds no pipe once the request is done");
    request_drop();

    /* Nobody reads while the job runs: the whole body is handed over at the
     * reap, queued, and read whole later. */
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/q",200,"","0123456789")->piece=3;
    loop_page("<p id=out>-</p><script>fetch('/q').then(r=>{window.held=r});"
        "setTimeout(()=>held.text().then(t=>{document.getElementById('out').textContent=t}),50);</script>");
    check(loop_settle() && request_land("/q") && loop_settle(),"stream: a body nobody reads yet");
    now_ms+=60;
    check(script_turn() && script_rebuild() && probe_text_is("out","0123456789"),
          "stream: what waited is read whole later");
    request_drop();

    /* A body that breaks part way: the page's read rejects, and the record
     * says why. */
    fake_fetch_reset();
    fake_answer_t *broke=fake_answer("GET","http://fixture.test/b",200,"","abcdefghij");
    broke->piece=4;
    broke->cut=6;
    loop_page("<p id=out>-</p><script>fetch('/b').then(r=>r.text()).then(t=>{document.getElementById('out').textContent=t},"
        "e=>{document.getElementById('out').textContent=e.name})</script>");
    check(loop_settle() && request_land("/b") && loop_settle() && script_rebuild() && probe_text_is("out","TypeError"),
          "stream: a body that breaks part way rejects the page's read");
    check(strstr(request_record_text(),"FAILED request: GET http://fixture.test/b: ")!=NULL,
          "stream: the record has the broken request, as a FAILED line");
    request_drop();

    /* The page cancels part way: the job stops reading at its next piece. */
    fake_fetch_reset();
    static char big[4096];
    memset(big,'x',sizeof(big)-1);
    fake_answer("GET","http://fixture.test/c",200,"",big)->piece=16;
    loop_page("<script>fetch('/c').then(r=>{const rd=r.body.getReader();rd.read().then(()=>rd.cancel())});</script>");
    stream_seen[0]='\0';
    fake_read_hook=stream_hook;
    check(loop_settle() && request_land("/c"),"stream: a body the page cancels");
    fake_read_hook=NULL;
    check(fake_reads<8 && s_streamed==NULL,"stream: the job stopped reading once the page cancelled");
    request_drop();

    /* What a reaped job's pipe still holds goes a megabyte a turn at most
     * (pieces of 64 KiB while the page asks), never all in one turn, and
     * the head takes its turn alone: the window paints between them. */
    fake_fetch_reset();
    static char three[3 * 1024 * 1024 + 512];
    memset(three,'z',sizeof(three)-1);
    fake_answer("GET","http://fixture.test/p",200,"",three);
    loop_page("<p id=out>-</p><script>var got=0;fetch('/p').then(r=>{const rd=r.body.getReader();"
        "const go=()=>rd.read().then(c=>{if(c.done){document.getElementById('out').textContent='done '+got;return}"
        "got+=c.value.length;document.getElementById('out').textContent=String(got);go()});go()});</script>");
    check(loop_settle() && request_land("/p"),"stream: a body still in its pipe when its job is reaped");
    char paced[160]="";
    for(int t=0;t<4;t++) {
        bodies_turn();
        script_rebuild();
        size_t n=strlen(paced);
        snprintf(paced+n,sizeof(paced)-n,"%s%s",n?"|":"",probe_text_of("out"));
    }
    check(!strcmp(paced,"-|1048576|2097152|3145728"),"stream: the head, then a piece a turn");
    if(strcmp(paced,"-|1048576|2097152|3145728")) fprintf(stderr,"stream: paced %s\n",paced);
    check(loop_settle() && script_rebuild() && probe_text_is("out","done 3146239") && s_streamed==NULL,
          "stream: then the rest and the end");
    request_drop();

    /* XMLHttpRequest: LOADING and progress as the pieces come, at most once
     * in 50 ms; the rest, and the end, at the reap. */
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/x",200,"Content-Type: text/plain\r\n","aaaabbbbcccc")->piece=4;
    loop_page("<p id=out>-</p><script>var log=[];var x=new XMLHttpRequest();x.open('GET','/x');"
        "x.onreadystatechange=()=>{log.push(x.readyState+':'+x.responseText.length);"
        "document.getElementById('out').textContent=log.join(',')};x.send();</script>");
    stream_seen[0]='\0';
    stream_step_ms=60;
    fake_read_hook=stream_hook;
    check(loop_settle() && request_land("/x"),"stream: an XMLHttpRequest whose body streams");
    fake_read_hook=NULL;
    stream_step_ms=0;
    check(!strcmp(stream_seen,"2:0|2:0,3:4|2:0,3:4,3:8"),"stream: LOADING as each piece comes");
    if(strcmp(stream_seen,"2:0|2:0,3:4|2:0,3:4,3:8")) fprintf(stderr,"stream: xhr seen %s\n",stream_seen);
    check(loop_settle() && script_rebuild() && probe_text_is("out","2:0,3:4,3:8,4:12"),
          "stream: the last piece inside the throttle, then DONE");
    request_drop();
}

/* WHAT A STEP LEAVES (work_left; the rule at yonder's loop): a streamed
 * answer reaches its page after the pages' turns of the pass, so what its
 * handler left to do waits for another pass, which the loop must ring
 * itself: with nothing else on the page to wake it, it sleeps. So does what
 * any other step after those turns leaves. Each case runs passes of its
 * own, the steps it needs in the loop's order, while they ring, and stops
 * at the first that does not. */
static bool late_pass(void) {
    bool stream=stream_turn();
    bool coming=coming_turn();
    bool ready=script_turn();
    bodies_turn();
    bool more=script_followup(ready,false);
    return stream || coming || s_bodies_asked || more;
}
static int late_passes(void) {
    int n=1;
    while(n<50 && late_pass()) n++;
    return n;
}
/* The page's one picture, held for the case to answer: the pool's own slot
 * holds the page's trip. */
static yonder_picture_job_t *late_picture;
static bool late_pool_full;     /* the pool will not take a picture */
static os64_work_id_t late_submit(const os64_work_t *work) {
    if(*(const uint32_t *)work->job==YONDER_JOB_PICTURE && late_pool_full) return 0;
    if(*(const uint32_t *)work->job==YONDER_JOB_PICTURE && late_picture==NULL) {
        late_picture=work->job;
        return ++pool_ids;
    }
    pool_submit_hook=NULL;
    os64_work_id_t id=os64_work_submit(g.pool,work);
    pool_submit_hook=late_submit;
    return id;
}
static os64_work_id_t late_refuse(const os64_work_t *work) { (void)work; return 0; }
/* The picture held lands, which wakes the loop. False with none held. */
static bool late_picture_land(void) {
    if(late_picture==NULL) return false;
    void *shown=NULL;
    (void)yonder_picture_run(late_picture,NULL,NULL,&shown);
    picture_arrived(late_picture,shown);
    yonder_picture_release(late_picture,shown);
    late_picture=NULL;
    return true;
}
static void request_late_case(void) {
    /* `full`: the pool refuses the picture as it is asked for. */
    static const struct { const char *left, *what; bool full; } left[]={
        {"var i=new Image();i.onload=()=>say('done');i.src='data:image/png,SIZED%2080x40'","a picture it made is asked for",false},
        {"var i=new Image();i.onerror=()=>say('done');i.src='odd:thing'","an address no picture can be asked of is told",false},
        {"var i=new Image();i.onerror=()=>say('done');i.src='data:image/png,SIZED%2080x40'",
         "a picture the pool will not take is told",true},
        {"onmessage=()=>say('done');postMessage(0,'*')","a message it posted runs",false},
        {"requestIdleCallback(()=>say('done'))","an idle callback it asked for runs",false}};
    char html[1024], name[200];
    /* Each left by an answer's handler, which comes after the page's turn,
     * and by a timer's, which runs in it: that turn's close asks the page. */
    for(size_t k=0;k<2*sizeof(left)/sizeof(left[0]);k++) {
        bool timer=k%2!=0;
        fake_fetch_reset();
        fake_answer("GET","http://fixture.test/l",200,"Content-Type: text/plain\r\n","late");
        snprintf(html,sizeof(html),"<p id=out>-</p><script>function say(t){document.getElementById('out').textContent=t}"
            "function go(){%s}%s</script>",left[k/2].left,timer ? "setTimeout(go,30)"
            : "var x=new XMLHttpRequest();x.open('GET','/l');x.onload=go;x.send()");
        loop_page(html);
        check(loop_settle() && late_passes()<50 && probe_text_is("out","-"),
              timer ? "late: the page waits for its timer, asleep" : "late: the page waits for its answer, asleep");
        pool_submit_hook=late_submit;
        late_pool_full=left[k/2].full;
        bool woken=timer || request_land("/l");
        if(timer) now_ms+=40;
        int passes=late_passes();
        pool_submit_hook=NULL;
        late_pool_full=false;
        if(late_picture_land()) (void)late_passes();
        script_rebuild();
        snprintf(name,sizeof(name),"late: %s handler, and %s in the passes the loop rings itself",
                 timer ? "a timer's" : "an answer's",left[k/2].what);
        check(woken && passes<50 && probe_text_is("out","done"),name);
        request_drop();
    }

    /* A picture the page has already: a new Image of it is settled as it is
     * asked for, so its load is told with no arrival to wake the loop. */
    fake_fetch_reset();
    loop_page("<p id=out>-</p><script>function ask(w){var i=new Image();"
        "i.onload=()=>{document.getElementById('out').textContent=w};i.src='data:image/png,SIZED%2080x40'}"
        "setTimeout(ask,30,'first');setTimeout(ask,60,'second')</script>");
    pool_submit_hook=late_submit;
    check(loop_settle() && late_passes()<50,"late: a page with two timers, asleep");
    now_ms+=40;
    bool first=late_passes()<50 && late_picture_land() && late_passes()<50;
    script_rebuild();
    check(first && probe_text_is("out","first"),"late: a timer's picture arrives and is told");
    now_ms+=30;
    bool second=late_passes()<50 && late_picture==NULL;
    script_rebuild();
    check(second && probe_text_is("out","second"),
          "late: another timer's new Image of the same picture is told in the passes the loop rings itself");
    pool_submit_hook=NULL;
    request_drop();

    /* The windows linked to this one are told its document and its address
     * by a turn before the pass's others, so what comes after rings: a page
     * shown, with no scripts and nothing else to do, and an address the page
     * gives itself in its own turn, unless it is the one it has. The passes
     * here have no such turn, so each case takes one by hand to show that
     * there was news and that it is told. */
    for(int linked=0;linked<=1;linked++) {
        check(!linked || windows_table()!=NULL,"late: a window with windows linked to it");
        s_cost.passes_left=0;
        loop_page("<p>plain");
        check(late_passes()<50 && g.page.tree!=NULL && (s_cost.passes_left>0)==(linked!=0),
              linked ? "late: a page shown there is rung for" : "late: a page shown with no window linked rings for nothing");
        if(linked) check(s_document_serial!=g.page.serial,"late: and is news the window's own turn has not told");
        windows_turn();
        if(linked) check(s_document_serial==g.page.serial,"late: which its next one tells");
        request_drop();
    }
    for(int moves=0;moves<=1;moves++) {
        snprintf(html,sizeof(html),"<script>setTimeout(()=>history.pushState(1,''%s),30)</script>",moves ? ",'/moved'" : "");
        loop_page(html);
        check(loop_settle() && late_passes()<50,"late: a page in that window, asleep");
        windows_turn();
        uint64_t counted=s_cost.passes_left;
        bool there=has(s_document_sent,"/moved");
        now_ms+=40;
        check(!there && late_passes()<50 && (s_cost.passes_left>counted)==(moves!=0),
              moves ? "late: an address the page gave itself is rung for"
                    : "late: a state pushed at the same address is no news for them");
        check((os64_strcmp(s_document_sent,g.page.way.url)!=0)==(moves!=0),
              moves ? "late: and is news the window's own turn has not told" : "late: they have the page's address already");
        windows_turn();
        check(os64_strcmp(s_document_sent,g.page.way.url)==0,"late: which its next one tells, if there was any");
        request_drop();
    }
    links_free(s_links);    /* it holds no link */
    s_links=NULL;
    s_document_sent[0]='\0'; s_document_serial=0;

    /* One that leaves nothing costs one pass more, and the loop sleeps. */
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/n",200,"Content-Type: text/plain\r\n","");
    loop_page("<p id=out>-</p><script>var x=new XMLHttpRequest();x.open('GET','/n');x.onload=()=>{};x.send()</script>");
    check(loop_settle() && late_passes()<50 && request_land("/n"),"late: an answer whose handler leaves nothing");
    bool rang=false;
    uint64_t counted=s_cost.passes_left;
    for(int i=0;i<50 && s_streamed!=NULL;i++) rang=late_pass();
    uint64_t told=s_cost.passes_left;
    check(rang && !late_pass() && !late_pass(),"late: the loop goes round once more, then sleeps");
    check(told>counted && s_cost.passes_left==told,"late: the record counts the passes rung for, and none once it sleeps");
    request_drop();

    /* A page still arriving, its parse stopped at a script on the wire: its
     * task is no task of the shown page's, and the message it left runs. */
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/a",200,"Content-Type: text/plain\r\n","arriving");
    loop_page("<script>onmessage=()=>fetch('/told');var x=new XMLHttpRequest();x.open('GET','/a');"
        "x.onload=()=>postMessage(0,'*');x.send()</script><script src=blocking.js></script><p>");
    check(loop_settle() && late_passes()<50 && g.stream.stopped && nscript_jobs==1 && nrequest_jobs==1,
          "late: a page stopped at a script, its request out");
    check(request_land("/a") && late_passes()<50 && nrequest_jobs==1 &&
          strcmp(request_jobs[0].job->url,"http://fixture.test/told")==0,
          "late: the message an arriving page's answer left runs before its script comes");
    check(script_land("/blocking.js",""),"late: the script comes");
    check(loop_settle(),"late: the page arrives");
    request_drop();

    /* What an arriving page's inline script left runs too while the parse
     * waits for the next script's source, whether the parse that went on
     * after it stops there or a later slice of the body does. */
    static char far[2*STREAM_SLICE_BYTES];
    for(int apart=0;apart<=1;apart++) {
        fake_fetch_reset();
        char *rest=far;
        rest+=sprintf(rest,"<script>onmessage=()=>fetch('/told');postMessage(0,'*')</script>");
        if(apart) rest+=sprintf(rest,"<!-- %0*d -->",(int)STREAM_SLICE_BYTES,0);
        sprintf(rest,"<script src=blocking.js></script><p>");
        loop_page(far);
        snprintf(name,sizeof(name),"late: a message an inline script posted runs before the next script comes%s",
                 apart ? ", a slice further on" : "");
        check(late_passes()<50 && g.stream.stopped && nscript_jobs==1 && nrequest_jobs==1 &&
              strcmp(request_jobs[0].job->url,"http://fixture.test/told")==0,name);
        check(script_land("/blocking.js","") && loop_settle(),"late: that page arrives");
        request_drop();
    }

    /* What a step that runs no script leaves a page, each done after the
     * page's turn: the window's answers about full screen, a scroll, and
     * what a layout made then finds, a sheet and a picture the pool will not
     * take. The events of the first four are the view step's, which has a
     * cadence, so the ticker is told of it; the rest ring. */
    loop_page("<p id=out>-</p><div id=d>d</div><img id=i><div style='height:5000px'></div>"
        "<script>var said=[],i=document.getElementById('i');"
        "function say(t){said.push(t);document.getElementById('out').textContent=said.join()}"
        "document.onfullscreenerror=()=>say('refused');document.onfullscreenchange=()=>say('changed');"
        "document.addEventListener('scroll',()=>say('scrolled'));"
        "document.addEventListener('load',e=>say(e.target.localName),true);i.onerror=()=>say('no picture')</script>");
    check(loop_settle() && late_passes()<50 && probe_text_is("out","-"),"late: a page with nothing to do, asleep");
    static const char *const steps[]={"a refused full screen","an entered full screen","a full screen left","a scroll",
                                      "a late sheet","a late picture refused"};
    static const char *const says[]={"refused","refused,changed","refused,changed,changed",
                                     "refused,changed,changed,scrolled","refused,changed,changed,scrolled,style",
                                     "refused,changed,changed,scrolled,style,no picture"};
    for(int k=0;k<6;k++) {
        os64_js_outcome_t asked;
        if(k<2) (void)yonder_scripts_fullscreen_request(g.page.scripts,probe_id("d"),&asked);
        (void)script_turn();
        g.bar.up=k==0;
        host_window_placed=k==1;    /* the person's chord put the window there: no ask of it */
        host_window_state_now=(os64_gui_window_state_t){.flags=OS64_GUI_WINDOW_FULL_SCREEN};
        pool_submit_hook=k==5 ? late_refuse : NULL;
        yonder_host_rung=0;
        if(k<2) fs_turn();
        else if(k==2) fs_leave(true);
        else if(k==3) scroll_to(0,40);
        else if(k==4) damage_insert("d","style","p{color:red}",NULL);
        else os64_html_set_attr(g.page.way.doc,probe_id("i"),"src","http://fixture.test/i.png",25);
        if(k>3) (void)relayout(true);
        pool_submit_hook=NULL;
        g.bar.up=host_window_placed=false;
        if(k==1 || k==2) {
            snprintf(name,sizeof(name),"late: %s: the layout it owes is rung for",steps[k]);
            check((yonder_host_rung&BELL_SCRIPTS)!=0 && g.relayout_due,name);
        }
        bool rang=script_followup(false,false);
        pictures_schedule();
        bool timed=ticker_due<=now_ms+YONDER_SCRIPTS_VIEW_CADENCE_MS;
        if(timed && ticker_due>now_ms) now_ms=ticker_due;
        snprintf(name,sizeof(name),"late: %s: its event runs in the pass the loop has itself woken for",steps[k]);
        check((k<4 ? timed : rang) && late_passes()<50 && script_rebuild() && probe_text_is("out",says[k]),name);
        if(!probe_text_is("out",says[k])) fprintf(stderr,"late: said %s\n",probe_text_of("out"));
        snprintf(name,sizeof(name),"late: %s: and then the loop sleeps",steps[k]);
        rang=late_pass();
        pictures_schedule();
        check(!rang && ticker_due>now_ms+YONDER_SCRIPTS_VIEW_CADENCE_MS,name);
    }
    request_drop();
}

/* THE NETWORK RECORD (diagnostics_network): with it on, a page's fetch()
 * and XMLHttpRequest are each a message in the record's <name>.net folder,
 * the request as sent and the answer as it came, the record's request lines
 * name them, and its head says what the folder holds; with it off, or with
 * no directory, there is no folder and no head fact. */
static void request_network_case(void) {
    for(int on=0;on<2;on++) {
        snprintf(saved_diagnostics_network,sizeof(saved_diagnostics_network),"%s",on ? "on" : "off");
        keep_begin(false);
        check(s_diag.net==(on==1),"network: diagnostics_network is read with the diagnostics directory");
        fake_fetch_reset();
        fake_answer("POST","http://fixture.test/api",200,"Content-Type: text/plain\r\nSet-Cookie: sid=...\r\n","posted");
        fake_answer("GET","http://fixture.test/x",200,"Content-Type: text/plain\r\n","xhr");
        loop_page("<p id=out>-</p><script>"
            "fetch('/api',{method:'POST',headers:{'Content-Type':'application/json'},body:'{\"a\":1}'})"
            ".then(r=>r.text()).then(t=>{document.getElementById('out').textContent=t});"
            "var q=new XMLHttpRequest();q.open('GET','/x');q.send();</script>");
        check(loop_settle() && nrequest_jobs==2,"network: the page's fetch and XHR are out");
        check(request_land("/api") && request_land("/x") && loop_settle() && script_rebuild() &&
              probe_text_is("out","posted"),"network: both answered");
        char name[64], txt[96], net[96], file[128];
        yonder_diag_file_name(g.page.diag,name,sizeof(name));
        snprintf(txt,sizeof(txt),"/tmp/kept/%s",name);
        snprintf(net,sizeof(net),"/tmp/kept/%.*s.net",(int)strlen(name)-4,name);
        /* A request after the page settled, as a page that polls makes: its
         * message is written by the messages' turn, with no record written,
         * and its storage freed there. */
        fake_answer("GET","http://fixture.test/poll",200,"Content-Type: text/plain\r\n","polled");
        check(yonder_scripts_address(g.page.scripts,"javascript:void(fetch('/poll'))",NULL) && script_turn() &&
              request_land("/poll") && loop_settle(),"network: the page polls after it settled");
        snprintf(file,sizeof(file),"%s/0003.txt",net);
        bool before=fake_text(file)!=NULL;
        now_ms+=NET_TURN_MS;
        net_turn();
        const char *poll=fake_text(file);
        if(on) {
            check(!before && yonder_net_owed(yonder_diag_net(g.page.diag))==false && poll!=NULL &&
                  has(poll,"<| polled\n") && has(poll,"answered whole\n"),
                  "network: the messages' turn writes what ended after the record was written");
        } else {
            check(!before && poll==NULL,"network off: the messages' turn writes nothing");
        }
        request_drop();
        const char *record=fake_text(txt);
        if(!on) {
            check(record!=NULL && !fake_is_dir(net) && !has(record,"\nnetwork: ") && !has(record,", message "),
                  "network off: no folder, no head fact, no message numbers");
        } else {
            check(fake_is_dir(net),"network: the folder is beside the record");
            snprintf(file,sizeof(file),"%s/0001.txt",net);
            const char *post=fake_text(file);
            check(post!=NULL && has(post,"asked by: fetch\n") && has(post,"method: POST\n") &&
                  has(post,"> POST http://fixture.test/api HTTP/1.1\n") && has(post,"> Content-Type: application/json\n") &&
                  has(post,">| {\"a\":1}\n") && has(post,"< Set-Cookie: sid=...\n") && has(post,"<| posted\n") &&
                  has(post,"answered whole\n"),
                  "network: the fetch's message holds what was sent and what came");
            snprintf(file,sizeof(file),"%s/0002.txt",net);
            const char *xhr=fake_text(file);
            check(xhr!=NULL && has(xhr,"asked by: xhr\n") && has(xhr,"<| xhr\n"),"network: the XHR's message is its own");
            snprintf(file,sizeof(file),"%s/index.txt",net);
            const char *index=fake_text(file);
            check(index!=NULL && has(index,"\n1\tfetch\tPOST\thttp://fixture.test/api\t200\t") &&
                  has(index,"\n2\txhr\tGET\thttp://fixture.test/x\t200\t") && has(index,"\n3\tfetch\tGET\thttp://fixture.test/poll\t200\t") &&
                  has(index,"# kept 3 of 3;"),
                  "network: the index has a row for each");
            check(record!=NULL && has(record,"request POST http://fixture.test/api: 200 basic, 0 hops, 6 bytes") &&
                  has(record,", message 1\n") && has(record,", message 2\n"),
                  "network: the record's request lines name their messages");
            char fact[200];
            snprintf(fact,sizeof(fact),"\nnetwork: 3 messages kept in %.*s.net, 0 not kept; it holds what was sent "
                     "and answered: cookies, session keys and whatever was typed into a form\n",(int)strlen(name)-4,name);
            check(record!=NULL && has(record,fact),"network: the head says what the folder holds");
            if(record!=NULL && !has(record,fact)) fprintf(stderr,"%s\n",record);
        }
        keep_end();
    }
    saved_diagnostics_network[0]='\0';
}

static void request_cases(void) {
    request_network_case();
    request_long_address_case();
    navigation_cases();
    request_redirected_page_case();
    request_same_origin_case();
    request_cache_mode_case();
    request_waits_case();
    request_cors_case();
    request_xhr_case();
    request_cancel_case();
    request_stream_case();
    request_late_case();
}
