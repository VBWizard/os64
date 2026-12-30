/* A FRAME'S WEB FONTS (IFRAME.md F.9.6; yonder.c § The page's web fonts):
 * each frame's document has a table of its own, made by its layout,
 * fetched under the frame's identity, origin and referrer, drawn in the
 * frame alone, freed with its document; the root keeps the static s_web.
 * Included by test_yonder_scripts_host.c, after the frames' layout cases
 * whose helpers it uses. */

/* The system's families as webfont_cases makes them: serif and mono are
 * Test Serif, sans Test Sans. Page faces open from the bytes "A" and "M". */
static void frames_fonts_begin(void) {
    static const uint8_t serif='S', sans='A';
    os64_font_family_spec_t specs[OS64_FONT_FAMILY_COUNT]={0};
    for (size_t f=0;f<OS64_FONT_FAMILY_COUNT;f++)
        for (size_t st=0;st<OS64_FONT_FAMILY_STYLES;st++)
            specs[f].styles[st]=(os64_font_source_t){OS64_FONT_SOURCE_OUTLINE,
                f==OS64_FONT_FAMILY_SANS ? &sans : &serif,1};
    check(os64_font_family_cache_create(probe_text,specs,&s_faces.families,NULL,NULL)==OS64_FONT_OK,
          "frames fonts: the system's families");
    s_faces.text=probe_text;
    probe_web=true;
}
static void frames_fonts_end(void) {
    probe_web=false;
    os64_font_family_cache_destroy(s_faces.families);
    s_faces.families=NULL; s_faces.text=NULL;
}
/* A page with frames, its own faces asked for as the window's first layout
 * would (the probe lays it out before the pool is there). */
static void frames_fonts_page(const char *html, const char *url) {
    frames_load_page(html,url,true);
    webfonts_feed(&g.page,&s_web,true);
    (void)frames_load_settle(NULL);
    frames_resources();
    (void)frames_lay_all();
}
static void frames_fonts_drop(void) {
    webfonts_leave();
    frames_load_drop();
    check(nfont_jobs==0,"frames fonts: the page's drop leaves no font out");
    while (nfont_jobs>0) os64_free(font_jobs[--nfont_jobs].job);
}
/* The font job of table `table` (0: the page on screen's) whose address
 * ends with `tail`, or NULL. */
static yonder_webfont_job_t *frames_font_job(uint64_t table, const char *tail) {
    for (int i=0;i<nfont_jobs;i++) {
        yonder_webfont_job_t *job=font_jobs[i].job;
        size_t a=strlen(job->url),b=strlen(tail);
        if (job->table==table && a>=b && strcmp(job->url+a-b,tail)==0) return job;
    }
    return NULL;
}
/* That job answered: an SFNT of `bytes`, or no file and `why`. */
static bool frames_font_land(uint64_t table, const char *tail, const char *bytes, const char *why) {
    for (int i=0;i<nfont_jobs;i++) {
        yonder_webfont_job_t *job=font_jobs[i].job;
        size_t a=strlen(job->url),b=strlen(tail);
        if (job->table!=table || a<b || strcmp(job->url+a-b,tail)!=0) continue;
        os64_work_id_t id=font_jobs[i].id;
        font_jobs[i]=font_jobs[--nfont_jobs];
        yonder_webfont_t *got=os64_calloc(1,sizeof(*got));
        if (bytes!=NULL) {
            got->ok=true; got->len=got->got=strlen(bytes); got->sfnt=os64_malloc(got->len);
            memcpy(got->sfnt,bytes,got->len); got->container=YONDER_FONT_SFNT; got->fetched=true;
        } else {
            os64_strcopy(got->why,sizeof(got->why),why);
        }
        reaped(id,job,got);
        return true;
    }
    return false;
}
/* The font the first text box under `id` in `c`'s tree was drawn in, 0 for
 * none. */
static uint64_t frames_text_font(const Page *c, const char *id) {
    const os64_html_node_t *n=c!=NULL && c->tree!=NULL ? probe_id_in(c->way.doc,id) : NULL;
    const flow_box_t *top=n!=NULL ? flow_box_for(c->tree,n) : NULL;
    for (const flow_box_t *b=top;b!=NULL;) {
        if (b->kind==FLOW_BOX_TEXT && b->run!=NULL) {
            os64_text_run_view_t v;
            if (os64_text_run_view(b->run,&v)==OS64_FONT_OK && v.glyph_count>0) return v.glyphs[0].font_identity;
        }
        if (b->first) { b=b->first; continue; }
        while (b!=NULL && b!=top && b->next==NULL) b=b->parent;
        b=b!=NULL && b!=top ? b->next : NULL;
    }
    return 0;
}
/* The Sec-Fetch-Site a font job's fetch writes from its metadata. */
static const char *frames_font_site(const yonder_webfont_job_t *job) {
    static char lines[1024], site[32];
    way_metadata_t m=job->hooks.metadata;
    way_origin_t to;
    way_origin_of(job->url,0,&to);
    way_metadata_hop(&m,&to);
    site[0]='\0';
    if (!way_identity_lines(NULL,&m,&to,0,lines,sizeof(lines))) return site;
    const char *at=strstr(lines,"Sec-Fetch-Site: ");
    if (at!=NULL) {
        at+=strlen("Sec-Fetch-Site: ");
        size_t n=strcspn(at,"\r\n");
        if (n<sizeof(site)) { memcpy(site,at,n); site[n]='\0'; }
    }
    return site;
}
/* A cancel the pool notices too late: the job stays out, to finish. */
static unsigned frames_fonts_late_cancels;
static bool frames_fonts_cancel_late(os64_work_id_t id) {
    for (int i=0;i<nfont_jobs;i++)
        if (font_jobs[i].id==id) { frames_fonts_late_cancels++; return true; }
    return false;
}
/* Recount what the frames own independently of the charging helpers. */
static size_t frames_key_bytes(const WebFontKey *key) {
    return sizeof(*key)+key->nranges*sizeof(garb_unicode_range_t);
}
static bool frames_fonts_counts_true(const Page *root) {
    int32_t files=0; size_t held=0, bytes=0;
    for (const Page *p=frames_next_in(root,root);p!=NULL;p=frames_next_in(root,p)) {
        if (p->web==NULL) continue;
        files+=p->web->nfiles; held+=p->web->held_bytes;
        const WebFonts *t=p->web;
        bytes+=sizeof(*t)+(t->sets!=NULL ? sizeof(*t->sets) : 0);
        for(int i=0;i<t->nhandles;i++) bytes+=frames_key_bytes(t->handles[i].key);
        for(int i=0;i<t->nrefused;i++) bytes+=frames_key_bytes(t->refused[i]);
        for(int i=0;i<t->nretried;i++) bytes+=frames_key_bytes(t->retried[i]);
    }
    return root->frame_font_files==files && root->frame_font_held==held && root->frame_font_bytes==bytes;
}
/* page_fonts asked `n` times for `family` of `p`, as a canvas would between
 * layouts; whether every answer was OK. */
static bool frames_fonts_ask(Page *p, const char *family, int n) {
    flow_family_name_t name={family,(uint32_t)strlen(family)};
    flow_family_list_t families={.names=&name,.count=1,.generic=FLOW_GENERIC_SERIF};
    bool ok=true;
    for (int i=0;i<n;i++) {
        os64_text_font_t *const *list=NULL; size_t count=0; os64_font_face_info_t info;
        ok&=page_fonts(p,&families,false,false,16,&list,&count,&info)==OS64_FONT_OK && count>0;
    }
    return ok;
}

#define FFONTS_ROOT \
    "<!doctype html><style>@font-face{font-family:Web;src:url(a.ttf)}#p{font-family:Web}#q{font-family:Mine}</style>" \
    "<p id=p>parent</p><p id=q>parent</p><p id=out>-</p><p>padding</p><p>padding</p>"
#define FFONTS_FRAME_MINE "<style>@font-face{font-family:Mine;src:url(b.ttf)}#x{font-family:Mine}</style><p id=x>frame</p>"
#define FFONTS_BOX "style='width:300px;height:150px'"

static void frames_fonts_frameless(void) {
    /* A frameless page (and every page with the switch off): no table is
     * made, and asking for its fonts allocates no more than the system's
     * lookup does, reads no clock and moves no revision (E). */
    const char *html_type="Content-Type: text/html\r\n";
    uint64_t tables=s_web_tables;
    if (!s_frames_switch) {
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
        frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    } else {
        frames_fonts_page(FFONTS_ROOT,"https://fixture.test/page");
    }
    check(frames_font_land(0,"a.ttf","A",NULL) && s_web.files[0].state==WF_READY,"frames fonts: frameless, its face lands");
    pictures_settle();
    /* The system's family lookup allocates what it always has: one
     * lookup's worth a call, no more. */
    size_t made=attempts;
    (void)frames_fonts_ask(&g.page,"Web",1);
    size_t one=attempts-made;
    made=attempts;
    uint64_t now_was=now_reads, rev=s_layout_resources.fonts;
    bool asked=frames_fonts_ask(&g.page,"Web",1000);
    check(asked && attempts-made==1000*one && now_reads==now_was &&
          s_layout_resources.fonts==rev && s_web_tables==tables && g.page.first_child==NULL &&
          g.page.frame_font_files==0 && g.page.frame_font_bytes==0,
          s_frames_switch ? "frames fonts: a frameless page makes no table; its lookups allocate no more, read no clock, "
                            "move no revision"
                          : "frames fonts (frames off): no frame, no table; lookups allocate no more, read no clock");
    frames_fonts_drop();
}

/* A FRAME'S HOST AFTER A RESTAGE (yonder.c page_host): a script's change
 * gives the frame's Page a serial of its own, and what the frame's sheets
 * owe its scripts still reaches its member: a `<link>` the frame's script
 * inserts hears `load` and `error` (owed the member, run in the frame's
 * turn), and the sheets the frame's document adopts are found. */
static void frames_restage_host_cases(void) {
    const char *html_type="Content-Type: text/html\r\n";
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<p id=x>-</p><script>onmessage=function(e){var l=document.createElement('link');"
                "if(e.data=='p.css'){l.rel='preload';l.as='style'}else l.rel='stylesheet';l.href=e.data;"
                "l.addEventListener('load',function(){x.textContent+='load,'});"
                "l.addEventListener('error',function(){x.textContent+='error,'});"
                "document.head.appendChild(l)}</script>");
    frames_load_page("<script></script><iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    Page *a=frames_of(&g.page,"a");
    uint64_t admitted=a!=NULL ? a->serial : 0;
    check(a!=NULL && a->frame_host!=NULL && a->tree!=NULL && os64_streq(frames_text_in(a,"x"),"-"),
          "frames restage: the frame is admitted and laid out");
    check(frames_js("document.getElementById('a').contentWindow.postMessage('s.css','*')"),
          "frames restage: the frame is told to insert a sheet");
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->serial!=admitted && sheet_land("s.css","p{color:red}"),
          "frames restage: the sheet is asked for under the frame's new serial, and lands");
    frames_scripts_settle();
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"-load,"),
          "frames restage: the inserted sheet's load reaches the frame's script");
    check(frames_js("document.getElementById('a').contentWindow.postMessage('bad.css','*')"),
          "frames restage: the frame is told to insert a sheet that fails");
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    check(sheet_land("bad.css",NULL),"frames restage: the failing sheet is asked for, and fails");
    frames_scripts_settle();
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"-load,error,"),
          "frames restage: and its error reaches the frame's script");
    fake_answer(NULL,"https://fixture.test/p.css",200,"Content-Type: text/css\r\n","p{color:blue}");
    check(frames_js("document.getElementById('a').contentWindow.postMessage('p.css','*')"),
          "frames restage: the frame is told to insert a style preload");
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    check(style_worker_land("p.css",true),"frames restage: the preload is asked for, and lands");
    frames_scripts_settle();
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"-load,error,load,"),
          "frames restage: and its load reaches the frame's script");
    frames_load_drop();

    bool shadow=s_shadow_dom;
    s_shadow_dom=true;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<style>p{display:block;width:10px}</style><p id=x>x</p><script>onmessage=function(){"
                "var s=new CSSStyleSheet();s.replaceSync('#x{width:77px}');document.adoptedStyleSheets=[s];"
                "document.body.appendChild(document.createElement('p'))}</script>");
    frames_load_page("<script></script><iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    admitted=a!=NULL ? a->serial : 0;
    const flow_box_t *x=frames_box_in(a,"x");
    check(x!=NULL && x->rect.w==(int32_t)zoomed_px(10,g.page.laid_zoom),"frames restage: adopted: the frame is laid out by its own sheet");
    check(frames_js("document.getElementById('a').contentWindow.postMessage('adopt','*')"),
          "frames restage: adopted: the frame is told to adopt a sheet");
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    x=frames_box_in(a,"x");
    check(a!=NULL && a->serial!=admitted && x!=NULL && x->rect.w==(int32_t)zoomed_px(77,g.page.laid_zoom),
          "frames restage: adopted: the sheet the frame's document adopted is found after its restage");
    frames_load_drop();
    s_shadow_dom=shadow;
}
static void frames_fonts_cases(void) {
    const char *html_type="Content-Type: text/html\r\n";
    uint64_t started_cycles=s_started_cycles;
    int64_t started_us=s_started_us, step_was=clock_step;
    frames_fonts_begin();
    frames_fonts_frameless();
    if (!s_frames_switch) {
        frames_fonts_end();
        return;
    }
    frames_budget(false);

    /* The CSS query, source hint and actual draw must agree. A page that
     * sees a variation query succeed can discard its static fallback. */
    {
        const char *css="<style>@font-face{font-family:Plain;src:url(plain.ttf)}"
            "@font-face{font-family:Axes;src:url(switch.woff2) format('woff2-variations')}"
            "#probe{font-family:Plain}@supports (font-variation-settings:normal){"
            "#probe{font:410.5 16px Axes;font-variation-settings:'wght' 720.5,'LIFT' 0.5}}"
            "</style><p id=probe>A</p><p id=answer>-</p><script>"
            "document.getElementById('answer').textContent=''+CSS.supports('font-variation-settings','normal')"
            "+','+CSS.supports('(font-variation-settings:normal)')+','+CSS.supports('font-tech(variations)');"
            "</script>";
        char html[1024];
        snprintf(html,sizeof(html),"%s<iframe id=child src=axes.html " FFONTS_BOX "></iframe>",css);
        fake_answer(NULL,"https://fixture.test/axes.html",200,html_type,css);
        frames_load_page(html,"https://fixture.test/page",true);
        webfonts_feed(&g.page,&s_web,true);
        frames_scripts_settle();
        s_frames_owed=true;
        frames_resources();
        (void)frames_lay_all();
        Page *child=frames_of(&g.page,"child");
        uint64_t root_fallback=frames_text_font(&g.page,"probe"),child_fallback=frames_text_font(child,"probe");
        check(child && child->web && root_fallback && child_fallback &&
              os64_streq(frames_text_in(&g.page,"answer"),"true,true,true") &&
              os64_streq(frames_text_in(child,"answer"),"true,true,true"),
              "variation queries agree in root and child");
        check(nfont_jobs==2 && frames_font_land(0,"switch.woff2","V",NULL) &&
              child && child->web && frames_font_land(child->web->serial,"switch.woff2","V",NULL),
              "variation override selects the legacy variation source in both documents");
        pictures_settle();
        (void)frames_lay_all();
        child=frames_of(&g.page,"child");
        uint64_t root_drawn=frames_text_font(&g.page,"probe"),child_drawn=frames_text_font(child,"probe");
        check(root_drawn && root_drawn!=root_fallback && child_drawn && child_drawn!=child_fallback,
              "the variable face replaces fallback in both documents");
        diag_fonts(&g.page);
        diag_frames(&g.page);
        check(frames_record_count("Axes -> Test Sans weight=410.5 web=410.5 run GSUB=absent wght=720.5 LIFT=0.5")==2,
              "root and child report the requested weights and retained file-order axes");
        if(child && child->web && child->web->nfiles==1 && child->web->files[0].base) {
            garb_font_face_t face={.weight_unclamped=true};
            bool room=false;
            os64_text_font_t *light=webfonts_handle(child,child->web,0,&face,27,OS64_FONT_HINT_NORMAL,
                                                   flow_legacy_request(false),&room);
            size_t before=g.page.frame_font_bytes;
            os64_text_font_t *bold=webfonts_handle(child,child->web,0,&face,27,OS64_FONT_HINT_NORMAL,
                                                  flow_legacy_request(true),&room);
            check(light && bold && light!=bold && g.page.frame_font_bytes==before+sizeof(WebFontKey) &&
                  frames_fonts_counts_true(&g.page),"frames fonts: a distinct weight owns a separate key");
        } else check(false,"frames fonts: child variable face ready");
        frames_fonts_drop();
    }

    // A frame may declare a source the resolver skips. Snapshot the
    // fallback before arrival, then the actual joined run on the next write.
    fake_answer(NULL,"https://fixture.test/face.html",200,html_type,
                "<style>@font-face{font-family:Joined;src:url(hidden.woff2?opaque) format('woff2-unsupported'),url(join.woff2) format('woff2')}"
                "p{font:16px Joined}</style><p>fi</p>");
    frames_fonts_page("<iframe id=sample src=face.html " FFONTS_BOX "></iframe>", "https://fixture.test/page");
    Page *sample=frames_of(&g.page,"sample");
    int queued=nfont_jobs;
    diag_frames(&g.page);
    check(sample && queued==1 && nfont_jobs==queued && frames_record_count("Joined: format(woff2-unsupported) skipped")==1 &&
          frames_record_count("Joined: pending")==1 && frames_record_count("Joined -> Test Sans\n")==1 &&
          frames_record_count("hidden.woff2")==0 && frames_record_count("join.woff2")==0,
          "frame font snapshot: skipped source, pending file and fallback, without fetching or printing URLs");
    check(font_land_bytes("join.woff2",flow_test_ligatures,sizeof(flow_test_ligatures),NULL),
          "frame font snapshot: synthetic face arrives");
    (void)frames_lay_all();
    diag_frames(&g.page);
    check(frames_record_count("Joined: pending")==0 && frames_record_count("Joined -> Test Sans\n")==0 &&
          frames_record_count("Joined: open SFNT (108 bytes)")==1 &&
          frames_record_count("Joined -> Test Sans (joined ASCII)")==1,
          "frame font snapshot: new face and joined run replace old answers");
    frames_fonts_drop();

    // A long list of sources in an earlier frame, and unrelated subsets
    // on both sides of the requested face, must not hide its format.
    {
        char docs[2][12288];
        for (int frame=0;frame<2;frame++) {
            char *doc=docs[frame];
            strcpy(doc,"<style>");
            for (int i=0;i<(frame ? 86 : 73);i++) {
                if (frame && i==42)
                    strcat(doc,"@font-face{font-family:Wanted;src:url(real) format('woff2-unsupported')}");
                else
                    strcat(doc,"@font-face{font-family:Wanted;src:url(unused) format('woff2-unsupported');unicode-range:U+400-4ff}");
            }
            strcat(doc,"p{font:16px Wanted}</style><p>fi</p>");
            fake_answer(NULL,frame ? "https://fixture.test/many2.html" : "https://fixture.test/many1.html",
                        200,html_type,doc);
        }
        frames_fonts_page("<iframe src=many1.html " FFONTS_BOX "></iframe>"
                          "<iframe src=many2.html " FFONTS_BOX "></iframe>", "https://fixture.test/page");
        diag_frames(&g.page);
        check(nfont_jobs==0 && frames_record_count("source budget reached")==2 &&
              frames_record_count("Wanted: format(woff2-unsupported) skipped")==48 &&
              frames_record_count("face 43 source 1: Wanted: format(woff2-unsupported) skipped\n")==1,
              "frame font snapshot: each frame gets room for its sampled family and matching range");
        frames_fonts_drop();
    }

    /* The parent declares Web, a frame declares Mine; another frame names
     * Web and declares nothing. Each document draws in its own faces. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<style>#y{font-family:Web}</style><p id=y>frame</p>");
    uint64_t tables=s_web_tables;
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>"
                      "<iframe id=b src=g.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    Page *a=frames_of(&g.page,"a"), *b=frames_of(&g.page,"b");
    yonder_webfont_job_t *fj=a!=NULL && a->web!=NULL ? frames_font_job(a->web->serial,"b.ttf") : NULL;
    check(a!=NULL && b!=NULL && a->tree!=NULL && b->tree!=NULL && a->web!=NULL && a->web->serial==tables+1 &&
          s_web_tables==tables+1 && a->web->nfiles==1 && os64_streq(a->web->files[0].url,"https://fixture.test/b.ttf") &&
          a->web->files[0].state==WF_WAITING && s_web.nfiles==1 &&
          os64_streq(s_web.files[0].url,"https://fixture.test/a.ttf") && b->web==NULL && page_web(b)==NULL &&
          page_web(a)==a->web && page_web(&g.page)==&s_web,
          "frames fonts: the frame's layout makes its table, the page's stays the page's, a frame with no face has none");
    check(fj!=NULL && fj->generation==a->identity && fj->hooks.metadata.dest==WAY_DEST_FONT &&
          os64_streq(fj->hooks.referrer,"https://fixture.test/f.html") &&
          frames_origin_is(&fj->hooks.metadata.origin,"https","fixture.test") && frames_font_job(0,"b.ttf")==NULL,
          "frames fonts: the frame's face is asked for under its identity and serial, from its document");
    check(frames_fonts_counts_true(&g.page) && g.page.frame_font_files==1,
          "frames fonts: the root counts what its frames' tables keep");
    /* page_web makes nothing and costs no allocation (C). */
    size_t made=attempts;
    bool none=true;
    for (int i=0;i<1000;i++) none&=page_web(b)==NULL;
    check(none && attempts==made && s_web_tables==tables+1,"frames fonts: a lookup makes no table and allocates nothing");

    uint64_t sys=frames_text_font(a,"x"), root_sys=text_font_of("q");
    uint64_t roots=s_root_layouts;
    a->frame_owed=false; s_web.moved=false;
    check(sys!=0 && frames_font_land(a->web->serial,"b.ttf","M",NULL) && a->web->files[0].state==WF_READY &&
          a->frame_owed && !s_web.moved && a->web->waiting==0 && a->web->in_flight==0,
          "frames fonts: the frame's face arrives into its table and marks the frame, not the page on screen");
    (void)frames_lay_all();
    uint64_t mine=frames_text_font(a,"x");
    check(mine!=0 && mine!=sys && s_root_layouts==roots,
          "frames fonts: the frame is laid out again in its face; the page on screen is not");
    check(frames_font_land(0,"a.ttf","A",NULL) && s_web.moved,"frames fonts: the page's face arrives");
    pictures_settle();
    (void)frames_lay_all();
    check(text_font_of("p")!=root_sys && text_font_of("q")==root_sys && frames_text_font(b,"y")!=text_font_of("p") && frames_text_font(b,"y")!=0 && frames_text_font(a,"x")==mine,
          "frames fonts: the parent draws in its face, not the frame's; the frame naming the parent's family draws in neither");

    /* A frame's lookup short of memory is said on no record: not the page
     * on screen's, not a page arriving's (a frame's own record is F.11's). */
    s_arriving.families.short_of_memory=false; s_web.laying.short_of_memory=false;
    uint64_t short_rev=s_layout_resources.fonts;
    cut_arm(&engine_cut, attempts+1);
    webfonts_layout_copied(a,a->tree);
    cut_disarm(&engine_cut);
    check(s_layout_resources.fonts>short_rev && !s_arriving.families.short_of_memory && !s_web.laying.short_of_memory,
          "frames fonts: a frame's lookup short of memory flags neither the page's record nor an arriving one's");

    /* THE COUNTING CASES. A frame laid out between two of its root's
     * layouts: the root's next layout grafts, its digest, met set and the
     * revision unmoved (6); and asked again between them, the root counts
     * its characters no more (A). */
    os64_html_set_text(g.page.way.doc,probe_id("out")->first_child,"warm",4);
    (void)script_rebuild();
    os64_html_set_text(g.page.way.doc,probe_id("out")->first_child,"mraw",4);
    check(script_rebuild() && last_graft_profile.reused>0,"frames fonts: the page's change grafts");
    uint64_t rev=s_layout_resources.fonts, digest=s_layout_resources.font_faces, counted=s_webfonts_counted;
    static uint64_t met_was[0x110000/64];
    memcpy(met_was,s_web_sets.met,sizeof(met_was));
    uint64_t frame_laid=s_frames_laid;
    frame_owes(a);
    (void)frames_lay_all();
    check(s_frames_laid==frame_laid+1 && frames_fonts_ask(&g.page,"Web",3) && s_webfonts_counted==counted,
          "frames fonts: after a frame's layout the page's characters are not counted again");
    os64_html_set_text(g.page.way.doc,probe_id("out")->first_child,"wram",4);
    check(script_rebuild() && last_graft_profile.reused>0 && s_layout_resources.fonts==rev &&
          s_layout_resources.font_faces==digest && !memcmp(met_was,s_web_sets.met,sizeof(met_was)),
          "frames fonts: a frame laid out between the page's layouts leaves its graft, digest, met set and revision");

    /* Workers stopping: the frame's file out fails, as the page's does. */
    frames_fonts_drop();
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<style>@font-face{font-family:Mine;src:url(b.ttf),url(c.ttf)}#x{font-family:Mine}</style><p id=x>frame</p>");
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->web!=NULL && frames_font_job(a->web->serial,"b.ttf")!=NULL,"frames fonts: out before the workers stop");
    webfonts_orphaned();
    check(a->web->files[0].state==WF_FAILED && a->web->waiting==0 && a->web->in_flight==0 && a->frame_owed,
          "frames fonts: the workers stopping fail the frame's file and mark it for its next source");
    while (nfont_jobs>0) os64_free(font_jobs[--nfont_jobs].job);
    (void)frames_lay_all();
    check(a->web->nfiles==2 && frames_font_job(a->web->serial,"c.ttf")!=NULL,
          "frames fonts: its next source is asked for by its next layout");
    /* The frame's raw failure detail stays out of the root's failures. */
    check(frames_font_land(a->web->serial,"c.ttf",NULL,"HTTP 404") && a->web->files[1].state==WF_FAILED &&
          frames_record_count("c.ttf")==0,
          "frames fonts: a frame failure adds no URL to the page record");
    diag_frames(&g.page);
    check(frames_record_count("Mine: failed")==2 && frames_record_count("c.ttf")==0,
          "frame font snapshot: both broken sources reported by state");
    frames_fonts_drop();

    /* HELD for room, then opened after its frame's next layout; a refused
     * layout fails what is held. The file the feed opens after the layout
     * is owed the layout after that, which the same walk's mark keeps: the
     * frame then DRAWS in it. */
    for (int refuse=0;refuse<2;refuse++) {
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
        frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
        a=frames_of(&g.page,"a");
        uint64_t fallback=frames_text_font(a,"x");
        font_open_refusals=1;
        check(a!=NULL && a->web!=NULL && frames_font_land(a->web->serial,"b.ttf","M",NULL) &&
              a->web->files[0].state==WF_HELD && a->web->held_bytes==1 && g.page.frame_font_held==1 && a->frame_owed,
              "frames fonts: refused for room, the frame's file is held, on its table and its root, and the frame marked");
        geometry_refuse_layout=refuse;
        bool again=frames_lay_out();
        geometry_refuse_layout=false;
        check(refuse ? a->web->files[0].state==WF_FAILED : a->web->files[0].state==WF_READY,
              refuse ? "frames fonts: a refused layout of the frame fails what it held"
                     : "frames fonts: the frame's next layout opens what it held");
        check(a->web->held_bytes==0 && g.page.frame_font_held==0 && frames_fonts_counts_true(&g.page),
              "frames fonts: and the held bytes are given back");
        if (!refuse) {
            check(again && a->frame_owed && s_frames_layout_owed && frames_text_font(a,"x")==fallback,
                  "frames fonts: the file the feed opened is owed the frame's next layout, the walk's mark kept");
            (void)frames_lay_all();
            uint64_t drawn=frames_text_font(a,"x");
            check(drawn!=0 && drawn!=fallback && !a->frame_owed,
                  "frames fonts: and the frame's next layout draws in the face it held");
        }
        frames_fonts_drop();
    }
    /* Past the bytes the root's frames hold together, a frame's file
     * refused room fails, its own table empty. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    a=frames_of(&g.page,"a");
    g.page.frame_font_held=WEBFONT_HELD_MAX;
    font_open_refusals=1;
    check(a!=NULL && a->web!=NULL && frames_font_land(a->web->serial,"b.ttf","M",NULL) &&
          a->web->files[0].state==WF_FAILED && a->web->held_bytes==0 && g.page.frame_font_held==WEBFONT_HELD_MAX,
          "frames fonts: past the bytes the tree's frames hold, a frame's file refused room fails");
    font_open_refusals=0;
    g.page.frame_font_held=0;
    frames_fonts_drop();
    /* A SIZE refused for room gets its one more layout, after the layout
     * that refused it, and draws in the face. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    a=frames_of(&g.page,"a");
    {
        uint64_t fallback=frames_text_font(a,"x");
        check(a!=NULL && a->web!=NULL && frames_font_land(a->web->serial,"b.ttf","M",NULL) &&
              a->web->files[0].state==WF_READY && a->frame_owed,
              "frames fonts: room: the frame's face is in");
        font_like_refusals=1000;            /* every open of a size in this layout */
        bool again=frames_lay_out();
        font_like_refusals=0;
        check(again && a->frame_owed && s_frames_layout_owed && frames_text_font(a,"x")==fallback &&
              a->web->nretried==1,
              "frames fonts: a size refused for room is owed the frame's next layout, the walk's mark kept");
        (void)frames_lay_all();
        uint64_t drawn=frames_text_font(a,"x");
        check(drawn!=0 && drawn!=fallback && !a->frame_owed,
              "frames fonts: and that layout draws the size in the face");
    }
    frames_fonts_drop();

    /* A blob: face a frame's script inserts after the frame was laid out:
     * the restage gives the frame's Page a serial of its own, and the
     * entry still comes from the frame's member's store; then a blob:
     * picture it inserts after that restage, likewise. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<style>#x{font-family:Blob}</style><p id=x>frame</p><script>var u,n=0;"
                "onmessage=function(){if(n++==0){u=URL.createObjectURL(new Blob(['M'],{type:'font/ttf'}));"
                "var s=document.createElement('style');s.textContent='@font-face{font-family:Blob;src:url('+u+')}';"
                "document.head.appendChild(s)}else{var i=document.createElement('img');"
                "i.src=URL.createObjectURL(new Blob(['RASTER'],{type:'image/png'}));document.body.appendChild(i)}}"
                "</script>");
    frames_load_page("<script></script><iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page",true);
    webfonts_feed(&g.page,&s_web,true);
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    uint64_t admitted=a!=NULL ? a->serial : 0, fallback=frames_text_font(a,"x");
    check(a!=NULL && a->frame_host!=NULL && a->tree!=NULL && a->web==NULL && fallback!=0,
          "frames fonts: blob: the frame is admitted and laid out, naming no face yet");
    check(frames_js("document.getElementById('a').contentWindow.postMessage('face','*')"),
          "frames fonts: blob: the frame is told to insert its face");
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    yonder_webfont_job_t *bj=NULL;
    for (int i=0;a!=NULL && a->web!=NULL && i<nfont_jobs;i++)
        if (font_jobs[i].job->table==a->web->serial && strncmp(font_jobs[i].job->url,"blob:",5)==0) bj=font_jobs[i].job;
    check(a!=NULL && a->serial!=admitted && bj!=NULL && bj->blob!=NULL,
          "frames fonts: blob: the face, asked for after the frame's restage, takes its entry from the frame's store");
    check(bj!=NULL && frames_font_land(a->web->serial,bj->url+5,"M",NULL) && a->web->files[0].state==WF_READY,
          "frames fonts: blob: the face lands");
    (void)frames_lay_all();
    uint64_t drawn=frames_text_font(a,"x");
    check(drawn!=0 && drawn!=fallback,"frames fonts: blob: and the frame draws in it");
    check(frames_js("document.getElementById('a').contentWindow.postMessage('picture','*')"),
          "frames fonts: blob: the frame is told to insert a picture");
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    const yonder_picture_job_t *picj=frames_picture_out();
    check(picj!=NULL && picj->generation==a->identity && strncmp(picj->url,"blob:",5)==0 && picj->blob!=NULL,
          "frames fonts: blob: a picture asked for after the restage takes its entry from the frame's store");
    if (pool_work.job!=NULL) { pool_work.release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
    frames_fonts_drop();
    frames_restage_host_cases();

    /* A commit frees the table; the next document makes its own under a
     * new serial. Committed twice with the first job out, that job, coming
     * back, names no table and touches none (B). */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
    fake_answer(NULL,"https://fixture.test/two.html",200,html_type,
                "<style>@font-face{font-family:Mine;src:url(two.ttf)}#x{font-family:Mine}</style><p id=x>two</p>");
    fake_answer(NULL,"https://fixture.test/three.html",200,html_type,
                "<style>@font-face{font-family:Mine;src:url(three.ttf)}#x{font-family:Mine}</style><p id=x>three</p>");
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    a=frames_of(&g.page,"a");
    uint64_t first=a!=NULL && a->web!=NULL ? a->web->serial : 0;
    pool_cancel_hook=frames_fonts_cancel_late;
    unsigned late=frames_fonts_late_cancels;
    check(first!=0 && frames_js("document.getElementById('a').src='two.html'"),"frames fonts: src set");
    (void)frames_load_settle(NULL); frames_resources();
    check(a->web==NULL && g.page.frame_font_files==0 && g.page.frame_font_bytes==0 && frames_fonts_late_cancels==late+1,
          "frames fonts: a commit frees the frame's table, its file cancelled, its counts given back");
    (void)frames_lay_all();
    uint64_t second=a->web!=NULL ? a->web->serial : 0;
    check(second!=0 && second!=first && frames_font_job(second,"two.ttf")!=NULL,
          "frames fonts: the next document's layout makes its own table under a new serial");
    check(frames_js("document.getElementById('a').src='three.html'"),"frames fonts: src set again");
    (void)frames_load_settle(NULL); frames_resources(); (void)frames_lay_all();
    uint64_t third=a->web!=NULL ? a->web->serial : 0;
    pool_cancel_hook=NULL;
    a->frame_owed=false;
    s_frames_layout_owed=false;
    int32_t files=a->web!=NULL ? a->web->nfiles : -1, waiting=a->web!=NULL ? a->web->waiting : -1;
    uint64_t revision=s_layout_resources.fonts;
    int out=nfont_jobs, root_waiting=s_web.waiting;
    check(third!=0 && third!=second && frames_font_land(first,"b.ttf","M",NULL) && nfont_jobs==out-1 &&
          a->web->serial==third && a->web->nfiles==files && a->web->waiting==waiting && !a->frame_owed &&
          !s_frames_layout_owed && s_layout_resources.fonts==revision && s_web.waiting==root_waiting,
          "frames fonts: a job of a table two commits gone comes back and touches no table, mark or revision");
    check(frames_font_land(second,"two.ttf","M",NULL) && a->web->waiting==waiting && !a->frame_owed,
          "frames fonts: and so does the one of the table between");
    frames_fonts_drop();

    /* A departure frees the table too. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    unsigned cancels=font_cancels;
    check(frames_js("document.getElementById('a').remove()"),"frames fonts: the iframe removed");
    for (int i=0;i<8 && g.page.first_child!=NULL;i++) frames_turn();
    check(g.page.first_child==NULL && font_cancels==cancels+1 && g.page.frame_font_files==0 &&
          g.page.frame_font_bytes==0 && g.page.frame_font_held==0,
          "frames fonts: a frame's departure cancels its file and gives its counts back");
    frames_fonts_drop();

    /* A face with a range gives the frame's table its character sets,
     * counted on the root with the table. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<style>@font-face{font-family:Mine;src:url(b.ttf);unicode-range:U+0000-00FF}"
                "#x{font-family:Mine}</style><p id=x>frame</p>");
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->web!=NULL && a->web->sets!=NULL && frames_fonts_counts_true(&g.page) &&
          g.page.frame_font_bytes==sizeof(*a->web)+sizeof(*a->web->sets),
          "frames fonts: a frame's ranged face makes its sets, counted on the root");
    if(a && a->web && frames_font_land(a->web->serial,"b.ttf","M",NULL)) {
        WebFonts *t=a->web;
        garb_unicode_range_t ranges[]={{65,66},{80,90}};
        garb_font_face_t f={.ranges=ranges,.nranges=2};
        flow_font_request_t r=flow_legacy_request(false);
        bool room=false;
        size_t base=g.page.frame_font_bytes, charge=sizeof(WebFontKey)+sizeof(ranges);
        fail_size=charge;
        os64_text_font_t *font=webfonts_handle(a,t,0,&f,27,OS64_FONT_HINT_NORMAL,r,&room);
        fail_size=0;
        check(!font && room && g.page.frame_font_bytes==base,"frames fonts: no charge on key allocation failure");
        font_like_refusals=2;
        for(int i=0;i<2;i++)
            check(!webfonts_handle(a,t,0,&f,27,OS64_FONT_HINT_NORMAL,r,&room) && room &&
                  t->nrefused==1 && g.page.frame_font_bytes==base+charge && frames_fonts_counts_true(&g.page),
                  "frames fonts: duplicate refusal keeps one charged key with both ranges");
        font_like_refusals=0;
        webfonts_feed(a,t,true);
        check(t->nretried==1 && !t->nrefused && g.page.frame_font_bytes==base+charge && frames_fonts_counts_true(&g.page),
              "frames fonts: moving the key to retry preserves its charge");
        webfonts_feed(a,t,true);
        check(!t->nretried && g.page.frame_font_bytes==base,"frames fonts: clean layout releases retry storage");
        for(int i=0;i<=WEBFONT_HANDLES_MAX;i++) {
            f.nranges=i==WEBFONT_HANDLES_MAX ? 1 : 2;
            font=webfonts_handle(a,t,0,&f,30+i,OS64_FONT_HINT_NORMAL,r,&room);
            if(!font) break;
        }
        check(font && t->nhandles==WEBFONT_HANDLES_MAX && frames_fonts_counts_true(&g.page) &&
              g.page.frame_font_bytes==base+WEBFONT_HANDLES_MAX*charge-sizeof(*ranges),
              "frames fonts: eviction replaces the old charge with the new range count");
        check(webfonts_handle(a,t,0,&f,30+WEBFONT_HANDLES_MAX,OS64_FONT_HINT_NORMAL,r,&room)==font &&
              frames_fonts_counts_true(&g.page),"frames fonts: a hit adds no charge");
        ranges[0].last++;
        os64_text_font_t *other=webfonts_handle(a,t,0,&f,30+WEBFONT_HANDLES_MAX,OS64_FONT_HINT_NORMAL,r,&room);
        check(other && other!=font && frames_fonts_counts_true(&g.page),
              "frames fonts: changing a range with the same count creates a new key");
        webfonts_table_free(a);
        check(!g.page.frame_font_bytes && frames_fonts_counts_true(&g.page),
              "frames fonts: departure gives back table, sets and cached keys");
    } else check(false,"frames fonts: ranged fixture landed");
    frames_fonts_drop();

    /* Two frames naming one file: two tables, two fetches (no adoption),
     * one copy of the bytes in the text context. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=f.html " FFONTS_BOX "></iframe>"
                      "<iframe id=b src=f.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
    a=frames_of(&g.page,"a"); b=frames_of(&g.page,"b");
    check(a!=NULL && b!=NULL && a->web!=NULL && b->web!=NULL && a->web!=b->web && a->web->serial!=b->web->serial &&
          frames_font_job(a->web->serial,"b.ttf")!=NULL && frames_font_job(b->web->serial,"b.ttf")!=NULL,
          "frames fonts: two frames naming one file each ask for it in their own table");
    size_t at=attempts;
    check(frames_font_land(a->web->serial,"b.ttf","M",NULL),"frames fonts: the first lands");
    size_t first_cost=attempts-at;
    at=attempts;
    check(frames_font_land(b->web->serial,"b.ttf","M",NULL) && b->web->files[0].state==WF_READY,"frames fonts: the second lands");
    size_t second_cost=attempts-at;
    check(second_cost<first_cost,"frames fonts: the second open shares the text context's copy of the bytes");
    frames_fonts_drop();

    /* A cross-origin frame asks from its own origin, with its own referrer,
     * and its failure goes to its next source in its table alone, while
     * the page's request for the same file stands (D). */
    fake_answer(NULL,"https://b.test/f.html",200,html_type,
                "<style>@font-face{font-family:Web;src:url(https://fixture.test/a.ttf),url(https://fixture.test/c.ttf)}"
                "#x{font-family:Web}</style><p id=x>b</p>");
    frames_fonts_page(FFONTS_ROOT "<iframe id=a src=https://b.test/f.html " FFONTS_BOX "></iframe>",
                      "https://fixture.test/page");
    a=frames_of(&g.page,"a");
    yonder_webfont_job_t *xj=a!=NULL && a->web!=NULL ? frames_font_job(a->web->serial,"a.ttf") : NULL;
    yonder_webfont_job_t *pj=frames_font_job(0,"a.ttf");
    check(xj!=NULL && pj!=NULL && frames_origin_is(&xj->hooks.metadata.origin,"https","b.test") &&
          os64_streq(xj->hooks.referrer,"https://b.test/f.html") && os64_streq(frames_font_site(xj),"cross-site") &&
          frames_origin_is(&pj->hooks.metadata.origin,"https","fixture.test") &&
          os64_streq(frames_font_site(pj),"same-origin"),
          "frames fonts: a cross-origin frame's font is asked for from the frame, cross-site; the page's same-origin");
    check(frames_font_land(a->web->serial,"a.ttf",NULL,"HTTP 403") && a->web->files[0].state==WF_FAILED &&
          s_web.files[0].state==WF_WAITING && frames_record_count("HTTP 403")==0,
          "frames fonts: refused, the frame's status code stays out of the page's failures");
    (void)frames_lay_all();
    check(frames_font_job(a->web->serial,"c.ttf")!=NULL && s_web.nfiles==1,
          "frames fonts: the frame's next source is asked for in its table");
    frames_fonts_drop();

    /* THE TREE'S CEILING: the files a root's frames' tables keep together
     * stop at WEBFONT_FILES_MAX; each source refused names it on the root's
     * record once, however many layouts meet it. */
    {
        enum { PER = 180, FRAMES = 3 };
        size_t cap=PER*96+64;
        char *docs[FRAMES];
        for (int k=0;k<FRAMES;k++) {
            docs[k]=malloc(cap);
            size_t n=(size_t)snprintf(docs[k],cap,"<style>");
            for (int i=0;i<PER;i++)
                n+=(size_t)snprintf(docs[k]+n,cap-n,"@font-face{font-family:f%d;src:url(f%d_%d.ttf)}",i,k,i);
            n+=(size_t)snprintf(docs[k]+n,cap-n,"</style>");
            for (int i=0;i<PER;i++) n+=(size_t)snprintf(docs[k]+n,cap-n,"<i style=font-family:f%d>x</i>",i);
            /* The fake network keeps the address it is handed. */
            static const char *const urls[FRAMES]={"https://fixture.test/m0.html","https://fixture.test/m1.html",
                                                   "https://fixture.test/m2.html"};
            fake_answer(NULL,urls[k],200,html_type,docs[k]);
        }
        frames_fonts_page(FFONTS_ROOT "<iframe id=a src=m0.html " FFONTS_BOX "></iframe>"
                          "<iframe id=b src=m1.html " FFONTS_BOX "></iframe>"
                          "<iframe id=c src=m2.html " FFONTS_BOX "></iframe>","https://fixture.test/page");
        int said=frames_record_count("past the font files a page's frames keep");
        check(g.page.frame_font_files==WEBFONT_FILES_MAX && frames_fonts_counts_true(&g.page) &&
              said==PER*FRAMES-WEBFONT_FILES_MAX,
              "frames fonts: the frames' tables stop at the tree's ceiling, each source refused said once");
        for (Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) frame_owes(c);
        (void)frames_lay_all();
        check(frames_record_count("past the font files a page's frames keep")==said &&
              g.page.frame_font_files==WEBFONT_FILES_MAX,
              "frames fonts: laid out again, nothing more is said or kept");
        frames_fonts_drop();
        for (int k=0;k<FRAMES;k++) free(docs[k]);
    }

    /* The page arriving on the stream: its frames' tables come with them,
     * and their counts with its role. */
    fake_answer(NULL,"http://fixture.test/f.html",200,html_type,FFONTS_FRAME_MINE);
    load_open("<p id=out>-</p><iframe id=a src=f.html " FFONTS_BOX "></iframe>");
    fload_settle();
    (void)frames_load_settle(NULL);
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    check(!g.stream.active && a!=NULL && a->web!=NULL && g.page.frame_font_files==1 &&
          g.stream.page.frame_font_files==0 && g.stream.page.frame_font_bytes==0 && frames_fonts_counts_true(&g.page),
          "frames fonts: an arrived page's frame keeps its table, counted on the page on screen");
    /* That frame's files are counted once the page is on screen; files
     * counted while the page streamed arrive with its frames, moved with
     * them. */
    {
        static Page to, from;
        from.frame_font_files=2; from.frame_font_held=1; from.frame_font_bytes=4096;
        page_children_move(&to,&from);
        check(to.frame_font_files==2 && to.frame_font_held==1 && to.frame_font_bytes==4096 &&
              from.frame_font_files==0 && from.frame_font_held==0 && from.frame_font_bytes==0,
              "frames fonts: a page that takes another's frames takes what their tables hold");
    }
    webfonts_leave();
    load_drop();
    while (nfont_jobs>0) os64_free(font_jobs[--nfont_jobs].job);

    frames_fonts_end();
    s_started_cycles=started_cycles; s_started_us=started_us; clock_step=step_was;
}

/* THE COST of page_fonts and of a canvas text measure, in host
 * nanoseconds, for the PR's before and after (YONDER_FONTS_COST=1). */
static void frames_fonts_cost(void) {
    frames_fonts_begin();
    frames_fonts_page(FFONTS_ROOT,"https://fixture.test/page");
    (void)frames_font_land(0,"a.ttf","A",NULL);
    pictures_settle();
    enum { N = 200000 };
    struct timespec t0,t1;
    (void)frames_fonts_ask(&g.page,"Web",1000);
    clock_gettime(CLOCK_MONOTONIC,&t0);
    (void)frames_fonts_ask(&g.page,"Web",N);
    clock_gettime(CLOCK_MONOTONIC,&t1);
    double ns=((double)(t1.tv_sec-t0.tv_sec)*1e9+(double)(t1.tv_nsec-t0.tv_nsec))/N;
    os64_font_family_name_t name={"Web",3};
    os64_font_family_list_t families={.names=&name,.count=1,.generic=OS64_FONT_FAMILY_SERIF};
    clock_gettime(CLOCK_MONOTONIC,&t0);
    for (int i=0;i<N/10;i++) {
        os64_text_run_t *run=NULL;
        if (canvas_text_layout(g.page.way.doc,&families,false,false,16,(const uint8_t *)"hello",5,&run)==OS64_FONT_OK)
            os64_text_run_release(run);
    }
    clock_gettime(CLOCK_MONOTONIC,&t1);
    double measure=((double)(t1.tv_sec-t0.tv_sec)*1e9+(double)(t1.tv_nsec-t0.tv_nsec))/(N/10);
    printf("fonts cost (%s): page_fonts %.1f ns a call, a canvas text measure %.1f ns\n",
           s_frames_switch?"on":"off",ns,measure);
    frames_fonts_drop();
    frames_fonts_end();
}
