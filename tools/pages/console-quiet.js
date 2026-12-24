// console-quiet.html's script (CHROME_LIKE.md CL.37 to CL.40): every
// console method this browser has, called with arguments whose every hook
// counts its runs (a toString, a valueOf, a Symbol.toPrimitive, a getter, a
// Proxy's traps and the lookups of them), the counts read at once after the
// call and again after the page has gone quiet, then held against the
// counts Chrome 159 gave for the same calls with nothing attached
// (console-quiet-chrome.txt, captured from this script's calls). Changing a
// call here makes that file wrong: capture it again in Chrome.
// ?mark=1 logs "#<case>" before each call, so the terminal's console text
// can be read by case; ?report=1 also POSTs the rows to /report.
(function () {
  'use strict';
  var Q = new URLSearchParams(location.search);
  var out = [];
  var MARK = !!Q.get('mark');
  function row(k, v) { out.push(k + ' = ' + v); }

  // A counter's keys are 'h ' + the hook's name, so none is inherited
  // (a counter's own "toString" would otherwise start from a function).
  function bump(c, k) { c['h ' + k] = (c['h ' + k] || 0) + 1; }
  function counts(c) {
    var k = Object.keys(c).sort(), s = [];
    for (var i = 0; i < k.length; i++) s.push(k[i].slice(2) + ':' + c[k[i]]);
    return s.length ? s.join(' ') : '0';
  }
  function minus(a, b) {
    var d = {};
    for (var k in a) if (a[k] !== (b[k] || 0)) d[k] = a[k] - (b[k] || 0);
    return d;
  }
  function copy(c) { var d = {}; for (var k in c) d[k] = c[k]; return d; }
  function getter(o, name, c, value) {
    Object.defineProperty(o, name, {get: function () { bump(c, 'get ' + String(name)); return value; },
                                    configurable: true, enumerable: true});
  }
  function fn(o, name, c, value) {
    Object.defineProperty(o, name, {value: function () { bump(c, String(name)); return value; },
                                    configurable: true, writable: true, enumerable: false});
  }
  // A handler whose every trap is counted when looked up and when called.
  function traps(c) {
    return new Proxy({}, {get: function (_, trap) {
      bump(c, 'lookup ' + String(trap));
      return function () { bump(c, 'trap ' + String(trap)); return Reflect[trap].apply(null, arguments); };
    }});
  }
  var restore = [];
  function patch(proto, name, c, kind) {
    var was = Object.getOwnPropertyDescriptor(proto, name);
    restore.push(function () { Object.defineProperty(proto, name, was); });
    if (kind === 'get')
      Object.defineProperty(proto, name, {get: function () { bump(c, 'get ' + String(name)); return was.get ? was.get.call(this) : was.value; }, configurable: true});
    else
      Object.defineProperty(proto, name, {value: function () { bump(c, String(name)); return was.value.apply(this, arguments); }, configurable: true, writable: true});
  }
  function unpatch() { while (restore.length) restore.pop()(); }

  // Each kind makes one argument and the counter its hooks bump.
  var KINDS = {
    string: function () { return 'plain'; },
    number: function () { return 42; },
    prim: function (c) {
      var o = {a: 1};
      fn(o, 'toString', c, 'S'); fn(o, 'valueOf', c, 7);
      Object.defineProperty(o, Symbol.toPrimitive, {value: function (h) { bump(c, 'toPrimitive ' + h); return h === 'number' ? 7 : 'P'; }});
      getter(o, Symbol.toStringTag, c, 'Tagged');
      return o;
    },
    toString: function (c) { var o = {}; fn(o, 'toString', c, 'S'); return o; },
    valueOf: function (c) { var o = {}; fn(o, 'valueOf', c, 7); return o; },
    toPrimitive: function (c) { var o = {}; Object.defineProperty(o, Symbol.toPrimitive, {value: function (h) { bump(c, 'toPrimitive ' + h); return 'P'; }}); return o; },
    tag: function (c) { var o = {}; getter(o, Symbol.toStringTag, c, 'Tagged'); return o; },
    accessors: function (c) {
      var o = {plain: 1}; getter(o, 'a', c, 1); getter(o, 'b', c, {deep: 1});
      Object.defineProperty(o, 'hidden', {get: function () { bump(c, 'get hidden'); return 2; }, enumerable: false});
      return o;
    },
    throws: function (c) { var o = {}; Object.defineProperty(o, 'toString', {value: function () { bump(c, 'toString'); throw new Error('boom'); }}); return o; },
    errorPlain: function () { return new Error('plain error'); },
    error: function (c) {
      var e = new Error('m', {cause: 'why'});
      getter(e, 'stack', c, 'Error: m\n    at here'); getter(e, 'message', c, 'm');
      getter(e, 'name', c, 'Error'); getter(e, 'cause', c, 'why');
      fn(e, 'toString', c, 'Error: m');
      return e;
    },
    errorSub: function (c) {
      class Sub extends Error {}
      getter(Sub.prototype, 'name', c, 'Sub'); getter(Sub.prototype, 'message', c, 'proto m');
      fn(Sub.prototype, 'toString', c, 'Sub: m');
      var e = new Sub('m');
      delete e.message;
      getter(e, 'stack', c, 'Sub: m\n    at here');
      return e;
    },
    proxy: function (c) { return new Proxy({a: 1, b: {c: 2}}, traps(c)); },
    proxyFn: function (c) { return new Proxy(function named() {}, traps(c)); },
    proxyErr: function (c) { return new Proxy(new Error('inside'), traps(c)); },
    proxyArr: function (c) { return new Proxy([1, 2], traps(c)); },
    element: function (c) {
      var el = document.createElement('div'); el.setAttribute('id', 'x'); el.className = 'y';
      ['id', 'className', 'tagName', 'nodeName', 'localName', 'outerHTML', 'textContent', 'attributes', 'childNodes']
        .forEach(function (n) { getter(el, n, c, n === 'attributes' || n === 'childNodes' ? [] : 'v'); });
      getter(el, Symbol.toStringTag, c, 'Tagged');
      fn(el, 'toString', c, '[el]');
      return el;
    },
    nodelist: function (c) {
      var l = document.querySelectorAll('pre.x');
      try { getter(l, 'length', c, 2); } catch (e) { bump(c, '!define ' + e.name); }
      try { fn(l, 'item', c, null); } catch (e) { bump(c, '!define ' + e.name); }
      try { fn(l, Symbol.iterator, c, [][Symbol.iterator]()); } catch (e) { bump(c, '!define ' + e.name); }
      try { getter(l, Symbol.toStringTag, c, 'Tagged'); } catch (e) { bump(c, '!define ' + e.name); }
      return l;
    },
    collection: function (c) {
      var l = document.getElementsByTagName('pre');
      try { getter(l, 'length', c, 3); } catch (e) { bump(c, '!define ' + e.name); }
      try { fn(l, 'item', c, null); } catch (e) { bump(c, '!define ' + e.name); }
      try { getter(l, Symbol.toStringTag, c, 'Tagged'); } catch (e) { bump(c, '!define ' + e.name); }
      return l;
    },
    func: function (c) { var f = function named() {}; fn(f, 'toString', c, 'function f'); getter(f, 'name', c, 'n'); return f; },
    date: function (c) {
      var d = new Date(0);
      fn(d, 'toString', c, 'D'); fn(d, 'toISOString', c, 'I'); fn(d, 'valueOf', c, 0); fn(d, 'toUTCString', c, 'U');
      Object.defineProperty(d, Symbol.toPrimitive, {value: function (h) { bump(c, 'toPrimitive ' + h); return 'P'; }});
      return d;
    },
    regexp: function (c) { var r = /a/g; fn(r, 'toString', c, '/r/'); getter(r, 'source', c, 'a'); getter(r, 'flags', c, 'g'); getter(r, 'global', c, true); return r; },
    array: function (c) { var a = [1, 2, 3]; getter(a, 1, c, 'two'); fn(a, 'toString', c, 'A'); fn(a, 'join', c, 'J'); return a; },
    symbol: function (c) { patch(Symbol.prototype, 'toString', c); patch(Symbol.prototype, 'description', c, 'get'); return Symbol('s'); },
    bigint: function (c) { patch(BigInt.prototype, 'toString', c); patch(BigInt.prototype, 'valueOf', c); patch(BigInt.prototype, 'toLocaleString', c); return 10n; },
    promise: function (c) { var p = Promise.resolve(1); getter(p, 'then', c, undefined); fn(p, 'toString', c, 'Pr'); return p; },
    map: function (c) { var m = new Map([[1, 2]]); fn(m, 'toString', c, 'M'); getter(m, 'size', c, 1); fn(m, 'entries', c, [][Symbol.iterator]()); fn(m, 'forEach', c, undefined); return m; },
    errorGetters: function (c) {
      var e = new Error('m', {cause: 'why'});
      getter(e, 'stack', c, 'Error: m\n    at here'); getter(e, 'message', c, 'gm');
      getter(e, 'name', c, 'GetterError'); getter(e, 'cause', c, 'why');
      return e;
    },
    errorClassName: function (c) {
      class Named extends Error {}
      getter(Named.prototype, 'name', c, 'Named');
      return new Named('m');
    },
    errorThrows: function (c) { var e = new Error('m'); fn(e, 'toString', c, ''); Object.defineProperty(e, 'toString', {value: function () { bump(c, 'toString'); throw new Error('boom'); }}); return e; },
    dateThrows: function (c) { var d = new Date(0); Object.defineProperty(d, Symbol.toPrimitive, {value: function () { bump(c, 'toPrimitive'); throw new Error('boom'); }}); return d; },
    tagThrows: function (c) { var o = {}; Object.defineProperty(o, Symbol.toStringTag, {get: function () { bump(c, 'get tag'); throw new Error('boom'); }}); return o; },
    tagThrowsToString: function (c) { var o = {}; Object.defineProperty(o, Symbol.toStringTag, {get: function () { bump(c, 'get tag'); throw new Error('boom'); }}); fn(o, 'toString', c, 'TS'); return o; },
    classTag: function (c) { class T { get [Symbol.toStringTag]() { bump(c, 'get proto tag'); return 'ClassTag'; } } return new T(); },
    boxed: function (c) { var s = new String('box'); fn(s, 'toString', c, 'B'); fn(s, 'valueOf', c, 'V'); getter(s, Symbol.toStringTag, c, 'Tagged'); return s; },
    typed: function (c) { var u = new Uint8Array(3); getter(u, Symbol.toStringTag, c, 'Tagged'); fn(u, 'toString', c, 'U'); fn(u, 'join', c, 'J'); return u; },
    arrayMixed: function (c) { return [make('prim', c), make('error', c), make('func', c), make('proxy', c), make('date', c), [make('tag', c)]]; },
    arrayDeep: function (c) { var a = [], cur = a; for (var i = 0; i < 40; i++) { var n = []; getter(cur, 0, c, n); cur = n; } cur.push(make('tag', c)); return a; },
    arrayCycle: function (c) { var a = [1]; a.push(a); getter(a, 0, c, 1); return a; },
    arrayLong: function (c) {
      var a = new Array(30000).fill(0);
      [5, 999, 1000, 9999, 10000, 10001, 15000, 29999].forEach(function (i) { getter(a, i, c, i); });
      return a;
    },
    arrayHoles: function (c) { var a = [1, , 3]; Object.defineProperty(Array.prototype, 1, {get: function () { bump(c, 'get proto 1'); return 'P1'; }, configurable: true}); restore.push(function () { delete Array.prototype[1]; }); return a; },
    arrayNulls: function (c) { var a = [null, undefined, make('tag', c), true, Symbol('in'), 5n, -0, 'str']; return a; },
    boxedOthers: function (c) { var n = new Number(5), b = new Boolean(false); fn(n, 'valueOf', c, 6); fn(n, 'toString', c, 'N'); fn(b, 'toString', c, 'Bo'); return [n, b]; },
    args: function (c) { var a = (function () { return arguments; })(1, 2); getter(a, 0, c, 1); return a; },
    stringLong: function () { return 'x'.repeat(100000); },
    nullproto: function (c) { var o = Object.create(null); o.a = 1; getter(o, 'b', c, 2); return o; },
  };
  var KIND_NAMES = Object.keys(KINDS);
  // A kind's argument; a maker the engine refuses (a property it will not
  // redefine) is counted as "!make" and gives undefined.
  function make(k, c) { try { return KINDS[k](c); } catch (e) { bump(c, '!make ' + e.name); return undefined; } }

  // The probe's own rejection, kept from the browser's report by identity
  // (a listener that read the reason's fields would run their getters).
  var PROBE_REJECTION = new Error('unhandled for the probe');
  var cases = [];
  function call(id, f, c) {
    var threw = '', ret;
    if (MARK) console.log('#' + id);
    var before = copy(c);
    try { ret = f(); } catch (e) { threw = (e && e.name) || 'thrown'; }
    var sync = minus(c, before);
    unpatch();
    cases.push({id: id, c: c, sync: sync, base: before, ret: threw ? '!' + threw : typeof ret});
  }

  // The facts of the namespace itself.
  function facts() {
    function t(k, f) { try { row(k, String(f())); } catch (e) { row(k, '!' + e.name); } }
    t('console.typeof', function () { return typeof console; });
    t('console.class', function () { return Object.prototype.toString.call(console); });
    t('console.String', function () { return String(console); });
    t('console.tag', function () { var d = Object.getOwnPropertyDescriptor(console, Symbol.toStringTag); return d ? JSON.stringify(d.value) + ' w' + +!!d.writable + 'e' + +!!d.enumerable + 'c' + +!!d.configurable : 'none'; });
    t('console.chain', function () {
      var s = [], p = Object.getPrototypeOf(console);
      while (p) { s.push(p === Object.prototype ? 'Object.prototype' : '{' + Object.getOwnPropertyNames(p).join(',') + '}'); p = Object.getPrototypeOf(p); }
      return s.join(' > ');
    });
    t('console.global', function () { var d = Object.getOwnPropertyDescriptor(window, 'console'); return 'w' + +!!d.writable + 'e' + +!!d.enumerable + 'c' + +!!d.configurable; });
    t('console.keys', function () { return Object.getOwnPropertyNames(console).join(' '); });
    Object.getOwnPropertyNames(console).forEach(function (n) {
      var d = Object.getOwnPropertyDescriptor(console, n);
      var v = d.value;
      var shape = 'w' + +!!d.writable + 'e' + +!!d.enumerable + 'c' + +!!d.configurable + (d.get ? ' accessor' : '');
      if (typeof v === 'function') {
        var nd = Object.getOwnPropertyDescriptor(v, 'name'), ld = Object.getOwnPropertyDescriptor(v, 'length');
        var src = Function.prototype.toString.call(v).replace(/\s+/g, ' ');
        var ctor; try { new v(); ctor = 'constructs'; } catch (e) { ctor = '!' + e.name; }
        row('m.' + n, shape + ' name=' + JSON.stringify(v.name) + (nd ? ' (w' + +!!nd.writable + 'e' + +!!nd.enumerable + 'c' + +!!nd.configurable + ')' : '') +
            ' length=' + v.length + (ld ? ' (w' + +!!ld.writable + 'e' + +!!ld.enumerable + 'c' + +!!ld.configurable + ')' : '') +
            ' proto=' + (Object.getPrototypeOf(v) === Function.prototype) + ' prototype=' + ('prototype' in v) + ' new=' + ctor + ' src=' + src);
      } else {
        row('m.' + n, shape + ' ' + typeof (d.get ? 'accessor' : v));
      }
    });
  }

  // A later task, so no stretch of the probe holds the page's thread long
  // (a browser may stop a script that does).
  function tick() { return new Promise(function (r) { setTimeout(r, 0); }); }

  // Calls of every method with every kind.
  async function methods() {
    var skip = {clear: 1, context: 1, createTask: 1, memory: 1, profile: 1, profileEnd: 1, groupEnd: 1, group: 1, groupCollapsed: 1, assert: 1,
                count: 1, countReset: 1, time: 1, timeLog: 1, timeEnd: 1, timeStamp: 1};
    var names = Object.getOwnPropertyNames(console).filter(function (n) { return typeof console[n] === 'function'; });
    for (var ni = 0; ni < names.length; ni++) {
      var n = names[ni];
      await tick();
      KIND_NAMES.forEach(function (k) {
        var c = {}, v = make(k, c), m = console[n];
        if (!skip[n]) call(n + '|' + k, function () { return m.call(console, v); }, c);
        else if (n === 'group' || n === 'groupCollapsed') call(n + '|' + k, function () { var r = m.call(console, v); console.groupEnd(); return r; }, c);
        else if (n === 'assert') {
          call('assert(false,v)|' + k, function () { return m.call(console, false, v); }, c);
          var c2 = {}, v2 = make(k, c2); call('assert(true,v)|' + k, function () { return m.call(console, true, v2); }, c2);
          var c3 = {}, v3 = make(k, c3); call('assert(v)|' + k, function () { return m.call(console, v3); }, c3);
        } else if (n === 'count' || n === 'countReset' || n === 'time' || n === 'timeStamp' || n === 'profile' || n === 'profileEnd' || n === 'createTask' || n === 'context')
          call(n + '|' + k, function () { return m.call(console, v); }, c);
        else if (n === 'timeLog' || n === 'timeEnd') {
          call(n + '|' + k, function () { console.time('L'); return m.call(console, 'L', v); }, c);
          var c4 = {}, v4 = make(k, c4); call(n + '(label)|' + k, function () { return m.call(console, v4); }, c4);
        }
      });
      if (n === 'clear') call('clear|none', function () { return console.clear(); }, {});
      if (n === 'groupEnd') call('groupEnd|none', function () { return console.groupEnd(); }, {});
    }
  }

  // Format specifiers, with the argument kinds that have hooks.
  async function formats() {
    var specs = ['%s', '%d', '%i', '%f', '%o', '%O', '%c', '%_', '%%', '%x', '%j'];
    var kinds = ['prim', 'toString', 'valueOf', 'toPrimitive', 'tag', 'accessors', 'error', 'errorSub', 'proxy', 'element', 'symbol', 'bigint', 'date', 'array'];
    for (var si = 0; si < specs.length; si++) {
      var s = specs[si];
      await tick();
      kinds.forEach(function (k) {
        var c = {}, v = make(k, c);
        call('fmt ' + s + '|' + k, function () { return console.log('a ' + s + ' b', v); }, c);
      });
    }
    await tick();
    var c = {}, v = make('prim', c); call('fmt "%s %s" too few|prim', function () { return console.log('%s %s', v); }, c);
    c = {}; v = make('prim', c); var c2 = c, w = make('prim', c2);
    call('fmt "%s" too many|prim', function () { return console.log('%s', v, w); }, c);
    c = {}; v = make('prim', c); call('fmt object first, then "%s"|prim', function () { return console.log(v, '%s', v); }, c);
    c = {}; v = make('prim', c); call('fmt %c with the object as css|prim', function () { return console.log('%cstyled', v); }, c);
    c = {}; v = make('prim', c); call('fmt %s inside a second string|prim', function () { return console.log('x', '%s', v); }, c);
    c = {}; v = make('prim', c); call('fmt assert(false,"%s",v)|prim', function () { return console.assert(false, '%s', v); }, c);
    c = {}; v = make('prim', c); call('fmt warn("%o")|prim', function () { return console.warn('%o', v); }, c);
    ['dir', 'dirxml', 'table', 'trace', 'group', 'groupCollapsed', 'info', 'warn', 'error', 'debug'].forEach(function (n) {
      var c5 = {}, v5 = make('prim', c5);
      call('fmt ' + n + '("%s",v)|prim', function () { var r = console[n]('%s', v5); if (/^group/.test(n)) console.groupEnd(); return r; }, c5);
    });
    c = {}; v = make('prim', c); call('fmt timeLog("L","%s",v)|prim', function () { console.time('L'); var r = console.timeLog('L', '%s', v); console.timeEnd('L'); return r; }, c);
    // A conversion that throws, and a hook that is itself a console call.
    ['%s', '%d', '%f', '%o'].forEach(function (s) {
      var c6 = {}, v6 = make('throws', c6);
      call('fmt ' + s + ' of a throwing toString|throws', function () { return console.log(s, v6); }, c6);
    });
    c = {}; v = {}; Object.defineProperty(v, 'toString', {value: function () { bump(c, 'toString'); console.log('INNER line'); return 'outer'; }});
    call('fmt %s whose toString logs|reentry', function () { return console.log('OUTER %s', v, 'tail'); }, c);
    c = {}; v = {}; Object.defineProperty(v, Symbol.toStringTag, {get: function () { bump(c, 'get tag'); console.log('INNER tag line'); return 'T'; }});
    call('log of a tag getter that logs|reentry', function () { return console.log('OUTER', v, 'tail'); }, c);
    c = {}; v = {}; Object.defineProperty(v, Symbol.toStringTag, {get: function () { bump(c, 'get tag'); console.group('INNER group'); return 'T'; }});
    call('log of a tag getter that opens a group|reentry', function () { var r = console.log('OUTER', v, 'tail'); console.log('AFTER'); console.groupEnd(); return r; }, c);
    c = {}; v = make('prim', c); call('fmt %s-%d-%f on one|prim', function () { return console.log('%s %d %f', v, v, v); }, c);
  }

  // Where the text of an array stops: its length, and arrays in arrays.
  async function limits() {
    await tick();
    [9999, 10000, 10001].forEach(function (len) {
      var c = {}, a = new Array(len).fill(0);
      getter(a, 0, c, 0); getter(a, len - 1, c, 'last');
      call('limit length ' + len + '|getters', function () { return console.log(a); }, c);
    });
    [[5000, 5000], [5000, 6000], [6000, 6000]].forEach(function (two) {
      var c = {}, a = new Array(two[0]).fill(0), b = new Array(two[1]).fill(0);
      getter(b, two[1] - 1, c, 'last');
      call('limit two arrays ' + two.join('+') + '|getter in the second', function () { return console.log([a, b]); }, c);
      var c2 = {}, a2 = new Array(two[0]).fill(0), b2 = new Array(two[1]).fill(0);
      getter(b2, two[1] - 1, c2, 'last');
      call('limit two arguments ' + two.join('+') + '|getter in the second', function () { return console.log(a2, b2); }, c2);
    });
    await tick();
    [30, 31, 32, 33, 34].forEach(function (depth) {
      var c = {}, a = [], cur = a;
      for (var i = 1; i < depth; i++) { var n = []; cur.push(n); cur = n; }
      cur.push(make('tag', c));
      call('limit depth ' + depth + '|tag at the bottom', function () { return console.log(a); }, c);
    });
    await tick();
    [1000, 100000, 2000000].forEach(function (len) {
      call('limit string ' + len + '|none', function () { return console.log('s'.repeat(len - 1) + 'E'); }, {});
    });
    var c = {}, o = make('tag', c);
    call('limit 1000 arguments|tag', function () { var args = []; for (var i = 0; i < 1000; i++) args.push(o); return console.log.apply(console, args); }, c);
  }

  // Each argument by itself (C5 restated): a failed one leaves no text and
  // the next is described; inside one, a description that throws stops the
  // walk, and a read that throws is skipped and the walk goes on to the
  // next text. Each value names itself in the counts.
  function tg(c, n) { var o = {}; Object.defineProperty(o, Symbol.toStringTag, {get: function () { bump(c, 'tag ' + n); return n; }}); return o; }
  function tb(c, n) { var o = {}; Object.defineProperty(o, Symbol.toStringTag, {get: function () { bump(c, 'tag ' + n); throw new Error(n); }}); return o; }
  function et(c, n) { var e = new Error(n); Object.defineProperty(e, 'toString', {value: function () { bump(c, 'toString ' + n); throw new Error(n); }}); return e; }
  function gt(c, a, i) { Object.defineProperty(a, i, {get: function () { bump(c, 'get ' + i); throw new Error('g'); }}); return a; }
  function nest(n) { var x = [], cur = x; for (var i = 1; i < n; i++) { var m = []; cur.push(m); cur = m; } return x; }
  async function failures() {
    await tick();
    ['log', 'info', 'warn', 'error', 'debug', 'dir', 'dirxml', 'table', 'trace'].forEach(function (m) {
      var c = {};
      call('arg failed first|' + m, function () { return console[m](et(c, 'a'), tg(c, 'b'), 'p'); }, c);
    });
    var shapes = {
      'middle': function (c) { return console.log(tg(c, 'a'), et(c, 'b'), 'p'); },
      'last': function (c) { return console.log(tg(c, 'a'), 'p', et(c, 'b')); },
      'alone': function (c) { return console.log(et(c, 'a')); },
      'twice': function (c) { return console.log(et(c, 'a'), et(c, 'b')); },
      'then an empty string': function (c) { return console.log(et(c, 'a'), ''); },
      'assert': function (c) { return console.assert(false, et(c, 'a'), tg(c, 'b')); },
      'group label': function (c) { var r = console.group(et(c, 'a')); console.log('inside'); console.groupEnd(); return r; }
    };
    Object.keys(shapes).forEach(function (k) { var c = {}; call('arg failed ' + k + '|log', function () { return shapes[k](c); }, c); });
    ['%s', '%d', '%o', '%O', '%c', '%_'].forEach(function (d) {
      var c = {};
      call('arg failed under ' + d + '|log', function () { return console.log('<' + d + '>', et(c, 'a'), tg(c, 'b')); }, c);
    });
    await tick();
    var self = [];
    self.push(self);
    var elements = {
      'a description throws': function (c) { return [tg(c, 'a'), et(c, 'b'), tg(c, 'c')]; },
      'a tag throws': function (c) { return [tg(c, 'a'), tb(c, 'b'), tg(c, 'c')]; },
      'a read throws': function (c) { return gt(c, [tg(c, 'a'), 0, tg(c, 'c')], 1); },
      'two reads throw': function (c) { return gt(c, gt(c, [0, 0, tg(c, 'c')], 0), 1); },
      'after a read: null, undefined, Proxy, cycle': function (c) { return gt(c, [0, null, undefined, new Proxy({}, {}), self, tg(c, 'c'), tg(c, 'd')], 0); },
      'after a read: a string': function (c) { return gt(c, [0, 'x', tg(c, 'c')], 0); },
      'after a read: a number': function (c) { return gt(c, [0, 7, tg(c, 'c')], 0); },
      'after a read: an array': function (c) { return gt(c, [0, [tg(c, 'b')], tg(c, 'c')], 0); },
      'after a read: a Symbol object': function (c) { return gt(c, [0, Object(Symbol('s')), tg(c, 'c')], 0); },
      'after a read: an Error': function (c) { var e = new Error('e'); Object.defineProperty(e, 'toString', {value: function () { bump(c, 'toString e'); return 'E'; }}); return gt(c, [0, e, tg(c, 'c')], 0); },
      'over the depth': function (c) { return [tg(c, 'a'), nest(33), tg(c, 'c')]; },
      'over the budget': function (c) { return [tg(c, 'a'), new Array(9998).fill(0), tg(c, 'c')]; }
    };
    Object.keys(elements).forEach(function (k) {
      var c = {}, v = elements[k](c);
      call('elem ' + k + '|log', function () { return console.log(v, tg(c, 'z')); }, c);
    });
    var empty = {
      'an empty string': function () { return console.log(''); },
      'no arguments': function () { return console.log(); },
      'an empty array': function () { return console.log([]); },
      'two empty strings': function () { return console.log('', ''); }
    };
    Object.keys(empty).forEach(function (k) { call('empty ' + k + '|log', empty[k], {}); });
  }

  // One row a class, alone and in an array, its prototype's tag and
  // toString counted; a cross-origin Window and Location are asked nothing.
  function patchProto(proto, c) {
    [Symbol.toStringTag, 'toString'].forEach(function (k) {
      var was = Object.getOwnPropertyDescriptor(proto, k);
      try {
        if (k === 'toString')
          Object.defineProperty(proto, k, {value: function () { bump(c, 'toString'); return was && was.value ? was.value.call(this) : 'TS'; }, configurable: true, writable: true});
        else
          Object.defineProperty(proto, k, {get: function () { bump(c, 'tag'); return was ? (was.get ? was.get.call(this) : was.value) : undefined; }, configurable: true});
        restore.push(function () { try { if (was) Object.defineProperty(proto, k, was); else delete proto[k]; } catch (e) {} });
      } catch (e) { bump(c, 'unpatchable ' + String(k)); }
    });
  }
  var framesOff = false;
  async function classes() {
    await tick();
    var sw = document.getElementById('same').contentWindow, xw = document.getElementById('cross').contentWindow;
    var ns;
    try { ns = await import('data:text/javascript,export var a = 1;'); } catch (e) { ns = undefined; }
    function* gen() {}
    async function af() {}
    class K {}
    var make = {
      'String object': function () { return Object('s'); }, 'Number object': function () { return Object(5); },
      'Boolean object': function () { return Object(false); }, 'Symbol object': function () { return Object(Symbol('q')); },
      'BigInt object': function () { return Object(10n); }, 'Date': function () { return new Date(0); },
      'invalid Date': function () { return new Date(NaN); }, 'RegExp': function () { return /r/g; },
      'Map': function () { return new Map([[1, 2]]); }, 'Set': function () { return new Set([1]); },
      'WeakMap': function () { return new WeakMap(); }, 'WeakSet': function () { return new WeakSet(); },
      'WeakRef': function () { return new WeakRef({}); }, 'Promise': function () { return Promise.resolve(1); },
      'ArrayBuffer': function () { return new ArrayBuffer(4); }, 'Uint8Array': function () { return new Uint8Array(2); },
      'Float64Array': function () { return new Float64Array(2); }, 'BigInt64Array': function () { return new BigInt64Array(2); },
      'DataView': function () { return new DataView(new ArrayBuffer(4)); },
      'arguments': function () { return (function () { return arguments; })(1, 2); },
      'generator object': function () { return gen(); }, 'generator function': function () { return gen; },
      'async function': function () { return af; }, 'class': function () { return K; }, 'class instance': function () { return new K(); },
      'null prototype': function () { return Object.create(null); }, 'module namespace': function () { return ns; },
      'globalThis': function () { return globalThis; }, 'Intl.NumberFormat': function () { return new Intl.NumberFormat('en'); },
      'Node': function () { return document.createElement('div'); }, 'Text': function () { return document.createTextNode('t'); },
      'NodeList': function () { return document.querySelectorAll('pre.x'); },
      // Not the 'collection' kind's: a live collection is cached, and that
      // one keeps the getter the kind gave it.
      'HTMLCollection': function () { return document.getElementsByClassName('x'); }, 'document': function () { return document; },
      'same-origin Window': function () { return sw; }, 'same-origin Location': function () { return sw.location; },
      'our Location': function () { return location; },
      'cross-origin Window': function () { return xw; }, 'cross-origin Location': function () { return xw.location; }
    };
    // A browser whose frames are off has no window in them: those calls are
    // not made, and the summary says why.
    if (!sw || !xw) {
      framesOff = true;
      ['same-origin Window', 'same-origin Location', 'cross-origin Window', 'cross-origin Location'].forEach(function (name) { delete make[name]; });
    }
    Object.keys(make).forEach(function (name) {
      ['alone', 'in an array'].forEach(function (how) {
        var c = {};
        call('class ' + name + ' ' + how + '|log', function () {
          var v = make[name]();
          if (v === undefined) { bump(c, 'absent'); return undefined; }
          if (name.indexOf('cross-origin') < 0 && name !== 'module namespace') {
            var proto = Object.getPrototypeOf(v);
            if (proto === null) {
              Object.defineProperty(v, Symbol.toStringTag, {get: function () { bump(c, 'tag'); return undefined; }, configurable: true});
              Object.defineProperty(v, 'toString', {value: function () { bump(c, 'toString'); return 'TS'; }, configurable: true});
            } else patchProto(proto, c);
          }
          return console.log(how === 'alone' ? v : [v]);
        }, c);
      });
    });
  }

  // The page's own console methods: honoured, and used by the browser?
  async function replaced() {
    var orig = console.log, hits = 0;
    console.log = function () { hits++; };
    console.log('x');
    row('replace.log.pageFunctionRan', hits);
    console.log = orig;
    var t; try { orig('detached'); t = 'ok'; } catch (e) { t = '!' + e.name; } row('replace.log.detachedCall', t);
    try { orig.call({}, 'other this'); t = 'ok'; } catch (e) { t = '!' + e.name; } row('replace.log.otherThis', t);
    var origErr = console.error, errHits = 0, origWarn = console.warn, warnHits = 0;
    console.error = function () { errHits++; }; console.warn = function () { warnHits++; };
    setTimeout(function () { throw new Error('uncaught for the probe'); }, 0);
    Promise.reject(PROBE_REJECTION);
    await new Promise(function (r) { setTimeout(r, 300); });
    console.error = origErr; console.warn = origWarn;
    row('replace.error.byBrowserForUncaught', errHits);
    row('replace.warn.byBrowser', warnHits);
    // The browser's own report of an uncaught throw and an unhandled
    // rejection: which hooks of the thrown value it runs (counted later).
    var kinds = ['prim', 'tag', 'errorGetters', 'error', 'proxy'];
    var thrown = kinds.map(function (k) { var c = {}; return {k: k, c: c, v: make(k, c)}; });
    var rejected = kinds.map(function (k) { var c = {}; return {k: k, c: c, v: make(k, c)}; });
    thrown.forEach(function (x) { setTimeout(function () { throw x.v; }, 0); });
    rejected.forEach(function (x) { Promise.reject(x.v); });
    await new Promise(function (r) { setTimeout(r, 400); });
    thrown.forEach(function (x) { row('uncaught throw|' + x.k, counts(x.c)); });
    rejected.forEach(function (x) { row('unhandled rejection|' + x.k, counts(x.c)); });
    var saved = console; var d = Object.getOwnPropertyDescriptor(window, 'console');
    try { window.console = {log: function () {}}; t = window.console === saved ? 'kept' : 'replaced'; } catch (e) { t = '!' + e.name; }
    Object.defineProperty(window, 'console', d);
    row('replace.window.console', t);
  }

  async function main() {
    window.addEventListener('error', function (e) { if (/for the probe/.test(e.message)) e.preventDefault(); });
    // Only the probe's own Error is kept from the browser's report; the
    // counted rejections are reported as any page's would be.
    window.addEventListener('unhandledrejection', function (e) { if (e.reason === PROBE_REJECTION) e.preventDefault(); });
    row('ua', /Firefox/.test(navigator.userAgent) ? 'firefox' : /Chrome/.test(navigator.userAgent) ? 'chrome' : 'other');
    row('mode', Q.get('mode') || 'page');
    facts();
    var t0 = performance.now();
    await methods();
    await formats();
    await limits();
    await failures();
    await classes();
    row('calls', cases.length + ' in ' + Math.round(performance.now() - t0) + ' ms');
    await replaced();
    // Quiet: two later tasks, two frames, a pause.
    await new Promise(function (r) { setTimeout(r, 0); });
    await new Promise(function (r) { requestAnimationFrame(function () { requestAnimationFrame(r); }); setTimeout(r, 200); });
    await new Promise(function (r) { setTimeout(r, 500); });
    var anySync = 0, anyLate = 0, mine = {};
    cases.forEach(function (k) {
      var late = minus(minus(k.c, k.base), k.sync);
      if (Object.keys(k.sync).length) anySync++;
      if (Object.keys(late).length) anyLate++;
      var line = 'sync ' + counts(k.sync) + ' | late ' + counts(late) + ' | ret ' + k.ret;
      row('c ' + k.id, line);
      mine['c ' + k.id] = line;
    });
    out.forEach(function (r) {
      var at = r.indexOf(' = ');
      if (/^(uncaught throw|unhandled rejection)\|/.test(r)) mine[r.slice(0, at)] = 'sync 0 | late ' + r.slice(at + 3) + ' | ret -';
    });
    row('summary', cases.length + ' calls; ' + anySync + ' ran page code in the call; ' + anyLate + ' ran it later');
    var text = out.join('\n') + '\n';
    if (Q.get('report')) try { await fetch('/report?c=console-quiet', {method: 'POST', body: text}); } catch (e) {}
    compare(mine, cases.length);
  }

  // "hook:count hook:count" (or "0") as {hook: count}.
  function parse(s) {
    var m = {};
    if (s === '0') return m;
    s.split(' ').reduce(function (a, w) {
      // A hook's name may hold spaces ("get Symbol(...)"): a word with no
      // count belongs to the next.
      var colon = w.lastIndexOf(':');
      if (colon > 0 && /^\d+$/.test(w.slice(colon + 1))) { m[a + w.slice(0, colon)] = +w.slice(colon + 1); return ''; }
      return a + w + ' ';
    }, '');
    return m;
  }
  // A row's hooks, in the call and later together, and how it ended.
  function hooksOf(line) {
    var p = line.split(' | '), m = parse(p[0].slice(5)), late = parse(p[1].slice(5));
    for (var k in late) m[k] = (m[k] || 0) + late[k];
    return {hooks: m, ret: p[2].slice(4)};
  }

  // Calls whose difference from Chrome is the engine's, each booked in
  // DEBTS.md: they are listed apart and kept out of the two counts.
  var KNOWN = {};
  ['count', 'countReset', 'profile', 'profileEnd', 'time', 'timeLog(label)', 'timeEnd(label)', 'timeStamp']
    .forEach(function (m) {
      KNOWN['c ' + m + '|proxyFn'] = 'Function.prototype.toString on a callable Proxy reads one more trap';
      KNOWN['c ' + m + '|arrayCycle'] = 'Array.prototype.join has no cycle check';
    });

  async function compare(mine, made) {
    var chrome = {}, chromeCalls = 0, text = '';
    try { text = await (await fetch('console-quiet-chrome.txt')).text(); } catch (e) {}
    text.split('\n').forEach(function (r) {
      var at = r.indexOf(' = ');
      if (at < 0 || r[0] === '#') return;
      var k = r.slice(0, at), v = r.slice(at + 3);
      if (k.slice(0, 2) === 'c ') { chrome[k] = v; chromeCalls++; }
      else if (/^(uncaught throw|unhandled rejection)\|/.test(k)) chrome[k] = 'sync 0 | late ' + v + ' | ret -';
    });
    var extra = 0, missing = 0, ended = 0, known = [], unlike = [];
    Object.keys(mine).forEach(function (k) {
      if (!(k in chrome)) return;
      var a = hooksOf(mine[k]), b = hooksOf(chrome[k]), more = 0, fewer = 0, h;
      for (h in a.hooks) more += Math.max(0, a.hooks[h] - (b.hooks[h] || 0));
      for (h in b.hooks) fewer += Math.max(0, b.hooks[h] - (a.hooks[h] || 0));
      var otherEnd = a.ret !== b.ret && b.ret !== '-';
      if (!more && !fewer && !otherEnd) return;
      var said = k + '\n    here:   ' + mine[k] + '\n    Chrome: ' + chrome[k];
      if (KNOWN[k]) { known.push(said + '\n    (' + KNOWN[k] + ')'); return; }
      extra += more; missing += fewer; if (otherEnd) ended++;
      unlike.push(said);
    });
    // Chrome's calls this page could not make: of the methods this console
    // lacks (DEBTS.md), of frames' windows where frames are off, and any
    // other, which is a call the page lost.
    var lacking = 0, lost = 0, unframed = 0;
    Object.keys(chrome).forEach(function (k) {
      if (k.slice(0, 2) !== 'c ' || k in mine) return;
      if (/^c (context|createTask)\|/.test(k) && typeof console[k.slice(2, k.indexOf('|'))] !== 'function') lacking++;
      else if (framesOff && /^c class (same|cross)-origin (Window|Location) /.test(k)) unframed++;
      else lost++;
    });
    var lines = [
      'calls made: ' + made + ' of Chrome\'s ' + chromeCalls + (made ? '' : ': a page that made none proves nothing'),
      'calls of methods this console lacks (context, createTask: DEBTS.md): ' + lacking,
      'calls lost: ' + lost,
      framesOff ? 'calls of frames\' windows, which are off here (yonder.conf: frames = on): ' + unframed : '',
      'hooks run that Chrome does not run: ' + extra,
      'hooks Chrome runs that did not run: ' + missing,
      'calls that ended otherwise than in Chrome: ' + ended,
      'known, the engine\'s, booked in DEBTS.md: ' + known.length
    ];
    if (!chromeCalls) lines = ['calls made: ' + made, 'console-quiet-chrome.txt did not load: nothing was compared'];
    document.getElementById('sum').textContent = lines.filter(function (l) { return l; }).join('\n');
    document.getElementById('unlike').textContent = unlike.concat(known).join('\n');
  }
  main();
})();
