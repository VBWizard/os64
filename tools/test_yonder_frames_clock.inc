/* A FRAME'S CLOCK (docs/design/pending/CLOCKS.md § 5; libdom's half is
 * tools/test_dom_frames_door.c's act and keep-clock cases): a frame's time
 * origin is the script's act that began its navigation, its navigation
 * entry has the milestones the Page marked whether or not it had a realm
 * then, `performance.timing` says the same instants in epoch milliseconds,
 * and a parent that reads a frame's `performance.now()` reads the frame's
 * own timeline across its load, a navigation and its removal. yonder's
 * clock is the harness's now_ms, which moves when a case moves it
 * (clock_at) and when a settle waits for a frame's view step, so a reading
 * taken after clock_at is exact. Frames on alone: with them off a frame has
 * no window. */

/* yonder's clock set to `ms`, never back: a settle that waited past it is
 * said, and the reading after it will not be the case's number. */
static void clock_at(uint64_t ms) {
    if (now_ms>ms) printf("frames clock: the clock was at %llu ms, past %llu\n",
                          (unsigned long long)now_ms,(unsigned long long)ms);
    else now_ms=ms;
}

/* `expr` evaluated by the root's script, as a string; a throw is
 * "threw <name>". */
static const char *clock_read(const char *expr) {
    char code[4096];
    snprintf(code,sizeof(code),
             "var r; try { r=String(%s); } catch (e) { r='threw '+e.name; }"
             "document.getElementById('out').textContent=r;",expr);
    (void)frames_js(code);
    return frames_text_in(&g.page,"out");
}
static bool clock_is(const char *got, const char *want) {
    if (got!=NULL && os64_streq(got,want)) return true;
    printf("frames clock: read [%s], wanted [%s]\n",got!=NULL ? got : "(none)",want);
    return false;
}
/* A script expression: "agrees" when window `w`'s navigation entry is in
 * order, its load over, and its `performance.timing` agrees with it member
 * for member (a set one the entry's offset from the origin in epoch
 * milliseconds, within the two floors; an entry's 0 is unset or at the
 * origin, so timing's 0 or navigationStart), domLoading between the
 * response's start and domInteractive; else what disagrees. */
#define CLOCK_AGREES(w) \
    "(function(w){var p=w.performance,e=p.getEntriesByType('navigation')[0],t=p.timing," \
    "k=['fetchStart','responseStart','responseEnd','domInteractive','domContentLoadedEventStart'," \
    "'domContentLoadedEventEnd','domComplete','loadEventStart','loadEventEnd'],bad=[],last=0;" \
    "if(Math.floor(p.timeOrigin)!==t.navigationStart)bad.push('navigationStart');" \
    "for(var i=0;i<k.length;i++){var a=e[k[i]],b=t[k[i]];" \
    "if(a===0?b!==0&&b!==t.navigationStart:Math.abs(b-(p.timeOrigin+a))>=1)bad.push(k[i]+':'+a+'/'+(b-t.navigationStart));" \
    "if(a!==0&&a<last)bad.push(k[i]+'<'+last);if(a!==0)last=a;}" \
    "if(!(e.loadEventEnd>0||e.loadEventEnd===0&&e.domComplete===0))bad.push('unloaded');" \
    "if(t.domLoading<(t.responseStart||t.navigationStart)||t.domLoading>t.domInteractive)bad.push('domLoading');" \
    "return bad.length?bad.join(' '):'agrees';})(" w ")"

static void frames_clock_cases(void) {
    if (!s_frames_switch) return;
    const char *html_type="Content-Type: text/html\r\n";
    uint64_t saved_step=now_step, saved_ms=now_ms;
    now_step=0;
    now_ms=0;

    /* Born with src by a script and touched in the same script: its clock
     * begins at the append, which the parent read as `at`; the window is
     * kept for the src's document and keeps its Performance (the same
     * origin); the parent reads the frame's now() on the frame's timeline
     * before its load, after it, across a navigation, in the task that
     * removes it and once yonder has let it go, when the clock keeps moving
     * on its origin as Chrome 159's does. */
    clock_at(20000);
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<p id=x>next</p>");
    frames_load_page("<p id=out>-</p>","https://fixture.test/page",true);
    clock_at(21000);
    (void)frames_js("window.at=performance.now();var f=document.createElement('iframe');f.id='a';f.src='f.html';"
                    "document.body.appendChild(f);window.f=f;window.w=f.contentWindow;window.p0=w.performance;");
    check(clock_is(clock_read("[w.performance.now(),(performance.now()-w.performance.now()).toFixed(1)===at.toFixed(1),"
                              "w.performance.getEntriesByType('navigation')[0].name]"),
                   "0,true,about:blank"),
          "frames clock: a frame appended with a src begins at the append, read by its parent before its load");
    clock_at(21200);
    frames_scripts_settle();
    clock_at(21500);
    check(clock_is(clock_read("[w.performance===p0,w.performance.now(),"
                              "(performance.now()-w.performance.now()).toFixed(1)===at.toFixed(1),"
                              "w.performance.getEntriesByType('navigation')[0].name]"),
                   "true,500,true,https://fixture.test/f.html"),
          "frames clock: the kept window keeps its Performance and its origin across the load");
    check(clock_is(clock_read(CLOCK_AGREES("w")),"agrees"),
          "frames clock: the kept window's entry is in order and performance.timing agrees with it");
    clock_at(22000);
    (void)frames_js("f.src='g.html';");
    clock_at(22100);
    frames_scripts_settle();
    clock_at(22300);
    check(clock_is(clock_read("[w.performance===p0,w.performance.now(),"
                              "w.performance.getEntriesByType('navigation')[0].name]"),
                   "false,300,https://fixture.test/g.html"),
          "frames clock: a navigation begins at the src set, in a new window with a Performance of its own");
    check(clock_is(clock_read(CLOCK_AGREES("w")),"agrees"),
          "frames clock: the navigated window's entry agrees with its timing");
    clock_at(23000);
    check(clock_is(clock_read("(window.wp=w.performance,f.remove(),wp.now())"),"1000"),
          "frames clock: a frame's clock read by its parent in the task that removes it");
    frames_scripts_settle();
    clock_at(23500);
    check(clock_is(clock_read("wp.now()"),"1500"),
          "frames clock: a removed frame's clock keeps moving once yonder has let it go (Chrome 159's does)");
    frames_load_drop();

    /* A navigation asked before the first commits: the window is kept for
     * the later one's document, on the later origin, so its Performance is
     * a new one with no marks. */
    clock_at(40000);
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<p id=x>next</p>");
    frames_load_page("<p id=out>-</p>","https://fixture.test/page",true);
    clock_at(41000);
    (void)frames_js("var f=document.createElement('iframe');f.id='a';f.src='f.html';document.body.appendChild(f);"
                    "window.f=f;window.w=f.contentWindow;window.p0=w.performance;w.expando='e';p0.mark('blank');");
    clock_at(41200);
    (void)frames_js("f.src='g.html';");
    clock_at(41300);
    frames_scripts_settle();
    clock_at(41700);
    check(clock_is(clock_read("[f.contentWindow===w,String(w.expando),w.performance===p0,w.performance.now(),"
                              "w.performance.getEntriesByType('mark').length,"
                              "w.performance.getEntriesByType('navigation')[0].name]"),
                   "true,e,false,500,0,https://fixture.test/g.html"),
          "frames clock: a kept window on a later origin gets a new Performance with no marks");
    check(clock_is(clock_read(CLOCK_AGREES("w")),"agrees"),
          "frames clock: the re-originated window's entry agrees with its timing");
    frames_load_drop();

    /* Born by the parser with no src, its realm made a second later: the
     * origin is the birth, as a realm made at once would have it; the
     * about:blank fetched nothing and loaded at once. */
    clock_at(60000);
    frames_load_page("<p id=out>-</p><iframe id=b></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    clock_at(61000);
    check(clock_is(clock_read("(function(){var w=document.getElementById('b').contentWindow,"
                              "e=w.performance.getEntriesByType('navigation')[0];"
                              "return [w.performance.now(),e.name,e.fetchStart,e.responseStart,e.loadEventEnd>=e.loadEventStart,"
                              "w.performance.timing.fetchStart];})()"),
                   "1000,about:blank,0,0,true,0"),
          "frames clock: a realm made late reads the birth's origin, and a blank frame fetched nothing");
    check(clock_is(clock_read(CLOCK_AGREES("document.getElementById('b').contentWindow")),"agrees"),
          "frames clock: the blank frame's entry agrees with its timing");
    frames_load_drop();

    /* A frame from the parser with a src, born by the frames' turn, loaded
     * 400 ms later with no script near it: its milestones are the Page's,
     * so the realm made after the load reads them all. */
    clock_at(70000);
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
    frames_load_page("<p id=out>-</p><iframe id=c src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    clock_at(70400);
    frames_scripts_settle();
    clock_at(72000);
    check(clock_is(clock_read("(function(){var w=document.getElementById('c').contentWindow,"
                              "e=w.performance.getEntriesByType('navigation')[0];return [w.performance.now(),e.name,"
                              "e.fetchStart,e.domInteractive,e.loadEventEnd];})()"),
                   "2000,https://fixture.test/f.html,400,400,400"),
          "frames clock: a realm made after the load reads the milestones the Page marked");
    check(clock_is(clock_read(CLOCK_AGREES("document.getElementById('c').contentWindow")),"agrees"),
          "frames clock: the late realm's entry agrees with its timing");
    frames_load_drop();

    now_step=saved_step;
    now_ms=saved_ms>now_ms ? saved_ms : now_ms;
}
