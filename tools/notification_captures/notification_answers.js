// notification_answers.js: what `Notification` is and answers where the person
// has blocked notifications, one realm: notification_answers(realm, hand)
// hands back its rows, realm|question|answer. notification_answers.html runs
// it in Chrome for chrome159_blocked.txt, and the DOM host runs it in a
// binding and compares the two. The rows named `ctor`, `static` and `proto`
// are the interface's shape, which tools/gen_family_tables.py reads.
function notification_answers(realm, hand) {
    var G = self, N = G.Notification, rows = [], waits = [], undef;
    var window_here = typeof document !== 'undefined';
    function err(e) { return e && e.name ? e.name + (e.code ? '(' + e.code + ')' : '') + ': ' + e.message : String(e); }
    function str(v) {
        if (v === null || v === undefined) return String(v);
        if (v === '') return 'string ""';
        if (Array.isArray(v)) return 'array [' + v.join() + ']';
        if (typeof v === 'object') return Object.prototype.toString.call(v);
        return typeof v === 'function' ? 'function ' + v.name : typeof v + ' ' + String(v);
    }
    function row(q, a) { rows.push(realm + '|' + q + '|' + a); }
    function ask(q, f) { try { row(q, str(f())); } catch (e) { row(q, 'throws ' + err(e)); } }
    // A static operation's answer: the promise's, or that it is none.
    function later(q, f) {
        var p, turn = 'at once';
        try { p = f(); } catch (e) { row(q, 'throws ' + err(e)); return; }
        if (!(p instanceof Promise)) { row(q, 'no promise: ' + str(p)); return; }
        Promise.resolve().then(function () {}).then(function () {}).then(function () { turn = 'in a task'; });
        waits.push(p.then(function (v) { row(q, 'resolves ' + str(v) + ' ' + turn); },
                          function (e) { row(q, 'rejects ' + err(e) + ' ' + turn); }));
    }
    function reads(call) {
        var read = [];
        var seen = new Proxy({}, {get: function (t, k) { read.push(String(k)); }});
        try { call(seen); } catch (e) { read.push(e.name); }
        return read.join();
    }
    // The shape.
    function yes(b) { return b ? 'y' : 'n'; }
    function fn(f) { return typeof f === 'function' ? 'fn name="' + f.name + '" length=' + f.length : typeof f + ' ' + String(f); }
    function property(d) {
        if (d.get || d.set)
            return 'accessor get=' + (d.get ? '"' + d.get.name + '"' : 'n') + ' set=' + (d.set ? '"' + d.set.name + '"' : 'n') +
                ' e=' + yes(d.enumerable) + ' c=' + yes(d.configurable);
        return 'data w=' + yes(d.writable) + ' e=' + yes(d.enumerable) + ' c=' + yes(d.configurable) + ' ' + fn(d.value);
    }
    function key(k) { return typeof k === 'symbol' ? '@@' + k.description.replace('Symbol.', '') : k; }
    row('global', property(Object.getOwnPropertyDescriptor(G, 'Notification')));
    row('ctor name-length', 'name="' + N.name + '" length=' + N.length);
    row('ctor parent', 'function name="' + Object.getPrototypeOf(N).name + '" length=' + Object.getPrototypeOf(N).length);
    Reflect.ownKeys(N).forEach(function (k) {
        if (k !== 'length' && k !== 'name' && k !== 'prototype')
            row('static ' + key(k), property(Object.getOwnPropertyDescriptor(N, k)));
    });
    row('proto (parent)', Object.getPrototypeOf(N.prototype) === EventTarget.prototype ? 'EventTarget.prototype' : 'another');
    Reflect.ownKeys(N.prototype).forEach(function (k) { row('proto ' + key(k), property(Object.getOwnPropertyDescriptor(N.prototype, k))); });
    ask('its prototype property', function () {
        var d = Object.getOwnPropertyDescriptor(N, 'prototype');
        return [d.writable, d.enumerable, d.configurable].join();
    });
    // Every member called on what is not its object.
    Object.getOwnPropertyNames(N.prototype).forEach(function (k) {
        if (k === 'constructor') return;
        var d = Object.getOwnPropertyDescriptor(N.prototype, k);
        ask(k + ' refused', function () { return (d.value || d.get).call({}); });
        if (d.set) ask(k + ' set refused', function () { return d.set.call({}, null); });
    });
    ask('onclick set on an AbortSignal', function () {
        return Object.getOwnPropertyDescriptor(N.prototype, 'onclick').set.call(new AbortController().signal, function () {});
    });
    // The statics.
    ask('permission', function () { return N.permission; });
    ask('permission after a write', function () { N.permission = 'granted'; return N.permission; });
    ask('permission of nothing', function () { return Object.getOwnPropertyDescriptor(N, 'permission').get.call(undef); });
    ask('maxActions', function () { return N.maxActions; });
    if (window_here) {
        later('requestPermission()', function () { return N.requestPermission(); });
        later('requestPermission of nothing', function () { var f = N.requestPermission; return f(); });
        later('requestPermission(undefined)', function () { return N.requestPermission(undef); });
        later('requestPermission(null)', function () { return N.requestPermission(null); });
        later('requestPermission(5)', function () { return N.requestPermission(5); });
        later('requestPermission({})', function () { return N.requestPermission({}); });
        waits.push(new Promise(function (done) {
            var order = [];
            N.requestPermission(function (p) {
                'use strict';
                order.push('callback ' + arguments.length + ' ' + p + ' ' + String(this));
                Promise.resolve().then(function () { order.push('its microtask'); });
            }).then(function (p) {
                order.push('promise ' + p);
                Promise.resolve().then(function () { row('requestPermission(callback)', order.join(' > ')); done(); });
            });
            order.push('returned');
        }));
        waits.push(new Promise(function (done) {
            var heard = [], before = G.onerror;
            G.onerror = function (m, u, l, c, e) { heard.push(e instanceof RangeError && e.message); return true; };
            N.requestPermission(function () { throw new RangeError('mine'); }).then(function (p) {
                G.onerror = before;
                row('requestPermission(a callback that throws)', heard.join() + ' then ' + p);
                done();
            });
        }));
    }
    // The constructor: what it converts, in which order, and what it refuses.
    function made(q, options) { ask(q, function () { return new N('t', options); }); }
    function read(q, name, options) { ask(q, function () { return new N('t', options)[name]; }); }
    ask('Notification(t)', function () { return N('t'); });
    ask('new Notification()', function () { return new N(); });
    ask('new Notification(a symbol)', function () { return new N(Symbol()); });
    made('options undefined', undef);
    made('options null', null);
    made('options 5', 5);
    made('options x', 'x');
    made('options a function', function () {});
    ask('options read', function () { return reads(function (o) { new N('t', o); }); });
    ask('the title first', function () {
        var order = [];
        new N({toString: function () { order.push('title'); return 't'; }}, {get actions() { order.push('actions'); }});
        return order.join();
    });
    ask('a member that throws', function () { return new N('t', {get lang() { throw new RangeError('mine'); }}); });
    ['auto', 'ltr', 'rtl', 'x', '', undef, null].forEach(function (v) { read('dir ' + str(v), 'dir', {dir: v}); });
    [undef, null, 5, {}, [], [5], [null], [{}], [{action: 'a'}], [{title: 'b'}], [{action: 'a', title: 'b'}]].forEach(function (v) {
        made('actions ' + JSON.stringify(v), {actions: v});
    });
    ask('an action read', function () { return reads(function (o) { new N('t', {actions: [o]}); }); });
    ask('an action whole read', function () {
        var order = [];
        try {
            new N('t', {actions: [new Proxy({action: 'a', title: 'b'}, {get: function (t, k) { order.push(String(k)); return t[k]; }})]});
        } catch (e) { order.push(e.name); }
        return order.join();
    });
    made('renotify, no tag', {renotify: true});
    made('renotify, an empty tag', {renotify: true, tag: ''});
    read('renotify, a tag', 'renotify', {renotify: true, tag: 'q'});
    made('silent, vibrate', {silent: true, vibrate: 1});
    made('silent, vibrate empty', {silent: true, vibrate: []});
    made('silent, vibrate undefined', {silent: true, vibrate: undef});
    [undef, null, false, true, 0, 'x'].forEach(function (v) { read('silent ' + str(v), 'silent', {silent: v}); });
    [undef, null, 200, '7', 1.9, -1, 4294967297, 'x', {}, [], [[1]], [99999, 5, 7], [1, 2], [1, 2, 3, 4], [1, 'x', 3], [Symbol()]].forEach(function (v, i) {
        read('vibrate ' + i, 'vibrate', {vibrate: v});
    });
    ask('vibrate, a long one', function () {
        var long = [];
        for (var i = 0; i < 200; i++) long.push(i);
        var got = new N('t', {vibrate: long}).vibrate;
        return got.length + ' ' + got[98];
    });
    ask('vibrate, an iterable', function () { return new N('t', {vibrate: new Set([3, 4, 5])}).vibrate; });
    ask('vibrate, an iterable that throws', function () {
        return new N('t', {vibrate: {[Symbol.iterator]: function () { throw new RangeError('mine'); }}});
    });
    [5, 1.9, -1, -2, 0, NaN, Infinity, 1e19, 9007199254740993, 8.64e15, 18446744073709551616, 'x', null].forEach(function (v) {
        read('timestamp ' + v, 'timestamp', {timestamp: v});
    });
    made('timestamp a symbol', {timestamp: Symbol()});
    made('timestamp a bigint', {timestamp: 1n});
    made('vibrate a bigint', {vibrate: 1n});
    made('vibrate a list with a bigint', {vibrate: [1n]});
    ask('timestamp now',function () { return Math.abs(new N('t').timestamp - Date.now()) < 5000; });
    ['icon', 'badge', 'image'].forEach(function (n) {
        ask(n, function () {
            return ['/a.png', 'a.png', '', 'http://[', 'data:,x', ' /b.png '].map(function (v) {
                var o = {};
                o[n] = v;
                return new N('t', o)[n].replace(location.origin !== 'null' ? location.origin : 'x', 'ORIGIN').replace(/ORIGIN\/.*\//, 'ORIGIN/');
            }).join();
        });
    });
    ['', 'fr', '!!', 'x-y-z'].forEach(function (v) { read('lang ' + str(v), 'lang', {lang: v}); });
    made('data a function', {data: function () {}});
    made('data a symbol', {data: Symbol()});
    read('data undefined', 'data', {data: undef});
    read('data 5', 'data', {data: 5});
    ask('data cloned', function () {
        var mine = {a: [1]}, n = new N('t', {data: mine});
        mine.a.push(2);
        return [n.data !== mine, n.data === n.data, n.data.a.join()].join();
    });
    // Which refusal comes first.
    made('refused: actions and data', {actions: [{action: 'a', title: 'b'}], data: function () {}});
    made('refused: actions and silent', {actions: [{action: 'a', title: 'b'}], silent: true, vibrate: 1});
    made('refused: silent and renotify', {silent: true, vibrate: 1, renotify: true});
    made('refused: renotify and data', {renotify: true, data: function () {}});
    made('refused: dir and a later getter', {dir: 'x', get tag() { throw new RangeError('mine'); }});
    // What an object reads.
    var all = new N(7, {body: 'b', dir: 'rtl', lang: 'fr', tag: 'g', requireInteraction: 1, vibrate: [200, 100, 200], timestamp: 5});
    ['title', 'dir', 'lang', 'body', 'tag', 'icon', 'badge', 'image', 'vibrate', 'timestamp', 'renotify', 'silent',
     'requireInteraction', 'data', 'actions', 'onclick', 'onshow', 'onerror', 'onclose'].forEach(function (n) {
        ask('all: ' + n, function () { return all[n]; });
        if (n !== 'timestamp') ask('bare: ' + n, function () { return new N('t')[n]; });
    });
    ask('its arrays', function () {
        return [all.vibrate === all.vibrate, Object.isFrozen(all.vibrate), all.actions === all.actions, Object.isFrozen(all.actions)].join();
    });
    ask('own', function () { return Reflect.ownKeys(all).length + ' ' + Object.prototype.toString.call(all); });
    ask('a write', function () { all.title = 'x'; return all.title; });
    ask('close()', function () { return all.close(); });
    ask('a handler', function () { var f = function () {}; all.onclick = f; var a = all.onclick === f; all.onclick = 5; return a + ' ' + all.onclick; });
    ask('subclassed', function () {
        class Mine extends N {}
        var m = new Mine('m');
        return Object.getPrototypeOf(m) === Mine.prototype && m instanceof N && m.title;
    });
    ask('made by Reflect over no prototype', function () {
        var T = function () {}.bind();
        var P = Object.getPrototypeOf(Reflect.construct(N, ['t'], T));
        return P === N.prototype ? 'its own' : P === Object.prototype ? 'an object\'s' : 'another';
    });
    ask('cloned', function () { return structuredClone(all); });
    // The one event, its place among the page's other tasks, and close().
    waits.push(new Promise(function (done) {
        var n = new N('e'), heard = [];
        ['show', 'error', 'close', 'click'].forEach(function (t) {
            n.addEventListener(t, function (e) {
                heard.push([t, Object.prototype.toString.call(e), e.isTrusted, e.bubbles, e.cancelable, e.composed,
                            e.target === n, e.currentTarget === n, e.eventPhase, this === n].join());
            });
        });
        n.onerror = function () { heard.push('onerror ' + arguments.length + ' ' + (this === n)); };
        var m = new N('m'), said = [];
        m.onerror = function () { said.push('error'); };
        m.onclose = function () { said.push('close'); };
        m.close();
        setTimeout(function () {
            row('heard', heard.join(' > '));
            row('heard, closed at once', said.join());
            done();
        }, 60);
    }));
    waits.push(new Promise(function (done) {
        var order = [], a = new N('a'), b = new N('b');
        a.onerror = function () { order.push('a'); Promise.resolve().then(function () { order.push('a microtask'); }); };
        b.onerror = function () { order.push('b'); };
        setTimeout(function () { order.push('timeout'); }, 0);
        Promise.resolve().then(function () { order.push('microtask'); });
        order.push('made');
        setTimeout(function () { row('the order', order.join(' > ')); done(); }, 60);
    }));
    waits.push(new Promise(function (done) {
        var n = new N('late');
        Promise.resolve().then(function () { n.onerror = function () { row('a handler set in a microtask', 'heard'); done(); }; });
    }));
    Promise.all(waits).then(function () { hand(rows); });
}
