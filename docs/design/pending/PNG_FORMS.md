# PNGs that are not as the format says

A PNG on a page may be cut short, carry a wrong checksum, hold a chunk where
none belongs, or be larger than a decoder likes. The other browsers show most
of these, and tell the page that the picture loaded. A page that waits for a
picture's `load` goes on there; where the picture is refused it gets `error`
and stops.

What follows is captured from our own files, one fault or oddity each, in
headless Chrome 159 and Firefox 161: an `<img>`, then `decode()`, then a
canvas's pixels. Where the two differ yonder does as Chrome does, for every
agent: Firefox tells the page the same (`load`) in nearly every row, and
differs in how much of a damaged picture it draws.

## Who is shown a damaged picture

**A web page, and nobody else.** libpng has two doors:

- `os64_png_decode` answers for a FILE. A picture that is not whole, or not as
  the format says, is refused. Every program that decodes a picture of its own
  or one a person gives it uses it: the desktop's icons, the wallpaper, a
  viewer.
- `os64_png_decode_told` answers for a PAGE'S picture and shows what came of
  it. libimage passes it on as `os64_image_decode_told`, and yonder's pictures
  (an `<img>`, a style's picture, what a canvas reads back, a PNG inside an
  ICO, and a picture opened in yonder by its own address, from the disk too)
  go through it.

The reason for the line is who can act on the fault. A program whose own icon
is damaged has a broken install, and an icon drawn with half its rows missing
hides that; a refusal is seen. A page's author is not here to mend the file,
the page was tried in browsers that show it, and a script that is told `error`
where they say `load` takes a path nobody tested.

## The rule

**Up to the first IDAT the file must hold. From there on a fault ends the
pixels, and not the picture.**

1. **Before the first IDAT's eight bytes of length and type** these refuse the
   picture: a wrong signature; an IHDR that is not first, comes twice, is not
   13 bytes or has a field out of range; a wrong CRC of a critical chunk; a
   PLTE of under 3 or over 770 bytes, or a second one, in any colour type; an
   IEND, or an unknown critical chunk; the end of the file, or a chunk that
   runs past it. An ancillary chunk with a wrong CRC is passed over (but for an
   fdAT, rule 4), and a chunk's type may hold any byte.
2. **PLTE**: a length that is no multiple of 3 loses the odd bytes; entries
   past what the depth can name are kept and never named; in a gray picture it
   is ignored. An index past its end draws the last entry. A palette picture
   without one is clear.
3. **tRNS**: the first usable one counts. Usable is 2 bytes or more in gray, 6
   or more in RGB, and 1 to 256 after a PLTE. Any other is ignored. Under
   16 bits the low byte alone of each sample is compared.
4. **An animation's chunks** before the first IDAT are held to the picture,
   whether or not an acTL is there: an fcTL is 26 bytes, numbered from 0 in
   order, as large as the picture and at its corner, with a dispose of at most
   2 and a blend of at most 1; an fdAT there is an error, whatever its CRC. An
   fcTL with a wrong CRC is passed over and takes no number.
5. **After the first IDAT begins** the IDATs are read while they follow one
   another and until the last row has its bytes. So with every row there, a
   wrong Adler-32, a wrong CRC of the last IDAT, bytes or rows past the last,
   extra chunks and a missing IEND are never met. PLTE and tRNS after the
   first IDAT are ignored.
6. **A fault before the last row** ends the pixels:
   - the file ends, the zlib stream ends early (its last block and an
     Adler-32, right or wrong), or a row's filter byte is none of the five:
     every whole row before it is kept;
   - the zlib stream is broken, an IDAT's CRC is wrong with rows still to
     come, or the IDATs stop with the stream unfinished (its Adler-32 missing
     is enough): rows with a byte among the last 32 KiB inflated are not kept
     either. That is Chrome's, and exact to the row in the captures but for a
     broken deflate stream (below).

   The rows not kept are clear (0,0,0,0), in a picture with no alpha too.
7. **Interlaced**: a pixel no pass has reached is drawn from the block of the
   last pass that has, so a picture cut early is coarse and not full of holes.

The page is told `load`, the size, and `decode()` resolves, even when not one
row was kept.

## Size

A side is held to 1,000,000 for a page's picture, as in Chrome, and to 16384
through the plain door; the pixel cap (16 Mi unless the caller says otherwise, 1 Mi inside an
ICO) bounds the raster for both. The side alone is what bounds the row
buffers, two of `side * 8 + 1` bytes at most, and it keeps `width * 4` and a
filtered row in 32 bits. yonder's layout, painter, scaler, picture memory and
canvas work a picture's size in 64 bits or by the pixel, so a picture 100000
by 1 is one like any other to them.

## Memory safety

Every length is compared with the bytes left before it is used. The raster is
allocated once, from the header, under the pixel cap; the inflater writes into
one row's buffer, bounded by the row. The raster is not cleared first: a
picture is whole only when each of its rows was drawn, which together write
each pixel, and any other has the part that is not kept cleared, the rows a
broken stream takes back with those that never came. An interlaced picture,
whose blocks overlap, is cleared throughout and drawn a second time to the last
row kept, with the same buffers. So a page never reads what the memory held
before, and a damaged picture costs at most two
inflations of its bytes and no allocation a whole one would not make.

## What the record says

Each refusal has a word, and a picture shown without all its rows has one too,
with the rows that came: `YONDER_DIAGNOSTICS.md`, under "Every picture that was
not shown". libpng names the fault, libimage hands it on with what the header
said (`os64_image_told_t`), and yonder writes the line. A format whose decoder
says nothing leaves the facts empty, so another can say its own by the same
door.

## What is not as Chrome has it

Each has a DEBTS row (§ Browser layout):

- a picture of more than 16 Mi pixels is refused;
- where the deflate stream itself is broken Chrome drops some rows more, up to
  26 in the captures; it moves with the sizes of the IDATs;
- colour: a gAMA, cHRM or cICP chunk is not applied;
- an eXIf orientation is not applied;
- an animated PNG shows its default picture and does not move.

## Proof

`tools/test_png_told_host.py` makes a file for each fault, states what it was
made from and how much of it is to be shown, and holds both doors to it under
ASan and UBSan; then every cut and four changes of every byte of a dozen of
them, and every allocation refused. `tools/test_ico_host.py` does the ICO's
pictures through both doors beside Chrome's answers. `tools/pages/png-damaged.html`
is the page to look at.
