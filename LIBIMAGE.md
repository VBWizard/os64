# libimage and the image codecs — pictures stay in userland

*The design record for decoding image files in os64: where the format
boundaries live, how applications get one common pixel plane, and why PNG and
JPEG do not belong in either the kernel or the foundational C library. Design
settled 2026-09-03.*

## The ruling

**Image processing does not belong in libos64.** libos64 is the runtime every
program carries: heap, memory, strings, I/O, processes, time, and the thin GUI
ABI. Making it depend on an image decoder would make `cat`, `husk`, and every
other program load code for parsing pictures.

Serious formats get separate codec libraries. They have different algorithms,
dependencies, test populations, security surfaces, and—in JPEG's case—likely
different authors and licensing. A small `libimage` layer gives applications
one front door and one output representation without turning the codecs into
one source-code blob.

The split is by **codec**, not mechanically by filename extension:

- `libpng.so` owns PNG parsing and decoding.
- `libjpeg.so` owns JPEG parsing and decoding. `.jpg` and `.jpeg` are names for
  the same codec, not two libraries.
- BMP, PPM, GIF and ICO are small leaf decoders and can live directly in `libimage.so`.
  A shared object apiece would add machinery without buying an independent
  implementation boundary.
- `libimage.so` owns magic-byte detection, dispatch, common status mapping,
  and the normalized image returned to applications. It does not implement
  PNG or JPEG internally.

## Target dependency graph

```text
gview / desktop / future image consumers
                  |
             libimage.so
             |    |    |
  BMP/PPM/GIF/ICO |    +--> libjpeg.so --------+
             |    |                             |
             |    +--> libpng.so                |
             |              |                   |
             |          libgzip.so              |
             |       (raw RFC 1951 DEFLATE)     |
             |              |                   |
             +--------------+-------------------+
                            |
                        libos64.so
                 (heap, memory and runtime primitives)
```

The arrows point toward dependencies. They never point back upward:

- libos64 must not acquire a `DT_NEEDED` on an image library.
- libgzip knows nothing about PNG; its raw inflater is useful beyond images.
- libpng knows nothing about windows, drawing, or the format dispatcher.
- libimage knows nothing about surfaces or the compositor. It produces pixels;
  libdraw decides where those pixels go.

This makes the codec libraries optional in the meaningful sense: programs
that do not process images never load them. A program linking `libimage.so`
will load its declared codecs even if a particular file is a PPM. That is an
acceptable trade: the loader shares their read-only pages between processes,
and only image-aware programs pay it. os64 does not need runtime codec plugins
or `dlopen` merely to avoid a few shared mappings; measurements must provide a
reason before that machinery exists.

## Where the tree stands

`userland/libimage/image.c` owns BMP/PPM decoding, complete-file loading, magic
selection and status mapping. `userland/libimage/gif.c` owns GIF raster
decoding and incremental image sequences, documented in [GIF.md](GIF.md) and
[GIF_ANIMATION.md](GIF_ANIMATION.md), and `userland/libimage/ico.c` ICO files
(§ ICO below). The public headers are `image/image.h` and `image/sequence.h`.
`gview` and `desktop` link libimage; no image symbols remain in libos64.

`libpng.so` supplies sequential and Adam7 PNG through libgzip's raw inflater.
`libjpeg.so` supplies the bounded libjpeg-turbo decoder and photo orientation
recorded in [JPEG.md](JPEG.md). Every format shares the image result below.
`giftest` checks GIF decoding, animation sequences and file loading; `pngtest` checks the PNG codec;
`jpegtest` checks JPEG and the common image entry points through their
shared-library dependencies in ring 3.

## ICO

An ICO is one picture at several sizes: a directory, then for each entry a PNG
or a BMP without its file header, followed by a one-bit mask of the pixels that
are not drawn. A CUR has another number in its header and each picture's hot
spot where an ICO has its depth, and decodes too. The rules are Chrome 159's,
captured for 128 files made for it (`tools/ico_captures/chrome.txt`):

- `os64_image_decode` gives the largest area, then the most bits a pixel, then
  the first in the file, all by the directory's word. A depth of 0 there is
  worked out from the number of colours; a CUR's pictures have none, so the
  first of the largest is given.
- A 32-bit picture's alpha is used as it is and its mask is not read, even when
  every alpha is 0. At any other depth the mask alone says what is drawn. Its
  rows go from the bottom up even where the colours' go from the top, and rows
  a short mask does not reach are drawn.
- An entry whose bytes would pass the end of the file is broken. A size that is
  merely wrong is not used for anything else.

`os64_image_decode_near` takes how long the picture's longer side will be shown
and gives the smallest picture at least that large by the directory's word, or
the largest there is. Any other format gives the one picture it has.

`os64_image_decode_told` chooses the same way for a WEB PAGE'S picture, and
takes a PNG that is damaged past the start of its pixels as the picture it is,
its missing rows clear, saying what ended it. The two doors above refuse such a
picture. [PNG_FORMS.md](docs/design/pending/PNG_FORMS.md) is the rule and who
asks by which door.

Where this differs from Chrome 159, by the captured file's name, each held by
the test's `DIFFERS`:

| file | Chrome 159 | here | why |
|---|---|---|---|
| `png512`, a 512 x 512 PNG under a directory that can say 256 at most | 256 x 256, empty | the picture, 512 x 512 | the picture is whole, and only its directory cannot name its size |
| `png-lies`, `dir-size-lie-one`, `bmp-wide`, a picture larger than its directory says | the directory's size, empty | the picture at its own size | the same |
| `dir-size-lie-big`, `offset-shared`, `height-single`, a picture smaller than its directory says | the directory's size, the picture in a corner of it | the picture at its own size | the same; nothing is padded |
| `wide-tall`, `area`, pictures of two shapes | the widest of them by the tallest, the chosen one in a corner | the chosen one at its own size | the size is that of what is drawn |
| `best-broken`, `best-cut`, `best-png-cut`, `count-more`, whose best picture does not decode | the directory's size, empty or drawn as far as it goes | the next best, of up to eight tried | an icon with one bad size is still an icon; one with no picture that decodes is an error, where Chrome shows the rows it could read and fires `load`. Through a page's door `best-png-cut` is as Chrome has it |
| `bitfields`, `bitfields16`, colours packed by masks | the picture | refused | DEBTS books it with the BMP's |
| `rle8`, run lengths | 16 x 16, empty | refused | neither draws it; an `img` here says `error` |
| `core8`, OS/2's header with a palette | the colours, under a mask read from the palette's bytes | the colours, under the picture's own mask | Chrome reads the mask from the wrong place |

The caps: 256 entries, 1,024 x 1,024 pixels for what an entry holds and, for a
BMP picture, a side of 1,024, so one decode's largest allocation is 4 MiB. A
directory can say no side over 256. A file whose pictures are all refused late
costs as much as decoding eight, one at a time.
`tools/test_ico_host.py` holds all of this, cuts files at
every length, writes over every byte of their headers and refuses each
allocation in turn, under ASan and UBSan.

## The common result

The format-neutral output remains the representation the GUI already speaks:

- width and height as bounded unsigned dimensions;
- one tightly packed `uint32_t` per pixel;
- top row first;
- `0xAARRGGBB` color;
- storage owned by the result and released through its library's matching
  free call.

PNG preserves real alpha; GIF supplies transparent or opaque palette pixels
on a transparent canvas; ICO supplies its picture's alpha or its mask. JPEG has no alpha and supplies `0xff`. BMP continues
to supply `0xff` until support for a variant with an actual alpha mask arrives.
The decoder produces pixels, not a surface: pitch, clipping, blending,
placement, damage, and publication remain libdraw concerns.

`os64_draw_blit` remains an opaque copy. Gview uses the separate
`os64_draw_blend` operation for straight-alpha image pixels over its mat,
including fractional-alpha PNGs and binary-alpha GIFs. The same operation is
available to browser and icon consumers; see [SOURCE_OVER.md](SOURCE_OVER.md).

The common status vocabulary must continue to distinguish:

- unknown format (no recognized magic);
- malformed input (the claimed file is broken or unsafe);
- unsupported variant (a valid form the codec deliberately lacks);
- resource refusal (allocation, file cap, dimensions, or expansion limit).

Collapsing these answers would make a missing feature look like file
corruption—or make hostile input look like an innocent missing feature.

## libpng's boundary

`libpng.so` owns everything between the eight-byte PNG signature and the
normalized pixel plane:

- chunk framing and ordering, critical CRC enforcement, and discard of
  ancillary chunks whose CRC fails;
- IHDR validation and bounded dimension arithmetic;
- concatenating IDAT's logical zlib stream across chunk boundaries;
- zlib header validation and Adler-32 verification around libgzip's raw
  inflater;
- scanline filter reversal;
- supported color types and bit depths, palette expansion, and transparency;
- Adam7 pass placement, packed samples and per-pass filter history;
- rejecting unknown critical chunks while safely skipping unknown ancillary
  chunks.

The library currently decodes only. Encoding, metadata editing, color
management, gamma correction, and APNG each require a real consumer before
they enlarge the contract.

Like DEFLATE and the existing BMP/PPM decoders, PNG parsing is hostile-input
work. Every size is checked before multiplication or allocation, decompressed
output is bounded from IHDR before inflate begins, and no chunk length is
trusted beyond the bytes actually present.

There are two doors. Through `os64_png_decode`, a program's, CRC and Adler
checks are part of a successful decode, not optional diagnostics after pixels
have been published. Through `os64_png_decode_told`, a web page's, the file is
held to the format up to its first IDAT, and a fault after that ends the pixels
and not the picture: OK can come with rows missing, and the caller is told
which fault it was (PNG_FORMS.md).

The codec API uses os64-owned names (`os64_png_*`) even though the shared
object has the conventional `libpng.so` name. That prevents an accidental
claim of source compatibility with the established third-party libpng API.

## JPEG: import the codec, keep the boundary ours

JPEG is a poor candidate for another house implementation. Baseline decoding
alone brings marker parsing, Huffman entropy decoding, quantization, inverse
DCT, chroma upsampling, and color conversion; real files also make progressive
JPEG support valuable. The useful os64 work is the freestanding adaptation,
memory/error boundary, normalized pixel output, and hostile-file proof—not
re-deriving decades of codec behavior.

The JPEG implementation uses a pinned decoder-only import of
[libjpeg-turbo](https://libjpeg-turbo.org/). It supports baseline and
progressive JPEG, has in-memory APIs, and retains the widely used libjpeg API
alongside its simpler TurboJPEG API. Its code is covered by compatible
BSD-style licenses, with attribution requirements recorded in its
[license file](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/main/LICENSE.md).

The port keeps an explicit source manifest and os64-owned adapters:

- decoder and in-memory source path only;
- scalar C first, with SIMD disabled until the ABI and CPU-feature boundary is
  proven;
- os64 allocation and error adapters, with no hosted `stdio`, filesystem, or
  process-exit assumptions escaping the library;
- the smallest auditable source set that still accepts the JPEG population we
  claim to support;
- upstream license texts and modification notices shipped with the source and
  binary distribution.

`stb_image` can be built with only its JPEG decoder and could fit this same
library boundary. libjpeg-turbo was selected for its JPEG-specific controls
and optimization options. Its public upstream API stays private to our codec;
applications use os64-owned names and normalized pixels.

## Proof before integration

Each codec earns its place with a host-side pure-buffer harness under ASan and
UBSan before QEMU is involved. `tools/test_png_host.sh` supplies the PNG
harness, including:

- independently produced images for every claimed color type and bit depth;
- all five scanline filters, including first-row and one-byte-per-pixel edges;
- IDAT split at hostile byte positions and across multiple chunks;
- stored, fixed-Huffman, and dynamic-Huffman DEFLATE supplied by the existing
  inflater tests;
- palette and transparency cases with exact expected ARGB pixels;
- bad signature, chunk order, length, CRC, zlib header, Adler-32, filter byte,
  and truncated stream refusals;
- dimensions and expansion claims that prove refusal occurs before an
  oversized allocation;
- exact pixel cross-checks against an independent host decoder.

QEMU then proves the integration facts the host cannot: shared-library loading,
the real heap, filesystem reads, drawing, and freeing through the public ABI.
The visual check is the last check, not the first; a symmetrical picture can
look correct while rows, channels, or alpha are wrong.

## The durable rule

**libos64 provides the world an image library needs; it does not become the
image library. libimage chooses a codec; it does not absorb one. Each serious
codec owns its format all the way from magic bytes to normalized pixels.**
