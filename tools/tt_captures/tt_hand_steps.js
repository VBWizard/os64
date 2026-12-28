// tt_hand_steps.js: the enforcement hand pages' step runner, in a window or a
// worker. Steps run one after another, each given two tasks to settle, so an
// event queued by one step is not counted with the next. A row is
// realm|section|name|key|value (tt_table.py's shape), where key is one of
//   result  what the step's function answered or threw
//   calls   every call of the default policy the step made, in order
//   events  the violation events it raised: when each was heard (sync, micro
//           or task), its disposition, directive, blockedURI and sample
//   ran     the marks its scripts left (self.__ran)
// Rows with nothing to say (no calls, no events, nothing ran) are left out.
var TTS = (function () {
    var G = self, rows = [], steps = [], realm = 'window';
    var calls = [], heard = [], phase = 'task';
    // How long a step has, in ms, for what it started to come: by section.
    var WAITS = {load: 400, jsurl: 400, inherit: 400, meta: 400, during: 400, kept: 400, sinks: 400, scripts: 400,
                 attributes: 400, addresses: 1000, parsed: 1000, what: 120, compare: 120, door: 120,
                 markup: 400, write: 400, text: 400, attribute: 400, code: 400,
                 said: 400, names: 400, gone: 400, first: 400,
                 frame: 400, after: 400, inside: 400, worker: 400};
    G.__ran = '';
    function clip(s) { s = String(s); return s.length > 300 ? s.slice(0, 300) + '...(' + s.length + ')' : s; }
    function text(s) { return clip(s).replace(/\\/g, '\\\\').replace(/\n/g, '\\n').replace(/\|/g, '\\p').replace(/\r/g, '\\r').replace(/\0/g, '\\0'); }
    function str(v) {
        if (v === null) return 'null';
        var t = typeof v;
        if (t === 'function') return 'function';
        if (t === 'object') return Object.prototype.toString.call(v) + ' ' + clip(v);
        return t + ' ' + clip(String(v));
    }
    function row(section, name, key, value) { rows.push([realm, section, name, key, text(value)].join('|')); }
    function hear(target, tag) {
        target.addEventListener('securitypolicyviolation', function (e) {
            heard.push((tag ? tag + ' ' : '') + phase + ' ' + e.disposition + ' ' + e.effectiveDirective + ' ' + e.blockedURI + ' sample=' + e.sample +
                       ' target=' + (e.target === G ? 'global' : e.target && e.target.nodeName));
        });
    }
    // One default policy, whose answer each step chooses: D.how. A changed
    // script ends in void 0, so a javascript: URL of it leaves its page.
    var D = {how: 'same'};
    function answer(kind) {
        return function (s, type, sink) {
            calls.push(kind + '(' + clip(s) + ', ' + type + ', ' + sink + (arguments.length > 3 ? ', +' + (arguments.length - 3) : '') + ')');
            switch (D.how) {
            case 'same': return s;
            case 'throw': throw new RangeError('mine');
            case 'null': return null;
            case 'undefined': return undefined;
            case 'number': return 7;
            case 'empty': return '';
            case 'object': return {toString: function () { calls.push('answer.toString'); return s; }};
            case 'badobject': return {toString: function () { throw new RangeError('toString'); }};
            case 'change': return kind === 'html' ? s + '<i>C</i>' : kind === 'script' ? s + ";self.__ran+='C,';void 0" : s + '&changed';
            }
        };
    }
    function options() { return {createHTML: answer('html'), createScript: answer('script'), createScriptURL: answer('url')}; }
    function step(section, name, f) { steps.push([section, name, f]); }
    function go(name, done) {
        realm = name;
        var i = 0;
        function next() {
            if (i >= steps.length) { done(rows); return; }
            var s = steps[i++], r;
            calls = []; heard = []; G.__ran = '';
            phase = 'sync';
            try { r = s[2](); r = 'ok ' + str(r); } catch (e) { r = 'throws ' + e.name + ': ' + e.message + (e instanceof Error ? '' : ' (another realm)'); }
            var nCalls = calls.length;
            phase = 'micro';
            Promise.resolve().then(function () {}).then(function () {
                phase = 'task';
                setTimeout(function () { setTimeout(function () {
                    row(s[0], s[1], 'result', r);
                    if (calls.length) row(s[0], s[1], 'calls', calls.map(function (c, k) { return (k < nCalls ? '' : 'later ') + c; }).join(' ; '));
                    if (heard.length) row(s[0], s[1], 'events', heard.join(' ; '));
                    if (G.__ran) row(s[0], s[1], 'ran', G.__ran);
                    next();
                }, WAITS[s[0]] || 15); }, 0);
            });
        }
        next();
    }
    return {step: step, go: go, hear: hear, D: D, options: options, row: row, rows: rows, str: str, log: function (s) { calls.push(s); }};
})();
