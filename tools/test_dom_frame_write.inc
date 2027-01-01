/* A WINDOW'S DOCUMENT REOPENED (dom.h § THE WINDOW'S DOCUMENT REOPENED,
 * IFRAME.md § A frame's document reopened): open(), write() and close() on
 * a child window's document, called from the parent's realm, against a
 * host of this file's own (a libhtml reopen parser, the end's verdict
 * chosen by the case), so each rule of the binding's half is seen alone:
 * the routing to the window's own host, the open steps' order, the erase,
 * the address, another origin refused, a refusal before the erase
 * changing nothing, the written
 * inline script run inside the call, the end's events in Chrome's order and
 * in the realm that owns each target, what the host holds, the readiness
 * moved once, the ignored write, the muted element load, a reopen inside
 * the end (one element load for one end), a table with no
 * prepare refusing before anything is readied, and the window whose host
 * has no table keeping the old refusal. Run after the
 * child-install fixture is known. */

/* The host: one written parse at a time, for the child's document. */
static struct {
    os64_html_document_t *doc;          /* the child's arena */
    os64_html_parser_t *parser;         /* the written parse, from prepare */
    bool promoted, ending, inside, stopped, muted;
    int64_t prepare_answer;             /* OK, or the refusal prepare gives */
    os64_dom_insertion_t ignored;       /* NONE, or NONE_IGNORED while a script "from a file" runs */
    uint8_t end;                        /* the end's verdict: OS64_DOM_WRITTEN_* */
    const os64_html_node_t *element;    /* the frame element the end names */
    char log[2048];                     /* the verbs, in order */
    char ends[8];                       /* each end: L inside the window's load (window_loading), n not */
} s_fw;

static void fw_log(const char *what)
{
    size_t n = strlen(s_fw.log);
    snprintf(s_fw.log + n, sizeof(s_fw.log) - n, "%s%s", n ? "," : "", what);
}

static os64_dom_insertion_t fw_insertion(void *opaque)
{
    (void)opaque;
    return s_fw.inside ? OS64_DOM_INSERTION_POINT : s_fw.ignored;
}

static int64_t fw_prepare(void *opaque)
{
    (void)opaque;
    fw_log("prepare");
    if (s_fw.prepare_answer != OS64_HTML_OK) return s_fw.prepare_answer;
    os64_html_options_t options = os64_html_options_default();
    options.scripting = true;
    int64_t status = OS64_HTML_NO_MEMORY;
    os64_html_parser_t *parser = os64_html_parser_for_reopen(s_fw.doc, &options, &status);
    if (parser == NULL) return status;
    if (s_fw.parser != NULL) (void)os64_html_parser_abandon(s_fw.parser);
    s_fw.parser = parser;
    s_fw.promoted = s_fw.ending = s_fw.inside = s_fw.stopped = false;
    return OS64_HTML_OK;
}

/* The commit, keeping the mute flag as a host does: a document reopened
 * while its element hears a load names no element at its end. */
static void fw_commit(void *opaque, const char *url, bool muted)
{
    (void)opaque;
    char line[600];
    snprintf(line, sizeof(line), "commit %s%s", url != NULL ? url : "itself", muted ? " muted" : "");
    fw_log(line);
    check(s_fw.doc->document->first_child == NULL, "frame write: the binding emptied the document before the commit");
    s_fw.promoted = os64_html_document_promote(s_fw.doc, s_fw.parser) == OS64_HTML_OK;
    check(s_fw.promoted, "frame write: the reopen parser is promoted");
    s_fw.muted |= muted;
}

/* The end reached: the case's verdict, and the parse closed. */
static void fw_over(os64_dom_written_t *out)
{
    out->end = s_fw.end;
    out->element = s_fw.muted ? NULL : s_fw.element;
    size_t n = strlen(s_fw.ends);
    if (n + 1 < sizeof(s_fw.ends)) s_fw.ends[n] = out->window_loading ? 'L' : 'n';
    (void)os64_html_parser_abandon(s_fw.parser);
    s_fw.parser = NULL;
    s_fw.promoted = false;
}

static int64_t fw_parsed(int64_t r, os64_dom_written_t *out)
{
    while (r == OS64_HTML_SCRIPT) {
        os64_html_node_t *script = os64_html_parser_script(s_fw.parser);
        if (os64_dom_script_kind(script) == OS64_DOM_SCRIPT_CLASSIC && os64_html_attr(script, "src") == NULL) {
            s_fw.inside = true;
            out->inside = script;
            return r;
        }
        s_fw.stopped = true;
        return r;
    }
    if (r == OS64_HTML_OK && s_fw.ending) fw_over(out);
    return r;
}

static int64_t fw_append(void *opaque, const char *utf8, size_t length, os64_dom_written_t *out)
{
    (void)opaque;
    fw_log("append");
    if (s_fw.parser == NULL || !s_fw.promoted || s_fw.inside) return OS64_HTML_BAD_ARGUMENT;
    int64_t r = os64_html_parser_append(s_fw.parser, utf8, length);
    if (r == OS64_HTML_BAD_ARGUMENT) return r;
    return s_fw.stopped ? OS64_HTML_SCRIPT : fw_parsed(r, out);
}

static int64_t fw_resume(void *opaque, os64_dom_written_t *out)
{
    (void)opaque;
    fw_log("resume");
    if (s_fw.parser == NULL || !s_fw.inside) return OS64_HTML_BAD_ARGUMENT;
    s_fw.inside = false;
    return fw_parsed(os64_html_parser_resume(s_fw.parser), out);
}

static int64_t fw_close(void *opaque, os64_dom_written_t *out)
{
    (void)opaque;
    fw_log("close");
    if (s_fw.parser == NULL || !s_fw.promoted || s_fw.ending) return OS64_HTML_BAD_ARGUMENT;
    s_fw.ending = true;
    int64_t r = os64_html_parser_end(s_fw.parser);
    if (r == OS64_HTML_SCRIPT && (s_fw.stopped || s_fw.inside)) return OS64_HTML_OK;
    return fw_parsed(r, out);
}

/* A write at the running script's insertion point. */
static int64_t fw_write(void *opaque, const char *utf8, size_t length)
{
    (void)opaque;
    if (s_fw.parser == NULL || !s_fw.inside) return OS64_HTML_BAD_ARGUMENT;
    fw_log("write");
    return os64_html_parser_write(s_fw.parser, utf8, length);
}

static os64_dom_script_answer_t fw_connected(void *opaque, const os64_html_node_t *script)
{
    (void)opaque; (void)script;
    fw_log("connected");
    return OS64_DOM_SCRIPT_RUN;
}

static const os64_dom_reopen_t kFwReopen = {fw_insertion, fw_prepare, fw_commit, fw_append, fw_resume, fw_close};

/* A frame hook that makes no frame: frames on for the walk's case, whose
 * iframe needs no window. */
static void fw_no_frame(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    (void)opaque; (void)holder; (void)element;
}

/* How many times libdom asked libhtml whether an iframe is owed its turn:
 * one ask a node a birth walk visits (the link wraps the call). */
static unsigned long s_fw_owed_asked;
bool __real_os64_html_iframe_birth_owed(const os64_html_node_t *node);
bool __wrap_os64_html_iframe_birth_owed(const os64_html_node_t *node);
bool __wrap_os64_html_iframe_birth_owed(const os64_html_node_t *node)
{
    s_fw_owed_asked++;
    return __real_os64_html_iframe_birth_owed(node);
}

static const os64_html_node_t *fw_by_id(const os64_html_node_t *n, const char *id)
{
    for (const os64_html_node_t *c = n->first_child; c != NULL; c = c->next) {
        const os64_html_attr_t *a = c->kind == OS64_HTML_ELEMENT ? os64_html_attr(c, "id") : NULL;
        if (a != NULL && !strcmp(a->value, id)) return c;
        const os64_html_node_t *found = fw_by_id(c, id);
        if (found != NULL) return found;
    }
    return NULL;
}

/* A host's table that answers the insertion point alone, as a page that
 * reopens no document of its own hands one (yonder's root). */
static const os64_dom_reopen_t kFwInsertionOnly = {fw_insertion, NULL, NULL, NULL, NULL, NULL};

/* The child's address when a case sets one (NULL: the parent's origin). */
static const char *s_fw_kid_url;
/* And the base its creator gave it (NULL: none). */
static const char *s_fw_kid_base;

/* The parent page (child_install_open's, its document kept so the end can
 * name its #box as the frame element), and the child `kid` (at
 * s_fw_kid_url), its host the one above with `table` (NULL: none); false
 * when a step failed. */
typedef struct {
    ChildInstallFixture f;
    const os64_html_node_t *box;
    os64_dom_child_t child;
} FrameWriteFixture;

static bool fw_open(FrameWriteFixture *w, const os64_dom_reopen_t *table)
{
    memset(&s_fw, 0, sizeof(s_fw));
    s_fw.prepare_answer = OS64_HTML_OK;
    s_fw.end = OS64_DOM_WRITTEN_ENDED | OS64_DOM_WRITTEN_DOM_LOADED | OS64_DOM_WRITTEN_LOAD;
    ChildInstallFixture *f = &w->f;
    memset(w, 0, sizeof(*w));
    os64_js_config_t config = fixture_config();
    os64_js_outcome_t out;
    if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &f->runtime, &out) != OS64_JS_OK)
        return false;
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    /* With the host's settings on, so the open steps find the entry
     * document (the script's, the parent's) as yonder's do. */
    f->cluster = os64_dom_cluster_create_with_timer_settings(f->runtime, &limits, &out);
    f->parent = os64_js_primary_realm(f->runtime, OS64_JS_ABI_ID, &out);
    f->options = p2b_options("https://write.example/page#top");
    f->options.modern = true;
    DomFixture doc = child_install_document();
    w->box = fw_by_id(doc.document->document, "box");
    os64_dom_admission_t a = os64_dom_create_in_realm(f->cluster, f->parent, doc.document, doc.state, &f->options, &out);
    f->binding = a.binding;
    if (!a.consumed) { os64_page_state_free(doc.state); os64_html_document_free(doc.document); }
    check(a.binding && a.consumed && w->box != NULL, "frame write: the parent installed");
    if (f->binding == NULL) return false;
    f->installation.engine_headroom = OS64_DOM_CHILD_ENGINE_HEADROOM;
    f->installation.now_ms = 2000; f->installation.now_us = 2000000;
    f->installation.timing.origin_us = 1000000;
    f->installation.timing.origin_epoch_us = 1234000000;
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; ++i) f->installation.timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    os64_dom_options_t options = p2b_options(s_fw_kid_url != NULL ? s_fw_kid_url : "https://write.example/kid.html");
    options.base_url = s_fw_kid_base;
    options.modern = true;
    options.readiness = OS64_DOM_COMPLETE;
    if (table != NULL) {
        options.reopen = table;
        options.write = fw_write;
        options.script_connected = fw_connected;
        options.host_opaque = &s_fw;
    }
    f->pending = child_install_document();
    s_fw.doc = f->pending.document;
    w->child = os64_dom_create_child(f->cluster, f->pending.document, f->pending.state, &options, &f->installation, &out);
    child_install_unconsumed(&f->pending, w->child);
    check(w->child.state == OS64_DOM_CHILD_ACTIVE, "frame write: the child installed");
    if (w->child.state != OS64_DOM_CHILD_ACTIVE) return false;
    child_install_publish(f, w->child, "kid");
    return true;
}

static void fw_close_fixture(FrameWriteFixture *w)
{
    if (s_fw.parser != NULL) (void)os64_html_parser_abandon(s_fw.parser);
    s_fw.parser = NULL;
    child_install_close(&w->f, OS64_JS_TEARDOWN_FATAL);
}

/* The listeners a case's log is made of, on the child's document and
 * window and the parent's #box, added after the open erases the child's
 * own: each readystatechange with the readiness it finds, and each event
 * with the realm that heard it. */
#define FW_LISTEN STORAGE_ASSERT \
    "var d=kid.document,log=[];" \
    "function listen(){d.addEventListener('readystatechange',function(){log.push('rs:'+d.readyState)});" \
    "d.addEventListener('DOMContentLoaded',function(e){log.push('dcl'+(e instanceof kid.Event?'@kid':'@top'))});" \
    "kid.addEventListener('load',function(e){log.push('wload'+(e instanceof kid.Event?'@kid':'@top'))});}" \
    "document.getElementById('box').addEventListener('load',function(e){" \
    "log.push('eload'+(e instanceof Event?'@top':'@kid'))});"

static void dom_frame_write_cases(void)
{
    FrameWriteFixture w;
    char script[4096];

    /* The whole call from the parent: the open steps in their order (the
     * host's prepare before anything changes, the commit after the
     * emptying, at the entry document's address with its fragment gone),
     * the written script run inside the write that wrote it and changing
     * the written document, and close() reaching the end with Chrome's
     * order, each event in the realm that owns its target. */
    if (fw_open(&w, &kFwReopen)) {
        s_fw.element = w.box;
        snprintf(script, sizeof(script), FW_LISTEN
                 "var same=d;d.open();listen();assert(d.readyState==='loading','loading after open');"
                 "assert(d.URL==='https://write.example/page','the entry document\\'s address: '+d.URL);"
                 "assert(!d.documentElement,'emptied');"
                 "d.write('<p id=x>hi</p><script>document.getElementById(\"x\").textContent+=\"!\";"
                 "window.seen=document.getElementById(\"x\").textContent;window.opened=document.open()===document;"
                 "document.write(\"<i id=w>in</i>\")<\\/script>');"
                 "assert(kid.seen==='hi!','the written script ran inside the write: '+kid.seen);"
                 "assert(kid.opened===true&&d.getElementById('x'),'its open() answered the document unchanged');"
                 "assert(d.getElementById('w')&&d.getElementById('w').textContent==='in','its write went in at its point');"
                 "assert(d.readyState==='loading'&&log.length===0,'nothing fired before close: '+log);"
                 "d.close();"
                 "assert(log.join()==='rs:interactive,dcl@kid,rs:complete,wload@kid,eload@top',log.join());"
                 "assert(same===kid.document&&d.readyState==='complete','the same document, complete');");
        realm_script(w.f.parent, script, "frame write: open, a written script, and close from the parent");
        check(!strcmp(s_fw.log, "prepare,commit https://write.example/page,append,connected,write,resume,close"),
              "frame write: the host's verbs in the open steps' order");
        if (strcmp(s_fw.log, "prepare,commit https://write.example/page,append,connected,write,resume,close"))
            fprintf(stderr, "frame write: verbs %s\n", s_fw.log);
        /* The host's own dispatches of what was already fired move the
         * readiness nowhere and fire no readystatechange a second time
         * (the "already there" rule). */
        os64_js_outcome_t out;
        os64_dom_event_t dcl = {.type = "DOMContentLoaded", .bubbles = true};
        os64_dom_event_t load = {.type = "load"};
        check(os64_dom_dispatch(w.child.binding, s_fw.doc->document, &dcl, NULL, &out) == OS64_JS_OK &&
              os64_dom_dispatch(w.child.binding, NULL, &load, NULL, &out) == OS64_JS_OK,
              "frame write: the host's later dispatches run");
        realm_script(w.f.parent, STORAGE_ASSERT
                     "assert(log.join()==='rs:interactive,dcl@kid,rs:complete,wload@kid,eload@top,dcl@kid,wload@kid',"
                     "'nothing moved twice: '+log.join());",
                     "frame write: a dispatch finding the readiness already there moves nothing");
        /* A second open() replaces the first written document; a write with
         * no open() after the end opens it again. */
        realm_script(w.f.parent, STORAGE_ASSERT
                     "d.open();d.write('<p id=y>two</p>');d.close();"
                     "assert(!d.getElementById('x')&&d.getElementById('y').textContent==='two','replaced');"
                     "d.write('<p id=z>implicit</p>');assert(d.readyState==='loading'&&!d.getElementById('y'),'opened again');"
                     "d.close();assert(d.getElementById('z')&&d.readyState==='complete','and closed');",
                     "frame write: a second open() and an implicit one");
        fw_close_fixture(&w);
    }

    /* open() erases the document's listeners and the window's, its handler
     * slots too; the parent's own are untouched. */
    if (fw_open(&w, &kFwReopen)) {
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document,heard=[];d.addEventListener('ping',function(){heard.push('doc')});"
                     "kid.addEventListener('ping',function(){heard.push('win')});kid.onresize=function(){heard.push('slot')};"
                     "d.onclick=function(){heard.push('dslot')};"
                     "window.addEventListener('ping',function(){heard.push('top')});"
                     "d.open();d.dispatchEvent(new kid.Event('ping'));kid.dispatchEvent(new kid.Event('ping'));"
                     "kid.dispatchEvent(new kid.Event('resize'));d.dispatchEvent(new kid.Event('click'));"
                     "window.dispatchEvent(new Event('ping'));d.close();"
                     "assert(heard.join()==='top','only the parent\\'s listener: '+heard.join());"
                     "assert(kid.onresize===null&&d.onclick===null,'the slots erased');",
                     "frame write: open() erases the document's and the window's listeners");
        fw_close_fixture(&w);
    }

    /* The erase forgets the body's text in window's slots: a body written
     * with the same `onload` as the document had feeds window's again. */
    if (fw_open(&w, &kFwReopen)) {
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document,b='<body onload=\"window.h=1\">x</body>';"
                     "d.open();d.write(b);d.close();var first=kid.onload!==null&&d.body.onload!==null;"
                     "d.open();d.write(b);d.close();"
                     "assert(first&&kid.onload!==null&&d.body.onload!==null,'the same text written again');"
                     "d.open();d.write('<body>y</body>');d.close();assert(kid.onload===null,'and none without it');",
                     "frame write: a body's onload written again with the same text feeds window's slot");
        fw_close_fixture(&w);
    }

    /* A document of another origin than the entry document's (each the
     * origin its binding stores, here its address's) is not opened, and
     * its host readies nothing. */
    s_fw_kid_url = "https://elsewhere.example/kid.html";
    if (fw_open(&w, &kFwReopen)) {
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;throws('SecurityError',function(){d.open()});"
                     "throws('SecurityError',function(){d.write('x')});"
                     "assert(d.getElementById('box')&&d.readyState==='complete','nothing changed');",
                     "frame write: another origin's document is not opened");
        /* The write asks for a written parse in hand first (append, which
         * finds none) and only then runs the open steps. */
        check(strstr(s_fw.log, "prepare") == NULL && strstr(s_fw.log, "commit") == NULL,
              "frame write: the other origin's host readied nothing");
        if (strstr(s_fw.log, "prepare") != NULL || strstr(s_fw.log, "commit") != NULL)
            fprintf(stderr, "frame write: verbs %s\n", s_fw.log);
        fw_close_fixture(&w);
    }
    s_fw_kid_url = NULL;

    /* A refusal before the erase leaves the document, its listeners, its
     * address and its readiness as they were: the host's prepare refusing
     * the reopen (InvalidStateError) or a limit (thrown as the binding
     * throws that status). */
    if (fw_open(&w, &kFwReopen)) {
        s_fw.prepare_answer = OS64_HTML_BAD_ARGUMENT;
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document,heard=0;d.addEventListener('ping',function(){heard++});"
                     "throws('InvalidStateError',function(){d.open()});"
                     "throws('InvalidStateError',function(){d.write('x')});"
                     "d.dispatchEvent(new kid.Event('ping'));"
                     "assert(heard===1&&d.getElementById('box')&&d.URL==='https://write.example/kid.html'&&"
                     "d.readyState==='complete','nothing changed');",
                     "frame write: the host refusing the reopen changes nothing");
        s_fw.prepare_answer = OS64_HTML_NO_MEMORY;
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var thrown='';try{d.open()}catch(e){thrown=e.name}"
                     "assert(thrown==='QuotaExceededError','a limit: '+thrown);d.dispatchEvent(new kid.Event('ping'));"
                     "assert(heard===2&&d.getElementById('box')&&d.readyState==='complete','nothing changed');",
                     "frame write: the host's limit changes nothing");
        /* The write found no written parse (append), then opened. */
        check(!strcmp(s_fw.log, "prepare,append,prepare,prepare"),
              "frame write: a refused prepare is all the host was asked");
        fw_close_fixture(&w);
    }

    /* What the host holds is left for its tasks: a deferred script holds
     * DOMContentLoaded and the load, a sheet or a frame the load. The
     * readiness reaches "complete" inside close() all the same (Chrome 159,
     * chrome_f34.txt's "kinds" and "img" rows), so the held events, fired
     * later, move it nowhere. */
    if (fw_open(&w, &kFwReopen)) {
        os64_js_outcome_t out;
        os64_dom_event_t dcl = {.type = "DOMContentLoaded", .bubbles = true};
        os64_dom_event_t load = {.type = "load"};
        s_fw.element = w.box;
        s_fw.end = OS64_DOM_WRITTEN_ENDED;
        snprintf(script, sizeof(script), FW_LISTEN
                 "d.open();listen();d.write('<p>held</p>');d.close();"
                 "assert(log.join()==='rs:interactive,rs:complete'&&d.readyState==='complete',"
                 "'DOMContentLoaded held: '+log.join());");
        realm_script(w.f.parent, script, "frame write: the end with DOMContentLoaded held");
        check(os64_dom_dispatch(w.child.binding, s_fw.doc->document, &dcl, NULL, &out) == OS64_JS_OK &&
              os64_dom_dispatch(w.child.binding, NULL, &load, NULL, &out) == OS64_JS_OK,
              "frame write: the host's held DOMContentLoaded and load");
        realm_script(w.f.parent, STORAGE_ASSERT
                     "assert(log.join()==='rs:interactive,rs:complete,dcl@kid,wload@kid'&&d.readyState==='complete',"
                     "'the held events moved nothing: '+log.join());",
                     "frame write: the held DOMContentLoaded and load fired later");
        s_fw.end = OS64_DOM_WRITTEN_ENDED | OS64_DOM_WRITTEN_DOM_LOADED;
        realm_script(w.f.parent, STORAGE_ASSERT
                     "log.length=0;d.open();listen();d.write('<p>held</p>');d.close();"
                     "assert(log.join()==='rs:interactive,dcl@kid,rs:complete'&&d.readyState==='complete',"
                     "'the load held: '+log.join());",
                     "frame write: the end with the load held");
        check(os64_dom_dispatch(w.child.binding, NULL, &load, NULL, &out) == OS64_JS_OK,
              "frame write: the host's held load");
        realm_script(w.f.parent, STORAGE_ASSERT
                     "assert(log.join()==='rs:interactive,dcl@kid,rs:complete,wload@kid'&&d.readyState==='complete',"
                     "'the held load moved nothing: '+log.join());",
                     "frame write: the held load fired later");
        fw_close_fixture(&w);
    }

    /* A written blocking script stops the parse: what is written behind it
     * waits, close() does not reach the end, and the end reached later is
     * the host's to fire. */
    if (fw_open(&w, &kFwReopen)) {
        snprintf(script, sizeof(script), FW_LISTEN
                 "d.open();listen();d.write('<script src=slow.js><\\/script><p id=after>a</p>');"
                 "assert(!d.getElementById('after'),'behind the stop');d.write('<p id=more>m</p>');"
                 "assert(!d.getElementById('more'),'appended behind the stop');d.close();"
                 "assert(log.length===0&&d.readyState==='loading','no end inside close: '+log.join());");
        realm_script(w.f.parent, script, "frame write: a written blocking script stops the parse");
        s_fw.stopped = false;
        os64_dom_written_t end = {0};
        int64_t r = fw_parsed(os64_html_parser_resume(s_fw.parser), &end);
        check(r == OS64_HTML_OK && end.end != 0, "frame write: the parse resumed by the host reaches its end");
        realm_script(w.f.parent, STORAGE_ASSERT
                     "assert(d.getElementById('after')&&d.getElementById('more'),'the text behind the stop parsed');",
                     "frame write: the text behind the stop");
        fw_close_fixture(&w);
    }

    /* A write while a script from a file runs is ignored (undefined, the
     * document unchanged), while open() takes the answer as none and
     * reopens. */
    if (fw_open(&w, &kFwReopen)) {
        s_fw.ignored = OS64_DOM_INSERTION_NONE_IGNORED;
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;assert(d.write('<p id=no>no</p>')===undefined,'undefined');"
                     "assert(!d.getElementById('no')&&d.getElementById('box')&&d.readyState==='complete','ignored');",
                     "frame write: a write held off is ignored");
        check(!strcmp(s_fw.log, "append"), "frame write: the ignored write found no written parse and opened none");
        realm_script(w.f.parent, STORAGE_ASSERT
                     "d.open();assert(!d.documentElement&&d.readyState==='loading','open() reopened all the same');"
                     "d.close();",
                     "frame write: open() takes an ignored insertion as none");
        fw_close_fixture(&w);
    }

    /* The element hearing its load: a listener that opens and closes the
     * document again inside it ends that document with no second element
     * load (HTML's muted iframe load: the binding tells the commit, the
     * host keeps the flag), and the window's own load fires; a later
     * open() of the same document stays muted. */
    if (fw_open(&w, &kFwReopen)) {
        s_fw.element = w.box;
        snprintf(script, sizeof(script), FW_LISTEN
                 "var loads=0;document.getElementById('box').addEventListener('load',function(){if(++loads===1){"
                 "d.open();listen();d.write('<p id=q>quiet</p>');d.close();}});"
                 "d.open();listen();d.write('<p>first</p>');d.close();"
                 "assert(loads===1&&d.getElementById('q'),'one element load: '+loads);"
                 "assert(log.join()==='rs:interactive,dcl@kid,rs:complete,wload@kid,eload@top,"
                 "rs:interactive,dcl@kid,rs:complete,wload@kid',log.join());"
                 "d.open();d.write('<p>later</p>');d.close();"
                 "assert(loads===1,'the document stays muted: '+loads);");
        realm_script(w.f.parent, script, "frame write: open() and close() inside the element's load are muted");
        check(strstr(s_fw.log, "commit https://write.example/page muted") != NULL,
              "frame write: the binding told the host's commit the element was hearing a load");
        fw_close_fixture(&w);
    }

    /* A listener of the end before the window's load that reopens the
     * document ends the sequence: what was left belongs to a document
     * that is gone. At readiness "interactive" Chrome 159 stops too, its
     * listeners added again after the reopen hearing nothing more (the
     * kit's chrome_f35_mut.txt); at DOMContentLoaded and "complete" it
     * carries the old end on (DEBTS.md, a kept difference). */
    static const struct {
        const char *at, *listener, *log;
    } fw_stops[] = {
        {"interactive",
         "d.addEventListener('readystatechange',function(){if(d.readyState==='interactive'){d.open();listen();}});",
         "rs:interactive"},
        {"DOMContentLoaded", "d.addEventListener('DOMContentLoaded',function(){d.open()});", "rs:interactive,dcl@kid"},
        {"complete", "d.addEventListener('readystatechange',function(){if(d.readyState==='complete')d.open()});",
         "rs:interactive,dcl@kid,rs:complete"},
    };
    for (size_t i = 0; i < sizeof fw_stops / sizeof fw_stops[0]; i++) {
        if (!fw_open(&w, &kFwReopen))
            continue;
        s_fw.element = w.box;
        snprintf(script, sizeof(script), FW_LISTEN
                 "d.open();listen();%s"
                 "d.write('<p>x</p>');d.close();"
                 "assert(log.join()==='%s'&&d.readyState==='loading','the sequence ended: '+log.join());"
                 "d.close();",
                 fw_stops[i].listener, fw_stops[i].log);
        char name[128];
        snprintf(name, sizeof(name), "frame write: a reopen at %s ends the sequence", fw_stops[i].at);
        realm_script(w.f.parent, script, name);
        fw_close_fixture(&w);
    }

    /* One end, one element load (Chrome 159): a listener of the window's
     * load that reopens the document leaves the element its load, heard
     * with the document "loading"; one that also writes and closes ends
     * the new document inside the window's load, which fires its readiness
     * and DOMContentLoaded but no load, and the element hears one load. */
    for (int closes = 0; closes < 2; closes++) {
        if (!fw_open(&w, &kFwReopen))
            continue;
        s_fw.element = w.box;
        snprintf(script, sizeof(script), FW_LISTEN
                 "d.open();listen();var at=[];"
                 "document.getElementById('box').addEventListener('load',function(){at.push(d.readyState)});"
                 "kid.addEventListener('load',function(){d.open();if(%d){listen();d.write('<p>new</p>');d.close();}});"
                 "d.write('<p>x</p>');d.close();"
                 "assert(log.join()===%s,log.join());"
                 "assert(at.join()===%s,'the element heard: '+at.join());",
                 closes,
                 closes ? "'rs:interactive,dcl@kid,rs:complete,wload@kid,rs:interactive,dcl@kid,rs:complete,eload@top'"
                        : "'rs:interactive,dcl@kid,rs:complete,wload@kid,eload@top'",
                 closes ? "'complete'" : "'loading'");
        realm_script(w.f.parent, script,
                     closes ? "frame write: a document reopened and closed inside the window's load fires no load"
                            : "frame write: a reopen inside the window's load leaves the element its load");
        /* The host is told which end ran inside the window's load, so a
         * load it holds there is owed as one nobody hears. */
        check(!strcmp(s_fw.ends, closes ? "nL" : "n"), "frame write: the end inside the window's load says so");
        if (strcmp(s_fw.ends, closes ? "nL" : "n")) fprintf(stderr, "frame write: ends %s\n", s_fw.ends);
        fw_close_fixture(&w);
    }

    /* Opened by its own script a document keeps its address and the base
     * its creator gave it, and the host is told no address; the parent's
     * open() gives it the parent's address, which is then its base. */
    s_fw_kid_url = "https://write.example/far/kid.html";
    s_fw_kid_base = "https://write.example/dir/";
    if (fw_open(&w, &kFwReopen)) {
        realm_script(w.child.realm, STORAGE_ASSERT
                     "document.open();document.write('<a id=a href=x.html>a</a>');document.close();"
                     "assert(document.URL==='https://write.example/far/kid.html'&&document.baseURI==='https://write.example/dir/'&&"
                     "document.getElementById('a').href==='https://write.example/dir/x.html',"
                     "'kept: '+document.URL+' '+document.baseURI);",
                     "frame write: a document its own script opens keeps its address and base");
        check(!strcmp(s_fw.log, "prepare,commit itself,append,close"), "frame write: and its host is told no address");
        if (strcmp(s_fw.log, "prepare,commit itself,append,close")) fprintf(stderr, "frame write: verbs %s\n", s_fw.log);
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;d.open();d.write('<a id=a href=x.html>a</a>');d.close();"
                     "assert(d.URL==='https://write.example/page'&&d.baseURI===d.URL&&"
                     "d.getElementById('a').href==='https://write.example/x.html','the address of its opener: '+d.URL+' '+d.baseURI);",
                     "frame write: and then opened by its parent has the parent's");
        fw_close_fixture(&w);
    }
    s_fw_kid_url = s_fw_kid_base = NULL;

    /* The parent's own methods applied to the child's document go to the
     * child's host, as the child's methods do. */
    if (fw_open(&w, &kFwReopen)) {
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;assert(document.open.call(d)===d,'open answers the document');"
                     "document.write.call(d,'<p id=q>q</p>');document.close.call(d);"
                     "assert(d.getElementById('q')&&d.readyState==='complete'&&d.URL==='https://write.example/page',"
                     "'written through the parent\\'s methods: '+d.URL);",
                     "frame write: the parent's methods on the child's document");
        check(!strcmp(s_fw.log, "prepare,commit https://write.example/page,append,close"),
              "frame write: the parent's methods reach the child's host");
        if (strcmp(s_fw.log, "prepare,commit https://write.example/page,append,close"))
            fprintf(stderr, "frame write: verbs %s\n", s_fw.log);
        fw_close_fixture(&w);
    }

    /* A host whose table answers the insertion point alone reopens
     * nothing, and readies nothing to find that out: a write after the
     * parse, or open(), throws InvalidStateError before the open steps
     * walk the document for its handlers (two hundred of them here), and
     * a write the host says is ignored is ignored. */
    if (fw_open(&w, &kFwInsertionOnly)) {
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;var b=d.getElementById('box')||d.body;"
                     "for(var i=0;i<200;i++){var e=d.createElement('p');e.setAttribute('onclick','x');b.appendChild(e);}",
                     "frame write: two hundred handler attributes in the child");
        size_t before = dom_attempts;
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;throws('InvalidStateError',function(){d.write('x')});"
                     "throws('InvalidStateError',function(){d.open()});",
                     "frame write: no prepare, InvalidStateError");
        size_t spent = dom_attempts - before;
        check(spent < 40, "frame write: a table with no prepare walks and allocates nothing for the refusal");
        if (spent >= 40) fprintf(stderr, "frame write: the refusal allocated %zu times\n", spent);
        s_fw.ignored = OS64_DOM_INSERTION_NONE_IGNORED;
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;d.write('<p id=gone>');"
                     "assert(!d.getElementById('gone')&&d.readyState==='complete','ignored, unchanged');",
                     "frame write: an ignored write with no prepare");
        check(strcmp(s_fw.log, "") == 0, "frame write: the insertion-only host was asked no verb");
        if (strcmp(s_fw.log, "")) fprintf(stderr, "frame write: verbs %s\n", s_fw.log);
        fw_close_fixture(&w);
    }

    /* THE WALK'S COST: with frames on and an iframe in the written
     * document, a write at the insertion point that places no iframe walks
     * nothing for birth loads (the placement stamp, d_births_nested): two
     * hundred writes after three hundred nodes ask libhtml's debt of a few
     * hundred nodes in all, where a walk a write would ask it sixty
     * thousand times. The iframe placed is still turned: its debt is
     * taken by the walk after the write that placed it. Who hears that
     * load is the frames door host's to prove; this fixture's child is
     * made outside a frame and hears nothing. */
    if (fw_open(&w, &kFwReopen)) {
        os64_js_outcome_t out;
        check(os64_dom_frames_wanted(w.f.cluster, fw_no_frame, NULL, &out) == OS64_JS_OK, "frame write walk: frames on");
        unsigned long before = s_fw_owed_asked;
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;d.open();var h='<iframe id=f></iframe>';"
                     "for(var i=0;i<300;i++)h+='<p>x</p>';"
                     "d.write(h+'<script>for(var i=0;i<200;i++)document.write(\"<b>w</b>\")<\\/script>');d.close();"
                     "assert(d.getElementsByTagName('b').length===200,'written: '+d.getElementsByTagName('b').length);",
                     "frame write walk: two hundred writes beside an iframe");
        unsigned long asked = s_fw_owed_asked - before;
        const os64_html_node_t *placed = fw_by_id(s_fw.doc->document, "f");
        check(placed != NULL && !__real_os64_html_iframe_birth_owed(placed), "frame write walk: the iframe placed was turned");
        check(asked >= 1 && asked < 2000, "frame write walk: a write that placed no iframe walks nothing");
        if (asked >= 2000) fprintf(stderr, "frame write walk: the debt was asked %lu times\n", asked);
        fw_close_fixture(&w);
    }

    /* A window whose host has no table keeps the old rules: its own
     * open() and write() after the parse throw and its close() does
     * nothing, and another window's methods applied to its document are
     * refused. */
    if (fw_open(&w, NULL)) {
        realm_script(w.f.parent, STORAGE_ASSERT
                     "var d=kid.document;throws('InvalidStateError',function(){d.open()});"
                     "throws('InvalidStateError',function(){d.write('x')});d.close();"
                     "throws('InvalidStateError',function(){document.close.call(d)});"
                     "throws('InvalidStateError',function(){document.write.call(d,'x')});"
                     "assert(d.getElementById('box')&&d.readyState==='complete','unchanged');"
                     "throws('InvalidStateError',function(){document.open()});",
                     "frame write: a host with no table refuses as before");
        fw_close_fixture(&w);
    }
}
