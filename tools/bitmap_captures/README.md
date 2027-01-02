# What `createImageBitmap` answers in Chrome 159

Three captures of Chrome 159.0.8154.59, headless, on Linux. A row is
`realm|question|answer`; all of these are a window's.

| file | made by | asks |
|---|---|---|
| `chrome159_bitmap.txt` | `bitmap_answers.html`, whose questions are `bitmap_answers.js` | the function and the interface, a canvas, an ImageData and an ImageBitmap as the source, the rectangle, the options, closing, and when each settles |
| `chrome159_pictures.txt` | `bitmap_pictures.html`, whose questions are `bitmap_pictures.js` | an img of each kind and a Blob of the same bytes, damaged ones, and SVGs: every way to say a size or none, a view box of no size, and 16 million pixels |
| `chrome159_bitmap_detached.txt` | `bitmap_detached.html` | the function of one window called on another, and of a frame that has been taken out: whose the error, the bitmap and the promise are |

To make them again, serve this directory from 127.0.0.1 with a server that
keeps what a page POSTs to `rows`, and open each page.

Their readers: the DOM host's `bitmap` part (`tools/test_dom_bitmap.inc`)
runs `bitmap_answers.js` and asks the detached rows of windows of its own;
yonder's scripts host's `bitmap` group (`tools/test_yonder_bitmap.inc`) runs
`bitmap_pictures.js` with yonder's own PNG, GIF and SVG. Each holds every
answer to its row but for the differences it lists by name. The rows of an
ICO, a JPEG, a BMP and a WebP are asked by opening `bitmap_pictures.html` in
yonder, since that host decodes none of them.

The pictures are made for these files: four quarters, red, green, blue and
black.
