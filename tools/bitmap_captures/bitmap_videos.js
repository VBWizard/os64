/* What drawImage and createImageBitmap do with a video in each of its states.
 * The clips' twenty pictures, ten a second, each say their number n: the left
 * half is grey 5 + 11.65n and the right half its mirror. The other origin is
 * the same files served at the next port, which allows a request whose address
 * says `?cors=*`. The rows are POSTed to `rows` beside this page, and shown. */
var out = [], other =location.protocol + '//' + location.hostname + ':' + (+location.port + 1) + '/';
function say(q, a) { out.push(q + '|' + a); }
function wait(t, e, ms) { return new Promise(function (ok) { var d = false; function f(x) { if (!d) { d = true; ok(x); } } t.addEventListener(e, function () { f(e); }, { once: true }); setTimeout(function () { f('no ' + e); }, ms || 4000); }); }
function sleep(ms) { return new Promise(function (ok) { setTimeout(ok, ms); }); }
function frame(p) { return Math.round((p[0] - 5) / 11.65); }
function px(x, X, Y) { var d = x.getImageData(X, Y, 1, 1).data; return [d[0], d[1], d[2], d[3]]; }
function canvas(w, h) { var c = document.createElement('canvas'); c.width = w; c.height = h; return c.getContext('2d'); }
/* the whole picture on a 200x200 canvas: which frame, and how large it is */
function draw(v) {
    var x = canvas(200, 200), r;
    try { r = x.drawImage(v, 0, 0); } catch (e) { return 'throws ' + e.name; }
    return seen(x);
}
function seen(x) {
    try {
        var a = px(x, 4, 4); if (!a[3]) return 'nothing drawn';
        var d = x.getImageData(0, 0, 200, 200).data, w = 0, h = 0;
        for (var i = 0; i < 200; i++) { if (d[(4 * 200 + i) * 4 + 3]) w = i + 1; if (d[(i * 200 + 4) * 4 + 3]) h = i + 1; }
        return 'frame ' + frame(a) + ', ' + w + 'x' + h + ', right ' + (px(x, w - 4, 4)[0] > a[0] ? 'brighter' : 'darker');
    } catch (e) { return 'tainted ' + e.name; }
}
function bitmap(v, a) {
    var p; try { p = a ? createImageBitmap.apply(window, [v].concat(a)) : createImageBitmap(v); } catch (e) { return Promise.resolve('throws ' + e.name); }
    return p.then(function (b) { var x = canvas(200, 200); x.drawImage(b, 0, 0); return b.width + 'x' + b.height + ' ' + seen(x); }, function (e) { return 'rejects ' + e.name + ': ' + e.message; });
}
async function both(q, v) { var d = draw(v), t = ' [rs ' + v.readyState + ' ns ' + v.networkState + ' ' + v.videoWidth + 'x' + v.videoHeight + (v.seeking ? ' seeking' : '') + (v.ended ? ' ended' : '') + ']'; var b = bitmap(v); say(q + ', drawImage', d + t); say(q + ', createImageBitmap', await b); }
function video(src, more) { var v = document.createElement('video'); v.muted = true; for (var k in more || {}) v[k] = more[k]; if (src) v.src = src; if (!v.out) document.body.prepend(v); return v; }
/* Chrome's first picture reaches the canvas a moment after canplay, and only in the document */
async function ready(v) { var e = await wait(v, 'canplay'); await sleep(250); return e; }
var asks = [
async function () { await both('no src', video()); },
async function () { var v = video('steps.mp4'); await both('src just set', v); await wait(v, 'loadedmetadata'); await both('at loadedmetadata', v); await wait(v, 'loadeddata'); await both('at loadeddata', v); },
async function () { var v = video('steps.mp4', { preload: 'none' }); await sleep(200); await both('preload none', v); },
async function () { var v = video('steps.mp4', { preload: 'metadata' }); await wait(v, 'loadedmetadata'); await sleep(400); await both('preload metadata, later', v); },
async function () {
    var v = video('steps.mp4', { out: true }); await wait(v, 'canplay'); await both('at canplay, never in the document', v); await sleep(250); await both('a moment later, never in the document', v);
    document.getElementById('here').appendChild(v); await sleep(100); await both('in the document', v);
    v.width = 128; v.height = 30; await both('width=128 height=30 attributes', v);
    v.style.display = 'none'; await both('display none', v); v.style.display = '';
    var p = wait(v, 'seeked'); v.currentTime = 1.05; await both('just asked to seek to 1.05', v); await p; await both('seeked to 1.05', v);
    p = wait(v, 'seeking'); var q = wait(v, 'seeked'); v.currentTime = 0.35; await p; await both('at seeking, to 0.35', v); await q; await both('seeked to 0.35', v);
    q = wait(v, 'seeked'); v.currentTime = 99; await q; await both('seeked past the end', v);
    q = wait(v, 'seeked'); v.currentTime = 1.7; await q; q = wait(v, 'ended'); v.play().catch(function () { }); say('played to its end', await q); await both('at ended', v); await sleep(300); await both('after ended', v);
    v.remove(); await both('taken out of the document', v);
    var e = wait(v, 'emptied'); v.src = 'steps.mp4?2'; await e; await both('at emptied, a new src', v); await wait(v, 'canplay'); await both('the new src, at canplay', v); await sleep(250); await both('the new src, later', v);
    v.removeAttribute('src'); v.load(); await both('src taken away and load()', v); await sleep(100); await both('src taken away, later', v);
},
async function () {
    var v = video('steps.mp4'); document.body.appendChild(v); await wait(v, 'canplay'); await v.play().catch(function () { });
    await sleep(700); var t = v.currentTime, d = draw(v), t2 = v.currentTime, n = +/frame (\d+)/.exec(d)[1];
    say('playing, the frame drawn is the one of now, to two', Math.abs(n - t * 10) <= 2.2);
    say('playing, twice in a task', draw(v) === d);
    var b = bitmap(v); v.pause(); say('playing, the bitmap is the picture of its call, to two', Math.abs(+/frame (\d+)/.exec(await b)[1] - n) <= 1);
    var p1 = draw(v); await sleep(300); say('paused, drawn twice 300 ms apart', p1 === draw(v)); say('paused, currentTime against the frame, to two', Math.abs(+/frame (\d+)/.exec(p1)[1] - v.currentTime * 10) <= 2.2);
},
async function () { var v = video('gone.mp4'); await wait(v, 'error'); await both('a file that is not there', v); },
async function () { var v = video('steps.mp4'); await ready(v); var e = wait(v, 'error'); v.src = 'gone.mp4'; await e; await both('an error after a picture', v); },
async function () { var v = video('sound.mp4'); await ready(v); await both('a sound alone', v); },
async function () { var a = new Audio('sound.mp4'); await wait(a, 'canplay'); say('an audio element, drawImage', draw(a)); say('an audio element, createImageBitmap', await bitmap(a)); },
async function () { var v = video('wide.mp4'); await ready(v); await both('pixels twice as wide as tall', v); say('pixels twice as wide, a crop of 10,0,20,10', await bitmap(v, [10, 0, 20, 10])); },
async function () { var v = video('turned.mp4'); await ready(v); await both('a turned one', v); var x = canvas(200, 200); x.drawImage(v, 0, 0); say('a turned one, its corners', [px(x, 4, 4)[0], px(x, 44, 4)[0], px(x, 4, 60)[0], px(x, 44, 60)[0]].map(function (n) { return n > 128 ? 'light' : 'dark'; }).join()); },
async function () { var v = video(other + 'steps.mp4'); await ready(v); await both('another origin', v); var x = canvas(9, 9); x.drawImage(v, 0, 0); try { x.canvas.toDataURL(); say('another origin, toDataURL', 'given'); } catch (e) { say('another origin, toDataURL', e.name); } },
async function () { var v = video('', { crossOrigin: 'anonymous' }); v.src = other + 'steps.mp4?cors=*'; await ready(v); await both('another origin, crossOrigin, allowed', v); },
async function () { var v = video(other + 'steps.mp4?cors=*'); await ready(v); await both('another origin, no crossOrigin, allowed', v); },
async function () { var v = video('', { crossOrigin: 'anonymous' }); v.src = other + 'steps.mp4'; await wait(v, 'error'); await both('another origin, crossOrigin, not allowed', v); },
async function () { var b = await (await fetch('steps.mp4')).blob(), v = video(URL.createObjectURL(b)); await ready(v); await both('a blob: address', v); },
async function () {
    if (typeof MediaSource === 'undefined') return say('fed by MediaSource', 'no MediaSource');
    var b = await (await fetch('frag.mp4')).arrayBuffer(), m = new MediaSource(), v = video(URL.createObjectURL(m)); await wait(m, 'sourceopen');
    var s = m.addSourceBuffer('video/mp4; codecs="avc1.64000a"'); s.appendBuffer(b); await wait(s, 'updateend'); if (v.readyState < 2) await wait(v, 'loadeddata'); await sleep(250); await both('fed by MediaSource', v);
},
async function () {
    var v = video('steps.mp4', { poster: 'x.png' }); await ready(v); await both('a poster shown', v);
    var q = wait(v, 'seeked'); v.currentTime = 0.55; await q; await both('a poster, after a seek', v); await v.play().catch(function () { }); await sleep(300); v.pause(); say('a poster, played and paused', draw(v).replace(/frame \d+/, 'a frame'));
    v = video('steps.mp4'); await ready(v);
    var x = canvas(200, 200); x.drawImage(v, 10, 0, 40, 48, 5, 5, 80, 96); say('drawImage with nine arguments, left and right', [frame(px(x, 9, 9)), px(x, 80, 9)[0] > 128, px(x, 90, 9)[3]].join());
    x = canvas(200, 200); x.drawImage(v, 0, 0, 100, 100); say('drawImage with five', [frame(px(x, 9, 9)), px(x, 99, 99)[3], px(x, 101, 9)[3]].join());
    x = canvas(200, 200); x.drawImage(v, 60, 0, 40, 48, 0, 0, 40, 48); say('a part past its edge', [px(x, 2, 9)[3], px(x, 5, 9)[3]].join());
    say('a resize', await bitmap(v, [{ resizeWidth: 32, resizeHeight: 24 }])); say('flipY', await bitmap(v, [{ imageOrientation: 'flipY' }]));
    say('a crop of no width', await bitmap(v, [0, 0, 0, 4])); say('resizeWidth 0', await bitmap(v, [{ resizeWidth: 0 }]));
    var y = canvas(200, 200), g; try { g = y.createPattern(v, 'repeat'); y.fillStyle = g; y.fillRect(0, 0, 200, 200); say('createPattern', String(g) + ' ' + frame(px(y, 4, 4)) + ' ' + frame(px(y, 68, 4))); } catch (e) { say('createPattern', 'throws ' + e.name); }
    try { g = canvas(9, 9).createPattern(video(), 'repeat'); say('createPattern, no src', String(g)); } catch (e) { say('createPattern, no src', 'throws ' + e.name); }
}];
(async function () {
    for (var i = 0; i < asks.length; i++) { try { await Promise.race([asks[i](), sleep(20000).then(function () { say('ask ' + i, 'NO END'); })]); } catch (e) { say('ask ' + i, 'BROKE ' + e.name + ' ' + e.message); } }
    fetch('rows', { method: 'POST', body: out.join('\n') + '\n' }).then(function () { document.title = 'done'; });
    document.body.appendChild(document.createElement('pre')).textContent = out.join('\n');
})();
