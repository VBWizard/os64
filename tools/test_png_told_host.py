#!/usr/bin/env python3
"""libpng's door for a web page's pictures, on the host under ASan and UBSan.

Every file here is made here, one fault or one oddity each, and what is
expected of it is stated beside it: the picture it was made from, cut to the
rows a page is shown, or a refusal and its word. Which of the two, and how
many rows, is what headless Chrome 159 does with files made the same way
(docs/design/pending/PNG_FORMS.md). The plain door (os64_png_decode) must
refuse everything that is not whole and as the format says.

Then every cut and four changes of every byte of a dozen of them, and every
allocation refused (test_png_told_host.c).

  test_png_told_host.py            build in a temporary directory and run
"""
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
SIGNATURE = b'\x89PNG\r\n\x1a\n'
CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
# Adam7: where a pass starts, its steps, and the block a pixel of it covers
# until a later pass comes.
ADAM7 = [(0, 0, 8, 8, 8, 8), (4, 0, 8, 8, 4, 8), (0, 4, 4, 8, 4, 4), (2, 0, 4, 4, 2, 4),
         (0, 2, 2, 4, 2, 2), (1, 0, 2, 2, 1, 2), (0, 1, 1, 2, 1, 1)]
PLAIN = [(0, 0, 1, 1, 1, 1)]
BROKEN_TAIL = 32768


def chunk(kind, payload=b'', wrong=0):
    return struct.pack('>I', len(payload)) + kind + payload + struct.pack('>I', zlib.crc32(kind + payload) ^ wrong)


def ihdr(w, h, depth=8, colour=2, interlace=0, compression=0, filters=0):
    return chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, colour, compression, filters, interlace))


END = chunk(b'IEND')


class Picture:
    """A picture whose every row and pixel differ, and its filtered stream."""

    def __init__(self, w, h, depth=8, colour=2, interlace=0, limit=None):
        self.w, self.h, self.depth, self.colour, self.interlace = w, h, depth, colour, interlace
        n = CHANNELS[colour]
        top = limit or 1 << depth
        self.rows = [[(x * 37 + y * 91 + c * 57 + x * y * 13) % top for x in range(w) for c in range(n)] for y in range(h)]
        if colour in (4, 6):
            for row in self.rows:
                for x in range(n - 1, len(row), n):
                    row[x] = (1 << depth) - 1
        self.head = ihdr(w, h, depth, colour, interlace)
        self.passes = [p for p in (ADAM7 if interlace else PLAIN) if p[0] < w and p[1] < h]
        self.raw, self.ends = b'', []           # `ends`: where each filtered row ends
        for x0, y0, dx, dy, _, _ in self.passes:
            before = None
            for y in range(y0, h, dy):
                line = self.pack([v for x in range(x0, w, dx) for v in self.rows[y][x * n:(x + 1) * n]])
                self.raw += self.filtered(line, before, len(self.ends) % 5)
                self.ends.append(len(self.raw))
                before = line
        self.z = zlib.compress(self.raw, 9)

    def pack(self, values):
        if self.depth == 16:
            return struct.pack('>%dH' % len(values), *values)
        bits = ''.join(format(v, '0%db' % self.depth) for v in values)
        bits += '0' * (-len(bits) % 8)
        return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))

    def filtered(self, line, before, kind):
        size = max(1, CHANNELS[self.colour] * self.depth // 8)
        out = bytearray([kind])
        for i, v in enumerate(line):
            a = line[i - size] if i >= size else 0
            b = before[i] if before else 0
            c = before[i - size] if before and i >= size else 0
            p = a + b - c
            paeth = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            out.append((v - (0, a, b, (a + b) // 2, paeth)[kind]) & 255)
        return bytes(out)

    def rgba(self, y, x, palette=None, alphas=b'', clear=None):
        n = CHANNELS[self.colour]
        v = self.rows[y][x * n:(x + 1) * n]
        if self.colour == 3:
            if not palette:
                return bytes(4)
            i = min(v[0], len(palette) - 1)
            return bytes(palette[i]) + bytes([alphas[i] if i < len(alphas) else 255])
        full = (1 << self.depth) - 1
        s = [q >> 8 if self.depth == 16 else (q * 255 + full // 2) // full for q in v]
        alpha = s.pop() if self.colour in (4, 6) else 0 if clear is not None and tuple(v) == clear else 255
        return bytes(s * 3 if len(s) == 1 else s) + bytes([alpha])

    def drawn(self, rows, **look):
        """The first `rows` rows of the stream as a page is shown them."""
        out = [bytes(4)] * (self.w * self.h)
        for x0, y0, dx, dy, bw, bh in self.passes:
            for y in range(y0, self.h, dy):
                if rows == 0:
                    return b''.join(out)
                rows -= 1
                for x in range(x0, self.w, dx):
                    pixel = self.rgba(y, x, **look)
                    for v in range(y, min(self.h, y + bh)):
                        for u in range(x, min(self.w, x + bw)):
                            out[v * self.w + u] = pixel
        return b''.join(out)

    def rows_in(self, count):
        return sum(end <= count for end in self.ends)

    def file(self, idats=None, before=b'', after=b'', end=END, head=None):
        idats = [self.z] if idats is None else idats
        return SIGNATURE + (head or self.head) + before + b''.join(
            chunk(b'IDAT', z) if isinstance(z, bytes) else z[0] for z in idats) + after + end


def inflated(z):
    """How many bytes a stream cut short gives."""
    return len(zlib.decompressobj().decompress(z))


CASES = {}          # name: (file, plain door's answer, word, rows, pixels or None)


def shown(name, data, picture, rows=None, word='', plain='refused', **look):
    """Shown to a page: whole with no word, or its first `rows` rows."""
    rows = len(picture.ends) if rows is None else rows
    assert name not in CASES and (word == '') == (rows == len(picture.ends)), name
    CASES[name] = (data, plain, word, f'{rows}/{len(picture.ends)}', f'{picture.w}x{picture.h} ' + picture.drawn(rows, **look).hex())


def refused(name, data, word, plain='refused'):
    assert name not in CASES, name
    CASES[name] = (data, plain, word, None, None)


def cases():
    p = Picture(16, 16)
    z, raw, rows = p.z, p.raw, p.ends
    idat = [chunk(b'IDAT', z)]

    # Whole, whatever follows the bytes of the last row.
    shown('whole', p.file(), p, plain='ok')
    shown('split', p.file([z[i:i + 7] for i in range(0, len(z), 7)]), p, plain='ok')
    shown('empty_idats', p.file([b'', z, b'']), p, plain='ok')
    shown('adler_wrong', p.file([z[:-1] + bytes([z[-1] ^ 1])]), p)
    shown('adler_missing', p.file([z[:-4]]), p)
    shown('idat_crc_last', p.file([(chunk(b'IDAT', z, 1),)]), p)
    shown('iend_missing', p.file(end=b''), p)
    shown('iend_crc', p.file(end=chunk(b'IEND', b'', 1)), p)
    shown('iend_long', p.file(end=chunk(b'IEND', b'x')), p)
    shown('stream_trailing', p.file([z + b'more']), p)
    shown('idat_after_the_end', p.file([z, z]), p)
    shown('a_row_too_many', p.file([zlib.compress(raw + raw[:49])]), p)
    shown('critical_after', p.file(after=chunk(b'ABCD', b'later')), p)
    shown('plte_after', p.file(after=chunk(b'PLTE', bytes(5))), p)
    shown('noise_after', p.file(end=b'\xff' * 30), p)
    shown('digit_in_a_name', p.file(before=chunk(b'ab1D', b'x')), p)
    shown('ancillary_crc', p.file(before=chunk(b'tEXt', b'x', 1)), p, plain='ok')

    # The pixels end early: every whole row before it is kept.
    for n in (0, 1, 7, 15):
        cut = zlib.compress(raw[:rows[n - 1] if n else 0])
        shown(f'stream_ends_after_{n}', p.file([cut]), p, n, 'too few rows')
    shown('stream_ends_in_a_row', p.file([zlib.compress(raw[:rows[6] + 20])]), p, 7, 'too few rows')
    # A stream that has ended has nothing more to give, whatever its Adler-32;
    # one with no Adler-32 has not ended, and is a broken one (below).
    eight = zlib.compress(raw[:rows[7]])
    shown('stream_ends_early_adler_wrong', p.file([eight[:-1] + bytes([eight[-1] ^ 1])]), p, 8, 'too few rows')
    shown('stream_ends_early_adler_missing', p.file([eight[:-4]]), p, 0, 'zlib truncated')
    shown('stream_ends_early_adler_cut', p.file([eight[:-2]]), p, 0, 'zlib truncated')
    shown('stream_ends_early_and_the_file', p.file([eight[:-4]], end=b''), p, 8, 'truncated')
    whole = p.file()
    first = whole.index(b'IDAT') + 4
    for cut in (4, first - len(whole) + len(z) // 2, first - len(whole) + 40):
        if cut < 0:
            cut += len(whole)
        else:
            cut = first + cut
        have = p.rows_in(inflated(z[:cut - first]))
        shown(f'file_cut_at_{cut}', whole[:cut], p, have, 'truncated')
    shown('file_cut_at_the_first_idat', whole[:first], p, 0, 'truncated')
    shown('file_cut_between_idats', p.file([z[:200]], end=b''), p, p.rows_in(inflated(z[:200])), 'truncated')
    shown('length_past_the_end', whole[:first - 8] + struct.pack('>I', 0xffffffff) + whole[first - 4:], p)
    for n in (0, 9):
        at = rows[n - 1] if n else 0
        shown(f'filter_5_at_row_{n}', p.file([zlib.compress(raw[:at] + b'\x05' + raw[at + 1:])]), p, n, 'filter')

    # The stream is broken: the rows of the last 32 KiB are not kept, which
    # is every one of a small picture.
    shown('zlib_header', p.file([bytes([z[0] ^ 1]) + z[1:]]), p, 0, 'deflate')
    shown('gap_between_idats', p.file([z[:300], (chunk(b'tEXt', b'gap'),), z[300:]]), p, 0, 'zlib truncated')
    shown('no_idat_bytes', p.file([b'']), p, 0, 'zlib truncated')
    shown('crc_mid', p.file([(chunk(b'IDAT', z[:300], 1),), z[300:]]), p, 0, 'crc')
    big = Picture(100, 200)
    half = big.ends[149]
    stored = zlib.compress(big.raw, 0)        # stored blocks, so a cut's rows are its length's
    cut = stored[:half + 7]
    made = inflated(cut)
    kept = big.rows_in(made - BROKEN_TAIL)
    assert 0 < kept < 150, kept
    shown('crc_mid_in_a_long_one', big.file([(chunk(b'IDAT', cut, 1),), stored[half + 7:]]), big, kept, 'crc')
    shown('gap_in_a_long_one', big.file([cut, (chunk(b'tEXt'),), stored[half + 7:]]), big, kept, 'zlib truncated')
    shown('a_long_one_cut', big.file([cut], end=b''), big, big.rows_in(made), 'truncated')
    good = zlib.compressobj(9)
    front = good.compress(big.raw[:half]) + good.flush(zlib.Z_FULL_FLUSH)
    shown('block_type_3_in_a_long_one', big.file([front + b'\x07' + bytes(40)]), big,
          big.rows_in(half - BROKEN_TAIL), 'deflate')
    ended = zlib.compress(big.raw[:half])
    shown('a_long_one_ends_adler_wrong', big.file([ended[:-1] + bytes([ended[-1] ^ 1])]), big, 150, 'too few rows')

    # Interlaced: what came stands for the blocks around it.
    for size in ((16, 16), (19, 13), (3, 2)):
        i = Picture(*size, 8, 6, 1)
        shown('interlaced_%dx%d' % size, i.file(), i, plain='ok')
        for n in range(0, len(i.ends), 3):
            shown('interlaced_%dx%d_%d' % (*size, n), i.file([zlib.compress(i.raw[:i.ends[n - 1] if n else 0])]), i, n, 'too few rows')
    i = Picture(100, 200, 8, 6, 1)
    stored = zlib.compress(i.raw, 0)[:60000]
    shown('interlaced_crc', i.file([(chunk(b'IDAT', stored, 1),)]), i, i.rows_in(inflated(stored) - BROKEN_TAIL), 'crc')

    # Palettes, and what is clear.
    colours = [(10, 200, 30), (70, 160, 100), (130, 120, 170), (190, 80, 240)]
    plte = chunk(b'PLTE', bytes(v for c in colours for v in c))
    q = Picture(16, 16, 2, 3)
    shown('palette', q.file(before=plte), q, plain='ok', palette=colours)
    shown('palette_missing', q.file(), q)
    shown('palette_odd_bytes', q.file(before=chunk(b'PLTE', bytes(v for c in colours for v in c) + b'\1\2')), q, palette=colours)
    shown('palette_longer', q.file(before=chunk(b'PLTE', bytes(v for c in colours * 9 for v in c))), q, palette=colours)
    shown('palette_of_770', q.file(before=chunk(b'PLTE', bytes(v for c in colours * 64 for v in c) + b'\1\2')), q, palette=colours)
    shown('palette_shorter', q.file(before=chunk(b'PLTE', bytes(colours[0] + colours[1])) + chunk(b'tRNS', b'\x40\x90')), q,
          palette=colours[:2], alphas=b'\x40\x90')
    shown('alphas_longer', q.file(before=plte + chunk(b'tRNS', bytes(range(100, 109)))), q, palette=colours, alphas=bytes(range(100, 109)))
    half_clear = bytes([128]) * 256
    shown('alphas_256', q.file(before=plte + chunk(b'tRNS', half_clear)), q, palette=colours, alphas=half_clear)
    shown('alphas_too_long', q.file(before=plte + chunk(b'tRNS', bytes(257))), q, palette=colours)
    shown('alphas_none', q.file(before=plte + chunk(b'tRNS')), q, palette=colours)
    # One that cannot be used does not stand in the way of the next.
    for name, odd in {'too_long': bytes(257), 'none': b''}.items():
        shown(f'alphas_{name}_then_good', q.file(before=plte + chunk(b'tRNS', odd) + chunk(b'tRNS', b'\x50')), q,
              palette=colours, alphas=b'\x50')
    shown('alphas_first', q.file(before=chunk(b'tRNS', b'\0') + plte), q, palette=colours)
    shown('alphas_twice', q.file(before=plte + chunk(b'tRNS', b'\x50') + chunk(b'tRNS', b'\x60')), q, palette=colours, alphas=b'\x50')
    shown('alphas_crc', q.file(before=plte + chunk(b'tRNS', b'\x50', 1)), q, plain='ok', palette=colours)
    colour = tuple(p.rows[4][9:12])
    clear = struct.pack('>HHH', *(v | 0x4500 for v in colour))
    shown('clear_colour', p.file(before=chunk(b'tRNS', struct.pack('>HHH', *colour))), p, plain='ok', clear=colour)
    shown('clear_colour_high_bytes', p.file(before=chunk(b'tRNS', clear)), p, clear=colour)
    shown('clear_colour_longer', p.file(before=chunk(b'tRNS', clear + b'xx')), p, clear=colour)
    shown('clear_colour_short', p.file(before=chunk(b'tRNS', clear[:5])), p)
    shown('clear_colour_short_then_good', p.file(before=chunk(b'tRNS', clear[:5]) + chunk(b'tRNS', clear)), p, clear=colour)
    g = Picture(16, 16, 2, 0)
    shown('clear_gray', g.file(before=chunk(b'tRNS', b'\x01\x02')), g, clear=(2,))
    # One byte is no number: read as one, it takes a byte of the CRC for its
    # low half, so here there is a file for each gray that byte can be.
    for v in range(4):
        n = next(n for n in range(256) if zlib.crc32(b'tRNS' + bytes([n])) >> 24 == v)
        shown(f'clear_gray_of_a_byte_{v}', g.file(before=chunk(b'tRNS', bytes([n]))), g)
    shown('clear_gray_no_such', g.file(before=chunk(b'tRNS', b'\x00\x07')), g)
    shown('gray_with_a_palette', g.file(before=plte), g)
    deep = Picture(8, 8, 16, 2)
    colour = tuple(deep.rows[2][3:6])
    shown('clear_colour_16', deep.file(before=chunk(b'tRNS', struct.pack('>HHH', *colour))), deep, plain='ok', clear=colour)
    shown('clear_colour_16_high', deep.file(before=chunk(b'tRNS', struct.pack('>HHH', colour[0] ^ 256, *colour[1:]))), deep, plain='ok')
    a = Picture(16, 16, 8, 6)
    shown('clear_in_rgba', a.file(before=chunk(b'tRNS', bytes(6))), a)

    # Refused: something is wrong before the pixels begin.
    refused('empty', b'', 'signature')
    refused('signature', b'\x88' + whole[1:], 'signature')
    refused('signature_alone', SIGNATURE, 'truncated')
    refused('header_not_first', SIGNATURE + chunk(b'tEXt') + whole[8:], 'chunk order')
    refused('header_twice', p.file(before=p.head), 'chunk order')
    refused('header_crc', SIGNATURE + p.head[:-1] + bytes([p.head[-1] ^ 1]) + whole[33:], 'crc')
    refused('header_of_12', SIGNATURE + chunk(b'IHDR', p.head[8:20]) + whole[33:], 'header')
    refused('header_of_14', SIGNATURE + chunk(b'IHDR', p.head[8:21] + b'\0') + whole[33:], 'header')
    for name, fields in {'width_0': (0, 16), 'height_0': (16, 0), 'depth_3': (16, 16, 3), 'colour_5': (16, 16, 8, 5),
                         'rgb_of_4_bits': (16, 16, 4, 2), 'interlace_2': (16, 16, 8, 2, 2),
                         'compression_1': (16, 16, 8, 2, 0, 1), 'filters_1': (16, 16, 8, 2, 0, 0, 1)}.items():
        refused(name, p.file(head=ihdr(*fields)), 'header')
    refused('no_idat', SIGNATURE + p.head + END, 'chunk order')
    refused('cut_in_the_first_idats_head', whole[:first - 1], 'truncated')
    refused('cut_before_it', p.file(before=chunk(b'tEXt', bytes(50)))[:60], 'truncated')
    refused('critical_unknown', p.file(before=chunk(b'ABCD')), 'unknown chunk')
    refused('palette_empty', q.file(before=chunk(b'PLTE')), 'palette')
    refused('palette_of_2', q.file(before=chunk(b'PLTE', b'\1\2')), 'palette')
    refused('palette_of_771', q.file(before=chunk(b'PLTE', bytes(771))), 'palette')
    refused('palette_twice', q.file(before=plte + plte), 'chunk order')
    refused('palette_crc', q.file(before=chunk(b'PLTE', bytes(12), 1)), 'crc')
    # The same for a picture that does not draw from its palette.
    for name, other in {'gray': g, 'rgb': p}.items():
        refused(f'palette_empty_{name}', other.file(before=chunk(b'PLTE')), 'palette')
        refused(f'palette_of_771_{name}', other.file(before=chunk(b'PLTE', bytes(771))), 'palette')
        refused(f'palette_twice_{name}', other.file(before=plte + plte), 'chunk order')
    refused('side_over', p.file(head=ihdr(1000001, 1)), 'size')
    refused('side_over_down', p.file(head=ihdr(1, 1000001)), 'size')
    refused('side_of_2_to_the_32', p.file(head=ihdr(0xffffffff, 0xffffffff)), 'size')
    refused('pixels_over', p.file(head=ihdr(4097, 4096)), 'size')

    # An animation's frame control before the pixels has to be the picture's.
    def control(sequence=0, w=16, h=16, x=0, y=0, dispose=0, blend=0, more=b'', wrong=0):
        return chunk(b'fcTL', struct.pack('>IIIIIHHBB', sequence, w, h, x, y, 1, 10, dispose, blend) + more, wrong)
    plays = chunk(b'acTL', struct.pack('>II', 2, 0))
    shown('control', p.file(before=plays + control()), p, plain='ok')
    shown('control_twice', p.file(before=control() + control(1)), p, plain='ok')
    shown('control_crc', p.file(before=control(w=9, wrong=1) + control()), p, plain='ok')
    shown('control_dispose_2', p.file(before=plays + control(dispose=2)), p, plain='ok')
    shown('control_blend_1', p.file(before=plays + control(blend=1)), p, plain='ok')
    refused('control_alone_wide', p.file(before=control(w=17)), 'animation', plain='ok')
    refused('control_before_the_rest', p.file(before=control(w=17) + plays), 'animation', plain='ok')
    refused('control_alone_data', p.file(before=chunk(b'fdAT', bytes(9))), 'animation', plain='ok')
    for name, bad in {'narrow': control(w=8), 'wide': control(w=17), 'tall': control(h=17), 'short': control(h=1),
                      'at_x': control(x=1), 'at_y': control(y=1), 'sequence': control(1), 'dispose': control(dispose=3),
                      'blend': control(blend=2), 'longer': control(more=b'x'), 'second': control() + control(1, w=8),
                      'data': chunk(b'fdAT', bytes(9)), 'data_crc': chunk(b'fdAT', bytes(9), 1)}.items():
        refused('control_' + name, p.file(before=plays + bad), 'animation', plain='ok')

    # Sides the plain door refuses.
    for w, h in ((16385, 1), (1, 16385), (1000000, 1), (1, 1000000)):
        s = Picture(w, h, 8, 0)
        shown(f'side_{w}x{h}', s.file(), s)


def main():
    cases()
    with tempfile.TemporaryDirectory() as work:
        work = pathlib.Path(work)
        program = work / 'told'
        sources = ['userland/libpng/png.c', 'userland/libgzip/inflate.c', 'userland/libgzip/zlib.c',
                   'userland/libos64/crc32.c', 'tools/test_png_told_host.c']
        includes = ['userland/libpng/include', 'userland/libgzip/include', 'userland/libos64/include', 'abi/include']
        subprocess.run(['cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', *['-I' + str(ROOT / i) for i in includes],
                        *[str(ROOT / s) for s in sources], '-o', str(program)], check=True)
        env = dict(os.environ)
        env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')

        def ask(mode, names):
            for name in names:
                (work / name).write_bytes(CASES[name][0])
            done = subprocess.run([str(program), mode, *names], cwd=work, env=env, capture_output=True, text=True)
            if done.returncode != 0:
                raise SystemExit(f'FAIL {mode}: exit {done.returncode}\n{done.stdout[-300:]}{done.stderr}')
            return done.stdout.splitlines()

        failed = []
        for line in ask('dump', list(CASES)):
            name, plain, told, word, _, rows, calls, pixels = line.split('\t')
            _, want_plain, want_word, want_rows, want_pixels = CASES[name]
            if ('ok' if plain == 'ok' else 'refused') != want_plain:
                failed.append(f'{name}: the plain door says {plain}, and not {want_plain}')
            if (told == 'ok') != (want_rows is not None):
                failed.append(f'{name}: {told} ({word})')
            elif word != want_word:
                failed.append(f'{name}: "{word}", and not "{want_word}"')
            elif want_rows is not None and rows != want_rows:
                failed.append(f'{name}: {rows} rows, and not {want_rows}')
            elif want_pixels is not None and pixels != want_pixels:
                failed.append(f'{name}: other pixels')
            elif told == 'ok' and calls != '4':
                failed.append(f'{name}: {calls} allocations')
        for f in failed:
            print('FAIL', f)
        if failed:
            raise SystemExit(1)
        swept = ['whole', 'split', 'gap_between_idats', 'crc_mid', 'stream_ends_after_7', 'filter_5_at_row_9',
                 'interlaced_19x13', 'interlaced_3x2_3', 'palette_shorter', 'clear_gray', 'control_twice', 'clear_colour_16']
        runs = ask('sweep', swept)[-1]
        counted = ask('refuse', ['whole', 'interlaced_16x16_9'])
        print(f'PASS: {len(CASES)} files; {runs} over {len(swept)} of them; {counted[0]}')


if __name__ == '__main__':
    sys.exit(main())
