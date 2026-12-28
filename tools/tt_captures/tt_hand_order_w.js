// tt_hand_order_w.js: tt_hand_order.html's worker. Its page asks for a
// section's rows, or for one message back.
importScripts(trustedTypes.createPolicy('w', {createScriptURL: function (s) { return s; }}).createScriptURL('tt_hand_order.js'));
onmessage = function (e) {
    if (e.data === 'say') return postMessage('said');
    function add(label, said) { postMessage([label, said]); }
    function done() { postMessage('done'); }
    if (e.data === 'endless') ORDER.endless(self, add, done);
    else ORDER.pairs(self, e.data, null, add, done);
};
