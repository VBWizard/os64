#!/usr/bin/env python3
"""Two origins for window.open's navigations, on 127.0.0.1 only, logging
what each navigation's request carried (WINDOW_OPEN.md § 7).

    tools/window_open_serve.py [--port 8741]

The opener's origin is http://a.test:<port> and the window's is
http://b.test:<port+1>; the guest names both through its hosts file
(`a.test 10.0.2.2` and `b.test 10.0.2.2` in /home/hosts), which makes them
two sites as well as two origins. Three navigations cross between them:

  1. a.test's /opener.html opens b.test's /child.html (the first load);
  2. the opener, told hello, sends the window to b.test's /child2.html
     (`w.location`, a cross-site initiator navigating the window);
  3. /child2.html sends its opener to a.test's /after.html
     (`opener.location`, the window navigating the opener).

Each request is one line on stdout: the origin served, the path, and the
Referer and Sec-Fetch-* headers it arrived with ("-" for one absent). The
pages print their own steps too, but the headers are the point: the page
cannot see them. Open http://a.test:<port>/opener.html in yonder with
`popups = allow` and `scripts = on`.
"""

import argparse
import http.server
import sys
import threading

PAGES = {
    'a': {
        '/opener.html': """<!doctype html><meta charset="utf-8"><title>opener</title>
<h1>The opener (a.test)</h1><ol id="out"></ol>
<script>
function line(t) { var li = document.createElement('li'); li.textContent = t;
    document.getElementById('out').appendChild(li); console.log(t); }
var w = window.open('{b}/child.html', 'kid', 'width=460,height=320');
line(w === null ? 'open answered null: popups = allow in yonder.conf' : 'open: a handle');
window.addEventListener('message', function (e) {
    if (e.source !== w || e.data !== 'hello') return;
    line('the window said hello; sending it to child2.html');
    w.location = '{b}/child2.html';
});
</script>""",
        '/after.html': """<!doctype html><meta charset="utf-8"><title>after</title>
<h1>The opener, sent here by its window (a.test)</h1>
<p>opener.location brought this page. The server's log says what the
request carried.</p>""",
    },
    'b': {
        '/child.html': """<!doctype html><meta charset="utf-8"><title>child</title>
<h1>The window (b.test)</h1>
<script>if (window.opener) window.opener.postMessage('hello', '*');</script>""",
        '/child2.html': """<!doctype html><meta charset="utf-8"><title>child2</title>
<h1>The window, sent here by its opener (b.test)</h1>
<p>It now sends its opener to after.html.</p>
<script>if (window.opener) window.opener.location = '{a}/after.html';</script>""",
    },
}

LOCK = threading.Lock()


def handler_for(name, origins):
    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def do_GET(self):
            path = self.path.split('?', 1)[0]
            heads = ' '.join('%s=%s' % (h.lower(), self.headers.get(h, '-'))
                             for h in ('Referer', 'Sec-Fetch-Site', 'Sec-Fetch-Mode',
                                       'Sec-Fetch-Dest', 'Sec-Fetch-User'))
            with LOCK:
                print('%s.test %s %s' % (name, path, heads), flush=True)
            page = PAGES[name].get(path)
            if page is None:
                self.send_response(404)
                self.send_header('Content-Length', '0')
                self.end_headers()
                return
            body = page.replace('{a}', origins['a']).replace('{b}', origins['b']).encode()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(body)))
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            self.wfile.write(body)

    return Handler


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--port', type=int, default=8741)
    args = parser.parse_args()
    origins = {'a': 'http://a.test:%d' % args.port, 'b': 'http://b.test:%d' % (args.port + 1)}
    servers = []
    for offset, name in enumerate(('a', 'b')):
        server = http.server.ThreadingHTTPServer(('127.0.0.1', args.port + offset), handler_for(name, origins))
        servers.append(server)
        threading.Thread(target=server.serve_forever, daemon=True).start()
    print('serving %s and %s on 127.0.0.1' % (origins['a'], origins['b']), flush=True)
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        pass
    for server in servers:
        server.shutdown()
    return 0


if __name__ == '__main__':
    sys.exit(main())
