/* THE PAGE TREE (IFRAME.md § The Page tree). These cases make a frame by
 * hand, a Page under a root with a document and a scripts' host of its
 * own (a shape the browser's frames never take: theirs borrow the root's,
 * test_yonder_scripts_host.c's frames_child_cases), and show that every
 * finder, every arrival and every host list reaches it, that a move of its
 * root takes it along, that its root's departure retires the root's
 * scripts and leaves a Page's own host to go with its Page, and that it is
 * freed once, with its root. */

/* A frame of `parent`'s from `html`, filling `frame`: its document, its
 * state and its scripts' host, made with its own serial. */
static Page *tree_frame(Page *parent, const os64_html_node_t *frame, const char *html) {
    Page *child=page_child_new(parent,parent==&g.stream.page ? os64_html_parser_document(g.stream.parser)
                                                         : parent->way.doc,frame);
    if(child==NULL) return NULL;
    page_doc_set(child,parse_file((const uint8_t *)html,strlen(html),true));
    child->state=os64_page_state_create(child->way.doc,0);
    child->scripting=child->modern=true;
    os64_strcopy(child->way.url,sizeof(child->way.url),"http://fixture.test/frame");
    child->scripts=scripts_host(child->way.doc,child->state,child->way.url,false,child->serial,NULL,true,child);
    return child;
}

/* The frame's first inline script run, as its parser's stop would run it. */
static bool tree_frame_run(Page *child) {
    const os64_html_document_t *doc=child->way.doc;
    for(os64_html_node_t *n=doc->document;n;n=(os64_html_node_t *)next_within(n,doc->document))
        if(os64_dom_script_kind(n)==OS64_DOM_SCRIPT_CLASSIC) {
            os64_js_outcome_t out;
            return yonder_scripts_parser_stop(child->scripts,n)==YONDER_STOP_BLOCK &&
                   yonder_scripts_run_blocking(child->scripts,&out);
        }
    return false;
}

/* The window left as page_tree_shown found it: the page and its frames
 * dropped, the storage it made freed. */
static void page_tree_storage_end(void) {
    loop_drop();
    yonder_storage_free(s_storage);
    s_storage=NULL;
}

/* Frames under the page on screen: found, fed, scheduled, moved, departed.
 * The root and its frame share one origin's storage, which is how the
 * host lists' reach and the departure's order show: what each page's
 * storage owes, and whose write the file is left holding. */
static void page_tree_shown(void) {
    size_t before=live;
    fake_reset();
    s_storage=yonder_storage_new("/tmp/profile");
    s_storage_said[0]='\0';
    loop_page("<p id=t>root</p><iframe id=f></iframe>"
        "<script>setTimeout(function(){localStorage.setItem('r','1')},10000);"
        "setTimeout(function(){localStorage.setItem('k','root')},10100)</script>");
    check(loop_settle() && g.page.scripts!=NULL && g.page.identity!=0 && g.page.first_child==NULL,
        "page tree: the root is on screen with its scripts, and no frames");
    os64_html_node_t *frame=probe_id("f");
    Page *child=tree_frame(&g.page,frame,
        "<!doctype html><p id=c>frame</p><script>localStorage.setItem('a','1');"
        "setTimeout(function(){localStorage.setItem('b','2')},500);"
        "setTimeout(function(){localStorage.setItem('c','3')},700);"
        "setTimeout(function(){localStorage.setItem('k','frame')},900)</script>");
    check(frame!=NULL && child!=NULL && child->scripts!=NULL && tree_frame_run(child) &&
          child->parent==&g.page && child->frame==frame && g.page.first_child==child &&
          child->identity==child->serial && child->identity!=g.page.identity,
        "page tree: a frame is made under the page on screen, with numbers of its own");
    if(child==NULL || child->scripts==NULL) { page_tree_storage_end(); return; }
    Page *nested=tree_frame(child,NULL,"<!doctype html><p>nested</p>");
    Page *second=tree_frame(&g.page,NULL,"<!doctype html><p>second</p>");
    check(nested!=NULL && second!=NULL && nested->parent==child && child->next_sibling==second &&
          second->next_sibling==NULL,
        "page tree: attach appends, and a frame may hold frames");
    if(nested==NULL || second==NULL) { page_tree_storage_end(); return; }
    PageWalk w; Page *order[6]; int n=0;
    for(Page *p=page_walk_first(&w);p!=NULL && n<6;p=page_walk_next(&w)) order[n++]=p;
    check(n==4 && order[0]==&g.page && order[1]==child && order[2]==nested && order[3]==second,
        "page tree: the walk visits each Page once, depth first");

    /* The finders. */
    check(page_of_doc(child->way.doc)==child && page_of_host(child->scripts)==child &&
          scripts_for_document(child->serial)==child->scripts && scripts_for_window(child->serial)==child->scripts && scripts_doc(child->scripts)==child->way.doc &&
          page_of_identity(child->identity)==child &&
          page_of_doc(nested->way.doc)==nested && scripts_for_document(second->serial)==second->scripts,
        "page tree: every finder answers a frame");
    check(page_of_doc(page_doc(&g.page))==&g.page && page_of_host(g.page.scripts)==&g.page &&
          scripts_for_window(yonder_scripts_window_serial(g.page.scripts))==g.page.scripts &&
          page_of_identity(g.page.identity)==&g.page,
        "page tree: and still the root");
    check(page_of_identity(g.pages_made+1)==NULL &&
          scripts_for_document(g.pages_made+1)==NULL && scripts_for_window(g.pages_made+1)==NULL,
        "page tree: a number no Page holds finds none");

    /* A sheet the frame's table waits for, and one no table does. */
    uint64_t root_serial=g.page.serial;
    int32_t root_sheets_waiting=g.page.sheets_waiting;
    Sheet *named=sheet_new(child,NULL,NULL,-1,-1);
    check(named!=NULL && child->nsheets==1 && child->sheets[0]==named,"page tree: the frame's table takes an entry");
    child->sheets[0]->waiting=child->sheets[0]->holds=true;
    child->sheets_waiting=1;
    child->sheets[0]->id=++pool_ids;
    yonder_sheet_job_t sheet_job={.kind=YONDER_JOB_SHEET};
    sheet_arrived(pool_ids+1,&sheet_job,NULL);
    sheet_arrived(0,&sheet_job,NULL);
    check(child->sheets[0]->waiting && child->sheets_waiting==1,"page tree: another job's answer is nobody's");
    sheet_arrived(pool_ids,&sheet_job,NULL);
    check(!child->sheets[0]->waiting && child->sheets_waiting==0 &&
          g.page.serial==root_serial && g.page.sheets_waiting==root_sheets_waiting,
        "page tree: a sheet the frame waits for is the frame's");

    /* Pictures naming the frame: one that comes, one that fails, and one
     * still waiting when a job naming a page gone arrives for its index. */
    child->pics=os64_calloc(3,sizeof(Picture));
    child->npics=3;
    for(int i=0;i<3;i++) child->pics[i].state=PIC_WAITING;
    child->pics[0].url=copy_text("http://fixture.test/a.png");
    child->pics[1].url=copy_text("http://fixture.test/b.png");
    child->pics[2].url=copy_text("http://fixture.test/c.png");
    child->waiting=child->in_flight=3;
    int32_t root_waiting=g.page.waiting;
    size_t root_kept=g.page.kept_bytes;
    uint64_t root_jobs=g.page.picture_jobs;
    uint64_t revision=s_layout_resources.pictures;
    g.pictures_moved=g.pictures_judge_owed=false;
    yonder_picture_job_t picture_job={.kind=YONDER_JOB_PICTURE,.index=0,.generation=child->identity};
    yonder_picture_t product={.status=OS64_IMAGE_OK,.width=4,.height=2,.cost=32,
        .image={.width=4,.height=2,.pixels=os64_calloc(4*2,4)}};
    picture_arrived(&picture_job,&product);
    check(child->pics[0].state==PIC_SHOWN && child->waiting==2 && child->in_flight==2 &&
          child->kept_bytes==32 && child->picture_jobs==1 &&
          g.page.waiting==root_waiting && g.page.kept_bytes==root_kept && g.page.picture_jobs==root_jobs &&
          !g.pictures_moved && !g.pictures_judge_owed && s_layout_resources.pictures==revision,
        "page tree: a picture naming the frame settles on the frame, the page on screen and its layout untouched");
    /* The badge counts the record of the page on screen, which its frames'
     * pictures are on: a stale one is seen recounted. */
    uint32_t badge_missing=g.badge_missing, badge_failed=g.badge_failed;
    g.badge_missing=g.badge_failed=77;
    yonder_picture_job_t failed_job=picture_job; failed_job.index=1;
    picture_arrived(&failed_job,NULL);
    check(child->pics[1].state==PIC_FAILED && child->waiting==1 && child->picture_jobs==2 &&
          g.badge_missing!=77 && g.badge_failed!=77,
        "page tree: a frame's failed picture is the frame's, and the window's badge follows the record it is on");
    g.badge_missing=badge_missing; g.badge_failed=badge_failed;
    yonder_picture_job_t *stale=os64_calloc(1,sizeof(*stale));
    *stale=picture_job; stale->index=2; stale->generation=g.pages_made+1;
    reaped(0,stale,NULL);
    check(child->pics[2].state==PIC_WAITING && child->waiting==1 && child->picture_jobs==2 &&
          g.page.picture_jobs==root_jobs,
        "page tree: a picture for a page gone is taken by no Page");
    child->pics[2].state=PIC_FAILED;
    child->waiting=child->in_flight=0;

    /* A web font job of the page on screen's table (serial 0) naming the
     * frame is let go: a frame's files are its own table's, asked under
     * its serial. One file, out, stands in for the screen's. */
    __typeof__(s_web) web=s_web;
    WebFontFile file={.state=WF_WAITING};
    s_web.files=&file; s_web.nfiles=1; s_web.waiting=s_web.in_flight=1;
    yonder_webfont_job_t font_job={.kind=YONDER_JOB_FONT,.index=0,.generation=child->identity};
    webfont_arrived(&font_job,NULL);
    check(file.state==WF_WAITING && s_web.waiting==1 && s_web.in_flight==1,
        "page tree: a web font naming the frame is let go");
    s_web=web;

    /* The frame's timer, due before the root's, is what the ticker is
     * handed. */
    uint64_t child_due=yonder_scripts_timer_next(child->scripts);
    uint64_t root_due=yonder_scripts_timer_next(g.page.scripts);
    pictures_schedule();
    check(child_due<root_due && ticker_due==child_due,
        "page tree: the frame's timer is among the window's deadlines");

    /* The frame's script committed its first write as its task ended; the
     * write its timer makes, within a second of that, waits until it is
     * due, and the loop's storage turn commits it then. */
    os64_js_outcome_t out;
    now_ms=child_due;
    bool fired=yonder_scripts_timer_fire(child->scripts,now_ms,&out);
    uint64_t owed=yonder_scripts_storage_due(child->scripts);
    bool waited=fired && owed>now_ms && owed!=UINT64_MAX && !store_holds("b","2");
    now_ms=owed;
    storage_turn();
    check(waited && yonder_scripts_storage_due(child->scripts)==UINT64_MAX && store_holds("b","2"),
        "page tree: the storage turn commits what the frame's storage owes");

    /* Its next write waits a second again; Clear page storage forgets it. */
    fired=yonder_scripts_timer_fire(child->scripts,now_ms,&out);
    owed=yonder_scripts_storage_due(child->scripts);
    char line[160];
    storage_clear(line,sizeof(line));
    check(fired && owed>now_ms && owed!=UINT64_MAX && yonder_scripts_storage_due(child->scripts)==UINT64_MAX,
        "page tree: Clear page storage forgets what the frame's storage owes");

    /* The frame and the root each write `k`, both waiting to be
     * committed, for the departure below: the frame's within a second of
     * its last commit, the root's within a second of its first. */
    bool frame_wrote=yonder_scripts_timer_fire(child->scripts,now_ms,&out);
    now_ms=yonder_scripts_timer_next(g.page.scripts);
    bool root_wrote=yonder_scripts_timer_fire(g.page.scripts,now_ms,&out);
    now_ms=yonder_scripts_timer_next(g.page.scripts);
    root_wrote=root_wrote && yonder_scripts_timer_fire(g.page.scripts,now_ms,&out);
    check(frame_wrote && root_wrote && yonder_scripts_storage_due(child->scripts)!=UINT64_MAX &&
          yonder_scripts_storage_due(g.page.scripts)!=UINT64_MAX && store_holds("k",NULL),
        "page tree: the frame and the root each owe a write of the same key");

    /* A move of the root takes its frames; the slot it left holds none. */
    Page held;
    page_move(&held,&g.page);
    check(child->parent==&held && second->parent==&held && nested->parent==child &&
          g.page.first_child==NULL && page_of_doc(child->way.doc)==NULL,
        "page tree: a moved root takes its frames, and the slot it left holds none");
    page_move(&g.page,&held);
    check(child->parent==&g.page && second->parent==&g.page && held.first_child==NULL &&
          page_of_doc(child->way.doc)==child,
        "page tree: and they come back with it");

    /* Departing retires the root's scripts, which commits what its storage
     * owes; a Page's own host is no frame of the root's, so it goes with
     * its Page, committing then. */
    page_departs();
    check(yonder_scripts_alive(child->scripts) && yonder_scripts_alive(nested->scripts) &&
          yonder_scripts_alive(second->scripts) && !yonder_scripts_alive(g.page.scripts) &&
          store_holds("k","root"),
        "page tree: the page departing retires its own scripts and commits their write");
    page_tree_storage_end();
    check(store_holds("k","frame"),"page tree: the frame's own host commits its write as its Page goes");
    check(live==before,"page tree: the frames are freed with their root, nothing left");
}

/* A frame of the page arriving: found while it arrives, carried by
 * stream_finish to the page on screen, freed when that page is left. */
static void page_tree_arriving(void) {
    size_t before=live;
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char *html=pad_page("<p id=t>arriving</p><iframe id=f></iframe><script>var x=1</script><p>after</p>");
    way_head_t h=stream_head("text/html","",false);
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    free(html);
    for(int i=0;i<50 && stream_turn();i++) {}
    check(g.stream.active && g.stream.parser!=NULL,"page tree: a page is arriving");
    /* What a job for the arriving page carries (picture_submit stamps its
     * Page's identity) names it to the finder. */
    check(stream_page()->identity==g.stream.serial && page_of_identity(stream_page()->identity)==&g.stream.page,
        "page tree: the arriving page's identity is its navigation's, and finds it");
    if(!g.stream.active || g.stream.parser==NULL) { loop_drop(); return; }
    const os64_html_node_t *frame=probe_id_in(os64_html_parser_document(g.stream.parser),"f");
    Page *child=tree_frame(&g.stream.page,frame,
        "<!doctype html><p>frame</p><script>setTimeout(function(){},500)</script>");
    check(frame!=NULL && child!=NULL && tree_frame_run(child) && page_of_doc(child->way.doc)==child &&
          page_of_identity(child->identity)==child && scripts_for_document(child->serial)==child->scripts,
        "page tree: a frame of the arriving page is found");
    if(child==NULL) { loop_drop(); return; }
    stream_post_verdict(true,OS64_FETCH_OK,"");
    check(loop_settle() && !g.stream.active && g.page.first_child==child && child->parent==&g.page &&
          page_of_host(child->scripts)==child && g.stream.page.first_child==NULL,
        "page tree: the arriving page's frames arrive with it");

    /* The next page: this one departs as the next one's parse begins (its
     * frame's own host goes with its Page), and is freed with its frame
     * when the next one arrives. */
    start_trip("http://fixture.test/q",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    html=pad_page("<p>next</p>");
    h=stream_head("text/html","",false);
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    free(html);
    for(int i=0;i<50 && stream_turn();i++) {}
    check(g.stream.parser!=NULL && g.page.first_child==child && !yonder_scripts_alive(g.page.scripts) &&
          yonder_scripts_alive(child->scripts),
        "page tree: the page left departs as the next one's parse begins");
    uint64_t left=g.page.identity;
    stream_post_verdict(true,OS64_FETCH_OK,"");
    check(loop_settle() && !g.stream.active && g.page.identity!=left && g.page.first_child==NULL,
        "page tree: the next page arrives, the last one and its frame freed");
    loop_drop();
    check(live==before,"page tree: nothing left of either page");
}

/* With yonder.conf's frames switch off whatever the run's: these frames are
 * made by hand, and with it on the browser makes frames of its own for the
 * page's iframes (frames_follow, at arrival and in the frames' turn). */
static void page_tree_cases(void) {
    bool switch_was=s_frames_switch;
    s_frames_switch=false;
    page_tree_shown();
    page_tree_arriving();
    s_frames_switch=switch_was;
}
