// tt_hand_enforce_w.js: tt_hand_enforce.html's worker steps. Its first line
// needs a value of its own, since importScripts is itself a sink.
var P = trustedTypes.createPolicy('hand', {createHTML: function (s) { return s; }, createScript: function (s) { return s; }, createScriptURL: function (s) { return s; }});
importScripts(P.createScriptURL('tt_hand_steps.js'));
(function () {
    var S = TTS, D = S.D, U = function (s) { return P.createScriptURL(s); };
    S.hear(self);
    var twice = [];
    function both(section, name, f) { twice.push([section, name, f]); }
    both('load', 'importScripts(string)', function () { importScripts('tt_hand_mark.js'); return 'loaded'; });
    both('load', 'importScripts(trusted, string)', function () { importScripts(U('tt_hand_mark.js'), 'tt_hand_mark.js'); return 'loaded'; });
    both('load', 'importScripts(two strings)', function () { importScripts('tt_hand_mark.js?a', 'tt_hand_mark.js?b'); return 'loaded'; });
    both('load', 'importScripts()', function () { importScripts(); return 'loaded'; });
    both('load', 'importScripts(string, unparseable)', function () { importScripts('tt_hand_mark.js', 'http://['); return 'loaded'; });
    both('load', 'new Worker(string)', function () { new Worker('tt_noop.js').terminate(); return 'made'; });
    both('compile', 'setTimeout(string)', function () { return typeof setTimeout('self.__ran+="t,"', 0); });
    both('compile', 'setInterval(string)', function () { var i = setInterval('self.__ran+="i,"', 1); setTimeout(function () { clearInterval(i); }, 6); return typeof i; });
    both('compile', 'eval(string)', function () { return eval('1+1'); });
    both('compile', 'Function(string)', function () { return typeof Function('1'); });
    both('names', 'onsecuritypolicyviolation in self', function () { return 'onsecuritypolicyviolation' in self; });
    twice.forEach(function (t) { S.step(t[0], t[1], t[2]); });
    S.step('policy', 'createPolicy default', function () { return trustedTypes.createPolicy('default', S.options()).name; });
    twice.forEach(function (t) { S.step(t[0], t[1] + ' (default)', t[2]); });
    ['throw', 'null', 'number', 'change'].forEach(function (how) {
        function a(name, f) { S.step('answer', how + ': ' + name, function () { D.how = how; try { return f(); } finally { setTimeout(function () { D.how = 'same'; }, 8); } }); }
        a('importScripts', function () { importScripts('tt_hand_mark.js?q'); return 'loaded'; });
        a('setTimeout', function () { return typeof setTimeout('1', 0); });
        a('eval', function () { return eval('1'); });
    });
    S.go('worker', function (rows) { postMessage(rows); });
})();
