# Image bitmaps

`createImageBitmap()` and `ImageBitmap`: a picture a script holds, whole and
still, whatever becomes of the img, the canvas or the bytes it was made from.
The arc is three slices, and it is finished with the third.

| Slice | Holds | State |
|---|---|---|
| 1 | the interface; an img, a Blob, a canvas, an ImageData and an ImageBitmap as the source, in a window; the rectangle and the options; `drawImage` of one; `close()` | built |
| 2 | structured clone and transfer: `structuredClone`, `postMessage` to a window, a frame, a port and a worker; the function in a worker | built; `history` state holds none (DEBTS.md: it holds only what JSON does) |
| 3 | a video as the source, and `drawImage` of a video (§ Slice 3) | built |

- **Spec:** HTML, § Images (`ImageBitmap`, `createImageBitmap()`,
  `ImageBitmapOptions`), and the canvas section's "check the usability of the
  image argument".
- **WPT directory:** `html/canvas/element/manual/imagebitmap`.
- **Code:** `userland/libdom/image_bitmap.c`; the pixels lent by
  `canvas_image.c` and yonder's `canvas_source_sized`; a Blob decoded by
  `userland/apps/yonder/bitmap_decode.c`; a copy and a transfer in
  `userland/libdom/clone.c`, their bytes in `clone_pack.c`; a video's picture
  by `d_media_still` (`userland/libdom/media.c`), yonder's `media_still` and
  libmedia's `os64_media_player_still`.
- **Captures:** `tools/bitmap_captures/` and its README. "Chrome" below is
  159, and every row is one of its rows, asked here by
  `tools/test_dom_bitmap.inc`, `tools/test_yonder_bitmap.inc` or, of a video,
  `tools/test_dom_video_picture.inc`.

Not here, and absent rather than half present: OffscreenCanvas,
`bitmaprenderer`, ImageDecoder, VideoFrame.

## The sources

ISE is a rejection with InvalidStateError.

| Source | Chrome | Here |
|---|---|---|
| an img of a whole picture | its natural size in the file's own pixels, whatever its `width` attribute or its density; the largest of an icon; the first of a moving one | the same |
| an img with rows missing | ISE, though the img fired `load` | the same; one whose fault comes after its last row makes a bitmap (DEBTS.md) |
| an img that is broken | ISE, "in the 'broken' state" | the same |
| an img with no src, one still on its way, one in a document with no window | ISE, "not usable" | the same |
| an img given another src after the call | the picture it had | the same |
| an img of an SVG with a size | that size; with a size asked, drawn at it | the same, drawn once; ISE where the drawing itself would pass 8 million pixels, which a cut of a larger SVG does (DEBTS.md) |
| an img of an SVG whose view box has no width or height | a clear bitmap | the same |
| an img of an SVG with no size of its own | ISE unless both sides are asked; then a clear bitmap | ISE; then drawn, as Firefox draws it (DIVERGENCES.md) |
| an img of an SVG no pixels wide or high | ISE | the same |
| a Blob or a File | its bytes decide, its type is not read; ISE for a damaged picture, for an SVG, for text and for none | the same |
| a canvas | a copy; clear with no context; ISE with a side of 0 | the same |
| an ImageData | a copy; ISE once its buffer has been sent away | the same |
| an ImageBitmap | a copy; ISE closed | the same |
| a video | the picture it shows at the call; ISE with none (§ Slice 3) | the same but for the rows listed there |
| anything else, or 0, 3 or 4 arguments | rejects with TypeError; the call never throws | the same |
| an SVG `image` element; an animated WebP or an AVIF | a bitmap | ISE (DEBTS.md) |

## The rectangle and the options

| Given | Answer |
|---|---|
| sx, sy, sw, sh | WebIDL longs, so 1.9 is 1, NaN is 0 and 2^32 + 5 is 5 |
| a side of 0 | RangeError, judged before the source is |
| a negative side | the rectangle on the other side of the corner, not turned over |
| outside the source | clear pixels, at the size asked |
| resizeWidth, resizeHeight | one alone keeps the shape, the other rounded up; 0 is ISE; past an unsigned long is TypeError |
| resizeQuality | `pixelated` takes the nearest pixel, as Chrome to the pixel; the other three are the canvas's smoothing, and the blended pixels are not promised to equal Chrome's (DEBTS.md) |
| imageOrientation | `flipY` turns the bitmap over, after the cut; `none` and `from-image` are one picture, as in Chrome |
| premultiplyAlpha | read for its word; a 2D canvas reads the same pixels back for all three, in Chrome too |
| colorSpaceConversion | read for its word; a picture is kept as its file stores it whichever is asked, and so far no picture's colours are converted (DEBTS.md) |

## When it settles

Everything but a Blob is copied inside the call: a canvas cleared or an img
given another src on the next line changes nothing. Its promise is fulfilled
in a microtask of its own, so a microtask the page asks for next runs before
the bitmap is heard of, while a refusal is a promise already rejected; that is
Chrome 159's order and what WPT's `createImageBitmap-resolves-in-task` asks. A
Blob is answered in a later task of its own, in the order asked. HTML's text
fulfils all of them in tasks.

## Whose window

The error of a refused argument is the function's window's. The bitmap and
its promise belong to the window it is called on. For a window whose frame
has been taken out, a Blob answers undefined and anything else a promise that
waits for good; a Blob asked before then is dropped, its promise unsettled. A
function called with no receiver acts for its own window, as WebIDL says and
as every other of yonder's does, where Chrome refuses it.

## Whose origin

A bitmap carries whether its picture may be read: of an img from another site
fetched without CORS, of a canvas such a picture was drawn on, and of such a
bitmap, whatever the rectangle and the options. Drawn on a canvas it taints
it, and it is kept from a clone and a transfer, as in Chrome: DataCloneError.

## Copied and sent

A clone has the bitmap's size and pixels and none of the properties a page
put on it; the first stays open. A bitmap in the transfer list is closed once
the clone has succeeded whole, so a refusal anywhere closes none. As Chrome
159 to each row of the capture:

| Given | Answer |
|---|---|
| a closed bitmap, one listed twice, or a tainted one | DataCloneError |
| a bitmap named twice in the value | one bitmap in the copy |
| one in the list and nowhere in the value | closed |
| one a getter closes as the value is read, after the bitmap was | the copy has the pixels; if it was to be sent, DataCloneError |

**How it crosses.** Between the realms of a page (a frame, a port, a message
to its own window, `structuredClone`) the record holds a reference to the
pixels, which nobody writes to: no pixel is copied, whether cloned or sent.
To a worker or to another yonder the pixels are bytes of the packed clone, a
copy into it and one out of it, so a bitmap is held to that form's 16 MiB: a
little over 4 million pixels, refused past it with DataCloneError at the
sender (DEBTS.md). The sender lowers a colour above its alpha to the alpha.
The receiver holds width times height to the bytes that are there before it
allocates, and refuses a pack with a colour above its alpha. One whose page
has no room for the pixels refuses the read, a `messageerror`.

## In a worker

The function and the interface are a worker's as a window's, with an
ImageData, a Blob and an ImageBitmap as the source, the elements being a
window's alone. A Blob is decoded on the worker's own thread, in the task
that answers it, one a task and in the order asked: the page's thread and its
two decoding threads have no part in it.

## States

| State | Holds | Ends with |
|---|---|---|
| asked, of a Blob, waiting | a reference to the Blob's bytes | the decoder taking it (four of a window's are out at once), or finding none can |
| asked, of a Blob, out | the decoder's job, which has a copy of the bytes, then the picture | its task: resolved, or ISE; or the window's end, which cancels the job |
| asked, of a Blob, in a worker | a message of the worker's queue and a reference to the Blob's bytes, or for the oldest the decoder's copy of them | that message: decoded and answered; or the worker's end |
| open | its pixels, one block of 4 bytes each, premultiplied, written once and shared with its clones | `close()`, sent away, the object collected, the window's end; the block goes with the last bitmap or message that holds it |
| closed | nothing; 0 by 0 | - |

## What it costs

- A bitmap's pixels are among the bytes a page keeps outside the engine
  (`kept.c`), so they count against the bound on those
  (`os64_dom_options_t.max_body_bytes`) and come back at `close()`, or with
  the last clone of it; the window it was made in is charged for as long.
- A bitmap larger than its source holds at most 8 million pixels, a canvas's
  own limit; Chrome's is larger. One that this or the bound refuses rejects as
  Chrome's own refusal does, and the page's record has a line `image bitmap`
  with its size and the reason, a worker's under the worker's own address.
- A draw of one borrows its pixels: no copy and no allocation, whatever its
  size.
- A window's Blobs are decoded on two threads of their own, made at the first, so a
  page's own pictures never wait for them. A page that never asks has neither
  the threads nor any other cost.
- A decode is charged what it holds at its peak, asked of the file's header
  before anything of the picture's size is allocated (libimage's
  `os64_image_decode_memory`), and is run within that figure
  (`os64_image_decode_within`). The decodes under way, and the pictures not
  yet made bitmaps of, hold 256 MiB together: one that fits waits its turn,
  and one over it alone is no picture. The files handed over and not yet
  decoded hold 256 MiB together as well: one more waits for another of its
  page's to settle, and is no picture when its page has none out. A worker
  decodes one at a time on its own thread, each held to 256 MiB by itself and
  in none of the window's counts.

A charge ends where its bytes are freed, never where a page leaves or a job
is cancelled:

| charge | raised | its bytes are freed | ended |
|---|---|---|---|
| the files handed over (`s_decoder.inputs`, atomic) | by the window, before the copy is allocated | when the decode ends, by its worker; one cancelled before that, by whichever thread disposes of the job | by the same thread, after the free |
| the jobs, 32 at most (`s_decoder.jobs`, atomic) | by the window, before the record is allocated | with the record, by whichever of the window and the pool lets go last | by the same thread, after the free |
| a decode's file, picture and working memory (the pool's `charged`, under its lock) | by the worker that admits it | the file and the working memory at the decode's end, by the worker; the picture when the window has made its bitmap or its page has left, by the window, or by the worker of one still running | by the thread that disposed of the job, after its `release` returns |

What each format is charged, beside its own bytes, for a picture of `w` by `h`:

| format | charged | what stops a header that lies |
|---|---|---|
| PPM | `4wh` | the header is refused when the file is shorter than `3wh` says |
| BMP | `4wh` | the same, of its rows |
| GIF | `4wh` of its screen, and the tables | rows are written into the screen; a frame outside it is refused; at most 4096 by 4096 |
| PNG | `4wh`, two rows and the inflater | rows are counted against the header's; at most 16777216 pixels |
| ICO | a PNG's most at 1048576 pixels, whichever picture is taken | the PNG inside is held to that many pixels, a bitmap inside to 1024 a side |
| JPEG | `4wh`, a row of blocks and 1 MiB, and with several scans every coefficient | libjpeg's allocations are counted against the charge; at most 16777216 pixels |
| WebP | `4wh`, `256w` and 1 MiB, and lossless or with alpha `6wh` and up to 56 MiB of code tables | libwebp's allocations are counted against the charge; at most 16777216 pixels |

`tools/test_image_memory_host.py` holds each to what its decoder allocates,
and `tools/test_bitmap_decode_host.sh` the threads to the budget.

## Slice 3: a video as a picture

`drawImage(video)` and `createImageBitmap(video)`. Both take one loan of the
picture the video shows at the call (`d_media_still`), at its videoWidth by
videoHeight; the rectangle, the options, the nine and the five arguments are
then an img's. "ISE" and "nothing" are one state's two answers: a bitmap
rejects, a draw draws nothing and does not throw.

| The video | Chrome | Here |
|---|---|---|
| no src; one just set; `preload=none`; at `emptied`; after `load()`; failed, also after a picture; a sound alone | nothing, ISE | the same |
| playing | the picture of now, one picture for a whole task; a bitmap is the picture of its call | the same |
| paused, ended, sought past the end | the picture that stands | the same |
| a seek asked for, and at `seeking` | the picture before it (a bitmap may be of the one after) | the picture before it until the player has the new one, in both: what the box shows |
| `width` and `height` attributes, `display: none`, out of the document | no difference | the same |
| pixels not square | as shown: 64 by 48 stored, 128 by 48 drawn | the same |
| turned on its side by its file | as shown: 48 by 64, upright | 64 by 48, as stored and as the box shows it (DEBTS.md, "A picture stored sideways is shown sideways") |
| another origin, no `crossorigin`, whatever it allows | drawn, the canvas tainted | the same |
| another origin with `crossorigin` | clean; one not allowed has failed | the same |
| a `blob:`, a `data:`, a MediaSource | clean | the same |
| a poster over it | the poster is never drawn | the same |
| decoded and not yet on a screen (a poster over it, in no document, the first moment) | nothing, ISE, in the headless browser the capture was made in | lent, as the standard (`readyState` 2 or more) and Firefox have it |
| at its end in no document, taken by a canvas in the last five seconds | its last picture | the same |
| at its end in no document, taken by none in them | its last picture | nothing, ISE: its session is closed (DEBTS.md, "A video in no document that ended") |
| a frame's video | its picture | nothing, ISE: a frame has no media (DEBTS.md) |
| an `<audio>` | TypeError | the same |

**Where browsers part**, for this slice and for any door that takes a video:
where Chrome and Firefox agree against the standard, theirs under every
agent; where they part, Chrome's under the Chrome agent and the standard's
otherwise. At `seeking` and for pixels not square, Chrome's answer is given
under every agent because it is what the box shows, which for the size is
also the standard's natural size.

**`createPattern(video)` is the patterns slice's**, which this section binds:
it takes the same loan, and a video with no picture to lend is a pattern that
paints nothing under the Chrome agent and null otherwise, one branch at the
return, a case for each and a DIVERGENCES row.

### Which picture, and who picks it

| The player | The picture lent |
|---|---|
| none, not opened, failed, or with no picture track | none |
| opened, no picture decoded | none |
| paused | the one shown, or the first one waiting, shown by the ask |
| playing, the page's thread pacing it | the pick a frame of the display would make for the next blank, made now |
| playing on a plane | the one its show thread last showed; nothing is picked |
| seeking | the one before the seek |
| ended | the last one |
| shown, its decoded picture away to be converted for a new box size | the picture kept from the last ask if it is the same one; else the call waits for that one conversion |

The pick goes through the same function as the display frame's
(`video_frame_taken`), so a box whose picture a script moved on is painted
with it, and a video nobody watches moves when a script asks. A video past the
ones yonder draws has a player and no slot, and is lent like any other.

The loan ends inside the call: nothing is pinned between calls, and a player
that closes or a page that goes has nothing of a canvas's to wait for.

### The conversion, the kept picture and the wait

The player's own pictures are converted for the box, the wrong size for a
canvas, so a still is converted from the decoded picture, on the page's
thread, with a converter of its own (`os64_media_player_still`). The decoded
picture goes back to FFmpeg on the decoding thread alone (media.c § THREADS).

libdom keeps one block an element between the calls, holding the picture and
its number:

| Moment | What happens |
|---|---|
| the first ask | the host says whether there is a picture; then the block is allocated, and filled |
| asked again in the same task | the same picture, and the host is not asked |
| the same picture asked again later | nothing is converted |
| another picture | converted into the same block; nothing is allocated |
| the video's size changes | the block goes, and one of the new size is made |
| five seconds after the last ask | the block goes at a media turn the page's schedule asks for, and the host's converter with it; a video that had ended in no document is parked then, and not before |
| the session closes | the block goes |

- It holds 4 bytes a pixel, charged to the page's canvas memory: 3.7 MB for
  1280 by 720 and 8.3 MB for 1920 by 1080. At most 8,388,608 pixels, an img's
  limit, which 3840 by 2160 is inside.
- Refused by the limit, the budget or the allocator, the video draws nothing
  and its bitmap rejects; the page's record says so once a session, as
  `video picture`, with the video, its size and the reason.
- A page that copies a playing video pays one conversion a new picture on its
  own thread. `/tests/avbench -x 1920x1080` measures it, and
  `/tests/playertest still` beside a playing player. On the P5 (2027-01-01) a
  still took 0.6 to 0.8 ms at 1280 by 720 and 1.4 to 1.8 ms at 1920 by 1080,
  and the longest wait for a source that was out was 12 ms.
- Drawn at another size, the still goes through libdraw2d's span path for
  straight pixels, as an img does: it is opaque, so its bytes are both. A
  canvas as the source takes the general sampler (DEBTS.md, "Filtered canvas
  scaling").
- A page that never asks has a pointer an element and no other cost.
- **The one wait.** A picture being converted again for a new box size has its
  decoded picture with the player's picture thread, and an ask at that moment
  sleeps until that one conversion ends. It holds no lock meanwhile, so the
  picture thread and a plane's show thread go on. `facts.stills` has how many
  waits there were and the longest; `tools/test_media_player_fed_host.sh`
  proves it under ThreadSanitizer and `/tests/playertest` on the machine.

### Whose origin

A session is clean until any response it took a byte of is opaque, and tainted
from then for as long as it lives, since a later range may come from elsewhere
than the first. A file's pictures are the page's to read where its imgs are: a
page that is a file itself.
