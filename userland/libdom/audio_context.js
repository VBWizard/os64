(function install(global, host) {
    "use strict";
    const contexts = new WeakMap(), nodes = new WeakMap(), params = new WeakMap();
    const internal = {}, rate = 48000;
    const timer = global.setTimeout.bind(global), cancel = global.clearTimeout.bind(global);
    const invalid = message => new DOMException(message, "InvalidStateError");
    function number(value) {
        value = +value;
        if (!Number.isFinite(value)) throw new TypeError("Expected a finite audio value");
        return value;
    }
    function seconds(value) {
        value = number(value);
        if (value < 0) throw new RangeError("Expected a nonnegative time");
        return value;
    }
    function changed(s) {
        if (s.voice && s.owner.id) host.update(s.owner.id, s.voice, s.rate, s.connected, s.stop);
    }
    function poll(c) {
        if (c.timer || !c.id || c.state !== "running" || !c.active.size) return;
        c.timer = timer(() => {
            c.timer = 0;
            for (const node of c.active) {
                if (!c.id) break;
                const s = nodes.get(node);
                if (!host.finished(c.id, s.voice)) continue;
                c.active.delete(node);
                s.voice = 0;
                const event = new Event("ended");
                node.dispatchEvent(event);
            }
            poll(c);
        }, 16);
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
            c.state = "running";
            for (const wait of c.pending.splice(0)) wait.resolve();
        }
        if (c.state !== "running" && (c.pending.length || c.active.size)) awaitActivation(c);
        poll(c);
    }
    class AudioNode extends EventTarget {
        constructor(key, context) {
            super();
            if (key !== internal) throw new TypeError("Illegal constructor");
            nodes.set(this, {context, owner:contexts.get(context)});
        }
        get context() { return nodes.get(this).context; }
        connect(destination, output = 0, input = 0) {
            const s = nodes.get(this);
            if (!nodes.has(destination)) throw new TypeError("Expected AudioNode");
            if (nodes.get(destination).owner !== s.owner) throw new DOMException("Different contexts", "InvalidAccessError");
            if (Number(output) !== 0 || Number(input) !== 0 || this === s.owner.destination || destination !== s.owner.destination)
                throw new DOMException("No such node port", "IndexSizeError");
            s.connected = true;
            changed(s);
            return destination;
        }
        disconnect(destination) {
            const s = nodes.get(this);
            if (arguments.length && typeof destination === "number" && destination !== 0)
                throw new DOMException("No such output", "IndexSizeError");
            if (arguments.length && typeof destination !== "number" && (destination !== s.owner.destination || !s.connected))
                throw new DOMException("No such connection", "InvalidAccessError");
            s.connected = false;
            changed(s);
        }
    }
    class AudioDestinationNode extends AudioNode {}
    class AudioParam {
        constructor(key, s) {
            if (key !== internal) throw new TypeError("Illegal constructor");
            params.set(this, s);
        }
        get value() { return params.get(this).rate; }
        set value(v) {
            v = number(Math.fround(number(v)));
            const s = params.get(this);
            s.rate = v;
            changed(s);
        }
        get defaultValue() { return 1; }
    }
    class AudioBufferSourceNode extends AudioNode {
        constructor(context, options = {}) {
            if (!contexts.has(context)) throw new TypeError("Expected AudioContext");
            super(internal, context);
            const s = nodes.get(this);
            Object.assign(s, {rate:1, stop:-1, buffer:null, connected:false, started:false, voice:0});
            s.param = new AudioParam(internal, s);
            if (options.buffer != null) this.buffer = options.buffer;
            if (options.playbackRate !== undefined) s.param.value = options.playbackRate;
        }
        get buffer() { return nodes.get(this).buffer; }
        set buffer(v) {
            const s = nodes.get(this);
            if (v === undefined) v = null;
            if (v !== null && !(v instanceof AudioBuffer)) throw new TypeError("Expected AudioBuffer");
            if (v !== null && s.assigned) throw invalid("Buffer already assigned");
            if (v !== null) s.assigned = true;
            s.buffer = v;
        }
        get playbackRate() { return nodes.get(this).param; }
        get onended() { return nodes.get(this).onended || null; }
        set onended(fn) {
            const s = nodes.get(this);
            if (s.onended) this.removeEventListener("ended", s.onended);
            s.onended = typeof fn === "function" ? fn : null;
            if (s.onended) this.addEventListener("ended", s.onended);
        }
        start(when = 0, offset = 0, duration) {
            when = number(when); offset = number(offset);
            if (duration !== undefined) duration = number(duration);
            const s = nodes.get(this), c = s.owner;
            if (s.started || !c.id) throw invalid("Source cannot start");
            if (when < 0 || offset < 0 || duration < 0) throw new RangeError("Expected a nonnegative time");
            s.voice = host.start(c.id, s.buffer, when, offset, s.rate, s.connected, duration);
            s.started = true;
            c.active.add(this);
            if (!c.userSuspended) run(c);
            poll(c);
        }
        stop(when = 0) {
            when = seconds(when);
            const s = nodes.get(this);
            if (!s.started) throw invalid("Source has not started");
            s.stop = when;
            changed(s);
        }
    }
    class AudioContext extends EventTarget {
        constructor(options = {}) {
            super();
            if (options.sampleRate !== undefined && number(options.sampleRate) !== rate)
                throw new DOMException("Unsupported context sample rate", "NotSupportedError");
            const c = {id:0,state:"suspended",active:new Set(),pending:[],timer:0,frozen:0};
            contexts.set(this, c);
            c.destination = new AudioDestinationNode(internal, this);
            c.id = host.open();
            run(c);
        }
        get currentTime() { const c = contexts.get(this); return c.id ? host.time(c.id) : c.frozen; }
        get sampleRate() { return rate; }
        get state() { return contexts.get(this).state; }
        get destination() { return contexts.get(this).destination; }
        createBuffer(channels, length, sampleRate) { return new AudioBuffer({numberOfChannels:channels,length,sampleRate}); }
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
        createBufferSource() { return new AudioBufferSourceNode(this); }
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
            c.state = "suspended";
            c.userSuspended = true;
        }
        async close() {
            const c = contexts.get(this);
            if (!c.id) throw invalid("AudioContext closed");
            c.frozen = host.time(c.id);
            host.close(c.id);
            c.id = 0; c.state = "closed";
            for (const wait of c.pending.splice(0)) wait.reject(invalid("AudioContext closed"));
            if (c.timer) cancel(c.timer);
            if (c.activationTimer) cancel(c.activationTimer);
            c.active.clear();
        }
    }
    for (const ctor of [AudioContext, AudioNode, AudioBufferSourceNode, AudioDestinationNode, AudioParam])
        Object.defineProperty(global, ctor.name, {value:ctor, configurable:true, writable:true});
})
