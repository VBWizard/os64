#!/usr/bin/env python3
"""ackpeer.py - the far end of /tests/ackprobe.

    python3 tools/ackpeer.py [--port 7300] [--bind 0.0.0.0]

One connection at a time; runs until killed. The connection opens with one
line naming the run:

    bulk <BYTES>      send that many bytes of the pattern, as fast as the
                      connection takes them.
    exchange <COUNT>  for each one-byte request, answer with TWO writes, a
                      16-byte head and then a 200-byte body.

NAGLE'S ALGORITHM IS LEFT ON, and that is the point of the exchange. With
unacknowledged data out, the kernel holds a small write until the
acknowledgement arrives, so the body waits for the probe's machine to
acknowledge the head. A receiver that delays that acknowledgement makes
every exchange last its delay; ackprobe's numbers say whether it does.
TCP_NODELAY here would hide exactly that.

UNDER QEMU'S USER NETWORK THE HEAD IS ACKNOWLEDGED BY THIS HOST, NOT BY
THE GUEST: the connection from here ends inside QEMU, which relays the
bytes, so Nagle waits on the host's own delayed acknowledgement and every
exchange takes about 40 ms whatever the guest does. ackprobe's verdict
reads the guest's own counters for that reason. Against a machine on a
real network the time is the measurement.

The pattern: byte n of the stream is the low byte of n + n/256 + n/65536,
which ackprobe checks. It is built from one 64 KB block and a table lookup,
so this script makes it far faster than a link carries it; a generator
that could not would be what the bulk run measured, and the pauses between
its chunks would put a PSH on every chunk's tail. Each line printed names
the run and how long it took here.
"""
import argparse
import socket
import time

HEAD_BYTES = 16
BODY_BYTES = 200
BULK_WRITE = 1 << 20

# Bytes 0..65535 of the stream, and for each m the table that adds m to a
# byte: the block that starts at m * 65536 is BLOCK with m added.
BLOCK = bytes((n + (n >> 8)) & 0xFF for n in range(65536))
ADD = [bytes((b + m) & 0xFF for b in range(256)) for m in range(256)]


def pattern(offset, n):
    """Bytes offset .. offset+n-1 of the stream."""
    out = bytearray()
    while n:
        start = offset & 0xFFFF
        take = min(n, 65536 - start)
        out += BLOCK[start:start + take].translate(ADD[(offset >> 16) & 0xFF])
        offset += take
        n -= take
    return bytes(out)


def read_line(conn):
    line = bytearray()
    while not line.endswith(b'\n'):
        byte = conn.recv(1)
        if not byte:
            return None
        line += byte
        if len(line) > 64:
            return None
    return line.decode('ascii', 'replace').split()


def serve(conn):
    words = read_line(conn)
    if not words or len(words) != 2 or not words[1].isdigit():
        print('ackpeer: no run named; closing', flush=True)
        return
    kind, amount = words[0], int(words[1])
    started = time.monotonic()
    sent = 0
    if kind == 'bulk':
        while sent < amount:
            chunk = pattern(sent, min(amount - sent, BULK_WRITE))
            conn.sendall(chunk)
            sent += len(chunk)
        print(f'ackpeer: bulk {amount} bytes written in {time.monotonic() - started:.3f} s', flush=True)
    elif kind == 'exchange':
        done = 0
        while done < amount:
            if not conn.recv(1):
                break
            head = pattern(sent, HEAD_BYTES)
            body = pattern(sent + HEAD_BYTES, BODY_BYTES)
            conn.sendall(head)      # goes at once: nothing is unacknowledged
            conn.sendall(body)      # held by Nagle until the head is acknowledged
            sent += HEAD_BYTES + BODY_BYTES
            done += 1
        print(f'ackpeer: {done} of {amount} exchanges in {time.monotonic() - started:.3f} s', flush=True)
    else:
        print(f'ackpeer: unknown run {kind!r}; closing', flush=True)
        return
    # The probe closes when it has everything; wait for that, so the last
    # bytes are not cut off by a reset.
    conn.settimeout(30)
    try:
        while conn.recv(4096):
            pass
    except OSError:
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--port', type=int, default=7300)
    parser.add_argument('--bind', default='0.0.0.0')
    args = parser.parse_args()
    with socket.socket() as server:
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind((args.bind, args.port))
        server.listen(1)
        print(f'ackpeer: listening on {args.bind}:{args.port}', flush=True)
        while True:
            conn, peer = server.accept()
            with conn:
                print(f'ackpeer: {peer[0]}:{peer[1]} connected', flush=True)
                try:
                    serve(conn)
                except OSError as error:
                    print(f'ackpeer: {error}', flush=True)


if __name__ == '__main__':
    main()
