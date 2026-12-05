/* Raw globals, native context records and explicit DOM queries are independent
 * oracles for the private Window named-property/prototype integration. */
extern JSValue __real_d_window_named_prototype(os64_dom_t *, JSContext *, JSValueConst);
static bool window_names_install_armed, window_names_native;
static size_t window_names_cut, window_names_allocations;
JSValue __wrap_d_window_named_prototype(os64_dom_t *dom, JSContext *ctx, JSValueConst parent)
{
    if (!window_names_install_armed || !dom->binding_origin)
        return __real_d_window_named_prototype(dom, ctx, parent);
    size_t before = window_names_native ? dom_attempts : attempts;
    size_t *failure = window_names_native ? &dom_fail_at : &fail_at;
    *failure = window_names_cut ? before + window_names_cut : 0;
    JSValue result = __real_d_window_named_prototype(dom, ctx, parent);
    *failure = 0;
    window_names_allocations = (window_names_native ? dom_attempts : attempts) - before;
    return result;
}

static JSValue window_names_lookup_cut(JSContext *ctx, void *opaque)
{
    os64_dom_t *dom = opaque;
    size_t before = window_names_native ? dom_attempts : attempts;
    size_t *failure = window_names_native ? &dom_fail_at : &fail_at;
    *failure = window_names_cut ? before + window_names_cut : 0;
    JSValue result = JS_GetPropertyStr(ctx, dom->window->value, "many");
    *failure = 0;
    window_names_allocations = (window_names_native ? dom_attempts : attempts) - before;
    return result;
}

static void window_names_failure_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        for (unsigned mode = 0; mode < 4; mode++) {
            size_t count = 0;
            for (size_t cut = 0; cut <= count; cut++) {
                CeFixture f;
                if (!authority_open(&f, policy, 0)) { check(false, "Window name cuts: fixture"); ce_close(&f); continue; }
                os64_js_outcome_t out;
                window_names_cut = cut; window_names_native = mode & 1;
                if (mode < 2) {
                    window_names_install_armed = true;
                    os64_dom_child_t child = context_candidate_prepare(&f, 0, &out);
                    window_names_install_armed = false;
                    check(cut ? child.consumed && child.state != OS64_DOM_CHILD_ACTIVE
                              : child.state == OS64_DOM_CHILD_ACTIVE,
                        "Window name cuts: bootstrap refuses without partial binding publication");
                } else {
                    realm_script(ce_realms[0], "document.body.innerHTML='<div id=many></div><form name=many></form>'",
                        "Window name cuts: multiple-match fixture");
                    check(os64_js_realm_task_begin(ce_realms[0], OS64_JS_ABI_ID, "Window names cut", &out) == OS64_JS_OK,
                        "Window name cuts: checked lookup task");
                    JSValue result = JS_UNDEFINED;
                    os64_js_status_t status = os64_js_realm_with_settings(ce_realms[0], ce_realms[0], OS64_JS_ABI_ID,
                        window_names_lookup_cut, f.bindings[0], &result, &out);
                    check(cut ? status != OS64_JS_OK || JS_IsException(result)
                              : status == OS64_JS_OK && JS_IsObject(result),
                        "Window name cuts: collection refusal cannot return a partial value");
                    if (JS_IsException(result)) JS_FreeValue(ce_contexts[0], JS_GetException(ce_contexts[0]));
                    JS_FreeValue(ce_contexts[0], result);
                    check(os64_js_task_end(ce_runtime, OS64_JS_ABI_ID, &out) != OS64_JS_BUSY,
                        "Window name cuts: settings loans unwind");
                    if (cut && window_names_native)
                        realm_script(ce_realms[0], "assert(many.length===2)", "Window name cuts: native refusal retry");
                }
                if (!cut) { count = window_names_allocations; check(count > 0, "Window name cuts: allocation path measured"); }
                ce_close(&f);
                check(live == 0 && dom_live == 0 && !dom_allocations, "Window name cuts: balanced teardown");
            }
            printf("Window name allocation cuts policy %d mode %u: %zu\n", policy, mode, count);
        }
    }
}

/* THE NAME INDEX (window_index.inc). The suite is built with the
 * cross-check, so every lookup below is also answered by a walk and a
 * disagreement stops the run; the asserts name what each step means. */
/* indexRefusedInsert(node): `node` appended to the body by libhtml itself,
 * so the only libdom allocation the insertion makes is upkeep's, and that
 * one is refused. The engine's allocations are not cut: one refused fails
 * the whole runtime, which is not upkeep's to survive. */
static size_t window_index_cut_hit, window_index_cut_pending;
static os64_dom_t *window_index_dom;
static JSValue window_index_insert(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    if (argc < 1) return JS_ThrowTypeError(ctx, "indexRefusedInsert: a node");
    const os64_html_node_t *node = d_node(window_index_dom, ctx, argv[0]);
    if (node == NULL) return JS_EXCEPTION;
    os64_html_document_t *doc = window_index_dom->document;
    size_t before = dom_attempts;
    dom_fail_at = dom_attempts + 1;
    int64_t status = os64_html_insert(doc, doc->body, (os64_html_node_t *)node, NULL);
    window_index_cut_hit += dom_attempts > before;
    window_index_cut_pending += JS_HasException(ctx);
    dom_fail_at = 0;
    if (status != OS64_HTML_OK) return JS_ThrowInternalError(ctx, "indexRefusedInsert: refused");
    return JS_UNDEFINED;
}

static uint32_t window_index_atoms(os64_dom_t *dom)
{
    JSMemoryUsage usage;
    JS_ComputeMemoryUsage(dom->engine, &usage);
    return (uint32_t)usage.atom_count;
}

static void window_index_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f;
        /* The bindings alone: authority_open's setup assigns globals, and an
         * assignment asks the named-properties object along the chain. */
        if (!authority_bindings_open(&f, policy, 3)) { check(false, "name index: fixture"); ce_close(&f); continue; }
        os64_dom_t *dom = f.bindings[0];
        check(dom->window_index == NULL, "name index: installing a binding builds no index");
        realm_script(ce_realms[0],
            "let b=document.body;for(let i=0;i<200;i++){let e=document.createElement('span');e.id='zq'+i;b.append(e)}"
            "b.insertAdjacentHTML('beforeend','<form name=early></form>');",
            "name index: a page's DOM work without a named lookup");
        check(dom->window_index == NULL, "name index: no named lookup, no index and no consumer");
        uint32_t atoms_before = window_index_atoms(dom);
        {
            JSValue global = JS_GetGlobalObject(ce_contexts[0]);
            check(JS_DefinePropertyValueStr(ce_contexts[0], global, "C", JS_GetGlobalObject(ce_contexts[2]),
                                            JS_PROP_C_W_E) >= 0, "name index: the same-origin member's window");
            JS_FreeValue(ce_contexts[0], global);
        }
        check(dom->window_index == NULL, "name index: defining a global asks no named lookup");
        for (int r = 0; r <= 2; r += 2)
            realm_script(ce_realms[r], "Object.defineProperty(globalThis,'assert',{value:function(x,m){if(!x)throw Error(m||'assertion')}});",
                "name index: assert defined");
        realm_script(ce_realms[0], "assert(typeof absentName==='undefined'&&early instanceof HTMLFormElement);",
            "name index: the first named lookup");
        check(dom->window_index && dom->window_index->slots && dom->window_index->listening &&
              dom->window_index->builds == 1, "name index: built at the first named lookup, consumer registered");
        check(window_index_atoms(dom) >= atoms_before + 200, "name index: an atom held for each name");
        size_t names_bytes = os64_dom_memory(dom, OS64_DOM_MEM_NAMES).bytes;
        check(names_bytes >= 201 * sizeof(DWindowNameSlot), "name index: charged to the binding's dom bytes");
        /* The last lines give an element two `id` records, one in a
         * namespace: named access reads the first of the qualified name, as
         * its walk always has (DEBTS.md, "The Window's named properties read
         * an id or a name in any namespace"), and the index must agree. */
        realm_script(ce_realms[0],
            "let e=document.createElement('div');b.append(e);assert(window.k1===undefined);"
            "e.id='k1';assert(window.k1===e);e.id='k2';assert(window.k1===undefined&&window.k2===e);"
            "e.removeAttribute('id');assert(window.k2===undefined);e.setAttribute('id','k3');assert(k3===e);"
            "for(let t of ['embed','form','img','object']){let n=document.createElement(t);b.append(n);"
            "n.setAttribute('name','n'+t);assert(window['n'+t]===n,t);n.setAttribute('name','m'+t);"
            "assert(window['n'+t]===undefined&&window['m'+t]===n,t);n.removeAttribute('name');assert(window['m'+t]===undefined,t);}"
            "let d=document.createElement('div');b.append(d);d.setAttribute('name','nodiv');assert(window.nodiv===undefined);"
            "let im=document.createElement('img');im.id='same';im.name='same';b.append(im);assert(window.same===im);"
            "im.name='other';assert(window.same===im&&window.other===im);im.id='other';"
            "assert(window.same===undefined&&window.other===im);im.removeAttribute('name');assert(window.other===im);"
            "im.removeAttribute('id');assert(window.other===undefined);"
            "let ns=document.createElement('p');b.append(ns);ns.setAttributeNS('urn:x','id','nsid');assert(window.nsid===ns);"
            "ns.setAttribute('id','renamed');assert(window.nsid===undefined&&window.renamed===ns);"
            "ns.setAttributeNS(null,'id','plain');assert(window.renamed===ns&&window.plain===undefined);"
            "ns.removeAttributeNS('urn:x','id');assert(window.renamed===undefined&&window.plain===ns);ns.remove();"
            "assert(window.plain===undefined);",
            "name index: id and name set, changed and removed on every tag that counts and one that does not");
        realm_script(ce_realms[0],
            "let s=document.createElement('section');s.innerHTML='<i id=s1></i><form name=s2></form><b><img name=s3></b>';"
            "assert(window.s1===undefined);b.append(s);assert(s1===s.firstChild&&s2 instanceof HTMLFormElement&&s3.localName==='img');"
            "let other=document.createElement('div');b.append(other);other.append(s);assert(window.s1===s.firstChild);"
            "b.prepend(s);assert(window.s1===s.firstChild);s.remove();"
            "assert(window.s1===undefined&&window.s2===undefined&&window.s3===undefined);"
            "let fr=document.createDocumentFragment();fr.append(s);let f1=document.createElement('i');f1.id='f1';fr.append(f1);"
            "b.append(fr);assert(window.s1===s.firstChild&&window.f1===f1);"
            "b.replaceChildren(...b.childNodes);assert(window.f1===f1);s.replaceWith(f1);assert(window.s1===undefined&&window.f1===f1);"
            "other.innerHTML='<u id=ih></u><u id=ih></u>';assert(window.ih.length===2);other.innerHTML='';assert(window.ih===undefined);"
            "other.innerHTML='<u id=tc></u>';assert(window.tc===other.firstChild);other.textContent='x';assert(window.tc===undefined);",
            "name index: inserted, removed, moved, a subtree and a fragment as one, innerHTML, textContent, replaceChildren");
        realm_script(ce_realms[0],
            "let a1=document.createElement('p');a1.id='dup';let a2=document.createElement('p');a2.id='dup';b.append(a1,a2);"
            "let c=window.dup;assert(c instanceof HTMLCollection&&c.length===2&&c[0]===a1);"
            "a2.remove();assert(window.dup===a1);b.append(a2);assert(window.dup.length===2);a1.remove();assert(window.dup===a2);"
            "a2.remove();assert(window.dup===undefined);",
            "name index: two elements with one name: the collection, and either removed");
        /* A stale first element cannot be read: the cache holds the only
         * element with the name, a second joins after it, the first is
         * removed and collected, and the lookup answers the second. */
        realm_script(ce_realms[0],
            "b.insertAdjacentHTML('beforeend','<u id=stale>first</u>');assert(window.stale.textContent==='first');"
            "b.insertAdjacentHTML('beforeend','<u id=stale>second</u>');assert(window.stale.length===2);",
            "name index: the cached first element, then a second");
        JS_RunGC(dom->engine);
        realm_script(ce_realms[0],
            "b.querySelector('u').remove();",
            "name index: the cached first element removed");
        JS_RunGC(dom->engine);
        realm_script(ce_realms[0], "assert(window.stale.textContent==='second');",
            "name index: a stale first element is never read; the second answers");
        realm_script(ce_realms[0],
            "let h=document.createElement('div');b.append(h);let sr=h.attachShadow({mode:'open'});"
            "let mv=document.createElement('i');mv.id='mv';b.append(mv);assert(window.mv===mv);"
            "sr.append(mv);assert(window.mv===undefined);mv.id='mv2';assert(window.mv2===undefined);b.append(mv);assert(window.mv2===mv);"
            "let t=document.createElement('template');b.append(t);t.content.append(mv);assert(window.mv2===undefined);"
            "t.innerHTML='<i id=tpl></i>';assert(window.tpl===undefined);"
            "let dis=document.createElement('div');dis.innerHTML='<i id=dis></i>';assert(window.dis===undefined);"
            "dis.firstChild.id='dis2';assert(window.dis2===undefined);b.append(dis);assert(window.dis2===dis.firstChild);",
            "name index: a shadow tree, a template's contents and a disconnected subtree are not counted");
        realm_script(ce_realms[2], "assert(typeof absentInC==='undefined');", "name index: a second member builds its own");
        realm_script(ce_realms[0],
            "let x=C.document.createElement('div');x.id='adopted';C.document.body.append(x);"
            "assert(C.adopted===x&&window.adopted===undefined);b.append(x);assert(window.adopted===x&&C.adopted===undefined);"
            "C.document.body.append(x);assert(C.adopted===x&&window.adopted===undefined);",
            "name index: a node adopted between members; each index follows its own document");
        JSContext *ctx = ce_contexts[0];
        JSValue global = JS_GetGlobalObject(ctx);
        check(JS_DefinePropertyValueStr(ctx, global, "indexRefusedInsert",
                  JS_NewCFunction(ctx, window_index_insert, "indexRefusedInsert", 1), JS_PROP_C_W_E) >= 0,
              "name index: allocation seam installed");
        JS_FreeValue(ctx, global);
        window_index_dom = dom;
        window_index_cut_hit = 0;
        window_index_cut_pending = 0;
        /* A batch big enough that upkeep must grow the table, inserted with
         * the index freshly built and the table's own allocation refused. */
        uint32_t drops = dom->window_index->drops;
        realm_script(ce_realms[0],
            "let g=document.createElement('div');g.className='batch';assert(typeof absentG==='undefined');"
            "for(let i=0;i<2048;i++){let e=document.createElement('i');e.id='g_'+i;g.append(e)}"
            "indexRefusedInsert(g);"
            "for(let i of [0,1,1000,2047])assert(window['g_'+i]===document.getElementById('g_'+i),'g_'+i);"
            "assert(window.zq7.id==='zq7');",
            "name index: upkeep refused its table; the next lookup answers rightly");
        check(window_index_cut_hit == 1 && window_index_cut_pending == 0 && dom->window_index->drops == drops + 1,
              "name index: a refused table dropped the index and left no exception");
        check(dom->window_index->slots != NULL, "name index: the next lookup built it again");
        /* With the listener stopped nothing keeps the table: the next lookup
         * releases it and walks, and the restarted listener's next lookup
         * builds it again. */
        uint32_t builds = dom->window_index->builds;
        d_mutation_stop(dom);
        realm_script(ce_realms[0],
            "{let u=document.createElement('p');u.id='unheard';document.body.append(u);"
            "assert(window.unheard===u,'found by a walk');u.remove();assert(window.unheard===undefined,'gone');}",
            "name index: with the listener stopped, lookups walk");
        check(dom->window_index->slots == NULL, "name index: a table no listener keeps is released");
        d_mutation_start(dom);
        realm_script(ce_realms[0], "assert(window.zq7.id==='zq7'&&window.unheard===undefined);",
            "name index: the restarted listener's lookup answers");
        check(dom->window_index->slots != NULL && dom->window_index->builds == builds + 1,
              "name index: built again once a listener keeps it");
        memory_balanced(dom, "name index before drain");
        uint32_t atoms_built = window_index_atoms(dom);
        d_window_index_drain(dom);
        check(dom->window_index->slots == NULL && dom->window_index->held == 0 &&
              os64_dom_memory(dom, OS64_DOM_MEM_NAMES).blocks == 1,
              "name index: the drain releases the table, the record waits for the free");
        /* The zq names were never atoms but the table's. */
        check(window_index_atoms(dom) + 200 <= atoms_built, "name index: its atoms released while the engine lives");
        os64_dom_cluster_drain(f.cluster);
        os64_js_destroy(ce_runtime);
        os64_dom_cluster_free(f.cluster);
        ce_runtime = NULL;
        check(live == 0 && dom_live == 0 && !dom_allocations, "name index: cluster close with the index built frees it all");
    }
}

static void dom_window_names_cases(void)
{
    window_index_cases();
    window_names_failure_cases();
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f; DBrowsingContext *c[5]; os64_js_outcome_t out;
        if (!identity_open_mode(&f, policy, c, 3)) { check(false, "Window names: fixture"); ce_close(&f); continue; }
        realm_script(ce_realms[0],
            "globalThis.np=Object.getPrototypeOf(Window.prototype);"
            "assert(Object.getPrototypeOf(window)===Window.prototype);"
            "assert(Object.getPrototypeOf(np)===EventTarget.prototype);"
            "assert(Object.prototype.toString.call(np)==='[object WindowProperties]');"
            "assert(Reflect.ownKeys(np).length===1&&Reflect.ownKeys(np)[0]===Symbol.toStringTag);"
            "let tagDesc=Object.getOwnPropertyDescriptor(np,Symbol.toStringTag);"
            "assert(tagDesc.value==='WindowProperties'&&tagDesc.configurable&&!tagDesc.writable&&!tagDesc.enumerable);"
            "assert(!Reflect.deleteProperty(np,Symbol.toStringTag)&&!Reflect.deleteProperty(np,'absent'));"
            "assert(!Reflect.defineProperty(np,Symbol.toStringTag,tagDesc)&&!Reflect.defineProperty(np,'absent',{value:1}));"
            "typeError(()=>Object.defineProperty(np,'absent',{value:1}));"
            "assert(!Reflect.set(np,'absent',1));np.absent=1;assert(!Object.hasOwn(np,'absent'));"
            "typeError(()=>{'use strict';np.absent=1});typeError(()=>{'use strict';delete np[Symbol.toStringTag]});"
            "for(let p of [np,Window.prototype,EventTarget.prototype]){"
            "assert(Reflect.setPrototypeOf(p,Object.getPrototypeOf(p))&&!Reflect.setPrototypeOf(p,null));"
            "typeError(()=>Object.setPrototypeOf(p,{}));}"
            "assert(Object.isExtensible(np)&&!Reflect.preventExtensions(np));typeError(()=>Object.freeze(np));",
            "Window names: exact prototype chain, class string, immutable links and exotic mutation refusal");
        realm_script(ce_realms[0],
            "document.body.innerHTML='<div id=unique></div><form name=byname></form><img name=picture>'"
                "+'<embed name=plugin><object name=objectName></object><input name=notWindow><div name=notWindow></div>'"
                "+'<svg><g id=svgName></g><a name=notWindow></a></svg><div id=multi></div><form name=multi></form>';"
            "assert(window.unique===document.getElementById('unique')&&unique===window.unique);"
            "for(let n of ['byname','picture','plugin','objectName'])assert(window[n]===document.querySelector('[name='+n+']'),n);"
            "assert(window.svgName===document.getElementById('svgName')&&window.notWindow===undefined);"
            "assert(window['']===undefined&&window['unique\\0suffix']===undefined&&window[Symbol('unique')]===undefined);"
            "assert('unique' in window&&!Object.hasOwn(window,'unique')&&!Object.hasOwn(A,'unique'));"
            "let d=Object.getOwnPropertyDescriptor(np,'unique');"
            "assert(d.value===unique&&d.writable&&d.enumerable&&d.configurable);"
            "assert(!Reflect.ownKeys(window).includes('unique')&&!Object.keys(np).length);"
            "assert(!Object.getOwnPropertyNames(np).length);let seen=false;for(let n in window)if(n==='unique')seen=true;assert(!seen);"
            "assert(Reflect.get(np,'unique',{})===document.getElementById('unique'));"
            "globalThis.list=window.multi;assert(list instanceof HTMLCollection&&list.length===2);"
            "assert(list[0]===document.querySelector('div[id=multi]')&&list[1]===document.querySelector('form[name=multi]'));"
            "let extra=document.createElement('img');extra.name='multi';document.body.prepend(extra);"
            "assert(list.length===3&&list[0]===extra);extra.remove();assert(list.length===2);"
            "list[1].remove();assert(window.multi===list[0]&&list.length===1);"
            "list[0].id='changed';assert(list.length===0&&window.multi===undefined&&window.changed!==undefined);"
            "let host=document.createElement('div');document.body.append(host);"
            "host.attachShadow({mode:'open'}).innerHTML='<i id=shadowOnly></i>';assert(window.shadowOnly===undefined);"
            "let detached=document.createElement('i');detached.id='detachedOnly';assert(window.detachedOnly===undefined);"
            "let unicode=document.createElement('div');unicode.id='caf\xc3\xa9';document.body.append(unicode);assert(window['caf\xc3\xa9']===unicode);",
            "Window names: supported elements, namespaces, inherited descriptors, nonenumeration and live tree membership");
        realm_script(ce_realms[0],
            "let el=document.getElementById('unique');window.unique=17;assert(window.unique===17&&Object.hasOwn(A,'unique'));"
            "assert(Object.getOwnPropertyDescriptor(np,'unique')===undefined);assert(delete window.unique&&window.unique===el);"
            "assert(delete window.unique&&window.unique===el);"
            "let reads=0;Object.defineProperty(Window.prototype,'unique',{get(){reads++;return 23},configurable:true});"
            "assert(!Object.getOwnPropertyDescriptor(np,'unique')&&reads===0&&window.unique===23&&reads===1);"
            "delete Window.prototype.unique;assert(window.unique===el);"
            "EventTarget.prototype.unique=42;assert(window.unique===42&&!Object.getOwnPropertyDescriptor(np,'unique'));"
            "delete EventTarget.prototype.unique;Object.prototype.unique=45;assert(window.unique===45);delete Object.prototype.unique;"
            "assert(window.unique===el);let receiver={};assert(Reflect.set(window,'unique',9,receiver)&&receiver.unique===9&&window.unique===el);"
            "for(let name of ['location','window','document','top','addEventListener','constructor','toString']){"
            "let collision=document.createElement('div');collision.id=name;document.body.append(collision);"
            "assert(window[name]!==collision&&!Object.getOwnPropertyDescriptor(np,name),name);}"
            "let numeric=document.createElement('div');numeric.id='40';document.body.append(numeric);"
            "assert(window[40]===numeric&&!Object.hasOwn(window,'40'));numeric.id='0';assert(window[0]===PB);",
            "Window names: own/prototype collisions, getter-free visibility, writes and indexed precedence");
        realm_script(ce_realms[0],
            "assert(window.identity===undefined);"
            "let marker=document.createElement('i');marker.id='identity';document.body.append(marker);"
            "assert(window.identity===PB);marker.remove();assert(window.identity===undefined);"
            "denied(()=>PB.unique);assert(Object.getPrototypeOf(PB)===null);"
            "globalThis.oldNames=Object.getPrototypeOf(PC.Window.prototype);"
            "PC.document.body.innerHTML='<div id=childItem></div><div id=retainedList></div><img name=retainedList>';"
            "globalThis.oldItem=PC.childItem;globalThis.oldList=PC.retainedList;"
            "assert(oldNames.childItem===oldItem&&oldList.length===2);",
            "Window names: first foreign duplicate, DOM-name support permits child precedence, and retained owner setup");
        check(f.bindings[2]->window_index && f.bindings[2]->window_index->slots,
            "Window names: the document about to be replaced has its name index built");
        check(d_browsing_context_discard(c[1], c[1]->generation, &out) == OS64_JS_OK,
            "Window names: discard first foreign duplicate");
        realm_script(ce_realms[0], "assert(window.identity===PC&&window[0]===PC)",
            "Window names: live child ordering after discard");
        os64_dom_child_t child = location_candidate(&f, 0, "https://replacement.test/names");
        JSContext *ctx = os64_js_realm_context(child.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(ctx, child.binding, c[2]) == 0 &&
              d_browsing_context_replace(c[2], c[2]->generation, child.binding, &out) == OS64_JS_OK,
              "Window names: same-origin document publication");
        realm_script(child.binding->realm,
            "document.body.innerHTML='<form id=childItem></form>';", "Window names: new associated document");
        realm_script(ce_realms[0],
            "assert(window.identity===PC&&PC.childItem!==oldItem&&PC.childItem===PC.document.getElementById('childItem'));"
            "assert(oldNames.childItem===oldItem&&oldList.length===2);"
            "document.adoptNode(oldItem);assert(oldNames.childItem===undefined);document.body.append(oldItem);assert(window.childItem===oldItem);",
            "Window names: current target routes new names; retained objects keep old document and track adoption");
        realm_script(ce_realms[0],
            "for(let name of ['window','document','location','top']){let d=Object.getOwnPropertyDescriptor(window,name);"
            "assert(d.enumerable&&!d.configurable&&typeof d.get==='function',name);"
            "assert(!Reflect.deleteProperty(window,name)&&!Reflect.defineProperty(window,name,{value:1}),name);"
            "typeError(()=>Object.defineProperty(window,name,{value:1}));}"
            "let ld=Object.getOwnPropertyDescriptor(window,'location');assert(typeof ld.set==='function');"
            "assert(Reflect.apply(ld.get,PC,[])===PC.location);typeError(()=>Reflect.apply(ld.get,{},[]));"
            "let calls=0,fake=new Proxy(PC,{get(){calls++;throw 1},getPrototypeOf(){calls++;throw 2}});"
            "typeError(()=>Reflect.apply(ld.set,fake,[{toString(){calls++;return '#bad'}}]));assert(calls===0);",
            "Window descriptors: unforgeable attributes, retained PutForwards setter and borrowed receiver validation");
        os64_dom_child_t foreign = location_candidate(&f, 1, "https://replacement.test/foreign-names");
        ctx = os64_js_realm_context(foreign.binding->realm, OS64_JS_ABI_ID, &out);
        check(d_window_identity_prepare(ctx, foreign.binding, c[2]) == 0 &&
              d_browsing_context_replace(c[2], c[2]->generation, foreign.binding, &out) == OS64_JS_OK,
              "Window names: cross-origin document publication");
        realm_script(ce_realms[0],
            "assert(window.identity===undefined&&oldList.length===2);denied(()=>PC.childItem);"
            "assert(oldNames.childItem===undefined&&Object.getPrototypeOf(oldNames)===C.EventTarget.prototype);"
            "let permit=document.createElement('div');permit.id='identity';document.body.append(permit);"
            "assert(window.identity===PC);denied(()=>window.identity.document);permit.remove();"
            "for(let i=0;i<100;i++){let e=document.createElement('div');e.id='scan'+i;document.body.append(e)}"
            "assert(window.scan99===document.getElementById('scan99')&&window.unknownName===undefined);",
            "Window names: origin recheck, retained document isolation and budgeted long tree walk");
        ce_close(&f);
        check(live == 0 && dom_live == 0 && !dom_allocations, "Window names: balanced grouped teardown");
    }
}
