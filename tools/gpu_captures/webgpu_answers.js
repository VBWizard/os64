// webgpu_answers.js: what WebGPU's names, navigator.gpu and a canvas's
// 'webgpu' context answer on a machine that offers no adapter, one realm:
// webgpu_answers(realm, hand) hands back its rows, realm|question|answer.
// webgpu_answers.html runs it in Chrome for chrome159_webgpu.txt, and the DOM
// host runs it in a binding and compares the two.
function webgpu_answers(realm, hand) {
    var G = self, rows = [], waits = [];
    var window_here = typeof document !== 'undefined';
    function err(e) { return e && e.name ? e.name + (e.code ? '(' + e.code + ')' : '') + ': ' + e.message : String(e); }
    function str(v) {
        if (v === null || v === undefined) return String(v);
        if (v === '') return 'string ""';
        if (typeof v === 'object') return Object.prototype.toString.call(v);
        return typeof v === 'function' ? 'function ' + v.name : typeof v + ' ' + String(v);
    }
    function row(q, a) { rows.push(realm + '|' + q + '|' + a); }
    function ask(q, f) { try { row(q, str(f())); } catch (e) { row(q, 'throws ' + err(e)); } }
    function flags(d) { return (d.writable ? 'w' : '') + (d.enumerable ? 'e' : '') + (d.configurable ? 'c' : ''); }
    function own(o) {
        return Reflect.ownKeys(o).map(function (k) {
            var d = Object.getOwnPropertyDescriptor(o, k);
            return String(k) + ':' + flags(d) + ':' + (typeof d.value === 'function' ? d.value.name + '/' + d.value.length : d.value);
        }).join();
    }
    function later(q, f) {
        var p;
        try { p = f(); } catch (e) { row(q, 'throws ' + err(e)); return; }
        if (!(p instanceof Promise)) { row(q, 'no promise: ' + str(p)); return; }
        waits.push(p.then(function (v) { row(q, 'resolves ' + str(v)); }, function (e) { row(q, 'rejects ' + err(e)); }));
    }
    function reads(call) {
        var read = [];
        var seen = new Proxy({}, {get: function (t, k) { read.push(String(k)); }});
        try { var made = call(seen); if (made instanceof Promise) made.catch(function () {}); } catch (e) { read.push(e.name); }
        return read.join();
    }
    // The names, and every member called on what is not its object.
    var names = Object.getOwnPropertyNames(G).filter(function (n) { return /^(GPU|WGSL)/.test(n); }).sort();
    row('names', names.join());
    names.forEach(function (n) {
        var I = G[n];
        if (typeof I !== 'function') {
            ask(n + ': own', function () { return own(I); });
            ask(n + ': over Object.prototype', function () { return Object.getPrototypeOf(I) === Object.prototype; });
            return;
        }
        Object.getOwnPropertyNames(I.prototype).forEach(function (k) {
            if (k === 'constructor') return;
            var d = Object.getOwnPropertyDescriptor(I.prototype, k), body = d.value || d.get;
            if (typeof body !== 'function') return;
            var p;
            try { p = body.call({}); } catch (e) { row(n + '.' + k + ' refused', 'throws ' + err(e)); }
            if (p !== undefined) later(n + '.' + k + ' refused', function () { return p; });
            if (d.set) ask(n + '.' + k + ' set refused', function () { d.set.call({}, 1); });
        });
    });
    // The constructors.
    ask('GPU()', function () { return GPU(); });
    ask('new GPU()', function () { return new GPU(); });
    ask('new GPUError(m)', function () { return new GPUError('m'); });
    ['GPUValidationError', 'GPUOutOfMemoryError', 'GPUInternalError'].forEach(function (n) {
        ask(n + '(m)', function () { return G[n]('m'); });
        ask('new ' + n + '()', function () { return new G[n](); });
        ask('new ' + n + '(m)', function () {
            var e = new G[n]('m');
            return [e.message, e instanceof GPUError, e instanceof Error, Object.prototype.toString.call(e), String(e),
                    Object.getOwnPropertyNames(e).length, Object.getPrototypeOf(e) === G[n].prototype].join();
        });
    });
    ask('an error of undefined', function () { return new GPUInternalError(undefined).message; });
    ask('an error of a symbol', function () { return new GPUInternalError(Symbol()); });
    ask('an error subclassed', function () {
        class Mine extends GPUInternalError {}
        var m = new Mine('m');
        return Object.getPrototypeOf(m) === Mine.prototype && m instanceof GPUError && m.message;
    });
    ask('GPUPipelineError(m)', function () { return GPUPipelineError('m', {reason: 'internal'}); });
    ask('new GPUPipelineError()', function () { return new GPUPipelineError(); });
    ask('new GPUPipelineError(m)', function () { return new GPUPipelineError('m'); });
    ask('new GPUPipelineError(m, null)', function () { return new GPUPipelineError('m', null); });
    ask('new GPUPipelineError(m, 5)', function () { return new GPUPipelineError('m', 5); });
    ask('new GPUPipelineError(m, {})', function () { return new GPUPipelineError('m', {}); });
    ask('new GPUPipelineError(m, reason x)', function () { return new GPUPipelineError('m', {reason: 'x'}); });
    ['validation', 'internal'].forEach(function (r) {
        ask('new GPUPipelineError(m, ' + r + ')', function () {
            var e = new GPUPipelineError('m', {reason: r});
            return [e.name, e.message, e.code, e.reason, e instanceof DOMException, e instanceof Error, String(e),
                    Object.prototype.toString.call(e), Object.getOwnPropertyNames(e).length].join();
        });
    });
    ask('GPUPipelineError of undefined', function () { return new GPUPipelineError(undefined, {reason: 'internal'}).message; });
    ask('reason of a DOMException', function () {
        return Object.getOwnPropertyDescriptor(GPUPipelineError.prototype, 'reason').get.call(new DOMException('m', 'GPUPipelineError'));
    });
    ask('new GPUUncapturedErrorEvent()', function () { return new GPUUncapturedErrorEvent(); });
    ask('new GPUUncapturedErrorEvent(t)', function () { return new GPUUncapturedErrorEvent('t'); });
    ask('new GPUUncapturedErrorEvent(t, null)', function () { return new GPUUncapturedErrorEvent('t', null); });
    ask('new GPUUncapturedErrorEvent(t, undefined)', function () { return new GPUUncapturedErrorEvent('t', undefined); });
    ask('new GPUUncapturedErrorEvent(t, {})', function () { return new GPUUncapturedErrorEvent('t', {}); });
    ask('new GPUUncapturedErrorEvent(t, error null)', function () { return new GPUUncapturedErrorEvent('t', {error: null}); });
    ask('new GPUUncapturedErrorEvent(t, error 5)', function () { return new GPUUncapturedErrorEvent('t', {error: 5}); });
    ask('new GPUUncapturedErrorEvent(t, error)', function () {
        var x = new GPUOutOfMemoryError('m'), e = new GPUUncapturedErrorEvent('t', {error: x, cancelable: true});
        return [e.type, e.error === x, e.cancelable, e.bubbles, e.isTrusted, e instanceof Event, Object.prototype.toString.call(e)].join();
    });
    ask('GPUUncapturedErrorEvent reads', function () { return reads(function (o) { new GPUUncapturedErrorEvent('t', o); }); });
    ask('error of an Event', function () {
        return Object.getOwnPropertyDescriptor(GPUUncapturedErrorEvent.prototype, 'error').get.call(new Event('t'));
    });
    // navigator.gpu, and the null it answers with.
    var N = Object.getPrototypeOf(navigator), gpu = navigator.gpu;
    ask('navigator.gpu: whose', function () {
        var d = Object.getOwnPropertyDescriptor(N, 'gpu');
        return [Object.prototype.hasOwnProperty.call(navigator, 'gpu'), d.get.name, d.set, flags(d)].join();
    });
    ask('navigator.gpu', function () { return gpu; });
    ask('navigator.gpu again', function () { return navigator.gpu === gpu && Object.getPrototypeOf(gpu) === GPU.prototype; });
    ask('navigator.gpu of nothing', function () { return Object.getOwnPropertyDescriptor(N, 'gpu').get.call(undefined); });
    ask('navigator.gpu of {}', function () { return Object.getOwnPropertyDescriptor(N, 'gpu').get.call({}); });
    ask('gpu own', function () { return own(gpu); });
    ask('gpu cloned', function () { return structuredClone(gpu); });
    ask('a GPUInternalError cloned', function () { return structuredClone(new GPUInternalError('m')); });
    ask('a GPUPipelineError cloned', function () { return structuredClone(new GPUPipelineError('m', {reason: 'internal'})); });
    ask('getPreferredCanvasFormat()', function () { return gpu.getPreferredCanvasFormat(); });
    var undef, options = [undef, null, {}, {powerPreference: 'low-power'}, {powerPreference: 'high-performance'},
                          {forceFallbackAdapter: true}, {featureLevel: 'compatibility'}, {featureLevel: 'x'},
                          {xrCompatible: true}, 5, 'x', {powerPreference: 'x'}, {powerPreference: ''}];
    options.forEach(function (o) {
        later('requestAdapter(' + (JSON.stringify(o) || 'undefined') + ')', function () { return gpu.requestAdapter(o); });
    });
    later('requestAdapter()', function () { return gpu.requestAdapter(); });
    later('requestAdapter, a getter that throws', function () {
        return gpu.requestAdapter({get powerPreference() { throw new RangeError('mine'); }});
    });
    ask('requestAdapter reads', function () { return reads(function (o) { return gpu.requestAdapter(o); }); });
    // The language features.
    var set = gpu.wgslLanguageFeatures;
    ask('features', function () { return set; });
    ask('features again', function () { return gpu.wgslLanguageFeatures === set; });
    ask('features size', function () { return set.size; });
    ask('features sorted', function () { return Array.from(set).sort().join(); });
    if (window_here) ask('features in order', function () { return Array.from(set).join(); });
    ask('features has', function () { return [set.has('subgroup_id'), set.has('x'), set.has(''), set.has(5), set.has(undef)].join(); });
    ask('features has()', function () { return set.has(); });
    ask('features has(a symbol)', function () { return set.has(Symbol()); });
    ask('features @@iterator', function () { return set[Symbol.iterator] === set.values; });
    ask('features keys, values, entries', function () {
        var k = Array.from(set.keys()).join(), e = Array.from(set.entries());
        return [k === Array.from(set.values()).join(), e.length, e.every(function (p) { return p.length === 2 && p[0] === p[1]; }),
                e.map(function (p) { return p[0]; }).join() === k].join();
    });
    ask('features forEach', function () {
        var n = 0, whole = true, mine = {};
        var answer = set.forEach(function (v, k, s) { n++; whole = whole && this === mine && v === k && s === set && arguments.length === 3; }, mine);
        return [n, whole, answer].join();
    });
    ask('features forEach()', function () { return set.forEach(); });
    ask('features forEach({})', function () { return set.forEach({}); });
    ask('features forEach that throws', function () { return set.forEach(function () { throw new RangeError('mine'); }); });
    var it = set.keys(), I = Object.getPrototypeOf(it);
    ask('an iterator', function () { return it; });
    ask('an iterator is its own iterable', function () { return it[Symbol.iterator]() === it && it instanceof Iterator; });
    ask('iterators own', function () { return own(I); });
    ask('iterators over a Set iterator', function () { return Object.getPrototypeOf(I) === Object.getPrototypeOf(new Set().keys()); });
    ask('iterators share a prototype', function () { return Object.getPrototypeOf(set.entries()) === I; });
    ask('an iterator at its end', function () {
        for (var i = 0; i < 12; i++) it.next();
        return [it.next().done, JSON.stringify(it.next()), JSON.stringify(it.next())].join();
    });
    ask('next of {}', function () { return I.next.call({}); });
    if (window_here) contexts();
    // The task each null comes in, seen beside a microtask.
    var order = [];
    waits.push(gpu.requestAdapter().then(function () { order.push('null'); }));
    waits.push(Promise.resolve().then(function () { order.push('microtask'); }));
    Promise.all(waits).then(function () {
        row('the null and a microtask', order.join());
        hand(rows);
    });

    function canvas() { return document.createElement('canvas'); }
    function contexts() {
        var c = canvas(), x = c.getContext('webgpu');
        ask('a webgpu context', function () { return x; });
        ask('its canvas', function () { return x.canvas === c; });
        ask('its prototype', function () { return Object.getPrototypeOf(x) === GPUCanvasContext.prototype; });
        ask('asked again', function () { return c.getContext('webgpu') === x; });
        ask('then 2d', function () { return c.getContext('2d'); });
        ask('then 2d twice', function () { return c.getContext('2d'); });
        ask('2d on another canvas', function () { return canvas().getContext('2d'); });
        ask('after a new width', function () { c.width = 40; return c.getContext('2d') === null && c.getContext('webgpu') === x; });
        ask('webgpu after 2d', function () { var d = canvas(); d.getContext('2d'); return d.getContext('webgpu'); });
        ask('WebGPU', function () { return canvas().getContext('WebGPU'); });
        ask('a canvas of no width', function () { var d = canvas(); d.width = 0; return d.getContext('webgpu'); });
        ask('getContext of {}', function () { return HTMLCanvasElement.prototype.getContext.call({}, 'webgpu'); });
        ask('options null', function () { return canvas().getContext('webgpu', null); });
        ask('options 5', function () { return canvas().getContext('webgpu', 5); });
        ask('options read', function () { return reads(function (o) { return canvas().getContext('webgpu', o); }); });
        ask('options read again', function () { return reads(function (o) { return c.getContext('webgpu', o); }); });
        ask('options read of a 2d canvas', function () { var d = canvas(); d.getContext('2d'); return reads(function (o) { return d.getContext('webgpu', o); }); });
        ['colorSpace', 'colorType', 'powerPreference', 'willReadFrequently'].forEach(function (n) {
            ask('option ' + n + ' x', function () { var o = {}; o[n] = 'x'; return canvas().getContext('webgpu', o); });
        });
        ask('options the enums take', function () {
            return canvas().getContext('webgpu', {alpha: 0, colorSpace: 'display-p3', colorType: 'float16', powerPreference: 'low-power', willReadFrequently: true});
        });
        ask('an option getter that throws', function () { return canvas().getContext('webgpu', {get stencil() { throw new RangeError('mine'); }}); });
        ask('an option getter that takes 2d', function () {
            var d = canvas(), g = d.getContext('webgpu', {get alpha() { d.getContext('2d'); }});
            return g + ' ' + d.getContext('2d');
        });
        ask('an option getter that takes webgpu', function () {
            var d = canvas(), a, g = d.getContext('webgpu', {get alpha() { a = d.getContext('webgpu'); }});
            return g === a;
        });
        ask('2d, an option getter that takes webgpu', function () {
            var d = canvas(), g = d.getContext('2d', {get alpha() { d.getContext('webgpu'); }});
            return g + ' ' + d.getContext('webgpu');
        });
        ask('configure()', function () { return x.configure(); });
        [undef, null, 5, {}, {device: null}, {device: {}}, {format: 'x'}, {alphaMode: 'x', device: {}},
         {colorSpace: 'x', device: {}}, {alphaMode: 'premultiplied', colorSpace: 'srgb', device: {}}].forEach(function (o) {
            ask('configure(' + (JSON.stringify(o) || 'undefined') + ')', function () { return x.configure(o); });
        });
        ask('configure reads', function () { return reads(function (o) { return x.configure(o); }); });
        ask('getConfiguration()', function () { return x.getConfiguration(); });
        ask('getCurrentTexture()', function () { return x.getCurrentTexture(); });
        ask('unconfigure()', function () { return x.unconfigure(); });
        ask('a 2d member of it', function () { return CanvasRenderingContext2D.prototype.save.call(x); });
        ask('a member of a 2d context', function () { return GPUCanvasContext.prototype.unconfigure.call(canvas().getContext('2d')); });
        // Its pictures, a blank canvas's.
        function small() { var d = canvas(); d.width = d.height = 4; return d; }
        ask('its data URL', function () { var d = small(); d.getContext('webgpu'); return d.toDataURL() === small().toDataURL(); });
        ask('drawn into another', function () {
            var d = small(), t = small().getContext('2d');
            d.getContext('webgpu');
            t.fillStyle = 'red';
            t.fillRect(0, 0, 4, 4);
            t.drawImage(d, 0, 0);
            return Array.from(t.getImageData(1, 1, 1, 1).data).join();
        });
        ask('as a pattern', function () { return canvas().getContext('2d').createPattern(c, 'repeat'); });
        ask('toBlob()', function () { return c.toBlob(function () {}); });
        ask('after its pictures', function () { return c.getContext('2d') === null && c.getContext('webgpu') === x; });
    }
}
