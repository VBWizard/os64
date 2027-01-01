/* A SHEET STILL ON ITS WAY WHEN ITS PAGE'S TABLE IS REPLACED (sheet_claim,
 * sheets_take_over): the new table waits for the job that is out, and its
 * answer is the new entry's. `sheet_submits` counts every sheet job sent;
 * the pages are test_yonder_sheets_together.inc's. */

/* A script's change, which replaces the shown page's table. */
static bool handed_rebuild(int px) {
    char code[128];
    uint64_t serial=g.page.serial;
    snprintf(code,sizeof(code),"document.getElementById('c4').style.width='%dpx'",px);
    return frames_js(code) && g.page.serial!=serial && rules_w("c4")==px;
}
/* The shown table's entry for link `id`. */
static Sheet *handed_entry(const char *id) {
    int32_t e=sheet_of(&g.page,probe_id(id));
    return e>=0 ? g.page.sheets[e] : NULL;
}
#define HANDED_LOADS "window.loads='';came=i=>{loads+=i}"

static void handed_links(void) {
    /* Two rebuilds while two sheets are out: the same two jobs. */
    together_page(TOGETHER_FIVE,2);
    unsigned submits=sheet_submits;
    check(frames_js(HANDED_LOADS),"handed: the page listens");
    Sheet *one=handed_entry("l0");
    os64_work_id_t id=one!=NULL ? one->id : 0;
    check(id!=0 && handed_rebuild(50) && handed_rebuild(51),"handed: a script's changes replace the table twice");
    one=handed_entry("l0");
    check(sheet_submits==submits && nsheet_jobs==2 && one!=NULL && one->waiting && one->id==id && one->takes==0,
          "handed: nothing is asked for again, and the new table waits for the same job");
    check(together_land(0) && together_land(1),"handed: both come");
    (void)together_passes(20);
    check(together_applied(0,2) && nsheet_jobs==0 && together_said("loads","01"),
          "handed: both are laid in, each load told once");
    together_drop();

    /* A read inside the task that changed the page measures it first. */
    together_page(TOGETHER_FIVE,2);
    submits=sheet_submits;
    check(frames_js("window.v=0;document.getElementById('c4').style.width='52px';v=document.getElementById('c4').offsetWidth") &&
          sheet_submits==submits && nsheet_jobs==2,"handed: a measurement claims nothing and asks nothing");
    check(together_land(0) && together_land(1),"handed: both come after it");
    (void)together_passes(20);
    check(together_applied(0,2) && together_said("v","52"),"handed: and are laid in");
    together_drop();

    /* No memory for the staged layout: the page keeps its table and jobs. */
    together_page(TOGETHER_FIVE,2);
    submits=sheet_submits;
    uint64_t serial=g.page.serial;
    geometry_refuse_layout=true;
    (void)frames_js("document.getElementById('c4').style.width='53px'");
    check(g.page.serial==serial && g.page.rendered_version!=os64_html_version(page_doc(&g.page)),
          "handed: a rebuild with no memory is refused");
    check(sheet_submits==submits && nsheet_jobs==2,"handed: and leaves both on their way");
    geometry_refuse_layout=false;
    one=handed_entry("l1");
    check(one!=NULL && one->waiting && one->id!=0,"handed: still the shown table's");
    check(together_land(0) && together_land(1),"handed: both come after the refusal");
    (void)together_passes(20);
    check(together_applied(0,2) && rules_w("c4")==53,"handed: and the next layout has them and the change");
    together_drop();

    /* A link taken out, sent to another address, or off and on again. */
    together_page(TOGETHER_FIVE,2);
    submits=sheet_submits;
    check(frames_js(HANDED_LOADS ";document.getElementById('l0').remove();document.getElementById('l1').href='/3.css'") &&
          sheet_submits==submits+1 && nsheet_jobs==1 && sheet_out("/3.css"),
          "handed: a link gone and an address left are cancelled, the new address asked for");
    check(together_land(3),"handed: the new address comes");
    (void)together_passes(20);
    check(rules_w("c3")==103 && together_said("loads","1"),"handed: and its link alone is told");
    together_drop();
    together_page(TOGETHER_FIVE,1);
    submits=sheet_submits;
    check(frames_js(HANDED_LOADS ";var l=document.getElementById('l0');l.disabled=true;l.disabled=false") &&
          handed_rebuild(54) && sheet_submits==submits+1 && nsheet_jobs==1,
          "handed: a link turned off and on is asked for again, once");
    check(together_land(0),"handed: its answer comes");
    (void)together_passes(20);
    check(together_applied(0,1) && together_said("loads","0"),"handed: and its load is told once");
    together_drop();
}

static void handed_answers(void) {
    /* Two links to one address: each its own answer and its own load, in
     * order, with both out at the rebuild, and with the first one's in. */
    for (int between=0;between<2;between++) {
        together_page(TOGETHER_FIVE,0);
        unsigned submits=sheet_submits;
        check(frames_js("window.loads='';for(let i=0;i<2;i++){let l=document.createElement('link');l.rel='stylesheet';"
                        "l.href='/same.css';l.onload=()=>{loads+=i};document.head.append(l)}") &&
              sheet_submits==submits+2 && nsheet_jobs==2,"handed (one address): each link asks");
        if (!between) check(handed_rebuild(60),"handed (one address): the table is replaced with both out");
        check(sheet_land("/same.css","#c0{width:100px}"),"handed (one address): one answer comes");
        (void)together_passes(20);
        check(rules_w("c0")==100 && rules_w("c1")==10,"handed (one address): it is one link's");
        if (between) check(handed_rebuild(60),"handed (one address): the table is replaced between the two");
        check(sheet_submits==submits+2 && nsheet_jobs==1 && rules_w("c1")==10,
              "handed (one address): the other link still waits for its own");
        check(sheet_land("/same.css","#c1{width:101px}"),"handed (one address): the other comes");
        (void)together_passes(20);
        check(rules_w("c0")==100 && rules_w("c1")==101 && nsheet_jobs==0 && together_said("loads","01"),
              "handed (one address): both are laid in, each load told once and in order");
        together_drop();
    }

    /* An @import still out under a sheet that is in. */
    together_page(TOGETHER_FIVE,1);
    unsigned submits=sheet_submits;
    check(sheet_land("/0.css","@import url(/i.css);#c0{width:100px}") && sheet_out("/i.css") && sheet_submits==submits+1,
          "handed (import): a sheet comes and its import is asked for");
    check(handed_rebuild(61) && sheet_submits==submits+1 && nsheet_jobs==1,"handed (import): a rebuild asks for it no more");
    check(sheet_land("/i.css","#c1{width:101px}"),"handed (import): it comes");
    (void)together_passes(20);
    check(together_applied(0,2),"handed (import): and is laid in with its importer");
    together_drop();

    /* Two imports of one address, both out: a job each. */
    together_page(TOGETHER_FIVE,1);
    check(sheet_land("/0.css","@import url(/i.css);@import url(/i.css) screen;#c0{width:100px}") && nsheet_jobs==2,
          "handed (imports): a sheet's two imports of one address are asked for");
    submits=sheet_submits;
    check(handed_rebuild(65) && sheet_submits==submits && nsheet_jobs==2,"handed (imports): each keeps its job");
    check(sheet_land("/i.css","#c1{width:101px}") && sheet_land("/i.css","#c2{width:102px}"),"handed (imports): both come");
    (void)together_passes(20);
    check(together_applied(0,3) && nsheet_jobs==0,"handed (imports): and both are laid in");
    together_drop();

    /* The first of two links to one address goes: its job goes, and the
     * other's is the one it had. A link whose request changes asks anew. */
    together_page(TOGETHER_FIVE,2);
    check(frames_js("document.getElementById('l0').href='/1.css'") && nsheet_jobs==2,"handed (neighbour): two links to one address");
    Sheet *kept=handed_entry("l1");
    os64_work_id_t id=kept!=NULL ? kept->id : 0;
    check(frames_js("document.getElementById('l0').remove()") && nsheet_jobs==1 && (kept=handed_entry("l1"))!=NULL &&
          id!=0 && kept->id==id,"handed (neighbour): the link that stays waits for its own job");
    submits=sheet_submits;
    check(frames_js("document.getElementById('l1').crossOrigin='anonymous'") && nsheet_jobs==1 && sheet_submits==submits+1,
          "handed (policy): a link asked for another way is sent for again");
    together_drop();

    /* A failure is said and told once, by the new entry. */
    together_page(TOGETHER_FIVE,1);
    check(frames_js("window.said='';var l=document.getElementById('l0');l.onload=()=>{said+='load '};l.onerror=()=>{said+='error '}") &&
          handed_rebuild(62) && sheet_land("/0.css",NULL),"handed (failure): the answer after a rebuild is a failure");
    (void)together_passes(20);
    check(frames_record_count("FAILED sheet: ")==1 && frames_record_times("FAILED sheet: ")==1 && together_said("said","error "),
          "handed (failure): one line on the record and one error");
    together_drop();

    /* A wait a script gave up on is given up on in the new table, and a
     * page left after a rebuild lets its jobs go. */
    together_page(TOGETHER_FIVE,2);
    Sheet *late=handed_entry("l0");
    if (late!=NULL && late->holds) { late->lapsed=true; late->holds=false; g.page.sheets_waiting--; }
    int32_t waiting=g.page.sheets_waiting;
    check(handed_rebuild(63),"handed (lapsed): the table is replaced");
    late=handed_entry("l0");
    check(late!=NULL && late->waiting && late->lapsed && !late->holds && g.page.sheets_waiting==waiting,
          "handed (lapsed): the request a script gave up on still holds nothing");
    sheets_leave(&g.page);
    check(nsheet_jobs==0,"handed (left): the shown table's jobs are let go");
    together_drop();
}

/* A preload's bytes being read are read again, with nothing asked of the
 * network; a frame's table hands its jobs over as the page's does. */
static void handed_others(void) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/p.css",200,"Content-Type: text/css\r\n","#c0{width:100px}");
    together_page(TOGETHER_FIVE,0);
    check(frames_js("var l=document.createElement('link');l.rel='preload';l.as='style';l.href='/p.css';document.head.append(l)") &&
          style_worker_land("/p.css",true) && nfake_requests==1,"handed (preload): the preload comes");
    check(frames_js("bring(1);document.getElementById('l0').href='/p.css'") && nsheet_jobs==1 &&
          ((yonder_sheet_job_t *)sheet_jobs[0].job)->input_present,"handed (preload): its link reads those bytes");
    check(handed_rebuild(64) && nsheet_jobs==1 && ((yonder_sheet_job_t *)sheet_jobs[0].job)->input_present,
          "handed (preload): after a rebuild it reads them again");
    check(style_worker_land("/p.css",false) && nfake_requests==1,"handed (preload): with nothing asked of the network");
    (void)together_passes(20);
    check(together_applied(0,1),"handed (preload): and is laid in");
    together_drop();
    fake_fetch_reset();

    if (!s_frames_switch) return;
    fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
                "<p id=x>-</p><script>onmessage=function(){var l=document.createElement('link');l.rel='stylesheet';l.href='s.css';"
                "l.onload=l.onerror=function(){x.textContent+='told,'};document.head.append(l)}</script>");
    unsigned submits=sheet_submits;
    frames_load_page("<script></script><iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page",true);
    for (int i=0;i<2;i++) {
        frames_scripts_settle();
        s_frames_owed=true;
        frames_resources();
        (void)frames_lay_all();
        if (i==0) check(frames_js("document.getElementById('a').contentWindow.postMessage('','*')"),"handed (frame): the frame is asked");
    }
    Page *a=frames_of(&g.page,"a");
    uint64_t serial=a!=NULL ? a->serial : 0;
    check(a!=NULL && a->tree!=NULL && sheet_submits==submits+1 && nsheet_jobs==1,"handed (frame): a frame's sheet is out");
    check(frames_js("document.getElementById('a').contentDocument.body.append('more')"),"handed (frame): its document changes");
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->serial!=serial && sheet_submits==submits+1 && nsheet_jobs==1,
          "handed (frame): its table is replaced and the sheet is not asked for again");
    check(sheet_land("s.css","p{color:red}"),"handed (frame): it comes");
    frames_scripts_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && nsheet_jobs==0 && os64_streq(frames_text_in(a,"x"),"-told,"),"handed (frame): and its link is told once");
    frames_load_drop();
    fake_fetch_reset();
}

static void sheets_handed_cases(void) {
    handed_links();
    handed_answers();
    handed_others();
}
