/* HTMLIMAGEELEMENT.DECODE (slice 4a's design state § 3.2 and its lifecycle
 * table): a promise rejected with EncodingError for no source, a broken or
 * refused image, a windowless document; settled at a microtask for an
 * image already complete (and rejected if the source changed first); kept
 * for a pending one until the host's report after its load or error
 * (os64_dom_image_settle), rejected at once by a change of source or a
 * move to another document, untouched by removal, and let go unsettled by
 * a closing binding. */

#include <dom/canvas.h>

/* The fake's answer for src="later", which the test moves. */
static os64_dom_image_status_t decode_later = OS64_DOM_IMAGE_PENDING;

static os64_dom_image_status_t decode_image(void *opaque, const os64_html_node_t *node, bool pixels,
                                            os64_dom_image_view_t *out)
{
    (void)opaque; (void)pixels;
    static uint32_t pixel = 0xff00ff00;
    const os64_html_attr_t *src = os64_html_attr(node, "src");
    *out = (os64_dom_image_view_t){0};
    if (src == NULL || src->value[0] == '\0') { out->empty = true; return OS64_DOM_IMAGE_BROKEN; }
    os64_dom_image_status_t status = !strcmp(src->value, "later") ? decode_later :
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
    fixture_free(&f);
}
