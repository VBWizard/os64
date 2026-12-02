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

static void dom_audio_buffer_cases(void)
{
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
