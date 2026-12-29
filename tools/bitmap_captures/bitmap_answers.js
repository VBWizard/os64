// bitmap_answers.js: what createImageBitmap and an ImageBitmap answer for
// the sources a page makes itself (a canvas, an ImageData, another
// ImageBitmap), what the arguments and the options are read as, and the
// object's own members. bitmap_answers(realm, hand) hands back its rows,
// realm|question|answer; bitmap_answers.html runs it in Chrome, and the DOM
// host runs it in a binding and compares the two. A bitmap is told by its
// size, a sum over its pixels and one pixel of each quarter; where a resize
// blends two colours, whose weights each browser chooses, by its size alone.
function bitmap_answers(realm, hand) {
    var rows = [], asks = [], undef;
    function err(e) { return e && e.name ? e.name + (e.code ? '(' + e.code + ')' : '') + ': ' + e.message : String(e); }
    function row(q, a) { rows.push(realm + '|' + q + '|' + a); }
    function str(v) { return v === undef || v === null ? String(v) : typeof v === 'object' ? Object.prototype.toString.call(v) : typeof v + ' ' + v; }
    function tell(q, f) { try { row(q, str(f())); } catch (e) { row(q, 'throws ' + err(e)); } }
    function canvas(w, h) { var c = document.createElement('canvas'); c.width = w; c.height = h; return c; }
    function pattern(w, h) {
        var c = canvas(w, h), x = c.getContext('2d');
        x.fillStyle = '#f00'; x.fillRect(0, 0, w / 2, h / 2);
        x.fillStyle = '#0f0'; x.fillRect(w / 2, 0, w / 2, h / 2);
        x.fillStyle = '#00f'; x.fillRect(0, h / 2, w / 2, h / 2);
        x.fillStyle = '#000'; x.fillRect(w / 2, h / 2, w / 2, h / 2);
        return c;
    }
    function pixels(b) {
        var c = canvas(b.width, b.height), x = c.getContext('2d');
        x.drawImage(b, 0, 0);
        return x.getImageData(0, 0, b.width, b.height).data;
    }
    function shown(b) {
        var d = pixels(b), sum = 0, at = [];
        for (var i = 0; i < d.length; i++) sum = (sum * 31 + d[i]) >>> 0;
        [[0.25, 0.25], [0.75, 0.25], [0.25, 0.75], [0.75, 0.75]].forEach(function (p) {
            var o = 4 * (Math.floor(b.height * p[1]) * b.width + Math.floor(b.width * p[0]));
            at.push([d[o], d[o + 1], d[o + 2], d[o + 3]].join(','));
        });
        return b.width + 'x' + b.height + ' #' + sum.toString(16) + ' [' + at.join(' ') + ']';
    }
    function sized(b) { return b.width + 'x' + b.height; }
    // The question asked when its turn comes; `how` tells the bitmap.
    function ask(q, f, how) { asks.push([q, f, how || shown]); }
    var p = pattern(20, 20), C = self.createImageBitmap;
    function of(source, options) { return function () { return C(source, options); }; }
    function cut(source, x, y, w, h, options) { return function () { return C(source, x, y, w, h, options); }; }

    // The function and the interface.
    var d = Object.getOwnPropertyDescriptor(self, 'createImageBitmap') || {};
    row('the function', [typeof d.value, d.writable, d.enumerable, d.configurable, C.name, C.length].join());
    tell('new createImageBitmap', function () { return new C(p); });
    d = Object.getOwnPropertyDescriptor(self, 'ImageBitmap') || {};
    row('the interface', [typeof d.value, d.writable, d.enumerable, d.configurable, ImageBitmap.name, ImageBitmap.length].join());
    tell('new ImageBitmap', function () { return new ImageBitmap(); });
    tell('ImageBitmap()', function () { return ImageBitmap(); });
    row('its members', Object.getOwnPropertyNames(ImageBitmap.prototype).map(function (n) {
        var m = Object.getOwnPropertyDescriptor(ImageBitmap.prototype, n);
        return n + (m.get ? ' get' : '') + (m.set ? ' set' : '') + (m.enumerable ? ' enumerable' : '') +
            (typeof m.value === 'function' ? ' ' + m.value.length : '');
    }).join(', '));
    tell('its name', function () { return Object.prototype.toString.call(ImageBitmap.prototype); });
    tell('width of the prototype', function () { return ImageBitmap.prototype.width; });
    tell('close of an object', function () { return ImageBitmap.prototype.close.call({}); });

    // Sources.
    ask('a canvas', of(p));
    ask('a canvas with no context', function () { return C(canvas(20, 10)); });
    ask('a canvas 0 wide', function () { return C(canvas(0, 10)); });
    ask('a canvas 0 high', function () { return C(canvas(10, 0)); });
    ask('a canvas with alpha', function () {
        var c = canvas(4, 4), x = c.getContext('2d');
        x.fillStyle = 'rgba(200,100,50,0.5)'; x.fillRect(0, 0, 4, 4);
        return C(c);
    });
    function data() { return new ImageData(new Uint8ClampedArray([255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 3, 9, 9, 9, 0]), 2, 2); }
    ask('an ImageData', function () { return C(data()); });
    ask('an ImageData, premultiplyAlpha none', function () { return C(data(), {premultiplyAlpha: 'none'}); });
    ask('an ImageData, its buffer sent away', function () {
        var i = data();
        structuredClone(i.data.buffer, {transfer: [i.data.buffer]});
        return C(i);
    });
    ask('an ImageBitmap', function () { return C(p).then(function (b) { return C(b); }); });
    ask('an ImageBitmap, closed', function () { return C(p).then(function (b) { b.close(); return C(b); }); });
    ask('undefined', of(undef));
    ask('null', of(null));
    ask('an object', of({}));
    ask('a string', of('x'));
    ask('a context', function () { return C(p.getContext('2d')); });
    ask('a typed array', of(new Uint8Array(4)));
    ask('an ArrayBuffer', of(new ArrayBuffer(4)));
    ask('a div', function () { return C(document.createElement('div')); });
    ask('an input of type image', function () { var i = document.createElement('input'); i.type = 'image'; return C(i); });
    ask('an audio element', function () { return C(document.createElement('audio')); });
    ask('an img with no src', function () { return C(document.createElement('img')); });

    // The rectangle.
    ask('no arguments', function () { return C(); });
    ask('2 arguments, the second a number', function () { return C(p, 1); });
    ask('3 arguments', function () { return C(p, 1, 2); });
    ask('3 arguments, the third an object', function () { return C(p, {}, 2); });
    ask('4 arguments', function () { return C(p, 1, 2, 3); });
    ask('7 arguments', function () { return C(p, 0, 0, 5, 5, {}, 7); });
    [[5, 5, 10, 10], [-5, -5, 10, 10], [15, 15, 10, 10], [30, 30, 4, 4], [-30, 0, 4, 4], [0, 0, 40, 40], [-10, -10, 40, 40],
     [15, 15, -10, -10], [5, 5, -10, 10], [0, 0, 0, 10], [0, 0, 10, 0], [0, 0, 0.5, 10], [0, 0, -0.5, 10],
     [1.9, 1.9, 10.9, 10.9], [-1.9, 0, 10, 10], [NaN, 0, 10, 10], [0, 0, NaN, 10], [Infinity, 0, 10, 10],
     ['5', '5', '10', '10'], [undef, 0, 10, 10], [null, 0, 10, 10], [0, 0, 100000, 100000], [0, 0, 100000000, 100000000],
     [2147483647, 0, 10, 10], [0, 2147483647, 10, 10], [-2147483648, 0, 10, 10], [0, 0, -2147483648, 10],
     [-2147483648, 0, -1, 10], [4294967301, 5, 10, 10], [0, 0, 4294967297, 10]].forEach(function (r) {
        ask('the canvas cut to ' + r.map(function (n) { return typeof n === 'string' ? "'" + n + "'" : String(n); }).join(' '),
            cut(p, r[0], r[1], r[2], r[3]));
    });
    ask('an ImageData cut to 1 0 2 2', function () { return C(data(), 1, 0, 2, 2); });
    ask('an ImageBitmap cut to 15 15 10 10', function () { return C(p).then(function (b) { return C(b, 15, 15, 10, 10); }); });
    ask('undefined cut to no width', cut(undef, 0, 0, 0, 10));
    ask('an img with no src cut to no width', function () { return C(document.createElement('img'), 0, 0, 0, 10); });
    ask('a closed one cut to no width', function () { return C(p).then(function (b) { b.close(); return C(b, 0, 0, 0, 1); }); });
    ask('sx throws', function () { return C(p, {valueOf: function () { throw new EvalError('sx'); }}, 0, 1, 1); });
    ask('sx a symbol', cut(p, Symbol('s'), 0, 1, 1));
    ask('sx a bigint', cut(p, 1n, 0, 1, 1));
    ask('undefined, and sx throws', function () { return C(undef, {valueOf: function () { throw new EvalError('sx'); }}, 0, 1, 1); });
    ask('no width, and a bad option', cut(p, 0, 0, 0, 1, {resizeQuality: 'best'}));

    // The options.
    ask('options {}', of(p, {}));
    ask('options null', of(p, null));
    ask('options undefined', of(p, undef));
    ask('options 5', of(p, 5));
    ask('options a string', of(p, 'x'));
    ask('options a function', of(p, function () {}));
    ask('options 5 after a rectangle', cut(p, 0, 0, 5, 5, 5));
    [{resizeWidth: 10}, {resizeHeight: 10}, {resizeWidth: 10, resizeHeight: 5}, {resizeWidth: 0, resizeHeight: 10},
     {resizeWidth: 10, resizeHeight: 0}, {resizeWidth: 0.5}, {resizeWidth: -1}, {resizeWidth: 'x'}, {resizeWidth: 1e300},
     {resizeWidth: Infinity}, {resizeWidth: 4294967296}, {resizeWidth: 4294967295}, {resizeHeight: 4294967295},
     {resizeHeight: -1}, {resizeWidth: '10'}, {resizeWidth: null}, {resizeWidth: undef},
     {resizeQuality: 'pixelated', resizeWidth: 10}, {resizeQuality: 'pixelated', resizeWidth: 40},
     {resizeQuality: 'pixelated', resizeWidth: 40, resizeHeight: 10}, {resizeQuality: 'best'}, {resizeQuality: null},
     {resizeQuality: undef}, {imageOrientation: 'from-image'}, {imageOrientation: 'none'}, {imageOrientation: 'flipY'},
     {imageOrientation: 'flipX'}, {imageOrientation: 'FLIPY'}, {premultiplyAlpha: 'none'}, {premultiplyAlpha: 'premultiply'},
     {premultiplyAlpha: 'default'}, {premultiplyAlpha: true}, {colorSpaceConversion: 'none'},
     {colorSpaceConversion: 'default'}, {colorSpaceConversion: 'srgb'}, {other: 1}].forEach(function (o) {
        var k = Object.keys(o).map(function (n) { return n + ' ' + (typeof o[n] === 'string' ? "'" + o[n] + "'" : o[n]); }).join(', ');
        ask('the canvas with ' + k, of(p, o));
    });
    [{resizeQuality: 'low', resizeWidth: 40}, {resizeQuality: 'medium', resizeWidth: 40}, {resizeQuality: 'high', resizeWidth: 40},
     {resizeWidth: 40}, {resizeWidth: true}, {resizeWidth: 7, resizeHeight: 33}, {resizeWidth: 3}].forEach(function (o) {
        ask('the size with ' + JSON.stringify(o).replace(/["{}]/g, ''), of(p, o), sized);
    });
    var wide = pattern(10, 3);
    [{resizeWidth: 4}, {resizeHeight: 1}, {resizeHeight: 2}, {resizeWidth: 1}, {resizeWidth: 5}, {resizeWidth: 20}].forEach(function (o) {
        ask('10 by 3 with ' + JSON.stringify(o).replace(/["{}]/g, ''), of(wide, o), sized);
    });
    ask('cut 5 5 10 10 to 20 wide, pixelated', cut(p, 5, 5, 10, 10, {resizeWidth: 20, resizeQuality: 'pixelated'}));
    ask('cut 0 0 20 10 turned over', cut(p, 0, 0, 20, 10, {imageOrientation: 'flipY'}));
    ask('cut -5 -5 20 20 turned over', cut(p, -5, -5, 20, 20, {imageOrientation: 'flipY'}));
    ask('cut -5 -5 20 20 to 40 wide turned over, pixelated',
        cut(p, -5, -5, 20, 20, {imageOrientation: 'flipY', resizeWidth: 40, resizeQuality: 'pixelated'}));
    ask('an ImageData turned over', function () { return C(data(), {imageOrientation: 'flipY'}); });
    ask('an ImageBitmap turned over twice', function () {
        return C(p, {imageOrientation: 'flipY'}).then(function (b) { return C(b, {imageOrientation: 'flipY'}); });
    });
    ask('what the options are read in', function () {
        var read = [];
        return C(p, new Proxy({}, {get: function (o, k) { read.push(k); return undef; }})).then(function () { return read.join(' '); });
    }, String);
    ask('what the arguments are read in', function () {
        var read = [];
        function n(k, v) { return {valueOf: function () { read.push(k); return v; }}; }
        return C(p, n('sx', 0), n('sy', 0), n('sw', 1), n('sh', 1), {get resizeWidth() { read.push('resizeWidth'); return 1; }})
            .then(function () { return read.join(' '); });
    }, String);

    // The object.
    function made(f) { return function () { return C(p).then(f); }; }
    ask('closed', made(function (b) { return str(b.close()) + ' ' + sized(b) + ' ' + str(b.close()); }), String);
    ask('its string', made(String), String);
    ask('its own names', made(function (b) { return Object.getOwnPropertyNames(b).length + ' ' + (b instanceof ImageBitmap); }), String);
    ask('width set', made(function (b) { b.width = 5; return sized(b); }), String);
    ask('a closed one drawn', made(function (b) { b.close(); canvas(4, 4).getContext('2d').drawImage(b, 0, 0); }), String);
    ask('a closed one drawn at NaN', made(function (b) { b.close(); canvas(4, 4).getContext('2d').drawImage(b, NaN, 0); }), String);
    ask('a closed one drawn, x throws', made(function (b) {
        b.close();
        canvas(4, 4).getContext('2d').drawImage(b, {valueOf: function () { throw new EvalError('x'); }}, 0);
    }), String);
    ask('closed as x is read', made(function (b) {
        canvas(4, 4).getContext('2d').drawImage(b, {valueOf: function () { b.close(); return 0; }}, 0);
        return 'drawn';
    }), String);
    ask('drawn with 5 and with 9 arguments', made(function (b) {
        var c = canvas(40, 20), x = c.getContext('2d');
        x.imageSmoothingEnabled = false;
        x.drawImage(b, 0, 0, 20, 20);
        x.drawImage(b, 10, 0, 10, 10, 20, 0, 20, 20);
        return C(c);
    }));
    ask('drawn with 4 arguments', made(function (b) { canvas(4, 4).getContext('2d').drawImage(b, 0, 0, 1); }), String);

    // When it settles, and what the call took. A canvas cleared, an
    // ImageData emptied, right after the call: the bitmap is what was there.
    ask('a canvas cleared after the call', function () {
        var c = pattern(20, 20), b = C(c);
        c.width = 20;
        return b;
    });
    ask('an ImageData emptied after the call', function () {
        var i = data(), b = C(i);
        i.data.fill(0);
        return b;
    });
    ask('when each settles', function () {
        var said = [];
        function heard(n, q) { return q.then(function () { said.push(n + ' resolved'); }, function () { said.push(n + ' rejected'); }); }
        var all = [heard('canvas', C(p)), heard('undefined', C(undef)), heard('no width', C(p, 0, 0, 0, 1)), heard('data', C(data()))];
        var turns = Promise.resolve();
        for (var i = 0; i < 20; i++) turns = turns.then(function () {});
        turns.then(function () { said.push('20 turns'); });
        return Promise.all(all).then(function () { return turns; }).then(function () { return said.join(', '); });
    }, String);

    (function next(i) {
        if (i === asks.length) { hand(rows); return; }
        var a = asks[i], q;
        try { q = a[1](); } catch (e) { row(a[0], 'throws ' + err(e)); next(i + 1); return; }
        if (!(q instanceof Promise)) { row(a[0], 'no promise: ' + str(q)); next(i + 1); return; }
        q.then(function (b) {
            try { row(a[0], a[2](b)); } catch (e) { row(a[0], 'cannot be read, ' + err(e)); }
        }, function (e) { row(a[0], 'rejects ' + err(e)); }).then(function () { next(i + 1); });
    })(0);
}
