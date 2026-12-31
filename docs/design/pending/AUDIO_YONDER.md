# AUDIO_YONDER.md — a page's sound: `<audio>`, the media document, and FFmpeg

*Opus, 2026-11-14. Status: DESIGN, cleared by Chris the same day
(§ For Chris), and being built: `YAUDIO_TRACKER.csv` says what is, and
each slice's "As built" section below what departs from the text.*

*Chris's goal for this arc (2026-11-14): yonder plays a page's sound,
generally — WAV and MP3 first, because MP3 is what an ordinary page links
and embeds, then the gaps as pages show them to us. The mid-term goal
behind it is os64 as his daily driver, and two sites are named there:
YouTube and a streaming radio player. Those want streaming (Media Source
Extensions), MP4 and WebM, AAC and Opus, and pictures; this arc builds
none of that, but it must not make any of it harder. Where a choice below
exists for that reason, it says so.*

*Two earlier documents meet this one.* `AUDIO_SEAM.md` is the kernel side
it writes to (`/dev/audio`, `/dev/audiopos`, `/dev/audioctl`), and was
built with this consumer in mind: its § The write gives yonder "a thread
of its own that does blocking writes", and its position record counts in
the program's own frames so that a player's clock is an index into what
it wrote. `BLUETOOTH_AUDIO.md` § Players put Opus and AAC before MP3
because video sites serve them; Chris's goal above reorders that, since
the first goal is the ordinary page, not the video site.

## What the web asks for

A page makes sound three ways, and all three run on one machinery:

1. **`<audio controls src="song.mp3">`.** The browser draws its own player
   in the page: play/pause, elapsed and total time, a seek bar, volume.
   Every browser draws its own; ours is drawn by yonder in os64's look, in
   Chrome's box (300 by 54 CSS pixels), because pages size their layout
   around the box and never around the look.
2. **`<audio>` without `controls`, driven by script.** `new Audio(url)`,
   `play()`, `pause()`, `currentTime`, `volume`, the events. Custom
   players, sound effects, games.
3. **A link straight to `song.mp3`.** Other browsers show a nearly empty
   page with one player on it (the "media document"). yonder already does
   exactly this for a picture (`image_page`, yonder.c); a sound file gets
   the same trick. Today it is offered as a download instead.

The machinery is HTML's `HTMLMediaElement`, the base `<video>` shares.
Building it as the base, with `HTMLAudioElement` as a thin child, is the
first thing this design does for video.

## The shape

```
   page (libdom, window thread)          yonder (window thread)
   HTMLMediaElement ── provider ──────▶  media element record ── controls widget
          ▲                                  │        ▲
          │ events, at task boundaries       │ ask    │ state (BELL_MEDIA)
          │                                  ▼        │
          └──────────────────────────  libmedia: one DECODER THREAD per element
                                             │  bytes ← yonder's fetch job (Range)
                                             │  FFmpeg (libav.so): demux, decode
                                             │  libsound: resample to 48 kHz
                                             ▼
                                        PCM queue (per element, bounded)
                                             │
                                        THE AUDIO THREAD (one per yonder)
                                             │  mix playing elements, volume
                                             ▼
                                        /dev/audio  (blocking writes)
                                        /dev/audiopos (the clock)
```

### Three new pieces of code

| Piece | What it is | Proof |
|---|---|---|
| `userland/libav/` → `/lib/libav.so` | FFmpeg, ported: libavutil, libavcodec, libavformat, built down to the decoders and readers we name. Its own library, never linked into anything (§ FFmpeg) | `/tests/avtest` (decodes in ring 3); `tools/test_av_libc_host.sh` (the shims against glibc); `tools/test_av_audit.py` (licence, exports, imports, the configuration) |
| `userland/libmedia/` → `/lib/libmedia.so` | The pipeline, independent of yonder: a SOURCE (where bytes come from: a callback that reads and seeks), a DECODER over libav, the resampler, and the bounded PCM queue; plus the MIXER. No window, no DOM | Host: decode fixtures against FFmpeg's own CLI output, the mixer and the clock against a model, under ASan/UBSan |
| yonder | The element's record, the provider libdom polls, the audio thread, the controls widget, the media document | QEMU: pages that play, heard at `/dev/audiotap` |

libmedia is a library and not a file of yonder's for two reasons: the
pipeline is the part host tests can drive whole, and `<video>` grows a
picture path inside it rather than inside a program already as large as
yonder. It also
means `play song.mp3` costs a few lines (§ For Chris 5).

## FFmpeg

**Why FFmpeg and not one small port per format** (Chris, 2026-11-14,
"start small with FFmpeg"): every later gap — AAC, Opus, Vorbis, FLAC,
MP4, WebM, Ogg, and the picture decoders — becomes a configure switch and
a rebuild instead of a port with its own pin, review, shims and audit.
The first port pays for teaching FFmpeg to live on libos64; nothing after
it does.

**The licence is the library's shape.** FFmpeg's default build is LGPL
2.1 or later. The LGPL lets a program use the library as long as the user
can put their own build of it in its place, and a separate shared object
is the plain way to give that: os64's loader serves the file at
`/lib/libav.so`, and replacing the file replaces it for every program
started after. So:

- `libav.so` is its own library, linked by `libmedia.so` alone. Never
  static, never merged into libos64 or libmedia.
- Its source lives in the tree (`upstream/`, unpatched, and
  `manifest.json`), which is the "source offered" half.
- `--enable-gpl` and `--enable-nonfree` are never passed, and the audit
  FAILS if the generated configuration carries either (`CONFIG_GPL`,
  `CONFIG_NONFREE`). Every decoder this arc and the video arc want is LGPL.
- `THIRD_PARTY.md` gets its row, naming the licence and the
  separate-library rule so nobody later "simplifies" it into a static link;
  the licence text goes to `/etc/licenses/` like the others.

MP3's patents expired in 2017; it carries no question of that kind.

**The first configuration** (`--disable-everything`, then by name):

| Kind | Enabled | Why |
|---|---|---|
| demuxer | `wav`, `mp3` | the two formats |
| decoder | `mp3float`, `pcm_s16le`, `pcm_s24le`, `pcm_s32le`, `pcm_u8`, `pcm_f32le`, `pcm_alaw`, `pcm_mulaw` | the MP3 decoder and what a WAV file carries |
| parser | `mpegaudio` | MP3 frame sync |
| protocol | none | bytes come through our own read/seek callbacks (`AVIOContext`), never FFmpeg's networking |
| everything else | off | `--disable-network --disable-programs --disable-doc --disable-swscale --disable-swresample --disable-avdevice --disable-avfilter` |

The configuration is generated ON THE HOST by FFmpeg's own `configure`
(cross, `--target-os=none`), and the generated `config.h` and
`config_components.h` are committed beside the manifest:
`tools/import_av.py --check` proves them the pinned `configure`'s, and the
audit checks `config.h`'s licence and overrides on every run. os64 cannot
run `configure`, and a committed configuration is a reviewable one.

**Three switches that are off now and must be able to come on** (video's
door):

- **Threads** (`--disable-pthreads`). Sound decodes far faster than it
  plays on one thread. H.264 at a useful size will want FFmpeg's frame and
  slice threads, which means a pthread shim (mutex, condition, once)
  built on `os64_thread`, the lock and bells. Not built now; nothing here
  assumes it will never be.
- **Assembly** (`--disable-asm`). FFmpeg's hand-written x86 needs `nasm`,
  and much of the fast part of it assumes AVX, which os64 leaves off.
  Irrelevant to sound; a measurement for the video arc.
- **Inline assembly** (`--disable-inline-asm`). FFmpeg writes it in AT&T
  syntax; userland compiles `-masm=intel`. libav will compile with its own
  flags (as the kernel's SBC port does), so turning this on later is a
  flag, not a rewrite.

**What libos64 must supply.** There is no libc, and FFmpeg expects one.
The shims live in `libav/port/compat/`, in the pattern libwebp, libjpeg
and QuickJS already use: a name libos64 has is mapped onto libos64, and
the rest is a small pure file host-tested against glibc plus a file of
doors that stay shut (no file opens, no environment, no clock but a
stopwatch). `userland/libav/README.md` § The C library is the inventory.
Aligned allocation is NOT shimmed: with FFmpeg's assembly off nothing in
it asks for more than the 16 bytes `os64_malloc` gives, so the
configuration says it has no `posix_memalign` and FFmpeg uses `malloc`.
The day assembly comes on, that changes.

**Pin**: the newest FFmpeg release on the day of the import, its tarball's
SHA-256 in `manifest.json`, every shipped file hashed. A release, not a
git snapshot: the monthly scan then reads a release's security notes.

**Size**: the library slot is 64 MiB (`app_bases.py`). This configuration
is a megabyte or two; every audio and video decoder the daily-driver goal
names is still well inside the slot.

## The pipeline (libmedia)

`userland/libmedia/include/os64/media.h` is the interface: open a
source, decode, seek, the position, close, and a source over a file
handle. A source is a `read` that may block, a `seek` (NULL when the
source cannot), and the byte length when known.

**Everything leaves libmedia in the stream's format** (s16le, two
channels, 48 kHz) and on the OUTPUT's timeline: every count and position
is in 48 kHz frames from the start of the media, so the element's clock
and the audio thread speak one unit. The resampler's start-up delay is
counted off and its tail drawn out, so a seek to a frame returns that
frame first and a whole decode is the media's length. Mono is doubled;
more than two channels are folded to two with BS.775's weights,
normalised so the fold cannot clip (a file that names no layout is read
as the usual one for its count, 5.1 for six); a rate that is not 48 kHz
goes through `libsound`'s resampler.

**The decoder thread** (one per element that is loading or playing):
reads the source, decodes, resamples, and pushes into the element's PCM
queue, which holds two seconds and makes the thread wait when full. The
queue is Y.2.1's, with its first consumer: `play` needs none, since its
loop decodes and writes in one thread. It
can block on the network as long as it likes: it is not the window, and
it is not the audio thread. A seek, a new `src`, or the element going
away tells it to stop and is answered at its next turn. Video will add a
picture queue beside the PCM queue, fed by the same thread or a sibling.

**Where bytes come from.** The source is yonder's, not libmedia's: a read
through **yonder's fetch job** (`fetch_job.h`), streamed, so a media
request has the same cookies, cache, HTTP/2 connection reuse, referrer
and CORS rules as every other request a page makes. A media request is
`no-cors` unless the element says `crossorigin`, as the HTML standard
says. A seek past what has arrived restarts the request with `Range:
bytes=N-`; a server that ignores Range (answers 200) makes the source
unseekable, which the element reports as `seekable` empty, and the
controls disable the bar — other browsers do the same. (As built, such a
seek waits for the download instead: § As built (Y.2.3).) The body has no
cap: a two-hour podcast is a stream, never a whole buffer, and the PCM
queue's bound is what bounds memory.

**The format is FFmpeg's to decide, the type is a hint.** Servers send
`application/octet-stream` for MP3s often enough that a media load
probes the bytes rather than trusting the header — this is what the
standard's media sniffing allows. A response that is plainly not media
(an HTML error page) fails the load with `MEDIA_ERR_SRC_NOT_SUPPORTED`.

## The audio thread and the mixer

**One thread per yonder process owns `/dev/audio`.** It opens the stream
when the first element starts playing and closes it when none has played
for a few seconds (the close lets the queued tail play out, AUDIO_SEAM.md
§ Close never waits). It writes with blocking writes, which is the clock
AUDIO_SEAM.md built. For a shared mix, the output also waits once two
blocks are queued ahead of the sink, so a new effect can join promptly.

**Several elements in one window play at once**, as in every other
browser (a game's sound effects over its music; two players on one page
both started). The thread MIXES: each playing element's queue, times that
element's `volume` (and zero when `muted`), summed and clamped to 16 bits.
The mixer is in libmedia, pure, host-tested against a model, and it is a
slice of its own (Y.3, ruled 2026-11-14: a slice, not an arc; § As built
(Y.3) is the record).

**It is not what a kernel mixer would be.** A kernel mixer (DEBTS since
A.1) mixes PROGRAMS: two yonder windows, or yonder and `play`. yonder's
mixer mixes one program's own sounds into its one stream, which is what
other browsers do too: they mix every tab into one output and hand the
system one stream. With a kernel mixer in place, yonder's would still be
the right shape, so neither duplicates the other.

**Two yonder windows are two programs**, and the stream has one owner. The
second window's play waits (§ When the stream is busy) until there is a
kernel mixer; this arc does not need one.

**`/dev/volume` is the system's, an element's `volume` is the page's.**
The element's gain is applied in the mix; yonder never writes
`/dev/volume`.

**The clock.** Each element's `currentTime` comes from `/dev/audiopos`:
the mixer records, for each element, the stream frame at which that
element's next frame enters the mix, and its position is then

```
element_frame = start_frame_in_media + (heard - stream_frame_when_it_started)
```

extrapolated between readings exactly as AUDIO_SEAM.md § The position
says (only while `PLAYING`, never past `taken`). So the seek bar and
`currentTime` show what you HEAR, not how far the decoder has run ahead.
This is the second thing the design does for video: a picture is shown
when its time is `currentTime`, and `currentTime` is the ear's.

**Pause.** When the paused element is the ONLY one sounding, the thread
writes `pause` to `/dev/audioctl` and stops writing; `play()` writes
`resume`. The stream's own pause stops the pulls at once and keeps the
ring, so nothing queued is lost and `heard` freezes where the ear is
(AUDIO_SEAM.md § The stream's states; Chris drove both verbs by hand on
2026-11-14). The stream is yonder's own while it holds `/dev/audio`, so
neither verb can reach another program's sound.

What is queued is DISCARDED (`flush`) only when it no longer belongs at
the front: a seek, a new `src`, or another element starting while this
one is paused. The decoder then starts again from the element's `heard`
position. (As built, a seek flushes the device only when the element
seeking is the only one with sound there: § As built (Y.3).)

A pause that lasts gives the stream back: after 3 seconds paused, the
thread closes `/dev/audio` (a paused close is a flush, AUDIO_SEAM.md
§ The stream's states), so a song paused in yonder keeps neither `play`
in a terminal nor another window busy. Resuming after that opens the
stream again and is a seek to where the element stood, which costs
milliseconds; the second a resume takes after a longer pause is
Bluetooth headphones starting their stream again, which they suspend
after the same 3 seconds of quiet whether or not the device is held.
(Ruled 2026-11-16: it was 30 seconds, and with the media keys moving a
press from one window to another, the window that paused kept the next
one waiting "busy" for no gain.)

With others still sounding (Y.3), pausing one stops the mixer taking
from its queue. Frames already written to the device play out under the
others.

**Loop, end.** `loop` makes the decoder thread seek to zero at the end
and keep going; without it the element's queue runs dry, the mixer sees
the end, and the element fires `ended`.

## When the stream is busy

Another program (`play` in a terminal, another yonder window) holds
`/dev/audio`. The open answers `OS64_AUDIO_BUSY`.

**Ruled** (§ For Chris 1): the element does not fail. It behaves as a
stream that is not yet ready: `play()` is accepted, the element fires
`waiting`, its time does not move, the controls say "Sound is busy:
another program is playing", and the audio thread tries the open again
twice a second until it is granted, when playback starts from where the
element stood. A page cannot tell this from a slow network, which is a
state every page already handles. Failing the element instead
(`MEDIA_ERR_...`) would leave a page's player broken for a reason that
goes away by itself.

## Autoplay

Other browsers refuse `play()` with `NotAllowedError` until the person
has interacted with the page (a click, a key), unless the element is
muted, and a media document plays at once because the person navigated
to it. yonder matches: sound a page starts by itself is the single most
complained-about thing a browser does. yonder tracks a pointer
activation for forms already (`s_pointer_activation`); the page's
STICKY activation (has the person ever interacted with this page) is the
fact play() needs, and is recorded on the page beside it.

## The element in libdom

**Interfaces**: `HTMLMediaElement` (the base), `HTMLAudioElement`,
`MediaError`, `TimeRanges`, the named constructor `Audio`. Installed
behind the Modern Web switch like the rest of the modern surface, in a
row of their own as `HTMLIFrameElement`'s is (`modern.c`).

**Prototypes**: `D_PROTO_MEDIA` and `D_PROTO_AUDIO`, with `D_PROTO_AUDIO`
inheriting `D_PROTO_MEDIA`, so `D_PROTO_VIDEO` is one more kind under it.
(The table was full when Y.2.1 came to it: § As built (Y.2.1).) Y.4
added that kind, `HTMLVideoElement` playing sound alone (§ Y.4).

**The members**, by the standard's own grouping:

| Group | Members | This arc |
|---|---|---|
| error | `error` (`MediaError`: `code`, `message`, the four constants) | yes |
| network | `src`, `currentSrc`, `crossOrigin`, `networkState`, `preload`, `buffered`, `load()`, `canPlayType()` | yes |
| ready | `readyState`, `seeking` | yes |
| playback | `currentTime`, `fastSeek()`, `duration`, `paused`, `played`, `seekable`, `ended`, `autoplay`, `loop`, `play()`, `pause()` | yes |
| rate | `defaultPlaybackRate`, `playbackRate`, `preservesPitch` | stored and reported; a rate other than 1 is a DEBTS row (it plays at 1) |
| controls | `controls`, `volume`, `muted`, `defaultMuted` | yes |
| tracks | `audioTracks`, `videoTracks`, `textTracks`, `addTextTrack()` | `textTracks` yes, always an empty `TextTrackList` (an EventTarget at which the binding fires nothing, 2026-11-16: JW Player's html5 provider reads `video.textTracks.length` at every media event, and threw on a page whose `<video>` stand-in it plays through); the rest no: video arc |
| `<source>` children | resource selection over `<source src type>` | yes: the algorithm walks them and takes the first whose `type` `canPlayType` does not answer `""` |

`play()` returns a promise, settled later (the pattern `fetch()` uses);
a pause or a new load rejects the pending ones with `AbortError`, marked
handled so an unawaited `play()` is not reported as an unhandled
rejection (`webanimation.c`'s `mark_handled`).

**`canPlayType`** answers from the configuration, never from a list
written elsewhere: `audio/mpeg`, `audio/mp3`, `audio/wav`, `audio/wave`,
`audio/x-wav` → `"maybe"` (`"probably"` when a `codecs` parameter names
a codec we decode); everything else `""`. The day AAC is configured in,
`audio/mp4` and `audio/aac` answer without anyone editing yonder.

**The events**: `loadstart`, `progress`, `suspend`, `abort`, `error`,
`emptied`, `stalled`, `loadedmetadata`, `loadeddata`, `canplay`,
`canplaythrough`, `playing`, `waiting`, `seeking`, `seeked`, `ended`,
`durationchange`, `timeupdate` (every 250 ms while playing, as other
browsers do; one at most waits undelivered, and `progress` likewise, so a
page slower than the clock hears one when it gets there), `play`, `pause`, `ratechange`, `volumechange`. Twenty-two.
`addEventListener` hears any type today; the `on…` handler properties
come from a bit per event type in a 64-bit mask with 13 bits free. **The
mask is widened to 128 bits** in this arc — the alternative, `on…`
properties for some media events and not others, is a hole a page finds
the first time it writes `audio.onended = …`.

**How events reach the page**: the image path's shape. yonder registers a
media PROVIDER with libdom (as `os64_dom_set_images` does); the decoder
and audio threads post state changes to the element's record and ring
the window's doorbell (`BELL_MEDIA`, bit 7); a media turn on the window
thread folds them into the element's state and queues the events, which
fire at the next task boundary. No page script ever runs off the window
thread, and no thread but the window's touches the DOM.

## The element's states

HTML gives the element two numbers, and they are the state; nothing else
is stored beside them except `paused`, `seeking` and `ended`, which the
standard also names.

| `networkState` | Means |
|---|---|
| `NETWORK_EMPTY` (0) | No source chosen |
| `NETWORK_IDLE` (1) | A source chosen, not fetching now (done, or held by `preload`) |
| `NETWORK_LOADING` (2) | Fetching |
| `NETWORK_NO_SOURCE` (3) | No source it could play |

| `readyState` | Means here |
|---|---|
| `HAVE_NOTHING` (0) | Not probed yet |
| `HAVE_METADATA` (1) | Probed: duration, rate, channels known |
| `HAVE_CURRENT_DATA` (2) | Decoded frames for the current position exist |
| `HAVE_FUTURE_DATA` (3) | More than the current position is queued |
| `HAVE_ENOUGH_DATA` (4) | The PCM queue is full, or the whole file has arrived |

| Event | From | To | Fired |
|---|---|---|---|
| `src` set, `load()`, element inserted with a `src` | any | network LOADING (or IDLE if `preload=none`), ready NOTHING | `emptied` if it had a source, `loadstart`; pending `play()` promises rejected `AbortError` |
| probe succeeds | ready NOTHING | ready METADATA | `durationchange`, `loadedmetadata` |
| probe fails, or the response is not media | ready NOTHING | network NO_SOURCE | `error` (`MEDIA_ERR_SRC_NOT_SUPPORTED`) |
| first frames decoded | METADATA | CURRENT_DATA, then FUTURE/ENOUGH as the queue fills | `loadeddata`, `canplay`, `canplaythrough` |
| `play()`, allowed | paused | playing | `play`; `playing` once frames are flowing, `waiting` if not (network, or § busy) |
| `play()`, no activation | paused | (unchanged) | promise rejected `NotAllowedError` |
| `pause()` | playing | paused | `timeupdate`, `pause`; promises rejected `AbortError` |
| queue runs dry while playing, not at the end | ENOUGH/FUTURE | CURRENT_DATA | `waiting` |
| `currentTime` set | any with METADATA | seeking | `seeking`; then `timeupdate`, `seeked` when the decoder lands |
| end reached, no `loop` | playing | paused, `ended` | `timeupdate`, `pause`, `ended` |
| network fails mid-stream | LOADING | IDLE | `error` (`MEDIA_ERR_NETWORK`); what is queued plays out first |
| decode fails | any | as above | `error` (`MEDIA_ERR_DECODE`) |
| element removed from the document | playing | paused | `pause` (the standard's "removed from a document" step) |
| page unloaded | any | gone | none; threads told to stop, the fetch cancelled |

## The controls

**An `os64_ui` widget laid over the element's box**, as yonder's form
controls are (`FormWidget`, `forms_place`): a play/pause button, the time
(`1:12 / 3:45`), a seek bar (the existing `os64_ui_slider`), and a mute
button with a volume slider. A widget gives hit-testing, dragging, focus
and keys for free, and forms already prove the placement, the clipping
and the "covered by something" rule. The bar shows `buffered` behind the
thumb when the stream says how far it has arrived. Space toggles play
while the control has focus.

The control is driven by the element, never the other way round: a click
on play is `play()` with the person's activation, a drag on the bar is a
`currentTime` set, so a page listening for `play` or `seeking` hears a
click on the native control exactly as it hears its own buttons.

`<audio>` WITHOUT `controls` has no box (`f_boxless`, as today), and
gains one when `controls` is set, as other browsers do.

## The media document

libway already sorts a navigation's response into page, text, picture or
"offer as a download". It gains a fourth: a type in the client's AUDIO
list (`leg.sounds`, beside `leg.pictures`; yonder fills it from the same
table `canPlayType` reads) is `WAY_BODY_MEDIA`, and yonder writes the
same kind of page it writes for a picture:

```html
<!doctype html><title>song.mp3</title>
<body style="(the picture page's dark centred body)">
<audio controls autoplay src="URL"></audio>
```

It plays at once (the person navigated to it, which is the activation).
A type yonder cannot decode is still offered as a download, unchanged.

## Proof

- **Host, libmedia**: fixtures (WAV at each sample width, mono and
  stereo, 8 to 96 kHz; MP3 CBR and VBR, with and without a Xing header,
  with ID3v2) decoded by libmedia and by the host's own `ffmpeg` of the
  same release to s16 48 kHz stereo; equal to within the resampler's
  rounding. Seek lands within one MP3 frame. A truncated file, a file of
  random bytes, an HTML page served as audio: each ends in its named
  error and never a crash, under ASan/UBSan. The mixer and the per-element
  clock against a model. The host test FAILS without `ffmpeg`, as
  `test_sbc_host.sh` does.
- **The port**: `tools/test_av_audit.py` — manifest hashes, no GPL,
  nonfree or version-3 parts in the arguments or in `config.h`, `libav.so`
  imports only libos64 and libmath and exports only FFmpeg's public
  prefixes, and no other program carries FFmpeg's code;
  `tools/import_av.py --check` — the committed configuration is the one
  the pinned `configure` generates; `tools/test_av_libc_host.sh` — the
  shims against glibc; `/tests/avtest` — an MP3 and a WAV decoded in
  ring 3.
- **QEMU**: a local test page set under `/tests` (served by yonder's
  `file://`): `<audio controls>` with a WAV, a script playing an MP3
  through `new Audio()`, two elements at once, a pause, a seek, a loop,
  an `ended`. `/dev/audiotap` hears the frames, in order, at 48,000 a
  second; the mix of the two elements is their sum. A navigation to an MP3
  shows the media document and plays. A screendump shows the controls.
- **The P5**: Chris, with the headphones, on the pages that sent him
  looking last night.

## As built (Y.1.1, the port)

`userland/libav/README.md` is the record; what departs from the text
above:

- **FFmpeg 9.0.2**, unpatched, and the configuration is `configure`'s own
  output with the C-library answers overridden in `manifest.json`
  (`config_overrides`), so an upstream change to what `configure` writes
  fails the import instead of slipping through.
- **The whole public interface is exported** (FFmpeg's own prefixes), not
  only what libmedia calls: the LGPL's replaceable library is FFmpeg's
  interface, and a narrower one would make a user's own build of it a
  different library.
- **A build without threads is safe from several threads only under a
  rule**: every open and close under one lock, and a thread-safe log
  callback (README.md § Switched off). That is libmedia's rule in Y.1.2.
- **`snprintf` is the port's own** (`av_format.c`), not libos64's: a
  formatter that does not know a conversion cannot step over its argument,
  and FFmpeg uses `%zu` with more arguments after it. A cold read found
  that before anything printed from the wrong place.
- **The shims' own names are libav's alone**: a program that includes
  FFmpeg's headers sees only the compat names that resolve to libos64
  (README.md § How it is built), or libmedia would have failed to link.
- **Two userland flags are dropped for FFmpeg's sources**: `-masm=intel`
  (a symbol spelled like a register does not assemble in Intel syntax) and
  `-Wredundant-decls`.
- **`/tests/avtest`'s reference is a measurement**: the level the host's
  FFmpeg decodes the fixture's MP3 to with its assembly off. The port
  matched it to six digits on the first boot; the level written into the
  first draft (the sine's own) was 5% high, because LAME's encode does
  not land there.

## As built (Y.1.2, libmedia and `play`)

- **The interface** is `os64/media.h`, described above. Results are named
  (`OS64_MEDIA_NOT_MEDIA`, `_UNSUPPORTED`, `_NO_SOUND`, `_DECODE`, `_IO`,
  `_NO_MEMORY`, `_CANNOT_SEEK`) and `os64_media_error_text` gives libav's
  last error line for the media.
- **The lock covers less than libav's general rule** (every open and
  close): in this configuration FFmpeg's one-time setups are libavutil's
  CRC tables (which a demuxer can first ask for while reading a header)
  and the decoders' tables (made when a decoder opens, by libmedia and by
  `avformat_find_stream_info`, which opens decoders of its own). libmedia
  makes every CRC table at its first open and holds its lock across
  `find_stream_info` and its decoder's open. Opening the input, reading
  and decoding take none; two media probing at once take turns at
  `find_stream_info`. `tools/test_av_audit.py` pins every one-time setup
  in the build, templates included, so a configuration that adds one fails
  until it is looked at. (The cold read caught the first draft locking only
  the decoder's open, which missed `find_stream_info`'s.)
- **The size is given to FFmpeg even when the source cannot seek**: an
  MP3's end padding is trimmed only by a demuxer that knows where the file
  ends (`mediatest` found it: 48,952 frames for one second, until then).
- **Only libmedia loads libav.so** (beside libav's own fixture): the audit
  fails on any other caller, so a player cannot tie itself to the decoder
  libmedia hides, and the decoder can change behind os64/media.h.
- **The host test is of the pure core** (`media_pcm.c`: every sample
  format, planar or not, one to eight channels, against a model), not
  libmedia against the host's FFmpeg as the proof section first said: the
  host has no FFmpeg development files, and the glue is proven in ring 3
  instead (`/tests/mediatest`). The host test found that a NaN on one
  side of a fold silenced the other side.
- **`play` is libmedia's first caller**: anything libmedia reads (MP3,
  and the WAV forms `configure_args` name), its messages the result's
  name. A 44.1 kHz file now plays without the
  resampler's few frames of leading silence, and an 8-bit WAV plays where
  it was refused (`playtest` changed with it, and gained an MP3).

## As built (Y.2.1, the element)

- **The prototype table was full** (64 kinds, the last `D_PROTO_SOURCE`),
  not 59 of 64 as this design was written against, and the handler mask's
  51 event kinds plus the media element's 21 passed its 64 bits. Both sets
  are GCC's 128-bit integer now (`d_kinds_t`, and `os64_dom_handler_mask_t`,
  which yonder's handler walk reads too), so a set is still one value.
  `error` is the existing kind; the media element's prototype has its
  `onerror`, the first element the binding fires `error` at (the rest of
  HTML's per-element `onerror` stays as LIBDOM.md § Events has it). Since
  2026-12-19 every element has `onerror` from the report row, and the
  media prototype's own is gone.
- **The kernel refused nothing, silently**: an object's `DT_NEEDED` list
  was capped at 16 names, and a 17th was dropped without a word, so yonder,
  which names 17 libraries with libmedia, died at its first call into
  libos64. The cap is 32 (`ELF_MAX_NEEDED`), and an image naming more is
  refused at load (`elf_parse_dynamic`).
- **libdom keeps HTML's half; yonder the sound** (`dom/media.h`, the
  provider): libdom has the states, the events and the promises, and asks
  the host for facts from its media turn; the host never decides an event.
  `canPlayType` is libmedia's `os64_media_type_supported`, which asks
  libav.so for the reader and decoder each MIME type needs.
- **Two threads per element, one for yonder.** A DECODER thread (the bytes,
  libmedia, the PCM queue) and, for a network address, a LOADER thread that
  runs the fetch job itself (`yonder_fetch_media_run`, a native consumer
  that streams its body down the pipe and keeps an opaque body's bytes):
  off the pool, so a song left paused half-loaded holds no worker. One
  AUDIO thread owns `/dev/audio` (yonder/media.c says which thread owns
  what, and the lock order). A `file:` address is read through
  `os64_media_file_source` with no loader.
- **A page of many players costs no handle per thread, and fetches four
  sounds at a time.** No media thread is joined: their handles are
  closed at birth, a session is freed once each of its threads has said
  it is done, and yonder's end waits for the audio thread to say so too.
  A start that answers an error made no thread (the kernel reserves the
  handle before it makes the thread), so the loader's job and slot are
  given back at once. Before that, out of handles the kernel started the
  thread detached and still answered an error, and freeing the fetch job
  under such a loader was a crash on a page with eighteen players. The fetches
  queue for four loader slots, below libfetch's six connections to a host
  (DEBTS.md § A page's sound has what a slot held by a long sound costs).
- **The source keeps every byte that has arrived**, up to 256 MiB, so a seek
  back is free; a seek past what has arrived waits for it. While the media
  is being opened such a seek fails at once instead, because the MP3 reader
  probes the file's end for its tags and would otherwise wait for the
  whole download. (Y.2.3 made the kept bytes a window and a seek far ahead
  a `Range` request: § As built (Y.2.3).)
- **`preload=none` waits for `play()` or `load()`; metadata and auto are
  the same**: the decoder fills the two-second queue and stops, so the
  element reaches HAVE_ENOUGH_DATA, and `canplay` and `canplaythrough`
  fire, before anything plays, as in other browsers. Pages start their
  sound from `canplay` (set `src`, wait for it, call `play()`), and a
  metadata-only element that decoded nothing never fired it (Y.2.2 changed
  this; Y.2.1 stopped at the probe). The fetch runs on into the pipe until
  its backpressure stops it, 16 MiB on, so a song smaller than the pipe's
  window still downloads whole (DEBTS.md § A page's sound).
- **An element done with gives its session back**: one that has ended or
  failed, is paused and is in no document closes its session (the host's
  threads and buffers with it), and `play()` or a seek opens a new one. A
  page that plays `new Audio(x)` per sound effect keeps one small record
  each, and no decoder.
- **Only the shown page's elements turn.** A page loading behind the shown
  one does not advance its media until it is shown.
- **`playing` fires when the element can play** (readyState reaches
  HAVE_FUTURE_DATA with play asked), as the standard has it; the audio
  thread starts writing as soon as frames are queued, so the sound itself
  never waits for the window.
- **Proven in QEMU** by `/tests/pages/audio.html` (`tools/pages`): before
  any key, `play()` is refused `NotAllowedError`; the parsed WAV element
  loads by itself (duration 1.000 at 22.05 kHz, readyState 0 to 4); `new
  Audio()` plays the MP3 (duration 2.000, LAME's padding trimmed) and its
  `ended` comes 2,243 ms after `play()`, with `/sys/audio` showing all
  96,000 frames accepted, taken and heard; a seek lands with sound queued.
  `tools/test_dom_media.inc` plays every step against a fake host;
  `tools/test_media_queue_host.sh` holds the queue to a model.

## As built (Y.2.2, the controls and the media document)

- **The player is one widget** (`apps/yonder/player.c`), not a panel of
  libui's: a play button, the time, a seek bar, a mute button and a
  volume bar, each a share of the box's height so it zooms with the page,
  painted in the theme's colours and the page's face. It is 300 by 54 CSS
  pixels, Chrome's size, and that size has no ratio: a page that widens it
  leaves it as tall, and a limit on one side (`max-width: 100%`) leaves
  the other alone (libflow's `f_audio_controls`). The volume bar joins
  only where the seek bar keeps two buttons' width beside it, so Chrome's
  size shows play, time, seek and mute; there the wheel over the speaker
  and Up and Down set the volume, which is Chrome's pop-out slider's job.
  Space and Enter play and pause, Left and Right seek five seconds, `m`
  mutes; the wheel anywhere but the volume scrolls the page. Busy and a failed load are said where the bar is ("Sound is
  busy", "Cannot play this sound").
- **It shows the element and asks the element**: libdom's
  `os64_dom_media_view` is what a script's members would answer, and
  `os64_dom_media_control` is a script's call (play, pause, a seek, the
  volume, muted), through the same steps the members take, so a page
  hears the same events. A control's play is a task of its own, and its
  promise's rejection is the element's state, never an unhandled one. A
  press shows its change at once, so two presses in one batch of input
  ask play then pause, not play twice; the element's next view says what
  happened.
- **A press is acted on at the loop's turn**, not in the widget's
  handler: yonder replays a press to libui from inside the page's pointer
  task, where no task of the control's own can begin. The press has
  already been the page's activation (yonder_scripts_pointer). A focused
  player is its element's focus, as a native control's is in other
  browsers: the audio is `document.activeElement` and hears `focus` and
  `blur`, its `focus()` focuses the player, and a key at it is the
  audio's (the page hears `keydown` there and may prevent it) and the
  activation a play asked by it needs.
- **An element is ready to play before it plays**: it decodes its first
  two seconds whatever its `preload`, so `canplay` fires and a page that
  sets `src` and calls `play()` from `canplay` plays (§ As built (Y.2.1)'s
  preload bullet, which this slice changed).
- **The players are built and placed with the form controls**, after the
  same layouts and scrolls (`forms_build`, `forms_place`), threaded after
  them in the root's list (`page_widgets_chain`), so a rebuild of either
  keeps the other.
- **A page with scripts or the Modern Web off has no player**: the
  element lives in script's Modern Web runtime, so the face tells libflow
  it plays no sounds (`flow_env_t.media`) and the audio stays boxless, and
  a sound asked for by itself is a file to save, as before. DEBTS.md § A
  page's sound books what that costs.
- **The media document**: libway sorts a reply whose type is in the
  leg's `sounds` (libmedia's `os64_media_type_list`, the table
  `canPlayType` reads) into `WAY_BODY_MEDIA`; the list is not added to a
  navigation's Accept. yonder writes `<audio controls autoplay>` on the
  picture page's dark body, and the navigation is the page's activation.
- **Proven** by `tools/test_dom_media.inc` (the view and each control,
  events and all, and a refused play no page sees),
  `tools/test_libflow_layout.inc` (the box with scripting, its height
  kept when widened or limited, none without),
  `tools/test_way_fetch_host.c` (a sound is a page for a face that plays
  it, never a POST's reply, and Accept unchanged),
  `tools/test_yonder_scripts_host.c` (the player's keys, repaints and
  activation), `tools/yonder_record_grammar.txt` (a media document's
  record is read by both record readers), and in QEMU by
  `/tests/pages/audio-controls.html`: each part clicked plays, pauses,
  seeks, sets the volume and mutes, with the page's log hearing `play`,
  `playing`, `seeking`, `seeked`, `volumechange`, `pause` and `ended`;
  the third player's buttons, which set `src` and play from `canplay`,
  play with nothing else clicked, and the missing file says so; the link
  to the MP3 plays it on its own page at once, and plays it again from
  its button.

## As built (Y.2.3, Range requests)

- **The bytes kept are a window** of the resource (`media_bytes.h`, pure:
  `tools/test_media_bytes_host.sh` holds it to a model). It starts at 0
  and grows as the body arrives; past 256 MiB it slides forward, keeping
  16 MiB before the reader, so a sound of any length plays as a stream.
  It takes from the fetch only while it holds less than 32 MiB past the
  reader; the rest waits on the pipe's backpressure.
- **A seek far from the window asks for the bytes from there**: more than
  a quarter of a mebibyte past it, or anywhere before it, begins a new
  window with `Range: bytes=N-` (the cache answers no such request). A
  seek a little past it waits for the fetch already bringing it. Whether
  the server answers ranges is its first answer's `Accept-Ranges: bytes`
  (or any 206); a 206 whose `Content-Range` starts elsewhere, or that has
  none, fails the load, and a request from past 0 answered whole (200) is
  a server that has no ranges after all: the window starts again at 0, and
  seeks past what has come wait from then on, as they do on a server that
  never said it had them. A part that ends before the resource does (a
  server that answers ranges in pieces) is followed by a request for the
  rest; one whose server does not say how long the resource is
  (`bytes 0-99/*`) is taken for all of it (DEBTS). Every 206 must
  be the same resource the kept bytes are: the first answer's ETag (else
  its Last-Modified) and length are kept, and an answer that differs fails
  the load ("The sound changed on the server") rather than splicing two
  files under an open decoder. `buffered` begins where the window does
  (`arrived_from` in the facts and the player's view), and the player
  shades only that run.
- **The first request has a Range line too, `bytes=0-`**, under every
  agent: Chrome 159 and Firefox 161 both send it (the frames-f3 kit's
  `workerscope/cors`, `md1` and `mf1`), and a server that hears none may
  not answer in parts at all. It asks for all of the resource, so unlike
  any other Range request it uses the HTTP cache as a plain GET does
  (`fetch_job.h`, `range_whole`): what is kept answers it, and what comes
  is kept when it is whole, which a 206 is whose range is every byte
  (stored as the 200 a request with no Range would have had). A 206 that
  is less is not kept, and drops what was. A page's own `fetch()` with the
  same line uses no cache.
- **A seek over the network goes to an estimated byte.** FFmpeg's MP3
  reader seeks exactly by reading every byte before the target (an MP3
  has no index), which on a network is a download of everything up to
  there; libmedia's source says it is `remote` and FFmpeg then seeks by
  the stream's table or bit rate (`AVFMT_FLAG_FAST_SEEK`), as other
  browsers' FFmpeg does. A local file still seeks exactly. DEBTS.md
  § A page's sound books what the estimate costs.
- **A sound nobody plays lets its fetch go** after ten seconds of nobody
  playing it, when the server answers ranges, so a paused podcast does not
  keep a connection and one of the four loader slots; what its pipe
  already held is kept first, past the usual lead. The reader reaching the
  window's end asks again from there, and so does a seek a little past it
  (one far past it begins a new window). A fetch that breaks part way
  after bringing something is resumed the same way; one that brought
  nothing fails the load.
- **Proven** by `tools/test_media_bytes_host.sh` (every seek plan against
  the table, the window's front drop, the head's three readers),
  `/tests/mediatest` step 12 (in a 270 KiB stream, a remote source's seek
  two seconds from the end asks for a byte past half of it and lands
  within two packets; a local one reads its way there and asks nothing,
  which is how the step fails with `remote` off), `tools/test_dom_media.inc`
  (`buffered` from where the bytes begin), and in QEMU by
  `tools/pages/audio-range.html` beside a ten-minute MP3, served by
  `tools/pages_serve.py --rate 200000`, which answers ranges and logs them:
  "Near the end" plays from 9:00 at once over `Range: bytes=8633379-`
  (206), with `buffered` 539.5 to 600; "Back to the start" asks from 0
  again; paused for ten seconds the fetch closes, and "Near what has
  arrived" resumes it with `Range: bytes=4587520-`, the window's end;
  with `--no-ranges` the same seek waits for the download and plays,
  with no request made for it; with `--part 300000` (ranges in pieces)
  the sound plays on across each piece's end, every next one asked from
  where the last stopped.

## As built (Y.3, the mixer)

- **Every element that plays sounds**, up to 32 at once
  (`OS64_MEDIA_OUTPUT_VOICES`). A further start waits for room. Each session
  contributes a voice to the mix. Each block contains their samples scaled
  by their gains, summed and clamped to 16 bits
  (`os64/media_mix.h`, libmedia, pure: `tools/test_media_mix_host.sh`).
  A voice takes again across its queue's runs (a loop's wrap) until the
  block is full, so a loop is seamless under another voice; one that has
  no more is silent for the rest of the block. A voice held back by its
  budget of runs a block (a loop of a few hundred frames) cuts the block
  to what it can give, worked out before anything is taken, so its
  cadence is the same as alone. A full mix with a session waiting gives
  up the voices that do not play, which go on from where their ears were.
- **Each voice has its own clock**: anchors saying where each run of its
  frames went in the stream (a run ends at a seek, a loop, or where the
  voice was silent while others played: paused, or short of a block
  another voice filled), so one
  `/dev/audiopos` position says where every voice is. Between runs a
  voice's ear stays at the end of the run before.
- **A voice that pauses while others play** stops being taken from; its
  last frames in the device (the ring is a fifth of a second) play out
  under the others, its clock follows them, and it goes on from there.
  **When nobody plays**, the stream's own pause holds everything, as one
  element's pause did; a stream coming back that holds only the tails of
  voices nobody plays (one paused, another started much later) flushes
  them first, and those voices go on from where their ears were.
- **A seek** flushes the device when the voice seeking is the only one
  with frames there, as before; with others sounding, its old tail plays
  out under them and its new run starts at the next block.
- **A session leaves the mix** once it is closed, has ended, or is paused
  with its tail heard. While in it, `voiced` keeps the window's reap off
  it.
- **Proven** by `tools/test_media_mix_host.sh` (thousands of random
  histories of runs, gaps, seeks, loops and prunes, each voice's clock
  against a model of every frame written; the mix's saturation, gains and
  short voices; two hand mutants caught) and in QEMU by
  `tools/pages/audio-mix.html`: both elements play at once with both
  clocks moving; pausing A leaves B playing, and A comes back from where
  its tail ended; seeking B leaves A playing; pausing both holds both
  clocks, and playing both goes on from there; closing yonder while both
  sound exits 0. The one-element pages behave as before
  (`audio-controls.html`: play, `ended`, the `canplay` buttons).

## As built (V.5.1, the output: VIDEO.md's V5)

- **The audio thread is libmedia's now** (`os64/media_output.h`,
  `media_output.c`), one per program, and gplay's sound is a voice of it
  too. A session embeds its voice and says what it wants (`wants`,
  `gain`); the output's `look` copies its position, `sounding`, `busy` and
  its last frame heard into the session's facts, and an end heard is the
  element's end. The reap waits for the output to say the voice is
  `gone`, where it waited on `voiced`.
- **What changed for a page, each Fable's ruling (VIDEO_V5_DESIGN.md
  § 4):**
  - A generation the output did not start (a sink attached or detached
    mid-song) is a flush: the sound carries on from its queue. Before, the
    decoder sought back to where the ear was (D2).
  - Whenever the output itself lets go of an element's frames still in
    the device (a long pause gives the device back, another sound resumes
    the stream while it is paused, a full mix puts it out), the decoder
    goes back to where the ear was before it plays again (the output's
    `rewind`), as the old thread's resync did: those frames were the
    element's own, not lost to a sink. gplay, whose voice has a clock,
    seeks to where its clock stands.
  - A write waits at most 20 ms (D5).
  - A failed write is a refusal, retried, not a failure of the voices
    that were sounding (D3).
  - The stall rule now covers yonder too (D4): a sink that stops pulling
    is refused and retried.
  - A muted element is still gain 0 (libdom folds `muted` into the gain);
    V.5.4 kept that for an `<audio>` (below).
- **Proven** in QEMU by a page of three muted elements that play at once
  (two looping, one to its end): both loops' clocks move, a pause holds
  one while the other plays, a seek lands, the third ends with `pause`
  and `ended`, and the events come as the old thread gave them, B's short
  WAV loop flapping between `waiting` and `playing` exactly as before.

## As built (V.5.4, the player: VIDEO.md's V5)

- **An `<audio>` is libmedia's player now, for its sound alone**
  (`os64/media_player.h`; VIDEO.md § 3, "For a sound alone"), as a
  `<video>` has been since V.5.3. yonder's decoder thread is gone, and
  with it the session's own PCM queue and voice: the opener readies the
  bytes and makes the player, whose decoding thread reads them. One
  decoder loop is left in the tree; `play`'s writing loop is its own
  (DEBTS).
- **What moved where:**
  - `loop` is the player's: it runs on from the start with no seam, where
    the old decoder sought at the end and the queue carried the seam.
  - The ten-second hold of an idle fetch (`HOLD_MS`) is yonder's still,
    run from the source's `idle` hook, which the player's decoding thread
    calls while it waits; a `<video>`'s fetch is let go the same way now.
  - Dropping the loader's copy of the body (`product_trim`) is still done
    as the bytes arrive.
  - A gain per element is the player's voice on the output's mix.
  - A muted `<audio>` is a gain of 0, a silent voice still mixed, so its
    time stays its ear's; a muted `<video>`'s voice goes (VIDEO.md § 4).
  - An `<audio>` ends when its last frame is heard, as the old decoder's
    did (the output's `heard_all`), and its position is then its length.
  - A sound whose length the probe could not say (an MP3 with no header,
    served with no length) gets one at its end, so `duration` turns
    finite with a `durationchange`, as before.
  - The player rings yonder every quarter second while a sound alone
    plays, as the old voice did, for `timeupdate` and the controls.
  - A seek asked before the player exists, or while it is still opening,
    is kept and carried out once it is open, as the old decoder kept it
    (`/tests/playertest` step 7).
  - The device refused (another program has the stream): the voice WAITs
    and the clock, which is the ear, stands still; the sound plays from
    where it was when the device comes back (`/tests/playertest` step 3).
- **What it costs:** per element, one decoding thread running (the old
  decoder's count), a two-second sound queue (the old one's), one handle
  (the session's bell, lent to the player), and no picture thread, scaler
  or converted pictures; 24 players load over the network and 19 over
  `file:`, as before. And one thread more that has ENDED, the opener,
  whose stack (about 2.2 MB) yonder keeps until it exits, because os64
  has no per-thread teardown (DEBTS.md); a `<video>` has paid it since
  V.5.3. V.6.1 removed the opener: the player's decoding thread now does
  its work (VIDEO.md § 5), and 19 players hold 36 threads again.

## Slices

`YAUDIO_TRACKER.csv` beside this file is the state of each one
(`~/tracker.sh yaudio` renders it). A slice that lands in one pull
request is one row; a slice of several has a task row per pull request.

1. **Y.1 — FFmpeg, libmedia, and `play` learns MP3.** Two pull requests:
   - **Y.1.1** the port: `libav.so` in the audio-only configuration
     above, its shims, manifest and audit, proven by `/tests/avtest`.
   - **Y.1.2** libmedia (source, decoder, resampling, the output
     timeline) and `play` reading MP3 through it (ruled 2026-11-14: Chris
     wants `play` to play his MP3s). No yonder change.
2. **Y.2 — the element.** Two pull requests:
   - **Y.2.1** libdom's interfaces, the provider and events, the audio
     thread, `play()`/`pause()`/seeking from script. One element sounds
     at a time.
   - **Y.2.2** the controls widget and the media document. This is the
     pull request that makes the pages Chris saw play.
3. **Y.3 — the mixer.** One pull request: several elements in one window
   sounding at once.
4. **Then the gaps the pages show**, each its own small slice: a decoder
   switched on, a member a page needed, `playbackRate`. The first are
   **Y.4**, a `<video>` that plays its sound (§ Y.4), and **Y.5**, MP4
   and AAC switched on (§ Y.5).

Y.1 is a third-party port and a library with no kernel change: one cold
Opus read before each push. Y.2 is yonder with threads meeting the
window: Codex. Y.3's mixer is small and pure, but it reworks the audio
thread, which is threads meeting the window too: Codex.

## What this arc leaves out, on purpose

`<video>`'s picture (the element played sound alone from Y.4; the video
arc draws its picture since V.5.3, VIDEO.md § 5); Media Source Extensions (built since, MEDIA_SOURCE.md); WebM, Ogg; Opus, Vorbis (each a
configure switch when a page asks; MP4 and AAC were the first, § Y.5); text tracks; Web Audio
(`AudioContext`); a playback rate other than 1; picture-in-picture;
DRM (EME), which os64 will never have: a licensed decryption module is
not something one person's browser can obtain. The headphones' buttons
reach a page through the Media Session API (§ Y.6).

## Y.4, a `<video>` that plays its sound (a stand-in)

**Why.** Players play sound through a VIDEO element: JW Player, which a
podcast site uses (P5, 2026-11-15), makes a `<video>`, asks it
`canPlayType("audio/mpeg")`, and plays the episode's MP3 through it. A
`<video>` in yonder was a plain element with no media members, so the
player found nothing it could play through, fetched nothing, and left its
play button grey. The file was an MP3 all along.

**Ruled** (Chris, 2026-11-15): build it, and make it plain that this
`<video>` is a stand-in that plays no video, even if it is kept when the
video arc comes; in a module of its own.

**What it is.** `HTMLVideoElement` (HTML § 4.8.9), the real interface,
in `libdom/video.c`, over `D_PROTO_VIDEO`, a kind under `D_PROTO_MEDIA`
as § The element in libdom planned. Everything `HTMLMediaElement` is, a
video element is too, through the same records, provider, sessions,
events and promises: `is_media` (media.c) takes both tags, and nothing
else in the pipeline asks which tag it has. Its own members: `width` and
`height` (unsigned reflections), `poster` (a URL), `playsInline`, and
`videoWidth` and `videoHeight`, which are 0, as they are in other
browsers for a resource with no picture, and here for every resource.
Behind the Modern Web switch, in the media row.

**What made it a stand-in, and what the video arc changed** (the right
column as built in V.5.3, VIDEO.md §§ 5 and 8, but for the poster, V6):

| | Y.4 | The video arc |
|---|---|---|
| A sound file | plays, as in `<audio>` | the same |
| A video file | an MP4 plays its sound and `canPlayType("video/mp4")` is "maybe" for it (§ Y.5); one naming a video codec (`codecs="avc1…"`) is `""`, and so is every other video type, so a player that has a choice takes another; one given anyway fails as a source not supported (`MEDIA_ERR_SRC_NOT_SUPPORTED`), as `<audio>` does | its picture is decoded and drawn, its sound plays; `canPlayType` with `avc1` is "probably" (libmedia's answer since V3, which counts the picture) |
| `videoWidth`, `videoHeight` | 0 | the picture's size |
| The box | 300 by 150 by default, `width` and `height` as its size and, both given, its ratio (`aspect-ratio: auto w / h`, HTML § 15.4.3), its own background and border, nothing drawn inside | the frames, and the poster before the first; the picture's own ratio |
| `poster` | reflected, not drawn (DEBTS.md) | drawn |

**The box.** Where the face plays the page's sound (`flow_env_t.media`,
as an audio's player), a `<video>` is a replaced box, whose children are
fallback content and never drawn; elsewhere it stays what it was (an
inline element showing its fallback), since nothing on such a page can
play it. **`<video controls>`** puts the audio player along the bottom of
the box, the place other browsers draw theirs.

**The record** counted `video` as a MISSING element while its picture was
missing, which is what a record is for; since V.5.3 draws the picture,
neither an `audio` nor a `video` is counted when the Modern Web surface
plays it.

**Proven** (as Y.4 stood; § Y.5 changed what an MP4 does) by libdom's
media cases for the interface, its members and a video element playing through the same session path as an audio
(`tools/test_dom_media.inc`); libflow's layout cases for the box, its
default and its attributes, and the fallback where no sound plays
(`tools/test_libflow_layout.inc`); the yonder scripted-page suite's
player case for `<video controls>`; and `tools/pages/video-audio.html`
in QEMU: the player along the first box's bottom plays the tone to its
end, a video made in script answers `canPlayType` "maybe" for
`audio/mpeg` and "" for `video/mp4`, the second box given the MP3 by
script plays it through `canplay` to `ended`, and the third, given
`video-tiny.mp4`, fires `error` with code 4. The podcast page on the P5 is the last word.

## Y.5, MP4 and AAC

**Why.** The podcast site's player starts with a placeholder,
`blank.mp4` (an H.264 picture and AAC sound, two and a half seconds),
and asks a `<video>` `canPlayType("video/mp4")` before anything else.
Answered `""`, the placeholder was the playlist's only item, JW Player
dropped it, and its setup failed with its own "empty playlist" (102630)
before the episode's MP3 was ever reached. AAC is also the other half of
the podcast world (`.m4a`), and an MP4's reader and the AAC decoder are
step one of the video arc's H.264, so nothing here is spent twice.

**Ruled** (Chris, 2026-11-15): yes, as its own slice on Y.4.

**What it is.** libav's configuration (`manifest.json`'s
`configure_args`) gains the `mov` reader (MP4, M4A) and the `aac` reader
(ADTS), the `aac` decoder and its parser; `tools/import_av.py` brought in
what they need, unpatched, and the port's `<math.h>` the three float
functions the decoder calls with no `HAVE_` to answer. libmedia reads an
MP4's best AUDIO stream and passes over its picture, as it always chose
the audio stream. `canPlayType` follows the configuration as before:
`audio/mp4`, `audio/x-m4a` and `audio/aac` answer "maybe" with no edit,
and `video/mp4` joins libmedia's type table for its sound (a codecs
parameter naming a video codec still answers `""`). The four one-time
setups the AAC decoder brings run in a decoder's open, under libmedia's
lock (§ THREADS), and `tools/test_av_audit.py` names them; the MP4
reader can ask for libavutil's AES tables while reading a packet (a file
with an `adrm` atom), so libmedia makes them at its first open, as it
does the CRC tables. A video type is NOT a sound type: the list that
makes a link straight to a sound open as a page of its own (§ The media
document) leaves `video/mp4` out, so a link to an MP4 video is still
offered for saving rather than opened as a page that plays only its
sound.
`os64_media_info_t.format` is the reader's first name (`mov`), not the
list FFmpeg gives a reader of several kinds.

**Proven** by `/tests/avtest` (an MP4 whose first track is a picture
yields its AAC sound: one second of the sine, holding the energy the
host's FFmpeg decodes it to; the reference is energy because releases
trim the encoder's priming differently) and `/tests/mediatest` (the type
answers; the MP4's sound through libmedia at 48 kHz stereo), both in
QEMU; `tools/test_av_audit.py` and `tools/import_av.py --check`; and
`tools/pages/video-audio.html` in QEMU, where a script-made `<video>`
answers "maybe" for `video/mp4` and the third box, given
`video-tiny.mp4`, plays its sound to `ended`.

## Y.6, the media keys reach the page (Media Session)

**Why.** The audio arc's A.5.1 gave programs sessions on
`/dev/mediakeys` (MEDIA_KEYS.md): the headphones' play, pause, next and
previous reach the program playing, else the focused one. Chris runs
several yonder windows (a podcast, a radio station, videos), so each
window must be a session, and a page must be able to answer the press
itself: a podcast site's Next is its playlist's, not anything yonder
could guess. That is the web's **Media Session API**
(`navigator.mediaSession`, W3C Media Session), which podcast and music
sites already use for other browsers' media keys.

**libdom: the interface** (`libdom/media_session.c`, a Modern Web row
after the one that makes `Navigator.prototype`, naming `MediaSession`
and `MediaMetadata`):

- `navigator.mediaSession`, the same `MediaSession` every time.
- `setActionHandler(action, handler)`: the action is a
  `MediaSessionAction` (all sixteen of the standard's names; anything
  else is a TypeError, as an enum conversion is); `null` removes it.
  One handler an action, the last set.
- `metadata`: a `MediaMetadata` or `null` (anything else, TypeError).
  `new MediaMetadata({title, artist, album, artwork})`, each string
  defaulting to `""`; `artwork` a list of `{src, sizes, type}` whose
  `src` is resolved against the document's URL (one that does not parse
  is a TypeError at construction or assignment) and read back as a
  frozen list of frozen objects.
- `playbackState`: `"none"` (the start), `"paused"` or `"playing"`; an
  assignment of anything else is ignored, as an enum attribute's is.
- `setPositionState(state)`: an empty one clears it; otherwise
  `duration` is required and not negative, `position` between 0 and
  `duration`, `playbackRate` not 0, each a TypeError when not. Kept;
  nothing in os64 shows it yet.
- `setMicrophoneActive` and `setCameraActive`: kept as nothing, since
  os64 has neither.

Metadata and position are kept and reported (the session lines yonder
shows nowhere yet); they change nothing here. Only the TOP document's
`navigator.mediaSession` is the window's session: a frame's is kept and
never asked (DEBTS).

**libdom: the host's side** (`dom/media.h`), owner thread, between
tasks:

- `os64_dom_media_session_state(dom)`: what the window says of itself,
  over the page's AUDIBLE media elements (not muted, a volume above 0, no
  error; in its document or not, since `new Audio()` is how many players
  play). PLAYING when one is not paused, or `playbackState` is
  `"playing"` and one has played (the standard's "actual playback
  state"); else PAUSED when one that played is paused, or `playbackState`
  is `"paused"` and one has played; else STOPPED. Whether the page has
  anything to say (an action handler set, or an audible element that has
  played), and which presses it answers itself. A muted clip looping on a
  news page, or a library declaring a muted preview "playing", says
  nothing: other browsers give such a page no keys, and here it would
  take them from the podcast in the next window.
- `os64_dom_media_session_action(dom, action, outcome)`: a press, as a
  host task. With a handler for the action, it runs, given
  `{action}` (`MediaSessionActionDetails`). With none, the browser's own
  answer, as other browsers give it: `play` plays the audible element
  that played most recently; `pause` and `stop` pause every audible
  element that is playing; `nexttrack` and `previoustrack` do nothing.

**yonder: the window's session.** One yonder is one window and one page
at a time, so a yonder holds at most ONE session:

- **Opened when the page first has something to say** (the state's
  "anything to say"), not at start: a window that never played holds no
  session, so it neither takes a press meant for another nor keeps the
  kernel's own answer from running. Once opened it lasts the window's
  life, saying `stopped` when the page that follows has nothing.
- **The state word** is written when `os64_dom_media_session_state`
  changes, looked at after every media turn and every task.
- **A reader thread** blocks in the session's read and hands each press
  to the window through a small queue and a doorbell bit (`BELL_KEYS`);
  the loop's `keys_turn`, beside the players' asks, dispatches each as a
  page task (`os64_dom_media_session_action`). Before it, the page is
  marked activated when the press will act (a handler for it, or the
  browser's own Play, Pause or Stop on a page with something to say): a
  press is a person's, and a handler calling `play()` must be allowed to,
  as other browsers allow it, but a press that does nothing grants
  nothing. A refused open (every session taken) is not tried again until
  the next page.
- The key maps to the action: Play `play`, Pause `pause`, Next
  `nexttrack`, Previous `previoustrack`, Stop `stop`. The kernel's toggle
  (MEDIA_KEYS.md) already decided Play against Pause from the state word,
  so a page with only a `play` handler is never asked to play while it
  says it plays.

**Proof.** libdom's host suite for the interface (its members, its
TypeErrors, the state, a handler's call and the defaults); a page in
`/tests/pages` (`media-session.html`) with a playlist that sets every
handler and shows each press; QEMU on the GUI boot with two yonder
windows, presses written to `/sys/mediakeys`: the playing window takes
them, and with both paused the focused one does (the focus rule's first
live run); then the P5 with the headphones on a podcast site.

**As built.** `libdom/media_session.c` (the interface, the host's two
calls), with media.c's `d_media_session_facts` and
`d_media_session_default`; each element is stamped as it begins to play
(`played_seq`), which is how the browser's Play finds the one that played
last, and every element the page made counts, in its document or not
(`new Audio()` is how many players play; HTML pauses an element that
leaves its document), when it can be heard. A handler is taken out of its slot while it is
called and put back unless the page set that action meanwhile, so one
that replaces or removes itself is safe. yonder's `keys.c` is the session
and its reader; `keys_turn` (yonder.c) runs after the media turn. Proven
by libdom's media probe (`tools/test_dom_host.sh --media`: the interface,
its TypeErrors, MediaMetadata's artwork read by its own iterator in
WebIDL's order, the state, handlers that replace and remove themselves, a
throwing handler reaching `error`, the defaults over two elements, a
page's play handler asked instead, a muted clip saying nothing until it
is unmuted) and in QEMU on the
GUI boot: two windows on `media-session.html`, presses written to
`/sys/mediakeys`: the first window's session opened when its page set
handlers, Play went to it and its handler played the track; with the
second window focused, Pause still went to the first (playing), Play then
went to the second (the focus rule, live for the first time) and Next to
it while it played, its handlers logging each.

## For Chris

*Put to Chris 2026-11-14 with leans; his answers the same day:*

1. **The stream is busy** (another program, another window): the element
   waits and the controls say why. RULED: yes, it is about the same work
   as failing.
2. **Several elements in one window mix in yonder.** RULED: if it is
   straightforward and not duplicative of a kernel mixer, as a slice and
   not an arc. It is both (§ The audio thread and the mixer): Y.3.
3. **Pause.** RULED: my lean, which became the stream's own `pause` and
   `resume` (Chris tested both verbs by hand), with a flush only when
   queued sound no longer belongs at the front.
4. **Autoplay matches other browsers.** RULED: yes.
5. **`play` learns MP3.** RULED: yes, Chris wants it.
6. **A tracker.** RULED: yes, `YAUDIO_TRACKER.csv`, slices, with a task
   per pull request where a slice has more than one.
7. **A `<video>` that plays its sound** (asked 2026-11-15, when a podcast
   site's player would play only through one). RULED the same day: yes,
   plainly a stand-in that plays no video, in a module of its own (§ Y.4).
8. **MP4 and AAC** (asked 2026-11-15, when the same player's setup
   wanted `video/mp4` for its placeholder). RULED the same day: yes,
   since the video arc needs both anyway (§ Y.5).
