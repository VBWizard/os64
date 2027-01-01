(function install(global, host) {
    "use strict";
    // Private fields keep the state cycles visible to the collector. A
    // weak-map value pointing back to its key is a strong path in QuickJS.
    let contextOf, nodeOf, paramOf;
    const object = v => v !== null && (typeof v === "object" || typeof v === "function");
    const Weak = global.WeakRef, Set = global.Set;
    const bind = f => Function.prototype.call.bind(f);
    const deref = bind(Weak.prototype.deref), add = bind(Set.prototype.add), remove = bind(Set.prototype.delete);
    const visit = bind(Set.prototype.forEach), clear = bind(Set.prototype.clear);
    const size = bind(Object.getOwnPropertyDescriptor(Set.prototype, "size").get);
    const min = Math.min, maxValue = Math.max, fround = Math.fround, finite = Number.isFinite;
    const indexOf = bind(Array.prototype.indexOf);
    const weakGet = bind(WeakMap.prototype.get), weakSet = bind(WeakMap.prototype.set);
    const slots = host.slots();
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
    function illegal() { throw new TypeError("Illegal invocation"); }
    function contextState(self, offline) {
        const c = contextOf(self);
        if (!c || (offline !== undefined && !!c.length !== offline)) illegal();
        return c;
    }
    function nodeState(self, kind) {
        const s = nodeOf(self);
        if (!s || (kind !== undefined && kind !== s.kind)) illegal();
        return s;
    }
    function scheduled(self) {
        const s = nodeState(self);
        if (s.kind !== BUFFER && s.kind !== CONSTANT && s.kind !== OSCILLATOR) illegal();
        return s;
    }
    function parameter(self) { return paramOf(self) || illegal(); }
    function number(v) {
        v = +v;
        if (!finite(v)) throw new TypeError("Expected a finite audio value");
        return v;
    }
    const sample = v => number(fround(number(v)));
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
    function initialNotification(ref) {
        return () => {
            const c = deref(ref);
            if (c) c.context.dispatchEvent(new Event("statechange"));
        };
    }
    function state(c, name, opening=false) {
        if (name === c.state) return;
        c.state = name;
        // No listener can have been registered during construction. Avoid
        // keeping a batch of discarded, already activated contexts alive.
        timer(opening ? initialNotification(new Weak(c)) :
              () => c.context.dispatchEvent(new Event("statechange")), 0);
    }
    function freeze(s) {
        for (let i = 1; i <= s.nparams; ++i) {
            const p = s.controls[i];
            p.value = min(p.max, maxValue(p.min, edit(s, VALUE, 0, p.slot)));
        }
    }
    function reap(c) {
        visit(c.active, node => {
            if (!c.id) return;
            const s = nodeOf(node);
            if (!host.finished(c.id, s.voice)) return;
            if (c.graph) {
                freeze(s);
                c.refs[s.slot] = null;
                edit(s, RELEASE);
            }
            remove(c.active, node);
            s.voice = 0;
            s.ended = true;
            node.dispatchEvent(new Event("ended"));
        });
    }
    // A Window delivery owns its context independently of the timer used
    // to observe progress. Offline render and decode own their callbacks.
    function pin(c, work) {
        const needed = !!(work || c.pending.length || c.decodes);
        if (c.id && c.pinned !== needed) {
            host.pin(c.id, needed ? c : undefined);
            c.pinned = needed;
        }
    }
    function poll(c) {
        if (!c.id || c.length) return;
        const running = c.state === "running";
        const work = !c.userSuspended && (size(c.active) || (running && c.graph && host.draining(c.id)));
        pin(c, work);
        if (c.timer || !running || !work) return;
        c.timer = timer(() => { c.timer = 0; reap(c); poll(c); }, 16);
    }
    function awaitActivation(c) {
        if (c.activationTimer || !c.id || c.userSuspended) return;
        c.activationTimer = timer(() => {
            c.activationTimer = 0;
            if (c.id && !c.userSuspended) run(c);
        }, 100);
    }
    function run(c, opening=false) {
        if (c.state !== "running" && host.run(c.id, true)) {
            state(c, "running", opening);
            for (const wait of c.pending.splice(0)) wait.resolve();
        }
        if (c.state !== "running" && (c.pending.length || size(c.active))) awaitActivation(c);
        poll(c);
    }
    function close(c) {
        if (!c.id) throw invalid("Audio context closed");
        c.frozen = host.time(c.id);
        for (let i = 1; i < slots; ++i) {
            const ref = c.refs[i], s = ref && deref(ref);
            if (!s) continue;
            freeze(s);
            if (s.kind === COMPRESSOR) s.reduction = edit(s, REDUCTION);
        }
        c.refs = null;
        host.close(c.id);
        c.id = 0;
        state(c, "closed");
        for (const wait of c.pending.splice(0)) wait.reject(invalid("Audio context closed"));
        if (c.timer) cancel(c.timer);
        if (c.activationTimer) cancel(c.activationTimer);
        clear(c.active);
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
        const m = o.channelCountMode, mode = m === undefined ? undefined : indexOf(modes, String(m));
        if (mode === -1) throw new TypeError("Invalid AudioNode options");
        const i = o.channelInterpretation, interpretation = i === undefined ? undefined : String(i);
        if (interpretation !== undefined && interpretation !== "speakers" && interpretation !== "discrete")
            throw new TypeError("Invalid AudioNode options");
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
        const p = paramOf(param), v = sample(value);
        s.values[p.slot] = v;
        p.value = min(p.max, maxValue(p.min, v));
        if (!s.owner.graph && p.slot === 1) s.rate = p.value;
    }
    function publish(s, wave=null) {
        const c = s.owner, v = s.values;
        if (!c.id && s.open) throw invalid("Audio context closed during construction");
        if (c.serial >= 2147483647) throw new RangeError("Audio node ID limit reached");
        s.id = ++c.serial;
        if (c.graph && c.id) {
            const ref = new Weak(s);
            s.token = host.token();
            s.slot = host.edit(c.id, CREATE, s.id, s.kind, 0, s.ports, +(wave && wave.raw), 0,
                               wave ? wave.data : null, s.count, s.mode, s.shape, s.loopStart, s.loopEnd,
                               s.discrete, s.loop, v[1], v[2], v[3], v[4], v[5], s.token);
            c.refs[s.slot] = ref;
        }
        s.values = null;
    }
    function destination(s, dest, output, input) {
        const p = paramOf(dest), d = p ? p.s : nodeOf(dest);
        if (!d) throw new TypeError("Expected AudioNode or AudioParam");
        if (s.owner !== d.owner) throw new DOMException("Different contexts", "InvalidAccessError");
        if (output >= s.outputs || (!p && input >= d.inputs)) throw bounds();
        return [d, p ? p.slot : 0];
    }
    class AudioNode extends EventTarget {
        #state;
        static { nodeOf = v => object(v) && #state in v ? v.#state : undefined; }
        constructor(key, context, kind, o) {
            super();
            if (key !== internal) throw new TypeError("Illegal constructor");
            const owner = contextOf(context);
            if (!owner) throw new TypeError("Expected BaseAudioContext");
            const dest = kind === DESTINATION;
            const open = !!owner.id;
            const opts = dest ? null : channelOptions(o);
            const ports = kind === MERGER ? portCount(o.numberOfInputs) :
                          kind === SPLITTER ? portCount(o.numberOfOutputs) : 1;
            const s = {__proto__:null, context, owner, kind, id:0, open, ports, nparams:0, slot:0, values:dest ? null : {__proto__:null},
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
            this.#state = s;
        }
        get context() { return nodeState(this).context; }
        get numberOfInputs() { return nodeState(this).inputs; }
        get numberOfOutputs() { return nodeState(this).outputs; }
        get channelCount() { return nodeState(this).count; }
        set channelCount(value) { setCount(nodeState(this), value >>> 0); }
        get channelCountMode() { return modes[nodeState(this).mode]; }
        set channelCountMode(value) { setMode(nodeState(this), indexOf(modes, String(value))); }
        get channelInterpretation() { return nodeState(this).discrete ? "discrete" : "speakers"; }
        set channelInterpretation(value) { setInterpretation(nodeState(this), String(value)); }
        connect(dest, output=0, input=0) {
            const s = nodeState(this);
            output >>>= 0; input >>>= 0;
            const [d, slot] = destination(s, dest, output, input);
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
            const s = nodeState(this);
            let id = -1, param = 0, from = -1, to = -1;
            if (arguments.length && (nodeOf(dest) || paramOf(dest))) {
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
        get maxChannelCount() { return nodeState(this, DESTINATION).owner.channels; }
    }
    function schedule(param, kind, value, time, duration=0, curve=null) {
        const p = parameter(param), s = p.s;
        value = sample(value);
        time = seconds(time);
        duration = seconds(duration);
        if (kind === EXPONENTIAL && !value) throw new RangeError("Zero exponential endpoint");
        if (kind === CURVE && !duration) throw new RangeError("Zero curve duration");
        if (s.owner.id && !s.ended && s.owner.graph)
            edit(s, AUTOMATE, kind, p.slot, value, time, duration, curve);
        if (kind === SET && time <= s.context.currentTime) {
            p.value = min(p.max, maxValue(p.min, value));
            if (!s.owner.graph && p.slot === 1) { s.rate = p.value; legacy(s); }
        }
        return param;
    }
    class AudioParam {
        #state;
        static { paramOf = v => object(v) && #state in v ? v.#state : undefined; }
        constructor(key, s, slot, initial, min=-max, maximum=max, fixed=false) {
            if (key !== internal) throw new TypeError("Illegal constructor");
            initial = sample(initial);
            const p = {s, slot, initial, min, max:maximum, value:initial, fixed, rate:fixed ? "k-rate" : "a-rate"};
            this.#state = p;
            if (s.owner.id && s.owner.graph) {
                if (!s.controls) s.controls = {__proto__:null};
                s.controls[++s.nparams] = p;
            }
        }
        get value() {
            const p = parameter(this), s = p.s;
            if (s.owner.graph && s.owner.id && !s.ended)
                p.value = min(p.max, maxValue(p.min, edit(s, VALUE, 0, p.slot)));
            return p.value;
        }
        set value(v) { schedule(this, SET, v, 0); }
        get automationRate() { return parameter(this).rate; }
        set automationRate(v) {
            const p = parameter(this), s = p.s;
            if (v !== "a-rate" && v !== "k-rate") return;
            if (p.fixed && v !== "k-rate") throw invalid("Fixed automation rate");
            if (s.owner.graph && s.owner.id && !s.ended) edit(s, RATE, 0, p.slot, +(v === "k-rate"));
            p.rate = v;
        }
        get defaultValue() { return parameter(this).initial; }
        get minValue() { return parameter(this).min; }
        get maxValue() { return parameter(this).max; }
        cancelAndHoldAtTime(time) { return schedule(this, HOLD, 0, time); }
        cancelScheduledValues(time) { return schedule(this, CANCEL, 0, time); }
        exponentialRampToValueAtTime(v, t) { return schedule(this, EXPONENTIAL, v, t); }
        linearRampToValueAtTime(v, t) { return schedule(this, LINEAR, v, t); }
        setTargetAtTime(v, t, tau) { return schedule(this, TARGET, v, t, tau); }
        setValueAtTime(v, t) { return schedule(this, SET, v, t); }
        setValueCurveAtTime(values, time, duration) {
            parameter(this);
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
            publish(nodeOf(this));
        }
    }
    class ChannelSplitterNode extends AudioNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, SPLITTER, o);
            publish(nodeOf(this));
        }
    }
    class GainNode extends AudioNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, GAIN, o);
            const s = nodeState(this, GAIN);
            s.gain = new AudioParam(internal, s, 1, 1);
            initial(s, s.gain, o.gain);
            publish(s);
        }
        get gain() { return nodeState(this, GAIN).gain; }
    }
    function start(node, s, when, offset, duration) {
        when = number(when); offset = number(offset);
        if (duration !== undefined) duration = number(duration);
        const c = s.owner;
        if (s.started || !c.id) throw invalid("Source cannot start");
        if (when < 0 || offset < 0 || duration < 0) throw new RangeError("Expected a nonnegative time");
        if (c.graph) {
            s.startOffset = offset;
            s.duration = duration === undefined ? -1 : duration;
            edit(s, START, 0, 0, when, offset, s.duration, s.buffer);
            s.voice = s.id;
        } else s.voice = host.start(c.id, s.buffer, when, offset, s.rate, s.connected, duration);
        s.started = true;
        add(c.active, node);
        if (!c.length && !c.userSuspended) run(c);
    }
    class AudioScheduledSourceNode extends AudioNode {
        constructor(key, context, kind, o) { super(key, context, kind, o); }
        get onended() { return scheduled(this).endedHandler || null; }
        set onended(fn) {
            const s = scheduled(this);
            if (s.endedHandler) this.removeEventListener("ended", s.endedHandler);
            s.endedHandler = typeof fn === "function" ? fn : null;
            if (s.endedHandler) this.addEventListener("ended", s.endedHandler);
        }
        start(when=0) { start(this, scheduled(this), when, 0); }
        stop(when=0) {
            const s = scheduled(this);
            when = seconds(when);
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
            const s = nodeState(this, BUFFER);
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
        get buffer() { return nodeState(this, BUFFER).buffer; }
        set buffer(v) {
            const s = nodeState(this, BUFFER);
            if (v === undefined) v = null;
            if (v !== null && !(v instanceof AudioBuffer)) throw new TypeError("Expected AudioBuffer");
            if (v !== null && s.assigned) throw invalid("Buffer already assigned");
            if (v !== null && s.voice && s.owner.id && s.owner.graph)
                edit(s, ASSIGN, 0, 0, 0, s.startOffset, s.duration, v);
            if (v !== null) s.assigned = true;
            s.buffer = v;
        }
        get playbackRate() { return nodeState(this, BUFFER).param; }
        get detune() { return nodeState(this, BUFFER).detune; }
        get loop() { return nodeState(this, BUFFER).loop; }
        set loop(v) { const s = nodeState(this, BUFFER); looping(s, !!v, s.loopStart, s.loopEnd); }
        get loopStart() { return nodeState(this, BUFFER).loopStart; }
        set loopStart(v) { const s = nodeState(this, BUFFER); looping(s, s.loop, number(v), s.loopEnd); }
        get loopEnd() { return nodeState(this, BUFFER).loopEnd; }
        set loopEnd(v) { const s = nodeState(this, BUFFER); looping(s, s.loop, s.loopStart, number(v)); }
        start(when=0, offset=0, duration) { start(this, nodeState(this, BUFFER), when, offset, duration); }
    }
    class ConstantSourceNode extends AudioScheduledSourceNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, CONSTANT, o);
            const s = nodeState(this, CONSTANT);
            s.offset = new AudioParam(internal, s, 1, 1);
            initial(s, s.offset, o.offset);
            publish(s);
        }
        get offset() { return nodeState(this, CONSTANT).offset; }
    }
    const waves = new WeakMap(), shapes = ["sine","square","sawtooth","triangle"];
    class PeriodicWave {
        constructor(context, o={}) {
            o = dictionary(o);
            if (!contextOf(context)) throw new TypeError("Expected BaseAudioContext");
            const real = o.real === undefined ? null : Float32Array.from(o.real, sample);
            const imag = o.imag === undefined ? null : Float32Array.from(o.imag, sample);
            const n = real ? real.length : imag ? imag.length : 2;
            if (n < 2 || (imag && imag.length !== n)) throw bounds();
            // Bins beyond the largest supported table's Nyquist are discarded.
            const size = min(n, 8192), data = new Float32Array(2 * size);
            if (real) data.set(real.subarray(0, size));
            if (imag) data.set(imag.subarray(0, size), size);
            if (!real && !imag) data[size + 1] = 1;
            weakSet(waves, this, {data, raw:!!o.disableNormalization});
        }
    }
    class OscillatorNode extends AudioScheduledSourceNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, OSCILLATOR, o);
            const s = nodeState(this, OSCILLATOR), nyquist = s.owner.rate / 2;
            s.frequency = new AudioParam(internal, s, 1, 440, -nyquist, nyquist);
            s.detune = new AudioParam(internal, s, 2, 0, -153600, 153600);
            initial(s, s.detune, o.detune);
            initial(s, s.frequency, o.frequency);
            const periodic = o.periodicWave;
            const wave = periodic === undefined ? null : weakGet(waves, periodic);
            if (periodic !== undefined && !wave) throw new TypeError("Expected PeriodicWave");
            const type = o.type;
            s.type = type === undefined ? "sine" : String(type);
            s.shape = indexOf(shapes, s.type);
            if (s.shape < 0 && s.type !== "custom") throw new TypeError("Invalid oscillator type");
            if (wave) { s.type = "custom"; s.shape = 4; }
            else if (s.shape < 0) throw invalid("Missing PeriodicWave");
            publish(s, wave);
        }
        get type() { return nodeState(this, OSCILLATOR).type; }
        set type(v) {
            const s = nodeState(this, OSCILLATOR);
            if (v === "custom") throw invalid("Use setPeriodicWave");
            const type = indexOf(shapes, v);
            if (type < 0) return;
            if (s.owner.id && !s.ended) edit(s, WAVE, type);
            s.type = v;
        }
        get frequency() { return nodeState(this, OSCILLATOR).frequency; }
        get detune() { return nodeState(this, OSCILLATOR).detune; }
        setPeriodicWave(value) {
            const s = nodeState(this, OSCILLATOR), wave = weakGet(waves, value);
            if (!wave) throw new TypeError("Expected PeriodicWave");
            if (s.owner.id && !s.ended) edit(s, WAVE, 4, 0, +wave.raw, 0, 0, wave.data);
            s.type = "custom";
        }
    }
    class DynamicsCompressorNode extends AudioNode {
        constructor(context, o={}) {
            o = dictionary(o);
            super(internal, context, COMPRESSOR, o);
            const s = nodeState(this, COMPRESSOR);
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
        get threshold() { return nodeState(this, COMPRESSOR).threshold; }
        get knee() { return nodeState(this, COMPRESSOR).knee; }
        get ratio() { return nodeState(this, COMPRESSOR).ratio; }
        get reduction() {
            const s = nodeState(this, COMPRESSOR);
            return s.owner.id ? edit(s, REDUCTION) : s.reduction;
        }
        get attack() { return nodeState(this, COMPRESSOR).attack; }
        get release() { return nodeState(this, COMPRESSOR).release; }
    }
    class BaseAudioContext extends EventTarget {
        #state;
        static { contextOf = v => object(v) && #state in v ? v.#state : undefined; }
        constructor(key, rate, channels, length) {
            super();
            if (key !== internal) throw new TypeError("Illegal constructor");
            const c = {__proto__:null, context:this, id:0, rate, channels, length, serial:0, graph:host.graph(),
                       refs:{__proto__:null}, token:host.token(), pinned:false, decodes:0,
                       state:"suspended",active:new Set(),pending:[],timer:0,frozen:0};
            this.#state = c;
            c.destination = new AudioDestinationNode(internal, this);
            // Reserve the weak table before publishing any native handles.
            if (c.graph) for (let i = 1; i < slots; ++i) c.refs[i] = null;
            c.id = host.open(rate, channels, length, c.token);
        }
        get destination() { return contextState(this).destination; }
        get sampleRate() { return contextState(this).rate; }
        get currentTime() { const c = contextState(this); return c.id ? host.time(c.id) : c.frozen; }
        get state() { return contextState(this).state; }
        get onstatechange() { return contextState(this).statechange || null; }
        set onstatechange(fn) { handler(this, contextState(this), "statechange", fn); }
        createBuffer(channels, length, sampleRate) { contextState(this); return new AudioBuffer({numberOfChannels:channels,length,sampleRate}); }
        createBufferSource() { contextState(this); return new AudioBufferSourceNode(this); }
        createChannelMerger(numberOfInputs=6) { contextState(this); return new ChannelMergerNode(this, {numberOfInputs}); }
        createChannelSplitter(numberOfOutputs=6) { contextState(this); return new ChannelSplitterNode(this, {numberOfOutputs}); }
        createConstantSource() { contextState(this); return new ConstantSourceNode(this); }
        createDynamicsCompressor() { contextState(this); return new DynamicsCompressorNode(this); }
        createGain() { contextState(this); return new GainNode(this); }
        createOscillator() { contextState(this); return new OscillatorNode(this); }
        createPeriodicWave(real, imag, options={}) {
            contextState(this);
            if (real === undefined || imag === undefined) throw new TypeError("Expected two coefficient arrays");
            return new PeriodicWave(this, {real, imag, disableNormalization:options.disableNormalization});
        }
        decodeAudioData(data, success = null, failure = null) {
            return new Promise((resolve, reject) => {
                if (!contextOf(this) || (success !== null && typeof success !== "function") ||
                    (failure !== null && typeof failure !== "function"))
                    throw new TypeError("Invalid decodeAudioData receiver or callback");
                const c = contextState(this);
                function finish(buffer, error) {
                    --c.decodes;
                    if (c.length) pin(c, false);
                    else poll(c);
                    if (error) {
                        reject(error);
                        if (failure) failure(error);
                    } else {
                        resolve(buffer);
                        if (success) success(buffer);
                    }
                }
                try {
                    host.decode(data, finish, c.id, c.rate);
                    ++c.decodes;
                    pin(c, true);
                }
                catch (error) {
                    reject(error);
                    if (failure && error.name !== "TypeError") timer(() => failure(error), 0);
                }
            });
        }
        get renderQuantumSize() { contextState(this); return 128; }
    }
    // Validate the hint independently of context admission. The renderer
    // still reports and processes its fixed 128-frame quantum.
    function renderHint(hint) {
        if (hint === undefined || hint === "hardware" || hint === "default") return;
        if (typeof hint === "string") throw new TypeError("Invalid render size hint");
        return hint >>> 0;
    }
    function validateHint(hint, rate) {
        if (hint !== undefined && (!hint || hint > rate * 6))
            throw unsupported("Render size must be between one frame and six seconds");
    }
    class AudioContext extends BaseAudioContext {
        constructor(o={}) {
            o = dictionary(o);
            const hint = renderHint(o.renderSizeHint), rate = o.sampleRate;
            if (rate !== undefined && sample(rate) !== 48000)
                throw unsupported("Unsupported live context sample rate");
            validateHint(hint, 48000);
            super(internal, 48000, 2, 0);
            run(contextState(this, false), true);
        }
        async close() { close(contextState(this, false)); }
        async resume() {
            const c = contextState(this, false);
            if (!c.id) throw invalid("AudioContext closed");
            c.userSuspended = false;
            run(c);
            if (c.state !== "running") await new Promise((resolve, reject) => {
                c.pending.push({resolve, reject});
                pin(c, true);
                awaitActivation(c);
            });
        }
        async suspend() {
            const c = contextState(this, false);
            if (!c.id) throw invalid("AudioContext closed");
            host.run(c.id, false);
            state(c, "suspended");
            c.userSuspended = true;
            if (c.timer) { cancel(c.timer); c.timer = 0; }
            if (c.activationTimer) { cancel(c.activationTimer); c.activationTimer = 0; }
            pin(c, false);
        }
    }
    class OfflineAudioCompletionEvent extends Event {
        #buffer;
        constructor(type, init) {
            super(type, init);
            // The native Event constructor allocates with Event.prototype.
            Object.setPrototypeOf(this, new.target.prototype);
            const buffer = init.renderedBuffer;
            if (!(buffer instanceof AudioBuffer)) throw new TypeError("Expected AudioBuffer");
            this.#buffer = buffer;
        }
        get renderedBuffer() {
            if (!object(this) || !(#buffer in this)) illegal();
            return this.#buffer;
        }
    }
    class OfflineAudioContext extends BaseAudioContext {
        constructor(channels, length=undefined, rate=undefined) {
            let hint;
            if (arguments.length === 1 && channels != null && typeof channels === "object") {
                const o = channels;
                const frames = o.length;
                length = frames === undefined ? undefined : frames >>> 0;
                const count = o.numberOfChannels;
                channels = count === undefined ? 1 : count >>> 0;
                hint = renderHint(o.renderSizeHint);
                rate = o.sampleRate;
            }
            if (channels === undefined || length === undefined || rate === undefined)
                throw new TypeError("Missing offline dimensions");
            channels >>>= 0; length >>>= 0; rate = sample(rate);
            if (!length || !channels || channels > 32 || rate < 8000 || rate > 96000)
                throw unsupported("Unsupported offline dimensions");
            validateHint(hint, rate);
            super(internal, rate, channels, length);
        }
        get oncomplete() { return contextState(this, true).complete || null; }
        set oncomplete(fn) { handler(this, contextState(this, true), "complete", fn); }
        get length() { return contextState(this, true).length; }
        async resume() {
            const c = contextState(this, true);
            if (!c.id || !c.started) throw invalid("No active render");
            if (c.state === "suspended") { host.run(c.id, true); state(c, "running"); }
        }
        startRendering() {
            return new Promise((resolve, reject) => {
                const c = contextState(this, true);
                if (!c.id || c.started) throw invalid("Render already started or closed");
                host.render(c.id, (status, buffer) => {
                    reap(c);
                    if (!c.id) return;
                    if (status === 2) {
                        state(c, "suspended");
                        c.pending.shift().resolve();
                        pin(c, false);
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
            return new Promise((resolve, reject) => {
                const c = contextState(this, true);
                time = number(time);
                if (!c.id) throw invalid("Audio context closed");
                host.pause(c.id, time);
                c.pending.push({time, resolve, reject});
                pin(c, true);
                c.pending.sort((a,b)=>a.time-b.time);
            });
        }
        async close() {
            const c = contextState(this, true);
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
        const descriptor = Object.getOwnPropertyDescriptor(proto, "constructor");
        delete proto.constructor;
        for (const key of Object.getOwnPropertyNames(proto))
            Object.defineProperty(proto, key, {enumerable:true});
        Object.defineProperty(proto, "constructor", descriptor);
        Object.defineProperty(proto, Symbol.toStringTag, {value:ctor.name, configurable:true});
        Object.defineProperty(global, ctor.name, {value:ctor, configurable:true, writable:true});
    }
})
