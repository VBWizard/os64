// bitmap_pictures.js: what createImageBitmap answers for pictures: an img of
// each kind and a Blob of the same bytes, SVGs of every way to say a size or
// none, and when each settles. bitmap_pictures(realm, hand) hands back its
// rows, realm|question|answer; bitmap_pictures.html runs it in Chrome, and
// yonder's scripts host runs it with yonder's own decoders and compares the
// two. The pictures are made for this file: four quarters red, green, blue
// and black, 4 by 4 (16 by 16 for the kinds that need the room).
var kBitmapPictures = [
    ['png', 'image/png',
     'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAT0lEQVR4AQFEALv/AP8AAP//AAD/AP8A/wD/AP8A/wAA//8AAP8A' +
      '/wD/AP8A/wAAAP//AAD//wAAAP8AAAD/AAAA//8AAP//AAAA/wAAAP/2dxvlW6WdHwAAAABJRU5ErkJggg=='],
    ['png, a sum wrong after the last row', 'image/png',
     'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAT0lEQVR4AQFEALv/AP8AAP//AAD/AP8A/wD/AP8A/wAA//8AAP8A' +
      '/wD/AP8A/wAAAP//AAD//wAAAP8AAAD/AAAA//8AAP//AAAA/wAAAP/2dxvlW6WdHgAAAABJRU5ErkJggg=='],
    ['png, bytes after its end', 'image/png',
     'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAT0lEQVR4AQFEALv/AP8AAP//AAD/AP8A/wD/AP8A/wAA//8AAP8A' +
      '/wD/AP8A/wAAAP//AAD//wAAAP8AAAD/AAAA//8AAP//AAAA/wAAAP/2dxvlW6WdHwAAAABJRU5ErkJggm1vcmU='],
    ['png, two of its four rows', 'image/png',
     'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAALUlEQVR4AQEiAN3/AP8AAP//AAD/AP8A/wD/AP8A/wAA//8AAP8A' +
      '/wD/AP8A/wslD/GlnWGAAAAAAElFTkSuQmCC'],
    ['png, its header alone', 'image/png',
     'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+'],
    ['gif', 'image/gif',
     'R0lGODdhBAAEAIEAAAD/AP8AAAAA/wAAACwAAAAABAAEAAAIEAADBAAAQCBBAQIGDECoMCAAOw=='],
    ['gif that moves', 'image/gif',
     'R0lGODlhBAAEAIEAAAD/AP8AAAAA/wAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQABQAAACwAAAAABAAEAAAIEAADBAAAQCBBAQIG' +
      'DECoMCAAIfkEAQUAAQAsAAAAAAQABACBAP8AAAAAAAAAAAAACA0AAQAIEEAgQYEIEQYEADs='],
    ['png that moves', 'image/png',
     'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAACGFjVEwAAAACAAAAAPONk3AAAAAaZmNUTAAAAAAAAAAEAAAABAAA' +
      'AAAAAAAAADID6AAACSBqlwAAACNJREFUeJxtyiESADAMwzBl//9zygp2NRJwSiEFnq/QLq9jAPqKBQSIUQGXAAAAGmZjVEwAAAAB' +
      'AAAABAAAAAQAAAAAAAAAAAAyA+gAAJJTgEMAAAAZZmRBVAAAAAJ4nGNk+M/wnwEJMDGgAcICAILSAgZMcJ2mAAAAAElFTkSuQmCC'],
    ['webp', 'image/webp',
     'UklGRiwAAABXRUJQVlA4TB8AAAAvA8AAAB8gEEjaH3qN+RcQFPk/2vwHsqXgBa8R/Y8BAA=='],
    ['bmp', 'image/bmp',
     'Qk1mAAAAAAAAADYAAAAoAAAABAAAAAQAAAABABgAAAAAADAAAADEDgAAxA4AAAAAAAAAAAAA/wAA/wAAAAAAAAAA/wAA/wAAAAAA' +
      'AAAAAAD/AAD/AP8AAP8AAAD/AAD/AP8AAP8A'],
    ['ico', 'image/x-icon',
     'AAABAAEAEBAAAAAAIABnAAAAFgAAAIlQTkcNChoKAAAADUlIRFIAAAAQAAAAEAgGAAAAH/P/YQAAAC5JREFUeJxj/M/A8J8BD2DE' +
      'K8vAwIRfmjAYNWAwGMDIwPCfQEwz0tYFowYMBgMAS7oFHIKBE/MAAAAASUVORK5CYII='],
    ['jpeg', 'image/jpeg',
     '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEB' +
      'AQEBAQEBAQEBAQEBAQH/2wBDAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEB' +
      'AQEBAQEBAQH/wAARCAAQABADAREAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUF' +
      'BAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVW' +
      'V1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi' +
      '4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAEC' +
      'AxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVm' +
      'Z2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq' +
      '8vP09fb3+Pn6/9oADAMBAAIRAxEAPwD8X6/ynP8Av4P6UK/y3P8Awrz+Dev/AGmD/qwPhev+Ac/qg//Z'],
    ['text', 'image/png',
     'bm8gcGljdHVyZQ=='],
    ['svg 4 by 4', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI0IiBoZWlnaHQ9IjQiPjxwYXRoIGZpbGw9IiNm' +
      'MDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwMGYi' +
      'IGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg 4 by 4, a view box of 4', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI0IiBoZWlnaHQ9IjQiIHZpZXdCb3g9IjAgMCA0' +
      'IDQiPjxwYXRoIGZpbGw9IiNmMDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIv' +
      'PjxwYXRoIGZpbGw9IiMwMGYiIGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg with a view box alone', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZpZXdCb3g9IjAgMCA0IDQiPjxwYXRoIGZpbGw9IiNmMDAi' +
      'IGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwMGYiIGQ9' +
      'Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg with no size at all', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciID48cGF0aCBmaWxsPSIjZjAwIiBkPSJNMCAwaDJ2MmgtMnoi' +
      'Lz48cGF0aCBmaWxsPSIjMGYwIiBkPSJNMiAwaDJ2MmgtMnoiLz48cGF0aCBmaWxsPSIjMDBmIiBkPSJNMCAyaDJ2MmgtMnoiLz48' +
      'cGF0aCBkPSJNMiAyaDJ2MmgtMnoiLz48L3N2Zz4='],
    ['svg 4 wide, a view box of 4', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI0IiB2aWV3Qm94PSIwIDAgNCA0Ij48cGF0aCBm' +
      'aWxsPSIjZjAwIiBkPSJNMCAwaDJ2MmgtMnoiLz48cGF0aCBmaWxsPSIjMGYwIiBkPSJNMiAwaDJ2MmgtMnoiLz48cGF0aCBmaWxs' +
      'PSIjMDBmIiBkPSJNMCAyaDJ2MmgtMnoiLz48cGF0aCBkPSJNMiAyaDJ2MmgtMnoiLz48L3N2Zz4='],
    ['svg 4 high, a view box of 4', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIGhlaWdodD0iNCIgdmlld0JveD0iMCAwIDQgNCI+PHBhdGgg' +
      'ZmlsbD0iI2YwMCIgZD0iTTAgMGgydjJoLTJ6Ii8+PHBhdGggZmlsbD0iIzBmMCIgZD0iTTIgMGgydjJoLTJ6Ii8+PHBhdGggZmls' +
      'bD0iIzAwZiIgZD0iTTAgMmgydjJoLTJ6Ii8+PHBhdGggZD0iTTIgMmgydjJoLTJ6Ii8+PC9zdmc+'],
    ['svg 4 wide', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI0Ij48cGF0aCBmaWxsPSIjZjAwIiBkPSJNMCAw' +
      'aDJ2MmgtMnoiLz48cGF0aCBmaWxsPSIjMGYwIiBkPSJNMiAwaDJ2MmgtMnoiLz48cGF0aCBmaWxsPSIjMDBmIiBkPSJNMCAyaDJ2' +
      'MmgtMnoiLz48cGF0aCBkPSJNMiAyaDJ2MmgtMnoiLz48L3N2Zz4='],
    ['svg 100% wide and high', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSIxMDAlIiBoZWlnaHQ9IjEwMCUiIHZpZXdCb3g9' +
      'IjAgMCA0IDQiPjxwYXRoIGZpbGw9IiNmMDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYy' +
      'aC0yeiIvPjxwYXRoIGZpbGw9IiMwMGYiIGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg 0 wide', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSIwIiBoZWlnaHQ9IjQiPjxwYXRoIGZpbGw9IiNm' +
      'MDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwMGYi' +
      'IGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg 0 wide, a view box of 4', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSIwIiBoZWlnaHQ9IjQiIHZpZXdCb3g9IjAgMCA0' +
      'IDQiPjxwYXRoIGZpbGw9IiNmMDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIv' +
      'PjxwYXRoIGZpbGw9IiMwMGYiIGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg 0 high', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI0IiBoZWlnaHQ9IjAiPjxwYXRoIGZpbGw9IiNm' +
      'MDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwMGYi' +
      'IGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg 1em wide and high', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSIxZW0iIGhlaWdodD0iMWVtIiB2aWV3Qm94PSIw' +
      'IDAgNCA0Ij48cGF0aCBmaWxsPSIjZjAwIiBkPSJNMCAwaDJ2MmgtMnoiLz48cGF0aCBmaWxsPSIjMGYwIiBkPSJNMiAwaDJ2Mmgt' +
      'MnoiLz48cGF0aCBmaWxsPSIjMDBmIiBkPSJNMCAyaDJ2MmgtMnoiLz48cGF0aCBkPSJNMiAyaDJ2MmgtMnoiLz48L3N2Zz4='],
    ['svg 4 by 4, a view box of no size', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI0IiBoZWlnaHQ9IjQiIHZpZXdCb3g9IjAgMCAwIDAi' +
      'PjxwYXRoIGZpbGw9IiNmMDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIvPjxwYXRo' +
      'IGZpbGw9IiMwMGYiIGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg with a view box of no size alone', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZpZXdCb3g9IjAgMCAwIDAiPjxwYXRoIGZpbGw9IiNmMDAiIGQ9' +
      'Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwMGYiIGQ9Ik0wIDJo' +
      'MnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
    ['svg 4000 by 4000, a view box of 4', 'image/svg+xml',
     'PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI0MDAwIiBoZWlnaHQ9IjQwMDAiIHZpZXdCb3g9IjAg' +
      'MCA0IDQiPjxwYXRoIGZpbGw9IiNmMDAiIGQ9Ik0wIDBoMnYyaC0yeiIvPjxwYXRoIGZpbGw9IiMwZjAiIGQ9Ik0yIDBoMnYyaC0yeiIv' +
      'PjxwYXRoIGZpbGw9IiMwMGYiIGQ9Ik0wIDJoMnYyaC0yeiIvPjxwYXRoIGQ9Ik0yIDJoMnYyaC0yeiIvPjwvc3ZnPg=='],
];

function bitmap_pictures(realm, hand) {
    var rows = [], asks = [];
    function err(e) { return e && e.name ? e.name + (e.code ? '(' + e.code + ')' : '') + ': ' + e.message : String(e); }
    function row(q, a) { rows.push(realm + '|' + q + '|' + a); }
    function canvas(w, h) { var c = document.createElement('canvas'); c.width = w; c.height = h; return c; }
    // The size, and one pixel of each quarter.
    function shown(b) {
        var c = canvas(b.width, b.height), x = c.getContext('2d');
        x.drawImage(b, 0, 0);
        return b.width + 'x' + b.height + ' [' + [[0.2, 0.2], [0.8, 0.2], [0.2, 0.8], [0.8, 0.8]].map(function (p) {
            return Array.from(x.getImageData(Math.floor(b.width * p[0]), Math.floor(b.height * p[1]), 1, 1).data).join(',');
        }).join(' ') + ']';
    }
    function sized(b) { return b.width + 'x' + b.height; }
    // A JPEG's quarters within two of the colour, whose decoders round apart.
    function near(b) {
        return shown(b).replace(/\d+(?=[, \]])/g, function (n) { return n < 3 ? 0 : n > 252 ? 255 : n; });
    }
    function ask(q, f, how) { asks.push([q, f, how || shown]); }
    var C = self.createImageBitmap, of = {};
    kBitmapPictures.forEach(function (p) { of[p[0]] = {type: p[1], url: 'data:' + p[1] + ';base64,' + p[2], bytes: p[2]}; });
    function blob(name, type) {
        var s = atob(of[name].bytes), a = new Uint8Array(s.length);
        for (var i = 0; i < s.length; i++) a[i] = s.charCodeAt(i);
        return new Blob([a], {type: type === undefined ? of[name].type : type});
    }
    function img(name) {
        return new Promise(function (done) {
            var i = new Image();
            i.onload = i.onerror = function (e) { i.heard = e.type; done(i); };
            i.src = of[name].url;
        });
    }
    kBitmapPictures.forEach(function (p) {
        var how = p[0] === 'jpeg' ? near : shown;
        ask('img, ' + p[0], function () { return img(p[0]).then(function (i) { return C(i); }); }, how);
        ask('Blob, ' + p[0], function () { return C(blob(p[0])); }, how);
        if (p[1] !== 'image/svg+xml') return;
        [['8 wide', [{resizeWidth: 8, resizeQuality: 'pixelated'}]], ['8 high', [{resizeHeight: 8, resizeQuality: 'pixelated'}]],
         ['8 by 8', [{resizeWidth: 8, resizeHeight: 8, resizeQuality: 'pixelated'}]], ['cut 0 0 4 4', [0, 0, 4, 4]],
         ['cut 0 0 4 4, 8 by 8', [0, 0, 4, 4, {resizeWidth: 8, resizeHeight: 8, resizeQuality: 'pixelated'}]]].forEach(function (o) {
            ask('img, ' + p[0] + ', ' + o[0], function () { return img(p[0]).then(function (i) { return C.apply(null, [i].concat(o[1])); }); });
        });
    });
    ask('Blob of a png with no type', function () { return C(blob('png', '')); });
    ask('Blob of a png typed image/jpeg', function () { return C(blob('png', 'image/jpeg')); });
    ask('Blob of a png typed image/svg+xml', function () { return C(blob('png', 'image/svg+xml')); });
    ask('File of a png', function () { return C(new File([blob('png')], 'a.txt')); });
    ask('Blob, empty', function () { return C(new Blob([])); });
    ask('Blob of a png in two parts, a slice', function () {
        var b = blob('png');
        return C(new Blob(['xx', b.slice(0, 9), b.slice(9)]).slice(2));
    });
    ask('Blob of a png cut to 1 1 2 2', function () { return C(blob('png'), 1, 1, 2, 2); });
    ask('Blob of a png cut to -1 -1 4 4, 8 wide, turned over', function () {
        return C(blob('png'), -1, -1, 4, 4, {resizeWidth: 8, imageOrientation: 'flipY', resizeQuality: 'pixelated'});
    });
    ask('Blob of a png cut to no width', function () { return C(blob('png'), 0, 0, 0, 2); });
    ask('Blob of text cut to no width', function () { return C(blob('text'), 0, 0, 0, 2); });
    ask('Blob of a png, resizeWidth 0', function () { return C(blob('png'), {resizeWidth: 0}); });
    ask('Blob of text, resizeWidth 0', function () { return C(blob('text'), {resizeWidth: 0}); });
    ask('img of a png cut to 1 1 2 2, its width attribute 40', function () {
        return img('png').then(function (i) { i.width = 40; return C(i, 1, 1, 2, 2); });
    });
    ask('img of a png at 2x', function () {
        return new Promise(function (done) {
            var i = new Image();
            i.onload = function () { done(i); };
            i.srcset = of.png.url + ' 2x';
        }).then(function (i) { return C(i).then(function (b) { return i.naturalWidth + ' natural, ' + shown(b); }); });
    }, String);
    ask('img given another src after the call', function () {
        return img('png').then(function (i) { var b = C(i); i.src = of.jpeg.url; return b; });
    });
    ask('img asked as its first src is set', function () {
        var i = new Image();
        i.src = of.bmp.url + '#1';
        return C(i);
    });
    ask('img in a document of no window', function () {
        return img('png').then(function (i) { document.implementation.createHTMLDocument('').body.appendChild(i); return C(i); });
    });
    ask('an svg element', function () { return C(document.createElementNS('http://www.w3.org/2000/svg', 'svg')); });
    ask('when each settles', function () {
        var said = [];
        function heard(n, q) { return q.then(function () { said.push(n + ' resolved'); }, function () { said.push(n + ' rejected'); }); }
        var c = canvas(4, 4), all = [heard('blob', C(blob('png'))), heard('canvas', C(c)), heard('text', C(blob('text'))),
                   heard('big blob', C(blob('jpeg'))), heard('blob of no width', C(blob('png'), 0, 0, 0, 1)), heard('canvas', C(c))];
        var turns = Promise.resolve();
        for (var i = 0; i < 20; i++) turns = turns.then(function () {});
        turns.then(function () { said.push('20 turns'); });
        return Promise.all(all).then(function () { return said.join(', '); });
    }, String);

    (function next(i) {
        if (i === asks.length) { hand(rows); return; }
        var a = asks[i], q;
        try { q = a[1](); } catch (e) { row(a[0], 'throws ' + err(e)); next(i + 1); return; }
        q.then(function (b) {
            try { row(a[0], a[2](b)); } catch (e) { row(a[0], 'cannot be read, ' + err(e)); }
        }, function (e) { row(a[0], 'rejects ' + err(e)); }).then(function () { next(i + 1); });
    })(0);
}
