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
 * switch on. The frame's worker is named by its whole address: an
 * about:blank frame's scripts resolve against "about:blank" (DEBTS.md). */
static void workers_frame_case(void) {
    if(!s_frames_switch) return;
    workers_page("<p id=out>before</p><iframe id=a></iframe><script>var w=new Worker('page.js');"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    frames_scripts_settle();
    check(frames_js("var d=document.getElementById('a').contentDocument,s=d.createElement('script');"
                    "s.text=\"window.fw=new Worker('https://fixture.test/frame.js')\";(d.body||d.documentElement).appendChild(s)"),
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

static void worker_page_cases(void) {
    workers_close_case();
    workers_echo_case();
    workers_error_case();
    workers_terminate_case();
    workers_frame_case();
    workers_bound_case();
    workers_blob_case();
    workers_missing_case();
    workers_leave_case();
}
