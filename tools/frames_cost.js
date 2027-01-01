// tools/frames_cost.c's parts: js-bench.html's five parts as the host driver
// runs them, and the splits that put each part's cost on one operation.
// A part NAME is `NAMERound()`, called once a round, and `prepare_NAME()`,
// called once before the first round.
var out = document.getElementById('out');
function noop() {}

// plain: bare identifiers only (js-bench.html's plain part).
var plainTotal = 0;
function plainAdd(a, b) { return a + b; }
function PlainPoint(x, y) { this.x = x; this.y = y; }
PlainPoint.prototype.norm = function () { return this.x * this.x + this.y * this.y; };
function plainRound() {
  var sum = 0, i, p, k;
  for (i = 0; i < 50000; i++) sum = plainAdd(sum, i & 7);
  for (i = 0; i < 12500; i++) { p = new PlainPoint(i, i + 1); sum += p.norm() & 1; }
  var counter = (function () { var n = 0; return function () { return ++n; }; })();
  for (i = 0; i < 25000; i++) sum += counter() & 1;
  var bag = {a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8};
  for (i = 0; i < 5000; i++) for (k in bag) sum += bag[k];
  plainTotal += sum;
}
var prepare_plain = noop;
// plain's splits.
function gread1Round() { var f, i; for (i = 0; i < 500000; i++) f = plainAdd; return f; }  // a bare global read
function lcall1Round() { var a = plainAdd, sum = 0, i; for (i = 0; i < 500000; i++) sum = a(sum, i & 7); return sum; }
function gcall1Round() { var sum = 0, i; for (i = 0; i < 500000; i++) sum = plainAdd(sum, i & 7); return sum; }
function newp1Round() { var P = PlainPoint, s = 0, i, p; for (i = 0; i < 125000; i++) { p = new P(i, i + 1); s += p.norm() & 1; } return s; }
function closure1Round() { var counter = (function () { var n = 0; return function () { return ++n; }; })(), s = 0, i; for (i = 0; i < 250000; i++) s += counter() & 1; return s; }
function forin1Round() { var bag = {a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8}, s = 0, i, k; for (i = 0; i < 50000; i++) for (k in bag) s += bag[k]; return s; }
function gbuiltin1Round() { var f, i; for (i = 0; i < 500000; i++) f = Math; return f; }  // an engine global
var gvar = 1;
function gvar1Round() { var f = 0, i; for (i = 0; i < 500000; i++) f += gvar; return f; }
function gwrite1Round() { var i; for (i = 0; i < 500000; i++) gvar = i; }
function gmiss1Round() { var n = 0, i; for (i = 0; i < 500000; i++) if (typeof nothingHere === 'undefined') n++; return n; }
function gdoc1Round() { var f, i; for (i = 0; i < 500000; i++) f = document; return f; }  // a Window member, bare
var prepare_gread1 = noop, prepare_lcall1 = noop, prepare_gcall1 = noop, prepare_newp1 = noop,
    prepare_closure1 = noop, prepare_forin1 = noop, prepare_gbuiltin1 = noop, prepare_gvar1 = noop,
    prepare_gwrite1 = noop, prepare_gmiss1 = noop, prepare_gdoc1 = noop;

// window: the same shape of work, every name read and written on the window.
window.winTotal = 0;
window.winAdd = function (a, b) { return a + b; };
globalThis.winBag = {a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8};
self.winCount = 0;
this.winStep = 1;
function windowRound() {
  var i, k;
  window.winSum = 0;
  for (i = 0; i < 50000; i++) window.winSum = window.winAdd(window.winSum, i & 7);
  for (i = 0; i < 25000; i++) globalThis.winCount = globalThis.winCount + self.winStep;
  for (i = 0; i < 25000; i++) self.winSum += self.winCount & 1;
  for (i = 0; i < 5000; i++) for (k in globalThis.winBag) window.winSum += globalThis.winBag[k];
  window.winTotal += window.winSum;
}
var prepare_window = noop;
// window's splits.
function wget1Round() { var f, i; for (i = 0; i < 200000; i++) f = window.winStep; return f; }
function wset1Round() { var i; for (i = 0; i < 200000; i++) window.winCount = i; }
function wdoc1Round() { var f, i; for (i = 0; i < 200000; i++) f = window.document; return f; }        // a getter
function wproto1Round() { var f, i; for (i = 0; i < 200000; i++) f = window.addEventListener; return f; } // on the chain
function wbare1Round() { var f, i; for (i = 0; i < 200000; i++) f = window; return f; }                  // `window` itself
var prepare_wget1 = noop, prepare_wset1 = noop, prepare_wdoc1 = noop, prepare_wproto1 = noop, prepare_wbare1 = noop;

// dom: the DOM's accessors.
var work = document.getElementById('work');
function domRound() {
  var i, el, n = 0;
  for (i = 0; i < 5000; i++) if (document.getElementById('out')) n++;
  for (i = 0; i < 500; i++) {
    el = document.createElement('span');
    el.textContent = 'item ' + i;
    work.appendChild(el);
  }
  for (el = work.firstChild; el; el = el.nextSibling) n += el.textContent.length & 1;
  while (work.firstChild) work.removeChild(work.firstChild);
  return n;
}
var prepare_dom = noop;
// dom's splits: the same work with `document` and `work` held in locals.
function dlocal1Round() {
  var d = document, w = work, i, el, n = 0;
  for (i = 0; i < 5000; i++) if (d.getElementById('out')) n++;
  for (i = 0; i < 500; i++) { el = d.createElement('span'); el.textContent = 'item ' + i; w.appendChild(el); }
  for (el = w.firstChild; el; el = el.nextSibling) n += el.textContent.length & 1;
  while (w.firstChild) w.removeChild(w.firstChild);
  return n;
}
function dgid1Round() { var d = document, n = 0, i; for (i = 0; i < 50000; i++) if (d.getElementById('out')) n++; return n; }
function dacc1Round() { var w = work, n = 0, i; for (i = 0; i < 200000; i++) if (w.firstChild === null) n++; return n; }
var prepare_dlocal1 = noop, prepare_dgid1 = noop, prepare_dacc1 = noop;

// cb: callbacks, one timer a round (the P5's f72-cb1 shape; the page's
// 50-timer chain rides the clock and is its own part there).
var TIMERS = 1, EVENTS = 5000, THENS = 5000, MICROTASKS = 5000;
function cbRound() {
  var target = document.createElement('div'), heard = 0;
  target.addEventListener('ping', function () { heard++; });
  for (var i = 0; i < EVENTS; i++) target.dispatchEvent(new Event('ping'));
  var p = Promise.resolve(0);
  for (i = 0; i < THENS; i++) p = p.then(function (v) { return v + 1; });
  p.then(function () {
    var left = MICROTASKS;
    function micro() { if (--left > 0) queueMicrotask(micro); else timers(); }
    queueMicrotask(micro);
  });
  function timers() {
    var left = TIMERS;
    function tick() { if (--left > 0) setTimeout(tick, 0); }
    setTimeout(tick, 0);
  }
}
var prepare_cb = noop;
// cb's splits.
function evt1Round() { var t = document.createElement('div'), h = 0; t.addEventListener('ping', function () { h++; }); for (var i = 0; i < 20000; i++) t.dispatchEvent(new Event('ping')); }
function evnew1Round() { var e; for (var i = 0; i < 20000; i++) e = new Event('ping'); return e; }
function then1Round() { var p = Promise.resolve(0); for (var i = 0; i < 20000; i++) p = p.then(function (v) { return v + 1; }); }
function micro1Round() { var left = 20000; function micro() { if (--left > 0) queueMicrotask(micro); } queueMicrotask(micro); }
function timer1Round() { var left = 200; function tick() { if (--left > 0) setTimeout(tick, 0); } setTimeout(tick, 0); }
// ctimer1: timer1's chain armed in a frame's window, so with the switch on
// each tick is the frame's timer, fired on the frame's binding as yonder's
// turns fire it (frames_cost.c, drain_timers); with the switch off the
// iframe has no window and the chain is the page's own, timer1's. Its
// on/off is a frame's timer against the page's.
var frameWindow = null;
function prepare_ctimer1() { var f = document.createElement('iframe'); document.body.appendChild(f); frameWindow = f.contentWindow; }
function ctimer1Round() { var w = frameWindow || window, left = 200; function tick() { if (--left > 0) w.setTimeout(tick, 0); } w.setTimeout(tick, 0); }
// The host's dispatches (frames_cost.c's host* parts): one listener at
// window, and two, each called once a dispatch.
function prepare_hostevt1() { var h = 0; window.addEventListener('ping', function () { h++; }); }
function prepare_hostevt2() { var h = 0; window.addEventListener('ping', function () { h++; }); window.addEventListener('ping', function () { h++; }); }
var prepare_evt1 = noop, prepare_evnew1 = noop, prepare_then1 = noop, prepare_micro1 = noop, prepare_timer1 = noop;
// The settings frame: one microtask whose callback makes 1000 plain calls,
// beside the same microtask making none, and the same calls made by the
// round's own script. scope1k less scope0 is what the calls cost inside a
// callback's settings scope, so a mode that charges every call in a scope
// shows it there, one that charges the callback shows it in scope0, and
// direct1k is the calls outside any callback.
function thousandCalls() { var f = plainAdd, s = 0, i; for (i = 0; i < 1000; i++) s = f(s, i & 7); return s; }
function scope1kRound() { queueMicrotask(thousandCalls); }
function scope0Round() { queueMicrotask(noop); }
function direct1kRound() { return thousandCalls(); }
var prepare_scope1k = noop, prepare_scope0 = noop, prepare_direct1k = noop;

// misses: names the window lacks, on a document of NAMED elements with ids;
// and protoread/objread, names that live past the window's named
// properties on its chain, on the same document.
var NAMED = 3000, MISSES = 2000, missHeard = 0;
function makeNamed() {
  var named = document.getElementById('named');
  for (var i = 0; i < NAMED; i++) { var el = document.createElement('span'); el.id = 'named' + i; named.appendChild(el); }
}
function missdotRound() { for (var i = 0; i < MISSES; i++) if (window.noSuchFeature === undefined) missHeard++; }
function misstypeofRound() { for (var i = 0; i < MISSES; i++) if (typeof noSuchFeature === 'undefined') missHeard++; }
function missinRound() { for (var i = 0; i < MISSES; i++) if (!('noSuchFeature' in window)) missHeard++; }
function protoreadRound() { var f; for (var i = 0; i < MISSES; i++) f = addEventListener; return f; }
function objreadRound() { var f; for (var i = 0; i < MISSES; i++) f = window.hasOwnProperty; return f; }
var prepare_missdot = makeNamed, prepare_misstypeof = makeNamed, prepare_missin = makeNamed,
    prepare_protoread = makeNamed, prepare_objread = makeNamed;
// The misses again on a document of 30 named elements: what a miss costs
// should not follow the document's size.
function makeNamed30() { NAMED = 30; makeNamed(); }
var missdot30Round = missdotRound, misstypeof30Round = misstypeofRound, missin30Round = missinRound;
var prepare_missdot30 = makeNamed30, prepare_misstypeof30 = makeNamed30, prepare_missin30 = makeNamed30;
// churn: 3000 elements with ids made, inserted and removed a round, on the
// named document with the window's name index built (one miss first) where
// the switch makes one: what keeping the index costs the DOM.
function churnRound() {
  var d = document, w = work, i, el;
  for (i = 0; i < 3000; i++) { el = d.createElement('span'); el.id = 'churn' + i; w.appendChild(el); }
  while (w.firstChild) w.removeChild(w.firstChild);
}
var prepare_churn = function () { makeNamed(); if (window.noSuchFeature === undefined) missHeard++; };
// churn1, churn40: the same churn beside 1 and 40 live frames (iframes in the
// body, each touched, so the on mode's hook gives each a context): what the
// switch's watch for a frame's removal costs the DOM when every removal is of
// something else. With the switch off the iframes are there and hold none.
// The watch passes over a removed leaf at once, so churnk and churnk40 give
// each element a text child: a removal the watch must climb for.
function makeFrames(n) {
  for (var i = 0; i < n; i++) { var f = document.createElement('iframe'); f.name = 'frame' + i; document.body.appendChild(f); f.contentWindow; }
  prepare_churn();
}
var churn1Round = churnRound, churn40Round = churnRound;
var prepare_churn1 = function () { makeFrames(1); }, prepare_churn40 = function () { makeFrames(40); };
function churnkRound() {
  var d = document, w = work, i, el;
  for (i = 0; i < 3000; i++) { el = d.createElement('span'); el.id = 'churn' + i; el.textContent = 'k'; w.appendChild(el); }
  while (w.firstChild) w.removeChild(w.firstChild);
}
var churnk40Round = churnkRound;
var prepare_churnk = prepare_churn, prepare_churnk40 = prepare_churn40;
// listset, listempty: a list of 3000 items given by innerHTML, the shape a
// page uses to show results. listset assigns it over the last round's list,
// which is one removal of 3000 items and one drained fragment; listempty
// assigns it into an empty element and empties it with textContent, so the
// round's one removal from the document is the emptying. Each beside 0 and
// 40 live frames.
var LIST = new Array(3001).join('<li>item</li>');
function listsetRound() { work.innerHTML = LIST; }
function listemptyRound() { work.innerHTML = LIST; work.textContent = ''; }
var listset40Round = listsetRound, listempty40Round = listemptyRound;
var prepare_listset = prepare_churn, prepare_listempty = prepare_churn;
var prepare_listset40 = prepare_churn40, prepare_listempty40 = prepare_churn40;
// detached, detached40: the list assigned into an element in no document and
// emptied there, so each removal is from a parent that is not connected.
function detachedRound() { var d = document.createElement('ul'); d.innerHTML = LIST; d.textContent = ''; }
var detached40Round = detachedRound, prepare_detached = prepare_churn, prepare_detached40 = prepare_churn40;
// churnu1, listsetu1: the churn and listset shapes beside ONE iframe nobody
// touches, so it holds no context in any mode: what a page that owns an
// iframe pays for keeping libhtml's placement stamp (each placement walks
// the subtree it moves while the document owns an iframe) and for the
// host's frame turn (frames_cost.c's frames_follow).
function makeUntouched(n) {
  for (var i = 0; i < n; i++) { var f = document.createElement('iframe'); f.name = 'frame' + i; document.body.appendChild(f); }
  prepare_churn();
}
var churnu1Round = churnRound, listsetu1Round = listsetRound;
var prepare_churnu1 = function () { makeUntouched(1); }, prepare_listsetu1 = prepare_churnu1;
// touched: an element's id changed and the new name read at once, on the
// same document and index: what reading a name a change has just touched
// costs, which is one walk of the document for that name where the switch
// keeps an index. touched30 does it on 30 named elements, so the two show
// how much of it follows the document's size.
var TOUCHES = 200;
function touchedRound() {
  var home = 'named' + (NAMED >> 1), el = document.getElementById(home), seen = 0, i, name;
  for (i = 0; i < TOUCHES; i++) { name = 'touched' + (i & 1); el.id = name; if (window[name] === el) seen++; }
  el.id = home;
  return seen;
}
var prepare_touched = prepare_churn, touched30Round = touchedRound;
var prepare_touched30 = function () { makeNamed30(); if (window.noSuchFeature === undefined) missHeard++; };
// attr: an element's attributes set, a new value and the value it has, a
// round of each, on a div: what the attribute verb's iframe `src` test
// costs every other element (libhtml tests the tag before any name).
// attrsrc: the same on an untouched iframe's `src`, each set marking it
// (os64_html_iframe_navigate_marked): what a mark costs.
var ATTRS = 3000, ATTR_VALUES = ['v0', 'v1', 'v2', 'v3', 'v4', 'v5', 'v6', 'v7'];
var attrTarget = null;
function attrRound() {
  var el = attrTarget, i;
  for (i = 0; i < ATTRS; i++) { el.setAttribute('data-n', ATTR_VALUES[i & 7]); el.setAttribute('title', 't'); }
}
function attrsrcRound() {
  var el = attrTarget, i;
  for (i = 0; i < ATTRS; i++) { el.setAttribute('src', ATTR_VALUES[i & 7]); el.setAttribute('src', ATTR_VALUES[i & 7]); }
}
var prepare_attr = function () { attrTarget = document.createElement('div'); work.appendChild(attrTarget); };
var prepare_attrsrc = function () { attrTarget = document.createElement('iframe'); document.body.appendChild(attrTarget); };
