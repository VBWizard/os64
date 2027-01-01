/* WHAT A MODULE'S REQUEST SAYS, and what is asked for again (modules.h): a
 * module is asked for as the script that names it says, with its
 * credentials and referrer policy and its base URL as the referrer, and one
 * that could not be fetched is asked for again by the next ask for it. Each
 * expected line is Chrome 159's, read off a server's log for a page of ours,
 * but where the case says it is the standard's. Included by
 * test_yonder_scripts_host.c after the frames' module cases, whose helpers
 * it uses. */

/* The window's agent as Chrome's preset is: an element's CORS request names
 * its origin to its own host, and a no-cors POST names it whatever the
 * referrer policy. */
static const way_identity_t s_naming_identity={.hints="sec-ch-ua: \"Window\";v=\"1\"\r\n",.language="en",
    .element_origin=true,.post_origin=true};

/* A cookie of each host, one another site's request may carry. */
static way_jar_t *mr_jar(void) {
    static const char *const kHosts[]={"https://fixture.test/","https://b.test/","https://c.test/"};
    static const char kLine[]="who=1; Path=/; SameSite=None; Secure";
    way_jar_t *jar=way_jar_new();
    for (size_t i=0;i<sizeof(kHosts)/sizeof(kHosts[0]);i++) {
        os64_url_t u;
        if (jar!=NULL && os64_url_parse(kHosts[i],&u)==OS64_URL_OK)
            way_jar_hear(jar,&u,true,kLine,sizeof(kLine)-1,js_test_clock.epoch);
    }
    return jar;
}
static way_jar_t *s_mr_jar;

/* A page at https://fixture.test/dir/page whose scripts note what ran into
 * #out, settled up to its first fetches, its window's agent naming a
 * script's origin or not. */
#define MR_PAGE "https://fixture.test/dir/page"
static void mr_page(const char *rest, bool naming) {
    static char page[16384];
    snprintf(page,sizeof(page),"<p id=out></p><script>var order=[];function note(n){order.push(n);"
        "document.getElementById('out').textContent=order.join('|')}</script>%s",rest);
    loop_asked=loop_final=MR_PAGE; loop_encrypted=true;
    loop_page(page);
    loop_asked=loop_final=NULL; loop_encrypted=false;
    g.way.identity=naming ? &s_naming_identity : &s_window_identity;
    g.way.jar=s_mr_jar=mr_jar();
    (void)loop_settle();
}
/* Every module out landed, and what lands after them, until none is. */
static void mr_settle(void) {
    for (int round=0;round<50;round++) {
        (void)loop_settle();
        frames_answers_settle();
        if (nrequest_jobs==0) break;
        while (nrequest_jobs>0) (void)fmod_land(request_jobs[0].job->url,NULL);
    }
}
static void mr_drop(void) {
    request_drop();
    g.way.jar=NULL;
    way_jar_free(s_mr_jar);
    s_mr_jar=NULL;
}
static void mr_answer(const char *url, const char *headers, const char *body) {
    fake_answer(NULL,url,200,headers,body);
}
#define MR_JS "Content-Type: text/javascript\r\n"
#define MR_JS_ANY MR_JS "Access-Control-Allow-Origin: *\r\n"
#define MR_JS_CRED MR_JS "Access-Control-Allow-Origin: https://fixture.test\r\n" \
                   "Access-Control-Allow-Credentials: true\r\n"
/* The answer already named for `url`, changed from the next ask on. */
static void mr_answer_now(const char *url, int32_t status, const char *headers, const char *body) {
    for (int i=0;i<nfake_answers;i++)
        if (os64_streq(fake_answers[i].url,url)) {
            fake_answers[i].status=status; fake_answers[i].headers=headers; fake_answers[i].body=body;
        }
}
/* The one request for `url`, said on one line: its destination, Origin,
 * Referer and Cookie, "-" for a line it did not carry. */
static const char *mr_said(const char *url) {
    static char said[1024];
    char dest[64], origin[256], referer[512], cookie[64];
    int at=-1;
    for (int i=0;i<nfake_requests;i++)
        if (os64_streq(fake_requests[i].url,url)) at=i;
    if (fmod_sent(url)!=1) {
        snprintf(said,sizeof(said),"%d requests",fmod_sent(url));
        return said;
    }
    fake_field(at,"Sec-Fetch-Dest",dest,sizeof(dest));
    fake_field(at,"Origin",origin,sizeof(origin));
    fake_field(at,"Referer",referer,sizeof(referer));
    fake_field(at,"Cookie",cookie,sizeof(cookie));
    snprintf(said,sizeof(said),"%s %s %s %s",dest[0]?dest:"-",origin[0]?origin:"-",referer[0]?referer:"-",
             cookie[0]?cookie:"-");
    return said;
}
static void mr_check(const char *url, const char *want, const char *rule) {
    char name[512];
    snprintf(name,sizeof(name),"module requests: %s (%s: \"%s\", said \"%s\")",rule,url,want,mr_said(url));
    check(os64_streq(mr_said(url),want),name);
}

/* A module's own facts and what it hands on: the destination is a script's
 * for every module; the document is a src's referrer, and an importer's
 * address after its redirects its imports', no referrer from a data: one;
 * another host's cookies go only under use-credentials, which an importer
 * hands to what it imports. The Origin to its own host is the agent's:
 * Chrome names it, the standard does not. */
static void mr_graph_case(bool naming) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/m/a.js",302,"Location: https://fixture.test/lib/a.js\r\n",NULL);
    mr_answer("https://fixture.test/lib/a.js",MR_JS,"import './b.js';import 'https://b.test/n.js';note('a')");
    mr_answer("https://fixture.test/lib/b.js",MR_JS,"note('b')");
    mr_answer("https://b.test/n.js",MR_JS_ANY,"import './near.js';note('n')");
    mr_answer("https://b.test/near.js",MR_JS_ANY,"note('near')");
    mr_answer("https://b.test/c.js",MR_JS_CRED,"import './d.js';note('c')");
    mr_answer("https://b.test/d.js",MR_JS_CRED,"note('d')");
    mr_answer("https://fixture.test/i.js",MR_JS,"note('i')");
    mr_answer("https://fixture.test/x.js",MR_JS_ANY,"note('x')");
    mr_page("<script type=module src=/m/a.js></script>"
            "<script type=module crossorigin=use-credentials src=https://b.test/c.js></script>"
            "<script type=module>import '/i.js'</script>"
            "<script type=module src=\"data:text/javascript,import 'https://fixture.test/x.js'\"></script>",naming);
    mr_settle();
    check(g.page.tree!=NULL && script_rebuild() && probe_text_is("out","b|near|n|a|d|c|i|x"),
          "module requests: the graphs all ran");
    const char *own=naming ? "https://fixture.test" : "-";
    char want[256];
    snprintf(want,sizeof(want),"script %s %s who=1",own,MR_PAGE);
    mr_check("https://fixture.test/m/a.js",want,"a src names the document");
    mr_check("https://fixture.test/lib/a.js",want,"and so does the redirect's");
    mr_check("https://fixture.test/i.js",want,"an inline module's import names the document's base");
    snprintf(want,sizeof(want),"script %s https://fixture.test/lib/a.js who=1",own);
    mr_check("https://fixture.test/lib/b.js",want,"an import names its importer after redirects");
    mr_check("https://b.test/n.js","script https://fixture.test https://fixture.test/ -",
             "another host's module goes with the origin and no cookies");
    mr_check("https://b.test/near.js","script https://fixture.test https://b.test/n.js -",
             "and what it imports names it, whole to its own host");
    mr_check("https://b.test/c.js","script https://fixture.test https://fixture.test/ who=1",
             "use-credentials sends another host its cookies");
    mr_check("https://b.test/d.js","script https://fixture.test https://b.test/c.js who=1",
             "and for what it imports");
    snprintf(want,sizeof(want),"script %s - who=1",own);
    mr_check("https://fixture.test/x.js",want,"what a data: module imports names no referrer");
    mr_drop();
}

/* What an import() is asked with, by what ran it: an inline script its
 * element's crossorigin and the document's base; an outside one its own
 * address; its eval and a function of its run later, the same; a string
 * timer the document's base for resolving, no referrer; a handler
 * attribute the document. Another site's script fetched without CORS has
 * neither an address to resolve against nor one to name. */
static void mr_import_case(void) {
    fake_fetch_reset();
    static const char *const kOwn[]={"/i.js","/s/o.js","/s/ev.js","/s/later.js","/dir/timer.js","/dir/click.js","/m/far.js"};
    static char urls[8][64];
    for (size_t i=0;i<sizeof(kOwn)/sizeof(kOwn[0]);i++) {
        snprintf(urls[i],sizeof(urls[i]),"https://fixture.test%s",kOwn[i]);
        mr_answer(urls[i],MR_JS_ANY,"export default 1");
    }
    mr_answer("https://b.test/cred.js",MR_JS_CRED,"export default 1");
    mr_answer("https://b.test/plain.js",MR_JS_ANY,"export default 1");
    mr_answer("https://b.test/anon.js",MR_JS_ANY,"export default 1");
    mr_answer("https://b.test/o.js",MR_JS_CRED,"export default 1");
    mr_page("<script crossorigin=use-credentials>import('https://b.test/cred.js');import('/i.js')</script>"
            "<script crossorigin=nonsense>import('https://b.test/anon.js')</script>"
            "<script>import('https://b.test/plain.js');setTimeout(\"import('./timer.js')\",0)</script>"
            "<p id=c onclick=\"import('./click.js')\"></p>"
            "<script src=/s/loader.js crossorigin=use-credentials></script>"
            "<script src=https://b.test/far/f.js></script>",true);
    check(script_land("/s/loader.js","import('./o.js');eval(\"import('./ev.js')\");import('https://b.test/o.js');"
                      "globalThis.later=()=>import('./later.js')") && loop_settle(),
          "module requests: the page's own classic script runs");
    check(script_land("/far/f.js","import('./rel.js').then(()=>note('resolved'),e=>note(e.name+': '+e.message));"
                      "import('https://fixture.test/m/far.js')") && loop_settle(),
          "module requests: another site's classic script runs");
    now_ms+=100;
    (void)loop_settle();
    check(frames_js("later();document.getElementById('c').click()"),"module requests: the later imports are made");
    frames_answers_settle();
    mr_check("https://b.test/cred.js","script https://fixture.test https://fixture.test/ who=1",
             "an inline script's use-credentials is its import()'s");
    mr_check("https://b.test/anon.js","script https://fixture.test https://fixture.test/ -",
             "a crossorigin that is no word it knows is anonymous");
    mr_check("https://b.test/plain.js","script https://fixture.test https://fixture.test/ -","and none is too");
    mr_check(urls[0],"script https://fixture.test " MR_PAGE " who=1","an inline script's import() names the document");
    mr_check(urls[1],"script https://fixture.test https://fixture.test/s/loader.js who=1",
             "an outside script's names the script");
    mr_check(urls[2],"script https://fixture.test https://fixture.test/s/loader.js who=1","and so does its eval's");
    mr_check(urls[3],"script https://fixture.test https://fixture.test/s/loader.js who=1",
             "and one its function makes later");
    mr_check("https://b.test/o.js","script https://fixture.test https://fixture.test/ who=1",
             "and its crossorigin is its import()'s");
    mr_check(urls[4],"script https://fixture.test - who=1","a string timer's names none, and resolves on the document");
    mr_check(urls[5],"script https://fixture.test " MR_PAGE " who=1","a handler attribute's names the document");
    mr_check(urls[6],"script https://fixture.test - who=1","another site's script, asked without CORS, is not named");
    check(fmod_sent("https://b.test/far/rel.js")==0 && fmod_sent("https://fixture.test/dir/rel.js")==0 &&
          strstr(probe_text_of("out"),"TypeError: ")!=NULL && strstr(probe_text_of("out"),"resolved")==NULL,
          "module requests: and its relative import() is refused, a TypeError, with no request");
    mr_drop();
}

/* referrerpolicy governs its element's request and what the script
 * imports; a module's answer that names a policy replaces it for the
 * module's own imports, the last word it knows of the last header; a
 * classic script's answer does not. */
static void mr_policy_case(void) {
    fake_fetch_reset();
    mr_answer("https://fixture.test/p/none.js",MR_JS,"import './none-dep.js'");
    mr_answer("https://fixture.test/p/none-dep.js",MR_JS,"");
    mr_answer("https://b.test/u.js",MR_JS_ANY,"");
    mr_answer("https://fixture.test/p/head.js",MR_JS "Referrer-Policy: unsafe-url\r\n"
              "Referrer-Policy: origin, no-such-word\r\n","import './head-dep.js';import('./head-dyn.js')");
    mr_answer("https://fixture.test/p/head-dep.js",MR_JS,"");
    mr_answer("https://fixture.test/p/head-dyn.js",MR_JS "Referrer-Policy: no-referrer\r\n","import './head-last.js'");
    mr_answer("https://fixture.test/p/head-last.js",MR_JS,"");
    mr_answer("https://fixture.test/s/dyn.js",MR_JS,"");
    mr_answer("https://fixture.test/p/word.js",MR_JS,"");
    mr_page("<script type=module referrerpolicy=no-referrer src=/p/none.js></script>"
            "<script type=module referrerpolicy=UNSAFE-URL>import 'https://b.test/u.js'</script>"
            "<script type=module src=/p/head.js></script>"
            "<script type=module referrerpolicy=nonsense src=/p/word.js></script>"
            "<script referrerpolicy=origin src=/s/loader.js></script>",true);
    check(script_land("/s/loader.js","import('./dyn.js')") && loop_settle(),"module requests: the classic script runs");
    mr_settle();
    mr_check("https://fixture.test/p/none.js","script https://fixture.test - who=1",
             "no-referrer on the element is its request's");
    mr_check("https://fixture.test/p/none-dep.js","script https://fixture.test - who=1","and its imports'");
    mr_check("https://b.test/u.js","script https://fixture.test " MR_PAGE " -",
             "an inline module's unsafe-url names the page whole to another host");
    mr_check("https://fixture.test/p/head.js","script https://fixture.test " MR_PAGE " who=1",
             "a header governs no request before it");
    mr_check("https://fixture.test/p/head-dep.js","script https://fixture.test https://fixture.test/ who=1",
             "and the answer's last known word governs its imports");
    mr_check("https://fixture.test/p/head-dyn.js","script https://fixture.test https://fixture.test/ who=1",
             "its import()s too");
    mr_check("https://fixture.test/p/head-last.js","script https://fixture.test - who=1",
             "and the policy of a module import() fetched governs that one's");
    mr_check("https://fixture.test/p/word.js","script https://fixture.test " MR_PAGE " who=1",
             "a referrerpolicy it does not know is none");
    mr_check("https://fixture.test/s/dyn.js","script https://fixture.test https://fixture.test/ who=1",
             "a classic script's referrerpolicy is its import()'s");
    mr_drop();
}

/* One address two scripts name is one request, the first's, and what it
 * imports is asked for as the first asked; a modulepreload's attributes are
 * its request's as an element's are. */
static void mr_first_asker_case(void) {
    fake_fetch_reset();
    mr_answer("https://b.test/two.js",MR_JS_CRED,"import './two-dep.js'");
    mr_answer("https://b.test/two-dep.js",MR_JS_CRED,"");
    mr_answer("https://b.test/pre.js",MR_JS_CRED,"");
    mr_page("<link rel=modulepreload crossorigin=use-credentials referrerpolicy=no-referrer href=https://b.test/pre.js>"
            "<script type=module crossorigin=use-credentials src=https://b.test/two.js></script>"
            "<script type=module src=https://b.test/two.js></script>",true);
    mr_settle();
    mr_check("https://b.test/two.js","script https://fixture.test https://fixture.test/ who=1",
             "two scripts of one address make the first's request");
    mr_check("https://b.test/two-dep.js","script https://fixture.test https://b.test/two.js who=1",
             "and its imports go as the first's");
    mr_check("https://b.test/pre.js","script https://fixture.test - who=1","a modulepreload's attributes are its request's");
    mr_drop();
}

/* A server that answers a use-credentials request with a bare * is refused,
 * as CORS says of a request that carried cookies. */
static void mr_star_case(void) {
    fake_fetch_reset();
    mr_answer("https://b.test/star.js",MR_JS_ANY,"note('ran')");
    mr_page("<script type=module crossorigin=use-credentials src=https://b.test/star.js onerror=\"note('refused')\">"
            "</script>",true);
    mr_settle();
    check(script_rebuild() && probe_text_is("out","refused"),"module requests: * answers no request with cookies");
    mr_drop();
}

/* A module that could not be fetched is asked for again by the next ask,
 * whichever it is: a script element's or an import()'s; a graph one of
 * whose imports failed keeps its outer module and asks for the import
 * alone. The second asker's options are the request's. */
static void mr_again_case(void) {
    fake_fetch_reset();
    static const char *const kFail[]={"https://fixture.test/g/el.js","https://fixture.test/g/twice.js",
        "https://fixture.test/g/dyn.js","https://fixture.test/g/type.js","https://b.test/cors.js",
        "https://fixture.test/g/in.js"};
    enum { NFAIL=sizeof(kFail)/sizeof(kFail[0]) };
    for (int i=0;i<NFAIL;i++) fake_answer(NULL,kFail[i],404,MR_JS,"");
    mr_answer_now(kFail[3],200,"Content-Type: text/plain\r\n","note('plain')");
    mr_answer_now(kFail[4],200,MR_JS,"note('cors')");
    mr_answer("https://fixture.test/g/outer.js",MR_JS,"import './in.js';note('outer')");
    mr_page("<script>function add(src,attr){var s=document.createElement('script');s.type='module';s.src=src;"
            "if(attr)s.setAttribute(attr,'use-credentials');"
            "s.onload=()=>note('load');s.onerror=()=>note('error');document.head.append(s)}</script>"
            "<script type=module src=/g/el.js></script><script type=module src=/g/twice.js></script>"
            "<script type=module src=/g/type.js></script><script type=module src=https://b.test/cors.js></script>"
            "<script type=module src=/g/outer.js></script>"
            "<script>import('/g/dyn.js').catch(e=>note('dyn '+e.name))</script>",true);
    mr_settle();
    check(script_rebuild() && probe_text_is("out","dyn TypeError"),"module requests: a page whose modules all fail runs none");
    for (int i=0;i<NFAIL;i++) check(fmod_sent(kFail[i])==1,"module requests: each asked for once");
    for (int i=0;i<NFAIL;i++) mr_answer_now(kFail[i],200,MR_JS_CRED,"note('got');export default 1");
    check(frames_js("add('/g/el.js')"),"module requests: a script element names a failed module again");
    frames_answers_settle();
    check(nrequest_jobs==1 && fmod_job("/g/el.js",NULL)>=0,"module requests: which is a new request");
    mr_settle();
    check(probe_text_is("out","dyn TypeError|got|load"),"module requests: and runs, its answer good now");
    check(frames_js("add('/g/twice.js');add('/g/twice.js')"),"module requests: two script elements name another together");
    mr_settle();
    check(fmod_sent(kFail[1])==2,"module requests: which is one request");
    check(frames_js("import('/g/dyn.js').then(()=>note('dyn'));import('/g/type.js').then(()=>note('type'))"),
          "module requests: an import() names two failed modules again");
    frames_answers_settle();
    check(fmod_sent(kFail[2])==2 && fmod_sent(kFail[3])==2 && strstr(probe_text_of("out"),"dyn|type")!=NULL,
          "module requests: each asked for again, and imported");
    check(frames_js("add('https://b.test/cors.js','crossorigin')"),"module requests: one refused by CORS, with other options");
    mr_settle();
    char cookie[64]="";
    for (int i=0;i<nfake_requests;i++)
        if (os64_streq(fake_requests[i].url,kFail[4])) fake_field(i,"Cookie",cookie,sizeof(cookie));
    check(fmod_sent(kFail[4])==2 && os64_streq(cookie,"who=1"),
          "module requests: is asked for again with the second asker's options");
    check(frames_js("add('/g/outer.js')"),"module requests: and an outer module whose import failed");
    mr_settle();
    check(fmod_sent("https://fixture.test/g/outer.js")==1 && fmod_sent(kFail[5])==2 &&
          strstr(probe_text_of("out"),"got|outer|load")!=NULL,
          "module requests: is kept, its import alone asked for again, and both run");
    mr_drop();
}

/* import()s of one failing address made together make one request and share
 * its failure; one made after it failed asks again. */
static void mr_together_case(void) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/t.js",500,MR_JS,"");
    fake_answer(NULL,"https://fixture.test/deep.js",404,MR_JS,"");
    mr_answer("https://fixture.test/mid.js",MR_JS,"import './deep.js'");
    mr_answer("https://fixture.test/top.js",MR_JS,"import './mid.js'");
    mr_page("<script>for(let i=0;i<3;i++)import('/t.js').catch(e=>note(i+e.name));"
            "import('/top.js').catch(e=>note(e.message))</script>",true);
    (void)loop_settle();
    check(fmod_sent("https://fixture.test/t.js")==1 && strstr(probe_text_of("out"),"0TypeError")!=NULL &&
          strstr(probe_text_of("out"),"1TypeError")!=NULL && strstr(probe_text_of("out"),"2TypeError")!=NULL,
          "module requests: three import()s together make one request, and each is refused");
    check(strstr(probe_text_of("out"),"https://fixture.test/top.js")!=NULL &&
          strstr(probe_text_of("out"),"deep.js")==NULL,
          "module requests: a failure three modules down names the address the page gave");
    check(frames_js("import('/t.js').catch(e=>note('later'))"),"module requests: a fourth is made after they failed");
    frames_answers_settle();
    check(fmod_sent("https://fixture.test/t.js")==2 && strstr(probe_text_of("out"),"later")!=NULL,
          "module requests: and asks again");
    mr_drop();
}

/* A module that loaded is never asked for again, by either; nor is one with
 * a syntax error or one that threw, whose failure an import() is given and
 * whose second script element hears `load`, its error at the window again.
 * The broken one is last: a module that has not run when another fails to
 * resolve is evaluated again by an import() (DEBTS.md, "A module's body can
 * run twice after a failed resolve"). */
static void mr_kept_case(void) {
    fake_fetch_reset();
    mr_answer("https://fixture.test/k/good.js",MR_JS,"note('good')");
    mr_answer("https://fixture.test/k/bad.js",MR_JS,"note(;");
    mr_answer("https://fixture.test/k/throws.js",MR_JS,"note('threw');throw Error('boom')");
    mr_page("<script>onerror=(m,f)=>note('window '+(/boom/.test(m)?'boom':/SyntaxError/.test(m)?'syntax':m)+' '+"
            "f.replace(/.*\\//,''));"
            "function add(src){var s=document.createElement('script');s.type='module';s.src=src;"
            "s.onload=()=>note('load');s.onerror=()=>note('error');document.head.append(s)}</script>"
            "<script type=module src=/k/good.js></script><script type=module src=/k/throws.js></script>"
            "<script type=module src=/k/bad.js></script>",true);
    mr_settle();
    check(script_rebuild() && probe_text_is("out","good|threw|window boom throws.js|window syntax bad.js"),
          "module requests: a good module, a broken one and one that throws, each error in its module's file");
    static const struct { const char *path, *element, *import; } kKinds[]={
        {"/k/good.js","load","imported"},
        {"/k/bad.js","window syntax bad.js|load","SyntaxError"},
        {"/k/throws.js","window boom throws.js|load","Error"}};
    for (size_t i=0;i<sizeof(kKinds)/sizeof(kKinds[0]);i++) {
        char code[512], name[256], url[128];
        snprintf(url,sizeof(url),"https://fixture.test%s",kKinds[i].path);
        snprintf(code,sizeof(code),"order=[];add('%s')",kKinds[i].path);
        bool ran=frames_js(code);
        mr_settle();
        snprintf(name,sizeof(name),"module requests: a second script element of %s: \"%s\", heard \"%s\"",
                 kKinds[i].path,kKinds[i].element,probe_text_of("out"));
        check(ran && probe_text_is("out",kKinds[i].element),name);
        snprintf(code,sizeof(code),"order=[];import('%s').then(()=>note('imported'),e=>note(e.name))",kKinds[i].path);
        ran=frames_js(code);
        mr_settle();
        snprintf(name,sizeof(name),"module requests: and an import() of it: \"%s\", heard \"%s\"",kKinds[i].import,
                 probe_text_of("out"));
        check(ran && probe_text_is("out",kKinds[i].import),name);
        snprintf(name,sizeof(name),"module requests: neither asks for %s again",kKinds[i].path);
        check(fmod_sent(url)==1,name);
    }
    mr_drop();
}

/* A module an import() was the first to name, then a script element's: it is
 * asked for once and evaluated once, and the element hears `load`, with the
 * module's error at the window when it threw. */
static void mr_imported_first_case(void) {
    fake_fetch_reset();
    mr_answer("https://fixture.test/i/good.js",MR_JS,"note('good')");
    mr_answer("https://fixture.test/i/throws.js",MR_JS,"note('threw');throw Error('boom')");
    mr_page("<script>onerror=(m,f)=>note('window '+f);"
            "function add(src){var s=document.createElement('script');s.type='module';s.src=src;"
            "s.onload=()=>note('load');s.onerror=()=>note('error');document.head.append(s)}</script>",true);
    static const struct { const char *path, *imported, *element; } kKinds[]={
        {"/i/good.js","good|imported","load"},
        {"/i/throws.js","threw|Error","window https://fixture.test/i/throws.js|load"}};
    for (size_t i=0;i<sizeof(kKinds)/sizeof(kKinds[0]);i++) {
        char code[256], url[128];
        snprintf(url,sizeof(url),"https://fixture.test%s",kKinds[i].path);
        snprintf(code,sizeof(code),"order=[];import('%s').then(()=>note('imported'),e=>note(e.name))",kKinds[i].path);
        bool ran=frames_js(code);
        mr_settle();
        check(ran && probe_text_is("out",kKinds[i].imported),"module requests: an import() is the first to name a module");
        snprintf(code,sizeof(code),"order=[];add('%s')",kKinds[i].path);
        ran=frames_js(code);
        mr_settle();
        check(ran && probe_text_is("out",kKinds[i].element) && fmod_sent(url)==1,
              "module requests: a script element of it then asks for nothing and evaluates nothing again");
    }
    mr_drop();
}

/* A page whose error handler names the failing module again: each ask is a
 * request through the ordinary door, answered by a task of its own, so the
 * page asks once a landing and holds no turn. */
static void mr_retry_case(void) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/r.js",404,MR_JS,"");
    mr_page("<script>var tries=0;function add(){var s=document.createElement('script');s.type='module';s.src='/r.js';"
            "s.onerror=()=>{tries++;add();document.getElementById('out').textContent=tries};document.head.append(s)}"
            "add()</script>",true);
    bool one=true;
    for (int i=0;i<12;i++) {
        one=one && nrequest_jobs==1 && fmod_sent("https://fixture.test/r.js")==i;
        (void)fmod_land("/r.js",NULL);
        frames_answers_settle();
    }
    check(one && nrequest_jobs==1 && fmod_sent("https://fixture.test/r.js")==12 && probe_text_is("out","12"),
          "module requests: an error handler that asks again makes one request a failure, each in its own task");
    mr_drop();
}

/* The page of the cases that follow: add(src) puts a module script in the
 * head, whose load or error it notes by the file's name, and an error at
 * the window is noted. */
#define MR_ADD "<script>onerror=(m,f)=>note('window '+f);" \
    "function add(src){var s=document.createElement('script'),n=src.replace(/.*\\//,'');s.type='module';s.src=src;" \
    "s.onload=()=>note('load '+n);s.onerror=()=>note('error '+n);document.head.append(s)}</script>"

/* A preload the parser met is one ask: its module, not to be had, is not
 * asked for again at each of the parse's later looks at the tree. A script
 * element that names it then is a new ask. */
static void mr_preload_once_case(void) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/p/dead.js",404,MR_JS,"");
    mr_page(MR_ADD "<link rel=modulepreload href=/p/dead.js><script src=/p/one.js></script><p>a</p>"
            "<script src=/p/two.js></script><p>b</p>",true);
    check(fmod_land("/p/dead.js",NULL) && loop_settle(),"module requests: a preload fails while the parse waits on a script");
    check(script_land("/p/one.js","note('one')") && loop_settle() && nrequest_jobs==0,
          "module requests: the parse's next look asks for nothing");
    check(script_land("/p/two.js","note('two')") && loop_settle() && nrequest_jobs==0 &&
          fmod_sent("https://fixture.test/p/dead.js")==1,"module requests: nor the one after it");
    mr_answer_now("https://fixture.test/p/dead.js",200,MR_JS,"note('ran')");
    check(script_rebuild() && frames_js("add('/p/dead.js')"),"module requests: a script element names it");
    mr_settle();
    check(probe_text_is("out","one|two|ran|load dead.js"),"module requests: and has it");
    mr_drop();
}

/* Two scripts waiting on one module that fails both hear `error`, though the
 * first's handler asks for it again before the second hears; and an ask
 * over a cycle of modules reaches each once. */
static void mr_waiters_case(void) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/w/bad.js",404,MR_JS,"");
    mr_answer("https://fixture.test/w/a.js",MR_JS,"import './bad.js';note('a')");
    mr_answer("https://fixture.test/w/b.js",MR_JS,"import './bad.js';note('b')");
    mr_page(MR_ADD "<script>var once=0;addEventListener('error',e=>{if(e.target.src&&!once++)add('/w/bad.js')},true);"
            "add('/w/a.js');add('/w/b.js')</script>",true);
    mr_settle();
    check(probe_text_is("out","error a.js|error b.js|error bad.js") && fmod_sent("https://fixture.test/w/bad.js")==2,
          "module requests: two scripts share an import's failure, and one's handler asks for it once more");
    fake_answer(NULL,"https://fixture.test/w/late.js",404,MR_JS,"");
    mr_answer("https://fixture.test/w/x.js",MR_JS,"import './y.js';import './late.js';note('x')");
    mr_answer("https://fixture.test/w/y.js",MR_JS,"import './x.js';note('y')");
    check(frames_js("order=[];add('/w/x.js')"),"module requests: a cycle one of whose imports fails");
    mr_settle();
    check(probe_text_is("out","error x.js"),"module requests: fails");
    mr_answer_now("https://fixture.test/w/late.js",200,MR_JS,"note('late')");
    check(frames_js("order=[];add('/w/y.js');add('/w/x.js')"),"module requests: asked for again from both its sides");
    mr_settle();
    check(probe_text_is("out","late|x|y|load y.js|load x.js") && fmod_sent("https://fixture.test/w/late.js")==2 &&
          fmod_sent("https://fixture.test/w/x.js")==1 && fmod_sent("https://fixture.test/w/y.js")==1,
          "module requests: the failed import is asked for once more, and the cycle never");
    mr_drop();
}

/* A deferred script whose module failed has not heard it yet when an
 * import() asks for the module again and that fails too: the script's
 * failure is the one it was given, whether its turn comes or its page goes
 * first. */
static void mr_held_case(void) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/h/dead.js",404,MR_JS,"");
    mr_page("<script async src=/h/again.js></script>"
            "<script defer src=/h/one.js></script><script type=module src=/h/dead.js></script><p>a</p>",true);
    check(fmod_land("/h/dead.js",NULL) && loop_settle() &&
          script_land("/h/again.js","import('/h/dead.js').catch(()=>{})") && loop_settle() &&
          fmod_sent("https://fixture.test/h/dead.js")==2,"module requests: a page with a failure unheard, asked for again");
    mr_drop();
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/h/dead.js",404,MR_JS,"");
    mr_page(MR_ADD "<script type=module src=/h/dead.js onerror=\"note('error')\"></script>"
            "<script src=/h/one.js></script><p>a</p>",true);
    check(fmod_land("/h/dead.js",NULL) && loop_settle(),"module requests: a deferred script's module fails");
    fake_answer(NULL,"https://fixture.test/h/dead.js",200,"Content-Type: text/plain\r\n","");
    check(script_land("/h/one.js","import('/h/dead.js').catch(()=>note('again'))"),
          "module requests: and fails another way for an import() before the script's turn");
    mr_settle();
    check(script_rebuild() && probe_text_is("out","again|error") && fmod_sent("https://fixture.test/h/dead.js")==2 &&
          strstr(fmod_record(),"FAILED script https://fixture.test/h/dead.js: the module's server did not answer it")!=NULL,
          "module requests: the script hears its own failure");
    mr_drop();
}

/* A module an import() loaded in part, the engine having stopped at its
 * first import that failed, and the module that imported it: a script
 * element of either asks for the imports nobody had asked for, and one of
 * those failing is the element's `error`, with nothing run. */
static void mr_partial_case(void) {
    fake_fetch_reset();
    static const char *const kFail[]={"https://fixture.test/q/a.js","https://fixture.test/q/b.js",
        "https://fixture.test/q/c.js"};
    for (int i=0;i<3;i++) fake_answer(NULL,kFail[i],404,MR_JS,"");
    mr_answer("https://fixture.test/q/m.js",MR_JS,"import './a.js';import './b.js';note('m')");
    mr_answer("https://fixture.test/q/top.js",MR_JS,"import './m.js';import './c.js';note('top')");
    mr_page(MR_ADD,true);
    check(frames_js("import('/q/top.js').catch(e=>note(e.name))"),"module requests: an import() stops two modules down");
    mr_settle();
    check(probe_text_is("out","TypeError") && fmod_sent(kFail[0])==1 && fmod_sent(kFail[1])==0 && fmod_sent(kFail[2])==0,
          "module requests: at the first import that fails, the others not asked for");
    mr_answer_now(kFail[0],200,MR_JS,"note('a')");
    check(frames_js("order=[];add('/q/m.js')"),"module requests: a script element of the inner one, its failure mended");
    mr_settle();
    check(probe_text_is("out","error m.js") && fmod_sent(kFail[0])==2 && fmod_sent(kFail[1])==1,
          "module requests: asks for the import nobody had, whose failure is the element's error");
    mr_answer_now(kFail[1],200,MR_JS,"note('b')");
    check(frames_js("order=[];add('/q/top.js')"),"module requests: and one of the outer, the inner whole");
    mr_settle();
    check(probe_text_is("out","error top.js") && fmod_sent(kFail[2])==1,"module requests: asks for the outer's own");
    mr_answer_now(kFail[2],200,MR_JS,"note('c')");
    check(frames_js("order=[];add('/q/top.js')"),"module requests: and once more, all mended");
    mr_settle();
    check(probe_text_is("out","a|b|m|c|top|load top.js") && fmod_sent("https://fixture.test/q/m.js")==1 &&
          fmod_sent("https://fixture.test/q/top.js")==1,"module requests: runs, each module once, neither fetched again");
    mr_drop();
}

/* A page whose address its scripts' host holds only the start of: that start
 * is not the page's address, and no module's request names it. */
static void mr_cut_case(void) {
    static char address[OS64_DOM_URL_MAX+1024];
    int n=snprintf(address,sizeof(address),"https://fixture.test/long?q=");
    memset(address+n,'a',sizeof(address)-1-n);
    address[sizeof(address)-1]='\0';
    fake_fetch_reset();
    mr_answer("https://fixture.test/cut-src.js",MR_JS,"");
    mr_answer("https://fixture.test/cut-in.js",MR_JS,"");
    loop_asked=loop_final=address; loop_encrypted=true;
    loop_page("<script type=module src=/cut-src.js></script><script type=module>import '/cut-in.js'</script>");
    loop_asked=loop_final=NULL; loop_encrypted=false;
    g.way.identity=&s_naming_identity;
    g.way.jar=s_mr_jar=mr_jar();
    mr_settle();
    mr_check("https://fixture.test/cut-src.js","script https://fixture.test - who=1","a cut address is no src's referrer");
    mr_check("https://fixture.test/cut-in.js","script https://fixture.test - who=1","nor an inline module's import's");
    mr_drop();
}

/* WHAT GOES WHILE SOMETHING WAITS ON IT, under the sanitizers. A frame holds
 * a deferred script that has not heard its module's failure, a graph with a
 * fetch out, and a second fetch of the failed module, which failed another
 * way; then the frame is removed, or navigated, or the page goes. The fetch
 * is cancelled and nothing is heard. */
static void mr_gone_case(void) {
    static const char kFrame[]="<script>function again(){return import('/g/dead.js')}</script>"
        "<script type=module src=/g/dead.js onerror=\"parent.note('frame heard')\"></script>"
        "<script type=module src=/g/up.js onload=\"parent.note('frame ran')\"></script><script src=/g/one.js></script>";
    static const char *const kGo[]={"document.getElementById('a').remove()","document.getElementById('a').src='/g/next.html'",NULL};
    for (int how=0;how<3;how++) {
        fake_answer(NULL,"https://fixture.test/g/f.html",200,FMOD_HTML,kFrame);
        fake_answer(NULL,"https://fixture.test/g/next.html",200,FMOD_HTML,
                    "<script type=module src=/g/dead.js onerror=\"parent.note('next heard')\"></script>");
        fake_answer(NULL,"https://fixture.test/g/dead.js",404,MR_JS,"");
        mr_answer("https://fixture.test/g/up.js",MR_JS,"import './slow.js'");
        mr_answer("https://fixture.test/g/slow.js",MR_JS,"parent.note('slow')");
        frames_load_page("<p id=out>-</p><script>var order=[];function note(n){order.push(n);"
                         "document.getElementById('out').textContent=order.join('|')}</script>"
                         "<iframe id=a src=/g/f.html></iframe>",MR_PAGE,true);
        frames_scripts_settle();
        check(fmod_land("/g/dead.js",NULL) && fmod_land("/g/up.js",NULL) &&
              (frames_scripts_settle(),fmod_job("/g/slow.js",NULL)>=0),
              "module requests: a frame's deferred script has a failure to hear, another's graph a fetch out");
        mr_answer_now("https://fixture.test/g/dead.js",200,"Content-Type: text/plain\r\n","");
        check(frames_js("document.getElementById('a').contentWindow.again().catch(()=>note('again'))") &&
              (frames_scripts_settle(),probe_text_is("out","again")) && fmod_sent("https://fixture.test/g/dead.js")==2,
              "module requests: the failed module fails again, another way");
        if (kGo[how]!=NULL) {
            unsigned cancels=request_cancels;
            check(frames_js(kGo[how]) && (frames_scripts_settle(),request_cancels==cancels+1) &&
                  fmod_job("/g/slow.js",NULL)<0,"module requests: the frame goes, and its fetch is cancelled");
            fmod_settle();
            check(probe_text_is("out",how==0 ? "again" : "again|next heard"),
                  "module requests: nothing it waited for is heard, and its next document hears its own");
        }
        frames_load_drop();
        check(nrequest_jobs==0,"module requests: the page goes with no fetch left out");
    }
}

/* Two of a frame's scripts wait on one module that fails, and the handler of
 * the first asks for it again and removes the frame, or navigates it: the
 * module's record, asked for a second time, goes with the frame. */
static void mr_gone_in_handler_case(void) {
    static const char *const kGo[]={"parent.document.getElementById('a').remove()","location.href='/g/after.html'"};
    for (int how=0;how<2;how++) {
        char frame[1024];
        snprintf(frame,sizeof(frame),"<script>var once=0;function heard(){parent.note('heard');if(once++)return;"
                 "var s=document.createElement('script');s.type='module';s.src='/g/bad.js';document.head.append(s);%s}</script>"
                 "<script type=module src=/g/a.js onerror=heard()></script>"
                 "<script type=module src=/g/b.js onerror=heard()></script>",kGo[how]);
        fake_answer(NULL,"https://fixture.test/g/f.html",200,FMOD_HTML,frame);
        fake_answer(NULL,"https://fixture.test/g/after.html",200,FMOD_HTML,"<script>parent.note('after')</script>");
        mr_answer("https://fixture.test/g/a.js",MR_JS,"import './bad.js'");
        mr_answer("https://fixture.test/g/b.js",MR_JS,"import './bad.js'");
        fake_answer(NULL,"https://fixture.test/g/bad.js",404,MR_JS,"");
        frames_load_page("<p id=out>-</p><script>var order=[];function note(n){order.push(n);"
                         "document.getElementById('out').textContent=order.join('|')}</script>"
                         "<iframe id=a src=/g/f.html></iframe>",MR_PAGE,true);
        frames_scripts_settle();
        fmod_settle();
        /* Whether the second script of a document on its way out hears its
         * failure first is the navigation's to say, not the map's. */
        const char *log=probe_text_of("out");
        check(log!=NULL && (how==0 ? os64_streq(log,"heard") : strncmp(log,"heard|",6)==0 && strstr(log,"|after")!=NULL) &&
              fmod_sent("https://fixture.test/g/bad.js")==1 && nrequest_jobs==0,
              "module requests: a frame its own error handler sends away takes the module's second fetch with it");
        frames_load_drop();
    }
}

/* A frame touched before its document comes keeps its window, and the map of
 * the document it was born with is replaced: a fetch that map had out and a
 * module it asked for twice are the old document's, and the next one's
 * modules, numbered from one again, take no answer of theirs. */
static void mr_gone_kept_case(void) {
    fake_answer(NULL,"https://fixture.test/g/f.html",200,FMOD_HTML,"<script type=module src=/g/new.js></script>");
    fake_answer(NULL,"https://fixture.test/g/dead.js",404,MR_JS,"");
    mr_answer("https://fixture.test/g/old.js",MR_JS,"parent.note('old')");
    mr_answer("https://fixture.test/g/new.js",MR_JS,"parent.note('new')");
    frames_load_page("<p id=out>-</p><iframe id=a src=/g/f.html></iframe>",MR_PAGE,true);
    check(frames_js("var w=document.getElementById('a').contentWindow,d=w.document;w.mark='born';window.order=[];"
                    "window.note=n=>{order.push(n);document.getElementById('out').textContent=order.join('|')};"
                    "function put(src){var s=d.createElement('script');s.type='module';s.src=src;"
                    "s.onerror=()=>{note('dead');w.eval(\"import('/g/dead.js').catch(()=>parent.note('again'))\")};"
                    "d.head.append(s)}put('/g/old.js');put('/g/dead.js')") &&
          fmod_job("/g/old.js",NULL)>=0 && fmod_land("/g/dead.js",NULL) && script_turn() &&
          probe_text_is("out","dead|again") && fmod_sent("https://fixture.test/g/dead.js")==2,
          "module requests: a frame's first document has a fetch out and a module that failed twice");
    unsigned cancels=request_cancels;
    frames_scripts_settle();
    check(frames_js("note(document.getElementById('a').contentWindow.mark)") && request_cancels==cancels+1 &&
          fmod_job("/g/old.js",NULL)<0 && fmod_job("/g/new.js",NULL)>=0,
          "module requests: its next document keeps its window, and the old one's fetch is cancelled");
    fmod_settle();
    check(probe_text_is("out","dead|again|born|new"),"module requests: and only the next document's module runs");
    frames_load_drop();
}

/* An import() a frame's function made, waiting on its module's top-level
 * await when the frame goes: the module goes on, what it asks for next is
 * refused, and the parent holds the promise. */
static void mr_gone_import_case(void) {
    fake_answer(NULL,"https://fixture.test/g/f.html",200,FMOD_HTML,"<script>function load(){return import('/g/wait.js')}</script>");
    mr_answer("https://fixture.test/g/wait.js",MR_JS,"const p=parent;await p.gate;p.note('on');"
              "await import('./later.js').catch(e=>p.note(e.name))");
    frames_load_page("<p id=out>-</p><script>var order=[],open,gate=new Promise(r=>open=r);function note(n){order.push(n);"
                     "document.getElementById('out').textContent=order.join('|')}</script>"
                     "<iframe id=a src=/g/f.html></iframe>",MR_PAGE,true);
    frames_scripts_settle();
    check(frames_js("document.getElementById('a').contentWindow.load().then(()=>note('done'),e=>note('lost'))") &&
          (frames_scripts_settle(),frames_js("document.getElementById('a').remove()")) &&
          fmod_sent("https://fixture.test/g/wait.js")==1,
          "module requests: a frame's import() waits on its module's await, and the frame goes");
    frames_scripts_settle();
    check(frames_js("open()"),"module requests: then what it awaits comes");
    frames_scripts_settle();
    check(probe_text_is("out","on|TypeError|done") && !frames_requested("https://fixture.test/g/later.js"),
          "module requests: a gone frame's module goes on, asks for nothing, and settles the import()");
    frames_load_drop();
}

/* A frame's error, uncaught in its parent, whose first listener removes the
 * frame that made it: a second listener, and the event kept until the frame
 * has gone, name its file still. */
static void mr_gone_report_case(void) {
    fake_answer(NULL,"https://fixture.test/g/lib.html",200,FMOD_HTML,"<script>function boom(){throw Error('b')}</script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=/g/lib.html></iframe>",MR_PAGE,true);
    frames_scripts_settle();
    check(frames_js("window.said=[];var f=document.getElementById('a');"
                    "addEventListener('error',e=>{window.kept=e;f.remove()});addEventListener('error',e=>said.push(e.filename));"
                    "addEventListener('go',()=>f.contentWindow.boom());dispatchEvent(new Event('go'))"),
          "module requests: a listener for a frame's error removes the frame");
    fmod_settle();
    check(frames_js("said.push(kept.filename);document.getElementById('out').textContent=said.join('|')") &&
          probe_text_is("out","https://fixture.test/g/lib.html|https://fixture.test/g/lib.html"),
          "module requests: the error's file is the frame's to the next listener, and once the frame is gone");
    frames_load_drop();
}

/* An error a frame's script made, uncaught in its parent: the file its line
 * counts in is the frame's, whose scripts are numbered apart from the
 * parent's. */
static void mr_frame_file_case(void) {
    fake_answer(NULL,"https://fixture.test/f/lib.html",200,FMOD_HTML,"<script>function boom(){throw Error('b')}</script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=/f/lib.html></iframe>",MR_PAGE,true);
    frames_scripts_settle();
    check(frames_js("onerror=(m,f)=>{document.getElementById('out').textContent=f};"
                    "addEventListener('go',()=>document.getElementById('a').contentWindow.boom());"
                    "dispatchEvent(new Event('go'))"),"module requests: a page calls its frame's function, which throws");
    fmod_settle();
    check(probe_text_is("out","https://fixture.test/f/lib.html"),"module requests: the error is in the frame's file");
    frames_load_drop();
}

/* Where a policy requires trusted types (TRUSTED_TYPES.md § 3.1), a module
 * script's `src` is a script-address sink and an import()'s specifier is
 * none: the request goes to the address the default policy answers, said as
 * the element says it, an address refused is no request, and nobody is
 * asked of an import()'s address, a module's imports or a parsed `src`. */
static void mr_trusted_case(void) {
    fake_fetch_reset();
    mr_answer("https://fixture.test/m/a.js",MR_JS,"import './in.js';note('a')");
    mr_answer("https://fixture.test/m/in.js",MR_JS,"note('in')");
    mr_answer("https://fixture.test/m/b.js",MR_JS,"note('b')");
    mr_answer("https://b.test/own.js",MR_JS_CRED,"note('own')");
    mr_answer("https://fixture.test/m/call.js",MR_JS,"note('call')");
    mr_answer("https://fixture.test/m/tag.js",MR_JS,"note('tag')");
    mr_page("<script>var asked=[],m=document.createElement('meta');m.httpEquiv='Content-Security-Policy';"
            "m.content=\"require-trusted-types-for 'script'\";document.head.append(m);"
            "trustedTypes.createPolicy('default',{createScriptURL:function(s,t,k){asked.push(k+' '+s);"
            "return s==='no'?null:'/m/'+s+'.js'}});"
            "var own=trustedTypes.createPolicy('own',{createScriptURL:function(s){return s}});"
            "function put(f){var s=document.createElement('script');s.type='module';try{f(s)}catch(e){note(e.name)}"
            "document.body.append(s)}"
            "put(function(s){s.src='a'});put(function(s){s.setAttribute('src','b')});put(function(s){s.src='no'});"
            "put(function(s){s.crossOrigin='use-credentials';s.src=own.createScriptURL('https://b.test/own.js')});"
            "import('/m/call.js')</script>"
            "<script type=module src=/m/tag.js></script>"
            "<script>onload=function(){note(asked.join())}</script>",true);
    mr_settle();
    static const char kRan[]="TypeError|call|tag|in|a|own|b|HTMLScriptElement src a,HTMLScriptElement src b,"
                             "HTMLScriptElement src no";
    char name[512];
    bool rebuilt=script_rebuild();
    snprintf(name,sizeof(name),"module requests: a policy is asked of a src a script gives a module, "
             "and of nothing else (\"%s\")",probe_text_of("out"));
    check(rebuilt && probe_text_is("out",kRan),name);
    mr_check("https://fixture.test/m/a.js","script https://fixture.test " MR_PAGE " who=1",
             "the address a policy answered is asked for as its script says");
    mr_check("https://fixture.test/m/b.js","script https://fixture.test " MR_PAGE " who=1","and one set as an attribute");
    mr_check("https://b.test/own.js","script https://fixture.test https://fixture.test/ who=1",
             "and a trusted one, with the credentials its element names");
    mr_check("https://fixture.test/m/in.js","script https://fixture.test https://fixture.test/m/a.js who=1",
             "what it imports is asked of nobody");
    mr_check("https://fixture.test/m/call.js","script https://fixture.test " MR_PAGE " who=1",
             "and neither is an import()");
    mr_check("https://fixture.test/dir/no","0 requests","an address refused is no request");
    mr_drop();
}

/* What a navigation would save as a file is a module like any other: an
 * answer sent as an attachment runs by its type, one of a file's type is
 * refused by it, and neither is offered to save. A file: address is no
 * request of a page from the network. */
static void mr_file_case(void) {
#define MR_SENT "Content-Disposition: attachment; filename=a.js\r\n"
    fake_fetch_reset();
    mr_answer("https://fixture.test/sent.js",MR_JS MR_SENT,"import './sent-in.js';note('sent')");
    mr_answer("https://fixture.test/sent-in.js",MR_JS MR_SENT,"note('sent in')");
    mr_answer("https://fixture.test/sent-call.js",MR_JS MR_SENT,"note('sent call')");
    mr_answer("https://fixture.test/file.js","Content-Type: application/zip\r\n" MR_SENT,"note('file ran')");
    mr_page("<script type=module src=/sent.js onload=\"note('load')\"></script>"
            "<script type=module src=/file.js onload=\"note('file load')\" onerror=\"note('file error')\"></script>"
            "<script type=module src=file:///etc/m.js onload=\"note('local load')\" onerror=\"note('local error')\"></script>"
            "<script>onload=()=>import('/sent-call.js').then(()=>import('/file.js?again')).catch(e=>note(e.name))"
            ".then(()=>import('file:///etc/m.js')).catch(e=>note('local '+e.name))</script>",true);
    mr_settle();
    char name[512];
    bool rebuilt=script_rebuild();
    snprintf(name,sizeof(name),"module requests: a module sent as an attachment runs, and a file is none (\"%s\")",
             probe_text_of("out"));
    check(rebuilt && probe_text_is("out","sent in|sent|load|file error|local error|sent call|TypeError|local TypeError"),name);
    check(s_ask.url==NULL && !fmod_sent("file:///etc/m.js"),
          "module requests: and nothing is offered to save, nor asked of the machine's files");
    mr_drop();
#undef MR_SENT
}

/* An error in an inline module is in the page's file; HTML names it by the
 * document's address, never by the name yonder gives it for the engine. */
static void mr_inline_file_case(void) {
    fake_fetch_reset();
    mr_page("<script>onerror=(m,f)=>note(f)</script><script type=module>throw Error('x')</script>",true);
    mr_settle();
    check(script_rebuild() && probe_text_is("out",MR_PAGE),"module requests: an inline module's error is in the page's file");
    mr_drop();
}

/* A frame's modules are asked for as its own document says, whoever put
 * them there: a sandboxed frame's src names no referrer, its origin being
 * opaque, and what its inline module imports names its base URL; a srcdoc
 * frame's inline module names its parent's, its base; and a module the
 * parent's script puts in a frame names the frame. */
static void mr_frames_case(void) {
    fake_answer(NULL,"https://fixture.test/f/box.html",200,FMOD_HTML,
                "<script type=module src=box.js></script><script type=module>import './box-in.js'</script>");
    fake_answer(NULL,"https://fixture.test/f/kid.html",200,FMOD_HTML,"<p id=x>-</p>");
    mr_answer("https://fixture.test/f/box.js",MR_JS_ANY,"");
    mr_answer("https://fixture.test/f/box-in.js",MR_JS_ANY,"");
    mr_answer("https://fixture.test/dir/doc.js",MR_JS,"");
    mr_answer("https://fixture.test/f/put.js",MR_JS,"import './put-in.js'");
    mr_answer("https://fixture.test/f/put-in.js",MR_JS,"document.getElementById('x').textContent='put'");
    frames_load_page("<p id=out>-</p><iframe id=a sandbox=allow-scripts src=/f/box.html></iframe>"
                     "<iframe id=b srcdoc=\"<script type=module>import './doc.js'</script>\"></iframe>"
                     "<iframe id=c src=/f/kid.html></iframe>",MR_PAGE,true);
    g.way.identity=&s_naming_identity;
    g.way.jar=s_mr_jar=mr_jar();
    frames_scripts_settle();
    fmod_settle();
    check(frames_js("var d=document.getElementById('c').contentDocument,s=d.createElement('script');s.type='module';"
                    "s.src='put.js';d.body.append(s)"),"module requests: the parent puts a module in its frame");
    fmod_settle();
    check(os64_streq(frames_text_in(frames_of(&g.page,"c"),"x"),"put"),"module requests: which runs there");
    mr_check("https://fixture.test/f/box.js","script null - -","a sandboxed frame's src names no referrer");
    mr_check("https://fixture.test/f/box-in.js","script null https://fixture.test/f/box.html -",
             "and its inline module's import names the frame's base");
    mr_check("https://fixture.test/dir/doc.js","script https://fixture.test " MR_PAGE " who=1",
             "a srcdoc frame's inline module names its base, its parent's");
    mr_check("https://fixture.test/f/put.js","script https://fixture.test https://fixture.test/f/kid.html who=1",
             "a module a parent puts in a frame is the frame's request");
    mr_check("https://fixture.test/f/put-in.js","script https://fixture.test https://fixture.test/f/put.js who=1",
             "and its import names it");
    g.way.jar=NULL;
    frames_load_drop();
    way_jar_free(s_mr_jar);
    s_mr_jar=NULL;
}

/* A sheet's and a picture's CORS request to the page's own host name its
 * origin as a script's does, by the agent; a plain one names none. */
static void mr_element_case(bool naming, bool cors) {
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/s.css",200,"Content-Type: text/css\r\n","p{color:red}");
    fake_answer(NULL,"https://fixture.test/p.png",200,"Content-Type: image/png\r\n","SIZED 80x40");
    char page[256], origin[2][256], what[160];
    snprintf(page,sizeof(page),"<link rel=stylesheet %s href=/s.css><img %s src=/p.png>",
             cors ? "crossorigin" : "",cors ? "crossorigin" : "");
    loop_asked=loop_final=MR_PAGE; loop_encrypted=true;
    loop_page(page);
    loop_asked=loop_final=NULL; loop_encrypted=false;
    g.way.identity=naming ? &s_naming_identity : &s_window_identity;
    /* The picture takes the pool's one slot from the page's trip, which
     * loop_drop lets go from there. */
    void *trip=pool_work.job;
    check(loop_settle() && style_worker_land("/s.css",false),"module requests: a page's sheet is asked for");
    (void)loop_settle();
    check(sizes_run() && pool_work.job==NULL,"module requests: and its picture");
    pool_work.job=trip;
    static const char *const kUrls[2]={"https://fixture.test/s.css","https://fixture.test/p.png"};
    for (int k=0;k<2;k++) {
        int at=-1;
        for (int i=0;i<nfake_requests;i++)
            if (os64_streq(fake_requests[i].url,kUrls[k])) at=i;
        fake_field(at,"Origin",origin[k],sizeof(origin[k]));
        snprintf(what,sizeof(what),"module requests: a %s %s to its own host names %s origin%s",cors ? "CORS" : "plain",
                 k==0 ? "sheet" : "picture",naming && cors ? "its" : "no",naming ? ", Chrome's agent" : "");
        check(at>=0 && os64_streq(origin[k],naming && cors ? "https://fixture.test" : ""),what);
    }
    loop_drop();
    fake_fetch_reset();
}

static void module_request_cases(void) {
    mr_element_case(true,true);
    mr_element_case(true,false);
    mr_element_case(false,true);
    mr_graph_case(true);
    mr_graph_case(false);
    mr_import_case();
    mr_policy_case();
    mr_first_asker_case();
    mr_star_case();
    mr_again_case();
    mr_together_case();
    mr_kept_case();
    mr_imported_first_case();
    mr_retry_case();
    mr_preload_once_case();
    mr_waiters_case();
    mr_held_case();
    mr_partial_case();
    mr_cut_case();
    mr_inline_file_case();
    mr_file_case();
    mr_trusted_case();
    if (s_frames_switch) {
        mr_frames_case();
        mr_frame_file_case();
        mr_gone_case();
        mr_gone_in_handler_case();
        mr_gone_kept_case();
        mr_gone_import_case();
        mr_gone_report_case();
    }
}
