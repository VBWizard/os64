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

static void script_ask_cases(void) {
    script_ask_made_cases();
    script_ask_parsed_cases();
    script_ask_map_cases();
    script_ask_lifetime_cases();
}
