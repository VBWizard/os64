/* THE REFERRER POLICY (ORIGIN.md § 11a), yonder's half: whose address and
 * whose word each kind of request goes out with, how a document comes by its
 * policy, and that an ask keeps the one that stood when it was made. What a
 * policy sends is libway's (test_way_origin_host.c); here a job's address
 * and policy are read back through that same function, as its worker reads
 * them. Each expected line is Chrome 159's, read off a server's log for a
 * page of ours (the frames-f3 kit's workerscope/refpol). Included by
 * test_yonder_scripts_host.c after the response's sandbox cases, whose
 * helpers it uses. */

#define RP_PAGE "https://fixture.test/dir/p?q=1"
#define RP_HOME "https://fixture.test/"

static void rp_check(bool ok, const char *got, const char *want, const char *rule) {
    char name[600];
    snprintf(name,sizeof(name),"referrer policy: %s (wanted \"%s\", got \"%s\")",rule,want,got);
    check(ok,name);
}
/* The page's own trip: a picture's job takes the pool's one slot from it. */
static void *s_rp_trip;
/* The page `rest` at `url`, its response saying `policy`, up to its first
 * asks. */
static void rp_open_at(const char *url, way_policy_t policy, const char *rest) {
    fake_fetch_reset();
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
    start_trip(url,NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    s_rp_trip=pool_work.job;
    char *html=pad_page(rest);
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),url);
    h.encrypted=strncmp(url,"https:",6)==0;
    h.referrer_policy=policy;
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    free(html);
}
static void rp_open(way_policy_t policy, const char *rest) { rp_open_at(RP_PAGE,policy,rest); }
/* What a job for `url` sends as its Referer on its first hop, "-" for none. */
static const char *rp_line(const char *url, const char *page, way_policy_t policy) {
    const char *said=referer_line(url,page,policy);
    return said[0]!='\0' ? said : "-";
}
/* The same of the job out for exactly `url`, whatever its kind, or
 * "not asked for". */
static const char *rp_sends(const char *url) {
    for (int i=0;i<nscript_jobs;i++)
        if (os64_streq(script_jobs[i].job->url,url))
            return rp_line(url,script_jobs[i].job->hooks.referrer,script_jobs[i].job->hooks.policy);
    for (int i=0;i<nsheet_jobs;i++) {
        const yonder_sheet_job_t *j=sheet_jobs[i].job;
        if (os64_streq(j->url,url)) return rp_line(url,j->hooks.referrer,j->hooks.policy);
    }
    for (int i=0;i<nfont_jobs;i++)
        if (os64_streq(font_jobs[i].job->url,url))
            return rp_line(url,font_jobs[i].job->hooks.referrer,font_jobs[i].job->hooks.policy);
    for (int i=0;i<nrequest_jobs;i++)
        if (os64_streq(request_jobs[i].job->url,url))
            return rp_line(url,request_jobs[i].job->referrer,request_jobs[i].job->request.policy);
    for (int i=0;i<nframe_jobs;i++)
        if (os64_streq(frame_jobs[i].job->url,url))
            return rp_line(url,frame_jobs[i].job->referrer,frame_jobs[i].job->policy);
    if (pool_work.job!=NULL && *(const uint32_t *)pool_work.job==YONDER_JOB_PICTURE) {
        const yonder_picture_job_t *j=pool_work.job;
        if (os64_streq(j->url,url)) return rp_line(url,j->hooks.referrer,j->hooks.policy);
    }
    return "not asked for";
}
static void rp_sent(const char *url, const char *want, const char *rule) {
    const char *got=rp_sends(url);
    rp_check(os64_streq(got,want),got,want,rule);
}
/* One round of the window's turns, the frames' among them, and what a
 * paint asks for. */
static void rp_turn(void) {
    now_ms+=20;
    (void)loop_settle();
    (void)view_turns();
    if (g.page.tree==NULL) return;
    frames_turn();
    (void)frames_load_turn();
    (void)view_turns();
    if (g.page.tree!=NULL) css_pictures(&g.page);
}
/* Turns until `url` is asked for. */
static void rp_until(const char *url) {
    for (int i=0;i<40 && os64_streq(rp_sends(url),"not asked for");i++) rp_turn();
}
/* Every job out let go, and the page. */
static void rp_drop(void) {
    if (pool_work.job!=NULL && *(const uint32_t *)pool_work.job==YONDER_JOB_PICTURE) {
        yonder_picture_release(pool_work.job,NULL);
        memset(&pool_work,0,sizeof(pool_work));
        yonder_trip_release(s_rp_trip,NULL);
    }
    request_drop();
    while (nframe_jobs>0) yonder_trip_release(frame_jobs[--nframe_jobs].job,NULL);
}

/* EVERY KIND OF REQUEST under the document's word: `%s` is the address, one
 * kind a page, since a picture's slot and a parse's stop hold the rest. */
static const struct { const char *kind, *html; bool frame; } kRpKinds[]={
    {"a script","<script src=%s></script>",false},
    {"a deferred script","<script defer src=%s></script>",false},
    {"a module","<script type=module src=%s></script>",false},
    {"a sheet","<link rel=stylesheet href=%s>",false},
    {"a preload","<link rel=preload as=style href=%s>",false},
    {"a picture","<img width=9 height=9 src=%s>",false},
    {"a background","<style>#b{width:9px;height:9px;background:url(%s)}</style><div id=b></div>",false},
    {"fetch","<script>fetch('%s')</script>",false},
    {"an XMLHttpRequest","<script>var x=new XMLHttpRequest;x.open('GET','%s');x.send()</script>",false},
    {"an iframe","<iframe src=%s></iframe>",true},
};
static void rp_kinds_case(void) {
    static const struct { way_policy_t word; const char *name, *same, *far; } kWords[]={
        {WAY_POLICY_UNSAID,"nothing",RP_PAGE,RP_HOME},
        {WAY_POLICY_NO_REFERRER,"no-referrer","-","-"},
        {WAY_POLICY_SAME_ORIGIN,"same-origin",RP_PAGE,"-"},
        {WAY_POLICY_ORIGIN,"origin",RP_HOME,RP_HOME},
        {WAY_POLICY_UNSAFE_URL,"unsafe-url",RP_PAGE,RP_PAGE},
    };
    for (size_t w=0;w<sizeof(kWords)/sizeof(kWords[0]);w++)
        for (size_t k=0;k<sizeof(kRpKinds)/sizeof(kRpKinds[0]);k++)
            for (int far=0;far<2;far++) {
                if (kRpKinds[k].frame && !s_frames_switch) continue;
                const char *url=far ? "https://b.test/t/x" : "https://fixture.test/t/x";
                char html[512], rule[200];
                snprintf(html,sizeof(html),kRpKinds[k].html,url);
                rp_open(kWords[w].word,html);
                rp_until(url);
                snprintf(rule,sizeof(rule),"%s to %s, its page saying %s",kRpKinds[k].kind,
                         far ? "another site" : "its own",kWords[w].name);
                rp_sent(url,far ? kWords[w].far : kWords[w].same,rule);
                rp_drop();
            }
}

/* AN ELEMENT'S OWN WORD over the document's, a call's too: louder than a
 * page that says nothing, and the default itself, written out, under a page
 * that says no-referrer. A word nobody knows says nothing, `never` is a
 * picture's and an iframe's alone, and a <video> has none. */
static void rp_words_case(void) {
    static const struct { const char *kind, *html; bool never, frame; } kSay[]={
        {"a script","<script referrerpolicy='%s' src=https://b.test/t/x></script>",false,false},
        {"a module","<script type=module referrerpolicy='%s' src=https://b.test/t/x></script>",false,false},
        {"a sheet","<link rel=stylesheet referrerpolicy='%s' href=https://b.test/t/x>",false,false},
        {"a picture","<img width=9 height=9 referrerpolicy='%s' src=https://b.test/t/x>",true,false},
        {"an iframe","<iframe referrerpolicy='%s' src=https://b.test/t/x></iframe>",true,true},
        {"fetch","<script>fetch('https://b.test/t/x',{referrerPolicy:'%s'})</script>",false,false},
    };
    static const struct { const char *word, *quiet, *hushed; } kWords[]={
        {"",RP_HOME,"-"},
        {"no-referrer","-","-"},
        {"strict-origin-when-cross-origin",RP_HOME,RP_HOME},
        {"unsafe-url",RP_PAGE,RP_PAGE},
        {"NO-REFERRER","-","-"},
        {"nosuch",RP_HOME,"-"},
        {"never",RP_HOME,"-"},
    };
    for (size_t k=0;k<sizeof(kSay)/sizeof(kSay[0]);k++)
        for (size_t w=0;w<sizeof(kWords)/sizeof(kWords[0]);w++)
            for (int hush=0;hush<2;hush++) {
                if (kSay[k].frame && !s_frames_switch) continue;
                /* fetch()'s is an enumeration: another word throws. */
                if (os64_streq(kSay[k].kind,"fetch") && w>=4) continue;
                bool never=os64_streq(kWords[w].word,"never") && kSay[k].never;
                char html[512], rule[200];
                snprintf(html,sizeof(html),kSay[k].html,kWords[w].word);
                rp_open(hush ? WAY_POLICY_NO_REFERRER : WAY_POLICY_UNSAID,html);
                rp_until("https://b.test/t/x");
                snprintf(rule,sizeof(rule),"%s that says \"%s\", its page saying %s",kSay[k].kind,kWords[w].word,
                         hush ? "no-referrer" : "nothing");
                rp_sent("https://b.test/t/x",never ? "-" : hush ? kWords[w].hushed : kWords[w].quiet,rule);
                rp_drop();
            }
}

/* A META'S WORD is the document's from where it stands: over its response's,
 * the last of two, the old words too, one word and no list; taken back by
 * nothing. The record says each, and who. */
static void rp_meta_case(void) {
#define RP_ASK "<script>fetch('https://b.test/t/x')</script>"
    static const struct { const char *rule, *html; way_policy_t head; const char *want, *line; } kRows[]={
        {"a response's word","" RP_ASK,WAY_POLICY_UNSAFE_URL,RP_PAGE,"referrer policy: unsafe-url (its response said)"},
        {"no word at all","" RP_ASK,WAY_POLICY_UNSAID,RP_HOME,
         "referrer policy: strict-origin-when-cross-origin (nothing said)"},
        {"a meta's over its response's","<meta name=referrer content=unsafe-url>" RP_ASK,WAY_POLICY_NO_REFERRER,RP_PAGE,
         "referrer policy: unsafe-url (a meta said)"},
        {"an empty meta's says nothing","<meta name=referrer content=''>" RP_ASK,WAY_POLICY_NO_REFERRER,"-",
         "referrer policy: no-referrer (its response said)"},
        {"a list in a meta is no word","<meta name=referrer content='unsafe-url,no-referrer'>" RP_ASK,WAY_POLICY_UNSAID,
         RP_HOME,NULL},
        {"the later meta's","<meta name=referrer content=no-referrer><meta name=REFERRER content=always>" RP_ASK,
         WAY_POLICY_UNSAID,RP_PAGE,NULL},
        {"one in the body","<body><p>x</p><meta name=referrer content=never>" RP_ASK,WAY_POLICY_UNSAID,"-",NULL},
        {"one a script adds","<script>var m=document.createElement('meta');m.name='referrer';m.content='no-referrer';"
         "document.head.append(m)</script>" RP_ASK,WAY_POLICY_UNSAID,"-",NULL},
        {"one a script adds and takes out","<script>var m=document.createElement('meta');m.name='referrer';"
         "m.content='no-referrer';document.head.append(m);m.remove()</script>" RP_ASK,WAY_POLICY_UNSAID,"-",NULL},
        {"one a script gives another word","<meta id=m name=referrer content=no-referrer>"
         "<script>document.getElementById('m').setAttribute('content','unsafe-url')</script>" RP_ASK,WAY_POLICY_UNSAID,
         RP_PAGE,NULL},
        {"a fetch made before the meta, in its task","<script>fetch('https://b.test/t/x');"
         "var m=document.createElement('meta');m.name='referrer';m.content='no-referrer';document.head.append(m)</script>",
         WAY_POLICY_UNSAID,RP_HOME,NULL},
        {"a picture named before the meta, in its task","<img id=i width=9 height=9><script>i.src='https://b.test/t/x';"
         "var m=document.createElement('meta');m.name='referrer';m.content='no-referrer';document.head.append(m)</script>",
         WAY_POLICY_UNSAID,"-",NULL},
    };
    for (size_t i=0;i<sizeof(kRows)/sizeof(kRows[0]);i++) {
        rp_open(kRows[i].head,kRows[i].html);
        rp_until("https://b.test/t/x");
        rp_sent("https://b.test/t/x",kRows[i].want,kRows[i].rule);
        if (kRows[i].line!=NULL) {
            (void)csp_settled();
            rp_check(csp_record_has(kRows[i].line),"no such line",kRows[i].line,"the record");
        }
        rp_drop();
    }
#undef RP_ASK
}

/* A NAVIGATION keeps the word that stood when it was asked: a link's own
 * over its page's, noreferrer over both, and a meta said after the ask, in
 * the same task, not reaching it. So it does its page's address, whatever a
 * pushState makes of it after. A form's word and its page's address are
 * those that stand once that task is over. */
#define RP_LATE "var m=document.createElement('meta');m.name='referrer';m.content='no-referrer';document.head.append(m);"
#define RP_PUSH "history.pushState(0,'','/pushed')"
static void rp_go_case(void) {
#define RP_LINK(attrs) "<a id=x " attrs " href=https://b.test/to>x</a>"
    static const struct { const char *rule, *html, *act; way_policy_t head; const char *want; } kRows[]={
        {"a link",RP_LINK(""),"x.click()",WAY_POLICY_UNSAID,RP_HOME},
        {"a link, its page saying no-referrer",RP_LINK(""),"x.click()",WAY_POLICY_NO_REFERRER,"-"},
        {"a link that says unsafe-url",RP_LINK("referrerpolicy=unsafe-url"),"x.click()",WAY_POLICY_NO_REFERRER,RP_PAGE},
        {"a link's noreferrer over its own unsafe-url",RP_LINK("rel=noreferrer referrerpolicy=unsafe-url"),"x.click()",
         WAY_POLICY_UNSAFE_URL,"-"},
        {"a link, a meta after its click in the same task",RP_LINK(""),"x.click();" RP_LATE,WAY_POLICY_UNSAID,RP_HOME},
        {"a form, whose rel counts for nothing in place","<form id=x rel=noreferrer action=https://b.test/to></form>",
         "x.submit()",WAY_POLICY_UNSAID,RP_HOME},
        {"a form, which goes under a meta after its submit()","<form id=x action=https://b.test/to></form>",
         "x.submit();" RP_LATE,WAY_POLICY_UNSAID,"-"},
        {"location","<p>x</p>","location.href='https://b.test/to'",WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"location, a meta after it in the same task","<p>x</p>","location.href='https://b.test/to';" RP_LATE,
         WAY_POLICY_UNSAID,RP_HOME},
        {"open into its own window","<p>x</p>","open('https://b.test/to','_self')",WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"open into its own window, noreferrer","<p>x</p>","open('https://b.test/to','_self','noreferrer')",
         WAY_POLICY_UNSAFE_URL,"-"},
        {"location after such an open","<p>x</p>","open('https://b.test/no','_self','noreferrer');"
         "location.href='https://b.test/to'",WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"location, a pushState after it in the same task","<p>x</p>","location.href='https://b.test/to';" RP_PUSH,
         WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"a link, a pushState after its click in the same task",RP_LINK(""),"x.click();" RP_PUSH,WAY_POLICY_UNSAFE_URL,
         RP_PAGE},
        {"a form, which goes from the address a pushState after its submit() made",
         "<form id=x action=https://b.test/to></form>","x.submit();" RP_PUSH,WAY_POLICY_UNSAFE_URL,RP_HOME "pushed"},
        {"a reload, a meta after it in the same task","<p>x</p>","location.reload();" RP_LATE,WAY_POLICY_UNSAID,RP_PAGE},
        {"a reload a frame asks of the page, a meta after it in the same task",
         "<iframe id=k></iframe>","k.contentWindow.eval('top.location.reload()');" RP_LATE,WAY_POLICY_UNSAID,RP_PAGE},
    };
    for (size_t i=0;i<sizeof(kRows)/sizeof(kRows[0]);i++) {
        if (strstr(kRows[i].html,"iframe")!=NULL && !s_frames_switch) continue;
        const char *to=strstr(kRows[i].act,"reload")!=NULL ? RP_PAGE : "https://b.test/to";
        rp_open(kRows[i].head,kRows[i].html);
        for (int n=0;n<4;n++) rp_turn();
        check(g.page.tree!=NULL && frames_js(kRows[i].act),"referrer policy: the page acts");
        const yonder_trip_t *t=trip_now();
        for (int n=0;n<8 && t==NULL;n++) { rp_turn(); t=trip_now(); }
        const char *got=t!=NULL && strncmp(t->url,to,strlen(to))==0 ? rp_line(to,t->referrer,t->policy) : "no such trip";
        rp_check(os64_streq(got,kRows[i].want),got,kRows[i].want,kRows[i].rule);
        rp_drop();
    }
#undef RP_LINK
#undef RP_PUSH
}

/* THE PAGE NAVIGATES ITS FRAME: under the page's word at the ask, or a
 * link's own; the iframe's attribute is the word of its `src` alone, and a
 * form's `rel=noreferrer` counts for nothing here. */
static void rp_into_frame_case(void) {
    if (!s_frames_switch) return;
#define RP_FRAME(attrs) "<iframe id=k name=kid " attrs "></iframe>"
#define RP_K "document.getElementById('k')"
    static const struct { const char *rule, *html, *act; way_policy_t head; const char *want; } kRows[]={
        {"a frame's location, a meta after it in the same task",RP_FRAME(""),
         RP_K ".contentWindow.location.href='https://b.test/t/x';" RP_LATE,WAY_POLICY_UNSAID,RP_HOME},
        {"a frame's src, a meta after it in the same task",RP_FRAME(""),RP_K ".src='https://b.test/t/x';" RP_LATE,
         WAY_POLICY_UNSAID,RP_HOME},
        {"a frame's src, its attribute saying origin",RP_FRAME("referrerpolicy=origin"),RP_K ".src='https://b.test/t/x'",
         WAY_POLICY_UNSAFE_URL,RP_HOME},
        {"a frame's location, its attribute saying origin",RP_FRAME("referrerpolicy=origin"),
         RP_K ".contentWindow.location.href='https://b.test/t/x'",WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"a link into a frame, saying origin",
         RP_FRAME("") "<a id=x target=kid referrerpolicy=origin href=https://b.test/t/x>x</a>","x.click()",
         WAY_POLICY_UNSAFE_URL,RP_HOME},
        {"a link into a frame, a meta after its click in the same task",
         RP_FRAME("") "<a id=x target=kid href=https://b.test/t/x>x</a>","x.click();" RP_LATE,WAY_POLICY_UNSAID,RP_HOME},
        {"open into a frame, noreferrer",RP_FRAME(""),"open('https://b.test/t/x','kid','noreferrer')",
         WAY_POLICY_UNSAFE_URL,"-"},
        {"a form into a frame, whose rel counts for nothing",
         RP_FRAME("") "<form id=x target=kid rel=noreferrer method=post action=https://b.test/t/x></form>","x.submit()",
         WAY_POLICY_UNSAFE_URL,RP_PAGE},
    };
    for (size_t i=0;i<sizeof(kRows)/sizeof(kRows[0]);i++) {
        rp_open(kRows[i].head,kRows[i].html);
        for (int n=0;n<6;n++) rp_turn();
        check(g.page.tree!=NULL && frames_js(kRows[i].act),"referrer policy: the page acts on its frame");
        rp_until("https://b.test/t/x");
        rp_sent("https://b.test/t/x",kRows[i].want,kRows[i].rule);
        rp_drop();
    }
#undef RP_FRAME
#undef RP_K
}
#undef RP_LATE

/* A DOCUMENT MADE HERE: a srcdoc one names its holder, under its holder's
 * word and then its own meta's, and never the iframe's attribute; an
 * about:blank one nobody wrote names nobody, and one a script wrote names
 * its writer's address, under its word. */
static void rp_made_case(void) {
    if (!s_frames_switch) return;
#define RP_KID "<script>fetch(&quot;https://b.test/t/x&quot;)</script>"
#define RP_WRITTEN "<iframe id=f></iframe><script>var d=f.contentDocument;d.open();" \
    "d.write('<script>fetch(\"https://b.test/t/x\")<\\/script>');d.close()</script>"
    static const struct { const char *rule, *html; way_policy_t head; const char *want; } kRows[]={
        {"a srcdoc document's fetch","<iframe srcdoc='" RP_KID "'></iframe>",WAY_POLICY_UNSAID,RP_HOME},
        {"a srcdoc document's fetch, its holder saying unsafe-url","<iframe srcdoc='" RP_KID "'></iframe>",
         WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"a srcdoc document's own meta over its holder's word",
         "<iframe srcdoc='<meta name=referrer content=origin>" RP_KID "'></iframe>",WAY_POLICY_UNSAFE_URL,RP_HOME},
        {"the iframe's attribute, which is not its srcdoc document's",
         "<iframe referrerpolicy=no-referrer srcdoc='" RP_KID "'></iframe>",WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"an unwritten blank document's fetch",
         "<iframe id=f></iframe><script>f.contentWindow.fetch('https://b.test/t/x')</script>",WAY_POLICY_UNSAFE_URL,"-"},
        {"a written blank document's fetch",RP_WRITTEN,WAY_POLICY_UNSAID,RP_HOME},
        {"a written blank document's fetch, its writer saying unsafe-url",RP_WRITTEN,WAY_POLICY_UNSAFE_URL,RP_PAGE},
        {"a written blank document's fetch, its writer saying no-referrer",RP_WRITTEN,WAY_POLICY_NO_REFERRER,"-"},
    };
    for (size_t i=0;i<sizeof(kRows)/sizeof(kRows[0]);i++) {
        rp_open(kRows[i].head,kRows[i].html);
        rp_until("https://b.test/t/x");
        rp_sent("https://b.test/t/x",kRows[i].want,kRows[i].rule);
        rp_drop();
    }
#undef RP_KID
#undef RP_WRITTEN
}

/* IFRAMES THAT CAME WITH A META, all at once: each is under the metas before
 * it and not the ones after. In a frame's document they stand in the tree
 * before its first script makes the binding that hears them; in the page a
 * script puts them in together. */
static void rp_run_case(void) {
    if (!s_frames_switch) return;
#define RP_RUN "<iframe src=https://b.test/u/x></iframe><meta name=referrer content=no-referrer>" \
    "<iframe src=https://b.test/t/x></iframe>"
    static const struct { const char *rule, *html; } kRows[]={
        {"a frame's document's","<iframe srcdoc='" RP_RUN "<script>1</script>'></iframe>"},
        {"a run a script put in","<div id=d></div><script>d.innerHTML='" RP_RUN "'</script>"},
    };
    for (size_t i=0;i<sizeof(kRows)/sizeof(kRows[0]);i++) {
        char rule[200];
        rp_open(WAY_POLICY_UNSAID,kRows[i].html);
        rp_until("https://b.test/t/x");
        snprintf(rule,sizeof(rule),"%s iframe after the meta",kRows[i].rule);
        rp_sent("https://b.test/t/x","-",rule);
        snprintf(rule,sizeof(rule),"%s iframe before the meta",kRows[i].rule);
        rp_sent("https://b.test/u/x",RP_HOME,rule);
        rp_drop();
    }
#undef RP_RUN
}

/* `document.referrer` OF A DOCUMENT MADE HERE, from an https holder and an
 * http one under each policy (refpol rz1): a srcdoc one, a data: one and an
 * about:blank a script asked for are another origin's and, from https, a
 * downgrade; a blob: one is its maker's own origin's and yet a downgrade
 * from https. "O" the holder's origin, "F" its whole address, "-" none. */
static void rp_referrer_case(void) {
    if (!s_frames_switch) return;
#define RP_SAYS(end) "<p id=r>x</p><script>document.getElementById(\"r\").textContent=document.referrer||\"-\"" end
    static const char kHtml[]="<p id=out>x</p><iframe id=a srcdoc='" RP_SAYS("</script>") "'></iframe>"
        "<iframe id=b></iframe><iframe id=c src='data:text/html," RP_SAYS("</script>") "'></iframe><iframe id=d></iframe>"
        "<script>b.src=URL.createObjectURL(new Blob(['" RP_SAYS("<\\/script>") "'],{type:'text/html'}));"
        "d.contentWindow.location='about:blank'</script>";
    /* What each reads: the srcdoc, the blob:, the data:, the asked blank. */
    static const struct { way_policy_t word; const char *name, *https, *http; } kWords[]={
        {WAY_POLICY_UNSAID,"nothing","----","OFOO"},
        {WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE,"no-referrer-when-downgrade","----","FFFF"},
        {WAY_POLICY_ORIGIN,"origin","OOOO","OOOO"},
        {WAY_POLICY_STRICT_ORIGIN,"strict-origin","----","OOOO"},
        {WAY_POLICY_SAME_ORIGIN,"same-origin","-F--","-F--"},
        {WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN,"origin-when-cross-origin","O-OO","OFOO"},
        {WAY_POLICY_UNSAFE_URL,"unsafe-url","FFFF","FFFF"},
        {WAY_POLICY_NO_REFERRER,"no-referrer","----","----"},
    };
    for (size_t i=0;i<2*sizeof(kWords)/sizeof(kWords[0]);i++) {
        const bool plain=i%2!=0;
        const char *page=plain ? "http://fixture.test/dir/p?q=1" : RP_PAGE, *want=plain ? kWords[i/2].http : kWords[i/2].https;
        const char *home=plain ? "http://fixture.test/" : RP_HOME;
        rp_open_at(page,kWords[i/2].word,kHtml);
        for (int n=0;n<12;n++) rp_turn();
        check(g.page.tree!=NULL && frames_js("document.getElementById('out').textContent=d.contentDocument.referrer||'-'"),
              "referrer policy: the page reads the blank it asked for");
        char got[5]={0}, rule[200];
        for (int k=0;k<4;k++) {
            static const char *const kIds[]={"a","b","c"};
            const char *said=k<3 ? frames_text_in(frames_of(&g.page,kIds[k]),"r") : frames_text_in(&g.page,"out");
            got[k]=os64_streq(said,"-") ? '-' : os64_streq(said,home) ? 'O' : os64_streq(said,page) ? 'F' : '?';
        }
        snprintf(rule,sizeof(rule),"document.referrer of a srcdoc, a blob:, a data: and an asked blank document, from an %s "
                 "page saying %s",plain ? "http" : "https",kWords[i/2].name);
        rp_check(os64_streq(got,want),got,want,rule);
        rp_drop();
    }
#undef RP_SAYS
}

/* A PAGE READ WITH SCRIPTS OFF has no binding to say its policy: its tree's
 * metas do, the last of them (page_referrer_policy). */
static void rp_no_scripts_case(void) {
    static const struct { const char *rule, *metas, *want; } kRows[]={
        {"scripts off, no word","",RP_HOME},
        {"scripts off, a meta's word","<meta name=referrer content=no-referrer>","-"},
        {"scripts off, the later meta's","<meta name=referrer content=no-referrer>"
         "<meta name=referrer content=unsafe-url>",RP_PAGE},
    };
    for (size_t i=0;i<sizeof(kRows)/sizeof(kRows[0]);i++) {
        fake_fetch_reset();
        loop_scripts_off=true; loop_encrypted=true; loop_asked=loop_final=RP_PAGE;
        char html[256];
        snprintf(html,sizeof(html),"%s<img width=9 height=9 src=https://b.test/t/x>",kRows[i].metas);
        loop_page(html);
        s_rp_trip=pool_work.job;
        loop_scripts_off=false; loop_encrypted=false; loop_asked=loop_final=NULL;
        rp_until("https://b.test/t/x");
        rp_sent("https://b.test/t/x",kRows[i].want,kRows[i].rule);
        rp_drop();
    }
}

/* A sound asks under the document's word, and an attribute on it is none. */
static void rp_media_case(void) {
    static const way_policy_t kHeads[]={WAY_POLICY_UNSAID,WAY_POLICY_NO_REFERRER,WAY_POLICY_UNSAFE_URL};
    static const char *const kWant[]={RP_HOME,"-",RP_PAGE};
    for (size_t i=0;i<sizeof(kHeads)/sizeof(kHeads[0]);i++) {
        fake_media_on=true; fake_media_opens=0;
        rp_open(kHeads[i],"<audio referrerpolicy=origin preload=auto src=https://b.test/t/x></audio>"
                "<script>document.querySelector('audio').load()</script>");
        for (int n=0;n<40 && fake_media_opens==0;n++) {
            now_ms+=300;
            (void)loop_settle(); (void)script_turn(); players_ask_run(); media_turn();
        }
        const char *got=fake_media_opens>0 ? rp_line("https://b.test/t/x",fake_media_referrer,fake_media_policy)
                                           : "not asked for";
        rp_check(os64_streq(got,kWant[i]),got,kWant[i],"a sound's, whose attribute is not read");
        rp_drop();
        fake_media_on=false;
    }
}

/* A SCRIPT'S no-cors POST from a no-referrer page (rcc, p1-*; ffp1): it
 * names the page where the window's agent does, and is `null` where it does
 * not, to the page's own host and to another; its Referer is none by both.
 * A frame's document asks as the page does. */
static void rp_post_case(void) {
#define RP_POST "<script>for (var h of ['fixture','b']) fetch('https://'+h+'.test/post'," \
    "{mode:'no-cors',method:'POST',body:'x'}).catch(function(){})</script>"
    static const char *const kTo[]={"https://fixture.test/post","https://b.test/post"};
    for (int naming=0;naming<2;naming++)
        for (int frame=0;frame<=(s_frames_switch ? 1 : 0);frame++) {
            char rule[200];
            rp_open(WAY_POLICY_NO_REFERRER,frame ? "<iframe srcdoc=\"" RP_POST "\"></iframe>" : RP_POST);
            g.way.identity=naming ? &s_naming_identity : &s_window_identity;
            rp_until(kTo[1]);
            for (size_t t=0;t<2;t++) {
                char said[WAY_ORIGIN_TEXT_MAX]="not asked for";
                for (int i=0;i<nrequest_jobs;i++)
                    if (os64_streq(request_jobs[i].job->url,kTo[t]) &&
                        !way_origin_header(&request_jobs[i].job->request,kTo[t],said,sizeof(said)))
                        strcpy(said,"-");
                snprintf(rule,sizeof(rule),"a %s's no-cors POST to %s, by an agent that %s",frame ? "frame" : "page",
                         kTo[t],naming ? "names it" : "does not");
                rp_check(os64_streq(said,naming ? "https://fixture.test" : "null"),said,
                         naming ? "https://fixture.test" : "null",rule);
                rp_sent(kTo[t],"-",rule);
            }
            rp_drop();
        }
    g.way.identity=&s_window_identity;
#undef RP_POST
}

static void referrer_policy_cases(void) {
    rp_post_case();
    rp_media_case();
    rp_kinds_case();
    rp_words_case();
    rp_meta_case();
    rp_go_case();
    rp_into_frame_case();
    rp_made_case();
    rp_run_case();
    rp_referrer_case();
    rp_no_scripts_case();
}
