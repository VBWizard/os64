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
static void *probe_decode_submit(uint64_t *owner, const uint8_t *bytes, size_t length, uint32_t rate)
{
    if (!*owner) *owner = 1;
    check(rate == 48000 && length == 1 && *bytes == 7, "decoder receives encoded input and context rate");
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

static void dom_audio_buffer_cases(void)
{
    audio_live_cases();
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
