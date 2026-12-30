/* Web Animations (webanimation.c; WEB_ANIMATIONS.md): the Animation's
 * state machine, its promises and events through the update step, the
 * effects libflow is handed, and an animation nothing holds going with
 * the garbage. The values libflow draws from those effects are proved by
 * tools/test_libflow_script.inc. */

static const os64_html_node_t *wa_by_id(const os64_html_node_t *node, const char *id)
{
    for (; node != NULL; node = node->next) {
        const os64_html_attr_t *attr = node->kind == OS64_HTML_ELEMENT ? os64_html_attr(node, "id") : NULL;
        if (attr != NULL && strcmp(attr->value, id) == 0) return node;
        const os64_html_node_t *inside = wa_by_id(node->first_child, id);
        if (inside != NULL) return inside;
    }
    return NULL;
}

static bool wa_step(DomFixture *f, const char *what)
{
    os64_js_outcome_t out;
    bool ran = os64_dom_web_animations_update(f->binding, p2b_ms, OS64_DOM_FRAME_NOW, &out);
    check(ran && out.status == OS64_JS_OK, what);
    return ran;
}

/* The sign-in page's key (WEB_ANIMATIONS.md § 1): animate, pause at once,
 * seek to 440 — the pause completes with the seek, and the effect libflow
 * reads holds there with both keyframes' easing. */
static void wa_x_key(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    p2b_script(&f,
        "const d=document.getElementById('box');"
        "assert(typeof d.animate==='function'&&d.animate.length===1);"
        "for(const n of ['KeyframeEffect','DocumentTimeline','AnimationTimeline','AnimationEffect'])"
        "throws('TypeError',()=>new globalThis[n]());"
        "const idle=new Animation();"
        "assert(idle.playState==='idle'&&idle.effect===null&&idle.timeline===document.timeline,"
        "'new Animation(): '+idle.playState+' '+idle.effect);"
        "const a=d.animate({color:['#62df76','#31a6fd'],transform:['rotate(0deg)','rotate(165deg)'],"
        "easing:'cubic-bezier(0.23,-0.07,0.53,0.55)'},4096);"
        "assert(a instanceof Animation&&a instanceof EventTarget);"
        "assert(a.playState==='running'&&a.pending&&a.currentTime===0&&a.startTime===null,"
        "a.playState+' '+a.pending+' '+a.currentTime+' '+a.startTime);"
        "a.pause();assert(a.playState==='paused'&&a.pending);"
        "a.currentTime=440;"
        "assert(a.playState==='paused'&&!a.pending&&a.currentTime===440,a.playState+' '+a.pending+' '+a.currentTime);"
        "assert(a.effect instanceof KeyframeEffect&&a.effect.target===d&&a.effect===a.effect);"
        "assert(a.timeline===document.timeline&&document.timeline instanceof DocumentTimeline&&"
        "document.timeline instanceof AnimationTimeline);"
        "assert(a.id===''&&a.replaceState==='active'&&a.playbackRate===1);"
        "assert(d.getAnimations().length===1&&d.getAnimations()[0]===a&&document.getAnimations()[0]===a);"
        "assert(document.getElementById('one').getAnimations().length===0);"
        "assert(d.getAnimations({subtree:true}).length===1);"
        "globalThis.keep=a;",
        "web animations: the sign-in key's pause-and-seek");
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    const struct garb_effect *const *fx = NULL;
    int32_t n = os64_dom_script_effects(f.binding, box, &fx);
    check(n == 1 && fx != NULL, "web animations: the box has one script effect");
    if (n == 1) {
        const garb_effect_t *e = fx[0];
        check(e->held && e->hold_ms == 440 && e->rate == 1, "web animations: the effect holds at 440");
        check(e->timing.duration_ms == 4096 && e->timing.iterations == 1 && e->timing.fill == GARB_FILL_NONE,
              "web animations: the effect's timing");
        check(e->nframes == 2 && e->frames[0].offset == 0 && e->frames[1].offset == 1,
              "web animations: two keyframes spaced 0 and 1");
        check(e->nframes == 2 && e->frames[0].has_easing && e->frames[0].easing.kind == GARB_EASE_CUBIC &&
              e->frames[0].easing.p[1] == -0.07 && e->frames[0].nsets == 2,
              "web animations: the keyframe's easing and its two longhands");
    }
    const os64_html_node_t *one = wa_by_id(f.document->document, "one");
    check(os64_dom_script_effects(f.binding, one, &fx) == 0 && fx == NULL,
          "web animations: an element no animation targets has none");
    p2b_script(&f,
        "const one=document.getElementById('one');"
        "one.animate({opacity:[0,0.5,1],easing:['ease-in','steps(2)']},10);one.animate({opacity:'0.5'},10);"
        "one.animate([{opacity:'calc(1',transform:'scale(2)'}],10);"
        "one.animate({opacity:[0,1,0,1],offset:[null,null,0.2]},10);one.animate([null,{opacity:1}],10);"
        "one.animate({opacity:[0,1,0,1,0],offset:[0,0.05]},10);one.animate([{opacity:'0\\u0000color:red'}],10);"
        "one.animate([{borderTop:'10px solid red',borderWidth:'1px',borderRightWidth:'5px'}],10);",
        "web animations: an easing list and a lone value");
    n = os64_dom_script_effects(f.binding, one, &fx);
    check(n == 8 && fx[0]->nframes == 3 && fx[0]->frames[0].easing.kind == GARB_EASE_CUBIC &&
          fx[0]->frames[1].easing.kind == GARB_EASE_STEPS && fx[0]->frames[2].easing.kind == GARB_EASE_CUBIC &&
          fx[0]->frames[1].offset == 0.5,
          "web animations: an easing list repeats over the keyframes, spaced evenly");
    check(n == 8 && fx[1]->nframes == 1 && fx[1]->frames[0].offset == 1,
          "web animations: a lone value is the keyframe at 1");
    /* Joined to its neighbour, `calc(1` would hold the `;` after it and
     * swallow the transform; read alone it closes at its end, as CSS does. */
    check(n == 8 && fx[2]->nframes == 1 && fx[2]->frames[0].nsets == 2,
          "web animations: an unclosed value takes no other with it");
    check(n == 8 && fx[3]->nframes == 4 && fx[3]->frames[1].offset == 0.1 && fx[3]->frames[2].offset == 0.2 &&
          fx[3]->frames[3].offset == 1,
          "web animations: an even placing is no offset: the missing ones are spaced round the given");
    check(n == 8 && fx[4]->nframes == 2 && fx[4]->frames[0].nsets == 0 && fx[4]->frames[0].offset == 0,
          "web animations: a null keyframe is an empty one");
    check(n == 8 && fx[5]->nframes == 5 && fabs(fx[5]->frames[2].offset - (0.05 + 0.95 / 3)) < 1e-9 &&
          fx[5]->frames[4].offset == 1,
          "web animations: the offsets left out are spaced from the given, not placed evenly");
    check(n == 8 && fx[6]->nframes == 1 && fx[6]->frames[0].nsets == 0,
          "web animations: a value holding a NUL is dropped whole, and declares nothing after it");
    double widths[4] = {-1, -1, -1, -1};
    for (int32_t i = 0; n == 8 && i < fx[7]->frames[0].nsets; i++) {
        const garb_set_t *set = &fx[7]->frames[0].sets[i];
        if (set->prop >= GARB_BORDER_TOP_WIDTH && set->prop <= GARB_BORDER_LEFT_WIDTH)
            widths[set->prop - GARB_BORDER_TOP_WIDTH] = set->value.number;
    }
    check(n == 8 && widths[0] == 10 && widths[1] == 5 && widths[2] == 1 && widths[3] == 1,
          "web animations: of a keyframe's declarations, the one setting fewer longhands wins each");
    fixture_free(&f);
}

/* A running animation through the update step: the pending play's task,
 * the timeline's time, finishing, and the order its promise and event come
 * in. */
static void wa_running(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX, "web animations: nothing to step");
    p2b_script(&f,
        "globalThis.log=[];const e=document.getElementById('one');"
        "globalThis.b=e.animate([{opacity:0},{opacity:1}],{duration:1000,fill:'forwards'});"
        "b.ready.then(x=>log.push('ready:'+(x===b)));b.finished.then(x=>log.push('finished:'+(x===b)));"
        "b.onfinish=ev=>log.push('finish:'+ev.currentTime+':'+ev.timelineTime+':'+"
        "(ev instanceof AnimationPlaybackEvent)+':'+(ev.target===b));"
        "globalThis.f=document.getElementById('two').animate({opacity:[0,1]},500);",
        "web animations: two animations made");
    check(os64_dom_web_animations_next(f.binding) == 0, "web animations: the first step is due at once");
    wa_step(&f, "web animations: the first step");
    p2b_script(&f,
        "assert(log.join()==='ready:true',log.join());"
        "assert(!b.pending&&b.startTime===0&&b.currentTime===0&&document.timeline.currentTime===0,"
        "b.startTime+' '+b.currentTime+' '+document.timeline.currentTime);",
        "web animations: the pending play ran at the step");
    check(os64_dom_web_animations_next(f.binding) == 1000,
          "web animations: the next step is due from the last, for the host's next frame");
    const struct garb_effect *const *fx = NULL;
    check(os64_dom_script_effects(f.binding, wa_by_id(f.document->document, "one"), &fx) == 1 && !fx[0]->held &&
          fx[0]->start_ms == 1000 && fx[0]->rate == 1,
          "web animations: a running effect starts on the face's clock");
    p2b_advance(100);
    uint64_t version = os64_html_version(f.document);
    wa_step(&f, "web animations: a quiet step");
    check(os64_html_version(f.document) == version,
          "web animations: a step that only watched running animations lays nothing out again");
    p2b_advance(400);
    wa_step(&f, "web animations: a running step");
    p2b_script(&f,
        "assert(b.currentTime===500&&b.playState==='running',b.currentTime+' '+b.playState);"
        "assert(f.playState==='finished'&&f.currentTime===500,f.playState+' '+f.currentTime);"
        "assert(document.getElementById('two').getAnimations().length===0);"
        "assert(document.getAnimations().length===1);",
        "web animations: time moved with the timeline");
    p2b_advance(600);
    wa_step(&f, "web animations: the finishing step");
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX,
          "web animations: nothing running, nothing to step");
    p2b_script(&f,
        "assert(log.join()==='ready:true,finished:true,finish:1000:1100:true:true',log.join());"
        "assert(b.playState==='finished'&&b.currentTime===1000);"
        "assert(document.getElementById('one').getAnimations()[0]===b);",
        "web animations: finished, its promise before its event, and still in effect");
    /* Playing a finished animation rewinds it; reverse plays it back. */
    p2b_script(&f,
        "b.play();assert(b.pending&&b.currentTime===0,b.currentTime);"
        "b.reverse();assert(b.pending&&b.playbackRate===1&&b.currentTime===1000,b.currentTime);",
        "web animations: play rewinds, reverse from the start seeks to the end");
    p2b_advance(20);
    wa_step(&f, "web animations: reversed");
    p2b_script(&f,
        "assert(b.playbackRate===-1&&!b.pending&&b.playState==='running'&&b.currentTime===1000,"
        "b.playbackRate+' '+b.pending+' '+b.playState+' '+b.currentTime);",
        "web animations: the rate applied with the play task");
    p2b_advance(300);
    wa_step(&f, "web animations: running backwards");
    p2b_script(&f, "assert(b.currentTime===700,b.currentTime);", "web animations: backwards in time");
    p2b_script(&f, "b.finish();assert(Object.is(b.currentTime,0)&&b.playState==='finished',String(b.currentTime));",
               "web animations: finished backwards at 0, not -0");
    /* A finished animation turned round by its rate plays back, and a
     * pause of a paused one is nothing. */
    p2b_script(&f,
        "globalThis.u=document.getElementById('two').animate(null,1000);u.finish();u.updatePlaybackRate(-1);"
        "assert(u.playState==='running'&&u.currentTime===1000,u.playState+' '+u.currentTime);"
        "globalThis.q=document.getElementById('two').animate(null,1000);q.pause();",
        "web animations: a finished one reversed by its rate");
    p2b_advance(100);
    wa_step(&f, "web animations: playing back");
    p2b_script(&f,
        "assert(u.currentTime===900&&u.playState==='running',u.currentTime+' '+u.playState);"
        "const r=q.ready;assert(!q.pending);q.pause();assert(!q.pending&&q.ready===r,'pausing a paused one');",
        "web animations: it plays back from its end; pause of a paused one");
    /* Finish events in the order the ends were reached, not made. */
    p2b_script(&f,
        "globalThis.order=[];const two=document.getElementById('two');"
        "globalThis.A=two.animate(null,100000);globalThis.B=two.animate(null,100000);"
        "A.onfinish=()=>order.push('A');B.onfinish=()=>order.push('B');"
        "const z=two.animate(null,{duration:1000,delay:1000});z.playbackRate=0;"
        "assert(two.getAnimations().indexOf(z)<0,'a rate of 0 never reaches its active phase');",
        "web animations: two to finish");
    p2b_advance(20);
    wa_step(&f, "web animations: the two started");
    p2b_script(&f, "A.currentTime=99998;B.currentTime=99999;", "web animations: B's end comes first");
    p2b_advance(20);
    wa_step(&f, "web animations: both finish in one step");
    p2b_script(&f, "assert(order.join()==='B,A',order.join())", "web animations: sorted by when each ended");
    fixture_free(&f);
}

static void wa_procedures(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    p2b_script(&f,
        "globalThis.clog=[];const two=document.getElementById('two');"
        "const c=two.animate({opacity:[0,1]},1000);"
        "c.ready.then(()=>clog.push('ready'),e=>clog.push('ready:'+e.name));c.finished.catch(e=>clog.push(e.name));"
        "c.oncancel=e=>clog.push('cancel:'+e.currentTime);"
        "c.finished.then=null;c.ready.then=function(){globalThis.reentered=true};"
        "c.cancel();assert(c.playState==='idle'&&c.currentTime===null&&c.startTime===null&&!c.pending);"
        "assert(!globalThis.reentered,'cancel runs no then of the page');"
        "assert(two.getAnimations().length===0);"
        "c.cancel();",
        "web animations: cancel");
    const os64_html_node_t *two = wa_by_id(f.document->document, "two");
    const struct garb_effect *const *fx = NULL;
    check(os64_dom_script_effects(f.binding, two, &fx) == 0, "web animations: an idle animation has no effect");
    p2b_script(&f, "globalThis.beside=document.getElementById('box').animate({opacity:[0,1]},1000);",
               "web animations: one running beside the idle one");
    check(os64_dom_script_effects(f.binding, two, &fx) == 0 &&
          os64_dom_script_effects(f.binding, wa_by_id(f.document->document, "box"), &fx) == 1,
          "web animations: beside a running one, still none for the idle one");
    wa_step(&f, "web animations: the cancel step");
    p2b_script(&f, "assert(clog.join()==='ready:AbortError,AbortError,cancel:null',clog.join());",
               "web animations: cancel rejects both pending promises, fires once");
    p2b_script(&f,
        "const box=document.getElementById('box');"
        "const g=box.animate({opacity:[0,1]},200);globalThis.glog=[];g.finished.then(()=>glog.push('done'));"
        "g.finish();assert(g.playState==='finished'&&g.currentTime===200&&!g.pending);"
        "const r=box.animate({opacity:[0,1]},{duration:100,iterations:Infinity});"
        "throws('InvalidStateError',()=>r.reverse());assert(r.playbackRate===1);"
        "throws('InvalidStateError',()=>r.finish());"
        "const p=box.animate({opacity:[0,1]},1000);"
        "p.updatePlaybackRate(0.5);assert(p.playbackRate===1&&p.pending);"
        "globalThis.p=p;"
        "const z=box.animate({opacity:[0,1]},1000);z.playbackRate=0;"
        "throws('InvalidStateError',()=>z.finish());"
        "const q=box.animate({opacity:[0,1]},{duration:1000,delay:100,endDelay:50,id:'q'});"
        "assert(q.id==='q');q.id=7;assert(q.id==='7');"
        "q.currentTime=600;assert(q.currentTime===600);"
        "throws('TypeError',()=>{q.currentTime=null});throws('TypeError',()=>{q.currentTime=NaN});"
        "q.startTime=null;"
        "const ev=new AnimationPlaybackEvent('finish',{currentTime:5,timelineTime:null});"
        "assert(ev.type==='finish'&&ev.currentTime===5&&ev.timelineTime===null&&ev instanceof Event);"
        "const bare=new AnimationPlaybackEvent('cancel');assert(bare.currentTime===null&&bare.timelineTime===null);",
        "web animations: finish, reverse, rates, seeks and the event's constructor");
    p2b_script(&f,
        "const box=document.getElementById('box');"
        /* finish() resolves the finished promise there and then */
        "globalThis.s1=box.animate({opacity:[0,1]},100);globalThis.syncOrder=[];let res=false;s1.finish();"
        "s1.finished.then(()=>{res=true});Promise.resolve().then(()=>syncOrder.push(res));"
        /* a finish seeked away before it is heard is not heard */
        "globalThis.s2=box.animate({opacity:[0,1]},100);globalThis.s2fired=false;"
        "s2.finished.then(()=>{s2fired=true});s2.onfinish=()=>{s2fired=true};s2.currentTime=100;s2.currentTime=50;"
        /* falling out of finished makes a new finished promise */
        "const s3=box.animate({opacity:[0,1]},100);s3.finish();const f3=s3.finished;s3.currentTime=0;"
        "assert(s3.finished!==f3,'a new finished promise');"
        /* a seek past the end, then a rate: the time it was set to stays */
        "globalThis.s4=box.animate({opacity:[0,1]},100);s4.currentTime=150;",
        "web animations: finishing, and falling out of it");
    p2b_advance(20);
    wa_step(&f, "web animations: the rate step");
    p2b_script(&f,
        "assert(syncOrder[0]===true,'finish() resolves at once');assert(!s2fired,'no finish for one seeked away');"
        "s4.playbackRate=2;assert(s4.currentTime===150&&s4.playState==='finished',s4.currentTime+' '+s4.playState);",
        "web animations: what finishing promised");
    p2b_script(&f, "assert(glog.join()==='done'&&p.playbackRate===0.5&&!p.pending,glog.join()+' '+p.playbackRate);",
               "web animations: a finished promise resolved, a pending rate applied");
    p2b_script(&f,
        "const box=document.getElementById('box');"
        "throws('TypeError',()=>box.animate([{offset:0.6,opacity:0},{offset:0.2,opacity:1}],1000));"
        "throws('TypeError',()=>box.animate([{offset:2,opacity:0}],1000));"
        "throws('TypeError',()=>box.animate({opacity:[0,1]},-1));"
        "throws('TypeError',()=>box.animate({opacity:[0,1]},{duration:'long'}));"
        "throws('TypeError',()=>box.animate({opacity:[0,1]},{iterations:-1}));"
        "throws('TypeError',()=>box.animate({opacity:[0,1]},{easing:'bogus'}));"
        "throws('TypeError',()=>box.animate({opacity:[0,1]},{fill:'sideways'}));"
        "throws('TypeError',()=>box.animate({opacity:[0,1],easing:'bogus'},10));"
        "throws('NotSupportedError',()=>box.animate({opacity:[0,1]},{pseudoElement:'::before'}));"
        "for(const p of ['','before',':abc','::abc','::marker()',':marker'])"
        "throws('SyntaxError',()=>box.animate(null,{pseudoElement:p}));"
        "for(const e of ['','7','inherit','initial','ease-in-out, ease-out','cubic-bezier(1.1, 0, 1, 1)',"
        "'cubic-bezier(0, 0, -0.1, 1)','steps(-1, start)','function (x){return x}']){"
        "throws('TypeError',()=>box.animate({easing:e},10));throws('TypeError',()=>box.animate({easing:['linear',e]},10));"
        "throws('TypeError',()=>box.animate([{opacity:0,easing:e}],10));throws('TypeError',()=>box.animate(null,{easing:e}))}"
        "const listed=box.animate({opacity:[0,0.5,1],easing:['ease-in','steps(2)']},10);assert(listed.playState==='running');"
        "throws('TypeError',()=>box.animate([{opacity:0,composite:'plus'}],10));"
        "throws('TypeError',()=>box.animate({opacity:[0,1],composite:['add','plus']},10));"
        "throws('TypeError',()=>box.animate(null,{composite:'auto'}));"
        "throws('TypeError',()=>box.animate(null,{iterationComposite:'add'}));"
        "box.animate([{opacity:0,composite:'auto'},{opacity:1,composite:'add'}],{composite:'add',iterationComposite:'accumulate'});"
        "throws('TypeError',()=>Element.prototype.animate.call(document,{},1));"
        "const empty=box.animate(null,10);assert(empty.playState==='running');"
        "const odd=box.animate({notAProperty:[1,2],opacity:['0.5']},10);assert(odd.effect.target===box);"
        "const seen=[],o={};for(const k of ['id','pseudoElement','iterations','iterationStart','fill','endDelay',"
        "'easing','duration','direction','delay'])Object.defineProperty(o,k,{get(){seen.push(k)}});"
        "const kf={get opacity(){seen.push('keyframes');return [0,1]}};box.animate(kf,{get duration(){seen.push('options');return 1}});"
        "assert(seen.join()==='options,keyframes',seen.join());seen.length=0;"
        "box.animate([{get width(){seen.push('width')},get color(){seen.push('color')},get offset(){seen.push('offset')},"
        "get easing(){seen.push('easing')},get composite(){seen.push('composite')}}],1);"
        "box.animate({get width(){seen.push('w')},get offset(){seen.push('o')},get color(){seen.push('c')}},1);"
        "assert(seen.join()==='composite,easing,offset,color,width,o,c,w',seen.join());seen.length=0;"
        "box.animate([{get marginTop(){seen.push('marginTop')},get opacity(){seen.push('opacity')},"
        "get margin(){seen.push('margin')}}],1);"
        "assert(seen.join()==='margin,marginTop,opacity',seen.join());seen.length=0;"
        /* a non-animatable property's name is never read, nor `float`,
         * which names no property here (cssFloat does): in both forms,
         * and in a setKeyframes */
        "box.animate([{get transition(){seen.push('transition')},get transitionDuration(){seen.push('td')},"
        "get animation(){seen.push('animation')},get animationName(){seen.push('an')},"
        "get willChange(){seen.push('wc')},get float(){seen.push('float')},get cssFloat(){seen.push('cssFloat')}}],1);"
        "box.animate({get transitionProperty(){seen.push('tp')},get animationDelay(){seen.push('ad')},"
        "get willChange(){seen.push('wc')},get cssFloat(){seen.push('cf')}},1);"
        "new KeyframeEffect(null,[{opacity:0}]).setKeyframes([{get transitionDelay(){seen.push('sk')},"
        "get transitionBehavior(){seen.push('sk')}}]);"
        "assert(seen.join()==='cssFloat,cf',seen.join());seen.length=0;"
        /* the page's own members are never read, a symbol among them */
        "box.animate([{opacity:0,metadata:Symbol(),get data(){seen.push('data')}},{opacity:1}],1);"
        "box.animate({opacity:[0,1],note:Symbol(),get extra(){seen.push('extra');return [1,2,3]}},1);"
        "assert(seen.length===0,seen.join());"
        "box.animate(null,o);assert(seen.join()==='delay,direction,duration,easing,endDelay,fill,iterationStart,"
        "iterations,pseudoElement,id',seen.join());",
        "web animations: refused arguments");
    fixture_free(&f);
}

/* An animation nothing holds is let go once it can change nothing more,
 * and its keyframes outlive it until the host releases their generation. */
static void wa_collection(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    const struct garb_effect *const *fx = NULL;
    p2b_script(&f, "document.getElementById('box').animate({opacity:[0,1]},100);",
               "web animations: an animation nobody keeps");
    check(os64_dom_script_effects(f.binding, box, &fx) == 1, "web animations: it is drawn while it runs");
    uint64_t generation = os64_dom_effects_mark(f.binding);
    wa_step(&f, "web animations: started");
    os64_js_outcome_t gc;
    JS_RunGC(JS_GetRuntime(os64_js_context(f.runtime, OS64_JS_ABI_ID, &gc)));
    check(os64_dom_script_effects(f.binding, box, &fx) == 1, "web animations: the binding keeps it running");
    p2b_advance(200);
    wa_step(&f, "web animations: finished");
    size_t before = os64_dom_bytes(f.binding);
    JS_RunGC(JS_GetRuntime(os64_js_context(f.runtime, OS64_JS_ABI_ID, &gc)));
    check(os64_dom_script_effects(f.binding, box, &fx) == 0, "web animations: collected once it is done");
    check(os64_dom_bytes(f.binding) <= before, "web animations: collecting frees nothing a tree may read");
    size_t buried = os64_dom_bytes(f.binding);
    os64_dom_effects_release(f.binding, generation);
    check(os64_dom_bytes(f.binding) == buried, "web animations: a tree as old as its death still holds it");
    os64_dom_effects_release(f.binding, os64_dom_effects_mark(f.binding));
    check(os64_dom_bytes(f.binding) < buried, "web animations: released with the last tree that could read it");
    /* One nobody keeps, reversed into its delay, where it is not relevant:
     * still running to its finish, still held, and its listener hears it. */
    p2b_script(&f,
        "(function(){var r=document.getElementById('box').animate({opacity:[0,1]},{duration:1000,delay:50});"
        "r.onfinish=function(){globalThis.rfin=String(r.currentTime)};"
        "r.ready.then(function(){r.currentTime=100;r.reverse()})})()",
        "web animations: reversed into its delay, unreferenced");
    for (int i = 0; i < 8; i++) {
        p2b_advance(i == 0 ? 20 : 60);
        /* Due while it runs; none once it has finished. */
        if (os64_dom_web_animations_next(f.binding) <= p2b_ms)
            wa_step(&f, "web animations: a step of the reversed one");
        JS_RunGC(JS_GetRuntime(os64_js_context(f.runtime, OS64_JS_ABI_ID, &gc)));
    }
    p2b_script(&f, "assert(globalThis.rfin==='0',String(globalThis.rfin))",
               "web animations: it finished at 0, heard through a collection");
    /* One a script holds at teardown, mid-run, is cut loose by the drain. */
    p2b_script(&f, "globalThis.held=document.getElementById('box').animate({opacity:[0,1]},100000);",
               "web animations: held at teardown");
    fixture_free(&f);
}

/* A frame callback reads the timeline at its own timestamp, nothing
 * stepping meanwhile (HTML gives both one time). */
static void wa_frame_time(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    p2b_script(&f,
        "const a=document.getElementById('box').animate(null,10);a.pause();a.currentTime=5;"
        "globalThis.early=document.timeline.currentTime;globalThis.tl='none';"
        "requestAnimationFrame(t=>{tl=document.timeline.currentTime===t&&t>early?'same':t+' '+document.timeline.currentTime})",
        "web animations: a frame callback asked for");
    p2b_advance(50);
    os64_js_outcome_t out;
    check(os64_dom_animation_fire(f.binding, p2b_ms, p2b_us - 7000, &out) && out.status == OS64_JS_OK,
          "web animations: the frame callback runs");
    p2b_script(&f, "assert(tl==='same',String(tl));assert(performance.now()-document.timeline.currentTime===7)",
               "web animations: the timeline's time is the frame's, the host's instant");
    fixture_free(&f);
}

/* KeyframeEffect as an object of its own (slice B): made, copied,
 * read back as the page gave it, its timing updated all or nothing, moved
 * between animations, and its target and keyframes changed under the
 * layouts. */
static void wa_effects(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    const os64_html_node_t *one = wa_by_id(f.document->document, "one");
    const struct garb_effect *const *fx = NULL;
    p2b_script(&f,
        "const d=document.getElementById('box'),one=document.getElementById('one');"
        "const e=new KeyframeEffect(d,[{opacity:0,easing:'ease-in',composite:'add'},{opacity:0.5,offset:0.4},"
        "{opacity:1,backgroundColor:'red',cssFloat:'left'}],{duration:1000,fill:'forwards',easing:'steps(2, start)'});"
        "assert(e instanceof KeyframeEffect&&e instanceof AnimationEffect&&e.target===d&&KeyframeEffect.length===1);"
        "const k=e.getKeyframes();"
        "assert(k.length===3&&k[0].offset===null&&k[0].computedOffset===0&&k[0].easing==='ease-in'&&"
        "k[0].composite==='add'&&k[0].opacity==='0',JSON.stringify(k[0]));"
        "assert(k[1].offset===0.4&&k[1].computedOffset===0.4&&k[1].easing==='linear'&&k[1].composite==='auto',"
        "JSON.stringify(k[1]));"
        "assert(k[2].offset===null&&k[2].computedOffset===1&&k[2].backgroundColor==='red'&&k[2].cssFloat==='left',"
        "JSON.stringify(k[2]));"
        "const t=e.getTiming();"
        "assert(t.duration===1000&&t.fill==='forwards'&&t.easing==='steps(2, start)'&&t.delay===0&&"
        "t.iterations===1&&t.direction==='normal'&&t.endDelay===0&&t.iterationStart===0,JSON.stringify(t));"
        "const plain=new KeyframeEffect(null,null);"
        "assert(new KeyframeEffect(null,null,500).getTiming().duration===500,'a number is the duration');"
        "const dt=plain.getTiming();assert(dt.fill==='auto'&&dt.duration==='auto'&&dt.easing==='linear',JSON.stringify(dt));"
        "const ct=plain.getComputedTiming();"
        "assert(ct.fill==='none'&&ct.duration===0&&ct.localTime===null&&ct.progress===null&&"
        "ct.currentIteration===null&&ct.endTime===0&&ct.activeDuration===0,JSON.stringify(ct));"
        "assert(plain.target===null&&plain.getKeyframes().length===0&&plain.pseudoElement===null);"
        "const kv=new KeyframeEffect(null,{left:['10px','20px'],top:['15px','bogus'],'--custom':['a','b']}).getKeyframes();"
        "assert(kv[1].left==='20px'&&!('top' in kv[1])&&kv[0].top==='15px'&&kv[0]['--custom']==='a',JSON.stringify(kv));"
        "throws('TypeError',()=>plain.setKeyframes());"
        "assert(plain.getComputedTiming().startTime===0);"
        "e.updateTiming({delay:100,iterations:2});"
        "const t2=e.getTiming();assert(t2.delay===100&&t2.iterations===2&&t2.duration===1000&&t2.fill==='forwards');"
        "throws('TypeError',()=>e.updateTiming({delay:5,duration:-1}));"
        "assert(e.getTiming().delay===100&&e.getTiming().duration===1000,'a throw keeps all');"
        "e.updateTiming({fill:'auto',duration:'auto'});"
        "assert(e.getTiming().fill==='auto'&&e.getTiming().duration==='auto'&&e.getComputedTiming().duration===0);"
        "e.updateTiming({fill:'forwards',duration:1000});"
        "throws('TypeError',()=>new KeyframeEffect(e,{opacity:[0,1]}));"
        "class Fade extends Animation{stop(){this.cancel();return 'ok'}}"
        "class Kf extends KeyframeEffect{}"
        "assert(new Fade().stop()==='ok'&&new Kf(null,null) instanceof Kf&&new Kf(new Kf(null,null)) instanceof Kf,"
        "'subclasses keep their prototypes');"
        "const copy=new KeyframeEffect(e);"
        "assert(copy!==e&&copy.target===d&&copy.getKeyframes().length===3&&copy.getTiming().delay===100&&"
        "copy.getKeyframes()[0].composite==='add');"
        "e.composite='accumulate';assert(e.composite==='accumulate');"
        "throws('TypeError',()=>{e.composite='bogus'});"
        "throws('NotSupportedError',()=>{e.pseudoElement='::before'});"
        "throws('SyntaxError',()=>{e.pseudoElement='nope'});"
        "const a=new Animation(e);assert(a.effect===e&&a.playState==='idle');"
        "a.play();assert(a.playState==='running'&&a.pending);"
        "globalThis.a=a;globalThis.e=e;",
        "web animations: KeyframeEffect made, read, copied and timed");
    check(os64_dom_script_effects(f.binding, box, &fx) == 1 && fx[0]->nframes == 3,
          "web animations: a made effect is drawn by its animation");
    p2b_script(&f,
        "const b=new Animation();b.effect=e;"
        "assert(b.effect===e&&a.effect===null,'moved: '+(a.effect===null));"
        "assert(a.playState==='finished'||a.playState==='running',a.playState);"
        "globalThis.b=b;",
        "web animations: an effect moves to the animation it is given to");
    check(os64_dom_script_effects(f.binding, box, &fx) == 0,
          "web animations: an idle animation's effect is not drawn");
    p2b_script(&f,
        "b.pause();b.currentTime=150;"
        "const c=e.getComputedTiming();"
        "assert(c.localTime===150&&c.progress===0.5&&c.currentIteration===0&&c.endTime===2100&&"
        "c.activeDuration===2000,JSON.stringify(c));"
        "e.setKeyframes({opacity:[0.2,0.8]});"
        "assert(e.getKeyframes().length===2&&e.getKeyframes()[0].opacity==='0.2');"
        "assert(e.getTiming().delay===100&&e.getTiming().duration===1000,'new keyframes keep the timing');",
        "web animations: computed timing and new keyframes");
    check(os64_dom_script_effects(f.binding, box, &fx) == 1 && fx[0]->nframes == 2,
          "web animations: the new keyframes are drawn");
    p2b_script(&f, "e.target=document.getElementById('one');", "web animations: a new target");
    check(os64_dom_script_effects(f.binding, box, &fx) == 0, "web animations: the old target is let go");
    check(os64_dom_script_effects(f.binding, one, &fx) == 1 && fx[0]->nframes == 2 && fx[0]->held &&
              fx[0]->hold_ms == 150,
          "web animations: the new target draws the new keyframes at the held time");
    fixture_free(&f);
}

/* § 5.5: finished, filling animations a later one covers are removed and
 * hear `remove`; a persisted one is not; commitStyles writes the computed
 * value into the style attribute. */
static void wa_replace(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    ComputedFake c;
    memset(&c, 0, sizeof(c));
    os64_dom_set_computed(f.binding, fake_computed, &c);
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    const struct garb_effect *const *fx = NULL;
    p2b_script(&f,
        "const d=document.getElementById('box');globalThis.heard=[];"
        "const o={duration:10,fill:'forwards'};"
        "globalThis.o1=document.getElementById('one').animate({color:['red','blue']},o);"
        "globalThis.a1=d.animate({opacity:[0,1]},o);globalThis.a2=d.animate({opacity:[1,0]},o);"
        "globalThis.a3=d.animate({color:['red','blue']},o);"
        "globalThis.p1=d.animate({width:['1px','2px']},o);p1.persist();globalThis.p2=d.animate({width:['2px','3px']},o);"
        "for(const n of ['o1','a1','a2','a3','p1','p2'])globalThis[n].onremove=ev=>heard.push(n+':'+ev.type+':'+"
        "(ev instanceof AnimationPlaybackEvent));"
        "assert(p1.replaceState==='persisted'&&a1.replaceState==='active');",
        "web animations: five filling animations");
    wa_step(&f, "web animations: started");
    p2b_script(&f, "assert(heard.length===0,heard.join())", "web animations: nothing running is replaced");
    p2b_advance(50);
    wa_step(&f, "web animations: finished, and the replaced removed");
    p2b_script(&f,
        "assert(heard.join()==='a1:remove:true',heard.join());"
        "assert(a1.replaceState==='removed'&&a2.replaceState==='active'&&a3.replaceState==='active'&&"
        "p1.replaceState==='persisted',a1.replaceState);"
        "assert(document.getElementById('box').getAnimations().indexOf(a1)<0&&"
        "document.getElementById('box').getAnimations().length===4);",
        "web animations: the covered one went, the persisted one stayed");
    check(os64_dom_script_effects(f.binding, box, &fx) == 4, "web animations: a removed effect is not drawn");
    p2b_script(&f, "a1.persist();assert(a1.replaceState==='persisted');", "web animations: persisted after removal");
    check(os64_dom_script_effects(f.binding, box, &fx) == 5, "web animations: a persisted one is drawn again");
    p2b_script(&f,
        "const o={duration:10,fill:'forwards'};"
        "globalThis.x1=document.getElementById('one').animate({left:['1px','2px']},o);"
        "globalThis.x2=document.getElementById('box').animate({left:['2px','3px']},o);",
        "web animations: two filling animations of two targets");
    p2b_advance(20);
    wa_step(&f, "web animations: those started");
    p2b_advance(50);
    wa_step(&f, "web animations: those finished");
    p2b_script(&f, "assert(x1.replaceState==='active'&&x2.replaceState==='active');"
                   "x2.effect.target=document.getElementById('one');",
               "web animations: neither replaces the other, until one moves to the other's target");
    p2b_advance(20);
    check(os64_dom_web_animations_next(f.binding) <= p2b_ms, "web animations: a moved effect asks for a step");
    wa_step(&f, "web animations: the step after the move");
    p2b_script(&f, "assert(x1.replaceState==='removed',x1.replaceState)", "web animations: the moved one replaces");
    p2b_script(&f,
        "const d=document.getElementById('box');"
        "a3.commitStyles();"
        "assert((d.getAttribute('style')||'').indexOf('color:rgb(1, 2, 3)')>=0,String(d.getAttribute('style')));"
        "throws('NoModificationAllowedError',()=>new Animation(new KeyframeEffect(null,{opacity:[0,1]},10)).commitStyles());"
        "globalThis.det=document.createElement('div').animate({color:['red','blue']},10);"
        "throws('InvalidStateError',()=>det.commitStyles());"
        "globalThis.nt=new Animation(new KeyframeEffect(d,{opacity:[0,1]},100),null);nt.play();"
        "assert(nt.timeline===null&&nt.pending);",
        "web animations: commitStyles writes the computed value");
    c.body_display = "none";
    p2b_script(&f, "throws('InvalidStateError',()=>a3.commitStyles())",
               "web animations: commitStyles refuses a target under display: none");
    c.body_display = "contents";
    p2b_script(&f, "throws('InvalidStateError',()=>document.body.animate({color:['red','blue']},10).commitStyles())",
               "web animations: and a target that is display: contents");
    c.body_display = NULL;
    p2b_script(&f,
        "(function(){const n=new Animation(new KeyframeEffect(document.getElementById('box'),{opacity:[0,1]},1000),null);"
        "n.currentTime=500;n.id='kept'})();"
        "const loose=document.createElement('div');globalThis.loose=loose;"
        "globalThis.l1=loose.animate({opacity:[0,1]},{duration:10,fill:'forwards'});"
        "globalThis.l2=loose.animate({opacity:[1,0]},{duration:10,fill:'forwards'});",
        "web animations: a positioned timeline-less one nobody keeps, and two on a detached element");
    p2b_advance(20);
    wa_step(&f, "web animations: a step with an animation that has no timeline");
    p2b_advance(50);
    wa_step(&f, "web animations: the detached ones finished");
    os64_js_outcome_t gc2;
    JS_RunGC(JS_GetRuntime(os64_js_context(f.runtime, OS64_JS_ABI_ID, &gc2)));
    p2b_script(&f,
        "assert(document.getAnimations().some(x=>x.id==='kept'),'a timeline-less one that shows is kept');"
        "assert(l1.replaceState==='active'&&l2.replaceState==='active','nothing detached is replaced');"
        "l1.cancel();l2.cancel();",
        "web animations: kept while it shows, and detached ones left alone");
    p2b_script(&f, "assert(nt.pending&&nt.startTime===null&&nt.currentTime===0,nt.pending+' '+nt.startTime);"
                   "for(const x of document.getAnimations())if(x!==nt)x.cancel();det.cancel()",
               "web animations: one with no timeline never starts");
    p2b_advance(20);
    if (os64_dom_web_animations_next(f.binding) <= p2b_ms) wa_step(&f, "web animations: the cancels' events");
    p2b_advance(20);
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX,
          "web animations: one waiting for a time it will not have asks for no steps");
    fixture_free(&f);
}

/* Composite (slice B2): each keyframe hands libflow its own composite, or
 * its effect's where it said auto, and the effect its iterationComposite;
 * changing the effect's composite changes what an auto keyframe hands. */
static void wa_composite(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    const struct garb_effect *const *fx = NULL;
    p2b_script(&f,
        "globalThis.ca=document.getElementById('box').animate([{marginLeft:'0px'},{marginLeft:'10px',composite:'replace'}],"
        "{duration:1000,composite:'add',iterationComposite:'accumulate'});ca.pause();",
        "web animations: an effect that adds, one keyframe replacing");
    check(os64_dom_script_effects(f.binding, box, &fx) == 1 && fx[0]->frames[0].composite == GARB_COMPOSITE_ADD &&
              fx[0]->frames[1].composite == GARB_COMPOSITE_REPLACE && fx[0]->iteration_accumulate,
          "web animations: auto takes the effect's, its own stays");
    p2b_script(&f, "ca.effect.composite='accumulate';ca.effect.iterationComposite='replace';",
               "web animations: the effect's composite changed");
    check(os64_dom_script_effects(f.binding, box, &fx) == 1 &&
              fx[0]->frames[0].composite == GARB_COMPOSITE_ACCUMULATE &&
              fx[0]->frames[1].composite == GARB_COMPOSITE_REPLACE && !fx[0]->iteration_accumulate,
          "web animations: and an auto keyframe follows it");
    p2b_script(&f, "ca.effect.setKeyframes([{marginLeft:'0px'},{marginLeft:'10px'}]);",
               "web animations: new keyframes, both auto");
    check(os64_dom_script_effects(f.binding, box, &fx) == 1 &&
              fx[0]->frames[1].composite == GARB_COMPOSITE_ACCUMULATE,
          "web animations: new keyframes take the effect's");
    fixture_free(&f);
}

/* A host's CSS animations (os64_dom_set_css_animations), as libflow's
 * timeline would answer: a table the cases write, whose drive records
 * what a CSSAnimation handed it. */
typedef struct {
    os64_dom_css_animation_t r;
    bool scripted;
} WaCssRecord;
static WaCssRecord wa_css_records[8];
static int32_t wa_css_n, wa_css_counted_current;
static uint64_t wa_css_version;

static int32_t wa_css_count(void *opaque, bool current)
{
    (void)opaque;
    wa_css_counted_current += current;
    return wa_css_n;
}

static bool wa_css_at(void *opaque, int32_t i, os64_dom_css_animation_t *out)
{
    (void)opaque;
    if (i < 0 || i >= wa_css_n) return false;
    *out = wa_css_records[i].r;
    return true;
}

static os64_dom_css_transition_t wa_tr_records[8];
static int32_t wa_tr_n;
static int32_t wa_tr_drives;

/* A CSSTransition's drive, as libflow's tr_drive takes it: the script's
 * clock, which takes a pending one out of pending; a cancel at `start`
 * where it had reached `hold`, wherever that is; nothing for one already
 * finished or cancelled. The touch that follows lays the element out
 * again, which moves the host's version. */
static void wa_tr_drive(os64_dom_css_transition_t *r, bool paused, bool canceled, double start, double hold,
                        double rate)
{
    wa_tr_drives++;
    wa_css_version++;
    if (r->state == OS64_DOM_TRANSITION_FINISHED || r->state == OS64_DOM_TRANSITION_CANCELLED) return;
    if (canceled) {
        if (r->state == OS64_DOM_TRANSITION_RUNNING) {
            r->paused = false;
            r->rate = 1;
            r->start_ms = start - hold;
        }
        r->state = OS64_DOM_TRANSITION_CANCELLED;
        r->cancel_ms = start;
    } else {
        r->state = OS64_DOM_TRANSITION_RUNNING;
        r->started = true;
        r->paused = paused;
        r->start_ms = start;
        r->hold_ms = hold;
        r->rate = rate;
    }
}

static bool wa_css_drive(void *opaque, uint64_t id, bool paused, bool canceled, double start, double hold, double rate)
{
    (void)opaque;
    for (int32_t i = 0; i < wa_tr_n; i++)
        if (wa_tr_records[i].id == id) {
            wa_tr_drive(&wa_tr_records[i], paused, canceled, start, hold, rate);
            return true;
        }
    for (int32_t i = 0; i < wa_css_n; i++) {
        os64_dom_css_animation_t *r = &wa_css_records[i].r;
        if (r->id != id) continue;
        wa_css_records[i].scripted = true;
        r->paused = paused;
        r->canceled = canceled;
        r->start_ms = start;
        r->hold_ms = hold;
        r->rate = rate;
        return true;
    }
    return false;
}

static uint64_t wa_css_version_of(void *opaque)
{
    (void)opaque;
    return wa_css_version;
}

static WaCssRecord *wa_css_add(uint64_t id, const os64_html_node_t *element, const char *name, double start,
                               double duration, double delay, double iterations)
{
    WaCssRecord *c = &wa_css_records[wa_css_n++];
    memset(c, 0, sizeof(*c));
    c->r = (os64_dom_css_animation_t){.id = id, .element = element, .name = name, .name_len = strlen(name),
                                      .start_ms = start, .rate = 1, .duration_ms = duration, .delay_ms = delay,
                                      .iterations = iterations, .direction = GARB_DIRECTION_NORMAL,
                                      .fill = GARB_FILL_NONE};
    wa_css_version++;
    return c;
}

static void wa_css_install(DomFixture *f)
{
    wa_css_n = 0;
    wa_tr_n = 0;
    wa_css_counted_current = 0;
    os64_dom_css_animations_t css = {wa_css_count, wa_css_at, wa_css_drive, wa_css_version_of, NULL, NULL, NULL};
    os64_dom_set_css_animations(f->binding, &css);
}

/* CSSAnimation (WEB_ANIMATIONS.md § 3): getAnimations answers the host's
 * CSS animations first, each the same object while it lives; the
 * CSSAnimation's state machine drives the host's clock from then on —
 * pause, rate, cancel — and animation-play-state's changes reach it as a
 * pause or a play; one whose CSS animation went is canceled. */
static void wa_css(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_css_install(&f);
    const os64_html_node_t *one = wa_by_id(f.document->document, "one"), *two = wa_by_id(f.document->document, "two");
    wa_css_add(7, one, "spin", 1000, 1000, 0, INFINITY);
    WaCssRecord *fade = wa_css_add(9, two, "fade", 900, 500, 0, 1);
    fade->r.paused = fade->r.style_paused = true;
    fade->r.hold_ms = 200;
    fade->r.fill = GARB_FILL_FORWARDS;
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX,
          "web animations: css: no CSSAnimation and no listener, nothing to step");
    p2b_script(&f,
        "throws('TypeError',()=>new CSSAnimation());"
        "const s=document.getElementById('one').animate(null,100);"
        "const all=document.getAnimations();"
        "assert(all.length===3&&all[2]===s,'css first: '+all.length);"
        "const [a,b]=all;globalThis.a=a;globalThis.b=b;"
        "assert(a instanceof CSSAnimation&&a instanceof Animation&&!(s instanceof CSSAnimation));"
        "assert(a.animationName==='spin'&&b.animationName==='fade');"
        "assert(Object.getPrototypeOf(CSSAnimation.prototype)===Animation.prototype);"
        "assert(document.getAnimations()[0]===a&&document.getElementById('two').getAnimations()[0]===b,'the same');"
        "assert(a.playState==='running'&&a.currentTime===0&&a.startTime===0,a.playState+' '+a.currentTime+' '+a.startTime);"
        "assert(b.playState==='paused'&&b.currentTime===200&&b.startTime===null);"
        "assert(a.effect instanceof KeyframeEffect&&a.effect.target===document.getElementById('one'));"
        "assert(a.effect.getTiming().duration===1000&&a.effect.getTiming().iterations===Infinity);"
        "assert(b.effect.getTiming().fill==='forwards'&&b.effect.getKeyframes().length===0);"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(CSSAnimation.prototype,'animationName').get.call(s));",
        "web animations: css: CSSAnimations first, the same objects");
    /* CSSTransition is Animation's other subclass, with no constructor; a
     * CSS animation is none (wa_tr_objects makes them). */
    p2b_script(&f,
        "throws('TypeError',()=>new CSSTransition());"
        "assert(Object.getPrototypeOf(CSSTransition.prototype)===Animation.prototype);"
        "assert(Object.getPrototypeOf(CSSTransition)===Animation);"
        "assert('transitionProperty' in CSSTransition.prototype);"
        "for(const x of document.getAnimations())assert(!(x instanceof CSSTransition),'none is one');"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(CSSTransition.prototype,'transitionProperty').get.call(a));",
        "web animations: css: CSSTransition is an interface; no CSS animation is one");
    check(wa_css_counted_current > 0, "web animations: css: getAnimations asks for the style made current");
    check(wa_css_records[0].scripted && !wa_css_records[0].r.paused && wa_css_records[0].r.start_ms == 1000 &&
              wa_css_records[1].scripted && wa_css_records[1].r.paused && wa_css_records[1].r.hold_ms == 200,
          "web animations: css: a CSSAnimation drives its host's clock, as it found it");
    /* A pause completes at the step; the host's clock holds there. */
    p2b_script(&f, "a.pause();assert(a.pending&&a.playState==='paused');", "web animations: css: pause");
    p2b_advance(100);
    wa_step(&f, "web animations: css: the pause's step");
    check(wa_css_records[0].r.paused && wa_css_records[0].r.hold_ms == 100,
          "web animations: css: the host holds where the pause did");
    p2b_script(&f, "assert(!a.pending&&a.currentTime===100&&a.playState==='paused',a.currentTime);",
               "web animations: css: paused at 100");
    /* animation-play-state turns running: a play, which does not rewind. */
    wa_css_records[1].r.style_paused = false;
    wa_css_version++;
    check(os64_dom_web_animations_next(f.binding) <= p2b_ms + 20,
          "web animations: css: the host's animations moved, a step is due");
    p2b_advance(20);
    wa_step(&f, "web animations: css: the play state's step");
    p2b_script(&f, "assert(b.pending&&b.currentTime===200,b.pending+' '+b.currentTime);",
               "web animations: css: running again, from where it was");
    p2b_advance(20);
    wa_step(&f, "web animations: css: the play's step");
    check(!wa_css_records[1].r.paused && wa_css_records[1].r.start_ms == p2b_ms - 200 &&
              wa_css_records[1].r.rate == 1,
          "web animations: css: the host runs it on from 200");
    /* The rate and a seek go to the host; a cancel cancels it there. */
    p2b_script(&f, "a.playbackRate=2;a.currentTime=300;", "web animations: css: rate and seek");
    check(wa_css_records[0].r.paused && wa_css_records[0].r.hold_ms == 300 && wa_css_records[0].r.rate == 2,
          "web animations: css: the host holds at the seek, at the rate");
    p2b_script(&f,
        "globalThis.log=[];a.finished.catch(e=>log.push(e.name));a.oncancel=()=>log.push('cancel');a.cancel();"
        "assert(a.playState==='idle'&&document.getAnimations().indexOf(a)<0);",
        "web animations: css: cancel");
    check(wa_css_records[0].r.canceled, "web animations: css: the host's animation canceled");
    p2b_advance(20);
    wa_step(&f, "web animations: css: the cancel's step");
    p2b_script(&f, "assert(log.join()==='AbortError,cancel',log.join());",
               "web animations: css: its promise rejected, its event fired");
    /* The style's new timing becomes its effect's. */
    wa_css_records[1].r.duration_ms = 800;
    wa_css_version++;
    p2b_advance(20);
    wa_step(&f, "web animations: css: the style's timing moved");
    p2b_script(&f, "assert(b.effect.getTiming().duration===800,b.effect.getTiming().duration);",
               "web animations: css: retimed");
    /* A CSSAnimation nothing holds, finished and no longer relevant, is
     * the same object when its style makes it relevant again. */
    WaCssRecord *done = wa_css_add(12, wa_by_id(f.document->document, "box"), "done", (double)p2b_ms - 500, 1000, 0, 1);
    p2b_script(&f, "document.getElementById('box').getAnimations()[0].tag='kept';",
               "web animations: css: an expando on an object nobody keeps");
    p2b_advance(600);
    wa_step(&f, "web animations: css: done finishes");
    os64_js_outcome_t gc;
    JS_RunGC(JS_GetRuntime(os64_js_context(f.runtime, OS64_JS_ABI_ID, &gc)));
    p2b_script(&f, "assert(document.getElementById('box').getAnimations().length===0);",
               "web animations: css: finished, not relevant");
    done->r.iterations = INFINITY;
    wa_css_version++;
    p2b_advance(20);
    wa_step(&f, "web animations: css: done runs again");
    p2b_script(&f, "assert(document.getElementById('box').getAnimations()[0].tag==='kept');",
               "web animations: css: the same object");
    wa_css_n--;
    wa_css_version++;
    p2b_advance(20);
    wa_step(&f, "web animations: css: done went");
    /* One the page laid out since the timeline's time was sampled waits
     * for the next step to start, as a play does. */
    wa_css_add(11, wa_by_id(f.document->document, "box"), "late", (double)p2b_ms + 5, 1000, 0, 1);
    p2b_script(&f,
        "const l=document.getElementById('box').getAnimations()[0];"
        "assert(l.animationName==='late'&&l.pending&&l.startTime===null&&l.currentTime===0,"
        "l.pending+' '+l.startTime+' '+l.currentTime);globalThis.late=l;",
        "web animations: css: a new one pending");
    p2b_advance(20);
    wa_step(&f, "web animations: css: the late one starts");
    p2b_script(&f, "assert(!late.pending&&late.startTime!==null&&late.currentTime===0,late.currentTime);",
               "web animations: css: started at the step");
    wa_css_n--;
    wa_css_version++;
    /* fade's CSS animation goes: its CSSAnimation is canceled and stays a
     * CSSAnimation, no longer the style's. */
    wa_css_records[1] = wa_css_records[--wa_css_n];
    wa_css_version++;
    p2b_script(&f, "b.oncancel=()=>log.push('b cancel');", "web animations: css: listen for fade's cancel");
    p2b_advance(20);
    wa_step(&f, "web animations: css: fade went");
    p2b_script(&f,
        "assert(b.playState==='idle'&&b.animationName==='fade',b.playState);"
        "assert(document.getElementById('two').getAnimations().length===0);"
        "assert(log.join()==='AbortError,cancel,b cancel',log.join());",
        "web animations: css: canceled, its name kept, its cancel heard");
    fixture_free(&f);
}

/* The CSS animation events (CSS Animations 2 § 4.2): each boundary an
 * animation crosses, heard where it bubbles, with its name and elapsed
 * time; the step is due at the next boundary and not before; a CSS
 * animation that goes before its end owes a cancel; AnimationEvent's
 * constructor and the handlers. */
static void wa_css_events(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_css_install(&f);
    const os64_html_node_t *box = wa_by_id(f.document->document, "box"), *one = wa_by_id(f.document->document, "one");
    p2b_script(&f,
        "for(const h of ['onanimationstart','onanimationend','onanimationiteration','onanimationcancel'])"
        "assert(h in window&&h in document&&h in document.body,h);"
        "const e=new AnimationEvent('animationend',{animationName:'x',elapsedTime:1.5});"
        "assert(e instanceof Event&&e.animationName==='x'&&e.elapsedTime===1.5&&e.pseudoElement===''&&!e.bubbles);"
        "const z=new AnimationEvent('animationstart');assert(z.animationName===''&&z.elapsedTime===0);"
        "globalThis.log=[];"
        "for(const t of ['animationstart','animationiteration','animationend','animationcancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type+':'+ev.animationName+':'+ev.elapsedTime+':'+ev.target.id+':'"
        "+(ev instanceof AnimationEvent)+':'+ev.bubbles+':'+ev.cancelable));",
        "web animations: css events: the constructor, the handlers and a listener");
    check(os64_dom_web_animations_next(f.binding) == 0, "web animations: css events: a listener came: a look at once");
    wa_step(&f, "web animations: css events: the first look");
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX,
          "web animations: css events: no CSS animation, nothing due");
    wa_css_add(3, box, "pulse", 1000, 200, 100, 2);
    p2b_advance(20);
    wa_step(&f, "web animations: css events: pulse seen before its delay");
    check(os64_dom_web_animations_next(f.binding) == 1100,
          "web animations: css events: due when its active interval begins");
    p2b_advance(80);
    wa_step(&f, "web animations: css events: started");
    check(os64_dom_web_animations_next(f.binding) == 1300,
          "web animations: css events: due at the next iteration");
    p2b_advance(200);
    wa_step(&f, "web animations: css events: the second iteration");
    p2b_advance(200);
    wa_step(&f, "web animations: css events: ended");
    p2b_script(&f,
        "assert(log.join()==='animationstart:pulse:0:box:true:true:false,animationiteration:pulse:0.2:box:true:true:false,"
        "animationend:pulse:0.4:box:true:true:false',log.join());log.length=0;",
        "web animations: css events: start, iteration, end");
    /* Over in one step: start and end, in the order they happened beside
     * another's start; one that goes while active: a cancel at its active
     * time when it went, not when a step last looked. */
    wa_css_add(4, one, "blink", 1500, 50, 0, 1);
    WaCssRecord *gone = wa_css_add(5, one, "gone", 1500, 1000, 0, 1);
    (void)gone;
    p2b_advance(100);
    wa_step(&f, "web animations: css events: blink over, gone running");
    wa_css_n--;
    wa_css_version++;
    p2b_advance(150);
    wa_step(&f, "web animations: css events: gone went");
    p2b_script(&f,
        "assert(log.join()==='animationstart:blink:0:one:true:true:false,animationstart:gone:0:one:true:true:false,"
        "animationend:blink:0.05:one:true:true:false,animationcancel:gone:0.25:one:true:true:false',log.join());",
        "web animations: css events: together, and a cancel");
    /* Backwards across an iteration's start: the boundary crossed is the
     * later iteration's start, one second in. */
    p2b_script(&f, "log.length=0;", "web animations: css events: a new log");
    WaCssRecord *back = wa_css_add(6, box, "back", (double)p2b_ms + 1500, 1000, 0, 3);
    back->r.rate = -1;
    p2b_advance(20);
    wa_step(&f, "web animations: css events: back seen in its second iteration");
    p2b_advance(600);
    wa_step(&f, "web animations: css events: back into its first");
    p2b_script(&f, "assert(log.join()==='animationstart:back:0:box:true:true:false,"
               "animationiteration:back:1:box:true:true:false',log.join());",
               "web animations: css events: the boundary it crossed");
    /* Two that go together are canceled in composite order as they last
     * stood, after their list turned round. */
    p2b_script(&f, "log.length=0;", "web animations: css events: another log");
    wa_css_add(7, box, "c1", (double)p2b_ms, 1000, 0, 1);
    wa_css_add(8, box, "c2", (double)p2b_ms, 1000, 0, 1);
    p2b_advance(20);
    wa_step(&f, "web animations: css events: c1 and c2 start");
    /* The list turns round: c2, then c1. */
    WaCssRecord swap = wa_css_records[wa_css_n - 1];
    wa_css_records[wa_css_n - 1] = wa_css_records[wa_css_n - 2];
    wa_css_records[wa_css_n - 2] = swap;
    wa_css_version++;
    p2b_advance(20);
    wa_step(&f, "web animations: css events: c2 before c1");
    wa_css_n -= 2;
    wa_css_version++;
    p2b_advance(20);
    wa_step(&f, "web animations: css events: both go");
    p2b_script(&f, "assert(log.join()==='animationstart:c1:0:box:true:true:false,animationstart:c2:0:box:true:true:false,"
               "animationcancel:c2:0.06:box:true:true:false,animationcancel:c1:0.06:box:true:true:false',log.join());",
               "web animations: css events: canceled in composite order, as it last stood");
    /* The rest of CSS Animations 2's table, backwards and in a delay:
     * after → active is a start at the interval's end; active → before an
     * end at its start; after → before both; before → idle a cancel —
     * each sorted by when its boundary was crossed (jump's lie earlier
     * than rev's, and back, reversed since before, ends on the way). */
    p2b_script(&f, "log.length=0;", "web animations: css events: a log for the table");
    WaCssRecord *rev = wa_css_add(9, box, "rev", (double)p2b_ms + 1100, 1000, 0, 1);
    rev->r.rate = -1;
    WaCssRecord *jump = wa_css_add(10, box, "jump", (double)p2b_ms + 1100, 1000, 0, 1);
    jump->r.rate = -1;
    WaCssRecord *later = wa_css_add(11, box, "later", (double)p2b_ms, 1000, 5000, 1);
    (void)later;
    p2b_advance(20);
    wa_step(&f, "web animations: css events: rev and jump seen after their end, later in its delay");
    p2b_script(&f, "log.length=0;", "web animations: css events: first sight set aside");
    jump->r.start_ms -= 1300;
    wa_css_version++;
    p2b_advance(200);
    wa_step(&f, "web animations: css events: rev back into its active phase, jump past its start");
    p2b_script(&f, "assert(log.join()==='animationstart:jump:1:box:true:true:false,animationend:jump:0:box:true:true:false,"
               "animationstart:rev:1:box:true:true:false',log.join());log.length=0;",
               "web animations: css events: after to active, and after to before");
    p2b_advance(1000);
    wa_step(&f, "web animations: css events: rev before its start");
    for (int32_t i = 0; i < wa_css_n; i++)
        if (wa_css_records[i].r.id == 11) {
            wa_css_n--;
            memmove(&wa_css_records[i], &wa_css_records[i + 1], (size_t)(wa_css_n - i) * sizeof(wa_css_records[0]));
            break;
        }
    wa_css_version++;
    p2b_advance(20);
    wa_step(&f, "web animations: css events: later goes in its delay");
    p2b_script(&f, "assert(log.join()==='animationend:back:0:box:true:true:false,animationend:rev:0:box:true:true:false,"
               "animationcancel:later:0:box:true:true:false',"
               "log.join());", "web animations: css events: active to before, and before to idle");
    fixture_free(&f);
}

/* A listener that comes after a CSS animation ended does not hear its end
 * (the `{once: true}` listener's next one), and still hears the start and
 * end of one that began since the step before it. */
static void wa_css_late_listener(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_css_install(&f);
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    p2b_script(&f,
        "globalThis.log=[];globalThis.h=e=>log.push(e.type+':'+e.animationName);"
        "document.addEventListener('animationend',h,{once:true});",
        "web animations: css late: a listener once");
    wa_css_add(1, box, "first", 1000, 50, 0, 1);
    p2b_advance(20);
    wa_step(&f, "web animations: css late: first seen");
    p2b_advance(100);
    wa_step(&f, "web animations: css late: first ends, heard once");
    p2b_advance(20);
    wa_step(&f, "web animations: css late: nobody listens now");
    p2b_script(&f, "document.addEventListener('animationend',h);document.addEventListener('animationstart',h);",
               "web animations: css late: listeners again");
    wa_css_add(2, box, "fresh", (double)p2b_ms + 5, 50, 0, 1);
    /* And one made since, paused from its start: it began, so it starts. */
    WaCssRecord *held = wa_css_add(3, box, "held", (double)p2b_ms + 5, 1000, 0, 1);
    held->r.paused = held->r.style_paused = true;
    p2b_advance(20);
    wa_step(&f, "web animations: css late: listening again");
    p2b_advance(100);
    wa_step(&f, "web animations: css late: fresh ends");
    p2b_script(&f, "assert(log.join()==='animationend:first,animationstart:fresh,animationstart:held,animationend:fresh',log.join());",
               "web animations: css late: no stale end, the fresh one's heard");
    fixture_free(&f);
}

/* An animation with a pending pause task owes no event until the task
 * runs (CSS Animations 2): the style pauses it in the step it reaches its
 * active phase, and its start comes at the next step. */
/* A script takes a CSSAnimation's play state over from animation-play-state
 * (CSS Animations 2; WPT's CSSAnimation-pausing): play() and pause()
 * always; reverse() and a start time set only when they move it between
 * paused and not. Each animation's property then changes twice. */
static void wa_css_take_over(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_css_install(&f);
    const os64_html_node_t *doc = f.document->document;
    const char *const ids[] = {"one", "two", "box", "field", "check"};
    WaCssRecord *played = wa_css_add(31, wa_by_id(doc, ids[0]), "played", 1000, 100000, 0, 1);
    played->r.paused = played->r.style_paused = true;
    (void)wa_css_add(32, wa_by_id(doc, ids[1]), "paused", 1000, 100000, 0, 1);
    (void)wa_css_add(33, wa_by_id(doc, ids[2]), "reversed", 1000, 100000, 0, 1);
    (void)wa_css_add(34, wa_by_id(doc, ids[3]), "held", 1000, 100000, 0, 1);
    (void)wa_css_add(35, wa_by_id(doc, ids[4]), "started", 1000, 100000, 0, 1);
    p2b_advance(100);
    p2b_script(&f,
        "globalThis.c=document.getAnimations();"
        "c[0].play();c[1].pause();c[2].reverse();c[3].startTime=null;c[4].startTime=document.timeline.currentTime;"
        "assert(c[3].playState==='paused'&&c[4].playState==='running',c[3].playState+' '+c[4].playState);",
        "web animations: css: take over: the calls");
    p2b_advance(20);
    wa_step(&f, "web animations: css: take over: their step");
    /* Each property's two changes end where an animation that kept
     * answering it would be in the other state from the one wanted. */
    static const bool kFlips[2][5] = {{false, true, true, true, true}, {true, false, true, false, true}};
    for (int flip = 0; flip < 2; flip++) {
        for (int32_t i = 0; i < 5; i++)
            wa_css_records[i].r.style_paused = kFlips[flip][i];
        wa_css_version++;
        p2b_advance(20);
        wa_step(&f, "web animations: css: take over: the property flips");
        p2b_advance(20);
        wa_step(&f, "web animations: css: take over: and its tasks run");
    }
    p2b_script(&f,
        "const st=c.map(a=>a.playState).join();"
        "assert(st==='running,paused,paused,paused,paused',st);",
        "web animations: css: take over: play() and pause() hold; reverse() and a start time that "
        "moved nothing do not, one that paused it does");
    wa_css_n = 0;
    fixture_free(&f);
}

static void wa_css_pending(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_css_install(&f);
    WaCssRecord *wait = wa_css_add(1, wa_by_id(f.document->document, "box"), "wait", 1000, 1000, 100, 1);
    p2b_script(&f,
        "globalThis.log=[];document.addEventListener('animationstart',e=>log.push(e.type+':'+e.animationName));"
        "globalThis.w=document.getElementById('box').getAnimations()[0];assert(w.animationName==='wait');",
        "web animations: css pending: a CSSAnimation and a listener");
    p2b_advance(20);
    wa_step(&f, "web animations: css pending: in its delay");
    wait->r.style_paused = true;
    wa_css_version++;
    p2b_advance(100);
    wa_step(&f, "web animations: css pending: paused by the style as it starts");
    p2b_script(&f, "assert(log.length===0&&w.pending,log.join()+' '+w.pending);",
               "web animations: css pending: no start while the pause is pending");
    p2b_advance(20);
    wa_step(&f, "web animations: css pending: the pause task ran");
    p2b_script(&f, "assert(log.join()==='animationstart:wait'&&!w.pending&&w.playState==='paused',log.join());",
               "web animations: css pending: then its start");
    fixture_free(&f);
}

/* A host's CSS transitions (the provider's transitions and transition_at,
 * TRANSITIONS.md § 8), as libflow's timeline would list them: in composite
 * order, a table the cases write (wa_tr_records, above wa_css_drive,
 * which drives them as libflow does). */
static int32_t wa_tr_count(void *opaque)
{
    (void)opaque;
    return wa_tr_n;
}

static bool wa_tr_at(void *opaque, int32_t i, os64_dom_css_transition_t *out)
{
    (void)opaque;
    if (i < 0 || i >= wa_tr_n) return false;
    *out = wa_tr_records[i];
    return true;
}

static void wa_tr_install(DomFixture *f)
{
    wa_css_n = 0;
    wa_tr_n = 0;
    os64_dom_css_animations_t css = {wa_css_count, wa_css_at, wa_css_drive, wa_css_version_of, NULL,
                                     wa_tr_count, wa_tr_at};
    os64_dom_set_css_animations(f->binding, &css);
}

/* A transition made at `made` (a change), started at `start` (the frame
 * after it; started false for one still pending), `delay` and `active` ms. */
static os64_dom_css_transition_t *wa_tr_add(uint64_t id, const os64_html_node_t *element, const char *property,
                                            double made, double start, double delay, double active)
{
    os64_dom_css_transition_t *r = &wa_tr_records[wa_tr_n++];
    *r = (os64_dom_css_transition_t){.id = id, .element = element, .property = property,
                                     .property_len = strlen(property), .state = OS64_DOM_TRANSITION_RUNNING,
                                     .started = true, .made_ms = made, .start_ms = start, .rate = 1,
                                     .delay_ms = delay, .active_ms = active};
    wa_css_version++;
    return r;
}

/* Past every record's end at `at`, the step sees them end; the host then
 * drops them, as it drops what a step saw end, and the log starts again. */
static void wa_tr_clear(DomFixture *f, uint64_t at)
{
    p2b_ms = at;
    p2b_us = at * 1000;
    os64_js_outcome_t out;
    if (os64_dom_web_animations_update(f->binding, p2b_ms, OS64_DOM_FRAME_NOW, &out))
        check(out.status == OS64_JS_OK, "web animations: transitions: past their ends");
    wa_tr_n = 0;
    wa_css_version++;
    wa_step(f, "web animations: transitions: dropped");
    p2b_script(f, "log.length=0;", "web animations: transitions: a new log");
}

static void wa_tr_remove(uint64_t id)
{
    for (int32_t i = 0; i < wa_tr_n; i++)
        if (wa_tr_records[i].id == id) {
            wa_tr_n--;
            memmove(&wa_tr_records[i], &wa_tr_records[i + 1], (size_t)(wa_tr_n - i) * sizeof(wa_tr_records[0]));
            wa_css_version++;
            return;
        }
}

/* A record run back to its start stays listed running (libflow counts it
 * neither finished nor ended: DEBTS.md), so the host drops it only once the
 * style has cancelled it and a step has listed that; nothing is sent for
 * it (Chrome t13 r07). */
static void wa_tr_restyled_away(DomFixture *f, uint64_t id, uint64_t at, const char *what)
{
    for (int32_t i = 0; i < wa_tr_n; i++)
        if (wa_tr_records[i].id == id) {
            wa_tr_records[i].state = OS64_DOM_TRANSITION_CANCELLED;
            wa_tr_records[i].cancel_ms = (double)at;
        }
    wa_css_version++;
    p2b_ms = at; p2b_us = at * 1000;
    wa_step(f, what);
    p2b_script(f, "assert(log.length===0,log.join());", what);
    wa_tr_remove(id);
}

/* THE TRANSITION EVENTS (Transitions 2 § 6.1, TRANSITIONS.md §§ 7, 8):
 * each record's run, start, end and cancel once, with its longhand, its
 * elapsed time in seconds and no pseudo-element, in the order Chrome 159
 * gives them in one frame (the kit's t3 capture): each record's run and
 * start together, records in the host's composite order, ends by time then
 * that order; a retarget's cancel before its replacement's run. */
static void wa_tr_events(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    const os64_html_node_t *box = wa_by_id(f.document->document, "box"), *one = wa_by_id(f.document->document, "one"),
                           *two = wa_by_id(f.document->document, "two");
    /* No listener: nothing is due, whatever the host holds. */
    wa_tr_add(1, one, "opacity", 1000, 1016, 0, 300);
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX,
          "web animations: transitions: with no listener nothing is due");
    wa_tr_n = 0;
    wa_css_version++;
    p2b_script(&f,
        "globalThis.log=[];"
        "for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type+':'+ev.propertyName+':'+ev.elapsedTime+':'+ev.target.id+':'"
        "+(ev instanceof TransitionEvent)+':'+JSON.stringify(ev.pseudoElement)+':'+ev.bubbles+':'+ev.cancelable));",
        "web animations: transitions: a listener for the four");
    check(os64_dom_web_animations_next(f.binding) == 0, "web animations: transitions: a listener came: a look at once");
    wa_step(&f, "web animations: transitions: the first look");
    /* Chrome o01, o16: two elements changed in turn before one frame, each
     * started at that frame: run and start together, in composite order
     * (the elements' tree order); the ends at one time, in that order. */
    p2b_ms = 1016; p2b_us = 1016000;
    wa_tr_add(2, one, "opacity", 1005, 1016, 0, 300);
    wa_tr_add(3, two, "opacity", 1002, 1016, 0, 300);
    wa_step(&f, "web animations: transitions: two started at the frame");
    check(os64_dom_web_animations_next(f.binding) == 1316, "web animations: transitions: due at their end");
    p2b_ms = 1316; p2b_us = 1316000;
    wa_step(&f, "web animations: transitions: both end");
    p2b_script(&f,
        "assert(log.join()==='transitionrun:opacity:0:one:true:\"\":true:false,"
        "transitionstart:opacity:0:one:true:\"\":true:false,transitionrun:opacity:0:two:true:\"\":true:false,"
        "transitionstart:opacity:0:two:true:\"\":true:false,transitionend:opacity:0.3:one:true:\"\":true:false,"
        "transitionend:opacity:0.3:two:true:\"\":true:false',log.join());log.length=0;",
        "web animations: transitions: run and start together, in composite order; the ends in that order");
    wa_tr_clear(&f, 1400);
    /* Chrome o04: three longhands of one element: the ends by longhand
     * name, the host's composite order. */
    p2b_ms = 2000; p2b_us = 2000000;
    wa_tr_add(4, box, "color", 1990, 2000, 0, 300);
    wa_tr_add(5, box, "opacity", 1990, 2000, 0, 300);
    wa_tr_add(6, box, "width", 1990, 2000, 0, 300);
    wa_step(&f, "web animations: transitions: three longhands start");
    p2b_ms = 2300; p2b_us = 2300000;
    wa_step(&f, "web animations: transitions: three longhands end");
    p2b_script(&f,
        "const ends=log.filter(s=>s.startsWith('transitionend')).map(s=>s.split(':')[1]).join();"
        "assert(ends==='color,opacity,width',ends);log.length=0;",
        "web animations: transitions: the ends in longhand order");
    wa_tr_clear(&f, 2400);
    /* Chrome o06: retargeted 150 ms in: the old one cancelled at its
     * active time then, the new one's run and start at the next frame. */
    p2b_ms = 3000; p2b_us = 3000000;
    os64_dom_css_transition_t *old = wa_tr_add(7, one, "opacity", 2990, 3000, 0, 300);
    wa_step(&f, "web animations: transitions: the first started");
    p2b_ms = 3150; p2b_us = 3150000;
    old->state = OS64_DOM_TRANSITION_CANCELLED;
    old->cancel_ms = 3150;
    os64_dom_css_transition_t *next = wa_tr_add(8, one, "opacity", 3150, 0, 0, 300);
    next->started = false;
    next->state = OS64_DOM_TRANSITION_PENDING;
    check(os64_dom_web_animations_next(f.binding) <= p2b_ms, "web animations: transitions: a change: a look at once");
    wa_step(&f, "web animations: transitions: the retarget, the new one pending");
    check(os64_dom_web_animations_next(f.binding) <= p2b_ms,
          "web animations: transitions: a pending one listened for asks for the next look");
    p2b_ms = 3166; p2b_us = 3166000;
    next->started = true;
    next->state = OS64_DOM_TRANSITION_RUNNING;
    next->start_ms = 3166;
    wa_step(&f, "web animations: transitions: the new one has its start");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':').slice(0,3).join(':')).join()==='transitionrun:opacity:0,"
        "transitionstart:opacity:0,transitioncancel:opacity:0.15,transitionrun:opacity:0,transitionstart:opacity:0',"
        "log.join());log.length=0;",
        "web animations: transitions: the cancel at 0.15, then the replacement's run and start");
    wa_tr_clear(&f, 3500);
    /* Chrome o12, o13, o14: a delay of 150 (start where it ends, end 0.2);
     * a delay of -100 of 300 (run and start at 0.1, end 0.3). One of -400
     * of 300 starts nothing, which is libflow's (no record). */
    p2b_ms = 4000; p2b_us = 4000000;
    wa_tr_add(9, one, "opacity", 3990, 4000, 150, 200);
    wa_tr_add(10, two, "opacity", 3990, 4000, -100, 300);
    wa_step(&f, "web animations: transitions: a delay, and a negative one");
    check(os64_dom_web_animations_next(f.binding) == 4150, "web animations: transitions: due where the delay ends");
    p2b_ms = 4150; p2b_us = 4150000;
    wa_step(&f, "web animations: transitions: the delay ends");
    p2b_ms = 4350; p2b_us = 4350000;
    wa_step(&f, "web animations: transitions: both end");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':').slice(0,4).join(':')).join()==='transitionrun:opacity:0:one,"
        "transitionrun:opacity:0.1:two,transitionstart:opacity:0.1:two,transitionstart:opacity:0:one,"
        "transitionend:opacity:0.3:two,transitionend:opacity:0.2:one',log.join());log.length=0;",
        "web animations: transitions: a delay's run then start; a negative delay's elapsed time");
    wa_tr_clear(&f, 4400);
    /* Frames held off: one with a delay of 100 started at 4416 and one
     * with none started at 4466 are first seen by one step, at 4600. The
     * delayed one's start is at its delay's end, 4516, so the other's run
     * and start, at 4466, come between its run and its start. */
    p2b_ms = 4600; p2b_us = 4600000;
    wa_tr_add(33, one, "opacity", 4410, 4416, 100, 300);
    wa_tr_add(34, two, "opacity", 4460, 4466, 0, 300);
    wa_step(&f, "web animations: transitions: two first seen by one step");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':').slice(0,4).join(':')).join()==='transitionrun:opacity:0:one,"
        "transitionrun:opacity:0:two,transitionstart:opacity:0:two,transitionstart:opacity:0:one',"
        "log.join());log.length=0;",
        "web animations: transitions: a delayed start comes at its delay's end, after a later run");
    wa_tr_clear(&f, 4900);
    /* Chrome o10, o11: display:none or removal cancels, at the active time
     * then. The host keeps the cancelled record listed until a step has
     * listed it so; one cancelled by a layout after a step (a timer's
     * change, a listener's read) and listed at a later step is sent its
     * cancel at the time it was cancelled, before the run of the record
     * that replaced it. */
    p2b_ms = 5000; p2b_us = 5000000;
    os64_dom_css_transition_t *hidden = wa_tr_add(11, one, "opacity", 4990, 5000, 0, 300);
    os64_dom_css_transition_t *later = wa_tr_add(12, two, "opacity", 4990, 5000, 0, 300);
    wa_step(&f, "web animations: transitions: two running");
    p2b_ms = 5100; p2b_us = 5100000;
    hidden->state = OS64_DOM_TRANSITION_CANCELLED;
    hidden->cancel_ms = 5100;
    wa_css_version++;
    wa_step(&f, "web animations: transitions: one hidden");
    later->state = OS64_DOM_TRANSITION_CANCELLED;
    later->cancel_ms = 5110;
    os64_dom_css_transition_t *replaced = wa_tr_add(21, two, "opacity", 5110, 0, 0, 300);
    replaced->started = false;
    replaced->state = OS64_DOM_TRANSITION_PENDING;
    p2b_ms = 5116; p2b_us = 5116000;
    replaced->started = true;
    replaced->state = OS64_DOM_TRANSITION_RUNNING;
    replaced->start_ms = 5116;
    wa_step(&f, "web animations: transitions: one cancelled after a step, listed at the next");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':').slice(0,4).join(':')).join()==='transitionrun:opacity:0:one,"
        "transitionstart:opacity:0:one,transitionrun:opacity:0:two,transitionstart:opacity:0:two,"
        "transitioncancel:opacity:0.1:one,transitioncancel:opacity:0.11:two,transitionrun:opacity:0:two,"
        "transitionstart:opacity:0:two',log.join());log.length=0;",
        "web animations: transitions: each cancel at its time, before its replacement's run");
    wa_tr_clear(&f, 5500);
    /* A finished record superseded before a step listed it ended: the
     * host carries it, finished, until a step lists it, which sends its
     * end, elapsed its duration, before the run of what replaced it. */
    p2b_ms = 5600; p2b_us = 5600000;
    wa_tr_add(22, one, "opacity", 5590, 5600, 0, 100);
    wa_step(&f, "web animations: transitions: one running");
    os64_dom_css_transition_t *ended = &wa_tr_records[wa_tr_n - 1];
    ended->state = OS64_DOM_TRANSITION_FINISHED;
    os64_dom_css_transition_t *after = wa_tr_add(23, one, "opacity", 5705, 0, 0, 100);
    after->started = false;
    after->state = OS64_DOM_TRANSITION_PENDING;
    p2b_ms = 5716; p2b_us = 5716000;
    after->started = true;
    after->state = OS64_DOM_TRANSITION_RUNNING;
    after->start_ms = 5716;
    wa_step(&f, "web animations: transitions: superseded after its end, listed with its replacement");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':').slice(0,3).join(':')).join()==='transitionrun:opacity:0,"
        "transitionstart:opacity:0,transitionend:opacity:0.1,transitionrun:opacity:0,transitionstart:opacity:0',"
        "log.join());log.length=0;",
        "web animations: transitions: the superseded one's end, then its replacement's run and start");
    wa_tr_clear(&f, 5900);
    /* The tripwire: a host that drops a record a step last saw running
     * broke its word; the record is counted and sent its cancel. */
    check(os64_dom_transitions_unlisted(f.binding) == 0, "web animations: transitions: none gone unlisted");
    p2b_ms = 5910; p2b_us = 5910000;
    wa_tr_add(24, two, "opacity", 5905, 5910, 0, 300);
    wa_step(&f, "web animations: transitions: one running, to be dropped");
    p2b_ms = 5960; p2b_us = 5960000;
    wa_tr_remove(24);
    wa_step(&f, "web animations: transitions: one gone from the list unlisted");
    check(os64_dom_transitions_unlisted(f.binding) == 1, "web animations: transitions: the one gone unlisted counted");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':').slice(0,3).join(':')).join()==='transitionrun:opacity:0,"
        "transitionstart:opacity:0,transitioncancel:opacity:0.05',log.join());log.length=0;",
        "web animations: transitions: and sent its cancel");
    wa_tr_clear(&f, 5990);
    /* Born finished (yonder's animations off, TRANSITIONS.md § 6): its run,
     * start and end in one step, in that order, the end at the full
     * duration, all at its change; so one a second change superseded
     * before the step sends all three before the second's. */
    p2b_ms = 6000; p2b_us = 6000000;
    os64_dom_css_transition_t *born = wa_tr_add(13, box, "opacity", 6000, 5700, 0, 300);
    born->state = OS64_DOM_TRANSITION_FINISHED;
    born->born_finished = true;
    os64_dom_css_transition_t *again = wa_tr_add(25, box, "opacity", 6005, 5705, 0, 300);
    again->state = OS64_DOM_TRANSITION_FINISHED;
    again->born_finished = true;
    p2b_ms = 6016; p2b_us = 6016000;
    wa_step(&f, "web animations: transitions: two born finished");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':').slice(0,3).join(':')).join()==='transitionrun:opacity:0,"
        "transitionstart:opacity:0,transitionend:opacity:0.3,transitionrun:opacity:0,"
        "transitionstart:opacity:0,transitionend:opacity:0.3',log.join());log.length=0;",
        "web animations: transitions: born finished sends run, start and end, each change's in turn");
    wa_tr_clear(&f, 6100);
    /* A transition and a CSS animation one change started (Chrome o07):
     * Chrome sends the transition's first, start and end. yonder's CSS
     * animation's clock starts at the change and the transition's at the
     * frame after, so by their scheduled times the animation's come first
     * (TRANSITIONS.md § 12). */
    p2b_ms = 7000; p2b_us = 7000000;
    wa_css_add(20, box, "kf", 6990, 300, 0, 1);
    wa_tr_add(14, box, "opacity", 6990, 7000, 0, 300);
    p2b_script(&f, "document.addEventListener('animationstart',ev=>log.push(ev.type));"
               "document.addEventListener('animationend',ev=>log.push(ev.type));",
               "web animations: transitions: and the animation events");
    wa_step(&f, "web animations: transitions: a transition and an animation start");
    p2b_ms = 7300; p2b_us = 7300000;
    wa_step(&f, "web animations: transitions: both end");
    p2b_script(&f,
        "assert(log.map(s=>s.split(':')[0]).join()==='animationstart,transitionrun,transitionstart,"
        "animationend,transitionend',log.join());log.length=0;",
        "web animations: transitions: beside an animation, by their scheduled times");
    fixture_free(&f);
}

/* A listener that comes after the host settled a record (its end went by
 * with nobody listening) hears nothing of it. One that comes while a
 * record runs, with no step since the change that made it, hears its run
 * and start late (TRANSITIONS.md § 12, DEBTS.md), and its end on time. */
static void wa_tr_seeding(void)
{
    p2b_ms = 1200; p2b_us = 1200000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    os64_dom_css_transition_t *ended = wa_tr_add(1, wa_by_id(f.document->document, "one"), "opacity", 1000, 1016, 0, 100);
    ended->settled = true;
    wa_tr_add(2, wa_by_id(f.document->document, "two"), "opacity", 1150, 1166, 0, 300);
    p2b_script(&f,
        "globalThis.log=[];for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type+':'+ev.target.id));",
        "web animations: transitions seeding: a listener comes");
    wa_step(&f, "web animations: transitions seeding: the first step that hears it");
    p2b_ms = 1466; p2b_us = 1466000;
    wa_step(&f, "web animations: transitions seeding: the running one ends");
    p2b_script(&f, "assert(log.join()==='transitionrun:two,transitionstart:two,transitionend:two',log.join());",
               "web animations: transitions seeding: nothing of the settled one");
    fixture_free(&f);
}

/* Seeding by what the last step listed, not by time: a step with nobody
 * listening (an animation keeps steps coming) lists one transition; in
 * the same millisecond, after that step, a script adds a listener and
 * makes another (a requestAnimationFrame callback's shape). The first
 * step that hears the listener takes the listed one where it stands and
 * sends the new one's run and start. */
static void wa_tr_seeding_listed(void)
{
    p2b_ms = 2000; p2b_us = 2000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    p2b_script(&f, "document.getElementById('box').animate({opacity:[0,1]},100000);",
               "web animations: transitions seeding listed: an animation keeps the steps coming");
    wa_tr_add(31, wa_by_id(f.document->document, "one"), "opacity", 1990, 2000, 0, 300);
    wa_step(&f, "web animations: transitions seeding listed: a step with nobody listening");
    p2b_script(&f,
        "globalThis.log=[];for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type+':'+ev.target.id));",
        "web animations: transitions seeding listed: a listener after the step, in its millisecond");
    os64_dom_css_transition_t *made = wa_tr_add(32, wa_by_id(f.document->document, "two"), "opacity", 2000, 0, 0, 300);
    made->started = false;
    made->state = OS64_DOM_TRANSITION_PENDING;
    p2b_ms = 2016; p2b_us = 2016000;
    made->started = true;
    made->state = OS64_DOM_TRANSITION_RUNNING;
    made->start_ms = 2016;
    wa_step(&f, "web animations: transitions seeding listed: the first step that hears it");
    p2b_script(&f, "assert(log.join()==='transitionrun:two,transitionstart:two',log.join());log.length=0;",
               "web animations: transitions seeding listed: the new one's run and start, nothing of the listed one");
    p2b_ms = 2316; p2b_us = 2316000;
    wa_step(&f, "web animations: transitions seeding listed: both end");
    p2b_script(&f, "assert(log.join()==='transitionend:one,transitionend:two',log.join());",
               "web animations: transitions seeding listed: the listed one's end, heard where it stood");
    fixture_free(&f);
}

/* Only webkitTransitionEnd listened for: the step is made, and the end is
 * heard by that name as a TransitionEvent (Chrome o17). */
static void wa_tr_legacy(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    p2b_script(&f,
        "globalThis.log=[];document.getElementById('one').addEventListener('webkitTransitionEnd',"
        "ev=>log.push(ev.type+':'+ev.propertyName+':'+ev.elapsedTime+':'+(ev instanceof TransitionEvent)));",
        "web animations: transitions legacy: a webkitTransitionEnd listener alone");
    wa_tr_add(1, wa_by_id(f.document->document, "one"), "opacity", 990, 1000, 0, 100);
    check(os64_dom_web_animations_next(f.binding) == 0, "web animations: transitions legacy: the step is due");
    wa_step(&f, "web animations: transitions legacy: started");
    p2b_ms = 1100; p2b_us = 1100000;
    wa_step(&f, "web animations: transitions legacy: ended");
    p2b_script(&f, "assert(log.join()==='webkitTransitionEnd:opacity:0.1:true',log.join());",
               "web animations: transitions legacy: heard by the legacy name");
    fixture_free(&f);
}

/* CSSTRANSITION (TRANSITIONS.md § 7, A script's CSSTransition; Chrome t7):
 * getAnimations makes one per relevant record, the transitions before the
 * CSS animations, the same object each time, with the record's timing;
 * every change of its clock drives the record (wa_tr_drive takes it as
 * libflow does), and the events follow the clock the record then has. */
static void wa_tr_objects(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    wa_tr_drives = 0;
    const os64_html_node_t *one = wa_by_id(f.document->document, "one"), *two = wa_by_id(f.document->document, "two"),
                           *box = wa_by_id(f.document->document, "box");
    os64_dom_css_transition_t *a = wa_tr_add(41, one, "opacity", 990, 1000, 0, 300);
    snprintf(a->easing, sizeof(a->easing), "ease-in");
    wa_tr_add(42, two, "width", 990, 1000, 0, 1000);
    wa_css_add(43, one, "spin", 1000, 1000, 0, INFINITY);
    p2b_script(&f,
        "globalThis.log=[];for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type+':'+ev.target.id+':'+ev.elapsedTime));",
        "web animations: css transitions: a listener");
    wa_step(&f, "web animations: css transitions: the first look");
    p2b_script(&f, "log.length=0;", "web animations: css transitions: started, the log starts again");
    p2b_advance(100);
    wa_css_version++;
    wa_step(&f, "web animations: css transitions: at 100");
    p2b_script(&f,
        "const s=document.getElementById('one').animate(null,100000);"
        "const all=document.getAnimations();"
        "assert(all.length===4,'four: '+all.length);"
        "assert(all[0] instanceof CSSTransition&&all[1] instanceof CSSTransition&&all[2] instanceof CSSAnimation&&"
        "all[3]===s,'transitions, then CSS animations, then the rest');"
        "const [t,u]=all;globalThis.t=t;globalThis.u=u;"
        "assert(t.transitionProperty==='opacity'&&u.transitionProperty==='width');"
        "assert(document.getElementById('one').getAnimations()[0]===t,'the same object');"
        "assert(t.playState==='running'&&t.currentTime===100&&t.startTime===0,t.playState+' '+t.currentTime+' '+t.startTime);"
        "const g=t.effect.getTiming();"
        "assert(g.duration===300&&g.delay===0&&g.fill==='backwards'&&g.easing==='ease-in'&&g.iterations===1,JSON.stringify(g));"
        "assert(u.effect.getTiming().easing==='linear'&&t.effect.target===document.getElementById('one'));"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(CSSAnimation.prototype,'animationName').get.call(t));"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(CSSTransition.prototype,'transitionProperty').get.call(all[2]));"
        "s.cancel();",
        "web animations: css transitions: CSSTransitions first, the same objects, the record's timing");
    check(wa_tr_drives > 0 && !wa_tr_records[0].paused && wa_tr_records[0].start_ms == 1000 &&
              wa_tr_records[0].rate == 1,
          "web animations: css transitions: a CSSTransition drives its record, as it found it");
    /* Chrome g02: a pause holds it, and sends nothing. */
    p2b_script(&f, "t.pause();assert(t.pending&&t.playState==='paused');", "web animations: css transitions: pause");
    p2b_advance(50);
    wa_step(&f, "web animations: css transitions: the pause's step");
    check(wa_tr_records[0].paused && wa_tr_records[0].hold_ms == 150,
          "web animations: css transitions: the record holds where the pause did");
    /* Chrome g03: a seek moves the record's clock, held. */
    p2b_script(&f, "t.currentTime=250;assert(t.currentTime===250&&log.length===0,log.join());",
               "web animations: css transitions: a seek, nothing sent");
    check(wa_tr_records[0].paused && wa_tr_records[0].hold_ms == 250,
          "web animations: css transitions: the record holds at the seek");
    /* Chrome g04: finish puts it at its end — a paused one held there, as
     * finishing keeps a resolved hold time; the step sends its end at the
     * full duration, and it is relevant no more. */
    p2b_script(&f, "t.finish();assert(t.playState==='finished');", "web animations: css transitions: finish");
    check(wa_tr_records[0].paused && wa_tr_records[0].hold_ms == 300,
          "web animations: css transitions: the record at its end");
    p2b_advance(16);
    wa_step(&f, "web animations: css transitions: the finish's step");
    p2b_script(&f,
        "assert(log.join()==='transitionend:one:0.3',log.join());log.length=0;"
        "assert(document.getAnimations().indexOf(t)<0&&document.getAnimations()[0]===u);",
        "web animations: css transitions: its end, at the full duration; no longer listed");
    /* The record goes from the host's list finished: its CSSTransition
     * stays finished (Chrome g01). */
    wa_tr_remove(41);
    p2b_advance(16);
    wa_step(&f, "web animations: css transitions: the finished record goes");
    p2b_script(&f, "assert(t.playState==='finished',t.playState);",
               "web animations: css transitions: finished, not cancelled");
    /* Chrome g05: a cancel short of the end cancels the record where its
     * clock had reached, which its transitioncancel carries; once the host
     * lists it cancelled, nothing more is sent. */
    double at = (double)p2b_ms;
    p2b_script(&f,
        "const c=u.currentTime;u.cancel();"
        "assert(u.playState==='idle'&&document.getAnimations().indexOf(u)<0);",
        "web animations: css transitions: a script cancels one");
    check(wa_tr_records[0].state == OS64_DOM_TRANSITION_CANCELLED && wa_tr_records[0].cancel_ms == at &&
              wa_tr_records[0].start_ms == 1000,
          "web animations: css transitions: the record is cancelled then, where it had reached");
    p2b_advance(16);
    wa_step(&f, "web animations: css transitions: the cancel's step");
    p2b_advance(16);
    wa_css_version++;
    wa_step(&f, "web animations: css transitions: the step after");
    char want[96];
    snprintf(want, sizeof(want), "transitioncancel:two:%g", (at - 1000) / 1000);
    char script[256];
    snprintf(script, sizeof(script), "assert(log.join()==='%s',log.join());log.length=0;", want);
    p2b_script(&f, script, "web animations: css transitions: its cancel, once, at the time it had reached");
    /* Chrome t15 s07: finished, then cancelled before a step: cancelled,
     * its cancel at the full duration and no end. */
    wa_tr_remove(42);
    p2b_advance(100);
    os64_dom_css_transition_t *b = wa_tr_add(44, box, "color", (double)p2b_ms - 10, (double)p2b_ms, 0, 1000);
    wa_step(&f, "web animations: css transitions: another starts");
    p2b_script(&f, "log.length=0;globalThis.v=document.getElementById('box').getAnimations()[0];v.finish();v.cancel();",
               "web animations: css transitions: finished, then cancelled");
    check(b->state == OS64_DOM_TRANSITION_CANCELLED, "web animations: css transitions: a cancel at its end cancels it");
    p2b_advance(16);
    wa_step(&f, "web animations: css transitions: its step");
    p2b_script(&f, "assert(log.join()==='transitioncancel:box:1',log.join());log.length=0;",
               "web animations: css transitions: its cancel at the duration, and no end");
    /* Chrome g09: the host cancels one (a retarget): its CSSTransition is
     * idle when getAnimations next looks, and the new record is another. */
    wa_tr_remove(44);
    p2b_advance(100);
    os64_dom_css_transition_t *c = wa_tr_add(45, box, "color", (double)p2b_ms - 10, (double)p2b_ms, 0, 1000);
    wa_step(&f, "web animations: css transitions: one more starts");
    p2b_script(&f, "globalThis.w=document.getElementById('box').getAnimations()[0];assert(w.playState==='running');",
               "web animations: css transitions: its CSSTransition");
    c->state = OS64_DOM_TRANSITION_CANCELLED;
    c->cancel_ms = (double)p2b_ms;
    os64_dom_css_transition_t *d = wa_tr_add(46, box, "color", (double)p2b_ms, 0, 0, 1000);
    d->started = false;
    d->paused = true;
    d->state = OS64_DOM_TRANSITION_PENDING;
    p2b_script(&f,
        "const n=document.getElementById('box').getAnimations();"
        "assert(w.playState==='idle'&&n.length===1&&n[0]!==w,w.playState+' '+n.length);"
        "globalThis.x=n[0];"
        "assert(x.pending&&x.playState==='running'&&x.currentTime===0&&x.startTime===null,"
        "x.pending+' '+x.playState+' '+x.currentTime+' '+x.startTime);",
        "web animations: css transitions: the cancelled one idle, the new one pending");
    check(d->state == OS64_DOM_TRANSITION_RUNNING && d->paused && d->hold_ms == 0,
          "web animations: css transitions: the pending record held at 0 by its CSSTransition");
    p2b_advance(16);
    wa_step(&f, "web animations: css transitions: the new one's step");
    check(!d->paused && d->start_ms == (double)p2b_ms && d->rate == 1,
          "web animations: css transitions: its start is the step's");
    p2b_script(&f, "assert(!x.pending&&x.startTime!==null);", "web animations: css transitions: started");
    check(os64_dom_transitions_unlisted(f.binding) == 0, "web animations: css transitions: nothing went unlisted");
    fixture_free(&f);
}

/* The clocks the host hands over as it holds them: a record held when a
 * CSSTransition first sees it is held there; a held one is due no step
 * for its boundaries, while one running back is due where it reaches its
 * start; and a boundary a record crossed on the clock it ran on, held
 * since, is dated no later than the step that hears it; and a
 * CSSTransition paused at its end is ended, so its record going cancels
 * nothing. */
static void wa_tr_host_clocks(void)
{
    p2b_ms = 1300; p2b_us = 1300000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    const os64_html_node_t *one = wa_by_id(f.document->document, "one"), *two = wa_by_id(f.document->document, "two");
    os64_dom_css_transition_t *held = wa_tr_add(71, one, "opacity", 990, 1000, 0, 1000);
    held->paused = true;
    held->hold_ms = 120;
    p2b_script(&f,
        "const t=document.getElementById('one').getAnimations()[0];"
        "assert(t.playState==='paused'&&t.currentTime===120,t.playState+' '+t.currentTime);"
        "globalThis.log=[];for(const k of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(k,ev=>log.push(ev.type.slice(10)+':'+ev.target.id+':'+ev.elapsedTime));",
        "web animations: host clocks: held where the host holds it, at first sight");
    wa_step(&f, "web animations: host clocks: a listener's first step");
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX, "web animations: host clocks: a held one owes no step");
    fixture_free(&f);

    p2b_ms = 2000; p2b_us = 2000000;
    options = p2b_options(P2B_URL);
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    one = wa_by_id(f.document->document, "one");
    two = wa_by_id(f.document->document, "two");
    p2b_script(&f,
        "globalThis.log=[];for(const k of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(k,ev=>log.push(ev.type.slice(10)+':'+ev.target.id+':'+ev.elapsedTime));",
        "web animations: host clocks: a listener");
    /* At local 200 running back from 2000: its start reached at 2200. */
    os64_dom_css_transition_t *back = wa_tr_add(72, one, "opacity", 1890, 1900, 0, 300);
    back->rate = -1;
    back->start_ms = 2200;
    wa_step(&f, "web animations: host clocks: one running back is seen");
    check(os64_dom_web_animations_next(f.binding) == 2200,
          "web animations: host clocks: one running back is due where it reaches its start");
    p2b_ms = 2200; p2b_us = 2200000;
    wa_step(&f, "web animations: host clocks: back at its start");
    p2b_script(&f, "assert(log.join()==='run:one:0,start:one:0,end:one:0',log.join());log.length=0;",
               "web animations: host clocks: heard from idle, its end at its start");
    wa_tr_restyled_away(&f, 72, 2216, "web animations: host clocks: restyled away");
    /* Listed first, one held at its end since the last step, whose clock
     * would have reached it at 3300; listed second, one whose end is the
     * step's time. Both are dated at the step, composite order between. */
    p2b_ms = 2300; p2b_us = 2300000;
    os64_dom_css_transition_t *first = wa_tr_add(73, one, "opacity", 2290, 2300, 0, 1000);
    wa_tr_add(74, two, "opacity", 2290, 2300, 0, 300);
    wa_step(&f, "web animations: host clocks: two run");
    p2b_script(&f, "log.length=0;", "web animations: host clocks: started, the log starts again");
    first->paused = true;
    first->hold_ms = 1000;
    wa_css_version++;
    p2b_ms = 2600; p2b_us = 2600000;
    wa_step(&f, "web animations: host clocks: the held one's end and the other's");
    p2b_script(&f, "assert(log.join()==='end:one:1,end:two:0.3',log.join());",
               "web animations: host clocks: a crossing on the clock it ran on is dated at the step at latest");
    wa_tr_remove(73);
    wa_tr_remove(74);
    p2b_advance(16);
    wa_step(&f, "web animations: host clocks: they go");
    /* Paused and sought to its end: listed running at its end by its
     * clock, it is ended, so its record going cancels nothing and leaves
     * it paused. */
    p2b_ms = 2700; p2b_us = 2700000;
    wa_tr_add(75, one, "opacity", 2690, 2700, 0, 1000);
    wa_step(&f, "web animations: host clocks: another runs");
    p2b_script(&f, "log.length=0;globalThis.t=document.getElementById('one').getAnimations()[0];"
                   "t.pause();t.currentTime=1000;assert(t.playState==='paused',t.playState);",
               "web animations: host clocks: paused at its end");
    p2b_advance(16);
    wa_step(&f, "web animations: host clocks: the pause's step");
    wa_tr_remove(75);
    p2b_advance(16);
    wa_step(&f, "web animations: host clocks: its record goes");
    p2b_script(&f, "assert(t.playState==='paused'&&log.join()==='end:one:1',t.playState+' '+log.join());",
               "web animations: host clocks: ended by its clock, not cancelled when it goes");
    check(os64_dom_transitions_unlisted(f.binding) == 0, "web animations: host clocks: nothing unlisted");
    fixture_free(&f);
}

/* A script moves the clock between two steps, and each is asked of the
 * clock as it stands (Chrome t15, the kit's captures/t15.html). s01: seen
 * running at 50, paused there and set to 50, then cancelled by the style
 * at 110 before another step: a cancel at 50, not the end the clock last
 * seen would have reached. s03: a new one, with a delay, sought to 500 at
 * rate -1 before its first step: run, then start, both at that step,
 * though its clock places its start and its run ahead, then its end where
 * it runs back into its delay. s04: sought past its end at rate -1, its
 * end at the seek; still running back, so the style's cancel there leaves
 * its CSSTransition idle and sends nothing. */
static void wa_tr_script_clocks(void)
{
    p2b_ms = 3000; p2b_us = 3000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    const os64_html_node_t *one = wa_by_id(f.document->document, "one"), *two = wa_by_id(f.document->document, "two");
    p2b_script(&f,
        "globalThis.log=[];for(const k of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(k,ev=>log.push(ev.type.slice(10)+':'+ev.target.id+':'+ev.elapsedTime));",
        "web animations: script clocks: a listener");
    os64_dom_css_transition_t *r = wa_tr_add(81, one, "opacity", 2990, 3000, 0, 100);
    wa_step(&f, "web animations: script clocks: s01 runs");
    p2b_ms = 3050; p2b_us = 3050000;
    p2b_script(&f, "assert(log.join()==='run:one:0,start:one:0',log.join());log.length=0;"
                   "globalThis.t=document.getElementById('one').getAnimations()[0];t.pause();t.currentTime=50;",
               "web animations: script clocks: s01 paused at 50");
    check(r->paused && r->hold_ms == 50, "web animations: script clocks: s01's record held at 50");
    /* The style cancels it at 110, as libflow's tr_cancel does: where it
     * had reached, as a clock from then at rate 1. */
    r->state = OS64_DOM_TRANSITION_CANCELLED;
    r->cancel_ms = 3110;
    r->paused = false;
    r->rate = 1;
    r->start_ms = 3110 - r->hold_ms;
    wa_css_version++;
    p2b_ms = 3116; p2b_us = 3116000;
    wa_step(&f, "web animations: script clocks: s01's cancel is seen");
    p2b_script(&f, "assert(log.join()==='cancel:one:0.05'&&t.playState==='idle',log.join()+' '+t.playState);",
               "web animations: script clocks: s01 cancelled where its paused clock stood");
    wa_tr_remove(81);
    p2b_advance(16);
    wa_step(&f, "web animations: script clocks: s01 goes");

    p2b_ms = 4000; p2b_us = 4000000;
    r = wa_tr_add(82, one, "opacity", 3990, 0, 300, 1000);
    r->started = false;
    r->state = OS64_DOM_TRANSITION_PENDING;
    r->paused = true;
    p2b_script(&f, "log.length=0;globalThis.t=document.getElementById('one').getAnimations()[0];"
                   "t.currentTime=500;t.playbackRate=-1;",
               "web animations: script clocks: s03 sought to 500 at rate -1");
    p2b_advance(16);
    wa_step(&f, "web animations: script clocks: s03's first step");
    p2b_script(&f, "assert(log.join()==='run:one:0,start:one:0',log.join());log.length=0;",
               "web animations: script clocks: s03's run, then its start, at its first step");
    p2b_advance(400);
    wa_step(&f, "web animations: script clocks: s03 back in its delay");
    p2b_script(&f, "assert(log.join()==='end:one:0',log.join());log.length=0;",
               "web animations: script clocks: s03's end where it runs back into its delay");
    /* Run back to its start, finished there, the style cancels it: nothing
     * more (Chrome t13 r07). */
    wa_tr_restyled_away(&f, 82, p2b_ms + 200, "web animations: script clocks: s03 restyled away");

    p2b_ms = 5000; p2b_us = 5000000;
    /* On the other element: s03's CSSTransition, finished at its start,
     * still fills backwards and so is still listed on its own. */
    r = wa_tr_add(83, two, "opacity", 4990, 5000, 0, 1000);
    wa_step(&f, "web animations: script clocks: s04 runs");
    /* No step is due until its end, so the script at 5400 reads the
     * timeline as 5000's step left it: 1500 there is 1100 at 5400. */
    p2b_ms = 5400; p2b_us = 5400000;
    p2b_script(&f, "log.length=0;globalThis.t=document.getElementById('two').getAnimations()[0];"
                   "t.playbackRate=-1;t.currentTime=1500;",
               "web animations: script clocks: s04 sought past its end at rate -1");
    p2b_advance(16);
    wa_step(&f, "web animations: script clocks: s04's seek is seen");
    p2b_script(&f, "assert(log.join()==='end:two:1'&&t.playState==='running',log.join()+' '+t.playState);"
                   "log.length=0;",
               "web animations: script clocks: s04's end at the seek, still running back");
    /* The style cancels it at 5440, still past its end (libflow's
     * tr_cancel: where it had reached, at rate 1). */
    double local = (5440 - r->start_ms) * r->rate;
    r->state = OS64_DOM_TRANSITION_CANCELLED;
    r->cancel_ms = 5440;
    r->rate = 1;
    r->start_ms = 5440 - local;
    wa_css_version++;
    p2b_ms = 5456; p2b_us = 5456000;
    wa_step(&f, "web animations: script clocks: s04's cancel is seen");
    p2b_script(&f, "assert(log.length===0&&t.playState==='idle',log.join()+' '+t.playState);",
               "web animations: script clocks: s04 restyled while running back past its end goes idle, unheard");
    wa_tr_remove(83);
    p2b_advance(16);
    wa_step(&f, "web animations: script clocks: s04 goes");

    /* s04 again, its record gone from the list with no cancel listed (a
     * frame settled it while no step was owed): its CSSTransition is
     * judged by its last listing, running back past its end and so not
     * over, and is cancelled, idle as in Chrome. */
    p2b_advance(100);
    r = wa_tr_add(88, two, "opacity", (double)p2b_ms - 10, (double)p2b_ms, 0, 1000);
    wa_step(&f, "web animations: script clocks: s04, unlisted, runs");
    p2b_script(&f, "log.length=0;globalThis.t=document.getElementById('two').getAnimations()[0];"
                   "t.playbackRate=-1;t.currentTime=1100;",
               "web animations: script clocks: s04, unlisted, sought past its end at rate -1");
    p2b_advance(16);
    wa_step(&f, "web animations: script clocks: s04, unlisted, its seek is seen");
    p2b_script(&f, "assert(log.join()==='end:two:1'&&t.playState==='running',log.join()+' '+t.playState);",
               "web animations: script clocks: s04, unlisted, its end, still running back");
    wa_tr_remove(88);
    wa_css_version++;
    p2b_advance(16);
    wa_step(&f, "web animations: script clocks: s04, unlisted, goes");
    p2b_script(&f, "assert(t.playState==='idle',t.playState);",
               "web animations: script clocks: s04, unlisted, its CSSTransition cancelled");

    /* A script's own cancel of a clock it reversed (Chrome t15 s05, s05b,
     * s06): sought to 1100 at rate -1 and cancelled before a step, its
     * cancel at 1.1; sought there, a step sending its end, then cancelled,
     * nothing more (g06's shape, run back); sought to 0 and cancelled,
     * its cancel at 0. Each cancelled, none finished. */
    static const struct {
        const char *name, *seek, *then;
        bool step_between;
        const char *heard;
    } cancels[] = {
        {"s05", "t.playbackRate=-1;t.currentTime=1100;", "t.cancel();", false, "cancel:two:1.1"},
        {"s05b", "t.playbackRate=-1;t.currentTime=1100;", "t.cancel();", true, ""},
        {"s06", "t.playbackRate=-1;t.currentTime=0;", "t.cancel();", false, "cancel:two:0"},
    };
    for (int k = 0; k < 3; k++) {
        char what[160], script[512];
        p2b_advance(100);
        r = wa_tr_add(85 + k, two, "opacity", (double)p2b_ms - 10, (double)p2b_ms, 0, 1000);
        snprintf(what, sizeof(what), "web animations: script clocks: %s runs", cancels[k].name);
        wa_step(&f, what);
        snprintf(script, sizeof(script),
                 "log.length=0;globalThis.t=document.getElementById('two').getAnimations()[0];%s%s",
                 cancels[k].seek, cancels[k].step_between ? "" : cancels[k].then);
        snprintf(what, sizeof(what), "web animations: script clocks: %s sought", cancels[k].name);
        p2b_script(&f, script, what);
        if (cancels[k].step_between) {
            p2b_advance(16);
            snprintf(what, sizeof(what), "web animations: script clocks: %s's seek is seen", cancels[k].name);
            wa_step(&f, what);
            snprintf(script, sizeof(script),
                     "assert(log.join()==='end:two:1',log.join());log.length=0;%s", cancels[k].then);
            snprintf(what, sizeof(what), "web animations: script clocks: %s's end, then its cancel", cancels[k].name);
            p2b_script(&f, script, what);
        }
        snprintf(what, sizeof(what), "web animations: script clocks: %s's record cancelled", cancels[k].name);
        check(r->state == OS64_DOM_TRANSITION_CANCELLED, what);
        p2b_advance(16);
        snprintf(what, sizeof(what), "web animations: script clocks: %s's cancel is seen", cancels[k].name);
        wa_step(&f, what);
        snprintf(script, sizeof(script), "assert(log.join()==='%s'&&t.playState==='idle',log.join()+' '+t.playState);",
                 cancels[k].heard);
        snprintf(what, sizeof(what), "web animations: script clocks: %s heard", cancels[k].name);
        p2b_script(&f, script, what);
        wa_tr_remove(85 + k);
        p2b_advance(16);
        snprintf(what, sizeof(what), "web animations: script clocks: %s goes", cancels[k].name);
        wa_step(&f, what);
    }
    check(os64_dom_transitions_unlisted(f.binding) == 0, "web animations: script clocks: nothing unlisted");
    fixture_free(&f);
}

/* A CSSTransition at another rate or run back (TRANSITIONS.md § 7's
 * table; Chrome t13): the step's events by the clock its script gives the
 * record, with the elapsed times Chrome 159 gives them. */
static void wa_tr_rates(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    const os64_html_node_t *one = wa_by_id(f.document->document, "one"), *two = wa_by_id(f.document->document, "two"),
                           *box = wa_by_id(f.document->document, "box");
    p2b_script(&f,
        "globalThis.log=[];for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type.slice(10)+':'+ev.target.id+':'+ev.elapsedTime));"
        "globalThis.of=id=>document.getElementById(id).getAnimations()[0];",
        "web animations: css transition rates: a listener");
    /* r01: rate 2 from its start, its end at half its duration. Beside it
     * one at rate 1 listed first whose end comes later: one step past both
     * ends sends the faster one's first, by when each crossed. (A script
     * runs on the timeline's time as the last step left it, so each one
     * here follows a step at its time.) */
    wa_tr_add(51, two, "width", 990, 1000, 0, 600);
    wa_tr_add(52, one, "width", 990, 1000, 0, 1000);
    wa_step(&f, "web animations: css transition rates: the first look");
    p2b_script(&f, "log.length=0;const t=of('one');t.playbackRate=2;assert(t.currentTime===0&&t.playbackRate===2);",
               "web animations: css transition rates: rate 2");
    check(wa_tr_records[1].rate == 2 && wa_tr_records[1].start_ms == 1000,
          "web animations: css transition rates: the record takes the rate");
    p2b_ms = 1016; p2b_us = 1016000;
    wa_step(&f, "web animations: css transition rates: the rate's step");
    p2b_ms = 1700; p2b_us = 1700000;
    wa_step(&f, "web animations: css transition rates: past both ends");
    p2b_script(&f, "assert(log.join()==='end:one:1,end:two:0.6',log.join());log.length=0;",
               "web animations: css transition rates: the end at half the duration, first (Chrome r01)");
    wa_tr_remove(51);
    wa_tr_remove(52);
    /* Each one's start where its delay ends, the faster one's at half
     * its delay: one step past both sends it first. */
    p2b_ms = 1800; p2b_us = 1800000;
    wa_tr_add(58, two, "width", 1790, 1800, 200, 1000);
    wa_tr_add(59, one, "width", 1790, 1800, 300, 1000);
    wa_step(&f, "web animations: css transition rates: two delayed");
    p2b_script(&f, "log.length=0;of('one').playbackRate=2;", "web animations: css transition rates: one at rate 2");
    p2b_ms = 1816; p2b_us = 1816000;
    wa_step(&f, "web animations: css transition rates: the rate's step again");
    p2b_ms = 2050; p2b_us = 2050000;
    wa_step(&f, "web animations: css transition rates: past both delays");
    p2b_script(&f, "assert(log.join()==='start:one:0,start:two:0',log.join());log.length=0;",
               "web animations: css transition rates: the start at half the delay, first");
    p2b_script(&f, "for(const a of document.getAnimations())a.cancel();", "web animations: css transition rates: done with them");
    p2b_ms = 2066; p2b_us = 2066000;
    wa_step(&f, "web animations: css transition rates: their cancels' step");
    wa_tr_remove(58);
    wa_tr_remove(59);
    p2b_ms = 2082; p2b_us = 2082000;
    wa_step(&f, "web animations: css transition rates: they go");
    p2b_script(&f, "log.length=0;", "web animations: css transition rates: the log starts again");
    /* r02: reversed at 400 with no delay: back to its start, where its
     * end is sent at elapsed 0 (active to before), and it is finished
     * there. */
    p2b_ms = 2100; p2b_us = 2100000;
    wa_tr_add(53, box, "width", 2090, 2100, 0, 1000);
    wa_step(&f, "web animations: css transition rates: r02 starts");
    /* A running object keeps the steps coming, so each script below runs
     * at the time of the step before it. */
    p2b_script(&f, "globalThis.t=of('box');", "web animations: css transition rates: r02 its object");
    p2b_ms = 2500; p2b_us = 2500000;
    wa_step(&f, "web animations: css transition rates: r02 at 400");
    p2b_script(&f, "log.length=0;t.reverse();assert(t.pending&&t.currentTime===400,t.pending+' '+t.currentTime);",
               "web animations: css transition rates: r02 reversed at 400");
    p2b_ms = 2516; p2b_us = 2516000;
    wa_step(&f, "web animations: css transition rates: r02 the reverse's step");
    check(wa_tr_records[0].rate == -1, "web animations: css transition rates: r02 the record runs back");
    p2b_ms = 2700; p2b_us = 2700000;
    wa_step(&f, "web animations: css transition rates: r02 on the way back");
    p2b_script(&f, "assert(log.length===0,log.join());", "web animations: css transition rates: r02 nothing on the way");
    p2b_ms = 2932; p2b_us = 2932000;
    wa_step(&f, "web animations: css transition rates: r02 back at its start");
    p2b_script(&f,
        "assert(log.join()==='end:box:0',log.join());log.length=0;"
        "assert(t.playState==='finished'&&t.currentTime===0&&t.playbackRate===-1,t.playState+' '+t.currentTime);"
        "assert(document.getElementById('box').getAnimations()[0]===t,'still listed: filling backwards');",
        "web animations: css transition rates: r02 its end at 0, finished at its start (Chrome r02)");
    /* r07: the style then cancels its transition: the CSSTransition stays
     * finished and nothing is sent (Chrome t13 r07). */
    p2b_script(&f, "globalThis.done='';t.finished.then(()=>done+='resolved',()=>done+='rejected');",
               "web animations: css transition rates: r07 its finished promise");
    wa_tr_records[0].state = OS64_DOM_TRANSITION_CANCELLED;
    wa_tr_records[0].cancel_ms = 3000;
    wa_css_version++;
    p2b_ms = 3000; p2b_us = 3000000;
    wa_step(&f, "web animations: css transition rates: r07 the style's cancel");
    p2b_script(&f,
        "assert(log.length===0,log.join());"
        "assert(t.playState==='finished'&&done==='resolved',t.playState+' '+done);",
        "web animations: css transition rates: r07 finished, no cancel");
    wa_tr_remove(53);
    /* r03: finished, then reversed: after to active (its start at the full
     * duration), then back to before (its end at 0). */
    p2b_ms = 3100; p2b_us = 3100000;
    wa_tr_add(54, box, "width", 3090, 3100, 0, 1000);
    wa_step(&f, "web animations: css transition rates: r03 starts");
    p2b_ms = 3200; p2b_us = 3200000;
    p2b_script(&f, "log.length=0;globalThis.t=of('box');t.finish();", "web animations: css transition rates: r03 finish");
    wa_step(&f, "web animations: css transition rates: r03 the finish's step");
    p2b_script(&f, "assert(log.join()==='end:box:1',log.join());log.length=0;t.reverse();",
               "web animations: css transition rates: r03 its end, then reversed");
    p2b_ms = 3300; p2b_us = 3300000;
    wa_step(&f, "web animations: css transition rates: r03 the reverse's step");
    p2b_ms = 3316; p2b_us = 3316000;
    wa_step(&f, "web animations: css transition rates: r03 running back");
    p2b_script(&f, "assert(log.join()==='start:box:1',log.join());log.length=0;",
               "web animations: css transition rates: r03 after to active: its start at the full duration");
    p2b_ms = 4400; p2b_us = 4400000;
    wa_step(&f, "web animations: css transition rates: r03 back at its start");
    p2b_script(&f, "assert(log.join()==='end:box:0',log.join());log.length=0;",
               "web animations: css transition rates: r03 active to before: its end at 0 (Chrome r03)");
    wa_tr_restyled_away(&f, 54, 4500, "web animations: css transition rates: r03 restyled away");
    /* r04: a 300 ms delay; finished, then reversed into its delay at once:
     * after to before, its start at the full duration and its end at 0. */
    p2b_ms = 5000; p2b_us = 5000000;
    wa_tr_add(55, box, "width", 4990, 5000, 300, 1000);
    wa_step(&f, "web animations: css transition rates: r04 made");
    p2b_ms = 5100; p2b_us = 5100000;
    p2b_script(&f, "log.length=0;globalThis.t=of('box');t.finish();", "web animations: css transition rates: r04 finish");
    wa_step(&f, "web animations: css transition rates: r04 the finish's step");
    p2b_script(&f, "assert(log.join()==='start:box:0,end:box:1',log.join());log.length=0;",
               "web animations: css transition rates: r04 before to after: start and end");
    p2b_ms = 5200; p2b_us = 5200000;
    p2b_script(&f, "t.reverse();t.currentTime=100;", "web animations: css transition rates: r04 into its delay");
    wa_step(&f, "web animations: css transition rates: r04 the step");
    p2b_ms = 5216; p2b_us = 5216000;
    wa_step(&f, "web animations: css transition rates: r04 the step after");
    p2b_script(&f, "assert(log.join()==='start:box:1,end:box:0',log.join());log.length=0;",
               "web animations: css transition rates: r04 after to before (Chrome r04)");
    wa_tr_restyled_away(&f, 55, 5300, "web animations: css transition rates: r04 restyled away");
    /* r05: a 300 ms delay, reversed at local 600: its end where the delay
     * ends, at 0; it runs on back through the delay. */
    p2b_ms = 6000; p2b_us = 6000000;
    wa_tr_add(56, box, "width", 5990, 6000, 300, 1000);
    wa_step(&f, "web animations: css transition rates: r05 made");
    p2b_script(&f, "globalThis.t=of('box');", "web animations: css transition rates: r05 its object");
    p2b_ms = 6400; p2b_us = 6400000;
    wa_step(&f, "web animations: css transition rates: r05 in its active interval");
    p2b_ms = 6600; p2b_us = 6600000;
    wa_step(&f, "web animations: css transition rates: r05 at local 600");
    p2b_script(&f, "log.length=0;t.reverse();assert(t.currentTime===600,String(t.currentTime));",
               "web animations: css transition rates: r05 reversed");
    p2b_ms = 6616; p2b_us = 6616000;
    wa_step(&f, "web animations: css transition rates: r05 the reverse's step");
    p2b_ms = 6800; p2b_us = 6800000;
    wa_step(&f, "web animations: css transition rates: r05 still active");
    p2b_script(&f, "assert(log.length===0,log.join());", "web animations: css transition rates: r05 nothing yet");
    p2b_ms = 6932; p2b_us = 6932000;
    wa_step(&f, "web animations: css transition rates: r05 back in its delay");
    p2b_script(&f, "assert(log.join()==='end:box:0',log.join());log.length=0;",
               "web animations: css transition rates: r05 its end where its delay ends (Chrome r05)");
    p2b_ms = 7300; p2b_us = 7300000;
    wa_step(&f, "web animations: css transition rates: r05 at its start");
    p2b_script(&f, "assert(log.length===0&&t.playState==='finished',log.join()+' '+t.playState);",
               "web animations: css transition rates: r05 nothing more, finished");
    wa_tr_restyled_away(&f, 56, 7400, "web animations: css transition rates: r05 restyled away");
    /* r06: a -300 ms delay, reversed at local 200: back to 0, which is in
     * its active interval going forwards and before it going back: its end
     * at the interval's start, 0.3. */
    p2b_ms = 8000; p2b_us = 8000000;
    wa_tr_add(57, box, "width", 7990, 8000, -300, 1000);
    wa_step(&f, "web animations: css transition rates: r06 made");
    p2b_script(&f, "globalThis.t=of('box');", "web animations: css transition rates: r06 its object");
    p2b_ms = 8200; p2b_us = 8200000;
    wa_step(&f, "web animations: css transition rates: r06 at local 200");
    p2b_script(&f, "log.length=0;t.reverse();assert(t.currentTime===200,String(t.currentTime));",
               "web animations: css transition rates: r06 reversed");
    p2b_ms = 8216; p2b_us = 8216000;
    wa_step(&f, "web animations: css transition rates: r06 the reverse's step");
    p2b_ms = 8432; p2b_us = 8432000;
    wa_step(&f, "web animations: css transition rates: r06 back at its start");
    p2b_script(&f, "assert(log.join()==='end:box:0.3',log.join());log.length=0;",
               "web animations: css transition rates: r06 its end at 0.3 (Chrome r06)");
    wa_tr_restyled_away(&f, 57, 8500, "web animations: css transition rates: r06 restyled away");
    check(os64_dom_transitions_unlisted(f.binding) == 0, "web animations: css transition rates: nothing went unlisted");
    fixture_free(&f);
}

/* A transition the host finishes by itself (a zoom, the animations turned
 * off: TRANSITIONS.md § 7) finishes its CSSTransition, running or held:
 * its finished promise resolves, it leaves getAnimations(), and when the
 * record goes nothing is cancelled. */
static void wa_tr_host_finish(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    const os64_html_node_t *one = wa_by_id(f.document->document, "one"), *two = wa_by_id(f.document->document, "two");
    wa_tr_add(61, one, "width", 990, 1000, 0, 1000);
    wa_tr_add(62, two, "width", 990, 1000, 0, 1000);
    p2b_ms = 1100; p2b_us = 1100000;
    p2b_script(&f,
        "globalThis.log=[];for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type.slice(10)+':'+ev.target.id+':'+ev.elapsedTime));"
        "globalThis.done=[];globalThis.t=document.getElementById('one').getAnimations()[0];"
        "globalThis.u=document.getElementById('two').getAnimations()[0];u.pause();"
        "t.finished.then(()=>done.push('t'),()=>done.push('t rejected'));"
        "u.finished.then(()=>done.push('u'),()=>done.push('u rejected'));"
        "t.oncancel=u.oncancel=ev=>done.push('cancel');",
        "web animations: css transitions host finish: two wrapped, one held");
    wa_step(&f, "web animations: css transitions host finish: their step");
    p2b_script(&f, "log.length=0;", "web animations: css transitions host finish: the log starts again");
    /* The zoom at 1200: both records finished there, as libflow's
     * tr_finish leaves one. */
    for (int32_t i = 0; i < 2; i++) {
        wa_tr_records[i].state = OS64_DOM_TRANSITION_FINISHED;
        wa_tr_records[i].paused = false;
        wa_tr_records[i].rate = 1;
        wa_tr_records[i].start_ms = 1200 - 1000;
    }
    wa_css_version++;
    p2b_ms = 1200; p2b_us = 1200000;
    p2b_script(&f,
        "assert(document.getAnimations().length===0,'listed: '+document.getAnimations().length);"
        "assert(t.playState==='finished'&&u.playState==='finished',t.playState+' '+u.playState);",
        "web animations: css transitions host finish: getAnimations finishes them, and lists neither");
    p2b_ms = 1216; p2b_us = 1216000;
    wa_step(&f, "web animations: css transitions host finish: the step");
    p2b_script(&f,
        "assert(t.playState==='finished'&&u.playState==='finished'&&t.currentTime===1000&&u.currentTime===1000,"
        "t.playState+' '+t.currentTime+' '+u.playState+' '+u.currentTime);",
        "web animations: css transitions host finish: both at their end");
    /* The records go: nothing is cancelled. */
    wa_tr_remove(61);
    wa_tr_remove(62);
    p2b_ms = 1232; p2b_us = 1232000;
    wa_step(&f, "web animations: css transitions host finish: the records go");
    p2b_script(&f,
        "assert(t.playState==='finished'&&u.playState==='finished',t.playState+' '+u.playState);"
        "assert(done.join()==='t,u',done.join());assert(!log.some(s=>s.startsWith('cancel')),log.join());",
        "web animations: css transitions host finish: finished, resolved, not cancelled");
    /* The same zoom with no getAnimations() before the step: the step
     * finishes the CSSTransition itself. */
    wa_tr_add(63, one, "width", 1290, 1300, 0, 1000);
    p2b_ms = 1400; p2b_us = 1400000;
    p2b_script(&f, "globalThis.v=document.getElementById('one').getAnimations()[0];assert(v.playState==='running');",
               "web animations: css transitions host finish: another");
    wa_tr_records[0].state = OS64_DOM_TRANSITION_FINISHED;
    wa_tr_records[0].start_ms = 1500 - 1000;
    wa_css_version++;
    p2b_ms = 1500; p2b_us = 1500000;
    wa_step(&f, "web animations: css transitions host finish: the zoom's step");
    p2b_script(&f, "assert(v.playState==='finished'&&v.currentTime===1000,v.playState+' '+v.currentTime);",
               "web animations: css transitions host finish: the step finishes it");
    wa_tr_remove(63);
    fixture_free(&f);
}

/* A cancel is judged when the host made it, not when a step looks: a
 * transition of 100 ms the style cancelled at 90 and looked at first at
 * 112 has its CSSTransition cancelled (idle, rejected, its
 * transitioncancel), though by then its own clock has run past its end;
 * one that ended at 100 and was cancelled at 105, looked at at 112, stays
 * finished and owes its end, not a cancel. */
static void wa_tr_late_cancel(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    const os64_html_node_t *one = wa_by_id(f.document->document, "one"), *two = wa_by_id(f.document->document, "two");
    p2b_script(&f,
        "globalThis.log=[];for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
        "document.addEventListener(t,ev=>log.push(ev.type.slice(10)+':'+ev.target.id+':'+ev.elapsedTime));"
        "globalThis.done=[];",
        "web animations: css transitions late cancel: a listener");
    for (int32_t k = 0; k < 2; k++) {
        const os64_html_node_t *el = k == 0 ? one : two;
        uint64_t id = k == 0 ? 71 : 72;
        double base = k == 0 ? 1000 : 2000, cut = k == 0 ? 90 : 105;
        p2b_ms = (uint64_t)base; p2b_us = p2b_ms * 1000;
        wa_tr_add(id, el, "width", base - 10, base, 0, 100);
        wa_step(&f, "web animations: css transitions late cancel: made");
        p2b_script(&f,
            k == 0 ? "globalThis.t=document.getElementById('one').getAnimations()[0];"
                     "t.finished.then(()=>done.push('t'),()=>done.push('t rejected'));log.length=0;"
                   : "globalThis.t=document.getElementById('two').getAnimations()[0];"
                     "t.finished.then(()=>done.push('u'),()=>done.push('u rejected'));log.length=0;",
            "web animations: css transitions late cancel: its object");
        p2b_ms = (uint64_t)base + 80; p2b_us = p2b_ms * 1000;
        wa_step(&f, "web animations: css transitions late cancel: running");
        wa_tr_records[wa_tr_n - 1].state = OS64_DOM_TRANSITION_CANCELLED;
        wa_tr_records[wa_tr_n - 1].cancel_ms = base + cut;
        wa_css_version++;
        p2b_ms = (uint64_t)base + 112; p2b_us = p2b_ms * 1000;
        wa_step(&f, "web animations: css transitions late cancel: the step past its end");
        p2b_script(&f,
            k == 0 ? "assert(t.playState==='idle',t.playState);"
                     "assert(log.join()==='cancel:one:0.09',log.join());"
                   : "assert(t.playState==='finished'&&t.currentTime===100,t.playState+' '+t.currentTime);"
                     "assert(log.join()==='end:two:0.1',log.join());",
            k == 0 ? "web animations: css transitions late cancel: cancelled at 90, idle and its cancel"
                   : "web animations: css transitions late cancel: ended at 100, finished and its end");
        wa_tr_remove(id);
        p2b_ms = (uint64_t)base + 128; p2b_us = p2b_ms * 1000;
        wa_step(&f, "web animations: css transitions late cancel: gone");
    }
    p2b_script(&f, "assert(done.join()==='t rejected,u',done.join());",
               "web animations: css transitions late cancel: rejected, then resolved");
    check(os64_dom_transitions_unlisted(f.binding) == 0, "web animations: css transitions late cancel: nothing unlisted");
    fixture_free(&f);
}

/* Refuse each result-array allocation: queued animation references must be
 * released on both successful enumeration and an interrupted query. */
static void wa_query_refusals(void)
{
    size_t cuts = 0;
    os64_dom_options_t options = p2b_options(P2B_URL);
    for (size_t cut = 0; cut <= cuts; ++cut) {
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) break;
        p2b_script(&f, "for(let i=0;i<16;i++)document.getElementById('box').animate({opacity:[0,1]},1000)",
                   "animation query: populate before refusing allocations");
        size_t reached = 0;
        check(engine_sweep_run(&f, "globalThis.queried=document.getAnimations()", cut, &reached) == 0,
              "animation query: allocation probe runs");
        if (cut == 0) {
            cuts = reached;
            p2b_script(&f, "assert(queried.length===16)", "animation query: positive baseline");
        } else {
            dom_sweeps++;
            check(reached >= cut, "animation query: refusal point reached");
        }
        fixture_free(&f);
    }
    printf("Animation query allocation cuts: %zu\n", cuts);
}

/* Replacement holds a candidate snapshot while queuing removal events.
 * Refuse update-step allocations to check cleanup of partially built work. */
static void wa_replacement_refusals(void)
{
    size_t cuts = 0;
    os64_dom_options_t options = p2b_options(P2B_URL);
    for (size_t cut = 0; cut <= cuts; ++cut) {
        p2b_ms = 1000; p2b_us = 1000000;
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) break;
        p2b_script(&f,
            "globalThis.removals=0;globalThis.old=document.getElementById('box').animate({opacity:[0,1]},{duration:10,fill:'forwards'});"
            "old.finish();old.onremove=()=>removals++;"
            "globalThis.later=document.getElementById('box').animate({opacity:[1,0]},{duration:10,fill:'forwards'});later.finish();",
            "animation replacement: populate before allocation refusals");
        p2b_advance(20);
        size_t start = attempts;
        if (cut != 0) cut_arm(&engine_cut, start + cut);
        os64_js_outcome_t out;
        bool ran = os64_dom_web_animations_update(f.binding, p2b_ms, OS64_DOM_FRAME_NOW, &out);
        cut_disarm(&engine_cut);
        size_t reached = attempts - start;
        check(ran, "animation replacement: update attempted");
        if (cut == 0) {
            cuts = reached;
            check(out.status == OS64_JS_OK, "animation replacement: positive update");
            p2b_script(&f, "assert(old.replaceState==='removed'&&removals===1&&later.replaceState==='active')",
                       "animation replacement: positive baseline");
        } else {
            dom_sweeps++;
            check(reached >= cut, "animation replacement: refusal point reached");
        }
        fixture_free(&f);
    }
    printf("Animation replacement allocation cuts: %zu\n", cuts);
}

/* With Modern Web off, scripts can still register listeners by name.
 * Neither CSS event interface is installed in that realm. */
static void wa_classic_listeners(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    options.modern = false;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    wa_tr_install(&f);
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    wa_css_add(7, box, "pulse", 1000, 100, 0, 1);
    wa_tr_add(8, box, "opacity", 1000, 1016, 0, 100);
    p2b_script(&f, "var heard=0; document.addEventListener('animationend',()=>heard++);",
               "classic CSS: animation listener registered");
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX,
          "classic CSS: animation listener cannot request a missing event interface");
    p2b_script(&f, "document.addEventListener('transitionrun',()=>heard++);",
               "classic CSS: transition listener registered");
    check(os64_dom_web_animations_next(f.binding) == UINT64_MAX,
          "classic CSS: transition listener cannot request a missing event interface");
    os64_js_outcome_t out;
    (void)os64_dom_web_animations_update(f.binding, 1200, OS64_DOM_FRAME_NOW, &out);
    p2b_script(&f, "if(heard)throw Error('unexpected CSS event')", "classic CSS: no internal events dispatched");
    fixture_free(&f);
}

static void dom_webanimation_cases(void)
{
    wa_classic_listeners();
    wa_composite();
    wa_x_key();
    wa_running();
    wa_procedures();
    wa_collection();
    wa_frame_time();
    wa_effects();
    wa_replace();
    wa_css();
    wa_css_events();
    wa_css_late_listener();
    wa_css_pending();
    wa_css_take_over();
    wa_tr_events();
    wa_tr_seeding();
    wa_tr_seeding_listed();
    wa_tr_legacy();
    wa_tr_objects();
    wa_tr_host_clocks();
    wa_tr_script_clocks();
    wa_tr_rates();
    wa_tr_host_finish();
    wa_tr_late_cancel();
    wa_query_refusals();
    wa_replacement_refusals();
}
