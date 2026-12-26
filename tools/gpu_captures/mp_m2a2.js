// mp_m2a2.js: M2a-2's capture (builder C, 12/25). The shapes of the WebGL
// interfaces, the GPU interfaces, HTMLFrameElement, the DataTransfer
// family and CanvasRenderingContext2D.getContextAttributes, and what each
// answers, in one realm. Rows: realm|section|name|key|value. The window,
// its frames and a worker each run M2.run(realm) and hand back their rows
// (mp_m2a2.html collects them).
var M2 = (function () {
    var G = (typeof self !== 'undefined') ? self : this;
    function yn(b) { return b ? 'y' : 'n'; }
    function str(v) {
        try {
            if (v === null) return 'null';
            var t = typeof v;
            if (t === 'function') return 'function name="' + v.name + '" length=' + v.length;
            if (t === 'object') {
                var tag = Object.prototype.toString.call(v);
                var j = '';
                try { j = JSON.stringify(v); } catch (e) { j = '(json ' + e.name + ')'; }
                if (j && j.length > 300) j = j.slice(0, 300) + '...';
                return tag + ' ' + j;
            }
            if (t === 'symbol') return 'symbol ' + String(v);
            return t + ' ' + String(v);
        } catch (e) { return 'threw ' + e.name; }
    }
    function desc(o, k) {
        var d;
        try { d = Object.getOwnPropertyDescriptor(o, k); } catch (e) { return 'threw ' + e.name; }
        if (!d) return 'absent';
        if ('value' in d) {
            var v = d.value, s = 'data w=' + yn(d.writable) + ' e=' + yn(d.enumerable) + ' c=' + yn(d.configurable);
            if (typeof v === 'function') return s + ' fn name="' + v.name + '" length=' + v.length;
            if (typeof v === 'number' || typeof v === 'string' || typeof v === 'boolean') return s + ' ' + typeof v + ' ' + String(v);
            return s + ' ' + str(v);
        }
        return 'accessor get=' + (d.get ? '"' + d.get.name + '"' : 'n') + ' set=' + (d.set ? '"' + d.set.name + '"' : 'n') +
               ' e=' + yn(d.enumerable) + ' c=' + yn(d.configurable);
    }
    function keyName(k) { return typeof k === 'symbol' ? '@@' + String(k).slice(14, -1) : k; }
    function interfaceRows(realm, name, rows) {
        var C = G[name];
        rows.push([realm, 'global', name, 'own', desc(G, name)].join('|'));
        if (typeof C !== 'function') return;
        rows.push([realm, 'ctor', name, 'name-length', 'name="' + C.name + '" length=' + C.length].join('|'));
        try { new C(); rows.push([realm, 'ctor', name, 'new', 'made ' + str(new C())].join('|')); }
        catch (e) { rows.push([realm, 'ctor', name, 'new', 'throws ' + e.name].join('|')); }
        try { C(); rows.push([realm, 'ctor', name, 'call', 'returned'].join('|')); }
        catch (e) { rows.push([realm, 'ctor', name, 'call', 'throws ' + e.name].join('|')); }
        var parent = Object.getPrototypeOf(C);
        rows.push([realm, 'ctor', name, 'parent', parent === Function.prototype ? 'Function.prototype' : str(parent)].join('|'));
        Reflect.ownKeys(C).forEach(function (k) {
            if (k === 'prototype' || k === 'name' || k === 'length') return;
            rows.push([realm, 'static', name, keyName(k), desc(C, k)].join('|'));
        });
        var P = C.prototype;
        if (!P) return;
        var pp = Object.getPrototypeOf(P);
        rows.push([realm, 'proto', name, '(parent)', pp === Object.prototype ? 'Object.prototype' :
                   (pp && pp.constructor ? pp.constructor.name + '.prototype' : str(pp))].join('|'));
        Reflect.ownKeys(P).forEach(function (k) {
            rows.push([realm, 'proto', name, keyName(k), desc(P, k)].join('|'));
        });
    }
    function interfaces() {
        return Object.getOwnPropertyNames(G).filter(function (n) {
            return /^(WebGL|GPU|HTMLFrameElement$|HTMLFrameSetElement$|DataTransfer|OffscreenCanvas|CanvasRenderingContext2D$|WGSL)/.test(n);
        }).sort();
    }
    function ev(rows, realm, label, f) {
        try { rows.push([realm, 'answer', label, '', str(f())].join('|')); }
        catch (e) { rows.push([realm, 'answer', label, '', 'throws ' + e.name + ': ' + e.message].join('|')); }
    }
    function contexts(realm, rows, done) {
        var isWin = typeof document !== 'undefined';
        ['webgl', 'experimental-webgl', 'webgl2', 'webgpu', 'bitmaprenderer'].forEach(function (kind) {
            var c, heard = [];
            try {
                c = isWin ? document.createElement('canvas') : new OffscreenCanvas(30, 20);
                if (c.addEventListener) {
                    ['webglcontextcreationerror', 'webglcontextlost', 'webglcontextrestored'].forEach(function (t) {
                        c.addEventListener(t, function (e) {
                            heard.push(t + ' ' + (e.constructor && e.constructor.name) + ' statusMessage=' + JSON.stringify(e.statusMessage) +
                                       ' trusted=' + e.isTrusted + ' cancelable=' + e.cancelable + ' bubbles=' + e.bubbles);
                        });
                    });
                }
                var x = c.getContext(kind);
                rows.push([realm, 'getContext', kind, 'result', x === null ? 'null' : Object.prototype.toString.call(x)].join('|'));
                if (x && x.getContextAttributes) ev(rows, realm, kind + '.getContextAttributes()', function () { return x.getContextAttributes(); });
                if (x && x.getParameter) {
                    ev(rows, realm, kind + '.VERSION', function () { return x.getParameter(x.VERSION); });
                }
                var again = c.getContext(kind);
                rows.push([realm, 'getContext', kind, 'again-same', String(again === x)].join('|'));
                var other = c.getContext('2d');
                rows.push([realm, 'getContext', kind, 'then-2d', other === null ? 'null' : Object.prototype.toString.call(other)].join('|'));
                rows.push([realm, 'getContext', kind, 'events-sync', heard.join(' ; ') || 'none'].join('|'));
                setTimeout(function () { rows.push([realm, 'getContext', kind, 'events-after', heard.join(' ; ') || 'none'].join('|')); }, 0);
            } catch (e) { rows.push([realm, 'getContext', kind, 'threw', e.name + ': ' + e.message].join('|')); }
        });
        // 2D getContextAttributes with each option, on both canvases a realm has.
        var opts = [null, {alpha: false}, {colorSpace: 'display-p3'}, {colorType: 'float16'}, {willReadFrequently: true},
                    {desynchronized: true}, {colorSpace: 'rec2020'}, {alpha: 0, willReadFrequently: 'yes'}];
        opts.forEach(function (o) {
            var label = o === null ? 'none' : JSON.stringify(o);
            if (isWin) ev(rows, realm, '2d attrs ' + label, function () {
                var c = document.createElement('canvas');
                return (o === null ? c.getContext('2d') : c.getContext('2d', o)).getContextAttributes();
            });
            if (typeof OffscreenCanvas === 'function') ev(rows, realm, 'offscreen 2d attrs ' + label, function () {
                var c = new OffscreenCanvas(10, 10);
                var x = o === null ? c.getContext('2d') : c.getContext('2d', o);
                return x.getContextAttributes ? x.getContextAttributes() : 'no getContextAttributes';
            });
        });
        // WebGPU
        ev(rows, realm, '"gpu" in navigator', function () { return 'gpu' in navigator; });
        if (navigator.gpu) {
            var g = navigator.gpu;
            ev(rows, realm, 'navigator.gpu', function () { return g; });
            ev(rows, realm, 'gpu === gpu', function () { return navigator.gpu === g; });
            ev(rows, realm, 'gpu.getPreferredCanvasFormat()', function () { return g.getPreferredCanvasFormat(); });
            ev(rows, realm, 'gpu.wgslLanguageFeatures', function () { return g.wgslLanguageFeatures; });
            ev(rows, realm, 'gpu.wgslLanguageFeatures.size', function () { return g.wgslLanguageFeatures && g.wgslLanguageFeatures.size; });
            ev(rows, realm, 'gpu.wgslLanguageFeatures values', function () { return g.wgslLanguageFeatures && Array.from(g.wgslLanguageFeatures.values()).sort().join(','); });
            var pending = 3;
            function fin() { if (--pending === 0) done(); }
            [['requestAdapter()', undefined], ['requestAdapter(high)', {powerPreference: 'high-performance'}],
             ['requestAdapter(fallback)', {forceFallbackAdapter: true}]].forEach(function (a) {
                var t0 = Date.now();
                try {
                    g.requestAdapter(a[1]).then(function (r) {
                        rows.push([realm, 'answer', a[0], '', 'resolved ' + str(r) + (r ? ' info=' + str(r.info) : '') + ' after ' + (Date.now() - t0 < 1000 ? '<1s' : '>=1s')].join('|'));
                        fin();
                    }, function (e) { rows.push([realm, 'answer', a[0], '', 'rejected ' + e.name].join('|')); fin(); });
                } catch (e) { rows.push([realm, 'answer', a[0], '', 'threw ' + e.name].join('|')); fin(); }
            });
        } else {
            done();
        }
    }
    function elements(realm, rows) {
        if (typeof document === 'undefined') return;
        ev(rows, realm, 'createElement(frame)', function () { return document.createElement('frame'); });
        var f = document.createElement('frame');
        ['name', 'scrolling', 'src', 'frameBorder', 'longDesc', 'noResize', 'contentDocument', 'contentWindow',
         'marginHeight', 'marginWidth'].forEach(function (k) {
            ev(rows, realm, 'frame.' + k + ' (fresh)', function () { return f[k]; });
        });
        f.setAttribute('noresize', '');
        f.setAttribute('src', 'mp_blank.html');
        f.setAttribute('longdesc', 'x y');
        ev(rows, realm, 'frame.noResize (attr)', function () { return f.noResize; });
        ev(rows, realm, 'frame.src (attr)', function () { return f.src.replace(/^[a-z]+:\/\/[^/]+/, '<origin>'); });
        ev(rows, realm, 'frame.longDesc (attr)', function () { return f.longDesc.replace(/^[a-z]+:\/\/[^/]+/, '<origin>'); });
        f.frameBorder = '0'; f.scrolling = 'no'; f.marginHeight = '3';
        ev(rows, realm, 'frame attrs after set', function () {
            return [f.getAttribute('frameborder'), f.getAttribute('scrolling'), f.getAttribute('marginheight')].join(',');
        });
        document.body.appendChild(f);
        ev(rows, realm, 'frame in body: contentWindow', function () { return f.contentWindow === null ? null : typeof f.contentWindow; });
        ev(rows, realm, 'frame in body: contentDocument', function () { return f.contentDocument === null ? null : String(f.contentDocument); });
        ev(rows, realm, 'frames.length after frame in body', function () { return window.frames.length; });
        f.onload = function () { rows.push([realm, 'answer', 'frame in body: load fired', '', 'yes'].join('|')); };
        ev(rows, realm, 'getComputedStyle(frame).display', function () { return getComputedStyle(f).display; });
        ev(rows, realm, 'createElement(frameset)', function () { return document.createElement('frameset'); });
        // DataTransfer
        if (typeof DataTransfer === 'function') {
            var d = new DataTransfer();
            ev(rows, realm, 'new DataTransfer()', function () { return {types: d.types, items: d.items.length, files: d.files.length, dropEffect: d.dropEffect, effectAllowed: d.effectAllowed}; });
            ev(rows, realm, 'dt.types frozen', function () { return Object.isFrozen(d.types); });
            ev(rows, realm, 'dt.types === dt.types', function () { return d.types === d.types; });
            ev(rows, realm, 'dt.setData(text,a)', function () { return d.setData('text', 'a'); });
            ev(rows, realm, 'dt.types after text', function () { return d.types; });
            ev(rows, realm, 'dt.getData(Text)', function () { return d.getData('Text'); });
            ev(rows, realm, 'dt.getData(text/plain)', function () { return d.getData('text/plain'); });
            ev(rows, realm, 'dt.setData(URL,u)', function () { return d.setData('URL', 'https://a.test/x\nhttps://a.test/y'); });
            ev(rows, realm, 'dt.getData(url)', function () { return d.getData('url'); });
            ev(rows, realm, 'dt.setData(X-Custom/Type,c)', function () { return d.setData('X-Custom/Type', 'c'); });
            ev(rows, realm, 'dt.types after three', function () { return d.types; });
            ev(rows, realm, 'dt.items.length', function () { return d.items.length; });
            ev(rows, realm, 'dt.items[0]', function () { var i = d.items[0]; return i && {kind: i.kind, type: i.type}; });
            ev(rows, realm, 'dt.items.add(s,t)', function () { var i = d.items.add('s', 'text/html'); return i && {kind: i.kind, type: i.type}; });
            ev(rows, realm, 'dt.items.add(dup)', function () { return d.items.add('s2', 'text/html'); });
            ev(rows, realm, 'dt.items.add(file)', function () { var i = d.items.add(new File(['x'], 'f.txt', {type: 'text/plain'})); return i && {kind: i.kind, type: i.type}; });
            ev(rows, realm, 'dt.files.length after file', function () { return d.files.length; });
            ev(rows, realm, 'dt.types after file', function () { return d.types; });
            ev(rows, realm, 'dt.files[0].name', function () { return d.files[0] && d.files[0].name; });
            ev(rows, realm, 'dt.items[last].getAsFile().name', function () { return d.items[d.items.length - 1].getAsFile().name; });
            ev(rows, realm, 'dt.items[0].getAsFile()', function () { return d.items[0].getAsFile(); });
            ev(rows, realm, 'dt.items[0].getAsString typeof', function () { var got = 'none'; d.items[0].getAsString(function (s) { got = s; }); return got; });
            ev(rows, realm, 'dt.clearData(text/plain)', function () { return d.clearData('text/plain'); });
            ev(rows, realm, 'dt.types after clear one', function () { return d.types; });
            ev(rows, realm, 'dt.clearData()', function () { return d.clearData(); });
            ev(rows, realm, 'dt.types after clear all', function () { return d.types; });
            ev(rows, realm, 'dt.items.length after clear all', function () { return d.items.length; });
            ev(rows, realm, 'dt.dropEffect=copy', function () { d.dropEffect = 'copy'; return d.dropEffect; });
            ev(rows, realm, 'dt.dropEffect=bogus', function () { d.dropEffect = 'bogus'; return d.dropEffect; });
            ev(rows, realm, 'dt.effectAllowed=copyLink', function () { d.effectAllowed = 'copyLink'; return d.effectAllowed; });
            ev(rows, realm, 'dt.effectAllowed=bogus', function () { d.effectAllowed = 'bogus'; return d.effectAllowed; });
            ev(rows, realm, 'dt.setDragImage(no args)', function () { return d.setDragImage(); });
            ev(rows, realm, 'dt.setDragImage(el,1,2)', function () { return d.setDragImage(document.body, 1, 2); });
            ev(rows, realm, 'dt.items.remove(0)', function () { return d.items.remove(0); });
            ev(rows, realm, 'dt.items.clear()', function () { return d.items.clear(); });
            ev(rows, realm, 'new DragEvent(dragstart).dataTransfer', function () { return new DragEvent('dragstart').dataTransfer; });
            ev(rows, realm, 'new DragEvent(x,{dataTransfer}).dataTransfer===', function () { return new DragEvent('x', {dataTransfer: d}).dataTransfer === d; });
            ev(rows, realm, 'new ClipboardEvent(copy).clipboardData', function () { return new ClipboardEvent('copy').clipboardData; });
            ev(rows, realm, 'new InputEvent(x).dataTransfer', function () { return new InputEvent('x').dataTransfer; });
        }
    }
    return {
        run: function (realm, cb) {
            var rows = [];
            interfaces().forEach(function (n) { interfaceRows(realm, n, rows); });
            rows.push([realm, 'list', 'interfaces', '', interfaces().join(',')].join('|'));
            ['WebGLRenderingContext', 'WebGL2RenderingContext', 'GPU', 'HTMLFrameElement', 'DataTransfer',
             'DataTransferItem', 'DataTransferItemList', 'OffscreenCanvas', 'DragEvent', 'ClipboardEvent'].forEach(function (n) {
                rows.push([realm, 'present', n, '', String(n in G)].join('|'));
            });
            try { elements(realm, rows); } catch (e) { rows.push([realm, 'error', 'elements', '', e.name + ': ' + e.message].join('|')); }
            contexts(realm, rows, function () { setTimeout(function () { cb(rows); }, 50); });
        }
    };
})();
if (typeof document === 'undefined') {
    M2.run('worker', function (rows) { postMessage(rows); });
}
