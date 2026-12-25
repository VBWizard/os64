#include "internal.h"
#include "os64/fmt.h"

/* Handles increase without reuse. A frame snapshots the last issued handle;
 * cancellation can remove later callbacks in that frame, while newly requested
 * callbacks wait for the next one. The whole batch shares one runtime budget,
 * with a microtask/error checkpoint between callbacks. */
struct DAnimation {
    DAnimation *next;
    DScheduledCallback callback;
    os64_dom_t *report_owner;
    uint32_t handle, script;
};

#define FRAME_CALLBACKS_MAX 1024

static void remove_entry(os64_dom_t *dom,DAnimation **link,DAnimation *previous)
{
    DAnimation *entry=*link;
    *link=entry->next;
    if(dom->animation_last==entry)dom->animation_last=previous;
    dom->animation_count--;
    d_scheduled_clear(dom,&entry->callback);
    d_free(dom,entry);
}

static JSValue animation_method(JSContext *ctx,JSValueConst self,int argc,
                                JSValueConst *argv,int magic,JSValue *data)
{
    (void)self;
    os64_dom_t *dom=d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if(!dom)return JS_EXCEPTION;
    if(magic) {
        if(argc<1)return JS_ThrowTypeError(ctx,"cancelAnimationFrame needs a handle");
        uint32_t handle;
        if(JS_ToUint32(ctx,&handle,argv[0])<0)return JS_EXCEPTION;
        DAnimation *previous=NULL;
        for(DAnimation **link=&dom->animations;*link;previous=*link,link=&(*link)->next) {
            if((*link)->handle==handle){remove_entry(dom,link,previous);break;}
        }
        return JS_UNDEFINED;
    }
    if(argc<1||!JS_IsFunction(ctx,argv[0]))
        return JS_ThrowTypeError(ctx,"requestAnimationFrame needs a function");
    DScheduledCallback callback = D_SCHEDULED_CALLBACK_INIT;
    if(!d_scheduled_capture(dom,ctx,argv[0],&callback))return JS_EXCEPTION;
    d_owner_t owner=d_owner_live(dom,ctx);
    if(owner.is!=D_OWNER_LIVE) {
        d_scheduled_clear(dom,&callback);
        return d_owner_refusal(ctx,owner,D_INERT_WINDOW_REQUESTANIMATIONFRAME);
    }
    /* A callback that can never run (d_capture_retired) takes a handle and
     * waits for no frame, a quiet act. */
    if(d_capture_retired(callback.entry,&callback.captured)) {
        if(dom->animation_handle==UINT32_MAX){d_error(ctx,"QuotaExceededError","Too many animation callbacks");goto fail;}
        d_quiet_act(dom);
        d_scheduled_clear(dom,&callback);
        return JS_NewUint32(ctx,++dom->animation_handle);
    }
    os64_dom_t *report_owner;
    uint32_t script=d_callback_record(dom,ctx,argv[0],&report_owner);
    if(script==D_SCRIPT_FAILED)goto fail;
    if(dom->animation_count>=FRAME_CALLBACKS_MAX||dom->animation_handle==UINT32_MAX) {
        d_error(ctx,"QuotaExceededError","Too many animation callbacks");goto fail;
    }
    DAnimation *entry=d_alloc(dom,sizeof(*entry));
    if(!entry){d_error(ctx,"QuotaExceededError","DOM animation callback quota exceeded");goto fail;}
    *entry=(DAnimation){.callback=callback,.handle=++dom->animation_handle,.script=script,.report_owner=report_owner};
    callback=(DScheduledCallback)D_SCHEDULED_CALLBACK_INIT;
    uint64_t now=dom->animations?0:d_host_now_ms(dom);
    owner=d_owner_live(dom,ctx);
    bool retired=owner.is==D_OWNER_LIVE&&d_capture_retired(entry->callback.entry,&entry->callback.captured);
    if(owner.is!=D_OWNER_LIVE||retired) {
        uint32_t handle=entry->handle;
        if(retired)d_quiet_act(dom);
        d_scheduled_clear(dom,&entry->callback);d_free(dom,entry);
        return retired?JS_NewUint32(ctx,handle):d_owner_refusal(ctx,owner,D_INERT_WINDOW_REQUESTANIMATIONFRAME);
    }
    if(dom->animation_last)dom->animation_last->next=entry;
    else {
        dom->animations=entry;
        dom->animation_due=now;
    }
    dom->animation_last=entry;dom->animation_count++;
    return JS_NewUint32(ctx,entry->handle);
fail:
    d_scheduled_clear(dom,&callback);
    return JS_EXCEPTION;
}

uint64_t os64_dom_animation_next(const os64_dom_t *dom)
{
    return d_delivery_active(dom)&&dom->animations?dom->animation_due:UINT64_MAX;
}

bool os64_dom_animation_fire(os64_dom_t *dom,uint64_t now,uint64_t frame_us,os64_js_outcome_t *out)
{
    if(out)os64_memset(out,0,sizeof(*out));
    if(!out||!d_delivery_active(dom)||dom->animation_running||!dom->animations||dom->animation_due>now)return false;
    char name[OS64_JS_SOURCE_NAME_CAP];
    os64_snprintf(name,sizeof(name),"%.*s#animation-frame",(int)(sizeof(name)-20),dom->url?dom->url:"about:blank");
    uint32_t last=dom->animation_handle;
    uint64_t at=d_frame_instant(dom,frame_us);
    if(!d_delivery_active(dom))return false;
    double timestamp=d_web_animations_sample(dom,at);
    if(!d_delivery_active(dom))return false;
    dom->animation_running=true;
    if(os64_js_realm_task_begin(dom->realm,OS64_JS_ABI_ID,name,out)==OS64_JS_OK) {
        os64_js_outcome_t access;
        JSContext *ctx=os64_js_realm_context(dom->realm,OS64_JS_ABI_ID,&access);
        if(!ctx)d_outcome_fold(out,&access);
        while(ctx&&d_delivery_active(dom)&&dom->animations&&dom->animations->handle<=last) {
            DAnimation *entry=dom->animations;
            DScheduledCallback callback=entry->callback;
            entry->callback=(DScheduledCallback)D_SCHEDULED_CALLBACK_INIT;
            uint32_t script=entry->script;
            os64_dom_t *report_owner=entry->report_owner;
            remove_entry(dom,&dom->animations,NULL);
            JSValue arg=JS_NewFloat64(ctx,timestamp);
            os64_js_outcome_t call;
            DScripts before=d_script_enter(report_owner,script);
            d_scheduled_call(report_owner,&callback,callback.captured.runtime?JS_UNDEFINED:d_window_this(dom),1,&arg,&call);
            d_script_leave(report_owner,&before,true);
            d_scheduled_clear(dom,&callback);
            d_outcome_fold(out,&call);
            if(call.status==OS64_JS_EXCEPTION)d_errors_fire(report_owner,out);
            d_task_settle(dom,out);
            if(out->status!=OS64_JS_OK&&out->status!=OS64_JS_EXCEPTION&&
               out->status!=OS64_JS_UNHANDLED_REJECTION)break;
        }
        d_task_finish(dom,out);
    }
    dom->animation_running=false;
    /* What the callbacks asked for is ready from the batch's end: the host
     * paces, one batch to a frame of its display, and a batch late or long
     * makes one successor ready, not a debt of missed frames. */
    uint64_t finished=d_delivery_active(dom)?d_host_now_ms(dom):now;
    dom->animation_due=finished==UINT64_MAX?UINT64_MAX-1:finished;
    d_task_close(dom,name,out);
    return true;
}

void d_animation_drain(os64_dom_t *dom)
{
    while(dom->animations)remove_entry(dom,&dom->animations,NULL);
}

int d_animation_install(os64_dom_t *dom,JSContext *ctx,JSValueConst global)
{
    if(d_method(dom,ctx,global,"requestAnimationFrame",animation_method,1,0)<0)return -1;
    return d_method(dom,ctx,global,"cancelAnimationFrame",animation_method,1,1);
}
