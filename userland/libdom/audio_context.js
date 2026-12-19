(function install(global, host) {
    "use strict";
    const contexts = new WeakMap(), nodes = new WeakMap(), params = new WeakMap(), results = new WeakMap();
    const internal = {}, AudioBuffer = global.AudioBuffer, Float32Array = global.Float32Array;
    const timer = global.setTimeout.bind(global), cancel = global.clearTimeout.bind(global);
    const invalid = message => new DOMException(message, "InvalidStateError");
    const unsupported = message => new DOMException(message, "NotSupportedError");
    const bounds = () => new DOMException("No such audio port or channel", "IndexSizeError");
    const max = 3.4028234663852886e38;
    // Operation, node and event numbers mirror media_graph.h and media_param.h.
    const CREATE=0, CHANNELS=1, CONNECT=2, DISCONNECT=3, AUTOMATE=4, RATE=5, VALUE=6,
          START=7, STOP=8, RELEASE=10, LOOP=11, WAVE=12, REDUCTION=13, ASSIGN=14;
    const BUFFER=0, GAIN=1, CONSTANT=2, OSCILLATOR=3, COMPRESSOR=4, DESTINATION=5, MERGER=6, SPLITTER=7;
    const SET=0, LINEAR=1, EXPONENTIAL=2, TARGET=3, CURVE=4, CANCEL=5, HOLD=6;
    const modes = ["max","clamped-max","explicit"];
    function number(v) {
        v = +v;
        if (!Number.isFinite(v)) throw new TypeError("Expected a finite audio value");
        return v;
    }
    const sample = v => number(Math.fround(number(v)));
    function seconds(v) {
        v = number(v);
        if (v < 0) throw new RangeError("Expected a nonnegative time");
        return v;
    }
    function edit(s, op, target=0, param=0, a=0, b=0, c=0, data=null) {
        return host.edit(s.owner.id, op, s.id, target, param, a, b, c, data);
    }
    function legacy(s) {
        if (!s.owner.graph && s.voice && s.owner.id)
            host.update(s.owner.id, s.voice, s.rate, s.connected, s.stop);
    }
    function handler(target, state, key, fn) {
        if (state[key]) target.removeEventListener(key, state[key]);
        state[key] = typeof fn === "function" ? fn : null;
        if (state[key]) target.addEventListener(key, state[key]);
    }
    function state(c, name) {
        if (name === c.state) return;
        c.state = name;
        timer(() => c.context.dispatchEvent(new Event("statechange")), 0);
    }
    function freeze(s) {
        for (const p of s.controls)
            p.value = Math.min(p.max, Math.max(p.min, edit(s, VALUE, 0, p.slot)));
    }
    function reap(c) {
        for (const node of c.active) {
            if (!c.id) break;
            const s = nodes.get(node);
            if (!host.finished(c.id, s.voice)) continue;
            if (c.graph) {
                freeze(s);
                c.controls.delete(s);
                edit(s, RELEASE);
            }
            c.active.delete(node);
            s.voice = 0;
            s.ended = true;
            node.dispatchEvent(new Event("ended"));
        }
    }
    function poll(c) {
        if (c.timer || !c.id || c.state !== "running" || !c.active.size) return;
        c.timer = timer(() => { c.timer = 0; reap(c); poll(c); }, 16);
    }
    function awaitActivation(c) {
        if (c.activationTimer || !c.id || c.userSuspended) return;
        c.activationTimer = timer(() => {
            c.activationTimer = 0;
            if (c.id && !c.userSuspended) run(c);
        }, 100);
    }
    function run(c) {
        if (c.state !== "running" && host.run(c.id, true)) {
            state(c, "running");
            for (const wait of c.pending.splice(0)) wait.resolve();
        }
        if (c.state !== "running" && (c.pending.length || c.active.size)) awaitActivation(c);
        poll(c);
    }
    function close(c) {
        if (!c.id) throw invalid("Audio context closed");
        c.frozen = host.time(c.id);
        for (const s of c.controls) freeze(s);
        c.controls.clear();
        for (const s of c.meters) s.reduction = edit(s, REDUCTION);
        c.meters.length = 0;
        host.close(c.id);
        c.id = 0;
        state(c, "closed");
        for (const wait of c.pending.splice(0)) wait.reject(invalid("Audio context closed"));
        if (c.timer) cancel(c.timer);
        if (c.activationTimer) cancel(c.activationTimer);
        c.active.clear();
    }
    function channels(s, count, mode, discrete) {
        if (!s.values && s.owner.graph && s.owner.id && !s.ended)
            edit(s, CHANNELS, 0, 0, count, mode, +discrete);
        s.count = count;
        s.mode = mode;
        s.discrete = discrete;
    }
    function dictionary(o) {
        if (o == null) return {};
        if (typeof o !== "object" && typeof o !== "function") throw new TypeError("Expected options");
        return o;
    }
    // Read inherited dictionary members once, before the derived options.
    // Getters can create other nodes or close the context.
    function channelOptions(o) {
        const count = o.channelCount;
        const channels = count === undefined ? undefined : count >>> 0;
        const m = o.channelCountMode, mode = m === undefined ? undefined : modes.indexOf(String(m));
        if (mode === -1) throw new TypeError("Invalid channel count mode");
        const i = o.channelInterpretation, interpretation = i === undefined ? undefined : String(i);
        if (interpretation !== undefined && interpretation !== "speakers" && interpretation !== "discrete")
            throw new TypeError("Invalid channel interpretation");
        return {channels, mode, interpretation};
    }
    function setCount(s, count) {
        if ((s.kind === DESTINATION || s.kind === MERGER || s.kind === SPLITTER) && count !== s.count)
            throw invalid("Fixed channel count");
        if (!count || count > (s.kind === COMPRESSOR ? 2 : 32)) throw unsupported("Unsupported channel count");
        channels(s, count, s.mode, s.discrete);
    }
    function setMode(s, mode) {
        if (mode < 0) return;
        if ((s.kind === MERGER || s.kind === SPLITTER) && mode !== 2) throw invalid("Fixed channel mode");
        if ((s.kind === DESTINATION && mode !== 2) || (s.kind === COMPRESSOR && !mode))
            throw unsupported("Unsupported channel count mode");
        channels(s, s.count, mode, s.discrete);
    }
    function setInterpretation(s, value) {
        if (s.kind === SPLITTER && value === "speakers") throw invalid("Fixed channel interpretation");
        if (value === "speakers" || value === "discrete") channels(s, s.count, s.mode, value === "discrete");
    }
    function initial(s, param, value) {
        if (value === undefined) return;
        const p = params.get(param), v = sample(value);
        s.values[p.slot] = v;
        p.value = Math.min(p.max, Math.max(p.min, v));
        if (!s.owner.graph && p.slot === 1) s.rate = p.value;
    }
    function publish(s, wave=null) {
        const c = s.owner, v = s.values;
        if (!c.id && s.open) throw invalid("Audio context closed during construction");
        if (c.serial >= 2147483647) throw new RangeError("Audio node ID limit reached");
        s.id = ++c.serial;
        if (c.graph && c.id) {
            if (s.controls) c.controls.add(s);
            if (s.kind === COMPRESSOR) c.meters.push(s);
            try {
                host.edit(c.id, CREATE, s.id, s.kind, 0, s.ports, +(wave && wave.raw), 0,
                          wave ? wave.data : null, s.count, s.mode, s.shape, s.loopStart, s.loopEnd,
                          s.discrete, s.loop, v[1], v[2], v[3], v[4], v[5]);
            } catch (e) {
                if (s.controls) c.controls.delete(s);
                if (s.kind === COMPRESSOR) c.meters.pop();
                throw e;
            }
        }
        s.values = null;
    }
    function destination(s, dest, output, input) {
        const p = params.get(dest), d = p ? p.s : nodes.get(dest);
        if (!d) throw new TypeError("Expected AudioNode or AudioParam");
        if (s.owner !== d.owner) throw new DOMException("Different contexts", "InvalidAccessError");
        if (output >= s.outputs || (!p && input >= d.inputs)) throw bounds();
        return [d, p ? p.slot : 0];
    }
    class AudioNode extends EventTarget {
        constructor(key, context, kind, o) {
            super();
            if (key !== internal) throw new TypeError("Illegal constructor");
            const owner = contexts.get(context);
            if (!owner) throw new TypeError("Expected BaseAudioContext");
            const dest = kind === DESTINATION;
            const open = !!owner.id;
            const opts = dest ? null : channelOptions(o);
            const ports = kind === MERGER ? portCount(o.numberOfInputs) :
                          kind === SPLITTER ? portCount(o.numberOfOutputs) : 1;
            const s = {__proto__:null, context, owner, kind, id:0, open, ports, values:dest ? null : {__proto__:null},
                       shape:0, loop:false, loopStart:0, loopEnd:0, inputs:+(dest || kind === GAIN || kind === COMPRESSOR),
                       outputs:+!dest, count:dest ? owner.channels : 2, mode:dest ? 2 : kind === COMPRESSOR ? 1 : 0,
                       discrete:false, voice:0, stop:-1, rate:1, buffer:null, connected:false};
            if (kind === MERGER || kind === SPLITTER) {
                s.inputs = kind === MERGER ? ports : 1;
                s.outputs = kind === SPLITTER ? ports : 1;
                s.count = s.outputs;
                s.discrete = kind === SPLITTER;
                s.mode = 2;
            }
            if (opts) {
                if (opts.channels !== undefined) setCount(s, opts.channels);
                if (opts.mode !== undefined) setMode(s, opts.mode);
                if (opts.interpretation !== undefined) setInterpretation(s, opts.interpretation);
            }
            nodes.set(this, s);
        }
        get context() { return nodes.get(this).context; }
        get numberOfInputs() { return nodes.get(this).inputs; }
        get numberOfOutputs() { return nodes.get(this).outputs; }
        get channelCount() { return nodes.get(this).count; }
        set channelCount(value) { setCount(nodes.get(this), value >>> 0); }
        get channelCountMode() { return modes[nodes.get(this).mode]; }
        set channelCountMode(value) { setMode(nodes.get(this), modes.indexOf(String(value))); }
        get channelInterpretation() { return nodes.get(this).discrete ? "discrete" : "speakers"; }
        set channelInterpretation(value) { setInterpretation(nodes.get(this), String(value)); }
        connect(dest, output=0, input=0) {
            output >>>= 0; input >>>= 0;
            const s = nodes.get(this), [d, slot] = destination(s, dest, output, input);
            if (s.owner.graph) {
                if (s.owner.id && !s.ended && !d.ended) edit(s, CONNECT, d.id, slot, output, slot ? 0 : input);
            } else {
                if (dest !== s.owner.destination) throw bounds();
                s.connected = true;
                legacy(s);
            }
            if (!slot) return dest;
        }
        disconnect(dest=undefined, output=0, input=0) {
            const s = nodes.get(this);
            let id = -1, param = 0, from = -1, to = -1;
            if (arguments.length && (nodes.has(dest) || params.has(dest))) {
                output >>>= 0; input >>>= 0;
                const [d, slot] = destination(s, dest, output, input);
                id = d.id;
                param = slot;
                if (arguments.length > 1) from = output;
                if (arguments.length > 2 && !slot) to = input;
            } else if (arguments.length) {
                from = dest >>> 0;
                if (from >= s.outputs) throw bounds();
            }
            if (s.owner.graph) {
                if (s.owner.id && !s.ended) edit(s, DISCONNECT, id, param, from, to);
            } else {
                if (id !== -1 && !s.connected) throw new DOMException("No such connection", "InvalidAccessError");
                s.connected = false;
                legacy(s);
            }
        }
    }
    class AudioDestinationNode extends AudioNode {
        constructor(key, context) { super(key, context, DESTINATION); }
        get maxChannelCount() { return nodes.get(this).owner.channels; }
    }
    function schedule(param, kind, value, time, duration=0, curve=null) {
        const p = params.get(param), s = p.s;
        value = sample(value);
        time = seconds(time);
        duration = seconds(duration);
        if (kind === EXPONENTIAL && !value) throw new RangeError("Zero exponential endpoint");
        if (kind === CURVE && !duration) throw new RangeError("Zero curve duration");
        if (s.owner.id && !s.ended && s.owner.graph)
            edit(s, AUTOMATE, kind, p.slot, value, time, duration, curve);
        if (kind === SET && time <= s.context.currentTime) {
            p.value = Math.min(p.max, Math.max(p.min, value));
            if (!s.owner.graph && p.slot === 1) { s.rate = p.value; legacy(s); }
        }
        return param;
    }
    class AudioParam {
        constructor(key, s, slot, initial, min=-max, maximum=max, fixed=false) {
            if (key !== internal) throw new TypeError("Illegal constructor");
            initial = sample(initial);
            const p = {s, slot, initial, min, max:maximum, value:initial, fixed, rate:fixed ? "k-rate" : "a-rate"};
            params.set(this, p);
            if (s.owner.id && s.owner.graph) {
                if (!s.controls) s.controls = [];
                s.controls.push(p);
            }
        }
        get value() {
            const p = params.get(this), s = p.s;
            if (s.owner.graph && s.owner.id && !s.ended)
                p.value = Math.min(p.max, Math.max(p.min, edit(s, VALUE, 0, p.slot)));
            return p.value;
        }
        set value(v) { schedule(this, SET, v, 0); }
        get automationRate() { return params.get(this).rate; }
        set automationRate(v) {
            const p = params.get(this), s = p.s;
            if (v !== "a-rate" && v !== "k-rate") return;
            if (p.fixed && v !== "k-rate") throw invalid("Fixed automation rate");
            if (s.owner.graph && s.owner.id && !s.ended) edit(s, RATE, 0, p.slot, +(v === "k-rate"));
            p.rate = v;
        }
        get defaultValue() { return params.get(this).initial; }
        get minValue() { return params.get(this).min; }
        get maxValue() { return params.get(this).max; }
        cancelAndHoldAtTime(time) { return schedule(this, HOLD, 0, time); }
        cancelScheduledValues(time) { return schedule(this, CANCEL, 0, time); }
        exponentialRampToValueAtTime(v, t) { return schedule(this, EXPONENTIAL, v, t); }
        linearRampToValueAtTime(v, t) { return schedule(this, LINEAR, v, t); }
        setTargetAtTime(v, t, tau) { return schedule(this, TARGET, v, t, number(tau)); }
        setValueAtTime(v, t) { return schedule(this, SET, v, t); }
        setValueCurveAtTime(values, time, duration) {
            const curve = Float32Array.from(values, sample);
            if (curve.length < 2) throw invalid("Curve requires two values");
            return schedule(this, CURVE, 0, time, number(duration), curve);
        }
    }
    function portCount(value) {
        const count = value === undefined ? 6 : value >>> 0;
        if (count < 1 || count > 32) throw bounds();
        return count;
    }
    class ChannelMergerNode extends AudioNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, MERGER, o);
            publish(nodes.get(this));
        }
    }
    class ChannelSplitterNode extends AudioNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, SPLITTER, o);
            publish(nodes.get(this));
        }
    }
    class GainNode extends AudioNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, GAIN, o);
            const s = nodes.get(this);
            s.gain = new AudioParam(internal, s, 1, 1);
            initial(s, s.gain, o.gain);
            publish(s);
        }
        get gain() { return nodes.get(this).gain; }
    }
    function start(node, when, offset, duration) {
        when = number(when); offset = number(offset);
        if (duration !== undefined) duration = number(duration);
        const s = nodes.get(node), c = s.owner;
        if (s.started || !c.id) throw invalid("Source cannot start");
        if (when < 0 || offset < 0 || duration < 0) throw new RangeError("Expected a nonnegative time");
        if (c.graph) {
            s.startOffset = offset;
            s.duration = duration === undefined ? -1 : duration;
            edit(s, START, 0, 0, when, offset, s.duration, s.buffer);
            s.voice = s.id;
        } else s.voice = host.start(c.id, s.buffer, when, offset, s.rate, s.connected, duration);
        s.started = true;
        c.active.add(node);
        if (!c.length && !c.userSuspended) run(c);
    }
    class AudioScheduledSourceNode extends AudioNode {
        constructor(key, context, kind, o) { super(key, context, kind, o); }
        get onended() { return nodes.get(this).endedHandler || null; }
        set onended(fn) {
            const s = nodes.get(this);
            if (s.endedHandler) this.removeEventListener("ended", s.endedHandler);
            s.endedHandler = typeof fn === "function" ? fn : null;
            if (s.endedHandler) this.addEventListener("ended", s.endedHandler);
        }
        start(when=0) { start(this, when, 0); }
        stop(when=0) {
            when = seconds(when);
            const s = nodes.get(this);
            if (!s.started) throw invalid("Source has not started");
            if (s.owner.graph && s.owner.id && !s.ended) edit(s, STOP, 0, 0, when);
            s.stop = when;
            legacy(s);
        }
    }
    function looping(s, enabled, start, end) {
        if (s.owner.graph && s.owner.id && !s.ended) edit(s, LOOP, 0, 0, +enabled, start, end);
        s.loop = enabled;
        s.loopStart = start;
        s.loopEnd = end;
    }
    class AudioBufferSourceNode extends AudioScheduledSourceNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, BUFFER, o);
            const s = nodes.get(this);
            s.param = new AudioParam(internal, s, 1, 1, -max, max, true);
            s.detune = new AudioParam(internal, s, 2, 0, -max, max, true);
            const buffer = o.buffer;
            if (buffer != null) {
                if (!(buffer instanceof AudioBuffer)) throw new TypeError("Expected AudioBuffer");
                s.buffer = buffer;
                s.assigned = true;
            }
            initial(s, s.detune, o.detune);
            s.loop = !!o.loop;
            const end = o.loopEnd;
            if (end !== undefined) s.loopEnd = number(end);
            const start = o.loopStart;
            if (start !== undefined) s.loopStart = number(start);
            initial(s, s.param, o.playbackRate);
            publish(s);
        }
        get buffer() { return nodes.get(this).buffer; }
        set buffer(v) {
            const s = nodes.get(this);
            if (v === undefined) v = null;
            if (v !== null && !(v instanceof AudioBuffer)) throw new TypeError("Expected AudioBuffer");
            if (v !== null && s.assigned) throw invalid("Buffer already assigned");
            if (v !== null && s.voice && s.owner.id && s.owner.graph)
                edit(s, ASSIGN, 0, 0, 0, s.startOffset, s.duration, v);
            if (v !== null) s.assigned = true;
            s.buffer = v;
        }
        get playbackRate() { return nodes.get(this).param; }
        get detune() { return nodes.get(this).detune; }
        get loop() { return nodes.get(this).loop; }
        set loop(v) { const s = nodes.get(this); looping(s, !!v, s.loopStart, s.loopEnd); }
        get loopStart() { return nodes.get(this).loopStart; }
        set loopStart(v) { const s = nodes.get(this); looping(s, s.loop, number(v), s.loopEnd); }
        get loopEnd() { return nodes.get(this).loopEnd; }
        set loopEnd(v) { const s = nodes.get(this); looping(s, s.loop, s.loopStart, number(v)); }
        start(when=0, offset=0, duration) { start(this, when, offset, duration); }
    }
    class ConstantSourceNode extends AudioScheduledSourceNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, CONSTANT, o);
            const s = nodes.get(this);
            s.offset = new AudioParam(internal, s, 1, 1);
            initial(s, s.offset, o.offset);
            publish(s);
        }
        get offset() { return nodes.get(this).offset; }
    }
    const waves = new WeakMap(), shapes = ["sine","square","sawtooth","triangle"];
    class PeriodicWave {
        constructor(context, o={}) {
            o = dictionary(o);
            if (!contexts.has(context)) throw new TypeError("Expected BaseAudioContext");
            const real = o.real === undefined ? null : Float32Array.from(o.real, sample);
            const imag = o.imag === undefined ? null : Float32Array.from(o.imag, sample);
            const n = real ? real.length : imag ? imag.length : 2;
            if (n < 2 || (imag && imag.length !== n)) throw bounds();
            // Bins beyond the largest supported table's Nyquist are discarded.
            const size = Math.min(n, 8192), data = new Float32Array(2 * size);
            if (real) data.set(real.subarray(0, size));
            if (imag) data.set(imag.subarray(0, size), size);
            if (!real && !imag) data[size + 1] = 1;
            waves.set(this, {data, raw:!!o.disableNormalization});
        }
    }
    class OscillatorNode extends AudioScheduledSourceNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, OSCILLATOR, o);
            const s = nodes.get(this), nyquist = s.owner.rate / 2;
            s.frequency = new AudioParam(internal, s, 1, 440, -nyquist, nyquist);
            s.detune = new AudioParam(internal, s, 2, 0, -153600, 153600);
            initial(s, s.detune, o.detune);
            initial(s, s.frequency, o.frequency);
            const periodic = o.periodicWave;
            const wave = periodic === undefined ? null : waves.get(periodic);
            if (periodic !== undefined && !wave) throw new TypeError("Expected PeriodicWave");
            const type = o.type;
            s.type = type === undefined ? "sine" : String(type);
            s.shape = shapes.indexOf(s.type);
            if (s.shape < 0 && s.type !== "custom") throw new TypeError("Invalid oscillator type");
            if (wave) { s.type = "custom"; s.shape = 4; }
            else if (s.shape < 0) throw invalid("Missing PeriodicWave");
            publish(s, wave);
        }
        get type() { return nodes.get(this).type; }
        set type(v) {
            const s = nodes.get(this);
            if (v === "custom") throw invalid("Use setPeriodicWave");
            const type = shapes.indexOf(v);
            if (type < 0) return;
            if (s.owner.id && !s.ended) edit(s, WAVE, type);
            s.type = v;
        }
        get frequency() { return nodes.get(this).frequency; }
        get detune() { return nodes.get(this).detune; }
        setPeriodicWave(value) {
            const s = nodes.get(this), wave = waves.get(value);
            if (!wave) throw new TypeError("Expected PeriodicWave");
            if (s.owner.id && !s.ended) edit(s, WAVE, 4, 0, +wave.raw, 0, 0, wave.data);
            s.type = "custom";
        }
    }
    class DynamicsCompressorNode extends AudioNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, COMPRESSOR, o);
            const s = nodes.get(this);
            s.threshold = new AudioParam(internal, s, 1, -24, -100, 0, true);
            s.knee = new AudioParam(internal, s, 2, 30, 0, 40, true);
            s.ratio = new AudioParam(internal, s, 3, 12, 1, 20, true);
            s.attack = new AudioParam(internal, s, 4, .003, 0, 1, true);
            s.release = new AudioParam(internal, s, 5, .25, 0, 1, true);
            s.reduction = 0;
            initial(s, s.attack, o.attack);
            initial(s, s.knee, o.knee);
            initial(s, s.ratio, o.ratio);
            initial(s, s.release, o.release);
            initial(s, s.threshold, o.threshold);
            publish(s);
        }
        get threshold() { return nodes.get(this).threshold; }
        get knee() { return nodes.get(this).knee; }
        get ratio() { return nodes.get(this).ratio; }
        get reduction() {
            const s = nodes.get(this);
            return s.owner.id ? edit(s, REDUCTION) : s.reduction;
        }
        get attack() { return nodes.get(this).attack; }
        get release() { return nodes.get(this).release; }
    }
    class BaseAudioContext extends EventTarget {
        constructor(key, rate, channels, length) {
            super();
            if (key !== internal) throw new TypeError("Illegal constructor");
            const c = {context:this, id:0, rate, channels, length, serial:0, meters:[], controls:new Set(), graph:host.graph(),
                       state:"suspended",active:new Set(),pending:[],timer:0,frozen:0};
            contexts.set(this, c);
            c.destination = new AudioDestinationNode(internal, this);
            c.id = host.open(rate, channels, length);
        }
        get destination() { return contexts.get(this).destination; }
        get sampleRate() { return contexts.get(this).rate; }
        get currentTime() { const c = contexts.get(this); return c.id ? host.time(c.id) : c.frozen; }
        get state() { return contexts.get(this).state; }
        get onstatechange() { return contexts.get(this).statechange || null; }
        set onstatechange(fn) { handler(this, contexts.get(this), "statechange", fn); }
        createBuffer(channels, length, sampleRate) { return new AudioBuffer({numberOfChannels:channels,length,sampleRate}); }
        createBufferSource() { return new AudioBufferSourceNode(this); }
        createChannelMerger(numberOfInputs=6) { return new ChannelMergerNode(this, {numberOfInputs}); }
        createChannelSplitter(numberOfOutputs=6) { return new ChannelSplitterNode(this, {numberOfOutputs}); }
        createConstantSource() { return new ConstantSourceNode(this); }
        createDynamicsCompressor() { return new DynamicsCompressorNode(this); }
        createGain() { return new GainNode(this); }
        createOscillator() { return new OscillatorNode(this); }
        createPeriodicWave(real, imag, options={}) {
            if (real === undefined || imag === undefined) throw new TypeError("Expected two coefficient arrays");
            return new PeriodicWave(this, {real, imag, disableNormalization:options.disableNormalization});
        }
        decodeAudioData(data, success = null, failure = null) {
            return new Promise((resolve, reject) => {
                if (!contexts.has(this) || (success !== null && typeof success !== "function") ||
                    (failure !== null && typeof failure !== "function"))
                    throw new TypeError("Invalid decodeAudioData receiver or callback");
                function finish(buffer, error) {
                    if (error) {
                        reject(error);
                        if (failure) failure(error);
                    } else {
                        resolve(buffer);
                        if (success) success(buffer);
                    }
                }
                try { host.decode(data, finish, contexts.get(this).id); }
                catch (error) {
                    reject(error);
                    if (failure && error.name !== "TypeError") timer(() => failure(error), 0);
                }
            });
        }
        get renderQuantumSize() { return 128; }
    }
    class AudioContext extends BaseAudioContext {
        constructor(o={}) {
            if (o.sampleRate !== undefined && sample(o.sampleRate) !== 48000)
                throw unsupported("Unsupported live context sample rate");
            super(internal, 48000, 2, 0);
            run(contexts.get(this));
        }
        async close() { close(contexts.get(this)); }
        async resume() {
            const c = contexts.get(this);
            if (!c.id) throw invalid("AudioContext closed");
            c.userSuspended = false;
            run(c);
            if (c.state !== "running") await new Promise((resolve, reject) => {
                c.pending.push({resolve, reject});
                awaitActivation(c);
            });
        }
        async suspend() {
            const c = contexts.get(this);
            if (!c.id) throw invalid("AudioContext closed");
            host.run(c.id, false);
            state(c, "suspended");
            c.userSuspended = true;
        }
    }
    class OfflineAudioCompletionEvent extends Event {
        constructor(type, init) {
            super(type, init);
            // The native Event constructor allocates with Event.prototype.
            Object.setPrototypeOf(this, new.target.prototype);
            const buffer = init.renderedBuffer;
            if (!(buffer instanceof AudioBuffer)) throw new TypeError("Expected AudioBuffer");
            results.set(this, buffer);
        }
        get renderedBuffer() {
            if (!results.has(this)) throw new TypeError("Illegal invocation");
            return results.get(this);
        }
    }
    class OfflineAudioContext extends BaseAudioContext {
        constructor(channels, length=undefined, rate=undefined) {
            if (arguments.length === 1 && channels != null && typeof channels === "object") {
                const o = channels;
                length = o.length;
                channels = o.numberOfChannels === undefined ? 1 : o.numberOfChannels;
                rate = o.sampleRate;
            }
            if (channels === undefined || length === undefined || rate === undefined)
                throw new TypeError("Missing offline dimensions");
            channels >>>= 0; length >>>= 0; rate = sample(rate);
            if (!length || !channels || channels > 32 || rate < 8000 || rate > 96000)
                throw unsupported("Unsupported offline dimensions");
            super(internal, rate, channels, length);
        }
        get oncomplete() { return contexts.get(this).complete || null; }
        set oncomplete(fn) { handler(this, contexts.get(this), "complete", fn); }
        get length() { return contexts.get(this).length; }
        async resume() {
            const c = contexts.get(this);
            if (!c.id || !c.started) throw invalid("No active render");
            if (c.state === "suspended") { host.run(c.id, true); state(c, "running"); }
        }
        startRendering() {
            const c = contexts.get(this);
            return new Promise((resolve, reject) => {
                if (!c.id || c.started) throw invalid("Render already started or closed");
                host.render(c.id, (status, buffer) => {
                    reap(c);
                    if (!c.id) return;
                    if (status === 2) {
                        state(c, "suspended");
                        c.pending.shift().resolve();
                        return;
                    }
                    close(c);
                    c.abort = null;
                    if (status !== 1) { reject(new DOMException("Render failed", "OperationError")); return; }
                    resolve(buffer);
                    this.dispatchEvent(new OfflineAudioCompletionEvent("complete", {renderedBuffer:buffer}));
                });
                c.abort = reject;
                c.started = true;
                state(c, "running");
            });
        }
        suspend(time) {
            const c = contexts.get(this);
            return new Promise((resolve, reject) => {
                time = number(time);
                if (!c.id) throw invalid("Audio context closed");
                host.pause(c.id, time);
                c.pending.push({time, resolve, reject});
                c.pending.sort((a,b)=>a.time-b.time);
            });
        }
        async close() {
            const c = contexts.get(this);
            close(c);
            if (c.abort) c.abort(new DOMException("Render stopped", "AbortError"));
            c.abort = null;
        }
    }
    for (const ctor of [BaseAudioContext, AudioContext, OfflineAudioContext, OfflineAudioCompletionEvent,
                        AudioNode, AudioDestinationNode, AudioParam, AudioScheduledSourceNode,
                        AudioBufferSourceNode, ConstantSourceNode, GainNode, OscillatorNode, PeriodicWave,
                        DynamicsCompressorNode, ChannelMergerNode, ChannelSplitterNode]) {
        if ([BaseAudioContext, AudioNode, AudioDestinationNode, AudioParam, AudioScheduledSourceNode].includes(ctor))
            Object.defineProperty(ctor, "length", {value:0});
        const proto = ctor.prototype;
        for (const key of Object.getOwnPropertyNames(proto))
            if (key !== "constructor") Object.defineProperty(proto, key, {enumerable:true});
        Object.defineProperty(proto, Symbol.toStringTag, {value:ctor.name, configurable:true});
        Object.defineProperty(global, ctor.name, {value:ctor, configurable:true, writable:true});
    }
})
