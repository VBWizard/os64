#!/usr/bin/env python3
"""Hold os64_image_decode_memory's figure to what each decoder allocates.

Makes files of every format libimage reads, true and lying, and runs
test_image_memory_host.c over them: the words are explained there.
"""
import io
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib
from PIL import Image, ImageFile
from test_jpeg_host import build_wrapper_objects
from test_webp_host import build_wrapper, chunk, chunks, riff

ROOT = Path(__file__).resolve().parents[1]
ImageFile.MAXBLOCK = 16 << 20           # Pillow writes a JPEG of several scans in one block


def noisy(mode, w, h):
    """A picture no coder makes small, the same each run."""
    bands = len(Image.new(mode, (1, 1)).getbands())
    out, x = bytearray(), 0x2545F491
    for _ in range(4096 * bands + 251):
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        out.append(x >> 16 & 255)
    need = w * h * bands
    return Image.frombytes(mode, (w, h), (bytes(out) * (need // len(out) + 1))[:need])


def smooth(w, h):
    return Image.linear_gradient('L').resize((w, h)).convert('RGB')


def saved(image, form, **options):
    out = io.BytesIO()
    image.save(out, form, **options)
    return out.getvalue()


def png(w, h, depth=8, colour=2, raw=None, interlace=0):
    """`raw` None is rows of zeros, as many as the header asks for."""
    def part(name, body):
        return struct.pack('>I', len(body)) + name + body + struct.pack('>I', zlib.crc32(name + body))
    channels = {0: 1, 2: 3, 6: 4}[colour]
    if raw is None:
        raw = bytes((1 + (w * channels * depth + 7) // 8) * h)
    return (b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, colour, 0, 0, interlace)) +
            part(b'IDAT', zlib.compress(raw, 9)) + part(b'IEND', b''))


def ico(picture, side=16):
    return (struct.pack('<HHH', 0, 1, 1) + struct.pack('<BBBBHHII', side, side, 0, 0, 1, 32, len(picture), 22) +
            picture)


def resized_jpeg(data, w, h):
    """The same scan under a frame header that says another size."""
    data, at = bytearray(data), 2
    while data[at + 1] not in (0xC0, 0xC2):
        at += 2 + struct.unpack_from('>H', data, at + 2)[0]
    struct.pack_into('>HH', data, at + 5, h, w)
    return bytes(data)


class Bits:
    def __init__(self):
        self.value = self.count = 0

    def put(self, value, count):
        self.value |= value << self.count
        self.count += count

    def bytes(self):
        return self.value.to_bytes((self.count + 7) // 8, 'little')


def webp_groups(side):
    """A lossless raster whose choice of prefix codes names a group of its own
    for each 4 by 4 block, so that its tables are asked for at once."""
    b = Bits()
    b.put(0x2F, 8); b.put(side - 1, 14); b.put(side - 1, 14); b.put(0, 1); b.put(0, 3)
    b.put(0, 1)                         # no transform
    b.put(0, 1)                         # no colour cache
    b.put(1, 1); b.put(0, 3)            # the choice is an image, of 4 by 4 blocks
    b.put(0, 1)                         # that has no colour cache
    def eight_bits_each(limit):         # 256 symbols, every code 8 long
        b.put(0, 1); b.put(12 - 4, 4)
        for i in range(12):             # lengths' own code: the length 8 alone
            b.put(1 if i == 11 else 0, 3)
        if limit:                       # the first 256 of green's 280
            b.put(1, 1); b.put(3, 3); b.put(254, 8)
        else:
            b.put(0, 1)
    eight_bits_each(True)               # green
    eight_bits_each(False)              # red
    for _ in range(3):                  # blue, alpha and distance: one symbol
        b.put(1, 1); b.put(0, 1); b.put(0, 1); b.put(0, 1)
    blocks = (side // 4) ** 2
    assert blocks <= 65536
    for i in range(blocks):
        b.put(i, 16)
    return riff(chunk(b'VP8L', b.bytes() + bytes(64)))


def files():
    yield 'exact', 'ppm', b'P6\n613 407\n255\n' + bytes(613 * 407 * 3)
    yield 'refused', 'ppm-says-more', b'P6\n16000 16000\n255\n' + bytes(4096)
    yield 'refused', 'ppm-one-short', b'P6\n613 407\n255\n' + bytes(613 * 407 * 3 - 1)
    yield 'exact', 'bmp', saved(noisy('RGB', 613, 407), 'BMP')
    said = bytearray(saved(noisy('RGB', 64, 64), 'BMP'))
    struct.pack_into('<ii', said, 18, 16000, 16000)
    yield 'refused', 'bmp-says-more', bytes(said)

    yield 'exact', 'gif', saved(noisy('L', 613, 407), 'GIF')
    small = bytearray(saved(noisy('L', 64, 64), 'GIF'))
    struct.pack_into('<HH', small, 6, 63, 64)
    yield 'lies', 'gif-frame-outside', bytes(small)
    screen = saved(noisy('L', 8, 8), 'GIF')
    yield 'exact', 'gif-small-frame', screen[:6] + struct.pack('<HH', 2000, 1500) + screen[10:]
    yield 'under', 'gif-at-the-limit', screen[:6] + struct.pack('<HH', 4096, 4096) + screen[10:]
    yield 'refused', 'gif-over', screen[:6] + struct.pack('<HH', 4096, 4097) + screen[10:]

    yield 'exact', 'png-rgb', saved(noisy('RGB', 613, 407), 'PNG')
    yield 'exact', 'png-rgba', saved(noisy('RGBA', 613, 407), 'PNG')
    yield 'exact', 'png-deep', png(500, 300, 16, 6)
    yield 'exact', 'png-interlaced', png(8, 8, raw=bytes(300), interlace=1)
    yield 'exact', 'png-long', png(1000000, 2, 16, 6)
    yield 'exact', 'png-says-less', png(100, 100, raw=bytes(5000000))
    yield 'part', 'png-says-more', png(3000, 2000, raw=bytes(200000))
    yield 'exact', 'png-at-the-limit', png(4096, 4096, 1, 0)
    yield 'refused', 'png-over', png(4096, 4097, 1, 0, raw=b'')

    yield 'whole', 'ico-png', ico(saved(noisy('RGBA', 256, 256), 'PNG'), 0)
    yield 'whole', 'ico-at-the-limit', ico(png(1024, 1024, 16, 6))
    yield 'whole', 'ico-longest-rows', ico(png(1000000, 1, 16, 6))
    yield 'lies', 'ico-says-16', ico(png(1025, 1024))

    for shape, w, h in (('wide', 1601, 333), ('tall', 333, 1601), ('thin', 1, 4001), ('flat', 4001, 1)):
        for sub in (0, 1, 2):
            for progressive in (False, True):
                yield 'whole', f'jpeg-{shape}-{sub}-{"several" if progressive else "one"}', saved(
                    noisy('RGB', w, h), 'JPEG', quality=90, progressive=progressive, subsampling=sub)
    yield 'whole', 'jpeg-cmyk', saved(noisy('CMYK', 801, 603), 'JPEG', quality=90)
    yield 'whole', 'jpeg-cmyk-several', saved(noisy('CMYK', 801, 603), 'JPEG', quality=90, progressive=True)
    yield 'whole', 'jpeg-grey-several', saved(noisy('L', 801, 603), 'JPEG', quality=90, progressive=True)
    for name, progressive in (('one', False), ('several', True)):
        true = saved(smooth(64, 64), 'JPEG', progressive=progressive)
        yield 'lies', f'jpeg-says-more-{name}', resized_jpeg(true, 3000, 2000)
        yield 'under', f'jpeg-at-the-limit-{name}', resized_jpeg(true, 4096, 4096)
        yield 'refused', f'jpeg-over-{name}', resized_jpeg(true, 4096, 4097)

    for shape, w, h in (('wide', 1601, 333), ('tall', 333, 1601), ('small', 7, 5), ('square', 1024, 1024)):
        for name, mode, lossless in (('lossy', 'RGB', False), ('alpha', 'RGBA', False), ('lossless', 'RGBA', True)):
            yield 'whole', f'webp-{shape}-{name}', saved(noisy(mode, w, h), 'WEBP', lossless=lossless, quality=80,
                                                         exact=True, method=6)
    yield 'whole', 'webp-smooth-lossless', saved(smooth(1500, 1100), 'WEBP', lossless=True, method=6)
    lossy = saved(noisy('RGB', 64, 64), 'WEBP')
    raster = next(body for name, body in chunks(lossy) if name == b'VP8 ')
    canvas = bytes(4) + (3000 - 1).to_bytes(3, 'little') + (2000 - 1).to_bytes(3, 'little')
    yield 'refused', 'webp-canvas-says-more', riff(chunk(b'VP8X', canvas), chunk(b'VP8 ', raster))
    # The size is the raster's own, 14 bits a side after its start code.
    more = bytearray(raster)
    struct.pack_into('<HH', more, 6, 3000, 2000)
    yield 'lies', 'webp-says-more', riff(chunk(b'VP8 ', bytes(more)))
    struct.pack_into('<HH', more, 6, 4096, 4096)
    yield 'under', 'webp-at-the-limit', riff(chunk(b'VP8 ', bytes(more)))
    struct.pack_into('<HH', more, 6, 4096, 4097)
    yield 'refused', 'webp-over', riff(chunk(b'VP8 ', bytes(more)))
    yield 'wants', 'webp-tables', webp_groups(1024)


def run(work):
    jpeg, flags, includes = build_wrapper_objects(work)
    webp, _, _ = build_wrapper(work / 'webp')
    sources = ['tools/test_image_memory_host.c', 'userland/libimage/image.c', 'userland/libimage/gif.c',
               'userland/libimage/ico.c', 'userland/libpng/png.c', 'userland/libgzip/inflate.c',
               'userland/libgzip/zlib.c', 'userland/libos64/crc32.c']
    includes += ['-I' + str(ROOT / 'userland' / p / 'include') for p in ('libimage', 'libpng', 'libgzip', 'libwebp')]
    subprocess.run([*flags, *includes, '-no-pie', *[str(ROOT / p) for p in sources], *map(str, jpeg + webp),
                    '-Wl,--gc-sections', '-o', str(work / 'memory')], check=True)
    asked = []
    for kind, name, data in files():
        path = work / (name + '.file')
        path.write_bytes(data)
        asked += [kind, str(path)]
    subprocess.run([str(work / 'memory'), *asked], check=True,
                   env={**os.environ, 'ASAN_OPTIONS': os.environ.get('ASAN_OPTIONS', 'detect_leaks=1')})


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='image-memory-') as directory:
        run(Path(directory))
