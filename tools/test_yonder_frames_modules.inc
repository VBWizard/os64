/* A FRAME'S MODULES AND IMPORT MAPS (IFRAME.md F.7.20; modules.h): each
 * document's module map is its own realm's loader, made when its binding
 * is bound, so a frame's module scripts, its import() and its import map
 * resolve, fetch, compile and run in the frame's realm, under the frame's
 * origin and address, and never reach the parent's map; the page's caps
 * and its "modules compiled" line are the page's whole. A module script's
 * fetch is a request job, landed by fmod_land; a dynamic import()'s is
 * synchronous, answered by the fake libfetch where it is made. Included by
 * test_yonder_scripts_host.c after the frames' cases whose helpers it
 * uses. */

#define FMOD_JS "Content-Type: text/javascript\r\n"
#define FMOD_HTML "Content-Type: text/html\r\n"

/* The request job out for an address ending with `tail` whose referrer is
 * `from` (NULL: any): its index, or -1. */
static int fmod_job(const char *tail, const char *from) {
    for (int i=0;i<nrequest_jobs;i++) {
        const yonder_fetch_job_t *j=request_jobs[i].job;
        size_t n=strlen(j->url), t=strlen(tail);
        if (n>=t && strcmp(j->url+n-t,tail)==0 && (from==NULL || os64_streq(j->referrer,from))) return i;
    }
    return -1;
}
/* That job run for real and reaped as the pool would; false when none is
 * out. */
static bool fmod_land(const char *tail, const char *from) {
    int i=fmod_job(tail,from);
    if (i<0) return false;
    os64_work_id_t id=request_jobs[i].id; yonder_fetch_job_t *job=request_jobs[i].job;
    request_jobs[i]=request_jobs[--nrequest_jobs];
    void *got=NULL;
    (void)yonder_fetch_run(job,NULL,NULL,&got);
    reaped(id,job,got);
    return true;
}
/* Every request out landed, its answer handed to its document and the
 * tasks that makes run, until nothing is out. */
static void fmod_settle(void) {
    for (int round=0;round<50;round++) {
        frames_answers_settle();
        if (nrequest_jobs==0) break;
        while (nrequest_jobs>0) (void)fmod_land(request_jobs[0].job->url,NULL);
    }
    frames_answers_settle();
}
/* How many requests the wire saw for exactly `url`. */
static int fmod_sent(const char *url) {
    int n=0;
    for (int i=0;i<nfake_requests && i<FAKE_REQUESTS;i++) n+=os64_streq(fake_requests[i].url,url);
    return n;
}
static const char *fmod_record(void) {
    static char record[1<<20];      /* a page of two thousand imports has a line for each */
    yonder_diag_render(g.page.diag,record,sizeof(record));
    return record;
}

/* A frame's src modules: fetched by the frame (its origin, its address as
 * referrer, the frame's credentials), a cross-origin one in cors mode with
 * the FRAME's Origin, imports resolved against the response's address
 * after a redirect, run in the frame's realm; each failure a FAILED line
 * on the record the frame writes to, a fetch's or a type's an error event
 * on its element, a syntax error the frame window's error, and the
 * parent's onerror hearing none of it. */
static void fmod_request_case(void) {
    fake_answer(NULL,"https://b.test/f.html",200,FMOD_HTML,
                "<p id=x>-</p><p id=e>-</p><p id=r>-</p><p id=t>-</p>"
                "<script>var who='frame';onerror=function(m){document.getElementById('e').textContent+='|'+m}</script>"
                "<script type=module src=/m/a.js></script>"
                "<script type=module src=https://c.test/x.js onerror=\"document.getElementById('r').textContent='refused'\">"
                "</script><script type=module src=/m/plain.js onerror=\"document.getElementById('t').textContent='plain'\">"
                "</script><script type=module src=/m/bad.js></script>");
    fake_answer(NULL,"https://b.test/m/a.js",302,"Location: https://b.test/lib/a.js\r\n",NULL);
    fake_answer(NULL,"https://b.test/lib/a.js",200,FMOD_JS,
                "import {d} from './d.js';"
                "document.getElementById('x').textContent=[d,who,window!==parent,import.meta.url].join(',');"
                "window.mod='frame'");
    fake_answer(NULL,"https://b.test/lib/d.js",200,FMOD_JS,"export const d='lib'");
    fake_answer(NULL,"https://c.test/x.js",200,FMOD_JS,"window.mod='third'");
    fake_answer(NULL,"https://b.test/m/plain.js",200,"Content-Type: text/plain\r\n","window.mod='plain'");
    fake_answer(NULL,"https://b.test/m/bad.js",200,FMOD_JS,"note(;");
    frames_load_page("<p id=out>-</p><script>var heard='';onerror=function(m){heard+='|'+m}</script>"
                     "<iframe id=a src=https://b.test/f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    int at=fmod_job("/m/a.js",NULL);
    const yonder_fetch_job_t *j=at>=0 ? request_jobs[at].job : NULL;
    check(j!=NULL && frames_origin_is(&j->request.origin,"https","b.test") && j->request.mode==WAY_MODE_CORS &&
          j->request.credentials==WAY_CREDENTIALS_SAME_ORIGIN && os64_streq(j->referrer,"https://b.test/f.html"),
          "frame modules: a frame's module is the frame's request: its origin, cors, same-origin credentials, "
          "its address as referrer");
    fmod_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"lib,frame,true,https://b.test/lib/a.js"),
          "frame modules: it runs in the frame's realm, its import resolved against the redirect's address");
    check(frames_js("out.textContent=typeof mod+' '+heard") && probe_text_is("out","undefined "),
          "frame modules: none of the frame's modules ran in the parent, and the parent's onerror heard nothing");
    char field[256];
    int sent=request_sent("b.test/m/a.js");
    check(sent>=0 && fake_field(sent,"Origin",field,sizeof(field))[0]=='\0' &&
          os64_streq(fake_field(sent,"Referer",field,sizeof(field)),"https://b.test/f.html"),
          "frame modules: a module of the frame's own origin goes with no Origin and the frame's address as Referer");
    sent=request_sent("c.test/x.js");
    check(sent>=0 && os64_streq(fake_field(sent,"Origin",field,sizeof(field)),"https://b.test") &&
          os64_streq(fake_field(sent,"Referer",field,sizeof(field)),"https://b.test/"),
          "frame modules: a third origin's goes with the FRAME's Origin, and its origin as Referer");
    check(a!=NULL && os64_streq(frames_text_in(a,"r"),"refused") && os64_streq(frames_text_in(a,"t"),"plain"),
          "frame modules: a module without the third origin's allow and one not typed as JavaScript fire error on "
          "their elements");
    check(a!=NULL && strstr(frames_text_in(a,"e"),"SyntaxError")!=NULL,
          "frame modules: a frame module's syntax error is the frame window's error");
    const char *record=fmod_record();
    check(strstr(record,"FAILED script https://c.test/x.js: the module could not be fetched")!=NULL &&
          strstr(record,"FAILED script https://b.test/m/plain.js: the module is not typed as JavaScript")!=NULL &&
          strstr(record,"FAILED script https://b.test/m/bad.js: SyntaxError")!=NULL,
          "frame modules: each failure is a FAILED line by its module's address on the root's record");
    check(strstr(record,"\nmodules compiled: 2 in ")!=NULL && strstr(record,", of them 2 in frames\n")!=NULL,
          "frame modules: the page's one compiles line counts the frame's, and says how many were a frame's");
    check(strstr(record,"module in a frame")==NULL && strstr(record,"MISSING script module")==NULL,
          "frame modules: no MISSING line for a frame's module");
    frames_load_drop();
}

/* An inline module's base and import.meta.url are its frame document's
 * base, its own <base href>. */
static void fmod_inline_case(void) {
    fake_answer(NULL,"https://fixture.test/f/f.html",200,FMOD_HTML,
                "<base href=https://fixture.test/sub/><p id=x>-</p>"
                "<script type=module>import {k} from './k.js';x.textContent=import.meta.url+' '+k</script>");
    fake_answer(NULL,"https://fixture.test/sub/k.js",200,FMOD_JS,"export const k='sub'");
    frames_load_page("<p id=out>-</p><iframe id=a src=f/f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"https://fixture.test/sub/ sub") &&
          !frames_requested("https://fixture.test/f/k.js") && !frames_requested("https://fixture.test/k.js"),
          "frame modules: an inline module's base and import.meta.url are its frame document's base");
    frames_load_drop();
}

/* import.meta.resolve of a frame's module, called by the parent: the frame's
 * base and map, and the frame window's function and TypeError. */
static void fmod_meta_resolve_case(void) {
    fake_answer(NULL,"https://fixture.test/f/f.html",200,FMOD_HTML,
                "<script type=importmap>{\"imports\":{\"engine\":\"/f/engine.js\"}}</script>"
                "<script type=module>parent.meta=import.meta</script>");
    frames_load_page("<p id=out>-</p><script type=importmap>{\"imports\":{\"engine\":\"/decoy.js\",\"mine\":\"/m.js\"}}</script>"
                     "<iframe id=a src=f/f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    check(frames_js("var w=document.getElementById('a').contentWindow,said;try{meta.resolve('mine')}catch(e){said=e}"
                    "out.textContent=[meta.resolve('./x'),meta.resolve('engine'),said instanceof w.TypeError,"
                    "said instanceof TypeError,Object.getPrototypeOf(meta.resolve)===w.Function.prototype].join()") &&
          probe_text_is("out","https://fixture.test/f/x,https://fixture.test/f/engine.js,true,false,true"),
          "frame modules: import.meta.resolve answers by the frame's base and map, in the frame's realm");
    /* The function outlives the frame, and its map does not (DEBTS.md § ES
     * modules): it throws, where other browsers still answer. */
    check(frames_js("meta=meta.resolve;document.getElementById('a').remove()"),"frame modules: the frame is removed");
    frames_scripts_settle();
    check(frames_js("try{out.textContent=meta('./x')}catch(e){out.textContent=e.name+': '+e.message}") &&
          probe_text_is("out","TypeError: cannot resolve module specifier './x'"),
          "frame modules: import.meta.resolve kept from a removed frame is a TypeError");
    frames_load_drop();
}

/* A frame with no src shows an about:blank of its parent's origin, whose
 * fallback base is its creator's document base: a classic script's src, a
 * module script's src, an inline module's import, an import() and an
 * import map's addresses inserted there resolve against the parent's
 * directory, never against about:blank. */
static void fmod_blank_base_case(void) {
    fake_answer(NULL,"https://fixture.test/dir/m.js",200,FMOD_JS,"document.getElementById('m').textContent='src module'");
    fake_answer(NULL,"https://fixture.test/dir/k.js",200,FMOD_JS,"export const k='inline'");
    fake_answer(NULL,"https://fixture.test/dir/dyn.js",200,FMOD_JS,"export const d='dynamic'");
    fake_answer(NULL,"https://fixture.test/dir/mapped.js",200,FMOD_JS,"export const e='mapped'");
    frames_load_page("<p id=out>-</p><iframe id=a></iframe><script>"
                     "var d=document.getElementById('a').contentDocument;"
                     "d.body.innerHTML='<p id=c>-</p><p id=m>-</p><p id=k>-</p><p id=y>-</p><p id=e>-</p>';"
                     "function add(type,src,text){var s=d.createElement('script');if(type)s.type=type;"
                     "if(src)s.src=src;if(text)s.text=text;d.body.appendChild(s)}"
                     "add('importmap',null,'{\"imports\":{\"engine\":\"./mapped.js\"}}');"
                     "add(null,'c.js');add('module','m.js');"
                     "add('module',null,\"import {k} from './k.js';document.getElementById('k').textContent=k\");"
                     "add(null,null,\"import('./dyn.js').then(function(m){document.getElementById('y').textContent=m.d})\");"
                     "add('module',null,\"import {e} from 'engine';document.getElementById('e').textContent=e\");"
                     "</script>","https://fixture.test/dir/page",true);
    frames_scripts_settle();
    check(script_land("https://fixture.test/dir/c.js","document.getElementById('c').textContent='classic'"),
          "frame modules: a blank frame's classic script is fetched from its creator's directory");
    frames_scripts_settle();
    fmod_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"c"),"classic") && os64_streq(frames_text_in(a,"m"),"src module"),
          "frame modules: a blank frame's script and module src resolve against its creator's base");
    check(a!=NULL && os64_streq(frames_text_in(a,"k"),"inline") && os64_streq(frames_text_in(a,"y"),"dynamic"),
          "frame modules: a blank frame's inline module import and its import() resolve against its creator's base");
    check(a!=NULL && os64_streq(frames_text_in(a,"e"),"mapped") && fmod_sent("https://fixture.test/dir/mapped.js")==1,
          "frame modules: a blank frame's import map resolves its addresses against its creator's base");
    frames_load_drop();
}

/* Inline modules a frame's script connects wait, PENDING, until the
 * script is over: then one compiles and runs and one throws its
 * SyntaxError at the frame's window, and the map owes nothing after (the
 * host build checks its PENDING count against a walk at each ask). */
static void fmod_pending_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<p id=x>-</p><p id=e>-</p><script>onerror=function(m){document.getElementById('e').textContent+='|'+m};"
                "var s=document.createElement('script');s.type='module';s.textContent='note(;';document.head.append(s);"
                "var t=document.createElement('script');t.type='module';"
                "t.textContent=\"document.getElementById('x').textContent='ran'\";document.head.append(t)</script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    frames_scripts_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"ran") && strstr(frames_text_in(a,"e"),"SyntaxError")!=NULL,
          "frame modules: inline modules a frame's script connects compile once it is over, one running, one broken");
    check(a!=NULL && a->frame_host!=NULL && !yonder_scripts_pending(yonder_frame_member(a->frame_host)),
          "frame modules: and the frame's map owes nothing after");
    frames_load_drop();
}

/* One address in the parent and in a frame is two modules, each fetched
 * and compiled once in its own realm, a counter counting in each; the
 * second compile is read from the blob the first one's kept, whichever
 * compiled first, and holds nothing of the first realm. */
static void fmod_instances_case(void) {
    fake_reset();
    way_cache_t *cache=way_cache_open("/tmp/cache",16<<20);
    check(cache!=NULL,"frame modules: a cache on the fake disk");
    static const char *const kUrls[2]={"https://fixture.test/m/counter.js","https://fixture.test/m/counter2.js"};
    for (int frame_first=0;frame_first<2;frame_first++) {
        fake_fetch_reset();
        const char *url=kUrls[frame_first];
        char frame[512], page[1024];
        snprintf(frame,sizeof(frame),"<p id=x>-</p><script>var who='frame'</script>"
                 "<script type=module>import {bump,who} from '%s';x.textContent=bump()+' '+who</script>",url);
        fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,frame);
        fake_answer(NULL,url,200,FMOD_JS "Cache-Control: max-age=600\r\n",
                    "export let n=0;export function bump(){return ++n}export const who=globalThis.who");
        snprintf(page,sizeof(page),"<p id=out>-</p><script>var who='parent';var s=document.createElement('script');"
                 "s.type='module';s.textContent=\"import {bump,who} from '%s';out.textContent=bump()+' '+who\";"
                 "document.head.append(s)</script><iframe id=a src=f.html></iframe>",url);
        frames_load_page(page,"https://fixture.test/page",true);
        g.cache=cache;                  /* the window is made afresh with each page */
        frames_scripts_settle();
        const char *first=frame_first ? "https://fixture.test/f.html" : "https://fixture.test/page";
        const char *second=frame_first ? "https://fixture.test/page" : "https://fixture.test/f.html";
        bool landed=fmod_land(url,first);
        frames_answers_settle();
        bool kept=nbytecode_jobs==1;
        if (kept) {
            (void)yonder_bytecode_keep_run(bytecode_jobs[0].job,never_cancelled,NULL,NULL);
            reaped(bytecode_jobs[0].id,bytecode_jobs[0].job,NULL);
            nbytecode_jobs=0;
        }
        int sent=nfake_requests;
        bool again=fmod_land(url,second);
        fmod_settle();
        Page *a=frames_of(&g.page,"a");
        check(landed && kept && again && nfake_requests==sent,
              frame_first ? "frame modules: the frame's compile keeps a blob, and the parent's fetch comes from the cache"
                          : "frame modules: the parent's compile keeps a blob, and the frame's fetch comes from the cache");
        check(probe_text_is("out","1 parent") && a!=NULL && os64_streq(frames_text_in(a,"x"),"1 frame"),
              frame_first ? "frame modules: frame first, each realm has its own instance, its own count and its own global"
                          : "frame modules: parent first, each realm has its own instance, its own count and its own global");
        /* Four compiles: the counter and the inline module that imports
         * it, in each realm. */
        check(strstr(fmod_record(),"\nmodules compiled: 4 in ")!=NULL &&
              strstr(fmod_record(),", 1 from bytecode, of them 2 in frames\n")!=NULL,
              frame_first ? "frame modules: the parent's compile was read from the frame's blob"
                          : "frame modules: the frame's compile was read from the parent's blob");
        while (nbytecode_jobs>0) { nbytecode_jobs--; reaped(bytecode_jobs[nbytecode_jobs].id,bytecode_jobs[nbytecode_jobs].job,NULL); }
        frames_load_drop();
    }
    way_cache_close(cache);
    fake_reset();
}

/* A frame's import() resolves and loads through the frame's map, against
 * its script's base, fetched inside its task; a frame function the parent
 * calls resolves by the function's realm, and the parent's own import()
 * by its own. */
static void fmod_dynamic_case(void) {
    fake_answer(NULL,"https://fixture.test/f/f.html",200,FMOD_HTML,
                "<p id=x>-</p><script>var who='frame';function load(){return import('./dyn.js')}"
                "import('./dyn.js').then(function(m){x.textContent=m.who},function(e){x.textContent=e.name})</script>");
    fake_answer(NULL,"https://fixture.test/f/dyn.js",200,FMOD_JS,"export const who=globalThis.who");
    fake_answer(NULL,"https://fixture.test/dyn.js",200,FMOD_JS,"export const who='root '+globalThis.who");
    frames_load_page("<p id=out>-</p><script>var who='parent'</script><iframe id=a src=f/f.html></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"frame") && fmod_sent("https://fixture.test/f/dyn.js")==1 &&
          strstr(fmod_record(),"request GET https://fixture.test/f/dyn.js: 200")!=NULL,
          "frame modules: a frame's import() loads against its document, in its realm, fetched inside its task");
    check(frames_js("document.getElementById('a').contentWindow.load().then(function(m){out.textContent=m.who})") &&
          (frames_scripts_settle(),probe_text_is("out","frame")) && fmod_sent("https://fixture.test/f/dyn.js")==1,
          "frame modules: a frame function the parent calls imports by the frame's map, its module already there");
    check(frames_js("import('./dyn.js').then(function(m){out.textContent=m.who})") &&
          (frames_scripts_settle(),probe_text_is("out","root parent")),
          "frame modules: the parent's own import() of the same specifier is its own module");
    frames_load_drop();
}

/* An import map is its own document's: the frame's is merged into the
 * frame's map alone and is in force for the frame's next script; the
 * parent's never applies to the frame; and the parent's map loads on once
 * the frame's is dropped. */
static void fmod_import_map_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<p id=x>-</p><script type=importmap>{\"imports\":{\"engine\":\"/f/engine.js\"}}</script>"
                "<script>import('engine').then(function(m){x.textContent=m.e},function(e){x.textContent=e.name})</script>"
                "<script type=module>import {e} from 'engine';document.getElementById('y').textContent=e</script>"
                "<p id=y>-</p>");
    fake_answer(NULL,"https://fixture.test/f/engine.js",200,FMOD_JS,"export const e='real'");
    fake_answer(NULL,"https://fixture.test/decoy.js",200,FMOD_JS,"export const e='decoy'");
    fake_answer(NULL,"https://fixture.test/m/late.js",200,FMOD_JS,"export const e='late'");
    frames_load_page("<p id=out>-</p><script>var s=document.createElement('script');s.type='importmap';"
                     "s.textContent='{\"imports\":{\"engine\":\"/decoy.js\"}}';document.head.append(s)</script>"
                     "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"real") && os64_streq(frames_text_in(a,"y"),"real") &&
          !frames_requested("https://fixture.test/decoy.js"),
          "frame modules: the frame's import map is in force for its next script and its module, the parent's never");
    check(frames_js("import('engine').then(function(m){out.textContent=m.e})") &&
          (frames_scripts_settle(),probe_text_is("out","decoy")),
          "frame modules: the frame's import map never applies to the parent");
    check(frames_js("document.getElementById('a').remove()"),"frame modules: the frame with the import map is removed");
    frames_scripts_settle();
    check(frames_js("import('/m/late.js').then(function(m){out.textContent=m.e})") &&
          (frames_scripts_settle(),probe_text_is("out","late")),
          "frame modules: the parent's map loads on once the frame's is dropped");
    check(strstr(fmod_record(),"importmap in a frame")==NULL,"frame modules: no MISSING line for a frame's import map");
    frames_load_drop();
}

/* An import map the script a frame's parse is stopped at connects is
 * registered before the parse goes on, so the next script's import reads
 * it. */
static void fmod_connected_map_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<p id=x>-</p><script>var s=document.createElement('script');s.type='importmap';"
                "s.textContent='{\"imports\":{\"engine\":\"/f/engine.js\"}}';document.body.append(s)</script>"
                "<script>import('engine').then(function(m){x.textContent=m.e},function(e){x.textContent=e.name})</script>");
    fake_answer(NULL,"https://fixture.test/f/engine.js",200,FMOD_JS,"export const e='real'");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && a->load==NULL && os64_streq(frames_text_in(a,"x"),"real"),
          "frame modules: an import map a frame's script connects is in force for the next script of its parse");
    frames_load_drop();
}

/* A frame removed, or navigated, with its module's fetch out: the fetch is
 * cancelled, nothing of it runs, the parent's own module runs on, and the
 * navigated frame's next document fetches and runs its own. */
static void fmod_departure_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,"<p id=x>-</p><script type=module src=/m/slow.js></script>");
    fake_answer(NULL,"https://fixture.test/m/slow.js",200,FMOD_JS,"parent.ran='frame'");
    fake_answer(NULL,"https://fixture.test/m/p.js",200,FMOD_JS,"out.textContent='parent'");
    frames_load_page("<p id=out>-</p><script>var s=document.createElement('script');s.type='module';s.src='/m/p.js';"
                     "document.head.append(s)</script><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    unsigned cancels=request_cancels;
    /* The frame goes at the end of the pass that removed it (IFRAME.md
     * F.7.6), and its member's end cancels what its map has out. */
    check(fmod_job("/m/slow.js",NULL)>=0 && fmod_job("/m/p.js",NULL)>=0 && frames_js("document.getElementById('a').remove()") &&
          (frames_scripts_settle(),request_cancels==cancels+1) && fmod_job("/m/slow.js",NULL)<0,
          "frame modules: a frame removed with its module's fetch out cancels that fetch");
    fmod_settle();
    check(probe_text_is("out","parent") && frames_js("out.textContent=String(window.ran)") && probe_text_is("out","undefined"),
          "frame modules: nothing of it runs, and the parent's own module runs on");
    frames_load_drop();

    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,"<script type=module src=/m/a.js></script>");
    fake_answer(NULL,"https://fixture.test/g.html",200,FMOD_HTML,"<script type=module src=/m/a.js></script>");
    fake_answer(NULL,"https://fixture.test/m/a.js",200,FMOD_JS,"parent.note(document.URL)");
    frames_load_page("<p id=out></p><script>var log=[];function note(u){log.push(u);out.textContent=log.join(',')}</script>"
                     "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    cancels=request_cancels;
    check(fmod_job("/m/a.js","https://fixture.test/f.html")>=0 && frames_js("document.getElementById('a').src='g.html'"),
          "frame modules: a frame navigated with its module's fetch out");
    frames_scripts_settle();
    check(request_cancels==cancels+1 && fmod_job("/m/a.js","https://fixture.test/f.html")<0 &&
          fmod_job("/m/a.js","https://fixture.test/g.html")>=0,
          "frame modules: the old document's fetch is cancelled, and the next document asks for its own");
    fmod_settle();
    check(probe_text_is("out","https://fixture.test/g.html"),"frame modules: only the next document's module runs, once");
    frames_load_drop();
}

/* A frame whose own module removes it: the module's task runs to its end,
 * and the map goes once the frame is finished, not inside the task. */
static void fmod_self_removal_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<script>var who='frame'</script>"
                "<script type=module>var p=parent;p.document.getElementById('a').remove();p.after=who+' '+parent</script>");
    size_t left=yonder_scripts_frames_left(NULL);
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    /* `parent` reads null once the frame is removed, as HTML's does; the
     * module holds its own reference. */
    check(frames_of(&g.page,"a")==NULL && frames_js("out.textContent=window.after") && probe_text_is("out","frame null") &&
          strstr(fmod_record(),"FAILED")==NULL,
          "frame modules: a frame's module that removes the frame runs to its end");
    frames_load_drop();
    /* The count is the process's: a frame left unfinished at its root's
     * retire adds one. */
    check(yonder_scripts_frames_left(NULL)==left,"frame modules: and the frame finishes before its root retires");
}

/* A frame module's top-level await across the frame's removal: the await
 * resumes once the gate opens, as a removed frame's does in Chrome 159
 * (frames-f3 kit chrome_f36_k4.txt, `gawait`; IFRAME.md § A retired
 * realm), and writes to the parent it kept, a window of its origin. Its
 * late throw surfaces nowhere the page can see: the parent's onerror hears
 * nothing and the record has no FAILED line. The parent's own await goes
 * on. */
static void fmod_await_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<script type=module>var p=parent;await p.gate;p.late='ran';throw Error('late')</script>");
    frames_load_page("<p id=out>-</p><script>var heard='';onerror=function(m){heard+='|'+m};var open;"
                     "var gate=new Promise(function(r){open=r});var s=document.createElement('script');s.type='module';"
                     "s.textContent='await gate;out.textContent=\"parent on\"';document.head.append(s)</script>"
                     "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    check(frames_js("document.getElementById('a').remove()") && (frames_scripts_settle(),frames_of(&g.page,"a")==NULL) &&
          frames_js("open()"),
          "frame modules: the frame awaiting goes, then the gate opens");
    frames_scripts_settle();
    check(probe_text_is("out","parent on"),"frame modules: the parent's top-level await goes on");
    check(frames_js("out.textContent=String(window.late)+' ['+heard+']'") && probe_text_is("out","ran []") &&
          strstr(fmod_record(),"FAILED")==NULL,
          "frame modules: the removed frame's await resumes, and its throw surfaces nowhere");
    frames_load_drop();
}

/* import() through a frame function kept past the frame's removal: the
 * call returns its promise, which rejects with a TypeError, and nothing is
 * asked for, as Firefox 161 answers (captured 2026-12-08, F.7.20). The
 * load is a promise job of the function's realm, which runs because the
 * frame was removed (IFRAME.md § A retired realm), and libjs's module
 * normaliser refuses a retired realm before the loader is asked. */
static void fmod_after_departure_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,"<script>function load(){return import('./dyn.js')}</script>");
    fake_answer(NULL,"https://fixture.test/dyn.js",200,FMOD_JS,"export default 1");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    check(frames_js("window.keep=document.getElementById('a').contentWindow.load;document.getElementById('a').remove()"),
          "frame modules: the parent keeps a frame function and removes the frame");
    frames_scripts_settle();
    check(frames_js("try{var p=keep();out.textContent=typeof p.then;"
                    "p.then(function(){out.textContent='loaded'},function(e){out.textContent=e.name+': '+e.message})}"
                    "catch(e){out.textContent='threw '+e.name+': '+e.message}") && (frames_scripts_settle(),true),
          "frame modules: the parent calls it");
    check(probe_text_is("out","TypeError: module realm is not active") &&
          !frames_requested("https://fixture.test/dyn.js") && strstr(fmod_record(),"FAILED")==NULL,
          "frame modules: its import() asks for nothing and rejects with a TypeError, and fails nothing");
    frames_load_drop();
}

/* A frame the parent's script makes and touches is admitted inside that
 * script, its realm fresh, and the parent's code then runs in it (an
 * eval), so the frame's map must be its loader already: a module and a
 * classic script the parent puts in its document both run in the frame,
 * the classic one's import() through the frame's map (an absolute address
 * here; a relative one resolves against the parent's base, which
 * fmod_blank_base_case proves). An import() in the
 * code the parent hands the frame's eval is the PARENT's: an eval's code
 * keeps its caller's active script (ECMA-262 PerformEval), whose settings
 * HTML's HostLoadImportedModule takes. */
static void fmod_touched_case(void) {
    fake_answer(NULL,"https://fixture.test/m/t.js",200,FMOD_JS,"export const v=globalThis.who");
    frames_load_page("<p id=out>-</p><script>var who='parent';var f=document.createElement('iframe');f.id='a';"
                     "document.body.appendChild(f);"
                     "var w=f.contentWindow;w.eval(\"var who='touched'\");var s=w.document.createElement('script');"
                     "s.type='module';s.textContent='window.mod=who';w.document.head.appendChild(s);"
                     "var c=w.document.createElement('script');"
                     "c.textContent=\"import('https://fixture.test/m/t.js').then(function(m){window.got=m.v})\";"
                     "w.document.head.appendChild(c);"
                     "w.eval(\"import('/m/t.js').then(function(m){window.evaled=m.v})\")</script>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    check(frames_js("var w=document.getElementById('a').contentWindow;out.textContent=w.mod+' '+w.got+' '+typeof mod") &&
          probe_text_is("out","touched touched undefined"),
          "frame modules: a frame admitted inside its parent's script runs its module and its script's import() in its realm");
    check(frames_js("out.textContent=document.getElementById('a').contentWindow.evaled") && probe_text_is("out","parent"),
          "frame modules: an import() in code the parent hands the frame's eval is the parent's");
    frames_load_drop();
}

/* The root's retire while a frame's map holds compiled modules: every map
 * lets its handles go before the engine does. */
static void fmod_retire_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,"<script type=module src=/m/a.js></script>");
    fake_answer(NULL,"https://fixture.test/m/a.js",200,FMOD_JS,"import './b.js';window.done=1");
    fake_answer(NULL,"https://fixture.test/m/b.js",200,FMOD_JS,"export {}");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    check(frames_js("out.textContent=document.getElementById('a').contentWindow.done") && probe_text_is("out","1"),
          "frame modules: the frame's graph ran");
    yonder_scripts_set_execution_ms(g.page.scripts,50);
    clock_step=1000;
    (void)frames_js("for(;;){}");
    clock_step=0;
    check(!yonder_scripts_alive(g.page.scripts),"frame modules: the root retires with the frame's modules compiled");
    frames_scripts_settle();
    frames_load_drop();
}

/* The caps are the page's: a frame's modules draw from what the root's
 * left, a module past them is refused before it is stored and counted on
 * one record line, and a frame's map gives its share back when it goes. */
static const char *const kCapBody="export default 1";
static bool fmod_cap_answer(const char *method, const char *url, fake_answer_t *out, char **scratch) {
    (void)method; (void)scratch;
    if (strncmp(url,"https://fixture.test/cap/",25)!=0) return false;
    memset(out,0,sizeof(*out));
    out->url=url; out->status=200; out->reason="OK"; out->headers=FMOD_JS; out->body=kCapBody;
    return true;
}
static void fmod_cap_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<script>var ok=0,no=0;function many(n,at){for(var i=0;i<n;i++)"
                "import(at+i+'.js').then(function(){ok++},function(){no++})}</script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fake_resolve=fmod_cap_answer;
    char code[512];
    snprintf(code,sizeof(code),"window.ok=0;window.no=0;for(var i=0;i<%d;i++)import('/cap/r'+i+'.js')"
             ".then(function(){ok++},function(){no++})",YONDER_MODULES_MAX-548);
    check(frames_js(code) && (frames_scripts_settle(),true) && frames_js("out.textContent=ok+' '+no") &&
          probe_text_is("out","1500 0"),"frame modules: the root's imports fill the page's caps but 548");
    check(frames_js("document.getElementById('a').contentWindow.many(1000,'/cap/f')") && (frames_scripts_settle(),true) &&
          frames_js("var w=document.getElementById('a').contentWindow;out.textContent=w.ok+' '+w.no") &&
          probe_text_is("out","548 452"),
          "frame modules: a frame's imports draw what the root's left, and the rest are refused");
    check(strstr(fmod_record(),"FAILED modules: refused past the page's caps (2048 modules, 48 MiB of source) (452)\n")!=NULL,
          "frame modules: the refused are one counted FAILED line on the record, past a record full of plain lines");
    check(frames_js("document.getElementById('a').remove()") && (frames_scripts_settle(),true) &&
          frames_js("ok=0;no=0;for(var i=0;i<549;i++)import('/cap/s'+i+'.js').then(function(){ok++},function(){no++})") &&
          (frames_scripts_settle(),true) && frames_js("out.textContent=ok+' '+no") && probe_text_is("out","548 1") &&
          strstr(fmod_record(),"(2048 modules, 48 MiB of source) (453)\n")!=NULL,
          "frame modules: the frame's share comes back when its map goes");
    fake_resolve=NULL;
    frames_load_drop();
}

/* A module the page's caps refuse writes no line of its own, at every
 * place a cap is judged: the one counted `modules` line is its record.
 * Its element still hears `error`, and the element's own failure is the
 * one line a failed module script has, so an element's module refused, or
 * an importer that fails because its import was, is that line alone,
 * counted once (a line of the map's under the same key would count it
 * twice). Bodies,
 * each under a fetch's 16 MiB: three modules of 15 MiB that leave the
 * page's source cap 3 MiB of room, 4 MiB ones past it, and 2 MiB of bytes
 * that are not UTF-8, which decode to 6 MiB (refused at the compile,
 * after the body passed). */
static char *s_cap_fill, *s_cap_over, *s_cap_grow;
static const size_t kCapFill=15u<<20, kCapOver=4u<<20, kCapGrow=2u<<20;
static bool fmod_cap_lines_answer(const char *method, const char *url, fake_answer_t *out, char **scratch) {
    (void)method; (void)scratch;
    if (strncmp(url,"https://fixture.test/cap/",25)==0) return fmod_cap_answer(method,url,out,scratch);
    const char *body=NULL; size_t length=0;
    if (strncmp(url,"https://fixture.test/big/fill",29)==0) { body=s_cap_fill; length=kCapFill; }
    else if (strncmp(url,"https://fixture.test/big/over",29)==0) { body=s_cap_over; length=kCapOver; }
    else if (strcmp(url,"https://fixture.test/big/grow.js")==0) { body=s_cap_grow; length=kCapGrow; }
    else return false;
    memset(out,0,sizeof(*out));
    out->url=url; out->status=200; out->reason="OK"; out->headers=FMOD_JS; out->body=body; out->body_len=length;
    return true;
}
static bool fmod_no_line_for(const char *what) {
    const char *r=fmod_record();
    for (const char *at=strstr(r,"FAILED script "); at!=NULL; at=strstr(at+1,"FAILED script ")) {
        char line[1024];
        const char *end=strchr(at,'\n');
        size_t n=end!=NULL?(size_t)(end-at):strlen(at);
        if (n>=sizeof(line)) n=sizeof(line)-1;
        memcpy(line,at,n); line[n]='\0';
        if (strstr(line,what)!=NULL) return false;
    }
    return true;
}
static void fmod_cap_lines_case(void) {
    fake_resolve=fmod_cap_lines_answer;
    /* The count cap: the page one module short of it, then a module
     * script whose imports are past it. */
    frames_load_page("<p id=out>-</p>","https://fixture.test/page",true);
    frames_scripts_settle();
    char code[512];
    snprintf(code,sizeof(code),"window.ok=0;for(var i=0;i<%d;i++)import('/cap/r'+i+'.js').then(function(){ok++})",
             YONDER_MODULES_MAX-1);
    check(frames_js(code) && (frames_scripts_settle(),true) && frames_js("out.textContent=ok") &&
          probe_text_is("out","2047"),"frame modules, caps: the page holds one module short of its count cap");
    check(frames_js("var s=document.createElement('script');s.type='module';"
                    "s.addEventListener('error',function(){out.textContent='error'});"
                    "s.textContent=\"import '/cap/q1.js';import '/cap/q2.js';out.textContent='ran'\";"
                    "document.body.appendChild(s)") && (frames_scripts_settle(),true) && (fmod_settle(),true) &&
          probe_text_is("out","error"),
          "frame modules, caps: a module whose imports are past the count cap fails and its element hears error");
    /* The importer's line is its element's failure, as any failed module
     * script's is; the map writes none for it. */
    check(strstr(fmod_record(),"FAILED modules: refused past the page's caps (2048 modules, 48 MiB of source) (1)\n")!=NULL &&
          strstr(fmod_record(),"FAILED script https://fixture.test/page#inline-1: "
                               "the page has more modules than yonder keeps (1)\n")!=NULL &&
          fmod_no_line_for("/cap/q"),
          "frame modules, caps: the refused import is the counted line, its importer has its element's line alone");
    frames_load_drop();
    /* The source cap, at each place it is judged: a fetched module's
     * answer, an inline module's text, a dynamic import's source, and a
     * fetched module's text once decoded. */
    s_cap_fill=malloc(kCapFill); s_cap_over=malloc(kCapOver); s_cap_grow=malloc(kCapGrow);
    check(s_cap_fill!=NULL && s_cap_over!=NULL && s_cap_grow!=NULL,"frame modules, caps: the bodies are made");
    if (s_cap_fill==NULL || s_cap_over==NULL || s_cap_grow==NULL) goto done;
    memset(s_cap_fill,' ',kCapFill); memcpy(s_cap_fill,"window.filled++;",16);
    memset(s_cap_over,' ',kCapOver);
    memset(s_cap_grow,0xFF,kCapGrow);
    frames_load_page("<p id=out>-</p>","https://fixture.test/page",true);
    frames_scripts_settle();
    fake_resolve=fmod_cap_lines_answer;     /* the drop above reset it */
    check(frames_js("window.filled=0;for(var i=1;i<=3;i++){var f=document.createElement('script');f.type='module';"
                    "f.src='/big/fill'+i+'.js';document.body.appendChild(f)}") &&
          (frames_scripts_settle(),true) && (fmod_settle(),true) && (frames_scripts_settle(),true) &&
          frames_js("out.textContent=window.filled") && probe_text_is("out","3"),
          "frame modules, caps: three 15 MiB modules leave the page's source cap 3 MiB");
    check(frames_js("window.heard=0;function add(s){s.addEventListener('error',function(){heard++});document.body.appendChild(s)}"
                    "var a=document.createElement('script');a.type='module';a.src='/big/over-a.js';add(a);"
                    "var g=document.createElement('script');g.type='module';g.src='/big/grow.js';add(g);"
                    "var t=document.createElement('script');t.type='module';t.textContent=' '.repeat(4<<20);add(t);"
                    "import('/big/over-b.js').then(function(){},function(){heard++})") &&
          (frames_scripts_settle(),true) && (fmod_settle(),true) && (frames_scripts_settle(),true) &&
          frames_js("out.textContent=heard") && probe_text_is("out","4"),
          "frame modules, caps: four modules past the source cap, each failing where it was asked for");
    const char *r=fmod_record();
    check(strstr(r,"FAILED modules: refused past the page's caps (2048 modules, 48 MiB of source) (4)\n")!=NULL &&
          strstr(r,"FAILED script https://fixture.test/big/over-a.js: the page's modules are more than yonder keeps (1)\n")!=NULL &&
          strstr(r,"FAILED script https://fixture.test/big/grow.js: the page's modules are more than yonder keeps (1)\n")!=NULL &&
          strstr(r,"FAILED script https://fixture.test/page#inline-1: the page's modules are more than yonder keeps (1)\n")!=NULL &&
          fmod_no_line_for("/big/over-b.js"),
          "frame modules, caps: the four are one counted line, an element's has its element's line alone, an import's none");
    /* The page still has no room, so asking again would change nothing. */
    check(frames_js("heard=0;var b=document.createElement('script');b.type='module';b.src='/big/over-a.js';"
                    "b.addEventListener('error',function(){heard++});document.body.appendChild(b);"
                    "import('/big/over-b.js').then(function(){},function(){heard++})") &&
          (frames_scripts_settle(),true) && (fmod_settle(),true) && (frames_scripts_settle(),true) &&
          frames_js("out.textContent=heard") && probe_text_is("out","2") &&
          fmod_sent("https://fixture.test/big/over-a.js")==1 && fmod_sent("https://fixture.test/big/over-b.js")==1,
          "frame modules, caps: one named again fails again, and is not asked for again");
    frames_load_drop();
done:
    free(s_cap_fill); free(s_cap_over); free(s_cap_grow);
    s_cap_fill=s_cap_over=s_cap_grow=NULL;
    fake_resolve=NULL;
}

/* A frame navigated to a document of no modules gives the page its old
 * document's share back: that document's map goes with its member, freed
 * once the new document is bound. */
static void fmod_navigated_share_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<script>var ok=0,no=0;function many(n,at){for(var i=0;i<n;i++)"
                "import(at+i+'.js').then(function(){ok++},function(){no++})}</script>");
    fake_answer(NULL,"https://fixture.test/g.html",200,FMOD_HTML,"<p>next</p>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fake_resolve=fmod_cap_answer;
    char code[512];
    snprintf(code,sizeof(code),"window.ok=0;window.no=0;for(var i=0;i<%d;i++)import('/cap/r'+i+'.js')"
             ".then(function(){ok++},function(){no++})",YONDER_MODULES_MAX-548);
    check(frames_js(code) && (frames_scripts_settle(),true) && frames_js("out.textContent=ok+' '+no") &&
          probe_text_is("out","1500 0"),"frame modules, navigated: the root's imports fill the page's caps but 548");
    check(frames_js("document.getElementById('a').contentWindow.many(548,'/cap/f')") && (frames_scripts_settle(),true) &&
          frames_js("var w=document.getElementById('a').contentWindow;out.textContent=w.ok+' '+w.no") &&
          probe_text_is("out","548 0"),"frame modules, navigated: the frame's imports take the 548 left");
    check(frames_js("document.getElementById('a').src='g.html'") && (frames_scripts_settle(),true) &&
          frames_of(&g.page,"a")!=NULL && os64_streq(frames_of(&g.page,"a")->way.url,"https://fixture.test/g.html"),
          "frame modules, navigated: the frame navigates to a document of no modules");
    check(frames_js("ok=0;no=0;for(var i=0;i<549;i++)import('/cap/s'+i+'.js').then(function(){ok++},function(){no++})") &&
          (frames_scripts_settle(),true) && frames_js("out.textContent=ok+' '+no") && probe_text_is("out","548 1"),
          "frame modules, navigated: the frame's old document's share comes back with its member");
    fake_resolve=NULL;
    frames_load_drop();
}

/* The page's source cap counts every module's bytes: a dynamic import's,
 * fetched where it is made, as a module script's; a frame's share comes
 * back when the frame goes; and a body past the room left is refused
 * before its text is made, though its text would fit: a BOM is three bytes
 * the text does not keep. */
static char *s_cap_bom;
static const size_t kCapBom=(3u<<20)+2;    /* 3 MiB of room, and two bytes past it */
static bool fmod_bytes_answer(const char *method, const char *url, fake_answer_t *out, char **scratch) {
    if (strcmp(url,"https://fixture.test/big/bom.js")!=0) return fmod_cap_lines_answer(method,url,out,scratch);
    memset(out,0,sizeof(*out));
    out->url=url; out->status=200; out->reason="OK"; out->headers=FMOD_JS; out->body=s_cap_bom; out->body_len=kCapBom;
    return true;
}
static void fmod_bytes_case(void) {
    s_cap_fill=malloc(kCapFill); s_cap_over=malloc(kCapOver); s_cap_bom=malloc(kCapBom);
    check(s_cap_fill!=NULL && s_cap_over!=NULL && s_cap_bom!=NULL,"frame modules, bytes: the bodies are made");
    if (s_cap_fill==NULL || s_cap_over==NULL || s_cap_bom==NULL) goto done;
    memset(s_cap_fill,' ',kCapFill); memcpy(s_cap_fill,"window.filled++;",16);
    memset(s_cap_over,' ',kCapOver);
    memset(s_cap_bom,' ',kCapBom); memcpy(s_cap_bom,"\xEF\xBB\xBFwindow.bom=1;",16);
    /* A dynamic import's source is counted: three of 15 MiB leave 3 MiB,
     * and a fourth of 4 MiB is refused. */
    frames_load_page("<p id=out>-</p>","https://fixture.test/page",true);
    frames_scripts_settle();
    fake_resolve=fmod_bytes_answer;
    check(frames_js("window.filled=0;window.heard='';import('/big/fill1.js').then(function(){return import('/big/fill2.js')})"
                    ".then(function(){return import('/big/fill3.js')}).then(function(){return import('/big/over-d.js')})"
                    ".then(function(){heard='loaded'},function(){heard='refused'})") &&
          (frames_scripts_settle(),true) && frames_js("out.textContent=filled+' '+heard") && probe_text_is("out","3 refused"),
          "frame modules, bytes: a dynamic import's source counts, and one past the cap is refused");
    frames_load_drop();
    /* A frame's 30 MiB, and the root's 15, fill the cap; the frame's come
     * back when it goes, and two more of the root's fit. */
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<script type=module src=/big/fill1.js></script><script type=module src=/big/fill2.js></script>");
    frames_load_page("<p id=out>-</p><script>window.filled=0;window.heard=0;function add(n){var s=document.createElement('script');"
                     "s.type='module';s.src='/big/'+n+'.js';s.addEventListener('error',function(){heard++});"
                     "document.body.appendChild(s)}</script><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fake_resolve=fmod_bytes_answer;     /* the drop above reset it */
    fmod_settle();
    frames_scripts_settle();
    check(frames_js("add('fill3')") && (frames_scripts_settle(),true) && (fmod_settle(),true) && (frames_scripts_settle(),true) &&
          frames_js("add('fill6')") && (frames_scripts_settle(),true) && (fmod_settle(),true) && (frames_scripts_settle(),true) &&
          frames_js("out.textContent=filled+' '+heard") && probe_text_is("out","1 1"),
          "frame modules, bytes: the frame's two and the root's one fill the cap, and the root's next is refused");
    check(frames_js("document.getElementById('a').remove()") && (frames_scripts_settle(),true) &&
          frames_js("add('fill4');add('fill5')") && (frames_scripts_settle(),true) && (fmod_settle(),true) &&
          (frames_scripts_settle(),true) && frames_js("out.textContent=filled+' '+heard") && probe_text_is("out","3 1"),
          "frame modules, bytes: the frame's bytes come back when it goes, and two more of the root's fit");
    /* 45 MiB held: a body of 3 MiB and two bytes is past the 3 MiB left,
     * and refused before its text is made, whose BOM gone would fit. */
    check(frames_js("add('bom')") && (frames_scripts_settle(),true) && (fmod_settle(),true) && (frames_scripts_settle(),true) &&
          frames_js("out.textContent=String(window.bom)+' '+heard") && probe_text_is("out","undefined 2") &&
          strstr(fmod_record(),"FAILED script https://fixture.test/big/bom.js: the page's modules are more than yonder keeps (1)\n")!=NULL,
          "frame modules, bytes: a body past the room is refused before its text is made, though its text would fit");
    frames_load_drop();
done:
    free(s_cap_fill); free(s_cap_over); free(s_cap_bom);
    s_cap_fill=s_cap_over=s_cap_bom=NULL;
    fake_resolve=NULL;
}

/* A frame's module runs with the frame's realm as its entry (libjs runs a
 * module with its own realm as entry and incumbent): a cross-origin frame's
 * module may read its own document's address, location's access being
 * judged by the entry's origin. */
static void fmod_entry_case(void) {
    fake_answer(NULL,"https://b.test/e.html",200,FMOD_HTML,
                "<p id=x>-</p><script type=module>var x=document.getElementById('x');"
                "try{x.textContent=location.href}catch(e){x.textContent=e.name}</script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=https://b.test/e.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    fmod_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"https://b.test/e.html"),
          "frame modules: a frame's module runs with its realm as the entry, which may read its own location");
    frames_load_drop();
}

/* keep_pages with a frame's modules: the root's are kept as they land, the
 * frame's are not (its map's tokens would name the root's modules in the
 * index, and a replay loads no frame). */
static void fmod_keep_case(void) {
    keep_begin(true);
    fake_fetch_reset();
    fake_answer(NULL,"http://fixture.test/f.html",200,FMOD_HTML,"<p id=x>-</p><script type=module src=/m/f.js></script>");
    fake_answer(NULL,"http://fixture.test/m/f.js",200,FMOD_JS,"x.textContent='ran'");
    fake_answer(NULL,"http://fixture.test/m/p.js",200,FMOD_JS,"out.textContent='ran'");
    load_open("<p id=out>-</p><script type=module src=/m/p.js></script><iframe id=a src=f.html></iframe>");
    fload_settle();
    bool landed=fmod_land("/m/p.js",NULL);
    fload_settle();
    landed=fmod_land("/m/f.js",NULL) && landed;
    fmod_settle();
    fload_settle();
    Page *a=frames_of(&g.page,"a");
    check(landed && a!=NULL && os64_streq(frames_text_in(a,"x"),"ran") && probe_text_is("out","ran"),
          "frame modules kept: the root's module and the frame's both ran");
    kept_done();
    char path[128];
    snprintf(path,sizeof(path),"/tmp/kept/fixture.test-%04u.d/index",(unsigned)yonder_diag_seq(g.page.diag));
    const char *index=fake_text(path);
    unsigned n=0; bool came=false;
    check(kept_line(index,"module","http://fixture.test/m/p.js",&n,&came) && came &&
          !kept_line(index,"module","http://fixture.test/m/f.js",&n,&came),
          "frame modules kept: the root's module has its line, the frame's none");
    load_drop();
    keep_end();
}

/* The parent navigating while a frame's module graph is half fetched: the
 * whole tree goes and its fetches with it, nothing of the old graph lands
 * in the next page, and the next page's frame of the same address fetches
 * and runs its own. */
static void fmod_parent_navigates_case(void) {
    fake_fetch_reset();
    fake_answer(NULL,"http://fixture.test/f.html",200,FMOD_HTML,"<p id=x>-</p><script type=module src=/m/a.js></script>");
    fake_answer(NULL,"http://fixture.test/m/a.js",200,FMOD_JS,"import './b.js';x.textContent='ran';parent.hits++");
    fake_answer(NULL,"http://fixture.test/m/b.js",200,FMOD_JS,"export {}");
    load_open("<p id=out>-</p><script>var hits=0</script><iframe id=a src=f.html></iframe>");
    fload_settle();
    uint64_t old_page=fmod_job("/m/a.js",NULL)>=0 ? request_jobs[fmod_job("/m/a.js",NULL)].job->page : 0;
    check(old_page!=0 && fmod_land("/m/a.js",NULL) && (fload_settle(),fmod_job("/m/b.js",NULL)>=0),
          "frame modules: the frame's graph is half fetched");
    unsigned cancels=request_cancels;
    check(frames_js("location.href='/next'") && g.stream.active,"frame modules: the parent navigates");
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),"http://fixture.test/next");
    yonder_mail_post_head(g.stream.mail,&h);
    char *html=pad_page("<p id=out>-</p><script>var hits=0</script><iframe id=a src=f.html></iframe>");
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    free(html);
    fload_settle();
    bool stale=false;
    for (int i=0;i<nrequest_jobs;i++) stale|=request_jobs[i].job->page==old_page;
    check(os64_streq(g.page.way.url,"http://fixture.test/next") && request_cancels==cancels+1 && !stale,
          "frame modules: the next page commits, and the old graph's fetch is cancelled with the old tree");
    fmod_settle();
    fload_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"ran") && frames_js("out.textContent=hits") &&
          probe_text_is("out","1"),
          "frame modules: the next page's frame runs its own graph, once, and nothing of the old one");
    load_drop();
}

/* A module and an import map in a frame on a page without the Modern Web
 * surface are passed over as the root's are: one MISSING line each, and
 * nothing asked for. */
static void fmod_modern_off_case(void) {
    fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                "<p id=x>-</p><script type=importmap>{\"imports\":{}}</script>"
                "<script type=module src=/m/a.js></script><script>x.textContent='classic'</script>");
    probe_modern_off=true;
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    probe_modern_off=false;
    frames_scripts_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"classic") && nrequest_jobs==0 &&
          frames_record_times("MISSING script module")==1 && frames_record_times("MISSING script importmap")==1,
          "frame modules (modern off): a frame's module and import map are one MISSING line each, and nothing is asked for");
    frames_load_drop();
}

static void frames_module_cases(void) {
    if (!s_frames_switch) {
        fake_answer(NULL,"https://fixture.test/f.html",200,FMOD_HTML,
                    "<script type=importmap>{\"imports\":{}}</script><script type=module src=/m/a.js></script>");
        frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        check(g.page.first_child==NULL && nrequest_jobs==0 && nfake_requests==0,
              "frame modules (frames off): no frame, and nothing of its modules is asked for");
        frames_load_drop();
        return;
    }
    fmod_request_case();
    fmod_inline_case();
    fmod_meta_resolve_case();
    fmod_blank_base_case();
    fmod_pending_case();
    fmod_instances_case();
    fmod_dynamic_case();
    fmod_import_map_case();
    fmod_connected_map_case();
    fmod_departure_case();
    fmod_self_removal_case();
    fmod_await_case();
    fmod_after_departure_case();
    fmod_touched_case();
    fmod_retire_case();
    fmod_cap_case();
    fmod_cap_lines_case();
    fmod_navigated_share_case();
    fmod_bytes_case();
    fmod_entry_case();
    fmod_parent_navigates_case();
    fmod_keep_case();
    fmod_modern_off_case();
}
