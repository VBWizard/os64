/* TRUSTED TYPES (libdom/trusted_types.c, TRUSTED_TYPES.md): Chrome 159's
 * captures replayed. The capture's own probe (tools/tt_captures/tt_probe.js)
 * runs in a window, a frame of the page's origin, an opaque one as a
 * sandboxed frame is, and a worker, as tt_page.html runs it; the hand
 * page's script (tt_hand_realms.html) runs in a window with a frame of its
 * origin as its frame A, and its worker's script (tt_hand_w.js) in a
 * worker. Every row each writes is held to the capture's row for that
 * realm in the mode with no policy (chrome159_tt.txt,
 * chrome_hand_realms.txt), under Chrome's agent, whose words a refusal
 * uses: equal, or named in kTtDifferences with the reason it differs. A row
 * of the capture the replay does not write, and one it writes that the
 * capture lacks, fail unless named; so does a name that matches no row.
 * Printed: each replay's rows matched and named. The one-off pages
 * (tt_hand_<name>.html, the README's list) run in a window, and the lines
 * each leaves in its body are Chrome's (chrome_hand_pages.txt), line for
 * line. Then a refusal sweep of the API's steps (kTtSweep). Run
 * with the tt part. */

#define TT_CAPTURE "tools/tt_captures/chrome159_tt.txt"
#define TT_PROBE "tools/tt_captures/tt_probe.js"
#define TT_HAND_CAPTURE "tools/tt_captures/chrome_hand_realms.txt"
#define TT_HAND_PAGE "tools/tt_captures/tt_hand_realms.html"
#define TT_HAND_WORKER "tools/tt_captures/tt_hand_w.js"
#define TT_PAGES_CAPTURE "tools/tt_captures/chrome_hand_pages.txt"
#define TT_CHROME_UA "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) " \
                     "Chrome/159.0.0.0 Safari/537.36"

/* The rows that differ, each [replays, row, reason, holds]: `replays` and
 * `row` are regular expressions over the replay's name and over
 * "section|name|key", and `holds`, when there is one, is what must still
 * be true of Chrome's value and ours for the row to count as named. None
 * is Trusted Types': each is a part of the platform yonder has not built,
 * or this fixture's lack of a host. */
static const char kTtDifferences[] =
    "function ttDistinct(list,drop){var seen={};return list.split(',').filter(function(t){"
    "if(t===''||seen[t]||drop.indexOf(t)>=0)return false;seen[t]=1;return true;}).join(',');}"
    "function ttTags(sink){var out=[];capture.split('\\n').forEach(function(l){var p=l.split('|');"
    "if(p[0]==='none'&&p[1]===__ttrealm&&p[2]==='sink'&&p[3]===sink)out.push(p[4].split(' ').pop());});return out;}"
    "var differences=["
    /* TRUSTED_TYPES.md § 3.1, row 10. */
    "['^(window|frame|sandboxed)$','^sink\\\\|execCommand insertHTML\\\\|','libdom has no execCommand (TRUSTED_TYPES.md row 10)'],"
    /* A frame's document is the host's to make (IFRAME.md); the fixture
     * makes none, and frames-f3's cases write into one. */
    "['^(window|frame)$','^sink\\\\|document\\\\.write(ln)? \\\\(a frame\\\\)\\\\|',"
    "'the fixture makes no child frame, so contentDocument is null',"
    "function(c,h){return /^ok string/.test(c)&&/^throws TypeError/.test(h);}],"
    /* The scripts that ran, compared as the tags each ran, once each, in
     * order: Chrome's interval ran as often as its clock let it, and a
     * frame's javascript: src runs nothing in yonder (TRUSTED_TYPES.md row
     * 28), so that sink's tags are Chrome's alone. */
    "['^(window|frame|sandboxed)$','^ran\\\\|scripts that ran\\\\|','an interval\\'s runs; a javascript: frame runs nothing',"
    "function(c,h){var j=ttTags('iframe.src javascript:');return ttDistinct(c,j)===ttDistinct(h,j);}],"
    "['^worker$','^ran\\\\|scripts that ran\\\\|','an interval\\'s runs',"
    "function(c,h){return ttDistinct(c,[])===ttDistinct(h,[]);}],"
    /* The fixture's frames have a document address of another origin than
     * their own, so a same-origin frame's worker script is refused. */
    "['^frame$','^sink\\\\|new Worker\\\\|','the fixture frame\\'s address is of another origin',"
    "function(c,h){return c==='ok string made'&&/^throws SecurityError/.test(h);}],"
    "['^sandboxed$','^sink\\\\|new Worker\\\\|','the refusal is SecurityError in other words',"
    "function(c,h){return /^throws SecurityError/.test(c)&&/^throws SecurityError/.test(h);}],"
    /* DEBTS.md, "A dedicated worker has no module": no worker in a worker. */
    "['^worker$','^sink\\\\|new Worker\\\\|','a worker makes no worker (DEBTS.md)',"
    "function(c,h){return c==='ok string made'&&/^throws NotSupportedError/.test(h);}],"
    /* importScripts loads through the window's host, which the worker
     * fixture has not. */
    "['^worker$','^sink\\\\|importScripts\\\\|','the fixture loads no script',"
    "function(c,h){return c==='ok string loaded'&&/^throws NetworkError/.test(h);}],"
    /* The engine's own words for calling what is not a function. */
    "['^worker$','^api\\\\|createParserOptions\\\\(','the engine names the callee without its object',"
    "function(c,h){return c==='throws TypeError: one.createParserOptions is not a function'&&"
    "h==='throws TypeError: createParserOptions is not a function';}],"
    "];";

/* After the probe in a window: its run in `realm`, its rows left on the
 * global. A worker's probe runs itself and posts its rows (kTtWorker). */
static const char kTtRun[] = "TT.run(__ttrealm,function(r){globalThis.__ttrows=r;});";
static const char kTtWorker[] = "self.postMessage=function(r){globalThis.__ttrows=r;};";

/* Before the hand page's script: its frame A is the same-origin frame's
 * window proxy (PC), there already, so A's load is now; its worker, which
 * the hand worker's replay stands for, answers no rows; and its report is
 * the rows it sends, each without its mode, as the probe writes them. The
 * worker's script posts its rows in that shape already (kTtWorker). */
static const char kTtHandPage[] =
    "(function(){var find=document.getElementById.bind(document);"
    "document.getElementById=function(id){return id==='a'?{contentWindow:PC,set onload(f){f();}}:find(id);};})();"
    "self.Worker=function(){var w=this;setTimeout(function(){w.onmessage({data:[]});},0);};"
    "self.fetch=function(url,init){globalThis.__ttrows=String(init.body).split('\\n')"
    ".filter(function(r){return r.split('|').length>=6;}).map(function(r){return r.slice(r.indexOf('|')+1);});"
    "return new Promise(function(){});};";

/* The comparison, answered as JSON: the rows matched, those named and the
 * names used, and every row neither matched nor named. */
static const char kTtCompare[] =
    "(function(){var want={},got={},keys={},used={},out={matched:0,named:0,unnamed:[],stale:[]};"
    "capture.split('\\n').forEach(function(l){var p=l.split('|');if(p.length<6||p[0]!=='none'||p[1]!==__ttrealm)return;"
    "var k=p.slice(2,5).join('|');want[k]=p.slice(5).join('|');keys[k]=1;});"
    "(globalThis.__ttrows||[]).forEach(function(r){var p=r.split('|');var k=p.slice(1,4).join('|');"
    "got[k]=p.slice(4).join('|');keys[k]=1;});"
    "Object.keys(keys).sort().forEach(function(k){"
    "if(k in want&&k in got&&want[k]===got[k]){out.matched++;return;}"
    "for(var i=0;i<differences.length;i++){var d=differences[i];"
    "if(new RegExp(d[0]).test(__ttname)&&new RegExp(d[1]).test(k)&&(!d[3]||d[3](want[k],got[k]))){"
    "out.named++;used[i]=1;return;}}"
    "out.unnamed.push(k+' :: chrome '+(k in want?want[k]:'(none)')+' :: here '+(k in got?got[k]:'(none)'));});"
    "differences.forEach(function(d,i){if(!used[i]&&new RegExp(d[0]).test(__ttname))out.stale.push(d[1]);});"
    "globalThis.__ttresult=JSON.stringify(out);})()";

static char *tt_read(const char *path, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    char *text = NULL;
    long size = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    if (size > 0 && fseek(file, 0, SEEK_SET) == 0 && (text = malloc((size_t)size + 1)) != NULL) {
        if (fread(text, 1, (size_t)size, file) == (size_t)size) {
            text[size] = 0;
            *length = (size_t)size;
        } else {
            free(text);
            text = NULL;
        }
    }
    fclose(file);
    return text;
}

/* The engine's pending exception, printed under `label`. */
static void tt_report_exception(JSContext *ctx, const char *label)
{
    JSValue error = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, error);
    fprintf(stderr, "%s: %s\n", label, text != NULL ? text : "(unreadable)");
    if (text != NULL) JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, error);
}

/* `source` run in `realm` as a page's script runs, with the realm's
 * settings; false, and the reason printed, when it threw. */
static bool tt_run(os64_js_realm_t *realm, JSContext *ctx, const char *source, size_t length, const char *label)
{
    os64_js_outcome_t out;
    if (os64_js_realm_run(realm, source, length, label, &out) == OS64_JS_OK) return true;
    if (JS_HasException(ctx)) tt_report_exception(ctx, label);
    else fprintf(stderr, "%s: refused (%d), line %u: %s\n", label, (int)out.status, out.line, out.message);
    return false;
}

/* One script of a replay, in the order run. */
typedef struct {
    const char *text;
    size_t length;
} TtScript;

/* `scripts` run in `realm` (context `ctx`, binding `dom`) as the replay
 * `name`, each a classic script of its own, under Chrome's agent, the
 * timers fired until the rows are written; then the rows compared with
 * the capture's for its realm column `realm_column`. */
static void tt_replay(os64_dom_t *dom, os64_js_realm_t *realm, JSContext *ctx, const char *name,
                      const char *realm_column, const char *capture, size_t capture_length, const TtScript *scripts,
                      size_t count)
{
    char label[160];
    os64_dom_set_user_agent(dom, chrome_agent_of, NULL);
    JSValue global = JS_GetGlobalObject(ctx);
    bool handed = JS_SetPropertyStr(ctx, global, "capture", JS_NewStringLen(ctx, capture, capture_length)) >= 0 &&
                  JS_SetPropertyStr(ctx, global, "__ttrealm", JS_NewString(ctx, realm_column)) >= 0 &&
                  JS_SetPropertyStr(ctx, global, "__ttname", JS_NewString(ctx, name)) >= 0 &&
                  JS_SetPropertyStr(ctx, global, "__ttmode", JS_NewString(ctx, "none")) >= 0;
    snprintf(label, sizeof(label), "tt replay: the capture handed to the %s", name);
    check(handed, label);
    os64_js_outcome_t out;
    snprintf(label, sizeof(label), "tt replay: the scripts run in the %s", name);
    bool ran = true;
    for (size_t i = 0; ran && i < count; i++) ran = tt_run(realm, ctx, scripts[i].text, scripts[i].length, label);
    check(ran, label);
    for (int turn = 0; turn < 4096; turn++) {
        JSValue rows = JS_GetPropertyStr(ctx, global, "__ttrows");
        bool written = !JS_IsUndefined(rows);
        JS_FreeValue(ctx, rows);
        uint64_t next = os64_dom_timer_next(dom);
        if (written || next == UINT64_MAX) break;
        os64_dom_timer_fire(dom, next, &out);
    }
    snprintf(label, sizeof(label), "tt replay: the %s's rows compared", name);
    bool compared = tt_run(realm, ctx, kTtDifferences, sizeof(kTtDifferences) - 1, "tt differences") &&
                    tt_run(realm, ctx, kTtCompare, sizeof(kTtCompare) - 1, label);
    JSValue answer = compared ? JS_GetPropertyStr(ctx, global, "__ttresult") : JS_UNDEFINED;
    const char *json = JS_IsString(answer) ? JS_ToCString(ctx, answer) : NULL;
    check(json != NULL, label);
    if (json != NULL) {
        /* Read back through the engine: matched, named, the unnamed rows. */
        JSValue parsed = JS_ParseJSON(ctx, json, strlen(json), "tt compare");
        int32_t matched = 0, named = 0, unnamed = 0, stale = 0;
        JSValue v = JS_GetPropertyStr(ctx, parsed, "matched");
        JS_ToInt32(ctx, &matched, v);
        JS_FreeValue(ctx, v);
        v = JS_GetPropertyStr(ctx, parsed, "named");
        JS_ToInt32(ctx, &named, v);
        JS_FreeValue(ctx, v);
        JSValue list = JS_GetPropertyStr(ctx, parsed, "unnamed");
        v = JS_GetPropertyStr(ctx, list, "length");
        JS_ToInt32(ctx, &unnamed, v);
        JS_FreeValue(ctx, v);
        for (int32_t i = 0; i < unnamed && i < 400; i++) {
            JSValue line = JS_GetPropertyUint32(ctx, list, (uint32_t)i);
            const char *text = JS_ToCString(ctx, line);
            fprintf(stderr, "tt replay: %s: %s\n", name, text != NULL ? text : "?");
            if (text != NULL) JS_FreeCString(ctx, text);
            JS_FreeValue(ctx, line);
        }
        JS_FreeValue(ctx, list);
        list = JS_GetPropertyStr(ctx, parsed, "stale");
        v = JS_GetPropertyStr(ctx, list, "length");
        JS_ToInt32(ctx, &stale, v);
        JS_FreeValue(ctx, v);
        for (int32_t i = 0; i < stale; i++) {
            JSValue line = JS_GetPropertyUint32(ctx, list, (uint32_t)i);
            const char *text = JS_ToCString(ctx, line);
            fprintf(stderr, "tt replay: %s: a difference named that matches no row: %s\n", name,
                    text != NULL ? text : "?");
            if (text != NULL) JS_FreeCString(ctx, text);
            JS_FreeValue(ctx, line);
        }
        JS_FreeValue(ctx, list);
        JS_FreeValue(ctx, parsed);
        JS_FreeCString(ctx, json);
        printf("tt replay: %s: %d rows as Chrome's, %d named differences\n", name, matched, named);
        snprintf(label, sizeof(label), "tt replay: every row of the %s is Chrome's or named", name);
        check(unnamed == 0 && matched > 0, label);
        snprintf(label, sizeof(label), "tt replay: every difference named for the %s is met", name);
        check(stale == 0, label);
    }
    JS_FreeValue(ctx, answer);
    JS_FreeValue(ctx, global);
}

static void tt_replay_cases(const char *capture, size_t capture_length, const char *probe, size_t probe_length)
{
    const TtScript in_window[] = {{probe, probe_length}, {kTtRun, sizeof(kTtRun) - 1}};
    const TtScript in_worker[] = {{kTtWorker, sizeof(kTtWorker) - 1}, {probe, probe_length}};
    const char *agent = chrome_agent;
    chrome_agent = TT_CHROME_UA;
    os64_js_outcome_t out;
    /* A window as yonder's are, at the capture's address. */
    os64_dom_options_t page = os64_dom_default_options();
    page.modern = true;
    page.shadow_trees = true;
    page.ranges = true;
    page.url = "http://127.0.0.1/none/tt_page.html";
    page.script_connected = authority_script_run;
    DomFixture f = fixture_new(&page);
    if (fixture_ready(&f)) {
        os64_js_realm_t *realm = os64_js_primary_realm(f.runtime, OS64_JS_ABI_ID, &out);
        tt_replay(f.binding, realm, os64_js_realm_context(realm, OS64_JS_ABI_ID, &out), "window", "window", capture,
                  capture_length, in_window, 2);
    }
    fixture_free(&f);

    os64_js_config_t config = fixture_config();
    os64_dom_options_t options = worker_options_for_test();
    os64_dom_worker_settings_t settings = {&options, "w\0tt", 4, OS64_DOM_NO_LINK, true};
    DomFixture w = {.runtime = create_fixture(&config)};
    w.binding = os64_dom_create_worker(w.runtime, &settings, &out);
    check(w.binding != NULL, "tt replay: a worker's binding");
    if (w.binding != NULL) {
        os64_js_realm_t *realm = os64_js_primary_realm(w.runtime, OS64_JS_ABI_ID, &out);
        tt_replay(w.binding, realm, os64_js_realm_context(realm, OS64_JS_ABI_ID, &out), "worker", "worker", capture,
                  capture_length, in_worker, 2);
    }
    worker_fixture_free(&w);

    CeFixture c;
    if (authority_open(&c, OS64_JS_TEARDOWN_FATAL, 5)) {
        tt_replay(c.bindings[2], ce_realms[2], ce_contexts[2], "frame", "frame", capture, capture_length, in_window, 2);
        tt_replay(c.bindings[3], ce_realms[3], ce_contexts[3], "sandboxed", "sandboxed", capture, capture_length,
                  in_window, 2);
    } else {
        check(false, "tt replay: the frames' fixture");
    }
    ce_close(&c);
    chrome_agent = agent;
}

/* The hand page's script: the first script element's text of `page`. */
static bool tt_hand_script(const char *page, TtScript *script)
{
    const char *start = strstr(page, "<script>");
    const char *end = start != NULL ? strstr(start, "</script>") : NULL;
    if (end == NULL) return false;
    script->text = start + strlen("<script>");
    script->length = (size_t)(end - script->text);
    return true;
}

/* The hand page in the window of identity_open's page A, whose frame A is
 * page C, a frame of its origin (its proxy PC); its worker's script in a
 * worker. */
static void tt_hand_cases(const char *capture, size_t capture_length, const char *page, const char *worker_script,
                          size_t worker_length)
{
    const char *agent = chrome_agent;
    chrome_agent = TT_CHROME_UA;
    TtScript script;
    check(tt_hand_script(page, &script), "tt hand: the page's script");
    CeFixture c;
    DBrowsingContext *contexts[5];
    if (identity_open_mode(&c, OS64_JS_TEARDOWN_FATAL, contexts, 5)) {
        os64_dom_set_user_agent(c.bindings[2], chrome_agent_of, NULL);
        const TtScript in_window[] = {{kTtHandPage, sizeof(kTtHandPage) - 1}, script};
        tt_replay(c.bindings[0], ce_realms[0], ce_contexts[0], "hand", "hand", capture, capture_length, in_window, 2);
    } else {
        check(false, "tt hand: the window's fixture");
    }
    ce_close(&c);

    os64_js_outcome_t out;
    os64_js_config_t config = fixture_config();
    os64_dom_options_t options = worker_options_for_test();
    os64_dom_worker_settings_t settings = {&options, "w\0tt", 4, OS64_DOM_NO_LINK, true};
    DomFixture w = {.runtime = create_fixture(&config)};
    w.binding = os64_dom_create_worker(w.runtime, &settings, &out);
    check(w.binding != NULL, "tt hand: a worker's binding");
    if (w.binding != NULL) {
        os64_js_realm_t *realm = os64_js_primary_realm(w.runtime, OS64_JS_ABI_ID, &out);
        const TtScript in_worker[] = {{kTtWorker, sizeof(kTtWorker) - 1}, {worker_script, worker_length}};
        tt_replay(w.binding, realm, os64_js_realm_context(realm, OS64_JS_ABI_ID, &out), "hand worker", "worker",
                  capture, capture_length, in_worker, 2);
    }
    worker_fixture_free(&w);
    chrome_agent = agent;
}

/* A one-off page's body, line for line against the capture's lines that
 * begin with its name, each difference a line of __ttresult unless named:
 * [page, Chrome's line, reason, what must still hold of both lines]. */
static const char kTtPageCompare[] =
    "(function(){function kGone(c,h){return h===c.replace(/ of the (page|frame): Failed to execute '\\w+' on 'TrustedTypePolicy': /,"
    "/, the frame's policy, /.test(c)?' of the frame: ':' of the page: ');}"
    /* What a callback whose window has gone, or whose giver's has, does in
     * yonder: in a member of the page's, the same refusal; in a page's
     * object's acceptNode, another; in a stream, a refusal where Chrome
     * runs it. */
    "var kNo='Error of the page: The provided callback is no longer runnable., none ran';"
    "function kRefused(c,h){return h===c.replace(/ throws .*$/,' throws '+kNo);}"
    "function kFilter(c,h){return h===c.replace(/ = [A-Z]+, ran acceptNode$/,"
    "' throws InvalidStateError of the page: The host callback is inactive, none ran');}"
    "function kStream(c,h){return h===c.replace(/, made( earlier| now)?(, then its closed)? (=|rejects) .*$/,"
    "function(all,when,closed){return ', made'+(when||'')+(closed||'')+(when?' rejects ':' throws ')+kNo;});}"
    "function kCancel(c,h){return h===c.replace(/none ran$/,'ran cancel');}var named=["
    /* DEBTS.md, "A DataCloneError's message is not Chrome's". */
    "['clone','^(structuredClone|postMessage) throws DataCloneError: ','the clone refuses in its own words',"
    "function(c,h){return /^[A-Za-z]+ throws DataCloneError: /.test(h)&&c.split(':')[0]===h.split(':')[0];}],"
    /* TRUSTED_TYPES.md § 3.2, who takes parser options. */
    "['options','^methods of ','no stream methods',"
    "function(c,h){return c.replace(/stream[A-Za-z]+,?/g,'').replace(/,$/,'')===h;}],"
    /* TRUSTED_TYPES.md § 3.2, what a policy hands its callback: Blink
     * names the callback and the method both. */
    "['arguments','^createHTML answering a symbol throws ','Chrome\\'s nested prefix',"
    "function(c,h){return h==='createHTML answering a symbol throws TypeError: Cannot convert a Symbol value to a string';}],"
    /* TRUSTED_TYPES.md § 3.3: a window that has gone makes no family. */
    "['unread','^(trustedTypes|by this window)','nothing is made for a window that has gone',"
    "function(c,h){return c.replace('[object TrustedTypePolicyFactory]','undefined')===h;}],"
    /* DEBTS.md, "Under the Chrome agent many of the binding's refusals":
     * its words lack the prefix, and it is the member's realm's. */
    "['callbacks','is no longer runnable','a refused callback\\'s Error is the member\\'s, unprefixed',kGone],"
    "['callbacks navigated','is no longer runnable','a refused callback\\'s Error is the member\\'s, unprefixed',kGone],"
    "['handed','is no longer runnable','a refused callback\\'s Error is the member\\'s, unprefixed',kRefused],"
    "['handed navigated','is no longer runnable','a refused callback\\'s Error is the member\\'s, unprefixed',kRefused],"
    /* DEBTS.md, "A page's filter object is refused". */
    "['handed',', the frame\\'s functions, .*, an object, .*nextNode = ','the rule asks about the function',kFilter],"
    "['handed navigated',', the frame\\'s functions, .*, an object, .*nextNode = ','the rule asks about the function',kFilter],"
    /* DEBTS.md, "A stream's callbacks are refused". */
    "['handed','^removed, .* a (byte )?(source|sink|transformer)[ ,]','a stream keeps the rule',kStream],"
    "['handed navigated','^navigated, .* a (byte )?(source|sink|transformer)[ ,]','a stream keeps the rule',kStream],"
    "['handed','^live, .* a transformer, cancel, made now = ','a transformer\\'s cancel runs',kCancel],"
    "['handed navigated','^live, .* a transformer, cancel, made now = ','a transformer\\'s cancel runs',kCancel],"
    "];"
    "var want=capture.split('\\n').filter(function(l){return l.indexOf(__ttpage+'|')===0;})"
    ".map(function(l){return l.slice(__ttpage.length+1);}),got=document.body.textContent.split('\\n'),bad=[],used={};"
    "for(var i=0;i<Math.max(want.length,got.length);i++){if(want[i]===got[i])continue;"
    "var ok=named.some(function(d,n){if(d[0]===__ttpage&&new RegExp(d[1]).test(want[i]||'')&&d[3](want[i],got[i]||''))"
    "{used[n]=1;return true;}return false;});"
    "if(!ok)bad.push(__ttpage+' line '+(i+1)+' :: chrome '+want[i]+' :: here '+got[i]);}"
    "named.forEach(function(d,n){if(d[0]===__ttpage&&!used[n])bad.push(__ttpage+': a difference named that matches no line: '+d[1]);});"
    "globalThis.__ttresult=want.length?bad.join('\\n'):'no line of '+__ttpage+' in the capture';})()";

/* The one-off page `name` (tools/tt_captures/tt_hand_<name>.html) run in
 * `realm` after `before` (NULL for nothing), under Chrome's agent, its body
 * held to the capture. */
static void tt_page_run(const char *name, const TtScript *script, os64_dom_t *dom, os64_js_realm_t *realm,
                        const char *before, const char *capture, size_t capture_length)
{
    char label[160];
    os64_dom_set_user_agent(dom, chrome_agent_of, NULL);
    os64_js_outcome_t out;
    JSContext *ctx = os64_js_realm_context(realm, OS64_JS_ABI_ID, &out);
    JSValue global = JS_GetGlobalObject(ctx);
    snprintf(label, sizeof(label), "tt page %s: runs, and its body is Chrome's", name);
    bool same = JS_SetPropertyStr(ctx, global, "capture", JS_NewStringLen(ctx, capture, capture_length)) >= 0 &&
                JS_SetPropertyStr(ctx, global, "__ttpage", JS_NewString(ctx, name)) >= 0 &&
                (before == NULL || tt_run(realm, ctx, before, strlen(before), label)) &&
                tt_run(realm, ctx, script->text, script->length, label) &&
                tt_run(realm, ctx, kTtPageCompare, sizeof(kTtPageCompare) - 1, label);
    JSValue answer = same ? JS_GetPropertyStr(ctx, global, "__ttresult") : JS_UNDEFINED;
    const char *bad = JS_IsString(answer) ? JS_ToCString(ctx, answer) : NULL;
    if (bad != NULL && bad[0] != 0) fprintf(stderr, "tt page: %s\n", bad);
    check(bad != NULL && bad[0] == 0, label);
    if (bad != NULL) JS_FreeCString(ctx, bad);
    JS_FreeValue(ctx, answer);
    JS_FreeValue(ctx, global);
}

/* Before a page that makes one iframe and removes it or navigates it: the
 * frame is identity_open's page C (its proxy PC), and either retires C's
 * realm, a navigation then telling the frame's load. */
static const char kTtFrameThatGoes[] =
    "(function(){var make=document.createElement.bind(document),add=document.body.appendChild.bind(document.body),"
    "frame={contentWindow:PC,remove:retireC,set src(v){retireC();this.onload();}};"
    "document.createElement=function(n){return n==='iframe'?frame:make(n);};"
    "document.body.appendChild=function(n){return n===frame?n:add(n);};})();";

/* tt_page_run for a page that removes its iframe, or navigates it when the
 * page takes `navigated` as its address's query. */
static void tt_frame_page_case(const char *name, bool navigated, const char *capture, size_t capture_length)
{
    char path[160], label[160];
    snprintf(path, sizeof(path), "tools/tt_captures/tt_hand_%s.html", name);
    size_t length = 0;
    char *page = tt_read(path, &length);
    TtScript script;
    CeFixture c;
    DBrowsingContext *contexts[5];
    snprintf(label, sizeof(label), "tt page %s: the page's script and its fixture", name);
    bool ready = page != NULL && tt_hand_script(page, &script);
    ready = identity_open_mode(&c, OS64_JS_TEARDOWN_FATAL, contexts, 5) && ready;
    if (ready) {
        JSValue global = JS_GetGlobalObject(ce_contexts[0]);
        ready = JS_SetPropertyStr(ce_contexts[0], global, "retireC",
                                  JS_NewCFunctionMagic(ce_contexts[0], ce_retire, "retireC", 0,
                                                       JS_CFUNC_generic_magic, 2)) >= 0;
        JS_FreeValue(ce_contexts[0], global);
    }
    check(ready, label);
    if (ready) {
        os64_dom_set_user_agent(c.bindings[2], chrome_agent_of, NULL);
        char before[sizeof(kTtFrameThatGoes) + 32], page_name[64];
        snprintf(before, sizeof(before), "%s%s", kTtFrameThatGoes, navigated ? "var navigated=true;" : "");
        snprintf(page_name, sizeof(page_name), "%s%s", name, navigated ? " navigated" : "");
        tt_page_run(page_name, &script, c.bindings[0], ce_realms[0], before, capture, capture_length);
    }
    ce_close(&c);
    free(page);
}

/* tt_page_run in a window as yonder's are. */
static void tt_page_case(const char *name, const char *capture, size_t capture_length)
{
    char path[160], label[160];
    snprintf(path, sizeof(path), "tools/tt_captures/tt_hand_%s.html", name);
    size_t length = 0;
    char *page = tt_read(path, &length);
    TtScript script;
    snprintf(label, sizeof(label), "tt page %s: the page's script", name);
    check(page != NULL && tt_hand_script(page, &script), label);
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.shadow_trees = true;
    options.ranges = true;
    DomFixture f = fixture_new(&options);
    if (page != NULL && fixture_ready(&f)) {
        os64_js_outcome_t out;
        tt_page_run(name, &script, f.binding, os64_js_primary_realm(f.runtime, OS64_JS_ABI_ID, &out), NULL, capture,
                    capture_length);
    }
    fixture_free(&f);
    free(page);
}

/* What the parse of a page is given by document.write, kept as text. */
typedef struct {
    char text[256];
    size_t length;
} TtWritten;

static int64_t tt_write(void *opaque, const char *text, size_t length)
{
    TtWritten *w = opaque;
    if (length >= sizeof(w->text) - w->length) return OS64_HTML_NO_MEMORY;
    memcpy(w->text + w->length, text, length);
    w->length += length;
    w->text[w->length] = 0;
    return OS64_HTML_OK;
}

/* tt_hand_written.html, whose script writes into its own parse: what it
 * writes is the text of Chrome's body. */
static void tt_written_case(const char *capture)
{
    size_t length = 0;
    char *page = tt_read("tools/tt_captures/tt_hand_written.html", &length);
    TtScript script;
    TtWritten written = {{0}, 0};
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.write = tt_write;
    options.host_opaque = &written;
    DomFixture f = fixture_new(&options);
    static const char label[] = "tt page written: document.write writes Chrome's text";
    bool same = false;
    if (page != NULL && tt_hand_script(page, &script) && fixture_ready(&f)) {
        os64_js_outcome_t out;
        os64_js_realm_t *realm = os64_js_primary_realm(f.runtime, OS64_JS_ABI_ID, &out);
        same = tt_run(realm, os64_js_realm_context(realm, OS64_JS_ABI_ID, &out), script.text, script.length, label);
        unsigned lines = 0;
        const char *at = written.text;
        for (const char *row = strstr(capture, "\nwritten|"); same && row != NULL; row = strstr(row, "\nwritten|")) {
            row += strlen("\nwritten|");
            size_t n = strcspn(row, "\n");
            same = strncmp(at, row, n) == 0 && at[n] == '\n';
            at += n + 1;
            lines++;
        }
        same = same && lines == 2 && *at == 0;
        if (!same) fprintf(stderr, "tt page: written: %s\n", written.text);
    }
    check(same, label);
    fixture_free(&f);
    free(page);
}

/* Allocations refused, one at a time, in the binding and in the engine,
 * during a step of the API (TRUSTED_TYPES.md § 3.5, "Refusals, make then
 * commit": nothing is kept half-made, and a refused createPolicy takes no
 * name). Each step is
 * [setup, the step, after a refusal, after a success, whether the step
 * allocates in the binding, the window's policies or NULL, whether the
 * step reports what it catches]: the step runs as `step()` in a task with
 * the cut armed; the check that follows runs without it, and retries what was
 * refused. An engine refusal the engine cannot answer with an exception
 * fails the runtime, which then runs nothing more (libjs CONTRACT.md,
 * FAILED_RUNTIME),
 * so it has no retry; it must still leave nothing pending and nothing
 * leaked. A step that reports is let off the first there, since on a failed
 * runtime the report's own event throws and nothing is left to hear it. The engine's small allocations reach the count only in the
 * sanitized profile (dom_host_engine_counts_every_allocation). */
static const struct {
    const char *name, *setup, *step, *refused, *succeeded;
    bool binding;
    const char *policies;
    bool reports;
} kTtSweep[] = {
    {"the first read of trustedTypes", "", "return self.trustedTypes",
     "var t=trustedTypes;assert(t===trustedTypes&&t instanceof TrustedTypePolicyFactory,'the next read')",
     "assert(trustedTypes instanceof TrustedTypePolicyFactory,'the factory')", true, NULL, false},
    /* The options object is made in setup, not in the step, only because
     * of DEBTS.md "A closure made while memory is refused": whoever lands
     * that cure moves it back into the step. */
    {"createPolicy('default')", "var F=trustedTypes,O={createHTML:function(s){return s+'!'}};"
     "function mk(){return F.createPolicy('default',O)}", "return mk()",
     "assert(F.defaultPolicy===null,'nothing taken');var p=mk();"
     "assert(F.defaultPolicy===p&&String(p.createHTML('a'))==='a!','the name free after')",
     "assert(F.defaultPolicy!==null&&F.defaultPolicy.name==='default','made')", false, NULL, false},
    {"a policy's createHTML", "var P=trustedTypes.createPolicy('p',{createHTML:function(s){return s}})",
     "return P.createHTML('<b>x</b>')",
     "assert(String(P.createHTML('<b>y</b>'))==='<b>y</b>','the next value')",
     "assert(trustedTypes.isHTML(P.createHTML('z')),'a value')", false, NULL, false},
    {"the first read of emptyHTML", "var F=trustedTypes", "return F.emptyHTML",
     "var e=F.emptyHTML;assert(e===F.emptyHTML&&String(e)===''&&F.isHTML(e),'the next read')",
     "assert(F.emptyHTML===F.emptyHTML,'the same value')", false, NULL, false},
    /* Enforced: a sink refused memory leaves what it would have changed as
     * it was, and never lets the string by. */
    {"innerHTML a default policy answers", "trustedTypes.createPolicy('default',{createHTML:function(s){return s+'!'}});"
     "var E=document.createElement('div')", "E.innerHTML='<b>x</b>'",
     "assert(E.innerHTML==='','half written: '+E.innerHTML);E.innerHTML='y';assert(E.innerHTML==='y!','the next set')",
     "assert(E.innerHTML==='<b>x</b>!','what the policy answered')", true, TT_REQUIRE, false},
    {"innerHTML refused, and its event", "var H=0,E=document.createElement('div');"
     "document.addEventListener('securitypolicyviolation',function(){H++})",
     "try{E.innerHTML='x'}catch(e){if(!(e instanceof TypeError))throw e}",
     "assert(E.innerHTML===''&&H<=1,'nothing written, one event at most')",
     "assert(E.innerHTML===''&&H<=1,'nothing written, one event at most')", true, TT_REQUIRE, false},
    {"setAttribute of a handler", "trustedTypes.createPolicy('default',{createScript:function(s){return s+'!'}});"
     "var E=document.createElement('div')", "E.setAttribute('onclick','x')",
     "var v=E.getAttribute('onclick');assert(v===null||v==='x!','half set: '+v)",
     "assert(E.getAttribute('onclick')==='x!','what the policy answered')", true, TT_REQUIRE, false},
    {"a script's text at prepare", "trustedTypes.createPolicy('default',{createScript:function(s){return s+'!'}});"
     "var E=document.createElement('script');E.append('x')", "document.body.appendChild(E)",
     "assert(E.textContent==='x','its text is its own')", "assert(E.isConnected&&E.textContent==='x','connected')",
     true, TT_REQUIRE, false},
    /* The exemption a handler's compile takes ends with it. */
    {"a handler's compile", "var P=trustedTypes.createPolicy('p',{createScript:function(s){return s}}),"
     "E=document.createElement('div');E.setAttribute('onclick',P.createScript('return 7'))", "return E.onclick",
     "var no=false;try{Function('1')}catch(e){no=e instanceof EvalError}assert(no,'still exempt')",
     "var no=false;try{Function('1')}catch(e){no=e instanceof EvalError}assert(no&&E.onclick()===7,'still exempt')",
     true, TT_REQUIRE, true},
    /* A policy there was no memory to keep closes the list: a name is
     * refused, never let by. */
    {"a <meta> policy heard", "var M=document.createElement('meta');M.httpEquiv='Content-Security-Policy';"
     "M.content='trusted-types one'", "document.head.appendChild(M)",
     "var no=false;try{trustedTypes.createPolicy('two',{})}catch(e){no=true}assert(no||!M.isConnected,'let by')",
     "var no=false;try{trustedTypes.createPolicy('two',{})}catch(e){no=true}assert(no,'let by')", true, NULL, false},
};

static void tt_sweep_cases(void)
{
    static const char *const kSide[] = {"binding", "engine"};
    char source[640], label[200];
    for (size_t row = 0; row < sizeof(kTtSweep) / sizeof(kTtSweep[0]); row++) {
        for (int side = 0; side < 2; side++) {
            size_t refused = 0, failed = 0, cuts = 0, cut = 1;
            for (; cut < 4096; cut++) {
                os64_dom_options_t options = os64_dom_default_options();
                options.policies = tt_policies(kTtSweep[row].policies != NULL ? kTtSweep[row].policies : "");
                DomFixture f = fixture_new(&options);
                way_csp_release(options.policies);
                if (!fixture_ready(&f)) return;
                os64_js_outcome_t out;
                os64_js_realm_t *realm = os64_js_primary_realm(f.runtime, OS64_JS_ABI_ID, &out);
                JSContext *ctx = os64_js_realm_context(realm, OS64_JS_ABI_ID, &out);
                snprintf(source, sizeof(source), "%s%s;globalThis.step=function(){%s};", GPU_ASSERT,
                         kTtSweep[row].setup, kTtSweep[row].step);
                snprintf(label, sizeof(label), "tt sweep: %s: its setup", kTtSweep[row].name);
                bool set = tt_run(realm, ctx, source, strlen(source), label);
                JSValue global = JS_GetGlobalObject(ctx);
                JSValue step = JS_GetPropertyStr(ctx, global, "step");
                uint64_t before = d_families_made;
                snprintf(label, sizeof(label), "tt sweep: %s: its task opens and ends", kTtSweep[row].name);
                bool opened = os64_js_realm_task_begin(realm, OS64_JS_ABI_ID, "tt sweep", &out) == OS64_JS_OK;
                if (side != 0) cut_arm(&engine_cut, attempts + cut);
                else cut_arm(&binding_cut, dom_attempts + cut);
                os64_js_status_t called =
                    set && opened ? os64_js_realm_call(realm, OS64_JS_ABI_ID, step, JS_UNDEFINED, 0, NULL, NULL, &out)
                                  : OS64_JS_BAD_ARGUMENT;
                bool ran = called == OS64_JS_OK, healthy = ran || called == OS64_JS_EXCEPTION;
                bool met = side != 0 ? cut_end(&engine_cut) : cut_end(&binding_cut);
                check(opened && os64_js_task_end(f.runtime, OS64_JS_ABI_ID, &out) != OS64_JS_BUSY, label);
                JS_FreeValue(ctx, step);
                JS_FreeValue(ctx, global);
                snprintf(label, sizeof(label), "tt sweep: %s leaves no handler's exemption", kTtSweep[row].name);
                check(!f.binding->trusted_handler, label);
                snprintf(label, sizeof(label), "tt sweep: %s leaves no exception pending", kTtSweep[row].name);
                if (JS_HasException(ctx) && (healthy || !kTtSweep[row].reports)) {
                    fprintf(stderr, "tt sweep: %s, %s allocation %zu refused, the call answering %d:\n",
                            kTtSweep[row].name, kSide[side], cut, (int)called);
                    tt_report_exception(ctx, "tt sweep: left pending");
                    check(false, label);
                }
                if (met) cuts++;
                if (!ran) refused++;
                if (!healthy) failed++;
                snprintf(source, sizeof(source), "%s%s", GPU_ASSERT,
                         ran ? kTtSweep[row].succeeded : kTtSweep[row].refused);
                snprintf(label, sizeof(label), "tt sweep: %s, %s, after %s", kTtSweep[row].name, kSide[side],
                         ran ? "it succeeded" : "a refusal");
                if (healthy) check(set && tt_run(realm, ctx, source, strlen(source), label), label);
                snprintf(label, sizeof(label), "tt sweep: %s makes the family once at most", kTtSweep[row].name);
                check(d_families_made - before <= 1, label);
                fixture_free(&f);
                if (!met) break;
            }
            printf("tt sweep: %s: %zu of its %s allocations refused, %zu thrown, %zu failing the runtime\n",
                   kTtSweep[row].name, cuts, kSide[side], refused, failed);
            snprintf(label, sizeof(label), "tt sweep: %s, %s: %s", kTtSweep[row].name, kSide[side],
                     side == 0 && !kTtSweep[row].binding ? "the step allocates nothing there" : "a refusal was met");
            if (side == 0) check(kTtSweep[row].binding == (cuts > 0), label);
            else if (dom_host_engine_counts_every_allocation) check(cuts > 0, label);
        }
    }
}

static void dom_tt_cases(void)
{
    size_t capture_length = 0, probe_length = 0;
    char *capture = tt_read(TT_CAPTURE, &capture_length);
    char *probe = tt_read(TT_PROBE, &probe_length);
    check(capture != NULL && probe != NULL, "tt: the capture and its probe are read");
    if (capture != NULL && probe != NULL) tt_replay_cases(capture, capture_length, probe, probe_length);
    free(probe);
    free(capture);
    size_t page_length = 0, worker_length = 0;
    capture = tt_read(TT_HAND_CAPTURE, &capture_length);
    char *page = tt_read(TT_HAND_PAGE, &page_length);
    char *worker = tt_read(TT_HAND_WORKER, &worker_length);
    check(capture != NULL && page != NULL && worker != NULL, "tt hand: the capture, its page and its worker are read");
    if (capture != NULL && page != NULL && worker != NULL)
        tt_hand_cases(capture, capture_length, page, worker, worker_length);
    free(worker);
    free(page);
    free(capture);
    capture = tt_read(TT_PAGES_CAPTURE, &capture_length);
    check(capture != NULL, "tt pages: the capture is read");
    if (capture != NULL) {
        const char *agent = chrome_agent;
        chrome_agent = TT_CHROME_UA;
        tt_page_case("parseroptions", capture, capture_length);
        tt_page_case("clone", capture, capture_length);
        tt_page_case("strings", capture, capture_length);
        tt_page_case("lookups", capture, capture_length);
        tt_page_case("arguments", capture, capture_length);
        tt_page_case("options", capture, capture_length);
        tt_page_case("kept", capture, capture_length);
        tt_page_case("members", capture, capture_length);
        tt_frame_page_case("gone", false, capture, capture_length);
        tt_frame_page_case("unread", false, capture, capture_length);
        tt_frame_page_case("borrowed", false, capture, capture_length);
        tt_frame_page_case("callbacks", false, capture, capture_length);
        tt_frame_page_case("callbacks", true, capture, capture_length);
        tt_frame_page_case("handed", false, capture, capture_length);
        tt_frame_page_case("handed", true, capture, capture_length);
        tt_written_case(capture);
        chrome_agent = agent;
    }
    free(capture);
    tt_enforce_cases();
    tt_sweep_cases();
}
