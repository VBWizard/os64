#include "../userland/libdom/internal.h"
#include "../userland/libdom/audio_buffer.h"

static bool audio_probe_reserve(void *opaque, size_t bytes)
{
    size_t *used = opaque;
    if (bytes > 1024 - *used) return false;
    *used += bytes;
    return true;
}

static void audio_probe_release(void *opaque, size_t bytes)
{
    size_t *used = opaque;
    check(*used >= bytes, "sample backing charge released once");
    *used -= bytes;
}

static void audio_acquisition_cases(DomFixture *f, size_t *used)
{
    os64_js_outcome_t outcome;
    os64_js_realm_t *realm = os64_js_primary_realm(f->runtime, OS64_JS_ABI_ID, &outcome);
    JSContext *ctx = os64_js_realm_context(realm, OS64_JS_ABI_ID, &outcome);
    JSValue global = JS_GetGlobalObject(ctx);
    media_script(f, "globalThis.bank=new AudioBuffer({length:120,numberOfChannels:2,sampleRate:48000});"
                 "globalThis.left=bank.getChannelData(0);globalThis.right=bank.getChannelData(1);"
                 "left[0]=.25;right[0]=.75;", "two channels before acquisition");
    JSValue bank = JS_GetPropertyStr(ctx, global, "bank");
    DAudioSamples a = {0}, b = {0}, c = {0};
    check(d_audio_buffer_acquire(ctx, bank, &a) == 0 && a.channels == 2 && a.length == 120 &&
          a.rate == 48000 && a.planes[0][0] == .25f && a.planes[1][0] == .75f, "first acquired samples");
    media_script(f, "assert(left.length===0 && right.length===0,'previous channel views detached');"
                 "let copy=new Float32Array(1);bank.copyFromChannel(copy,1);assert(copy[0]===.75,'read');"
                 "bank.copyToChannel(copy,1,120);", "read and zero-length write preserve acquired planes");
    check(d_audio_buffer_acquire(ctx, bank, &b) == 0 && *used == 960 &&
          a.planes[0] == b.planes[0] && a.planes[1] == b.planes[1], "two starts share the same samples");
    media_script(f, "let failed=false;try{bank.getChannelData(0)}catch(e){failed=e.name==='UnknownError'}"
                 "assert(failed,'shared plane exceeds budget');", "failed mutable view preserves source");
    d_audio_samples_release(&a);
    d_audio_samples_release(&b);
    media_script(f, "bank.getChannelData(0)[0]=.5;globalThis.bank=null;", "unique plane editable at quota");
    check(d_audio_buffer_acquire(ctx, bank, &c) == 0 && c.planes[0][0] == .5f && *used == 960,
          "retry after voices retire reuses the charged plane");
    JS_FreeValue(ctx, bank);
    d_audio_samples_release(&c);
    check(*used == 0, "release after dropping wrapper returns the sample budget");

    media_script(f, "globalThis.bank=new AudioBuffer({length:8,numberOfChannels:2,sampleRate:16000});"
                 "bank.getChannelData(0)[0]=2;bank.getChannelData(1)[0]=3;", "stereo clip");
    bank = JS_GetPropertyStr(ctx, global, "bank");
    check(d_audio_buffer_acquire(ctx, bank, &a) == 0 && a.length == 8, "acquire before editing");
    media_script(f, "let edit=new Float32Array([7]);bank.copyToChannel(edit,0);", "edit one channel");
    check(d_audio_buffer_acquire(ctx, bank, &b) == 0 && b.channels == 2 &&
          a.planes[0][0] == 2 && b.planes[0][0] == 7 && a.planes[1] == b.planes[1] && *used == 96,
          "later start hears edit while earlier start retains its samples");
    media_script(f, "globalThis.l=bank.getChannelData(0);globalThis.r=bank.getChannelData(1);"
                 "l[0]=11;r.buffer.transfer(64);", "edit through view and externally detach second channel");
    check(a.planes[0][0] == 2 && b.planes[0][0] == 7 && d_audio_buffer_acquire(ctx, bank, &c) == 0 &&
          c.length == 0 && c.channels == 0, "external detachment yields empty acquisition");
    media_script(f, "assert(l.length===8 && l[0]===11 && r.length===0,'first channel still attached');"
                 "globalThis.bank=globalThis.l=globalThis.r=null;", "failed acquire leaves other views alone");
    JS_FreeValue(ctx, bank);
    check(*used == 96 && a.planes[1][0] == 3 && b.planes[0][0] == 7, "playing sources outlive wrapper");
    d_audio_samples_release(&a);
    d_audio_samples_release(&b);
    check(*used == 0, "last source releases the retained planes");
    JS_FreeValue(ctx, global);
}

typedef struct {
    bool running, open, reject, connected, active, done;
    unsigned starts, releases;
    double now, when, offset, rate, stop, duration;
    const float *const *planes;
} LiveProbe;
static LiveProbe live_probe;
/* The census over Web Audio: each member line heard, said on stderr. */
static unsigned audio_census_heard;
static void audio_census_global(void *opaque, const char *name) { (void)opaque; (void)name; }
static void audio_census_member(void *opaque, const char *interface, const char *name, bool statics)
{
    (void)opaque;
    fprintf(stderr, "Web Audio: the census heard %s%s%s\n", interface, statics ? "::" : ".", name);
    audio_census_heard++;
}

static void *probe_context_open(void) { live_probe.open = true; return &live_probe; }
static void probe_context_close(void *ctx)
{
    check(ctx == &live_probe && !live_probe.active, "release renderer borrows before close");
    live_probe.open = false;
}
static void probe_context_run(void *ctx, bool running) { ((LiveProbe *)ctx)->running = running; }
static double probe_context_time(void *ctx) { return ((LiveProbe *)ctx)->now; }
static void *probe_source_reserve(void *ctx) { return live_probe.reject ? NULL : ctx; }
static void probe_source_duration(void *handle, double input_frames)
{
    check(handle == &live_probe && !live_probe.active, "duration supplied before start");
    live_probe.duration = input_frames;
}
static void probe_source_start(void *ctx, void *handle, const float *const *planes, uint32_t channels,
    uint32_t length, float sample_rate, double when, double offset, double rate, bool connected)
{
    check(ctx == handle && channels == 1 && length == 8 && sample_rate == 16000, "source format reaches renderer");
    live_probe.starts++;
    live_probe.active = true;
    live_probe.planes = planes;
    live_probe.when = when;
    live_probe.offset = offset;
    live_probe.rate = rate;
    live_probe.connected = connected;
}
static void probe_source_update(void *ctx, void *handle, double rate, bool connected, double stop)
{
    check(ctx == handle, "update addresses the open voice");
    live_probe.rate = rate;
    live_probe.connected = connected;
    live_probe.stop = stop;
}
static bool probe_source_ended(void *ctx, void *handle) { (void)ctx; (void)handle; return live_probe.done; }
static void probe_source_release(void *ctx, void *handle)
{
    check(ctx == handle && live_probe.active, "source released once");
    live_probe.active = false;
    live_probe.releases++;
}
static unsigned decode_release_count;
static int decode_status;
static uint32_t expected_decode_rate;
static void *probe_decode_submit(uint64_t *owner, const uint8_t *bytes, size_t length, uint32_t rate)
{
    if (!*owner) *owner = 1;
    check(rate == expected_decode_rate && length == 1 && *bytes == 7, "decoder receives encoded input and context rate");
    return &decode_status;
}
static int probe_decode_poll(void *job, uint32_t *channels, uint32_t *frames)
{
    *channels = 2;
    *frames = 4;
    return *(int *)job;
}
static void probe_decode_copy(void *job, float *const *planes)
{
    (void)job;
    planes[0][0] = .5f;
    planes[1][0] = -.25f;
}
static void probe_decode_release(void *job) { (void)job; ++decode_release_count; }
static const os64_dom_audio_decode_t probe_decode = {
    probe_decode_submit, probe_decode_poll, probe_decode_copy, probe_decode_release
};

static void decode_cases(DomFixture *f)
{
    os64_js_outcome_t out;
    os64_dom_set_audio_decode(f->binding, &probe_decode);
    expected_decode_rate = 48000;
    decode_release_count = 0;
    decode_status = 0;
    media_script(f, "globalThis.input=()=>new Uint8Array([7]).buffer;let data=input();"
        "globalThis.seen=[];ac.decodeAudioData(data,b=>seen.push(b)).then(b=>seen.push(b));"
        "assert(data.byteLength===0 && seen.length===0,'detached synchronously');"
        "ac.decodeAudioData(data).catch(e=>seen.push(e.name));"
        "ac.decodeAudioData(new Uint8Array(4)).catch(e=>seen.push(e.name));",
        "decode detaches the ArrayBuffer and rejects detached and view inputs");
    (void)os64_dom_media_turn(f->binding);
    check(!os64_dom_media_due(f->binding), "in-flight decoding does not spin the Window");
    decode_status = 1;
    check(os64_dom_media_turn(f->binding) && os64_dom_media_fire(f->binding, &out), "completed decode runs a media task");
    media_script(f, "assert(seen[0]==='DataCloneError' && seen[1]==='TypeError','input errors');"
        "let b=seen[2];assert(b===seen[3] && b instanceof AudioBuffer && b.length===4 && b.sampleRate===48000 && "
        "b.numberOfChannels===2 && b.getChannelData(0)[0]===.5 && b.getChannelData(1)[0]===-.25,'channel transfer');"
        "seen=[];ac.decodeAudioData(input(),null,e=>seen.push(e)).catch(e=>seen.push(e));", "decode callback and promise share the buffer");
    decode_status = -1;
    check(os64_dom_media_turn(f->binding) && os64_dom_media_fire(f->binding, &out), "failed decode runs a media task");
    media_script(f, "assert(seen.length===2 && seen[0]===seen[1] && seen[0].name==='EncodingError','failure');"
        "seen=[];for(let i=0;i<9;i++)ac.decodeAudioData(input()).catch(e=>seen.push(e.name));",
        "failure shares its error; a burst exceeds realm admission");
    media_script(f, "assert(seen.join()==='EncodingError','ninth request rejected');", "realm decode limit");
    check(decode_release_count == 2, "finished jobs retired before callbacks");
    media_script(f, "ac.close();", "closing the context cancels pending decodes");
    check(decode_release_count == 10, "closing releases every reserved job");
    for (unsigned i = 0; i < 8; ++i)
        check(os64_dom_media_fire(f->binding, &out), "cancelled decode settles on the Window");
    media_script(f, "assert(seen.filter(e=>e==='InvalidStateError').length===8,'close rejections');"
        "globalThis.ac2=new AudioContext();ac2.decodeAudioData(input());", "new context can submit after close");

}

static void audio_live_cases(void)
{
    size_t used = 0;
    os64_dom_web_audio_provider_t samples = {&used, audio_probe_reserve, audio_probe_release};
    const os64_dom_audio_live_t live = {probe_context_open, probe_context_close, probe_context_run,
        probe_context_time, probe_source_reserve, probe_source_start, probe_source_update,
        probe_source_ended, probe_source_release};
    os64_dom_options_t opts = p2b_options(P2B_URL);
    DomFixture f = fixture_base(0, 0, 0);
    os64_js_outcome_t outcome;
    f.binding = os64_dom_create_with_audio_renderer(f.runtime, f.document, f.state, &opts, false, &samples, &live, &outcome);
    if (!fixture_ready(&f)) return;
    os64_dom_set_media(f.binding, &media_provider);
    media_activated = false;
    live_probe = (LiveProbe){0};
    /* libdom's Web Audio is script compiled without its source, so a page
     * printing it sees native functions, as in another browser. */
    media_script(&f, "for(let [fn,name] of [[AudioContext,'AudioContext'],"
        "[AudioContext.prototype.createBufferSource,'createBufferSource']]){"
        "let t=String(fn);assert(t==='function '+name+'() {\\n    [native code]\\n}',t)}",
        "Web Audio prints as native functions");
    /* Web Audio is the browser's own script in the page's window: running
     * a context and a source through to the source's end leaves the census
     * no instance line (libjs patch 0064, classic.c § THE INSTANCES). */
    audio_census_heard = 0;
    os64_dom_set_global_miss(f.binding, audio_census_global, NULL);
    os64_dom_set_member_miss(f.binding, audio_census_member, NULL);
    media_script(&f, "globalThis.ac=new AudioContext();assert(ac.state==='suspended','activation');"
        "globalThis.clip=ac.createBuffer(1,8,16000);globalThis.view=clip.getChannelData(0);"
        "view[0]=.375;globalThis.tone=ac.createBufferSource();tone.buffer=clip;"
        "tone.connect(ac.destination);tone.playbackRate.value=.75;", "inactive context and editable buffer");
    media_activated = true;
    media_script(&f, "for(let [value,wanted] of [[-.5,'RangeError'],[Infinity,'TypeError'],[NaN,'TypeError'],[1n,'TypeError'],[0,'NotSupportedError']]){"
        "let name;try{tone.start(0,0,value)}catch(e){name=e.name}"
        "assert(name===wanted && view.length===8,'unconsumed start '+name)}", "invalid durations and legacy provider");
    os64_dom_set_audio_source_duration(f.binding, probe_source_duration);
    live_probe.reject = true;
    media_script(&f, "let threw=false;try{tone.start(.25,0,.5)}catch(e){threw=true}"
        "assert(threw && view.length===8,'admission before acquisition');", "source admission failure rolls back");
    live_probe.reject = false;
    media_script(&f, "tone.start(.25,.000125,.00025);assert(ac.state==='running' && view.length===0,'started');"
        "clip.getChannelData(0)[0]=1;let name;try{tone.start(0,0,-1)}catch(e){name=e.name}"
        "assert(name==='InvalidStateError','one shot');", "activated start acquires the original channels");
    check(live_probe.running && live_probe.starts == 1 && live_probe.connected &&
        live_probe.rate == .75 && live_probe.duration == 4 && live_probe.when == .25 && live_probe.offset == .000125 &&
        live_probe.planes[0][0] == .375f, "scheduled time, rate, routing and immutable samples reach the renderer");
    media_script(&f, "tone.playbackRate.value=.5;tone.disconnect();tone.stop(2);tone.stop(1);", "update and replace stop");
    check(!live_probe.connected && live_probe.rate == .5 && live_probe.stop == 1, "update reaches renderer");
    media_script(&f, "ac.suspend();assert(ac.state==='suspended','suspended');ac.resume();"
        "assert(ac.state==='running','resumed');", "suspend and resume");
    live_probe.done = true;
    (void)os64_dom_media_turn(f.binding);
    check(audio_census_heard == 0, "Web Audio: a context and a source run to its end leave no census line");
    os64_dom_set_member_miss(f.binding, NULL, NULL);
    os64_dom_set_global_miss(f.binding, NULL, NULL);
    os64_dom_set_audio_source_duration(f.binding, NULL);
    media_script(&f, "const next=ac.createBufferSource();next.buffer=clip;next.start(0,0,undefined);",
                 "an explicitly undefined duration uses the unbounded start");
    check(live_probe.starts == 2 && live_probe.releases == 1, "bounded and unbounded starts admitted");
    media_script(&f, "let s=ac.createBufferSource();s.buffer=undefined;assert(s.buffer===null,'nullable');"
        "s.buffer=clip;s.buffer=undefined;assert(s.buffer===null,'clear');"
        "let name;try{s.buffer=clip}catch(e){name=e.name}assert(name==='InvalidStateError','still one shot');",
        "nullable buffer assignments preserve the one-shot rule");
    decode_cases(&f);
    fixture_free(&f);
    check(decode_release_count == 11, "navigation cancels the remaining decode");
    check(used == 0 && !live_probe.open && live_probe.releases == 2, "navigation retires playing source and samples");
}

#include <os64/media_graph.h>

// Drive the actual core from the test rather than racing a worker against
// the script. A render must remain pending until the next media task.
static struct {
    os64_media_graph_t *graph;
    float *out;
    unsigned length, cursor, paused;
    double rate;
    bool ready, refuse;
} render_probe;

static void *render_open(double rate, uint32_t channels, uint32_t length)
{
    if (!length || channels != 1 || render_probe.graph) return NULL;
    render_probe.graph = os64_media_graph_new(rate, channels, calloc, free);
    render_probe.length = length;
    render_probe.cursor = 0;
    render_probe.rate = rate;
    return render_probe.graph;
}
static void render_close(void *handle)
{
    os64_media_graph_free(handle);
    memset(&render_probe, 0, sizeof(render_probe));
}
static double render_time(void *handle) { (void)handle; return render_probe.cursor / render_probe.rate; }
static void render_run(void *handle, bool run) { (void)handle; (void)run; }
static int render_edit(void *handle, struct os64_media_graph_change *cmd)
{
    int result = os64_media_graph_edit(handle, cmd, render_time(handle));
    if (!result && cmd->op == OS64_GRAPH_SWEEP) os64_media_graph_dispose(handle, cmd->sweep);
    return result;
}
static bool render_submit(void *handle, float *const *out)
{
    (void)handle;
    if (render_probe.refuse) return false;
    render_probe.out = out[0];
    return true;
}
static int render_poll(void *handle)
{
    (void)handle;
    if (!render_probe.ready) return 0;
    render_probe.ready = false;
    return render_probe.paused ? 2 : 1;
}
static bool render_pause(void *handle, double when)
{
    (void)handle;
    if (render_probe.paused || when != 1./8000) return false;
    render_probe.paused = 128;
    return true;
}
static void render_step(void)
{
    float data[128], *planes[] = {data};
    os64_media_graph_render(render_probe.graph, render_probe.cursor, planes);
    unsigned remaining = render_probe.length - render_probe.cursor;
    memcpy(render_probe.out + render_probe.cursor, data, (remaining < 128 ? remaining : 128) * sizeof(float));
    render_probe.cursor += 128;
    render_probe.ready = true;
}

static void audio_offline_cases(void)
{
    size_t used = 0;
    os64_dom_web_audio_provider_t provider = {&used, audio_probe_reserve, audio_probe_release};
    static const os64_dom_audio_graph_t graph = {
        render_open, render_close, render_time, render_run, render_edit, render_submit, render_poll, render_pause
    };
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_base(0, 0, 0);
    os64_js_outcome_t out;
    f.binding = os64_dom_create_with_web_audio(f.runtime, f.document, f.state, &options, false, &provider, &out);
    if (!fixture_ready(&f)) return;
    os64_dom_set_audio_graph(f.binding, &graph);
    static const os64_dom_audio_decode_t empty_decoder = {0};
    os64_dom_set_audio_decode(f.binding, &empty_decoder);
    media_script(&f, "(()=>{let c=new OfflineAudioContext(1,1,8000),hits=[],inner;"
        "for(let i=0;i<1024;i++){let failed=false;try{new GainNode(c,{gain:NaN})}catch(e){failed=e instanceof TypeError}"
        "assert(failed,'invalid gain '+i)}"
        "let n=new GainNode(c,{get channelCount(){hits.push(1);return 1},get gain(){hits.push(2);inner=c.createGain();return .5}});"
        "assert(hits.join()==='1,2'&&n.gain.value===.5&&n.channelCount===1,'convert once');"
        "try{new GainNode(c,{get gain(){throw 42}})}catch(e){assert(e===42,'original exception')}"
        "assert(inner.gain.value===1,'nested creation survived');"
        "let error;try{new GainNode(c,{get gain(){c.close();return 1}})}catch(e){error=e.name}"
        "assert(error==='InvalidStateError','closed by getter')})()", "failed constructors return capacity and preserve reentry");
    media_script(&f, "(()=>{const c=new OfflineAudioContext(1,4,8000);class G extends GainNode{}"
        "const g=new G(c);let calls=0,v={valueOf(){calls++;return 0}};"
        "assert(g.gain.value===1 && g.context===c,'subclass');"
        "for(const fn of [()=>OscillatorNode.prototype.start.call(g,v),"
        "()=>Object.getOwnPropertyDescriptor(OscillatorNode.prototype,'frequency').get.call(g),"
        "()=>AudioParam.prototype.setTargetAtTime.call(g,1,2,v),()=>AudioNode.prototype.connect.call({},g,v),"
        "()=>BaseAudioContext.prototype.createBuffer.call({},1,v,8000)]){"
        "let bad=false;try{fn()}catch(e){bad=e instanceof TypeError}assert(bad&&!calls,'check before conversion')}"
        "globalThis.rejections=0;for(const p of [AudioContext.prototype.close.call(c),"
        "OfflineAudioContext.prototype.startRendering.call(g),OfflineAudioContext.prototype.suspend.call({},v)])"
        "p.catch(e=>{if(e instanceof TypeError)rejections++});"
        "assert(c.state==='suspended'&&!calls,'wrong context');c.close();"
        "for(let k of [GainNode,AudioNode,AudioParam,BaseAudioContext,OfflineAudioContext])"
        "assert(Object.getOwnPropertyNames(k.prototype).pop()==='constructor'&&k.prototype.constructor===k&&"
        "!Object.prototype.propertyIsEnumerable.call(k.prototype,'constructor'),'prototype '+k.name)})()",
        "audio interface receivers, conversion order and descriptors");
    media_script(&f, "assert(rejections===3,'promise receiver errors')", "promise methods reject invalid receivers");
    media_script(&f, "globalThis.ctx=new OfflineAudioContext({length:129,sampleRate:8000});"
        "assert(ctx instanceof BaseAudioContext && ctx instanceof EventTarget && ctx.state==='suspended','base');"
        "globalThis.g=ctx.createGain();globalThis.src=ctx.createBufferSource();"
        "assert(src instanceof AudioScheduledSourceNode && g.gain instanceof AudioParam,'types');"
        "globalThis.late=ctx.createBuffer(1,120,8000);late.getChannelData(0).fill(1);"
        "src.connect(g).connect(ctx.destination);src.start(8/8000);src.buffer=late;"
        "g.gain.setValueAtTime(1,0).linearRampToValueAtTime(0,128/8000);"
        "globalThis.log=[];ctx.oncomplete=e=>{assert(e instanceof OfflineAudioCompletionEvent,'event type');log.push('complete');globalThis.result=e.renderedBuffer};"
        "ctx.suspend(1/8000).then(()=>log.push(ctx.state));"
        "ctx.startRendering().then(b=>log.push(b===result?'same':'different'));"
        "ctx.startRendering().catch(e=>log.push(e.name));"
        "assert(!log.length && ctx.state==='running','async');", "scheduled offline gain ramp");
    check(used == 996 && render_probe.out && !os64_dom_media_turn(f.binding), "output charged before rendering");
    if (!render_probe.out) { fixture_free(&f); return; }
    render_step();
    check(os64_dom_media_turn(f.binding) && os64_dom_media_fire(f.binding, &out), "pause delivered on the Window");
    render_probe.paused = 0;
    media_script(&f, "assert(log.join()==='InvalidStateError,suspended' && ctx.currentTime===128/8000,'pause');"
        "ctx.resume();", "one-shot start and quantum suspension");
    render_step();
    check(os64_dom_media_turn(f.binding) && os64_dom_media_fire(f.binding, &out), "offline completion media task");
    media_script(&f, "assert(log.join()==='InvalidStateError,suspended,complete,same','complete '+log);"
        "assert(ctx.state==='closed' && ctx.currentTime===256/8000 && result.length===129,'partial block');"
        "assert(g.gain.value===0 && src.playbackRate.value===1,'retained controls');"
        "ctx.decodeAudioData(new ArrayBuffer(1)).catch(e=>log.push(e.name));"
        "let a=result.getChannelData(0);for(let i=0;i<129;i++)assert(a[i]===(i<8?0:1-i/128),'sample '+i);"
        "globalThis.other=new OfflineAudioContext(1,10,8000);other.startRendering().catch(e=>log.push(e.name));",
        "completion identity and exact PCM and output budget");
    media_script(&f, "assert(log.pop()==='RangeError' && log.pop()==='EncodingError','budget and decoder');other.close();"
        "globalThis.last=new OfflineAudioContext(1,4,8000);", "construction after close");
    render_probe.refuse = true;
    media_script(&f, "last.startRendering().catch(e=>log.push(e.name))", "worker refusal");
    check(used == 996, "admission failure rolls output back");
    render_probe.refuse = false;
    media_script(&f, "assert(log.pop()==='NotSupportedError','worker refusal');"
        "last.startRendering().catch(e=>log.push(e.name));last.close();", "retry then cancel");
    media_script(&f, "assert(log.pop()==='AbortError','abort');"
        "new OfflineAudioContext(1,4,8000).startRendering()", "navigate while rendering");
    fixture_free(&f);
    check(!render_probe.graph && !used, "navigation fences the graph and releases charges");

    f = fixture_base(0, 0, 0);
    f.binding = os64_dom_create_with_web_audio(f.runtime, f.document, f.state, &options, false, &provider, &out);
    if (!fixture_ready(&f)) return;
    os64_dom_set_audio_graph(f.binding, &graph);
    os64_dom_set_audio_decode(f.binding, &probe_decode);
    expected_decode_rate = 44100;
    for (int ready = 0; ready <= 1; ++ready) {
        decode_status = ready;
        unsigned released = decode_release_count;
        media_script(&f, "globalThis.deliveries=[];globalThis.rendered=false;"
            "(()=>{const o=new OfflineAudioContext(1,8,44100);"
            "o.decodeAudioData(new Uint8Array([7]).buffer,b=>deliveries.push(b),e=>deliveries.push(e))"
            ".then(b=>deliveries.push(b),e=>deliveries.push(e));"
            "o.startRendering().then(()=>globalThis.rendered=o.state==='closed')})()",
            "submit a decode before offline rendering");
        if (!render_probe.out) { check(false, "concurrent render admitted"); fixture_free(&f); return; }
        render_step();
        check(os64_dom_media_turn(f.binding) && os64_dom_media_fire(f.binding, &out) && !render_probe.graph,
              "render completes with an independent decode");
        check(decode_release_count == released, "render completion retains queued and in-flight decodes");
        media_script(&f, "assert(rendered && !deliveries.length,'render task first')", "render precedes decode delivery");
        decode_status = 1;
        check(os64_dom_media_turn(f.binding) && os64_dom_media_fire(f.binding, &out), "deliver concurrent decode");
        media_script(&f, "assert(deliveries.length===2 && deliveries[0]===deliveries[1] && "
            "deliveries[0].sampleRate===44100 && deliveries[0].getChannelData(1)[0]===-.25,'decode survived')",
            "decode callback and promise receive the same PCM after completion");
        check(decode_release_count == released+1, "concurrent decode released once");
    }
    media_script(&f, "globalThis.c=new OfflineAudioContext(1,128,44100);c.startRendering()",
        "start offline rendering at the decode destination rate");
    check(render_probe.out != NULL, "offline render admitted for post-completion decode");
    if (!render_probe.out) { fixture_free(&f); return; }
    render_step();
    check(os64_dom_media_turn(f.binding) && os64_dom_media_fire(f.binding, &out) && !render_probe.graph,
          "offline completion retires the native graph before decode");
    media_script(&f, "assert(c.state==='closed' && c.sampleRate===44100,'closed context rate');"
        "c.decodeAudioData(new Uint8Array([7]).buffer).then(b=>globalThis.decoded=b)",
        "submit decode after offline completion");
    check(os64_dom_media_turn(f.binding) && os64_dom_media_fire(f.binding, &out), "deliver post-render decode");
    media_script(&f, "assert(decoded.sampleRate===c.sampleRate && decoded.length===4,'retained rate')",
        "decoded buffer keeps the completed context's sample rate");
    fixture_free(&f);
    check(!used, "completed context and decoded buffer release their samples");
}

// Leave the 1 KiB rollback fixture intact. The live page needs 4,800
// Float32 samples and room for the editable and acquired copies.
static bool pressure_reserve(void *opaque, size_t bytes)
{
    size_t *used = opaque;
    if (bytes > 65536 - *used) return false;
    *used += bytes;
    return true;
}

static unsigned pressure_count, pressure_nodes;
static os64_media_graph_t *pressure_last;
static double pressure_time;
static void *pressure_open(double rate, uint32_t channels, uint32_t length)
{
    (void)length;
    pressure_last = os64_media_graph_new(rate, channels, calloc, free);
    if (pressure_last) ++pressure_count;
    return pressure_last;
}
static void pressure_close(void *handle)
{
    --pressure_count;
    if (pressure_last == handle) pressure_last = NULL;
    os64_media_graph_free(handle);
}
static double pressure_clock(void *handle) { (void)handle; return pressure_time; }
static int pressure_edit(void *handle, struct os64_media_graph_change *cmd)
{
    int result = os64_media_graph_edit(handle, cmd, pressure_time);
    if (!result && cmd->op == OS64_GRAPH_CREATE) ++pressure_nodes;
    if (!result && cmd->op == OS64_GRAPH_RELEASE) --pressure_nodes;
    if (!result && cmd->op == OS64_GRAPH_SWEEP) pressure_nodes -= cmd->sweep->count;
    if (!result && cmd->op == OS64_GRAPH_SWEEP) os64_media_graph_dispose(handle, cmd->sweep);
    return result;
}
static void audio_collect(DomFixture *f)
{
    JS_RunGC(f->binding->engine);
    d_safe_point(f->binding);
}
// Feed the live graph one quantum per timer turn. A batch has a note
// every other frame so both missing sound and a late stop are detectable.
static void pressure_notes(DomFixture *f, bool master)
{
    pressure_nodes = 0;
    pressure_time = 0;
    media_script(f, master ?
        "globalThis.music=new AudioContext();globalThis.bus=music.createGain();bus.connect(music.destination)" :
        "globalThis.music=new AudioContext();globalThis.bus=music.destination",
        "long-lived live graph");
    media_script(f, "globalThis.played=0;globalThis.batch=base=>{for(let i=0;i<128;i+=2){"
        "const s=music.createConstantSource(),g=music.createGain();g.gain.value=.25;"
        "s.connect(g).connect(bus);s.onended=()=>{played++;s.disconnect()};"
        "s.start((base+i+.75)/48000);s.stop((base+i+1.75)/48000)}}", "prepare short notes");
    os64_js_outcome_t out;
    bool samples=true, slots=true, timers=true;
    for (unsigned q=0; q<64; ++q) {
        char script[80];
        snprintf(script,sizeof(script),"batch(%u)",q*128);
        if (!media_script(f, script, "schedule a batch of short notes") || !pressure_last) break;
        float left[128], right[128], *planes[]={left,right};
        os64_media_graph_render(pressure_last,q*128,planes);
        for (unsigned i=0; i<128; ++i)
            if (left[i] != (i%2 ? .25f : 0) || right[i]!=left[i]) samples=false;
        pressure_time = (q*128 + 128.25)/48000;
        for (unsigned t=0; t<4; ++t) {
            if (!os64_dom_timer_fire(f->binding, UINT64_MAX-1, &out)) break;
            if (out.status!=OS64_JS_OK) timers=false;
        }
        audio_collect(f);
        if (pressure_nodes!=(unsigned)master) slots=false;
    }
    check(samples && timers, "live output contains the scheduled frames and silence between notes");
    check(slots, "each completed batch returns to destination and any retained master");
    media_script(f, "assert(played===4096,'notes '+played);music.close();music=bus=batch=null",
                 "one completion per note across 4096 plays");
    pressure_time = 0;
}

// Run the hardware page against the synchronous provider. Check the PCM
// independently of the page's started and ended counts.
static void audio_tick_page(DomFixture *f)
{
    size_t length;
    char *html = implementation_file("tools/pages/web-audio-lifetime.html", &length);
    char *script = html ? strstr(html,"<script>") : NULL;
    char *end = script ? strstr(script,"</script>") : NULL;
    check(end != NULL, "read the Web Audio lifetime page");
    if (!end) { free(html); return; }
    *end = 0;
    media_script(f, "document.body.innerHTML='<button id=play></button><p id=live></p>"
        "<button id=start></button><p id=result></p><pre id=report></pre>'", "install lifetime controls");
    int loaded = dom_script(f, script + strlen("<script>"), "install lifetime page script");
    free(html);
    if (!loaded) return;
    uint64_t start_ms = p2b_ms;
    pressure_time = 0;
    media_script(f, "const busy=Array.from({length:8},()=>new AudioContext());"
        "document.getElementById('play').click();"
        "assert(document.getElementById('live').textContent.endsWith('0 started · 0 ended · 1 refusals'),'report refusal');"
        "busy.forEach(c=>c.close())", "report live context refusal without losing the controls");
    media_script(f, "document.getElementById('play').click()", "start 600 live ticks");
    float peak[600] = {0};
    bool stereo = true, timers = true;
    for (unsigned frame = 0; pressure_last && frame < 62*48000; frame+=128) {
        float left[128], right[128], *planes[]={left,right};
        os64_media_graph_render(pressure_last,frame,planes);
        for (unsigned i=0; i<128; ++i) {
            if (left[i]!=right[i]) stereo=false;
            // The fixture leaves a quarter second of lead, then 100 ms per tick.
            unsigned t = frame+i;
            if (t<12000 || t>=12000+600*4800) continue;
            unsigned tick = (t-12000)/4800;
            if (left[i]>peak[tick]) peak[tick]=left[i];
        }
        pressure_time = (frame+128)/48000.;
        p2b_ms = start_ms+(frame+128)/48;
        os64_js_outcome_t out;
        for (unsigned n=0; n<8 && os64_dom_timer_fire(f->binding,p2b_ms,&out); ++n)
            if (out.status!=OS64_JS_OK) timers=false;
    }
    unsigned heard=0;
    for (unsigned i=0; i<600; ++i)
        if (peak[i]>.04f && peak[i]<.09f) ++heard;
    check(timers && stereo && heard==600, "600 stereo ticks at the retained master's level");
    media_script(f, "const status=document.getElementById('live').textContent;"
        "assert(status==='Complete · 600 started · 600 ended · 0 refusals',status)", "live tick counts");
    check(!pressure_count, "live tick completion closes the context");
    media_script(f, "const b=document.getElementById('play');b.click();b.click();",
                 "stop a replay during resume");
    media_script(f, "assert(document.getElementById('live').textContent.startsWith('Stopped'),'stop')",
                 "stop does not restart the scheduler");
    check(!pressure_count, "stopping releases the live context");
    p2b_ms = start_ms;
    pressure_time = 0;
}

static void audio_pressure_cases(void)
{
    size_t used = 0;
    os64_dom_web_audio_provider_t samples = {&used, pressure_reserve, audio_probe_release};
    static const os64_dom_audio_graph_t graph = {
        pressure_open, pressure_close, pressure_clock, render_run, pressure_edit, render_submit, render_poll, render_pause
    };
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_base(0, 0, 0);
    os64_js_outcome_t out;
    f.binding = os64_dom_create_with_web_audio(f.runtime, f.document, f.state, &options, false, &samples, &out);
    if (!fixture_ready(&f)) return;
    os64_dom_set_audio_graph(f.binding, &graph);
    os64_dom_set_media(f.binding, &media_provider);
    media_activated = false;
    media_script(&f, "for(const hint of [0,-1,288001]){for(const C of [OfflineAudioContext, AudioContext]){"
        "let name;try{new C({length:1,sampleRate:48000,renderSizeHint:hint})}catch(e){name=e.name}"
        "assert(name==='NotSupportedError','invalid hint '+hint)}}", "reject invalid render sizes on an empty binding");
    check(!pressure_count, "invalid render size consumes no context");
    media_script(&f, "(()=>{let c=new AudioContext();"
        "let wave=c.createPeriodicWave([0,1],[0,0]);"
        "for(let i=0;i<12;i++)new OscillatorNode(c,{periodicWave:wave});"
        "for(let i=0;i<2;i++)c.createGain().gain.setValueCurveAtTime(new Float32Array(131073),0,1);"
        "for(let i=0;i<2;i++){let p=c.createGain().gain;for(let j=0;j<2050;j++)p.setValueAtTime(1,j)}"
        "for(let i=0;i<3;i++){let a=c.createChannelSplitter(32),b=c.createChannelMerger(32);"
        "for(let j=0;j<32;j++)for(let k=0;k<32;k++)a.connect(b,j,k)}c.close()})()",
        "recover custom waves, curve storage, timeline slots and edges under pressure");
    media_script(&f, "for(let i=0;i<32;i++){new AudioContext();new OfflineAudioContext(1,1,8000)}",
                 "abandoned live and offline contexts return admission");
    audio_collect(&f);
    check(!pressure_count, "context and destination cycle collected");
    media_script(&f, "globalThis.held=Array.from({length:8},()=>new AudioContext());"
        "let error;try{new AudioContext()}catch(e){error=e.name}assert(error==='NotSupportedError','ninth')",
        "retained contexts still enforce admission");
    uint64_t after = f.binding->audio_collect_after;
    check(after == p2b_ms+1000, "a full binding starts a one-second cooldown");
    p2b_ms += 500;
    media_script(&f, "try{new AudioContext()}catch(e){}", "repeat a refused creation in another task");
    check(f.binding->audio_collect_after == after, "a refusal during cooldown does not force another collection");
    p2b_ms += 500;
    media_script(&f, "try{new AudioContext()}catch(e){}held.pop()", "repeat a refusal after the deadline");
    check(f.binding->audio_collect_after == p2b_ms+1000, "the cooldown expires on the clock");
    p2b_ms -= 1000;
    audio_collect(&f);
    media_script(&f, "held.push(new AudioContext());held.forEach(c=>c.close());held=null;"
        "globalThis.room=new AudioContext();globalThis.control=room.createGain().gain;"
        "let count=0;let target=new EventTarget();target.addEventListener('test',()=>{"
        "for(;count<4096;count++)room.createGain()});target.dispatchEvent(new Event('test'));"
        "assert(count===4096,'listener pressure '+count);control.value=.25;"
        "for(let i=0;i<4096;i++){const n=room.createConstantSource();n.onended=()=>n.disconnect()}",
        "capacity recovery inside dispatch and cycles through an event handler");
    audio_collect(&f);
    media_script(&f, "assert(control.value===.25,'held parameter');globalThis.full=Array.from({length:510},()=>room.createGain());"
        "let error;try{room.createGain()}catch(e){error=e.name}assert(error==='RangeError','held graph');full.pop()",
        "a parameter by itself holds a graph slot");
    audio_collect(&f);
    media_script(&f, "full.push(room.createGain());room.close();assert(control.value===.25,'frozen');full=room=control=null;"
        "(()=>{let c=new OfflineAudioContext(1,8,8000),s=c.createBufferSource();"
        "s.buffer=c.createBuffer(1,8,8000);s.start()})()", "reuse one slot and abandon acquired input");
    audio_collect(&f);
    check(!used && !pressure_count, "unsubmitted render drops input samples and context");
    media_activated = true;
    media_script(&f, "globalThis.ends=0;(()=>{let c=new AudioContext(),s=c.createConstantSource();"
        "s.onended=()=>{ends++;c.close()};s.connect(c.destination);s.start(1);s.stop(1+1/48000)})()",
        "drop a live context with a future source");
    audio_collect(&f);
    check(pressure_count==1 && pressure_last, "started source pins its context through delivery");
    if (pressure_last) {
        float left[128], right[128], *planes[]={left,right};
        os64_media_graph_render(pressure_last,48000,planes);
        check(left[0]==1 && right[0]==1, "future source renders after collection");
        pressure_time = 2;
        for (unsigned i=0; i<50 && pressure_count; ++i)
            if (!os64_dom_timer_fire(f.binding, UINT64_MAX-1, &out)) break;
        media_script(&f, "assert(ends===1,'ended')", "ended handler closes dropped context");
        check(!pressure_count, "close inside ended returns context slot");
        pressure_time = 0;
    }
    media_script(&f, "(()=>{let c=new AudioContext(),s=c.createBufferSource();s.loop=true;"
        "s.buffer=c.createBuffer(1,8,48000);s.start();globalThis.loopRef=new WeakRef(c)})()",
        "drop script ownership of a running loop");
    audio_collect(&f);
    check(used && pressure_count==1, "a running loop still holds its context and samples");
    media_script(&f, "loopRef.deref().suspend();loopRef=null", "suspend the otherwise unreachable loop");
    for (unsigned i=0; i<50 && os64_dom_timer_fire(f.binding, UINT64_MAX-1, &out); ++i) {}
    audio_collect(&f);
    check(!used && !pressure_count, "user suspension permits collection after state notifications");
    audio_collect(&f);
    pressure_notes(&f, false);
    pressure_notes(&f, true);
    audio_tick_page(&f);
    fixture_free(&f);
    check(!used && !pressure_count, "tick page releases its buffer and context");
}

static void dom_audio_buffer_cases(void)
{
    audio_live_cases();
    audio_offline_cases();
    audio_pressure_cases();
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    media_script(&f, "assert(typeof AudioBuffer==='undefined' && typeof AudioContext==='undefined','off')",
                 "Web Audio opt-in");
    fixture_free(&f);
    size_t used = 0;
    os64_dom_web_audio_provider_t provider = {&used, audio_probe_reserve, audio_probe_release};
    f = fixture_base(0, 0, 0);
    os64_js_outcome_t outcome;
    f.binding = os64_dom_create_with_web_audio(f.runtime, f.document, f.state, &options, false, &provider, &outcome);
    if (!fixture_ready(&f)) return;
    audio_acquisition_cases(&f, &used);
    media_script(&f,
        "let order=[];class Clip extends AudioBuffer{};"
        "globalThis.clip=new Clip({get sampleRate(){order.push(3);return 8000},"
        "get numberOfChannels(){order.push(2);return 2},get length(){order.push(1);return 8}});"
        "assert(order.join()==='1,2,3' && clip instanceof Clip && clip instanceof AudioBuffer,'options');"
        "assert(clip.numberOfChannels===2 && clip.sampleRate===8000 && clip.length===8 && clip.duration===.001,'shape');"
        "let a=clip.getChannelData(0),b=clip.getChannelData(1);"
        "assert(a instanceof Float32Array && a.length===8 && a.every(x=>x===0) && b[0]===0,'silent');"
        "a.set([1,2,3,4]);clip.copyToChannel(a.subarray(0,3),0,1);"
        "assert(a.slice(0,4).join()==='1,1,2,3' && b[1]===0,'overlap');"
        "let dest=new Float32Array([9,9,9,9]);a[7]=.75;clip.copyFromChannel(dest.subarray(1),0,7);"
        "assert(dest.join()==='9,0.75,9,9','clipped view');"
        "clip.copyFromChannel(dest,0,4294967295);assert(dest[0]===9,'past end');"
        "for(let [fn,name] of [[()=>clip.getChannelData(2),'IndexSizeError'],"
        "[()=>clip.copyToChannel(new Uint8Array(2),0),'TypeError'],"
        "[()=>new AudioBuffer({length:1,sampleRate:7999}),'NotSupportedError'],"
        "[()=>new AudioBuffer({sampleRate:44100}),'TypeError'],"
        "[()=>new AudioBuffer({length:1,sampleRate:Infinity}),'TypeError'],"
        "[()=>new AudioBuffer({length:180,numberOfChannels:2,sampleRate:48000}),'RangeError']]){"
        "let seen='';try{fn()}catch(e){seen=e.name}assert(seen===name,'error '+seen+' '+name)}"
        "globalThis.held=a.buffer.transfer();"
        "assert(a.length===0 && new Float32Array(held)[7]===.75,'transfer');",
        "AudioBuffer construction, channel access, transfer and allocation rollback");
    check(used == 64, "transfer retains its charge and failed stereo allocation rolls back");
    fixture_free(&f);
    check(used == 0, "destroying runtime releases all sample storage");
}
