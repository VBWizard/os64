# Video in yonder

*OUTLINE, 2026-11-16, Fable. Not ratified, not complete. It sets down what
the measurements of this morning decided, the shape that follows from them,
and the gaps still open (each marked **GAP**). Chris: "Video is one of the
big bosses. I want to take our time and get it right."*

*Stands on AUDIO_YONDER.md (the element, the sessions, libmedia, libav).
Evidence: `~/os64-opus-kit/VIDEO_DECODE_MEASURE_REPORT.md` and
`VIDEO_SCALE_MEASURE_REPORT.md` (3900X under Linux, not os64, not the P5).*

## 0. What this arc is

**A `<video>` shows its picture.** The first goal is the video file on an
ordinary page: an MP4 holding H.264 and AAC, as a hero clip, a news clip, a
product video, or a link straight to the file.

| In this arc | Named, and left for a later one |
|---|---|
| MP4 / H.264 (8-bit 4:2:0) with AAC or no sound | Media Source Extensions (script-fed streams: the big video sites; built since, MEDIA_SOURCE.md) |
| the picture in its box, at frame pace, in step with the sound | WebM, VP9; AV1 (a second decoder port, dav1d) |
| `poster`, `videoWidth`/`videoHeight`, `object-fit` | captions drawn over the picture |
| `<video controls>` over the picture; a page for a linked video file | `drawImage(video)` into a canvas (built since, IMAGE_BITMAP.md § Slice 3), `requestVideoFrameCallback` |
| silent files and muted clips, at their true cost | picture-in-picture, 10-bit and HDR |
| full screen (§ 9; its last slice, Rulings 4) | protected (DRM) streams: not planned |

Nothing here may make the later column harder. Where a choice bears on it,
the section says so.

## 1. What was measured, and what it decided

One thread, 3900X, real footage at the bitrates sites serve. "x" is the
multiple of real time.

| | plain C (libav today) | SSE assembly | with AVX2 |
|---|---|---|---|
| H.264 1080p30 decode | 2.7x; worst frame 61 ms | 6.6x; worst 34 ms | 6.2x |
| H.264 1080p60 decode | 1.5x | 3.6x; worst 42 ms | 3.3x |
| H.264 1440p30 decode | 1.6x | 3.7x | not run |
| 1440p60, any codec (by pixel count) | under 1x | about 2x | 1.9x to 2.5x |
| convert + stretch 1080p to 2560x1440 | 16.3 ms a frame | 4.7 ms | same |
| convert 1440p at natural size | 3.2 ms | 1.45 ms | same |
| copy one 2560x1440 frame (`rep movsb`) | 1.6 ms | | |

What follows from it:

1. **Assembly is required, for the decoder and for the scaler.** Plain C
   cannot fill a 1440p screen at 60 fps: the stretch alone is a whole
   frame's time.
2. **AVX is not required for H.264.** It is worth 10 to 30 % for VP9 and
   AV1 later. Ring 3 may use AVX (AVX.md), and FFmpeg's run-time
   detection decides for itself whether to.
3. **One decoder thread is enough to start; FFmpeg's own threading can
   wait.** On the P5 one thread carries H.264 at 1440p60 (below).
4. **A frame is converted and scaled in ONE step, to the size it will be
   drawn at.** It beat converting small and stretching later in every row.
5. **Average speed is not the test; the worst frame is.** At 1080p60 the
   worst frame takes two and a half frame times. The player decodes ahead
   into a queue or it stutters at every keyframe.
6. **Decoding and scaling want separate threads at 60 fps.** Together they
   are about 10 ms of a 16.7 ms frame on one thread, before anything else.

**On os64, on the P5** (`/tests/avbench`, one pinned thread; evidence
`~/os64-opus-kit/VIDEO_P5_POINT_REPORT.md`). Every run's pictures matched
the host's, checksum for checksum, in every mode.

| H.264 | assembly | plain C | worst frame (assembly) |
|---|---|---|---|
| 1080p30 | 9.3x | 4.2x | 27 ms |
| 1080p60 | 5.1x | 2.3x | 34 ms |
| 1440p30 | 5.0x | 2.3x | 53 ms |
| 1440p60 | 2.8x | 1.3x | 62 ms |

The P5 is about one and a half times the 3900X per thread; assembly buys
2.2 to 2.3 times over C, as on the host; AVX and SSE are equal for H.264.
So § 3's shape stands, **one decoder thread carries 1440p60**, and § 6's
eight decoded pictures cover the worst frame (under four frame times).

**The conversion on os64, on the P5** (`avbench -x`, one pinned thread,
2026-11-18; evidence `~/os64-opus-kit/video-v3/p5_avbench.txt`). The
call is libmedia's: `sws_scale_frame` on a dynamic context into the
caller's pixels. Milliseconds a frame, average / worst, with FFmpeg's own
choice of routines (AVX2); SSE is the same within a percent.

| source | at its own size | to 2560x1440, bilinear | the same, C routines | 3900X, SSE (above) |
|---|---|---|---|---|
| 480p | 0.09 / 0.13 | 2.78 / 5.25 | 10.1 | 3.74 |
| 720p | 0.21 / 0.28 | 3.10 / 5.82 | 11.5 | 4.32 |
| 1080p | 0.52 / 0.75 | 3.55 / 6.58 | 13.6 | 4.72 |
| 1440p | 1.14 / 1.51 (is 2560x1440) | | 2.54 | 1.45 |

The P5 converts about 1.3 times as fast as the 3900X, and assembly is
worth 3.8 times over C there too: § 1's conclusion 1 holds on the
machine. **1080p60 shown at 2560x1440 costs 6.8 ms a frame, decode and
conversion together, on one thread** (worst decode 34 ms, which the
queue absorbs); 1440p60 at its own size 7.2 ms. A conversion's worst
runs to about twice its average in every row, though its work does not
vary: that is the thread being kept from the CPU, which V4's pacing
should watch. Fast bilinear is not in the table: enlarging, it is plain
bilinear on os64 (§ 2, As built).

## 2. The libraries

**libav.so** gains the H.264 decoder and parser, FFmpeg's assembly with
run-time CPU detection (`nasm` returns as a build prerequisite), and
**libswscale**. Lean: use FFmpeg's scaler rather than write one; it is the
same LGPL source, already measured, and its SSE routines are the 4.7 ms
above. The library stays one LGPL library of its own, and the audit's
rules stand.

**libmedia.so stays the one door to FFmpeg.** It grows a picture side
beside the sound side: what the picture is (size, frame rate, the pixel
aspect), "give me the next decoded picture and its time", and "convert
this picture into these pixels at this size". Times are on the same output
timeline as sound. yonder, and any other player, see no FFmpeg type.

**As built (V3).** What the outline left open, settled:

- **libswscale is in libav.so**, its routines chosen at run time. Its
  experimental "ops" backend is built and never used (DEBTS: 9.0.2 does
  not link without it). `avbench -x WxH` times decode and conversion on
  libswscale's own call, as libmedia's scaler makes it; on the 3900X that
  path costs what the table above measured, and on the P5 what its own
  table (§ 1) says. It does not take the scaler's cure for an odd width
  (media_scale.c, THE ODD WIDTH), so an odd W there is FFmpeg's slow path,
  four to five times what a player pays (DEBTS).
- **The header** (`os64/media.h` § THE PICTURE SIDE): `os64_media_open_for`
  with WANT_SOUND and/or WANT_PICTURE. An unwanted stream is discarded at
  the demuxer, so a sound-only probe makes and decodes none of the
  picture's packets (and its analysis is held short, or FFmpeg would read
  the sound for seconds waiting on the discarded picture).
  The open succeeds with whatever wanted kind can be decoded, and the
  info says of each kind whether it is absent, playable or unplayable.
  It also gives the shown size (the pixel aspect applied), the coded size
  (cropped), the stated rate, and the rotation, which is reported but not
  yet honoured (DEBTS). One `os64_media_next` gives sound, a picture or
  the end, of the kinds the caller accepts (§ 3). A picture is a handle with its time, duration, size and
  keyframe flag. There are `os64_media_picture_skip` (the unused pictures),
  `os64_media_picture_resync` (to the next keyframe) and
  `os64_media_counts`.
- **The timeline's zero is the FILE's start**, the earlier of the sound's
  and the picture's starts, the same for every open. A sound that starts
  later is preceded by silence, so it is contiguous from frame 0.
- **A picture is released from any thread and returned on the decoding
  thread**, because FFmpeg's pools have empty locks in this build
  (media.c § THREADS). `tools/test_av_audit.py` follows the calls from
  each off-thread entry point. `tools/test_media_picture_host.sh` runs
  the glue on the host over the pinned FFmpeg, under ThreadSanitizer and
  ASan. Freeing on the wrong thread is caught there, as a race in
  `av_buffer_pool_get`.
- **The scaler** converts and scales in one step into the caller's
  pixels. The X byte is written 0xFF. Colours follow mpv's matrix rule
  where the stream is silent. The primaries and transfer are not
  converted. An interlaced picture is converted field by field. It writes
  exactly the pixels asked for. A conversion at the picture's own size,
  at a width that is not a multiple of eight, goes through a padded
  buffer of the scaler's own: FFmpeg's unscaled converter works eight
  pixels at a time and would otherwise write past the row (media_scale.c,
  THE UNSCALED EDGE).
  FAST is FFmpeg's fast bilinear only when shrinking, where it is a
  two-tap filter rather than FFmpeg's fast code. To the same width or
  wider, a multiple of 32, that path runs x86 code it writes into the
  heap, and os64's data memory does not execute: it was the P5's first
  fault, `avbench -x 2560x1440`. A picture converted to an odd width
  other than its own is converted one pixel narrower, its last column
  repeated, since FFmpeg's odd widths cost four to five times the even
  ones (media_scale.c, THE ODD WIDTH).
- **Cover art** (an attached picture) is never the media's picture, nor
  part of its zero.
- **`canPlayType`**: `video/mp4` naming `avc1` or `avc3` answers
  probably, and a codec string that does not parse answers no.

**Pure cores, host-tested with mutants**, in the pattern of
`media_queue.h` and `media_mix.h`:

- the picture queue (what is kept, what is dropped, generations across a
  seek);
- the choice of which picture to show at a given time, and what to do
  when late;
- the clock (§ 4).

## 3. Threads for one playing video

| Thread | Owns | Parks when |
|---|---|---|
| **decoder** (the session's existing one) | the demuxer, the sound decoder, the picture decoder; fills the PCM queue and the decoded-picture queue | both queues are full; or one is full and libmedia answers `GOT_FULL` for that kind; or the media is decoded to its end |
| **picture** (new, one per playing video) | conversion and scaling into ready frames at the box's size | the ready queue is full, the video is not visible, or nothing is due |
| **audio** (the one for all of yonder) | `/dev/audio`, the mix, the heard position | as today |
| **main** (yonder's loop) | choosing the frame that is due, painting it, the page | as today |

One demuxer feeds both decoders, because an MP4 interleaves them. **The
sound is never hostage to the picture decoder**: the decoder thread asks
`os64_media_next` only for the kinds it has room for (`accept`), and
libmedia reads on past the other kind, keeping its packets undecoded on
a list of their own (media.c § THE PACKET LISTS), so the sound queue
fills to its own depth whatever the pictures are doing. Once a list's
packet data reaches eight MiB (some five seconds of a 1440p60 picture)
the answer is `GOT_FULL`, naming the kind to take first, and the thread
parks on that kind's queue. It parks when both queues are full, too.
Without this the sound queue never held more than the picture queue's
lead plus one interleave chunk, so a picture decoder falling behind ran
the SOUND dry. `tools/test_media_picture_host.sh` check 12 is the proof.

**A door left open for later:** FFmpeg's frame threads (needs a pthread
shim) replace nothing here; they would live inside the decoder thread's
calls.

**As built in the standalone player (V4, `/bin/gplay`).** The four threads
above, plus a keys thread owning the `/dev/mediakeys` session, under ONE
lock never held across a libmedia call, a conversion, a device call or a
window call that draws or waits (the window's doorbell, which never
blocks, is rung under it, as bells are); pictures to release are
collected under it and released after. What the player adds to the
table, most of it proven by `/tests/gplaytest` (Fable's changes to the
tables sent, `~/os64-opus-kit/VIDEO_V4_TABLES.md`):

- **A covered window keeps the sound playing.** It is answered no frames,
  so with no frame call for 100 ms the player's picture thread retires
  overdue pictures by the clock (V.5.2's S1; it was main's, rung by
  another thread, in V4); the queues keep moving. Their conversions are
  wasted (DEBTS).
- **Nothing reaches the device before the clock plays**: after an open or
  a seek the picture's run-in from a keyframe can take most of a second,
  and sound heard against a held picture would be a lip-sync error.
- **Buffering is a state**: after the open, a seek while playing, or the
  sound queue running dry, the clock is paused and nothing is written,
  until a picture is ready and half a second of sound is queued (twice
  the pace's floor, so leaving buffering never opens the far-behind door
  at once). A sink stalled for a second (it stops advancing with sound
  queued, or a start, an unmute or a regained device hears nothing
  within a start's hold bound) is a refused device instead: monotonic,
  retried every two seconds.
  Monotonic is for sound that cannot be had, never for sound that is late.
- **A resize while paused or ended converts the shown picture again**:
  each converted frame keeps its decoded picture until it is retired, so
  up to 12 decoded pictures are held where the queue alone would hold 8.
  Mid-play, frames already converted are drawn at their own size,
  centred, until the new size arrives (at most three).
- **GOT_END ends the kinds asked for**: asked for sound alone, the end of
  the sound leaves pictures listed, so each kind ends on its own.
- **A report is advancing only when the ear has moved.** The stream says
  PLAYING once its ring holds sound, but `heard` stays put until the
  sink's delay has passed (after a start, a seek's flush, a resume), so
  a PLAYING stream whose ear has not moved sends the clock nothing, and
  any other state is reported as stopped at once (a wait refuses it, so
  a start keeps its protection). An ear that stops while PLAYING (a sink
  no longer pulling, or pulling late) is the clock's to notice, by the
  report's trust (§ 4), whose state is STILL. gplay counts a still ear as
  a stalled sink (refused after a second), whatever its queues hold: at
  the end the sound the device still holds is still to come, so the clock
  goes monotonic only on a device that has said it stopped (starved).
  gplay derives the trust as the pump's packet (13.3 ms), its pass up to
  a tick late (10 ms), the output's write (20 ms) and the period
  main reads ahead (16.7 ms), plus 20 ms: 80 ms at 60 Hz.
  The readout's `ear:` and `report ages:` lines say how often it held,
  how often the bound fired, how long the start's first report took, and
  how old reports grew, so the trust can be checked against a P5 run.
  Buffering also waits until the sink's
  delay has been read, since the start's hold bound is made from it. A
  stream generation the output did not start (a sink attached or
  detached) loses what the device held, and the sound carries on from
  its queue, the output dropping what the clock has passed (D2, as built
  in V.5.1); when the output itself lets go of sound still in the device
  (a long pause, another sound starting while paused), the player seeks
  to where its clock stands (the output's `rewind`).

**In the library (V.5.2, `os64/media_player.h`).** Everything above but
the window is libmedia's player now, which gplay and yonder share: the
decoding and picture threads, the queues, the clock, the pace, the state
and its moves, its sound a voice of the program's output
(`os64/media_output.h`, V.5.1). The caller (gplay's main, a page's
window thread) asks at each display frame for the picture due at that
blank, reads the facts when told to look, and does nothing else: **the
sound never waits on the caller's thread.** What that rule moved:

- The state moves where it changes (S2): buffering's end, a stalled
  sink and the end are decided under the player's lock by whichever
  thread made them true, and again in each of the caller's calls.
- A caller that stops asking for frames for 100 ms (a covered window, a
  box out of view, a page busy laying out) has the clock's overdue
  pictures retired by the picture thread, on a timed wait while playing
  (S1); a picture owed after a seek or the open lands unshown, and at the
  end the last picture leaves the queue once its time is over, so the end
  comes with nobody watching, and is kept for the next frame call.
  `/tests/gplaytest` steps 2, 7 (covered and muted) and 8 (covered, no
  sound) are the proof.
- The media is opened on the decoding thread, never the caller's (a
  probe may read the network); the player is OPENING until it has
  probed.
- The player frees itself: close returns at once, and `finished` says
  when the source will never be read again.
- When the output lets go of the player's sound still in the device (a
  long pause, another sound starting while paused), the decoding thread
  seeks to where the clock stands, so the sound is queued again.

**For a sound alone (V.5.4).** The player runs a page's `<audio>` too, and
what yonder's own decoder loop did moved into it or beside it:

- A sound alone starts no picture thread and makes no scaler: its
  program's threads are the caller's, the output's audio thread and the
  decoding thread (`/tests/playertest` step 1 counts them).
- Its voice WAITs while the device is refused (another program has the
  stream) whatever the caller asked, and its clock stays the ear, which
  stands still: the sound plays from where it was when the device comes
  back (step 3).
- **Loop** is the player's (`os64_media_player_loop`): at the end the
  decoding thread seeks the media to its start and queues on, each run
  after the last on one timeline, so the sound runs on with no seam and
  the clock never steps back; the position is folded into the length.
  Turned off, the last run queued ends it (step 2). A `<video>` loops the
  same way. Turned on too late for that (a picture queue already told its
  end, or the output already took the last frame from the sound queue), it
  plays on from the start after a gap, with no end. While one kind's run
  is over and the other's goes on, the first is treated as ended for that
  run: sound run dry is no buffering, pictures that stop are not late,
  and the next run's sound is heard from when the clock reaches it: the
  queue carries silence from the sound's end to the pictures' end, since
  the output plays queued sound back to back (`/tests/playertest` step 5,
  four clips: sound a fifth of a second, one second and 1.9 seconds
  beside two of pictures, and the other way round).
- The source has an **`idle`** hook (`os64/media.h`), called by the
  decoding thread at each wake while it waits with nothing to read: it is
  where yonder keeps a network transfer moving and lets a fetch go when
  nothing has played for ten seconds (step 4).
- It ends when its last frame is HEARD, not written (a starved ear may
  still have the device's delay to play), and its position at the end is
  its length (step 1). A length the probe could not say is known at the
  end (step 6), as the old decoder's was.
- While it plays it rings `look` every quarter second, its position
  having moved with nothing else to say so (a picture's caller asks at
  every frame); a page's `timeupdate` and its controls' time hang on it
  (step 2).
- It may wait on its caller's bell (the config's `bell`) and makes no
  picture bell, so a page's `<audio>` costs one handle, the session's,
  as the old decoder did: a page may hold dozens.
- A gain per player is the output's mix. Muted, a sound alone is a gain
  of 0, a silent voice still mixed, because with no ear its queue would
  never drain (a muted `<video>`'s voice goes, its clock monotonic).

**The thread starts, against a close (V.6.1).** Every thread the player,
the output and yonder's media host start, what it reads first, and what
keeps that alive:

| Thread | Started by | Reads first | Freed by, and when | Why its reads come first |
|---|---|---|---|---|
| decoding | `os64_media_player_create`, the player built | its config; calls `prepare` (yonder's `session_prepare`) | the player by itself (`finish`); yonder's session only after `finished`, the thread's last act | a close only sets `quit` and rings |
| picture | the decoding thread, once open | the player's lock and `quit` | `finish`, after joining it | the join |
| show (the player's plane) | `os64_media_player_plane` | the player's lock and its plane | the decoding thread joins it before `finished` | the join |
| audio (the output) | `os64_media_output_create`, the output built | the output's buffers, its lock, the voices | `destroy`, after joining it; a voice by its owner only once `gone` | the join; `gone` |
| loader (yonder) | `loader_start`, the job and pipe set | the session's job | the job after `loader_done`; the pipe has two holders | `loader_done` |
| plane helper (yonder) | `yonder_media_plane_ask`, the window and its ask set | the session's player, under its lock | the session after `plane_helper_done`; a close while it asks is the helper's to make as the ask returns (`plane_close_owed`) | `plane_helper_done`; the close owed |

A start that fails made no thread: the kernel reserves a thread's handle
before it makes the thread, so a refusal makes none (`/tests/handletest`).
Each start's failure is undone at once by the one who asked: no picture
means no player, a refused decoding thread frees the player, and yonder's
loader and plane helper give back what they were handed
(`tools/test_yonder_media_threads_host.sh`). None of this is the address-0
crash (DEBTS, Video).

gplay is the window, the letterbox, the keys, the title and the readout.

## 4. The clock

An element's time comes from the audio position today, and a file with no
sound is refused. Video needs a clock that does not depend on sound.

| The element | Its clock | Sound decoded? | Holds a mixer voice? |
|---|---|---|---|
| has sound, audible | the heard position (as today) | yes | yes |
| has sound, muted | the monotonic clock (`micros()`), anchored at play | **GAP** | no |
| has sound, volume 0, not muted | the heard position: a silent voice, still mixed | yes | yes |
| has no sound track | the monotonic clock | n/a | no |
| sound refused (`/dev/audio` busy) | as today: waits | | |

Moving between rows (mute, unmute) must not jump the time: the new clock
is anchored at the old one's reading.

**The clock as built** (`os64/media_clock.h`, a pure core;
`tools/test_media_cores_host.sh` and its mutants). It answers one
question, the media frame showing at wall time `t`, and the player asks
it for the blank its publish will be shown at. Its sources: HEARD (the
player reports "frame H reached the EAR at wall Th", the sink's delay
already taken off; the clock does no delay arithmetic) and MONOTONIC.
A reading never moves backward and never steps, but for a seek and the
bound's one step forward (below): it rises with `t`, an event leaves it
where it was at the event's moment, and where the two views disagree the DRIFT is worked off by running a
twentieth fast or slow (50 ms in a second) down to the last 10 ms, which
go at a 480th (4.8 s). The P5 set the second rate: the headphones'
reports scatter by up to a tick (each is stamped at the sink's pull,
which waits for kusb's pass), and at a twentieth the reading swung with
them enough to leave a hundred pictures a minute unshown at 1080p60,
against six muted; a model of the scatter gave 114 and 5, and 6 to 10
with the near rate. A reading taken ahead, for a blank or a conversion's reach past the
next event, is a forecast that event may revise down (a starve freezes
at its own moment); a picture taken on it is simply gone.

| State | Event | The reading | Next |
|---|---|---|---|
| paused | play, heard source | holds where it was | **starting** |
| paused | play, monotonic | runs at real time from where it was | running |
| any running | pause | frozen at its reading then | paused |
| any | seek to `m` | `m` exactly; generation + 1, reports forgotten | paused stays paused; else starting (heard) or running |
| **starting** | (the hold's bound passes, no advancing report) | runs at real time from where it held, so a silent device never freezes the picture | starting, late (counted at its end) |
| **starting** | advancing report, current generation | unchanged; the difference from the ear becomes drift, the bound applied (rows below) | following |
| starting, awaiting | report not advancing, or of sound heard before the wait began | unchanged (refused) | same |
| running | source → heard: a REJOIN (an unmute, the device come free, a place in a full mix) | unchanged, and keeps running: a picture already moving does not stop | **awaiting** |
| awaiting | advancing report, the ear behind the reading by more than the bound | unchanged, and keeps running; says how late, and the output lets that much of the voice's sound go (a flush when no other voice is unheard in the device, else a skip past what it holds), counted in the voice's rejoins | awaiting |
| awaiting | advancing report, the ear within the bound or ahead | unchanged at that moment; the difference becomes drift, with no bound applied and no step, worked off by the slew | following |
| **following** | (reading) | the ear's view (`H` + the wall time since `Th`) plus the drift, worked toward 0 | |
| following | (the last report older than its trust, still_us past `Th`) | holds where that left it, drift and all: the ear is taken as stopped; the state reads **still** (a device that stopped says so at once, and is starved) | following |
| following | advancing report, the reading within the bound of the new view | unchanged at that moment; drift recomputed against the new report | following |
| following | advancing report, the reading more than the bound AHEAD | holds until the ear is within the bound, then the slew (counted once a hold) | following |
| following | advancing report, the reading more than the bound BEHIND | steps forward to the bound behind (the pace drops what it passes; counted) | following |
| following | report not advancing (the sound ran dry, or was held) | frozen, drift and all: the sound is the master | **starved** |
| starved | advancing report | carries on from where it froze; the difference becomes drift, the bound applied | following |
| starved | source → monotonic | carries on from where it froze, at real time | running |
| any heard | source → monotonic (mute, sound refused or ended) | unchanged | running |
| paused | source → either | unchanged; takes effect at play | paused |
| any | report from an earlier generation | refused, counted | same |

**THE BOUND** (`OS64_MEDIA_CLOCK_BOUND_US`, 100 ms, about where lip sync
becomes visible): following, the reading is never more than the bound
from the ear's view at a report, whatever the sound does. The slew
bounds how fast drift is corrected; this bounds how much there can be.
The P5's round 2 is why: its A2DP pump slipped 211 times in a burst, most
gaps under the old 200 ms still-ear rule, so the clock ran through each
and slewed back at 50 ms a second, and they came faster than that: a
maximised run's picture ended 9 s ahead of its sound. Fable's ruling:
hold a still ear sooner (THE TRUST, `os64_media_clock_still`, the
player's own arithmetic, `OS64_MEDIA_CLOCK_STILL_US` = 80 ms by
default), and bound the error. Between reports a gap can still carry the
reading the trust past where the ear actually stopped, so inside a hold
it is ahead by at most the bound plus the trust, shrinking at real time.
`tools/test_media_cores_host.c`'s storm (a 150 ms gap every 3 s for a
minute, then every second for a minute, reports scattered as the pump's
are): never more than 124 ms ahead of the true ear, the picture's end
within a millisecond of the sound's, every gap held through; the bound
fired 68 times, in the once-a-second minute, where each gap leaves 80 ms
and the slew takes 50 a second. **In a dense storm the bound is the
mechanism, not a guard:** with gaps closer than about 1.6 s it fires at
nearly every one, so a nonzero `held ahead` count is the clock doing its
job, not a fault. Below that density it does not fire.

**The hold's bound is the player's** (`os64_media_clock_hold`): the
larger of a sink's start latency (two seconds) and the sink's delay plus
150 ms. It runs from the start and again from the moment the device first
takes the start's sound (`os64_media_clock_device_took`, once a write
to the device has accepted it), so it measures the sink and not the
player. The first
bound was a quarter second, and on the P5 the headphones were first heard
about a second after a start (restarting their stream). The picture ran
on unheard for 0.7 s and was then held back as long while the sound
caught up: a frozen picture a second into every fed video. A healthy start
ends its hold at its first report, so the bound decides only how long a
device that never makes a sound heard freezes the picture. Other browsers
hold time still until the sound starts, the same way.

**A starved hold lasts as long as the clock is told**: a fresh advancing
report or the monotonic source ends it, and the PLAYER owns the rule
that it does not last for ever (V4 answers it). Inside, a media time is
counted in 2500ths of a frame, so a microsecond is exactly 120 units and
the slew exactly 6: a reading's rise over any microsecond is 114 to 126
units, never less, where whole frames could round it back by one. The
playback rate is one, in one place (`media_clock.c`'s `run`; DEBTS).

**GAP (muted sound).** Decoding sound nobody hears is cheap, and keeps
unmute instant; not decoding it is what the booked debt asks for. Lean:
decode it but hold no voice, and measure.

**The headphones' delay comes due here.** Pictures follow `heard`, which
rests on the sink's reported delay (150 ms from the P5's pair, never
measured: DEBTS). The first player is where it is measured.

## 5. From a decoded picture to the page

1. Layout gives the video box a content size in device pixels. The page
   tells the session that size and the `object-fit` rectangle inside it.
2. The picture thread converts each decoded picture straight to XRGB at
   that size (the window canvas's XRGB8888 is libswscale's `bgra` in
   memory, its X byte written 0xFF; `bgr0` is the same bytes with that
   byte undefined).
3. When a ready frame comes due, the main loop marks the box's visible
   part dirty, as a GIF's frame does today. No layout.
4. The paint copies that frame's rows into the window canvas, clipped.
   Whatever lies over the video (its controls, the page's own overlay) is
   painted after it by the ordinary walk of the dirty part.

**The plain path and the general path.** Step 4's row copy applies when
the box is drawn plainly. A video under a transform, an opacity, a rounded
clip or a filter is drawn by the existing picture path from the same
frame (per-pixel, slower, correct). Same for the moment between a resize
and the first frame at the new size.

**As built (V.5.3 to V.6.1).** Every media element's session is
libmedia's player (`apps/yonder/media.c`), made by the window as the
session opens and driven by it. Its decoding thread makes the bytes ready
first, as the player's `prepare` (`session_prepare`: the file opened, or
the fetch begun and its head waited for), then reads them through
`store_read` and `store_seek` and lets an idle fetch go through
`store_idle`. A `<video>`'s asks for the picture too. (Until V.6.1 an
opener thread did the first step and made the player, and each one's
ended stack stayed with yonder until it exited.)
`apps/yonder/yonder.c`'s videos section is the rest:

1. `videos_turn` reads each shown video's facts after the media turn: the
   picture's size once known sets the box's natural size
   (`replaced_size`) and lays the page out once; whether it plays.
2. `videos_next` makes a video that plays (or whose facts moved while
   paused) and can be seen a customer of the frame planner;
   `videos_tick`, in each open frame, asks the player for the picture at
   the answer's blank plus one period and marks the box's visible part
   when it changed (only the part its copy writes, when the video is a
   cover and no backdrop reader is near: below, V.7.1), leaving the kept
   drawings' stamp alone (no group holding a video is kept).
3. The paint reaches the box through the painter's retained-pixels verb
   (`paint.h` `canvas`, which names both), and `pane_video` draws the
   latest picture fitted by `yonder_object_rect` (object-fit and
   object-position, as an image's), the rest of the box the element's
   own background, nothing before the first picture. The fitted size is
   told to the player there, where it is known; until a paint tells one,
   the player converts at the picture's own size (held to 1920 a side),
   so a video never painted (below the fold, hidden, not in the document,
   past the registry's 32) still has pictures to be ready with, plays and
   ends.
4. **The test that picks the path:** the pane draws straight to the
   window (one target, not a group's sheets: no opacity, transform,
   filter, mask or blend above the box) and the picture was converted at
   the fitted size: the rows are copied (`video_plain`). Otherwise it is
   drawn as a picture is, scaled (`video_general`). yonder's reading
   prints both, with the frames asked and the new pictures. A
   border-radius does not take a video off the plain path: yonder does
   not round a replaced box's content.
5. **Not seen** (the window covered, the box hidden or scrolled away, a
   page not shown): no frame is asked, so the player retires what the
   clock passes and the sound plays on (its S1). The pictures are still
   converted (V7's saving, DEBTS).

**What is not shown is not converted.** Covered window, scrolled out of
view, a page that is not the shown one: the picture thread parks. **GAP:**
whether the decoder also stops decoding pictures then (it must resume at a
keyframe, so the picture returns late) or keeps going (a steady cost for
nothing seen). Lean: keep decoding in this arc, book the saving.

**The late policy as built** (`os64/media_pace.h`, a pure core beside
the clock, reading `os64/media_pictures.h`'s queues: bounded by count,
in the order pushed, a generation per seek so a picture made before a
seek is refused after it, and an end; same suite and mutants). Three
answers:

- **At each paint**: with `C` the clock's reading for the paint's blank,
  SHOW the latest ready picture due (`at <= C`) and DROP every ready one
  before it, unshown and counted: a late picture is never shown late.
  Nothing due: the screen keeps what it has. Nothing ready and the shown
  picture past its end (its duration, else a period): STARVED, counted.
- **Before each conversion**: SKIP the front decoded picture, counted,
  when the one after it is due at the blank this conversion could reach,
  which is the first blank at or after now plus the last conversion's
  cost, read on the clock. The successor decides, not the duration, which
  a file may not state; with no successor decoded it is converted.
- **The producers' state**, judged once a paint from the decoder's LEAD
  (the newest decoded picture's time minus `C`), against the decoded
  queue's DEPTH in periods:

| State | Condition | Action on entry | Next |
|---|---|---|---|
| on time | lead below 3/8 of the depth, for 125 ms | leave out the pictures nothing depends on (skip UNUSED) | decoding late |
| decoding late | lead 3/4 of the depth or more, for 1 s | decode every picture (skip NONE) | on time |
| on time, decoding late | lead more than 30 periods behind, or the sound queue under the player's floor (its door armed), at once | a resync asked: drop to the next keyframe, the sound running on | far behind |
| far behind | the first picture after the resync is decoded | (UNUSED stays) | decoding late |
| any | a seek, or a new media | skip NONE; a resync not yet taken withdrawn; the counters kept | on time |

The gap between the doors and the out door's long hold keep a burst of
cheap pictures after a keyframe from flapping it. Every hold is WALL
time, so it means the same at 60 Hz and 144, and a covered window, which
paints nothing, holds nothing. **No verdict without something to
judge:** the lead also falls to nothing at the end of the media, while
buffering after a seek, and while paused, so the player says `judging`
false then, no door moves, no hold runs, and no paint counts as starved.
The sound's floor is the twin of the 30 periods because the sound is
what is protected; the player passes 0 when there is none to protect.
Its door fires once and re-arms only when the sound has been back at
its floor: a shortfall a resync did not cure is not the picture
decoder's, and another would only cost the pictures again. A resync is
ASKED by the pace and TAKEN by the decoding thread under the player's
lock, so a seek between the two withdraws it.
**What a resync costs:** the screen holds its last picture until the next
keyframe, commonly two to five seconds away on the web. That is the
design, not a defect, and `far_behind_us` with the entries counted says
how often V4 sees it. The constants (3/8, 3/4, 125 ms, 1 s, 30 periods)
are to tune on the P5.

### The paint beneath the picture (V.7.1)

Reviewed by Fable (2026-11-21): accepted with the changes folded in
below — the walk's own door for what is skipped, the rule stated in the
order draws are emitted and checked there, R split rather than refused,
the side effects listed, where the time goes, and a checking mode.

**Measured** (the P5, 2026-11-21, a video page played in a maximized
window, the record's `paint effects` with what is drawn after the video
counted apart). 157 of a minute's 183 paints were the video's box alone,
1780x1002, at about 265 ms each: about 3 frames a second. In a paint,
everything costly is drawn BEFORE the video, beneath it: two canvases
the size of the box drawn scaled (the page's glow, about 112 ms), a
blurred layer the size of the box (64 ms), a blurred layer the player's
size and the warp it is drawn through (about 77 ms), and fills (about
1 ms). The walk itself is cheap: 132 boxes a paint. After the video, its
controls' small blurs, masks and fills: about 0.2 ms. The frame's own
copy: about 0.9 ms. A quarter-size window plays at 10 frames a second,
so the cost goes with the pixels.

**Predicted:** a paint the video covers costs the copy, what is drawn
over it and the walk, about 2 to 3 ms in place of about 265; the
maximized frame rate is then bounded by the video's own (30) and the
page's scripts. The P5 run is judged against at least 20 frames a
second, maximized, and at a quarter.

**The rule, stated in the order draws are emitted.** For a paint of
rectangle R and a cover (below), no draw is emitted until the cover's
own: everything the walk would have emitted before it is culled as a
box or a group wholly outside R is culled, and the walk goes on as now
from the cover's draw. A group HOLDS the cover exactly when the cover's
draw is emitted between its open and its close; such a group opens and
closes as now, every other group before the cover is culled whole.
Everything emitted before the cover is laid under it, so inside the
pixels the cover writes, **R's pixels come out the same either way**:
the invariant the tests and the checking mode hold.

**The cover** is a video and the set of device pixels the paint's own
plain copy writes in this paint — computed by the function that copy
uses, not reckoned beside it, rounded inward (a pixel the copy blends or
does not write is not covered). A video is a cover for this paint when:

1. **The frame in hand is drawn plain.** The frame this paint will copy
   is converted at the fitted size (a resize in flight, drawn through
   the general path, is not; nor is a poster, nor no picture at this
   blank), and the walk opens no group around the video's draw (no
   opacity below 1, transform, filter, backdrop filter, mask or blend on
   the box or an ancestor: the plain path's test, step 4 as built, (4)),
   and no `clip-path` or `clip: rect()` cuts it, where yonder draws them.
2. **Opaque.** A frame is XRGB, every pixel opaque.
3. **Painted at all.** The box is visible and not `unpainted`.

The covered pixels are the copy's rectangle met with the box's clip
(`flow_box_doc_clip`), which is the clip the painter draws it in
(`box_painter`): a rectangle. yonder draws neither an ancestor's rounded
clip (overflow with a border-radius, which players often are) nor
`clip-path`, so today a rounded player's picture is drawn square and its
corners are covered; the day either is drawn, each cut corner comes out
of the cover and is split off, and the rounded-ancestor fixture, painted
both ways, is what says so. A letterboxed picture's bars are the box's
background, not the copy's.

**R split, not refused.** Where R is more than the covered part, the
covered part is painted by the rule and the rest of R, four rectangles at
most (above and below the covered part across R's width, then left and
right of it in its rows: the bars, the edge past the picture), by the
ordinary walk. And a new frame changes only the pixels the copy writes,
so a frame marks the picture's shown part, not the box's.

**Except where a backdrop reader may read.** A box that reads the
window's pixels beneath it — a backdrop filter, a blend other than
normal — reads past its own pixels by its reach, so a split can hand it
pixels another piece has not painted yet, or has painted with it once
already; and one beside the picture reads frame pixels a mark of the
picture alone would leave old. So R is not split, and a frame marks its
box's part, wherever such a reader's box, grown by the farthest a filter
reaches (three times FLOW_FILTER_BLUR_MAX), meets R or the box's part
(`backdrop_read_meets`; the cold read's finding, 2026-11-21). An R the
cover fills is unaffected: a reader inside it reads what the covered
paint drew and, outside it, what is on the window, as any paint of a
part reads.

**The door: libflow's walk.** `flow_visit_groups` walks the tree's
layers, the parts of Appendix E's paint order (each stacking context's
self, body, members, outlines, a group's open and close) in emission
order, culling each against the view. It is told the cover box and
finds the part that paints it, of the cover's nearest stacked ancestor or
itself: its WHOLE, or, where members of negative z-index split it, its
SELF for the box itself and its BODY for a box inside. Every part before
that one is culled as a part outside the view is; a group's open and
close are kept exactly when they span it; within that part, no box is
handed over until the cover is. A box or group culled this way is handed
to the painter not at all, as one outside R is not, so the painter has
no second kind of half-open group: its kept drawings (made, used,
spoiled) and the walk's `inside` answers are those of a paint that never
met them. (A group kept around the cover is opened with its whole
bounds, the culled parts' included, which changes nothing it lays.)
Each piece of a split R, and the covered part, is a paint of its own
with the window's clip narrowed to its rectangle (`paint_part`): a
filtered layer is grown past its view by the filter's reach and laid
through that clip, and must not be laid over a part another of the
split's paints has drawn (Codex, #698).

**The layers' budget decides alike.** A paint charges each layer it takes
and each backdrop filter against a budget of YONDER_FILTER_AREA_VIEWS
whole views, and past it draws the rest plain; a paint culled beneath a
cover charges nothing for what it culled, and each piece of a split has
a budget of its own, so either could take a layer the ordinary paint of R
would draw plain, over the picture or beside it (Codex, #698). So the
cover is used only when `flow_layer_area_bound` — at least what any paint
of R or a part of it can charge (each layer's bounds met with R, in its
own pixels through a matrix; each backdrop filter's part) — fits the
budget: then no paint of R refuses a layer, and every one decides them
as the ordinary paint does. The sheets the painter asks for are held the
same way: a group drawn through a matrix is laid through a sheet of at
most SHEET_SIDE a side and SHEET_PIXELS in all, a layer through one of
FILTER_SHEET_SIDE and FILTER_SHEET_PIXELS, and past those the ordinary
paint draws the group upright or plain, where a piece, asking for less,
would be given one (Codex, #698 round 3). `flow_sheets_fit` asks whether
every sheet a paint of R could ask for fits; a group's sheet through its
matrix is the painter's (its bounds met with the view taken back through
the matrix, a pixel wider), not everything the walk takes in, whose
upright place is for a face that refuses the sheet (WHOLE_REPAINTS.md,
what W0 found). Both bounds are worked
through the views libflow's walk keeps, which hold the painter's at
every depth: a layer grows the view inside it by what its filter
spreads, so a transformed group under a blurred one asks for a sheet
taken from the grown view, not from R (Codex, #698 round 4). Every view
only grows with R, so a paint of a part asks for no more, and when R
fits all accept and charge alike. R past either is painted the ordinary
way, counted in the record. yonder asks both in one walk
(`flow_paint_asks`), which also names the first limit passed and the box
that passed it, for the record's `not covered` line (WHOLE_REPAINTS.md W0).
`flow_paint_path` names the groups that hold a box (outermost first),
which rule 1 reads (none may lay a layer) and the checking mode tests.

**What painting a box does besides drawing**, each skipped for a box the
walk culls exactly as for a box outside R, because neither is handed to
the painter: a picture's verb draws an SVG and may say it failed; a
video's draw tells its player the fitted size; a box that changes
between paints spoils its group's kept drawing; a canvas's draw
acknowledges its damage (`os64_dom_canvas_painted`). That last needs a
decision, since the page's glow is a canvas redrawn every frame, wholly
under the video, and a canvas inside a group marks the whole view when
it changes: left unacknowledged, its damage would mark the view again at
every turn, video paused or not. **Ruled here:** after a covered paint,
every canvas marked for it that the paint did not draw is looked up and
acknowledged (`yonder_scripts_canvas_bitmap`, which applies a pending
reset, then `yonder_scripts_canvas_painted`, no script between, as
libdom's contract asks). The paint covered every mark (R is the dirty
part's bounds), so a canvas it did not draw cannot be seen there; its
bitmap is current, and whatever later uncovers it (the video moved,
resized, ended) repaints that part from the bitmap. A canvas the paint
drew is the canvas verb's to acknowledge, or, its draw not consumed, to
leave pending, as without a cover.

**What it is not.** It is not occlusion culling in general (an opaque
image, an opaque background over the page): that wants "is this box
opaque over this rectangle", a table of its own, later if a measurement
asks. Fable agreed (2026-11-21).

**The checking mode** (`--paint-check N`, diagnostics only, as the
cascade and geometry checks are). Every Nth covered paint's pixels are
kept, the window's pixels from before it put back, and the part painted
again the ordinary way, which stays on the window; the two are compared
to the pixel. The ordinary paint counts the groups open at the cover's
draw, which must be what `flow_paint_path` predicted: none, for a cover.
A difference logs the box, R, the first differing pixel and the count
found; the record says how many were compared, how many differed, and
how many could not be compared (no memory, the part off the window's
surface). The ordinary paint is a whole paint's cost, so a run with the
check plays slower, in a beat. Chris plays videos with it on before the
rule is trusted.

**The proof, as built** (tools/test_yonder_cover.inc,
tools/test_libflow_cover.inc, tools/test_cover_mutants.py). On the host
each case's covered paints are checked to the pixel against the ordinary
paint (the checking mode on every one), and where the cover is taken the
window is painted whole with covers and without and every pixel held the
same, the pieces about the covered part included: the measured page's
shape (a video over a scaled, blurred glow), with a caption, a blend and
a backdrop filter over the picture (R the picture: covered; R a pixel
past it: not split, for the readers); the same with no reader (a pixel
past it: one piece; the whole window: four); a frame not at the fitted
size (no cover); a video inside an opacity (no cover); an absolutely
positioned video painted inside an ancestor's group (no cover: the
emission rule, not ancestry); a transparent letterboxed picture (two
pieces, the bars painted the ordinary way, and a frame marking only its
band); a negative z-index beneath and a positive one over; a scroller
cutting the picture; 150% with a fractional edge; a canvas beneath the
picture acknowledged by the covered paint; and a backdrop filter across
a letterboxed band's edge (not split, and a frame marking the box).
libflow's own test takes every box of three pages as the cover in turn:
the walk hands over exactly the ordinary walk's events from the cover on,
preceded only by the opens of the groups open there, which
flow_paint_path names. Mutants break the walk's culling, the gate, the
SELF part, each condition of a cover, the split, the backdrop rule's two
halves and the canvas acknowledgment. Not built: a rounded ancestor (yonder
draws no rounded clip, above), a transform or filter around the video
beside the opacity (the same group test), two videos over one another.
On the P5: `paint effects` and `--video-rate` before and after,
maximized and at a quarter.

**The record.** The `paint` line counts the paints that began at a
video, the pieces split off, those painted again, and those not split for
a backdrop reader, so a run says whether the rule took. `--cover=off`
paints every paint the ordinary way, to compare.

**Order.** Its own PR. N3 (the parts machinery's damage) rebases on it:
a progress bar's tick over a playing video is then both at once, R the
bar's rectangle, covered by the video, and the paint the video's rows
and the bar.

## 6. Queues and memory

| Queue | Holds | Depth (first guess) | At 1080p | At 1440p |
|---|---|---|---|---|
| decoded pictures (YUV 4:2:0) | decoder's output | 8 | 25 MiB | 44 MiB |
| ready frames (XRGB at the box's size) | picture thread's output | 3 | up to 44 MiB when filling a 1440p screen | same |

Eight decoded pictures cover a 42 ms worst frame at 60 fps with room. The
ready queue is kept short because its frames are the large ones.

**GAP (how many at once).** A page may hold many videos. Other browsers
play every visible one. A budget is needed (pictures decode only for
visible videos; a ceiling on total queue memory, beyond which a video
shows its poster or last frame), with numbers from the P5.

## 7. The path to the glass (the part that is the kernel's)

What a frame costs after yonder has it, from the code as it stands:

- **Four copies of the frame's pixels**: ready frame to window canvas
  (yonder), canvas to the compositor's copy (publish), that to the back
  buffer (the compositor's pass), the back buffer to the framebuffer. At
  2560x1440 that is 14.7 MB each time.
- **Publish holds `kGuiLock` with interrupts off for its whole copy.**
  Measured at 0.3 ms for a 1080p paint on the P5; a full-screen video
  takes that lock sixty times a second.
- **A publish does not wake the compositor.** Its damage waits for the
  next interrupt, in practice the 10 ms tick. A 16.7 ms frame cadence on a
  10 ms grid shows frames for 10 and 20 ms by turns: visible judder. This
  is booked (DEBTS: "no wake of its own").
- **There is no vertical sync and no report of when a frame was shown.**
  Tearing is possible, and a player cannot pace itself to the display.

**Measured on the P5** (`/tests/glassbench`, 2560x1440;
`~/os64-opus-kit/GLASS_MEASURE_REPORT.md`):

- one full-screen frame costs about 6 ms of CPU end to end, of a 16.7 ms
  budget, across three threads;
- a published frame waits 5 to 7 ms on average and up to 16, on the
  10 ms tick; a program's own sleep is on the same tick;
- `kGuiLock` is held with interrupts off for about 3 ms of every
  full-screen frame;
- **every moving edge tears, at every window size.**

**What this arc asks of the kernel is FRAME_CLOCK.md**: the compositor
paced by the display (the P5's graphics chip can be read for the line the
display is on), which cures the tearing and the 10 ms grid and gives a
player a "next frame" to wait for. This arc's players pace by that frame.

**GAP (one copy fewer).** Publishing into the back buffer when the window
is unobscured, or handing the compositor the canvas, would save about
1.4 ms a frame and as much interrupts-off lock time. GRAPHICS.md rejected
page flipping once, for reasons to re-read. To be weighed after the frame
clock, with sound playing: whether a fifth of every second with
interrupts off is heard.

## 8. The element

- `videoWidth`, `videoHeight` once metadata is known; the box takes the
  picture's ratio then (one layout), unless the page fixed it.
- `poster`: fetched as an image, shown until the first frame is. **As
  built (V.6.2):** HTML's show poster flag is libdom's (`show_poster` in
  the element's view), set at the element's birth and at each load,
  cleared by a play, autoplay's start or a seek, and never brought back by
  a pause. While it is set and the poster has arrived, the box shows the
  poster, even with a first picture ready; after it the picture, and the
  poster still until there is one, so an autoplay shows no gap. `ended`
  holds the last picture. The poster is drawn as a picture is
  (`glass_picture`, the element's object-fit and object-position, the
  general path). The box's natural size is the video's once known, else
  the poster's once it has arrived, else 300x150; a poster's arrival lays
  the page out once, unless the page fixed the box's size. yonder keeps a
  poster slot per element (`poster_seen`, read by layout and paint, which
  never touch the picture table) and asks for a new address's picture in
  the media turn (`posters_turn`), so a poster set or changed by script is
  fetched as any picture: it is one of the page's pictures in the record
  and in its picture memory. The request is `no-cors` whatever the video's
  `crossorigin` says, as HTML has it and Firefox 161 does; the Chrome
  agent's follows the word, as Chrome 159's does (`poster_cors` in the
  preset, DIVERGENCES). A replaced poster's old picture stays in the
  page's picture table, as an `<img>`'s replaced source does (DEBTS).
  `/tests/pages/video-poster.html`; the flag's cases are
  `tools/test_dom_media.inc`'s poster cases.
- Readiness counts pictures as well as sound: `loadeddata` means a first
  frame exists.
- `canPlayType`: `video/mp4` and `avc1` codecs answer for what is built.
- `<video controls>`: the existing player, along the bottom, over the
  picture. **As built (V.6.3):** its strip is a dark translucent band with
  light ink (the time on a small dark pill, since a text run paints its
  own paper), and no bar for a length not known or with no end. Whether
  it is drawn is `apps/yonder/strip.c` (pure, `tools/test_strip_host.sh`
  beside a model, `tools/test_strip_mutants.py`): PINNED while the element
  is paused or ended (an autoplay, asked to play, is not pinned before it
  begins; a new `src` starts that over), the pointer is over the strip,
  the strip has the keyboard's focus (one that arrived without a press,
  by Tab; a press focuses it too, and does not pin it) or a drag is under
  way; TIMED for 3 s after the last move over the box, the deadline held
  while the player buffers; HIDDEN when the deadline passes or the pointer
  leaves the box, drawn not at all and taking no clicks, only its
  rectangle repainted. A real pointer move, a click on the picture and a
  key the strip handles are moves; a scroll's re-hit is not, and the
  pointer leaving the window is leaving the box. A strip its rules hide
  stays in the keyboard's order, seen nowhere (an empty clip: it paints
  nothing and takes no pointer), so Tab reaches it and the keyboard's
  focus pins it shown, and one that hides while focused keeps the focus,
  a key it handles bringing it back. A click on the picture plays or pauses after the
  page's listeners, unless one prevented it (both pointer paths:
  `inputs_run`'s and `pointer_default`'s); one on a drawn strip is the
  strip's own. The buffering mark, a dark square with three
  dots in the box's middle, shows after half a second of the view's
  `waiting` (DEBTS: a video stalled on its bytes did not raise it in
  QEMU). One deadline for the loop, armed only while a strip is TIMED with
  the pointer in its box or a mark is pending. `/tests/pages/video-strip.html`.
- A link straight to a video file opens a page showing it
  (`WAY_BODY_MEDIA`'s video twin).
- **A file whose index is at the END** (common for MP4s not prepared for
  the web). **As built (V.6.1):** the window refuses a far seek while a
  media opens (the MP3 reader probes the end for tags and carries on),
  except for an ISO BMFF file (`ftyp` at byte 4), whose reader seeks to
  its `moov`. With ranges the open costs three requests: the file from 0,
  a `Range` for the tail, and the front again (`tools/pages/tail-index.mp4`,
  555 KB: 9,391 bytes of tail). Without ranges the file arrives whole
  before it opens, the element waiting at `loadstart` and `progress`. A
  file whose index lies past the bytes yonder keeps (`KEPT_MAX`, DEBTS)
  fails to open, and the record's `media` line says the seek back it was
  refused. `video-tail.html` and `video-tail-whole.html` are the pages
  (`tools/pages_serve.py`, with and without `--no-ranges`).
- **The length reaches the element when it is learned (V.6.1).** yonder
  passes on any change of the player's length after the probe, and libdom
  fires `durationchange` for it either way. The player's end fills in a
  length the probe could not say, and corrects a stated one for a sound
  alone (`/tests/playertest` steps 6 and 8). The record's reading (`d`)
  prints, per media session, the source, the length and when it was set,
  whether a `look` followed, the duration told and when libdom read it,
  and each video's line the element's own duration: the trail for a
  length that goes missing on its way to the page.

**As built (V.5.3).** The element's table is VIDEO_V5_DESIGN.md § 3,
with Fable's answers, in libdom (`media.c`, `video.c`) over the host's
facts, which gained the picture (`picture`, `width`, `height`) and
`running`:

- `resize` is queued between `durationchange` and `loadedmetadata`, and
  again whenever the size changes; `videoWidth` and `videoHeight` are 0
  until metadata and again at a new load.
- `timeupdate` follows the clock while it runs, sounding or not.
- The host reports readyState from the player: its queues' readiness
  while paused; at least FUTURE while it plays (queues that drain and
  refill as it plays are no wait), and ENOUGH held once reached until it
  buffers; a buffering player is CURRENT, which is libdom's `waiting`. A
  seek leaves readyState as it was until it lands.
- `loop` is the player's (§ 3, for a sound alone): it runs on from its
  start without a seam, with no `ended` and no seek events.
- Muted is told to the host apart from the gain: the voice goes and the
  clock is monotonic; a volume of 0 unmuted is a silent voice.
- The device refused: a `<video>`'s player plays on, unheard, and retries.
- `/tests/pages/video.html`, `video-events.html` (the table's events in
  order, by a script), `video-fit.html`, `video-two.html`,
  `video-overlay.html` and `video-silent.html` are the pages.

## 9. Full screen (this arc's last slice, V8)

There is no full-screen window in os64: no client call to drop the
decorations or cover the screen after creation, and no `requestFullscreen`
in libdom. It needs a small window-manager call plus the DOM's Fullscreen
API. Ruled into THIS arc, as its last slice (Rulings 4): a video player
without it is not one, and 2560x1440 full screen is the worst case
everything above was sized for.

**As built (V8 slice 1): the window manager's call, and gplay.** The
design state with Chris's four rulings (2026-11-26) is kept in the kit;
what it decided, in the code's own words:

- `os64_gui_window_set_full_screen` (syscall 78, os64/gui.h) and
  Ctrl+Alt+F are one verb (`wm_set_full_screen`). Entering asks that the
  window or its popup has focus and the glass is the desktop's, so a
  program in the background cannot take the screen; leaving always
  succeeds and returns the window exactly where it was.
- Full screen is a layer over the window's state
  (`GUI_WINDOW_FULL_SCREEN`, window.h): no chrome, the screen's size,
  `MAXIMIZED` kept beneath, the geometry verbs declined. It ranks above
  every band while it or its popup has focus; another program taking
  focus drops it beneath that program's window, still full screen, and
  focus coming back raises it again (Chris: "it stays!").
- The canvas was reserved at the screen's size, so entering allocates
  nothing; the claim walk and the cover sweep already compose nothing
  beneath it and stop the clocks of what it covers.
- Across each edge the window shows black and none of its planes until
  its next publish, so the old picture never shows at the new size.
- gplay: `f` and a double-click toggle, Escape leaves full screen before
  it quits, `--full-screen` starts there. Its readout and exit lines say
  what converting costs (sizes, the scaler's way, average and worst) and
  how much the converted frames hold, which libmedia gives back when a
  picture is made less than two thirds as large (`frame_fit`).
- `/tests/fullscreentest` is the contract (`--chord` and `--vt` take a
  person's keys); `/sys/gui`'s `full screen:` line counts the edges.

**As built (V8 slice 2): the web's Fullscreen API, and yonder obeying it.**

- **libdom** (`fullscreen.c`, `dom/fullscreen.h`):
  - `requestFullscreen` and `exitFullscreen` with their promises;
  - `fullscreenElement`, `fullscreenEnabled` and `fullscreen`;
  - `onfullscreenchange` and `onfullscreenerror`;
  - the webkit names Chrome and Safari still answer to (a quarter of the
    pages that ask do so only by them).
- **One element a document.** A request for another element replaces the
  first; there is no stack.
- **How a request is decided.** It needs the person's transient activation
  (five seconds, used up by the request), which the host's provider keeps.
  The host's answers queue the events, fired one a call by the view step.
- **Removing the element** asks the host to bring the window back.
- **A frame's document** has no provider and is not allowed.
- **`:fullscreen`** (and `:-webkit-full-screen`) matches libhtml's element
  state bit. libflow applies the standard's user-agent rules after the
  page's sheets.
- **yonder** answers at the loop's next turn:
  - It puts its window over the screen, unless the person already did with
    Ctrl+Alt+F; it leaves only what it entered.
  - It hides its rows.
  - It paints the black backdrop and then the element alone, in every paint
    of the page, plane paints included (`paint.h`'s top layer).
  - The pointer reaches only the element (`flow_hit_within`), and a form
    control or player widget outside it is hidden
    (`flow_box_covered_within`).
  - The root element full screen has no top layer: the page is shown, hit
    and scrolled whole, as in other browsers.
  - It holds the element while it names it, and lets go when the page goes
    (the window coming back) or when the page's scripts are retired under
    it, whose drain clears the element's state.
  - A request while yonder's question bar is up is refused.
- **Leaving.** Escape leaves full screen, and so does everything that needs
  a hidden row or asks the person something. The window manager's chord
  ends the element's full screen. `/tests/pages/fullscreen*.html` are the
  pages to try.

**As built (V8 slice 3): the controls' full-screen button and the
double-click.**
- **The button** is at the right end of a `<video controls>`' strip, shown
  only while the element may go full screen (`os64_dom_fullscreen_allowed`:
  a provider for its document, so never in a frame's, and the element in
  it), drawn as four corners out, or in while it is the fullscreen element.
  As the strip narrows it goes after the speaker; the play button stays.
- **Pressing it** asks through the host's own entry,
  `os64_dom_fullscreen_request`: the request steps with no transient
  activation (the press was the person's, to yonder's control) and no
  promise, every other check made and every refusal a `fullscreenerror` at
  the element. Pressed while its element is full screen, it leaves, as
  Escape does. The page hears `fullscreenchange` as for its own request.
- **The keyboard** reaches it by Tab: the controls are one widget with two
  stops, the strip's and then the button's (Shift+Tab arrives on the
  button), and Space or Enter on the button toggles. There is no key of its own (Chris: a key would take a page's).
- **A double-click on the picture** (two clicks on it made within 500 ms,
  timed by their events' ticks, with no click on a strip or another
  video's picture between) toggles
  too; its two clicks have played and paused, so the element ends as it
  was. yonder fires no `dblclick`, so a page keeps the gesture by
  preventing the second click.
- **Idle-hide** in full screen is V.6.3's strip as it was: the element's
  box is the screen, and the strip its bottom band.

## 10. Slices (a first cut, to be argued)

| | Slice | Proves |
|---|---|---|
| V0 | libav: H.264 + assembly, `/tests/avbench`; `os64_malloc_aligned` beneath it | the P5 point (measured) |
| V1 | the glass fixture and its measurement (done) | § 7's numbers |
| V2 | the frame clock (FRAME_CLOCK.md, its own slices) | no tearing, even pacing, a frame to wait for |
| V3 | libswscale in libav; libmedia's picture side; the pure cores | pictures and times, host-tested |
| V4 | **a standalone player** (`play`'s sibling: a window, a file, picture and sound in step) | the whole pipeline on the P5, before any page code |
| V5 | yonder: the picture in the box, the clock, silent files, `videoWidth` | a video on a page |
| V6 | poster, controls over the picture, the video page, index-at-end | the ordinary web |
| V7 | visibility, the budget for many videos, the muted-clip debt | what it costs |
| V8 | full screen | |

V4 is the lean worth arguing: a player outside the browser lets sync,
pacing and the glass be judged with nothing else in the way, and gives
os64 a video player in its own right.

`VIDEO_TRACKER.csv` beside this file is the state of each slice and of
the GAPs, as questions (`tools/tracker.sh video` renders it). Its ids put
a dot in the slice names (`V.3` is V3), as the tracker format asks.

## Rulings (Chris)

1. **Scope:** files with H.264 first, streams a later arc (2026-11-16).
2. **FFmpeg's scaler** (libswscale) in libav, rather than one of our own
   (2026-11-17).
3. **A standalone player before the browser work**, V4 (2026-11-17).
4. **Full screen in this arc**, as its last slice (2026-11-17).

Still open: the GAPs marked above (muted sound, pictures while out of
view, the budget for many videos, one copy fewer).

## For Chris to know

- **H.264 and patents.** FFmpeg's decoder is LGPL code and freely
   usable; the format itself is covered by patents in some countries,
   many now expired. For a personal operating system I see no obstacle,
   but it is yours to know about.
