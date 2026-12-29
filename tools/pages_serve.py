#!/usr/bin/env python3
"""Serve a directory (tools/pages by default) over HTTP for QEMU page tests,
answering Range requests as a web server does, which python3 -m http.server
does not.

    tools/pages_serve.py [--port 8731] [--root DIR] [--rate BYTES_PER_S] [--no-ranges] [--part BYTES]
                         [--no-length] [--chunked BYTES]

Three questions on an address change the answer, for a page's failures and
slow arrivals: `?status=N` answers status N with a short HTML body whatever
the path (204 and 205 with none: a navigation answered so makes no
document), `?truncate=N` serves the file cut to its first N bytes, as if that
were all of it (its length and its ranges are the cut file's), and
`?delay=MS` answers only after MS milliseconds (a navigation that takes
seconds to arrive, the page before it still shown meanwhile). Three more
set the body's delivery for one address, so one server can answer a page
that compares them: `?rate=N` (as --rate), `?nolength=1` (as --no-length)
and `?chunked=N` (as --chunked). `?csp=VALUE` adds a
`Content-Security-Policy: VALUE` line to a file's answer, one line for each
time it is asked, and `?cspro=VALUE` a `Content-Security-Policy-Report-Only`
line, so one page can be served sandboxed by its response
(`?csp=sandbox%20allow-scripts`) or not. `?disposition=VALUE` adds a
`Content-Disposition: VALUE` line, so a page can be sent as an attachment.

A POST is answered as a GET of the same address would be, its request body
read and dropped (its length is logged), as a media player's POST that asks
for bytes is answered. `?echo=1` answers a small page that says how it was
asked (by which method, from what `Referer`, with what `Origin`) and shows the
request body's first 4096 bytes, with a link back to the file the address
names, so a page can show a person that a form's body arrived.

`?cors=ORIGIN` adds an `Access-Control-Allow-Origin: ORIGIN` line to a file's
answer, so a page can show what another server lets it read, and
`&credentials=1` an `Access-Control-Allow-Credentials: true` line beside it.
`?cookies=1` answers a script that says it ran (`window.itRan`) and what
cookies came with the request for it (`window.cookiesHeard`).

`?referrer=VALUE` adds a `Referrer-Policy: VALUE` line to a file's answer, and
`?permissions=VALUE` a `Permissions-Policy: VALUE` one.
`?heard=NAME` remembers, under NAME, the request's `Referer`, `Origin` and
`Range` lines, and the request is then answered as it would have been without
it.
`?keep=NAME` remembers a POST's first 80 bytes the same way, and answers with
nothing. `?kept=NAME` answers what NAME holds as a JSON list, to a page of any
origin, and `&forget=1` empties it as it does. `?hop=MS` waits MS milliseconds
and sends the request on to the same address without it (a 307), so a page can
show that a request was still alive after the page that sent it had gone.

--rate sends every body at most that fast, so a seek in a sound can land past
what has arrived; --no-ranges answers every request whole and says nothing of
ranges, as a server that has none; --part answers a Range request with at most
that many bytes, as servers that cut ranges into pieces do; --no-length
answers whole with no Content-Length and no ranges, the body ended by closing
the connection (HTTP/1.0's way), so the size is not known until the end, as a
stream's is; --chunked answers whole with chunked transfer coding, chunks of
at most that many bytes, and no ranges, the length again unknown until the
end. With a rate, the body is written in pieces of a tenth of a second's
bytes (16 KiB at most), so a reader sees it arrive over time. Each request is
logged on stdout with its
Range header and what was answered, which is what a test reads back.
The guest reaches it at 10.0.2.2:<port>.
"""

import argparse
import html
import http.server
import json
import os
import re
import sys
import threading
import time
import urllib.parse

ARGS = None
KEPT = {}           # what each name holds, in the order it came, 32 at most
KEPT_LOCK = threading.Lock()


def keep(name, what):
    with KEPT_LOCK:
        held = KEPT.setdefault(name, [])
        held.append(what)
        del held[:-32]


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def cors_lines(self, asks):
        for value in asks.get('cors', []):
            self.send_header('Access-Control-Allow-Origin', value)
        if 'credentials' in asks:
            self.send_header('Access-Control-Allow-Credentials', 'true')

    def do_POST(self):
        # The request body read and dropped but for what ?echo=1 shows: by
        # its length, or by its chunks.
        dropped = 0
        self.body_head = b''
        if self.headers.get('Transfer-Encoding', '').lower() == 'chunked':
            while True:
                size = int(self.rfile.readline().split(b';')[0].strip() or b'0', 16)
                if size == 0:
                    while self.rfile.readline() not in (b'\r\n', b'\n', b''):
                        pass
                    break
                got = self.rfile.read(size)
                dropped += len(got)
                self.body_head = (self.body_head + got)[:4096]
                self.rfile.readline()
        else:
            left = int(self.headers.get('Content-Length') or 0)
            while left > 0:
                got = self.rfile.read(min(left, 65536))
                if not got:
                    break
                dropped += len(got)
                self.body_head = (self.body_head + got)[:4096]
                left -= len(got)
        self.method_said = f'POST (body {dropped} bytes)'
        self.do_GET()

    def do_GET(self):
        said = getattr(self, 'method_said', 'GET')
        asks = urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query)
        rate = int(asks['rate'][0]) if 'rate' in asks else ARGS.rate
        no_length = 'nolength' in asks or ARGS.no_length
        chunked = int(asks['chunked'][0]) if 'chunked' in asks else ARGS.chunked
        whole = no_length or chunked
        if 'delay' in asks:
            time.sleep(int(asks['delay'][0]) / 1000.0)
        if 'hop' in asks:
            time.sleep(int(asks['hop'][0]) / 1000.0)
            parts = urllib.parse.urlsplit(self.path)
            rest = '&'.join(q for q in parts.query.split('&') if not q.startswith('hop='))
            self.send_response(307)
            self.send_header('Location', parts.path + ('?' + rest if rest else ''))
            self.send_header('Content-Length', '0')
            self.end_headers()
            print(f'{said} {self.path} -> 307', flush=True)
            return
        if 'keep' in asks and self.command == 'POST':
            keep(asks['keep'][0], self.body_head[:80].decode('utf-8', 'replace'))
            self.send_response(204)
            self.end_headers()
            print(f'{said} {self.path} -> 204 (kept)', flush=True)
            return
        if 'heard' in asks:
            keep(asks['heard'][0], {'referer': self.headers.get('Referer'), 'origin': self.headers.get('Origin'),
                                    'range': self.headers.get('Range')})
        if 'kept' in asks:
            with KEPT_LOCK:
                name = asks['kept'][0]
                held = KEPT.pop(name, []) if 'forget' in asks else list(KEPT.get(name, []))
            body = json.dumps(held).encode()
            self.send_response(200)
            self.send_header('Content-Type', 'application/json')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            print(f'{said} {self.path} -> 200 ({len(held)} kept)', flush=True)
            return
        if 'status' in asks:
            status = int(asks['status'][0])
            self.send_response(status)
            if status == 204:
                # A 204 ends at its head: no body, no length, no type.
                self.end_headers()
            elif status == 205:
                # A 205 may say its length, which is none.
                self.send_header('Content-Length', '0')
                self.end_headers()
            else:
                body = f'<!doctype html><title>{status}</title><p>answered {status}</p>\n'.encode()
                self.send_header('Content-Type', 'text/html; charset=utf-8')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            print(f'{said} {self.path} -> {status} (asked)', flush=True)
            return
        if 'echo' in asks:
            shown = html.escape(getattr(self, 'body_head', b'').decode('utf-8', 'replace')) or 'nothing'
            back = html.escape(urllib.parse.urlsplit(self.path).path)
            came = html.escape(self.headers.get('Referer') or 'no page it would name')
            origin = html.escape(self.headers.get('Origin') or 'not sent')
            body = ('<!doctype html><meta charset="utf-8"><title>echo</title>'
                    '<body style="margin:0;padding:10px;background:#d9dde1;color:#2f2b25;font:17px sans-serif">'
                    f'<p style="margin:0 0 8px">Asked by <b>{self.command}</b>. The body held: <b>{shown}</b></p>'
                    f'<p style="margin:0 0 8px">It came from <b>{came}</b>. Its Origin: <b>{origin}</b>.</p>'
                    f'<a href="{back}">Back to the start</a>\n').encode()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            print(f'{said} {self.path} -> 200 (echo)', flush=True)
            return
        if 'cookies' in asks:
            heard = json.dumps(self.headers.get('Cookie') or '')
            body = f'window.itRan = true;\nwindow.cookiesHeard = {heard};\n'.encode()
            self.send_response(200)
            self.send_header('Content-Type', 'text/javascript')
            self.cors_lines(asks)
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            print(f'{said} {self.path} -> 200 (cookies)', flush=True)
            return
        path = self.translate_path(self.path)
        if not os.path.isfile(path):
            return super().do_GET()
        size = os.path.getsize(path)
        if 'truncate' in asks:
            size = min(size, int(asks['truncate'][0]))
        asked = self.headers.get('Range')
        first, last, status = 0, size - 1, 200
        if asked and not ARGS.no_ranges and not whole:
            m = re.fullmatch(r'bytes=(\d+)-(\d*)', asked.strip())
            if m is None or int(m.group(1)) >= size:
                self.send_response(416)
                self.send_header('Content-Range', f'bytes */{size}')
                self.send_header('Content-Length', '0')
                self.end_headers()
                print(f'{said} {self.path} range={asked} -> 416', flush=True)
                return
            first = int(m.group(1))
            if m.group(2):
                last = min(int(m.group(2)), size - 1)
            if ARGS.part:
                last = min(last, first + ARGS.part - 1)
            status = 206
        if chunked:
            # Chunked coding is HTTP/1.1's; the connection still closes after.
            self.protocol_version = 'HTTP/1.1'
            self.close_connection = True
        self.send_response(status)
        self.send_header('Content-Type', self.guess_type(path))
        self.cors_lines(asks)
        for value in asks.get('csp', []):
            self.send_header('Content-Security-Policy', value)
        for value in asks.get('cspro', []):
            self.send_header('Content-Security-Policy-Report-Only', value)
        for value in asks.get('referrer', []):
            self.send_header('Referrer-Policy', value)
        for value in asks.get('permissions', []):
            self.send_header('Permissions-Policy', value)
        for value in asks.get('disposition', []):
            self.send_header('Content-Disposition', value)
        if chunked:
            self.send_header('Transfer-Encoding', 'chunked')
            self.send_header('Connection', 'close')
        elif no_length:
            self.close_connection = True
        else:
            self.send_header('Content-Length', str(last - first + 1))
        if not ARGS.no_ranges and not whole:
            self.send_header('Accept-Ranges', 'bytes')
        if status == 206:
            self.send_header('Content-Range', f'bytes {first}-{last}/{size}')
        self.end_headers()
        how = f'chunked {chunked}' if chunked else 'no length' if no_length else 'length'
        print(f'{said} {self.path} range={asked or "-"} -> {status} {first}-{last}/{size} ({how}'
              f'{f", rate {rate}" if rate else ""}) at {time.time():.3f}', flush=True)
        piece_max = min(16384, max(1, rate // 10)) if rate else 16384
        if chunked:
            piece_max = min(piece_max, chunked)
        sent, began = 0, time.monotonic()
        try:
            with open(path, 'rb') as f:
                f.seek(first)
                left = last - first + 1
                while left > 0:
                    piece = f.read(min(left, piece_max))
                    if not piece:
                        break
                    if chunked:
                        self.wfile.write(b'%x\r\n' % len(piece) + piece + b'\r\n')
                    else:
                        self.wfile.write(piece)
                    self.wfile.flush()
                    left -= len(piece)
                    sent += len(piece)
                    if rate:
                        ahead = sent / rate - (time.monotonic() - began)
                        if ahead > 0:
                            time.sleep(ahead)
                if chunked:
                    self.wfile.write(b'0\r\n\r\n')
                    self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError):
            print(f'{said} {self.path} closed by the client after {sent} bytes', flush=True)
            return
        print(f'{said} {self.path} sent {sent} bytes in {time.monotonic() - began:.2f} s', flush=True)


def main():
    global ARGS
    p = argparse.ArgumentParser()
    p.add_argument('--port', type=int, default=8731)
    p.add_argument('--root', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pages'))
    p.add_argument('--rate', type=int, default=0)
    p.add_argument('--no-ranges', action='store_true')
    p.add_argument('--part', type=int, default=0)
    p.add_argument('--no-length', action='store_true')
    p.add_argument('--chunked', type=int, default=0)
    ARGS = p.parse_args()
    os.chdir(ARGS.root)
    http.server.ThreadingHTTPServer.daemon_threads = True
    with http.server.ThreadingHTTPServer(('', ARGS.port), Handler) as server:
        print(f'serving {ARGS.root} on {ARGS.port}', flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            return 0


if __name__ == '__main__':
    sys.exit(main())
