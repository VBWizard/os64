/* A CLASSIC SCRIPT AT A data: ADDRESS (scripts.c data_source): what each row
 * hears, as Chrome 159 has it (the words of an error the parser throws are
 * the engine's own). Firefox 161 gives the same but for an error's words and
 * for the rejection, which it did not report. The page's `error` listener
 * says an error's words, address and line, and whether it was given the
 * error itself. When DOMContentLoaded and load come among these is every script's
 * business and not asked here. */
#define DATA_JS "data:text/javascript,"
#define DATA_HEAR "<script>var got=[];function say(w){got.push(w);tell(got.join(' '))}" \
    "addEventListener('error',function(e){if(e.message!==undefined)say('ERR['+[e.message,String(e.filename).slice(0,24),e.lineno," \
    "e.error?'error':'none'].join('|')+']')},true);" \
    "addEventListener('unhandledrejection',function(){say('REJ')})</script>"
#define DATA_SRC(src,a) "<script " a " src=\"" src "\" onload=\"say('onload')\" onerror=\"say('onerror')\"></script><script>say('next')</script>"
#define DATA_RUN DATA_JS "say('ran')"
#define DATA_THROW DATA_JS "say('ran');%0Athrow%20new%20Error('boom')"
#define DATA_BOOM "ran ERR[Uncaught Error: boom|data:text/javascript,say|2|error] onload next"
#define DATA_MADE "<script>var s=document.createElement('script');s.onload=function(){say('onload')};s.onerror=function(){say('onerror')};"
#define DATA_TT "<meta http-equiv=Content-Security-Policy content=\"require-trusted-types-for 'script'\">"

typedef struct { const char *name, *body, *want; } DataRow;
static const DataRow kDataRows[]={
    {"runs",DATA_SRC(DATA_RUN,""),"ran onload next"},
    {"its scheme in capitals",DATA_SRC("DATA:text/javascript,say('ran')",""),"ran onload next"},
    {"spaces around it",DATA_SRC("  " DATA_RUN "  ",""),"ran onload next"},
    {"a fragment on it",DATA_SRC(DATA_RUN "#';say('frag')",""),"ran onload next"},
    {"in base64",DATA_SRC("data:text/javascript;base64,c2F5KCdyYW4nKQ==",""),"ran onload next"},
    {"base64 that is not",DATA_SRC("data:text/javascript;base64,c2F5K",""),"onerror next"},
    {"no comma",DATA_SRC("data:text/javascript",""),"onerror next"},
    {"nothing in it",DATA_SRC(DATA_JS,""),"onload next"},
    {"no type",DATA_SRC("data:,say('ran')",""),"ran onload next"},
    {"a type that is none",DATA_SRC("data:nonsense,say('ran')",""),"ran onload next"},
    {"HTML's type",DATA_SRC("data:text/html,say('ran')",""),"ran onload next"},
    {"a picture's type",DATA_SRC("data:image/png,say('ran')",""),"ran onload next"},
    {"its type's charset",DATA_SRC("data:text/javascript;charset=iso-8859-1,say('%C3%A9'.length)",""),"2 onload next"},
    {"no charset in its type, the element's of two",DATA_SRC(DATA_JS "say('%C3%A9'.length)","charset=iso-8859-1"),"2 onload next"},
    {"the same, of one",DATA_SRC(DATA_JS "say('%C3%A9'.length)","charset=utf-8"),"1 onload next"},
    {"no charset but its document's",DATA_SRC(DATA_JS "say(('%C3%A9'.length===1)===(document.characterSet==='UTF-8'))",""),"true onload next"},
    {"a letter after a question mark",DATA_SRC("data:text/javascript;charset=utf-8,say((1?'&eacute;':'').length)",""),"1 onload next"},
    {"no type, so US-ASCII whatever the element says",DATA_SRC("data:,say('%C3%A9'.length)","charset=utf-8"),"2 onload next"},
    {"throwing",DATA_SRC(DATA_THROW,""),DATA_BOOM},
    {"throwing, crossorigin",DATA_SRC(DATA_THROW,"crossorigin"),DATA_BOOM},
    {"throwing, crossorigin with credentials",DATA_SRC(DATA_THROW,"crossorigin=use-credentials"),DATA_BOOM},
    {"that does not parse",DATA_SRC(DATA_JS "say('ran'",""),"ERR[Uncaught SyntaxError: expecting ','|data:text/javascript,say|1|error] onload next"},
    {"a timer of its throwing",DATA_SRC(DATA_JS "setTimeout(function(){throw%20new%20Error('late')},0)",""),
     "onload next ERR[Uncaught Error: late|data:text/javascript,set|1|error]"},
    {"rejecting","<script src=\"" DATA_JS "Promise.reject(1)\"></script>","REJ"},
    {"currentScript in it",DATA_SRC(DATA_JS "say(document.currentScript.src.slice(0,20))",""),"data:text/javascript onload next"},
    {"writing",DATA_SRC(DATA_JS "document.write('<i%20id=w>w</i>');say(document.getElementById('w')?'wrote':'none')",""),
     "wrote onload next"},
    {"importing a relative address",DATA_SRC(DATA_JS "import('./m.js').then(function(){say('imported')},function(e){say('no:'+e.name)})",""),
     "no:TypeError onload next"},
    {"importing a whole address",
     "<script src=\"" DATA_JS "import('http://fixture.test/m.js').then(function(){say('imported')},function(e){say('no:'+e.name)})\"></script>",
     "imported"},
    {"deferred",DATA_SRC(DATA_RUN,"defer"),"next ran onload"},
    {"async",DATA_SRC(DATA_RUN,"async"),"next ran onload"},
    {"nomodule",DATA_SRC(DATA_RUN,"nomodule"),"next"},
    {"of no script type",DATA_SRC(DATA_RUN,"type=text/plain"),"next"},
    {"no entry of its own in the page's timing",
     DATA_SRC(DATA_RUN,"") "<script>say(performance.getEntriesByType('resource').filter(function(e){return e.name.indexOf('data:')==0}).length)</script>",
     "ran onload next 0"},
    {"connected by a script",DATA_MADE "s.src=\"" DATA_RUN "\";document.body.append(s);say('after')</script>",
     "after ran onload"},
    {"two connected in order",
     "<script>['one','two'].forEach(function(w){var s=document.createElement('script');s.async=false;"
     "s.src=\"" DATA_JS "say('\"+w+\"')\";document.body.append(s)});say('after')</script>","after one two"},
    {"written","<script>document.write('<script src=\"" DATA_JS "say(%27ran%27)\"></'+'script>');say('after')</script>",
     "after ran"},
    {"a hundred thousand characters",DATA_MADE "s.src='" DATA_JS "/*'+'x'.repeat(100000)+\"*/say('ran')\";document.body.append(s)</script>",
     "ran onload"},
};
/* The same in a page that asks for Trusted Types. */
static const DataRow kDataTypedRows[]={
    {"Trusted Types asked for, a string",DATA_MADE "try{s.src=\"" DATA_RUN "\";say('set')}catch(e){say(e.name)}document.body.append(s)</script>",
     "TypeError"},
    {"Trusted Types asked for, the parser's own",DATA_SRC(DATA_RUN,""),"ran onload next"},
    {"Trusted Types asked for, a policy's",DATA_MADE
     "s.src=trustedTypes.createPolicy('p',{createScriptURL:function(u){return u}}).createScriptURL(\"" DATA_RUN "\");document.body.append(s)</script>",
     "ran onload"},
};

typedef enum { DATA_ROOT, DATA_SRCDOC, DATA_SANDBOX, DATA_DOCUMENT, DATA_PLACES } data_place_t;
static const char *const kDataPlaces[]={"","in a srcdoc frame, ","in a sandboxed frame, ","in a data: document, "};

static void script_data_row(data_place_t place, const DataRow *row, const char *head) {
    static char html[8192], whole[16384]; char name[256];
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m.js",200,MODULE_JS "Access-Control-Allow-Origin: *\r\n","export default 1");
    const char *tell=place==DATA_ROOT ? "document.getElementById('out').textContent=w" : "parent.postMessage(w,'*')";
    snprintf(html,sizeof(html),"<!DOCTYPE html>%s<body><p id=out>-</p><script>function tell(w){%s}</script>" DATA_HEAR "%s",
             head,tell,row->body);
    if(place!=DATA_ROOT) {
        size_t at=(size_t)snprintf(whole,sizeof(whole),"<!DOCTYPE html><body><p id=out>-</p><script>onmessage=function(e){"
            "document.getElementById('out').textContent=e.data}</script><iframe %s",
            place==DATA_SANDBOX ? "sandbox=allow-scripts srcdoc=\"" : place==DATA_SRCDOC ? "srcdoc=\"" : "src=\"data:text/html;charset=utf-8,");
        for(const char *c=html;*c;c++)
            at+=(size_t)(place==DATA_DOCUMENT ? snprintf(whole+at,sizeof(whole)-at,"%%%02X",(unsigned char)*c)
                         : snprintf(whole+at,sizeof(whole)-at,*c=='"' ? "&quot;" : *c=='&' ? "&amp;" : "%c",*c));
        snprintf(whole+at,sizeof(whole)-at,"\"></iframe>");
        load_open(whole);
    } else load_open(html);
    bool settled=true;
    for(int i=0;i<8;i++) {
        settled=script_ask_settle() && settled;
        if(place!=DATA_ROOT) fload_settle();
        (void)request_land("/m.js");
        now_ms+=20; clock_us=(int64_t)now_ms*1000;
    }
    snprintf(name,sizeof(name),"data: script: %s%s: %s",kDataPlaces[place],row->name,row->want);
    /* None is a job of the pool's: its source came with its address. */
    bool right=settled && nscript_jobs==0 && probe_text_is("out",row->want);
    if(!right) fprintf(stderr,"%s: heard '%s'\n",name,probe_text_of("out"));
    check(right,name);
    load_drop();
}

/* What the page's record says of one that failed: its line, with the address
 * shortened (YONDER_DIAGNOSTICS.md § the FAILED lines), not the script. */
static void script_data_record_case(const char *what, const char *made) {
    static char record[262144]; char html[2048], name[128];
    snprintf(html,sizeof(html),"<!DOCTYPE html><body>" DATA_MADE "s.src=%s;document.body.append(s)</script>",made);
    probe_diag=true; load_open(html); probe_diag=false;
    bool settled=true;
    for(int i=0;i<4;i++) { settled=script_ask_settle() && settled; }
    yonder_diag_render(g.page.diag,record,sizeof(record));
    const char *line=strstr(record,"FAILED script data:text/javascript");
    const char *end=line!=NULL ? strchr(line,'\n') : NULL;
    snprintf(name,sizeof(name),"data: script: the record of one %s",what);
    bool right=settled && end!=NULL && end-line<900 && strstr(line,"more bytes)...")!=NULL && strstr(line,"more bytes)...")<end;
    if(!right) fprintf(stderr,"%s: '%.*s'\n",name,line!=NULL ? 1000 : 0,line!=NULL ? line : "");
    check(right,name);
    load_drop();
}

static void script_data_cases(void) {
    script_data_record_case("that throws","'" DATA_JS "/*'+'x'.repeat(5000)+\"*/throw%20new%20Error('boom')\"");
    script_data_record_case("that does not decode","'data:text/javascript;base64,'+'!'.repeat(5000)");
    for(int place=DATA_ROOT;place<(s_frames_switch ? DATA_PLACES : DATA_SRCDOC);place++) {
        for(size_t i=0;i<sizeof(kDataRows)/sizeof(*kDataRows);i++)
            script_data_row((data_place_t)place,&kDataRows[i],"");
        for(size_t i=0;i<sizeof(kDataTypedRows)/sizeof(*kDataTypedRows);i++)
            script_data_row((data_place_t)place,&kDataTypedRows[i],DATA_TT);
    }
}
