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
