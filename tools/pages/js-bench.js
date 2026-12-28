// js-bench.js: the parts of js-bench.html (whose comment says what each
// part prices and how to run the set), one part a page. A page names its
// part in JS_BENCH_PART before loading this file; "all" runs every part in
// the one page, for a person.
//
// A part runs rounds of fixed work, a task each, up to ROUNDS rounds, and
// starts no round that its slowest round so far says would end past
// BUDGET_MS from the part's start; the first round always runs. The budget
// is what lets `yonder --exit-when-loaded` see the set through: it leaves a
// page that has gone 3 s with no job coming back, and timers are not jobs,
// so a part, which runs on timers alone, has to report and move on inside
// that. A round is therefore sized to stay well under the budget under
// QEMU with the switch on. `timers` runs once and `startup` is one sample
// (each says why). A part says `RESULT <part> <ms> (median round <ms>)`,
// the rounds' sum and the median, into the <pre> and to console.log, then
// goes to the next part's page. The last part says `RESULT done`.
var ROUNDS = 10, BUDGET_MS = 1500;
var ORDER = ['plain', 'window', 'dom', 'callbacks', 'timers', 'misses-dot', 'misses-typeof',
             'misses-in', 'protoread', 'gdoc', 'sinks', 'startup'];
var out = document.getElementById('out');
function say(line) {
  out.textContent += line + '\n';
  console.log(line);
}
function pageOf(part) { return part === 'plain' ? 'js-bench.html' : 'js-bench-' + part + '.html'; }

// plain: bare identifiers, calls, methods, closures and property loops.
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

// callbacks: one chain of events, promise reactions and microtasks a round,
// timed from the round's start to the last callback, and one timer to end
// it; timers: a chain of TIMERS setTimeout(0)s, which rides the clock.
var TIMERS = 50, EVENTS = 5000, THENS = 5000, MICROTASKS = 5000;
function callbacksRound(done) {
  var start = performance.now();
  var target = document.createElement('div'), heard = 0;
  target.addEventListener('ping', function () { heard++; });
  for (var i = 0; i < EVENTS; i++) target.dispatchEvent(new Event('ping'));
  if (heard !== EVENTS) say('callbacks: heard ' + heard + ' of ' + EVENTS + ' events');
  var p = Promise.resolve(0);
  for (i = 0; i < THENS; i++) p = p.then(function (v) { return v + 1; });
  p.then(function () {
    var left = MICROTASKS;
    function micro() {
      if (--left > 0) queueMicrotask(micro);
      else setTimeout(function () { done(performance.now() - start); }, 0);
    }
    queueMicrotask(micro);
  });
}
function timersRound(done) {
  var start = performance.now(), left = TIMERS;
  function tick() { if (--left > 0) setTimeout(tick, 0); else done(performance.now() - start); }
  setTimeout(tick, 0);
}

// misses: names the window lacks, read as feature detection reads them, on
// a document of NAMED elements with ids; protoread: a name the window has
// on its prototype chain, past its named properties, on the same document;
// gdoc: `document`, a Window member, read bare. With the switch on a miss
// walks all NAMED elements, so MISSES is what keeps a round inside the
// budget under QEMU.
var NAMED = 3000, MISSES = 500;
function makeNamed() {
  var named = document.getElementById('named');
  for (var i = 0; i < NAMED; i++) {
    var el = document.createElement('span');
    el.id = 'named' + i;
    named.appendChild(el);
  }
}
function missed(spelling, n) { if (n !== MISSES) say(spelling + ': ' + n + ' of ' + MISSES + ' lookups missed'); }
function missDotRound() { var n = 0; for (var i = 0; i < MISSES; i++) if (window.noSuchFeature === undefined) n++; missed('misses-dot', n); }
function missTypeofRound() { var n = 0; for (var i = 0; i < MISSES; i++) if (typeof noSuchFeature === 'undefined') n++; missed('misses-typeof', n); }
function missInRound() { var n = 0; for (var i = 0; i < MISSES; i++) if (!('noSuchFeature' in window)) n++; missed('misses-in', n); }
function protoreadRound() {
  var f, i;
  for (i = 0; i < MISSES; i++) f = addEventListener;
  for (i = 0; i < MISSES; i++) f = window.hasOwnProperty;
  return f;
}
function gdocRound() { var f; for (var i = 0; i < 100000; i++) f = document; return f; }

// sinks: the members Trusted Types may be asked about, on a page that asks
// for nothing: what the question costs a page that never meets a policy.
function sinksRound() {
  var i, n = 0, el = document.createElement('div');
  for (i = 0; i < 2000; i++) el.innerHTML = 'item';
  for (i = 0; i < 5000; i++) el.setAttribute('title', 'item');
  for (i = 0; i < 2000; i++) el.setAttribute('onclick', '1');
  for (i = 0; i < 2000; i++) n += (0, eval)('1');
  return n;
}

var SYNC = {plain: plainRound, window: windowRound, dom: domRound, 'misses-dot': missDotRound,
            'misses-typeof': missTypeofRound, 'misses-in': missInRound, protoread: protoreadRound,
            gdoc: gdocRound, sinks: sinksRound};
var ASYNC = {callbacks: callbacksRound, timers: timersRound};
// The timers' chain rides the clock, so one run says all it can.
var ONCE = {timers: 1};
var NAMED_PARTS = {'misses-dot': 1, 'misses-typeof': 1, 'misses-in': 1, protoread: 1};

function median(list) {
  var s = list.slice().sort(function (a, b) { return a - b; });
  return s[s.length >> 1];
}
function report(name, rounds) {
  var sum = 0;
  for (var i = 0; i < rounds.length; i++) sum += rounds[i];
  say('RESULT ' + name + ' ' + sum.toFixed(1) + ' (median round ' + median(rounds).toFixed(1) + ')');
}
function enough(name, rounds, began) {
  var slowest = Math.max.apply(null, rounds);
  return rounds.length >= (ONCE[name] ? 1 : ROUNDS) ||
    performance.now() - began + slowest > BUDGET_MS;
}
function runPart(name, next) {
  var rounds = [], began = performance.now();
  if (NAMED_PARTS[name] && !document.getElementById('named0')) makeNamed();
  function finish() { report(name, rounds); setTimeout(next, 0); }
  function one() {
    if (ASYNC[name]) {
      ASYNC[name](function (ms) { rounds.push(ms); if (enough(name, rounds, began)) finish(); else setTimeout(one, 0); });
      return;
    }
    var t = performance.now();
    SYNC[name]();
    rounds.push(performance.now() - t);
    if (enough(name, rounds, began)) finish(); else setTimeout(one, 0);
  }
  setTimeout(one, 0);
}

// startup: from the navigation's start to the page's first script, on a
// page of paragraphs (js-bench-startup.html), which takes in the fetch,
// the parse and the making of the page's realm and binding. One sample a
// run, since a sample is a load and a file: page keeps nothing across one
// (its address's fragment does not reach `location`, DEBTS.md); the page's
// record says when it arrived (`arrived after`). On the "all" page the
// sample is that page's own.
function startupPart(next) {
  report('startup', [JS_BENCH_STARTUP]);
  setTimeout(next, 0);
}

function done() { say('RESULT done'); }
function nextOf(part) {
  var i = ORDER.indexOf(part);
  if (JS_BENCH_PART === 'all')
    return i + 1 < ORDER.length ? function () { run(ORDER[i + 1]); } : done;
  if (i + 1 >= ORDER.length) return done;
  return function () { location.href = pageOf(ORDER[i + 1]); };
}
function run(part) {
  if (part === 'startup') startupPart(nextOf(part));
  else runPart(part, nextOf(part));
}

addEventListener('load', function () {
  var first = JS_BENCH_PART === 'all' ? ORDER[0] : JS_BENCH_PART;
  if (first === ORDER[0])
    say('js-bench: up to ' + ROUNDS + ' rounds a part, at least 1, within ' + BUDGET_MS + ' ms');
  run(first);
});
