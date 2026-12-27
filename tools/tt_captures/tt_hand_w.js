// tt_hand_w.js: a dedicated worker's trustedTypes descriptor and listing,
// and which text importScripts reads, for tt_hand_realms.html.
function d(o, n) {
    var x = Object.getOwnPropertyDescriptor(o, n);
    if (!x) return 'absent';
    if ('value' in x) return 'data w=' + (x.writable ? 'y' : 'n') + ' e=' + (x.enumerable ? 'y' : 'n') + ' c=' + (x.configurable ? 'y' : 'n');
    return 'accessor get=' + (x.get ? JSON.stringify(x.get.name) : 'n') + ' set=' + (x.set ? JSON.stringify(x.set.name) : 'n') +
        ' e=' + (x.enumerable ? 'y' : 'n') + ' c=' + (x.configurable ? 'y' : 'n');
}
var r = [];
r.push('worker|descriptor|own of self||' + d(self, 'trustedTypes'));
r.push('worker|descriptor|own of WorkerGlobalScope.prototype||' + d(WorkerGlobalScope.prototype, 'trustedTypes'));
r.push('worker|descriptor|own of DedicatedWorkerGlobalScope.prototype||' + d(DedicatedWorkerGlobalScope.prototype, 'trustedTypes'));
r.push('worker|listing|Object.keys(self) has it||' + (Object.keys(self).indexOf('trustedTypes') >= 0));
var forin = false; for (var k in self) if (k === 'trustedTypes') forin = true;
r.push('worker|listing|for-in self has it||' + forin);
r.push('worker|listing|same object on every read||' + (self.trustedTypes === self.trustedTypes));
// The getter called on what is no worker's global.
var get = Object.getOwnPropertyDescriptor(WorkerGlobalScope.prototype, 'trustedTypes').get;
[['undefined', undefined], ['null', null], ['{}', {}], ['WorkerGlobalScope.prototype', WorkerGlobalScope.prototype]].forEach(function (c) {
    var line; try { line = get.call(c[1]) === self.trustedTypes; } catch (e) { line = 'throws ' + e.name + ': ' + e.message; }
    r.push('worker|descriptor|getter called on ' + c[0] + '||' + line);
});
// The kept text is no URL and what toString answers is one, so the refusal
// says which was read.
var u = trustedTypes.createPolicy('kept', {createScriptURL: function (s) { return s; }}).createScriptURL('http://[');
TrustedScriptURL.prototype.toString = function () { return 'data:text/javascript,1'; };
var line; try { importScripts(u); line = 'loaded'; } catch (e) { line = 'throws ' + e.name; }
r.push('worker|tostring|importScripts(value), its text no URL, with toString replaced||' + line);
postMessage(r);
