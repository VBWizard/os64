/* HTMLIMAGEELEMENT.DECODE (slice 4a's design state § 3.2 and its lifecycle
 * table): a promise rejected with EncodingError for no source, a broken or
 * refused image, a windowless document; settled at a microtask for an
 * image already complete (and rejected if the source changed first); kept
 * for a pending one until the host's report after its load or error
 * (os64_dom_image_settle), rejected at once by a change of source, a move
 * to another document by adoption or insertion (an insertion refused
 * moves nothing and keeps them), a picture gaining or
 * losing the img, or a change to what a source before it in a picture
 * chooses by (srcset, sizes, media, type), or a script taking its last
 * source away, rejected at the next report by a change made with no
 * script running (but left pending by one that leaves no source, DEBTS.md),
 * untouched by removal, and let go unsettled by a closing
 * binding; one a load or error handler makes after changing the source
 * waits for its own request's report. */

#include <dom/canvas.h>

/* The fake's answers for src="later" and src="again", which the test
 * moves. */
static os64_dom_image_status_t decode_later = OS64_DOM_IMAGE_PENDING;
static os64_dom_image_status_t decode_again = OS64_DOM_IMAGE_PENDING;

static os64_dom_image_status_t decode_image(void *opaque, const os64_html_node_t *node, bool pixels,
                                            os64_dom_image_view_t *out)
{
    (void)opaque; (void)pixels;
    static uint32_t pixel = 0xff00ff00;
    const os64_html_attr_t *src = os64_html_attr(node, "src");
    // An img with no src in a picture takes the srcset of the source
    // before it, the whole value as one address.
    for (const os64_html_node_t *s = node->prev; src == NULL && node->parent != NULL &&
         node->parent->tag == OS64_HTML_TAG_PICTURE && s != NULL; s = s->prev)
        if (s->kind == OS64_HTML_ELEMENT && s->tag == OS64_HTML_TAG_SOURCE) src = os64_html_attr(s, "srcset");
    *out = (os64_dom_image_view_t){0};
    if (src == NULL || src->value[0] == '\0') { out->empty = true; return OS64_DOM_IMAGE_BROKEN; }
    os64_dom_image_status_t status = !strcmp(src->value, "later") ? decode_later :
                                     !strcmp(src->value, "again") ? decode_again :
                                     !strcmp(src->value, "broken") ? OS64_DOM_IMAGE_BROKEN :
                                     !strcmp(src->value, "refused") ? OS64_DOM_IMAGE_REFUSED :
                                     !strcmp(src->value, "pending") ? OS64_DOM_IMAGE_PENDING : OS64_DOM_IMAGE_READY;
    if (status == OS64_DOM_IMAGE_READY)
        out->surface = (draw2d_surface_t){&pixel, 1, 1, 4, sizeof(pixel), DRAW2D_ARGB8_STRAIGHT};
    return status;
}

/* The host's report for every img whose request finished: the event the
 * fixture does not dispatch, then the settle. How many settled. */
static unsigned decode_report(DomFixture *f, bool failed)
{
    unsigned settled = 0;
    const os64_html_node_t *node;
    bool event_failed;
    while (os64_dom_image_event(f->binding, &node, &event_failed, true)) {
        os64_js_outcome_t out;
        if (os64_dom_image_settle(f->binding, node, failed || event_failed, &out)) {
            settled++;
            if (out.status != OS64_JS_OK) fprintf(stderr, "members: decode settle: %d %s\n", out.status, out.message);
            check(out.status == OS64_JS_OK, "members: a decode settle's task completes");
        }
    }
    return settled;
}

static void members_decode_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    os64_dom_image_provider_t provider = {.acquire = decode_image};
    os64_dom_set_images(f.binding, &provider);
    decode_later = OS64_DOM_IMAGE_PENDING;
    dom_script(&f, MEMBERS_ASSERT
        "var d=Object.getOwnPropertyDescriptor(HTMLImageElement.prototype,'decode');"
        "assert(d&&typeof d.value==='function'&&d.value.length===0&&d.value.name==='decode'&&d.writable&&d.configurable);"
        "assert(!('decode' in document.createElement('div')),'an img member alone');"
        "throws('TypeError',()=>d.value.call(document.body));"
        "globalThis.got={};function note(k,p){got[k]='pending';"
        "p.then(()=>got[k]='resolved',e=>got[k]=e instanceof DOMException?e.name:'other');}"
        "var none=new Image();note('none',none.decode());"
        "var empty=new Image();empty.src='';note('empty',empty.decode());"
        "var ready=new Image();ready.src='ready';note('ready',ready.decode());"
        "var broken=new Image();broken.src='broken';note('broken',broken.decode());"
        "var refused=new Image();refused.src='refused';note('refused',refused.decode());"
        "var swapped=new Image();swapped.src='ready';note('swapped',swapped.decode());swapped.src='broken';swapped.src='ready';"
        "var windowless=document.implementation.createHTMLDocument('').createElement('img');"
        "windowless.src='ready';note('windowless',windowless.decode());"
        "assert(got.ready==='pending','a complete image settles at a microtask, not in the call');",
        "members: decode's descriptor and the settled-at-once rows");
    dom_script(&f, MEMBERS_ASSERT
        "assert(got.none==='EncodingError'&&got.empty==='EncodingError','no source rejects');"
        "assert(got.ready==='resolved','a complete image resolves');"
        "assert(got.broken==='EncodingError'&&got.refused==='EncodingError','broken and refused reject');"
        "assert(got.swapped==='EncodingError','a change of source before the microtask rejects');"
        "assert(got.windowless==='EncodingError','a windowless document rejects');",
        "members: decode's settled-at-once rows, read");
    /* Pending: kept until the report. */
    dom_script(&f, MEMBERS_ASSERT
        "globalThis.order=[];var a=document.createElement('img');a.src='later';document.body.append(a);"
        "a.onload=()=>order.push('load');"
        "var p1=a.decode(),p2=a.decode();p1.then(()=>order.push('one'));p2.then(()=>order.push('two'));"
        "note('kept',p1);"
        "var c=document.createElement('img');c.src='later';document.body.append(c);note('changed',c.decode());"
        "c.src='later2';"
        "var m=document.createElement('img');m.src='later';document.body.append(m);note('moved',m.decode());"
        "document.implementation.createHTMLDocument('').adoptNode(m);"
        "var r=document.createElement('img');r.src='later';document.body.append(r);note('removed',r.decode());r.remove();"
        "var s=document.createElement('img');s.src='later';document.body.append(s);note('same',s.decode());s.src='later';"
        "var pic=document.createElement('picture');document.body.append(pic);"
        "var q=document.createElement('img');q.src='later';document.body.append(q);note('pictured',q.decode());pic.append(q);"
        "var q2=new Image();q2.src='ready';note('pictured2',q2.decode());pic.append(q2);",
        "members: decode kept for a pending image");
    dom_script(&f, MEMBERS_ASSERT
        "assert(got.kept==='pending','kept until the report');"
        "assert(got.changed==='EncodingError','a change of source rejects at once');"
        "assert(got.moved==='EncodingError','a move to another document rejects');"
        "assert(got.removed==='pending','removal does not settle');"
        "assert(got.same==='pending','src set to its own value keeps the decode');"
        "assert(got.pictured==='EncodingError','put in a picture rejects at once');"
        "assert(got.pictured2==='EncodingError','put in a picture before the microtask rejects');",
        "members: decode's pending rows, before the report");
    decode_later = OS64_DOM_IMAGE_READY;
    check(decode_report(&f, false) >= 2, "members: the report settles the kept decodes");
    dom_script(&f, MEMBERS_ASSERT
        "assert(got.kept==='resolved'&&got.removed==='resolved'&&got.same==='resolved','a loaded image resolves what it kept');"
        "assert(order.join()==='one,two','in call order: '+order.join());",
        "members: decode's pending rows, after the report");
    /* A move by insertion into another document rejects; so does a picture
     * losing its children however they go, each removed one at a time (a
     * change record lists several only for a drained fragment). */
    decode_later = OS64_DOM_IMAGE_PENDING;
    dom_script(&f, MEMBERS_ASSERT
        "var o=document.implementation.createHTMLDocument('');"
        "var ins=document.createElement('img');ins.src='later';document.body.append(ins);note('inserted',ins.decode());"
        "o.body.append(ins);"
        /* An insertion into another document that is refused moves nothing,
         * and the decode stays kept (Codex 937 round 3). */
        "function img(k){var i=document.createElement('img');i.src='later';document.body.append(i);note(k,i.decode());return i;}"
        "throws('NotFoundError',()=>o.body.insertBefore(img('beforeRefused'),o.createElement('span')));"
        "throws('NotFoundError',()=>o.body.replaceChild(img('replaceRefused'),o.createElement('span')));"
        "var ref=o.body.appendChild(o.createElement('span'));o.body.insertBefore(img('before'),ref);"
        "o.body.replaceChild(img('replace'),ref);"
        "var fr=document.createDocumentFragment();fr.append('t',img('fragment'));o.body.append(fr);"
        "for(const how of ['replaceChildren','innerHTML','textContent']){var pc=document.createElement('picture');"
        "pc.append(document.createElement('source'));var pi=document.createElement('img');pi.src='later';pc.append(pi);"
        "pc.append(document.createElement('source'));document.body.append(pc);note(how,pi.decode());"
        "if(how==='replaceChildren')pc.replaceChildren();else pc[how]='';}"
        "var host=document.createElement('img');host.id='hostchange';host.src='later';document.body.append(host);"
        "note('host',host.decode());",
        "members: decode across an insertion and a picture emptied");
    dom_script(&f, MEMBERS_ASSERT
        "assert(got.inserted==='EncodingError','inserted into another document rejects: '+got.inserted);"
        "assert(got.before==='EncodingError'&&got.replace==='EncodingError'&&got.fragment==='EncodingError',"
        "'insertBefore, replaceChild and a fragment into another document reject: '+[got.before,got.replace,got.fragment]);"
        "assert(got.beforeRefused==='pending'&&got.replaceRefused==='pending',"
        "'a refused insertion keeps the decode: '+[got.beforeRefused,got.replaceRefused]);"
        "assert(got.replaceChildren==='EncodingError'&&got.innerHTML==='EncodingError'&&got.textContent==='EncodingError',"
        "'a picture emptied rejects: '+[got.replaceChildren,got.innerHTML,got.textContent]);",
        "members: decode's insertion and picture rows");
    /* A change made with no script running marks the kept decodes, and
     * the next report rejects them. */
    os64_html_node_t *changed = native_id(f.document->document, "hostchange");
    check(changed != NULL && os64_page_node_set_attr(f.state, changed, "src", "later2", 6, false) == OS64_HTML_OK,
          "members: the host changes an img's source between scripts");
    dom_script(&f, MEMBERS_ASSERT "assert(got.host==='pending','marked, not yet settled');",
               "members: a change with no script running settles nothing");
    decode_later = OS64_DOM_IMAGE_READY;
    decode_report(&f, false);
    dom_script(&f, MEMBERS_ASSERT "assert(got.host==='EncodingError','the next report rejects: '+got.host);"
               "assert(got.beforeRefused==='resolved'&&got.replaceRefused==='resolved',"
               "'a decode a refused insertion kept resolves at the load: '+[got.beforeRefused,got.replaceRefused]);",
               "members: the report after a change with no script running rejects");
    /* A script that takes a pending image's last source away, by removing
     * src, setting it empty or removing a picture's only source, rejects
     * at once, in the task that decoded or a later one, as HTML says
     * (Chrome 159 rejects in the same task and leaves the later task's
     * promise pending for good). The host taking it away with no script
     * running leaves the decode pending for good: no report comes for an
     * image with no source (DEBTS.md § Classic browser scripting). */
    decode_later = OS64_DOM_IMAGE_PENDING;
    dom_script(&f, MEMBERS_ASSERT
        "var gone=(key)=>{var i=document.createElement('img');i.src='later';document.body.append(i);"
        "note(key,i.decode());return i;};"
        "var pictured=(key)=>{var p=document.createElement('picture');p.innerHTML='<source srcset=\"later\"><img>';"
        "document.body.append(p);note(key,p.lastChild.decode());return p;};"
        "gone('removed-now').removeAttribute('src');gone('emptied-now').src='';pictured('unsourced-now').firstChild.remove();"
        "globalThis.later=[gone('removed-later'),gone('emptied-later'),pictured('unsourced-later')];"
        "gone('hostgone').id='hostgone';"
        "assert(got['removed-now']==='pending','settled at a microtask');",
        "members: decode, then the last source taken away in the same task");
    dom_script(&f, MEMBERS_ASSERT
        "for(const k of ['removed-now','emptied-now','unsourced-now'])"
        "assert(got[k]==='EncodingError','the same task\\'s removal rejected: '+k+' '+got[k]);"
        "later[0].removeAttribute('src');later[1].src='';later[2].firstChild.remove();",
        "members: the last source taken away in a later task");
    os64_html_node_t *hostgone = native_id(f.document->document, "hostgone");
    check(hostgone != NULL && os64_page_node_set_attr(f.state, hostgone, "src", NULL, 0, true) == OS64_HTML_OK,
          "members: the host removes an img's source between scripts");
    decode_later = OS64_DOM_IMAGE_READY;
    decode_report(&f, false);
    dom_script(&f, MEMBERS_ASSERT
        "for(const k of ['removed-later','emptied-later','unsourced-later'])"
        "assert(got[k]==='EncodingError','a later task\\'s removal rejected: '+k+' '+got[k]);"
        "assert(got.hostgone==='pending','the host\\'s removal: no report, still pending: '+got.hostgone);",
        "members: decode after its last source went away");
    /* A picture's source chooses for the img after it: a change to its
     * srcset, sizes, media or type is a change of source for the img's
     * decodes, made by a script (the source wrapped) or by the host (the
     * source never wrapped). Other attributes, a value set to what it
     * was, a source after the img and a source outside a picture change
     * nothing. */
    decode_later = OS64_DOM_IMAGE_PENDING;
    dom_script(&f, MEMBERS_ASSERT
        "var markup=(id)=>'<source id=\"'+id+'\" srcset=\"x\" media=\"all\" type=\"image/png\" sizes=\"10px\"><img src=\"later\">';"
        "var made=(tag,id,html)=>{var p=document.createElement(tag);p.innerHTML=html||markup(id);document.body.append(p);"
        "return p;};"
        "var changes={srcset:'y',sizes:'20px',media:'print',type:'image/x-none'};"
        "for(const a in changes){var p=made('picture','w-'+a);note('w-'+a,p.querySelector('img').decode());"
        "p.firstChild.setAttribute(a,changes[a]);"
        "var h=made('picture','nw-'+a);note('nw-'+a,h.querySelector('img').decode());}"
        "var keep={title:'t',width:'2',height:'2',id:'kept-id'};"
        "for(const a in keep){var p=made('picture','k-'+a);note('k-'+a,p.querySelector('img').decode());"
        "p.firstChild.setAttribute(a,keep[a]);}"
        "var s=made('picture','same');note('same',s.querySelector('img').decode());s.firstChild.setAttribute('srcset','x');"
        "var after=made('picture','after','<img src=\"later\"><source srcset=\"x\">');note('after',after.firstChild.decode());"
        "after.lastChild.setAttribute('srcset','y');"
        "var div=made('div','div');note('div',div.querySelector('img').decode());div.firstChild.setAttribute('srcset','y');",
        "members: decode beside a picture's source changes");
    static const char *const source_attrs[][2] = {{"srcset", "y"}, {"sizes", "20px"}, {"media", "print"},
                                                  {"type", "image/x-none"}};
    for (size_t i = 0; i < sizeof(source_attrs) / sizeof(source_attrs[0]); i++) {
        char id[16];
        snprintf(id, sizeof(id), "nw-%s", source_attrs[i][0]);
        os64_html_node_t *source = native_id(f.document->document, id);
        check(source != NULL && os64_page_node_set_attr(f.state, source, source_attrs[i][0], source_attrs[i][1],
                                                        strlen(source_attrs[i][1]), false) == OS64_HTML_OK,
              "members: the host changes a never-wrapped source between scripts");
    }
    dom_script(&f, MEMBERS_ASSERT
        "for(const a of ['srcset','sizes','media','type']){"
        "assert(got['w-'+a]==='EncodingError','a script changing the source\\'s '+a+' rejects at once: '+got['w-'+a]);"
        "assert(got['nw-'+a]==='pending','the host\\'s change waits for the report: '+got['nw-'+a]);}",
        "members: a source change rejects the picture's img");
    decode_later = OS64_DOM_IMAGE_READY;
    decode_report(&f, false);
    dom_script(&f, MEMBERS_ASSERT
        "for(const a of ['srcset','sizes','media','type'])"
        "assert(got['nw-'+a]==='EncodingError','a never-wrapped source\\'s '+a+' rejects at the report: '+got['nw-'+a]);"
        "for(const k of ['k-title','k-width','k-height','k-id','same','after','div'])"
        "assert(got[k]==='resolved','no change of source: '+k+' '+got[k]);",
        "members: the report after source changes");
    /* A failed request rejects; a binding closing with decodes kept lets
     * them go (fixture_free accounts for every byte). */
    decode_later = OS64_DOM_IMAGE_PENDING;
    dom_script(&f, MEMBERS_ASSERT
        "var b=new Image();b.src='later';note('failed',b.decode());"
        "var k=new Image();k.src='pending';note('dropped',k.decode());",
        "members: decode kept for a request that fails");
    decode_later = OS64_DOM_IMAGE_BROKEN;
    check(decode_report(&f, false) == 1, "members: the failed request's report settles its decode");
    dom_script(&f, MEMBERS_ASSERT
        "assert(got.failed==='EncodingError','a failed request rejects');"
        "assert(got.dropped==='pending','still kept at close');",
        "members: decode's failed row");
    /* A load or error handler that changes the source and decodes again:
     * the settle after the event leaves the new promise for the new
     * request's own report (the event is taken, the handler runs, then the
     * settle, as the host orders them). */
    for (int retry = 0; retry < 2; retry++) {
        decode_later = OS64_DOM_IMAGE_PENDING;
        decode_again = OS64_DOM_IMAGE_PENDING;
        dom_script(&f, MEMBERS_ASSERT
            "globalThis.re=new Image();re.src='later';note('before',re.decode());",
            "members: decode kept before a handler's retry");
        decode_later = retry ? OS64_DOM_IMAGE_BROKEN : OS64_DOM_IMAGE_READY;
        const os64_html_node_t *node = NULL;
        bool event_failed = false;
        check(os64_dom_image_event(f.binding, &node, &event_failed, true) && event_failed == (retry == 1),
              "members: the first request's report is taken");
        dom_script(&f, MEMBERS_ASSERT "re.src='again';note('retry',re.decode());",
                   "members: the handler changes the source and decodes again");
        os64_js_outcome_t out;
        check(!os64_dom_image_settle(f.binding, node, event_failed, &out),
              retry ? "members: an error handler's retry is not rejected by the old failure"
                    : "members: a load handler's new decode is not resolved by the old load");
        dom_script(&f, MEMBERS_ASSERT
            "assert(got.before==='EncodingError','the change rejected the first: '+got.before);"
            "assert(got.retry==='pending','the retry waits for its own request: '+got.retry);",
            "members: the retry's promise after the old request's settle");
        decode_again = OS64_DOM_IMAGE_READY;
        check(decode_report(&f, false) == 1, "members: the new request's report settles the retry");
        dom_script(&f, MEMBERS_ASSERT "assert(got.retry==='resolved','the new request resolves it: '+got.retry);",
                   "members: the retry resolves at its own report");
    }
    /* What keeps the promises asks no setter a page put on
     * Array.prototype: with a throwing one for each index used, two
     * decodes are kept and resolve at the report. */
    decode_later = OS64_DOM_IMAGE_PENDING;
    dom_script(&f, MEMBERS_ASSERT
        "for(var i=0;i<8;i++)Object.defineProperty(Array.prototype,i,{configurable:true,"
        "get(){return undefined},set(){throw Error('Array.prototype asked');}});"
        "try{var kept=new Image();kept.src='later';note('array1',kept.decode());note('array2',kept.decode());}"
        "finally{for(var j=0;j<8;j++)delete Array.prototype[j];}"
        "assert(got.array1==='pending'&&got.array2==='pending','kept: '+got.array1+' '+got.array2);",
        "members: decode kept beside a changed Array.prototype");
    decode_later = OS64_DOM_IMAGE_READY;
    decode_report(&f, false);
    dom_script(&f, MEMBERS_ASSERT
        "assert(got.array1==='resolved'&&got.array2==='resolved','resolved: '+got.array1+' '+got.array2);",
        "members: the decodes kept beside a changed Array.prototype resolve");
    fixture_free(&f);
}
