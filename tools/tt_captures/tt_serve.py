#!/usr/bin/env python3
"""tt_serve.py <report> <http port>...
The Trusted Types capture's server, on 127.0.0.1 only.
GET /<mode>/<tt_* file> serves this folder's tt_* files with the
Content-Security-Policy that MODES names for <mode>, on every answer (the
page, its frames and its worker's script alike: a worker takes its policy
from its own response). A meta mode writes its policy into the page's
<!--META--> slot instead. Every answer is no-store. POST /report?c=C
appends the body to <report>; GET /hold?c=C answers a gif once C's DONE
line came (at most 300 s), which holds the page's load and so Chrome's
--dump-dom. A query's csp=, ro= and h= add an enforced policy line, a
Report-Only one and any "Name: value" line of their own to that one answer
(the hand pages' grammar and reporting cases); status= is its status. POST /csp_report?c=C appends
one line to <report>: C, the content type and the body a browser sent for a
report-uri or report-to. A <!--PAUSE--> in a page cuts it in two: the second
piece is sent PAUSE seconds after the first, with no Content-Length."""
import http.server, os, sys, threading, time, urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
COND = threading.Condition()
REPORTED = {}
GIF = bytes.fromhex('47494638396101000100800000000000ffffff21f90401000000002c00000000010001000002024401003b')
KINDS = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript'}
REPORT = sys.argv[1]
PAUSE, PAUSED = 0.4, b'<!--PAUSE-->'
REQ = "require-trusted-types-for 'script'"
CSP, RO, META = 'Content-Security-Policy', 'Content-Security-Policy-Report-Only', 'meta'
# mode: a list of (header or META, policy)
MODES = {
    'none': [],
    'req': [(CSP, REQ)],
    'req_ro': [(RO, REQ)],
    'meta_req': [(META, REQ)],
    'list': [(CSP, 'trusted-types one two')],
    'list_req': [(CSP, REQ + '; trusted-types one two default')],
    'list_req_nodefault': [(CSP, REQ + '; trusted-types one two')],
    'dup': [(CSP, "trusted-types one two 'allow-duplicates'")],
    'none_kw': [(CSP, "trusted-types 'none'")],
    'empty': [(CSP, 'trusted-types')],
    'star': [(CSP, 'trusted-types *')],
    'two': [(CSP, 'trusted-types one two default'), (CSP, 'trusted-types two three default')],
    'list_ro': [(RO, REQ + '; trusted-types one')],
    'req_and_req_ro': [(CSP, REQ), (RO, REQ)],
    'req_twice': [(CSP, REQ), (CSP, REQ)],
    'req_and_ro': [(CSP, REQ + '; trusted-types one two default'), (RO, 'trusted-types one')],
}


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'

    def answer(self, status, kind, body, extra=()):
        self.send_response(status)
        self.send_header('Content-Type', kind)
        first, cut, rest = body.partition(PAUSED)
        if not cut:
            self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(first)
        if cut:
            self.wfile.flush()
            time.sleep(PAUSE)
            self.wfile.write(rest)

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        q = {k: v[0] for k, v in urllib.parse.parse_qs(url.query).items()}
        parts = url.path.lstrip('/').split('/')
        if parts == ['hold']:
            c = q.get('c', '?')
            with COND:
                COND.wait_for(lambda: c in REPORTED, timeout=300)
            self.answer(200, 'image/gif', GIF)
            return
        if len(parts) != 2 or parts[0] not in MODES or not parts[1].startswith('tt_'):
            self.answer(404, 'text/plain', b'no such file')
            return
        path = os.path.join(HERE, parts[1])
        if not os.path.isfile(path):
            self.answer(404, 'text/plain', b'no such file')
            return
        with open(path, 'rb') as f:
            body = f.read()
        ext = os.path.splitext(parts[1])[1]
        headers = [(h, p) for h, p in MODES[parts[0]] if h != META]
        many = urllib.parse.parse_qs(url.query, keep_blank_values=True)
        headers += [(CSP, p) for p in many.get('csp', [])] + [(RO, p) for p in many.get('ro', [])]
        headers += [tuple(p.split(': ', 1)) for p in many.get('h', [])]
        meta = ''.join('<meta http-equiv="Content-Security-Policy" content="%s">' % p.replace('"', '&quot;')
                       for h, p in MODES[parts[0]] if h == META)
        if ext == '.html':
            body = body.replace(b'<!--META-->', meta.encode())
        self.answer(int(q.get('status', 200)), KINDS.get(ext, 'application/octet-stream'), body, headers)

    def do_POST(self):
        url = urllib.parse.urlsplit(self.path)
        q = {k: v[0] for k, v in urllib.parse.parse_qs(url.query).items()}
        n = int(self.headers.get('Content-Length', '0'))
        if url.path == '/csp_report' and n <= 1 << 20:
            body = self.rfile.read(n).decode('utf-8', 'replace').replace('\n', ' ')
            with open(REPORT, 'a', encoding='utf-8') as f:
                f.write('%s|%s|%s\n' % (q.get('c', '?'), self.headers.get('Content-Type', ''), body))
            self.answer(204, 'text/plain', b'')
            return
        if url.path != '/report' or n > 8 << 20:
            self.answer(400, 'text/plain', b'')
            return
        data = self.rfile.read(n).decode('utf-8', 'replace')
        c = q.get('c', '?')
        with COND:
            if 'DONE' in data.split('\n'):
                REPORTED[c] = True
            with open(REPORT, 'a', encoding='utf-8') as f:
                f.write(data.rstrip('\n') + '\n')
            COND.notify_all()
        self.answer(204, 'text/plain', b'')

    def log_message(self, *a):
        pass


class S(http.server.ThreadingHTTPServer):
    daemon_threads = True


for p in sys.argv[2:]:
    s = S(('127.0.0.1', int(p)), H)
    threading.Thread(target=s.serve_forever, daemon=True).start()
threading.Event().wait()
