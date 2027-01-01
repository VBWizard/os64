/* THE ORDER OF A PAGE'S LOAD (docs/design/pending/LOAD_ORDER.md): what runs,
 * and in what order, between the end of a document's parse and its `load`,
 * driven by the loop's own passes while a bell is rung and no more, so a
 * stage that did not ask for the next pass stops the row. The orders are
 * Chrome 159's, captured forty loads each (§ 5), a token for what ran and
 * the first letter of the readyState it read. */
#define ORDER_PRELUDE_DEAF "<!DOCTYPE html><body><p id=out>-</p><script>var got=[];" \
    "function say(w){got.push(w+'('+document.readyState[0]+')');parent.document.getElementById('out').textContent=got.join(' ')}" \
    "function port(f){var c=new MessageChannel();c.port1.onmessage=f;c.port2.postMessage(0)}" \
    "document.addEventListener('DOMContentLoaded',function(){say('DCL')});" \
    "document.addEventListener('readystatechange',function(){say('rsc')});" \
    "addEventListener('message',function(e){if(e.data[0]==='m')say(e.data)});"  /* a page that hears no `load` */
#define ORDER_PRELUDE ORDER_PRELUDE_DEAF "addEventListener('load',function(){say('load')});"
#define ORDER_TM "setTimeout(function(){say('t0')},0);setTimeout(function(){say('t5')},5);postMessage('m','*');port(function(){say('port')});"
#define ORDER_Q "setTimeout(function(){say('t0')},0);postMessage('m','*');"
#define ORDER_QUEUES "setTimeout(function(){say('qt')},0);postMessage('mq','*')"
#define ORDER_LATE "<script>say('s2');setTimeout(function(){say('u0')},0);postMessage('m2','*')</script>"
#define ORDER_STOP "<script>;</script>"    /* the parser stops here, so what came before it is in hand by its end */
#define ORDER_INTERACTIVE "document.addEventListener('readystatechange',function(){if(document.readyState==='interactive'){" ORDER_QUEUES "}});"
#define ORDER_ENDS "rsc(i) DCL(i) rsc(c) load(c)"

/* A script's answer: `/h<n>.js` as soon as its request is out, `/w<n>.js`
 * one at a time once nothing moves without it, 10 ms later. */
static const struct { const char *address, *source; } kOrderScripts[]={
    {"/h1.js","say('js1')"},{"/h2.js","say('js2')"},{"/hq.js","say('js');" ORDER_QUEUES},
    {"/w1.js","say('js1')"},{"/w2.js","say('js2')"},{"/wq.js","say('js');" ORDER_QUEUES},{"/w404.js",NULL},
};
typedef struct {
    const char *name, *first, *rest;    /* the prelude's script goes on with `first`; the markup after it */
    const char *page, *frame;           /* the order as the page's document, and as a whole srcdoc frame's; NULL for the same */
    int advance;                        /* milliseconds that pass once the first script has run */
} order_row_t;
static const order_row_t kOrderRows[]={
    /* Tasks alone. */
    {"nothing queued","","",ORDER_ENDS,NULL,0},
    {"timer, message, port",ORDER_TM,"","t0(l) m(l) port(l) " ORDER_ENDS " t5(c)",ORDER_ENDS " t0(c) m(c) port(c) t5(c)",0},
    {"message, port, timer","postMessage('m','*');port(function(){say('port')});setTimeout(function(){say('t0')},0);","",
     "m(l) port(l) t0(l) " ORDER_ENDS,ORDER_ENDS " m(c) port(c) t0(c)",0},
    {"two scripts",ORDER_TM,ORDER_LATE,"s2(l) t0(l) m(l) port(l) u0(l) m2(l) " ORDER_ENDS " t5(c)",
     "s2(l) " ORDER_ENDS " t0(c) m(c) port(c) u0(c) m2(c) t5(c)",0},
    {"a 1 ms timer","setTimeout(function(){say('t1')},1);postMessage('m','*');","","m(l) " ORDER_ENDS " t1(c)",
     ORDER_ENDS " m(c) t1(c)",0},
    {"a 4 ms timer due by the end","setTimeout(function(){say('t4')},4);postMessage('m','*');",ORDER_STOP,
     "m(l) " ORDER_ENDS " t4(c)",ORDER_ENDS " m(c) t4(c)",8},
    {"a chain of timers","var n=0;(function c(){if(n++<12)setTimeout(c,0);else say('chain')})();","",
     ORDER_ENDS " chain(c)",NULL,0},
    {"a chain of messages","var n=0,k=new MessageChannel();k.port1.onmessage=function(){if(n++<30)k.port2.postMessage(0);"
     "else say('chain')};k.port2.postMessage(0);","",ORDER_ENDS " chain(c)",NULL,0},
    /* The events' own listeners. */
    {"an interactive listener that queues",ORDER_INTERACTIVE,"",ORDER_ENDS " qt(c) mq(c)",NULL,0},
    {"the same, a deferred script out",ORDER_INTERACTIVE,"<script defer src=/w1.js></script>",
     "rsc(i) qt(i) mq(i) js1(i) DCL(i) rsc(c) load(c)",NULL,0},
    {"the same, an inline module",ORDER_INTERACTIVE,"<script type=module>say('mod')</script>",
     "rsc(i) mod(i) DCL(i) rsc(c) load(c) qt(c) mq(c)",NULL,0},
    {"a DOMContentLoaded listener that queues","document.addEventListener('DOMContentLoaded',function(){" ORDER_QUEUES "});","",
     ORDER_ENDS " qt(c) mq(c)",NULL,0},
    /* Deferred scripts. */
    {"a deferred script in hand",ORDER_TM,"<script defer src=/h1.js></script>" ORDER_STOP,
     "t0(l) m(l) port(l) rsc(i) js1(i) DCL(i) rsc(c) load(c) t5(c)","rsc(i) js1(i) DCL(i) rsc(c) load(c) t0(c) m(c) port(c) t5(c)",0},
    {"two in hand, the first queues","","<script defer src=/hq.js></script><script defer src=/h2.js></script>" ORDER_STOP,
     "rsc(i) js(i) js2(i) DCL(i) rsc(c) load(c) qt(c) mq(c)",NULL,0},
    {"a deferred script out",ORDER_TM,"<script defer src=/w1.js></script>","t0(l) m(l) port(l) rsc(i) t5(i) js1(i) DCL(i) rsc(c) load(c)",
     "rsc(i) t0(i) m(i) port(i) t5(i) js1(i) DCL(i) rsc(c) load(c)",0},
    {"two, the first out",ORDER_TM,"<script defer src=/w1.js></script><script defer src=/h2.js></script>" ORDER_STOP,
     "t0(l) m(l) port(l) rsc(i) t5(i) js1(i) js2(i) DCL(i) rsc(c) load(c)",
     "rsc(i) t0(i) m(i) port(i) t5(i) js1(i) js2(i) DCL(i) rsc(c) load(c)",0},
    {"an inline module",ORDER_TM,"<script type=module>say('mod')</script>",
     "t0(l) m(l) port(l) rsc(i) mod(i) DCL(i) rsc(c) load(c) t5(c)","rsc(i) t0(i) m(i) port(i) mod(i) DCL(i) rsc(c) load(c) t5(c)",0},
    {"an inline module that queues","","<script type=module>say('mod');" ORDER_QUEUES "</script>",
     "rsc(i) mod(i) DCL(i) rsc(c) load(c) qt(c) mq(c)",NULL,0},
    {"two modules, the first queues",ORDER_TM,"<script type=module>say('mod');" ORDER_QUEUES "</script><script type=module>say('mod2')</script>",
     "t0(l) m(l) port(l) rsc(i) mod(i) mod2(i) DCL(i) rsc(c) load(c) qt(c) mq(c) t5(c)",
     "rsc(i) t0(i) m(i) port(i) mod(i) mod2(i) DCL(i) rsc(c) load(c) qt(c) mq(c) t5(c)",0},
    {"a deferred script, then a module",ORDER_TM,"<script defer src=/h1.js></script><script type=module>say('mod')</script>" ORDER_STOP,
     "t0(l) m(l) port(l) rsc(i) js1(i) mod(i) DCL(i) rsc(c) load(c) t5(c)",
     "rsc(i) js1(i) t0(i) m(i) port(i) mod(i) DCL(i) rsc(c) load(c) t5(c)",0},
    {"a module, then a deferred script",ORDER_TM,"<script type=module>say('mod')</script><script defer src=/h1.js></script>" ORDER_STOP,
     "t0(l) m(l) port(l) rsc(i) mod(i) js1(i) DCL(i) rsc(c) load(c) t5(c)",
     "rsc(i) t0(i) m(i) port(i) mod(i) js1(i) DCL(i) rsc(c) load(c) t5(c)",0},
    /* Async scripts. */
    {"an async script in hand",ORDER_TM,"<script async src=/h1.js></script>" ORDER_STOP,
     "t0(l) m(l) port(l) rsc(i) DCL(i) js1(i) rsc(c) load(c) t5(c)","rsc(i) DCL(i) t0(i) m(i) port(i) js1(i) rsc(c) load(c) t5(c)",0},
    {"the same, a 4 ms timer due by the end","setTimeout(function(){say('t4')},4);postMessage('m','*');",
     "<script async src=/h1.js></script>" ORDER_STOP,"m(l) rsc(i) DCL(i) t4(i) js1(i) rsc(c) load(c)",
     "rsc(i) DCL(i) m(i) t4(i) js1(i) rsc(c) load(c)",8},
    {"an async script in hand and a deferred one",ORDER_Q,"<script async src=/h2.js></script><script defer src=/h1.js></script>" ORDER_STOP,
     "t0(l) m(l) rsc(i) js1(i) DCL(i) js2(i) rsc(c) load(c)","rsc(i) js1(i) DCL(i) t0(i) m(i) js2(i) rsc(c) load(c)",0},
    {"an async script in hand that queues",ORDER_Q,"<script async src=/hq.js></script>" ORDER_STOP,
     "t0(l) m(l) rsc(i) DCL(i) js(i) qt(i) mq(i) rsc(c) load(c)","rsc(i) DCL(i) t0(i) m(i) js(i) qt(i) mq(i) rsc(c) load(c)",0},
    {"the same, and one still out",ORDER_Q,"<script async src=/hq.js></script><script async src=/w2.js></script>" ORDER_STOP,
     "t0(l) m(l) rsc(i) DCL(i) js(i) qt(i) mq(i) js2(i) rsc(c) load(c)",
     "rsc(i) DCL(i) t0(i) m(i) js(i) qt(i) mq(i) js2(i) rsc(c) load(c)",0},
    {"an async script out",ORDER_TM,"<script async src=/w1.js></script>",
     "t0(l) m(l) port(l) rsc(i) DCL(i) t5(i) js1(i) rsc(c) load(c)","rsc(i) DCL(i) t0(i) m(i) port(i) t5(i) js1(i) rsc(c) load(c)",0},
    {"an async script out that queues",ORDER_Q,"<script async src=/wq.js></script>",
     "t0(l) m(l) rsc(i) DCL(i) js(i) qt(i) mq(i) rsc(c) load(c)","rsc(i) DCL(i) t0(i) m(i) js(i) qt(i) mq(i) rsc(c) load(c)",0},
    {"two out, landing apart",ORDER_Q,"<script async src=/w1.js></script><script async src=/w2.js></script>",
     "t0(l) m(l) rsc(i) DCL(i) js1(i) js2(i) rsc(c) load(c)","rsc(i) DCL(i) t0(i) m(i) js1(i) js2(i) rsc(c) load(c)",0},
    {"one out, a DOMContentLoaded listener's timer",ORDER_Q "document.addEventListener('DOMContentLoaded',function(){setTimeout(function(){say('d0')},0)});",
     "<script async src=/w1.js></script>","t0(l) m(l) rsc(i) DCL(i) d0(i) js1(i) rsc(c) load(c)",
     "rsc(i) DCL(i) t0(i) m(i) d0(i) js1(i) rsc(c) load(c)",0},
    {"an async script whose request ends with no answer",ORDER_Q,
     "<script async src=/w404.js onerror=\"say('err');setTimeout(function(){say('et')},0)\"></script>",
     "t0(l) m(l) rsc(i) DCL(i) err(i) et(i) rsc(c) load(c)","rsc(i) DCL(i) t0(i) m(i) err(i) et(i) rsc(c) load(c)",0},
    {"a script connected with a src",ORDER_TM "var s=document.createElement('script');s.src='/w1.js';document.body.appendChild(s);say('after');","",
     "after(l) t0(l) m(l) port(l) rsc(i) DCL(i) t5(i) js1(i) rsc(c) load(c)",
     "after(l) rsc(i) DCL(i) t0(i) m(i) port(i) t5(i) js1(i) rsc(c) load(c)",0},
    {"one connected by a DOMContentLoaded listener","document.addEventListener('DOMContentLoaded',function(){"
     "var s=document.createElement('script');s.src='/w1.js';document.body.appendChild(s)});","",
     "rsc(i) DCL(i) js1(i) rsc(c) load(c)",NULL,0},
    /* What makes a frame's parser wait. A script in hand does not. */
    {"a parser-blocking script in hand",ORDER_TM,"<script src=\"data:text/javascript,say('js1')\"></script>",
     "js1(l) t0(l) m(l) port(l) " ORDER_ENDS " t5(c)","js1(l) " ORDER_ENDS " t0(c) m(c) port(c) t5(c)",0},
    {"a script the parse waits for",ORDER_TM,"<script src=/w1.js></script>" ORDER_LATE,
     "t0(l) m(l) port(l) t5(l) js1(l) s2(l) u0(l) m2(l) " ORDER_ENDS,NULL,0},
    {"an empty write",ORDER_TM,"<script>document.write('');say('after')</script>","after(l) t0(l) m(l) port(l) " ORDER_ENDS " t5(c)",
     "after(l) " ORDER_ENDS " t0(c) m(c) port(c) t5(c)",0},
    {"a write of markup",ORDER_TM,"<script>document.write('<p>w</p>');say('after')</script>",
     "after(l) t0(l) m(l) port(l) " ORDER_ENDS " t5(c)",NULL,0},
    {"a write of text",ORDER_TM,"<script>document.write('w');say('after')</script>",
     "after(l) t0(l) m(l) port(l) " ORDER_ENDS " t5(c)",NULL,0},
    /* Chrome runs the written script inside the write, "ws(l) after(l)";
     * yonder runs it after the script that wrote it (DEBTS.md, the row on
     * document.write's script order). */
    {"a write of a script",ORDER_TM,"<script>document.write('<script>say(\"ws\")<\\/script>');say('after')</script>",
     "after(l) ws(l) t0(l) m(l) port(l) " ORDER_ENDS " t5(c)",NULL,0},
    {"a write of a script with a src",ORDER_TM,"<script>document.write('<script src=/w1.js><\\/script>');say('after')</script>",
     "after(l) t0(l) m(l) port(l) t5(l) js1(l) " ORDER_ENDS,NULL,0},
};

/* The loop's passes until no bell is rung, what is asked for in hand as
 * soon as it is asked for. False for a loop that rings itself for ever. */
static bool order_passes(int *advance) {
    for(int i=0;i<600;i++) {
        for(size_t s=0;s<sizeof(kOrderScripts)/sizeof(*kOrderScripts);s++)
            if(kOrderScripts[s].address[1]=='h') (void)script_land(kOrderScripts[s].address,kOrderScripts[s].source);
        bool more=fw_pass();
        /* The document's first script has run once a task of its waits. */
        const Page *root=load_root();
        const Page *c=s_frames_switch ? frames_next_in(root,root) : NULL;
        yonder_scripts_t *ran=c!=NULL ? yonder_frame_member(c->frame_host) : g.stream.active ? g.stream.scripts : g.page.scripts;
        if(advance!=NULL && *advance!=0 && yonder_scripts_message_next(ran)!=UINT64_MAX) {
            now_ms+=(uint64_t)*advance; clock_us=(int64_t)now_ms*1000; *advance=0;
        }
        if(!more) return true;
    }
    return false;
}
static bool order_settle(int advance) {
    bool settled=order_passes(&advance);
    for(size_t s=0;s<=sizeof(kOrderScripts)/sizeof(*kOrderScripts);s++) {
        now_ms+=10; clock_us=(int64_t)now_ms*1000;
        settled=order_passes(NULL) && settled;
        if(s<sizeof(kOrderScripts)/sizeof(*kOrderScripts) && kOrderScripts[s].address[1]=='w')
            (void)script_land(kOrderScripts[s].address,kOrderScripts[s].source);
        settled=order_passes(NULL) && settled;
    }
    return settled;
}
static void order_is(const char *place, const char *name, bool settled, const char *want) {
    char what[256];
    snprintf(what,sizeof(what),"load order: %s%s",place,name);
    bool right=settled && probe_text_is("out",want);
    if(!right) fprintf(stderr,"%s: heard '%s'%s, wanted '%s'\n",what,probe_text_of("out"),settled?"":" and rings for ever",want);
    check(right,what);
}
static void order_srcdoc_open(const char *html) {
    static char page[256*1024]; size_t n=(size_t)snprintf(page,sizeof(page),"<!DOCTYPE html><body><p id=out>-</p><iframe id=f srcdoc=\"");
    for(const char *at=html;*at!=0;at++)
        n+=(size_t)snprintf(page+n,sizeof(page)-n,*at=='"'?"&quot;":*at=='&'?"&amp;":"%c",*at);
    snprintf(page+n,sizeof(page)-n,"\"></iframe>");
    load_open(page);
}

/* A frame's answer from the network, `html` cut at `cut` (0 for whole): the
 * passes between the two parts find the parser with nothing to read. */
#define ORDER_FRAME "http://fixture.test/f.html"
static void order_fetched_open(void) {
    fake_fetch_reset();
    load_open("<!DOCTYPE html><body><p id=out>-</p><iframe id=f src=" ORDER_FRAME "></iframe>");
    (void)order_passes(NULL);
}
/* The first part, long enough that the parser does not hold it back for its
 * look at the encoding (the comment's 1,100 bytes). */
static bool order_frame_first(const char *html) {
    char part[8192];
    snprintf(part,sizeof(part),"<!--%1100s-->%s","",html);
    return frame_land_part(ORDER_FRAME,part,strlen(part)) && order_passes(NULL);
}
static bool order_frame_rest(const char *rest) {
    for(int i=0;i<nframe_jobs;i++) {
        if(!os64_streq(frame_jobs[i].job->url,ORDER_FRAME)) continue;
        os64_work_id_t id=frame_jobs[i].id; yonder_trip_t *job=frame_jobs[i].job;
        frame_jobs[i]=frame_jobs[--nframe_jobs];
        yonder_verdict_t v; memset(&v,0,sizeof(v));
        v.page=true; v.fetch=OS64_FETCH_OK;
        bool posted=yonder_mail_post(job->mail,rest,strlen(rest),frames_never_cancelled,NULL);
        yonder_mail_post_verdict(job->mail,&v);
        reaped(id,job,NULL);
        return posted;
    }
    return false;
}

/* What sets the bit that a frame's parser waited, and what does not (§ 2),
 * for a frame that comes over the network. */
static void order_waited_cases(void) {
    static const struct { const char *name, *first, *rest, *want; } rows[]={
        {"whole, in one part","",ORDER_PRELUDE ORDER_TM "</script><p>x</p>",ORDER_ENDS " t0(c) m(c) port(c) t5(c)"},
        {"its tasks before a wait for bytes",ORDER_PRELUDE ORDER_TM "</script>","<p>x</p>",
         "t0(l) m(l) port(l) t5(l) " ORDER_ENDS},
        {"its tasks after a wait for bytes","<!DOCTYPE html><body><p>y</p>",
         "<script>" ORDER_TM "</script><p>x</p>","t0(l) m(l) port(l) " ORDER_ENDS " t5(c)"},
        {"a deferred script in hand, after a wait for bytes",ORDER_PRELUDE "</script><script defer src=/h1.js></script>",
         "<script>" ORDER_Q "</script>","t0(l) m(l) rsc(i) js1(i) DCL(i) rsc(c) load(c)"},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        order_fetched_open();
        bool sent=true;
        if(rows[i].first[0]!=0) {
            /* The second part's log is the first part's. */
            char first[4096];
            snprintf(first,sizeof(first),"%s%s",strstr(rows[i].first,"var got")!=NULL ? "" : ORDER_PRELUDE "</script>",rows[i].first);
            sent=order_frame_first(first);
            now_ms+=10; clock_us=(int64_t)now_ms*1000;
            sent=order_passes(NULL) && sent && order_frame_rest(rows[i].rest);
        } else sent=frame_land_part(ORDER_FRAME,"",0) && order_frame_rest(rows[i].rest);
        order_is("a fetched frame, ",rows[i].name,order_settle(0) && sent,rows[i].want);
        load_drop();
    }
}

/* A frame's document opened, written and closed by its page, whose events
 * come inside close() but for what a script or a frame holds. Chrome's
 * orders, but that yonder runs a deferred script in hand after the call and
 * not inside it (DEBTS.md), so it reads "complete". */
static void order_written_cases(void) {
    static const struct { const char *name, *rest, *want; } rows[]={
        {"nothing held","","rsc(i) DCL(i) rsc(c) load(c) closed(c) t0(c) m(c)"},
        {"a deferred script in hand","<script defer src=\"data:text/javascript,say(%22js1%22)\"><\\/script>","rsc(i) rsc(c) closed(c) js1(c) DCL(c) load(c) t0(c) m(c)"},
        {"an inline module","<script type=module>say(\"mod\")<\\/script>","rsc(i) rsc(c) closed(c) t0(c) m(c) mod(c) DCL(c) load(c)"},
        {"an async script in hand","<script async src=\"data:text/javascript,say(%22js1%22)\"><\\/script>","rsc(i) DCL(i) rsc(c) closed(c) t0(c) m(c) js1(c) load(c)"},
    };
    static char page[8192], written[4096];
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        size_t n=0;
        for(const char *at=ORDER_PRELUDE ORDER_Q;*at!=0;at++)
            n+=(size_t)snprintf(written+n,sizeof(written)-n,*at=='\'' ? "\\'" : strncmp(at,"</script",8)==0 ? "<\\" : "%c",*at);
        snprintf(page,sizeof(page),"<!DOCTYPE html><body><p id=out>-</p><iframe id=f></iframe><script>onload=function(){"
                 "var d=document.getElementById('f').contentDocument;d.open();d.write('%s<\\/script>%s<p>x</p>');d.close();"
                 "d.defaultView.say('closed')}</script>",written,rows[i].rest);
        fake_fetch_reset();
        load_open(page);
        order_is("a document its page wrote, ",rows[i].name,order_settle(0),rows[i].want);
        load_drop();
    }
}

/* What a frame's iframe hears its load with can hold the page's `load`: a
 * script or another frame it adds does, a timer or a message it queues does
 * not. */
static void order_listener_cases(void) {
    static const struct { const char *name, *adds, *want; } rows[]={
        {"adds nothing","","rsc(i) DCL(i) f(i) rsc(c) load(c)"},
        {"connects a script","var s=document.createElement('script');s.src='/w1.js';document.body.appendChild(s)",
         "rsc(i) DCL(i) f(i) js1(i) rsc(c) load(c)"},
        {"connects a script and sets a timer","var s=document.createElement('script');s.src='/w1.js';document.body.appendChild(s);"
         "setTimeout(function(){say('t0')},0)","rsc(i) DCL(i) f(i) t0(i) js1(i) rsc(c) load(c)"},
        {"adds a frame","var h=document.createElement('iframe');h.onload=function(){say('g')};h.src='" ORDER_FRAME "';document.body.appendChild(h)",
         "rsc(i) DCL(i) f(i) g(i) rsc(c) load(c)"},
        {"sets a timer and posts a message",ORDER_Q,"rsc(i) DCL(i) f(i) rsc(c) load(c) t0(c) m(c)"},
    };
    static char page[8192];
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        snprintf(page,sizeof(page),ORDER_PRELUDE "function heard(){say('f');%s}</script><iframe src=" ORDER_FRAME " onload=heard()></iframe>",rows[i].adds);
        fake_fetch_reset();
        load_open(page);
        bool settled=order_passes(NULL);
        int landed=0;
        while(frame_land_part(ORDER_FRAME,"",0) && order_frame_rest("<p>x</p>")) { landed++; settled=order_passes(NULL) && settled; }
        settled=settled && landed>0;
        order_is("an iframe's load listener that ",rows[i].name,order_settle(0) && settled,rows[i].want);
        load_drop();
    }
}

/* A frame that hears neither its DOMContentLoaded nor its load, with a timer
 * due by its parse's end: the timer waits behind its load and the page's, and
 * then runs with nothing else to wake the loop. In a page that hears no
 * `load` either, the iframe's runs no script, so none of the frame's steps
 * is a task: the page's load still comes before the timer, and where the
 * page's load is held the timer is all that is left to run. Held by another
 * frame, the page is still counting its frames' loads, so this one's rings
 * nothing for it, and the next pass is the one the frame's own turn asked
 * for. */
static void order_unheard_case(void) {
    static const struct { const char *name, *prelude, *after, *want; } pages[]={
        {"",ORDER_PRELUDE,"","rsc(i) DCL(i) rsc(c) load(c) t(c)"},
        {", in a page that hears no load",ORDER_PRELUDE_DEAF,"","rsc(i) DCL(i) rsc(c) t(c)"},
        {", in one that hears none, held by a script",ORDER_PRELUDE_DEAF,"<script async src=/n.js></script>","rsc(i) DCL(i) t(i)"},
        {", in one that hears none, beside a frame still loading",ORDER_PRELUDE_DEAF,"<iframe src=/n.html></iframe>","rsc(i) DCL(i) t(i)"},
    };
    static char html[4096];
    for(size_t p=0;p<sizeof(pages)/sizeof(*pages);p++) for(int i=0;i<2;i++) {
        char name[96];
        snprintf(name,sizeof(name),"%s%s",i==0 ? "over the network" : "srcdoc",pages[p].name);
        snprintf(html,sizeof(html),"%s</script><iframe %s></iframe>%s",pages[p].prelude,i==0 ? "src=" ORDER_FRAME
                 : "srcdoc=\"<script>setTimeout(function(){parent.say('t')},0)</script>\"",pages[p].after);
        fake_fetch_reset();
        load_open(html);
        bool settled=order_passes(NULL);
        if(i==0) settled=frame_land_part(ORDER_FRAME,"",0) &&
                         order_frame_rest("<script>setTimeout(function(){parent.say('t')},0)</script>") && order_passes(NULL) && settled;
        order_is("a frame that hears nothing, its timer due, ",name,settled,pages[p].want);
        load_drop();
    }
}

/* A delayed timer that falls due between DOMContentLoaded and the next turn
 * is queued before that turn orders the `async` scripts in hand, so it runs
 * ahead of them. The page's DOMContentLoaded is its stream's turn and the
 * scripts are ordered by a later turn of the same pass, so the stream alone
 * has the turns here and the time passes between the two. */
static void order_due_late_case(void) {
    static const char page[]=ORDER_PRELUDE "setTimeout(function(){say('t4')},4)</script><script async src=/h1.js></script>" ORDER_STOP "<p>x</p>";
    for(int place=0;place<=(s_frames_switch ? 1 : 0);place++) {
        fake_fetch_reset();
        if(place==0) load_open(page); else order_srcdoc_open(page);
        for(int i=0;i<200 && !probe_text_is("out","rsc(i) DCL(i)");i++) {
            (void)script_land("/h1.js","say('js1')");
            if(place==0) (void)stream_turn(); else (void)fw_pass();
        }
        now_ms+=8; clock_us=(int64_t)now_ms*1000;
        order_is(place==0 ? "" : "in a frame, ","a timer due once DOMContentLoaded has run, an async script in hand",order_settle(0),
                 "rsc(i) DCL(i) t4(i) js1(i) rsc(c) load(c)");
        load_drop();
    }
}

/* An `async` script that lands after DOMContentLoaded runs as it lands, in a
 * frame as in a page: ahead of what was queued while it was out. */
static void order_lands_case(void) {
    static const char page[]=ORDER_PRELUDE "</script><script async src=/n.js></script><p>x</p>";
    for(int place=0;place<=(s_frames_switch ? 1 : 0);place++) {
        fake_fetch_reset();
        if(place==0) load_open(page); else order_srcdoc_open(page);
        bool settled=order_settle(0);
        (void)frames_js(place==0 ? "postMessage('m1','*');postMessage('m2','*')"
                                 : "var w=document.getElementById('f').contentWindow;w.postMessage('m1','*');w.postMessage('m2','*')");
        bool landed=script_land("/n.js","say('js1')");
        order_is(place==0 ? "" : "in a frame, ","an async script that lands with messages queued",order_settle(0) && settled && landed,
                 "rsc(i) DCL(i) js1(i) m1(i) m2(i) rsc(c) load(c)");
        load_drop();
    }
}

/* `load` waits for a sheet and an `async` script, whichever comes last, and
 * `pageshow` follows it with no task between them. */
static void order_sheet_cases(void) {
    static const char page[]=ORDER_PRELUDE "addEventListener('load',function(){setTimeout(function(){say('after')},0);postMessage('m9','*')});"
        "addEventListener('pageshow',function(){say('show')})</script>"
        "<script async src=/n.js></script><link rel=stylesheet href=/n.css><p>x</p>";
    for(int first=0;first<2;first++) {
        fake_fetch_reset();
        load_open(page);
        bool settled=order_settle(0), waits=g.coming.active, landed=true;
        for(int k=0;k<2;k++) {
            landed=(k==first ? sheet_land("/n.css","p{color:red}") : script_land("/n.js","say('js');" ORDER_QUEUES)) && landed;
            settled=order_settle(0) && settled;
            check(k==1 || strstr(probe_text_of("out"),"load")==NULL,"load order: one of the two in, load waits for the other");
        }
        order_is("a page that waits for its sheet, ",first==0 ? "the script comes last" : "the sheet comes last",settled && waits && landed,
                 "rsc(i) DCL(i) js(i) qt(i) mq(i) rsc(c) load(c) show(c) after(c) m9(c)");
        load_drop();
    }
}

/* A written document reads "interactive" as it is closed, and domInteractive
 * is that instant whatever its scripts wait for. */
static void order_written_marks_case(void) {
    static const char *const rests[]={"<script defer src=\"data:text/javascript,1\"><\\/script>","<script type=module>1<\\/script>"};
    char js[1024];
    for(size_t i=0;i<sizeof(rests)/sizeof(*rests);i++) {
        fake_fetch_reset();
        load_open("<!DOCTYPE html><body><p id=out>-</p><iframe id=f></iframe><script>var at</script>");
        bool settled=order_settle(0);
        snprintf(js,sizeof(js),"var d=document.getElementById('f').contentDocument;d.open();d.write('%s<p>x</p>');d.close();"
                 "at=d.defaultView.performance.timing.domInteractive",rests[i]);
        (void)frames_js(js);
        now_ms+=7; clock_us=(int64_t)now_ms*1000;
        settled=order_settle(0) && settled;
        (void)frames_js("var t=document.getElementById('f').contentWindow.performance.timing;document.getElementById('out').textContent="
                        "at>0 && t.domInteractive===at && t.domContentLoadedEventStart>at ? 'once' : at+' '+t.domInteractive+' '+t.domContentLoadedEventStart");
        order_is("a document its page wrote, ",i==0 ? "domInteractive, a deferred script" : "domInteractive, a module",settled,"once");
        load_drop();
    }
}

/* document.open() in a frame whose parse waited starts the bit again: the
 * new document's queued tasks do not come before its load. */
static void order_reopened_case(void) {
    order_fetched_open();
    bool sent=order_frame_first("<p>y</p>");
    const Page *f=frames_next_in(load_root(),load_root());
    bool waited=f!=NULL && f->load_order.waited;
    (void)frames_js("var d=document.getElementById('f').contentDocument;d.open();window.opened=1");
    f=frames_next_in(load_root(),load_root());
    check(sent && waited && f!=NULL && !f->load_order.waited,"load order: document.open() clears the bit that its parser waited");
    (void)order_settle(0);
    load_drop();
}

/* A script that does not come holds `load`, and no other task, until its
 * request ends; then the element's error, what that queued, and `load`. */
static void order_never_case(void) {
    static const char page[]=ORDER_PRELUDE ORDER_TM
        "</script><script async src=/n.js onerror=\"say('err');setTimeout(function(){say('et')},0)\"></script>";
    for(int place=0;place<=(s_frames_switch ? 1 : 0);place++) {
        const char *where=place==0 ? "" : "in a frame, ";
        fake_fetch_reset();
        if(place==0) load_open(page); else order_srcdoc_open(page);
        bool settled=order_settle(0);
        now_ms+=60000; clock_us=(int64_t)now_ms*1000;
        settled=order_passes(NULL) && settled;
        order_is(where,"an async script that has not come, a minute on",settled,
                 place==0 ? "t0(l) m(l) port(l) rsc(i) DCL(i) t5(i)" : "rsc(i) DCL(i) t0(i) m(i) port(i) t5(i)");
        bool ended=script_land("/n.js",NULL);
        order_is(where,"and its request ended",order_settle(0) && ended,
                 place==0 ? "t0(l) m(l) port(l) rsc(i) DCL(i) t5(i) err(i) et(i) rsc(c) load(c)"
                          : "rsc(i) DCL(i) t0(i) m(i) port(i) t5(i) err(i) et(i) rsc(c) load(c)");
        load_drop();
    }
}

/* Scripts in hand that each connect the next (a fetch answered as soon as
 * it is asked for): none runs in the queued tasks' stage, and `load` waits
 * for the last. */
static void order_chain_case(void) {
    static const char page[]=ORDER_PRELUDE ORDER_Q
        "var n=0;function next(){var s=document.createElement('script');s.src='/hc.js';document.body.appendChild(s)}next();</script>"
        ORDER_STOP "<p>x</p>";
    for(int place=0;place<=(s_frames_switch ? 1 : 0);place++) {
        fake_fetch_reset();
        if(place==0) load_open(page); else order_srcdoc_open(page);
        bool settled=true, ran=true;
        for(int i=0;i<12 && ran;i++) {
            settled=order_passes(NULL) && settled;
            ran=script_land("/hc.js","if(n++<6)next();else say('chain')");
        }
        settled=order_settle(0) && settled;
        order_is(place==0 ? "" : "in a frame, ","scripts that each connect the next",settled && !ran,
                 place==0 ? "t0(l) m(l) rsc(i) DCL(i) chain(i) rsc(c) load(c)" : "rsc(i) DCL(i) t0(i) m(i) chain(i) rsc(c) load(c)");
        load_drop();
    }
}

/* A long document in a frame, parsed over several passes with its bytes in
 * hand. yonder parses a frame by the size of what it reads and runs its due
 * tasks between the passes; Chrome's parser goes by time, so at 5,000
 * elements it is through before a task runs, and at 20,000 it is not
 * (DEBTS.md). */
static void order_long_case(void) {
    static const struct { int elements; const char *want; } rows[]={
        {1000,ORDER_ENDS " t0(c) m(c) port(c) t5(c)"},
        {5000,"t0(l) " ORDER_ENDS " m(c) port(c) t5(c)"},     /* Chrome's is the row above's */
        {20000,"t0(l) m(l) port(l) " ORDER_ENDS " t5(c)"},
    };
    static char html[200*1024];
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[64];
        size_t n=(size_t)snprintf(html,sizeof(html),ORDER_PRELUDE ORDER_TM "</script>");
        for(int k=0;k<rows[i].elements;k++) n+=(size_t)snprintf(html+n,sizeof(html)-n,"<p>a</p>");
        fake_fetch_reset();
        order_srcdoc_open(html);
        snprintf(name,sizeof(name),"timer, message, port and %d elements",rows[i].elements);
        order_is("in a frame, ",name,order_settle(0),rows[i].want);
        load_drop();
    }
}

/* The doors that end a parse otherwise (§ 4): each passes every stage. */
static void order_doors_cases(void) {
    static const char loads[]=ORDER_PRELUDE ORDER_Q "</script><script defer src=/h1.js></script><p>y</p>";
    /* A page the parser refuses to go on with, too deep: a whole page as far
     * as it was read. */
    static char deep[64*1024];
    size_t n=(size_t)snprintf(deep,sizeof(deep),"%s",loads);
    while(n+8<sizeof(deep)) n+=(size_t)snprintf(deep+n,sizeof(deep)-n,"<div>");
    fake_fetch_reset();
    load_open(deep);
    order_is("a page cut short, ","timer, message and a deferred script",order_settle(0),"t0(l) m(l) rsc(i) js1(i) DCL(i) rsc(c) load(c)");
    static char record[64*1024];
    yonder_diag_render(g.page.diag,record,sizeof(record));
    check(strstr(record,"the page could not be read to its end")!=NULL,"load order: that page was cut short");
    load_drop();
    /* A page whose first script is a handler attribute's: its host is made
     * once the page is whole. */
    fake_fetch_reset();
    load_open("<!DOCTYPE html><body onload=\"document.getElementById('out').textContent='load('+document.readyState+')'\"><p id=out>-</p>");
    order_is("a page with no script, ","its onload attribute",order_settle(0),"load(complete)");
    load_drop();
    if(!s_frames_switch) return;
    /* A frame with no script, given a window when its page first asks. */
    fake_fetch_reset();
    load_open("<!DOCTYPE html><body><p id=out>-</p><iframe id=f srcdoc='<p>x</p>'></iframe>"
              "<script>onload=function(){setTimeout(function(){document.getElementById('out').textContent="
              "document.getElementById('f').contentDocument.readyState},20)}</script>");
    order_is("in a frame with no script, ","asked for after its load",order_settle(0),"complete");
    load_drop();
    /* A frame's load stopped mid-body: what was read is the document. */
    order_fetched_open();
    bool sent=order_frame_first(loads);
    frames_pool_breaks();
    frames_orphaned();
    order_is("a fetched frame, ","stopped before its end",order_settle(0) && sent,"t0(l) m(l) rsc(i) js1(i) DCL(i) rsc(c) load(c)");
    load_drop();
    /* A frame navigated again, its window made for its first document. */
    fake_fetch_reset();
    fake_answer(NULL,ORDER_FRAME,200,"Content-Type: text/html\r\n",ORDER_PRELUDE "say('js1');" ORDER_Q "</script><p>x</p>");
    load_open("<!DOCTYPE html><body><p id=out>-</p><iframe id=f srcdoc='<script>var one</script>'></iframe>");
    (void)order_settle(0);
    (void)frames_js("document.getElementById('f').removeAttribute('srcdoc');document.getElementById('f').src='" ORDER_FRAME "'");
    fload_settle();
    order_is("a frame navigated again, ","a script, then timer, message",order_settle(0),"js1(l) " ORDER_ENDS " t0(c) m(c)");
    load_drop();
    /* A javascript: address's document. */
    fake_fetch_reset();
    load_open("<!DOCTYPE html><body><p id=out>-</p><iframe id=f></iframe><template id=t>" ORDER_PRELUDE ORDER_Q
              "</script></template><script>f.src='javascript:parent.t.innerHTML'</script>");
    order_is("a javascript: address, ","timer, message",order_settle(0),ORDER_ENDS " t0(c) m(c)");
    load_drop();
}

/* What the order costs a page: turns of the stream that did something, and
 * clock reads, each a system call, until the page is shown. A page with no
 * script pays for no stage. */
static void order_cost_cases(void) {
    static const struct { const char *name, *rest; int turns; uint64_t reads; } rows[]={
        {"no script","",1,15},
        {"an inline script","<script>var a=1</script>",3,17},
        {"an inline module","<script type=module>var a=1</script>",3,19},
        {"a timer and a message","<script>setTimeout(function(){},0);postMessage(1,'*')</script>",6,24},
    };
    for(int warm=0;warm<2;warm++) for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char html[256], what[128];
        snprintf(html,sizeof(html),"<!DOCTYPE html><body><p>a</p>%s",rows[i].rest);
        fake_fetch_reset();
        load_open(html);
        uint64_t reads=now_reads; int turns=1;
        while(turns<100 && stream_turn()) turns++;
        reads=now_reads-reads;
        snprintf(what,sizeof(what),"load order: the cost of a page with %s: %d turns, %lu clock reads",rows[i].name,turns,(unsigned long)reads);
        if(warm) check(turns<=rows[i].turns && reads<=rows[i].reads,what);
        load_drop();
    }
}

/* What the page's record says of its load (diag_navigation): when it fired,
 * the last `async` script it waited for, and while it has not, what holds
 * it. A script's address has its query cut. */
static bool order_record_says(const char *want) {
    static char record[64*1024];
    yonder_diag_render(g.page.diag,record,sizeof(record));
    const char *line=strstr(record,"\nnavigation: "), *end=line!=NULL ? strchr(line+1,'\n') : NULL;
    if(end==NULL) return false;
    static char said[1024];
    snprintf(said,sizeof(said),"%.*s",(int)(end-line-1),line+1);
    size_t n=strlen(said), w=strlen(want);
    bool right=n>=w && strcmp(said+n-w,want)==0;
    if(!right) fprintf(stderr,"the record says '%s', wanted its end '%s'\n",said,want);
    return right;
}
static void order_record_cases(void) {
    /* Nothing holds it. */
    fake_fetch_reset();
    load_open(ORDER_PRELUDE "</script><p>x</p>");
    check(order_settle(0) && g.page.loaded && order_record_says(", load 0 ms"),"load record: fired as the page arrived");
    load_drop();
    /* An `async` script does, for 2,400 ms, and is named once it has run. */
    fake_fetch_reset();
    load_open(ORDER_PRELUDE "</script><script async src='/n.js?key=secret'></script><p>x</p>");
    bool settled=order_passes(NULL);
    check(settled && !g.page.loaded &&
          order_record_says(", load -, held by an async script still out: http://fixture.test/n.js"),
          "load record: held by a script that is out, its query cut, as the page arrived");
    now_ms+=2400; clock_us=(int64_t)now_ms*1000;
    bool landed=script_land("/n.js?key=secret","say('js')");
    settled=order_passes(NULL) && landed;
    check(settled && g.page.loaded && order_record_says(", load 2400 ms, its last async script 2400 ms after "
                                                        "DOMContentLoaded: http://fixture.test/n.js"),
          "load record: fired after the arrival, and the script it waited for");
    /* One that comes after the load held nothing. */
    now_ms+=100; clock_us=(int64_t)now_ms*1000;
    (void)frames_js("var s=document.createElement('script');s.src='/late.js';document.body.appendChild(s)");
    landed=order_passes(NULL) && script_land("/late.js","1") && order_passes(NULL);
    diag_observe(&g.page,"when asked");
    check(landed && order_record_says("DOMContentLoaded: http://fixture.test/n.js"),"load record: a script after the load is not named");
    load_drop();
    /* Two are out as the page departs: what was so then stays said, whatever
     * is looked at after. */
    fake_fetch_reset();
    load_open(ORDER_PRELUDE "</script><script async src=/n.js></script><script async src=/n2.js></script>");
    settled=order_passes(NULL);
    page_departs();
    diag_observe(&g.page,"when the page was left");
    check(settled && !g.page.loaded &&
          order_record_says(", load -, held by 2 async scripts, one still out: http://fixture.test/n.js"),
          "load record: left with its load held");
    load_drop();
    /* A task a script queued comes before the load. */
    fake_fetch_reset();
    load_open(ORDER_PRELUDE "</script><script async src=/n.js></script><p>x</p>");
    settled=order_passes(NULL) && script_land("/n.js","setTimeout(function(){say('t')},0)");
    bool task=false;
    for(int i=0;i<20 && !g.page.loaded;i++) {
        diag_observe(&g.page,"when asked");
        static char record[64*1024];
        yonder_diag_render(g.page.diag,record,sizeof(record));
        task=task || strstr(record,", load -, held by a queued task: a timer\n")!=NULL;
        (void)fw_pass();
    }
    check(settled && task && g.page.loaded,"load record: held by a timer an async script set");
    load_drop();
    if(!s_frames_switch) return;
    fake_fetch_reset();
    load_open(ORDER_PRELUDE "</script><iframe src=" ORDER_FRAME "></iframe><script async src=/n.js></script>");
    check(order_passes(NULL) && !g.page.loaded &&
          order_record_says(", load -, held by 1 frame loading; an async script still out: http://fixture.test/n.js"),
          "load record: held by a frame and a script");
    load_drop();
}

static void load_order_cases(void) {
    static char html[4096];
    for(size_t i=0;i<sizeof(kOrderRows)/sizeof(*kOrderRows);i++) {
        const order_row_t *row=&kOrderRows[i];
        snprintf(html,sizeof(html),ORDER_PRELUDE "%s</script>%s<p>x</p>",row->first,row->rest);
        fake_fetch_reset();
        load_open(html);
        order_is("",row->name,order_settle(row->advance),row->page);
        load_drop();
        if(!s_frames_switch) continue;
        order_srcdoc_open(html);
        order_is("in a frame, ",row->name,order_settle(row->advance),row->frame!=NULL ? row->frame : row->page);
        load_drop();
    }
    order_never_case();
    order_chain_case();
    order_cost_cases();
    order_record_cases();
    if(s_frames_switch) {
        order_waited_cases();
        order_long_case();
        order_reopened_case();
        order_written_cases();
        order_listener_cases();
        order_unheard_case();
        order_written_marks_case();
    }
    order_due_late_case();
    order_lands_case();
    order_sheet_cases();
    order_doors_cases();
}
