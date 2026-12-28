/* A SCRIPT WHOSE ELEMENT MOVED BEFORE ITS TURN (scripts.c run_item): what
 * counts is the document the element belongs to by then, whether it is
 * connected or not, and the kind it was prepared as, whatever its `type`
 * says since. Each kind against each act; the answers are Chrome 159's. */
#define SCRIPT_ASK_PAGE "<p id=out>-</p><div id=a></div><div id=b></div><script>var log=[],kept;" \
    "function note(n){log.push(n);document.getElementById('out').textContent=log.join()}" \
    "function act(s,how){var b=document.getElementById('b');" \
    "function other(){(kept=kept||document.implementation.createHTMLDocument('')).body.appendChild(s)}" \
    "if(how=='removed')s.remove();if(how=='moved')b.appendChild(s);" \
    "if(how=='removed and put back'){s.remove();b.appendChild(s)}" \
    "if(how=='in another document')other();if(how=='in another and back'){other();b.appendChild(s)}" \
    "if(how=='retyped')s.type='text/x-none';if(how=='its type taken off')s.removeAttribute('type')}" \
    "function watch(s){s.onload=function(){note('load')};s.onerror=function(){note('error')};return s}" \
    "function make(how,o){var s=document.createElement('script');for(var k in o)s[k]=o[k];" \
    "document.getElementById('a').appendChild(watch(s));act(s,how)}</script>"

static const char *const kScriptActs[]={"left alone","removed","moved","removed and put back","in another and back",
    "retyped","its type taken off","in another document"};
#define SCRIPT_ACT_OTHER (sizeof(kScriptActs)/sizeof(*kScriptActs)-1)

typedef struct {
    const char *kind, *made;            /* make()'s second argument */
    const char *classic, *module;       /* the address each lands from, NULL for none */
    bool missing;
    const char *ran, *other;            /* the log, and with the element in another document */
} ScriptAskRow;

static const ScriptAskRow kScriptAskRows[]={
    {"an inline module","{type:'module',text:\"note('ran')\"}",NULL,NULL,false,"ran","-"},
    {"a module","{type:'module',src:'/s.js'}",NULL,"/s.js",false,"ran,load","-"},
    {"a module not found","{type:'module',src:'/s.js'}",NULL,"/s.js",true,"error","-"},
    {"a classic script","{src:'/s.js'}","/s.js",NULL,false,"ran,load","-"},
    {"an ordered classic script","{async:false,src:'/s.js'}","/s.js",NULL,false,"ran,load","-"},
    {"a classic script not found","{src:'/s.js'}","/s.js",NULL,true,"error","-"},
    /* HTML is done with these three when they are prepared. */
    {"a classic script with an empty src","{src:''}",NULL,NULL,false,"error","error"},
    {"a module with an empty src","{type:'module',src:''}",NULL,NULL,false,"error","error"},
    {"an import map with a src","{type:'importmap',src:'/map.json'}",NULL,NULL,false,"error","error"},
};

static bool script_ask_settle(void) {
    bool settled=true;
    for(int i=0;i<4;i++) settled=loop_settle() && view_turns() && settled;
    return settled;
}

static void script_ask_made_cases(void) {
    for(size_t k=0;k<sizeof(kScriptAskRows)/sizeof(*kScriptAskRows);k++)
        for(size_t a=0;a<sizeof(kScriptActs)/sizeof(*kScriptActs);a++) {
            const ScriptAskRow *row=&kScriptAskRows[k];
            char code[256], name[200];
            fake_fetch_reset();
            if(row->missing) fake_answer("GET","http://fixture.test/s.js",404,"Content-Type: text/plain\r\n","no");
            else fake_answer("GET","http://fixture.test/s.js",200,MODULE_JS,"note('ran')");
            load_open(SCRIPT_ASK_PAGE);
            fload_settle();
            snprintf(code,sizeof(code),"make('%s',%s)",kScriptActs[a],row->made);
            check(frames_js(code),"script asks: a script made");
            if(row->classic!=NULL)
                check(script_land(row->classic,row->missing ? NULL : "note('ran')"),"script asks: its source lands");
            if(row->module!=NULL) check(request_land(row->module),"script asks: its module lands");
            bool settled=script_ask_settle();
            const char *want=a==SCRIPT_ACT_OTHER ? row->other : row->ran;
            snprintf(name,sizeof(name),"script asks: %s, %s: %s",row->kind,kScriptActs[a],want);
            bool right=settled && probe_text_is("out",want);
            if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
            check(right,name);
            load_drop();
        }
}

/* The parser's own: an inline script right after acts on it, for one the
 * parse waits for a timer's turn does. */
static void script_ask_parsed_cases(void) {
    static const struct { const char *kind, *markup; bool blocking, missing; const char *ran; } rows[]={
        {"a deferred script","<script id=s defer src=/s.js></script>",false,false,"ran,load"},
        {"an async script","<script id=s async src=/s.js></script>",false,false,"ran,load"},
        {"a deferred script not found","<script id=s defer src=/s.js></script>",false,true,"error"},
        {"a script the parse waits for","<script id=s src=/s.js></script>",true,false,"ran,load"},
        {"one the parse waits for, not found","<script id=s src=/s.js></script>",true,true,"error"},
    };
    for(size_t k=0;k<sizeof(rows)/sizeof(*rows);k++)
        for(size_t a=0;a<sizeof(kScriptActs)/sizeof(*kScriptActs);a++) {
            char html[4096], doing[200], name[200];
            snprintf(doing,sizeof(doing),"act(watch(document.getElementById('s')),'%s')",kScriptActs[a]);
            if(rows[k].blocking)
                snprintf(html,sizeof(html),"%s<script>setTimeout(function(){%s},0)</script>%s",
                         SCRIPT_ASK_PAGE,doing,rows[k].markup);
            else
                snprintf(html,sizeof(html),"%s%s<script>%s</script>",SCRIPT_ASK_PAGE,rows[k].markup,doing);
            load_open(html);
            (void)loop_settle();
            for(int i=0;i<4;i++) { now_ms+=20; clock_us=(int64_t)now_ms*1000; (void)loop_settle(); }
            check(script_land("/s.js",rows[k].missing ? NULL : "note('ran')"),"script asks: a parsed script's source lands");
            bool settled=script_ask_settle();
            const char *want=a==SCRIPT_ACT_OTHER ? "-" : rows[k].ran;
            snprintf(name,sizeof(name),"script asks: %s, %s: %s",rows[k].kind,kScriptActs[a],want);
            bool right=settled && probe_text_is("out",want);
            if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
            check(right,name);
            load_drop();
        }
}

/* An import map a script connects registers whatever became of it by its
 * turn, as HTML has registered it by then. */
static void script_ask_map_cases(void) {
    for(size_t a=0;a<sizeof(kScriptActs)/sizeof(*kScriptActs);a++) {
        char code[256], name[200];
        fake_fetch_reset();
        fake_answer("GET","http://fixture.test/m.js",200,MODULE_JS,"note('ran')");
        load_open(SCRIPT_ASK_PAGE);
        fload_settle();
        snprintf(code,sizeof(code),"make('%s',{type:'importmap',text:'{\"imports\":{\"mapped\":\"/m.js\"}}'})",kScriptActs[a]);
        check(frames_js(code) && script_ask_settle() &&
              frames_js("import('mapped').then(null,function(){note('not mapped')})"),"script asks: an import map made");
        (void)request_land("/m.js");
        snprintf(name,sizeof(name),"script asks: an import map, %s: registered",kScriptActs[a]);
        bool right=script_ask_settle() && probe_text_is("out","ran");
        if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
        check(right,name);
        load_drop();
    }
}

/* The item holds its element: one no script has named, out of the page and
 * with nothing else keeping it, is there for its turn, runs once, and goes
 * from memory after it. One whose page goes first runs nothing, and leaves
 * nothing (the heap's own check). */
static void script_ask_lifetime_cases(void) {
    static const char kPage[]=SCRIPT_ASK_PAGE "<div id=c><i><script async src=/s.js></script></i></div>";
    static const char kTake[]="document.getElementById('c').textContent=''";
    /* An inline module, whose turn fires no event: one fired makes the
     * element an object of the page's, which is kept while the page is. */
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/s.js",200,MODULE_JS,"log.push('ran')");
    load_open(SCRIPT_ASK_PAGE "<div id=c><i><script type=module async>import '/s.js'</script></i></div>");
    fload_settle();
    check(frames_js(kTake) && nrequest_jobs==1,"script asks: a script no script names, removed as its graph is fetched");
    /* The layout that showed its box is replaced, so only the item is left. */
    check(script_rebuild(),"script asks: the page laid out without it");
    browser_jobs_collect();
    size_t waiting=g.page.way.doc->node_count;
    check(request_land("/s.js") && script_ask_settle(),"script asks: its turn");
    check(frames_js("note('.')") && probe_text_is("out","ran,."),"script asks: it ran, once");
    /* And the layout that stood at its turn, which keeps what it may read. */
    check(script_rebuild(),"script asks: the page laid out after it");
    browser_jobs_collect();
    size_t after=g.page.way.doc->node_count;
    if(after+2!=waiting) fprintf(stderr,"script asks: nodes waiting %zu, after %zu\n",waiting,after);
    check(after+2==waiting,     /* the element and its text */"script asks: its element was there for its turn, and goes from memory after it");
    load_drop();

    for(int ready=0;ready<2;ready++) {
        load_open(kPage);
        fload_settle();
        check(frames_js(kTake) && nscript_jobs==1,"script asks: a removed script waiting as its page goes");
        if(ready) check(script_land("/s.js","note('ran')"),"script asks: its source landed, its turn not come");
        load_drop();
    }

    /* A frame's goes with its frame, fetched by then or not: the script
     * whose source landed before it takes the frame away. */
    for(int ready=0;s_frames_switch && ready<2;ready++) {
        load_open(SCRIPT_ASK_PAGE "<iframe id=f srcdoc='<script async src=/take.js></script>"
                  "<script async src=/s.js></script>'></iframe>");
        fload_settle();
        check(nscript_jobs==2 && script_land("/take.js","parent.document.getElementById('f').remove()"),
              "script asks: a frame's script waiting, one before it to take the frame away");
        if(ready) check(script_land("/s.js","parent.note('ran')"),"script asks: its source landed in the frame");
        check(script_ask_settle() && probe_id("f")==NULL,"script asks: its frame removed");
        (void)script_land("/s.js","parent.note('ran')");
        check(script_ask_settle() && probe_text_is("out","-"),
              ready ? "script asks: a removed frame's script does not run, its source there"
                    : "script asks: a removed frame's script does not run, its source on its way");
        load_drop();
    }
}

/* THE CHECKPOINT BEFORE A PARSER'S SCRIPT IS PREPARED (yonder.c
 * stream_checkpoint): a MutationObserver hears of the script at its end
 * tag, before anything has read what the script is, and what its callback
 * did to it is what is prepared. Each kind against each act; the answers
 * are Chrome 159's, "<" on what ran before the parse reached the end. */
#define SCRIPT_HEARD_WATCH "function watch(w){new MutationObserver(function(ms){ms.forEach(function(m){m.addedNodes.forEach(function(n){" \
    "if(n.id=='x'&&!n.seen){n.seen=1;w.say('mo');w.act(n)}})})}).observe(w.document.documentElement,{childList:true,subtree:true})}"
/* The callback's act, whose watch() it is (the page's own or its parent's),
 * and the script. */
#define SCRIPT_HEARD_PAGE "<!DOCTYPE html><body><p id=out>-</p><script>" SCRIPT_HEARD_WATCH "var got=[];" \
    "function say(w){got.push(w+(document.getElementById('z')?'':'<'));parent.document.getElementById('out').textContent=got.join(' ')}" \
    "['load','error'].forEach(function(t){document.addEventListener(t,function(e){if(e.target.id=='x')say(t)},true)});" \
    "function act(n){%s}%s.watch(self)</script>" \
    "<div>%s</div><script>say('next')</script><p id=z>x</p>"

/* The document the script is parsed into, and whose observer hears of it:
 * the page on screen's, a frame's fetched or written in `srcdoc`, a
 * fetched frame's watched by its parent, and a fetched one offered each
 * pass before the page: what is owed is the agent's, so it is the page's
 * turn that runs it in the others, and the frame's own there. */
typedef enum { HEARD_ROOT, HEARD_FRAME, HEARD_SRCDOC, HEARD_WATCHED, HEARD_FIRST, HEARD_PLACES } heard_place_t;
static const char *const kHeardPlaces[HEARD_PLACES]={"","in a frame, ","in a srcdoc frame, ","in a frame its parent watches, ",
                                                    "in a frame offered first, "};
static void script_heard_open(heard_place_t place, const char *act, const char *markup) {
    static char html[4096];     // fake_answer keeps the pointer
    snprintf(html,sizeof(html),SCRIPT_HEARD_PAGE,act,place==HEARD_WATCHED?"parent":"self",markup);
    frames_offered_first=place==HEARD_FIRST;
    if(place==HEARD_ROOT) { load_open(html); return; }
    if(place!=HEARD_SRCDOC) {
        fake_answer("GET","http://fixture.test/f.html",200,"Content-Type: text/html\r\n",html);
        load_open("<!DOCTYPE html><body><p id=out>-</p><script>" SCRIPT_HEARD_WATCH "</script><iframe id=f src=/f.html></iframe>");
        return;
    }
    char page[8192]; size_t n=(size_t)snprintf(page,sizeof(page),"<!DOCTYPE html><body><p id=out>-</p><iframe id=f srcdoc=\"");
    for(const char *at=html;*at!=0;at++)
        n+=(size_t)snprintf(page+n,sizeof(page)-n,*at=='"'?"&quot;":*at=='&'?"&amp;":"%c",*at);
    snprintf(page+n,sizeof(page)-n,"\"></iframe>");
    load_open(page);
}
static bool script_heard_settle(void) {
    bool settled=true;
    for(int i=0;i<4;i++) {
        settled=script_ask_settle() && settled;
        if(s_frames_switch) fload_settle();
        now_ms+=20; clock_us=(int64_t)now_ms*1000;
        (void)script_land("/ran.js","say('ran')");
        (void)script_land("/new.js","say('new')");
        (void)request_land("/ran.js");
        (void)request_land("/new.js");
        (void)request_land("/dep.js");
    }
    return settled;
}

static const struct { const char *name, *markup; } kHeardKinds[]={
    {"an inline script","<script id=x>say('ran')</script>"},
    {"an empty script","<script id=x></script>"},
    {"a script of no script type","<script id=x type=text/plain>say('ran')</script>"},
    {"a script the parse waits for","<script id=x src=\"/ran.js\"></script>"},
    {"an async script","<script id=x async src=\"/ran.js\"></script>"},
    {"a deferred script","<script id=x defer src=\"/ran.js\"></script>"},
    {"an inline module","<script id=x type=module>say('ran')</script>"},
    {"a module","<script id=x type=module src=\"/ran.js\"></script>"},
};
#define HEARD_KINDS (sizeof(kHeardKinds)/sizeof(*kHeardKinds))

static const struct { const char *name, *code, *want[HEARD_KINDS]; } kHeardActs[]={
    {"left alone","",
     {"mo< ran< next<","mo< next<","mo< next<","mo< ran< load< next<","mo< next< ran load","mo< next< ran load",
      "mo< next< ran","mo< next< ran load"}},
    {"given a type that is no script","n.setAttribute('type','text/plain')",
     {"mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<"}},
    {"that type taken off again by a timer","n.setAttribute('type','text/plain');setTimeout(function(){n.removeAttribute('type')},0)",
     {"mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<"}},
    {"taken out","n.remove()",
     {"mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<"}},
    {"taken out and put back by a timer","n.remove();setTimeout(function(){document.body.appendChild(n)},0)",
     {"mo< next< ran","mo< next<","mo< next<","mo< next< ran load","mo< next< ran load","mo< next< ran load",
      "mo< next< ran","mo< next< ran load"}},
    {"moved within the page","document.head.appendChild(n)",
     {"mo< ran< next<","mo< next<","mo< next<","mo< ran< load< next<","mo< next< ran load","mo< next< ran load",
      "mo< next< ran","mo< next< ran load"}},
    {"moved to another document","document.implementation.createHTMLDocument('').body.appendChild(n)",
     {"mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<"}},
    {"given other text","n.textContent=\"say('new text')\"",
     {"mo< new text< next<","mo< new text< next<","mo< next<","mo< ran< load< next<","mo< next< ran load",
      "mo< next< ran load","mo< next< new text","mo< next< ran load"}},
    {"emptied","n.textContent=''",
     {"mo< next<","mo< next<","mo< next<","mo< ran< load< next<","mo< next< ran load","mo< next< ran load",
      "mo< next<","mo< next< ran load"}},
    {"its src taken off","n.removeAttribute('src')",
     {"mo< ran< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next< ran",
      "mo< next<"}},
    {"given another src","n.setAttribute('src','/new.js')",
     {"mo< new< load< next<","mo< new< load< next<","mo< next<","mo< new< load< next<","mo< next< new load",
      "mo< next< new load","mo< next< new load","mo< next< new load"}},
    {"made async","n.async=true",
     {"mo< ran< next<","mo< next<","mo< next<","mo< next< ran load","mo< next< ran load","mo< next< ran load",
      "mo< next< ran","mo< next< ran load"}},
    {"made a module","n.type='module'",
     {"mo< next< ran","mo< next<","mo< next< ran","mo< next< ran load","mo< next< ran load",
      "mo< next< ran load","mo< next< ran","mo< next< ran load"}},
    {"made classic","n.type=''",
     {"mo< ran< next<","mo< next<","mo< ran< next<","mo< ran< load< next<","mo< next< ran load",
      "mo< next< ran load","mo< ran< next<","mo< ran< load< next<"}},
    {"marked nomodule","n.noModule=true",
     {"mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next< ran",
      "mo< next< ran load"}},
    {"the callback throwing","say('throwing');throw 1",
     {"mo< throwing< ran< next<","mo< throwing< next<","mo< throwing< next<","mo< throwing< ran< load< next<",
      "mo< throwing< next< ran load","mo< throwing< next< ran load","mo< throwing< next< ran",
      "mo< throwing< next< ran load"}},
    {"its parent taken out","n.parentNode.remove()",
     {"mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<","mo< next<"}},
};

/* A callback of that checkpoint that writes: no script is running, so there
 * is no insertion point, the write is refused (other browsers open the
 * document anew: DEBTS.md) and the script goes on as it was read. */
static void script_heard_write_cases(void) {
    static const struct { const char *name, *markup, *want; } rows[]={
        {"an inline script","<script id=x>say('ran')</script>","mo< InvalidStateError< ran< next<"},
        {"a script of no script type","<script id=x type=text/plain>say('ran')</script>","mo< InvalidStateError< next<"},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[256];
        script_heard_open(HEARD_ROOT,"try{document.write('<p id=w>w</p>')}catch(e){say(e.name)}",rows[i].markup);
        bool settled=script_ask_settle();
        snprintf(name,sizeof(name),"script heard: %s, the callback writing: %s",rows[i].name,rows[i].want);
        bool right=settled && probe_text_is("out",rows[i].want);
        if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
        check(right,name);
        load_drop();
    }
}

/* A script a timer changes while the parser is still reading it, no
 * observer listening: what is at its end tag is what is prepared, and one
 * out of the tree there runs when it is put back. */
static void script_changed_unread_cases(void) {
    static const struct { const char *name, *act, *want; } rows[]={
        {"left alone","","first,second,end"},
        {"taken out","held.remove()","end"},
        {"taken out and put back after","held.remove();setTimeout(function(){document.body.append(held)},60)","end,first,second"},
        {"moved","document.head.append(held)","first,second,end"},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char rest[1024], name[160];
        snprintf(rest,sizeof(rest),"<body><p id=out>-</p><script>var log=[],held;"
            "function note(w){log.push(w);out.textContent=log.join()}"
            "setTimeout(function(){held=changed;%s},0)</script><script id=changed>note('first');",rows[i].act);
        stream_window();
        g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
        start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
        char *html=pad_page(rest);
        way_head_t h=stream_head("text/html","",false);
        yonder_mail_post_head(g.stream.mail,&h);
        stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
        free(html);
        bool rested=loop_settle();
        now_ms+=20;
        rested=loop_settle() && rested && g.stream.active;
        const char *tail="note('second')</script><script>note('end')</script>";
        stream_post_body((const uint8_t *)tail,strlen(tail),YONDER_STREAM_CHUNK);
        stream_post_verdict(true,OS64_FETCH_OK,"");
        rested=script_ask_settle() && rested;
        now_ms+=100; clock_us=(int64_t)now_ms*1000;
        rested=script_ask_settle() && rested;
        snprintf(name,sizeof(name),"script changed as it is read: %s",rows[i].name);
        bool right=rested && probe_text_is("out",rows[i].want);
        if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
        check(right,name);
        loop_drop();
    }
}

/* An import map connected before the module after it is prepared, by an
 * earlier script or by that callback, is the module's. The answers are
 * Chrome 159's. */
static void script_heard_map_cases(void) {
    static const char kMap[]="var m=document.createElement('script');m.type='importmap';"
        "m.textContent='{\"imports\":{\"bare\":\"/dep.js\"}}';document.head.appendChild(m);say('map')";
    static const struct { const char *name; bool heard; const char *module, *want; } rows[]={
        {"by a script, a static import",false,"import {d} from 'bare';say('mod '+d)","map, mo, next, mod dep"},
        {"by a script, a dynamic import",false,"import('bare').then(function(n){say('mod '+n.d)},function(e){say(e.name)})",
         "map, mo, next, mod dep"},
        {"by the callback, a static import",true,"import {d} from 'bare';say('mod '+d)","mo, map, next, mod dep"},
        {"by the callback, a dynamic import",true,"import('bare').then(function(n){say('mod '+n.d)},function(e){say(e.name)})",
         "mo, map, next, mod dep"},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char html[4096], name[256];
        fake_fetch_reset();
        fake_answer("GET","http://fixture.test/dep.js",200,MODULE_JS,"export var d='dep'");
        snprintf(html,sizeof(html),"<!DOCTYPE html><head></head><body><p id=out>-</p><script>var got=[];"
            "function say(w){got.push(w);document.getElementById('out').textContent=got.join(', ')}"
            "new MutationObserver(function(ms){ms.forEach(function(r){r.addedNodes.forEach(function(n){"
            "if(n.id=='x'&&!n.seen){n.seen=1;say('mo');%s}})})}).observe(document.documentElement,{childList:true,subtree:true})</script>"
            "<script>%s</script><script id=x type=module>%s</script><script>say('next')</script>",
            rows[i].heard?kMap:"",rows[i].heard?"":kMap,rows[i].module);
        load_open(html);
        bool settled=true;
        for(int k=0;k<4;k++) {
            settled=script_ask_settle() && settled;
            now_ms+=20; clock_us=(int64_t)now_ms*1000;
            (void)request_land("/dep.js");
        }
        snprintf(name,sizeof(name),"script heard: an import map connected %s: %s",rows[i].name,rows[i].want);
        bool right=settled && probe_text_is("out",rows[i].want);
        if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
        check(right,name);
        load_drop();
    }
}

/* A script document.write wrote with nothing to run, or into a tree that is
 * not connected, then filled, connected, moved or taken out: by its writer,
 * or by what the write made run. Each row is what ran and when, once each,
 * as Chrome 159 runs it, in the page, in a frame's own document and in one
 * reopened from outside, whose observers hear once the opener is done. Two
 * differences from Chrome are not these rows' business (DEBTS.md): a writer
 * that was itself written runs after its own writer, so "end" comes before
 * its words, and the window's `load`, left out here, waits for no script
 * still on its way. */
static void script_written_empty_cases(void) {
#define WROTE_EMPTY "<script id=x></'+'script>"
#define WROTE_FULL "<script id=x>say(\"ran\")</'+'script>"
#define WROTE_NO_TYPE "<script id=x type=text/plain>say(\"ran\")</'+'script>"
#define WROTE_TWO WROTE_EMPTY "<p id=q>q</p><script id=y></'+'script><p>r</p>"
#define WROTE_WRITER(act) "<script>document.write(\"<script id=x></scr\"+\"ipt>\");" act ";say(\"inner\")</'+'script>"
#define WRITES(wrote,act) "<script>document.write('" wrote "');" act ";say('end')</script>"
#define UNCONNECTED(wrote,act) "<div id=d><script>var d=document.getElementById('d');d.remove();" \
    "document.write('" wrote "');" act ";say('end')</script></div>"
#define REACTS(act) "<script>customElements.define('c-a',class extends HTMLElement{connectedCallback(){say('ce');" act "}});" \
    "document.write('" WROTE_EMPTY "<c-a></c-a>');say('end')</script>"
#define OBSERVED(act) "<script>new MutationObserver(function(){if(window.x&&!x.seen){x.seen=1;say('mo');" act "}})" \
    ".observe(document,{childList:true,subtree:true});document.write('" WROTE_EMPTY "');say('end')</script>"
#define IFRAMED(act) "<script>function hear(){say('if');" act "}document.write('" WROTE_EMPTY "<iframe onload=hear()></iframe>');say('end')</script>"
    static const struct { const char *name, *body, *want, *reopened; } rows[]={
        {"left alone",WRITES(WROTE_EMPTY,""),
         "end next",NULL},
        {"given a src",WRITES(WROTE_EMPTY,"x.src='/js.js'"),
         "end next js",NULL},
        {"given text",WRITES(WROTE_EMPTY,"x.text='say(\"ran\")'"),
         "ran end next",NULL},
        {"given a src, then text",WRITES(WROTE_EMPTY,"x.src='/js.js';x.text='say(\"ran\")'"),
         "end next js",NULL},
        {"given text, then a src",WRITES(WROTE_EMPTY,"x.text='say(\"ran\")';x.src='/js.js'"),
         "ran end next",NULL},
        {"given a src and text, the src taken off by a timer",WRITES(WROTE_EMPTY,"x.src='/js.js';x.text='say(\"ran\")';setTimeout(function(){x.removeAttribute('src')},50)"),
         "end next js",NULL},
        {"made async, then given a src",WRITES(WROTE_EMPTY,"x.async=true;x.src='/js.js'"),
         "end next js",NULL},
        {"made a module, then given text",WRITES(WROTE_EMPTY,"x.type='module';x.text='say(\"ran\")'"),
         "end next ran",NULL},
        {"given a src, then moved",WRITES(WROTE_EMPTY,"x.src='/js.js';document.head.appendChild(x)"),
         "end next js",NULL},
        {"moved, then given a src",WRITES(WROTE_EMPTY,"document.head.appendChild(x);x.src='/js.js'"),
         "end next js",NULL},
        {"removed",WRITES(WROTE_EMPTY,"x.remove()"),
         "end next",NULL},
        {"removed, then given text",WRITES(WROTE_EMPTY,"var n=x;n.remove();n.text='say(\"ran\")'"),
         "end next",NULL},
        {"removed, given text, put back by a timer",WRITES(WROTE_EMPTY,"var n=x;n.remove();n.text='say(\"ran\")';setTimeout(function(){document.body.append(n)},50)"),
         "end next ran",NULL},
        {"removed, given a src, put back by a timer",WRITES(WROTE_EMPTY,"var n=x;n.remove();n.src='/js.js';setTimeout(function(){document.body.append(n)},50)"),
         "end next js",NULL},
        {"given text, then removed",WRITES(WROTE_EMPTY,"x.text='say(\"ran\")';x.remove()"),
         "ran end next",NULL},
        {"given a src, then removed",WRITES(WROTE_EMPTY,"x.src='/js.js';x.remove()"),
         "end next js",NULL},
        {"given a src, then a write",WRITES(WROTE_EMPTY,"x.src='/js.js';document.write('<p>a</p>')"),
         "end next js",NULL},
        {"given text, then a write",WRITES(WROTE_EMPTY,"x.text='say(\"ran\")';document.write('<p>a</p>')"),
         "ran end next",NULL},
        {"a write, then given a src",WRITES(WROTE_EMPTY,"document.write('<p>a</p>');x.src='/js.js'"),
         "end next js",NULL},
        {"a write, then given text",WRITES(WROTE_EMPTY,"document.write('<p>a</p>');x.text='say(\"ran\")'"),
         "ran end next",NULL},
        {"given a src by a timer",WRITES(WROTE_EMPTY,"setTimeout(function(){x.src='/js.js'},50)"),
         "end next js",NULL},
        {"given text by a timer",WRITES(WROTE_EMPTY,"setTimeout(function(){x.text='say(\"ran\")'},50)"),
         "end next ran",NULL},
        {"of no script type, its type taken off",WRITES(WROTE_NO_TYPE,"x.removeAttribute('type')"),
         "end next",NULL},
        {"of no script type, its type taken off, then moved",WRITES(WROTE_NO_TYPE,"x.removeAttribute('type');document.head.appendChild(x)"),
         "ran end next",NULL},
        {"of no script type, its type taken off, then given a src",WRITES(WROTE_NO_TYPE,"x.removeAttribute('type');x.src='/js.js'"),
         "end next js",NULL},
        {"what the write has after it is in the tree",WRITES(WROTE_TWO,"say(document.getElementById('q')?'there':'gone')"),
         "there end next",NULL},
        {"two in one write, given text in order",WRITES(WROTE_TWO,"x.text='say(\"one\")';y.text='say(\"two\")'"),
         "one two end next",NULL},
        {"two in one write, given text last first",WRITES(WROTE_TWO,"y.text='say(\"two\")';x.text='say(\"one\")'"),
         "two one end next",NULL},
        {"by a written writer, left alone",WRITES(WROTE_WRITER(""),""),
         "end inner next",NULL},
        {"by a written writer, given text",WRITES(WROTE_WRITER("x.text=\"say(1)\""),""),
         "end 1 inner next",NULL},
        {"by a written writer, given a src",WRITES(WROTE_WRITER("x.src=\"/js.js\""),""),
         "end inner next js",NULL},
        {"by a written writer, given a src and text",WRITES(WROTE_WRITER("x.src=\"/js.js\";x.text=\"say(1)\""),""),
         "end inner next js",NULL},
        {"by a written writer, removed",WRITES(WROTE_WRITER("x.remove()"),""),
         "end inner next",NULL},
        {"by a written writer, given a src, then removed",WRITES(WROTE_WRITER("x.src=\"/js.js\";x.remove()"),""),
         "end inner next js",NULL},
        {"its async read",WRITES(WROTE_EMPTY,"say(x.async)"),
         "true end next",NULL},
        {"async taken off, then given a src",WRITES(WROTE_EMPTY,"x.async=false;x.src='/js.js'"),
         "end next js",NULL},
        {"whole but not connected, then connected",UNCONNECTED(WROTE_FULL,"document.body.append(d)"),
         "ran end next",NULL},
        {"whole and never connected",UNCONNECTED(WROTE_FULL,""),
         "end next",NULL},
        {"whole but not connected, connected by a timer",UNCONNECTED(WROTE_FULL,"setTimeout(function(){document.body.append(d)},50)"),
         "end next ran",NULL},
        {"with a src but not connected, then connected",UNCONNECTED("<script id=x src=/js.js></'+'script>","document.body.append(d)"),
         "end next js",NULL},
        {"deferred but not connected, then connected",UNCONNECTED("<script id=x src=/js.js defer></'+'script>","document.body.append(d)"),
         "end next js",NULL},
        {"a module not connected, then connected",UNCONNECTED("<script id=x type=module>say(\"ran\")</'+'script>","document.body.append(d)"),
         "end next ran",NULL},
        {"empty and not connected, given text, then connected",UNCONNECTED(WROTE_EMPTY,"d.querySelector('#x').text='say(\"ran\")';document.body.append(d)"),
         "ran end next",NULL},
        {"not connected, with more after it in the write",UNCONNECTED(WROTE_FULL "<p id=q>q</p>","say(d.querySelector('#q')?'there':'gone');document.body.append(d)"),
         "there ran end next",NULL},
        {"given text by a reaction to the same write",REACTS("x.text='say(\"ran\")'"),
         "ce ran end next",NULL},
        {"given a src by a reaction to the same write",REACTS("x.src='/js.js'"),
         "ce end next js",NULL},
        {"given text by an observer of the write",OBSERVED("x.text='say(\"ran\")'"),
         "end mo ran next","end next mo ran"},
        {"given a src by an observer of the write",OBSERVED("x.src='/js.js'"),
         "end mo next js","end next mo js"},
        {"given text by an iframe's load in the same write",IFRAMED("x.text='say(\"ran\")'"),
         "if ran end next",NULL},
        {"given a src by an iframe's load in the same write",IFRAMED("x.src='/js.js'"),
         "if end next js",NULL},
    };
#undef WROTE_EMPTY
#undef WROTE_FULL
#undef WROTE_NO_TYPE
#undef WROTE_TWO
#undef WROTE_WRITER
#undef WRITES
#undef UNCONNECTED
#undef REACTS
#undef OBSERVED
#undef IFRAMED
    static const char *const kPlaces[]={"","in a frame, ","in a reopened document, "};
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) for(int place=0;place<(s_frames_switch?3:1);place++) {
        const char *want=place==2 && rows[i].reopened!=NULL ? rows[i].reopened : rows[i].want;
        if(!s_frames_switch && strstr(rows[i].body,"<iframe")!=NULL) continue;
        static char html[2048];     // fake_answer keeps the pointer
        char page[6144], name[256];
        fake_fetch_reset();
        snprintf(html,sizeof(html),"<!DOCTYPE html><head></head><body><p id=out>-</p><script>var got=[];"
            "function say(w){got.push(w);parent.document.getElementById('out').textContent=got.join(' ')}</script>"
            "%s<script>say('next')</script>",rows[i].body);
        if(place==0) load_open(html);
        else if(place==1) {
            fake_answer("GET","http://fixture.test/f.html",200,"Content-Type: text/html\r\n",html);
            load_open("<!DOCTYPE html><body><p id=out>-</p><iframe id=f src=/f.html></iframe>");
        } else {
            size_t n=(size_t)snprintf(page,sizeof(page),"<!DOCTYPE html><body><p id=out>-</p><iframe id=f></iframe><textarea id=t>");
            for(const char *at=html;*at!=0;at++)
                n+=(size_t)snprintf(page+n,sizeof(page)-n,*at=='<'?"&lt;":*at=='&'?"&amp;":"%c",*at);
            snprintf(page+n,sizeof(page)-n,"</textarea><script>var fd=document.getElementById('f').contentDocument;"
                "fd.open();fd.write(document.getElementById('t').value);fd.close()</script>");
            load_open(page);
        }
        bool settled=true;
        for(int k=0;k<4;k++) {
            settled=script_ask_settle() && settled;
            if(place!=0) fload_settle();
            now_ms+=60; clock_us=(int64_t)now_ms*1000;
            (void)script_land("/js.js","say('js')");
        }
        settled=script_ask_settle() && settled;
        snprintf(name,sizeof(name),"script written: %s%s: %s",kPlaces[place],rows[i].name,want);
        bool right=settled && probe_text_is("out",want);
        if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
        check(right,name);
        load_drop();
    }
}

/* What that callback measures has the sheets above the script in it. */
static void script_heard_measure_case(void) {
    load_open("<!DOCTYPE html><body><p id=out>-</p><script>var got=[];"
        "function say(w){got.push(w);document.getElementById('out').textContent=got.join(' ')}"
        "new MutationObserver(function(ms){var x=document.getElementById('x');if(x&&!x.seen){x.seen=1;"
        "say(document.getElementById('b').offsetWidth+' '+getComputedStyle(document.getElementById('b')).paddingLeft)}})"
        ".observe(document.documentElement,{childList:true,subtree:true})</script>"
        "<style>#b{width:123px;padding-left:7px;box-sizing:border-box}</style><div id=b>b</div>"
        "<script id=x async src=/ran.js></script><p>x</p>");
    bool settled=script_ask_settle(), right=settled && probe_text_is("out","123 7px");
    if(!right) fprintf(stderr,"script heard, measuring: heard '%s'\n",probe_text_of("out"));
    check(right,"script heard: the callback measures with the style above the script");
    load_drop();
}

/* What a script's end tag costs a page of many scripts, by what the page
 * listens with: clock reads, allocations and host time for each script,
 * the page's own load taken off (the same page with a fifth of them). */
typedef struct { uint64_t reads; size_t made; double us; uint64_t said; } checkpoint_cost_t;
static checkpoint_cost_t checkpoint_load(const char *listen, const char *script, int scripts) {
    size_t cap=4096+(size_t)scripts*(strlen(script)+16), n=0;
    char *html=malloc(cap);
    n+=(size_t)snprintf(html+n,cap-n,"<!DOCTYPE html><body><p id=out>-</p><script>var heard=0;%s</script>",listen);
    for(int i=0;i<scripts;i++) n+=(size_t)snprintf(html+n,cap-n,"%s<p>a</p>",script);
    (void)snprintf(html+n,cap-n,"<script>document.getElementById('out').textContent=heard</script>");
    struct timespec t0,t1;
    uint64_t reads=now_reads; size_t made=attempts;
    clock_gettime(CLOCK_MONOTONIC,&t0);
    load_open(html);
    bool settled=false;
    for(int i=0;i<40 && !settled;i++) settled=script_ask_settle();
    check(settled,"a page of many scripts settles");
    clock_gettime(CLOCK_MONOTONIC,&t1);
    checkpoint_cost_t cost={now_reads-reads,attempts-made,
        (double)(t1.tv_sec-t0.tv_sec)*1e6+(double)(t1.tv_nsec-t0.tv_nsec)/1e3,strtoull(probe_text_of("out"),NULL,10)};
    load_drop();
    free(html);
    return cost;
}
static void script_checkpoint_cost_cases(void) {
    static const struct { const char *name, *listen; int heard; } listens[]={
        {"no observer","",0},
        {"an observer of another element","new MutationObserver(function(){heard++}).observe(document.head,{childList:true})",0},
        {"an observer of the whole page","new MutationObserver(function(){heard++}).observe(document,{childList:true,subtree:true})",1}};
    static const struct { const char *name, *markup; } scripts[]={
        {"data scripts","<script type=text/plain>x</script>"},{"inline scripts","<script>;</script>"}};
    for(size_t k=0;k<sizeof(scripts)/sizeof(*scripts);k++) {
        double none_reads=0, none_made=0;
        for(size_t i=0;i<sizeof(listens)/sizeof(*listens);i++) {
            checkpoint_cost_t few=checkpoint_load(listens[i].listen,scripts[k].markup,100);
            checkpoint_cost_t many=checkpoint_load(listens[i].listen,scripts[k].markup,500);
            double reads=(double)(many.reads-few.reads)/400, made=(double)(many.made-few.made)/400;
            char name[200];
            printf("checkpoint: %s, %s: a script costs %.2f clock reads, %.2f allocations, %.1f us (host); heard %lu\n",
                   scripts[k].name,listens[i].name,reads,made,(many.us-few.us)/400,(unsigned long)many.said);
            if(i==0) { none_reads=reads; none_made=made; }
            snprintf(name,sizeof(name),"checkpoint: %s, %s: %s",scripts[k].name,listens[i].name,
                     listens[i].heard ? "heard at each script's end" : "costs what a page that listens to nothing does");
            check(listens[i].heard ? many.said>=500 : many.said==0 && reads<=none_reads+0.05 && made<=none_made+0.05,name);
        }
    }
}

static void script_heard_row(heard_place_t place, const char *act, const char *code, const char *kind,
                             const char *markup, const char *want) {
    char name[256];
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/ran.js",200,MODULE_JS,"say('ran')");
    fake_answer("GET","http://fixture.test/new.js",200,MODULE_JS,"say('new')");
    fake_answer("GET","http://fixture.test/dep.js",200,MODULE_JS,"export var d='dep'");
    fake_answer("GET","http://fixture.test/none",204,"","");
    script_heard_open(place,code,markup);
    bool settled=script_heard_settle();
    snprintf(name,sizeof(name),"script heard: %s%s, %s: %s",kHeardPlaces[place],kind,act,want);
    bool right=settled && probe_text_is("out",want);
    if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
    check(right,name);
    load_drop();
}

/* What a frame's callback can do that a page's cannot, and what it does
 * otherwise than a page's. */
static void script_heard_frame_cases(void) {
    static const char kMap[]="var m=document.createElement('script');m.type='importmap';"
        "m.textContent='{\"imports\":{\"bare\":\"/dep.js\"}}';document.head.appendChild(m);say('map')";
    for(int place=HEARD_FRAME;place<HEARD_PLACES;place++) {
        for(size_t k=0;k<HEARD_KINDS;k++) {
            script_heard_row((heard_place_t)place,"moved into its parent's document","parent.document.body.appendChild(n)",
                             kHeardKinds[k].name,kHeardKinds[k].markup,"mo< next<");
            script_heard_row((heard_place_t)place,"moved into its parent's document and put back by a timer",
                             "parent.document.body.appendChild(n);setTimeout(function(){document.body.appendChild(n)},0)",
                             kHeardKinds[k].name,kHeardKinds[k].markup,"mo< next<");
            /* No script is running, so the document is opened anew. */
            char name[256];
            script_heard_open((heard_place_t)place,"document.write('<p id=w>w</p>')",kHeardKinds[k].markup);
            bool settled=script_heard_settle();
            const char *read="var d=document.getElementById('f').contentDocument;"
                "document.getElementById('out').textContent+=' '+d.readyState+' '+d.documentElement.outerHTML";
            const char *want="mo< loading <html><head></head><body><p id=\"w\">w</p></body></html>";
            snprintf(name,sizeof(name),"script heard: %s%s, the callback writing: the document is what it wrote",
                     kHeardPlaces[place],kHeardKinds[k].name);
            bool right=settled && frames_js(read) && probe_text_is("out",want);
            if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
            check(right,name);
            load_drop();
        }
        /* The callback ends the parse, and a timer connects the script again:
         * reopened, the document let go of a script nothing had prepared; sent
         * to an address that makes no document, it had been prepared (an inline
         * one runs in Chrome before the navigation starts: DEBTS.md). A
         * srcdoc document that reopens itself has lost the base a script's
         * relative `src` needs (Chrome keeps it: DEBTS.md). */
        static const char *const reopened[]={"mo< back ran","mo< back","mo< back","mo< back ran load","mo< back ran load",
                                             "mo< back ran load","mo< back ran","mo< back ran load"};
        static const char *const sent[]={"mo< back<","mo< back<","mo< back<","mo< back<","mo< ran< load< back<",
                                         "mo< back<","mo< back<","mo< back<"};
        for(size_t k=0;k<HEARD_KINDS;k++) {
            script_heard_row((heard_place_t)place,"the document reopened by the callback, the script put back by a timer",
                "document.open();document.write('<p id=z>x</p>');document.close();"
                "document.addEventListener('load',function(e){if(e.target.id=='x')say('load')},true);"
                "setTimeout(function(){say('back');document.body.appendChild(n)},30)",
                kHeardKinds[k].name,kHeardKinds[k].markup,
                place==HEARD_SRCDOC && strstr(kHeardKinds[k].markup,"src=")!=NULL ? "mo< back" : reopened[k]);
            script_heard_row((heard_place_t)place,"the frame sent for no document by the callback, the script put back by a timer",
                "location.href='/none';setTimeout(function(){say('back');document.body.appendChild(n)},30)",
                kHeardKinds[k].name,kHeardKinds[k].markup,sent[k]);
        }
        script_heard_row((heard_place_t)place,"an import map connected",kMap,"a module's static import",
                         "<script id=x type=module>import {d} from 'bare';say('mod '+d)</script>","mo< map< next< mod dep");
        script_heard_row((heard_place_t)place,"an import map connected",kMap,"a module's dynamic import",
                         "<script id=x type=module>import('bare').then(function(n){say('mod '+n.d)},function(e){say(e.name)})</script>",
                         "mo< map< next< mod dep");
    }
}

/* The frame's turn that finds nothing owed (the page's turn ran it) decides
 * the script and moves the parse on with no task run, so nothing but the
 * frame asks for the pass that runs what comes next. The passes here are
 * the loop's while a bell is rung and no more. */
static void script_heard_bell_cases(void) {
    static const struct { const char *name, *rest, *want; } rows[]={
        {"a script ready behind it","<script type='application/json'>{}</script><script>say('go')</script>","up go load"},
        {"the document's end behind it","<script type='application/json'>{}</script>","up load"},
        {"a deferred script and the end behind it","<script type=module>say('mod')</script>","up mod load"},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        static char html[2048]; char name[200];
        fake_fetch_reset();
        snprintf(html,sizeof(html),"<!DOCTYPE html><body><script>var got=[];function say(w){"
            "got.push(w);parent.document.getElementById('out').textContent=got.join(' ')}"
            "onload=function(){say('load')};customElements.define('x-a',class extends HTMLElement{constructor(){super();say('up')}})"
            "</script><x-a></x-a>%s",rows[i].rest);
        fake_answer("GET","http://fixture.test/f.html",200,"Content-Type: text/html\r\n",html);
        load_open("<!DOCTYPE html><body><p id=out>-</p><script>;</script><iframe id=f src=/f.html></iframe>");
        bool settled=script_ask_settle();
        frames_turn();
        (void)frames_load_turn();
        settled=frame_land("http://fixture.test/f.html") && settled;
        int passes=0;
        for(bool rung=true;rung && passes<200;passes++) {
            bool stepped=frames_load_turn(), ran=script_turn();
            frames_turn();
            rung=frames_load_bell(stepped);
            rung=script_followup(ran,false) || rung;
        }
        snprintf(name,sizeof(name),"script heard: the loop comes back for %s: %s",rows[i].name,rows[i].want);
        bool right=settled && passes<200 && probe_text_is("out",rows[i].want);
        if(!right) fprintf(stderr,"%s: heard '%s' in %d passes\n",name,probe_text_of("out"),passes);
        check(right,name);
        load_drop();
    }
}

static void script_heard_cases(void) {
    script_checkpoint_cost_cases();
    script_heard_measure_case();
    script_heard_map_cases();
    script_written_empty_cases();
    script_heard_write_cases();
    script_changed_unread_cases();
    if(s_frames_switch) { script_heard_bell_cases(); script_heard_frame_cases(); }
    for(int place=HEARD_ROOT;place<(s_frames_switch?HEARD_PLACES:HEARD_FRAME);place++)
        for(size_t a=0;a<sizeof(kHeardActs)/sizeof(*kHeardActs);a++)
            for(size_t k=0;k<HEARD_KINDS;k++)
                script_heard_row((heard_place_t)place,kHeardActs[a].name,kHeardActs[a].code,kHeardKinds[k].name,
                                 kHeardKinds[k].markup,kHeardActs[a].want[k]);
    frames_offered_first=false;
}

static void script_ask_cases(void) {
    script_ask_made_cases();
    script_ask_parsed_cases();
    script_ask_map_cases();
    script_ask_lifetime_cases();
    script_heard_cases();
}
