/* THE ORDER OF A PAGE'S LOAD (docs/design/pending/LOAD_ORDER.md): what runs,
 * and in what order, between the end of a document's parse and its `load`,
 * driven by the loop's own passes while a bell is rung and no more, so a
 * stage that did not ask for the next pass stops the row. The orders are
 * Chrome 159's, captured forty loads each (§ 5), a token for what ran and
 * the first letter of the readyState it read. */
#define ORDER_PRELUDE "<!DOCTYPE html><body><p id=out>-</p><script>var got=[];" \
    "function say(w){got.push(w+'('+document.readyState[0]+')');parent.document.getElementById('out').textContent=got.join(' ')}" \
    "function port(f){var c=new MessageChannel();c.port1.onmessage=f;c.port2.postMessage(0)}" \
    "document.addEventListener('DOMContentLoaded',function(){say('DCL')});" \
    "document.addEventListener('readystatechange',function(){say('rsc')});" \
    "addEventListener('message',function(e){if(e.data[0]==='m')say(e.data)});" \
    "addEventListener('load',function(){say('load')});"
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
    /* What makes a frame's parser wait. */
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
    char page[8192]; size_t n=(size_t)snprintf(page,sizeof(page),"<!DOCTYPE html><body><p id=out>-</p><iframe id=f srcdoc=\"");
    for(const char *at=html;*at!=0;at++)
        n+=(size_t)snprintf(page+n,sizeof(page)-n,*at=='"'?"&quot;":*at=='&'?"&amp;":"%c",*at);
    snprintf(page+n,sizeof(page)-n,"\"></iframe>");
    load_open(page);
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
}
