# THIRD_PARTY.md — the code os64 ships that somebody else wrote, and the monthly scan

*Started 2026-10-23 by Fable at Chris's ask, the day a server-side hole in
most of the web's pages made him ask how a one-person browser stays on
top of such things. The answer: browser vulnerability lists are about
engines we do not run, so they are noise for us; what applies is the code
we EMBED, because a browser's attack surface is its parsers of hostile
bytes, and several of ours are someone else's. This file is the list and
the log. It lives in the root on purpose: it is read once a month by
whoever does the scan, and it must not be lost in a folder of designs.*

## The rule

**Once a month, every row below is checked against its upstream, and the
log at the foot gets an entry either way.** "Nothing new" is an entry too:
the log is how the next reader knows the scan happened. An upgrade is a
PR like any other (the component's `UPSTREAM_REVIEW.md` and `manifest.json`
move with it, its patch series rebases, its host harness runs), and the
log entry names the PR. A security fix upstream that touches a file we
ship is taken within the month; one that touches a file we exclude is
noted as such and left.

Each row says what the component is FOR and WHAT A BUG THERE REACHES, so
the scan knows which advisories matter. Every component runs in the one
process that holds the user's files: there is no process sandbox between
a decoder and the browser that called it (the work pool is threads), and
that is a known cost of one person on one machine, recorded here so it
is not mistaken for an oversight.

## The components

| Component | Pinned at | Where in the tree | What it is for | What a bug there reaches | Upstream, and where fixes are announced |
|---|---|---|---|---|---|
| **QuickJS** | snapshot 2026-06-04, with the patches `manifest.json` lists (`libjs/patches/`) | `userland/libjs/upstream/`, `manifest.json` | every page's JavaScript | a page's script escaping the engine into yonder's process | https://bellard.org/quickjs/ (the Changelog in each tarball; no advisory list, so the snapshot's diff is the scan) |
| **Brotli** | 1.2.1 | `userland/libfreetype/brotli/`, `tools/import_brotli.py` | WOFF2 table decompression on the font worker | compressed web fonts from pages | https://github.com/google/brotli/releases |
| **FreeType** | 2.14.3 (tag VER-2-14-3, 2026-03-22), patches in `libfreetype/patches/` | `userland/libfreetype/upstream/`, `manifest.json` | every glyph on the screen, and web fonts a page sends | a font file running code; web fonts make this a page's input, not only the system's | https://freetype.org/ (release notes), https://gitlab.freedesktop.org/freetype/freetype; CVE search "freetype" |
| **libwebp** | 1.6.0 (v1.6.0) | `userland/libwebp/upstream/`, `manifest.json` | WebP pictures | a picture running code (the 2023 WebP zero-day's class, CVE-2023-4863) | https://chromium.googlesource.com/webm/libwebp (NEWS), https://groups.google.com/a/webmproject.org/g/webp-discuss; CVE search "libwebp" |
| **libjpeg-turbo** | 3.2.0 | `userland/libjpeg/upstream/`, `manifest.json` | JPEG pictures | a picture running code | https://github.com/libjpeg-turbo/libjpeg-turbo/releases, its SECURITY.md; CVE search "libjpeg-turbo" |
| **BearSSL** | commit 7bea48e5 (2026-04-06), 39 commits after v0.6 | `userland/libtls/upstream/`, `UPSTREAM_REVIEW.md` | TLS for every https page and for sshd | a bad certificate accepted; a hostile server reaching into the handshake or the record layer | https://bearssl.org/ (the changelog and the git log; releases are rare, the git log is the scan) |
| **speexdsp** (resampler) | 1.2.1 (tag SpeexDSP-1.2.1, commit 1b28a0f6), one file, unpatched | `userland/libsound/upstream/`, `manifest.json`, `README.md` | changing the sample rate of sound on its way to `/dev/audio`, for every player through libmedia (`play` today, a web page's sound next) | the player's own process: its input is PCM and two rates the player chose, and a page will choose them once yonder plays sound | https://gitlab.xiph.org/xiph/speexdsp (the git log; releases are rare, and `libsound/README.md` records what was checked on its fix branches) |
| **FFmpeg** (libavutil, libavcodec, libavformat, libswscale) | 9.0.2 (release archive, signature checked), unpatched; LGPL 2.1 or later, and must stay a separate library (`libav/README.md` § The licence) | `userland/libav/upstream/`, `manifest.json` (`configure_args` says which readers and decoders are built) | reading and decoding media files: sound (WAV, MP3, and AAC in MP4 or ADTS) behind libmedia (`play`, and yonder's `<audio>` and `<video>`), and H.264 video, and converting decoded pictures to a window's pixels (libswscale) (`libav/README.md` has the table of what is built) | a media file running code in the program that decodes it; a page's sound is a page's input, so in yonder that is the browser's process. Only advisories for a reader or decoder `configure_args` enables (and libavutil, libavformat's core, which every configuration builds, and libswscale, which converts what the decoders produce) reach os64 | https://ffmpeg.org/download.html (release notes), https://ffmpeg.org/security.html (FFmpeg's own list, by release); CVE search "ffmpeg" |
| **Android SBC encoder** (`system/embdrv/sbc/encoder`) | commit `6b3bed84` (2025-01-09, `main`), unpatched | `kernel/ports/sbc/upstream/`, `manifest.json` | SBC frames for the A2DP sink, in the kernel | wrong sound or a rejected frame; a write past the frame beyond the 16 guard bytes would reach kernel memory | https://android.googlesource.com/platform/packages/modules/Bluetooth (`main`); Android Security Bulletins, CVE search "system/embdrv/sbc" |
| **Intel AX210 Wi-Fi firmware** | API `77.f92b5fed.0`, PNVM `ce1a5094` from OpenBSD's `iwx-firmware-20240513p0` | `firmware/intel/ax210-wifi/`, hashes and license in `SOURCE.txt` | Device microcode and platform parameters for the Typhoon Peak AX210 | Controller firmware runs on a PCIe function with DMA access during Wi-Fi operation | https://gitlab.com/kernel-firmware/linux-firmware and https://www.intel.com/content/www/us/en/security-center/default.html |
| **Public Suffix List** (data, not code) | commit `79cdcf45` (2026-12-12) of publicsuffix/list, unmodified, with its test vectors | `userland/libway/psl/`, `manifest.json`, `README.md`; the table generated from it in `libway.so` | where one site ends and the next begins: libway's `way_suffix_of` and `way_suffix_site` (PUBLIC_SUFFIX.md) | no code runs from it. A wrong or stale entry is a wrong answer about who is the same site, for whatever asks it (PUBLIC_SUFFIX.md § As built names the callers): a cookie set for an ending two sites share, a `Sec-Fetch-Site` that names the wrong relation. A hosting service added upstream after the pin is one site in yonder until the next pin | https://github.com/publicsuffix/list (its commits are its changes, several a week; there are no releases or advisories, so the scan takes the newest commit: README § Taking a newer list) |
| **Mozilla's root certificates** (data, not code), curl's extract | the extract dated 2026-12-03, `cacert.pem` sha256 `e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12`, the roots unmodified; MPL-2.0 | `trust/mozilla/<date>/` (the one dated directory: source, checksum, `manifest.json`, license); `install/roots.pem` becomes `/etc/certs/roots.pem` on the ext2 image (TLS_PUBLIC_ROOTS.md) | which certificate authorities os64 believes, for every https connection that uses the default store: yonder, os64get and everything else on libtls | no code runs from it, but every TLS connection's trust decision rests on it. A stale list keeps trusting roots Mozilla has withdrawn, which is how yonder accepted a chain other browsers refuse after the extract dated 2026-08-13 sat four months unrevised; a wrong one trusts whoever it names. `tools/check_tls_public_roots.py` judges the snapshot and `--generate` makes the next | https://curl.se/ca/cacert.pem with its `.sha256` beside it, and https://curl.se/docs/caextract.html; Mozilla's changes are announced on https://wiki.mozilla.org/CA and the dev-security-policy list. The scan compares the extract's "as of" date with the pin; a newer one is the update in TLS_PUBLIC_ROOTS.md § Update and removal policy |
| **V8** (parts carried in libjs's QuickJS patches, not V8 itself) | V8 main, read 2026-12-15 | `userland/libjs/patches/`: 0060 (Math.hypot's arithmetic, translated from `src/builtins/math.tq`'s `MathHypot`), 0057 (the legacy caller's steps, from `src/builtins/accessors.cc`'s `FindCaller`), 0055 (how a value is written into a message, following `src/objects/objects.cc`'s `NoSideEffectsToString`, and where a JSON error is placed and which token it names, following `src/json/json-parser.cc`), and 0054, 0055 and 0057 (the words of V8's error messages, from `src/common/message-template.h`, `src/json/json-parser.cc` and `src/regexp/regexp-error.h`); the notice is `license/v8-LICENSE`, shipped as `/etc/licenses/v8.txt` | Math.hypot's last digit, a function's `caller` and the words of errors as Chrome's (CHROME_LIKE.md § 5 CL.13, CL.32, CL.11 and CL.12) | a wrong digit, caller or word, not code execution: the arithmetic runs on numbers the engine already converted, the caller walk reads the engine's own frames, a value is written from its data properties with nothing run, and the words are constant text | https://chromium.googlesource.com/v8/v8 (the git log of the files named; advisories against V8 concern its compilers and heap, none of which is here, so the scan is whether `MathHypot`, `FindCaller`, `NoSideEffectsToString`, the JSON parser's error reporting or a carried message changed) |
| **musl** (maths) | 1.2.5 | `userland/libmath/upstream/`, `manifest.json` | libm | wrong numbers, not code execution; scanned for correctness fixes | https://musl.libc.org/releases.html |
| **musl** (decimal conversion) | commit 5e9972ea | `userland/libpage/upstream/musl/` | HTML's number parsing (`floatscan`) | a malformed number read wrong; hostile input, so a bounds fix upstream matters | same as above |
| **ryu** | commit 4c0618b0 | `userland/libpage/upstream/ryu/` | shortest float printing | wrong digits; not hostile input | https://github.com/ulfjack/ryu |
| **Limine** | `v8.x-binary` branch, depth 1 — a FLOATING branch, at v8.7.0-binary on this machine (2025-01-10) | `limine/` (cloned by the root GNUmakefile), `kernel/src/limine.h` pinned by hash to commit c171e847 | the bootloader | boot-time only; no page reaches it; scanned so the floating branch does not surprise a fresh clone | https://github.com/limine-bootloader/limine/releases |
| **freestnd-c-hdrs-0bsd** | commit 0353851f | `kernel/freestnd-c-hdrs-0bsd/` (`kernel/get-deps`) | freestanding C headers | none at runtime; headers only | https://github.com/osdev0/freestnd-c-hdrs-0bsd |
| **cc-runtime** | commit 13fe6383 | `kernel/cc-runtime/` (`kernel/get-deps`) | the compiler's runtime helpers | none reachable from a page | https://github.com/osdev0/cc-runtime |
| **Big Buck Bunny** (three seconds of the film, content, not code) | the 2013 1080p 60 fps release, cut and re-encoded here (`license/big-buck-bunny-LICENSE` says how) | `tools/pages/bbb-480p-3s.mp4`, shipped as `/tests/pages/bbb-480p-3s.mp4` | the H.264 decoder's test clip (`/tests/avbench` in `testrun`) | nothing: it is our own trusted input, and nothing to scan. It is here for its licence, CC-BY 3.0, whose attribution travels with it (`/etc/licenses/big-buck-bunny.txt`) | https://peach.blender.org/ |

**Ours, and therefore not on anyone's list**: libhtml, libgarb, libflow,
libfetch, libway, libdom, libgzip (inflate and deflate), the PNG and GIF
decoders in libpng and libimage, the WOFF reader, the TLS client engine's
glue, the HTTP parser. Each parses bytes a page sent. Their defense is the
host harness under the sanitizers and the mutant run, and the rule that
web content stays hostile; the next step for each, when there is time, is
a fuzzer over the standalone build the harness already makes. **One
exception to "browser lists are noise"**: when a Chrome or Firefox
advisory names a file-format bug (WOFF2, WebP, JPEG, PNG, GIF, a font
table), that is a hostile input shape worth a case in our decoder's
harness whether or not our code shares the bug.

## The scan, step by step

1. For each row, open the upstream's releases or changelog and compare
   against "Pinned at". Read what changed since the pin; look for the
   words fix, overflow, bounds, crash, CVE, security.
2. A fix in a file we ship (`manifest.json`'s file list, or the
   `UPSTREAM_REVIEW.md` inventory): take it, as a bump or a cherry-pick
   into the patch series, with the component's harness run and its
   review document updated. A fix in a file we exclude: note it and
   leave it.
3. Write the log entry below, newest first: the date, who scanned, and
   one line per component that moved or had a fix, or "nothing new".
4. Check Limine's floating branch: if `git -C limine describe --tags`
   says a different tag than the row, update the row and say whether the
   boot was re-tested.

## Log

| Date | By | Result |
|---|---|---|
| 2026-12-24 | Opus | Mozilla's root certificates added to the table, where they had no row: the extract dated 2026-08-13 had gone four months unrevised. Updated to the extract dated 2026-12-03 (113 roots: eight removed upstream, none added); 110 installed, 3 excluded by the anchor policy. Four roots the August snapshot excluded load since b476f99af and are installed now (TLS_PUBLIC_ROOTS.md § What changed). No scan of the other upstreams this day. |
| 2026-12-16 | Opus | V8 added: the parts of it carried in libjs's QuickJS patches (Math.hypot's arithmetic, the legacy caller's steps, the words of its error messages), with V8's notice installed as `/etc/licenses/v8.txt`. No scan of upstreams this day. |
| 2026-12-12 | Opus | The Public Suffix List added (PS.1, PUBLIC_SUFFIX.md): commit `79cdcf45` of publicsuffix/list and its test vectors, unmodified, the table built from them into `libway.so`; its notice installed as `/etc/licenses/public-suffix-list.txt`. No scan of upstreams this day. |
| 2026-11-18 | Opus | FFmpeg 9.0.2's configuration gains libswscale (video V3), the converter from decoded pictures to a window's pixels; still LGPL, still 9.0.2, unpatched. No scan of upstreams this day. |
| 2026-11-15 | Opus | FFmpeg 9.0.2's configuration gains the MP4 and ADTS readers, the AAC decoder and its parser (Y.5), so a podcast's AAC and an MP4's sound play; still LGPL, still 9.0.2. No scan of upstreams this day. |
| 2026-11-14 | Opus | FFmpeg 9.0.2 added as `libav.so` (audio arc in yonder, Y.1.1): WAV and MP3 only. No scan of upstreams this day. |
| 2026-11-13 | Fable | Android's SBC encoder added: the first third-party code in the kernel, with the A2DP sink (audio arc, A.3). No scan of upstreams this day. |
| 2026-11-13 | Fable | The file brought to `userland` (it had lived on a design branch). speexdsp's resampler added: it arrived with `play` (#569). No scan of upstreams this day; the first is still due by 2026-11-23. |
| 2026-10-23 | Fable | The list written from each `manifest.json` and `UPSTREAM_REVIEW.md`; no scan of upstreams this day. First scan due by 2026-11-23. Limine noted as a floating branch rather than a pin. |
