#include "internal.h"
#include <png/png.h>
#include <math.h>
#include "os64/fmt.h"

enum { I_DRAW,I_SMOOTH,I_QUALITY,I_EXPORT,I_WIDTH,I_HEIGHT,I_COMPLETE,I_CORS,I_CURRENT };
void os64_dom_set_images(os64_dom_t *dom,const os64_dom_image_provider_t *provider)
{
    if(dom&&!dom->closed&&!dom->departure_finishing&&!dom->departure_finished)dom->image_provider=provider?*provider:(os64_dom_image_provider_t){0};
}
void os64_dom_set_draw_image_observer(os64_dom_t *dom,os64_dom_draw_image_fn observer,void *opaque)
{
    if(dom && !dom->closed) {
        dom->draw_image_observer=observer;
        dom->draw_image_opaque=opaque;
    }
}
/* `width` and `height`, when not 0, ask for an SVG drawn at that size. */
static os64_dom_image_status_t image_acquire_sized(os64_dom_t *dom,const os64_html_node_t *node,bool pixels,
    uint32_t width,uint32_t height,os64_dom_image_view_t *view,DImageLoan *loan)
{
    *view=(os64_dom_image_view_t){0};
    *loan=(DImageLoan){0};
    // HTML loads nothing for a document no window shows (one a script made,
    // one its window has left): its image has no source, so it is asked of
    // nobody and owed no event until it is adopted into one a window shows.
    if(os64_html_node_document(node)!=dom->document->document){view->empty=true;return OS64_DOM_IMAGE_PENDING;}
    // A video's picture is the media element's to lend, in the same view and
    // with nothing to give back.
    if(node->tag==OS64_HTML_TAG_VIDEO)return d_media_still(dom,node,view);
    if(!dom->image_provider.acquire||!d_provider_enter(dom))return OS64_DOM_IMAGE_PENDING;
    *loan=(DImageLoan){dom,dom->image_provider};
    if(width&&height)return loan->provider.acquire_sized?
        loan->provider.acquire_sized(loan->provider.opaque,node,width,height,view):OS64_DOM_IMAGE_REFUSED;
    return loan->provider.acquire(loan->provider.opaque,node,pixels,view);
}
static os64_dom_image_status_t image_acquire(os64_dom_t *dom,const os64_html_node_t *node,
                                             bool pixels,os64_dom_image_view_t *view,DImageLoan *loan)
{
    return image_acquire_sized(dom,node,pixels,0,0,view,loan);
}
os64_dom_image_status_t d_image_borrow(os64_dom_t *dom,const os64_html_node_t *node,bool pixels,uint32_t width,
                                       uint32_t height,os64_dom_image_view_t *view,DImageLoan *loan)
{
    return image_acquire_sized(dom,node,pixels,width,height,view,loan);
}
void d_image_return(DImageLoan *loan,os64_dom_image_view_t *view)
{
    if(!loan->owner)return;
    /* Departure stops new acquisitions, but this producer still owns the
     * borrowed pixels/text until its matching release returns. */
    if(loan->provider.release)loan->provider.release(loan->provider.opaque,view);
    d_provider_leave(loan->owner);
    loan->owner=NULL;
}
static void image_release(DImageLoan *loan,os64_dom_image_view_t *view)
{ d_image_return(loan,view); }
static void image_update(os64_dom_t *dom)
{
    if(dom->image_provider.update&&d_provider_enter(dom)) {
        dom->image_provider.update(dom->image_provider.opaque);
        d_provider_leave(dom);
    }
}
static double image_density(const os64_dom_image_view_t *view)
{ return view->density_set?view->density:1; }
static uint32_t image_dimension(const os64_dom_image_view_t *view,bool height)
{
    double d=image_density(view), n=height?view->surface.height:view->surface.width;
    n=d>0?n/d:UINT32_MAX;
    return n>UINT32_MAX?UINT32_MAX:n>0?(uint32_t)n:0;
}
static bool image_attribute_size(const os64_html_attr_t *attr,uint32_t *out)
{
    if(!attr)return false;
    const char *s=attr->value;
    while(*s==' '||*s=='\t'||*s=='\n'||*s=='\r'||*s=='\f')s++;
    bool negative=*s=='-';
    if(*s=='+'||*s=='-')s++;
    if(*s<'0'||*s>'9')return false;
    uint64_t value=0;
    while(*s>='0'&&*s<='9') {
        value=value*10+(unsigned)(*s++-'0');
        if(value>UINT32_MAX){*out=0;return !negative;}
    }
    if(negative&&value)return false;
    *out=(uint32_t)value;return true;
}
JSValue d_image_dimension(os64_dom_t *dom,JSContext *ctx,const os64_html_node_t *node,bool height)
{
    /* Texture images created with new Image() need no layout: absent or
     * invalid dimension attributes fall back to the loaded image size. */
    dom=d_owner(dom,node);
    uint32_t value;
    if(image_attribute_size(os64_html_attr(node,height?"height":"width"),&value))
        return JS_NewUint32(ctx,value);
    dom=d_owner(dom,node);
    d_owner_t owner=d_owner_live(dom,ctx);
    if(owner.is!=D_OWNER_LIVE)
        return d_owner_refusal(ctx,owner,height?D_INERT_HTMLIMAGEELEMENT_HEIGHT:D_INERT_HTMLIMAGEELEMENT_WIDTH);
    os64_dom_image_view_t view;
    DImageLoan loan;
    os64_dom_image_status_t status=image_acquire(dom,node,false,&view,&loan);
    value=status==OS64_DOM_IMAGE_READY?image_dimension(&view,height):0;
    image_release(&loan,&view);
    return JS_NewUint32(ctx,value);
}
static bool image_element(const os64_html_node_t *n)
{ return n&&n->kind==OS64_HTML_ELEMENT&&n->ns==OS64_HTML_NS_HTML&&n->tag==OS64_HTML_TAG_IMG; }
void d_image_changed(os64_dom_t *dom,const os64_html_change_t *change)
{
    // A picture's children choose its img's source, so a change among
    // them, an img put in or taken out included, is a change of source
    // for its decodes.
    const os64_html_node_t *t=change->target;
    if(change->kind==OS64_HTML_CHANGE_CHILDREN&&t&&t->kind==OS64_HTML_ELEMENT&&
       t->ns==OS64_HTML_NS_HTML&&t->tag==OS64_HTML_TAG_PICTURE) {
        for(const os64_html_node_t *c=t->first_child;c;c=c->next) {
            DValue *e=image_element(c)?d_find(dom,c):NULL;
            if(e)d_image_decodes_changed(e);
        }
        DValue *gone=change->nremoved==1&&image_element(change->removed)?d_find(dom,change->removed):NULL;
        if(gone)d_image_decodes_changed(gone);
        return;
    }
    if(change->kind!=OS64_HTML_CHANGE_ATTR||change->attr_ns||!t||t->kind!=OS64_HTML_ELEMENT||t->ns!=OS64_HTML_NS_HTML)return;
    const char *name=change->attr_local;
    bool srcset=!os64_strcmp(name,"srcset")||!os64_strcmp(name,"sizes");
    // A value set to what it was leaves the request, and its decodes, as
    // they were (Chrome resolves them after the load).
    const os64_html_attr_t *now=os64_html_attr(t,change->attr_name);
    bool same=now&&change->attr_old&&os64_strlen(now->value)==change->attr_old_len&&
              !os64_memcmp(now->value,change->attr_old,change->attr_old_len);
    if(t->tag==OS64_HTML_TAG_SOURCE) {
        // A picture's source chooses for each img after it, so a change to
        // what the choice reads is a change of source for their decodes,
        // whether or not the source itself was ever wrapped. The binding
        // cannot see the host's choice, so a change that leaves it where
        // it was rejects too (DEBTS.md § Classic browser scripting).
        const os64_html_node_t *picture=t->parent;
        if(!picture||picture->kind!=OS64_HTML_ELEMENT||picture->ns!=OS64_HTML_NS_HTML||
           picture->tag!=OS64_HTML_TAG_PICTURE||
           (!srcset&&os64_strcmp(name,"media")&&os64_strcmp(name,"type")))return;
        bool moved=false;
        for(const os64_html_node_t *c=t->next;c;c=c->next) {
            DValue *e=image_element(c)?d_find(dom,c):NULL;
            if(!e)continue;
            if(!e->image_generation)e->image_reported=false;
            if(!same)d_image_decodes_changed(e);
            moved=true;
        }
        if(moved)d_images_moved(dom);
        return;
    }
    if(t->tag!=OS64_HTML_TAG_IMG||(!srcset&&os64_strcmp(name,"src")&&os64_strcmp(name,"crossorigin")))return;
    DValue *e=d_find(dom,t);
    if(!e)return;
    // HTML updates the image data at every set of `src`, whatever it was
    // set to: a picture already had is told again, and one its new address
    // asks for is told when it is.
    if(!e->image_generation||!os64_strcmp(name,"src"))e->image_reported=false;
    if(!same)d_image_decodes_changed(e);
    d_images_moved(dom);
}

/* ── img.decode() (HTML § 4.8.4.4; MEMBERS.md slice 4a) ─────────────────
 * The provider's answer, asked for status alone (no pixels), decides: READY
 * resolves; BROKEN and REFUSED reject with EncodingError; PENDING keeps
 * the promise for the request's load or error, which the host reports
 * through os64_dom_image_settle after it dispatches the event, so the
 * promise settles after `load` as Chrome orders them. A change to the
 * image's source, or a move to another document, rejects what is kept;
 * removal from the document does not. A binding torn down drops what is
 * kept unsettled with its registry. */

// Settles and empties `e`'s kept decodes: each resolved with undefined, or
// rejected with an EncodingError, neither of which runs page code. Inside a
// task (`outcome` given) through the realm's own call, which a task needs
// for the budget; inside a running script (`outcome` NULL) directly.
static void decodes_settle(os64_dom_t *dom,JSContext *ctx,DValueMore *more,bool resolve,os64_js_outcome_t *outcome)
{
    if(!more->decodes||!more->decodes_owed)return;
    JSValue list=more->decodes->value;
    uint32_t n=more->decodes_owed;
    more->decodes->value=JS_UNDEFINED;
    more->decodes_owed=0;
    more->decodes_doomed=false;
    for(uint32_t i=0;i<n && d_delivery_active(dom);i++) {
        JSValue fn=JS_GetPropertyUint32(ctx,list,2*i+(resolve?0:1));
        JSValue arg=resolve?JS_UNDEFINED:d_dom_exception_new(dom,ctx,"EncodingError","The source image cannot be decoded");
        if(!JS_IsException(fn)&&!JS_IsException(arg)) {
            if(outcome) {
                os64_js_outcome_t call;
                os64_js_realm_call(dom->realm,OS64_JS_ABI_ID,fn,JS_UNDEFINED,1,&arg,NULL,&call);
                d_outcome_fold(outcome,&call);
            } else JS_FreeValue(ctx,JS_Call(ctx,fn,JS_UNDEFINED,1,&arg));
        }
        // A runtime that must stop keeps its exception and settles no more.
        bool stop=!outcome&&JS_HasException(ctx)&&!d_exception_catchable(ctx);
        if(!outcome&&!stop&&JS_HasException(ctx))JS_FreeValue(ctx,JS_GetException(ctx));
        JS_FreeValue(ctx,arg);
        JS_FreeValue(ctx,fn);
        if(stop)break;
    }
    JS_FreeValue(ctx,list);
}
// `e`'s kept decodes rejected for a change of its request. A change a
// script made rejects at once; one made with no script running (the
// host's) leaves them for the request's next report, which rejects them,
// and an image it left with no source has no report (DEBTS.md).
static void decodes_reject(DValue *e)
{
    DValueMore *more=e->more;
    if(!more||!more->decodes_owed)return;
    os64_js_outcome_t access;
    JSContext *ctx=os64_js_turn_open(e->dom->runtime)?os64_js_realm_context(e->dom->realm,OS64_JS_ABI_ID,&access):NULL;
    if(ctx)decodes_settle(e->dom,ctx,more,false,NULL);
    else more->decodes_doomed=true;
}
void d_image_decodes_changed(DValue *e)
{
    if(!e->more)return;
    e->more->image_changes++;
    decodes_reject(e);
}
void d_images_adopted(os64_dom_t *from,const os64_html_node_t *root)
{
    // A wrapper is listed on the window that made it, which for an img
    // adopted before is not the one it leaves now.
    if(!from)return;
    bool wrapped=from->nimages!=0;
    for(size_t i=0;from->cluster && i<from->cluster->count && !wrapped;++i)
        wrapped=from->cluster->members[i]->nimages!=0;
    if(!wrapped)return;
    for(const os64_html_node_t *at=root;at;at=os64_html_shadow_including_next(root,at)) {
        if(at->kind!=OS64_HTML_ELEMENT||at->ns!=OS64_HTML_NS_HTML||at->tag!=OS64_HTML_TAG_IMG)continue;
        DValue *e=d_find(from,at);
        if(!e)continue;
        // Its new document may be one it was reported in before.
        e->image_reported=false;
        d_image_decodes_changed(e);
    }
}
bool os64_dom_image_settle(os64_dom_t *dom,const os64_html_node_t *node,bool failed,os64_js_outcome_t *outcome)
{
    if(!dom||!node||!d_delivery_active(dom))return false;
    DValue *e=d_find(dom,node);
    if(!e||!e->more)return false;
    // Only the decodes kept when this report was taken, and only while the
    // source is the one reported: a handler that changed it (rejecting
    // those at once) and decoded again kept promises for the new request.
    bool armed=e->more->report_armed&&e->more->report_changes==e->more->image_changes;
    e->more->report_armed=false;
    if(!armed||!e->more->decodes_owed)return false;
    // The promises settle in the realm of the wrapper's maker, but the
    // request was the reporting binding's: an img adopted from a
    // same-origin window decodes in its new document, whose provider this
    // is, and a move away since then has already rejected what it kept.
    os64_dom_t *owner=e->dom;
    bool resolve=!failed&&!e->more->decodes_doomed&&os64_html_node_document(node)==dom->document->document;
    char name[OS64_JS_SOURCE_NAME_CAP];
    os64_snprintf(name,sizeof(name),"%.*s#image-decode",(int)(sizeof(name)-40),owner->url?owner->url:"about:blank");
    // Between tasks on a live realm the begin fails only once the runtime
    // has failed for good, when nothing kept here can be settled again.
    if(os64_js_realm_task_begin(owner->realm,OS64_JS_ABI_ID,name,outcome)==OS64_JS_OK) {
        os64_js_outcome_t access;
        JSContext *ctx=os64_js_realm_context(owner->realm,OS64_JS_ABI_ID,&access);
        if(ctx)decodes_settle(owner,ctx,e->more,resolve,outcome);
        else d_outcome_fold(outcome,&access);
        d_task_finish(owner,outcome);
    }
    d_task_close(owner,name,outcome);
    return true;
}
// A decode of an image already complete, at its microtask: resolved when
// the source is unchanged since the call and the image READY, else
// rejected, so a change made in the same turn wins.
static JSValue decode_job(JSContext *ctx,int argc,JSValueConst *argv)
{
    (void)argc;
    os64_dom_t *dom=d_binding(ctx);
    const os64_html_node_t *node=dom?d_node(dom,ctx,argv[2]):NULL;
    if(!node) {
        if(!JS_HasException(ctx))return JS_UNDEFINED;
        if(!d_exception_catchable(ctx))return JS_EXCEPTION;
        JS_FreeValue(ctx,JS_GetException(ctx));
        return JS_UNDEFINED;
    }
    dom=d_owner(dom,node);
    DValue *e=d_find(dom,node);
    uint32_t changes=0;
    JS_ToUint32(ctx,&changes,argv[3]);
    bool ready=false;
    if(e&&d_more_peek(e)->image_changes==changes&&d_delivery_active(dom)&&
       os64_html_node_document(node)==dom->document->document) {
        os64_dom_image_view_t view;
        DImageLoan loan;
        ready=image_acquire(dom,node,false,&view,&loan)==OS64_DOM_IMAGE_READY&&!view.pending&&!view.empty;
        image_release(&loan,&view);
    }
    JSValue arg=ready?JS_UNDEFINED:d_dom_exception_new(dom,ctx,"EncodingError","The source image cannot be decoded");
    if(JS_IsException(arg))return JS_EXCEPTION;
    JSValue r=JS_Call(ctx,argv[ready?0:1],JS_UNDEFINED,1,&arg);
    JS_FreeValue(ctx,arg);
    return r;
}
JSValue d_image_decode_member(os64_dom_t *dom,JSContext *ctx,JSValueConst self,const os64_html_node_t *node,
                              int magic,int argc,JSValueConst *argv)
{
    (void)magic,(void)argc,(void)argv;
    JSValue resolving[2];
    // The img's (d_object_realm says why).
    JSValue promise=JS_NewPromiseCapability(d_object_realm(ctx,self),resolving);
    if(JS_IsException(promise))return promise;
    dom=d_owner(dom,node);
    DValue *e=d_find(dom,node);
    // A document with no window, or a host with no images: nothing will
    // decode. No selected source (the provider's `empty`, which a picture's
    // sources decide) is the same.
    int kind=!e||!dom->image_provider.acquire||os64_html_node_document(node)!=dom->document->document?0:-1;
    os64_dom_image_view_t view;
    DImageLoan loan;
    if(kind<0) {
        // A retired window's image decodes nothing, as Chrome's does not.
        d_owner_t owner=d_owner_live(dom,ctx);
        if(owner.is!=D_OWNER_LIVE){kind=owner.is==D_OWNER_INERT?0:2;}
        else {
            os64_dom_image_status_t status=image_acquire(dom,node,false,&view,&loan);
            kind=view.empty?0:view.pending||status==OS64_DOM_IMAGE_PENDING?1:3;
            image_release(&loan,&view);
        }
    }
    JSValue settled=JS_UNDEFINED;
    if(kind==0) {
        JSValue error=d_dom_exception_new(dom,ctx,"EncodingError","The source image cannot be decoded");
        settled=JS_IsException(error)?error:JS_Call(ctx,resolving[1],JS_UNDEFINED,1,&error);
        JS_FreeValue(ctx,error);
    } else if(kind==1) {
        // Kept against the img's change count, which counts the DOM's
        // changes to what chooses its source; a request the host replaces
        // with no such change (a resize choosing another candidate) leaves
        // the count, and they settle at the replacement's report (DEBTS.md).
        DValueMore *more=d_more(dom,ctx,e);
        if(!more)settled=JS_EXCEPTION;
        else {
            if(!more->decodes)more->decodes=d_retain(dom,ctx,JS_NewArray(ctx));
            else if(JS_IsUndefined(more->decodes->value))more->decodes->value=JS_NewArray(ctx);
            if(!more->decodes||JS_IsException(more->decodes->value)) {
                if(more->decodes)more->decodes->value=JS_UNDEFINED;
                settled=JS_EXCEPTION;
            }
            // Defined, not set: a set would ask a setter a page put on
            // Array.prototype. A pair half written is past decodes_owed.
            else if(JS_DefinePropertyValueUint32(ctx,more->decodes->value,2*more->decodes_owed,
                                                 JS_DupValue(ctx,resolving[0]),JS_PROP_C_W_E)<0||
                    JS_DefinePropertyValueUint32(ctx,more->decodes->value,2*more->decodes_owed+1,
                                                 JS_DupValue(ctx,resolving[1]),JS_PROP_C_W_E)<0)
                settled=JS_EXCEPTION;
            else more->decodes_owed++;
        }
    } else if(kind==3) {
        // The change count lives in the wrapper's DValueMore, made here so
        // a change before the microtask is counted.
        DValueMore *more=d_more(dom,ctx,e);
        JSValueConst job[4]={resolving[0],resolving[1],self,JS_NewUint32(ctx,more?more->image_changes:0)};
        if(!more||JS_EnqueueJobOwned(ctx,NULL,NULL,decode_job,4,job)<0)settled=JS_EXCEPTION;
    } else settled=JS_EXCEPTION;
    // A failure rejects (WebIDL: an operation returning a promise turns its
    // exceptions into one), unless the runtime made it uncatchable.
    if(JS_IsException(settled)&&d_exception_catchable(ctx)) {
        JSValue error=JS_GetException(ctx);
        settled=JS_Call(ctx,resolving[1],JS_UNDEFINED,1,&error);
        JS_FreeValue(ctx,error);
    }
    JS_FreeValue(ctx,resolving[0]);
    JS_FreeValue(ctx,resolving[1]);
    if(JS_IsException(settled)){JS_FreeValue(ctx,promise);return JS_EXCEPTION;}
    JS_FreeValue(ctx,settled);
    return promise;
}
/* The provider's answers (os64_dom_image_provider_t) beside the binding's
 * own image_serial: 0 when the provider gives none. */
static uint64_t image_quiet_key(os64_dom_t *dom)
{
    if(!dom->image_provider.answers||!d_provider_enter(dom))return 0;
    uint64_t answers=dom->image_provider.answers(dom->image_provider.opaque);
    d_provider_leave(dom);
    if(!answers)return 0;
    uint64_t serial=dom->cluster?dom->cluster->image_serial:dom->image_serial;
    uint64_t key=(answers^(serial*0x9E3779B97F4A7C15ull))*0xBF58476D1CE4E5B9ull;
    return (key^(key>>31))|1;
}
/* One wrapped image element's answer: true, with the event, when its load or
 * error is owed. *stop when delivery ended under the provider. */
static bool image_owed(os64_dom_t *dom,DValue *e,const os64_html_node_t **node,bool *failed,bool consume,bool *stop)
{
    if(e->node && d_owner(dom,e->node)!=dom)return false;
    if(!e->node||e->node->ns!=OS64_HTML_NS_HTML||e->node->tag!=OS64_HTML_TAG_IMG)return false;
    os64_dom_image_view_t view;
    DImageLoan loan;
    os64_dom_image_status_t status=image_acquire(dom,e->node,false,&view,&loan);
    bool skip=view.pending||view.empty||(e->image_reported && e->image_generation==view.generation);
    uint64_t generation=view.generation;
    image_release(&loan,&view);
    if(!d_delivery_active(dom)){*stop=true;return false;}
    if(skip||status==OS64_DOM_IMAGE_PENDING)return false;
    if(consume) {
        e->image_reported=true;e->image_generation=generation;
        // The decodes this report is for: those kept now, under this count.
        if(e->more) {
            e->more->report_armed=e->more->decodes_owed!=0;
            e->more->report_changes=e->more->image_changes;
        }
    }
    if(node)*node=e->node;
    if(failed)*failed=status!=OS64_DOM_IMAGE_READY;
    return true;
}
bool os64_dom_image_event(os64_dom_t *dom,const os64_html_node_t **node,bool *failed,bool consume)
{
    if(!d_delivery_active(dom)||!dom->options.modern||!dom->image_provider.acquire)return false;
    // Two looks at most. The first can discover a detached new Image whose
    // source was never read by script or layout, and the update after it
    // submits that before an idle host sleeps. The provider may settle it
    // there and then (a picture it holds already, an address it refuses),
    // with no arrival to come, so the second look answers with the event a
    // host that sleeps on "none" would never be asked for. Its own update
    // comes first though one has just run: a provider refused as it sent a
    // picture off tells its selections so at the update after.
    for(int look=0;look<2;look++) {
        image_update(dom);
        if(!d_delivery_active(dom))return false;
        // Read before the look, so a change the look itself causes (a source
        // read for the first time, a request the update after it submits)
        // moves the key the next one reads.
        uint64_t quiet=image_quiet_key(dom);
        if(quiet && quiet==dom->image_quiet)return false;
        uint64_t visited=0;
        bool owed=false,stop=false;
        // Each member's wrapped images, the newest first, as `values` holds them.
        size_t members=dom->cluster?dom->cluster->count:1;
        for(size_t i=0;i<members && !owed && !stop;++i) {
            os64_dom_t *storage=dom->cluster?dom->cluster->members[i]:dom;
            for(size_t k=storage->nimages;k>0 && !owed && !stop;--k,visited++)
                owed=image_owed(dom,storage->images[k-1],node,failed,consume,&stop);
        }
        dom->checks_visited+=visited;
        if(owed||stop)return owed;
        image_update(dom);
        dom->image_quiet=quiet;
        // The same key, or a provider that gives none: nothing was found.
        if(!d_delivery_active(dom)||image_quiet_key(dom)==quiet)return false;
    }
    return false;
}
void os64_dom_images_read(os64_dom_t *dom)
{
    if(!d_delivery_active(dom)||!dom->options.modern||!dom->image_provider.acquire)return;
    size_t members=dom->cluster?dom->cluster->count:1;
    for(size_t i=0;i<members;++i) {
        os64_dom_t *storage=dom->cluster?dom->cluster->members[i]:dom;
        for(size_t k=storage->nimages;k>0;--k) {
            const os64_html_node_t *node=storage->images[k-1]->node;
            os64_dom_t *owner=image_element(node)?d_owner(dom,node):NULL;
            if(!owner||!d_delivery_active(owner))continue;
            os64_dom_image_view_t view;
            DImageLoan loan;
            (void)image_acquire(owner,node,false,&view,&loan);
            image_release(&loan,&view);
            if(!d_delivery_active(dom))return;
        }
    }
}
static JSValue image_member(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic,JSValue *data)
{
    os64_dom_t *dom=d_callback(ctx,data,OS64_JS_ABI_ID);if(!dom)return JS_EXCEPTION;
    const os64_html_node_t *node=d_node(dom,ctx,self);
    if(!node||node->ns!=OS64_HTML_NS_HTML||node->tag!=OS64_HTML_TAG_IMG)
        return JS_ThrowTypeError(ctx,"Expected an HTMLImageElement");
    if((magic&~D_SET)==I_CORS) {
        if(magic&D_SET) {
            // A DOMString?: undefined converts to null, which removes it.
            if(!argc||JS_IsNull(argv[0])||JS_IsUndefined(argv[0])) {
                int64_t status=d_set_attr(dom,node,"crossorigin",NULL,0,true);
                return status==OS64_HTML_OK?JS_UNDEFINED:d_page_error(ctx,status);
            }
            size_t n;const char *text=JS_ToCStringLen(ctx,&n,argc?argv[0]:JS_UNDEFINED);if(!text)return JS_EXCEPTION;
            int64_t status=d_set_attr(dom,node,"crossorigin",text,n,false);JS_FreeCString(ctx,text);
            return status==OS64_HTML_OK?JS_UNDEFINED:d_page_error(ctx,status);
        }
        const os64_html_attr_t *cors=os64_html_attr(node,"crossorigin");
        return !cors?JS_NULL:JS_NewString(ctx,os64_streq_nocase(cors->value,"use-credentials")?"use-credentials":"anonymous");
    }
    dom=d_owner(dom,node);
    d_owner_t owner=d_owner_live(dom,ctx);
    if(owner.is!=D_OWNER_LIVE)
        return d_owner_refusal(ctx,owner,magic==I_CURRENT?D_INERT_HTMLIMAGEELEMENT_CURRENTSRC
                                       :magic==I_COMPLETE?D_INERT_HTMLIMAGEELEMENT_COMPLETE
                                       :magic==I_HEIGHT?D_INERT_HTMLIMAGEELEMENT_NATURALHEIGHT
                                       :D_INERT_HTMLIMAGEELEMENT_NATURALWIDTH);
    os64_dom_image_view_t view;
    DImageLoan loan;
    os64_dom_image_status_t status=image_acquire(dom,node,false,&view,&loan);
    if(magic==I_CURRENT) {
        JSValue result=JS_NewString(ctx,view.current_src?view.current_src:"");
        image_release(&loan,&view);return result;
    }
    uint32_t value=status==OS64_DOM_IMAGE_READY?image_dimension(&view,magic==I_HEIGHT):0;
    bool pending=view.pending,empty=view.empty;
    image_release(&loan,&view);
    if(magic==I_COMPLETE) {
        const os64_html_attr_t *src=os64_html_attr(node,"src");
        const os64_html_attr_t *set=os64_html_attr(node,"srcset");
        return JS_NewBool(ctx,empty||(!pending && (status==OS64_DOM_IMAGE_READY||status==OS64_DOM_IMAGE_BROKEN||
            ((!src||!src->value[0])&&(!set||!set->value[0])))));
    }
    return JS_NewUint32(ctx,value);
}
static JSValue exported(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic,JSValue *data)
{
    (void)magic;
    os64_dom_t *dom=d_callback(ctx,data,OS64_JS_ABI_ID);if(!dom)return JS_EXCEPTION;
    const os64_html_node_t *node=d_node(dom,ctx,self);
    if(!node||d_node_kind(node)!=D_PROTO_CANVAS)return JS_ThrowTypeError(ctx,"Expected an HTMLCanvasElement");
    /* Conversion may run script; PNG is also the fallback for other MIME types.
     * The optional quality is any, so a PNG export does not coerce it. */
    if(argc&&!JS_IsUndefined(argv[0])) {
        const char *type=JS_ToCString(ctx,argv[0]);if(!type)return JS_EXCEPTION;JS_FreeCString(ctx,type);
    }
    DValue *e=d_find(dom,node);
    if(d_canvas_prepare(e)!=CANVAS_OK)return JS_NewString(ctx,"data:,");
    if(!canvas_origin_clean(d_more_peek(e)->canvas))return d_error(ctx,"SecurityError","Canvas contains an image from another origin");
    canvas_bitmap_t bitmap;
    if(canvas_bitmap(d_more_peek(e)->canvas,&bitmap)!=CANVAS_OK||!bitmap.width||!bitmap.height)return JS_NewString(ctx,"data:,");
    size_t png_size;
    if(os64_png_encode_size(bitmap.width,bitmap.height,&png_size)!=OS64_PNG_OK)return JS_NewString(ctx,"data:,");
    const char prefix[]="data:image/png;base64,";
    size_t encoded=(png_size+2)/3*4,total=png_size+sizeof(prefix)-1+encoded;
    unsigned char *bytes;
    if(d_canvas_allocate(dom,total,(void **)&bytes)!=OS64_GEOMETRY_OK)return JS_NewString(ctx,"data:,");
    size_t written;
    os64_png_status_t status=os64_png_encode(bitmap.pixels,bitmap.width,bitmap.height,bitmap.stride,
        bitmap.capacity,true,bytes,png_size,&written);
    JSValue result;
    if(status!=OS64_PNG_OK)result=JS_NewString(ctx,"data:,");
    else {
        char *url=(char *)bytes+png_size;
        for(size_t i=0;i<sizeof(prefix)-1;++i)url[i]=prefix[i];
        static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        size_t out=sizeof(prefix)-1;
        for(size_t i=0;i<written;i+=3) {
            uint32_t n=(uint32_t)bytes[i]<<16;
            if(i+1<written)n|=(uint32_t)bytes[i+1]<<8;
            if(i+2<written)n|=bytes[i+2];
            url[out++]=alphabet[n>>18];url[out++]=alphabet[(n>>12)&63];
            url[out++]=i+1<written?alphabet[(n>>6)&63]:'=';
            url[out++]=i+2<written?alphabet[n&63]:'=';
        }
        result=JS_NewStringLen(ctx,url,out);
    }
    d_canvas_release(dom,bytes,total);return result;
}
/* `source_node` is NULL for an ImageBitmap, which `bitmap_view` lends as it lies. */
static JSValue draw_from_source(JSContext *ctx,os64_dom_t *dom,DValue *e,const os64_html_node_t *source_node,
                                const os64_dom_image_view_t *bitmap_view,unsigned count,const double *v,
                                os64_dom_image_draw_t *draw)
{
    os64_dom_t *source_owner=source_node?d_owner(dom,source_node):NULL;
    os64_dom_image_view_t image={0};DImageLoan loan={0};
    if(!source_node)image=*bitmap_view;
    else if(source_node->tag==OS64_HTML_TAG_CANVAS) {
        DValue *source=d_find(dom,source_node);
        if(d_canvas_prepare(source)!=CANVAS_OK)return d_error(ctx,"InvalidStateError","Canvas source is unavailable");
        canvas_bitmap_t bitmap;
        if(canvas_bitmap(d_more_peek(source)->canvas,&bitmap)!=CANVAS_OK||!bitmap.width||!bitmap.height)
            return d_error(ctx,"InvalidStateError","Canvas source has no pixels");
        image.surface=(draw2d_surface_t){(void *)bitmap.pixels,bitmap.width,bitmap.height,bitmap.stride,bitmap.capacity,DRAW2D_ARGB8_PREMULTIPLIED};
        image.origin_clean=canvas_origin_clean(d_more_peek(source)->canvas);
    } else {
        // A retired window's image draws nothing, as one not yet decoded.
        d_owner_t owner=d_owner_live(source_owner,ctx);
        if(owner.is!=D_OWNER_LIVE)return owner.is==D_OWNER_INERT?JS_UNDEFINED:JS_EXCEPTION;
        os64_dom_image_status_t status=image_acquire(source_owner,source_node,true,&image,&loan);
        if(status!=OS64_DOM_IMAGE_READY) {
            image_release(&loan,&image);
            // A video with no picture to lend draws nothing, whatever the
            // reason; one refused is on the host's record (d_media_still).
            return status==OS64_DOM_IMAGE_PENDING||source_node->tag==OS64_HTML_TAG_VIDEO?JS_UNDEFINED:
                d_error(ctx,status==OS64_DOM_IMAGE_REFUSED?"QuotaExceededError":"InvalidStateError","Image source is unavailable");
        }
        // A video's pixels are opaque, so straight and premultiplied are the
        // same bytes, and libdraw2d has its fast scaling for straight ones
        // (draw2d_image_route).
        if(source_node->tag==OS64_HTML_TAG_VIDEO)image.surface.format=DRAW2D_ARGB8_STRAIGHT;
    }
    if(draw) {
        draw->acquired=os64_js_ledger_now();
        draw->ready=true;
    }
    double density=image_density(&image);
    double sx=0,sy=0,sw=image.surface.width,sh=image.surface.height,dx=v[0],dy=v[1],
        dw=density>0?sw/density:UINT32_MAX,dh=density>0?sh/density:UINT32_MAX;
    if(count==4){dw=v[2];dh=v[3];}
    if(count==8){sx=v[0]*density;sy=v[1]*density;sw=v[2]*density;sh=v[3]*density;dx=v[4];dy=v[5];dw=v[6];dh=v[7];}
    d_canvas_sync(e);
    canvas_context_t *canvas=d_more_peek(e)->canvas;
    canvas_status_t status=CANVAS_OK;
    if(canvas)status=canvas_draw_image_traced(canvas,&image.surface,image.origin_clean,
        sx,sy,sw,sh,dx,dy,dw,dh,draw?&draw->canvas:NULL);
    image_release(&loan,&image);
    return d_canvas_result(ctx,status);
}
static JSValue member_on(JSContext *ctx, os64_dom_t *dom, DValue *e, int argc, JSValueConst *argv, int magic)
{
    dom = e->dom;
    bool set=magic&D_SET;magic&=~D_SET;
    if(magic==I_SMOOTH||magic==I_QUALITY) {
        bool enabled=false;unsigned quality=0;bool valid=true;
        if(set) {
            if(magic==I_SMOOTH)enabled=JS_ToBool(ctx,argc?argv[0]:JS_UNDEFINED);
            else {
                size_t n;const char *s=JS_ToCStringLen(ctx,&n,argc?argv[0]:JS_UNDEFINED);if(!s)return JS_EXCEPTION;
                if(n==3&&!os64_memcmp(s,"low",3))quality=0;
                else if(n==6&&!os64_memcmp(s,"medium",6))quality=1;
                else if(n==4&&!os64_memcmp(s,"high",4))quality=2;
                else valid=false;
                JS_FreeCString(ctx,s);
            }
        }
        d_canvas_sync(e);canvas_state_t state={.image_smoothing=true};
        if(d_more_peek(e)->canvas)canvas_state(d_more_peek(e)->canvas,&state);
        if(set)return !valid||!d_more_peek(e)->canvas?JS_UNDEFINED:d_canvas_result(ctx,canvas_set_smoothing(d_more_peek(e)->canvas,
            magic==I_SMOOTH?enabled:state.image_smoothing,magic==I_QUALITY?quality:state.image_quality));
        return magic==I_SMOOTH?JS_NewBool(ctx,state.image_smoothing):
            JS_NewString(ctx,state.image_quality==2?"high":state.image_quality==1?"medium":"low");
    }
    if(argc<3||(argc>3&&argc<5)||(argc>5&&argc<9))return JS_ThrowTypeError(ctx,"drawImage requires three, five or nine arguments");
    os64_dom_image_view_t bitmap={0};
    bool of_bitmap=d_image_bitmap_view(argv[0],&bitmap.surface,&bitmap.origin_clean);
    const os64_html_node_t *source_node=of_bitmap?NULL:d_node(dom,ctx,argv[0]);
    if(!of_bitmap&&(!source_node||source_node->ns!=OS64_HTML_NS_HTML||
       (source_node->tag!=OS64_HTML_TAG_CANVAS&&source_node->tag!=OS64_HTML_TAG_IMG&&
        source_node->tag!=OS64_HTML_TAG_VIDEO)))
        return JS_ThrowTypeError(ctx,"Expected a supported Canvas image source");
    unsigned count=argc>=9?8:argc>=5?4:2;double v[8];
    for(unsigned i=0;i<count;++i)if(JS_ToFloat64(ctx,&v[i],argv[i+1])<0)return JS_EXCEPTION;
    /* Asked again: converting a number may have closed it. */
    if(of_bitmap&&d_image_bitmap_view(argv[0],&bitmap.surface,&bitmap.origin_clean)&&!bitmap.surface.pixels)
        return d_error(ctx,"InvalidStateError",JS_GetErrorDialect(ctx)==JS_ERROR_DIALECT_V8?
            "Failed to execute 'drawImage' on 'CanvasRenderingContext2D': The image source is detached":
            "The image source is detached");
    for(unsigned i=0;i<count;++i)if(!isfinite(v[i]))return JS_UNDEFINED;
    if(!dom->draw_image_observer)
        return draw_from_source(ctx,dom,e,source_node,&bitmap,count,v,NULL);
    os64_dom_image_draw_t draw={.canvas.now=os64_js_ledger_now,.began=os64_js_ledger_now()};
    JSValue result=draw_from_source(ctx,dom,e,source_node,&bitmap,count,v,&draw);
    draw.finished=os64_js_ledger_now();
    if(!draw.ready)draw.acquired=draw.finished;
    dom->draw_image_observer(dom->draw_image_opaque,&draw);
    return result;
}
static JSValue member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    return d_canvas_method(ctx, self, data, member_on, argc, argv, magic);
}
int d_canvas_images_install(os64_dom_t *dom,JSContext *ctx,JSValueConst prototype)
{
    if(d_method(dom,ctx,prototype,"drawImage",member,3,I_DRAW)<0||
       d_accessor(dom,ctx,prototype,"imageSmoothingEnabled",member,I_SMOOTH,true)<0||
       d_accessor(dom,ctx,prototype,"imageSmoothingQuality",member,I_QUALITY,true)<0||
       d_method(dom,ctx,dom->prototypes[D_PROTO_CANVAS]->value,"toDataURL",exported,0,I_EXPORT)<0)return -1;
    JSValueConst image=dom->prototypes[D_PROTO_IMAGE]->value;
    return d_accessor(dom,ctx,image,"naturalWidth",image_member,I_WIDTH,false)<0||
        d_accessor(dom,ctx,image,"naturalHeight",image_member,I_HEIGHT,false)<0||
        d_accessor(dom,ctx,image,"complete",image_member,I_COMPLETE,false)<0||
        d_accessor(dom,ctx,image,"currentSrc",image_member,I_CURRENT,false)<0||
        d_accessor(dom,ctx,image,"crossOrigin",image_member,I_CORS,true)<0?-1:0;
}
