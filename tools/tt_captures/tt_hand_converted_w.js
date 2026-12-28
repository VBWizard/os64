// tt_hand_converted.html's worker, its policy its own response's: the order
// importScripts converts its arguments and asks about them in.
var log = [];
trustedTypes.createPolicy('default', {createScriptURL: function (s) { log.push('url(' + s + ')'); return s; }});
function conv(s) { return {toString: function () { log.push('converted ' + s); return s; }}; }
try { importScripts(conv('tt_noop.js'), conv('tt_noop.js?2')); log.push('loaded'); } catch (e) { log.push(e.name); }
postMessage(log.join(' ; '));
