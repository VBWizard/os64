// tt_hand_enforce.js: the window's steps of tt_hand_enforce.html (see README).
(function () {
    var S = TTS, D = S.D, tt = self.trustedTypes, mode = location.pathname.split('/')[1];
    S.hear(document);
    var P = tt.createPolicy('hand', {createHTML: function (s) { return s; }, createScript: function (s) { return s; }, createScriptURL: function (s) { return s; }});
    var H = function (s) { return P.createHTML(s); }, C = function (s) { return P.createScript(s); }, U = function (s) { return P.createScriptURL(s); };
    var SVG = 'http://www.w3.org/2000/svg', ML = 'http://www.w3.org/1998/Math/MathML', XL = 'http://www.w3.org/1999/xlink';
    function el(n) { return document.createElement(n); }
    function code(t) { return "self.__ran+='" + t + ",'"; }
    function frame(src) { var f = el('iframe'); if (src) f.src = src; document.body.appendChild(f); return f; }
    function script(build) { var s = el('script'); build(s); document.body.appendChild(s); var t = s.text; s.remove(); return t; }
    function rec(name, v) { return {toString: function () { S.log(name + '.toString'); if (v instanceof Error) throw v; return v; }}; }

    S.step('names', 'HTML methods', function () {
        return [Element, ShadowRoot, Document, Range, DOMParser].map(function (I) {
            return I.name + ':' + Object.getOwnPropertyNames(I.prototype).concat(Object.getOwnPropertyNames(I)).filter(function (n) { return /HTML|^write|Fragment$|^parse/.test(n); }).sort().join(',');
        }).join(' ');
    });

    // Every step below runs with no default policy, then again with one.
    function both(section, name, f) { twice.push([section, name, f]); }
    var twice = [];
    // Which methods are sinks.
    ['append', 'prepend', 'replaceChildren'].forEach(function (m) {
        both('method', 'div.' + m + '(string)', function () { var d = el('div'); d[m]('<b>x</b>'); return d.innerHTML; });
        both('method', 'script.' + m + '(string)', function () { return script(function (s) { s[m](code('m-' + m)); }); });
    });
    ['before', 'after', 'replaceWith'].forEach(function (m) {
        both('method', 'child of script.' + m + '(string)', function () { return script(function (s) { s.appendChild(document.createComment('c')); s.firstChild[m](code('m-' + m)); }); });
    });
    both('method', 'script.insertAdjacentText', function () { return script(function (s) { s.insertAdjacentText('beforeend', code('iat')); }); });
    ['appendHTML', 'prependHTML', 'beforeHTML', 'afterHTML', 'replaceWithHTML', 'setHTML',
     'appendHTMLUnsafe', 'prependHTMLUnsafe', 'beforeHTMLUnsafe', 'afterHTMLUnsafe', 'replaceWithHTMLUnsafe', 'setHTMLUnsafe'].forEach(function (m) {
        both('method', 'div.' + m, function () {
            var d = el('div'), c = d.appendChild(el('span'));
            if (typeof c[m] !== 'function') return 'absent';
            c[m]('<b>x</b>'); return d.innerHTML;
        });
    });
    // Attributes.
    function attr(name, value) { var a = document.createAttribute(name); a.value = value; return a; }
    both('attr', 'NamedNodeMap.setNamedItem onclick', function () { var d = el('div'); d.attributes.setNamedItem(attr('onclick', code('sni'))); return d.getAttribute('onclick'); });
    both('attr', 'NamedNodeMap.setNamedItemNS onclick', function () { var d = el('div'); d.attributes.setNamedItemNS(attr('onclick', code('snins'))); return d.getAttribute('onclick'); });
    both('attr', 'setAttributeNodeNS onclick', function () { var d = el('div'); d.setAttributeNodeNS(attr('onclick', code('sanns'))); return d.getAttribute('onclick'); });
    ['value', 'nodeValue', 'textContent'].forEach(function (p) {
        both('attr', 'attached Attr.' + p + ' = string', function () { var d = el('div'); d.setAttribute('onclick', C('')); d.getAttributeNode('onclick')[p] = code('a-' + p); return d.getAttribute('onclick'); });
        both('attr', 'attached Attr.' + p + ' = TrustedScript', function () { var d = el('div'); d.setAttribute('onclick', C('')); d.getAttributeNode('onclick')[p] = C(code('a-' + p)); return d.getAttribute('onclick'); });
        both('attr', 'detached Attr.' + p + ' = string', function () { var a = document.createAttribute('onclick'); a[p] = 'x'; return a.value; });
    });
    both('attr', 'setAttributeNode of its own Attr again', function () { var d = el('div'); d.setAttribute('onclick', C('1')); d.setAttributeNode(d.getAttributeNode('onclick')); return d.getAttribute('onclick'); });
    both('attr', 'toggleAttribute onclick', function () { var d = el('div'); return d.toggleAttribute('onclick') + ' ' + JSON.stringify(d.getAttribute('onclick')); });
    both('attr', 'toggleAttribute srcdoc', function () { var d = el('iframe'); return d.toggleAttribute('srcdoc') + ' ' + JSON.stringify(d.getAttribute('srcdoc')); });
    both('attr', 'removeAttribute onclick', function () { var d = el('div'); d.setAttribute('onclick', C('1')); d.removeAttribute('onclick'); return d.hasAttribute('onclick'); });
    both('attr', 'html setAttribute ONCLICK', function () { var d = el('div'); d.setAttribute('ONCLICK', '1'); return d.outerHTML; });
    both('attr', 'svg setAttribute onclick', function () { var d = document.createElementNS(SVG, 'g'); d.setAttribute('onclick', '1'); return d.outerHTML; });
    both('attr', 'svg setAttribute ONCLICK', function () { var d = document.createElementNS(SVG, 'g'); d.setAttribute('ONCLICK', '1'); return d.outerHTML; });
    both('attr', 'mathml setAttribute onclick', function () { var d = document.createElementNS(ML, 'mi'); d.setAttribute('onclick', '1'); return d.outerHTML; });
    both('attr', 'no-namespace element setAttribute onclick', function () { var d = document.createElementNS(null, 'g'); d.setAttribute('onclick', '1'); return d.getAttribute('onclick'); });
    both('attr', 'html setAttributeNS ONCLICK', function () { var d = el('div'); d.setAttributeNS(null, 'ONCLICK', '1'); return d.outerHTML; });
    both('attr', 'html setAttributeNS onclick in a namespace', function () { var d = el('div'); d.setAttributeNS('urn:x', 'x:onclick', '1'); return d.outerHTML; });
    both('attr', 'svg script setAttribute xlink:href', function () { var d = document.createElementNS(SVG, 'script'); d.setAttribute('xlink:href', 'a.js'); return d.getAttribute('xlink:href'); });
    both('attr', 'svg script setAttribute HREF', function () { var d = document.createElementNS(SVG, 'script'); d.setAttribute('HREF', 'a.js'); return d.getAttribute('HREF'); });
    both('attr', 'svg SCRIPT setAttribute href', function () { var d = document.createElementNS(SVG, 'SCRIPT'); d.setAttribute('href', 'a.js'); return d.getAttribute('href'); });
    both('attr', 'html createElementNS SCRIPT setAttribute src', function () { var d = document.createElementNS('http://www.w3.org/1999/xhtml', 'SCRIPT'); d.setAttribute('src', 'a.js'); return d.getAttribute('src'); });
    both('attr', 'svg script href.baseVal', function () { var d = document.createElementNS(SVG, 'script'); if (!d.href) return 'no href'; d.href.baseVal = 'a.js'; return d.getAttribute('href'); });
    both('attr', 'object setAttribute codebase', function () { var d = el('object'); d.setAttribute('codebase', 'a'); return d.getAttribute('codebase'); });
    both('attr', 'object.codeBase', function () { var d = el('object'); d.codeBase = 'a'; return d.getAttribute('codebase'); });
    both('attr', 'iframe setAttribute src', function () { var d = el('iframe'); d.setAttribute('src', 'a'); return d.getAttribute('src'); });
    both('attr', 'onclick = "" by setAttribute', function () { var d = el('div'); d.setAttribute('onclick', ''); return JSON.stringify(d.getAttribute('onclick')); });
    both('attr', 'onfoo (no handler)', function () { var d = el('div'); d.setAttribute('onfoo', 'x'); return d.getAttribute('onfoo'); });
    both('attr', 'wrong kind: onclick = TrustedHTML', function () { var d = el('div'); d.setAttribute('onclick', H('1')); return d.getAttribute('onclick'); });
    both('attr', 'invalid name with a sink-less value', function () { el('div').setAttribute('', 'x'); });
    both('attr', 'setAttribute converts once', function () { var d = el('div'); d.setAttribute('onclick', rec('v', '1')); return d.getAttribute('onclick'); });
    both('attr', 'el.onclick = string', function () { var d = el('div'); d.onclick = '1'; return String(d.onclick); });
    // Values at innerHTML.
    [['null', null], ['undefined', undefined], ['empty string', ''], ['number', 5]].forEach(function (p) {
        both('value', 'innerHTML = ' + p[0], function () { var d = el('div'); d.innerHTML = p[1]; return JSON.stringify(d.innerHTML); });
        both('value', 'script.text = ' + p[0], function () { var d = el('script'); d.text = p[1]; return JSON.stringify(d.text); });
        both('value', 'script.textContent = ' + p[0], function () { var d = el('script'); d.textContent = p[1]; return JSON.stringify(d.text); });
        both('value', 'script.innerText = ' + p[0], function () { var d = el('script'); d.innerText = p[1]; return JSON.stringify(d.text); });
    });
    both('value', 'innerHTML = object, its toString', function () { var d = el('div'); d.innerHTML = rec('v', '<b>o</b>'); return d.innerHTML; });
    both('value', 'innerHTML = object whose toString throws', function () { var d = el('div'); d.innerHTML = rec('v', new RangeError('t')); });
    both('value', 'innerHTML = Symbol', function () { el('div').innerHTML = Symbol('s'); });
    both('value', 'innerHTML = TrustedScript', function () { var d = el('div'); d.innerHTML = C('<b>s</b>'); return d.innerHTML; });
    both('value', 'innerHTML refused keeps the children', function () { var d = el('div'); d.innerHTML = H('<u>old</u>'); try { d.innerHTML = 'new'; } catch (e) { return 'threw, left ' + d.innerHTML; } return d.innerHTML; });
    both('value', 'textarea.innerHTML', function () { var d = el('textarea'); d.innerHTML = 'x'; return d.value; });
    both('value', 'insertAdjacentHTML bad position', function () { el('div').insertAdjacentHTML('nowhere', 'x'); });
    both('value', 'insertAdjacentHTML beforebegin, no parent', function () { el('div').insertAdjacentHTML('beforebegin', 'x'); });
    both('value', 'insertAdjacentHTML no second argument', function () { el('div').insertAdjacentHTML('beforeend'); });
    both('value', 'parseFromString text/xml', function () { return new DOMParser().parseFromString('<a/>', 'text/xml').documentElement.nodeName; });
    both('value', 'parseFromString application/xhtml+xml', function () { return new DOMParser().parseFromString('<a/>', 'application/xhtml+xml').documentElement.nodeName; });
    both('value', 'parseFromString bad type', function () { return new DOMParser().parseFromString('<a/>', 'text/nope'); });
    both('value', 'createContextualFragment', function () { var r = document.createRange(); return r.createContextualFragment('<b>x</b>').childNodes.length; });
    // Whose policy: documents and realms.
    both('realm', 'an element of a createHTMLDocument document', function () { var d = document.implementation.createHTMLDocument('').createElement('div'); d.innerHTML = '<b>m</b>'; return d.innerHTML; });
    both('realm', 'an element of a DOMParser document', function () { var d = new DOMParser().parseFromString(H(''), 'text/html').createElement('div'); d.innerHTML = '<b>m</b>'; return d.innerHTML; });
    both('realm', 'a handler attribute in a createHTMLDocument document', function () { var d = document.implementation.createHTMLDocument('').createElement('div'); d.setAttribute('onclick', '1'); return d.outerHTML; });
    both('realm', 'an element in a template', function () { var t = el('template'); t.innerHTML = H('<div></div>'); var d = t.content.firstChild; d.innerHTML = '<b>t</b>'; return d.innerHTML; });
    both('realm', 'write to a createHTMLDocument document, two arguments', function () { var d = document.implementation.createHTMLDocument(''); d.open(); d.write('<b>a', 'c</b>'); d.close(); return d.body.innerHTML; });
    both('realm', 'writeln to a createHTMLDocument document, two arguments', function () { var d = document.implementation.createHTMLDocument(''); d.open(); d.writeln('<b>a', 'c</b>'); d.close(); return d.body.innerHTML; });
    var free, held;     // a frame with no policy, and one under this page's
    both('realm', 'free frame: its element, its setter', function () { var d = free.document.createElement('div'); d.innerHTML = '<b>f</b>'; return d.innerHTML; });
    both('realm', 'free frame: its element, our setter', function () { var d = free.document.createElement('div'); Object.getOwnPropertyDescriptor(Element.prototype, 'innerHTML').set.call(d, '<b>f</b>'); return d.innerHTML; });
    both('realm', 'our element, the free frame\'s setter', function () { var d = el('div'); Object.getOwnPropertyDescriptor(free.Element.prototype, 'innerHTML').set.call(d, '<b>f</b>'); return d.innerHTML; });
    both('realm', 'our element adopted by the free frame', function () { var d = free.document.adoptNode(el('div')); d.innerHTML = '<b>f</b>'; return d.innerHTML; });
    both('realm', 'the free frame\'s element adopted by us', function () { var d = document.adoptNode(free.document.createElement('div')); d.innerHTML = '<b>f</b>'; return d.innerHTML; });
    both('realm', 'free.eval(string)', function () { return free.eval('1+1'); });
    both('realm', 'free.eval called in ours: held.eval', function () { return held.eval('1+1'); });
    both('realm', 'free.Function(string)', function () { return typeof free.Function('1'); });
    both('realm', 'free.setTimeout(string)', function () { return typeof free.setTimeout('1', 0); });
    both('realm', 'setTimeout.call(free, string)', function () { return typeof setTimeout.call(free, '1', 0); });
    both('realm', 'free.DOMParser', function () { return new free.DOMParser().parseFromString('x', 'text/html').body.innerHTML; });
    both('realm', 'held frame: innerHTML, heard in the frame', function () { held.document.createElement('div').innerHTML = 'h'; });
    both('realm', 'held frame: innerHTML by our setter', function () { Object.getOwnPropertyDescriptor(Element.prototype, 'innerHTML').set.call(held.document.createElement('div'), 'h'); });
    both('realm', 'attribute: held Attr set on ours', function () { var d = el('div'), a = held.document.createAttribute('onclick'); a.value = '1'; d.setAttributeNode(document.adoptNode ? a : a); return d.outerHTML; });
    // Compiling strings.
    both('compile', 'eval(5)', function () { return eval(5); });
    both('compile', 'eval(String object)', function () { return typeof eval(new String('1')); });
    both('compile', 'eval(TrustedHTML)', function () { return typeof eval(H('1')); });
    both('compile', 'eval() of nothing', function () { return eval(); });
    both('compile', 'eval(empty string)', function () { return eval(''); });
    both('compile', 'eval(a syntax error)', function () { return eval('('); });
    both('compile', 'Function()', function () { return typeof Function(); });
    both('compile', 'Function(empty string)', function () { return typeof Function(''); });
    both('compile', 'Function(a, b, body)', function () { return typeof Function('a', 'b', 'return a+b'); });
    both('compile', 'Function(trusted a, trusted body)', function () { return typeof Function(C('a'), C('return a')); });
    both('compile', 'Function(trusted a, string body)', function () { return typeof Function(C('a'), 'return a'); });
    both('compile', 'Function(string a, trusted body)', function () { return typeof Function('a', C('return a')); });
    both('compile', 'Function(a syntax error)', function () { return typeof Function('('); });
    [['GeneratorFunction', function* () {}], ['AsyncFunction', async function () {}], ['AsyncGeneratorFunction', async function* () {}]].forEach(function (p) {
        both('compile', p[0] + '(string)', function () { return typeof p[1].constructor('1'); });
        both('compile', p[0] + '(TrustedScript)', function () { return typeof p[1].constructor(C('1')); });
    });
    both('compile', 'eval(TrustedScript)', function () { return eval(C('1+1')); });
    both('compile', 'setTimeout(object)', function () { return typeof setTimeout(rec('v', code('to')), 0); });
    both('compile', 'setTimeout(function)', function () { return typeof setTimeout(function () {}, 0); });
    both('compile', 'setTimeout(undefined)', function () { return typeof setTimeout(undefined, 0); });
    both('compile', 'setTimeout(empty string)', function () { return typeof setTimeout('', 0); });
    both('compile', 'eval inside a trusted eval', function () { return eval(C('eval("1+1")')); });
    // A handler attribute's compile.
    both('handler', 'set by TrustedScript, then fired', function () { var d = el('div'); d.setAttribute('onclick', C(code('h1'))); d.click(); return 'fired'; });
    both('handler', 'parsed from TrustedHTML, then fired', function () { var d = el('div'); d.innerHTML = H('<p onclick="' + code('h2') + '"></p>'); d.firstChild.click(); return 'fired'; });
    both('handler', 'in this page\'s own markup, fired', function () { document.getElementById('own').click(); return 'fired'; });
    both('handler', 'its body evals a string', function () { var d = el('div'); d.setAttribute('onclick', C("try{eval('1')}catch(e){self.__ran+=e.name}")); d.click(); return 'fired'; });
    // The script element's text slot.
    both('slot', 'text = trusted', function () { return script(function (s) { s.text = C(code('s1')); }); });
    both('slot', 'text = trusted, then a text node appended', function () { return script(function (s) { s.text = C(code('s2')); s.appendChild(document.createTextNode(';')); }); });
    both('slot', 'text = trusted, then its text node\'s data changed', function () { return script(function (s) { s.text = C(code('s3')); s.firstChild.data = code('s3b'); }); });
    both('slot', 'text = trusted, changed and changed back', function () { return script(function (s) { s.text = C(code('s4')); s.firstChild.data = 'x'; s.firstChild.data = code('s4'); }); });
    both('slot', 'text = trusted, then split', function () { return script(function (s) { s.text = C(code('s5')); s.firstChild.splitText(3); }); });
    both('slot', 'text = trusted, then its child removed and put back', function () { return script(function (s) { s.text = C(code('s6')); var c = s.firstChild; c.remove(); s.appendChild(c); }); });
    both('slot', 'text = trusted, then a comment appended', function () { return script(function (s) { s.text = C(code('s7')); s.appendChild(document.createComment('c')); }); });
    both('slot', 'the clone of a trusted script', function () { var a = el('script'); a.text = C(code('s8')); var b = a.cloneNode(true); document.body.appendChild(b); b.remove(); return b.text; });
    both('slot', 'the shallow clone, then given the same text', function () { var a = el('script'); a.text = C(code('s8b')); var b = a.cloneNode(false); b.appendChild(document.createTextNode(code('s8b'))); document.body.appendChild(b); b.remove(); return b.text; });
    both('slot', 'the clone of a text-node script', function () { var a = el('script'); a.appendChild(document.createTextNode(code('s9'))); var b = a.cloneNode(true); document.body.appendChild(b); b.remove(); return b.text; });
    both('slot', 'importNode of a trusted script', function () { var a = el('script'); a.text = C(code('s10')); var b = document.importNode(a, true); document.body.appendChild(b); b.remove(); return b.text; });
    both('slot', 'a clone of this page\'s own script', function () { var b = document.getElementById('ownscript').cloneNode(true); document.body.appendChild(b); b.remove(); return b.text; });
    both('slot', 'type text/plain, a text node', function () { return script(function (s) { s.type = 'text/plain'; s.appendChild(document.createTextNode(code('s11'))); }); });
    both('slot', 'src and a text node', function () { return script(function (s) { s.src = U('tt_noop.js?s12'); s.appendChild(document.createTextNode(code('s12'))); }); });
    both('load', 'type module, a text node', function () { return script(function (s) { s.type = 'module'; s.appendChild(document.createTextNode(code('s13'))); }); });
    both('load', 'type module, text = trusted', function () { return script(function (s) { s.type = 'module'; s.text = C(code('s13t')); }); });
    both('slot', 'an empty script connected, then a text node appended', function () { var s = el('script'); document.body.appendChild(s); s.appendChild(document.createTextNode(code('s14'))); s.remove(); return s.text; });
    both('slot', 'an empty script connected, then text = trusted', function () { var s = el('script'); document.body.appendChild(s); s.text = C(code('s15')); s.remove(); return s.text; });
    both('slot', 'a refused script connected again', function () { var s = el('script'); s.appendChild(document.createTextNode(code('s16'))); document.body.appendChild(s); s.remove(); document.body.appendChild(s); s.remove(); return s.text; });
    both('slot', 'a refused script then given text = trusted while connected', function () { var s = el('script'); s.appendChild(document.createTextNode(code('s16b'))); document.body.appendChild(s); s.text = C(code('s16c')); s.remove(); return s.text; });
    both('slot', 'createContextualFragment\'s script', function () { var r = document.createRange(), f = r.createContextualFragment(H('<script>' + code('s17') + '<\/script>')); document.body.appendChild(f); return 'connected'; });
    both('slot', 'createContextualFragment\'s script, then changed', function () { var r = document.createRange(), f = r.createContextualFragment(H('<script>' + code('s18') + '<\/script>')); f.firstChild.firstChild.data = code('s18b'); document.body.appendChild(f); return 'connected'; });
    both('slot', 'DOMParser\'s script, adopted and connected', function () { var s = new DOMParser().parseFromString(H('<script>' + code('s19') + '<\/script>'), 'text/html').querySelector('script'); document.body.appendChild(s); s.remove(); return s.text; });
    both('slot', 'innerHTML\'s script, cloned and connected', function () { var d = el('div'); d.innerHTML = H('<script>' + code('s20') + '<\/script>'); var b = d.firstChild.cloneNode(true); document.body.appendChild(b); b.remove(); return b.text; });
    both('slot', 'svg script, a text node', function () { var s = document.createElementNS(SVG, 'script'); s.appendChild(document.createTextNode(code('s21'))); document.body.appendChild(s); s.remove(); return s.textContent; });
    both('slot', 'svg script, textContent = string', function () { var s = document.createElementNS(SVG, 'script'); s.textContent = code('s22'); document.body.appendChild(s); s.remove(); return s.textContent; });
    both('slot', 'svg script, textContent = trusted', function () { var s = document.createElementNS(SVG, 'script'); s.textContent = C(code('s23')); document.body.appendChild(s); s.remove(); return s.textContent; });
    both('slot', 'script.innerHTML = TrustedHTML', function () { return script(function (s) { s.innerHTML = H(code('s24')); }); });
    both('slot', 'script.outerText', function () { var d = el('div'), s = d.appendChild(el('script')); s.outerText = 'x'; return d.innerHTML; });
    both('slot', 'script.nodeValue = string', function () { return script(function (s) { s.nodeValue = 'x'; }); });
    both('slot', 'normalize a trusted script', function () { return script(function (s) { s.text = C(code('s25')); s.appendChild(document.createTextNode('')); s.normalize(); }); });
    // Navigations to a javascript: URL.
    both('jsurl', 'a.click(), this window', function () { var a = el('a'); a.href = 'javascript:' + code('j1') + ';void 0'; document.body.appendChild(a); a.click(); a.remove(); return 'clicked'; });
    both('jsurl', 'location.href, this window', function () { location.href = 'javascript:' + code('j2') + ';void 0'; return 'set'; });
    both('jsurl', 'location.assign', function () { location.assign('javascript:' + code('j2b') + ';void 0'); return 'called'; });
    both('jsurl', 'window.open(_self)', function () { var w = open('javascript:' + code('j3') + ';void 0', '_self'); return w === self; });
    both('jsurl', 'form.submit()', function () { var f = el('form'); f.action = 'javascript:' + code('j4') + ';void 0'; document.body.appendChild(f); f.submit(); f.remove(); return 'submitted'; });
    both('jsurl', 'held frame, location by us', function () { held.location.href = "javascript:parent.__ran+='j5,';void 0"; return 'set'; });
    both('jsurl', 'held frame, a.click() with its name as target', function () { var a = el('a'); a.href = "javascript:parent.__ran+='j6,';void 0"; a.target = 'heldframe'; document.body.appendChild(a); a.click(); a.remove(); return 'clicked'; });
    both('jsurl', 'a new iframe\'s src', function () { var f = el('iframe'); f.src = "javascript:parent.__ran+='j7,';void 0"; document.body.appendChild(f); setTimeout(function () { f.remove(); }, 300); return 'connected'; });
    both('jsurl', 'held iframe, src set', function () { document.getElementById('heldframe').src = "javascript:parent.__ran+='j8,';void 0"; return 'set'; });
    both('jsurl', 'free frame, location by us', function () { free.location.href = "javascript:parent.__ran+='j9,';void 0"; return 'set'; });
    both('jsurl', 'free frame asks held\'s: held location from the free frame', function () { free.eval("parent.frames.heldframe.location.href = \"javascript:parent.__ran+='j10,';void 0\""); return 'set'; });
    both('jsurl', 'percent-encoded', function () { var a = el('a'); a.href = 'javascript:self.__ran%2B=%27j11,%27;void%200'; document.body.appendChild(a); a.click(); a.remove(); return a.href; });
    // Loading.
    both('load', 'script.src = string', function () { var s = el('script'); s.src = 'tt_noop.js?l1'; return s.outerHTML; });
    both('load', 'svg script href attribute, set before connecting', function () { var s = document.createElementNS(SVG, 'script'); s.setAttribute('href', U('tt_hand_mark.js')); document.body.appendChild(s); return 'connected'; });
    both('load', 'new Worker(string)', function () { var w = new Worker('tt_noop.js'); w.terminate(); return 'made'; });
    both('load', 'new Worker(TrustedScriptURL)', function () { var w = new Worker(U('tt_noop.js')); w.terminate(); return 'made'; });
    both('load', 'new Worker() of nothing', function () { new Worker(); });
    both('load', 'new Worker(unparseable string)', function () { new Worker('http://['); });
    both('load', 'new SharedWorker(string)', function () { new SharedWorker('tt_noop.js'); return 'made'; });
    both('load', 'serviceWorker.register(string)', function () { navigator.serviceWorker.register('tt_noop.js').then(function () { self.__ran += 'registered,'; }, function (e) { self.__ran += 'rejected ' + e.name + ','; }); return 'called'; });
    both('load', 'import(string)', function () { import('./tt_noop.js').then(function () { self.__ran += 'imported,'; }, function (e) { self.__ran += e.name + ','; }); return 'called'; });
    // The sample.
    var long = 'abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOP';
    both('sample', '39 letters then a surrogate pair', function () { el('div').innerHTML = long.slice(0, 39) + '\ud83d\ude00z'; });
    both('sample', '52 letters', function () { el('div').innerHTML = long; });
    both('sample', 'leading spaces and a newline', function () { el('div').innerHTML = '  \n  x'; });
    both('sample', 'two spaces in a row, inside', function () { el('div').innerHTML = 'a  b'; });
    both('sample', 'eval of 52 letters', function () { eval(long); });
    both('sample', 'Function(a, b, 52 letters)', function () { Function('a', 'b', long); });
    both('sample', 'GeneratorFunction(52 letters)', function () { (function* () {}).constructor(long); });
    both('sample', 'AsyncFunction(52 letters)', function () { (async function () {}).constructor(long); });
    both('sample', 'setTimeout(52 letters)', function () { setTimeout(long, 0); });
    both('sample', 'script text node of 52 letters', function () { return script(function (s) { s.appendChild(document.createTextNode('//' + long)); }); });
    // The event.
    both('event', 'heard at the window too', function () {
        var f = function (e) { S.log('window heard, phase ' + e.eventPhase); };
        addEventListener('securitypolicyviolation', f, {once: true}); setTimeout(function () { removeEventListener('securitypolicyviolation', f); }, 5);
        try { el('div').innerHTML = 'w'; } catch (e) {}
    });
    both('event', 'a connected element\'s sink: the target', function () { var d = document.body.appendChild(el('div')); try { d.innerHTML = 'c'; } finally { d.remove(); } });
    both('event', 'a connected element: heard on it', function () {
        var d = document.body.appendChild(el('div')); d.addEventListener('securitypolicyviolation', function (e) { S.log('heard on the element'); });
        try { d.innerHTML = 'c'; } catch (e) {} setTimeout(function () { d.remove(); }, 5);
    });
    both('event', 'a frame removed after its sink', function () {
        var f = document.body.appendChild(el('iframe')), w = f.contentWindow;
        w.document.addEventListener('securitypolicyviolation', function (e) { S.log('the removed frame heard ' + e.sample); });
        try { w.document.createElement('div').innerHTML = 'gone'; } catch (e) { S.log(e.name + (e instanceof w.TypeError ? ' (the frame\'s)' : ' (ours)')); }
        f.remove();
    });
    both('event', 'a sink in a frame already removed', function () {
        var f = document.body.appendChild(el('iframe')), w = f.contentWindow, d = w.document, e = d.createElement('div');
        d.addEventListener('securitypolicyviolation', function (e) { S.log('heard ' + e.sample); });
        f.remove(); e.innerHTML = 'after'; return e.innerHTML;
    });

    // document.write's own names want a document that can be written: a
    // frame, with a default policy of the frame's.
    function writes(withDefault) {
        [['write(string)', function (d) { d.write('<b>a</b>'); }], ['write(two strings)', function (d) { d.write('<b>a', 'c</b>'); }],
         ['write(trusted, string)', function (d, W) { d.write(W.createHTML('<b>a'), 'c</b>'); }], ['write(two trusted)', function (d, W) { d.write(W.createHTML('<b>a'), W.createHTML('c</b>')); }],
         ['write()', function (d) { d.write(); }], ['write(empty string)', function (d) { d.write(''); }],
         ['write(TrustedScript)', function (d, W) { d.write(W.createScript('<b>a</b>')); }],
         ['write(object, throwing object)', function (d) { d.write(rec('one', 'a'), rec('two', new RangeError('t'))); }],
         ['writeln(string)', function (d) { d.writeln('<b>a</b>'); }], ['writeln(two strings)', function (d) { d.writeln('<b>a', 'c</b>'); }],
         ['writeln(trusted, string)', function (d, W) { d.writeln(W.createHTML('<b>a'), 'c</b>'); }], ['writeln(trusted)', function (d, W) { d.writeln(W.createHTML('<b>a</b>')); }], ['writeln()', function (d) { d.writeln(); }]
        ].forEach(function (p) {
            S.step('write', p[0] + (withDefault ? ', default' : ''), function () {
                var f = document.body.appendChild(el('iframe')), w = f.contentWindow, d = w.document, W = w.trustedTypes.createPolicy('w', {createHTML: function (s) { return s; }, createScript: function (s) { return s; }});
                if (withDefault) w.trustedTypes.createPolicy('default', S.options());
                S.hear(d, 'frame');
                setTimeout(function () { f.remove(); }, 10);
                d.open(); S.hear(d, 'frame'); p[1](d, W); d.close();
                return d.body ? d.body.innerHTML : '(no body)';
            });
        });
        [['script written', '<script>parent.__ran+="w1,"<\/script>'], ['script written with a handler', '<p onclick="parent.__ran+=\'w2,\'"></p><script>document.querySelector("p").click()<\/script>']].forEach(function (p) {
            S.step('write', p[0] + ', trusted' + (withDefault ? ', default' : ''), function () {
                var f = document.body.appendChild(el('iframe')), w = f.contentWindow, d = w.document, W = w.trustedTypes.createPolicy('w', {createHTML: function (s) { return s; }});
                if (withDefault) w.trustedTypes.createPolicy('default', S.options());
                S.hear(d, 'frame'); setTimeout(function () { f.remove(); }, 10);
                d.open(); S.hear(d, 'frame'); d.write(W.createHTML(p[1])); d.close(); return 'written';
            });
        });
    }
    // Inheritance: is innerHTML refused there?
    var ASK = "(function(){var r;try{document.createElement('div').innerHTML='q';r='allowed'}catch(e){r='refused'}parent.postMessage({ask:'NAME',r:r+' '+typeof trustedTypes},'*')})()";
    addEventListener('message', function (e) { if (e.data && e.data.ask) S.log(e.data.ask + ' ' + e.data.r); });
    function asks(name) { return ASK.replace('NAME', name); }
    function inherits() {
        S.step('inherit', 'srcdoc frame', function () { var f = el('iframe'); f.srcdoc = H('<script>' + asks('srcdoc') + '<\/script>'); document.body.appendChild(f); });
        S.step('inherit', 'blob: frame', function () { frame(URL.createObjectURL(new Blob(['<script>' + asks('blob') + '<\/script>'], {type: 'text/html'}))); });
        S.step('inherit', 'data: frame', function () { frame('data:text/html,' + encodeURIComponent('<script>' + asks('data') + '<\/script>')); });
        S.step('inherit', 'about:blank frame', function () { var w = frame().contentWindow; try { w.document.createElement('div').innerHTML = 'q'; return 'allowed'; } catch (e) { return 'refused'; } });
        S.step('inherit', 'free frame\'s about:blank child', function () { var f = free.document.body.appendChild(free.document.createElement('iframe')); try { f.contentWindow.document.createElement('div').innerHTML = 'q'; return 'allowed'; } catch (e) { return 'refused'; } });
        var W = "var r;try{setTimeout('1',0);r='allowed'}catch(e){r='refused '+e.name}postMessage(r+' '+typeof trustedTypes)";
        S.step('inherit', 'blob: worker', function () { var w = new Worker(U(URL.createObjectURL(new Blob([W], {type: 'text/javascript'})))); w.onmessage = function (e) { S.log('blob worker ' + e.data); w.terminate(); }; });
        S.step('inherit', 'data: worker', function () { var w = new Worker(U('data:text/javascript,' + encodeURIComponent(W))); w.onmessage = function (e) { S.log('data worker ' + e.data); w.terminate(); }; });
    }
    function answers() {
        ['throw', 'null', 'undefined', 'number', 'empty', 'object', 'badobject', 'change'].forEach(function (how) {
            function a(name, f) { S.step('answer', how + ': ' + name, function () { D.how = how; try { return f(); } finally { setTimeout(function () { D.how = 'same'; }, 8); } }); }
            a('innerHTML', function () { var d = el('div'); d.innerHTML = H('<u>old</u>'); try { d.innerHTML = '<b>x</b>'; } catch (e) { S.log('left ' + d.innerHTML); throw e; } return d.innerHTML; });
            a('setAttribute onclick', function () { var d = el('div'); d.setAttribute('onclick', C('old')); try { d.setAttribute('onclick', '1'); } catch (e) { S.log('left ' + d.getAttribute('onclick')); throw e; } return d.getAttribute('onclick'); });
            a('script.src', function () { var d = el('script'); d.src = 'a.js'; return String(d.getAttribute('src')); });
            a('script.text', function () { return script(function (s) { s.text = code('a1'); }); });
            a('script text node', function () { return script(function (s) { s.appendChild(document.createTextNode(code('a2'))); }); });
            a('eval', function () { return eval(code('a3')); });
            a('Function', function () { return typeof Function(code('a4')); });
            a('setTimeout', function () { return typeof setTimeout(code('a5'), 0); });
            a('new Worker', function () { new Worker('tt_noop.js').terminate(); return 'made'; });
            a('parseFromString', function () { return new DOMParser().parseFromString('x', 'text/html').body.innerHTML; });
        });
        ['throw', 'null', 'change', 'same'].forEach(function (how) {
            S.step('jsurl', 'answer ' + how + ': a.click()', function () { D.how = how; var a = el('a'); a.href = 'javascript:' + code('ja'); a.href += ';void 0'; document.body.appendChild(a); a.click(); a.remove(); setTimeout(function () { D.how = 'same'; }, 200); });
        });
        S.step('answer', 're-entrant: createHTML sets innerHTML of a string', function () {
            // Asked with the policy of its own realm: a frame's.
            var f = document.body.appendChild(el('iframe')), w = f.contentWindow, n = 0;
            w.trustedTypes.createPolicy('default', {createHTML: function (s) { if (++n < 5) { var d = w.document.createElement('div'); d.innerHTML = 'in' + n; } S.log('call ' + s); return s; }});
            var d = w.document.createElement('div'); d.innerHTML = 'out'; f.remove(); return d.innerHTML;
        });
        S.step('answer', 'a default policy without createHTML', function () {
            var f = document.body.appendChild(el('iframe')), w = f.contentWindow;
            S.hear(w.document, 'frame');
            w.trustedTypes.createPolicy('default', {createScript: function (s) { return s; }});
            setTimeout(function () { f.remove(); }, 10);
            var d = w.document.createElement('div'); d.innerHTML = 'x'; return d.innerHTML;
        });
        S.step('answer', 'the policy call\'s this', function () {
            var f = document.body.appendChild(el('iframe')), w = f.contentWindow, o = {createHTML: function (s) { S.log('this ' + (this === o ? 'options' : this === w ? 'its window' : this === self ? 'our window' : String(this))); return s; }};
            w.trustedTypes.createPolicy('default', o); w.document.createElement('div').innerHTML = 'x'; f.remove();
        });
    }
    var hf = document.getElementById('heldframe'), ff = document.getElementById('freeframe');
    // Not at load, which the page's held image keeps back.
    setTimeout(function () {
        held = hf.contentWindow; free = ff.contentWindow;
        S.hear(held.document, 'held'); S.hear(free.document, 'free');
        twice.forEach(function (t) { S.step(t[0], t[1], t[2]); });
        writes(false); inherits();
        S.step('policy', 'createPolicy default', function () { return tt.createPolicy('default', S.options()).name; });
        twice.forEach(function (t) { S.step(t[0], t[1] + ' (default)', t[2]); });
        writes(true); answers();
        S.go('window', function (rows) {
            var w = document.getElementById('workerhost').contentWindow, sent = false;
            function send(more) { if (sent) return; sent = true; fetch('/report?c=' + mode, {method: 'POST', body: rows.concat(more).map(function (r) { return mode + '|' + r; }).join('\n') + '\nDONE\n'}); }
            addEventListener('message', function (e) { if (e.data && e.data.rows) send(e.data.rows); });
            setTimeout(function () { send(['worker|meta|missing||no report']); }, 20000);
            w.postMessage({start: '/' + mode + '/tt_hand_enforce_w.js'}, '*');
        });
    }, 1500);
})();
