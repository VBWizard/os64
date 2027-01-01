/* screen and devicePixelRatio (libdom/screen.c), performance
 * (libdom/performance.c) and URL and URLSearchParams (libdom/url.c): a
 * case per sentence of each file's contract, and the binding's allocations
 * failed in turn. */

static uint32_t view_zoom = 1000;
static uint32_t view_zoom_of(void *opaque) { (void)opaque; return view_zoom; }

static void dom_private_container_cases(void);
/* url.c's count of record-key probes (libdom/internal.h). */
uint64_t d_url_record_probes(void);
static void dom_url_record_work_cases(void);
static void dom_screen_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "assert(screen.width===1024&&screen.height===768&&screen.availWidth===1024&&screen.availHeight===768,"
        "'a host that says nothing is told the default');"
        "assert(screen.colorDepth===24&&screen.pixelDepth===24&&devicePixelRatio===1);"
        "assert(screen===window.screen&&screen instanceof Screen&&Object.prototype.toString.call(screen)==='[object Screen]');"
        "var o=screen.orientation;assert(o===screen.orientation&&o instanceof ScreenOrientation);"
        "assert(o.type==='landscape-primary'&&o.angle===0&&o.onchange===null&&o.unlock()===undefined);"
        "throws('TypeError',()=>new Screen());throws('TypeError',()=>new ScreenOrientation());"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(Screen.prototype,'width').get.call({}));"
        "globalThis.locked=[];for(const a of [[],['sideways'],['portrait']])o.lock(...a).then(()=>locked.push('kept'),e=>locked.push(e.name));"
        /* An EventTarget: its listeners and its onchange run on a dispatch,
         * though nothing here ever changes the orientation. */
        "var heard=[];o.addEventListener('change',e=>heard.push('listener:'+(e.target===o)));"
        "o.onchange=e=>heard.push('handler');o.dispatchEvent(new Event('change'));"
        "assert(heard.join()==='listener:true,handler',heard.join());"
        "o.onchange=null;assert(o.onchange===null);",
        "screen: the default display, Screen and ScreenOrientation");
    dom_script(&f, STORAGE_ASSERT "assert(locked.join()==='TypeError,TypeError,NotSupportedError',locked.join());",
               "screen: lock() rejects: its argument's errors as TypeError, any lock as NotSupportedError");
    dom_script(&f, STORAGE_ASSERT
        "screen=5;assert(screen===5);devicePixelRatio=3;assert(devicePixelRatio===3);"
        "assert(Object.getOwnPropertyDescriptor(window,'screen').value===5,'[Replaceable]: an own data property');",
        "screen: screen and devicePixelRatio are [Replaceable]");
    fixture_free(&f);
    os64_dom_options_t options = os64_dom_default_options();
    options.screen = (os64_dom_screen_t){1920, 1080, 1920, 1040, 30, 0, 0};
    options.zoom = view_zoom_of;
    view_zoom = 1250;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "assert(devicePixelRatio===1.25&&screen.width===1536&&screen.height===864&&screen.availHeight===832,"
        "'CSS pixels at the zoom: '+[devicePixelRatio,screen.width,screen.height,screen.availHeight]);"
        "assert(screen.colorDepth===30&&screen.pixelDepth===30);"
        "assert(screen.availLeft===0&&screen.availTop===0,'the area begins at the corner');",
        "screen: the host's display, in CSS pixels at the zoom");
    view_zoom = 500;
    dom_script(&f, STORAGE_ASSERT "assert(devicePixelRatio===0.5&&screen.width===3840);",
               "screen: the zoom is read when asked");
    view_zoom = 1000;
    fixture_free(&f);
    /* An area that begins away from the display's corner: past a panel
     * along the left of a display above the origin's, then below a panel
     * along the top of a display left of it. A place, not a length, so
     * either may be negative. */
    options.screen = (os64_dom_screen_t){1920, 1080, 1880, 1040, 24, 40, -1920};
    view_zoom = 1250;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "assert(screen.availLeft===32&&screen.availTop===-1536,'at the zoom: '+[screen.availLeft,screen.availTop]);"
        "var p=Object.getPrototypeOf(screen),d=Object.getOwnPropertyDescriptor(p,'availLeft');"
        "assert(d&&d.get.name==='get availLeft'&&d.set===undefined&&d.enumerable&&d.configurable,'an attribute');"
        "var k=Object.keys(p);assert(k.indexOf('pixelDepth')<k.indexOf('availLeft')&&"
        "k.indexOf('availLeft')+1===k.indexOf('availTop'),'after pixelDepth, as Chrome lists them: '+k.join());"
        "assert(!('isExtended' in screen),'isExtended is the Chrome agent\\'s');",
        "screen: where the area a window may take begins");
    view_zoom = 1000;
    fixture_free(&f);
    options.screen = (os64_dom_screen_t){1920, 1080, 1920, 1040, 24, -1920, 40};
    view_zoom = 1250;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "assert(screen.availLeft===-1536&&screen.availTop===32,'at the zoom: '+[screen.availLeft,screen.availTop]);",
        "screen: an area that begins left of the origin");
    view_zoom = 1000;
    fixture_free(&f);
    options.screen = (os64_dom_screen_t){768, 1024, 768, 1024, 24, 0, 0};
    options.zoom = NULL;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT "assert(screen.orientation.type==='portrait-primary'&&devicePixelRatio===1);",
               "screen: a display taller than wide is portrait");
    fixture_free(&f);
    static const char *const kEngine[] = {
        "screen.orientation.lock('any').catch(()=>{});screen.width+screen.orientation.type",
        "var o=screen.orientation;o.onchange=()=>1;o.addEventListener('change',()=>2);o.dispatchEvent(new Event('change'))",
    };
    engine_sweep("screen", kEngine, sizeof(kEngine) / sizeof(kEngine[0]), NULL);
}

/* The host's timing: an origin and milestones a case sets. */
static os64_dom_timing_t view_timing;
static uint64_t view_us;
static void view_timing_of(void *opaque, os64_dom_timing_t *out) { (void)opaque; *out = view_timing; }
static uint64_t view_now_us(void *opaque) { (void)opaque; return view_us; }

static void dom_performance_cases(void)
{
    view_timing = (os64_dom_timing_t){.origin_us = 1000000, .origin_epoch_us = 1700000000123456};
    for (int i = 0; i < OS64_DOM_TIMING_COUNT; i++) view_timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    view_timing.at[OS64_DOM_TIMING_FETCH_START] = 0;
    view_timing.at[OS64_DOM_TIMING_RESPONSE_START] = 2000;
    view_timing.at[OS64_DOM_TIMING_UNLOAD_START] = 2100;
    view_timing.at[OS64_DOM_TIMING_UNLOAD_END] = 2300;
    view_timing.at[OS64_DOM_TIMING_DOM_LOADING] = 2500;
    view_timing.type = OS64_DOM_NAVIGATE_RELOADED;
    view_timing.redirects = 2;
    view_us = 1000000 + 12345678;        /* 12345.678 ms after the origin */
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/page?q";
    options.timing = view_timing_of;
    options.now_us = view_now_us;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "assert(performance===window.performance&&performance instanceof Performance);"
        "assert(Object.prototype.toString.call(performance)==='[object Performance]');"
        "assert(performance.now()===12345.6,'coarsened to 100 microseconds: '+performance.now());"
        "assert(performance.timeOrigin===1700000000123.4,''+performance.timeOrigin);"
        "var t=performance.timing;assert(t===performance.timing&&t instanceof PerformanceTiming);"
        "assert(t.navigationStart===1700000000123&&t.fetchStart===1700000000123&&t.requestStart===t.fetchStart);"
        "assert(t.responseStart===1700000000125&&t.domLoading===1700000000125&&t.domInteractive===0);"
        "assert(t.secureConnectionStart===t.fetchStart&&t.unloadEventStart===1700000000125&&t.unloadEventEnd===1700000000125&&t.redirectEnd===0);"
        "assert(t.loadEventEnd===0&&t.toJSON().responseStart===t.responseStart&&Object.keys(t.toJSON()).length===21);"
        "var n=performance.navigation;assert(n.type===1&&n.redirectCount===2&&n.TYPE_RELOAD===1&&PerformanceNavigation.TYPE_BACK_FORWARD===2);"
        "var nav=performance.getEntriesByType('navigation');assert(nav.length===1);nav=nav[0];"
        "assert(nav.name==='https://example.test/page?q'&&nav.entryType==='navigation'&&nav.startTime===0);"
        "assert(nav.unloadEventStart===2.1&&nav.unloadEventEnd===2.3);"
        "assert(nav.duration===0&&nav.responseStart===2&&nav.domInteractive===0&&nav.type==='reload'&&nav.redirectCount===2);"
        "assert(nav.initiatorType==='navigation'&&nav.nextHopProtocol==='http/1.1'&&Array.isArray(nav.serverTiming)&&Object.isFrozen(nav.serverTiming)&&nav.serverTiming.length===0);"
        "assert(nav instanceof PerformanceEntry&&nav instanceof PerformanceResourceTiming&&nav instanceof PerformanceNavigationTiming);"
        "assert(Object.getPrototypeOf(PerformanceNavigationTiming.prototype)===PerformanceResourceTiming.prototype);"
        "assert(Object.getPrototypeOf(PerformanceResourceTiming.prototype)===PerformanceEntry.prototype);"
        "assert(!Object.getOwnPropertyDescriptor(window,'PerformanceNavigationTiming').enumerable);"
        "assert(Object.prototype.toString.call(nav)==='[object PerformanceNavigationTiming]');"
        "var j=nav.toJSON();assert(j.name===nav.name&&j.domLoading===undefined&&j.type==='reload'&&j.responseStart===2);"
        "assert(Array.isArray(j.serverTiming)&&j.serverTiming.length===0,'serverTiming is a JSON type');"
        "var p=performance.toJSON();assert(p.timeOrigin===performance.timeOrigin&&p.timing.domLoading===t.domLoading&&p.navigation.type===1);"
        "assert(performance.getEntriesByType('resource').length===0&&performance.getEntriesByType('paint').length===0);"
        "assert(performance.clearResourceTimings()===undefined&&performance.setResourceTimingBufferSize(10)===undefined);"
        "assert(performance.clearResourceTimings.length===0&&performance.setResourceTimingBufferSize.length===1);"
        "assert(performance.clearResourceTimings.name==='clearResourceTimings'&&performance.now.name==='now'&&performance.getEntriesByType.name==='getEntriesByType');"
        "var threw=false;try{performance.setResourceTimingBufferSize()}catch(e){threw=e instanceof TypeError}assert(threw,'a size is required');"
        "threw=false;try{performance.setResourceTimingBufferSize(Symbol())}catch(e){threw=e instanceof TypeError}assert(threw,'a size converts');"
        "assert(performance.onresourcetimingbufferfull===null);var full=function(){};performance.onresourcetimingbufferfull=full;"
        "assert(performance.onresourcetimingbufferfull===full);performance.onresourcetimingbufferfull=null;"
        "throws('TypeError',()=>new Performance());throws('TypeError',()=>performance.now.call({}));"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(PerformanceTiming.prototype,'fetchStart').get.call(nav));",
        "performance: the clock, timing, navigation and the navigation entry");
    /* Milestones the host reaches later are read when asked. */
    view_timing.at[OS64_DOM_TIMING_DOM_INTERACTIVE] = 3000;
    view_timing.at[OS64_DOM_TIMING_LOAD_END] = 9000;
    dom_script(&f, STORAGE_ASSERT
        "assert(performance.timing.domInteractive===1700000000126&&performance.timing.loadEventEnd===1700000000132);"
        "var nav=performance.getEntriesByType('navigation')[0];assert(nav.duration===9&&nav.domInteractive===3);",
        "performance: a later milestone is read when asked");
    view_us += 1000;
    dom_script(&f, STORAGE_ASSERT
        "var m=performance.mark('m1');assert(m instanceof PerformanceMark&&m.entryType==='mark'&&m.name==='m1');"
        "assert(m.startTime===12346.6&&m.duration===0&&m.detail===null);"
        "var m2=performance.mark('m2',{startTime:5,detail:{a:[1,2]}});assert(m2.startTime===5&&m2.detail.a[1]===2);"
        "var d={x:1};var m3=performance.mark('m3',{detail:d});d.x=2;assert(m3.detail.x===1&&m3.detail!==d,'detail is cloned');"
        "assert(m3.detail===m3.detail,'the same clone each read');"
        "throws('DataCloneError',()=>performance.mark('bad',{detail:{s:Symbol()}}));"
        "throws('DataCloneError',()=>performance.mark('bad',{detail:()=>1}));"
        "throws('TypeError',()=>performance.mark('neg',{startTime:-1}));"
        "throws('TypeError',()=>performance.mark('nan',{startTime:NaN}));"
        "throws('TypeError',()=>performance.mark('n',5));throws('TypeError',()=>performance.mark());"
        "throws('SyntaxError',()=>performance.mark('navigationStart'));throws('SyntaxError',()=>new PerformanceMark('domComplete'));"
        "var e=performance.getEntries();assert(e.length===4&&e[0].entryType==='navigation'&&e[1]===m2&&e[2]===m&&e[3]===m3,"
        "'in startTime order');"
        "for(var k=2000;k>0;k--)performance.mark('many',{startTime:k%500+100});"
        "var many=performance.getEntriesByName('many');assert(many.length===2000,'every one');"
        "for(var q=1;q<many.length;q++)assert(many[q-1].startTime<=many[q].startTime,'many marks in startTime order');"
        "assert(many[0].startTime===100&&many[1].startTime===100&&many[0]!==many[1]);"
        "performance.clearMarks('many');assert(performance.getEntries().length===4);"
        "assert(performance.getEntriesByName('m1')[0]===m&&performance.getEntriesByName('m1','measure').length===0);"
        "var c=new PerformanceMark('c',{startTime:1});assert(c.startTime===1&&performance.getEntriesByName('c').length===0);"
        "class Sub extends PerformanceMark{};assert(new Sub('s') instanceof Sub);"
        "throws('TypeError',()=>PerformanceMark('x'));throws('TypeError',()=>new PerformanceEntry());"
        "assert(JSON.stringify(m.toJSON())==='{\"name\":\"m1\",\"entryType\":\"mark\",\"startTime\":12346.6,\"duration\":0}');",
        "performance: mark and PerformanceMark");
    dom_script(&f, STORAGE_ASSERT
        "var a=performance.measure('all');assert(a.startTime===0&&a.duration===12346.6&&a instanceof PerformanceMeasure);"
        "var b=performance.measure('between','m2','m1');assert(b.startTime===5&&Math.abs(b.duration-12341.6)<1e-9);"
        "assert(performance.measure('to','fetchStart','m2').startTime===0);"
        "var c=performance.measure('c',{start:'m2',duration:10});assert(c.startTime===5&&c.duration===10);"
        "var d=performance.measure('d',{duration:4,end:20,detail:'x'});assert(d.startTime===16&&d.detail==='x');"
        "var e=performance.measure('e',{start:7});assert(e.startTime===7);"
        "var g=performance.measure('g',undefined,'m2');assert(g.startTime===0&&g.duration===5);"
        "var h=performance.measure('h',null,'m2');assert(h.startTime===0);"
        "throws('TypeError',()=>performance.measure('x',{start:1},'m1'));"
        "throws('TypeError',()=>performance.measure('x',{duration:1}));"
        "throws('TypeError',()=>performance.measure('x',{start:1,end:2,duration:1}));"
        "throws('TypeError',()=>performance.measure('x',{start:-1}));"
        /* A negative duration is refused where measure() converts it (User
         * Timing § 3.1.3 runs it through "convert a mark to a timestamp"),
         * after the start; a numeric string is a number first. */
        "throws('TypeError',()=>performance.measure('x',{start:10,duration:-5}));"
        "throws('TypeError',()=>performance.measure('x',{duration:-5,end:20}));"
        "throws('SyntaxError',()=>performance.measure('x',{start:'no such mark',duration:-5}));"
        "assert(performance.measure('s',{start:1,duration:'2'}).duration===2);performance.clearMeasures('s');"
        /* An empty dictionary, or one of undefineds, is no options (User
         * Timing § 2.1.3 step 1): start 0, and an endMark beside it used. */
        "var e8=performance.measure('e8',{});assert(e8.startTime===0);"
        "var e20=performance.measure('e20',{},'m2');assert(e20.startTime===0&&e20.duration===5,'endMark used');"
        "var e23=performance.measure('e23',{invalidDict:1,start:undefined},'m2');assert(e23.duration===5);"
        "performance.clearMeasures('e8');performance.clearMeasures('e20');performance.clearMeasures('e23');"
        "throws('SyntaxError',()=>performance.measure('x','no such mark'));"
        "throws('InvalidAccessError',()=>performance.measure('x','loadEventStart'));"
        "throws('DataCloneError',()=>performance.measure('x',{start:0,detail:Symbol()}));"
        "assert(performance.getEntriesByType('measure').length===8);"
        "performance.clearMarks('m1');assert(performance.getEntriesByName('m1').length===0&&performance.getEntriesByType('mark').length===2);"
        "performance.clearMarks();assert(performance.getEntriesByType('mark').length===0&&performance.getEntriesByType('measure').length===8);"
        "performance.clearMeasures('all');assert(performance.getEntriesByType('measure').length===7);"
        "performance.clearMeasures();assert(performance.getEntries().length===1,'the navigation entry stays');"
        "throws('SyntaxError',()=>performance.measure('x','m1'));",
        "performance: measure, the queries and clearing");
    /* THE PAGE'S TIME for an event (CLOCKS.md § 4): a script's Event is
     * stamped now on the page's timeline, floored as now() is; a host's
     * event carries the instant the host gives it, 0 before the origin; a
     * message carries its post; a load its milestone. */
    view_us = 1000000 + 20000049;
    dom_script(&f, STORAGE_ASSERT
        "var e=new Event('x');assert(e.timeStamp===20000,'floored on the page timeline: '+e.timeStamp);"
        "assert(e.timeStamp===performance.now());"
        "globalThis.stamps=[];addEventListener('clock-probe',ev=>stamps.push(ev.timeStamp));"
        "addEventListener('load',ev=>stamps.push(ev.timeStamp));"
        "addEventListener('message',ev=>stamps.push(ev.timeStamp));",
        "clocks: a script's event");
    os64_js_outcome_t clock_out;
    os64_dom_event_t probe = {.type = "clock-probe", .at_us = 1000000 + 15000077};
    check(os64_dom_dispatch(f.binding, NULL, &probe, NULL, &clock_out) == OS64_JS_OK, "clocks: a carried instant");
    probe.at_us = 500000;
    check(os64_dom_dispatch(f.binding, NULL, &probe, NULL, &clock_out) == OS64_JS_OK, "clocks: an instant before the origin");
    view_timing.at[OS64_DOM_TIMING_LOAD_START] = 7000;
    os64_dom_event_t load = {.type = "load", .at_us = 1000000 + 7000};
    check(os64_dom_dispatch(f.binding, NULL, &load, NULL, &clock_out) == OS64_JS_OK, "clocks: a load at its milestone");
    view_us = 1000000 + 21000000;
    dom_script(&f, STORAGE_ASSERT "postMessage('m','*');", "clocks: a post");
    view_us += 5000;
    check(os64_dom_message_fire(f.binding, &clock_out) && clock_out.status == OS64_JS_OK, "clocks: the message delivered");
    dom_script(&f, STORAGE_ASSERT
        "assert(stamps.join()==='15000,0,7,21000','the carried instants: '+stamps.join());"
        "assert(stamps[2]===performance.getEntriesByType('navigation')[0].loadEventStart,'load at loadEventStart');",
        "clocks: carried instants on the page timeline");
    /* performance.memory, each row Chrome 159's (kit perf_memory
     * DESIGN_STATE.md § 1), its numbers this runtime's. Last of the
     * fixture's cases that read the clock, since it moves it 50 ms. */
    dom_script(&f, STORAGE_ASSERT
        "var P=Performance.prototype,d=Object.getOwnPropertyDescriptor(P,'memory');"
        "assert(d&&d.get.name==='get memory'&&d.get.length===0&&d.set===undefined&&d.enumerable&&d.configurable);"
        "var k=Object.getOwnPropertyNames(P);assert(k.indexOf('memory')===k.indexOf('navigation')+1,'after navigation: '+k.join());"
        "throws('TypeError',()=>P.memory);throws('TypeError',()=>d.get.call({}));"
        "var m=performance.memory;assert(m!==performance.memory,'a new object each read');"
        "assert(Object.prototype.toString.call(m)==='[object MemoryInfo]'&&typeof MemoryInfo==='undefined'&&!('MemoryInfo' in window));"
        "var I=Object.getPrototypeOf(m),t=Object.getOwnPropertyDescriptor(I,Symbol.toStringTag);"
        "assert(t&&t.value==='MemoryInfo'&&!t.writable&&!t.enumerable&&t.configurable);"
        "assert(Object.getPrototypeOf(I)===Object.prototype&&!I.hasOwnProperty('constructor')&&m.constructor===Object);"
        "assert(Object.getOwnPropertyNames(I).join()==='totalJSHeapSize,usedJSHeapSize,jsHeapSizeLimit');"
        "assert(Object.keys(m).length===0&&Object.getOwnPropertyNames(m).length===0);"
        "var f=[];for(var n in m)f.push(n);assert(f.join()==='totalJSHeapSize,usedJSHeapSize,jsHeapSizeLimit','for-in: '+f.join());"
        "for(var n of f){var g=Object.getOwnPropertyDescriptor(I,n);"
        "assert(g.get.name==='get '+n&&g.get.length===0&&g.set===undefined&&g.enumerable&&g.configurable);"
        "throws('TypeError',()=>g.get.call({}));throws('TypeError',()=>g.get.call(performance))}"
        "assert(JSON.stringify(m)==='{}'&&Object.isExtensible(m)&&!Object.isFrozen(m)&&m.toJSON===undefined);"
        "var u=m.usedJSHeapSize;m.usedJSHeapSize=5;assert(m.usedJSHeapSize===u,'a sloppy assignment is ignored');"
        "throws('TypeError',()=>{'use strict';m.usedJSHeapSize=5});"
        "assert(Number.isInteger(m.usedJSHeapSize)&&Number.isInteger(m.totalJSHeapSize)&&Number.isInteger(m.jsHeapSizeLimit));"
        "assert(m.usedJSHeapSize>0&&m.usedJSHeapSize<=m.totalJSHeapSize&&m.totalJSHeapSize<=m.jsHeapSizeLimit,"
        "[m.usedJSHeapSize,m.totalJSHeapSize,m.jsHeapSizeLimit].join());"
        "globalThis.m0=m;globalThis.held=[];for(var i=0;i<20000;i++)held.push({i:i,s:'x'+i});"
        "var m1=performance.memory;assert(m1.usedJSHeapSize===m0.usedJSHeapSize&&m1.totalJSHeapSize===m0.totalJSHeapSize,"
        "'a read within 50 ms repeats the sample');",
        "performance: memory, its shape and its numbers");
    view_us += 49999;
    dom_script(&f, STORAGE_ASSERT
        "var m=performance.memory;assert(m.usedJSHeapSize===m0.usedJSHeapSize,'49.999 ms later: the same sample');",
        "performance: memory repeats its sample for 50 ms");
    view_us += 1;
    dom_script(&f, STORAGE_ASSERT
        "var m=performance.memory;assert(m.usedJSHeapSize>m0.usedJSHeapSize+500000&&m.totalJSHeapSize>=m.usedJSHeapSize&&"
        "m.jsHeapSizeLimit===m0.jsHeapSizeLimit,'50 ms later a new sample counts what script holds: '+[m0.usedJSHeapSize,m.usedJSHeapSize]);"
        "assert(m0.usedJSHeapSize<m.usedJSHeapSize,'an old MemoryInfo keeps its own numbers');held=null;",
        "performance: memory takes a new sample at 50 ms");
    dom_script(&f, STORAGE_ASSERT
        "var heard=0;performance.addEventListener('x',()=>heard++,{once:true});"
        "performance.dispatchEvent(new Event('x'));performance.dispatchEvent(new Event('x'));assert(heard===1);"
        "performance=7;assert(performance===7,'[Replaceable]');",
        "performance: an EventTarget, and [Replaceable]");
    fixture_free(&f);
    /* With no timing from the host: the origin is the binding's making and
     * nothing has happened. */
    options.timing = NULL;
    options.url = "http://plain.test/";
    view_us = 5000000;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    view_us += 2500;
    dom_script(&f, STORAGE_ASSERT
        "assert(performance.now()===2.5&&performance.timing.fetchStart===0&&performance.timing.secureConnectionStart===0);"
        "assert(performance.navigation.type===0&&performance.getEntriesByType('navigation')[0].type==='navigate');",
        "performance: a host with no timing");
    fixture_free(&f);
    /* A host whose wall clock gave nothing (origin_epoch_us 0, as yonder
     * hands over then): navigationStart is still 0 (User Timing § 3.2). */
    view_timing.origin_epoch_us = 0;
    options.timing = view_timing_of;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "var n=performance.measure('n','navigationStart');assert(n.startTime===0,String(n.startTime));"
        "assert(performance.measure('m',{start:'navigationStart',end:5}).duration===5);",
        "performance: navigationStart is 0 whatever the wall clock");
    fixture_free(&f);
    options.timing = NULL;
    static const char *const kOperations[] = {
        "performance.mark('m')", "performance.mark('m',{detail:{a:1}})", "performance.measure('x')",
        "performance.mark('a');performance.getEntries()", "performance.getEntriesByName('x','mark')",
        "performance.clearMarks('a')", "performance.toJSON()",
    };
    binding_sweep("performance", kOperations, sizeof(kOperations) / sizeof(kOperations[0]), &options);
    static const char *const kEngine[] = {
        "performance.mark('a',{detail:{x:[1,2]}});performance.measure('b','a');performance.getEntries().length",
        "performance.getEntriesByType('navigation')[0].toJSON()",
        "JSON.stringify(performance.toJSON())",
        "new PerformanceMark('n').toJSON()",
        "var m=performance.memory;m.usedJSHeapSize+m.totalJSHeapSize+m.jsHeapSizeLimit",
    };
    engine_sweep("performance", kEngine, sizeof(kEngine) / sizeof(kEngine[0]), &options);
}

/* The host's side of a PerformanceObserver's delivery: every task due,
 * run; how many ran, and whether each ended `status`. */
static unsigned observer_fire(DomFixture *f, os64_js_status_t status, const char *what)
{
    unsigned ran = 0;
    os64_js_outcome_t out;
    while (os64_dom_timer_fire(f->binding, UINT64_MAX - 1, &out)) {
        ran++;
        if (out.status != status) fprintf(stderr, "%s: status %d %s\n", what, out.status, out.message);
        check(out.status == status, what);
    }
    return ran;
}

static void dom_performance_observer_cases(void)
{
    view_timing = (os64_dom_timing_t){.origin_us = 1000000, .origin_epoch_us = 1700000000123456};
    for (int i = 0; i < OS64_DOM_TIMING_COUNT; i++) view_timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    view_timing.at[OS64_DOM_TIMING_FETCH_START] = 0;
    view_us = 1000000 + 5000;
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/";
    options.timing = view_timing_of;
    options.now_us = view_now_us;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "var s=PerformanceObserver.supportedEntryTypes;assert(s===PerformanceObserver.supportedEntryTypes,'one object');"
        "assert(s.join()==='mark,measure,navigation'&&Object.isFrozen(s),s.join());"
        "throws('TypeError',()=>new PerformanceObserver());throws('TypeError',()=>new PerformanceObserver({}));"
        "throws('TypeError',()=>PerformanceObserver(()=>1));throws('TypeError',()=>new PerformanceObserverEntryList());"
        "var o=new PerformanceObserver(()=>1);assert(o instanceof PerformanceObserver);"
        "assert(Object.prototype.toString.call(o)==='[object PerformanceObserver]');"
        "throws('TypeError',()=>o.observe());throws('TypeError',()=>o.observe({}));throws('TypeError',()=>o.observe(5));"
        "throws('TypeError',()=>o.observe({entryTypes:['mark'],type:'mark'}));"
        /* Beside entryTypes, buffered is ignored, as other browsers do. */
        "new PerformanceObserver(()=>1).observe({entryTypes:['paint'],buffered:true});"
        "throws('TypeError',()=>o.observe({entryTypes:'mark'}),'a sequence');"
        "o.observe({entryTypes:[]});o.observe({entryTypes:['resource','Mark']});"
        "throws('InvalidModificationError',()=>o.observe({type:'mark'}));"
        "var p=new PerformanceObserver(()=>1);p.observe({type:'paint'});"
        "throws('InvalidModificationError',()=>p.observe({entryTypes:['mark']}));"
        "throws('TypeError',()=>PerformanceObserver.prototype.observe.call({},{type:'mark'}));"
        "throws('TypeError',()=>PerformanceObserverEntryList.prototype.getEntries.call({}));"
        "class Sub extends PerformanceObserver{};assert(new Sub(()=>1) instanceof Sub);"
        "var order=[];new PerformanceObserver(()=>1).observe({get type(){order.push('type');return 'mark'},"
        "get buffered(){order.push('buffered')},get entryTypes(){order.push('entryTypes')}});"
        "assert(order.join()==='buffered,entryTypes,type',order.join());",
        "PerformanceObserver: the interfaces, and observe's refusals");
    dom_script(&f, STORAGE_ASSERT
        "globalThis.calls=[];globalThis.single=new PerformanceObserver(function(list,obs,opt){"
        "calls.push({list,obs,self:this,opt,names:list.getEntries().map(e=>e.name).join()})});"
        "single.observe({type:'mark'});performance.mark('a');performance.measure('m');performance.mark('b');"
        "assert(calls.length===0,'delivered in a task, not inside mark()');",
        "PerformanceObserver: marks queued");
    check(observer_fire(&f, OS64_JS_OK, "PerformanceObserver: the delivery task") == 1,
          "PerformanceObserver: one task for every entry waiting");
    dom_script(&f, STORAGE_ASSERT
        "assert(calls.length===1&&calls[0].names==='a,b',JSON.stringify(calls.map(c=>c.names)));"
        "var c=calls[0];assert(c.obs===single&&c.self===single&&c.list instanceof PerformanceObserverEntryList);"
        "assert(c.opt.droppedEntriesCount===0,'the first callback after observe() is told the count');"
        "performance.mark('c');",
        "PerformanceObserver: the callback's arguments");
    observer_fire(&f, OS64_JS_OK, "PerformanceObserver: a second delivery");
    dom_script(&f, STORAGE_ASSERT
        "assert(calls.length===2&&calls[1].names==='c'&&!('droppedEntriesCount' in calls[1].opt),'then not');"
        "single.observe({type:'measure'});performance.measure('n');performance.mark('d');",
        "PerformanceObserver: a second type joins the first");
    observer_fire(&f, OS64_JS_OK, "PerformanceObserver: both types");
    dom_script(&f, STORAGE_ASSERT
        "assert(calls.length===3&&calls[2].names==='n,d'&&calls[2].opt.droppedEntriesCount===0,calls[2].names);"
        /* The list: startTime order, the queries by type and by name. */
        "performance.mark('late',{startTime:9});performance.mark('early',{startTime:1});performance.measure('x',{start:2,end:3});",
        "PerformanceObserver: marks made out of order");
    observer_fire(&f, OS64_JS_OK, "PerformanceObserver: the list's delivery");
    dom_script(&f, STORAGE_ASSERT
        "var l=calls[3].list;assert(calls[3].names==='early,x,late','startTime order: '+calls[3].names);"
        "assert(l.getEntriesByType('mark').map(e=>e.name).join()==='early,late');"
        "assert(l.getEntriesByType('Mark').length===0&&l.getEntriesByType('paint').length===0);"
        "assert(l.getEntriesByName('x')[0].entryType==='measure'&&l.getEntriesByName('x','mark').length===0);"
        "throws('TypeError',()=>l.getEntriesByType());"
        "assert(l.getEntries()!==l.getEntries(),'a new Array each time');"
        /* takeRecords: the buffer in the order queued, emptied. */
        "performance.mark('t2',{startTime:8});performance.mark('t1',{startTime:7});"
        "var r=single.takeRecords();assert(r.map(e=>e.name).join()==='t2,t1'&&single.takeRecords().length===0);",
        "PerformanceObserver: the entry list, and takeRecords");
    check(observer_fire(&f, OS64_JS_OK, "PerformanceObserver: an emptied buffer") == 1,
          "PerformanceObserver: the queued task runs");
    dom_script(&f, STORAGE_ASSERT
        "assert(calls.length===4,'nothing waited, so nothing was called');"
        /* entryTypes, replaced by the next call; buffered for a type. */
        "globalThis.multi=[];globalThis.m=new PerformanceObserver(l=>multi.push(l.getEntries().map(e=>e.entryType+':'+e.name).join()));"
        "m.observe({entryTypes:['mark','measure']});m.observe({entryTypes:['measure','bogus']});"
        "globalThis.buffered=[];globalThis.b=new PerformanceObserver(l=>buffered.push(l.getEntries().map(e=>e.name).join()));"
        "b.observe({type:'mark',buffered:true});"
        "globalThis.eb=[];new PerformanceObserver(l=>eb.push(l.getEntries().map(e=>e.name).join()))"
        ".observe({entryTypes:['mark'],buffered:true});"
        "globalThis.nav=[];globalThis.n=new PerformanceObserver(l=>nav.push(l.getEntries().map(e=>e.entryType)));"
        "n.observe({type:'navigation'});"
        "globalThis.navb=[];new PerformanceObserver(l=>navb.push(l.getEntries().map(e=>e.entryType+':'+e.name).join()))"
        ".observe({type:'navigation',buffered:true});"
        "performance.mark('z');performance.measure('y');",
        "PerformanceObserver: entryTypes and buffered");
    observer_fire(&f, OS64_JS_OK, "PerformanceObserver: entryTypes and buffered");
    dom_script(&f, STORAGE_ASSERT
        "assert(multi.length===1&&multi[0]==='measure:y',multi.join('|'));"
        /* Every mark buffered and the one made after, in startTime order
         * (the clock stands still, so a, b, c, d and z share one). */
        "assert(buffered.length===1&&buffered[0]==='early,a,b,c,d,z,t1,t2,late',buffered.join('|'));"
        "assert(eb.length===1&&eb[0]==='z','entryTypes takes nothing buffered: '+eb.join('|'));"
        "assert(nav.length===0&&navb.length===0,'the navigation entry waits for the load');",
        "PerformanceObserver: entryTypes and buffered, delivered");
    /* The window's load queues the navigation entry to every observer of
     * it, buffered or not; a buffered observe() after it is handed it. */
    os64_dom_event_t loaded = {.type = "load"};
    os64_js_outcome_t load_out;
    check(os64_dom_dispatch(f.binding, NULL, &loaded, NULL, &load_out) == OS64_JS_OK,
          "PerformanceObserver: the window's load");
    check(observer_fire(&f, OS64_JS_OK, "PerformanceObserver: the navigation entry") == 1,
          "PerformanceObserver: the navigation entry is one task after the load");
    dom_script(&f, STORAGE_ASSERT
        "assert(nav.length===1&&nav[0].join()==='navigation',JSON.stringify(nav));"
        "assert(navb.length===1&&navb[0]==='navigation:https://example.test/',navb.join('|'));"
        "globalThis.navl=[];new PerformanceObserver(l=>navl.push(l.getEntries()[0].entryType))"
        ".observe({type:'navigation',buffered:true});",
        "PerformanceObserver: the navigation entry, after the load");
    os64_dom_dispatch(f.binding, NULL, &loaded, NULL, &load_out);
    observer_fire(&f, OS64_JS_OK, "PerformanceObserver: buffered after the load");
    dom_script(&f, STORAGE_ASSERT
        "assert(navl.join()==='navigation'&&nav.length===1&&navb.length===1,'once, however many loads');"
        /* disconnect: the buffer emptied and the types forgotten; observe
         * again with another type. */
        "performance.mark('gone');single.disconnect();assert(single.takeRecords().length===0);"
        "single.observe({type:'measure'});performance.mark('ignored');performance.measure('kept');",
        "PerformanceObserver: disconnect");
    observer_fire(&f, OS64_JS_OK, "PerformanceObserver: after disconnect");
    dom_script(&f, STORAGE_ASSERT
        "assert(calls.map(c=>c.names).join('|')==='a,b|c|n,d|early,x,late|y,z|kept',calls.map(c=>c.names).join('|'));"
        "single.disconnect();m.disconnect();b.disconnect();n.disconnect();"
        /* A callback that throws is reported, and the next is called; one
         * that disconnects a later one, whose entries it took, skips it; one
         * that marks queues the next task. */
        "globalThis.errors=[];onerror=msg=>{errors.push(msg)};globalThis.heard=[];"
        "globalThis.t1=new PerformanceObserver(()=>{heard.push(1);throw Error('first')});t1.observe({type:'mark'});"
        "globalThis.t2=new PerformanceObserver(()=>{heard.push(2);t3.disconnect();performance.mark('again')});"
        "t2.observe({type:'measure'});"
        "globalThis.t3=new PerformanceObserver(()=>heard.push(3));t3.observe({type:'mark'});"
        "performance.mark('one');performance.measure('two');",
        "PerformanceObserver: callbacks that throw, disconnect and mark");
    check(observer_fire(&f, OS64_JS_EXCEPTION, "PerformanceObserver: a throwing callback's task") == 2,
          "PerformanceObserver: the mark a callback makes is a task of its own");
    dom_script(&f, STORAGE_ASSERT
        "assert(heard.join()==='1,2,1',heard.join());"
        "assert(errors.length===2&&errors[0]==='Uncaught Error: first',errors.join('|'));"
        "t1.disconnect();t2.disconnect();"
        /* An observer collected once nothing holds it: a cycle through its
         * own callback, never registered. */
        "(function(){var x=new PerformanceObserver(()=>x);})();",
        "PerformanceObserver: what each callback heard");
    check(observer_fire(&f, OS64_JS_OK, "PerformanceObserver: nothing left") == 0,
          "PerformanceObserver: nothing queued once every observer is gone");
    fixture_free(&f);
    /* A page torn down with an observer registered and entries waiting,
     * its callback holding the observer. */
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "var w=new PerformanceObserver(()=>w);w.observe({type:'mark'});performance.mark('w');"
        "var v=new PerformanceObserver(()=>v);v.observe({entryTypes:['measure']});performance.measure('v');",
        "PerformanceObserver: torn down waiting");
    fixture_free(&f);
    /* A page the host says is complete: its load is behind it, so the
     * navigation entry is queued already. */
    options.readiness = OS64_DOM_COMPLETE;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "globalThis.done=[];new PerformanceObserver(l=>done.push(l.getEntries()[0].entryType))"
        ".observe({type:'navigation',buffered:true});",
        "PerformanceObserver: a complete page's navigation entry");
    observer_fire(&f, OS64_JS_OK, "PerformanceObserver: a complete page");
    dom_script(&f, STORAGE_ASSERT "assert(done.join()==='navigation',done.join());",
               "PerformanceObserver: a complete page hands it to a buffered observe()");
    fixture_free(&f);
    options.readiness = OS64_DOM_LOADING;
    static const char *const kOperations[] = {
        "new PerformanceObserver(()=>1).observe({type:'mark'});performance.mark('m')",
        "performance.mark('a');new PerformanceObserver(()=>1).observe({type:'mark',buffered:true})",
        "new PerformanceObserver(()=>1).observe({entryTypes:['mark','measure']});performance.measure('x')",
    };
    binding_sweep("PerformanceObserver", kOperations, sizeof(kOperations) / sizeof(kOperations[0]), &options);
    static const char *const kEngine[] = {
        "var o=new PerformanceObserver(()=>1);o.observe({type:'mark'});performance.mark('m');o.takeRecords().length",
        "performance.mark('a');var o=new PerformanceObserver(()=>1);o.observe({type:'mark',buffered:true});o.disconnect()",
        "new PerformanceObserver(()=>1).observe({entryTypes:['mark','measure']});performance.mark('x');performance.measure('y')",
        "PerformanceObserver.supportedEntryTypes.length",
    };
    engine_sweep("PerformanceObserver", kEngine, sizeof(kEngine) / sizeof(kEngine[0]), &options);
}

static void dom_url_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "var u=new URL('HTTPS://Example.COM:443/a/../b?x=1&y=%41#frag');"
        "assert(u.href==='https://example.com/b?x=1&y=%41#frag',u.href);"
        "assert(u.protocol==='https:'&&u.host==='example.com'&&u.hostname==='example.com'&&u.port===''&&u.origin==='https://example.com');"
        "assert(u.pathname==='/b'&&u.search==='?x=1&y=%41'&&u.hash==='#frag'&&u.username===''&&u.password==='');"
        "assert(String(u)===u.href&&u.toString()===u.href&&u.toJSON()===u.href&&JSON.stringify({u})==='{\"u\":\"'+u.href+'\"}');"
        "assert(u instanceof URL&&Object.prototype.toString.call(u)==='[object URL]'&&URL.length===1);"
        "assert(new URL('../c?d#e','http://h.test:8080/a/b/f').href==='http://h.test:8080/a/c?d#e');"
        "assert(new URL('//cdn.test/x','https://h.test/').href==='https://cdn.test/x');"
        "assert(new URL('?q','http://h.test/p?old#f').href==='http://h.test/p?q');"
        "assert(new URL('#n','http://h.test/p?old#f').href==='http://h.test/p?old#n');"
        "assert(new URL('','http://h.test/p?old#f').href==='http://h.test/p?old');"
        "assert(new URL('http://h.test/a b?c d').href==='http://h.test/a%20b?c%20d','a space is escaped');"
        "assert(new URL('  http://h.test/\\t\\nx  ').href==='http://h.test/x','surrounding spaces and tab and newline go');"
        "assert(new URL('http://h.test/\\u00e9').pathname==='/%C3%A9');"
        "assert(new URL('\\u0000http://h.test/\\u0000x').href==='http://h.test/%00x','a NUL: trimmed at the ends, %00 within');"
        "assert(new URL('mailto:someone@example.test').href==='mailto:someone@example.test');"
        "var m=new URL('MAILTO:me');assert(m.protocol==='mailto:'&&m.pathname==='me'&&m.host===''&&m.origin==='null');"
        "assert(new URL('http://h.test','http://other.test/').href==='http://h.test/');"
        "assert(new URL('blob:https://h.test/uuid').origin==='https://h.test'&&new URL('blob:foo').origin==='null');"
        "assert(new URL('file:///tmp/x').origin==='null'&&new URL('ftp://h.test:21/').href==='ftp://h.test/');"
        "assert(new URL('ws://h.test:81/').origin==='ws://h.test:81');"
        "for(const bad of ['','relative','//h.test/x','http://','http://user@h.test/','http://[::1]/','http://h.test:99999/'])"
        "throws('TypeError',()=>new URL(bad));"
        "throws('TypeError',()=>new URL('x','not a base'));throws('TypeError',()=>new URL('x',null));"
                "throws('TypeError',()=>URL('http://h.test/'));throws('TypeError',()=>new URL());"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(URL.prototype,'href').get.call({}));"
        "assert(URL.canParse('http://h.test/')===true&&URL.canParse('nope')===false&&URL.canParse('x','http://h.test/')===true);"
        "assert(URL.parse('nope')===null&&URL.parse('x','http://h.test/a').href==='http://h.test/x');"
        "assert(URL.parse.call(null,'http://h.test/') instanceof URL);"
        "class U2 extends URL{};assert(new U2('http://h.test/') instanceof U2);"
        "assert('a'.repeat(9000).length&&URL.canParse('http://h.test/'+'a'.repeat(9000))===false,'past OS64_URL_REF_MAX');"
        /* A query its URLSearchParams grew past what a parse takes is
         * held; a setter that would need the parse leaves it as it is. */
        "var big=new URL('http://h.test/a?x=1#f');big.searchParams.append('k','a'.repeat(9000));"
        "assert(big.href.length>9000&&big.hash==='#f'&&big.search.length>9000&&big.searchParams.get('x')==='1');"
        "var held=big.href;big.pathname='/p';big.hash='g';big.host='other.test';assert(big.href===held,'unchanged');"
        "big.searchParams.delete('k');assert(big.href==='http://h.test/a?x=1#f');"
        "var small=new URL('http://h.test/a');small.pathname='a'.repeat(9000);small.hash='b'.repeat(9000);"
        "small.search='c'.repeat(9000);assert(small.href==='http://h.test/a','a setter past the limit changes nothing');",
        "url: parsing, resolving and the components");
    dom_script(&f, STORAGE_ASSERT
        "var u=new URL('http://h.test:8080/p/q?a=1#f');"
        "u.search='b=2&c=3';assert(u.href==='http://h.test:8080/p/q?b=2&c=3#f');"
        "u.search='?x y';assert(u.search==='?x%20y');u.search='#?';assert(u.search==='?%23?'&&u.hash==='#f');"
        "u.search='';assert(u.href==='http://h.test:8080/p/q#f');u.search='?';assert(u.href==='http://h.test:8080/p/q?#f');"
        "u.hash='g';assert(u.hash==='#g');u.hash='';assert(u.href==='http://h.test:8080/p/q?');"
        "u.hash='#';assert(u.href==='http://h.test:8080/p/q?#');"
        "u.pathname='a?b#c';assert(u.pathname==='/a%3Fb%23c',u.pathname);u.pathname='';assert(u.pathname==='/');"
        "u.port='9090';assert(u.port==='9090');u.port='81abc';assert(u.port==='81');u.port='abc';assert(u.port==='81');"
        "u.port='99999';assert(u.port==='81');u.port='80';assert(u.port==='','a scheme\\'s own port is no port');"
        "u.port='81';u.port='';assert(u.port===''&&u.host==='h.test');"
        "u.host='other.test:81';assert(u.host==='other.test:81');u.host='third.test';assert(u.host==='third.test:81');"
        "u.hostname='fourth.test';assert(u.host==='fourth.test:81');u.hostname='x.test:5';assert(u.hostname==='fourth.test');"
        "u.hostname='';assert(u.hostname==='fourth.test');u.host='bad host';assert(u.hostname==='fourth.test');"
        "u.protocol='https';assert(u.protocol==='https:'&&u.port==='81');u.port='443';assert(u.port==='');"
        "u.protocol='foo';assert(u.protocol==='https:');u.protocol='1x';assert(u.protocol==='https:');"
        "u.username='me';u.password='pw';assert(u.username===''&&u.password===''&&u.href.indexOf('@')<0);"
        "u.href='http://new.test/n';assert(u.href==='http://new.test/n');"
        "throws('TypeError',()=>{u.href='not an address'});assert(u.href==='http://new.test/n');"
        "var o=new URL('mailto:a');o.pathname='b';assert(o.href==='mailto:a','an opaque path is not set');"
        "var fh=new URL('file://server/share');fh.host='';assert(fh.href==='file:///share'&&fh.host==='',fh.href);"
        "var fn=new URL('file://hi/x');fn.hostname='';assert(fn.href==='file:///x'&&fn.hostname==='',fn.href);"
        "fn.hostname='there';assert(fn.href==='file://there/x');fn.host='y:123';fn.hostname='y:123';"
        "assert(fn.href==='file://there/x','a file address has no port');"
        "var sh=new URL('https://h.test/p');sh.host='';sh.hostname='';assert(sh.href==='https://h.test/p');",
        "url: the setters");
    dom_script(&f, STORAGE_ASSERT
        "var u=new URL('http://h.test/?a=1&b=2&a=3');var p=u.searchParams;"
        "assert(p===u.searchParams&&p instanceof URLSearchParams&&p.get('a')==='1'&&p.getAll('a').join()==='1,3');"
        "p.append('c','x y');assert(u.search==='?a=1&b=2&a=3&c=x+y');"
        "p.delete('a');assert(u.search==='?b=2&c=x+y');p.delete('b','nope');assert(p.has('b'));p.delete('b','2');assert(!p.has('b'));"
        "u.search='?q=%41+b';assert(p.get('q')==='A b'&&p.size===1);"
        "p.delete('q');assert(u.href==='http://h.test/','an empty list takes the query away');"
        "u.href='http://h.test/?z=1&a=2';assert(p.get('z')==='1'&&p.size===2);"
        "var q=new URLSearchParams('?a=1&a=2&b=&=c&&d');"
        "assert(q.toString()==='a=1&a=2&b=&=c&d='&&q.size===5&&q.get('d')===''&&q.get('nope')===null);"
        "assert(new URLSearchParams({x:'1',y:'2'}).toString()==='x=1&y=2');"
        "assert(new URLSearchParams([['x','1'],['y','2']]).toString()==='x=1&y=2');"
        "assert(new URLSearchParams(new URLSearchParams('a=b')).toString()==='a=b');"
        "assert(new URLSearchParams(new Map([['m','n']])).toString()==='m=n');"
        "throws('TypeError',()=>new URLSearchParams([['x']]));throws('TypeError',()=>new URLSearchParams([['x','1','2']]));"
        "throws('TypeError',()=>new URLSearchParams([5]));throws('TypeError',()=>URLSearchParams());"
        "assert(new URLSearchParams({'\\ud835x':'1','xx':'2','\\ud83dx':'3'}).toString()==='%EF%BF%BDx=3&xx=2','a key the strings repeat is replaced');"
        "var s=new URLSearchParams('a b=c d&e~*-._=%7E&\\u00e9=\\ud83d\\ude00');"
        "assert(s.toString()==='a+b=c+d&e%7E*-._=%7E&%C3%A9=%F0%9F%98%80',s.toString());"
        "assert(new URLSearchParams('%zz=%4&x=%C3').toString()==='%25zz=%254&x=%EF%BF%BD');"
        "var t=new URLSearchParams('z=1&\\ufffd=2&\\ud83d\\ude00=3&a=4&z=0');t.sort();"
        "assert([...t.keys()].join()==='a,z,z,\\ud83d\\ude00,\\ufffd'&&t.getAll('z').join()==='1,0','sorted in UTF-16 code units, stably');"
        "var many=new URLSearchParams();for(var n=3000;n>0;n--)many.append('k'+(n%1000+1000),String(n));many.sort();"
        "var order=[...many];assert(order.length===3000&&order[0][0]==='k1000'&&order[0][1]==='3000'&&order[2][1]==='1000');"
        "for(var m=1;m<order.length;m++)if(order[m-1][0]>order[m][0]||(order[m-1][0]===order[m][0]&&+order[m-1][1]<+order[m][1]))"
        "assert(false,'many pairs sorted, stably, at '+m);"
        "t.set('z','9');assert(t.getAll('z').join()==='9'&&[...t.keys()].indexOf('z')===1);t.set('new','n');assert(t.get('new')==='n');"
        "var seen=[];t.forEach(function(v,k,o){seen.push(k+'='+v+(o===t)+(this===seen))},seen);assert(seen[0]==='a=4truetrue');"
        "var it=t.entries();assert(Object.prototype.toString.call(it)==='[object URLSearchParams Iterator]');"
        "assert(it.next().value.join()==='a,4');t.append('late','1');assert([...it].pop().join()==='late,1','live');"
        "assert(t[Symbol.iterator]===t.entries&&Object.getPrototypeOf(Object.getPrototypeOf(it))===Iterator.prototype);"
        "assert([...t.values()].length===t.size);"
        "throws('TypeError',()=>t.append('a'));throws('TypeError',()=>t.get());throws('TypeError',()=>t.forEach());"
        "throws('TypeError',()=>URLSearchParams.prototype.get.call({},'a'));"
        /* WebIDL's union conversion: null is no dictionary and no object,
         * so it is the USVString "null" (the union's string step). */
        "assert(new URLSearchParams(null).toString()==='null=');"
        /* The sequence is converted whole, every inner item to a string as
         * it comes, before any pair's size is judged (the URL Standard's
         * constructor steps); a failure stops the conversion with no
         * IteratorClose (WebIDL's "create a sequence from an iterable"). */
        "var seen=[];var item=function(n){return{toString:function(){seen.push(n);return n}}};"
        "throws('TypeError',()=>new URLSearchParams([[item('a')],[item('b'),item('c')]]));"
        "assert(seen.join()==='a,b,c','every item converted before the size is judged: '+seen.join());"
        "seen=[];throws('RangeError',()=>new URLSearchParams([[item('a'),item('b'),{toString:function(){throw new RangeError('x')}}]]));"
        "var closed=false;function* gen(){try{yield ['k','v'];yield [{toString:function(){throw new RangeError('y')}},'v'];}finally{closed=true}}"
        "throws('RangeError',()=>new URLSearchParams(gen()));assert(closed===false,'no IteratorClose');"
        "assert(new URLSearchParams().toString()===''&&new URLSearchParams(undefined).size===0);",
        "url: URLSearchParams, and a URL's query live both ways");
    /* HTMLHyperlinkElementUtils (libdom/mixin.c): a link's href in a URL's
     * parts, read and set through url.c's own members. */
    dom_script(&f, STORAGE_ASSERT
        "var a=document.createElement('a');"
        "assert(a.pathname===''&&a.origin===''&&a.host===''&&a.toString()===''&&String(a)==='','no href: every part empty');"
        "a.pathname='/x';assert(!a.hasAttribute('href'),'no href: a setter changes nothing');"
        "a.href='HTTPS://Example.TEST:8443/a/../b?x=1#f';"
        "assert(a.protocol==='https:'&&a.username===''&&a.password===''&&a.host==='example.test:8443'"
        "&&a.hostname==='example.test'&&a.port==='8443'&&a.pathname==='/b'&&a.search==='?x=1'&&a.hash==='#f'"
        "&&a.origin==='https://example.test:8443','the parts');"
        "assert(a.toString()===a.href&&String(a)===a.href&&''+a===a.href,'toString is the href');"
        "a.pathname='c d';assert(a.getAttribute('href')==='https://example.test:8443/c%20d?x=1#f',a.getAttribute('href'));"
        "a.search='q=2';a.hash='';a.port='443';assert(a.href==='https://example.test/c%20d?q=2',a.href);"
        "a.username='u';assert(a.href==='https://example.test/c%20d?q=2','a username refused as a URL\\'s is');"
        "a.host='other.test:81';a.hostname='third.test';a.protocol='http';"
        "assert(a.href==='http://third.test:81/c%20d?q=2',a.href);"
        "a.protocol='mailto';assert(a.protocol==='http:','a special scheme stays special');"
        "var base=document.createElement('base');base.setAttribute('href','http://base.test/dir/');document.head.appendChild(base);"
        "var r=document.createElement('a');r.setAttribute('href','rel/x?y');"
        "assert(r.pathname==='/dir/rel/x'&&r.search==='?y'&&r.origin==='http://base.test','resolved against the base: '+r.pathname);"
        "r.pathname='/z';assert(r.getAttribute('href')==='http://base.test/z?y','a setter writes the address whole');base.remove();"
        "var bad=document.createElement('a');bad.setAttribute('href','http://');"
        "assert(bad.pathname===''&&bad.host===''&&bad.toString()==='http://','an href that does not parse: parts empty, toString as written');"
        "bad.hash='x';assert(bad.getAttribute('href')==='http://','and no setter changes it');"
        "var m=document.createElement('a');m.href='mailto:me@x.test';"
        "assert(m.protocol==='mailto:'&&m.pathname==='me@x.test'&&m.host===''&&m.origin==='null','an opaque path');"
        "var ar=document.createElement('area');ar.href='http://h.test/p#z';ar.hash='y';"
        "assert(ar.pathname==='/p'&&ar.getAttribute('href')==='http://h.test/p#y'&&ar.toString()===ar.href,'an area too');"
        "var d=Object.getOwnPropertyDescriptor(HTMLAnchorElement.prototype,'origin');assert(d.get&&!d.set,'origin is read-only');"
        "assert(Object.getOwnPropertyDescriptor(HTMLAreaElement.prototype,'pathname').set,'pathname is not');"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(HTMLAnchorElement.prototype,'pathname').get.call(document.createTextNode('t')));"
        "var sheet=document.createElement('link');sheet.setAttribute('href','http://h.test/s.css');"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(HTMLAnchorElement.prototype,'pathname').set.call(sheet,'/o.css'));"
        "assert(sheet.getAttribute('href')==='http://h.test/s.css','a link\\'s href is no hyperlink\\'s');"
        "var rl=Object.getOwnPropertyDescriptor(HTMLAnchorElement.prototype,'relList').get.call(document.createElement('div'));"
        "assert(rl.supports('noopener')===false,'a relList made for another element supports nothing');"
        /* the url is null: protocol is ':' */
        "assert(document.createElement('a').protocol===':'&&bad.protocol===':'&&document.createElement('area').protocol===':','a null url\\'s protocol');"
        /* the argument is converted before the address is read: its
         * toString may set the very address the setter is setting */
        "var u=new URL('http://a.test/');u.pathname={toString(){u.href='http://b.test/';return '/x'}};"
        "assert(u.href==='http://b.test/x','a URL\\'s setter reads its address after the conversion: '+u.href);"
        "u.href={toString(){u.search='q';return 'http://c.test/'}};assert(u.href==='http://c.test/',u.href);"
        "u.host={toString(){u.href='http://d.test/p';return 'e.test'}};assert(u.href==='http://e.test/p',u.href);"
        "var re=document.createElement('a');re.href='http://x.test/';"
        "re.pathname={toString(){re.href='http://y.test/';return '/p'}};"
        "assert(re.getAttribute('href')==='http://y.test/p','and a link\\'s: '+re.getAttribute('href'));"
        "re.hash={toString(){re.removeAttribute('href');return 'h'}};assert(!re.hasAttribute('href'),'a url made null by the conversion: nothing set');",
        "url: a link's address in parts");
    fixture_free(&f);
    static const char *const kOperations[] = {
        "new URL('http://h.test/p?a=1')", "new URL('x','http://h.test/a/')",
        "var u=new URL('http://h.test/');u.search='a=1'", "URL.canParse('http://h.test/')",
        "new URLSearchParams('a=1&b=2').toString()", "new URLSearchParams({a:'1'}).get('a')",
    };
    binding_sweep("URL", kOperations, sizeof(kOperations) / sizeof(kOperations[0]), NULL);
    static const char *const kEngine[] = {
        "var u=new URL('http://h.test/p?a=1&b=2#f');u.searchParams.append('c','3');u.hash='g';u.href",
        "var p=new URLSearchParams([['a','1'],['b','2']]);p.sort();[...p.entries()].join()",
        "var p=new URLSearchParams({x:'1'});p.forEach(function(){});p.set('x','2');p.toString()",
        "URL.parse('x','http://h.test/').origin",
    };
    engine_sweep("URL", kEngine, sizeof(kEngine) / sizeof(kEngine[0]), NULL);
    dom_private_container_cases();
    dom_url_record_work_cases();
}

/* WHAT THE PAGE CAN REACH THROUGH THE PROTOTYPES (Array.prototype and
 * Object.prototype with an index's setter on them): no private container
 * of the binding's is ever handed to page code, so a setter that keeps its
 * `this` keeps nothing of the binding's; and every Array the slice answers
 * DEFINES its elements (WebIDL's CreateArrayFromList), so a setter there
 * swallows none of them. */
static void dom_private_container_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "var caught=0,leaked=null;"
        "for(const index of ['0','1','2']){"
        "Object.defineProperty(Array.prototype,index,{set:function(v){caught++;leaked=this},configurable:true});"
        "Object.defineProperty(Object.prototype,index,{set:function(v){caught++;leaked=this},configurable:true});}"
        "performance.mark('m');performance.mark('n');performance.measure('x','m','n');"
        "performance.clearMarks('n');performance.mark('o');"
        "var all=performance.getEntries(),marks=performance.getEntriesByType('mark'),named=performance.getEntriesByName('m');"
        "var p=new URLSearchParams('a=1&a=2&b=3');var got=p.getAll('a'),pairs=[...p],keys=[...p.keys()];"
        "for(const index of ['0','1','2']){delete Array.prototype[index];delete Object.prototype[index];}"
        "assert(caught===0&&leaked===null,'no setter ran: '+caught);"
        "assert(all.length===4&&all[0].entryType==='navigation'&&all[1].name==='m','getEntries defines its elements');"
        "assert(marks.length===2&&marks[0].name==='m'&&marks[1].name==='o'&&named[0].name==='m');"
        "assert(got.length===2&&got[0]==='1'&&got[1]==='2','getAll defines its elements');"
        "assert(pairs[0][0]==='a'&&pairs[0][1]==='1'&&pairs[2][0]==='b','an entry pair defines its elements');",
        "prototypes: no private container leaks, no answered element is swallowed");
    fixture_free(&f);
}

/* A record whose keys all hold U+FFFD (each a lone surrogate) is converted
 * with a lookup per key, counted in probes and held to a bound, never
 * timed; and keys that become one USVString are one pair, in the first
 * one's place, with the last one's value. */
static void dom_url_record_work_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "var r=new URLSearchParams({'a\\ud800':'1','b':'2','a\\udc00':'3'});"
        "assert(r.toString()==='a%EF%BF%BD=3&b=2',r.toString());",
        "url: record keys that become one string are one pair");
    uint64_t before = d_url_record_probes();
    dom_script(&f, STORAGE_ASSERT
        "var o={};for(var i=0;i<20000;i++)o['\\ud800'+i]=i;"
        "assert(new URLSearchParams(o).size===20000);",
        "url: a record of 20,000 keys holding U+FFFD");
    uint64_t probes = d_url_record_probes() - before;
    check(probes > 0 && probes < 16 * (uint64_t)20000, "url: and its keys' lookups are linear in the record");
    fixture_free(&f);
}
