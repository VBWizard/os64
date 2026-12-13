#!/usr/bin/env python3
"""Send one checked memory stream to a running /tests/netrecv PORT MiB.

Start netrecv on Os64, then run python3 tools/tcpsource.py HOST PORT MiB
on a host that can reach the interface under test. No disk I/O in the loop.
"""

import argparse
import socket
import struct
import time


def transfer(host, port, mib):
    block = bytearray(range(256)) * 256
    size = mib * 1024 * 1024
    with socket.create_connection((host, port), timeout=10) as conn:
        with conn.makefile('rb') as reply:
            if reply.read(4) != b'RX\x01' + bytes([mib]):
                raise ValueError('unexpected receiver version or transfer size')
            # Include delivery and verification through the last block.
            start = time.monotonic_ns()
            for index in range(size // len(block)):
                struct.pack_into('<Q', block, 0, index)
                conn.sendall(block)
            if reply.read(1) != b'K':
                raise ValueError('receiver did not verify the stream')
            elapsed = (time.monotonic_ns() - start) / 1e9
    print(f'{size} bytes verified in {elapsed:.6f} s, {size * 8 / elapsed / 1e6:.2f} Mbps')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('host')
    parser.add_argument('port', type=int)
    parser.add_argument('mib', type=int)
    args = parser.parse_args()
    if not 1 <= args.port <= 65535 or not 1 <= args.mib <= 128:
        parser.error('port must be 1..65535 and MiB must be 1..128')
    try:
        transfer(args.host, args.port, args.mib)
    except (OSError, ValueError) as error:
        parser.exit(1, f'tcpsource: {error}\n')


if __name__ == '__main__':
    main()
