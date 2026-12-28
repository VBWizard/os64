// tt_hand_order.js: the order pages' cases, in a window, a frame's window or
// a worker. A case queues its words in one task, hears each, and says the
// order they were heard in, ROUNDS times; a row is every order seen and its
// count. A round begins in a message's task, so no timer of it is nested.
var ORDER = (function () {
    var ROUNDS = 20;
    function counted(seen) { return Object.keys(seen).sort().map(function (k) { return k + ' x' + seen[k]; }).join('; '); }
    function busy(G, ms) { for (var end = G.performance.now() + ms; G.performance.now() < end;); }
    // G's words: each queues its thing, which says the word when it is heard.
    // `other` gives what comes from outside: a storage event, a worker's
    // message.
    function words(G, other, heard) {
        var doc = G.document, reads = 0;
        function say(word) { return function () { heard(word); }; }
        var all = {
            'refusal': function () { try { doc ? (doc.createElement('div').innerHTML = 'x') : G.eval('1'); } catch (e) {} },
            'message': function () { var c = new G.MessageChannel(); c.port1.onmessage = function () { c.port1.close(); heard('message'); }; c.port2.postMessage(0); },
            'microtask': function () { G.queueMicrotask(say('microtask')); },
            'promise': function () { G.Promise.resolve().then(say('promise')); },
            'file read': function () { var r = new G.FileReader(); r.onload = say('file read'); r.readAsText(new G.Blob(['x'])); }
        };
        G.addEventListener('securitypolicyviolation', say('refusal'));
        if (doc) {
            G.addEventListener('message', function (e) { if (e.data === 'order') heard('window message'); });
            all['window message'] = function () { G.postMessage('order', '*'); };
            all['animation frame'] = function () { G.requestAnimationFrame(say('animation frame')); };
        }
        Object.keys(other || {}).forEach(function (k) { all[k] = other[k](say(k)); });
        [0, 1, 4].forEach(function (ms) { all['timer ' + ms] = function () { G.setTimeout(say('timer ' + ms), ms); }; });
        ['timer 0', 'timer 1', 'timer 4'].forEach(function (t) { all['another ' + t] = function () { G.setTimeout(say('another ' + t), +t.slice(6)); }; });
        // A timer set seven timers deep, where a delay under 4 ms becomes 4.
        all['deep'] = function (then) { var n = 0; (function down() { if (n++ < 7) G.setTimeout(down, 0); else then(); })(); };
        [1, 2, 6, 10].forEach(function (ms) { all['busy ' + ms] = function () { busy(G, ms); }; });
        return all;
    }
    function run(G, other, cases, add, then) {
        var heard = null, at = 0, n = 0, seen = {};
        var all = words(G, other, function (word) { if (heard) heard(word); });
        function fresh(f) { var c = new G.MessageChannel(); c.port1.onmessage = function () { c.port1.close(); f(); }; c.port2.postMessage(0); }
        (function one() {
            if (at === cases.length) { heard = null; return then(); }
            var list = cases[at].split(', '), deep = list[0] === 'deep', got = [];
            var want = list.filter(function (k) { return k !== 'deep' && k.indexOf('busy') !== 0; }).length;
            if (n === ROUNDS) { add(cases[at], counted(seen)); at++; n = 0; seen = {}; return one(); }
            n++;
            function body() { list.forEach(function (k) { if (k !== 'deep') all[k](); }); }
            fresh(function () {
                heard = function (word) {
                    got.push(word);
                    if (got.length !== want) return;
                    seen[got.join(', ')] = (seen[got.join(', ')] || 0) + 1;
                    heard = null;
                    G.setTimeout(one, 6);
                };
                if (deep) all['deep'](body); else body();
            });
        })();
    }
    // Two words, each way round.
    function both(a, list) { return list.reduce(function (r, b) { return r.concat(a + ', ' + b, b + ', ' + a); }, []); }
    var QUEUED = ['refusal', 'message', 'window message', 'file read'];
    var CASES = {
        // What the queue carries, against a timer of 0, and two of them.
        queue: function (doc, other) {
            return both('timer 0', QUEUED.concat(Object.keys(other || {})).filter(function (k) { return doc || k !== 'window message'; }))
                .concat(both('refusal', doc ? ['message', 'window message', 'file read'] : ['message', 'file read']), both('message', doc ? ['window message', 'file read'] : ['file read']),
                        ['refusal, refusal, refusal, timer 0', 'refusal, busy 6, timer 0', 'message, busy 6, timer 0', 'timer 0, busy 6, refusal', 'timer 0, busy 6, message']);
        },
        // Beside what is not a task of the queue's.
        beside: function (doc) {
            return both('refusal', doc ? ['microtask', 'promise', 'animation frame'] : ['microtask', 'promise'])
                .concat(both('message', doc ? ['microtask', 'promise', 'animation frame'] : ['microtask', 'promise']), doc ? both('timer 0', ['animation frame']) : []);
        },
        // Timers with a delay, and two timers.
        timers: function () {
            return ['timer 1, message', 'message, timer 1', 'timer 4, message', 'message, timer 4',
                    'timer 1, busy 1, message', 'timer 1, busy 2, message', 'timer 1, busy 6, message', 'timer 4, busy 2, message', 'timer 4, busy 6, message', 'timer 4, busy 10, message',
                    'timer 1, busy 6, refusal', 'timer 4, busy 10, refusal', 'timer 1, busy 6, timer 0', 'timer 4, busy 6, timer 0', 'timer 4, busy 6, timer 1', 'timer 1, busy 6, message, timer 0',
                    'timer 0, another timer 0', 'timer 1, another timer 1', 'timer 4, another timer 4', 'timer 0, timer 1', 'timer 1, timer 0', 'timer 4, timer 1', 'timer 4, timer 0',
                    'deep, timer 0, message', 'deep, message, timer 0', 'deep, timer 0, busy 2, message', 'deep, timer 0, busy 6, message', 'deep, timer 0, timer 1', 'deep, timer 0, timer 4', 'deep, timer 4, timer 0'];
        }
    };
    function pairs(G, kind, other, add, then) { run(G, other, CASES[kind](!!G.document, other), add, then); }
    // Something whose every hearing queues another, until a timer set
    // beside the first has run (and in a window a frame has been drawn), or
    // LONG have been heard.
    var LONG = 20000;
    function endless(G, add, then) {
        var todo = ['message', 'refusal'].concat(G.document ? ['window message'] : []);
        (function next() {
            var word = todo.shift(), n = 0, over = false, got = [];
            if (!word) return then();
            var all = words(G, null, function (w) { if (w === word && !over) { if (++n >= LONG) end('neither'); else all[word](); } });
            function end(what) { if (what !== 'neither') { got.push(what); if (got.length < (G.document ? 2 : 1)) return; } if (over) return; over = true; add(word + ' without end', got.sort().join(' and ') + ' ran before it ended'); G.setTimeout(next, 6); }
            all[word]();
            G.setTimeout(function () { end('the timer'); }, 0);
            if (G.document) G.requestAnimationFrame(function () { end('an animation frame'); });
        })();
    }
    return {ROUNDS: ROUNDS, counted: counted, pairs: pairs, endless: endless, busy: busy};
})();
