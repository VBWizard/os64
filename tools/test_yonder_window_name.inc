/* THE WINDOW'S NAME across top-level navigations (yonder.c § The window's
 * name; IFRAME.md § The window's name): what each next document reads, row by
 * row of the frames-f3 kit's Chrome 159 capture (chrome_f38.txt), with the
 * frames switch off and on. Each page reads its window's name into #out as
 * [name] before it does anything else. */
#define NAME_READ "<p id=out>-</p><script>document.getElementById('out').textContent='['+name+']'</script>"

/* The next document of the trip in flight, landed at `url` with `status`
 * and the opener policy `coop`. */
static void name_arrive(const char *url, int status, way_coop_t coop, const char *rest) {
    char *html=pad_page(rest);
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),url);
    h.status=status;
    h.opener_policy=coop;
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    free(html);
}
/* The page on screen runs `code`, which navigates; true once its trip is out. */
static bool name_leave(const char *code) {
    return frames_js(code) && fnav_until_trip()!=NULL;
}
static bool name_reads(const char *want) {
    bool ok=loop_settle() && view_turns() && probe_text_is("out",want);
    if(!ok) fprintf(stderr,"window name: the page reads %s, wanted %s\n",probe_text_of("out"),want);
    return ok;
}

/* The name outlives every document of the window: a reload, a link, a
 * replace, another origin and site, a redirect, and Back, which shows the
 * name as it stands (t_reload, t_link, t_replace, t_xback, t_xsite_back,
 * t_redirect, t_hist). */
static void window_name_carry_case(const char *mode) {
    char what[200];
    loop_page(NAME_READ "<script>name='carried'</script>");
    snprintf(what,sizeof(what),"window name (%s): a new window's first document reads it empty",mode);
    check(name_reads("[]"),what);
    click_reload(NULL,NULL);
    post_arriving(NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): a reload reads the name its last document set",mode);
    check(name_reads("[carried]"),what);
    check(name_leave("name='a\\u0000b';location.href='/two'"),"window name: a link");
    name_arrive("http://fixture.test/two",200,WAY_COOP_UNSAFE_NONE,
                "<p id=out>-</p><script>document.getElementById('out').textContent="
                "'['+name.replace('\\u0000','~')+']'+name.length</script>");
    snprintf(what,sizeof(what),"window name (%s): a link's document reads it whole, NULs and all",mode);
    check(name_reads("[a~b]3"),what);
    check(name_leave("name='replaced';location.replace('/three')"),"window name: a replace");
    name_arrive("http://fixture.test/three",200,WAY_COOP_UNSAFE_NONE,NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): location.replace carries it",mode);
    check(name_reads("[replaced]"),what);
    check(name_leave("name='crossed';location.href='http://other.test/x'"),"window name: another origin");
    name_arrive("http://other.test/x",200,WAY_COOP_UNSAFE_NONE,NAME_READ "<script>name='there'</script>");
    snprintf(what,sizeof(what),"window name (%s): another origin, another site, reads it (Chrome 159's t_xback)",mode);
    check(name_reads("[crossed]"),what);
    check(name_leave("location.href='http://fixture.test/redirect'"),"window name: a redirect");
    name_arrive("http://third.test/landed",200,WAY_COOP_UNSAFE_NONE,NAME_READ "<script>name='back'</script>");
    snprintf(what,sizeof(what),"window name (%s): a redirect to a third site reads it",mode);
    check(name_reads("[there]"),what);
    click_back(NULL,NULL);
    post_arriving(NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): Back reads the name as it stands, not as the entry left it",mode);
    check(name_reads("[back]"),what);
    loop_drop();
}

/* A document with no binding holds nothing, so the name passes it by: a
 * text body and a page with scripts off between two scripted pages (a
 * picture's page is the window's own writing too, with no script of the
 * page's). yonder's own rule, which no Chrome row tests: a document there
 * keeps the window's name whether or not it runs scripts. */
static void window_name_between_case(const char *mode) {
    char what[200];
    loop_page(NAME_READ "<script>name='kept'</script>");
    check(name_reads("[]"),"window name: the first page");
    check(name_leave("location.href='/plain.txt'"),"window name: to a text body");
    way_head_t h=stream_head("text/plain","",false);
    os64_strcopy(h.url,sizeof(h.url),"http://fixture.test/plain.txt");
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)"plain",5,YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    check(loop_settle() && view_turns() && os64_streq(g.page.way.url,"http://fixture.test/plain.txt") &&
          s_window_name!=NULL && s_window_name_length==4 && !memcmp(s_window_name,"kept",4),
          "window name: a text body is shown and the window holds the name");
    g.scripts_on=false;
    start_trip("http://fixture.test/off",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving(NAME_READ "<script>name='never'</script>");
    check(loop_settle() && view_turns() && probe_text_is("out","-") && s_window_name!=NULL,
          "window name: a page with scripts off runs none and the window holds the name");
    g.scripts_on=true;
    start_trip("http://fixture.test/on",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving(NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): the name passes a text body and a page with scripts off",mode);
    check(name_reads("[kept]"),what);
    loop_drop();
}

/* The name an opener gave, as windows_start keeps it from HELLO, and a
 * rename by the opened window's page, carried to its next document
 * (w_open's load2). */
static void window_name_opened_case(const char *mode) {
    char what[200];
    stream_window();
    window_name_keep("kid",3);
    g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving(NAME_READ "<script>name='renamed'</script>");
    snprintf(what,sizeof(what),"window name (%s): an opened window's first document reads its opener's name",mode);
    check(name_reads("[kid]") && s_window_name==NULL,what);
    check(name_leave("location.href='http://other.test/two'"),"window name: the opened window navigates");
    name_arrive("http://other.test/two",200,WAY_COOP_UNSAFE_NONE,NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): the opened window's rename is carried",mode);
    check(name_reads("[renamed]"),what);
    loop_drop();
}

/* The opener policy clears the name with the document a switch commits
 * (coop_departs): a head that switches leaves it with the page on screen
 * until that page departs for the new one, and the new one reads "" (the
 * windows case asserts the head half with a severed link; this is the
 * reading). A head whose stream ends with no page clears nothing. */
static void window_name_policy_case(const char *mode) {
    char what[200];
    loop_page(NAME_READ "<script>name='policy'</script>");
    check(name_reads("[]"),"window name: the policy's first page");
    check(name_leave("location.href='/coop'"),"window name: to a head that switches, which ends with no page");
    windows_policy_head("http://fixture.test/coop","text/plain",WAY_COOP_SAME_ORIGIN);
    fnav_trip_drop();
    check(name_leave("location.href='/again'"),"window name: to a page that keeps the policy");
    name_arrive("http://fixture.test/again",200,WAY_COOP_UNSAFE_NONE,NAME_READ "<script>name='switched'</script>");
    snprintf(what,sizeof(what),"window name (%s): a switching head with no page cleared nothing",mode);
    check(name_reads("[policy]"),what);
    check(name_leave("location.href='/so'"),"window name: to a page that switches");
    name_arrive("http://fixture.test/so",200,WAY_COOP_SAME_ORIGIN,NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): the document a switch commits reads it empty",mode);
    check(name_reads("[]"),what);
    loop_drop();
    s_coop=(way_coop_doc_t){WAY_COOP_UNSAFE_NONE,{.opaque=true},true};
}

/* No memory for a copy leaves the next document's name "", and the
 * navigation goes on: at the copy out of a retiring binding, and at the
 * copy into the next one. A root that is retired mid-page (as a runtime
 * that fails is) gives the name back, and the next document reads it. */
static void window_name_memory_case(const char *mode) {
    char what[200];
    loop_page(NAME_READ "<script>name='retired'</script>");
    check(name_reads("[]"),"window name: the page to retire");
    yonder_scripts_depart(g.page.scripts);
    check(s_window_name!=NULL && s_window_name_length==7 && !memcmp(s_window_name,"retired",7),
          "window name: a root retired mid-page gives the window its name");
    start_trip("http://fixture.test/next",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving(NAME_READ "<script>name='cut'</script>");
    snprintf(what,sizeof(what),"window name (%s): the next document reads a retired root's name",mode);
    check(name_reads("[retired]"),what);
    audit_lines[0]='\0'; audit_keep=true;
    cut_arm(&engine_cut,attempts+1);
    yonder_scripts_depart(g.page.scripts);
    cut_disarm(&engine_cut);
    audit_keep=false;
    check(s_window_name==NULL && strstr(audit_lines,"carry the window's name")!=NULL,
          "window name: a copy out the memory refuses leaves the window none, and says so");
    start_trip("http://fixture.test/after",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving(NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): after a refused copy out the next document lands and reads it empty",
             mode);
    check(name_reads("[]"),what);
    loop_drop();

    /* The copy in: a name of a length nothing else asks for, its one
     * allocation refused (frames on, the context's name; off, the
     * binding's, behind libdom core.c's two-word block header). */
    enum { ODD = 77777 };
    char *odd=malloc(ODD);
    memset(odd,'o',ODD);
    stream_window();
    window_name_keep(odd,ODD);
    free(odd);
    g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
    fail_size=s_frames_switch ? ODD+1 : 2*sizeof(void *)+ODD+1;
    audit_lines[0]='\0'; audit_keep=true;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving(NAME_READ);
    bool read=name_reads("[]");
    fail_size=0;
    audit_keep=false;
    snprintf(what,sizeof(what),"window name (%s): a copy in the memory refuses: the page runs and reads it empty",mode);
    check(read && s_window_name==NULL && strstr(audit_lines,"name did not fit")!=NULL,what);
    loop_drop();
}

/* Listeners for the events a page meets as it is left run none in yonder
 * (DEBTS.md, handlers for events yonder never raises), so a name they would
 * set is never set, and the next document reads the name as it stood
 * (chrome_f38.txt t_pagehide, t_visibility, t_unload: Chrome carries none of
 * theirs either; t_beforeunload: Chrome runs that listener first and carries
 * its set, which yonder will match when it raises the event). */
static void window_name_leaving_case(const char *mode, const char *type, const char *target) {
    char what[200], page[512];
    snprintf(page,sizeof(page),NAME_READ "<script>name='before';%s.addEventListener('%s',function(){name='%s1'})</script>",
             target,type,type);
    loop_page(page);
    check(name_reads("[]"),"window name: the page that listens as it is left");
    check(name_leave("location.href='/next'"),"window name: it is left");
    name_arrive("http://fixture.test/next",200,WAY_COOP_UNSAFE_NONE,NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): a %s listener runs none, and the name as it stood is carried",mode,type);
    check(name_reads("[before]"),what);
    loop_drop();
}

/* A 204 makes no document: the page stays, its binding holding the name a
 * script set, and the next document reads it (t_coop_204's load1 reads the
 * name set before a 204 carrying the policy). The trip ends as libway ends
 * it, with no head and the verdict's no_content. */
static void window_name_204_case(const char *mode) {
    char what[200];
    loop_page(NAME_READ "<script>name='n204'</script>");
    check(name_reads("[]"),"window name: the 204's first page");
    check(name_leave("location.href='/nc'"),"window name: to a 204");
    yonder_verdict_t v; memset(&v,0,sizeof(v));
    v.fetch=OS64_FETCH_OK; v.no_content=204;
    yonder_mail_post_verdict(g.stream.mail,&v);
    snprintf(what,sizeof(what),"window name (%s): a 204 leaves the page, and the name in its binding",mode);
    check(loop_settle() && view_turns() && !g.stream.active && os64_streq(g.page.way.url,"http://fixture.test/final") &&
          probe_text_is("out","[]") && s_window_name==NULL && frames_js("document.getElementById('out').textContent=name") &&
          view_turns() && probe_text_is("out","n204"),what);
    start_trip("http://fixture.test/after",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving(NAME_READ);
    snprintf(what,sizeof(what),"window name (%s): the document after a 204 reads the name set before it",mode);
    check(name_reads("[n204]"),what);
    loop_drop();
}

/* The window closed while an arrived page that ran a script still waits for
 * its sheet: that page's binding holds the name, and its retire, at its
 * page_clear, gives it back before the window lets it go, so nothing of the
 * name is left (yonder.c `main` keeps the same order). */
static void window_name_drop_case(const char *mode) {
    char what[200];
    loop_page(NAME_READ "<script>name='waiting'</script><link rel=stylesheet href=wait.css>");
    check(loop_settle() && g.coming.active && g.coming.page.sheets_waiting==1 && s_window_name==NULL,
          "window name: an arrived page that took the name waits for its sheet");
    loop_drop();
    snprintf(what,sizeof(what),"window name (%s): the window's drop leaves no name behind a coming page's retire",mode);
    check(s_window_name==NULL && s_window_name_length==0,what);
}

static void window_name_cases(void) {
    const char *mode=s_frames_switch ? "frames on" : "frames off";
    window_name_drop_case(mode);
    window_name_carry_case(mode);
    window_name_between_case(mode);
    window_name_204_case(mode);
    window_name_opened_case(mode);
    window_name_policy_case(mode);
    window_name_memory_case(mode);
    window_name_leaving_case(mode,"pagehide","window");
    window_name_leaving_case(mode,"visibilitychange","document");
    window_name_leaving_case(mode,"unload","window");
    window_name_leaving_case(mode,"beforeunload","window");
}
