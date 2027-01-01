/* A MEMBER RUNS IN THE REALM IT WAS MADE IN (patch 0051,
 * JS_NewCFunctionDataOwnRealm): libdom's methods, accessors, its Image
 * and Event constructors and its interfaces with no constructor are handed
 * their own realm's context whoever calls them, so what they make, throw
 * and return is their window's. The child-install fixture's frame is
 * published to its parent as W, and each family is asked twice: by the
 * parent through W, and by the frame of its own window. The [CEReactions]
 * trampoline, a caller outside the cluster and the words of an interface
 * with no constructor have cases of their own below. Run by --own-realm.
 *
 * A member taken off a prototype is called through the asking script's own
 * Reflect.apply, never the frame's Function.prototype.call: that is a C
 * function of the frame's realm, so it would hand the member the frame's
 * context whatever the member did with its own. And a reflected attribute
 * is [CEReactions], so the trampoline over it calls its setter from the
 * frame's realm in any case: the plain accessor setter is asked of Event's
 * cancelBubble. */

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
    "te(()=>{c.width=Symbol()},'a [CEReactions] accessor\\'s setter');" \
    "te(()=>Reflect.apply(own(w.Event.prototype,'cancelBubble').set,{},[true]),'an accessor\\'s setter');" \
    "te(()=>Reflect.apply(own(w.Event.prototype,'type').get,{},[]),'an accessor\\'s getter');" \
    "te(()=>w.CSS.escape(),'CSS.escape');" \
    "te(()=>Reflect.apply(own(w.AbortSignal.prototype,'onabort').get,{},[]),'a named handler\\'s getter');" \
    "te(()=>Reflect.apply(own(w.AbortSignal.prototype,'onabort').set,{},[null]),'a named handler\\'s setter');" \
    "te(()=>{w.document.createElement('div').scrollTop=Symbol()},'a scroll setter');" \
    "te(()=>Reflect.apply(own(w.Function.prototype,'arguments').get,1,[]),'the legacy arguments getter');" \
    "te(()=>new w.Node(),'an interface with no constructor, constructed');" \
    "te(()=>w.Node(),'an interface with no constructor, called');" \
    "assert(Object.getPrototypeOf(new w.Headers([['a','b']]).entries().next())===w.Object.prototype," \
    "'an iterator\\'s next makes the frame\\'s result');"

/* What a member leaves behind is its owner's (IFRAME.md F.7.21 § 8,
 * captured in Firefox): a rejection a frame's fetch makes for its parent
 * is told to the frame's window, and to nobody once the frame has gone;
 * a signal the frame makes from its parent's AbortSignal is the parent's,
 * and its timeout still aborts it after the frame has gone. */
static void dom_own_realm_left_behind(ChildInstallFixture *f, os64_dom_child_t child)
{
    os64_js_outcome_t out;
    JSContext *ctx=os64_js_realm_context(child.realm,OS64_JS_ABI_ID,&out);
    JSContext *parent=os64_js_realm_context(f->parent,OS64_JS_ABI_ID,&out);
    JSValue global=JS_GetGlobalObject(ctx);
    check(JS_SetPropertyStr(ctx,global,"P",JS_GetGlobalObject(parent))>=0,"own realm: the parent published to the frame");
    JS_FreeValue(ctx,global);
    realm_script(child.realm,
        "globalThis.heard=[];addEventListener('unhandledrejection',e=>{heard.push(e.reason);e.preventDefault()})",
        "own realm: the frame listens for rejections");
    const char *made="own realm: the parent's call of the frame's fetch rejects at once";
    realm_script(f->parent,
        "globalThis.pheard=0;addEventListener('unhandledrejection',e=>{pheard++;e.preventDefault()});"
        "globalThis.rp=W.fetch('http://[bad');if(!(rp instanceof W.Promise)||rp instanceof Promise)throw Error('whose');",
        made);
    check(os64_dom_script_ended(f->binding,made,&out) && os64_dom_script_ended(child.binding,made,&out),
          "own realm: the rejection's script ends");
    realm_script(child.realm,"if(heard.length!==1||!(heard[0] instanceof TypeError))throw Error(String(heard))",
                 "own realm: an immediate rejection is told to the owner, with its own TypeError");
    realm_script(f->parent,"if(pheard!==0)throw Error('the parent heard it')",
                 "own realm: and the parent hears nothing");
    realm_script(child.realm,"P.sig=P.AbortSignal.timeout(50)","own realm: the frame makes the parent's signal");
    const char *left="own realm: a rejection owed by a frame that goes";
    realm_script(f->parent,"globalThis.rp2=W.fetch('http://[bad');",left);
    check(os64_js_realm_retire(child.realm,OS64_JS_ABI_ID,&out)==OS64_JS_OK,"own realm: the frame goes");
    check(os64_dom_script_ended(f->binding,left,&out),"own realm: that script ends");
    JSValue promise,reason; uint32_t tag;
    bool taken=os64_js_realm_take_rejection(f->parent,OS64_JS_ABI_ID,&promise,&reason,&tag);
    if (taken) { JS_FreeValue(parent,promise); JS_FreeValue(parent,reason); }
    realm_script(f->parent,"if(pheard!==0)throw Error('the parent heard it')",
                 "own realm: with the owner gone, nobody hears its rejection");
    check(!taken,"own realm: and the parent holds none of it");
    check(os64_dom_timer_fire(f->binding,UINT64_MAX,&out) && out.status==OS64_JS_OK,
          "own realm: the parent's timer fires after the frame has gone");
    realm_script(f->parent,
        "if(!sig.aborted||!(sig instanceof AbortSignal)||!(sig.reason instanceof DOMException)||"
        "sig.reason.name!=='TimeoutError')throw Error(String(sig.reason))",
        "own realm: the signal the frame made is the parent's, aborted with the parent's TimeoutError");
}

/* The next DOM allocation fails: armed by a script just before the call
 * whose first allocation it is. */
static JSValue own_realm_cut(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)ctx; (void)self; (void)argc; (void)argv;
    cut_arm(&binding_cut, dom_attempts + 1);
    return JS_UNDEFINED;
}

/* With custom elements installed, a [CEReactions] member a page holds is
 * the trampoline over it (custom.c), which runs in its own realm too: the
 * parent's first call of the frame's appendChild grows the cluster's empty
 * reaction stack, and with that allocation cut the refusal is the frame's
 * QuotaExceededError. */
static void dom_own_realm_reactions(ChildInstallFixture *f)
{
    os64_js_outcome_t out;
    JSContext *ctx = os64_js_realm_context(f->parent, OS64_JS_ABI_ID, &out);
    JSValue global = JS_GetGlobalObject(ctx);
    check(JS_SetPropertyStr(ctx, global, "cut", JS_NewCFunction(ctx, own_realm_cut, "cut", 0)) >= 0,
          "own realm: the allocation cut installed");
    JS_FreeValue(ctx, global);
    realm_script(f->parent, STORAGE_ASSERT
        "var wb=W.document.body,wt=W.document.createTextNode('x'),wa=wb.appendChild;"
        "cut();let e;try{Reflect.apply(wa,wb,[wt])}catch(x){e=x}"
        "assert(e&&e.name==='QuotaExceededError'&&/reaction stack/.test(e.message),'the trampoline refused: '+e);"
        "assert(e instanceof W.DOMException&&!(e instanceof DOMException),'in its own realm');"
        "Reflect.apply(wa,wb,[wt]);assert(wt.parentNode===wb,'and runs once the stack can grow');",
        "own realm: the [CEReactions] trampoline refuses in its own realm");
    cut_disarm(&binding_cut);
}

/* An interface with no constructor refuses in its own realm's words: with
 * both windows under the v8 dialect, the frame's Node constructed from the
 * parent is "Failed to construct 'Node': Illegal constructor" and called is
 * "Illegal constructor", each the frame's TypeError, as Chrome 159 answered
 * (the kit's chrome-like/d5/chrome_r2_realm.txt); with the frame alone on
 * the default dialect, the parent's construction gets the frame's words. */
static void dom_own_realm_interface_words(ChildInstallFixture *f, os64_dom_child_t child)
{
    os64_js_outcome_t out;
    JSContext *parent = os64_js_realm_context(f->parent, OS64_JS_ABI_ID, &out);
    JSContext *frame = os64_js_realm_context(child.realm, OS64_JS_ABI_ID, &out);
    check(JS_SetErrorDialect(parent, JS_ERROR_DIALECT_V8) == 0 && JS_SetErrorDialect(frame, JS_ERROR_DIALECT_V8) == 0,
          "own realm: both windows under the v8 dialect");
    realm_script(f->parent, STORAGE_ASSERT
        "function said(f){try{f()}catch(e){return (e instanceof W.TypeError)+' '+(e instanceof TypeError)+' '+e.message}return 'none'}"
        "var a=said(()=>new W.Node()),b=said(()=>W.Node());"
        "assert(a==='true false Failed to construct \\'Node\\': Illegal constructor',a);"
        "assert(b==='true false Illegal constructor',b);",
        "own realm: an interface with no constructor refuses in the frame's realm and the v8 words");
    check(JS_SetErrorDialect(frame, JS_ERROR_DIALECT_DEFAULT) == 0, "own realm: the frame back on the default dialect");
    realm_script(f->parent, STORAGE_ASSERT
        "var c;try{new W.Node()}catch(e){c=e}"
        "assert(c instanceof W.TypeError&&c.message==='Illegal constructor',String(c));",
        "own realm: and in the frame's dialect, whoever constructs it");
    check(JS_SetErrorDialect(parent, JS_ERROR_DIALECT_DEFAULT) == 0, "own realm: the parent back on the default dialect");
}

/* d_context asks nothing of a function's caller (IFRAME.md F.7.21): a
 * realm in the runtime that is no member of the cluster, holding the
 * frame's document, calls its members and gets the frame's objects and
 * errors. Window members are another matter (member_access asks
 * NATIVE_CALLER), so the document is handed over on the frame's raw
 * global, an ordinary object; and so are exotic hooks, which are handed
 * the accessing realm's context, so the members are taken from the
 * prototypes and called on the document rather than looked up on it,
 * whose named properties are such a hook. */
static void dom_own_realm_outsider(ChildInstallFixture *f, os64_dom_child_t child)
{
    os64_js_outcome_t out;
    os64_js_realm_t *outsider = NULL;
    check(os64_js_realm_create(f->runtime, OS64_JS_ABI_ID, &outsider, &out) == OS64_JS_OK,
          "own realm: a realm with no binding");
    if (!outsider) return;
    realm_script(child.realm, "globalThis.keptDoc=document", "own realm: the frame keeps its document");
    JSContext *x = os64_js_realm_context(outsider, OS64_JS_ABI_ID, &out);
    JSValue global = JS_GetGlobalObject(x);
    check(JS_SetPropertyStr(x, global, "FW", JS_DupValue(x, child.binding->window->value)) >= 0,
          "own realm: the frame's raw global handed to the outsider");
    JS_FreeValue(x, global);
    realm_script(outsider, STORAGE_ASSERT
        "var d=FW.keptDoc,D=FW.Document.prototype;"
        "var owner=Object.getOwnPropertyDescriptor(FW.Node.prototype,'ownerDocument').get;"
        "try{Reflect.apply(D.createElement,d,['']);assert(false,'no throw')}catch(e){"
        "assert(e instanceof FW.DOMException&&e.name==='InvalidCharacterError','the frame\\'s DOMException: '+e)}"
        "assert(Reflect.apply(D.createRange,d,[]) instanceof FW.Range,'the frame\\'s Range');"
        "assert(Reflect.apply(owner,Reflect.apply(D.createElement,d,['p']),[])===d,'the members run');"
        "let hook;try{d.title}catch(e){hook=e}"
        "assert(hook&&hook.name==='InvalidStateError'&&!(hook instanceof FW.DOMException),"
        "'a lookup on the document is its exotic hook, which refuses the outsider in the outsider\\'s realm');",
        "own realm: a realm that is no member calls the frame's members and gets the frame's");
}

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
            dom_own_realm_reactions(&f);
            dom_own_realm_outsider(&f, child);
            dom_own_realm_interface_words(&f, child);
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
             * parent's realm, the body's realm being the function's, so
             * it throws the parent's; what it makes is its receiver's
             * window's (libdom internal.h § d_receiver_binding). */
            realm_script(f.parent, STORAGE_ASSERT
                "var made=Document.prototype.createRange.call(W.document);"
                "assert(made instanceof W.Range&&!(made instanceof Range),'the parent member makes the frame\\'s');"
                "try{Document.prototype.createElement.call(W.document,'');assert(false,'no throw')}catch(e){"
                "assert(e instanceof DOMException&&!(e instanceof W.DOMException),"
                "'the parent member throws the parent\\'s')}",
                "own realm: a parent member called on the frame's document throws the parent's, makes the frame's");
            dom_own_realm_left_behind(&f, child);
        }
        child_install_close(&f, policy);
    }
}
