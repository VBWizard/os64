# The GPU families' capture (WebGL and WebGPU)

`chrome159_m2a2.txt` is Chrome 159's answer to `mp_m2a2.html`, headless with
`--disable-gpu`, served from 127.0.0.1 (a secure context). The page, its frame
(`mp_m2a2_frame.html`, loaded once as a frame and once sandboxed with
`allow-scripts`) and a worker each run `mp_m2a2.js` and POST their rows to
`/report`. A row is `realm|section|name|key|value`, sorted; the realms are
`top`, `frame`, `sandbox` and `worker`.

What reads it:

- `tools/gen_family_tables.py` writes the WebGL and WebGPU families' rows
  of `userland/libdom/family_tables.inc` from the rows of the interfaces it
  names;
- `tools/test_family_tables.py` fails when the committed table and the
  capture disagree;
- the DOM host's `gpu` part (`tools/test_dom_gpu.inc`) holds a realm to the
  capture's rows for those interfaces.

The capture also holds rows for other M2a-2 surfaces (DataTransfer, the frame
elements, `getContextAttributes`); the families read only their own.

`chrome159_webgpu.txt` is what WebGPU's names, `navigator.gpu` and a
canvas's `webgpu` context ANSWER in the same Chrome, which offers a page no
adapter on the machine that made it: a row is `realm|question|answer`, for
`window` and `worker`. To make it again, serve this directory from
127.0.0.1 with a server that keeps what `webgpu_answers.html` POSTs to
`rows`, and open that page. The DOM host's `gpu` part
(`tools/test_dom_webgpu.inc`) runs the same `webgpu_answers.js` in a window
and in a worker, and holds each answer to its row but for the differences
it lists by name. One of those is the preferred canvas format: this
capture, made on Linux, says `rgba8unorm`; Chrome on Windows says
`bgra8unorm` (read there by hand, 2026-12-28), which is what yonder's own
pixels are, and what it answers.

`chrome159_webgpu_detached.txt` is what `webgpu_detached.html` shows in it,
served the same way: `navigator.gpu` once its frame has gone, whose promise a
refused `requestAdapter` gives, a removed frame's function handed to
`forEach`, and an iterator first made once the page has replaced `Symbol`.

`detached_chrome159.txt` is what Chrome 159 answers for a window that is no
longer in its frame (`detached.html`, a removed frame read through its saved
window; `detached_nav.html`, an old realm's own function after its frame
navigated away, and after its frame was removed): an interface the window
never touched reads `undefined`, a data property, writable and configurable;
one it touched keeps its function. The families answer the same
(`userland/libdom/families.c`).
