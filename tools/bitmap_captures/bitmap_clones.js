// bitmap_clones.js: an ImageBitmap copied and sent. bitmap_clones(realm,
// hand) hands back its rows, realm|question|answer; bitmap_clones.html runs
// it in Chrome with the worker beside it, and the DOM host runs it in a
// binding and compares the two. It makes its bitmaps from an ImageData, so
// the same questions are asked in a window and in a worker; a window tells
// one by its pixels, a worker, which has no canvas element, by its size.
function bitmap_clones(realm, hand) {
    var rows = [], asks = [], undef;
    function err(e) { return e && e.name ? e.name + (e.code ? '(' + e.code + ')' : '') : String(e); }
    function row(q, a) { rows.push(realm + '|' + q + '|' + a); }
    function sized(b) { return b instanceof ImageBitmap ? b.width + 'x' + b.height : Object.prototype.toString.call(b); }
    function data() { return new ImageData(new Uint8ClampedArray([255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 3, 9, 9, 9, 0, 1, 2, 3, 255, 7, 7, 7, 255]), 3, 2); }
    function shown(b) {
        if (typeof document === 'undefined' || !b.width) return sized(b);
        var c = document.createElement('canvas');
        c.width = b.width; c.height = b.height;
        var x = c.getContext('2d');
        x.drawImage(b, 0, 0);
        return sized(b) + ' ' + Array.from(x.getImageData(0, 0, b.width, b.height).data).join();
    }
    function ask(q, f) { asks.push([q, f]); }
    function made(f) { return function () { return createImageBitmap(data()).then(f); }; }
    function two(f) { return function () { return Promise.all([createImageBitmap(data()), createImageBitmap(data(), 0, 0, 1, 1)]).then(function (b) { return f(b[0], b[1]); }); }; }
    function after(f, then) { var said; try { said = f(); } catch (e) { said = 'throws ' + err(e); } return said + '; ' + then(); }

    ask('cloned', made(function (b) { return shown(structuredClone(b)) + '; ours ' + shown(b); }));
    ask('sent', made(function (b) { var c = structuredClone(b, {transfer: [b]}); return shown(c) + '; ours ' + sized(b); }));
    ask('the copy closed', made(function (b) { structuredClone(b).close(); return shown(b); }));
    ask('ours closed after the copy', made(function (b) { var c = structuredClone(b); b.close(); return shown(c); }));
    ask('named twice', made(function (b) { var o = structuredClone({a: b, z: [b]}); return (o.a === o.z[0]) + ' ' + sized(o.a) + ' ' + (o.a === b); }));
    ask('named twice, sent', made(function (b) { var o = structuredClone({a: b, z: [b]}, {transfer: [b]}); return (o.a === o.z[0]) + ' ' + sized(o.a) + ' ' + sized(b); }));
    ask('in a Map and a Set', made(function (b) { var o = structuredClone([new Map([[b, 1]]), new Set([b])]); var k = o[0].keys().next().value; return sized(k) + ' ' + o[1].has(k); }));
    ask('sent and named nowhere', made(function (b) { return structuredClone(5, {transfer: [b]}) + ' ' + sized(b); }));
    ask('with a property of its own', made(function (b) { b.own = 1; return String(structuredClone(b).own); }));
    ask('listed twice', made(function (b) { return after(function () { return structuredClone(b, {transfer: [b, b]}); }, function () { return sized(b); }); }));
    ask('closed, cloned', made(function (b) { b.close(); return structuredClone(b); }));
    ask('closed, sent', made(function (b) { b.close(); return structuredClone(5, {transfer: [b]}); }));
    ask('sent, cloned', made(function (b) { structuredClone(b, {transfer: [b]}); return structuredClone(b); }));
    ask('sent, sent again', made(function (b) { structuredClone(b, {transfer: [b]}); return structuredClone(b, {transfer: [b]}); }));
    ask('sent, then closed', made(function (b) { structuredClone(b, {transfer: [b]}); b.close(); return sized(b); }));
    ask('sent, then a source', made(function (b) { structuredClone(b, {transfer: [b]}); return createImageBitmap(b).then(sized, function (e) { return 'rejects ' + err(e); }); }));
    ask('one and a closed one sent', two(function (a, b) { b.close(); return after(function () { return structuredClone(5, {transfer: [a, b]}); }, function () { return 'the first ' + sized(a); }); }));
    ask('one sent beside a function', made(function (b) { return after(function () { return structuredClone(function () {}, {transfer: [b]}); }, function () { return sized(b); }); }));
    ask('two sent, and a buffer between', two(function (a, b) { var u = new ArrayBuffer(3), o = structuredClone([b, u, a], {transfer: [a, u, b]}); return o.map(function (v) { return v instanceof ArrayBuffer ? v.byteLength : sized(v); }).join() + ' ' + sized(a) + ' ' + u.byteLength + ' ' + sized(b); }));
    ask('closed by a getter before it', made(function (b) { return after(function () { return sized(structuredClone({get a() { b.close(); return 1; }, b: b}).b); }, function () { return sized(b); }); }));
    ask('closed by a getter after it', made(function (b) { return after(function () { return sized(structuredClone({b: b, get z() { b.close(); return 1; }}).b); }, function () { return sized(b); }); }));
    ask('sent, closed by a getter', made(function (b) { return after(function () { return sized(structuredClone({b: b, get z() { b.close(); return 1; }}, {transfer: [b]}).b); }, function () { return sized(b); }); }));
    ask('by a port, cloned', made(function (b) { return ported(b, []).then(function (c) { return shown(c) + '; ours ' + sized(b); }); }));
    ask('by a port, sent', made(function (b) { return ported(b, [b]).then(function (c) { return shown(c) + '; ours ' + sized(b); }); }));
    ask('by a port, ours closed at once', made(function (b) { var p = ported(b, []); b.close(); return p.then(shown); }));
    if (typeof document !== 'undefined') {
        ask('posted to our own window, cloned', made(function (b) { return posted(b, []).then(function (c) { return shown(c) + '; ours ' + sized(b); }); }));
        ask('posted to our own window, sent', made(function (b) { return posted(b, [b]).then(function (c) { return shown(c) + '; ours ' + sized(b); }); }));
    }
    function ported(value, list) {
        return new Promise(function (done) {
            var m = new MessageChannel();
            m.port2.onmessage = function (e) { m.port1.close(); done(e.data); };
            m.port1.postMessage(value, list);
        });
    }
    function posted(value, list) {
        return new Promise(function (done) {
            addEventListener('message', function heard(e) { removeEventListener('message', heard); done(e.data); });
            postMessage(value, '*', list);
        });
    }

    (function next(i) {
        if (i === asks.length) { hand(rows); return; }
        new Promise(function (done) { done(asks[i][1]()); }).then(function (a) { row(asks[i][0], a); }, function (e) { row(asks[i][0], 'throws ' + err(e)); })
            .then(function () { next(i + 1); });
    })(0);
}
