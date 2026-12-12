#!/usr/bin/env python3
"""Origins for window.open's acceptance, on 127.0.0.1 only, logging what
each request carried (WINDOW_OPEN.md § 7 and § WO.4b, as built).

    tools/window_open_serve.py [--port 8741] [--https]

The opener's origin is http://a.test:<port> and the window's is
http://b.test:<port+1>; the guest names both through its hosts file
(`a.test 10.0.2.2` and `b.test 10.0.2.2` in /home/hosts), which makes them
two sites as well as two origins. With --https, https://example.test on
<port+2> and <port+3> are served too (`example.test 10.0.2.2`), with the
in-tree fixture leaf (test_os64get_https_peer.py's): a guest trusts it
only through a tls.conf naming the fixture root, and that file and the
root belong in a TEST VM's own copy of /home, written by the run's boot
script, and nowhere else (never disk/, the image's /etc, or a staged
file).

Each request is one line on stdout: the origin served, the path, and the
Referer and Sec-Fetch-* headers it arrived with ("-" for one absent). A
cookie's value is never printed: a request that should carry one prints
whether it did, and whether it was the value the fixture set.

The pages, in the order WINDOW_OPEN.md's acceptance runs them. Each
first window opens at a press of the page's Open button (PRESS says why);
a window that opens another does so unpressed, and is asked about.

  a.test /opener.html   the WO.3 navigations: opens b.test /child.html,
                        sends it to /child2.html, which sends its opener
                        to a.test /after.html.
  a.test /login.html    the sign-in: opens b.test /idp.html, which goes to
                        a.test /callback.html; its response sets a session
                        cookie `sid`, its script sets `js=1`, posts "done"
                        and closes; the opener's handler fetches /api at
                        once. `?p`: a persistent cookie replaced by one of
                        the same length, in the same second.
  a.test /login-port.html?way=1|2
                        the sign-in with a MessagePort: opens b.test
                        /idp-port.html, which goes to a.test
                        /callback-port.html (setting `sid` as /callback.html
                        does). Way 1: the callback says it is ready, the
                        opener hands it a port, and the completion comes
                        back on that port. Way 2: the callback hands the
                        opener a port, the opener answers on it, and the
                        completion comes back on it. The opener's handler
                        fetches /api at the completion, as /login.html's does.
  a.test /three.html    three windows: opens b.test /middle.html, which
                        opens a.test /third.html; the third sets a cookie
                        and posts to its opener, which posts to its own;
                        the first fetches /api3.
  a.test /forms.html    the forms aimed at _blank (WO.5): a GET, a
                        formtarget, a script's requestSubmit, a POST (sent
                        in place), and /based.html, a page whose <base
                        target> is _blank; each lands on b.test
                        /formed.html, which says its address and opener.
  a.test /blank.html    a window opened at '' and sent to b.test
                        /landed.html 50 ms later, while its first load
                        waits for the opener's cookies; `?first` opens it at
                        b.test /first.html instead, which is never requested
                        when the later navigation replaces it.
  <origin> /coop.html?opener=X
                        the opener policy pairs: eight popups at a time
                        (yonder's LINKS_PROCESSES), each response policy on
                        this port and the other one, first navigations and
                        then later ones; the server prints a line a case
                        and the tally against Chrome 159 (the captures in
                        tools/test_opener_policy_capture*.inc; on plain
                        http nothing is cut).
                        `&pair=Y` opens one popup answering Y and leaves
                        both windows up, for a shot; `&common` is the
                        sign-in shape, a cross-origin popup sending nothing.
"""

import argparse
import http.server
import os
import secrets
import ssl
import sys
import tempfile
import threading
import urllib.parse
from pathlib import Path

COOPS = ('unsafe-none', 'same-origin-allow-popups', 'same-origin', 'noopener-allow-popups')

# Chrome 159's answers (tools/test_opener_policy_capture*.inc): True where
# the popup is cut from its opener. First navigation, by opener policy,
# then response policy on the opener's origin and on the other one.
FIRST = {
    'unsafe-none':              (False, False, True, True, True, True, True, True),
    'same-origin-allow-popups': (False, False, False, True, True, True, True, True),
    'same-origin':              (True, True, True, True, False, True, True, True),
    'noopener-allow-popups':    (False, False, True, True, True, True, True, True),
}


def chrome_cuts(opener, when, response, same):
    """Chrome 159's answer for one case on a potentially trustworthy origin."""
    if when == 'first':
        return FIRST[opener][COOPS.index(response) * 2 + (0 if same else 1)]
    # A later navigation: the popup first lands on a policy-less page on the
    # opener's origin (which under a same-origin opener has already cut it),
    # then only the response's policy decides.
    return opener == 'same-origin' or response != 'unsafe-none'


HEAD = '<!doctype html><meta charset="utf-8">'
LINE = ("function line(t){var li=document.createElement('li');li.textContent=t;"
        "document.getElementById('out').appendChild(li);console.log(t)}")
# A page opens its window at a press of its button, never at load: under
# popups = allow the press is the page's use, which is what lets the window
# open unasked, and under ask, yonder's default, it is asked about all the
# same (WINDOW_OPEN.md, WO.5, as built). A window that opens another is
# never pressed, so that one is asked about under either.
PRESS = ('<p><button id="go">Open</button> Under <code>popups = allow</code> the press opens the '
         'window; under <code>popups = ask</code>, the default, yonder asks first, and Yes opens it.</p>')
NULL = "open answered null: windows are off, or the answer was No"


def on_press(js):
    """`js`, run once, at the first press of the page's button."""
    return ("var pressed = false;\ndocument.getElementById('go').addEventListener('click', function () {\n"
            "if (pressed) return;\npressed = true;\n" + js + "});\n")


PAGES = {
    'a': {
        '/opener.html': HEAD + """<title>opener</title>
<h1>The opener (a.test)</h1>""" + PRESS + """<ol id="out"></ol>
<script>
""" + LINE + on_press("""
var w = window.open('{b}/child.html', 'kid', 'width=460,height=320');
line(w === null ? '""" + NULL + """' : 'open: a handle');
window.addEventListener('message', function (e) {
    if (e.source !== w || e.data !== 'hello') return;
    line('the window said hello; sending it to child2.html');
    w.location = '{b}/child2.html';
});
""") + """</script>""",
        '/after.html': HEAD + """<title>after</title>
<h1>The opener, sent here by its window (a.test)</h1>
<p>opener.location brought this page. The server's log says what the
request carried.</p>""",
        '/login.html': HEAD + """<title>login</title>
<h1>Sign in (a.test)</h1>""" + PRESS + """<ol id="out"></ol><p>Type here: <input id="f"></p>
<script>
""" + LINE + on_press("""
var p = location.search.indexOf('p') >= 0;
var w = window.open('{b}/idp.html' + (p ? '?p' : ''), 'signin', 'width=420,height=300');
line(w === null ? '""" + NULL + """' : 'the sign-in window is open');
window.addEventListener('message', function (e) {
    line('origin: ' + (e.origin === '{a}' ? 'pass' : 'FAIL ' + e.origin));
    line('source: ' + (e.source === w ? 'pass' : 'FAIL'));
    fetch('/api' + (p ? '?p' : '')).then(function (r) { return r.text(); }).then(function (t) {
        line((p ? 'the request carried the new value: ' : 'the request carried both cookies: ') + t);
    });
    var until = setInterval(function () {
        if (!w.closed) return;
        clearInterval(until);
        line('w.closed: true');
        document.getElementById('f').focus();
    }, 100);
});
""") + """</script>""",
        '/callback.html': HEAD + """<title>callback</title>
<h1>Signed in (a.test)</h1>
<script>
document.cookie = 'js=1';
opener.postMessage('done', '{a}');
window.close();
</script>""",
        '/login-port.html': HEAD + """<title>login by port</title>
<h1>Sign in by a port (a.test)</h1>""" + PRESS + """<ol id="out"></ol><p>Type here: <input id="f"></p>
<script>
""" + LINE + on_press("""
var way = location.search.indexOf('way=2') >= 0 ? 2 : 1;
line('way ' + way + (way === 1 ? ': a port to the window' : ': a port from the window'));
var w = window.open('{b}/idp-port.html?way=' + way, 'signin', 'width=420,height=300');
line(w === null ? '""" + NULL + """' : 'the sign-in window is open');
// The completion comes on the port: the request, then the window's close.
// One that never comes is a FAIL by its own name; the time counts from
// the press, so it covers a question answered.
var heard = false;
setTimeout(function () { if (!heard) line('FAIL: no completion on the port within 30 s'); }, 30000);
function listen(port) {
    port.onmessage = function (e) {
        if (e.data !== 'done') return;
        heard = true;
        line('the completion came on the port: pass');
        fetch('/api').then(function (r) { return r.text(); }).then(function (t) {
            line('the request carried both cookies: ' + t);
        });
        var until = setInterval(function () {
            if (!w.closed) return;
            clearInterval(until);
            line('w.closed: true');
            document.getElementById('f').focus();
        }, 100);
    };
}
var ch = way === 1 ? new MessageChannel() : null;
if (ch) listen(ch.port1);
window.addEventListener('message', function (e) {
    line('origin: ' + (e.origin === '{a}' ? 'pass' : 'FAIL ' + e.origin));
    line('source: ' + (e.source === w ? 'pass' : 'FAIL'));
    if (way === 1) {
        if (e.data !== 'ready') return;
        w.postMessage('port', '{a}', [ch.port2]);
        line('a port went to the window');
    } else {
        if (!e.ports.length) return line('FAIL: no port came with ' + e.data);
        line('a port came from the window');
        listen(e.ports[0]);
        e.ports[0].postMessage('answer');
    }
});
""") + """</script>""",
        '/callback-port.html': HEAD + """<title>callback by port</title>
<h1>Signed in (a.test), by a port</h1><ol id="out"></ol>
<script>
""" + LINE + """
var way = location.search.indexOf('way=2') >= 0 ? 2 : 1;
function finish(port) {
    document.cookie = 'js=1';
    port.postMessage('done');
    window.close();
}
if (way === 1) {
    window.addEventListener('message', function (e) {
        if (e.origin !== '{a}' || !e.ports.length) return;
        line('a port came from the opener');
        finish(e.ports[0]);
    });
    opener.postMessage('ready', '{a}');
} else {
    var ch = new MessageChannel();
    ch.port1.onmessage = function (e) {
        if (e.data !== 'answer') return;
        line('the opener answered on the port');
        finish(ch.port1);
    };
    opener.postMessage('port', '{a}', [ch.port2]);
}
</script>""",
        '/three.html': HEAD + """<title>first</title>
<h1>The first window (a.test)</h1>""" + PRESS + """<p>The middle window opens the third with
no press, so it asks: Yes there too.</p><ol id="out"></ol>
<script>
""" + LINE + on_press("""
var w = window.open('{b}/middle.html', 'middle', 'width=420,height=300');
line(w === null ? '""" + NULL + """' : 'the middle window is open');
window.addEventListener('message', function (e) {
    line('heard ' + e.data + ' from ' + e.origin);
    fetch('/api3').then(function (r) { return r.text(); }).then(function (t) {
        line('the third window\\'s cookie reached this request: ' + t);
    });
});
""") + """</script>""",
        '/third.html': HEAD + """<title>third</title>
<h1>The third window (a.test)</h1>
<script>
document.cookie = 'k3=1';
opener.postMessage('set', '{b}');
</script>""",
        '/forms.html': HEAD + """<title>forms</title>
<h1>Forms aimed at a window (a.test)</h1>
<p>1. <form action="{b}/formed.html" target="_blank" style="display:inline">
<input name="q" value="one" size="6"> <button>Send</button></form> a GET aimed at _blank:
a window at once, never asked, with no opener.</p>
<p>2. <form action="{b}/formed.html" style="display:inline"><input type="hidden" name="q" value="two">
<button formtarget="_blank">Send in a window</button></form> a form sent in place but for
this button's formtarget.</p>
<p>3. <form id="scripted" action="{b}/formed.html" target="_blank" style="display:inline">
<input type="hidden" name="q" value="three"></form><button id="submit">The script sends it</button>
the page's script sends a form aimed at _blank: asked under ask.</p>
<p>4. <form action="{b}/formed.html" method="post" target="_blank" style="display:inline">
<input type="hidden" name="q" value="four"><button>Post</button></form> a POST aimed at _blank
is sent in this window (DEBTS.md).</p>
<p>5. <a href="/based.html">A page whose base target is _blank</a>: its link, which names no
target, opens a window.</p>
<script>
document.getElementById('submit').addEventListener('click', function () {
    document.getElementById('scripted').requestSubmit();
});
</script>""",
        '/based.html': HEAD + """<title>based</title><base target="_blank">
<h1>A page whose base target is _blank (a.test)</h1>
<p><a href="{b}/formed.html?q=based">This link names no target</a>: the base aims it at a
new window.</p>""",
        '/blank.html': HEAD + """<title>blank then</title>
<h1>A window sent elsewhere at once (a.test)</h1>""" + PRESS + """<ol id="out"></ol>
<script>
""" + LINE + on_press("""
var first = location.search.indexOf('first') >= 0;
var w = window.open(first ? '{b}/first.html' : '', first ? 'thenfirst' : 'then', 'width=420,height=300');
line(w === null ? '""" + NULL + """' : 'open: a handle');
if (w !== null) setTimeout(function () { w.location = '{b}/landed.html'; }, 50);
window.addEventListener('message', function (e) {
    if (e.source !== w) return;
    line(e.data === 'landed' ? 'the window landed the second address: pass'
                             : 'FAIL: the window loaded ' + e.data);
});
""") + """</script>""",
    },
    'b': {
        '/child.html': HEAD + """<title>child</title>
<h1>The window (b.test)</h1>
<script>if (window.opener) window.opener.postMessage('hello', '*');</script>""",
        '/child2.html': HEAD + """<title>child2</title>
<h1>The window, sent here by its opener (b.test)</h1>
<p>It now sends its opener to after.html.</p>
<script>if (window.opener) window.opener.location = '{a}/after.html';</script>""",
        '/idp.html': HEAD + """<title>sign-in</title>
<h1>The sign-in window (b.test)</h1><p>Signing in...</p>
<script>setTimeout(function () { location.href = '{a}/callback.html' + location.search; }, 1000);</script>""",
        '/idp-port.html': HEAD + """<title>sign-in by port</title>
<h1>The sign-in window (b.test)</h1><p>Signing in...</p>
<script>setTimeout(function () { location.href = '{a}/callback-port.html' + location.search; }, 1000);</script>""",
        '/middle.html': HEAD + """<title>middle</title>
<h1>The middle window (b.test)</h1><ol id="out"></ol>
<script>
""" + LINE + """
var w = window.open('{a}/third.html', 'third', 'width=380,height=260');
line(w === null ? 'open answered null' : 'the third window is open');
window.addEventListener('message', function (e) {
    line('heard ' + e.data + ' from ' + e.origin + '; passing it on');
    opener.postMessage('passed', '{a}');
});
</script>""",
        '/first.html': HEAD + """<title>first</title>
<h1>The address the window was opened at (b.test)</h1>
<script>if (window.opener) window.opener.postMessage('first.html', '*');</script>""",
        '/formed.html': HEAD + """<title>formed</title>
<h1>Where the form went (b.test)</h1><ol id="out"></ol>
<script>
""" + LINE + """
line('address: ' + location.href);
line('opener: ' + (window.opener === null ? 'none' : 'a handle'));
</script>""",
        '/landed.html': HEAD + """<title>landed</title>
<h1>The window's second address (b.test)</h1>
<script>if (window.opener) window.opener.postMessage('landed', '*');</script>""",
    },
}

LOCK = threading.Lock()
# What the fixture set, by run (a cookie's value never leaves this table).
SET = {}
# The policy pairs' reports, by run: case -> {'popup': opener_null, 'opener': closed}.
CASES = {}


def say(text):
    with LOCK:
        print(text, flush=True)


def coop_cases(me, other, run):
    """The sixteen cases of one opener, as (case, url) by batch of eight."""
    first, later = [], []
    for response in COOPS:
        for side, origin in (('same', me), ('cross', other)):
            name = 'first:%s:%s' % (response, side)
            first.append((name, '%s/popup?coop=%s&case=%s&run=%s' % (origin, response, name, run)))
            name = 'later:%s:%s' % (response, side)
            nxt = urllib.parse.quote('%s/popup?coop=%s&case=%s&run=%s' % (origin, response, name, run), safe='')
            later.append((name, '%s/nav?coop=unsafe-none&next=%s' % (me, nxt)))
    return first, later


def coop_opener(opener, me, other, run):
    first, later = coop_cases(me, other, run)
    js = 'var B=[%s,%s],run=%r,W={};' % (
        '[' + ','.join('[%r,%r]' % c for c in first) + ']',
        '[' + ','.join('[%r,%r]' % (c[0], c[1]) for c in later) + ']', run)
    js += LINE + """
function report(q) { return fetch('/report?run=' + run + '&' + q); }
function batch(n) {
    if (n >= B.length) { report('who=end'); line('done: the server prints the tally'); return; }
    line('batch ' + (n + 1) + ': eight popups');
    // An open the window refuses (its last batch's processes not all
    // reaped yet: yonder counts a window until it is) is asked again.
    function ask() {
        var left = 0;
        B[n].forEach(function (c) {
            if (W[c[0]]) return;
            W[c[0]] = window.open(c[1], 'w' + n + c[0].replace(/[^a-z]/g, ''), 'width=200,height=160');
            if (!W[c[0]]) left++;
        });
        if (left) setTimeout(ask, 1000);
    }
    ask();
    var wait = setInterval(function () {
        fetch('/count?run=' + run + '&batch=' + B[n][0][0].split(':')[0]).then(function (r) { return r.text(); })
        .then(function (t) {
            if (Number(t) < B[n].length) return;
            clearInterval(wait);
            B[n].forEach(function (c) {
                var w = W[c[0]];
                report('who=opener&case=' + c[0] + '&null=' + (w === null) + '&closed=' + (w !== null && w.closed));
            });
            setTimeout(function () {
                B[n].forEach(function (c) { var w = W[c[0]]; if (w && !w.closed) w.close(); });
                setTimeout(function () { batch(n + 1); }, 4000);
            }, 1000);
        });
    }, 1000);
}
""" + on_press('batch(0);\n')
    # Eight at a time are asked about one by one under ask, and a question
    # up refuses the rest: the pairs run under popups = allow.
    return HEAD + '<title>coop %s</title><h1>Opener policy: %s</h1>%s<ol id="out"></ol><script>%s</script>' % (
        opener, opener, PRESS, js)


POPUP = """
var run = new URLSearchParams(location.search).get('run');
var c = new URLSearchParams(location.search).get('case');
setTimeout(function () {
    var cut = window.opener === null;
    fetch('/report?run=' + run + '&who=popup&case=' + c + '&opener_null=' + cut).then(function () {
        // A cut window has nobody left to close it.
        if (cut) setTimeout(function () { window.close(); }, 500);
    });
}, 1500);
"""


def coop_pair(opener, response, other):
    return HEAD + """<title>pair</title><h1>Opener policy %s, popup answering %s</h1>
%s<ol id="out"></ol><p>Type here: <input id="f"></p><script>%s%s</script>""" % (
        opener, response, PRESS, LINE, on_press("""
var w = window.open('%s/pair-popup?coop=%s', 'pair', 'width=420,height=300');
setTimeout(function () { line('w.closed: ' + (w === null ? 'null' : w.closed)); }, 3000);
""" % (other, response)))


def coop_common(other):
    return HEAD + """<title>common</title><h1>same-origin-allow-popups, a cross-origin popup sending nothing</h1>
%s<ol id="out"></ol><script>%s""" % (PRESS, LINE) + on_press(("""
var w = window.open('%s/common-popup', 'common', 'width=420,height=300');
line(w === null ? '""" + NULL + """' : 'open: a handle');
window.addEventListener('message', function (e) {
    line('heard ' + e.data + ' from ' + e.origin + '; w.closed: ' + w.closed);
    setTimeout(function () { w.close(); }, 500);
    var until = setInterval(function () {
        if (w.closed) { clearInterval(until); line('w.closed: true'); }
    }, 100);
});
""") % other) + "</script>"


def tally(run):
    """One line a case, then the count against Chrome 159, per opener."""
    rows = CASES.get(run, {})
    by_opener = {}
    for (opener, secure, case), got in sorted(rows.items()):
        when, response, side = case.split(':')
        want = chrome_cuts(opener, when, response, side == 'same') if secure else False
        cut_popup, cut_opener = got.get('popup'), got.get('opener')
        ok = cut_popup == want and cut_opener == want
        say('coop %s %s %s: popup opener_null=%s, opener w.closed=%s, want %s: %s' % (
            run, opener, case, cut_popup, cut_opener, 'S' if want else '-', 'pass' if ok else 'FAIL'))
        n = by_opener.setdefault(opener, [0, 0, 0])
        n[0] += ok
        n[1] += 1
        n[2] += bool(cut_popup and cut_opener)
    for opener, (ok, total, severed) in sorted(by_opener.items()):
        say('coop %s %s: matches %s: %d of %d; severed %d' % (
            run, opener, 'Chrome 159' if secure_runs.get(run) else 'nothing cut', ok, total, severed))


secure_runs = {}


def handler_for(name, origins, secure):
    me = origins[name]
    other = origins[{'a': 'b', 'b': 'a', 'e': 'f', 'f': 'e'}[name]]

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def cookies(self):
            jar = {}
            for part in self.headers.get('Cookie', '').split(';'):
                if '=' in part:
                    k, v = part.strip().split('=', 1)
                    jar[k] = v
            return jar

        def send(self, body, ctype='text/html; charset=utf-8', extra=()):
            data = body.encode() if isinstance(body, str) else body
            self.send_response(200)
            self.send_header('Content-Type', ctype)
            self.send_header('Content-Length', str(len(data)))
            self.send_header('Cache-Control', 'no-store')
            for k, v in extra:
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            u = urllib.parse.urlsplit(self.path)
            path, query = u.path, u.query
            q = dict(urllib.parse.parse_qsl(query, keep_blank_values=True))
            heads = ' '.join('%s=%s' % (h.lower(), self.headers.get(h, '-'))
                             for h in ('Referer', 'Sec-Fetch-Site', 'Sec-Fetch-Mode',
                                       'Sec-Fetch-Dest', 'Sec-Fetch-User'))
            host = 'example.test:%d' % self.server.server_address[1] if name in 'ef' else '%s.test' % name
            jar = self.cookies()
            if path in ('/report', '/count'):
                return self.coop_report(path, q, host)
            say('%s %s %s' % (host, path, heads))
            extra = []
            if path == '/login.html' and 'p' in q:
                extra.append(('Set-Cookie', 'p=AAAA; Max-Age=3600; Path=/'))
            elif path in ('/callback.html', '/callback-port.html'):
                sid = secrets.token_hex(8)
                SET['sid'] = sid
                extra.append(('Set-Cookie', 'sid=%s; Path=/' % sid))
                if 'p' in q:
                    extra.append(('Set-Cookie', 'p=BBBB; Max-Age=3600; Path=/'))
                say('%s %s sets sid%s' % (host, path[:-5], ' and p (new)' if 'p' in q else ''))
            elif path == '/api':
                if 'p' in q:
                    got = {'BBBB': 'new', 'AAAA': 'old'}.get(jar.get('p'), 'absent' if 'p' not in jar else 'other')
                    say('%s /api p=%s' % (host, got))
                    return self.send('pass' if got == 'new' else 'FAIL', 'text/plain')
                sid = ('present' if jar.get('sid') == SET.get('sid') else 'other') if 'sid' in jar else 'absent'
                js = ('present' if jar.get('js') == '1' else 'other') if 'js' in jar else 'absent'
                say('%s /api sid=%s js=%s' % (host, sid, js))
                return self.send('pass' if sid == js == 'present' else 'FAIL', 'text/plain')
            elif path == '/api3':
                k3 = ('present' if jar.get('k3') == '1' else 'other') if 'k3' in jar else 'absent'
                say('%s /api3 k3=%s' % (host, k3))
                return self.send('pass' if k3 == 'present' else 'FAIL', 'text/plain')
            if path == '/coop.html':
                opener = q.get('opener', 'unsafe-none')
                if opener not in COOPS:
                    opener = 'unsafe-none'
                if 'pair' in q:
                    body = coop_pair(opener, q['pair'], other)
                elif 'common' in q:
                    body = coop_common(other)
                else:
                    run = q.get('run') or secrets.token_hex(3)
                    secure_runs[run] = secure
                    OPENERS[run] = opener
                    CASES.setdefault(run, {})
                    say('coop %s: opener %s on %s' % (run, opener, me))
                    body = coop_opener(opener, me, other, run)
                return self.send(body, extra=[('Cross-Origin-Opener-Policy', opener)])
            if path == '/nav':
                body = HEAD + '<script>location.href=%r</script>' % q.get('next', '')
                return self.send(body, extra=[('Cross-Origin-Opener-Policy', q.get('coop', 'unsafe-none'))])
            if path in ('/popup', '/pair-popup', '/common-popup'):
                coop = q.get('coop', 'unsafe-none')
                if path == '/popup':
                    body = HEAD + '<title>popup</title><p>%s</p><script>%s</script>' % (q.get('case', ''), POPUP)
                elif path == '/pair-popup':
                    body = HEAD + ('<title>pair popup</title><h1>The popup (%s)</h1><ol id="out"></ol>'
                                   '<p>Type here: <input id="f"></p><script>%s'
                                   "setTimeout(function(){line('opener: '+(window.opener===null?'null':'a handle'))},3000)"
                                   '</script>') % (coop, LINE)
                else:
                    body = HEAD + ("<title>common popup</title><h1>The popup (no policy)</h1>"
                                   "<script>setTimeout(function(){opener.postMessage('hello','*')},500)</script>")
                extra = [('Cross-Origin-Opener-Policy', coop)] if path != '/common-popup' else []
                return self.send(body, extra=extra)
            page = PAGES.get(name, {}).get(path)
            if page is None:
                self.send_response(404)
                self.send_header('Content-Length', '0')
                self.end_headers()
                return
            body = page.replace('{a}', origins['a']).replace('{b}', origins['b'])
            return self.send(body, extra=extra)

        def do_POST(self):
            # A POST aimed at _blank is sent in place: the page it lands on
            # is served as a GET's would be, its body read and dropped.
            self.rfile.read(int(self.headers.get('Content-Length', '0') or '0'))
            return self.do_GET()

        def coop_report(self, path, q, host):
            run = q.get('run', '?')
            if path == '/count':
                rows = CASES.get(run, {})
                n = sum(1 for (_, _, case), got in rows.items()
                        if case.startswith(q.get('batch', '') + ':') and 'popup' in got)
                return self.send(str(n), 'text/plain')
            if q.get('who') == 'end':
                tally(run)
                return self.send('', 'text/plain')
            opener = OPENERS.get(run)
            key = (opener, bool(secure_runs.get(run)), q.get('case', '?'))
            row = CASES.setdefault(run, {}).setdefault(key, {})
            if q.get('who') == 'popup':
                row['popup'] = q.get('opener_null') == 'true'
                say('%s /report %s popup %s opener_null=%s' % (host, run, key[2], q.get('opener_null')))
            else:
                row['opener'] = q.get('closed') == 'true'
                say('%s /report %s opener %s null=%s closed=%s' % (host, run, key[2], q.get('null'), q.get('closed')))
            return self.send('', 'text/plain')

    return Handler


OPENERS = {}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--port', type=int, default=8741)
    parser.add_argument('--https', action='store_true', help='serve https://example.test on port+2 and port+3')
    args = parser.parse_args()
    origins = {'a': 'http://a.test:%d' % args.port, 'b': 'http://b.test:%d' % (args.port + 1),
               'e': 'https://example.test:%d' % (args.port + 2), 'f': 'https://example.test:%d' % (args.port + 3)}
    names = ('a', 'b', 'e', 'f') if args.https else ('a', 'b')
    context = None
    work = None
    if args.https:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from test_os64get_https_peer import fixtures
        _, cert, key = fixtures()
        work = tempfile.TemporaryDirectory(prefix='window-open-serve-')
        (Path(work.name) / 'cert.pem').write_bytes(cert)
        (Path(work.name) / 'key.pem').write_bytes(key)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(os.path.join(work.name, 'cert.pem'), os.path.join(work.name, 'key.pem'))
    servers = []
    for offset, name in enumerate(names):
        secure = name in 'ef'
        server = http.server.ThreadingHTTPServer(('127.0.0.1', args.port + offset),
                                                 handler_for(name, origins, secure))
        if secure:
            server.socket = context.wrap_socket(server.socket, server_side=True)
        servers.append(server)
        threading.Thread(target=server.serve_forever, daemon=True).start()
    print('serving %s on 127.0.0.1' % ' '.join(origins[n] for n in names), flush=True)
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        pass
    for server in servers:
        server.shutdown()
    if work is not None:
        work.cleanup()
    return 0


if __name__ == '__main__':
    sys.exit(main())
