/* A MEMBER RUNS IN THE REALM IT WAS MADE IN (patch 0051,
 * JS_NewCFunctionDataOwnRealm): libdom's methods, accessors and its Image
 * and Event constructors are handed their own realm's context whoever calls
 * them, so what they make, throw and return is their window's. The
 * child-install fixture's frame is published to its parent as W, and each
 * family is asked twice: by the parent through W, and by the frame of its
 * own window. Run by --own-realm. */

#define OWN_REALM_FAMILIES(W) \
    "var w=" W ";" \
    "var r=w.document.createRange();assert(r instanceof w.Range,'range is the frame\\'s');" \
    "var l=w.document.querySelectorAll('p');assert(l instanceof w.NodeList,'list is the frame\\'s');" \
    "var c=w.document.createElement('canvas');w.document.body.appendChild(c);" \
    "var g=c.getContext('2d');assert(g instanceof w.CanvasRenderingContext2D&&c.getContext('2d')===g,'kept view');" \
    "assert(g.fillRect===w.CanvasRenderingContext2D.prototype.fillRect,'its methods are the frame\\'s');" \
    "try{w.document.createElement('');assert(false,'no throw')}catch(e){" \
    "assert(e instanceof w.DOMException&&e.name==='InvalidCharacterError','DOMException is the frame\\'s')}" \
    "try{w.document.body.appendChild(1);assert(false,'no TypeError')}catch(e){" \
    "assert(e instanceof w.TypeError,'TypeError is the frame\\'s')}" \
    "var i=new w.Image();assert(i instanceof w.HTMLImageElement&&i.ownerDocument===w.document,'Image');" \
    "try{new w.Image(Symbol());assert(false,'no Image TypeError')}catch(e){" \
    "assert(e instanceof w.TypeError,'Image\\'s conversion error is the frame\\'s')}" \
    "var v=new w.Event('x');assert(v instanceof w.Event,'Event');" \
    "assert(w.AbortSignal.timeout(100000) instanceof w.AbortSignal,'a made signal is the frame\\'s');" \
    "function te(f,m){try{f();assert(false,'no throw')}catch(e){assert(e instanceof w.TypeError,m+': '+e)}}" \
    "function own(o,n){return Object.getOwnPropertyDescriptor(o,n)}" \
    "te(()=>new w.Event(),'Event\\'s missing type');" \
    "te(()=>{c.width=Symbol()},'an accessor\\'s setter');" \
    "te(()=>own(w.Event.prototype,'type').get.call({}),'an accessor\\'s getter');" \
    "te(()=>w.CSS.escape(),'CSS.escape');" \
    "te(()=>own(w.AbortSignal.prototype,'onabort').get.call({}),'a named handler\\'s getter');" \
    "te(()=>own(w.AbortSignal.prototype,'onabort').set.call({},null),'a named handler\\'s setter');" \
    "te(()=>{w.document.createElement('div').scrollTop=Symbol()},'a scroll setter');" \
    "te(()=>own(w.Function.prototype,'arguments').get.call(1),'the legacy arguments getter');" \
    "assert(Object.getPrototypeOf(new w.Headers([['a','b']]).entries().next())===w.Object.prototype," \
    "'an iterator\\'s next makes the frame\\'s result');"

static void dom_own_realm_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; ++policy) {
        ChildInstallFixture f;
        if (!child_install_open(&f, policy, true)) {
            child_install_close(&f, policy);
            continue;
        }
        os64_js_outcome_t out;
        f.pending = child_install_document();
        os64_dom_child_t child = child_install_attempt(&f, &out);
        check(child.state == OS64_DOM_CHILD_ACTIVE && child.consumed, "own realm: the frame installed");
        child_install_unconsumed(&f.pending, child);
        if (child.state == OS64_DOM_CHILD_ACTIVE) {
            child_install_publish(&f, child, "W");
            realm_script(f.parent, STORAGE_ASSERT OWN_REALM_FAMILIES("W")
                "assert(!(r instanceof Range)&&!(l instanceof NodeList)&&!(v instanceof Event),"
                "'not the parent\\'s objects');"
                "try{W.document.createElement('')}catch(e){assert(!(e instanceof DOMException),"
                "'not the parent\\'s DOMException')}"
                "try{W.document.body.appendChild(1)}catch(e){assert(!(e instanceof TypeError),"
                "'not the parent\\'s TypeError')}",
                "own realm: the parent's call of a frame's members makes, throws and keeps the frame's");
            realm_script(child.realm, STORAGE_ASSERT OWN_REALM_FAMILIES("window"),
                         "own realm: the frame's own call of its members, unchanged");
            /* A parent member applied to the frame's objects runs in the
             * parent's realm: the body's realm is the function's. */
            realm_script(f.parent, STORAGE_ASSERT
                "var made=Document.prototype.createRange.call(W.document);"
                "assert(made instanceof Range&&!(made instanceof W.Range),'the parent member makes the parent\\'s');"
                "try{Document.prototype.createElement.call(W.document,'');assert(false,'no throw')}catch(e){"
                "assert(e instanceof DOMException&&!(e instanceof W.DOMException),"
                "'the parent member throws the parent\\'s')}",
                "own realm: a parent member called on the frame's document makes and throws the parent's");
        }
        child_install_close(&f, policy);
    }
}
