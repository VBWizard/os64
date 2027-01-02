// bitmap_worker_answers.js: createImageBitmap as a worker has it, whose
// global has no element to make one of. bitmap_worker_answers(realm, hand)
// hands back its rows, realm|question|answer.
function bitmap_worker_answers(realm, hand) {
    var rows = [], asks = [], undef, C = self.createImageBitmap;
    function err(e) { return e && e.name ? e.name + (e.code ? '(' + e.code + ')' : '') + ': ' + e.message : String(e); }
    function row(q, a) { rows.push(realm + '|' + q + '|' + a); }
    function sized(b) { return b.width + 'x' + b.height; }
    function data() { return new ImageData(20, 10); }
    function ask(q, f, how) { asks.push([q, f, how || sized]); }
    var d = Object.getOwnPropertyDescriptor(self, 'createImageBitmap') || {};
    row('the function', [typeof d.value, d.writable, d.enumerable, d.configurable, C.name, C.length].join());
    d = Object.getOwnPropertyDescriptor(self, 'ImageBitmap') || {};
    row('the interface', [typeof d.value, d.writable, d.enumerable, d.configurable, ImageBitmap.name, ImageBitmap.length].join());
    try { new ImageBitmap(); } catch (e) { row('new ImageBitmap', 'throws ' + err(e)); }
    ask('an ImageData', function () { return C(data()); });
    ask('an ImageData cut', function () { return C(data(), 5, 5, 4, 3); });
    ask('an ImageData resized', function () { return C(data(), {resizeWidth: 5}); });
    ask('an ImageBitmap', function () { return C(data()).then(function (b) { return C(b); }); });
    ask('a closed one', function () { return C(data()).then(function (b) { b.close(); return C(b); }); });
    ask('undefined', function () { return C(undef); });
    ask('no arguments', function () { return C(); });
    ask('3 arguments', function () { return C(data(), 1, 2); });
    ask('cut to no width', function () { return C(data(), 0, 0, 0, 1); });
    ask('options 5', function () { return C(data(), 5); });
    ask('a quality of no kind', function () { return C(data(), {resizeQuality: 'best'}); });
    ask('a width of -1', function () { return C(data(), {resizeWidth: -1}); });
    ask('a width of 0', function () { return C(data(), {resizeWidth: 0}); });
    ask('a Blob of no picture', function () { return C(new Blob(['x'])); });
    ask('a Blob of nothing', function () { return C(new Blob([])); });
    (function next(i) {
        if (i === asks.length) { hand(rows); return; }
        var a = asks[i], q;
        try { q = a[1](); } catch (e) { row(a[0], 'throws ' + err(e)); next(i + 1); return; }
        q.then(function (b) { row(a[0], a[2](b)); }, function (e) { row(a[0], 'rejects ' + err(e)); }).then(function () { next(i + 1); });
    })(0);
}
