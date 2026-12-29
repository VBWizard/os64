/* A PAGE'S ICON (PAGE_ICON.md), page_icon.inc and icon_job.c together: when
 * it is asked for and by which request, what the answers do, what the next
 * page of the site asks for, and what the address field shows. Which link is
 * asked for first is icon.c's (test_icon_host.c). What is expected is what
 * Chrome 159 did with our own pages (the frames-f3 kit's workerscope/icon).
 * The job is the real one against the fake libfetch, its decoders faked
 * ("SIZED 64x32", an ICO of side bytes). Included by
 * test_yonder_scripts_host.c after the referrer policy's cases. */

#define IC_SITE "https://fixture.test"

static void ic_check(bool ok, const char *got, const char *want, const char *rule) {
    char name[700];
    snprintf(name,sizeof(name),"icon: %s (wanted \"%s\", got \"%s\")",rule,want,got);
    check(ok,name);
}
/* Rounds of the window's turns, the icon's among them. */
static void ic_turns(void) {
    for (int i=0;i<6;i++) {
        rp_turn();
        if (g.page.tree==NULL) continue;
        page_icon_follow(&g.page);
        icon_face_follow();
    }
}
/* The window's agent tells an icon's request from a picture's. */
static const way_identity_t s_ic_identity={.language="en",
    .h2_priority={[WAY_DEST_IMAGE]="a picture's",[WAY_DEST_ICON]="an icon's",[WAY_DEST_EMPTY]="a fetch's"}};
static void ic_window(void) {
    fake_fetch_reset();
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
    g.way.identity=&s_ic_identity;
}
static void ic_page_as(const char *url, const char *rest, NavKind kind) {
    storage_page_as(url,rest,kind);
    ic_turns();
}
static void ic_page(const char *url, const char *rest) { ic_page_as(url,rest,NAV_GO); }
/* The window and what its sites taught it, gone. */
static void ic_drop(void) {
    stream_window_drop();
    check(nicon_jobs==0,"icon: a page that goes takes its request with it");
    icons_forget();
    check(s_icons_known[0].key==NULL,"icon: what the window remembered is given back at its end");
}
/* The address with the pool, "" for none. */
static const char *ic_out(void) {
    if (nicon_jobs==0) return "";
    const yonder_icon_job_t *j=icon_jobs[nicon_jobs-1].job;
    return j->picture.data_url!=NULL ? j->picture.data_url : j->picture.url;
}
static void ic_asks(const char *want, const char *rule) {
    ic_check(nicon_jobs<=1 && os64_streq(ic_out(),want),ic_out(),want,rule);
}
static const char *ic_shown(void) {
    return g.page.icon!=NULL && g.page.icon->any ? g.page.icon->shown : "";
}
static void ic_shows(const char *want, const char *rule) {
    ic_check(os64_streq(ic_shown(),want),ic_shown(),want,rule);
}
/* The job out taken from the pool, run on this answer and reaped. */
static os64_work_id_t s_ic_id;
static yonder_icon_job_t *ic_take(void) {
    if (nicon_jobs==0) { check(false,"icon: a request to answer is out"); return NULL; }
    s_ic_id=icon_jobs[--nicon_jobs].id;
    return icon_jobs[nicon_jobs].job;
}
static void ic_answer(yonder_icon_job_t *job, int status, const char *type, const void *body, size_t len) {
    if (job==NULL) return;
    char lines[160];
    snprintf(lines,sizeof(lines),"Content-Type: %s\r\n",type);
    nfake_answers=0; nfake_requests=0;
    fake_answer("GET",job->picture.url,status,lines,body)->body_len=len;
    void *got=NULL;
    (void)yonder_icon_run(job,frames_never_cancelled,NULL,&got);
    check(nfake_requests==1 && !strcmp(fake_requests[0].h2_priority,"an icon's"),
          "icon: one request goes out, at an icon's priority");
    reaped(s_ic_id,job,got);
}
static void ic_land(int status, const char *type, const char *body) {
    ic_answer(ic_take(),status,type,body,strlen(body));
}
/* A `w` x `w` picture, as "SIZED" names it to the fake decoder. */
static void ic_land_sized(unsigned w) {
    char text[32];
    snprintf(text,sizeof(text),"SIZED %ux%u",w,w);
    ic_land(200,"image/png",text);
}
static const uint8_t kIcIco[]={0,0,1,0,16,32,24};

static void ic_when_case(void) {
    ic_window();
    ic_page(IC_SITE "/p",s_frames_switch ? "<p>a</p><iframe src=/f></iframe>" : "<p>a</p>");
    if (s_frames_switch) {
        check(g.page.tree!=NULL && g.page.icon==NULL && nicon_jobs==0,
              "icon: a page on screen whose load waits for a frame asks for none");
        fake_answer("GET",IC_SITE "/f",200,"Content-Type: text/html\r\n","<head><link rel=icon href=/frame.png></head>");
        check(frame_land(IC_SITE "/f"),"icon: the frame it waits for comes");
        ic_turns();
    }
    ic_asks(IC_SITE "/favicon.ico","a page that names none is asked for the site's /favicon.ico once load has fired");
    if (nicon_jobs==1) {
        const yonder_icon_job_t *j=icon_jobs[0].job;
        check(j->picture.kind==YONDER_JOB_ICON && j->picture.hooks.metadata.dest==WAY_DEST_ICON &&
              j->picture.hooks.metadata.mode==WAY_MODE_NO_CORS,
              "icon: it is asked for as an icon, which the agents' lines and priority are chosen by");
        const char *line=rp_line(IC_SITE "/favicon.ico",j->picture.hooks.referrer,j->picture.hooks.policy);
        ic_check(os64_streq(line,IC_SITE "/p"),line,IC_SITE "/p","and names the page as its Referer");
    }
    ic_answer(ic_take(),200,"image/x-icon",kIcIco,sizeof(kIcIco));
    ic_shows(IC_SITE "/favicon.ico","an ICO that comes is shown");
    const PageIcon *icon=g.page.icon;
    check(icon!=NULL && (icon->pixels.small[0]&0xff)==16 && (icon->pixels.large[0]&0xff)==24,
          "icon: each size drawn is from the ICO's picture nearest it");
    check(icon!=NULL && icon->mark==YONDER_ICON_MARK_FULL,"icon: and it is marked by the 16 and the 32 it holds");
    ic_turns();
    check(nicon_jobs==0 && icon_submits>0,"icon: and nothing more is asked for");
    ic_drop();
}

/* Every link with no sizes has the full mark, so the last is asked for
 * first; a picture that serves both sizes ends the walk. */
static void ic_walk_case(void) {
    ic_window();
    ic_page(IC_SITE "/d/p","<head><base href=/b/><link rel=icon href=one.png><link rel='shortcut ICON' href=two.png>"
        "<link rel=apple-touch-icon href=no.png><link rel=icon media=print href=print.png>"
        "<link rel=icon href=''><link rel=icon></head><body><link rel=icon href=body.png>");
    ic_asks(IC_SITE "/b/two.png","the last link of the head that applies, resolved by the page's base");
    ic_land(500,"text/plain","no");
    ic_shows("","an answer that is no picture shows nothing");
    ic_asks(IC_SITE "/b/one.png","and the next link is asked for");
    ic_land_sized(16);
    ic_shows(IC_SITE "/b/one.png","which is shown");
    ic_turns();
    ic_asks("","and the walk is over");
    const char *fact=yonder_diag_fact_value(g.page.diag,"icon");
    check(fact!=NULL && strstr(fact,"2 of 2 asked for")!=NULL && strstr(fact,"HTTP 500")!=NULL &&
          strstr(fact,"16x16")!=NULL,"icon: the page's record says what was asked for, what failed and what is shown");
    ic_drop();
    /* A secure page asks for nothing over plain http. */
    ic_window();
    ic_page(IC_SITE "/p","<link rel=icon href=/x.png?a><link rel=icon href=http://other.test/y.png>");
    ic_asks(IC_SITE "/x.png?a","an https page's http icon is passed over");
    ic_drop();
}

/* What the table remembers for the site's next page. */
static void ic_known_case(void) {
    ic_window();
    ic_page(IC_SITE "/1","<link rel=icon href=/i.png>");
    ic_land_sized(32);
    ic_page(IC_SITE "/2","<link rel=icon href=/i.png>");
    ic_asks("","a second page of the site asks for nothing");
    ic_shows(IC_SITE "/i.png","and shows the picture at once");
    ic_page_as(IC_SITE "/2","<link rel=icon href=/i.png>",NAV_RELOAD);
    ic_shows(IC_SITE "/i.png","a Reload shows the one it has");
    ic_asks(IC_SITE "/i.png","and asks again");
    ic_land_sized(16);
    ic_page(IC_SITE "/3","<link rel=icon href=/i.png>");
    check(g.page.icon!=NULL && g.page.icon->mark==yonder_icon_mark(&(yonder_icon_size_t){16,16},1),
          "icon: what the Reload brought is what is remembered");
    ic_page("https://b.test/","<link rel=icon href=" IC_SITE "/i.png>");
    ic_asks(IC_SITE "/i.png","another site's page asks for the same address itself");
    ic_drop();

    ic_window();
    ic_page(IC_SITE "/1","");
    ic_land(404,"text/html","not here");
    ic_shows("","a 404 shows nothing");
    ic_page(IC_SITE "/2","");
    ic_asks("","and is not asked for again by the site's next page");
    ic_page_as(IC_SITE "/2","",NAV_RELOAD);
    ic_asks("","nor by a Reload");
    const char *fact=yonder_diag_fact_value(g.page.diag,"icon");
    check(fact!=NULL && strstr(fact,"known from before")!=NULL,"icon: which the page's record says");
    ic_drop();

    ic_window();
    ic_page(IC_SITE "/1","");
    ic_land(503,"text/html","busy");
    ic_page(IC_SITE "/2","");
    ic_asks(IC_SITE "/favicon.ico","a server's trouble is asked for again");
    ic_drop();

    /* The table full: the one used longest ago makes room. */
    yonder_icon_t *came=os64_calloc(1,sizeof(*came));
    came->ok=true;
    way_origin_t from;
    way_origin_of(IC_SITE "/",0,&from);
    char url[80];
    for (int i=0;i<ICON_TABLE;i++) {
        snprintf(url,sizeof(url),IC_SITE "/%d.png",i);
        icon_remember(icon_key(&from,url),came);
    }
    char *first=icon_key(&from,IC_SITE "/0.png"), *second=icon_key(&from,IC_SITE "/1.png"),
         *third=icon_key(&from,IC_SITE "/2.png");
    check(icon_known(first)!=NULL,"icon: a full table still knows its first");
    icon_remember(icon_key(&from,IC_SITE "/new.png"),came);
    check(icon_known(first)!=NULL && icon_known(second)==NULL && icon_known(third)!=NULL,
          "icon: and one more takes the place of the one used longest ago");
    os64_free(first); os64_free(second); os64_free(third);
    const way_origin_t opaque={.opaque=true};
    check(icon_key(&opaque,IC_SITE "/0.png")==NULL,"icon: an opaque origin's page is remembered for nobody");
    check(icon_key(&from,"data:image/png,x")==NULL,"icon: nor is a data: address");
    icons_forget();
    os64_free(came);
}

/* The page's scripts change its links. */
static void ic_change_case(void) {
    ic_window();
    ic_page(IC_SITE "/p","<head><link id=l rel=icon href=/a.png></head><p id=out>-</p><script>"
        "setTimeout(function(){document.getElementById('out').textContent='x'},500);"
        "setTimeout(function(){l.href='/b.png'},1000);setTimeout(function(){l.href='/c.png';l.href='/d.png'},2000);"
        "setTimeout(function(){l.remove()},3000);"
        "setTimeout(function(){var n=document.createElement('link');n.rel='icon';n.href='/a.png';"
        "document.head.appendChild(n)},4000)</script>");
    ic_land_sized(16);
    ic_shows(IC_SITE "/a.png","the page's first icon");
    const yonder_icon_link_t *links=g.page.icon!=NULL ? g.page.icon->links : NULL;
    now_ms=700; ic_turns();
    check(g.page.icon!=NULL && links!=NULL && g.page.icon->links==links,"icon: a change that is not a link's starts nothing");
    now_ms=1200; ic_turns();
    ic_asks(IC_SITE "/b.png","a link given another address is asked for");
    ic_shows(IC_SITE "/a.png","the first stays until it comes");
    now_ms=2200; ic_turns();
    ic_asks(IC_SITE "/d.png","changed again while it was out, only the last is asked for");
    ic_land_sized(16);
    ic_shows(IC_SITE "/d.png","and replaces the first");
    const char *fact=yonder_diag_fact_value(g.page.diag,"icon");
    check(fact!=NULL && strstr(fact,"1 of 1 asked for")!=NULL,"icon: the record counts what the links of now asked for");
    now_ms=3200; ic_turns();
    ic_asks("","a link removed asks for nothing, /favicon.ico neither");
    ic_shows(IC_SITE "/d.png","and the picture stays");
    now_ms=4200; ic_turns();
    ic_asks("","a link back to one seen asks for nothing");
    ic_shows(IC_SITE "/a.png","and shows it");
    ic_drop();
}

/* A page left with its request out: the request goes with it. */
static void ic_left_case(void) {
    ic_window();
    ic_page(IC_SITE "/1","<link rel=icon href=/i.png>");
    ic_asks(IC_SITE "/i.png","a page asks for its icon");
    ic_page(IC_SITE "/2","<link rel=icon href=/other.png>");
    ic_asks(IC_SITE "/other.png","left before it came, its request is given up and the next page asks for its own");
    ic_land_sized(16);
    ic_page(IC_SITE "/3","<link rel=icon href=/i.png>");
    ic_asks(IC_SITE "/i.png","and one given up is not remembered");
    ic_drop();
}

/* The page `bytes`, read from the disk at the root. */
static void ic_file(const char *bytes) {
    slurp_path="/p.html"; slurp_bytes=bytes;
    open_address(slurp_path,NAV_GO,NULL,NULL);
    ic_turns();
    check(!g.stream.active && os64_streq(g.page.way.url,"file:///p.html"),"icon: a file arrives as the page");
    slurp_path=NULL;
}

/* Which pages have an icon, by what they are and where they are from. */
static void ic_pages_case(void) {
    ic_window();
    g.scripts_on=false;
    ic_page(IC_SITE "/p",s_frames_switch ? "<p>a</p><iframe src=/f></iframe>" : "<p>a</p>");
    if (s_frames_switch) {
        ic_asks("","a page with its scripts off waits for its frames like any other");
        fake_answer("GET",IC_SITE "/f",200,"Content-Type: text/html\r\n","f");
        check(frame_land(IC_SITE "/f"),"icon: the frame comes");
        ic_turns();
    }
    ic_asks(IC_SITE "/favicon.ico","a page with its scripts off asks for its icon too");
    ic_drop();

    ic_window();
    ic_file("<p id=out>a</p>");
    ic_asks("","a file with no link asks for nothing");
    ic_file("<link rel=icon href=" IC_SITE "/i.png>");
    ic_asks(IC_SITE "/i.png","a file's link is asked for");
    ic_file("<link rel=icon href=i.png>");
    ic_asks("file:///i.png","another file among them");
    ic_page(IC_SITE "/p","<link rel=icon href=file:///i.png>");
    ic_asks("","and a site's page asks for no file");
    const char *fact=yonder_diag_fact_value(g.page.diag,"icon");
    check(fact!=NULL && strstr(fact,YONDER_LOCAL_REFUSED_WHY)!=NULL,"icon: and its record says why");
    ic_drop();

    fake_fetch_reset();
    csp_page_at(IC_SITE "/p",WAY_SANDBOX_ALL,"<link rel=icon href=/i.png>");
    g.way.identity=&s_ic_identity;
    ic_turns();
    ic_asks(IC_SITE "/i.png","a page its response sandboxes asks for its icon");
    if (nicon_jobs==1) {
        const yonder_picture_job_t *j=&((yonder_icon_job_t *)icon_jobs[0].job)->picture;
        const char *line=rp_line(IC_SITE "/i.png",j->hooks.referrer,j->hooks.policy);
        ic_check(j->hooks.metadata.origin.opaque && os64_streq(line,"-"),line,"-","as a page of no origin, with no Referer");
        ic_land_sized(16);
        ic_shows(IC_SITE "/i.png","shows it");
        check(s_icons_known[0].key==NULL,"icon: and nothing of it is remembered");
    }
    ic_drop();
}

/* What is drawn, by the kind of picture. */
static void ic_drawn_case(void) {
    ic_window();
    ic_page(IC_SITE "/p","<link rel=icon href=/wide.png>");
    ic_land(200,"image/png","SIZED 64x32");
    const PageIcon *icon=g.page.icon;
    check(icon!=NULL && icon->any && icon->pixels.small[3*16+8]==0 && icon->pixels.small[4*16]>>24==0xff &&
          icon->pixels.small[11*16+15]>>24==0xff && icon->pixels.small[12*16+8]==0,
          "icon: a picture twice as wide as high keeps its shape, in the middle of the square");
    ic_page(IC_SITE "/s","<link rel=icon href=/s.svg>");
    ic_land(200,"image/svg+xml","<svg xmlns='http://www.w3.org/2000/svg' width='4' height='4'>"
        "<rect width='2' height='4' fill='#f00'/></svg>");
    icon=g.page.icon;
    check(icon!=NULL && icon->any && icon->pixels.large[12*24+2]==0xffff0000u && icon->pixels.large[12*24+11]==0xffff0000u &&
          icon->pixels.large[12*24+13]==0,"icon: a small drawing is drawn at the square's size, not enlarged");
    check(icon!=NULL && icon->mark==yonder_icon_svg_mark(),"icon: and marked as a drawing");
    ic_page(IC_SITE "/d","<link rel=icon href='data:image/png,SIZED 16x16'>");
    ic_asks("data:image/png,SIZED 16x16","a data: icon goes to a worker too");
    if (nicon_jobs==1) {
        yonder_icon_job_t *job=ic_take();
        void *got=NULL;
        nfake_requests=0;
        (void)yonder_icon_run(job,frames_never_cancelled,NULL,&got);
        reaped(s_ic_id,job,got);
        check(nfake_requests==0,"icon: which asks no server");
    }
    check(g.page.icon!=NULL && g.page.icon->any,"icon: and is shown");
    ic_drop();
}

/* What the address field shows from page to page. */
static void ic_face_case(void) {
    ic_window();
    s_icon_face.any=false; s_icon_face.site[0]='\0';
    ic_page(IC_SITE "/1","<link rel=icon href=/a.png>");
    check(!s_icon_face.any,"icon: the field shows none until one has come");
    ic_land_sized(16);
    ic_turns();
    check(s_icon_face.any,"icon: then the page's");
    ic_page(IC_SITE "/2","<link rel=icon href=/b.png>");
    check(s_icon_face.any,"icon: the site's next page keeps it while its own is out");
    ic_land(404,"text/plain","none");
    ic_turns();
    check(!s_icon_face.any,"icon: and gives it up when its own is not there");
    ic_page(IC_SITE "/3","<link rel=icon href=/a.png>");
    check(s_icon_face.any,"icon: a page that shows one again");
    ic_page("https://b.test/","");
    check(!s_icon_face.any,"icon: another site's page does not keep it");
    ic_drop();
    s_icon_face.serial=0; s_icon_face.state=0;
}

/* A Favorite's own picture: written as other browsers write it, read back,
 * and drawn by its button on the bar. */
static void ic_favorite_case(void) {
    yonder_icon_pixels_t made={0}, read;
    for (uint32_t i=0;i<256;i++) made.small[i]=i%3==0 ? 0 : 0x80000000u|i<<16|(255-i)<<8|i;
    char *text=yonder_icon_text(&made);
    check(text!=NULL && strncmp(text,"data:image/png;base64,iVBORw0KGgo",33)==0 && strlen(text)%4==(22%4),
          "icon: a Favorite's picture is written as a PNG in a data: address");
    check(text!=NULL && yonder_icon_read(text,&read) && memcmp(read.small,made.small,sizeof(made.small))==0 &&
          read.large[4*24+5]==made.small[1] && read.large[0]==0,
          "icon: and read back as it was, in the middle of the larger square");
    static const char *const kNot[]={"","data:image/png;base64,","data:image/png,x","https://a.test/i.png",
        "data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg'/>","data:image/png;base64,iVBORw0KGgo="};
    for (size_t i=0;i<sizeof(kNot)/sizeof(kNot[0]);i++)
        check(!yonder_icon_read(kNot[i],&read) && read.small[100]==0,"icon: what is no PNG is no picture");
    /* 129 wide: over what the window's thread will decode. */
    static uint32_t wide[129];
    static uint8_t png[4096];
    char over[8192];
    size_t len=0;
    check(os64_png_encode(wide,129,1,sizeof(wide),sizeof(wide),false,png,sizeof(png),&len)==OS64_PNG_OK,
          "icon: a picture 129 wide is made");
    int n=snprintf(over,sizeof(over),"data:image/png,");
    for (size_t i=0;i<len;i++) n+=snprintf(over+n,sizeof(over)-(size_t)n,"%%%02x",png[i]);
    check(!yonder_icon_read(over,&read),"icon: a picture too large for the window's thread is not read");
    len=0;
    check(os64_png_encode(wide,128,1,sizeof(wide),sizeof(wide),false,png,sizeof(png),&len)==OS64_PNG_OK,
          "icon: a picture 128 wide is made");
    n=snprintf(over,sizeof(over),"data:image/png,");
    for (size_t i=0;i<len;i++) n+=snprintf(over+n,sizeof(over)-(size_t)n,"%%%02x",png[i]);
    check(yonder_icon_read(over,&read),"icon: and one that is not is");

    ic_window();
    yonder_favorite_t plain={.title="b",.url="https://b.test/"},
                      with={.title="a",.url="https://a.test/",.icon=text,.next=&plain}, bar={.title="bar",.children=&with};
    yonder_favorites_t tree={.first=&bar,.bar=&bar};
    favorites.tree=&tree;
    favorites_bind();
    os64_ui_icon_lease_t own={0};
    check(favorite_picture(&favorites.buttons[0],&own) && own.pixels==favorites.icons[0].small &&
          memcmp(own.pixels,made.small,sizeof(made.small))==0,"icon: the bar's button draws the Favorite's own");
    check(!favorite_picture(&favorites.buttons[1],&own) && !favorite_picture(&favorites.star,&own),
          "icon: and one without draws the icon set's");
    favorites.tree=NULL;
    favorites_bind();
    check(!favorite_picture(&favorites.buttons[0],&own),"icon: a Favorite that has gone leaves no picture");
    /* What the star hands the dialog is the page's icon. */
    ic_page(IC_SITE "/p","<link rel=icon href=/a.png>");
    char *none=page_icon_text(&g.page);
    ic_land_sized(16);
    char *got=page_icon_text(&g.page);
    check(none==NULL && got!=NULL && yonder_icon_read(got,&read) &&
          memcmp(read.small,g.page.icon->pixels.small,sizeof(read.small))==0,
          "icon: a page saved as a Favorite gives it the icon shown");
    favorite_request(IC_SITE "/p","a page",NULL);
    check(favorites.request && favorites.request_icon!=NULL && got!=NULL && strcmp(favorites.request_icon,got)==0,
          "icon: which is what the star asks the editor to save");
    favorites.request=false;
    os64_free(favorites.request_url);
    favorites.request_url=NULL;
    favorite_request(IC_SITE "/q","a link",NULL);
    check(favorites.request && favorites.request_icon==NULL,"icon: and a link saved from its menu is given none");
    favorites.request=false;
    os64_free(favorites.request_url);
    favorites.request_url=NULL;
    os64_free(got);
    os64_free(favorites.shown_url);
    favorites.shown_url=NULL;
    ic_drop();
    os64_free(text);
}

static void icon_cases(void) {
    icon_hold=true;
    icons_forget();
    ic_when_case();
    ic_walk_case();
    ic_known_case();
    ic_change_case();
    ic_left_case();
    ic_pages_case();
    ic_drawn_case();
    ic_face_case();
    ic_favorite_case();
    icon_hold=false;
}
