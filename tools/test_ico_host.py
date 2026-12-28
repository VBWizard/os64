#!/usr/bin/env python3
"""test_ico_host.py: libimage's ICO decoder beside Chrome 159, and against
files that lie.

Every file is made here, byte by byte. For the ones in cases() Chrome's own
answer was captured (tools/ico_captures/chrome.txt: the size and four pixels of
an `img`), and the decoder must give the same or a difference DIFFERS names
with its reason. Then every prefix of a set of files and every byte of their
headers replaced, under the sanitizers, and an allocation sweep.

  tools/test_ico_host.py              run it all
  tools/test_ico_host.py --page OUT   write the page that asks a browser, whose
                                      text is the captured file's
"""
import argparse, base64, json, os, struct, subprocess, tempfile, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
R, G, B = (255, 0, 0), (0, 200, 0), (0, 0, 255)


def dib(w, h, bpp, colour, *, alpha=255, mask='none', height=None, planes=1, comp=0, used=0, header=40,
        topdown=False, nomask=False, cutmask=0, index=1, palette=None, extra=b'', corner=None):
    """One picture as an ICO holds it: header, palette, colour rows, mask rows.
    `mask` hides none, all, the left half or the first half of the rows stored;
    `corner` is the first stored pixel's colour; `extra` stands between the header
    and the palette, whose colours are three bytes under OS/2's header of 12."""
    stride = (w * bpp + 31) // 32 * 4
    r, g, b = colour
    table = b''
    if bpp <= 8:
        n = used or (1 << bpp)
        if palette is None:
            palette = [(0, 0, 0)] + [(r, g, b)] * (n - 1)
        table = b''.join(bytes((q[2], q[1], q[0], 0))[:3 if header == 12 else 4] for q in palette[:n])
    rows = []
    for y in range(h):
        row, bits = b'', ''
        for x in range(w):
            first = corner is not None and y == 0 and x == 0
            c = corner if first else colour
            if bpp == 32:
                row += bytes((c[2], c[1], c[0], alpha))
            elif bpp == 24:
                row += bytes((c[2], c[1], c[0]))
            elif bpp == 16:
                row += struct.pack('<H', (c[0] >> 3) << 10 | (c[1] >> 3) << 5 | c[2] >> 3)
            else:
                bits += format(0 if first else index, f'0{bpp}b')
        if bpp <= 8:
            row = int(bits.ljust(stride * 8, '0'), 2).to_bytes(stride, 'big')
        rows.append(row.ljust(stride, b'\0'))
    mask_stride = (w + 31) // 32 * 4
    hidden = {'none': 0, 'all': (1 << w) - 1, 'left': ((1 << (w // 2)) - 1) << (w - w // 2), 'first': (1 << w) - 1}[mask]
    masked = (hidden << (mask_stride * 8 - w)).to_bytes(mask_stride, 'big') * h
    if mask == 'first':
        masked = masked[:h // 2 * mask_stride].ljust(h * mask_stride, b'\0')
    if nomask:
        masked = b''
    if cutmask:
        masked = masked[:-cutmask]
    both = height if height is not None else 2 * h
    if topdown:
        both = -both
    if header == 12:
        head = struct.pack('<IHHHH', 12, w, both, planes, bpp)
    else:
        head = struct.pack('<IiiHHIIiiII', header, w, both, planes, bpp, comp, 0, 0, 0, used, 0) + bytes(header - 40)
    return head + extra + table + b''.join(rows) + masked


def png(w, h, colour, alpha=255):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    raw = (b'\0' + bytes((*colour, alpha)) * w) * h
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def ico(*pictures, type=1, reserved=0, count=None, tail=b''):
    """Each picture is (w, h, bits said, bytes), and a dict of what else the
    directory says: size, offset, colours, planes."""
    start = 6 + 16 * len(pictures)
    out, body = struct.pack('<HHH', reserved, type, len(pictures) if count is None else count), b''
    for p in pictures:
        w, h, bpp, data = p[:4]
        said = p[4] if len(p) > 4 else {}
        out += struct.pack('<BBBBHHII', w & 255, h & 255, said.get('colours', 0), 0, said.get('planes', 1), bpp,
                           said.get('size', len(data)), said.get('offset', start + len(body)))
        body += data
    return out + body + tail


def P(w, bpp, colour, **k):
    return (w, w, bpp, dib(w, w, bpp, colour, **k))


def Q(w, colour):
    return (w, w, 32, png(w, w, colour))


def one(w, bpp, colour=R, **k):
    return ico(P(w, bpp, colour, **k))


def cases():
    c = {}
    # Every depth, its mask, and the colour of the first pixel stored.
    for bpp in (1, 4, 8, 16, 24, 32):
        c[f'bpp{bpp}'] = one(16, bpp)
        c[f'bpp{bpp}-left'] = one(16, bpp, mask='left')
        c[f'bpp{bpp}-corner'] = one(16, bpp, corner=B)
    c['bpp2'] = one(16, 2)
    c['bpp5'] = one(16, 4).replace(struct.pack('<HH', 1, 4) + bytes(4), struct.pack('<HH', 1, 5) + bytes(4))
    for w in (1, 15, 17, 31, 33):
        c[f'odd{w}'] = one(w, 24, mask='left')
        c[f'odd{w}-1'] = one(w, 1, mask='left')
    # Alpha beside the mask.
    c['a0'] = one(16, 32, alpha=0)
    c['a0-left'] = one(16, 32, alpha=0, mask='left')
    c['a128'] = one(16, 32, alpha=128)
    c['a128-left'] = one(16, 32, alpha=128, mask='left')
    c['a255-all'] = one(16, 32, mask='all')
    mixed = bytearray(dib(16, 16, 32, R, alpha=0))
    mixed[43] = 7
    c['a-one-pixel'] = ico((16, 16, 32, bytes(mixed)))
    c['24-all'] = one(16, 24, mask='all')
    c['xor-white'] = one(16, 24, (255, 255, 255), mask='all')
    # PNG pictures.
    c['png'] = ico(Q(16, G))
    c['png256'] = ico((0, 0, 32, png(256, 256, G)))
    c['png512'] = ico((0, 0, 32, png(512, 512, G)))
    c['png-lies'] = ico((16, 16, 32, png(48, 48, G)))
    c['png-alpha'] = ico((16, 16, 32, png(16, 16, G, 90)))
    c['png-wide'] = ico((32, 16, 32, png(32, 16, G)))
    c['bmp256'] = ico((0, 0, 32, dib(256, 256, 32, R)))
    # Which picture, and by whose word.
    c['16-32-48'] = ico(P(16, 32, R), P(32, 32, G), P(48, 32, B))
    c['48-32-16'] = ico(P(48, 32, B), P(32, 32, G), P(16, 32, R))
    c['32-48-16'] = ico(P(32, 32, G), P(48, 32, B), P(16, 32, R))
    c['same-4-32'] = ico(P(32, 4, R), P(32, 32, G))
    c['same-32-4'] = ico(P(32, 32, G), P(32, 4, R))
    c['same-same'] = ico(P(32, 32, R), P(32, 32, G))
    c['same-8-24-32'] = ico(P(32, 8, R), P(32, 24, G), P(32, 32, B))
    c['big-4-small-32'] = ico(P(48, 4, R), P(32, 32, G))
    c['png48-bmp48'] = ico(Q(48, G), P(48, 32, R))
    c['bmp48-png48'] = ico(P(48, 32, R), Q(48, G))
    c['dir-bpp-lies'] = ico((32, 32, 32, dib(32, 32, 4, R)), (32, 32, 4, dib(32, 32, 32, G)))
    c['dir-bpp-0'] = ico((32, 32, 0, dib(32, 32, 4, R)), (32, 32, 0, dib(32, 32, 32, G)))
    c['dir-colours'] = ico((32, 32, 0, dib(32, 32, 4, R), {'colours': 16}), (32, 32, 0, dib(32, 32, 8, G)))
    c['wide-tall'] = ico((48, 16, 32, dib(48, 16, 32, R)), P(32, 32, G))
    c['area'] = ico((64, 8, 32, dib(64, 8, 32, R)), P(24, 32, G))
    c['dir-small-lie'] = ico((16, 16, 32, dib(48, 48, 32, R)), P(32, 32, G))
    c['dir-size-lie-one'] = ico((16, 16, 32, dib(32, 32, 32, R)))
    c['dir-size-lie-big'] = ico((48, 48, 32, dib(32, 32, 32, R)))
    # A picture that does not decode.
    c['best-broken'] = ico((48, 48, 32, b'junk' * 20), P(32, 32, G))
    c['best-cut'] = ico(P(16, 32, G), (48, 48, 32, dib(48, 48, 32, R)[:600]))
    c['small-broken'] = ico((16, 16, 32, b'junk' * 20), P(32, 32, G))
    c['best-png-cut'] = ico(P(16, 32, G), (48, 48, 32, png(48, 48, R)[:60]))
    # The height, which counts both rasters.
    c['height-single'] = one(16, 32, height=16)
    c['height-odd'] = one(16, 32, height=33)
    c['height-zero'] = one(16, 32, height=0)
    c['topdown'] = one(16, 32, topdown=True, corner=B)
    c['height-huge'] = one(16, 32, height=1 << 20)
    # A file that ends early.
    c['no-mask'] = one(16, 24, nomask=True)
    c['no-mask32'] = one(16, 32, nomask=True)
    c['no-mask32-a0'] = one(16, 32, nomask=True, alpha=0)
    c['cut-mask'] = one(16, 24, mask='left', cutmask=20)
    c['cut-mask32'] = one(16, 32, mask='left', cutmask=20)
    c['cut-raster'] = one(16, 24)[:400]
    c['cut-header'] = one(16, 24)[:40]
    # What the directory says of a picture's bytes.
    whole = dib(16, 16, 24, R)
    c['size-short'] = ico((16, 16, 24, whole, {'size': 100}))
    c['size-zero'] = ico((16, 16, 24, whole, {'size': 0}))
    c['size-huge'] = ico((16, 16, 24, whole, {'size': 1 << 31}))
    c['size-nomask'] = ico((16, 16, 24, dib(16, 16, 24, R, mask='left'), {'size': 40 + 768}))
    c['offset-past'] = ico((16, 16, 24, whole, {'offset': 9999999}))
    c['offset-dir'] = ico((16, 16, 24, whole, {'offset': 4}))
    c['offset-shared'] = ico((16, 16, 24, whole, {'offset': 38}), (32, 32, 24, dib(16, 16, 24, G), {'offset': 38}))
    c['count-0'] = ico((16, 16, 24, whole), count=0)
    c['count-more'] = ico((16, 16, 24, whole), count=2)
    c['count-less'] = ico(P(16, 32, R), P(48, 32, G), count=1)
    c['cur'] = ico(P(16, 32, R), type=2)
    c['type0'] = ico(P(16, 32, R), type=0)
    c['type3'] = ico(P(16, 32, R), type=3)
    c['reserved'] = ico(P(16, 32, R), reserved=1)
    # The picture's own header.
    c['core'] = ico((16, 16, 24, dib(16, 16, 24, R, header=12)))
    c['v4'] = one(16, 32, header=108)
    c['v5'] = one(16, 32, header=124)
    c['hdr-lies'] = one(16, 32).replace(struct.pack('<Ii', 40, 16), struct.pack('<Ii', 4000, 16))
    c['planes0'] = one(16, 24, planes=0)
    c['planes2'] = one(16, 24, planes=2)
    c['bitfields'] = one(16, 32, comp=3, extra=struct.pack('<III', 0xff0000, 0xff00, 0xff))
    c['bitfields16'] = one(16, 16, comp=3, extra=struct.pack('<III', 0xf800, 0x7e0, 0x1f))
    c['rle8'] = one(16, 8, comp=1)
    c['used16'] = one(16, 8, used=16)
    c['used2of4'] = one(16, 4, used=2)
    c['used-over'] = one(16, 8, used=300, palette=[(0, 0, 0)] + [R] * 299)
    c['index-over'] = one(16, 8, used=4, index=9)
    c['used-huge'] = one(16, 8).replace(struct.pack('<iiII', 0, 0, 0, 0), struct.pack('<iiII', 0, 0, 1 << 30, 0), 1)
    c['with-file-header'] = ico((16, 16, 24, b'BM' + struct.pack('<IHHI', 0, 0, 0, 54) + whole))
    c['tail'] = ico(P(16, 32, R), tail=b'x' * 999)
    c['many'] = ico(*[P(16, 32, R)] * 80, P(48, 32, G))
    c['empty'] = b'\0\0\1\0'
    c['bmp-wide'] = ico((0, 0, 32, dib(300, 4, 32, R)))
    # A cursor's directory has its hot spot where an icon's has planes and depth.
    c['cur-spot-low'] = ico((32, 32, 31, dib(32, 32, 1, R), {'colours': 2, 'planes': 0}),
                            (32, 32, 0, dib(32, 32, 32, G), {'planes': 0}), type=2)
    c['cur-spot-same'] = ico((32, 32, 5, dib(32, 32, 1, R), {'colours': 2, 'planes': 5}),
                             (32, 32, 5, dib(32, 32, 32, G), {'planes': 5}), type=2)
    c['cur-no-colours'] = ico((32, 32, 1, dib(32, 32, 1, R)), (32, 32, 9, dib(32, 32, 32, G)), type=2)
    c['cur-sizes'] = ico((16, 16, 40, dib(16, 16, 32, R)), (32, 32, 0, dib(32, 32, 32, G)), type=2)
    # A mask whose rows are not alike, both ways up.
    c['mask-first'] = one(16, 24, mask='first')
    c['mask-first-topdown'] = one(16, 24, mask='first', topdown=True)
    # Pixels that share a byte, and each colour of 16 bits.
    c['bpp2-corner'] = one(16, 2, corner=B)
    c['bpp16-green'] = one(16, 16, G)
    # OS/2's header, with colours: it has no count of them to read.
    c['core1'] = ico((16, 16, 1, dib(16, 16, 1, R, header=12)))
    c['core8'] = ico((16, 16, 8, dib(16, 16, 8, R, header=12, palette=[(0, 0, 0)] + [R] * 5 + [(2, 0, 0), (0, 0, 0)] + [R] * 248)))
    # Depths there are none of.
    for bpp in (0, 3, 48, 64):
        c[f'depth{bpp}'] = one(16, 32).replace(struct.pack('<HH', 1, 32) + bytes(4), struct.pack('<HH', 1, bpp) + bytes(4))
    # A side of 0 is 256, either side.
    c['width-0-first'] = ico((0, 32, 32, dib(256, 32, 32, G)), (64, 32, 32, dib(64, 32, 32, R)))
    c['height-0-first'] = ico((32, 0, 32, dib(32, 256, 32, G)), (32, 64, 32, dib(32, 64, 32, R)))
    return c


# Where the answer is not Chrome's, whose is kept and why. Chrome gives a
# picture that breaks off as one of the directory's size with the rows it has,
# none for some, and fires `load`; here the next best picture is shown, or it is
# an error (on a page a PNG that breaks off is shown as Chrome has it:
# PAGE_AS_CHROME). Where the directory and the picture disagree about the size,
# the picture's is used.
RED = 'tl 255,0,0,255 | tr 255,0,0,255 | bl 255,0,0,255 | mid 255,0,0,255'
GREEN = RED.replace('255,0,0,', '0,200,0,')
DIFFERS = {
    'png512': ('512x512 | ' + GREEN, 'the picture is larger than a directory can say'),
    'png-lies': ('48x48 | ' + GREEN, 'the picture is not the size the directory says'),
    'dir-size-lie-one': ('32x32 | ' + RED, 'the picture is not the size the directory says'),
    'dir-size-lie-big': ('32x32 | ' + RED, 'the picture is not the size the directory says'),
    'offset-shared': ('16x16 | ' + RED, 'the picture is not the size the directory says'),
    'height-single': ('16x8 | ' + RED, 'the picture is not the size the directory says'),
    'bmp-wide': ('300x4 | ' + RED, 'the picture is not the size the directory says'),
    'wide-tall': ('32x32 | ' + GREEN, 'pictures of two shapes, which Chrome gives the width of one and the height of the other'),
    'area': ('24x24 | ' + GREEN, 'pictures of two shapes, which Chrome gives the width of one and the height of the other'),
    'best-broken': ('32x32 | ' + GREEN, 'the best picture does not decode'),
    'best-cut': ('16x16 | ' + GREEN, 'the best picture does not decode'),
    'best-png-cut': ('16x16 | ' + GREEN, 'the best picture does not decode'),
    'count-more': ('16x16 | ' + RED, 'the best picture does not decode'),
    'bitfields': ('error (unsupported variant)', 'masks for the colours are not decoded (DEBTS)'),
    'bitfields16': ('error (unsupported variant)', 'masks for the colours are not decoded (DEBTS)'),
    'rle8': ('error (unsupported variant)', 'run lengths are not decoded'),
    'core8': ('16x16 | ' + RED, "Chrome takes the mask of an OS/2 picture with a palette from the palette's own bytes"),
}
# Of those, the ones a page's door (os64_image_decode_told) shows as Chrome does.
PAGE_AS_CHROME = ('best-png-cut',)


def own_cases():
    """(name, file, wanted size, answer): what chrome.txt does not hold."""
    three = ico(P(16, 32, R), P(48, 32, B), P(32, 32, G))
    blue = RED.replace('255,0,0,', '0,0,255,')
    malformed, limit = 'error (malformed image)', 'error (image resource limit)'
    out = [(f'want-{want}', three, want, answer) for want, answer in (
        (1, '16x16 | ' + RED), (16, '16x16 | ' + RED), (17, '32x32 | ' + GREEN), (32, '32x32 | ' + GREEN),
        (33, '48x48 | ' + blue), (48, '48x48 | ' + blue), (49, '48x48 | ' + blue), (4000000000, '48x48 | ' + blue))]
    out += [
        ('want-more-bits', ico(P(16, 4, R), P(16, 32, G)), 16, '16x16 | ' + GREEN),
        ('want-longer-side', ico((16, 32, 32, dib(16, 32, 32, R)), P(16, 32, G)), 16, '16x16 | ' + GREEN),
        ('want-of-256', ico(P(48, 32, R), (0, 0, 32, png(256, 256, G))), 100, '256x256 | ' + GREEN),
        ('want-broken', ico((16, 16, 32, b'junk' * 20), P(32, 32, G)), 16, '32x32 | ' + GREEN),
        ('want-of-a-png', png(20, 20, G), 16, '20x20 | ' + GREEN),
        # The caps, each at its last value allowed and one past.
        ('entries-256', ico(*[(16, 16, 32, b'')] * 255, P(48, 32, G)), 0, '48x48 | ' + GREEN),
        ('entries-257', ico(*[(16, 16, 32, b'')] * 256, P(48, 32, G)), 0, limit),
        ('tries-8', ico(*[(48, 48, 32, b'junk' * 20)] * 7, P(32, 32, G)), 0, '32x32 | ' + GREEN),
        ('tries-9', ico(*[(48, 48, 32, b'junk' * 20)] * 8, P(32, 32, G)), 0, malformed),
        ('side-1024', ico((0, 0, 1, dib(1024, 1024, 1, R))), 0, '1024x1024 | ' + RED),
        ('side-1025', ico((0, 0, 1, dib(1025, 4, 1, R))), 0, limit),
        ('high-1025', ico((0, 0, 1, dib(4, 1025, 1, R))), 0, limit),
        ('png-1024', ico((0, 0, 32, png(1024, 1024, G))), 0, '1024x1024 | ' + GREEN),
        ('png-1025', ico((0, 0, 32, png(1025, 1024, G))), 0, limit),
        ('png-long', ico((0, 0, 32, png(4096, 16, G))), 0, '4096x16 | ' + GREEN),
        # The first refusal is the answer.
        ('refusals', ico((48, 48, 8, dib(48, 48, 8, R, comp=1)), (32, 32, 32, b'')), 0, 'error (unsupported variant)'),
        ('refusals-other-way', ico((48, 48, 32, b'junk' * 20), (32, 32, 8, dib(32, 32, 8, R, comp=1))), 0, malformed),
        # A header of a length there is none of, whole in the file, whose
        # fields at a longer one's places would be past it.
        ('header-20', ico((16, 16, 8, struct.pack('<IiiHHII', 20, 16, 32, 1, 8, 0, 0))), 0, 'error (unsupported variant)'),
        # The most negative numbers there are.
        ('width-least', one(16, 32).replace(struct.pack('<Iii', 40, 16, 32), struct.pack('<Iii', 40, -1 << 31, 32)), 0, malformed),
        ('height-least', one(16, 32).replace(struct.pack('<Iii', 40, 16, 32), struct.pack('<Iii', 40, 16, -1 << 31)), 0, limit),
        # A mask that stops short under rows stored from the top.
        ('mask-short-topdown', ico((16, 16, 24, dib(16, 16, 24, R, mask='all', topdown=True, cutmask=32))), 0,
         '16x16 | tl 255,0,0,255 | tr 255,0,0,255 | bl 0,0,0,0 | mid 0,0,0,0'),
        # Cut where the directory says nothing about the bytes.
        ('raster-whole', ico((16, 16, 24, dib(16, 16, 24, R, nomask=True), {'size': 0})), 0, '16x16 | ' + RED),
        ('raster-short-by-one', ico((16, 16, 24, dib(16, 16, 24, R, nomask=True), {'size': 0}))[:-1], 0, malformed),
        ('palette-short-by-one', ico((16, 16, 8, dib(16, 16, 8, R)[:40 + 1023], {'size': 0})), 0, malformed),
    ]
    return out


HOSTILE = ('bpp1-left', 'bpp2-corner', 'bpp4', 'bpp8', 'used2of4', 'bpp16', 'bpp24-left', 'bpp32', 'core', 'core1', 'v5',
           'topdown', 'mask-first-topdown', 'png', 'same-4-32', 'png48-bmp48', 'best-broken', 'cur', 'cur-spot-low')
SWEPT = ('bpp1', 'bpp24', 'bpp32', 'core', 'png', '16-32-48', 'best-broken')


def write_page(out):
    files = {k: base64.b64encode(v).decode() for k, v in cases().items()}
    out.write_text('''<!doctype html><pre id=out></pre><script>const C=''' + json.dumps(files) + ''';
(async()=>{const t=[];for(const [k,v] of Object.entries(C)){const i=new Image;i.src='data:image/x-icon;base64,'+v;
const ok=await new Promise(y=>{i.onload=()=>y(1);i.onerror=()=>y(0)});if(!ok){t.push(k+' | error');continue}
const w=i.naturalWidth,h=i.naturalHeight,c=document.createElement('canvas');c.width=w;c.height=h;
const x=c.getContext('2d');x.drawImage(i,0,0);const p=(a,b)=>[...x.getImageData(a,b,1,1).data].join(',');
t.push(k+' | '+w+'x'+h+' | tl '+p(0,0)+' | tr '+p(w-1,0)+' | bl '+p(0,h-1)+' | mid '+p(w>>1,h>>1))}
out.textContent=t.join('\\n');document.title='done'})()</script>''')


def run(work):
    sources = ['userland/libimage/image.c', 'userland/libimage/gif.c', 'userland/libimage/ico.c', 'userland/libpng/png.c',
               'userland/libgzip/inflate.c', 'userland/libgzip/zlib.c', 'userland/libos64/crc32.c', 'tools/test_ico_host.c']
    includes = [f'userland/{p}/include' for p in ('libimage', 'libos64', 'libpng', 'libgzip', 'libjpeg', 'libwebp')]
    program = work / 'test'
    subprocess.run(['cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', *['-I' + str(ROOT / p) for p in includes + ['abi/include']],
                    *[str(ROOT / p) for p in sources], '-o', str(program)], check=True)
    env = dict(os.environ)
    env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')

    def ask(mode, name, data, *more):
        path = work / (name + '.ico')
        path.write_bytes(data)
        done = subprocess.run([str(program), mode, str(path), *more], env=env, capture_output=True, text=True)
        if done.returncode != 0:
            raise SystemExit(f'FAIL {mode} {name}: exit {done.returncode}\n{done.stderr}')
        return done.stdout.strip()

    files = cases()
    chrome = {}
    for line in (ROOT / 'tools/ico_captures/chrome.txt').read_text().splitlines():
        name, answer = line.split(' | ', 1)
        chrome[name] = answer
    failed = []
    if set(chrome) != set(files):
        failed.append(f'the captured names and the cases are not the same: {sorted(set(chrome) ^ set(files))}')
    for name, data in files.items():
        got = ask('show', name, data)
        if name not in DIFFERS:
            got = got.split(' (')[0]            # Chrome does not say which error
        want = DIFFERS[name][0] if name in DIFFERS else chrome.get(name)
        if got != want:
            failed.append(f'{name}: {got}, and not {want}')
        if name in DIFFERS and got == chrome.get(name):
            failed.append(f'{name}: as Chrome has it, and listed as a difference')
        # A page's door differs in the PNGs whose pixels break off.
        page = chrome[name] if name in PAGE_AS_CHROME else want
        got = ask('page', name, data)
        if name not in DIFFERS:
            got = got.split(' (')[0]
        if got != page:
            failed.append(f'{name}, on a page: {got}, and not {page}')
    print(f'{len(files)} files beside Chrome 159, {len(DIFFERS)} of them different by name')
    broken = png(48, 48, R)
    crc, chunk = broken[:29] + b'\0\0\0\0' + broken[33:], broken[:33] + b'\0\0\0\0ABCD' + struct.pack('>I', zlib.crc32(b'ABCD')) + broken[33:]
    for name, data, want in (
            ('page-next', ico((48, 48, 32, crc), P(16, 32, G)), '16x16 | ' + GREEN),
            ('page-first-word', ico((48, 48, 32, crc), (16, 16, 32, chunk)), 'error (malformed image: crc)'),
            ('page-other-word', ico((48, 48, 32, chunk), (16, 16, 32, crc)), 'error (unsupported variant: unknown chunk)')):
        got = ask('page', name, data)
        if got != want:
            failed.append(f'{name}: {got}, and not {want}')
    own = own_cases()
    for name, data, size, want in own:
        got = ask('show', name, data, str(size))
        if got != want:
            failed.append(f'{name}: {got}, and not {want}')
    print(f'{len(own)} of our own: the size asked for, and the caps')
    for name in HOSTILE:
        print('hostile', name, ask('hostile', name, files[name]))
    for name in SWEPT:
        print('sweep', name, ask('sweep', name, files[name]))
    if failed:
        raise SystemExit('\n'.join('FAIL ' + f for f in failed))
    print('PASS ICO')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--page', type=Path)
    a = parser.parse_args()
    if a.page:
        write_page(a.page)
    else:
        with tempfile.TemporaryDirectory(prefix='ico-host-') as p:
            run(Path(p))
