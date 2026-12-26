// tt_probe.js: the Trusted Types capture. Run in a
// window, a same-origin frame, a sandboxed frame and a dedicated worker
// (tt_page.html collects them), under the Content-Security-Policy the
// server's mode names (tt_serve.py). Rows: realm|section|name|key|value;
// tt_cap.sh prefixes the mode. Sections: shape (the interfaces, in mode
// "none" only), api (the factory and policies), types (attribute and
// property types), sink (each sink with a string and each trusted value,
// first with no default policy, then with one if the mode lets it be made),
// violation (each securitypolicyviolation event's fields), ran (which
// scripts a sink ran).
var TT = (function () {
    var G = (typeof self !== 'undefined') ? self : this;
    var isWin = typeof document !== 'undefined';
    var mode = G.__ttmode || String(G.location.pathname).split('/')[1] || '?';
    var realm = 'worker';
    var rows = [];
    function yn(b) { return b ? 'y' : 'n'; }
    function clip(s) { s = String(s); return s.length > 160 ? s.slice(0, 160) + '...' : s; }
    function str(v) {
        try {
            if (v === null) return 'null';
            var t = typeof v;
            if (t === 'function') return 'function name="' + v.name + '" length=' + v.length;
            if (t === 'object') return Object.prototype.toString.call(v) + ' "' + clip(String(v)) + '"';
            if (t === 'symbol') return 'symbol';
            return t + ' ' + clip(v);
        } catch (e) { return 'threw ' + e.name; }
    }
    function desc(o, k) {
        var d;
        try { d = Object.getOwnPropertyDescriptor(o, k); } catch (e) { return 'threw ' + e.name; }
        if (!d) return 'absent';
        if ('value' in d) {
            var v = d.value, s = 'data w=' + yn(d.writable) + ' e=' + yn(d.enumerable) + ' c=' + yn(d.configurable);
            if (typeof v === 'function') return s + ' fn name="' + v.name + '" length=' + v.length;
            return s + ' ' + str(v);
        }
        return 'accessor get=' + (d.get ? '"' + d.get.name + '"' : 'n') + ' set=' + (d.set ? '"' + d.set.name + '"' : 'n') +
               ' e=' + yn(d.enumerable) + ' c=' + yn(d.configurable);
    }
    function keyName(k) { return typeof k === 'symbol' ? '@@' + String(k).slice(14, -1) : k; }
    function row(section, name, key, value) { rows.push([realm, section, name, key, String(value).replace(/[\n|]/g, ' ')].join('|')); }
    function ev(section, name, f) {
        try { row(section, name, '', str(f())); }
        catch (e) { row(section, name, '', 'throws ' + e.name + ': ' + e.message); }
    }
    function shapes() {
        var names = Object.getOwnPropertyNames(G).filter(function (n) {
            return /^(Trusted|SecurityPolicyViolationEvent$|trustedTypes$)/.test(n);
        }).sort();
        row('shape', 'list', '', names.join(','));
        names.forEach(function (name) {
            row('shape', name, 'own', desc(G, name));
            var C = G[name];
            if (typeof C !== 'function') {
                if (C && typeof C === 'object') {
                    row('shape', name, 'tag', Object.prototype.toString.call(C));
                    row('shape', name, 'proto', Object.getPrototypeOf(C) && Object.getPrototypeOf(C).constructor.name);
                }
                return;
            }
            row('shape', name, 'name-length', 'name="' + C.name + '" length=' + C.length);
            try { new C(); row('shape', name, 'new', 'made'); } catch (e) { row('shape', name, 'new', 'throws ' + e.name + ': ' + e.message); }
            try { C(); row('shape', name, 'call', 'returned'); } catch (e) { row('shape', name, 'call', 'throws ' + e.name); }
            var parent = Object.getPrototypeOf(C);
            row('shape', name, 'parent', parent === Function.prototype ? 'Function.prototype' : str(parent));
            Reflect.ownKeys(C).forEach(function (k) {
                if (k === 'prototype' || k === 'name' || k === 'length') return;
                row('shape', name, 'static ' + keyName(k), desc(C, k));
            });
            var P = C.prototype;
            if (!P) return;
            var pp = Object.getPrototypeOf(P);
            row('shape', name, 'proto (parent)', pp === Object.prototype ? 'Object.prototype' : (pp && pp.constructor ? pp.constructor.name : str(pp)));
            Reflect.ownKeys(P).forEach(function (k) { row('shape', name, 'proto ' + keyName(k), desc(P, k)); });
        });
        if (isWin) ['onsecuritypolicyviolation'].forEach(function (k) {
            row('shape', 'Window', k, desc(Window.prototype, k) + ' / document ' + desc(Document.prototype, k) +
                ' / element ' + desc(HTMLElement.prototype, k));
        });
    }
    var tt = G.trustedTypes;
    var heard = [];
    function listen() {
        var target = isWin ? document : G;
        target.addEventListener('securitypolicyviolation', function (e) {
            var f = ['violatedDirective', 'effectiveDirective', 'blockedURI', 'sample', 'disposition', 'statusCode',
                     'lineNumber', 'columnNumber'].map(function (k) { return k + '=' + clip(e[k]); });
            f.push('sourceFile=' + String(e.sourceFile).replace(/^[a-z]+:\/\/[^/]+/, '<origin>'));
            f.push('documentURI=' + String(e.documentURI).replace(/^[a-z]+:\/\/[^/]+/, '<origin>'));
            f.push('originalPolicy=' + e.originalPolicy);
            f.push('class=' + e.constructor.name + ' bubbles=' + e.bubbles + ' composed=' + e.composed + ' cancelable=' + e.cancelable +
                   ' trusted=' + e.isTrusted + ' target=' + (e.target === G ? 'global' : e.target && e.target.nodeName));
            heard.push(f.join(' ; '));
        });
    }
    // The factory and policies.
    var one = null, dflt = null, calls = [];
    function api() {
        ev('api', 'typeof trustedTypes', function () { return typeof tt; });
        if (!tt) return;
        ev('api', 'trustedTypes === trustedTypes', function () { return G.trustedTypes === tt; });
        ev('api', 'trustedTypes', function () { return tt; });
        ev('api', 'emptyHTML', function () { return tt.emptyHTML; });
        ev('api', 'emptyHTML same', function () { return tt.emptyHTML === tt.emptyHTML; });
        ev('api', 'emptyScript', function () { return tt.emptyScript; });
        ev('api', 'defaultPolicy before', function () { return tt.defaultPolicy; });
        ev('api', 'onbeforecreatepolicy in', function () { return 'onbeforecreatepolicy' in tt; });
        if ('onbeforecreatepolicy' in tt) tt.addEventListener('beforecreatepolicy', function (e) {
            row('api', 'beforecreatepolicy heard', '', e.constructor.name + ' policyName=' + e.policyName + ' cancelable=' + e.cancelable);
        });
        var reads = [];
        var opts = {};
        ['createHTML', 'createScript', 'createScriptURL'].forEach(function (k) {
            Object.defineProperty(opts, k, {get: function () {
                reads.push(k);
                return function (s) {
                    calls.push('one.' + k + ' args=' + arguments.length + ' this=' + (this === opts ? 'options' : this === G ? 'global' : typeof this));
                    return s;
                };
            }});
        });
        try {
            one = tt.createPolicy('one', opts);
            row('api', 'createPolicy(one, all three)', '', str(one) + ' name=' + one.name + ' reads=' + reads.join(','));
        } catch (e) { row('api', 'createPolicy(one, all three)', '', 'throws ' + e.name + ': ' + e.message); }
        if (one) {
            ev('api', 'policy own keys', function () { return Reflect.ownKeys(one).join(',') || '(none)'; });
            ev('api', 'policy frozen', function () { return Object.isFrozen(one); });
            ev('api', 'policy proto', function () { return Object.getPrototypeOf(one) === TrustedTypePolicy.prototype; });
            var h = one.createHTML('<b>x</b>', 7, 8);
            ev('api', 'createHTML extra args', function () { return calls[calls.length - 1]; });
            ev('api', 'TrustedHTML value', function () { return h; });
            ev('api', 'TrustedHTML toString', function () { return h.toString(); });
            ev('api', 'TrustedHTML toJSON', function () { return h.toJSON(); });
            ev('api', 'TrustedHTML JSON.stringify', function () { return JSON.stringify({h: h}); });
            ev('api', 'TrustedHTML String()', function () { return String(h); });
            ev('api', 'TrustedHTML +', function () { return h + '!'; });
            ev('api', 'TrustedHTML own keys', function () { return Reflect.ownKeys(h).join(',') || '(none)'; });
            ev('api', 'TrustedHTML frozen', function () { return Object.isFrozen(h); });
            ev('api', 'same input, same object', function () { return one.createHTML('a') === one.createHTML('a'); });
            ev('api', 'isHTML(trusted)', function () { return tt.isHTML(h); });
            ev('api', 'isHTML(string)', function () { return tt.isHTML('<b>x</b>'); });
            ev('api', 'isHTML(fake)', function () { return tt.isHTML(Object.create(TrustedHTML.prototype)); });
            ev('api', 'isScript(html)', function () { return tt.isScript(h); });
            ev('api', 'isScript(script)', function () { return tt.isScript(one.createScript('1')); });
            ev('api', 'isScriptURL(url)', function () { return tt.isScriptURL(one.createScriptURL('a.js')); });
            ev('api', 'isHTML(emptyHTML)', function () { return tt.isHTML(tt.emptyHTML); });
            ev('api', 'fake toString', function () { return TrustedHTML.prototype.toString.call({}); });
            ev('api', 'createScript value', function () { return one.createScript('1+1'); });
            ev('api', 'createScriptURL value', function () { return one.createScriptURL('a.js'); });
            ev('api', 'createScriptURL relative', function () { return String(one.createScriptURL('a b.js')); });
            ev('api', 'createHTML(no arg)', function () { return one.createHTML(); });
            ev('api', 'createHTML(5)', function () { return one.createHTML(5); });
            ev('api', 'createHTML(obj)', function () { return one.createHTML({toString: function () { return 'T'; }}); });
            ev('api', 'calls so far', function () { return calls.join(' ; '); });
        }
        // Does a createPolicy that throws while reading its options keep
        // the name? (Under a trusted-types list a name taken twice throws.)
        try { tt.createPolicy('two', {get createHTML() { throw new RangeError('options'); }}); row('api', 'createPolicy(two, throwing options)', '', 'made'); }
        catch (e) { row('api', 'createPolicy(two, throwing options)', '', 'throws ' + e.name + ': ' + e.message); }
        var names = [['one again', 'one'], ['two', 'two'], ['three', 'three'], ['empty name', ''], ['space name', 'a b'],
                     ['star name', '*'], ['quoted none', "'none'"], ['long name', new Array(200).join('n')]];
        names.forEach(function (p) {
            try { var q = tt.createPolicy(p[1], {}); row('api', 'createPolicy(' + p[0] + ')', '', 'made name=' + clip(q.name)); }
            catch (e) { row('api', 'createPolicy(' + p[0] + ')', '', 'throws ' + e.name + ': ' + e.message); }
        });
        ev('api', 'createPolicy() no name', function () { return tt.createPolicy(); });
        ev('api', 'createPolicy(x) no options', function () { var q = tt.createPolicy('x'); return q.name + ' html=' + (function () { try { return q.createHTML('a'); } catch (e) { return 'throws ' + e.name + ': ' + e.message; } })(); });
        ev('api', 'createPolicy(y, {createHTML: 5})', function () { return tt.createPolicy('y', {createHTML: 5}); });
        try {
            var r = tt.createPolicy('r', {createHTML: function () { return null; }, createScript: function () { return undefined; },
                                           createScriptURL: function () { throw new RangeError('mine'); }});
            ev('api', 'createHTML returning null', function () { return r.createHTML('a'); });
            ev('api', 'createScript returning undefined', function () { return r.createScript('a'); });
            ev('api', 'createScriptURL throwing', function () { return r.createScriptURL('a'); });
            ev('api', 'createScript absent option', function () { return tt.createPolicy('s', {createHTML: function (s) { return s; }}).createScript('a'); });
        } catch (e) { row('api', 'createPolicy(r)', '', 'throws ' + e.name + ': ' + e.message); }
        ev('api', 'getTypeMapping', function () { return JSON.stringify(tt.getTypeMapping()); });
        ev('api', 'getTypeMapping(svg ns)', function () { return JSON.stringify(tt.getTypeMapping('http://www.w3.org/2000/svg')); });
        ev('api', 'getTypeMapping same object', function () { return tt.getTypeMapping() === tt.getTypeMapping(); });
        if (one) {
            ev('api', 'createParserOptions()', function () { return one.createParserOptions(); });
            ev('api', 'createParserOptions({})', function () { var o = one.createParserOptions({}); return str(o) + ' keys=' + Reflect.ownKeys(o).join(','); });
            ev('api', 'createParserOptions length', function () { return one.createParserOptions.length; });
        }
        ev('api', 'getAttributeType()', function () { return tt.getAttributeType(); });
        ev('api', 'getPropertyType()', function () { return tt.getPropertyType(); });
    }
    function makeDefault() {
        if (!tt) return;
        try {
            dflt = tt.createPolicy('default', {
                createHTML: function (s, type, sink) { calls.push('default.createHTML type=' + type + ' sink=' + sink + ' args=' + arguments.length); return s + '<i>D</i>'; },
                createScript: function (s, type, sink) { calls.push('default.createScript type=' + type + ' sink=' + sink); return /MOD/.test(s) ? s + ";self.__ran=(self.__ran||'')+'M,'" : s; },
                createScriptURL: function (s, type, sink) { calls.push('default.createScriptURL type=' + type + ' sink=' + sink); return s; }
            });
            row('api', 'createPolicy(default)', '', 'made name=' + dflt.name);
        } catch (e) { row('api', 'createPolicy(default)', '', 'throws ' + e.name + ': ' + e.message); }
        ev('api', 'defaultPolicy after', function () { return tt.defaultPolicy === dflt && dflt !== null ? 'the default' : str(tt.defaultPolicy); });
        ev('api', 'createPolicy(default) again', function () { return tt.createPolicy('default', {}); });
    }
    function types() {
        if (!tt) return;
        var A = [['script', 'src'], ['script', 'href'], ['script', 'text'], ['iframe', 'srcdoc'], ['iframe', 'src'], ['embed', 'src'],
                 ['object', 'data'], ['object', 'codebase'], ['div', 'onclick'], ['div', 'onerror'], ['div', 'ONCLICK'], ['a', 'href'],
                 ['base', 'href'], ['link', 'href'], ['form', 'action'], ['div', 'innerHTML'], ['SCRIPT', 'SRC'], ['frame', 'src']];
        A.forEach(function (a) { ev('types', 'attr ' + a[0] + ' ' + a[1], function () { return tt.getAttributeType(a[0], a[1]); }); });
        ev('types', 'attr svg script href (svg ns)', function () { return tt.getAttributeType('script', 'href', 'http://www.w3.org/2000/svg'); });
        ev('types', 'attr svg script xlink:href', function () { return tt.getAttributeType('script', 'href', 'http://www.w3.org/2000/svg', 'http://www.w3.org/1999/xlink'); });
        ev('types', 'attr div onclick (svg ns)', function () { return tt.getAttributeType('div', 'onclick', 'http://www.w3.org/2000/svg'); });
        ev('types', 'attr div onclick (null ns)', function () { return tt.getAttributeType('div', 'onclick', null); });
        ev('types', 'attr div onclick (other ns)', function () { return tt.getAttributeType('div', 'onclick', 'urn:x'); });
        var P = [['script', 'src'], ['script', 'text'], ['script', 'textContent'], ['script', 'innerText'], ['script', 'innerHTML'],
                 ['div', 'innerHTML'], ['div', 'outerHTML'], ['div', 'textContent'], ['iframe', 'srcdoc'], ['iframe', 'src'],
                 ['embed', 'src'], ['object', 'data'], ['object', 'codebase'], ['div', 'onclick'], ['SCRIPT', 'src'], ['script', 'SRC']];
        P.forEach(function (p) { ev('types', 'prop ' + p[0] + ' ' + p[1], function () { return tt.getPropertyType(p[0], p[1]); }); });
    }
    // The sinks. Each `run(v, tag)` does one thing with v and returns what
    // it changed; `kind` is the value the sink wants.
    var seq = 0;
    function code(tag) { return "self.__ran=(self.__ran||'')+'" + tag + ",'"; }
    function frameDoc() {
        var f = document.createElement('iframe');
        document.body.appendChild(f);
        return f;
    }
    var SINKS = [];
    function sink(name, kind, run, where) { SINKS.push({name: name, kind: kind, run: run, where: where || 'window'}); }
    sink('Element.innerHTML', 'html', function (v) { var d = document.createElement('div'); d.innerHTML = v; return d.innerHTML; });
    sink('Element.outerHTML', 'html', function (v) { var d = document.createElement('div'); var s = d.appendChild(document.createElement('span')); s.outerHTML = v; return d.innerHTML; });
    sink('Element.insertAdjacentHTML', 'html', function (v) { var d = document.createElement('div'); d.insertAdjacentHTML('beforeend', v); return d.innerHTML; });
    sink('ShadowRoot.innerHTML', 'html', function (v) { var d = document.createElement('div'); var r = d.attachShadow({mode: 'open'}); r.innerHTML = v; return r.innerHTML; });
    sink('Element.setHTMLUnsafe', 'html', function (v) { var d = document.createElement('div'); d.setHTMLUnsafe(v); return d.innerHTML; });
    sink('ShadowRoot.setHTMLUnsafe', 'html', function (v) { var d = document.createElement('div'); var r = d.attachShadow({mode: 'open'}); r.setHTMLUnsafe(v); return r.innerHTML; });
    sink('Document.parseHTMLUnsafe', 'html', function (v) { return Document.parseHTMLUnsafe(v).body.innerHTML; });
    sink('DOMParser.parseFromString', 'html', function (v) { return new DOMParser().parseFromString(v, 'text/html').body.innerHTML; });
    sink('Range.createContextualFragment', 'html', function (v) { var r = document.createRange(); r.selectNode(document.body); var f = r.createContextualFragment(v); return f.childNodes.length + ' nodes'; });
    sink('document.write (a frame)', 'html', function (v) { var f = frameDoc(); var d = f.contentDocument; d.open(); d.write(v); d.close(); var r = d.body ? d.body.innerHTML : '(no body)'; f.remove(); return r; });
    sink('document.writeln (a frame)', 'html', function (v) { var f = frameDoc(); var d = f.contentDocument; d.open(); d.writeln(v); d.close(); var r = d.body ? d.body.innerHTML : '(no body)'; f.remove(); return r; });
    sink('document.write (own doc, made)', 'html', function (v) { var d = document.implementation.createHTMLDocument(''); d.open(); d.write(v); d.close(); return d.body ? d.body.innerHTML : '(no body)'; });
    sink('execCommand insertHTML', 'html', function (v) {
        var d = document.body.appendChild(document.createElement('div'));
        d.contentEditable = 'true'; d.focus();
        var s = getSelection(); s.selectAllChildren(d);
        var ok = document.execCommand('insertHTML', false, v);
        var r = 'returned ' + ok + ' ' + d.innerHTML; d.remove(); return r;
    });
    sink('iframe.srcdoc', 'html', function (v) { var f = document.createElement('iframe'); f.srcdoc = v; return f.getAttribute('srcdoc'); });
    sink('iframe setAttribute srcdoc', 'html', function (v) { var f = document.createElement('iframe'); f.setAttribute('srcdoc', v); return f.getAttribute('srcdoc'); });
    sink('script.text', 'script', function (v) { var s = document.createElement('script'); s.text = v; document.head.appendChild(s); s.remove(); return s.text; });
    sink('script.textContent', 'script', function (v) { var s = document.createElement('script'); s.textContent = v; document.head.appendChild(s); s.remove(); return s.textContent; });
    sink('script.innerText', 'script', function (v) { var s = document.createElement('script'); s.innerText = v; document.head.appendChild(s); s.remove(); return s.text; });
    sink('script child text, then inserted', 'script', function (v) { var s = document.createElement('script'); s.appendChild(document.createTextNode(String(v))); document.head.appendChild(s); s.remove(); return s.text; });
    sink('script.src', 'url', function (v) { var s = document.createElement('script'); s.src = v; return s.getAttribute('src'); });
    sink('script setAttribute src', 'url', function (v) { var s = document.createElement('script'); s.setAttribute('src', v); return s.getAttribute('src'); });
    sink('svg script setAttributeNS xlink:href', 'url', function (v) { var s = document.createElementNS('http://www.w3.org/2000/svg', 'script'); s.setAttributeNS('http://www.w3.org/1999/xlink', 'xlink:href', v); return s.getAttributeNS('http://www.w3.org/1999/xlink', 'href'); });
    sink('svg script setAttribute href', 'url', function (v) { var s = document.createElementNS('http://www.w3.org/2000/svg', 'script'); s.setAttribute('href', v); return s.getAttribute('href'); });
    sink('embed.src', 'url', function (v) { var e = document.createElement('embed'); e.src = v; return e.getAttribute('src'); });
    sink('object.data', 'url', function (v) { var e = document.createElement('object'); e.data = v; return e.getAttribute('data'); });
    sink('div setAttribute onclick', 'script', function (v) { var d = document.createElement('div'); d.setAttribute('onclick', v); return d.getAttribute('onclick'); });
    sink('div setAttributeNS onclick', 'script', function (v) { var d = document.createElement('div'); d.setAttributeNS(null, 'onclick', v); return d.getAttribute('onclick'); });
    sink('div attr node onclick', 'script', function (v) { var d = document.createElement('div'); var a = document.createAttribute('onclick'); a.value = v; d.setAttributeNode(a); return d.getAttribute('onclick'); });
    sink('div onclick attr value change', 'script', function (v) { var d = document.createElement('div'); d.setAttribute('onclick', one ? one.createScript('') : ''); d.getAttributeNode('onclick').value = v; return d.getAttribute('onclick'); });
    sink('div.textContent (control)', 'html', function (v) { var d = document.createElement('div'); d.textContent = v; return d.textContent; });
    sink('iframe.src javascript:', 'script', function (v) {
        var f = document.createElement('iframe'); f.src = 'javascript:' + String(v).replace(/self\./g, 'parent.'); document.body.appendChild(f);
        setTimeout(function () { f.remove(); }, 800); return 'navigating';
    });
    sink('eval', 'script', function (v) { return eval(v); }, 'any');
    sink('indirect eval', 'script', function (v) { return (0, eval)(v); }, 'any');
    sink('Function', 'script', function (v) { return typeof new Function(v); }, 'any');
    sink('setTimeout(string)', 'script', function (v) { return typeof setTimeout(v, 0); }, 'any');
    sink('setInterval(string)', 'script', function (v) { var id = setInterval(v, 1); setTimeout(function () { clearInterval(id); }, 30); return typeof id; }, 'any');
    sink('new Worker', 'url', function (v) { var w = new Worker(v); w.terminate(); return 'made'; }, 'any');
    sink('importScripts', 'url', function (v) { importScripts(v); return 'loaded'; }, 'worker');
    var values = [];
    function sample(kind, tag) {
        if (kind === 'html') return '<b>' + tag + '</b>';
        if (kind === 'script') return code(tag);
        return 'tt_noop.js?' + tag;
    }
    function sinks(phase) {
        SINKS.forEach(function (s) {
            if (s.where === 'window' && !isWin) return;
            if (s.where === 'worker' && isWin) return;
            ['string', 'TrustedHTML', 'TrustedScript', 'TrustedScriptURL'].forEach(function (vk) {
                if (vk !== 'string' && !one) return;
                if (phase === 'default' && vk !== 'string') return;
                var tag = phase.charAt(0) + (++seq);
                var raw = sample(s.kind, tag), v = raw;
                try {
                    if (vk === 'TrustedHTML') v = one.createHTML(raw);
                    if (vk === 'TrustedScript') v = one.createScript(raw);
                    if (vk === 'TrustedScriptURL') v = one.createScriptURL(raw);
                } catch (e) { row('sink', s.name, phase + ' ' + vk, 'value refused ' + e.name); return; }
                var before = calls.length;
                try { row('sink', s.name, phase + ' ' + vk + ' ' + tag, 'ok ' + clip(str(s.run(v, tag)))); }
                catch (e) { row('sink', s.name, phase + ' ' + vk + ' ' + tag, 'throws ' + e.name + ': ' + clip(e.message)); }
                if (calls.length > before) row('sink', s.name, phase + ' ' + vk + ' ' + tag + ' policy calls', calls.slice(before).join(' ; '));
            });
        });
    }
    return {
        run: function (name, cb) {
            realm = name;
            row('meta', 'mode', '', mode);
            row('meta', 'isSecureContext', '', G.isSecureContext);
            listen();
            if (mode === 'none') try { shapes(); } catch (e) { row('error', 'shapes', '', e.name + ': ' + e.message); }
            try { api(); } catch (e) { row('error', 'api', '', e.name + ': ' + e.message); }
            try { types(); } catch (e) { row('error', 'types', '', e.name + ': ' + e.message); }
            try { sinks('plain'); } catch (e) { row('error', 'sinks plain', '', e.name + ': ' + e.message); }
            try { makeDefault(); } catch (e) { row('error', 'default', '', e.name + ': ' + e.message); }
            if (dflt) try { sinks('default'); } catch (e) { row('error', 'sinks default', '', e.name + ': ' + e.message); }
            if (dflt) {
                // A default policy that CHANGES the script it is given.
                var mods = [['eval', function (c) { return eval(c); }], ['Function', function (c) { return typeof new Function(c); }],
                            ['setTimeout(string)', function (c) { return typeof setTimeout(c, 0); }]];
                if (isWin) mods.push(['script.text', function (c) { var e = document.createElement('script'); e.text = c; document.head.appendChild(e); e.remove(); return e.text; }]);
                mods.forEach(function (m) {
                    var tag = 'm' + (++seq), c = code(tag) + '//MOD', before = calls.length;
                    try { row('modify', m[0], tag, 'ok ' + clip(str(m[1](c)))); } catch (e) { row('modify', m[0], tag, 'throws ' + e.name + ': ' + clip(e.message)); }
                    row('modify', m[0], tag + ' policy calls', calls.slice(before).join(' ; '));
                });
            }
            setTimeout(function () {
                row('ran', 'scripts that ran', '', (G.__ran || '(none)'));
                heard.forEach(function (h, i) { row('violation', String(i), '', h); });
                row('violation', 'count', '', heard.length);
                cb(rows);
            }, 1500);
        }
    };
})();
if (typeof document === 'undefined') {
    TT.run('worker', function (rows) { postMessage(rows); });
}
