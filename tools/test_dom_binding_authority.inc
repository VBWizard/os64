/* Real Location members with host-selected origins deliberately unrelated to URL. */
#include "../userland/libdom/binding_authority.h"

/* Mode 5's host: a classic script a verb connects runs, as yonder runs
 * one (scripts.c). */
static os64_dom_script_answer_t authority_script_run(void *opaque, const os64_html_node_t *script)
{
    (void)opaque;
    (void)script;
    return OS64_DOM_SCRIPT_RUN;
}

static bool authority_bindings_open(CeFixture *f, int policy, unsigned mode)
{
    *f=(CeFixture){0};
    os64_js_config_t config=fixture_config();config.limits.memory_bytes=64u<<20;
    /* Mode 5's pages chain more promises in one turn than the other modes'
     * cases do (test_dom_tt.inc, `handed`). */
    if(mode==5)config.limits.jobs_per_turn=10000;
    os64_js_outcome_t out;
    if(os64_js_create_with_teardown(&config,policy,OS64_JS_ABI_ID,&ce_runtime,&out)!=OS64_JS_OK)return false;
    os64_dom_cluster_limits_t limits={64u<<20,16u<<20,8u<<20,256u<<20,128u<<20};
    f->cluster=os64_dom_cluster_create_with_browser_jobs(ce_runtime,&limits,&out);
    if(!f->cluster)return false;
    way_origin_t origins[5];
    way_origin_of("https://authority-a.test/",0,&origins[0]);
    way_origin_of("https://authority-b.test/",0,&origins[1]);
    origins[2]=origins[0];
    check(d_cluster_opaque_origin(f->cluster,&origins[3]),"authority: issue opaque identity");
    origins[4]=origins[3];
    if(mode==1)check(d_cluster_opaque_origin(f->cluster,&origins[4]),"authority: distinct opaque identity");
    ce_realms[0]=os64_js_primary_realm(ce_runtime,OS64_JS_ABI_ID,&out);
    for(unsigned i=0;i<5;i++) {
        if(i && os64_js_realm_create(ce_runtime,OS64_JS_ABI_ID,&ce_realms[i],&out)!=OS64_JS_OK)return false;
        ce_contexts[i]=os64_js_realm_context(ce_realms[i],OS64_JS_ABI_ID,&out);
        DomFixture source=fixture_configured(0,0,&config);os64_js_destroy(source.runtime);
        os64_dom_options_t options=p2b_options("https://authority-b.test/document");
        /* Mode 5: shadow trees and DOM Range on, and a host that runs the
         * scripts a verb connects, as yonder's pages have them (the
         * Trusted Types replay, test_dom_tt.inc). */
        options.shadow_trees = mode == 3 || mode == 5;
        options.ranges = mode == 5;
        if (mode == 5) options.script_connected = authority_script_run;
        /* Mode 4: the same-origin child C made without the Modern Web's
         * objects, beside members made with them. */
        if (mode == 4 && i == 2) options.modern = false;
        os64_dom_admission_t a=mode==2&&i==4
            ?os64_dom_create_in_realm(f->cluster,ce_realms[i],source.document,source.state,&options,&out)
            :d_create_in_realm_with_origin(f->cluster,ce_realms[i],source.document,source.state,&options,&origins[i],&out);
        f->bindings[i]=a.binding;f->documents[i]=source.document;
        if(!a.consumed){os64_page_state_free(source.state);os64_html_document_free(source.document);}
        if(!a.binding)return false;
        memset(&origins[i],0,sizeof(origins[i])); /* Published binding must own its copy. */
    }
    return true;
}

static bool authority_open(CeFixture *f, int policy, unsigned mode)
{
    if (!authority_bindings_open(f, policy, mode)) return false;
    for(unsigned i=0;i<5;i++) {
        JSContext *ctx=ce_contexts[i];JSValue global=JS_GetGlobalObject(ctx);
        for(unsigned j=0;j<5;j++) {
            char name[]={(char)('A'+j),0},retire[]="retireA";retire[6]+=(char)j;
            check(JS_SetPropertyStr(ctx,global,name,JS_GetGlobalObject(ce_contexts[j]))>=0,"authority: trusted exchange");
            check(JS_SetPropertyStr(ctx,global,retire,JS_NewCFunctionMagic(ctx,ce_retire,retire,0,JS_CFUNC_generic_magic,(int)j))>=0,"authority: retirement seam");
        }
        JS_FreeValue(ctx,global);
        realm_script(ce_realms[i],STORAGE_ASSERT
            "function denied(f){let e;try{f()}catch(x){e=x}assert(e&&e.name==='SecurityError')}"
            "globalThis.loc=location;globalThis.getHref=Object.getOwnPropertyDescriptor(loc,'href').get;"
            "globalThis.setHash=Object.getOwnPropertyDescriptor(loc,'hash').set;"
            "globalThis.assign=loc.assign;globalThis.replace=loc.replace;",
            "authority: save actual members before cross-realm calls");
    }
    return true;
}

static void authority_admission_cases(void)
{
    for(int policy=OS64_JS_TEARDOWN_FATAL;policy<=OS64_JS_TEARDOWN_RECLAIM;policy++)
    for(unsigned cut=0;cut<4;cut++) {
        os64_js_config_t config=fixture_config();config.limits.memory_bytes=64u<<20;
        os64_js_outcome_t out;os64_js_runtime_t *runtime=NULL;
        check(os64_js_create_with_teardown(&config,policy,OS64_JS_ABI_ID,&runtime,&out)==OS64_JS_OK,
              "authority admission: runtime");
        os64_dom_cluster_limits_t limits={64u<<20,16u<<20,8u<<20,256u<<20,128u<<20};
        os64_dom_cluster_t *cluster=os64_dom_cluster_create_with_browser_jobs(runtime,&limits,&out);
        check(cluster!=NULL,"authority admission: cluster");
        os64_js_realm_t *realm=os64_js_primary_realm(runtime,OS64_JS_ABI_ID,&out);
        DomFixture source=fixture_configured(0,0,&config);os64_js_destroy(source.runtime);
        os64_dom_options_t options=p2b_options("about:blank");way_origin_t valid;
        way_origin_of("https://authority.test/",0,&valid);
        size_t before=os64_dom_cluster_bytes(cluster).dom_bytes;
        if(!cut)for(unsigned bad=0;bad<5;bad++) {
            way_origin_t invalid=valid;
            if(bad==0)invalid=(way_origin_t){.opaque=true};
            if(bad==1)invalid=(way_origin_t){.opaque=true,.id=1};
            if(bad==2)memset(invalid.host,'x',sizeof(invalid.host));
            if(bad==3)invalid.scheme[0]='H';
            if(bad==4)invalid.id=1;
            os64_dom_admission_t a=d_create_in_realm_with_origin(cluster,realm,source.document,source.state,&options,&invalid,&out);
            check(!a.binding&&!a.consumed&&out.status==OS64_JS_BAD_ARGUMENT&&
                  os64_dom_cluster_bytes(cluster).dom_bytes==before,
                  "authority admission: invalid origin preserves ownership and charge");
        }
        cut_arm(&binding_cut, cut?dom_attempts+cut:0);
        os64_dom_admission_t a=d_create_in_realm_with_origin(cluster,realm,source.document,source.state,&options,&valid,&out);
        cut_disarm(&binding_cut);
        if(cut<3&&cut) {
            check(!a.binding&&!a.consumed&&out.status==OS64_JS_HOST_FAILURE&&
                  os64_dom_cluster_bytes(cluster).dom_bytes==before,
                  "authority admission: shell/origin allocation refusal preserves ownership and charge");
            a=d_create_in_realm_with_origin(cluster,realm,source.document,source.state,&options,&valid,&out);
        }
        check(cut==3?(!a.binding&&a.consumed):(a.binding&&a.consumed),
              "authority admission: retry succeeds or post-transfer failure keeps grouped ownership");
        if(!a.consumed){os64_page_state_free(source.state);os64_html_document_free(source.document);}
        os64_dom_cluster_drain(cluster);os64_js_destroy(runtime);os64_dom_cluster_free(cluster);
        check(live==0&&dom_live==0&&!dom_allocations,"authority admission: allocation boundaries balance storage");
    }
}

/* THE RECEIVER'S TRIPWIRE (core.c receiver_caller_admitted). A script holds
 * another window's History only through a read of that window that was
 * itself checked, so no caller of another origin reaches a member with it;
 * the test forges that state by handing each realm's own history and
 * Storage across raw. A member of another window then refuses with the
 * TypeError of a receiver it does not take, and changes nothing; a caller of the
 * receiver's origin, tuple or opaque, is answered; a call with no caller
 * settings is refused. A window's own member on its own object asks no
 * such question (the tripwire is the cross-window path's), so every call
 * here is of the calling realm's own member. */
static void authority_receiver_cases(void)
{
    CeFixture f;
    if(!authority_open(&f,OS64_JS_TEARDOWN_FATAL,0)){check(false,"authority receiver: fixture");ce_close(&f);return;}
    for(unsigned i=0;i<5;i++)
        realm_script(ce_realms[i],
            "globalThis.hist=history;globalThis.push=History.prototype.pushState;"
            "globalThis.histLen=Object.getOwnPropertyDescriptor(History.prototype,'length').get;",
            "authority receiver: each realm saves its own history");
    // An opaque origin has no storage (HTML § 12.2.2), so the Storage case
    // uses the three realms of tuple origins: B's is another origin's, C's A's.
    for(unsigned i=0;i<3;i++)
        realm_script(ce_realms[i],"globalThis.ss=sessionStorage;globalThis.getItem=Storage.prototype.getItem;",
            "authority receiver: a tuple origin's realm saves its Storage");
    realm_script(ce_realms[0],
        "let e;try{getItem.call(B.ss,'k')}catch(x){e=x}assert(e&&e.name==='TypeError','another origin\\'s Storage');"
        "assert(getItem.call(C.ss,'k')===null,'the same origin\\'s');",
        "authority receiver: a Storage member takes the tripwire too");
    realm_script(ce_realms[0],
        "function refused(f){let e;try{f()}catch(x){e=x}assert(e&&e.name==='TypeError')}"
        "refused(()=>push.call(B.hist,{b:1},''));refused(()=>histLen.call(B.hist));"
        "refused(()=>push.call(D.hist,{d:1},''));"
        "push.call(C.hist,{c:1},'');assert(C.hist.state.c===1&&C.hist.state instanceof C.Object);"
        "assert(histLen.call(C.hist)===1);",
        "authority receiver: another origin's history refuses, the same origin's is answered");
    realm_script(ce_realms[1],"assert(history.state===null)","authority receiver: the refused call changed nothing");
    realm_script(ce_realms[3],"push.call(E.hist,{e:1},'');assert(E.hist.state.e===1);",
        "authority receiver: one opaque origin's history is answered");
    /* A raw native call has no caller settings, whatever the receiver. */
    JSContext *ctx=ce_contexts[0];
    JSValue global=JS_GetGlobalObject(ctx),c=JS_GetPropertyStr(ctx,global,"C");
    JSValue hist=JS_GetPropertyStr(ctx,c,"hist"),push=JS_GetPropertyStr(ctx,global,"push");
    JSValue args[2]={JS_NewObject(ctx),JS_NewString(ctx,"")};
    JSValue result=JS_Call(ctx,push,hist,2,args);
    JS_FreeValue(ctx,args[0]);JS_FreeValue(ctx,args[1]);
    check(JS_IsException(result),"authority receiver: no caller settings refuse");
    if(JS_IsException(result)){JSValue e=JS_GetException(ctx);JS_FreeValue(ctx,e);}
    JS_FreeValue(ctx,result);JS_FreeValue(ctx,push);JS_FreeValue(ctx,hist);JS_FreeValue(ctx,c);JS_FreeValue(ctx,global);
    realm_script(ce_realms[2],"assert(history.state.c===1)","authority receiver: the raw call changed nothing");
    /* A retired caller is asked the origin question (core.c
     * receiver_caller_admitted): A's code, its realm retired, calling A's
     * own members on its same-origin sibling's History, Storage and
     * Performance is
     * answered, as Chrome 159 answers a removed or navigated-away frame's
     * code (kit chrome_f36_xrecv.txt, `rt_xr removed xhlen t`, `rt_xn
     * navigated xls B`); another origin's stays refused. */
    realm_script(ce_realms[0],
        "retireA();"
        "assert(histLen.call(C.hist)===1,'a retired caller\\'s own History member on the same origin\\'s');"
        "assert(getItem.call(C.ss,'k')===null,'and its Storage member');"
        "assert(typeof Performance.prototype.now.call(C.performance)==='number','and its Performance member');"
        "{let e;try{histLen.call(B.hist)}catch(x){e=x}assert(e&&e.name==='TypeError','another origin\\'s refuses');}",
        "authority receiver: a retired caller is answered at its own origin");
    /* A retired caller of an opaque origin (a removed sandboxed frame's
     * code) keeps it: a tuple origin's History refuses it. */
    realm_script(ce_realms[3],
        "retireD();{let e;try{histLen.call(C.hist)}catch(x){e=x}assert(e&&e.name==='TypeError','a tuple origin\\'s refuses');}",
        "authority receiver: a retired opaque caller is refused another origin's");
    ce_close(&f);
}

static void dom_binding_authority_cases(void)
{
    authority_admission_cases();
    authority_receiver_cases();
    uint64_t serial=UINT64_MAX;way_origin_t token={.id=81};
    check(!d_next_opaque_origin(&serial,&token)&&serial==UINT64_MAX&&token.id==81,
          "authority: issuer exhaustion preserves counter and output");
    check(!d_next_opaque_origin(NULL,&token)&&!d_next_opaque_origin(&serial,NULL),
          "authority: issuer rejects missing storage");
    for(int policy=OS64_JS_TEARDOWN_FATAL;policy<=OS64_JS_TEARDOWN_RECLAIM;policy++)
    for(unsigned mode=0;mode<3;mode++) {
        CeFixture f;if(!authority_open(&f,policy,mode)){check(false,"authority: binding fixture");ce_close(&f);continue;}
        realm_script(ce_realms[0],
            "assert(C.loc.href==='https://authority-b.test/document');"
            "denied(()=>B.loc.href);denied(()=>Reflect.apply(B.getHref,B.loc,[]));"
            "let n=0;const value={toString(){n++;return 'https://destination.test/'}};"
            "denied(()=>Reflect.apply(B.assign,B.loc,[value]));"
            "denied(()=>Reflect.apply(B.setHash,B.loc,[value]));assert(n===0);"
            "assert(Reflect.apply(C.getHref,C.loc,[])==='https://authority-b.test/document');"
            "let brand;try{Reflect.apply(B.assign,{},[value])}catch(e){brand=e.name}assert(brand==='TypeError'&&n===0);",
            "authority: independent origin, borrowed members and refusal before coercion");
        realm_script(ce_realms[1],
            "globalThis.readC=()=>C.loc.href;globalThis.proxyC=new Proxy(C.getHref,{apply(t,s,a){return Reflect.apply(t,s,a)}});",
            "authority: foreign script and proxy trap prepared");
        realm_script(ce_realms[0],
            "denied(B.readC);denied(()=>Reflect.apply(B.proxyC,C.loc,[]));"
            "const bound=B.getHref.bind(B.loc), proxy=new Proxy(B.getHref,{});"
            "denied(bound);denied(()=>Reflect.apply(proxy,B.loc,[]));"
            "denied(()=>B.Reflect.apply(C.getHref,C.loc,[]));"
            "assert(Reflect.apply(C.getHref,C.loc,[])==='https://authority-b.test/document');",
            "authority: current pre-member realm is independent of task entry, target and proxy ownership");
        realm_script(ce_realms[0],
            "B.loc.href='https://destination.test/href';Reflect.apply(B.replace,B.loc,['https://destination.test/replace']);",
            "authority: href setter and replace pass the IDL cross-origin exception");
        os64_dom_navigation_t ask;
        check(os64_dom_take_navigation(f.bindings[1],&ask)&&ask.kind==OS64_DOM_NAVIGATE_REPLACE&&
              !strcmp(ask.url,"https://destination.test/replace"),"authority: IDL exception reaches existing navigation ask");
        realm_script(ce_realms[0],
            "const thrown={};let caught;try{B.loc.href={toString(){throw thrown}}}catch(e){caught=e}assert(caught===thrown);",
            "authority: permitted conversion preserves thrown identity");
        check(!os64_dom_take_navigation(f.bindings[1],&ask),"authority: throwing conversion publishes no navigation");
        if(mode==0)realm_script(ce_realms[3],"assert(E.loc.href===loc.href);denied(()=>A.loc.href)",
            "authority: inherited opaque identity compares equal and differs from tuples");
        if(mode==1)realm_script(ce_realms[3],"denied(()=>E.loc.href)","authority: distinct opaque identities remain unequal");
        if(mode==2)realm_script(ce_realms[4],"denied(()=>A.loc.href);denied(()=>{A.loc.href='https://destination.test/'})",
            "authority: legacy source cannot invent origin-bearing settings");
        /* A raw native call has no prepared caller even when its ctx is target C. */
        JSValue global=JS_GetGlobalObject(ce_contexts[2]);JSValue loc=JS_GetPropertyStr(ce_contexts[2],global,"loc");
        JSValue getter=JS_GetPropertyStr(ce_contexts[2],global,"getHref");
        JSValue result=JS_Call(ce_contexts[2],getter,loc,0,NULL);
        check(JS_IsException(result),"authority: missing host settings refuse before member read");
        if(JS_IsException(result)){JSValue e=JS_GetException(ce_contexts[2]);JS_FreeValue(ce_contexts[2],e);}
        JS_FreeValue(ce_contexts[2],result);JS_FreeValue(ce_contexts[2],getter);JS_FreeValue(ce_contexts[2],loc);JS_FreeValue(ce_contexts[2],global);
        /* A retired window's Location reads its document's address, as a
         * removed frame's does in Chrome 159 (kit chrome_f36.txt, `k_a act
         * removed same after href`). */
        realm_script(ce_realms[0],"retireC();assert(typeof Reflect.apply(C.getHref,C.loc,[])==='string')",
            "authority: retained member reads a departed target's address");
        /* A retired caller's navigation is taken and dropped: Chrome 159's
         * removed and navigated-away frames' code is told nothing and
         * navigates nothing (kit chrome_f36_retired.txt, `rt_a removed
         * lochash B`). */
        realm_script(ce_realms[0],"retireA();assert(Reflect.apply(B.replace,B.loc,['https://destination.test/'])===undefined)",
            "authority: retired caller's cross-origin-exempt method answers nothing");
        check(!os64_dom_take_navigation(f.bindings[1],&ask),"authority: and asks no navigation");
        ce_close(&f);
    }
}
