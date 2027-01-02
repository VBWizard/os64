# What `createImageBitmap` answers in Chrome 159

Captures of Chrome 159.0.8154.59, headless, on Linux. A row is
`realm|question|answer`, its realm a window but where the table says.

| file | made by | asks |
|---|---|---|
| `chrome159_bitmap.txt` | `bitmap_answers.html`, whose questions are `bitmap_answers.js` | the function and the interface, a canvas, an ImageData and an ImageBitmap as the source, the rectangle, the options, closing, and when each settles |
| `chrome159_pictures.txt` | `bitmap_pictures.html`, whose questions are `bitmap_pictures.js` | an img of each kind and a Blob of the same bytes, damaged ones, and SVGs: every way to say a size or none, a view box of no size, and 16 million pixels |
| `chrome159_bitmap_detached.txt` | `bitmap_detached.html` | the function of one window called on another, and of a frame that has been taken out: whose the error, the bitmap and the promise are |
| `chrome159_bitmap_clones.txt` | `bitmap_clones.html`, whose questions are `bitmap_clones.js`, asked of a window and by `bitmap_worker.js` of a worker, and `bitmap_worker_answers.js`, of a worker alone | a bitmap cloned and sent, by `structuredClone`, a port and `postMessage`; what a worker's function and interface answer; and, its realm `both`, a bitmap to a worker and back |
| `chrome159_videos.txt` | `bitmap_videos.html`, whose questions are `bitmap_videos.js`; its rows are `question|answer` | `drawImage`, `createImageBitmap` and `createPattern` of a video in each of its states, of another origin, with pixels not square and turned on its side |

To make them again, serve this directory from 127.0.0.1 with a server that
keeps what a page POSTs to `rows`, and open each page. The videos' page wants
the directory served at the next port too, and both servers to answer byte
ranges and to send `Access-Control-Allow-Origin: *` where the address says
`?cors=*`; its Chrome was started with
`--autoplay-policy=no-user-gesture-required`.

Two kinds of the videos' rows are not the standard's: a picture headless
Chrome has decoded and not yet put on a screen is "nothing drawn" (at
`loadeddata`, and never in the document), and the bitmap asked for while a seek
is under way is of the picture before it in some runs and of the one after it
in others.

Their readers: the DOM host's `bitmap` part (`tools/test_dom_bitmap.inc`)
runs `bitmap_answers.js` and the clones' two scripts, and asks the detached
rows of windows of its own;
yonder's scripts host's `bitmap` group (`tools/test_yonder_bitmap.inc`) runs
`bitmap_pictures.js` with yonder's own PNG, GIF and SVG, and
`bitmap_worker.js` in a worker of a page. Each holds every
answer to its row but for the differences it lists by name. The rows of an
ICO, a JPEG, a BMP and a WebP are asked by opening `bitmap_pictures.html` in
yonder, since that host decodes none of them. The videos' rows are asked of a
player of the test's own by the DOM host's `video-picture` part
(`tools/test_dom_video_picture.inc`), and of libmedia's by opening
`bitmap_videos.html` in yonder.

The pictures are made for these files: four quarters, red, green, blue and
black. So are the clips, with ffmpeg:

```
V="nullsrc=s=64x48:r=10:d=2,format=yuv420p,geq=lum='if(lt(X,32),20+10*N,230-10*N)':cb=128:cr=128"
O="-c:v libx264 -preset veryslow -crf 1 -g 5 -bf 0 -pix_fmt yuv420p -color_range tv
   -colorspace bt709 -color_primaries bt709 -color_trc bt709 -movflags +faststart"
ffmpeg -f lavfi -i "$V" $O steps.mp4
ffmpeg -f lavfi -i "$V,setsar=2" $O wide.mp4
ffmpeg -display_rotation 90 -i steps.mp4 -c copy -movflags +faststart turned.mp4
ffmpeg -i steps.mp4 -c copy -movflags +frag_keyframe+empty_moov+default_base_moof frag.mp4
ffmpeg -f lavfi -i "sine=d=1" -c:a aac sound.mp4
```
