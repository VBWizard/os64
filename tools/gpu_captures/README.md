# The GPU families' capture (WebGL and WebGPU)

`chrome159_m2a2.txt` is Chrome 159's answer to `mp_m2a2.html`, headless with
`--disable-gpu`, served from 127.0.0.1 (a secure context). The page, its frame
(`mp_m2a2_frame.html`, loaded once as a frame and once sandboxed with
`allow-scripts`) and a worker each run `mp_m2a2.js` and POST their rows to
`/report`. A row is `realm|section|name|key|value`, sorted; the realms are
`top`, `frame`, `sandbox` and `worker`.

What reads it:

- `tools/gen_family_tables.py` writes the WebGL family's rows of
  `userland/libdom/family_tables.inc` from the rows of the interfaces it
  names;
- `tools/test_family_tables.py` fails when the committed table and the
  capture disagree;
- the DOM host's `gpu` part (`tools/test_dom_gpu.inc`) holds a realm to the
  capture's rows for those interfaces.

The capture also holds rows for other M2a-2 surfaces (DataTransfer, the frame
elements, `getContextAttributes`); the families read only their own.

`detached_chrome159.txt` is what Chrome 159 answers for a window that is no
longer in its frame (`detached.html`, a removed frame read through its saved
window; `detached_nav.html`, an old realm's own function after its frame
navigated away, and after its frame was removed): an interface the window
never touched reads `undefined`, a data property, writable and configurable;
one it touched keeps its function. The families answer the same
(`userland/libdom/families.c`).
