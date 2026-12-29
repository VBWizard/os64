# WebGPU on a machine that offers no adapter

What yonder has of WebGPU: the names, `navigator.gpu`, a `requestAdapter()`
that answers null, and a canvas context that can never be configured. It is
what Chrome 159 has on a machine whose graphics it will not use, and it is
true here. **No adapter, no device, no shader, and nothing draws.** A page
that asks for WebGPU is told there is no adapter, the answer the standard
gives such a page to fall back on.

- **Spec:** WebGPU (gpuweb), § 4 Initialization, § 21 Canvas rendering, § 22
  Errors.
- **WPT directory:** `webgpu/`. At the revision this tree runs it holds a
  README, a licence and two metadata files, its tests being built from
  another repository. So the captures are the test, and nothing is on the
  WPT lists.
- **Code:** `userland/libdom/webgpu.c`; the names are a family
  (`families.c`, LIBDOM.md § The families).

## The captures

Chrome 159.0.8154.59, headless, on Linux. The same answers come with
`--disable-gpu`, with no switch, with 3D APIs disabled, and with a software
adapter asked for: that machine offers a page no adapter in any of them.
Firefox on it has no WebGPU name at all.

- `tools/gpu_captures/chrome159_m2a2.txt`: the shape of every interface and
  member, in a window, a frame, a sandboxed frame and a worker.
- `tools/gpu_captures/chrome159_webgpu.txt`: what each answers, in a window
  and a worker.
- `tools/gpu_captures/chrome159_webgpu_detached.txt`: a removed frame's
  `navigator.gpu`, and whose promise a refusal is.
  `tools/gpu_captures/README.md` says how each is made.

| Fact | Chrome 159 | Here |
|---|---|---|
| names | 41 in a secure context (36 interfaces, 5 objects of constants), the same in a worker | the same |
| plain http | none of them, and no `navigator.gpu`, in every realm | the same |
| `navigator.gpu` | an accessor on the navigator's prototype; one object a realm; a removed frame's navigator answers it still, at a first read too | the same |
| `requestAdapter(options)` | null. `featureLevel`, `forceFallbackAdapter` and `powerPreference` are read first, in that order; an argument that is no object, a bad `powerPreference`, a getter that throws and a wrong receiver each reject, with a promise of the function's own realm where the null is one of the object's | the same |
| when it settles | in a window at the same microtask checkpoint; in a worker in a later task; in a frame that has been removed, never | the same (one order apart, below) |
| `getPreferredCanvasFormat()` | `rgba8unorm` on Linux; `bgra8unorm` on Windows | `bgra8unorm`, the order of the bytes yonder's own pixels are in. The Windows answer was read by hand in the owner's own Chrome on Windows on 2026-12-28; it is not one of the captures above |
| `wgslLanguageFeatures` | a setlike of 13, one object, its order differing from realm to realm | the 13 in the window's order, in every realm (DIVERGENCES.md says why they are here at all) |
| `getContext('webgpu')` | a GPUCanvasContext, on http too, where the interface has no name. 13 members of the options are read, in name order, and none changes it | the same |
| the canvas after it | bound: `webgpu` again is the same object, `2d` is null, and a canvas with a 2D context answers null to `webgpu`. A new size does not unbind it. It stays blank | the same |
| `configure()` | a TypeError at `alphaMode`, `colorSpace`, `device`, in that order | the same |
| `getConfiguration()`, `getCurrentTexture()`, `unconfigure()` | null; an InvalidStateError; nothing | the same |
| constructors | GPUValidationError, GPUOutOfMemoryError, GPUInternalError; GPUPipelineError, a DOMException whose `reason` is required; GPUUncapturedErrorEvent, whose `error` is required | the same |
| every other member | "Illegal invocation"; one that answers a promise rejects with it | the same |

The rows that differ in a word (the engine's message for a constructor called
without `new`, structuredClone's messages, a canvas method yonder has not) are
listed by name in `tools/test_dom_webgpu.inc`, and a row outside that list
that differs fails.

**One order differs.** Two asks in a row from a worker, and a message it
posts itself after them, arrive in Chrome as first ask, second ask, message;
here the message may come between the two, since each ask's null is a task of
its own.

## What is kept, and by whom

| Thing | Made | Kept by | Ends |
|---|---|---|---|
| the family's objects | at the first touch of a name, of `navigator.gpu`, or by a canvas's context | the binding | with the binding. A make that is refused memory publishes nothing and is asked again |
| the GPU object, its feature set | at the first read | the binding | the same |
| a GPUCanvasContext | by `getContext('webgpu')` | its canvas's record (`canvas_gpu`), which marks it for the collector; it holds its canvas | with the canvas, whose wrapper lasts as long as any node's |
| a worker's null not yet given | by `requestAdapter()` there | the worker's task queue | given, or dropped with the worker |

`canvas_gpu` is a field of its own beside the 2D context's
`canvas_object`, so what reads a canvas's 2D state (its store, its resize,
its export, the paint) meets no context there and does what it does for a
canvas nobody has drawn on. Binding a canvas makes no pixel store and counts
nothing against the canvas budget; an export or a `drawImage` of the canvas
makes a blank one, counted, as it does for a canvas with no context.

## Not built

An adapter, a device, a buffer, a shader, a pipeline, or any drawing;
`OffscreenCanvas`, so a worker has the GPUCanvasContext interface and no way
to make one; the `webgl` context kinds.
