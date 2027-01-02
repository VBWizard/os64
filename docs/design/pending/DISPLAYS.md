# Two displays

*Design, 2027-01-02, Fable. For Chris and Quinn. NOT ratified: § 13 lists
what needs a ruling. Nothing here is built, and nothing writes to the
graphics chip until this is accepted.*

*Evidence, all in `~/os64-opus-kit/display/`: `DISPLAY_SURVEY.md` (what Linux
does, with file and line for every claim), `DISPLAY_PROBE_REPORT.md`, and the
P5's own answers in `p5_probe2_0101_both_cables.txt` and
`p5_v3_displayprobe*.txt`. "The P5 reads" below means a value from those
files. "Inference" marks my reasoning where neither the P5 nor Linux's source
says it.*

## 1. What is asked

Chris wants the P5 to drive two screens as one desktop: the Vizio TV beside
the AOC monitor, a window dragged from one to the other. It is a step toward
os64 as his daily machine. Later the same desktop should run on the 3900X,
whose card is an NVIDIA RTX 4070 Ti Super, by adding a module for that chip
and not a second display system.

## 2. What the machine is

The P5's graphics chip is a Radeon 680M (`1002:1681`), display core DCN 3.1.2.
Read on the P5 with both cables in, nothing written:

| Fact | The P5 reads |
|---|---|
| Sockets | two HDMI, each an HDMI path of the chip's own by the video BIOS (no converter listed); the BIOS lists two DisplayPort paths as well |
| What is plugged in | both HDMI sockets sense a monitor |
| What is lit | the TV only: 3840x2160 at 29.99 Hz, 297 MHz, encoder in DVI mode |
| The desktop | 2560x1440, which the chip's scaler stretches to 2160 lines in its automatic mode |
| Graphics memory | 1024 MB, plain and linear, no page tables; the boot picture is its first 14 MB; the firmware keeps its top 2 MB; about 1007 MB between looks free |
| The other three pipes | powered, clocks off, never used |
| The helper processor (DMCUB) | running the firmware's own program (version 4.0.21), mailbox open, 44 commands taken since it started |
| The video BIOS | has no command tables for the encoder, the transmitter or the pixel clock |

Three consequences, from Linux's source:

- **A page flip and a hardware cursor are plain register writes** (5 and 11
  registers; a running flip is 2 writes, latched by the chip at the blank).
- **The transmitter and the HDMI pixel clock have no register path.** On this
  chip Linux asks the helper for both, by a message in its mailbox. So does
  anything else that wants a second HDMI output lit.
- **os64 never touches the transmitter's own registers, read or write.**
  Linux asks the helper even to read them, because a direct read can hang
  the chip.

## 3. What is not known

**Whether the helper that is already running takes the three messages Linux
sends** (encoder set-up, transmitter, pixel clock). This decides the size of
the job, and reading cannot settle it:

- The mailbox is the one Linux uses: the same ring, the same 64-byte
  commands, the same header. The P5's 44 commands are all of Linux's
  "video BIOS" family.
- But they are sub-types 6, 10, 12, 16 and 25, none of which Linux names,
  and none is one of the three. So the firmware did not light the TV by the
  messages Linux would send, and there is no worked example to copy.
- The five numbers all fall in gaps of Linux's own list (it names 0 to 3,
  15, 26, 28, 29), which fits one list that Linux names part of. That is
  thin.

What settles it is asking the helper and then trying (§ 7, steps 3 and 5).
If it refuses, the fallback is what Linux does on every boot: stop the
helper and load AMD's own program for it (§ 8). Smaller unknowns are in § 13.

## 4. Linux on the same machine

Chris boots Ubuntu on the P5 from an NVMe enclosure. Linux lights both
screens on this chip, so it is a worked example on the very hardware, and
it can be read without writing anything. A script in the kit
(`display/p5_linux_display_facts.py`, read-only, run with `sudo`) collects:

- **both displays' EDID**, so their modes and limits are known before os64
  touches the I2C engine;
- **every register the os64 probes read**, now for all four pipes, with two
  screens lit: what each block holds when the second HDMI output is
  running, to set beside the register program os64 will write;
- **the fetch-timing values Linux computed** for both pipes (§ 9);
- **the helper's command ring**, if Linux keeps it in graphics memory: the
  bytes of the messages Linux sent for this board;
- Linux's own log lines about the helper: which program it loaded, its
  version, and how it was loaded.

It cannot answer the large question, because Linux replaces the helper's
program before it sends a message.

## 5. The shape

Three layers. The line between the second and third is the one that lets a
later chip be a module.

```
 desktop        windows, compositor, frame clock, pointer      (shared, exists)
 ───────────────────────────────────────────────────────────
 displays       the layout, the modes, EDID, hot-plug, the     (shared, new)
                fetch-timing table's format, /sys/displays
 ── the seam ───────────────────────────────────────────────
 chip module    amd_dcn | limine | split | (later) nvidia      (one per family)
```

**The seam is what the desktop asks for, and it names no register, address
or clock.** A module answers:

| Verb | Asked by | What it answers |
|---|---|---|
| `outputs` | displays, once | the sockets: a name (`hdmi0`), a kind |
| `start` | displays, once at boot | the module is ready, or why not (then the machine stays on `limine`) |
| `sense` | displays, once a second | something plugged in, nothing, or cannot tell yet |
| `edid` | displays, on a change | the display's description, as bytes |
| `light` | displays | light this output in this mode; gives back the **scanout**: one or two buffers the CPU can write, their size and pitch. May take milliseconds and may wait |
| `douse` | displays | turn the output off |
| `show` | compositor, each frame | show buffer n from the next blank on; and `shown`: has it happened |
| `line` | frame clock | the line the display is reading now, or "in the blank" (today's beam) |
| `cursor` | compositor | set the image, move it, hide it; or "no hardware cursor" |
| `rescue` | a panic | make the first output show the buffer the text renderer draws in. No locks, no waiting |

What this shape is for:

- **A buffer is the module's, handed over as memory the CPU writes.** The
  desktop never sees where it is. The Radeon puts it in graphics memory by
  address; another chip names its buffers by handle. Neither shows.
- **A module may have one buffer and no `show`.** Then the compositor copies
  into the live buffer at the blank, as it does today. Two buffers and
  `show` is a page flip.
- **`light` is the only slow verb, and it has one caller.** Everything a
  module does through firmware or a helper is inside it.

Three modules at first:

- **`limine`**: what os64 does today, as a module. One output, already lit,
  one buffer, no mode change. Every machine gets it.
- **`split`**: a test module that presents the one boot picture as two
  displays side by side. It writes to no chip, so QEMU and the P5 can run
  the whole two-display desktop before any output is lit.
- **`amd_dcn`**: the P5's chip. § 7.

The beam (`beam.h`) is a seam of this kind already, with one driver. Its
reader becomes the module's `line` verb; its measuring and its withdrawal
stay shared and run once for each lit output.

### The NVIDIA check

The seam was held against NVIDIA's open driver (in the kit,
`display/nvidia-open/`, MIT, commit `f6913565e`) for the 3900X's card. It is
a reading of source by a helper, not a test. No NVIDIA code is part of this
arc.

| Verb | On that chip | What it asked of the seam |
|---|---|---|
| `outputs`, `sense`, `edid` | requests to the card's firmware; slow; `sense` may answer "ask again in N ms" | `sense` has a "cannot tell yet" answer; `edid` gives bytes and never an I2C bus |
| `light`, `douse` | settings queued on a channel and applied by one update, mixed with firmware requests; the chip may refuse a mode | `light` may fail with a reason and may take long, which the states already assume |
| `show`, `shown` | a buffer is named by a handle and an offset; "it happened" is a record the chip writes in memory, read without an interrupt | the module allocates the buffers and chooses the pitch; the desktop never computes width times four |
| `line` | a plain register read; inside the blank the line may be unknown | `line` can answer "in the blank" as its own value |
| `cursor` | moving is two register writes; changing the image is a queued update; square images of 32, 64, 128 or 256 | the module states its cursor sizes; an image change may take a frame |
| scanout | in the card's own memory only, reached by the CPU through a mapped window; the firmware's boot picture can be kept | as the Radeon's: module-owned memory |

Where that chip differs in kind: **its open driver cannot run without the
card's firmware loaded and started by the driver**, and most of what
`outputs`, `sense`, `edid` and `light` do there is requests to that
firmware. So an NVIDIA module is the seam's verbs plus a firmware start-up
and its request plumbing, which the helper guesses at several thousand
lines. The seam gains one thing for it: **a module has a start step that
may need files and may fail**, and when it fails the machine stays on
`limine`.

## 6. The desktop across displays

**One desktop space.** Each lit display is a rectangle in it; the desktop is
their bounding box. Two 2560x1440 displays side by side are a 5120x1440
desktop. Where displays differ in height the leftover strip is part of no
display: nothing is placed there and the pointer cannot enter it.

What changes, and what does not:

| Part | Today | With displays |
|---|---|---|
| Backbuffer | the framebuffer's size | the desktop's size (two 1440p: 29.5 MB, and the same again for the desktop picture) |
| The copy to the glass | damage, to the one framebuffer | for each display: damage inside its rectangle, to its scanout |
| Windows | screen coordinates | desktop coordinates, unchanged. A window may straddle |
| Maximise, snap, a new window's place | the screen | the display the window's centre, or the pointer, is on |
| Pointer | clamped to the screen | clamped to the union of the displays |
| Frame clock | one beam, one blank | one beam for each display (below) |
| A window's frame (`os64_gui_frame_request`) | the display's | the frame of the display holding most of the window |
| Text terminals, a panic | the framebuffer | the first display (`rescue`) |
| `/dev/glass` (remote desktop) | the screen | the whole desktop |
| Ring 3 | one screen size | a new call lists the displays: rectangle, refresh, name |

**Two displays are two clocks.** Each has its own blank, and with separate
pixel clocks the two drift through every phase. Copying into the live
picture during its blank, which is how os64 avoids tearing today, cannot be
done for two blanks that fall together: one compositor would be late for
one of them. **A page flip removes the problem**: the compositor finishes a
display's buffer any time before its blank, arms the flip, and the chip
switches at the blank. So:

- with a flip (`show`), a display's frame is "compose and copy before the
  blank, arm, confirm";
- without one, it is today's copy at the blank, and two such displays tear
  when their blanks collide. `limine` and `split` are this kind; that is
  acceptable for a test module.

A flip costs one thing: with two buffers, the buffer being written is two
frames old, so each pass copies this frame's damage and the last one's.

**The layout is a file**, `displays.conf` on the ladder:

```
# output = mode, place
hdmi0 = 2560x1440@60
hdmi1 = 2560x1440@60, right of hdmi0
```

`gui.conf`'s rule: a file that exists is the whole list, and an output not
in it stays dark. With no file: the display the firmware lit, and every
other sensed output to its right at the best mode os64 has a table for
(§ 9). **`/sys/displays`** is the report: each output, what is plugged in,
its EDID's name and limits, the mode, its place, how it was lit or why not,
and the module's counters. Read it first when a screen stays dark.

### An output's states

One thread, **`kdisplay`** (a daemon in `knet`'s shape), owns every change
of state and every slow call into a module. The compositor calls only
`show`, `line` and `cursor`, on outputs that are `lit`.

| State | Means | Leaves by |
|---|---|---|
| **absent** | nothing sensed | `sense` says something: → **sensed** |
| **sensed** | something is plugged in; not yet known what | EDID read: → **known**. EDID fails three times: → **known** with a safe mode only (the layout's, if the file names one) |
| **known** | the display's limits are held; dark | the layout wants it: → **lighting**. Unplugged: → **absent** |
| **lighting** | `light` is running; the desktop does not include it | success: → **lit**. Failure: → **failed**, with the module's reason |
| **lit** | it has a rectangle of the desktop; frames are shown | unplugged or the layout changes: → **dousing** |
| **dousing** | taken out of the desktop first (windows move to what remains), then `douse` | done: → **known** or **absent** |
| **failed** | `light` refused or timed out; dark | unplugged: → **absent**. Not retried by itself: a retry is `echo light hdmi1 > /sys/displays` |

Rules the table leans on:

- **The desktop changes only at two moments**: after `light` has succeeded,
  and before `douse` begins. So the compositor never draws to an output
  that is not showing.
- **The first display is never doused by `kdisplay`.** It is the one a
  person reads a failure on.
- A change of desktop size reallocates the backbuffer. Its own states
  belong to that slice's design and are written before its code.

## 7. The Radeon module, in the order of its writes

Each step writes more than the last and is proved before the next. Steps 1
to 5 are **experiments**: small, throwaway, on the probe's branch, run from
a file in `/sys` over SSH while Chris watches the screens. What they learn
decides the slices (§ 11). **SSH is the lifeline**: every step is run from
another machine, so a dark TV still leaves a way to undo.

| # | Step | Writes | Undo | Answers |
|---|---|---|---|---|
| 1 | A test picture in graphics memory, 64 MB into the free stretch | memory only | none needed | is the "free" verdict right; does write-combining work there |
| 2 | Flip the TV to that picture for two seconds, and back | 2 registers, twice | the flip back is part of the step; a panic's `rescue` is the same two writes | the address sum, the latch at the blank, the "it happened" bits |
| 3 | Ask the helper its version, then its features | one register; then one mailbox command | none | does the helper answer os64 at all, by either door |
| 4 | Read both displays' EDID | the I2C engine's registers, asking for the engine and giving it back as Linux does | none | each display's modes and limits; does the engine share with the helper |
| 5 | Light the AOC at 2560x1440, 60 Hz, DVI mode, showing the test picture | pipe 1's clock bits, timing generator 1, **the pixel clock message**, encoder 1 (by registers), **the transmitter message**, pipe 1's fetch and scaler | transmitter off (a message), timing generator 1 off, clocks off. The TV is never touched | **the large question.** And whether the fetch-timing values are right |

What step 5's outcomes mean:

- **The AOC lights.** The helper takes Linux's messages. The second display
  is a medium job and § 11's slices stand.
- **A message is never taken, or comes back refused, and the AOC stays
  dark.** The helper wants something else. Nothing is lost: the TV's
  output was not touched. Go to § 8.
- **The AOC lights and flickers or shows garbage under load.** The messages
  work; the fetch-timing values are wrong (§ 9).

After step 5, still experiments and still optional:

- **The TV at 60 Hz.** The firmware's DVI-mode signal is 297 MHz, which is
  3840x2160 at 30 Hz. 2560x1440 at 60 Hz with its blanking padded to
  2750x1800 is also exactly 297 MHz, so the TV could be moved to it by
  registers alone, without the helper. Whether the Vizio accepts that
  blanking is not known; its EDID (step 4) gives the limits, and the step
  has a ten-second undo: if nobody confirms over SSH, the old timing goes
  back.
- **HDMI mode in place of DVI mode.** DVI mode sends pixels and nothing
  else, so the display guesses the colour range and may trim and rescale
  the picture's edges as a television does for broadcast. HDMI mode's
  packets say "computer picture, full range, do not trim". This may be
  part of why the TV's picture is soft (§ 13, softness).

Rules for all of it:

- **Never the transmitter's registers. Never reset the helper** outside
  § 8: Linux shows no way to get the firmware's copy back.
- **Every surface lies between 64 MB and 960 MB of graphics memory**, far
  from the boot picture and from the firmware's top 2 MB. The module
  refuses an address outside that before it writes a register.
- **One writer.** `kdisplay` makes every write but a flip and the cursor,
  which are the compositor's, on registers nothing else writes.
- **A flashlight**: `NODISPLAYS` on the command line makes the boot use
  `limine` alone, which is today's os64. Like every token it does not
  travel to the P5: it is added at the Limine menu, which is also the way
  back from a build that blacks the screen at boot.
- Every register address comes from a table row citing Linux's source, as
  the beam driver's do.

## 8. If the helper refuses

Linux never uses the firmware's helper program. At every boot it stops the
helper and loads AMD's own, `yellow_carp_dmcub.bin`, and that program takes
the three messages by definition. Two ways to load it exist in Linux:

- **Through plain memory windows** (Linux's `fw_load_type=0`): 47 registers
  in all, no other processor involved. Whether a retail P5 accepts it is
  not known.
- **Through the security processor**: about 6,600 lines of Linux to start
  that processor and speak its protocol. Very large.

Three things would have to be settled first, none of them now:

1. **The licence.** The file is a closed binary from the `linux-firmware`
   collection. Its licence has not been read. os64 does not carry it until
   it has.
2. **Whether the plain way works on this machine.** Chris's Ubuntu booted
   once with `amdgpu.fw_load_type=0` added at its boot menu answers it: a
   picture means yes. It changes nothing on disk.
3. **What stopping the helper does to the TV's picture** while the new
   program loads.

This section is a door, not a plan. If step 5 lights the AOC it is never
opened.

## 9. The numbers the fetch needs

About 75 registers for each pipe say how early to start fetching a frame
and how full to keep the buffer. Linux computes them with 9,900 lines of
floating point, which the kernel is built without. Wrong values show as
flicker or a black frame when memory is busy. The firmware's own values
for the TV are not a model: several do not match the mode it is showing.

**os64 ships a table**: one row for each mode it offers, holding those
registers' values. Two ways to fill a row, and the design wants both:

- **Linux on the P5 itself**, with both screens lit in the wanted modes:
  the kit's script reads these registers for every pipe. It is the first
  source, on this very chip, and the experiments use its rows.
- **A host tool** that compiles Linux's calculation (MIT, unchanged) and
  prints the row for a mode. It is the durable source: a new mode is a run
  of the tool, checked against the rows read from the P5.

**The modes offered at first**: 2560x1440 at 60 Hz and 1920x1080 at 60 Hz.
A display is lit in the best of those its EDID allows. A mode with no row
is not offered, whatever the display says it takes.

## 10. What is pure, and proved on the host

As the frame clock's arithmetic and the Bluetooth cores are: no kernel
headers, a host harness under ASan beside a model, then mutants.

- **The layout**: rectangles from the file and the modes; the bounding box;
  which display a point, a window or a rectangle of damage belongs to.
- **EDID**: the checksum, the preferred mode, the limits, the name. Bytes
  from a display are bytes from outside: every read is bounded.
- **Mode timing**: a mode's blanking and its pixel clock.
- **The mailbox**: the ring's arithmetic, a command's bytes, "has it been
  taken". The harness plays the helper.
- **The Radeon's register program for a mode**: given a mode and a table
  row, the list of (register, value) writes in order. A list can be read,
  diffed against Linux's order, and checked to contain no transmitter
  register, before one of them is written.

## 11. Slices

Proposed, in order. D-slices are the shared desktop; R-slices the Radeon.
Each kernel slice gets its design state written first and an outside
review, as kernel work does.

| Slice | What | Needs |
|---|---|---|
| **D1** | The seam; `limine` as a module; `/sys/displays`. No change in behaviour | nothing |
| **D2** | The desktop across displays, on `split`: layout, backbuffer, the copy for each display, windows, pointer, the ring-3 call | D1 |
| **X** | The experiments, § 7 steps 1 to 5 | acceptance of this design |
| **R1** | `amd_dcn`: the lit output's scanout in graphics memory, the flip, `rescue`, the beam as `line`. One display, shown by flips | X steps 1, 2 |
| **R2** | EDID and the once-a-second sense | X step 4; D1 |
| **R3** | `light` and `douse` for the second HDMI output, the mailbox, the table | X step 5; R1, R2, D2 |
| **D3** | A frame clock for each display; a window's frame from its display | R3 |
| **R4** | The hardware cursor | R1 |

D1 and D2 need no chip and can start at once. X can run beside them. The
first day Chris sees two screens is the end of R3.

## 12. What is deliberately not here

- **3840x2160 at 60 Hz.** It is HDMI 2.0's fast mode (594 MHz, scrambling,
  a handshake over I2C). Chris does not use that size.
- **A desktop at one size shown at another by os64's choice** (per-display
  scaling), and larger text for a denser screen.
- **The two DisplayPort outputs.** DisplayPort is link training, a
  different job.
- **Sound over HDMI.** It needs HDMI mode and the audio packets.
- **Mirroring.** Two displays showing one rectangle falls out of the layout
  later if it is wanted.
- **Display sleep**, and any output for the 3D engine or the video decoder.

## 13. For a ruling, and for Quinn

**Chris:**

1. **Is this the arc, in this order?** My lean: yes, with D1 and D2 started
   at once and the experiments beside them.
2. **Output names**: `hdmi0`, `hdmi1`, `dp0`, `dp1`, counted from 0 as
   `nvme0` is. Or another scheme.
3. **With no `displays.conf`, does a second sensed display light by
   itself?** My lean: yes, to the right of the first.

**Softness, a correction.** I told Chris a 1440p signal would make the TV's
picture sharp. That was too strong. A 3840x2160 panel showing 2560x1440 is
stretched 1.5 times by something, the chip or the TV, whatever os64 does.
What os64 can change is who stretches it and how: a 1440p signal lets the
TV do it; HDMI mode stops the TV trimming and stretching a second time, if
it is doing that; 60 Hz is certain. Sharp to the pixel on that panel is a
3840x2160 desktop with larger text, which is not in this arc.

**Quinn, where I would look hardest:**

- **The seam.** Is any verb Radeon-shaped? Is one missing that a desktop
  needs? § The NVIDIA check is the second opinion.
- **An output's states**, above all what the compositor may assume about an
  output while `kdisplay` changes it.
- **The order of writes in § 7**: is any step a larger leap than it looks,
  and is each undo real?
- **Two clocks**: the claim that a flip makes the second blank harmless,
  and what the compositor's frame looks like with two of them (D3 is not
  designed here).
- **The panic path**: `rescue` from any state, including half-way through
  `light`.

Smaller unknowns, each settled by the step named: whether the Vizio takes
1440p at all (its EDID, from the Linux script); whether the AOC takes
241.5 MHz in DVI mode (step 5); whether two pipes need the memory-side
clock raised, which is a register mailbox to the power controller (step 5,
under load); whether the one-time pipe set-up Linux sends at boot can be
left out (step 5).
