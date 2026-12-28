// tt_hand_during_w.js: tt_hand_during.html's worker, closed by its own
// default policy inside the sink its query names.
var closed = false;
trustedTypes.createPolicy('default', {
    createScript: function (s) { postMessage('script(' + s + ')'); self.close(); closed = true; return s; },
    createScriptURL: function (s) { postMessage('url(' + s + ')'); self.close(); closed = true; return s; }
});
self.addEventListener('securitypolicyviolation', function (e) { postMessage('heard ' + e.sample); });
(function (what) {
    var r;
    try {
        if (what === 'importScripts') { importScripts('tt_hand_mark.js'); r = 'loaded'; }
        if (what === 'setTimeout') r = typeof setTimeout('postMessage("the timer ran")', 0);
        if (what === 'eval') r = eval('1+1');
    } catch (e) { r = 'throws ' + e.name + ': ' + e.message; }
    postMessage('after: ' + r + ' closed=' + closed);
    setTimeout(function () { postMessage('a later task ran'); }, 0);
})(location.search.slice(1));
