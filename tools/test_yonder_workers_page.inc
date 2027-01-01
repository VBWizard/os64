/* THE DEDICATED WORKERS through yonder's own window (WORKERS.md § The
 * oracle, the scripted-page host's cases), included by
 * test_yonder_scripts_host.c. A page's worker runs for real: its own libjs
 * runtime and libdom binding on a thread of its own (test_yonder_windows_os.inc),
 * its script answered as a page's script is (script_land). So a case
 * turns the window until its workers are at rest and nothing is owed
 * (workers_settle) before it reads what the page heard. */

/* The window's turns, as its loop takes them, until no turn has work and
 * every worker was at rest before the turns began (yonder_workers_quiet),
 * so whatever a worker queued before it came to rest was seen by them.
 * False when that never came. */
static bool workers_settle(void) {
    for(int i=0;i<200000;i++) {
        bool quiet=yonder_workers_quiet(s_workers,__atomic_load_n(&now_ms,__ATOMIC_RELAXED));
        windows_turn(); workers_turn();
        bool more=stream_turn();
        more=coming_turn() || more;
        more=script_turn() || more;
        if(quiet && !more) return true;
        if(!more) link_nap();   /* the workers' threads have the CPU */
    }
    return false;
}

/* A page that may start workers: its record kept, the pool open, the
 * window's workers made as yonder makes them, its inline scripts run. */
static void workers_page(const char *html) {
    probe_diag=true; probe_page(html,true); probe_diag=false;
    s_worker_reads_move=true;
    g.pool=(os64_work_pool_t *)&pool_fake; pool_open=true;
    workers_begin();
    check(s_workers!=NULL,"workers: the window's workers are made");
    script_turn();
}

/* The page left as yonder's leave leaves it: every worker told to go, every
 * thread joined, then the page's host freed. */
static void workers_page_drop(void) {
    yonder_workers_leave_begin(s_workers);
    yonder_workers_free(s_workers); s_workers=NULL;
    check(link_threads_open()==0,"workers: the leave joins and closes every worker's thread");
    for(int i=0;i<nscript_jobs;i++) yonder_script_release(script_jobs[i].job,NULL);
    nscript_jobs=0;
    probe_drop();
    yonder_diag_free(g.page.diag); g.page.diag=NULL;
    pool_open=false; g.pool=NULL;
    s_worker_reads_move=false;
}

/* A message each way: the page posts, the worker answers. */
static void workers_echo_case(void) {
    workers_page("<p id=out>before</p><script>var w=new Worker('echo.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data};"
        "w.postMessage('ping')</script>");
    check(nscript_jobs==1,"workers: new Worker asks for its script");
    check(script_land("/echo.js","onmessage=function(e){postMessage('echo:'+e.data)}"),
        "workers: the worker's script is landed");
    check(workers_settle(),"workers: the echo comes to rest");
    check(probe_text_is("out","echo:ping"),"workers: the page hears the worker's answer");
    check(javascript_record_has("workers: 1 started, 0 ended"),"workers: the record counts the worker");
    workers_page_drop();
}

/* An uncaught error in the worker: the Worker's error event, and, when
 * nothing cancels it, the page's record gets the FAILED line. */
static void workers_error_case(void) {
    workers_page("<p id=out>before</p><script>var w=new Worker('boom.js');"
        "w.onerror=function(e){document.getElementById('out').textContent=e.message+' '+e.lineno}</script>");
    check(script_land("/boom.js","\nthrow new Error('boom')"),"workers: the throwing script is landed");
    check(workers_settle(),"workers: the error comes to rest");
    check(probe_text_is("out","Uncaught Error: boom 2"),"workers: the Worker hears the error and its line");
    check(javascript_record_has("FAILED worker https://fixture.test/boom.js: Uncaught Error: boom"),
        "workers: an error nobody cancelled is a FAILED line of the worker's");
    workers_page_drop();

    workers_page("<p id=out>before</p><script>var w=new Worker('quiet.js');"
        "w.onerror=function(e){e.preventDefault();document.getElementById('out').textContent='handled'}</script>");
    check(script_land("/quiet.js","throw new Error('hush')"),"workers: the second throwing script is landed");
    check(workers_settle(),"workers: the handled error comes to rest");
    check(probe_text_is("out","handled"),"workers: the page cancels the error");
    check(!javascript_record_has("FAILED worker"),"workers: an error the page cancelled writes no FAILED line");
    workers_page_drop();
}

/* terminate() reaches a worker mid-loop, through its runtime's interrupt. */
static void workers_terminate_case(void) {
    workers_page("<p id=out>before</p><script>var w=new Worker('spin.js');"
        "w.onmessage=function(e){w.terminate();document.getElementById('out').textContent='stopped '+e.data}</script>");
    check(script_land("/spin.js","postMessage('up');for(;;){}"),"workers: the spinning script is landed");
    check(workers_settle(),"workers: terminate() ends the spinning worker");
    check(probe_text_is("out","stopped up"),"workers: the page heard the worker before it stopped it");
    check(javascript_record_has("1 terminated"),"workers: the record counts the termination");
    workers_page_drop();
}

/* The bound: a worker past YONDER_WORKERS_LIVE waits, and starts once one
 * ends. Each says its name; the page closes the first once the bound's
 * have spoken. */
static void workers_bound_case(void) {
    char html[1024];
    snprintf(html,sizeof(html),"<p id=out>0</p><script>var ws=[],heard=[];"
        "for(var i=0;i<%u;i++){var w=new Worker('name.js',{name:'w'+i});"
        "w.onmessage=function(e){heard.push(e.data);document.getElementById('out').textContent=heard.length+' '+e.data;"
        "if(heard.length==%u)ws[0].postMessage('close')};ws.push(w)}</script>",
        YONDER_WORKERS_LIVE+1,YONDER_WORKERS_LIVE);
    workers_page(html);
    check(nscript_jobs==(int)YONDER_WORKERS_LIVE+1,"workers: every worker asks for its script");
    for(unsigned i=0;i<=YONDER_WORKERS_LIVE;i++)
        check(script_land("/name.js","postMessage(self.name);onmessage=function(){close()}"),
            "workers: a named worker's script is landed");
    check(workers_settle(),"workers: the bound's workers come to rest");
    char last[32];
    snprintf(last,sizeof(last),"%u w%u",YONDER_WORKERS_LIVE+1,YONDER_WORKERS_LIVE);
    check(probe_text_is("out",last),"workers: the one past the bound speaks last, once the first has closed");
    char line[128];
    snprintf(line,sizeof(line),"at most %u at once, 1 waited for one to end",YONDER_WORKERS_LIVE);
    check(javascript_record_has(line),"workers: the record says the bound held one");
    workers_page_drop();
}

/* A blob: worker: its script is the blob the page made, taken from the
 * page's store when the worker is made. */
static void workers_blob_case(void) {
    workers_page("<p id=out>before</p><script>var u=URL.createObjectURL(new Blob([\"postMessage('from a blob')\"]));"
        "var w=new Worker(u);w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    check(nscript_jobs==1 && script_jobs[0].job->blob!=NULL,"workers: a blob: worker's job carries its entry");
    check(nscript_jobs==1 && strncmp(script_jobs[0].job->url,"blob:",5)==0,"workers: under its blob: address");
    check(script_land(nscript_jobs==1 ? script_jobs[0].job->url : "blob:","postMessage('from a blob')"),
        "workers: the blob's script is landed");
    check(workers_settle(),"workers: the blob worker comes to rest");
    check(probe_text_is("out","from a blob"),"workers: the page hears the blob worker");
    workers_page_drop();
}

/* Whose a worker's blob URL is (BLOB_URLS.md § 6): a dedicated worker of
 * the page's origin and its page find each other's, and the worker's goes
 * when the worker ends; a data: worker's origin is opaque, so it finds its
 * own URL and not the page's, and the page does not find its URL. */
#define WORKERS_BLOB_READ "function(u){return fetch(u).then(function(r){return r.text()}," \
    "function(e){return e.name})}"
/* workers_settle, every request out run as the pool would (a blob: fetch
 * with an entry is answered by the fetch job, from the entry), until a
 * settle leaves none out. */
static bool workers_blob_settle(void) {
    for(int round=0;round<64;round++) {
        if(!workers_settle()) return false;
        if(!request_land("")) return true;
        while(request_land("")) {}
    }
    return false;
}
static void workers_blob_owner_case(void) {
    workers_page("<p id=out>before</p><script>var read=" WORKERS_BLOB_READ ",mine;"
        "var pu=URL.createObjectURL(new Blob(['page']));var w=new Worker('pair.js');"
        "w.onmessage=function(e){mine=e.data.mine;read(mine).then(function(t){"
        "document.getElementById('out').textContent=e.data.read+'|'+t;w.terminate()})};w.postMessage(pu)</script>");
    check(script_land("/pair.js","var read=" WORKERS_BLOB_READ ";onmessage=function(e){"
        "var mine=URL.createObjectURL(new Blob(['worker']));"
        "read(e.data).then(function(t){postMessage({mine:mine,read:t})})}"),
        "workers blob: the pair's worker script is landed");
    check(workers_blob_settle(),"workers blob: the pair comes to rest");
    check(probe_text_is("out","page|worker"),"workers blob: a worker and its page find each other's URL");
    for(int i=0;i<2000 && yonder_workers_counts(s_workers).live!=0;i++) { workers_turn(); link_nap(); }
    check(yonder_workers_counts(s_workers).live==0 &&
          yonder_scripts_address(g.page.scripts,"javascript:void(read(mine).then(function(t){"
              "document.getElementById('out').textContent='after '+t}))",NULL) &&
          workers_blob_settle() && probe_text_is("out","after TypeError"),
          "workers blob: the worker's URL goes with the worker");
    workers_page_drop();

    workers_page("<p id=out>before</p><script>var read=" WORKERS_BLOB_READ ";"
        "var pu=URL.createObjectURL(new Blob(['page']));var w=new Worker('data:text/javascript,0');"
        "w.onmessage=function(e){read(e.data.mine).then(function(t){"
        "document.getElementById('out').textContent=e.data.read+'|'+t})};w.postMessage(pu)</script>");
    check(script_land("data:text/javascript,0","var read=" WORKERS_BLOB_READ ";onmessage=function(e){"
        "var mine=URL.createObjectURL(new Blob(['worker']));"
        "read(mine).then(function(own){read(e.data).then(function(t){postMessage({mine:mine,read:own+'|'+t})})})}"),
        "workers blob: the data: worker's script is landed");
    check(workers_blob_settle(),"workers blob: the data: worker comes to rest");
    check(probe_text_is("out","worker|TypeError|TypeError"),
          "workers blob: a data: worker finds its own URL alone, and its page does not find it");
    workers_page_drop();
}

/* The window's leave with a worker mid-loop and one whose script never
 * came: both end, every thread is joined, nothing is left. */
static void workers_leave_case(void) {
    workers_page("<p id=out>before</p><script>new Worker('loop.js');new Worker('never.js')</script>");
    check(script_land("/loop.js","for(;;){}"),"workers: the looping script is landed");
    for(int i=0;i<2000 && yonder_workers_counts(s_workers).live==0;i++) { workers_turn(); link_nap(); }
    check(yonder_workers_counts(s_workers).live==1,"workers: the looping worker has its thread");
    workers_page_drop();
}

/* A missing script: the Worker's plain error event, and the FAILED line. */
static void workers_missing_case(void) {
    workers_page("<p id=out>before</p><script>var w=new Worker('gone.js');"
        "w.onerror=function(e){document.getElementById('out').textContent=e.type+' '+(e instanceof ErrorEvent)}</script>");
    check(script_land("/gone.js",NULL),"workers: the missing script's fetch fails");
    check(workers_settle(),"workers: the failed fetch comes to rest");
    check(probe_text_is("out","error false"),"workers: a script that never came fires a plain error");
    check(javascript_record_has("FAILED worker https://fixture.test/gone.js: its script could not be fetched"),
        "workers: and the record says why");
    workers_page_drop();
}

/* close() with a timer due: the task that closed finishes, and nothing
 * queued runs after it, so the page hears no message and no error. The
 * worker waits on performance.now(), yonder's clock, which its own reads
 * move here (s_worker_reads_move; Date's is the harness's fixed wall
 * clock). */
static void workers_close_case(void) {
    workers_page("<p id=out>quiet</p><script>var w=new Worker('close.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent='message '+e.data};"
        "w.onerror=function(e){document.getElementById('out').textContent='error '+e.message};"
        "w.postMessage('go')</script>");
    check(script_land("/close.js","onmessage=function(){setTimeout(function(){postMessage('late');throw 'late'},1);"
        "var start=performance.now();while(performance.now()-start<100);close()}"),"workers: the closing script is landed");
    check(workers_settle(),"workers: the closed worker comes to rest");
    check(probe_text_is("out","quiet"),"workers: a closed worker's pending timer never runs");
    check(!javascript_record_has("FAILED worker"),"workers: and its close is no failure");
    workers_page_drop();
}

/* A frame's departure ends the workers its document made (the binding's
 * owner_gone) and leaves its parent's running: the page's worker answers
 * after the frame has gone. A frame has a document only with the frames
 * switch on. The frame's worker is named by a relative address, which an
 * about:blank frame resolves against its parent's base. */
static void workers_frame_case(void) {
    if(!s_frames_switch) return;
    workers_page("<p id=out>before</p><iframe id=a></iframe><script>var w=new Worker('page.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    frames_scripts_settle();
    check(frames_js("var d=document.getElementById('a').contentDocument,s=d.createElement('script');"
                    "s.text=\"window.fw=new Worker('frame.js')\";(d.body||d.documentElement).appendChild(s)"),
        "workers frame: the frame's document makes a worker");
    check(nscript_jobs==2,"workers frame: each worker asks for its script");
    check(script_land("/page.js","onmessage=function(e){postMessage('page:'+e.data)}"),
        "workers frame: the page's worker's script is landed");
    check(script_land("/frame.js","for(;;){}"),"workers frame: the frame's worker's script is landed");
    for(int i=0;i<2000 && yonder_workers_counts(s_workers).live<2;i++) { workers_turn(); link_nap(); }
    check(yonder_workers_counts(s_workers).live==2,"workers frame: both workers have their threads");
    check(frames_js("document.getElementById('a').remove()"),"workers frame: the page removes the frame");
    frames_scripts_settle();
    check(frames_of(&g.page,"a")==NULL,"workers frame: the frame departs");
    check(frames_js("w.postMessage('after')"),"workers frame: the page posts to its own worker");
    check(workers_settle(),"workers frame: the workers come to rest");
    yonder_workers_counts_t n=yonder_workers_counts(s_workers);
    check(n.live==1 && n.ended==1,"workers frame: the frame's worker ended with it, the page's runs on");
    check(probe_text_is("out","page:after"),"workers frame: the page's worker answers after the frame has gone");
    workers_page_drop();
}

/* The window's turns until a worker's request ending with `tail` is out,
 * then that request run for real against the fake network and reaped
 * (request_land). A worker asks from its own thread, so the request
 * arrives at some turn: false when it never did. */
static bool workers_request_land(const char *tail) {
    for(int i=0;i<200000;i++) {
        windows_turn(); workers_turn();
        if(request_land(tail)) return true;
        link_nap();
    }
    return false;
}

/* The same for a worker's importScripts, landed as a script's fetch is. */
static bool workers_import_land(const char *tail, const char *source) {
    for(int i=0;i<200000;i++) {
        windows_turn(); workers_turn();
        if(script_land(tail,source)) return true;
        link_nap();
    }
    return false;
}

/* The serial a pending script job whose address ends with `tail` carries
 * back (job->page); 0 for none. */
static uint64_t script_job_serial(const char *tail) {
    for(int i=0;i<nscript_jobs;i++) {
        const char *url=script_jobs[i].job->url;
        size_t n=strlen(url), t=strlen(tail);
        if(n>=t && strcmp(url+n-t,tail)==0) return script_jobs[i].job->page;
    }
    return 0;
}

/* A worker a frame's document made is that frame's window's: its script's
 * job carries the frame's window serial, which finds the frame's host and
 * not the page's, and its answer is a task of the frame's, heard by the
 * frame's handler and never by the page's, though both have a worker of
 * their own (the page's answers too, to the page). With the frames switch
 * on, as above. */
static void workers_frame_owner_case(void) {
    if(!s_frames_switch) return;
    workers_page("<p id=out>before</p><p id=f>none</p><iframe id=a></iframe><script>var w=new Worker('page.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent='page heard '+e.data}</script>");
    frames_scripts_settle();
    check(frames_js("var d=document.getElementById('a').contentDocument,s=d.createElement('script');"
                    "s.text=\"window.fw=new Worker('https://fixture.test/owner.js');"
                    "fw.onmessage=function(e){window.got=e.data}\";(d.body||d.documentElement).appendChild(s)"),
        "workers frame owner: the frame's document makes a worker");
    Page *frame=frames_of(&g.page,"a");
    yonder_scripts_t *frame_host=frame!=NULL ? page_host(frame) : NULL;
    uint64_t serial=script_job_serial("/owner.js");
    check(frame_host!=NULL && serial!=0 && serial==yonder_scripts_window_serial(frame_host) &&
          serial!=yonder_scripts_window_serial(g.page.scripts),
        "workers frame owner: the frame's worker's script job carries the frame's window serial");
    check(serial!=0 && scripts_for_window(serial)==frame_host,
        "workers frame owner: that serial finds the frame's host");
    check(script_land("/page.js","postMessage('from the page worker')"),
        "workers frame owner: the page's worker's script is landed");
    char hints[96];
    fake_fetch_reset();
    fake_answer("GET","https://fixture.test/owned",200,"Content-Type: text/plain\r\n","x");
    check(script_land("/owner.js","fetch('/owned').then(function(){postMessage('from the frame worker')})"),
        "workers frame owner: the frame's worker's script is landed");
    check(workers_request_land("/owned") && nfake_requests==1 &&
          fake_field(0,"sec-ch-ua",hints,sizeof(hints))[0]=='\0',
        "workers frame owner: the frame's worker's request has no client hints");
    check(workers_settle(),"workers frame owner: the workers come to rest");
    check(frames_js("var g=document.getElementById('a').contentWindow.got;"
                    "document.getElementById('f').textContent=g===undefined?'nothing':g"),
        "workers frame owner: the page reads what the frame heard");
    check(probe_text_is("f","from the frame worker"),"workers frame owner: the frame's handler hears its own worker");
    check(probe_text_is("out","page heard from the page worker"),
        "workers frame owner: the page's handler hears its own worker and not the frame's");
    workers_page_drop();
    fake_fetch_reset();
}

/* A worker's fetch(), end to end: the real fetch job against the fake
 * network, from the worker's origin with its address as the referrer, its
 * body streamed to the worker, and the request on its owner's record. */
static void workers_fetch_case(void) {
    fake_fetch_reset();
    fake_answer("GET","https://fixture.test/data.txt",200,"Content-Type: text/plain\r\n","from the wire");
    workers_page("<p id=out>before</p><script>var w=new Worker('fetcher.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    check(script_land("/fetcher.js","fetch('data.txt').then(function(r){return r.text().then(function(t){"
        "postMessage(r.status+' '+r.url+' '+t)})},function(e){postMessage('failed '+e)})"),
        "workers fetch: the fetching script is landed");
    check(workers_request_land("/data.txt"),"workers fetch: the worker's request reaches the pool and runs");
    check(workers_settle(),"workers fetch: the answer comes to rest");
    check(probe_text_is("out","200 https://fixture.test/data.txt from the wire"),
        "workers fetch: the worker reads the answer and its body");
    char referer[96], hints[96];
    check(nfake_requests==1 && fake_field(0,"sec-ch-ua",hints,sizeof(hints))[0]=='\0',
        "workers fetch: it carries no client hints");
    check(nfake_requests==1 && strcmp(fake_field(0,"Referer",referer,sizeof(referer)),"https://fixture.test/fetcher.js")==0,
        "workers fetch: its referrer is the worker's address");
    check(javascript_record_has("request GET https://fixture.test/data.txt (worker): 200 basic"),
        "workers fetch: the owner's record has the request's line, marked the worker's");
    workers_page_drop();
    fake_fetch_reset();
}

/* Whose client hints go (WORKERS.md § Fetch): the page's fetch, a module
 * it imports and that module's own import have the agent's while its worker
 * lives, and its fetch after the worker is terminated; the worker's fetch
 * and its XMLHttpRequests, asynchronous and synchronous, have none. */
static void workers_hints_case(void) {
    char hints[96];
    fake_fetch_reset();
    fake_answer("GET","https://fixture.test/hints",200,"Content-Type: text/plain\r\n","x");
    fake_answer("GET","https://fixture.test/mod.js",200,"Content-Type: text/javascript\r\n","import './dep.js';");
    fake_answer("GET","https://fixture.test/dep.js",200,"Content-Type: text/javascript\r\n","0");
    workers_page("<p id=out>before</p><script>var w=new Worker('asker.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data};"
        "fetch('hints');import('/mod.js')</script>");
    /* import() is fetched inside its task (module_dynamic_case). */
    check(nfake_requests==2 && strstr(fake_requests[0].url,"/mod.js")!=NULL && strstr(fake_requests[1].url,"/dep.js")!=NULL,
        "workers hints: the page's modules are fetched");
    check(workers_request_land("/hints"),"workers hints: the page's request runs");
    check(script_land("/asker.js","onmessage=function(){fetch('hints').then(function(){"
        "var a=new XMLHttpRequest();a.open('GET','hints');a.onload=function(){"
        "var x=new XMLHttpRequest();x.open('GET','hints',false);x.send();postMessage('asked '+a.status+' '+x.status)};"
        "a.send()})}"),
        "workers hints: the asking script is landed");
    check(frames_js("w.postMessage(0)"),"workers hints: the page tells it to ask");
    check(workers_request_land("/hints"),"workers hints: the worker's fetch runs");
    check(workers_request_land("/hints"),"workers hints: and its asynchronous XMLHttpRequest");
    check(workers_request_land("/hints"),"workers hints: and its synchronous one");
    check(workers_settle() && probe_text_is("out","asked 200 200"),"workers hints: the worker has asked");
    check(frames_js("w.terminate();fetch('hints')") && workers_request_land("/hints"),
        "workers hints: the page asks again, its worker terminated");
    check(nfake_requests==7,"workers hints: seven requests went");
    for(int i=0;i<7 && i<nfake_requests;i++) {
        bool page=i<3 || i==6;
        check(strcmp(fake_field(i,"sec-ch-ua",hints,sizeof(hints)),page ? "\"Window\";v=\"1\"" : "")==0,
            page ? "workers hints: the page's request has the hints" : "workers hints: the worker's has none");
    }
    check(workers_settle(),"workers hints: the page comes to rest");
    workers_page_drop();
    fake_fetch_reset();

    /* With the modern switch off a page has no Worker to ask through. */
    probe_modern_off=true;
    workers_page("<p id=out>before</p><script>document.getElementById('out').textContent=typeof Worker</script>");
    probe_modern_off=false;
    check(probe_text_is("out","undefined") && nscript_jobs==0,"workers hints: no Worker with the modern switch off");
    workers_page_drop();
}

/* A worker's synchronous XMLHttpRequest: its task waits on its own thread
 * while the window runs the request, and goes on with the answer. */
static void workers_sync_case(void) {
    fake_fetch_reset();
    fake_answer("GET","https://fixture.test/sync.txt",200,"Content-Type: text/plain\r\n","synchronous");
    workers_page("<p id=out>before</p><script>var w=new Worker('sync.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    check(script_land("/sync.js","var x=new XMLHttpRequest();x.open('GET','sync.txt',false);x.send();"
        "postMessage(x.status+' '+x.responseText)"),"workers sync: the script is landed");
    check(workers_request_land("/sync.txt"),"workers sync: the waiting worker's request runs");
    check(workers_settle(),"workers sync: the worker comes to rest");
    check(probe_text_is("out","200 synchronous"),"workers sync: the task goes on with the answer");
    workers_page_drop();
    fake_fetch_reset();
}

/* importScripts: the script fetched as a worker's script is, run in the
 * worker's global before the next line; one that fails is NetworkError. */
static void workers_import_case(void) {
    workers_page("<p id=out>before</p><script>var w=new Worker('importer.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    check(nscript_jobs==1 && !script_jobs[0].job->hooks.metadata.from_worker &&
          script_jobs[0].job->hooks.metadata.dest==WAY_DEST_WORKER,
        "workers import: the worker's own script is the page's request, for a worker");
    check(script_land("/importer.js","importScripts('lib.js');var said=libValue;"
        "try{importScripts('gone.js')}catch(e){said+=' '+e.name}postMessage(said)"),
        "workers import: the importing script is landed");
    /* The import's own metadata says a worker asks, which is what keeps the
     * client hints off it; the worker's script's request is its owner's. */
    bool asks=false;
    for(int i=0;i<200000 && nscript_jobs==0;i++) { windows_turn(); workers_turn(); link_nap(); }
    if(nscript_jobs==1) asks=script_jobs[0].job->hooks.metadata.from_worker;
    check(asks,"workers import: the import's request says a worker asks");
    check(workers_import_land("/lib.js","var libValue='from lib'"),"workers import: the import is fetched");
    check(workers_import_land("/gone.js",NULL),"workers import: the failing import is fetched");
    check(workers_settle(),"workers import: the worker comes to rest");
    check(probe_text_is("out","from lib NetworkError"),"workers import: the script ran, and the missing one threw");
    workers_page_drop();

    /* A blob: import of a URL the worker named: taken from the page's store
     * as the worker's origin, so its job carries the entry. */
    workers_page("<p id=out>before</p><script>var w=new Worker('blobber.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    check(script_land("/blobber.js","var u=URL.createObjectURL(new Blob([\"var libValue='from a blob'\"]));"
        "try{importScripts(u);postMessage(libValue)}catch(e){postMessage(e.name)}"),
        "workers import: the script importing its own blob: URL is landed");
    bool carried=false;
    for(int i=0;i<200000 && nscript_jobs==0;i++) { windows_turn(); workers_turn(); link_nap(); }
    for(int i=0;i<nscript_jobs;i++)
        if(strncmp(script_jobs[i].job->url,"blob:",5)==0) carried=script_jobs[i].job->blob!=NULL;
    check(carried,"workers import: the blob: import's job carries the worker's entry");
    check(workers_import_land("","var libValue='from a blob'"),"workers import: the blob: import is landed");
    check(workers_settle(),"workers import: the blob importer comes to rest");
    check(probe_text_is("out","from a blob"),"workers import: the blob's script ran in the worker");
    workers_page_drop();
}

/* A MessagePort to a worker and one back, through yonder's own loop
 * (WORKERS.md § W3, as built): the message waiting behind the page's port
 * goes with it and is answered on the worker's end; a port the worker
 * made is answered by the page; terminate() with both live, then a post
 * on the page's port, throws nothing; and the worker's record line counts
 * its lanes and records. */
static void workers_port_case(void) {
    workers_page("<p id=out>before</p><p id=back>none</p><p id=after>none</p><script>var w=new Worker('port.js');"
        "var c=new MessageChannel();"
        "c.port1.onmessage=function(e){document.getElementById('out').textContent=e.data};"
        "c.port1.postMessage('waiting');"
        "w.postMessage('take',[c.port2]);"
        "w.onmessage=function(e){var p=e.ports[0];"
        "p.onmessage=function(m){document.getElementById('back').textContent=m.data;w.terminate();"
        "try{c.port1.postMessage('late');document.getElementById('after').textContent='quiet'}"
        "catch(x){document.getElementById('after').textContent='threw '+x.name}};"
        "p.postMessage('to worker')}</script>");
    check(script_land("/port.js","onmessage=function(e){var p=e.ports[0];"
        "p.onmessage=function(m){p.postMessage('heard '+m.data);var c=new MessageChannel();"
        "c.port1.onmessage=function(x){c.port1.postMessage('worker got '+x.data)};postMessage('mine',[c.port2])}}"),
        "workers port: the worker's script is landed");
    check(workers_settle(),"workers port: the ports come to rest");
    check(probe_text_is("out","heard waiting"),"workers port: the waiting message reached the worker's end, which answered");
    check(probe_text_is("back","worker got to worker"),"workers port: the page answered the worker's port, and heard back");
    check(probe_text_is("after","quiet"),"workers port: a post on a port paired with a terminated worker throws nothing");
    check(javascript_record_has("ports: 2 lanes given, records 2 to the worker and 2 to the page, closes 0 and 0, dropped 0 and 0"),
        "workers port: the worker's record line counts its lanes and records");
    workers_page_drop();
}

/* `code` run in the page, no turn taken; and then the page's worker come to
 * rest with all it sends on its inbox. */
static bool workers_order_js(const char *code) {
    char address[512];
    snprintf(address,sizeof(address),"javascript:void(function(){%s}())",code);
    os64_js_outcome_t out;
    return yonder_scripts_address(g.page.scripts,address,NULL) && yonder_scripts_step(g.page.scripts,&out);
}
static bool workers_order_asked(const char *code) {
    if(!workers_order_js(code)) return false;
    uint64_t number=UINT64_MAX;
    for(int i=0;i<20000;i++) {
        (void)yonder_workers_next(s_workers,yonder_scripts_binding(g.page.scripts),&number);
        if(number!=UINT64_MAX && yonder_workers_state(s_workers,now_ms)!=YONDER_WORKERS_RUNNING) return true;
        link_nap();
    }
    return false;
}

/* THE ORDER OF QUEUED TASKS in a worker, and between a worker's messages and
 * its page's timers. */
static void workers_order_case(void) {
    /* Chrome 159's rows (tools/tt_captures/chrome_hand_order.txt), each begun
     * in a port's task: T a timer, P a port's message, busy the clock moved.
     * Then a port that posts to itself without end, which its timers stop. */
    workers_page("<p id=out>before</p><script>var w=new Worker('order.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    check(script_land("/order.js",
        "var log=[],said=[],n=0;function T(m,ms){setTimeout(function(){log.push(m)},ms)}"
        "function P(m){task(function(){log.push(m)})}"
        "function task(f){var c=new MessageChannel();c.port1.onmessage=f;c.port2.postMessage(0)}"
        "function busy(){var s=performance.now();while(performance.now()-s<6);}"
        "var rows=[function(){T('t',0);P('m')},function(){P('m');T('t',0)},function(){T('t',0);busy();P('m')},"
        "function(){T('one',1);busy();P('m')},function(){T('one',1);busy();T('t',0)},"
        "function(){T('four',4);T('one',1)}];"
        "function next(){if(!rows.length)return endless();rows.shift()();"
        "setTimeout(function(){said.push(log.join(''));log=[];task(next)},60)}"
        "function endless(){var c=new MessageChannel(),on=true;"
        "c.port1.onmessage=function(){n++;if(on&&n<20000)c.port2.postMessage(0)};c.port2.postMessage(0);"
        "setTimeout(function(){log.push('t')},0);"
        "setTimeout(function(){on=false;said.push(log.join(''),n<20000&&n>1?'stopped':'n '+n);"
        "postMessage(said.join())},4)}"
        "task(next)"),"workers order: the worker's script is landed");
    /* The worker rests until its next timer: the clock is moved past it. */
    bool rest=true;
    for(int i=0;i<20 && rest && probe_text_is("out","before");i++) {
        rest=workers_settle();
        __atomic_fetch_add(&now_ms,70,__ATOMIC_RELAXED);
    }
    check(rest && workers_settle(),"workers order: the worker comes to rest");
    if(!probe_text_is("out","tm,mt,tm,mone,tone,onefour,t,stopped")) fprintf(stderr,"workers order: the page says %s\n",window_text("out"));
    check(probe_text_is("out","tm,mt,tm,mone,tone,onefour,t,stopped"),
        "workers order: its messages and timers run as they were queued, and messages without end hold no timer");
    workers_page_drop();

    /* A worker posting as fast as it can from its own thread while the page
     * sets a timer in each one's task: the messages in the order sent, the
     * timers in the order set. */
    workers_page("<p id=out>before</p><script>var heard=[],ran=[],w=new Worker('flood.js'),order=true;"
        "function say(){if(heard.length==400&&ran.length==400)document.getElementById('out').textContent="
        "order?'in order':'out of order'}"
        "w.onmessage=function(e){order=order&&e.data===heard.length;heard.push(e.data);var i=heard.length-1;"
        "setTimeout(function(){order=order&&i===ran.length;ran.push(i);say()},0);say()};"
        "w.postMessage('go')</script>");
    check(script_land("/flood.js","onmessage=function(){for(var i=0;i<400;i++)postMessage(i)}"),
        "workers order: the flooding script is landed");
    check(workers_settle(),"workers order: the flood comes to rest");
    check(probe_text_is("out","in order"),
        "workers order: a worker's messages and the timers each one sets run in the order they were queued");
    workers_page_drop();

    /* What a worker sent first runs before a zero timer the page sets
     * after, in the clock's same reading; and the timer set first before
     * what it sends after. The page waits, with no turn, for the worker. */
    workers_page("<p id=out>before</p><script>var log=[],w=new Worker('one.js');"
        "function note(n){log.push(n);document.getElementById('out').textContent=log.join('|')}"
        "w.onmessage=function(e){note(e.data)};w.postMessage(1)</script>");
    check(script_land("/one.js","onmessage=function(e){postMessage('w'+e.data)}"),"workers order: the answering script is landed");
    uint64_t number=UINT64_MAX;
    for(int i=0;i<20000 && number==UINT64_MAX;i++) {
        workers_turn();
        (void)yonder_workers_next(s_workers,yonder_scripts_binding(g.page.scripts),&number);
        link_nap();
    }
    check(number!=UINT64_MAX && yonder_scripts_address(g.page.scripts,"javascript:void(setTimeout(function(){note('t1')},0))",NULL) &&
          yonder_scripts_step(g.page.scripts,&(os64_js_outcome_t){0}),"workers order: a timer set once the worker's message is there");
    check(workers_settle() && probe_text_is("out","w1|t1"),"workers order: the message first, then the timer");
    check(yonder_scripts_address(g.page.scripts,"javascript:void(setTimeout(function(){note('t2')},0),w.postMessage(2))",NULL) &&
          yonder_scripts_step(g.page.scripts,&(os64_js_outcome_t){0}),"workers order: a timer set before the worker is asked");
    number=UINT64_MAX;
    for(int i=0;i<20000 && number==UINT64_MAX;i++) {
        (void)yonder_workers_next(s_workers,yonder_scripts_binding(g.page.scripts),&number);
        link_nap();
    }
    check(workers_settle() && probe_text_is("out","w1|t1|t2|w2"),"workers order: the timer first, then the message");
    workers_page_drop();

    /* A record on a port's lane is no task: the message sent behind it is
     * judged by its own number still, and is not left behind when the turn
     * ends. `all` waits, with no turn, for everything the worker sends. */
    workers_page("<p id=out>before</p><script>var log=[],w=new Worker('lane.js'),c=new MessageChannel();"
        "function note(n){log.push(n);document.getElementById('out').textContent=log.join('|')}"
        "c.port1.onmessage=function(e){note(e.data)};w.onmessage=function(e){note(e.data)};"
        "w.postMessage('port',[c.port2])</script>");
    check(script_land("/lane.js","var p;onmessage=function(e){if(e.ports.length)p=e.ports[0];"
        "else if(e.data=='both'){p.postMessage('p1');postMessage('m1')}"
        "else if(e.data=='plain')postMessage('m2');"
        "else if(e.data=='many')for(var i=0;i<40;i++)postMessage(i);"
        "else{p.close();postMessage('m3')}}") && workers_settle(),"workers order: the worker has its port");
    check(workers_order_asked("w.postMessage('both')") && workers_order_js("setTimeout(function(){note('t')},0)"),
          "workers order: a record and a message are there, then a timer is set");
    check(workers_settle() && probe_text_is("out","m1|t|p1"),"workers order: the message before the timer, though a record was before it");
    /* Its own message that no origin matches, the worker's, then one on a
     * port of its own. */
    check(workers_order_asked("postMessage('x','http://other.test');w.postMessage('plain')") &&
          workers_order_js("var o=new MessageChannel();o.port1.onmessage=function(){note('own')};o.port2.postMessage(0)"),
          "workers order: a message nobody hears, the worker's, then a port's");
    check(workers_settle() && probe_text_is("out","m1|t|p1|m2|own"),
          "workers order: past the one nobody hears, the worker's is first");
    /* More than a turn asks for, and nobody to hear: the loop is told to
     * come back while some are left, and not after. */
    check(workers_order_asked("w.onmessage=null;w.postMessage('many')"),"workers order: messages nobody hears are there");
    int passes=0;
    while(passes<8 && script_followup(script_turn(),false)) passes++;
    check(passes==40/QUEUED_ASKS,"workers order: a turn that stops asking has the loop come back for the rest");
    uint64_t left;
    (void)yonder_workers_next(s_workers,yonder_scripts_binding(g.page.scripts),&left);
    check(left==UINT64_MAX && workers_order_js("w.onmessage=function(e){note(e.data)}"),"workers order: and none is left");
    check(workers_order_asked("w.postMessage('close')"),"workers order: a port's close and a message are there");
    (void)script_turn();
    check(probe_text_is("out","m1|t|p1|m2|own|m3"),"workers order: the turn that takes the close runs the message behind it");
    check(workers_settle(),"workers order: the lanes come to rest");
    workers_page_drop();

    /* In the worker: a message for a port closed since, which runs no task,
     * then what the page sends while an import holds the worker, then the
     * worker's zero timer. */
    workers_page("<p id=out>before</p><script>var log=[],w=new Worker('gone.js');"
        "w.onmessage=function(e){log.push(e.data);document.getElementById('out').textContent=log.join('|')};"
        "w.postMessage('go')</script>");
    check(script_land("/gone.js","onmessage=function(e){if(e.data!='go')return postMessage(e.data);"
        "var c=new MessageChannel();c.port1.onmessage=function(){postMessage('closed')};c.port2.postMessage(0);c.port1.close();"
        "importScripts('held.js');setTimeout(function(){postMessage('timer')},0)}"),"workers order: the holding script is landed");
    bool held=false;
    for(int i=0;i<200000 && !held;i++) { windows_turn(); workers_turn(); held=nscript_jobs!=0; link_nap(); }
    check(held && workers_order_js("w.postMessage('page')") && workers_import_land("/held.js","0"),
          "workers order: the page's message is sent while the import holds the worker");
    check(workers_settle() && probe_text_is("out","page|timer"),
          "workers order: past a closed port's message, the page's is before the timer set after it");
    workers_page_drop();
}

static void worker_page_cases(void) {
    workers_order_case();
    workers_close_case();
    workers_echo_case();
    workers_error_case();
    workers_terminate_case();
    workers_frame_case();
    workers_frame_owner_case();
    workers_bound_case();
    workers_blob_case();
    workers_blob_owner_case();
    workers_missing_case();
    workers_leave_case();
    workers_fetch_case();
    workers_hints_case();
    workers_sync_case();
    workers_import_case();
    workers_port_case();
}
